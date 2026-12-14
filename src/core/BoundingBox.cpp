// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "BoundingBox.h"

#include <algorithm>
#include <cmath>

#include "core/SplitIso.h"

namespace dn {

namespace {

// The largest d . (P - o) over a curve: its ends, then samples along each span, the best few refined by Newton
// on d . C'(t) = 0.
double curveMax(const ON_Curve& c, const ON_3dVector& d, const ON_3dPoint& o)
{
    auto f = [&](double t) { return d * (c.PointAt(t) - o); };
    const ON_Interval dom = c.Domain();
    double best = std::max(f(dom.Min()), f(dom.Max()));
    const int spans = std::max(1, c.SpanCount());
    std::vector<double> knots(size_t(spans + 1));
    if (!c.GetSpanVector(knots.data())) knots = {dom.Min(), dom.Max()};
    std::vector<std::pair<double, double>> samples;  // (value, t)
    const int per = c.Degree() <= 1 ? 1 : 16;
    for (size_t k = 0; k + 1 < knots.size(); ++k)
        for (int i = 0; i <= per; ++i) {
            const double t = knots[k] + (knots[k + 1] - knots[k]) * i / per;
            samples.emplace_back(f(t), t);
        }
    for (const auto& s : samples) best = std::max(best, s.first);
    if (c.Degree() <= 1) return best;  // straight pieces: the extremes are at their corners
    std::partial_sort(samples.begin(), samples.begin() + std::min<size_t>(6, samples.size()), samples.end(),
                      [](const auto& a, const auto& b) { return a.first > b.first; });
    for (size_t k = 0; k < std::min<size_t>(6, samples.size()); ++k) {
        double t = samples[k].second;
        for (int it = 0; it < 30; ++it) {
            ON_3dPoint p;
            ON_3dVector d1, d2;
            if (!c.Ev2Der(t, p, d1, d2)) break;
            const double g = d * d1, h = d * d2;
            if (std::abs(h) < 1e-300) break;
            const double next = std::clamp(t - g / h, dom.Min(), dom.Max());
            if (std::abs(next - t) < 1e-14 * std::max(1.0, dom.Length())) {
                t = next;
                break;
            }
            t = next;
        }
        best = std::max(best, f(t));
    }
    return best;
}

// The largest d . (P - o) inside a face (its edges are measured apart): a grid of samples inside its trims, the
// best few refined by Newton on the gradient (d . Su = d . Sv = 0), kept when the place found is inside the trims.
double faceMax(const ON_BrepFace& face, const ON_3dVector& d, const ON_3dPoint& o)
{
    const ON_Surface* s = face.SurfaceOf();
    double best = -ON_DBL_MAX;
    if (!s) return best;
    // Batch 33C: on a flat face d . (P - o) is linear, so its largest is on the face's edges, which are measured apart.
    if (s->IsPlanar(nullptr, 1e-9)) return best;
    auto f = [&](double u, double v) { return d * (s->PointAt(u, v) - o); };
    std::vector<double> grid[2];
    for (int dir = 0; dir < 2; ++dir) {
        const int spans = std::max(1, s->SpanCount(dir));
        std::vector<double> knots(size_t(spans + 1));
        if (!s->GetSpanVector(dir, knots.data())) knots = {s->Domain(dir).Min(), s->Domain(dir).Max()};
        const int per = std::max(2, std::min(8, 64 / spans));
        for (size_t k = 0; k + 1 < knots.size(); ++k)
            for (int i = 0; i < per; ++i) grid[dir].push_back(knots[k] + (knots[k + 1] - knots[k]) * i / per);
        grid[dir].push_back(knots.back());
    }
    std::vector<std::tuple<double, double, double>> samples;  // (value, u, v)
    // Batch 33C: which samples are inside the trims, an iso line at a time (insideTrims crossed the line with every trim for
    // each sample: seconds on a face lined with holes whose rims the Boolean made NURBS of some 95 points).
    for (double u : grid[0]) {
        bool plain = face.LoopCount() == 1 && face.OuterLoop() && face.OuterLoop()->TrimCount() > 0;
        for (int i = 0; plain && i < face.OuterLoop()->TrimCount(); ++i) {
            const ON_Surface::ISO iso = face.OuterLoop()->Trim(i)->m_iso;
            plain = iso == ON_Surface::W_iso || iso == ON_Surface::S_iso || iso == ON_Surface::E_iso || iso == ON_Surface::N_iso;
        }
        if (plain) {
            for (double v : grid[1]) samples.emplace_back(f(u, v), u, v);
            continue;
        }
        // As insideTrims does: a place on the surface's own edge is asked about just inside it.
        const ON_Interval du = s->Domain(0), dv = s->Domain(1);
        const double eu = 1e-6 * du.Length(), ev = 1e-6 * dv.Length();
        const std::vector<ON_Interval> in = isoIntervals(face, IsoLine{0, std::clamp(u, du.Min() + eu, du.Max() - eu)});
        for (double v : grid[1]) {
            const double vv = std::clamp(v, dv.Min() + ev, dv.Max() - ev);
            for (const ON_Interval& i : in)
                if (i.Includes(vv) || std::abs(vv - i.Min()) <= ev || std::abs(vv - i.Max()) <= ev) {
                    samples.emplace_back(f(u, v), u, v);
                    break;
                }
        }
    }
    for (const auto& sm : samples) best = std::max(best, std::get<0>(sm));
    const ON_Interval du = s->Domain(0), dv = s->Domain(1);
    const size_t tries = std::min<size_t>(6, samples.size());
    std::partial_sort(samples.begin(), samples.begin() + tries, samples.end(),
                      [](const auto& a, const auto& b) { return std::get<0>(a) > std::get<0>(b); });
    for (size_t k = 0; k < tries; ++k) {
        double u = std::get<1>(samples[k]), v = std::get<2>(samples[k]);
        bool settled = false;
        for (int it = 0; it < 30; ++it) {
            ON_3dPoint p;
            ON_3dVector su, sv, suu, suv, svv;
            if (!s->Ev2Der(u, v, p, su, sv, suu, suv, svv)) break;
            const double gu = d * su, gv = d * sv, a = d * suu, b = d * suv, c = d * svv;
            const double det = a * c - b * b;
            if (std::abs(det) < 1e-300) break;
            const double nu = std::clamp(u - (c * gu - b * gv) / det, du.Min(), du.Max());
            const double nv = std::clamp(v - (a * gv - b * gu) / det, dv.Min(), dv.Max());
            const bool small = std::abs(nu - u) < 1e-13 * du.Length() && std::abs(nv - v) < 1e-13 * dv.Length();
            u = nu, v = nv;
            if (small) {
                settled = true;
                break;
            }
        }
        if (settled && insideTrims(face, u, v)) best = std::max(best, f(u, v));
    }
    return best;
}

double geometryMax(const ON_Geometry& g, const ON_3dVector& d, const ON_3dPoint& o)
{
    if (const auto* p = ON_Point::Cast(&g)) return d * (p->point - o);
    if (const auto* c = ON_Curve::Cast(&g)) return curveMax(*c, d, o);
    if (const auto* m = ON_Mesh::Cast(&g)) {
        double best = -ON_DBL_MAX;
        for (int i = 0; i < m->VertexCount(); ++i) best = std::max(best, d * (ON_3dPoint(m->Vertex(i)) - o));
        return best;
    }
    const ON_Brep* b = ON_Brep::Cast(&g);
    std::unique_ptr<ON_Brep> made;
    if (!b)
        if (const auto* s = ON_Surface::Cast(&g)) {
            made.reset(s->BrepForm());
            b = made.get();
        }
    if (b) {
        // Card 75C: the edges and faces looked at from the furthest their curves' and surfaces' own boxes (control
        // points, round them) reach; once that is no further than the best found, none after it can be further (a lamp
        // with 1200 holes measured all its 7000 edges and hole walls, six times over).
        auto reach = [&](const ON_BoundingBox& bb) {
            if (!bb.IsValid()) return ON_DBL_MAX;
            ON_3dPoint corners[8];
            bb.GetCorners(corners);
            double r = -ON_DBL_MAX;
            for (const auto& c : corners) r = std::max(r, d * (c - o));
            return r;
        };
        std::vector<std::pair<double, int>> order;  // (reach, edge index or -1 - face index)
        order.reserve(size_t(b->m_E.Count() + b->m_F.Count()));
        for (int e = 0; e < b->m_E.Count(); ++e) order.emplace_back(reach(b->m_E[e].BoundingBox()), e);
        for (int f = 0; f < b->m_F.Count(); ++f) {
            const ON_Surface* s = b->m_F[f].SurfaceOf();
            if (s) order.emplace_back(reach(s->BoundingBox()), -1 - f);
        }
        std::stable_sort(order.begin(), order.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
        double best = -ON_DBL_MAX;
        for (const auto& [r, k] : order) {
            if (r <= best) break;
            best = std::max(best, k >= 0 ? curveMax(b->m_E[k], d, o) : faceMax(b->m_F[-1 - k], d, o));
        }
        // Vertices only (no edges, as a point-like brep): covered by the faces' samples.
        return best;
    }
    // Anything else (texts, dimensions, hatches): the corners of its own box.
    ON_BoundingBox bb;
    if (!g.GetBoundingBox(bb)) return -ON_DBL_MAX;
    ON_3dPoint corners[8];
    bb.GetCorners(corners);
    double best = -ON_DBL_MAX;
    for (const auto& c : corners) best = std::max(best, d * (c - o));
    return best;
}

}  // namespace

ON_BoundingBox tightBoxIn(const std::vector<const ON_Geometry*>& geometry, const ON_Plane& frame)
{
    ON_BoundingBox out;
    if (geometry.empty()) return out;
    const ON_3dVector axes[3] = {frame.xaxis, frame.yaxis, frame.zaxis};
    for (int a = 0; a < 3; ++a) {
        double hi = -ON_DBL_MAX, lo = ON_DBL_MAX;
        for (const ON_Geometry* g : geometry) {
            if (!g) continue;
            hi = std::max(hi, geometryMax(*g, axes[a], frame.origin));
            lo = std::min(lo, -geometryMax(*g, -axes[a], frame.origin));
        }
        if (!(hi >= lo)) return ON_BoundingBox();
        out.m_min[a] = lo;
        out.m_max[a] = hi;
    }
    return out;
}

BoxShape boxShape(const ON_BoundingBox& box, const ON_Plane& frame, double tol, bool curves)
{
    BoxShape out;
    if (!box.IsValid()) {
        out.why = "The objects have no size.";
        return out;
    }
    out.size = box.m_max - box.m_min;
    auto at = [&](double x, double y, double z) { return frame.origin + x * frame.xaxis + y * frame.yaxis + z * frame.zaxis; };
    const ON_3dPoint &a = box.m_min, &b = box.m_max;
    bool has[3];
    int dims = 0;
    for (int i = 0; i < 3; ++i) dims += (has[i] = out.size[i] > tol) ? 1 : 0;
    if (dims == 3) {
        ON_3dPoint c[8] = {at(a.x, a.y, a.z), at(b.x, a.y, a.z), at(b.x, b.y, a.z), at(a.x, b.y, a.z),
                           at(a.x, a.y, b.z), at(b.x, a.y, b.z), at(b.x, b.y, b.z), at(a.x, b.y, b.z)};
        if (curves) {
            for (int level : {0, 4}) {
                ON_3dPointArray ring;
                for (int k = 0; k <= 4; ++k) ring.Append(c[level + k % 4]);
                out.shapes.push_back(std::make_unique<ON_PolylineCurve>(ring));
            }
            for (int k = 0; k < 4; ++k) out.shapes.push_back(std::make_unique<ON_LineCurve>(c[k], c[k + 4]));
            return out;
        }
        std::unique_ptr<ON_Geometry> solid(ON_BrepBox(c));
        if (solid) out.shapes.push_back(std::move(solid));
        else out.why = "The box could not be made.";
        return out;
    }
    if (dims == 2) {
        // A rectangle in the plane of the two directions it spans (the third one at its middle).
        const double mx = 0.5 * (a.x + b.x), my = 0.5 * (a.y + b.y), mz = 0.5 * (a.z + b.z);
        ON_3dPointArray pts;
        if (!has[2]) for (const auto& p : {at(a.x, a.y, mz), at(b.x, a.y, mz), at(b.x, b.y, mz), at(a.x, b.y, mz)}) pts.Append(p);
        else if (!has[1]) for (const auto& p : {at(a.x, my, a.z), at(b.x, my, a.z), at(b.x, my, b.z), at(a.x, my, b.z)}) pts.Append(p);
        else for (const auto& p : {at(mx, a.y, a.z), at(mx, b.y, a.z), at(mx, b.y, b.z), at(mx, a.y, b.z)}) pts.Append(p);
        pts.Append(pts[0]);
        out.shapes.push_back(std::make_unique<ON_PolylineCurve>(pts));
        return out;
    }
    if (dims == 1) {
        const ON_3dPoint m = 0.5 * (a + b);
        const ON_3dPoint p0 = has[0] ? at(a.x, m.y, m.z) : has[1] ? at(m.x, a.y, m.z) : at(m.x, m.y, a.z);
        const ON_3dPoint p1 = has[0] ? at(b.x, m.y, m.z) : has[1] ? at(m.x, b.y, m.z) : at(m.x, m.y, b.z);
        out.shapes.push_back(std::make_unique<ON_LineCurve>(p0, p1));
        return out;
    }
    out.why = "A point has no size.";
    return out;
}

}  // namespace dn

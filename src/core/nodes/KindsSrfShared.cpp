// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Helpers of the batch 24 card J surface and intersect nodes (KindsSrfShared.h).
#include "core/nodes/KindsSrfShared.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "core/Cutting.h"
#include "core/Interrupt.h"
#include "core/SurfaceIntersect.h"
#include "core/SurfaceTools.h"
#include "core/Tr.h"

namespace dn::nodes::kindlib::srfx {

NodeKind described(NodeKind k, const char* sentence)
{
    addKindDescription(k.key, sentence);
    return k;
}

const ON_BrepFace* faceIn(RunArgs& a, size_t input, std::shared_ptr<const ON_Brep>& keep, std::string& error)
{
    const ON_Brep* b = brepOf(a.in[input], keep);
    if (!b || b->m_F.Count() == 0) {
        error = tr("Surface takes a surface.");
        return nullptr;
    }
    if (b->m_F.Count() > 1 && a.item == 0) a.warnings.push_back(tr("A polysurface: its first face is used."));
    return &b->m_F[0];
}

void ownUV(const ON_Surface& s, double nu, double nv, double& u, double& v)
{
    u = s.Domain(0).ParameterAt(nu);
    v = s.Domain(1).ParameterAt(nv);
}

ON_Plane faceFrame(const ON_BrepFace& f, double u, double v)
{
    ON_Plane p;
    if (!f.FrameAt(u, v, p)) {
        p = ON_Plane::World_xy;
        p.origin = f.PointAt(u, v);
    }
    if (f.m_bRev) p.Flip();
    p.UpdateEquation();
    return p;
}

const ON_Brep* brepIn(const Data& d, std::shared_ptr<const ON_Brep>& keep, std::string& error, const std::string& what)
{
    const ON_Brep* b = brepOf(d, keep);
    if (!b || !b->m_F.Count()) error = what;
    return b && b->m_F.Count() ? b : nullptr;
}

std::vector<const ON_Curve*> curvesIn(const Data& d)
{
    std::vector<const ON_Curve*> out;
    for (const Value& v : d)
        if (const auto* c = ON_Curve::Cast(geometryOf(v))) out.push_back(c);
    return out;
}

std::vector<const ON_Brep*> brepsIn(const Data& d, std::vector<std::shared_ptr<const ON_Brep>>& keep)
{
    std::vector<const ON_Brep*> out;
    for (const Value& v : d) {
        std::shared_ptr<const ON_Brep> k;
        if (const ON_Brep* b = brepOf(Data{v}, k); b && b->m_F.Count()) {
            out.push_back(b);
            if (k) keep.push_back(k);
        }
    }
    return out;
}

std::vector<ON_3dPoint> pointsIn(const Data& d)
{
    std::vector<ON_3dPoint> out;
    for (const Value& v : d) {
        if (const ON_3dPoint* p = v.asPoint()) out.push_back(*p);
        else if (const auto* po = ON_Point::Cast(geometryOf(v))) out.push_back(po->point);
        else if (const auto c = convert(v, Type::Point); c && c->asPoint()) out.push_back(*c->asPoint());
    }
    return out;
}

Data indexData(const std::vector<int>& list)
{
    Data d;
    for (int i : list) d.push_back(Value::integer(i));
    return d;
}

// ---- boxes

ON_3dPoint BoxShape::at(double u, double v, double w) const
{
    return plane.origin + (u * x) * plane.xaxis + (v * y) * plane.yaxis + (w * z) * plane.zaxis;
}

std::array<ON_3dPoint, 8> BoxShape::corners() const
{
    return {at(0, 0, 0), at(1, 0, 0), at(1, 1, 0), at(0, 1, 0), at(0, 0, 1), at(1, 0, 1), at(1, 1, 1), at(0, 1, 1)};
}

std::unique_ptr<ON_Brep> BoxShape::brep() const
{
    if (!(x > ON_ZERO_TOLERANCE && y > ON_ZERO_TOLERANCE && z > ON_ZERO_TOLERANCE)) return nullptr;
    const auto c = corners();
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c.data()));
}

BoxShape boxOnPlane(const ON_Plane& p, const ON_Interval& x, const ON_Interval& y, const ON_Interval& z)
{
    BoxShape b;
    b.plane = p;
    b.plane.origin = p.origin + x.Min() * p.xaxis + y.Min() * p.yaxis + z.Min() * p.zaxis;
    b.plane.UpdateEquation();
    b.x = std::abs(x.Length());
    b.y = std::abs(y.Length());
    b.z = std::abs(z.Length());
    return b;
}

bool boxOf(const ON_Geometry& g, BoxShape& out, bool& exact)
{
    exact = false;
    const ON_Brep* b = ON_Brep::Cast(&g);
    std::unique_ptr<ON_Brep> made;
    if (!b)
        if (const auto* e = ON_Extrusion::Cast(&g)) made.reset(e->BrepForm()), b = made.get();
    if (b && b->m_V.Count() == 8 && b->m_E.Count() == 12 && b->m_F.Count() == 6) {
        bool flat = true;
        for (int i = 0; i < 6 && flat; ++i) flat = b->m_F[i].IsPlanar(nullptr, 1e-7);
        const ON_BrepVertex& v0 = b->m_V[0];
        if (flat && v0.m_ei.Count() == 3) {
            ON_3dVector d[3];
            bool ok = true;
            for (int i = 0; i < 3 && ok; ++i) {
                const ON_BrepEdge& e = b->m_E[v0.m_ei[i]];
                const int other = e.m_vi[0] == 0 ? e.m_vi[1] : e.m_vi[0];
                d[i] = b->m_V[other].point - v0.point;
                ok = d[i].Length() > ON_ZERO_TOLERANCE;
            }
            for (int i = 0; i < 3 && ok; ++i) {
                const ON_3dVector p = ON_3dVector(d[i]).UnitVector(), q = ON_3dVector(d[(i + 1) % 3]).UnitVector();
                ok = std::abs(p * q) < 1e-7;
            }
            if (ok) {
                if (ON_CrossProduct(d[0], d[1]) * d[2] < 0) std::swap(d[0], d[1]);
                out.plane = ON_Plane(v0.point, d[0], d[1]);
                out.x = d[0].Length();
                out.y = d[1].Length();
                out.z = d[2].Length();
                exact = true;
                return true;
            }
        }
    }
    const ON_BoundingBox bb = g.BoundingBox();
    if (!bb.IsValid()) return false;
    out.plane = ON_Plane::World_xy;
    out.plane.origin = bb.m_min;
    out.plane.UpdateEquation();
    out.x = bb.m_max.x - bb.m_min.x;
    out.y = bb.m_max.y - bb.m_min.y;
    out.z = bb.m_max.z - bb.m_min.z;
    return true;
}

// ---- trims

std::vector<std::vector<ON_2dPoint>> trimPolygons(const ON_BrepFace& f, int n)
{
    std::vector<std::vector<ON_2dPoint>> loops;
    const ON_Brep* b = f.Brep();
    if (!b) return loops;
    for (int li = 0; li < f.m_li.Count(); ++li) {
        const ON_BrepLoop& L = b->m_L[f.m_li[li]];
        std::vector<ON_2dPoint> poly;
        for (int ti = 0; ti < L.m_ti.Count(); ++ti) {
            const ON_BrepTrim& T = b->m_T[L.m_ti[ti]];
            const ON_Interval d = T.Domain();
            const int count = std::max(n, 2 * T.SpanCount() * (T.Degree() + 1));
            for (int i = 0; i < count; ++i) {
                const ON_3dPoint q = T.PointAt(d.ParameterAt(double(i) / count));
                poly.push_back(ON_2dPoint(q.x, q.y));
            }
        }
        if (poly.size() >= 3) {
            if (L.m_type == ON_BrepLoop::outer) loops.insert(loops.begin(), std::move(poly));
            else loops.push_back(std::move(poly));
        }
    }
    if (loops.empty()) {
        // No loops (a bare surface): its whole domain.
        const ON_Interval du = f.Domain(0), dv = f.Domain(1);
        loops.push_back({ON_2dPoint(du[0], dv[0]), ON_2dPoint(du[1], dv[0]), ON_2dPoint(du[1], dv[1]), ON_2dPoint(du[0], dv[1])});
    }
    return loops;
}

bool insideTrims(const std::vector<std::vector<ON_2dPoint>>& loops, const ON_2dPoint& p)
{
    bool in = false;
    for (const auto& poly : loops)
        for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
            const ON_2dPoint& a = poly[i];
            const ON_2dPoint& b = poly[j];
            if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) in = !in;
        }
    return in;
}


ON_3dPoint pointInside(const ON_BrepFace& f)
{
    const auto loops = trimPolygons(f);
    const ON_Interval du = f.Domain(0), dv = f.Domain(1);
    if (insideTrims(loops, ON_2dPoint(du.Mid(), dv.Mid()))) return f.PointAt(du.Mid(), dv.Mid());
    for (int n = 4; n <= 64; n *= 2)
        for (int j = 1; j < n; ++j)
            for (int i = 1; i < n; ++i) {
                const double u = du.ParameterAt(double(i) / n), v = dv.ParameterAt(double(j) / n);
                if (insideTrims(loops, ON_2dPoint(u, v))) return f.PointAt(u, v);
            }
    return f.PointAt(du.Mid(), dv.Mid());
}

namespace {
// Card N-G1: whether a piece has some area: its faces' trim loops in (u, v), outer less holes, against the face's domain.
// A cut along a pulled curve that doubles back once left a piece of no area (a loop running out and straight back), which
// is no fragment, and whose display mesh ran away.
bool hasArea(const ON_Brep& piece)
{
    for (int fi = 0; fi < piece.m_F.Count(); ++fi) {
        const ON_BrepFace& f = piece.m_F[fi];
        double a = 0;
        for (const auto& poly : trimPolygons(f)) {
            double twice = 0;
            for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) twice += poly[j].x * poly[i].y - poly[i].x * poly[j].y;
            a += 0.5 * twice;  // outer counterclockwise, holes clockwise
        }
        const double domain = f.Domain(0).Length() * f.Domain(1).Length();
        if (std::abs(a) > 1e-9 * domain) return true;
    }
    return false;
}

// Card 77N: a run of (u, v) points on a face cut where it crosses a closed surface's seam.
std::vector<ON_Polyline> atSeams(const ON_BrepFace& f, ON_Polyline p)
{
    const int n = p.Count();
    for (int d = 0; d < 2; ++d) {
        if (!f.IsClosed(d)) continue;
        const ON_Interval dom = f.Domain(d);
        const double eps = 1e-9 * dom.Length();
        auto atEnd = [&](double x) { return x - dom.Min() <= eps || dom.Max() - x <= eps; };
        // A point on the seam is at either end: the one its neighbours are near.
        for (int k = 0; k < n; ++k) {
            if (!atEnd(p[k][d])) continue;
            int by = k - 1;
            if (by < 0)
                for (by = k + 1; by < n - 1 && atEnd(p[by][d]); ++by) {}
            if (by < n) p[k][d] = p[by][d] < dom.Mid() ? dom.Min() : dom.Max();
        }
    }
    std::vector<ON_Polyline> out(1);
    for (int k = 0; k < n; ++k) {
        if (k > 0)
            for (int d = 0; d < 2; ++d) {
                const ON_Interval dom = f.Domain(d);
                const double jump = p[k][d] - p[k - 1][d];
                if (!f.IsClosed(d) || std::abs(jump) <= 0.5 * dom.Length()) continue;
                const double leave = jump < 0 ? dom.Max() : dom.Min(), enter = jump < 0 ? dom.Min() : dom.Max();
                const double run = jump + (jump < 0 ? dom.Length() : -dom.Length());
                const double t = std::abs(run) > 1e-300 ? std::clamp((leave - p[k - 1][d]) / run, 0.0, 1.0) : 0;
                ON_3dPoint q(0, 0, 0);
                q[1 - d] = p[k - 1][1 - d] + t * (p[k][1 - d] - p[k - 1][1 - d]);
                q[d] = leave;
                if (!out.back().Count() || (*out.back().Last()).DistanceTo(q) > 1e-12) out.back().Append(q);
                q[d] = enter;
                out.emplace_back();
                out.back().Append(q);
                break;
            }
        if (!out.back().Count() || (*out.back().Last()).DistanceTo(p[k]) > 1e-12) out.back().Append(p[k]);
    }
    return out;
}
}  // namespace

std::vector<std::unique_ptr<ON_Brep>> splitWithCurves(const ON_Brep& b, const std::vector<const ON_Curve*>& curves, double tol,
                                                      bool pullAll, bool& cut, std::string& warning, ON_3dPoint keepNear,
                                                      int* offCurves, double* offBy)
{
    cut = false;
    if (offCurves) *offCurves = 0;
    if (offBy) *offBy = 0;
    std::vector<FaceCut> cuts;
    // Card N-G1: a Map to Surface curve (its points moved onto the surface, its straight sides cutting under the bulge) is
    // on the surface when every sample lies within 1% of the surface's size (as well as within 1% of its own).
    const double surfaceNear = 0.01 * b.BoundingBox().Diagonal().Length();
    for (const ON_Curve* c : curves) {
        if (dn::interrupted()) return {};  // card N-G1: the node's limits (time, memory, Stop) hold in here too
        // Samples along the curve, each pulled to the nearest point of the nearest face. Card N-G1: at most 4,096 (a curve
        // of thousands of spans made a quarter of a million nearest-point searches for one cell).
        const int n = std::min(4096, std::max(64, c->SpanCount() * 16));
        struct Pulled {
            int face;
            double u, v;
            bool on;  // the curve touches the polysurface here (else this is only its nearest point)
        };
        std::vector<Pulled> ps;
        std::vector<double> dist;
        for (int i = 0; i <= n; ++i) {
            if ((i & 31) == 0 && dn::interrupted()) return {};
            const ON_3dPoint p = c->PointAt(c->Domain().ParameterAt(double(i) / n));
            Pulled best{-1, 0, 0, false};
            double bestD = ON_DBL_MAX;
            for (int fi = 0; fi < b.m_F.Count(); ++fi) {
                double u, v;
                const double d = nearestOnSurface(b.m_F[fi], p, u, v);
                if (d < bestD) bestD = d, best = {fi, u, v, false};
            }
            best.on = pullAll || bestD <= 10 * tol;
            if (best.face >= 0) ps.push_back(best), dist.push_back(bestD);
        }
        // Card N-D (docs/commands/node_editor_gh.md): a curve made on the surface but not exactly in it (a polygon through
        // points on a curved surface: its straight sides cut under the bulge) lies on it as a whole: pulled onto it whole,
        // else only the bits near its corners would count and a closed cell would cut no hole.
        if (!pullAll && !ps.empty()) {
            const double near = std::max({10 * tol, 0.01 * c->BoundingBox().Diagonal().Length(), surfaceNear});
            if (*std::max_element(dist.begin(), dist.end()) <= near)
                for (Pulled& q : ps) q.on = true;
        }
        // Card N-G1: a closed curve not on it all the way round cuts no hole (only its bits on it count): said by the node.
        if (!ps.empty() && c->IsClosed() && !std::all_of(ps.begin(), ps.end(), [](const Pulled& q) { return q.on; })) {
            if (offCurves) ++*offCurves;
            if (offBy) *offBy = std::max(*offBy, *std::max_element(dist.begin(), dist.end()));
        }
        // Runs of samples on the polysurface, each taking the one sample off it at either end (pulled to the edge) so the
        // cut reaches the edge; a run on one face is one cut, and where the face changes, each side takes the
        // neighbour's point pulled onto its own face.
        size_t i = 0;
        while (i < ps.size()) {
            if (!ps[i].on) {
                ++i;
                continue;
            }
            const int face = ps[i].face;
            size_t j = i;
            while (j + 1 < ps.size() && ps[j + 1].on && ps[j + 1].face == face) ++j;
            ON_Polyline uv;
            const ON_BrepFace& f = b.m_F[face];
            auto add = [&](double u, double v) {
                // No repeated points (samples pulled onto the same edge point).
                if (uv.Count() && uv[uv.Count() - 1].DistanceTo(ON_3dPoint(u, v, 0)) <= 1e-12) return;
                uv.Append(ON_3dPoint(u, v, 0));
            };
            auto addPulled = [&](const Pulled& q) {
                double u = q.u, v = q.v;
                if (q.face != face) nearestOnSurface(f, b.m_F[q.face].PointAt(q.u, q.v), u, v);
                add(u, v);
            };
            if (i > 0) addPulled(ps[i - 1]);
            for (size_t k = i; k <= j; ++k) add(ps[k].u, ps[k].v);
            if (j + 1 < ps.size()) addPulled(ps[j + 1]);
            // Card 77N: across the seam of a closed surface (a sphere's, a cylinder's) the parameter jumps from one end to
            // the other: one cut up to the seam and another from it, not one right across the surface (a patch holding a
            // sphere's pole or on its seam was not cut out).
            for (ON_Polyline& part : atSeams(f, uv)) {
                if (part.Count() < 2) continue;
                ON_Polyline on;
                for (int k = 0; k < part.Count(); ++k) on.Append(f.PointAt(part[k].x, part[k].y));
                FaceCut fc;
                fc.faceA = face;
                fc.curve = std::make_unique<ON_PolylineCurve>(on);
                fc.uvA = std::make_unique<ON_PolylineCurve>(part);
                cuts.push_back(std::move(fc));
            }
            i = j + 1;
        }
    }
    std::vector<std::unique_ptr<ON_Brep>> out;
    if (dn::interrupted()) return out;
    BrepPieces pieces = splitAlong(b, cuts, tol, true);  // curves a user gives: broken where they touch the border too
    if (dn::interrupted()) return out;
    warning = pieces.warning;
    if (!pieces.whole || pieces.regions <= 1) {
        out.push_back(std::make_unique<ON_Brep>(b));
        return out;
    }
    cut = true;
    if (keepNear.IsValid()) {
        const int r = regionAt(pieces, -1, keepNear);
        if (r >= 0)
            if (auto piece = regionBrep(pieces, r)) out.push_back(std::move(piece));
        return out;
    }
    for (int r = 0; r < pieces.regions; ++r)
        if (auto piece = regionBrep(pieces, r); piece && hasArea(*piece)) out.push_back(std::move(piece));
    return out;
}

}  // namespace dn::nodes::kindlib::srfx

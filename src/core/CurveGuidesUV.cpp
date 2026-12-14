// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 19, curve_guides_uv card (docs/commands/curve_guides_uv.md).
#include "core/CurveGuidesUV.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

#include "core/CrvOnSrf.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/SurfaceTools.h"

namespace dn {

// ---------------------------------------------------------------- guides

std::string guidesText(const std::vector<ON_Line>& guides)
{
    std::string out;
    char buf[256];
    for (const ON_Line& g : guides) {
        const ON_3dVector d = g.to - g.from;
        std::snprintf(buf, sizeof buf, "%.17g,%.17g,%.17g,%.17g,%.17g,%.17g", g.from.x, g.from.y, g.from.z, d.x, d.y, d.z);
        if (!out.empty()) out += ';';
        out += buf;
    }
    return out;
}

std::vector<ON_Line> readGuides(const std::string& text)
{
    std::vector<ON_Line> out;
    std::stringstream all(text);
    std::string item;
    while (std::getline(all, item, ';')) {
        double v[6];
        if (std::sscanf(item.c_str(), "%lf,%lf,%lf,%lf,%lf,%lf", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) != 6) continue;
        bool finite = true;
        for (double x : v) finite = finite && std::isfinite(x);
        const ON_3dVector d(v[3], v[4], v[5]);
        if (!finite || d.Length() <= 0) continue;
        const ON_3dPoint p(v[0], v[1], v[2]);
        out.emplace_back(p, p + d);
    }
    return out;
}

namespace {

ON_3dVector unitDir(const ON_Line& g)
{
    ON_3dVector d = g.to - g.from;
    d.Unitize();
    return d;
}

}  // namespace

std::vector<std::vector<ON_3dPoint>> guidePolylines(const ON_Line& guide, double reach)
{
    const ON_3dVector d = unitDir(guide);
    if (d.IsZero()) return {};
    return {{guide.from - reach * d, guide.from, guide.from + reach * d}};
}

std::vector<std::unique_ptr<ON_Curve>> guideSnapCurves(const Document& doc)
{
    std::vector<std::unique_ptr<ON_Curve>> out;
    if (doc.guides().empty()) return out;
    ON_BoundingBox box;
    for (const Object& o : doc.objects())
        if (o.geometry && doc.isVisible(o)) box.Union(o.geometry->BoundingBox());
    double size = box.IsValid() ? box.Diagonal().Length() + ON_3dVector(box.Center()).Length() : 0;
    const double reach = 100 * std::max(size, 1000.0);
    for (const ON_Line& g : doc.guides()) {
        const ON_3dVector d = unitDir(g);
        if (d.IsZero()) continue;
        const ON_3dPoint base = g.from;
        out.push_back(std::make_unique<ON_LineCurve>(base - (reach + ON_3dVector(base).Length()) * d,
                                                     base + (reach + ON_3dVector(base).Length()) * d));
    }
    return out;
}

int nearestGuide(const std::vector<ON_Line>& guides, const std::optional<ON_Line>& ray, const ON_3dPoint& p,
                 double* distance, ON_3dPoint* at)
{
    int best = -1;
    double bestD = ON_DBL_MAX;
    ON_3dPoint bestAt = ON_3dPoint::UnsetPoint;
    for (size_t i = 0; i < guides.size(); ++i) {
        const ON_3dVector d = unitDir(guides[i]);
        if (d.IsZero()) continue;
        ON_3dPoint onGuide;
        double dist;
        if (ray && ray->Length() > 0) {
            // The two infinite lines' nearest points.
            ON_3dVector r = ray->to - ray->from;
            r.Unitize();
            const ON_3dVector w = guides[i].from - ray->from;
            const double b = d * r, dd = w * d, e = w * r;
            const double den = 1 - b * b;
            double s = 0;  // along the guide
            if (den > 1e-12) s = (b * e - dd) / den;
            else s = -dd;  // parallel: any point; the foot of the ray's start
            onGuide = guides[i].from + s * d;
            const ON_3dPoint onRay = ray->from + ((onGuide - ray->from) * r) * r;
            dist = onGuide.DistanceTo(onRay);
        } else {
            onGuide = guides[i].from + ((p - guides[i].from) * d) * d;
            dist = onGuide.DistanceTo(p);
        }
        if (dist < bestD) bestD = dist, best = int(i), bestAt = onGuide;
    }
    if (distance) *distance = bestD;
    if (at) *at = bestAt;
    return best;
}

// ---------------------------------------------------------------- CreateUVCrv, ApplyCrv

namespace {

// A 2D curve (a trim's) as a 3D one in the XY plane, moved along x by `shift`.
std::unique_ptr<ON_Curve> flat3d(const ON_Curve& c2, double shift)
{
    std::unique_ptr<ON_Curve> c(c2.DuplicateCurve());
    if (!c) return nullptr;
    if (c->Dimension() != 3 && !c->ChangeDimension(3)) {
        auto nc = std::make_unique<ON_NurbsCurve>();
        if (!c2.GetNurbForm(*nc) || !nc->ChangeDimension(3)) return nullptr;
        c = std::move(nc);
    }
    if (shift != 0) c->Translate(ON_3dVector(shift, 0, 0));
    return c;
}

bool onRectangleSide(const ON_BrepTrim& t)
{
    return t.m_iso == ON_Surface::W_iso || t.m_iso == ON_Surface::E_iso || t.m_iso == ON_Surface::S_iso ||
           t.m_iso == ON_Surface::N_iso;
}

}  // namespace

std::vector<std::unique_ptr<ON_Curve>> uvCurves(const ON_BrepFace& face, double shift)
{
    std::vector<std::unique_ptr<ON_Curve>> out;
    const ON_Surface* s = face.SurfaceOf();
    const ON_Brep* b = face.Brep();
    if (!s || !b) return out;
    const ON_Interval U = s->Domain(0), V = s->Domain(1);
    ON_Polyline rect;
    rect.Append(ON_3dPoint(U.Min() + shift, V.Min(), 0));
    rect.Append(ON_3dPoint(U.Max() + shift, V.Min(), 0));
    rect.Append(ON_3dPoint(U.Max() + shift, V.Max(), 0));
    rect.Append(ON_3dPoint(U.Min() + shift, V.Max(), 0));
    rect.Append(rect[0]);
    out.push_back(std::make_unique<ON_PolylineCurve>(rect));
    for (int li = 0; li < face.LoopCount(); ++li) {
        const ON_BrepLoop* loop = face.Loop(li);
        if (!loop || loop->m_ti.Count() == 0) continue;
        bool allSides = true;
        for (int k = 0; k < loop->m_ti.Count(); ++k) allSides = allSides && onRectangleSide(b->m_T[loop->m_ti[k]]);
        if (allSides) continue;  // the rectangle itself
        auto pc = std::make_unique<ON_PolyCurve>();
        for (int k = 0; k < loop->m_ti.Count(); ++k) {
            const ON_BrepTrim& t = b->m_T[loop->m_ti[k]];
            auto piece = flat3d(t, shift);
            if (!piece) continue;
            if (pc->Count() > 0) {
                // Close tiny gaps between trims (they meet within the 2D tolerance).
                const ON_3dPoint end = pc->PointAtEnd();
                if (end.DistanceTo(piece->PointAtStart()) > 0) piece->SetStartPoint(end);
            }
            pc->AppendAndMatch(piece.release());
        }
        if (pc->Count() == 0) continue;
        if (!pc->IsClosed()) pc->SetEndPoint(pc->PointAtStart());
        out.push_back(std::move(pc));
    }
    return out;
}

namespace {

// The curve's parameters where it turns sharply (not G1), with its ends.
std::vector<double> smoothBreaks(const ON_Curve& c)
{
    const ON_Interval d = c.Domain();
    std::vector<double> out{d.Min()};
    double t = d.Min();
    while (true) {
        double next = 0;
        if (!c.GetNextDiscontinuity(ON::continuity::G1_locus_continuous, t, d.Max(), &next)) break;
        if (!(next > t)) break;
        if (next >= d.Max()) break;
        out.push_back(next);
        t = next;
    }
    out.push_back(d.Max());
    return out;
}

// The span ends of the curve within (a, b), with a and b.
std::vector<double> spanBreaks(const ON_Curve& c, double a, double b)
{
    std::vector<double> out{a};
    const int n = c.SpanCount();
    if (n > 0) {
        std::vector<double> sv(size_t(n) + 1);
        if (c.GetSpanVector(sv.data()))
            for (double k : sv)
                if (k > a + 1e-12 * (1 + std::abs(a)) && k < b - 1e-12 * (1 + std::abs(b))) out.push_back(k);
    }
    // At least a few breaks so the fit follows the curve's shape (a line has one span).
    if (out.size() < 4) {
        std::vector<double> more;
        for (size_t i = 0; i < out.size(); ++i) {
            const double x = out[i], y = i + 1 < out.size() ? out[i + 1] : b;
            more.push_back(x);
            for (int j = 1; j < 4; ++j) more.push_back(x + (y - x) * j / 4);
        }
        out = more;
    }
    out.push_back(b);
    return out;
}

}  // namespace

Applied applyCurve(const ON_Curve& c, const ON_Surface& s, double tol)
{
    Applied out;
    const ON_Interval U = s.Domain(0), V = s.Domain(1);
    const double eu = 1e-9 * (1 + U.Length()), ev = 1e-9 * (1 + V.Length());
    auto inside = [&](double t) {
        const ON_3dPoint p = c.PointAt(t);
        return p.x >= U.Min() - eu && p.x <= U.Max() + eu && p.y >= V.Min() - ev && p.y <= V.Max() + ev;
    };
    const ON_Interval dom = c.Domain();
    // The stretches inside the rectangle: sampled, then each crossing found by halving.
    const int n = std::max(256, 32 * std::max(1, c.SpanCount()));
    std::vector<std::pair<double, double>> runs;
    double prevT = dom.Min();
    bool prevIn = inside(prevT);
    double runStart = prevIn ? prevT : 0;
    auto crossing = [&](double a, double b, bool aIn) {
        for (int i = 0; i < 60; ++i) {
            const double m = 0.5 * (a + b);
            (inside(m) == aIn ? a : b) = m;
        }
        return aIn ? a : b;
    };
    for (int i = 1; i <= n; ++i) {
        const double t = dom.ParameterAt(double(i) / n);
        const bool in = inside(t);
        if (in != prevIn) {
            const double x = crossing(prevT, t, prevIn);
            if (prevIn) runs.emplace_back(runStart, x);
            else runStart = x;
            out.clipped = true;
        }
        prevT = t, prevIn = in;
    }
    if (prevIn) runs.emplace_back(runStart, dom.Max());
    if (runs.empty()) {
        out.why = "The curve lies outside the surface's parameters (x from " + std::to_string(U.Min()) + " to " +
                  std::to_string(U.Max()) + ", y from " + std::to_string(V.Min()) + " to " + std::to_string(V.Max()) + ").";
        return out;
    }
    const std::vector<double> kinks = smoothBreaks(c);
    const bool wholeClosed = !out.clipped && c.IsClosed();
    UvPath path = [&](double t, ON_2dPoint& uv) {
        const ON_3dPoint p = c.PointAt(t);
        uv.x = std::clamp(p.x, U.Min(), U.Max());
        uv.y = std::clamp(p.y, V.Min(), V.Max());
        return true;
    };
    for (const auto& [a, b] : runs) {
        if (!(b - a > 1e-12 * (1 + dom.Length()))) continue;
        // Smooth pieces between the kinks inside this run.
        std::vector<double> cuts{a};
        for (double k : kinks)
            if (k > a && k < b) cuts.push_back(k);
        cuts.push_back(b);
        const bool smoothClosed = wholeClosed && cuts.size() == 2;
        auto joined = std::make_unique<ON_PolyCurve>();
        for (size_t i = 0; i + 1 < cuts.size(); ++i) {
            auto piece = fitCurveOnSurface(s, path, spanBreaks(c, cuts[i], cuts[i + 1]), smoothClosed, tol);
            if (!piece) continue;
            if (joined->Count() > 0) piece->SetStartPoint(joined->PointAtEnd());
            joined->AppendAndMatch(piece.release());
        }
        if (joined->Count() == 0) continue;
        if (joined->Count() == 1) out.curves.emplace_back(joined->HarvestSegment(0));
        else out.curves.push_back(std::move(joined));
    }
    if (out.curves.empty()) out.why = "The curve could not be fitted on the surface.";
    return out;
}

// ---------------------------------------------------------------- ApplyMesh, ApplyMeshUVN

namespace {

std::unique_ptr<ON_Mesh> meshWith(const ON_Mesh& m, const std::vector<ON_3dPoint>& pts, const std::vector<bool>& ok,
                                  int* dropped)
{
    auto out = std::make_unique<ON_Mesh>();
    out->m_dV.SetCapacity(int(pts.size()));
    for (const ON_3dPoint& p : pts) out->m_dV.Append(p);
    out->UpdateSinglePrecisionVertices();
    int lost = 0;
    for (int i = 0; i < m.m_F.Count(); ++i) {
        const ON_MeshFace& f = m.m_F[i];
        if (!ok[size_t(f.vi[0])] || !ok[size_t(f.vi[1])] || !ok[size_t(f.vi[2])] || !ok[size_t(f.vi[3])]) {
            ++lost;
            continue;
        }
        out->m_F.Append(f);
    }
    if (dropped) *dropped = lost;
    if (out->m_F.Count() == 0) return nullptr;
    out->CullUnusedVertices();
    out->ComputeVertexNormals();
    out->Compact();
    return out;
}

}  // namespace

std::unique_ptr<ON_Mesh> applyMesh(const ON_Mesh& m, const ON_Surface& s, int* dropped)
{
    const ON_Interval U = s.Domain(0), V = s.Domain(1);
    const double eu = 1e-9 * (1 + U.Length()), ev = 1e-9 * (1 + V.Length());
    const int n = m.VertexCount();
    std::vector<ON_3dPoint> pts(static_cast<size_t>(n));
    std::vector<bool> ok(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        const ON_3dPoint p = m.Vertex(i);
        ok[size_t(i)] = p.x >= U.Min() - eu && p.x <= U.Max() + eu && p.y >= V.Min() - ev && p.y <= V.Max() + ev;
        pts[size_t(i)] = s.PointAt(std::clamp(p.x, U.Min(), U.Max()), std::clamp(p.y, V.Min(), V.Max()));
    }
    return meshWith(m, pts, ok, dropped);
}

std::unique_ptr<ON_Mesh> applyMeshUVN(const ON_Mesh& m, const ON_Surface& s, bool height, bool flipped, std::string* why)
{
    const ON_BoundingBox box = m.BoundingBox();
    const double w = box.m_max.x - box.m_min.x, d = box.m_max.y - box.m_min.y;
    if (!box.IsValid() || !(w > 0) || !(d > 0)) {
        if (why) *why = "The mesh has no width or depth in the XY plane.";
        return nullptr;
    }
    const ON_Interval U = s.Domain(0), V = s.Domain(1);
    const int n = m.VertexCount();
    std::vector<ON_3dPoint> pts(static_cast<size_t>(n));
    std::vector<bool> ok(static_cast<size_t>(n), true);
    for (int i = 0; i < n; ++i) {
        const ON_3dPoint p = m.Vertex(i);
        const double u = U.ParameterAt((p.x - box.m_min.x) / w), v = V.ParameterAt((p.y - box.m_min.y) / d);
        ON_3dPoint q = s.PointAt(u, v);
        if (height && p.z != 0) {
            ON_3dVector nrm = s.NormalAt(u, v);
            if (flipped) nrm.Reverse();
            if (nrm.Unitize()) q += p.z * nrm;
        }
        pts[size_t(i)] = q;
    }
    auto out = meshWith(m, pts, ok, nullptr);
    if (!out && why) *why = "The mesh has no faces.";
    return out;
}

// ---------------------------------------------------------------- MoveExtractedIsocurve

std::optional<IsoSource> findIsoSource(const Document& doc, const ON_Curve& c, double tol)
{
    const ON_BoundingBox cb = c.BoundingBox();
    constexpr int kSamples = 9;
    std::vector<ON_3dPoint> pts;
    for (int i = 0; i < kSamples; ++i) pts.push_back(c.PointAt(c.Domain().ParameterAt(double(i) / (kSamples - 1))));
    std::optional<IsoSource> best;
    double bestSpread = ON_DBL_MAX;
    for (const Object& o : doc.objects()) {
        const auto* b = ON_Brep::Cast(o.geometry.get());
        if (!b || !doc.isVisible(o)) continue;
        for (int fi = 0; fi < b->m_F.Count(); ++fi) {
            const ON_BrepFace& f = b->m_F[fi];
            const ON_Surface* s = f.SurfaceOf();
            if (!s) continue;
            ON_BoundingBox fb = f.BoundingBox();
            fb.m_min -= ON_3dVector(tol, tol, tol) * 10, fb.m_max += ON_3dVector(tol, tol, tol) * 10;
            if (!fb.Includes(cb)) continue;
            double umin = ON_DBL_MAX, umax = -ON_DBL_MAX, vmin = ON_DBL_MAX, vmax = -ON_DBL_MAX;
            bool on = true;
            for (const ON_3dPoint& p : pts) {
                double u = 0, v = 0;
                if (nearestOnSurface(*s, p, u, v) > tol) {
                    on = false;
                    break;
                }
                umin = std::min(umin, u), umax = std::max(umax, u), vmin = std::min(vmin, v), vmax = std::max(vmax, v);
            }
            if (!on) continue;
            const double ru = s->Domain(0).Length(), rv = s->Domain(1).Length();
            const double su = (umax - umin) / ru, sv = (vmax - vmin) / rv;
            const double limit = 1e-5;
            // Constant u: the line runs along v (dir 0); constant v: along u (dir 1). The narrower spread wins.
            if (su <= limit && su <= sv && su < bestSpread) {
                bestSpread = su;
                best = IsoSource{o.id, fi, IsoLine{0, 0.5 * (umin + umax)}};
            } else if (sv <= limit && sv < bestSpread) {
                bestSpread = sv;
                best = IsoSource{o.id, fi, IsoLine{1, 0.5 * (vmin + vmax)}};
            }
        }
    }
    return best;
}

std::unique_ptr<ON_Curve> isoCurveThrough(const ON_BrepFace& face, int dir, const ON_3dPoint& near, double* value)
{
    const ON_Surface* s = face.SurfaceOf();
    if (!s || !near.IsValid()) return nullptr;
    double u = 0, v = 0;
    nearestOnSurface(*s, near, u, v);
    const IsoLine line{dir, dir == 0 ? u : v};
    if (value) *value = line.value;
    auto pieces = isoCurves(face, line);
    std::unique_ptr<ON_Curve> best;
    double bestD = ON_DBL_MAX;
    for (auto& p : pieces) {
        const double t = closestParameter(*p, near);
        const double d = p->PointAt(t).DistanceTo(near);
        if (d < bestD) bestD = d, best = std::move(p);
    }
    return best;
}

// ---------------------------------------------------------------- HandleCurve

std::unique_ptr<ON_NurbsCurve> handleCurve(const std::vector<HandleAnchor>& anchors, bool closed)
{
    const int n = int(anchors.size());
    if (n < (closed ? 3 : 2)) return nullptr;
    const int spans = closed ? n : n - 1;
    auto at = [&](int i) -> const HandleAnchor& { return anchors[size_t((i % n + n) % n)]; };
    auto outOf = [&](int i) -> ON_3dPoint {
        const HandleAnchor& a = at(i);
        if (a.handle && a.handle->DistanceTo(a.anchor) > 0) return *a.handle;
        if (!closed && i == n - 1) return a.anchor + (a.anchor - at(i - 1).anchor) / 3;  // not used
        return a.anchor + (at(i + 1).anchor - a.anchor) / 3;
    };
    auto inOf = [&](int i) -> ON_3dPoint {
        const HandleAnchor& a = at(i);
        if (a.handle && a.handle->DistanceTo(a.anchor) > 0) return a.anchor + (a.anchor - *a.handle);
        return a.anchor + (at(i - 1).anchor - a.anchor) / 3;
    };
    const int cvs = 3 * spans + 1;
    auto c = std::make_unique<ON_NurbsCurve>(3, false, 4, cvs);
    int k = 0;
    for (int i = 0; i < spans; ++i) {
        c->SetCV(k++, at(i).anchor);
        c->SetCV(k++, outOf(i));
        c->SetCV(k++, inOf(i + 1));
    }
    c->SetCV(k, at(spans).anchor);
    // Knots: triple at every anchor, spaced by the anchors' distances.
    double t = 0;
    int ki = 0;
    for (int j = 0; j < 3; ++j) c->SetKnot(ki++, t);
    for (int i = 0; i < spans; ++i) {
        t += std::max(at(i).anchor.DistanceTo(at(i + 1).anchor), 1e-9);
        for (int j = 0; j < 3; ++j) c->SetKnot(ki++, t);
    }
    if (!c->IsValid()) return nullptr;
    return c;
}

bool isBezierSpans(const ON_NurbsCurve& c)
{
    if (c.Degree() != 3 || c.IsRational() || !c.IsClamped(2)) return false;
    for (int i = 3; i + 3 < c.KnotCount(); i += 3)  // the inner groups (the first and last are the clamped ends)
        if (c.Knot(i) != c.Knot(i + 1) || c.Knot(i + 1) != c.Knot(i + 2)) return false;
    return (c.CVCount() - 1) % 3 == 0;
}

std::unique_ptr<ON_NurbsCurve> bezierSpans(const ON_Curve& curve, std::string* why)
{
    auto c = std::make_unique<ON_NurbsCurve>();
    if (!curve.GetNurbForm(*c)) {
        if (why) *why = "The curve has no NURBS form.";
        return nullptr;
    }
    if (c->IsRational()) {
        // Weights all the same: not really rational.
        bool same = true;
        for (int i = 1; i < c->CVCount(); ++i) same = same && std::abs(c->Weight(i) - c->Weight(0)) <= 1e-12;
        if (!same || !c->MakeNonRational()) {
            if (why) *why = "A rational curve (an arc, a circle) has no exact Bézier handles; Rebuild it first.";
            return nullptr;
        }
    }
    if (c->Degree() > 3) {
        if (why) *why = "A curve of degree above 3 has no exact Bézier handles; Rebuild it to degree 3 first.";
        return nullptr;
    }
    if (c->Degree() < 3 && !c->IncreaseDegree(3)) {
        if (why) *why = "The curve's degree could not be raised to 3.";
        return nullptr;
    }
    if (!c->IsClamped(2)) c->ClampEnd(2);
    // Every inner knot to multiplicity 3.
    std::vector<double> inner;
    for (int i = 3; i < c->KnotCount() - 3; ++i)
        if (inner.empty() || c->Knot(i) > inner.back()) inner.push_back(c->Knot(i));
    for (double k : inner)
        if (k > c->Domain().Min() && k < c->Domain().Max()) c->InsertKnot(k, 3);
    if (!isBezierSpans(*c)) {
        if (why) *why = "The curve could not be made of Bézier spans.";
        return nullptr;
    }
    return c;
}

std::vector<ON_3dPoint> anchorsOf(const ON_NurbsCurve& c)
{
    std::vector<ON_3dPoint> out;
    const int n = c.CVCount();
    const bool closed = c.IsClosed();
    for (int i = 0; i < n; i += 3) {
        if (closed && i == n - 1) break;
        ON_3dPoint p;
        c.GetCV(i, p);
        out.push_back(p);
    }
    return out;
}

bool setHandle(ON_NurbsCurve& c, int k, const ON_3dPoint& tip, bool symmetric)
{
    const int n = c.CVCount();
    const bool closed = c.IsClosed();
    const int anchors = closed ? (n - 1) / 3 : (n - 1) / 3 + 1;
    if (k < 0 || k >= anchors) return false;
    const int ai = 3 * k;
    ON_3dPoint P;
    c.GetCV(ai, P);
    ON_3dVector dir = tip - P;
    const double len = dir.Length();
    if (!(len > 0) || !dir.Unitize()) return false;
    int outI = ai + 1 < n ? ai + 1 : -1;
    int inI = ai - 1 >= 0 ? ai - 1 : -1;
    if (closed && ai == 0) inI = n - 2;
    if (outI >= 0) c.SetCV(outI, tip);
    if (inI >= 0) {
        ON_3dPoint in;
        c.GetCV(inI, in);
        double inLen = symmetric || outI < 0 ? len : in.DistanceTo(P);
        if (!(inLen > 0)) inLen = len;
        c.SetCV(inI, P - inLen * dir);
    }
    return true;
}

std::vector<std::vector<ON_3dPoint>> handleLines(const ON_NurbsCurve& c)
{
    std::vector<std::vector<ON_3dPoint>> out;
    const int n = c.CVCount();
    const bool closed = c.IsClosed();
    auto cv = [&](int i) {
        ON_3dPoint p;
        c.GetCV(i, p);
        return p;
    };
    for (int ai = 0; ai < n; ai += 3) {
        if (closed && ai == n - 1) break;
        std::vector<ON_3dPoint> line;
        int inI = ai - 1;
        if (closed && ai == 0) inI = n - 2;
        if (inI >= 0) line.push_back(cv(inI));
        line.push_back(cv(ai));
        if (ai + 1 < n) line.push_back(cv(ai + 1));
        if (line.size() >= 2) out.push_back(line);
    }
    return out;
}

// ---------------------------------------------------------------- ExtractLineTypeSegments

Dashes linetypeDashes(const ON_Curve& c, const ON_Linetype& lt, double scale, size_t limit)
{
    Dashes out;
    struct Seg {
        double length;
        bool line;
    };
    std::vector<Seg> pattern;
    bool anySpace = false;
    double total = 0;
    for (int i = 0; i < lt.SegmentCount(); ++i) {
        const ON_LinetypeSegment s = lt.Segment(i);
        const bool line = s.m_seg_type == ON_LinetypeSegment::eSegType::stLine;
        const double len = std::abs(s.m_length) * scale;
        if (!std::isfinite(len)) return out;
        anySpace = anySpace || (!line && len > 0);
        total += len;
        pattern.push_back({len, line});
    }
    if (!anySpace || !(total > 0) || !(scale > 0)) return out;
    const double length = arcLength(c, c.Domain().Min(), c.Domain().Max());
    if (!(length > 0)) return out;
    auto paramAt = [&](double s) { return parametersAtLengths(c, {std::min(s, length)}).front(); };
    double pos = 0;
    size_t i = 0;
    while (pos < length && out.curves.size() + out.dots.size() < limit) {
        const Seg& s = pattern[i % pattern.size()];
        ++i;
        if (s.line) {
            if (s.length <= 0) {
                out.dots.push_back(c.PointAt(paramAt(pos)));
            } else {
                const double end = std::min(pos + s.length, length);
                if (end > pos) {
                    const double t0 = paramAt(pos), t1 = paramAt(end);
                    if (t1 > t0) {
                        std::unique_ptr<ON_Curve> piece(c.DuplicateCurve());
                        if (piece && piece->Trim(ON_Interval(t0, t1))) out.curves.push_back(std::move(piece));
                    }
                }
            }
        }
        pos += s.length;
        if (i > 10 * limit) break;
    }
    return out;
}

}  // namespace dn

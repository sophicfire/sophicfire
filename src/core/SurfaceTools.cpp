// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SurfaceTools.h"

#include "core/SplitBrep.h"

#include <algorithm>
#include <cmath>
#include <map>

#include "core/CurveMath.h"
#include "core/Interrupt.h"
#include "core/CurveTools.h"
#include "core/Meshing.h"
#include "core/Rebuild.h"

namespace dn {

// Merges vertices that lie on each other, then edges between the same two vertices along the same
// path, so neighbouring faces share their edges (openNURBS extrudes each edge into its own face).
void weld(ON_Brep& b, double tol)
{
    for (int i = 0; i < b.m_V.Count(); ++i)
        for (int j = i + 1; j < b.m_V.Count(); ++j) {
            if (b.m_V[i].m_vertex_index < 0 || b.m_V[j].m_vertex_index < 0) continue;
            if (b.m_V[i].point.DistanceTo(b.m_V[j].point) <= tol) b.CombineCoincidentVertices(b.m_V[i], b.m_V[j]);
        }
    // An edge whose two ends are now one vertex must have a closed curve: a fitted curve can end a hair short of its
    // start (a moved fillet's circle; markup 20261111-234600), which openNURBS takes for an invalid edge.
    for (int i = 0; i < b.m_E.Count(); ++i) {
        ON_BrepEdge& e = b.m_E[i];
        if (e.m_edge_index < 0 || e.m_vi[0] != e.m_vi[1] || e.IsClosed() || e.m_c3i < 0) continue;
        ON_Curve* c = b.m_C3[e.m_c3i];
        if (!c || e.ProxyCurveDomain() != c->Domain() || c->PointAtStart().DistanceTo(c->PointAtEnd()) > tol) continue;
        const ON_3dPoint start = c->PointAtStart(), end = c->PointAtEnd();
        if (c->SetEndPoint(0.5 * (start + end)) && c->SetStartPoint(0.5 * (start + end))) e.SetProxyCurve(c);
    }
    for (int i = 0; i < b.m_E.Count(); ++i)
        for (int j = i + 1; j < b.m_E.Count(); ++j) {
            ON_BrepEdge& a = b.m_E[i];
            ON_BrepEdge& c = b.m_E[j];
            if (a.m_edge_index < 0 || c.m_edge_index < 0) continue;
            bool same = (a.m_vi[0] == c.m_vi[0] && a.m_vi[1] == c.m_vi[1]);
            bool flipped = (a.m_vi[0] == c.m_vi[1] && a.m_vi[1] == c.m_vi[0]);
            if (!same && !flipped) continue;
            if (a.m_vi[0] == a.m_vi[1]) {
                // A closed edge (a circle): its ends say nothing about direction, so compare a point a
                // quarter of the way along (the middle would match either way round a circle).
                // (By where it lies on the other, not by the other's own quarter point: two curves of one circle can
                // run on different parameters.)
                const ON_3dPoint q = a.PointAt(a.Domain().ParameterAt(0.25));
                if (c.PointAt(closestParameter(c, q)).DistanceTo(q) > tol) continue;
                const double t = c.Domain().NormalizedParameterAt(closestParameter(c, q));
                const ON_3dVector ta = a.TangentAt(a.Domain().ParameterAt(0.25)), tc = c.TangentAt(c.Domain().ParameterAt(t));
                same = ta * tc > 0;
                flipped = !same;
            }
            const ON_3dPoint ma = a.PointAt(a.Domain().Mid()), mc = c.PointAt(c.Domain().Mid());
            if (ma.DistanceTo(mc) > tol && (c.PointAt(closestParameter(c, ma)).DistanceTo(ma) > tol || a.PointAt(closestParameter(a, mc)).DistanceTo(mc) > tol))
                continue;  // same ends, other path (one path on different parameters is the same)
            if (flipped && !c.Reverse()) continue;
            b.CombineCoincidentEdges(a, c);
        }
    b.Compact();
    for (int i = 0; i < b.m_E.Count(); ++i)
        if (!(b.m_E[i].m_tolerance >= 0)) b.m_E[i].m_tolerance = 0.0;
    for (int i = 0; i < b.m_V.Count(); ++i)
        if (!(b.m_V[i].m_tolerance >= 0)) b.m_V[i].m_tolerance = 0.0;
}

namespace {

// A brep with only vertices and edges: one edge per segment of the curve.
std::unique_ptr<ON_Brep> wire(const ON_Curve& c, double tol)
{
    auto segs = explodeCurve(c, tol);
    if (segs.empty()) return nullptr;
    auto b = std::make_unique<ON_Brep>();
    const bool closed = c.IsClosed();
    const int n = int(segs.size());
    for (int i = 0; i < n; ++i) b->NewVertex(segs[size_t(i)]->PointAtStart(), 0.0);
    if (!closed) b->NewVertex(segs.back()->PointAtEnd(), 0.0);
    for (int i = 0; i < n; ++i) {
        const int c3 = b->AddEdgeCurve(segs[size_t(i)]->DuplicateCurve());
        ON_BrepEdge& e = b->NewEdge(b->m_V[i], b->m_V[closed ? (i + 1) % n : i + 1], c3);
        e.m_tolerance = 0.0;
    }
    return b;
}

}  // namespace

double untrimmedVolume(const ON_Brep& b)
{
    static const double x[5] = {0, -0.5384693101056831, 0.5384693101056831, -0.9061798459386640, 0.9061798459386640};
    static const double w[5] = {0.5688888888888889, 0.4786286704993665, 0.4786286704993665, 0.2369268850561891,
                                0.2369268850561891};
    double vol = 0;
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        if (!b.FaceIsSurface(fi)) return std::nan("");
        const ON_BrepFace& f = b.m_F[fi];
        const ON_Surface* s = f.SurfaceOf();
        // Pieces: each span split in 4, in both directions.
        std::vector<double> cuts[2];
        for (int dir = 0; dir < 2; ++dir) {
            const int spans = s->SpanCount(dir);
            std::vector<double> k(size_t(spans + 1));
            s->GetSpanVector(dir, k.data());
            for (int i = 0; i < spans; ++i)
                for (int j = 0; j < 4; ++j) cuts[dir].push_back(k[i] + (k[i + 1] - k[i]) * j / 4.0);
            cuts[dir].push_back(k[spans]);
        }
        double fv = 0;
        for (size_t i = 1; i < cuts[0].size(); ++i)
            for (size_t j = 1; j < cuts[1].size(); ++j) {
                const double hu = 0.5 * (cuts[0][i] - cuts[0][i - 1]), mu = 0.5 * (cuts[0][i] + cuts[0][i - 1]);
                const double hv = 0.5 * (cuts[1][j] - cuts[1][j - 1]), mv = 0.5 * (cuts[1][j] + cuts[1][j - 1]);
                for (int a = 0; a < 5; ++a)
                    for (int c = 0; c < 5; ++c) {
                        ON_3dPoint p;
                        ON_3dVector su, sv;
                        if (!s->Ev1Der(mu + hu * x[a], mv + hv * x[c], p, su, sv)) continue;
                        fv += w[a] * w[c] * hu * hv * (ON_3dVector(p) * ON_CrossProduct(su, sv));
                    }
            }
        vol += f.m_bRev ? -fv : fv;
    }
    return vol / 3.0;
}

std::unique_ptr<ON_Curve> mergeTangentSegments(const ON_Curve& c, double tol)
{
    auto segs = explodeCurve(c, tol);
    if (segs.size() < 2) return std::unique_ptr<ON_Curve>(c.DuplicateCurve());
    auto smooth = [](const ON_Curve& a, const ON_Curve& b) {
        ON_3dVector ta = a.TangentAt(a.Domain().Max()), tb = b.TangentAt(b.Domain().Min());
        return ta.Unitize() && tb.Unitize() && ta * tb > std::cos(0.5 * ON_PI / 180);
    };
    auto* out = new ON_PolyCurve;
    std::unique_ptr<ON_PolyCurve> run;
    auto flush = [&]() {
        if (!run) return;
        if (run->Count() == 1) {
            out->Append(run->HarvestSegment(0));
        } else {
            auto* n = new ON_NurbsCurve;
            if (run->GetNurbForm(*n)) out->Append(n);
            else {
                delete n;
                for (int i = 0; i < run->Count(); ++i) out->Append(run->HarvestSegment(i));
            }
        }
        run.reset();
    };
    for (size_t i = 0; i < segs.size(); ++i) {
        if (run && !smooth(*run->SegmentCurve(run->Count() - 1), *segs[i])) flush();
        if (!run) run = std::make_unique<ON_PolyCurve>();
        run->Append(segs[i].release());
    }
    flush();
    if (out->Count() == 1) {
        ON_Curve* only = out->HarvestSegment(0);
        delete out;
        return std::unique_ptr<ON_Curve>(only);
    }
    return std::unique_ptr<ON_Curve>(out);
}

namespace {

// Batch 19: a plain (non-rational) cubic NURBS surface for `seg` turned round `axis` by `turn` radians, `points`
// control points round: the profile's control points each carried round a fitted unit arc (x ~ cos, y ~ sin). Round
// the axis runs the first direction, along the profile the second. Null if the arc cannot be fitted.
ON_NurbsSurface* deformableRevolution(const ON_Curve& seg, const ON_Line& axis, double turn, int points)
{
    ON_NurbsCurve prof;
    if (!seg.GetNurbForm(prof)) return nullptr;
    std::unique_ptr<ON_Curve> unitArc;
    if (turn >= 2 * ON_PI - 1e-9) unitArc = std::make_unique<ON_ArcCurve>(ON_Circle(ON_xy_plane, 1.0));
    else unitArc = std::make_unique<ON_ArcCurve>(ON_Arc(ON_xy_plane, 1.0, turn));
    double dev = 0;
    std::string why;
    auto round = rebuildCurve(*unitArc, std::max(points, 4), 3, true, dev, why);
    if (!round) return nullptr;
    ON_3dVector a = axis.Direction();
    if (!a.Unitize()) return nullptr;
    const bool rational = prof.IsRational();
    const int nr = round->CVCount(), np = prof.CVCount();
    auto* s = new ON_NurbsSurface(3, rational, round->Order(), prof.Order(), nr, np);
    for (int i = 0; i < round->KnotCount(); ++i) s->m_knot[0][i] = round->m_knot[i];
    for (int i = 0; i < prof.KnotCount(); ++i) s->m_knot[1][i] = prof.m_knot[i];
    for (int j = 0; j < np; ++j) {
        ON_4dPoint h;
        prof.GetCV(j, h);
        const double w = rational ? h.w : 1.0;
        const ON_3dPoint P = rational ? ON_3dPoint(h.x / w, h.y / w, h.z / w) : ON_3dPoint(h.x, h.y, h.z);
        const ON_3dPoint B = axis.from + ((P - axis.from) * a) * a;
        const ON_3dVector u = P - B, v = ON_CrossProduct(a, u);
        for (int i = 0; i < nr; ++i) {
            ON_3dPoint c;
            round->GetCV(i, c);
            const ON_3dPoint Q = B + c.x * u + c.y * v;
            if (rational) s->SetCV(i, j, ON_4dPoint(Q.x * w, Q.y * w, Q.z * w, w));
            else s->SetCV(i, j, Q);
        }
    }
    if (!s->IsValid()) {
        delete s;
        return nullptr;
    }
    return s;
}

}  // namespace

// Card 35L-B (docs/commands/ai_modeling_logic.md): a smooth-looking curve (one NURBS) with corners in it cut at those
// corners (where it turns by more than 2 degrees), so each smooth piece makes its own face. `kinks` counts the cuts.
static std::vector<std::unique_ptr<ON_Curve>> splitAtKinks(std::unique_ptr<ON_Curve> c, int& kinks)
{
    std::vector<std::unique_ptr<ON_Curve>> out;
    if (!c || ON_LineCurve::Cast(c.get()) || ON_ArcCurve::Cast(c.get())) {
        out.push_back(std::move(c));
        return out;
    }
    const ON_Interval d = c->Domain();
    std::vector<double> at{d[0]};
    double t0 = d[0], t = 0;
    int hint = 0;
    const double cosTol = std::cos(2.0 * ON_PI / 180.0);
    while (at.size() < 200 && c->GetNextDiscontinuity(ON::continuity::G1_continuous, t0, d[1], &t, &hint, nullptr, cosTol)) {
        if (t <= t0 || t >= d[1]) break;
        at.push_back(t);
        t0 = t;
    }
    at.push_back(d[1]);
    if (at.size() == 2) {
        out.push_back(std::move(c));
        return out;
    }
    for (size_t i = 0; i + 1 < at.size(); ++i) {
        std::unique_ptr<ON_Curve> piece(c->DuplicateCurve());
        if (!piece || !piece->Trim(ON_Interval(at[i], at[i + 1]))) {
            out.clear();
            out.push_back(std::move(c));
            return out;
        }
        out.push_back(std::move(piece));
    }
    kinks += int(at.size()) - 2;
    return out;
}

std::unique_ptr<ON_Brep> revolveCurve(const ON_Curve& cIn, const ON_Line& axisIn, double angle, double tol, std::string& why,
                                      const RevolveOptions* opt)
{
    if (axisIn.Length() <= tol || std::abs(angle) <= 1e-9 || std::abs(angle) > 2 * ON_PI + 1e-9) return nullptr;
    // Batch 19: the options, applied to a copy of the profile.
    std::unique_ptr<ON_Curve> prepared;
    if (opt && !opt->splitAtTangents) prepared = mergeTangentSegments(cIn, tol);
    if (opt && std::abs(opt->startAngle) > 1e-12) {
        if (!prepared) prepared.reset(cIn.DuplicateCurve());
        ON_3dVector ax = axisIn.Direction();
        ax.Unitize();
        // The start turns the same way round as the revolution.
        prepared->Rotate(angle < 0 ? -opt->startAngle : opt->startAngle, ax, axisIn.from);
    }
    const ON_Curve& c = prepared ? *prepared : cIn;
    // A negative angle turns the other way: the same as a positive one about the reversed axis.
    ON_Line axis = axisIn;
    if (angle < 0) axis.Reverse();
    const double turn = std::min(std::abs(angle), 2 * ON_PI);

    // Which side of the axis the profile lies on, to warn when it crosses over.
    auto offAxis = [&](const ON_3dPoint& p) {
        double t = 0;
        axis.ClosestPointTo(p, &t);
        return p - axis.PointAt(t);
    };
    ON_3dVector side = ON_3dVector::ZeroVector;
    bool crosses = false, anyOff = false;
    const ON_Interval d = c.Domain();
    for (int i = 0; i <= 200; ++i) {
        const ON_3dVector v = offAxis(c.PointAt(d.ParameterAt(i / 200.0)));
        if (v.Length() <= tol) continue;
        anyOff = true;
        if (side.IsZero()) side = v;
        else if (v * side < 0) crosses = true;
    }
    if (!anyOff) {
        why = "The profile lies on the axis, so it sweeps out no surface.";
        return nullptr;
    }
    if (crosses) why = "The profile crosses the axis, so the surface intersects itself.";

    std::unique_ptr<ON_Brep> out;
    int kinks = 0;
    std::vector<std::unique_ptr<ON_Curve>> pieces;
    for (auto& s : explodeCurve(c, tol))
        if (opt && opt->splitAtKinks)
            for (auto& p : splitAtKinks(std::move(s), kinks)) pieces.push_back(std::move(p));
        else
            pieces.push_back(std::move(s));
    for (auto& seg : pieces) {
        // A segment lying on the axis sweeps nothing; leave it out.
        if (offAxis(seg->PointAtStart()).Length() <= tol && offAxis(seg->PointAtEnd()).Length() <= tol &&
            offAxis(seg->PointAt(seg->Domain().Mid())).Length() <= tol)
            continue;
        if (opt && opt->deformable) {
            ON_NurbsSurface* ns = deformableRevolution(*seg, axis, turn, opt->pointCount);
            if (!ns) return nullptr;
            auto b = std::make_unique<ON_Brep>();
            ON_Surface* srf = ns;
            if (!b->Create(srf)) {
                delete srf;
                return nullptr;
            }
            if (!out) out = std::move(b);
            else out->Append(*b);
            continue;
        }
        auto* rs = new ON_RevSurface;
        rs->m_curve = seg.release();
        rs->m_axis = axis;
        rs->SetAngleRadians(0, turn);
        std::unique_ptr<ON_Brep> b(ON_BrepRevSurface(rs, false, false));  // the brep owns rs
        if (!b) {
            delete rs;
            return nullptr;
        }
        if (!out) out = std::move(b);
        else out->Append(*b);
    }
    if (!out) return nullptr;
    weld(*out, tol);
    if (!out->IsValid()) return nullptr;
    if (out->IsSolid()) {
        // Normals must point out: a negative enclosed volume means they point in.
        const double v = untrimmedVolume(*out);
        if (v < 0) out->Flip();
        if (!std::isnan(v)) out->SetSolidOrientationForExperts(1);
    }
    if (kinks && why.empty())
        why = "The profile turns a corner at " + std::to_string(kinks) + (kinks == 1 ? " point" : " points") +
              " inside one curve: each smooth piece made its own face, so the edges between them can be found (list_edges).";
    return out;
}

std::string brepsMadeText(const std::vector<const ON_Brep*>& breps)
{
    size_t n[3] = {0, 0, 0};  // solids, polysurfaces, surfaces
    for (const ON_Brep* b : breps)
        if (b) ++n[b->IsSolid() ? 0 : b->m_F.Count() > 1 ? 1 : 2];
    static const char* one[3] = {"solid", "polysurface", "surface"};
    static const char* many[3] = {"solids", "polysurfaces", "surfaces"};
    std::vector<std::string> parts;
    for (int k = 0; k < 3; ++k)
        if (n[k]) parts.push_back(std::to_string(n[k]) + " " + (n[k] == 1 ? one[k] : many[k]));
    if (parts.empty()) return "Nothing made.";
    std::string s = parts[0];
    for (size_t i = 1; i < parts.size(); ++i) s += (i + 1 == parts.size() ? " and " : ", ") + parts[i];
    return s + " made.";
}

bool extrudesFlat(const ON_Curve& c, const ON_3dVector& dir, double tol, ON_3dVector* normal)
{
    ON_Plane plane;
    if (c.IsLinear(tol) || !c.IsPlanar(&plane, tol)) return false;
    ON_3dVector d = dir;
    if (!d.Unitize() || std::abs(plane.zaxis * d) > 1e-6) return false;
    if (normal) *normal = plane.zaxis;
    return true;
}

std::unique_ptr<ON_Brep> extrudeBrep(const ON_Brep& in, const ON_3dVector& v, double tol)
{
    if (v.Length() <= tol || in.IsSolid()) return nullptr;
    auto b = std::make_unique<ON_Brep>(in);
    const ON_LineCurve path(ON_3dPoint::Origin, ON_3dPoint::Origin + v);
    if (!ON_BrepExtrude(*b, path, true) || !b->IsValid()) return nullptr;
    if (b->IsSolid() && in.m_F.Count() > 0) {
        // Normals out: the original faces (first in the result) face away from the extrusion. On a
        // curved face, judge where the normal is least edge-on to the direction.
        const ON_BrepFace& f = b->m_F[0];
        const ON_Interval du = f.Domain(0), dv = f.Domain(1);
        double best = 0;
        for (int i = 0; i < 5; ++i)
            for (int j = 0; j < 5; ++j) {
                ON_3dVector n = f.NormalAt(du.ParameterAt((i + 0.5) / 5), dv.ParameterAt((j + 0.5) / 5));
                const double d = n * v;
                if (std::abs(d) > std::abs(best)) best = d;
            }
        if (f.m_bRev) best = -best;
        if (best > 0) b->Flip();
        b->SetSolidOrientationForExperts(1);
    }
    return b;
}

std::unique_ptr<ON_Brep> extrudeCurve(const ON_Curve& c, const ON_3dVector& v, bool cap, double tol, std::string& why)
{
    if (v.Length() <= tol) return nullptr;
    const ON_LineCurve path(ON_3dPoint::Origin, ON_3dPoint::Origin + v);
    if (cap) {
        ON_Plane plane;
        if (!c.IsClosed()) why = "Only a closed curve can be capped; the surface is left open.";
        else if (!c.IsPlanar(&plane, tol)) why = "The curve is not planar, so it cannot be capped; the surface is left open.";
        else if (std::abs(plane.zaxis * v) <= 1e-9 * v.Length()) why = "The direction lies in the curve's plane, so it cannot be capped; the surface is left open.";
        else {
            // A planar face bounded by the curve, swept with a cap: a closed solid.
            ON_SimpleArray<ON_Curve*> boundary;
            for (auto& s : explodeCurve(c, tol)) boundary.Append(s.release());
            std::unique_ptr<ON_Brep> b(ON_BrepTrimmedPlane(plane, boundary, false));
            if (b && ON_BrepExtrude(*b, path, true) && b->IsValid() && b->IsSolid()) {
                // Normals must point out of the solid: the starting cap (face 0) faces away from the
                // extrusion direction. (Stand-alone openNURBS cannot work this out by itself.)
                const ON_BrepFace& f = b->m_F[0];
                const ON_Interval du = f.Domain(0), dv = f.Domain(1);
                ON_3dVector n = f.NormalAt(du.Mid(), dv.Mid());
                if (f.m_bRev) n = -n;
                if (n * v > 0) b->Flip();
                b->SetSolidOrientationForExperts(1);
                return b;
            }
            why = "Capping failed; the surface is left open.";
        }
    }
    auto b = wire(c, tol);
    if (!b) return nullptr;
    const int edges = b->m_E.Count();
    for (int i = 0; i < edges; ++i)
        if (!ON_BrepExtrudeEdge(*b, i, path)) return nullptr;
    weld(*b, tol);
    if (!b->IsValid()) return nullptr;
    return b;
}

namespace {

// Points along a curve, closely enough to judge inside/outside and self-crossing: 64 per span.
std::vector<ON_2dPoint> flatPolygon(const ON_Curve& c, const ON_Plane& plane)
{
    std::vector<double> knots(size_t(c.SpanCount() + 1));
    c.GetSpanVector(knots.data());
    std::vector<ON_2dPoint> pts;
    // Batch 34B: 64 a span, fewer for curves of many spans (about 4096 in all, at least 8 a span), as sampleCurve.
    const int per = std::clamp(int(4096 / std::max<size_t>(1, knots.size() - 1)), 8, 64);
    for (size_t k = 0; k + 1 < knots.size(); ++k)
        for (int i = 0; i < per; ++i) {
            double u, v;
            plane.ClosestPointTo(c.PointAt(knots[k] + (knots[k + 1] - knots[k]) * i / double(per)), &u, &v);
            pts.emplace_back(u, v);
        }
    return pts;  // closed: the last point joins the first
}

double cross2(const ON_2dPoint& o, const ON_2dPoint& a, const ON_2dPoint& b)
{
    return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
}

// Whether two segments meet (crossing, or an end touching the other). Collinear pieces (a straight
// stretch sampled into several chords) do not count: rounding would otherwise make them look crossed.
bool segmentsCross(const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& c, const ON_2dPoint& d)
{
    const double eps = 1e-9 * a.DistanceTo(b) * c.DistanceTo(d);
    // N-G2: plus the rounding of the coordinates themselves. Tiny chords far from the origin (a 0.0017 side of a Voronoi
    // cell at x 12, sampled in 64) have cross products as small as that rounding, and collinear ones looked crossed.
    const double S = std::max({1.0, std::abs(a.x), std::abs(a.y), std::abs(b.x), std::abs(b.y), std::abs(c.x), std::abs(c.y), std::abs(d.x), std::abs(d.y)});
    auto sgnOf = [&](const ON_2dPoint& o, const ON_2dPoint& p, const ON_2dPoint& q) {
        const double x = cross2(o, p, q);
        const double e = std::max(eps, 1e-13 * S * (o.DistanceTo(p) + o.DistanceTo(q)));
        return x > e ? 1 : (x < -e ? -1 : 0);
    };
    const int s1 = sgnOf(c, d, a), s2 = sgnOf(c, d, b), s3 = sgnOf(a, b, c), s4 = sgnOf(a, b, d);
    if ((s1 == 0 && s2 == 0) || (s3 == 0 && s4 == 0)) return false;  // on one line
    if (!(s1 * s2 <= 0 && s3 * s4 <= 0)) return false;
    // Batch 34B (gap 4): an end on the other's line only counts where the two overlap. Chords along a straight stretch
    // of a finely fitted curve (a tower's plan, 512 spans) are nearly in line: rounding put one end on the other's line
    // and the other just off it, and chords far apart along the side looked crossed (Cap then found no outline).
    if (s1 == 0 || s2 == 0 || s3 == 0 || s4 == 0) {
        const double ex = 1e-12 * S;
        if (std::max(a.x, b.x) < std::min(c.x, d.x) - ex || std::max(c.x, d.x) < std::min(a.x, b.x) - ex ||
            std::max(a.y, b.y) < std::min(c.y, d.y) - ex || std::max(c.y, d.y) < std::min(a.y, b.y) - ex)
            return false;
    }
    return true;
}

bool selfCrossing(const std::vector<ON_2dPoint>& p)
{
    // Batch 34B: chords in order of their least x, each tested only against the ones whose x range it reaches (a sweep),
    // not every pair: a plan of thousands of points answers in milliseconds.
    const size_t n = p.size();
    if (n < 4) return false;
    std::vector<size_t> order(n);
    for (size_t i = 0; i < n; ++i) order[i] = i;
    auto lo = [&](size_t i) { return std::min(p[i].x, p[(i + 1) % n].x); };
    auto hi = [&](size_t i) { return std::max(p[i].x, p[(i + 1) % n].x); };
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return lo(a) < lo(b); });
    double span = 0;
    for (const ON_2dPoint& q : p) span = std::max({span, std::abs(q.x), std::abs(q.y)});
    const double ex = 1e-12 * std::max(1.0, span);
    std::vector<size_t> active;
    for (size_t k = 0; k < n; ++k) {
        if ((k & 1023) == 0 && interrupted()) return false;  // card N-A: a node's time limit or Stop
        const size_t i = order[k];
        const double x0 = lo(i);
        size_t w = 0;
        for (size_t a : active)
            if (hi(a) >= x0 - ex) active[w++] = a;
        active.resize(w);
        for (size_t j : active) {
            const size_t d = i > j ? i - j : j - i;
            if (d <= 1 || d == n - 1) continue;  // neighbours (and across the closing point)
            if (segmentsCross(p[i], p[(i + 1) % n], p[j], p[(j + 1) % n])) return true;
        }
        active.push_back(i);
    }
    return false;
}

bool inside(const ON_2dPoint& q, const std::vector<ON_2dPoint>& poly)
{
    bool in = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++)
        if ((poly[i].y > q.y) != (poly[j].y > q.y) &&
            q.x < (poly[j].x - poly[i].x) * (q.y - poly[i].y) / (poly[j].y - poly[i].y) + poly[i].x)
            in = !in;
    return in;
}

double polygonArea(const std::vector<ON_2dPoint>& p)
{
    double a = 0;
    for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++) a += (p[j].x - p[i].x) * (p[j].y + p[i].y);
    return 0.5 * a;
}

// Card NODEGAP: the distance from a point to a closed polygon's outline.
double outlineDistance(const ON_2dPoint& q, const std::vector<ON_2dPoint>& poly)
{
    double best = ON_DBL_MAX;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
        const ON_2dVector d = poly[i] - poly[j];
        const double L2 = d.x * d.x + d.y * d.y;
        double t = L2 > 0 ? ((q.x - poly[j].x) * d.x + (q.y - poly[j].y) * d.y) / L2 : 0;
        t = std::clamp(t, 0.0, 1.0);
        best = std::min(best, q.DistanceTo(poly[j] + t * d));
    }
    return best;
}

// Card NODEGAP: whether polygon a reaches inside polygon b, judged by a's points clear of b's outline (more than eps
// from it). Points on b's outline (a shared edge, a shared corner) say nothing, so cells side by side are not inside
// one another. -1: every point of a is on b's outline (no answer); 0: no; 1: yes.
int reachesInside(const std::vector<ON_2dPoint>& a, const std::vector<ON_2dPoint>& b, double eps)
{
    const size_t step = std::max<size_t>(1, a.size() / 256);
    int answer = -1;
    for (size_t i = 0; i < a.size(); i += step) {
        if (outlineDistance(a[i], b) <= eps) continue;
        if (inside(a[i], b)) return 1;
        answer = 0;
    }
    return answer;
}

bool samePlane(const ON_Plane& a, const ON_Plane& b, double tol)
{
    return ON_CrossProduct(a.zaxis, b.zaxis).Length() <= 1e-8 && std::abs(a.DistanceTo(b.origin)) <= tol;
}

}  // namespace

namespace {

// Points of the curve with their parameters, 64 per span, flattened into the plane.
struct Samples {
    std::vector<double> t;
    std::vector<ON_2dPoint> p;
    bool closed = true;  // closed: the last point joins the first
};
Samples sampleCurve(const ON_Curve& c, const ON_Plane& plane)
{
    std::vector<double> knots(size_t(c.SpanCount() + 1));
    c.GetSpanVector(knots.data());
    Samples s;
    // 64 a span, fewer for curves of many spans (batch 34B, gap 4: a refitted tower plan of 515 spans gave 33000 samples,
    // and the self-crossing search, pair by pair, kept Cap busy for 40 s): about 4096 in all, at least 8 a span.
    const int per = std::clamp(int(4096 / std::max<size_t>(1, knots.size() - 1)), 8, 64);
    for (size_t k = 0; k + 1 < knots.size(); ++k)
        for (int i = 0; i < per; ++i) {
            const double t = knots[k] + (knots[k + 1] - knots[k]) * i / double(per);
            double u, v;
            plane.ClosestPointTo(c.PointAt(t), &u, &v);
            s.t.push_back(t);
            s.p.emplace_back(u, v);
        }
    s.closed = c.IsClosed();
    if (!s.closed) {  // an open curve also needs its end
        double u, v;
        plane.ClosestPointTo(c.PointAtEnd(), &u, &v);
        s.t.push_back(c.Domain().Max());
        s.p.emplace_back(u, v);
    }
    return s;
}

// Winding number of the closed polygon round q (0 outside).
int winding(const ON_2dPoint& q, const std::vector<ON_2dPoint>& poly)
{
    int w = 0;
    for (size_t i = 0; i < poly.size(); ++i) {
        const ON_2dPoint& a = poly[i];
        const ON_2dPoint& b = poly[(i + 1) % poly.size()];
        if (a.y <= q.y) {
            if (b.y > q.y && cross2(a, b, q) > 0) ++w;
        } else if (b.y <= q.y && cross2(a, b, q) < 0) {
            --w;
        }
    }
    return w;
}

// Parameters where a closed planar curve crosses itself: rough places from the sampled polygon,
// then Newton on (ta, tb) until the two points coincide in the plane.
std::vector<std::pair<double, double>> selfCrossings(const ON_Curve& c, const ON_Plane& plane, const Samples& s)
{
    const ON_Interval dom = c.Domain();
    const size_t n = s.p.size();
    auto tAt = [&](size_t i, double f) {
        const double t0 = s.t[i], t1 = (i + 1 < n) ? s.t[i + 1] : dom.Max();
        return t0 + f * (t1 - t0);
    };
    auto flat = [&](double t, ON_2dPoint& p, ON_2dVector& d) {
        ON_3dPoint P;
        ON_3dVector D;
        c.Ev1Der(t, P, D);
        p = ON_2dPoint((P - plane.origin) * plane.xaxis, (P - plane.origin) * plane.yaxis);
        d = ON_2dVector(D * plane.xaxis, D * plane.yaxis);
    };
    std::vector<std::pair<double, double>> out;
    const size_t segs = s.closed ? n : n - 1;
    for (size_t i = 0; i < segs && !interrupted(); ++i)  // card N-A: a node's time limit or Stop
        for (size_t j = i + 2; j < segs; ++j) {
            if (s.closed && i == 0 && j == n - 1) continue;
            const ON_2dPoint &a = s.p[i], &b = s.p[(i + 1) % n], &e = s.p[j], &f = s.p[(j + 1) % n];
            if (!segmentsCross(a, b, e, f)) continue;
            // Where the two chords cross, as fractions along each.
            const double den = (b.x - a.x) * (f.y - e.y) - (b.y - a.y) * (f.x - e.x);
            if (std::abs(den) < 1e-300) continue;
            double ta = tAt(i, ((e.x - a.x) * (f.y - e.y) - (e.y - a.y) * (f.x - e.x)) / den);
            double tb = tAt(j, ((e.x - a.x) * (b.y - a.y) - (e.y - a.y) * (b.x - a.x)) / den);
            for (int it = 0; it < 40; ++it) {
                ON_2dPoint pa, pb;
                ON_2dVector da, db;
                flat(ta, pa, da);
                flat(tb, pb, db);
                const ON_2dVector r = pa - pb;
                if (r.Length() < 1e-12) break;
                // Solve [da, -db] (dta, dtb) = -r.
                const double det = da.x * (-db.y) - (-db.x) * da.y;
                if (std::abs(det) < 1e-300) break;
                const double dta = (-r.x * (-db.y) - (-db.x) * -r.y) / det;
                const double dtb = (da.x * -r.y - da.y * -r.x) / det;
                ta = std::clamp(ta + dta, dom.Min(), dom.Max());
                tb = std::clamp(tb + dtb, dom.Min(), dom.Max());
            }
            ON_2dPoint pa, pb;
            ON_2dVector da, db;
            flat(ta, pa, da);
            flat(tb, pb, db);
            if (pa.DistanceTo(pb) > 1e-9 || std::abs(ta - tb) <= 1e-9 * dom.Length()) continue;  // did not settle
            out.emplace_back(std::min(ta, tb), std::max(ta, tb));
        }
    // The same crossing is often found from neighbouring chords.
    std::sort(out.begin(), out.end());
    const double same = 1e-9 * dom.Length();
    out.erase(std::unique(out.begin(), out.end(),
                          [same](const auto& x, const auto& y) {
                              return std::abs(x.first - y.first) <= same && std::abs(x.second - y.second) <= same;
                          }),
              out.end());
    return out;
}

// The outer outline of a closed planar curve that crosses itself: the curve is cut where it crosses,
// the pieces with the outside on one side are joined into closed loops, and loops lying inside another
// are dropped (everything the curve encloses is filled).
std::vector<std::unique_ptr<ON_Curve>> outerOutline(const ON_Curve& c, const ON_Plane& plane, double tol)
{
    std::vector<std::unique_ptr<ON_Curve>> loops;
    const Samples s = sampleCurve(c, plane);
    std::vector<double> cuts;
    for (const auto& [ta, tb] : selfCrossings(c, plane, s)) {
        cuts.push_back(ta);
        cuts.push_back(tb);
    }
    std::sort(cuts.begin(), cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end(), [](double x, double y) { return std::abs(x - y) <= 1e-9; }), cuts.end());
    if (cuts.empty()) return loops;
    const ON_Interval dom = c.Domain();
    ON_BoundingBox box = c.BoundingBox();
    const double eps = std::max(10 * tol, 1e-4 * box.Diagonal().Length());
    std::vector<double> ends{dom.Min()};
    ends.insert(ends.end(), cuts.begin(), cuts.end());
    ends.push_back(dom.Max());
    std::vector<std::unique_ptr<ON_Curve>> pieces;
    for (size_t k = 0; k + 1 < ends.size(); ++k) {
        if (ends[k + 1] - ends[k] <= 1e-9 * dom.Length()) continue;
        const double tm = 0.5 * (ends[k] + ends[k + 1]);
        ON_3dPoint P;
        ON_3dVector D;
        c.Ev1Der(tm, P, D);
        ON_3dVector side = ON_CrossProduct(plane.zaxis, D);
        if (!side.Unitize()) continue;
        auto at = [&](const ON_3dPoint& q) {
            return ON_2dPoint((q - plane.origin) * plane.xaxis, (q - plane.origin) * plane.yaxis);
        };
        const bool left = winding(at(P + eps * side), s.p) != 0, right = winding(at(P - eps * side), s.p) != 0;
        if (left == right) continue;  // inside on both sides (or outside on both): not on the outline
        std::unique_ptr<ON_Curve> piece(c.DuplicateCurve());
        if (piece && piece->Trim(ON_Interval(ends[k], ends[k + 1]))) pieces.push_back(std::move(piece));
    }
    // Pieces either side of the seam belong to the same stretch; join everything into loops.
    std::vector<const ON_Curve*> raw;
    for (const auto& p : pieces) raw.push_back(p.get());
    JoinResult joined = joinCurves(raw, tol);
    std::vector<bool> used(pieces.size(), false);
    for (auto& r : joined.used)
        for (int i : r) used[size_t(i)] = true;
    for (auto& j : joined.curves)
        if (j->IsClosed()) loops.push_back(std::move(j));
    for (size_t i = 0; i < pieces.size(); ++i)
        if (!used[i] && pieces[i]->IsClosed()) loops.push_back(std::move(pieces[i]));
    // Keep only loops not inside another loop.
    std::vector<std::vector<ON_2dPoint>> poly;
    for (const auto& l : loops) poly.push_back(sampleCurve(*l, plane).p);
    std::vector<std::unique_ptr<ON_Curve>> outer;
    for (size_t a = 0; a < loops.size(); ++a) {
        bool inner = false;
        for (size_t b = 0; b < loops.size() && !inner; ++b)
            if (a != b && inside(poly[a][poly[a].size() / 2], poly[b])) inner = true;
        if (!inner) outer.push_back(std::move(loops[a]));
    }
    return outer;
}

// Closed loops an open planar curve makes where it crosses itself: for each crossing, the stretch of
// curve between its two passes (made exactly closed). Loose ends are left out.
std::vector<std::unique_ptr<ON_Curve>> openCurveLoops(const ON_Curve& c, const ON_Plane& plane)
{
    std::vector<std::unique_ptr<ON_Curve>> loops;
    for (const auto& [ta, tb] : selfCrossings(c, plane, sampleCurve(c, plane))) {
        std::unique_ptr<ON_Curve> loop(c.DuplicateCurve());
        if (!loop || !loop->Trim(ON_Interval(ta, tb))) continue;
        if (!loop->IsClosed() && !loop->SetEndPoint(loop->PointAtStart())) {
            auto nurbs = std::make_unique<ON_NurbsCurve>();
            if (!loop->GetNurbForm(*nurbs) || !nurbs->SetEndPoint(nurbs->PointAtStart())) continue;
            loop = std::move(nurbs);
        }
        if (loop->IsClosed()) loops.push_back(std::move(loop));
    }
    return loops;
}

}  // namespace

PlanarSurfaces planarSurfaces(const std::vector<const ON_Curve*>& input, const ON_3dVector& up, double tol)
{
    PlanarSurfaces out;
    // Closed planar curves to work with; a curve crossing itself is replaced by its outer outline.
    std::vector<std::unique_ptr<ON_Curve>> owned;
    std::vector<const ON_Curve*> curves;
    std::vector<size_t> origin;  // input index of each
    std::vector<ON_Plane> planes;
    // Open curves meeting end to end are joined first; each closed result counts as a closed curve
    // (made from the first of them).
    std::vector<const ON_Curve*> work(input.begin(), input.end());
    std::vector<size_t> workOrigin(input.size());
    for (size_t i = 0; i < input.size(); ++i) workOrigin[i] = i;
    {
        std::vector<const ON_Curve*> opens;
        std::vector<size_t> openIndex;
        for (size_t i = 0; i < input.size(); ++i)
            if (!input[i]->IsClosed()) {
                opens.push_back(input[i]);
                openIndex.push_back(i);
            }
        if (opens.size() >= 2) {
            JoinResult joined = joinCurves(opens, tol);
            std::vector<bool> consumed(input.size(), false);
            for (size_t k = 0; k < joined.curves.size(); ++k) {
                if (!joined.curves[k]->IsClosed()) continue;
                for (int u : joined.used[k]) consumed[openIndex[size_t(u)]] = true;
                work.push_back(joined.curves[k].get());
                workOrigin.push_back(openIndex[size_t(joined.used[k][0])]);
                owned.push_back(std::move(joined.curves[k]));
            }
            std::vector<const ON_Curve*> keptWork;
            std::vector<size_t> keptOrigin;
            for (size_t w = 0; w < work.size(); ++w) {
                if (w < input.size() && consumed[w]) continue;
                keptWork.push_back(work[w]);
                keptOrigin.push_back(workOrigin[w]);
            }
            work = keptWork;
            workOrigin = keptOrigin;
        }
    }
    for (size_t wi = 0; wi < work.size(); ++wi) {
        if (interrupted()) return out;  // card N-A: given up (what it made is thrown away)
        const ON_Curve& c = *work[wi];
        const size_t i = workOrigin[wi];
        ON_Plane plane;
        const bool planar = c.IsPlanar(&plane, tol);
        if (!c.IsClosed()) {
            // An open curve still bounds a face where it loops back across itself.
            auto loops = planar ? openCurveLoops(c, plane) : std::vector<std::unique_ptr<ON_Curve>>{};
            std::vector<std::unique_ptr<ON_Curve>> outlines;
            for (auto& l : loops) {
                if (selfCrossing(flatPolygon(*l, plane)))
                    for (auto& o : outerOutline(*l, plane, tol)) outlines.push_back(std::move(o));
                else
                    outlines.push_back(std::move(l));
            }
            // A loop inside another loop of the same curve is filled by it, not a face of its own.
            std::vector<std::vector<ON_2dPoint>> poly;
            for (const auto& o : outlines) poly.push_back(flatPolygon(*o, plane));
            size_t kept = 0;
            for (size_t a = 0; a < outlines.size(); ++a) {
                bool inner = false;
                for (size_t b = 0; b < outlines.size() && !inner; ++b)
                    if (a != b && inside(poly[a][poly[a].size() / 2], poly[b])) inner = true;
                if (inner) continue;
                curves.push_back(outlines[a].get());
                origin.push_back(i);
                planes.push_back(plane);
                owned.push_back(std::move(outlines[a]));
                ++kept;
            }
            if (!kept) ++out.open;
            continue;
        }
        if (!planar) {
            ++out.nonPlanar;
            continue;
        }
        if (selfCrossing(flatPolygon(c, plane))) {
            auto loops = outerOutline(c, plane, tol);
            if (loops.empty()) ++out.selfCrossing;
            for (auto& l : loops) {
                curves.push_back(l.get());
                origin.push_back(i);
                planes.push_back(plane);
                owned.push_back(std::move(l));
            }
            continue;
        }
        curves.push_back(&c);
        origin.push_back(i);
        planes.push_back(plane);
    }
    const size_t n = curves.size();
    const std::vector<bool> ok(n, true);
    // Group by plane; each group gets one plane, its normal turned towards `up`.
    std::vector<int> group(n, -1);
    std::vector<ON_Plane> groupPlane;
    for (size_t i = 0; i < n; ++i) {
        if (!ok[i]) continue;
        for (size_t g = 0; g < groupPlane.size() && group[i] < 0; ++g)
            if (samePlane(groupPlane[g], planes[i], tol)) group[i] = int(g);
        if (group[i] >= 0) continue;
        ON_Plane p = planes[i];
        if (p.zaxis * up < -1e-9) p.Flip();
        group[i] = int(groupPlane.size());
        groupPlane.push_back(p);
    }
    for (size_t g = 0; g < groupPlane.size() && !interrupted(); ++g) {
        const ON_Plane& plane = groupPlane[g];
        std::vector<size_t> ids;
        for (size_t i = 0; i < n; ++i)
            if (group[i] == int(g)) ids.push_back(i);
        // Curves crossing themselves are left out. Curves crossing another one each get a face of
        // their own and take no part in holes and islands.
        std::vector<std::vector<ON_2dPoint>> poly(ids.size());
        std::vector<bool> bad(ids.size(), false), alone(ids.size(), false);
        std::vector<ON_BoundingBox> flatBox(ids.size());
        double eps = 10 * tol;
        for (size_t a = 0; a < ids.size(); ++a) {
            poly[a] = flatPolygon(*curves[ids[a]], plane);
            for (const ON_2dPoint& q : poly[a]) flatBox[a].Set(ON_3dPoint(q.x, q.y, 0), true);
            eps = std::max(eps, 1e-9 * flatBox[a].Diagonal().Length());
            bad[a] = selfCrossing(poly[a]);
            if (bad[a]) ++out.selfCrossing;
        }
        for (size_t a = 0; a < ids.size(); ++a)
            for (size_t b = a + 1; b < ids.size(); ++b) {
                if (bad[a] || bad[b]) continue;
                ON_BoundingBox ba = curves[ids[a]]->BoundingBox(), bb = curves[ids[b]]->BoundingBox();
                ba.m_min -= ON_3dVector(tol, tol, tol);
                ba.m_max += ON_3dVector(tol, tol, tol);
                if (!ba.Intersection(bb)) continue;
                if (intersectCurves(*curves[ids[a]], *curves[ids[b]], tol).empty()) continue;
                // Card NODEGAP: cells side by side (a shared edge or corner, neither reaching inside the other, as the
                // cells of a Delaunay or Voronoi pattern) are each a face of their own: no crossing to warn about.
                if (reachesInside(poly[a], poly[b], eps) != 1 && reachesInside(poly[b], poly[a], eps) != 1) continue;
                // N-G2: only the smaller of the two stands alone; the larger still takes the other curves inside it as
                // holes (one circle over the edge used to cost the outline every hole).
                const double areaA = std::abs(polygonArea(poly[a])), areaB = std::abs(polygonArea(poly[b]));
                alone[areaA <= areaB ? a : b] = true;
            }
        for (size_t a = 0; a < ids.size(); ++a)
            if (alone[a] && std::find(out.crossing.begin(), out.crossing.end(), origin[ids[a]]) == out.crossing.end())
                out.crossing.push_back(origin[ids[a]]);
        std::vector<size_t> good;
        for (size_t a = 0; a < ids.size(); ++a)
            if (!bad[a] && !alone[a]) good.push_back(a);
        // Depth = how many other curves contain this one; even depths bound faces, odd ones are holes
        // of the innermost curve around them.
        std::vector<int> depth(ids.size(), 0);
        std::vector<int> parent(ids.size(), -1);
        // Card NODEGAP: whether a lies inside b by a's points clear of b's outline (a's first point may lie on b's outline
        // when the two touch, and then said nothing sure).
        auto within = [&](size_t a, size_t b) {
            ON_BoundingBox bb = flatBox[b];
            bb.m_min -= ON_3dVector(eps, eps, 0);
            bb.m_max += ON_3dVector(eps, eps, 0);
            if (!bb.Includes(flatBox[a])) return false;
            return reachesInside(poly[a], poly[b], eps) == 1;
        };
        std::vector<std::vector<bool>> in(ids.size());
        for (size_t a : good) {
            in[a].assign(ids.size(), false);
            for (size_t b : good)
                if (a != b && within(a, b)) in[a][b] = true, ++depth[a];
        }
        for (size_t a : good)
            for (size_t b : good)
                if (a != b && depth[b] == depth[a] - 1 && in[a][b]) parent[a] = int(b);
        auto boundary = [&](size_t a) {
            ON_SimpleArray<ON_Curve*> segs;
            for (auto& s : explodeCurve(*curves[ids[a]], tol)) segs.Append(s.release());
            return segs;
        };
        for (size_t a = 0; a < ids.size(); ++a)
            if (alone[a]) good.push_back(a);  // a face each, depth 0, no holes
        for (size_t a : good) {
            if (depth[a] % 2 != 0) continue;
            ON_SimpleArray<ON_Curve*> outerSegs = boundary(a);
            std::unique_ptr<ON_Brep> b(ON_BrepTrimmedPlane(plane, outerSegs, false));
            if (!b) continue;
            for (size_t h : good)
                if (parent[h] == int(a)) {
                    ON_SimpleArray<ON_Curve*> holeSegs = boundary(h);
                    b->NewPlanarFaceLoop(0, ON_BrepLoop::inner, holeSegs, false);
                }
            if (!b->IsValid()) continue;
            out.breps.push_back(std::move(b));
            out.outer.push_back(origin[ids[a]]);
        }
    }
    return out;
}

double meshVolume(const ON_Brep& b)
{
    const DisplayMesh m = meshBrep(b);
    if (m.faces.empty()) return std::nan("");
    double v = 0;
    auto tri = [&](int i, int j, int k) {
        const ON_3dVector a(m.vertices[size_t(i)]), c(m.vertices[size_t(j)]), d(m.vertices[size_t(k)]);
        v += a * ON_CrossProduct(c, d) / 6;
    };
    for (const auto& f : m.faces) {
        tri(f[0], f[1], f[2]);
        if (f[2] != f[3]) tri(f[0], f[2], f[3]);
    }
    return v;
}

// One consistent orientation: across every shared edge the two faces must run along it in opposite
// directions. Walks out from each unvisited face, flipping any face that disagrees with the one before.
void orientFaces(ON_Brep& brep)
{
    ON_Brep* b = &brep;
    {
        const int nf = b->m_F.Count();
        std::vector<int> state(size_t(nf), 0);  // 0 unseen, 1 seen
        for (int seed = 0; seed < nf; ++seed) {
            if (state[size_t(seed)]) continue;
            std::vector<int> stack{seed};
            state[size_t(seed)] = 1;
            while (!stack.empty()) {
                const int fi = stack.back();
                stack.pop_back();
                const ON_BrepFace& f = b->m_F[fi];
                for (int li = 0; li < f.LoopCount(); ++li)
                    for (int ti = 0; ti < f.Loop(li)->TrimCount(); ++ti) {
                        const ON_BrepTrim* t = f.Loop(li)->Trim(ti);
                        const ON_BrepEdge* e = t ? t->Edge() : nullptr;
                        if (!e || e->TrimCount() != 2) continue;
                        const ON_BrepTrim* other = e->Trim(0) == t ? e->Trim(1) : e->Trim(0);
                        const ON_BrepFace* g = other ? other->Face() : nullptr;
                        if (!g || g == &f || state[size_t(g->m_face_index)]) continue;
                        // A face's own "reversed" flag turns its direction along the edge too (flipping a
                        // face only toggles that flag).
                        const bool bad = (t->m_bRev3d != f.m_bRev) == (other->m_bRev3d != g->m_bRev);
                        const int gi = g->m_face_index;
                        state[size_t(gi)] = 1;
                        if (bad) b->FlipFace(b->m_F[gi]);
                        stack.push_back(gi);
                    }
            }
        }
    }
}

// After joining: when closed, normals out.
void finishSolid(ON_Brep& b)
{
    if (!b.IsSolid()) return;
    // Batch 35: only the sign is wanted, so a coarse mesh (a thousandth of the size off the surface): the fine one
    // meshVolume makes (0.01 off) took seconds on a large joined polysurface (a SubD's 24 patches, 6000 across: 2 s).
    MeshSettings coarse;
    coarse.maxDeviation = std::max(coarse.maxDeviation, 1e-3 * b.BoundingBox().Diagonal().Length());
    coarse.maxAngle = 20;
    const DisplayMesh m = meshBrep(b, coarse);
    double v = 0;
    for (const auto& f : m.faces) {
        auto tri = [&](int i, int j, int k) {
            v += ON_3dVector(m.vertices[size_t(i)]) * ON_CrossProduct(ON_3dVector(m.vertices[size_t(j)]), ON_3dVector(m.vertices[size_t(k)]));
        };
        tri(f[0], f[1], f[2]);
        if (f[2] != f[3]) tri(f[0], f[2], f[3]);
    }
    if (m.faces.empty()) v = meshVolume(b);
    if (v < 0) b.Flip();
    b.SetSolidOrientationForExperts(1);
}

std::vector<std::unique_ptr<ON_Curve>> openingLoops(const ON_Brep& in, double tol)
{
    // The open edges (on one face only), joined into closed loops.
    std::vector<std::unique_ptr<ON_Curve>> edges;
    for (int i = 0; i < in.m_E.Count(); ++i) {
        const ON_BrepEdge& e = in.m_E[i];
        if (e.m_edge_index < 0 || e.TrimCount() != 1) continue;
        if (ON_Curve* c = e.DuplicateCurve()) edges.push_back(std::unique_ptr<ON_Curve>(c));
    }
    std::vector<std::unique_ptr<ON_Curve>> loops;
    if (edges.empty()) return loops;
    std::vector<const ON_Curve*> raw;
    for (const auto& e : edges) raw.push_back(e.get());
    JoinResult joined = joinCurves(raw, tol);
    std::vector<bool> used(edges.size(), false);
    for (const auto& u : joined.used)
        for (int i : u) used[size_t(i)] = true;
    for (auto& j : joined.curves)
        if (j->IsClosed()) loops.push_back(std::move(j));
    for (size_t i = 0; i < edges.size(); ++i)
        if (!used[i] && edges[i]->IsClosed()) loops.push_back(std::move(edges[i]));
    return loops;
}

std::vector<std::vector<size_t>> capGroups(const std::vector<const ON_Brep*>& breps, double tol)
{
    // Each object's planar openings, flattened into their plane.
    struct Opening {
        size_t object;
        ON_Plane plane;
        std::vector<ON_2dPoint> poly;
    };
    std::vector<Opening> openings;
    for (size_t i = 0; i < breps.size(); ++i)
        for (const auto& l : openingLoops(*breps[i], tol)) {
            ON_Plane pl;
            if (!l->IsPlanar(&pl, tol)) continue;
            openings.push_back({i, pl, flatPolygon(*l, pl)});
        }
    // Objects whose openings lie in one plane, one inside the other, belong together.
    std::vector<size_t> parent(breps.size());
    for (size_t i = 0; i < parent.size(); ++i) parent[i] = i;
    auto root = [&](size_t i) {
        while (parent[i] != i) i = parent[i] = parent[parent[i]];
        return i;
    };
    for (size_t a = 0; a < openings.size(); ++a)
        for (size_t b = a + 1; b < openings.size(); ++b) {
            const Opening &A = openings[a], &B = openings[b];
            if (A.object == B.object || !samePlane(A.plane, B.plane, tol)) continue;
            // B's points in A's plane coordinates, and the other way round.
            auto into = [](const Opening& from, const Opening& to) {
                double u = 0, v = 0;
                to.plane.ClosestPointTo(from.plane.PointAt(from.poly[0].x, from.poly[0].y), &u, &v);
                return ON_2dPoint(u, v);
            };
            if (inside(into(B, A), A.poly) || inside(into(A, B), B.poly)) parent[root(A.object)] = root(B.object);
        }
    std::map<size_t, std::vector<size_t>> groups;
    for (size_t i = 0; i < breps.size(); ++i) groups[root(i)].push_back(i);
    std::vector<std::vector<size_t>> out;
    for (auto& [r, g] : groups) out.push_back(g);
    std::sort(out.begin(), out.end());
    return out;
}

CapResult capPlanarHoles(const ON_Brep& in, double tol, bool outward)
{
    CapResult out;
    std::vector<std::unique_ptr<ON_Curve>> owned = openingLoops(in, tol);
    std::vector<const ON_Curve*> loops;
    for (const auto& l : owned) loops.push_back(l.get());
    out.openings = int(loops.size());
    if (loops.empty()) return out;

    // 2. Planar faces for them (nested loops in one plane become holes).
    PlanarSurfaces caps = planarSurfaces(loops, ON_3dVector::ZAxis, tol);
    out.nonPlanar = int(caps.nonPlanar);
    if (caps.breps.empty()) return out;

    // 3. Into the brep, sharing edges with the faces round each opening.
    auto b = std::make_unique<ON_Brep>(in);
    const int firstCap = b->m_F.Count();
    for (const auto& c : caps.breps) {
        b->Append(*c);
        out.capped += c->m_L.Count();
    }
    weld(*b, tol);
    orientFaces(*b);
    (void)firstCap;
    if (!b->IsValid()) {
        out.capped = 0;
        return out;
    }
    if (outward) finishSolid(*b);
    out.brep = std::move(b);
    return out;
}

std::vector<std::unique_ptr<ON_Brep>> explodeBrep(const ON_Brep& b, bool keepBroken)
{
    std::vector<std::unique_ptr<ON_Brep>> out;
    if (b.m_F.Count() < 2) return out;
    for (int fi = 0; fi < b.m_F.Count(); ++fi)
        if (ON_Brep* f = b.DuplicateFace(fi, false)) {
            if (keepBroken || f->IsValid()) out.push_back(std::unique_ptr<ON_Brep>(f));
            else delete f;
        }
    return out;
}

namespace {

struct OpenEdge {
    size_t brep;
    int edge = -1;
    ON_3dPoint a, b, mid, quarter;
    std::unique_ptr<ON_Curve> curve;
    ON_BoundingBox box;
};

std::vector<OpenEdge> openEdges(const ON_Brep& b, size_t index)
{
    std::vector<OpenEdge> out;
    for (int i = 0; i < b.m_E.Count(); ++i) {
        const ON_BrepEdge& e = b.m_E[i];
        if (e.m_edge_index < 0 || e.TrimCount() != 1) continue;
        const ON_Interval d = e.Domain();
        out.push_back({index, i, e.PointAtStart(), e.PointAtEnd(), e.PointAt(d.Mid()), e.PointAt(d.ParameterAt(0.25)),
                       std::unique_ptr<ON_Curve>(e.DuplicateCurve()), e.BoundingBox()});
    }
    return out;
}

// Whether two open edges lie on each other end to end (either way round).
bool sameEdge(const OpenEdge& x, const OpenEdge& y, double tol)
{
    const bool fwd = x.a.DistanceTo(y.a) <= tol && x.b.DistanceTo(y.b) <= tol;
    const bool rev = x.a.DistanceTo(y.b) <= tol && x.b.DistanceTo(y.a) <= tol;
    if (!fwd && !rev) return false;
    if (x.mid.DistanceTo(y.mid) > tol) {
        // The same curve can run on different parameters: then each middle lies on the other.
        if (x.mid.DistanceTo(y.curve->PointAt(closestParameter(*y.curve, x.mid))) > tol) return false;
        if (y.mid.DistanceTo(x.curve->PointAt(closestParameter(*x.curve, y.mid))) > tol) return false;
    }
    if (x.a.DistanceTo(x.b) <= tol) {
        // Closed edges: a point a quarter of the way along each lies on the other (not the other's own quarter point:
        // two curves of one circle can run on different parameters, as a fitted one does; markup 20261111-234600).
        auto on = [&](const ON_3dPoint& p, const OpenEdge& e) {
            return e.curve->PointAt(closestParameter(*e.curve, p)).DistanceTo(p) <= tol;
        };
        return on(x.quarter, y) && on(y.quarter, x);
    }
    return true;
}

// Whether two open edges touch along part of their length without matching end to end.
bool partlyOverlap(const OpenEdge& x, const OpenEdge& y, double tol)
{
    auto on = [&](const ON_3dPoint& p, const OpenEdge& e) {
        const double t = closestParameter(*e.curve, p);
        return e.curve->PointAt(t).DistanceTo(p) <= tol;
    };
    // Two points of one along the other (its middle and an end, or both ends) means they lie together.
    const int along = int(on(x.mid, y)) + int(on(y.mid, x));
    return along > 0 && (on(x.a, y) || on(x.b, y) || on(y.a, x) || on(y.b, x));
}

}  // namespace

JoinBrepsResult joinBreps(const std::vector<const ON_Brep*>& input, double tol)
{
    JoinBrepsResult out;
    const size_t n = input.size();
    // Edges that only partly lie on each other (one surface's edge longer than its neighbour's): split
    // them where the other's ends fall, so the shared parts match end to end and join.
    std::vector<const ON_Brep*> breps = input;
    std::vector<std::unique_ptr<ON_Brep>> splitCopies(n);
    {
        std::vector<std::vector<OpenEdge>> pre(n);
        for (size_t i = 0; i < n; ++i) pre[i] = openEdges(*input[i], i);
        std::vector<std::vector<std::pair<int, ON_3dPoint>>> cuts(n);
        auto inside = [&](const ON_3dPoint& p, const OpenEdge& e) {  // on e, away from its ends
            if (p.DistanceTo(e.a) <= tol || p.DistanceTo(e.b) <= tol) return false;
            return e.curve->PointAt(closestParameter(*e.curve, p)).DistanceTo(p) <= tol;
        };
        for (size_t i = 0; i < n; ++i)
            for (size_t j = 0; j < n; ++j) {
                if (i == j) continue;
                for (const OpenEdge& x : pre[i])
                    for (const OpenEdge& y : pre[j]) {
                        ON_BoundingBox bx = x.box;
                        bx.m_min -= ON_3dVector(tol, tol, tol);
                        bx.m_max += ON_3dVector(tol, tol, tol);
                        if (!bx.Intersection(y.box) || !partlyOverlap(x, y, tol)) continue;
                        for (const ON_3dPoint& p : {y.a, y.b})
                            if (inside(p, x)) cuts[i].push_back({x.edge, p});
                    }
            }
        for (size_t i = 0; i < n; ++i) {
            if (cuts[i].empty()) continue;
            SplitResult r = splitFaces(*input[i], {}, tol, cuts[i]);
            if (r.brep && r.brep->IsValid()) {
                splitCopies[i] = std::move(r.brep);
                breps[i] = splitCopies[i].get();
            }
        }
    }
    std::vector<std::vector<OpenEdge>> edges(n);
    for (size_t i = 0; i < n; ++i) edges[i] = openEdges(*breps[i], i);
    std::vector<size_t> parent(n);
    for (size_t i = 0; i < n; ++i) parent[i] = i;
    auto root = [&](size_t i) {
        while (parent[i] != i) i = parent[i] = parent[parent[i]];
        return i;
    };
    for (size_t i = 0; i < n; ++i)
        for (size_t j = i + 1; j < n; ++j) {
            ON_BoundingBox bi = breps[i]->BoundingBox(), bj = breps[j]->BoundingBox();
            bi.m_min -= ON_3dVector(tol, tol, tol);
            bi.m_max += ON_3dVector(tol, tol, tol);
            if (!bi.Intersection(bj)) continue;
            bool matched = false, partial = false;
            for (const OpenEdge& x : edges[i])
                for (const OpenEdge& y : edges[j]) {
                    // Edges whose boxes do not meet cannot touch (cheap; the overlap test is not).
                    ON_BoundingBox bx = x.box;
                    bx.m_min -= ON_3dVector(tol, tol, tol);
                    bx.m_max += ON_3dVector(tol, tol, tol);
                    if (!bx.Intersection(y.box)) continue;
                    if (sameEdge(x, y, tol)) matched = true;
                    else if (!matched && !partial && partlyOverlap(x, y, tol)) partial = true;
                }
            if (matched) parent[root(i)] = root(j);
            else if (partial) ++out.partial;
        }
    std::map<size_t, std::vector<int>> groups;
    for (size_t i = 0; i < n; ++i) groups[root(i)].push_back(int(i));
    for (auto& [r, g] : groups) {
        if (g.size() < 2) continue;
        auto b = std::make_unique<ON_Brep>(*breps[size_t(g[0])]);
        for (size_t k = 1; k < g.size(); ++k) b->Append(*breps[size_t(g[k])]);
        weld(*b, tol);
        orientFaces(*b);
        if (!b->IsValid()) continue;
        finishSolid(*b);
        out.breps.push_back(std::move(b));
        out.used.push_back(g);
    }
    return out;
}

namespace {

double halfSquare(const ON_Surface& s, const ON_3dPoint& p, double u, double v) { return 0.5 * (s.PointAt(u, v) - p).LengthSquared(); }

}  // namespace

double nearestOnSurfaceNear(const ON_Surface& s, const ON_3dPoint& p, double& u, double& v)
{
    // Newton steps on the squared distance (with its second derivatives where it curves upward, else Gauss-Newton),
    // each halved until the distance drops and kept inside the domain. A plain Gauss-Newton step overshoots far from a
    // curved surface (on a sphere by 1 + distance / radius) and could end on the domain's edge at the wrong place.
    const ON_Interval du = s.Domain(0), dv = s.Domain(1);
    u = std::clamp(u, du.Min(), du.Max()), v = std::clamp(v, dv.Min(), dv.Max());
    double f = halfSquare(s, p, u, v);
    for (int it = 0; it < 60; ++it) {
        ON_3dPoint q;
        ON_3dVector su, sv, suu, suv, svv;
        if (!s.Ev2Der(u, v, q, su, sv, suu, suv, svv)) break;
        const ON_3dVector r = q - p;
        const double gu = r * su, gv = r * sv;
        double a = su * su + r * suu, b = su * sv + r * suv, c = sv * sv + r * svv;
        if (a <= 0 || c <= 0 || a * c - b * b <= 0) a = su * su, b = su * sv, c = sv * sv;
        const double det = a * c - b * b;
        if (std::abs(det) < 1e-300) break;
        double stepU = -(c * gu - b * gv) / det, stepV = -(a * gv - b * gu) / det;
        bool moved = false;
        for (int h = 0; h < 40; ++h) {
            const double nu = std::clamp(u + stepU, du.Min(), du.Max()), nv = std::clamp(v + stepV, dv.Min(), dv.Max());
            const double nf = halfSquare(s, p, nu, nv);
            if (nf < f) {
                moved = std::abs(nu - u) + std::abs(nv - v) > 1e-15 * (du.Length() + dv.Length());
                u = nu, v = nv, f = nf;
                break;
            }
            stepU *= 0.5, stepV *= 0.5;
        }
        if (!moved) break;
    }
    return std::sqrt(2 * f);
}

double nearestOnSurface(const ON_Surface& s, const ON_3dPoint& p, double& u, double& v)
{
    // From the best few of a 10 x 10 grid of samples.
    const ON_Interval du = s.Domain(0), dv = s.Domain(1);
    const int n = 10;
    std::vector<std::pair<double, std::pair<double, double>>> starts;
    starts.reserve(n * n);
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j) {
            const double a = du.ParameterAt((i + 0.5) / n), b = dv.ParameterAt((j + 0.5) / n);
            starts.push_back({halfSquare(s, p, a, b), {a, b}});
        }
    std::partial_sort(starts.begin(), starts.begin() + 4, starts.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
    double best = 1e300;
    for (int k = 0; k < 4; ++k) {
        double a = starts[size_t(k)].second.first, b = starts[size_t(k)].second.second;
        const double d = nearestOnSurfaceNear(s, p, a, b);
        if (d < best) best = d, u = a, v = b;
    }
    return best;
}

bool surfaceOnLine(const ON_Surface& srf, const ON_Line& line, double& u, double& v)
{
    ON_3dVector dir = line.Direction();
    if (!dir.Unitize()) return false;
    const ON_Interval du = srf.Domain(0), dv = srf.Domain(1);
    const auto across = [&](ON_3dVector w) { return w - (w * dir) * dir; };
    for (int it = 0; it < 30; ++it) {
        ON_3dPoint p;
        ON_3dVector su, sv;
        if (!srf.Ev1Der(u, v, p, su, sv)) return false;
        const ON_3dVector r = across(p - line.from), a = across(su), b = across(sv);
        const double aa = a * a, ab = a * b, bb = b * b, ar = a * r, br = b * r, det = aa * bb - ab * ab;
        if (std::abs(det) < 1e-30) return false;
        const double dU = (-ar * bb + br * ab) / det, dV = (-br * aa + ar * ab) / det;
        u = std::clamp(u + dU, du.Min(), du.Max());
        v = std::clamp(v + dV, dv.Min(), dv.Max());
        if (std::abs(dU) < 1e-12 * (1 + du.Length()) && std::abs(dV) < 1e-12 * (1 + dv.Length())) break;
    }
    const ON_3dPoint p = srf.PointAt(u, v);
    return across(p - line.from).Length() <= 1e-6 * (1 + p.DistanceTo(line.from));
}

ON_3dPoint ontoSurfaceAlong(const ON_Surface& s, const ON_Line& ray, const ON_3dPoint& approx)
{
    double u = 0, v = 0;
    nearestOnSurface(s, approx, u, v);
    if (!surfaceOnLine(s, ray, u, v)) return approx;
    const ON_3dPoint p = s.PointAt(u, v);
    // A start far off may settle on another sheet of the surface: keep it only if it is near the mesh point.
    return p.DistanceTo(approx) <= 0.25 * (1 + s.BoundingBox().Diagonal().Length()) ? p : approx;
}

}  // namespace dn

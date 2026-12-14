// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "FilletEdge.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>

#include "core/CurveMath.h"
#include "core/Cutting.h"
#include "core/Hole.h"
#include "core/Meshing.h"
#include "core/OffsetSrf.h"
#include "core/Rebuild.h"
#include "core/SurfaceIntersect.h"
#include "core/SurfaceTools.h"
#include "core/Sweep.h"

namespace dn {

namespace {

ON_3dVector frontNormal(const ON_BrepFace& f, double u, double v)
{
    ON_3dVector n = f.SurfaceOf()->NormalAt(u, v);
    return f.m_bRev ? -n : n;
}

// A copy of the surface grown by `grow` of its size on every side (so the rolling ball can run past the
// edge's ends and be cut there by the neighbouring faces).
std::unique_ptr<ON_Surface> grown(const ON_Surface& s, double grow)
{
    std::unique_ptr<ON_Surface> g(s.DuplicateSurface());
    for (int dir = 0; dir < 2; ++dir) {
        if (g->IsClosed(dir)) continue;
        const ON_Interval d = g->Domain(dir);
        const double e = grow * d.Length();
        if (!g->Extend(dir, ON_Interval(d.Min() - e, d.Max() + e))) {
            // A NURBS form can be grown when the original kind cannot.
            auto* n = new ON_NurbsSurface();
            if (!g->GetNurbForm(*n) || !n->Extend(dir, ON_Interval(d.Min() - e, d.Max() + e))) {
                delete n;
                continue;
            }
            g.reset(n);
        }
    }
    return g;
}

std::unique_ptr<ON_Brep> brepOf(std::unique_ptr<ON_Surface> s)
{
    std::unique_ptr<ON_Brep> b(ON_Brep::New());
    ON_Surface* raw = s.release();
    if (!b->Create(raw)) {
        delete raw;
        return nullptr;
    }
    return b;
}

// A point well inside a face: the middle of its largest display mesh cell.
ON_3dPoint insidePoint(const ON_Brep& b, int fi)
{
    std::unique_ptr<ON_Brep> one(b.DuplicateFace(fi, false));
    if (!one) return ON_3dPoint::UnsetPoint;
    const DisplayMesh m = meshBrep(*one);
    ON_3dPoint best = ON_3dPoint::UnsetPoint;
    double bestA = -1;
    for (const auto& q : m.faces) {
        const ON_3dPoint a = m.vertices[size_t(q[0])], b2 = m.vertices[size_t(q[1])], c = m.vertices[size_t(q[2])],
                         d = m.vertices[size_t(q[3])];
        const double area = ON_CrossProduct(b2 - a, c - a).Length() + (q[2] != q[3] ? ON_CrossProduct(c - a, d - a).Length() : 0);
        if (area > bestA) bestA = area, best = q[2] != q[3] ? 0.25 * (a + b2 + c + d) : (a + b2 + c) / 3.0;
    }
    return best;
}

// The parameter of `c` nearest `p` (coarse samples, then Newton).
double nearestParamOn(const ON_Curve& c, const ON_3dPoint& p)
{
    const ON_Interval d = c.Domain();
    const int n = 32 * std::max(1, c.SpanCount());
    double best = d.Min(), bestD = 1e300;
    for (int i = 0; i <= n; ++i) {
        const double t = d.ParameterAt(double(i) / n);
        const double dd = c.PointAt(t).DistanceTo(p);
        if (dd < bestD) bestD = dd, best = t;
    }
    double t = best;
    for (int it = 0; it < 30; ++it) {
        ON_3dPoint q;
        ON_3dVector d1, d2;
        if (!c.Ev2Der(t, q, d1, d2)) break;
        const ON_3dVector r = q - p;
        const double f = r * d1, df = d1 * d1 + r * d2;
        if (std::abs(df) < 1e-300) break;
        t = std::clamp(t - f / df, d.Min(), d.Max());
    }
    return c.PointAt(t).DistanceTo(p) <= bestD ? t : best;
}

// The point of `s` nearest `p` by Newton from (u, v): like nearestOnSurfaceSeeded, but in a closed
// direction (round a cylinder) the parameter wraps round instead of stopping at the seam.
void footOn(const ON_Surface& s, const ON_3dPoint& p, double& u, double& v)
{
    const ON_Interval du = s.Domain(0), dv = s.Domain(1);
    const bool cu = s.IsClosed(0), cv = s.IsClosed(1);
    auto wrap = [](double x, const ON_Interval& d) {
        const double L = d.Length();
        while (x < d.Min()) x += L;
        while (x > d.Max()) x -= L;
        return x;
    };
    for (int it = 0; it < 40; ++it) {
        ON_3dPoint q;
        ON_3dVector su, sv;
        if (!s.Ev1Der(u, v, q, su, sv)) break;
        const ON_3dVector r = q - p;
        const double A = su * su, B = su * sv, Cc = sv * sv, E = -(r * su), F = -(r * sv);
        const double det = A * Cc - B * B;
        if (std::abs(det) < 1e-300) break;
        const double du_ = (E * Cc - B * F) / det, dv_ = (A * F - B * E) / det;
        const double nu = cu ? wrap(u + du_, du) : std::clamp(u + du_, du.Min(), du.Max());
        const double nv = cv ? wrap(v + dv_, dv) : std::clamp(v + dv_, dv.Min(), dv.Max());
        const bool done = std::abs(du_) + std::abs(dv_) < 1e-15 * (du.Length() + dv.Length());
        u = nu, v = nv;
        if (done) break;
    }
}

// A fitted chamfer that came out flat with straight sides (between two planes) as the plane through its
// four corners, 2 x 2 control points, over the same domain.
std::unique_ptr<ON_Brep> lightened(std::unique_ptr<ON_Brep> b, double tol)
{
    if (!b || b->m_F.Count() != 1) return b;
    const ON_Surface& S = *b->m_F[0].SurfaceOf();
    const ON_NurbsSurface* ns = ON_NurbsSurface::Cast(&S);
    if (!ns || ns->Order(0) != 2 || ns->CVCount(0) != 2 || ns->IsRational() || !S.IsPlanar(nullptr, tol)) return b;
    for (int k = 0; k < 2; ++k) {
        std::unique_ptr<ON_Curve> side(S.IsoCurve(1, S.Domain(0)[k]));
        if (!side || !side->IsLinear(tol)) return b;
    }
    const ON_Interval du = S.Domain(0), dv = S.Domain(1);
    auto* flat = new ON_NurbsSurface(3, false, 2, 2, 2, 2);
    flat->SetKnot(0, 0, du.Min()), flat->SetKnot(0, 1, du.Max());
    flat->SetKnot(1, 0, dv.Min()), flat->SetKnot(1, 1, dv.Max());
    for (int i = 0; i < 2; ++i)
        for (int j = 0; j < 2; ++j) flat->SetCV(i, j, S.PointAt(du[i], dv[j]));
    std::unique_ptr<ON_Brep> out(ON_Brep::New());
    if (!out->Create(flat)) {
        delete flat;
        return b;
    }
    return out;
}

// A ball rolled between two surfaces: its centre runs where the surfaces, grown by `grow` (less if a
// grown free-form surface folds when moved) and moved `o1`, `o2` along their own normals (the radius,
// towards the ball), meet; the curve of that meeting nearest `near` is taken (none farther than
// `maxDist`). Feet on both grown surfaces for any point of it, and the fillet surface
// (arcs from the first surface's foot to the second's; u over 0..1 across, v the centre's parameter).
struct Ball {
    struct Foot {
        double s, u1, v1, u2, v2;
    };
    std::unique_ptr<ON_Curve> C;
    std::unique_ptr<ON_Surface> G1, G2;
    std::vector<Foot> table;
    std::unique_ptr<ON_Brep> fillet;
    bool straight = false;  // a chamfer: straight sections from foot to foot instead of arcs
    // BlendEdge (docs/commands/blend_edge.md): instead of the arc, a quintic from foot to foot whose first three and last
    // three control points lie along the faces (towards where the faces' tangents meet): no curvature where it leaves
    // a flat face.
    bool blend = false;
    // The section at the centre's parameter s (round a closed path, s wraps): the arc round the centre
    // from the first surface's foot to the second's, one rational quadratic span (so all are alike).
    ON_NurbsCurve section(double s) const
    {
        const ON_Interval cd = C->Domain();
        if (C->IsClosed()) s = cd.Min() + std::fmod(s - cd.Min() + 4 * cd.Length(), cd.Length());
        ON_3dPoint P1, P2;
        ON_2dPoint q1, q2;
        feet(s, P1, P2, q1, q2);
        if (straight) {
            ON_NurbsCurve line(3, false, 2, 2);
            line.m_knot[0] = 0;
            line.m_knot[1] = 1;
            line.SetCV(0, P1);
            line.SetCV(1, P2);
            return line;
        }
        const ON_3dPoint c = C->PointAt(s);
        ON_3dVector a = P1 - c, b = P2 - c;
        const double r = 0.5 * (a.Length() + b.Length());
        a.Unitize();
        b.Unitize();
        const double cosT = std::clamp(a * b, -0.999, 1.0);
        const double half = 0.5 * std::acos(cosT);
        ON_3dVector mid = a + b;
        mid.Unitize();
        const ON_3dPoint M = c + (r / std::cos(half)) * mid;
        if (blend) {  // M is where the faces' tangents at the feet meet
            ON_NurbsCurve q(3, false, 6, 6);
            for (int k = 0; k < 5; ++k) q.m_knot[k] = 0;
            for (int k = 5; k < 10; ++k) q.m_knot[k] = 1;
            q.SetCV(0, P1);
            q.SetCV(1, P1 + 0.35 * (M - P1));
            q.SetCV(2, P1 + 0.7 * (M - P1));
            q.SetCV(3, P2 + 0.7 * (M - P2));
            q.SetCV(4, P2 + 0.35 * (M - P2));
            q.SetCV(5, P2);
            return q;
        }
        ON_NurbsCurve arc(3, true, 3, 3);
        arc.m_knot[0] = arc.m_knot[1] = 0;
        arc.m_knot[2] = arc.m_knot[3] = 1;
        const double wt = std::cos(half);
        arc.SetCV(0, ON_4dPoint(P1.x, P1.y, P1.z, 1));
        arc.SetCV(1, ON_4dPoint(M.x * wt, M.y * wt, M.z * wt, wt));
        arc.SetCV(2, ON_4dPoint(P2.x, P2.y, P2.z, 1));
        return arc;
    }
    void feet(double s, ON_3dPoint& P1, ON_3dPoint& P2, ON_2dPoint& q1, ON_2dPoint& q2) const
    {
        size_t k = size_t(std::lower_bound(table.begin(), table.end(), s, [](const Foot& f, double x) { return f.s < x; }) - table.begin());
        k = std::min(k, table.size() - 1);
        double a1 = table[k].u1, b1 = table[k].v1, a2 = table[k].u2, b2 = table[k].v2;
        const ON_3dPoint c = C->PointAt(s);
        footOn(*G1, c, a1, b1);
        footOn(*G2, c, a2, b2);
        P1 = G1->PointAt(a1, b1);
        P2 = G2->PointAt(a2, b2);
        q1 = ON_2dPoint(a1, b1);
        q2 = ON_2dPoint(a2, b2);
    }
};

// The surface without the last tenth next to any side that collapses to a point; null if it has none.
std::unique_ptr<ON_Surface> shortOfPoints(const ON_Surface& s)
{
    std::unique_ptr<ON_Surface> out;
    for (int side = 0; side < 4; ++side) {  // south, east, north, west
        if (!s.IsSingular(side)) continue;
        if (!out) out.reset(s.DuplicateSurface());
        const int dir = (side == 1 || side == 3) ? 0 : 1;
        const ON_Interval d = out->Domain(dir);
        const bool atEnd = side == 1 || side == 2;
        const ON_Interval keep(atEnd ? d.Min() : d.ParameterAt(0.1), atEnd ? d.ParameterAt(0.9) : d.Max());
        if (!out->Trim(dir, keep)) return nullptr;
    }
    return out;
}

bool rollBall(const ON_Surface& S1, double o1, const ON_Surface& S2, double o2, const ON_3dPoint& near, double grow,
              double maxDist, double tol, Ball& ball, std::string& why, bool fitWhole = true, bool straight = false, bool openEdge = false)
{
    ball.straight = straight;
    // The ball's centre runs where the two surfaces, moved R towards it (and grown), meet. A free-form
    // surface grown far can bend wildly and fold when moved: then grow it less.
    std::unique_ptr<ON_Surface> O1, O2;
    auto moved = [&](const ON_Surface& A, const ON_Surface& B) {
        for (double g : {grow, 0.3, 0.1, 0.0}) {
            if (g > grow) continue;
            ball.G1 = grown(A, g);
            ball.G2 = grown(B, g);
            std::string w;
            O1 = offsetSurface(*ball.G1, o1, tol, w);
            O2 = offsetSurface(*ball.G2, o2, tol, w);
            if (O1 && O2) return true;
        }
        return false;
    };
    if (!moved(S1, S2)) {
        // A surface narrowing to a point (a cone) has no offset at that point: use it short of the point.
        const std::unique_ptr<ON_Surface> a = shortOfPoints(S1), b = shortOfPoints(S2);
        if (a || b) moved(a ? *a : S1, b ? *b : S2);
    }
    const std::unique_ptr<ON_Surface>&G1 = ball.G1, &G2 = ball.G2;
    if (!O1 || !O2) {
        why = "The radius is too large for the faces' curvature here.";
        return false;
    }
    auto B1 = brepOf(std::move(O1)), B2 = brepOf(std::move(O2));
    if (!B1 || !B2) {
        why = "The faces could not be moved for the fillet.";
        return false;
    }
    SurfaceHits hits = intersectBreps(*B1, *B2, 0.1 * tol);
    std::unique_ptr<ON_Curve>& C = ball.C;
    double bestD = 1e300;
    for (auto& c : hits.curves) {
        const double d = c->PointAt(nearestParamOn(*c, near)).DistanceTo(near);
        if (d < bestD) bestD = d, C = std::move(c);
    }
    if (!C || bestD > maxDist) {
        why = "The radius is too large: the ball does not fit between the faces here.";
        return false;
    }
    // Card 77L (A2, the rim between two spheres, in two edges because it crosses a seam): a path closing on itself starts
    // anywhere, maybe within this edge's stretch, which would then be cut there: it starts opposite the edge's middle.
    if (openEdge && C->IsClosed()) {
        const ON_Interval d = C->Domain();
        double far = nearestParamOn(*C, near) + 0.5 * d.Length();
        if (far > d.Max()) far -= d.Length();
        C->ChangeClosedCurveSeam(far);
    }
    const ON_Interval cd = C->Domain();
    // Foot points of the ball on the two (grown) faces, as functions of the centre's parameter; a table
    // of them seeds Newton for any parameter.
    const int N = 64 * std::max(1, C->SpanCount());
    using Foot = Ball::Foot;
    std::vector<Foot>& table = ball.table;
    double u1 = 0, v1 = 0, u2 = 0, v2 = 0;
    nearestOnSurface(*G1, near, u1, v1);
    nearestOnSurface(*G2, near, u2, v2);
    {
        double a1 = u1, b1 = v1, a2 = u2, b2 = v2;
        // Start from the end nearest to where the middle's feet are known, walking both ways.
        const double sm = nearestParamOn(*C, near);
        std::vector<Foot> fwd, back;
        auto at = [&](double s, double& pu1, double& pv1, double& pu2, double& pv2) {
            const ON_3dPoint c = C->PointAt(s);
            footOn(*G1, c, pu1, pv1);
            footOn(*G2, c, pu2, pv2);
            return Foot{s, pu1, pv1, pu2, pv2};
        };
        for (int i = 0; i <= N; ++i) {
            const double s = sm + (cd.Max() - sm) * i / N;
            fwd.push_back(at(s, a1, b1, a2, b2));
        }
        a1 = u1, b1 = v1, a2 = u2, b2 = v2;
        for (int i = 1; i <= N; ++i) {
            const double s = sm - (sm - cd.Min()) * i / N;
            back.push_back(at(s, a1, b1, a2, b2));
        }
        table.assign(back.rbegin(), back.rend());
        table.insert(table.end(), fwd.begin(), fwd.end());
    }
    auto section = [&](double s) { return ball.section(s); };
    if (!fitWhole) return true;
    ball.fillet = lightened(fitSectionsAlong(section, cd.Min(), cd.Max(), {cd.Min(), cd.Max()}, 0.5 * tol), tol);
    if (!ball.fillet) {
        why = "The fillet surface could not be made.";
        return false;
    }
    return true;
}

// One chosen edge: its two faces, the ball's side and radius.
struct EdgeSetup {
    int ei = -1, f1 = -1, f2 = -1;
    bool convex = true;
    double R = 0, side = -1;
    ON_3dPoint m;            // the edge's middle
    ON_3dVector dirAt[2];    // the edge's direction at its start and end vertices
};

bool setupEdge(const ON_Brep& B, int ei, double size, bool chamfer, EdgeSetup& es, std::string& why, std::string& note)
{
    const ON_BrepEdge& E = B.m_E[ei];
    if (E.m_ti.Count() == 1) {
        why = "That edge belongs to one surface only (the surfaces are not joined): join them first with Join, then fillet the edge.";
        return false;
    }
    if (E.m_ti.Count() != 2) {
        why = "The edge is not between two faces.";
        return false;
    }
    const ON_BrepTrim& T1 = B.m_T[E.m_ti[0]];
    const ON_BrepTrim& T2 = B.m_T[E.m_ti[1]];
    es.ei = ei;
    es.f1 = T1.FaceIndexOf(), es.f2 = T2.FaceIndexOf();
    if (es.f1 == es.f2) {
        why = "The edge is a seam of one face.";
        return false;
    }
    const ON_BrepFace &F1 = B.m_F[es.f1], &F2 = B.m_F[es.f2];
    const ON_Surface &S1 = *F1.SurfaceOf(), &S2 = *F2.SurfaceOf();
    // At the middle of the edge: the faces' outward normals and the way into the first face.
    const double em = E.Domain().Mid();
    es.m = E.PointAt(em);
    double u1, v1, u2, v2;
    nearestOnSurface(S1, es.m, u1, v1);
    nearestOnSurface(S2, es.m, u2, v2);
    const ON_3dVector n1 = frontNormal(F1, u1, v1), n2 = frontNormal(F2, u2, v2);
    if (n1 * n2 > std::cos(ON_PI / 180)) {
        why = "The faces meet smoothly at this edge; there is nothing to round.";
        return false;
    }
    ON_3dVector along = E.TangentAt(em);
    if (T1.m_bRev3d) along = -along;
    // The face lies to the left of its trim, seen from the surface's own normal.
    ON_3dVector into1 = ON_CrossProduct(S1.NormalAt(u1, v1), along);
    into1.Unitize();
    es.convex = n2 * into1 < 0;
    es.side = es.convex ? -1.0 : 1.0;  // the ball's side, along the outward normals
    es.dirAt[0] = E.TangentAt(E.Domain().Min());
    es.dirAt[1] = E.TangentAt(E.Domain().Max());
    // A chamfer: the ball whose feet lie `size` from the edge on both faces, from the angle the ball's
    // arc spans (the angle between the normals) at the edge's middle: d = r tan(angle / 2).
    es.R = size;
    auto arcAngle = [&](double t) {
        const ON_3dPoint p = E.PointAt(t);
        double a1 = u1, b1 = v1, a2 = u2, b2 = v2;
        nearestOnSurfaceSeeded(S1, p, a1, b1);
        nearestOnSurfaceSeeded(S2, p, a2, b2);
        return std::acos(std::clamp(frontNormal(F1, a1, b1) * frontNormal(F2, a2, b2), -1.0, 1.0));
    };
    if (chamfer) {
        es.R = size / std::tan(0.5 * arcAngle(em));
        if (!E.IsClosed()) {
            // Where the faces' angle changes along the edge, the distances drift away from the middle's.
            double lo = size, hi = size;
            for (double f : {0.02, 0.98}) {
                const double d = es.R * std::tan(0.5 * arcAngle(E.Domain().ParameterAt(f)));
                lo = std::min(lo, d), hi = std::max(hi, d);
            }
            if (hi - lo > 0.01 * size) {
                char buf[160];
                std::snprintf(buf, sizeof buf, "the faces' angle changes along an edge: the chamfer is %.3g to %.3g wide there.", lo, hi);
                note = buf;
            }
        }
    }
    return true;
}

// How the chosen edges meet at a vertex (docs/commands/fillet_corners.md): one edge (its end is cut by the
// other faces there), two running on smoothly, two meeting at an angle with a third edge left sharp
// (the fillets cut each other), three meeting (a corner piece of the ball, or a flat triangle).
enum class Meet { One, Smooth, Two, Three };

// The faces around a vertex.
std::vector<int> facesAt(const ON_Brep& B, int vtx)
{
    std::vector<int> fs;
    const ON_BrepVertex& V = B.m_V[vtx];
    for (int vi = 0; vi < V.m_ei.Count(); ++vi) {
        const ON_BrepEdge& e = B.m_E[V.m_ei[vi]];
        for (int ti = 0; ti < e.m_ti.Count(); ++ti) {
            const int f = B.m_T[e.m_ti[ti]].FaceIndexOf();
            if (std::find(fs.begin(), fs.end(), f) == fs.end()) fs.push_back(f);
        }
    }
    return fs;
}

int edgeCountAt(const ON_Brep& B, int vtx)
{
    std::vector<int> es;
    const ON_BrepVertex& V = B.m_V[vtx];
    for (int vi = 0; vi < V.m_ei.Count(); ++vi)
        if (std::find(es.begin(), es.end(), V.m_ei[vi]) == es.end()) es.push_back(V.m_ei[vi]);
    return int(es.size());
}

// The chosen edges (indices into `edges`) at each vertex they share, and how they meet; empty `why` if all
// can be done.
struct Corners {
    std::map<int, std::vector<size_t>> at;  // vertex -> chosen edges there (two or more)
    std::map<int, Meet> meet;
    std::string why;
    std::vector<int> bad;  // chosen edges at corners that cannot be done
};

Corners findCorners(const ON_Brep& B, const std::vector<int>& edges, const std::vector<EdgeSetup>* setups)
{
    Corners out;
    std::map<int, std::vector<size_t>> at;
    for (size_t i = 0; i < edges.size(); ++i) {
        const ON_BrepEdge& E = B.m_E[edges[i]];
        if (E.IsClosed() || E.m_vi[0] == E.m_vi[1]) continue;
        for (int k = 0; k < 2; ++k) at[E.m_vi[k]].push_back(i);
    }
    auto sameFaces = [&](size_t i, size_t j) {
        const ON_BrepEdge &E = B.m_E[edges[i]], &F = B.m_E[edges[j]];
        if (E.m_ti.Count() != 2 || F.m_ti.Count() != 2) return false;
        const int a = B.m_T[E.m_ti[0]].FaceIndexOf(), b = B.m_T[E.m_ti[1]].FaceIndexOf(), c = B.m_T[F.m_ti[0]].FaceIndexOf(), d = B.m_T[F.m_ti[1]].FaceIndexOf();
        return a != b && ((a == c && b == d) || (a == d && b == c));
    };
    auto dirAt = [&](size_t i, int vtx) {
        const ON_BrepEdge& E = B.m_E[edges[i]];
        ON_3dVector d = E.TangentAt(E.m_vi[0] == vtx ? E.Domain().Min() : E.Domain().Max());
        d.Unitize();
        return d;
    };
    auto refuse = [&](const std::vector<size_t>& list, const char* why) {
        if (out.why.empty()) out.why = why;
        for (size_t i : list)
            if (std::find(out.bad.begin(), out.bad.end(), edges[i]) == out.bad.end()) out.bad.push_back(edges[i]);
    };
    for (auto& [vtx, list] : at) {
        if (list.size() < 2) continue;
        if (list.size() > 3) {
            refuse(list, "More than three chosen edges meet at a corner; that is not done yet.");
            continue;
        }
        bool tangentPair = false;
        for (size_t a = 0; a < list.size(); ++a)
            for (size_t b = a + 1; b < list.size(); ++b)
                // Card 77L (A2): two edges between the same two faces are one rim cut where it crosses a seam; a fitted
                // intersection's ends can be some degrees off there.
                tangentPair = tangentPair || std::abs(dirAt(list[a], vtx) * dirAt(list[b], vtx)) > std::cos((sameFaces(list[a], list[b]) ? 10 : 1) * ON_PI / 180);
        if (setups) {
            bool mixed = false;
            for (size_t i : list) mixed = mixed || (*setups)[i].convex != (*setups)[list[0]].convex;
            if (mixed) {
                refuse(list, "Outer and inner edges meet at a corner; that is not done yet.");
                continue;
            }
        }
        const int count = edgeCountAt(B, vtx);
        if (list.size() == 2 && tangentPair) out.meet[vtx] = Meet::Smooth;
        else if (list.size() == 2 && count == 3) out.meet[vtx] = Meet::Two;
        else if (list.size() == 3 && count == 3 && !tangentPair) out.meet[vtx] = Meet::Three;
        else {
            refuse(list, "These chosen edges meet at a corner with more edges than can be done yet.");
            continue;
        }
        if (setups && out.meet[vtx] == Meet::Three) {
            double lo = 1e300, hi = 0;
            for (size_t i : list) lo = std::min(lo, (*setups)[i].R), hi = std::max(hi, (*setups)[i].R);
            if (hi - lo > 1e-6 * hi) {
                refuse(list, "Three edges between faces at different angles meet at a corner; chamfering that is not done yet.");
                continue;
            }
        }
        out.at[vtx] = list;
    }
    return out;
}

// Card 36B (docs/commands/batch36_gaps.md): blend strips that run on into each other (edges meeting smoothly) made to
// meet G2. Each strip is fitted on its own, so at a joint their curvature along differed (a G2 tower top 54 m across:
// flat against radius 1e7 to 1e8, read as G1, 8 seams). An end's "jet": per control point of the section, its first and
// second derivative along the path (in the path's own direction). Each strip's end jet is taken from its sweep (the
// sections a little way in, one-sided differences), then the two jets at a joint are given the same curvature across
// (the mean of the two), and the strips' three end rows of control points set from them.
struct EndJet {
    std::vector<ON_3dVector> d1, d2;
    std::vector<ON_3dPoint> at;  // the section's control points at the end
};

bool sweepJet(const Ball& ball, double s, double dir, double length, int nu, EndJet& jet)
{
    const double h = 2e-3 * length;
    std::vector<ON_NurbsCurve> q;
    for (int k = 0; k < 4; ++k) q.push_back(ball.section(s + dir * k * h));
    for (const auto& c : q)
        if (c.CVCount() != nu || c.IsRational()) return false;
    jet.d1.assign(size_t(nu), ON_3dVector::ZeroVector), jet.d2.assign(size_t(nu), ON_3dVector::ZeroVector), jet.at.assign(size_t(nu), ON_3dPoint::Origin);
    for (int i = 0; i < nu; ++i) {
        ON_3dPoint f[4];
        for (int k = 0; k < 4; ++k) q[size_t(k)].GetCV(i, f[k]);
        jet.at[size_t(i)] = f[0];
        jet.d1[size_t(i)] = dir * (-11.0 * ON_3dVector(f[0]) + 18.0 * ON_3dVector(f[1]) - 9.0 * ON_3dVector(f[2]) + 2.0 * ON_3dVector(f[3])) / (6 * h);
        jet.d2[size_t(i)] = (2.0 * ON_3dVector(f[0]) - 5.0 * ON_3dVector(f[1]) + 4.0 * ON_3dVector(f[2]) - ON_3dVector(f[3])) / (h * h);
    }
    return true;
}

// Two jets at a joint given the same curvature across, column by column (matched by place: the sections may run
// either way): the mean of their curvature vectors, each keeping its own speed and its part along the path.
bool shareCurvature(EndJet& a, EndJet& b, double tol)
{
    const size_t n = a.d1.size();
    if (n == 0 || b.d1.size() != n) return false;
    bool same = a.at[0].DistanceTo(b.at[0]) <= 10 * tol, reversed = a.at[0].DistanceTo(b.at[n - 1]) <= 10 * tol;
    if (!same && !reversed) return false;
    for (size_t i = 0; i < n; ++i) {
        EndJet* jets[2] = {&a, &b};
        const size_t idx[2] = {i, same ? i : n - 1 - i};
        ON_3dVector t[2], k[2];
        for (int s = 0; s < 2; ++s) {
            const ON_3dVector d1 = jets[s]->d1[idx[s]], d2 = jets[s]->d2[idx[s]];
            const double sp = d1 * d1;
            if (!(sp > 0)) return false;
            t[s] = d1 / std::sqrt(sp);
            k[s] = (d2 - (d2 * t[s]) * t[s]) / sp;
        }
        const ON_3dVector mean = 0.5 * (k[0] + k[1]);
        for (int s = 0; s < 2; ++s) {
            const ON_3dVector d1 = jets[s]->d1[idx[s]], d2 = jets[s]->d2[idx[s]];
            ON_3dVector across = mean - (mean * t[s]) * t[s];
            jets[s]->d2[idx[s]] = across * (d1 * d1) + (d2 * t[s]) * t[s];
        }
    }
    return true;
}

// The strip's surface with its end rows set from the jets (`jets[0]` at s0, `[1]` at s1, null: that end as fitted),
// with shorter end spans until it lies within `tol` of the sections there. Null when it cannot.
std::unique_ptr<ON_Brep> endsFromJets(const ON_Brep& fillet, const Ball& ball, double s0, double s1, const EndJet* jets[2], double tol)
{
    const bool atLo = jets[0] != nullptr, atHi = jets[1] != nullptr;
    if (!(atLo || atHi) || fillet.m_F.Count() != 1) return nullptr;
    const auto* given = ON_NurbsSurface::Cast(fillet.m_F[0].SurfaceOf());
    if (!given || given->IsRational() || given->Order(1) != 4) return nullptr;
    const ON_Interval dv = given->Domain(1);
    if (std::abs(dv.Min() - s0) > 1e-9 * (s1 - s0) || std::abs(dv.Max() - s1) > 1e-9 * (s1 - s0)) return nullptr;
    const int nu = given->CVCount(0);
    for (int e = 0; e < 2; ++e)
        if (jets[e] && int(jets[e]->d1.size()) != nu) return nullptr;
    ON_NurbsSurface srf(*given);
    for (int round = 0; round < 8; ++round) {
        // Enough rows that the two ends' three rows do not overlap (a knot in the middle of the longest span).
        while (srf.CVCount(1) < (atLo && atHi ? 7 : 4)) {
            int best = 2;
            for (int k = 2; k + 1 < srf.KnotCount(1) - 2; ++k)
                if (srf.Knot(1, k + 1) - srf.Knot(1, k) > srf.Knot(1, best + 1) - srf.Knot(1, best)) best = k;
            if (!srf.InsertKnot(1, 0.5 * (srf.Knot(1, best) + srf.Knot(1, best + 1)), 1)) return nullptr;
        }
        ON_NurbsSurface out(srf);
        const int nv = out.CVCount(1), K = out.KnotCount(1);
        // Cubic along the path: C'(end) = 3 / a (P1 - P0), C''(end) = 6 / a ((P2 - P1) / b - (P1 - P0) / a).
        for (int i = 0; i < nu; ++i) {
            if (atLo) {
                const double a = out.Knot(1, 3) - s0, b = out.Knot(1, 4) - s0;
                ON_3dPoint P0;
                out.GetCV(i, 0, P0);
                const ON_3dVector D1 = jets[0]->d1[size_t(i)], D2 = jets[0]->d2[size_t(i)];
                const ON_3dPoint P1 = P0 + (a / 3) * D1;
                out.SetCV(i, 1, P1);
                out.SetCV(i, 2, P1 + b * ((a / 6) * D2 + D1 / 3));
            }
            if (atHi) {
                const double a = s1 - out.Knot(1, K - 4), b = s1 - out.Knot(1, K - 5);
                ON_3dPoint P0;
                out.GetCV(i, nv - 1, P0);
                const ON_3dVector D1 = -jets[1]->d1[size_t(i)], D2 = jets[1]->d2[size_t(i)];  // along the reversed path
                const ON_3dPoint P1 = P0 + (a / 3) * D1;
                out.SetCV(i, nv - 2, P1);
                out.SetCV(i, nv - 3, P1 + b * ((a / 6) * D2 + D1 / 3));
            }
        }
        // Still on the sections where the rows were changed?
        double worst = 0;
        for (int end = 0; end < 2; ++end) {
            if (!(end == 0 ? atLo : atHi)) continue;
            const double reach = end == 0 ? out.Knot(1, 4) - s0 : s1 - out.Knot(1, K - 5);
            for (int k = 1; k <= 12; ++k) {
                const double s = end == 0 ? s0 + reach * k / 12 : s1 - reach * k / 12;
                const ON_NurbsCurve sec = ball.section(s);
                for (int j = 0; j <= 8; ++j) {
                    const double u = out.Domain(0).ParameterAt(j / 8.0);
                    worst = std::max(worst, out.PointAt(u, s).DistanceTo(sec.PointAt(sec.Domain().ParameterAt(j / 8.0))));
                }
            }
        }
        if (worst <= tol) return brepOf(std::unique_ptr<ON_Surface>(new ON_NurbsSurface(out)));
        // Off: shorter end spans (a knot half way along each end's first span), then again.
        if (atLo && !srf.InsertKnot(1, 0.5 * (s0 + srf.Knot(1, 3)), 1)) return nullptr;
        if (atHi && !srf.InsertKnot(1, 0.5 * (s1 + srf.Knot(1, srf.KnotCount(1) - 4)), 1)) return nullptr;
    }
    return nullptr;
}

// Card 39C1 (docs/commands/batch39_plan.md, 39C item 1): the corner patch where three blended edges meet (a vertex
// blend). The three strips end in sections lying in planes through the corner ball's centre `c`, each a quintic from
// foot to foot. Seen from `c`, every direction w between the three feet (the ball's spherical triangle) is given a
// distance rho(w), and the patch is c + rho(w) w: on each section's plane rho is that section's own distance (so the
// patch runs exactly through it), and off it each section's strip is continued as it runs on (straight on, along the
// plane's normal: its distance divided by the cosine of the angle out of the plane). The three are mixed with weights
// that are the cubes of the other two planes' distances, so next to a section only its own strip counts up to second
// order: the patch meets each strip with the same tangent plane and curvature across (G2 on flat faces, where the strips
// are straight near the corner). The patch is fitted over the ball's (u, v) (`ball`, already cut down round the
// sections), so the sections' (u, v) on the ball are theirs on the patch too. Null, with `why`, when the fit is off.
struct CornerSection {
    ON_3dVector n, a, b;                 // the plane's normal (towards the patch), the first foot's direction, across
    std::vector<double> theta, rho;      // the section's direction (angle from a towards b) and distance, in order
    double at(double t) const
    {
        const size_t n_ = theta.size();
        if (t <= theta.front()) {
            const double slope = (rho[1] - rho[0]) / std::max(theta[1] - theta[0], 1e-12);
            return rho[0] + slope * (t - theta[0]);
        }
        if (t >= theta.back()) {
            const double slope = (rho[n_ - 1] - rho[n_ - 2]) / std::max(theta[n_ - 1] - theta[n_ - 2], 1e-12);
            return rho[n_ - 1] + slope * (t - theta[n_ - 1]);
        }
        const size_t k = size_t(std::upper_bound(theta.begin(), theta.end(), t) - theta.begin());
        const double f = (t - theta[k - 1]) / std::max(theta[k] - theta[k - 1], 1e-15);
        return rho[k - 1] + f * (rho[k] - rho[k - 1]);
    }
};

std::unique_ptr<ON_Surface> blendCornerPatch(const ON_Surface& ball, const ON_3dPoint& c, double R, const std::vector<ON_NurbsCurve>& sections,
                                             const std::vector<ON_3dPoint>& feet, double tol, std::string& why)
{
    std::vector<CornerSection> cs;
    for (const auto& q : sections) {
        CornerSection s;
        const ON_3dPoint P1 = q.PointAtStart(), P2 = q.PointAtEnd();
        s.n = ON_CrossProduct(P1 - c, P2 - c);
        if (!s.n.Unitize()) return nullptr;
        // Towards the foot that is not on this section.
        for (const auto& f : feet)
            if (f.DistanceTo(P1) > 10 * tol && f.DistanceTo(P2) > 10 * tol && s.n * (f - c) < 0) s.n = -s.n;
        s.a = P1 - c;
        s.a.Unitize();
        s.b = ON_CrossProduct(s.n, s.a);
        if (s.b * (P2 - c) < 0) s.b = -s.b;
        const int m = 400;
        for (int j = 0; j <= m; ++j) {
            const ON_3dVector v = q.PointAt(q.Domain().ParameterAt(double(j) / m)) - c;
            const double t = std::atan2(v * s.b, v * s.a);
            if (!s.theta.empty() && t <= s.theta.back()) continue;  // (only ever onwards)
            s.theta.push_back(t);
            s.rho.push_back(v.Length());
        }
        if (s.theta.size() < 10) return nullptr;
        cs.push_back(std::move(s));
    }
    if (cs.size() != 3) return nullptr;
    auto rhoAt = [&](const ON_3dVector& w) {
        double d[3];
        for (int k = 0; k < 3; ++k) d[k] = std::abs(w * cs[size_t(k)].n);
        double num = 0, den = 0;
        for (int k = 0; k < 3; ++k) {
            double lam = 1;
            for (int j = 0; j < 3; ++j)
                if (j != k) lam *= d[j] * d[j] * d[j];
            if (lam <= 0) continue;
            const CornerSection& s = cs[size_t(k)];
            const ON_3dVector proj = w - (w * s.n) * s.n;
            const double cosPhi = proj.Length();
            if (cosPhi < 1e-9) continue;
            // Far from its own plane (next to the foot across from it) a section's straight run-on grows without end:
            // its weight also falls with the fourth power of the cosine there, so it cannot bend the patch at that foot.
            lam *= cosPhi * cosPhi * cosPhi * cosPhi;
            num += lam * s.at(std::atan2(proj * s.b, proj * s.a)) / cosPhi;
            den += lam;
        }
        return den > 1e-300 ? num / den : R;
    };
    const ON_Interval du = ball.Domain(0), dv = ball.Domain(1);
    for (int level = 0; level < 4; ++level) {
        const int cv = 24 + 8 * level, ns = 3 * cv;
        std::vector<double> us, vs;
        for (int i = 0; i <= ns; ++i) us.push_back(du.ParameterAt(double(i) / ns)), vs.push_back(dv.ParameterAt(double(i) / ns));
        std::vector<std::vector<ON_3dPoint>> Q(us.size(), std::vector<ON_3dPoint>(vs.size()));
        for (size_t i = 0; i < us.size(); ++i)
            for (size_t j = 0; j < vs.size(); ++j) {
                ON_3dVector w = ball.PointAt(us[i], vs[j]) - c;
                w.Unitize();
                Q[i][j] = c + rhoAt(w) * w;
            }
        std::unique_ptr<ON_NurbsSurface> fit = fitSurfaceToGrid(us, vs, Q, cv, cv, 3);
        if (!fit) break;
        // On the sections, where they lie on the ball.
        double worst = 0;
        for (const auto& q : sections)
            for (int j = 0; j <= 32; ++j) {
                const ON_3dPoint p = q.PointAt(q.Domain().ParameterAt(j / 32.0));
                ON_3dVector w = p - c;
                w.Unitize();
                double u = 0, v = 0;
                nearestOnSurface(ball, c + R * w, u, v);
                worst = std::max(worst, fit->PointAt(u, v).DistanceTo(p));
            }
        if (worst <= 0.2 * tol) return std::unique_ptr<ON_Surface>(fit.release());  // (close: its curvature at the strips too)
        char buf[160];
        std::snprintf(buf, sizeof buf, "The corner patch of the blends could not be fitted (off by %.3g).", worst);
        why = buf;
    }
    if (why.empty()) why = "The corner patch of the blends could not be fitted.";
    return nullptr;
}

// Edges meeting at shared vertices rounded together; null with `why` on failure.
std::unique_ptr<ON_Brep> filletGroup(const ON_Brep& B, const std::vector<int>& group, double size, bool chamfer, double tol,
                                     std::string& why, std::string& note, bool blend = false)
{
    const size_t n = group.size();
    std::vector<EdgeSetup> es(n);
    for (size_t i = 0; i < n; ++i)
        if (!setupEdge(B, group[i], size, chamfer, es[i], why, note)) return nullptr;
    const Corners corners = findCorners(B, group, &es);
    if (!corners.why.empty()) {
        why = corners.why;
        return nullptr;
    }
    auto meetAt = [&](int vtx) {
        auto it = corners.meet.find(vtx);
        return it == corners.meet.end() ? Meet::One : it->second;
    };
    // Card 34D (docs/commands/ai_freeform.md, gap 3): blends of edges meeting at corners. Two at an angle with a third
    // edge left sharp (a ring round a face) cut each other as fillets do, and two running on smoothly join; three meeting
    // get a corner patch of the blend's section (card 39C1: blendCornerPatch).
    // Where along the edge's ball path the strip must stop at a joining vertex: filled in below.
    struct Strip {
        Ball ball;
        std::unique_ptr<ON_Brep> fillet;
        double sMid = 0, lo = 0, hi = 0;
        std::vector<FaceCut> filletCuts;  // where the strip is cut at its ends (on the strip)
        std::vector<int> endFaces;        // faces whose corner piece may be cut away
        double railFrom[2] = {0, 0}, railTo[2] = {0, 0};
        bool runsOn[2] = {false, false};  // card 36B: its lo / hi end runs on smoothly into the next strip
        bool cornerShort = false;         // card 75F: a corner cut that stops inside the strip (twisted corner)
    };
    std::vector<Strip> st(n);
    for (size_t i = 0; i < n; ++i) {
        const EdgeSetup& e = es[i];
        const ON_BrepFace &F1 = B.m_F[e.f1], &F2 = B.m_F[e.f2];
        if (!rollBall(*F1.SurfaceOf(), e.side * e.R * (F1.m_bRev ? -1 : 1), *F2.SurfaceOf(), e.side * e.R * (F2.m_bRev ? -1 : 1), e.m, 0.3,
                      3 * e.R, tol, st[i].ball, why, false, chamfer && !blend, !B.m_E[group[i]].IsClosed()))
            return nullptr;
        st[i].ball.blend = blend;
        st[i].sMid = nearestParamOn(*st[i].ball.C, e.m);
        st[i].lo = st[i].ball.C->Domain().Min();
        st[i].hi = st[i].ball.C->Domain().Max();
    }
    // Three edges meeting: the ball touching all three faces, where the three balls' paths cross.
    std::map<int, ON_3dPoint> centre;
    for (const auto& [vtx, list] : corners.at) {
        if (meetAt(vtx) != Meet::Three) continue;
        const ON_3dPoint V = B.m_V[vtx].point;
        const ON_Curve &Ca = *st[list[0]].ball.C, &Cb = *st[list[1]].ball.C, &Cc = *st[list[2]].ball.C;
        double bestD = 1e300;
        ON_3dPoint c;
        for (const auto& h : intersectCurves(Ca, Cb, 10 * tol))
            if (h.point.DistanceTo(V) < bestD) bestD = h.point.DistanceTo(V), c = h.point;
        if (bestD > 3 * es[list[0]].R || Cc.PointAt(nearestParamOn(Cc, c)).DistanceTo(c) > 10 * tol) {
            why = chamfer ? "The chamfers do not meet at the corner (the distance may be too large)."
                          : "The fillets do not meet in one ball at the corner (the radius may be too large).";
            return nullptr;
        }
        centre[vtx] = c;
    }
    // Strips stop where they join the next one (running on smoothly) or the corner ball.
    for (size_t i = 0; i < n; ++i) {
        const ON_BrepEdge& E = B.m_E[group[i]];
        if (E.IsClosed()) continue;
        const ON_Curve& C = *st[i].ball.C;
        for (int k = 0; k < 2; ++k) {
            const int vtx = E.m_vi[k];
            const Meet mt = meetAt(vtx);
            double s;
            if (mt == Meet::Smooth) {
                // Where the centre crosses the plane through the vertex across the edge.
                const ON_3dPoint V = B.m_V[vtx].point;
                ON_3dVector T = es[i].dirAt[k];
                T.Unitize();
                // Card 77L (A2): the two faces' normals give the rim's true direction there, the same for both edges (the
                // ends of a fitted intersection can be half a degree off: the strips then ended beside the seam).
                if (ON_3dVector n1 = inwardAt(B, es[i].f1, V), n2 = inwardAt(B, es[i].f2, V); n1.Unitize() && n2.Unitize()) {
                    ON_3dVector x = ON_CrossProduct(n1, n2);
                    if (x.Length() > 0.1 && x.Unitize() && std::abs(x * T) > std::cos(10 * ON_PI / 180)) T = x * T < 0 ? -x : x;
                }
                s = nearestParamOn(C, V);
                for (int it = 0; it < 40; ++it) {
                    ON_3dPoint p;
                    ON_3dVector d1;
                    if (!C.Ev1Der(s, p, d1)) break;
                    const double g = (p - V) * T, dg = d1 * T;
                    if (std::abs(dg) < 1e-300) break;
                    const double ds = g / dg;
                    s = std::clamp(s - ds, C.Domain().Min(), C.Domain().Max());
                    if (std::abs(ds) < 1e-14 * C.Domain().Length()) break;
                }
            } else if (mt == Meet::Three)
                s = nearestParamOn(C, centre[vtx]);
            else
                continue;
            (s < st[i].sMid ? st[i].lo : st[i].hi) = s;
            if (mt == Meet::Smooth) st[i].runsOn[s < st[i].sMid ? 0 : 1] = true;
        }
        if (!(st[i].hi > st[i].lo)) {
            why = "The fillet does not fit between the corners of the edge.";
            return nullptr;
        }
    }
    for (size_t i = 0; i < n; ++i) {
        Strip& S = st[i];
        S.fillet = lightened(fitSectionsAlong([&](double x) { return S.ball.section(x); }, S.lo, S.hi, {S.lo, S.hi}, 0.5 * tol), tol);
        if (!S.fillet) {
            why = chamfer ? "The chamfer surface could not be made." : "The fillet surface could not be made.";
            return nullptr;
        }
    }
    // Card 36B: BlendEdge strips running on into each other meet G2 (see EndJet).
    if (blend) {
        std::vector<std::array<EndJet, 2>> jets(n);
        std::vector<std::array<bool, 2>> have(n, {false, false});
        for (size_t i = 0; i < n; ++i)
            for (int k = 0; k < 2; ++k) {
                const Strip& S = st[i];
                const auto* ns = S.fillet && S.fillet->m_F.Count() == 1 ? ON_NurbsSurface::Cast(S.fillet->m_F[0].SurfaceOf()) : nullptr;
                if (S.runsOn[k] && ns)
                    have[i][size_t(k)] = sweepJet(S.ball, k == 0 ? S.lo : S.hi, k == 0 ? 1.0 : -1.0, S.hi - S.lo, ns->CVCount(0), jets[i][size_t(k)]);
            }
        // The joints: the two strips' ends at each vertex where they run on.
        for (const auto& [vtx, list] : corners.at) {
            if (meetAt(vtx) != Meet::Smooth || list.size() != 2) continue;
            std::array<std::pair<size_t, int>, 2> ends;
            bool found = true;
            for (int q = 0; q < 2; ++q) {
                const size_t i = list[size_t(q)];
                const ON_BrepEdge& E = B.m_E[group[i]];
                const ON_3dPoint V = B.m_V[vtx].point;
                // The end whose section lies nearer the vertex.
                const double dLo = st[i].ball.C->PointAt(st[i].lo).DistanceTo(V), dHi = st[i].ball.C->PointAt(st[i].hi).DistanceTo(V);
                const int k = E.IsClosed() ? -1 : (dLo < dHi ? 0 : 1);
                if (k < 0 || !have[i][size_t(k)]) found = false;
                ends[size_t(q)] = {i, k};
            }
            if (found) shareCurvature(jets[ends[0].first][size_t(ends[0].second)], jets[ends[1].first][size_t(ends[1].second)], tol);
        }
        for (size_t i = 0; i < n; ++i) {
            const EndJet* use[2] = {have[i][0] ? &jets[i][0] : nullptr, have[i][1] ? &jets[i][1] : nullptr};
            if (!use[0] && !use[1]) continue;
            if (auto even = endsFromJets(*st[i].fillet, st[i].ball, st[i].lo, st[i].hi, use, tol)) st[i].fillet = std::move(even);
        }
    }

    std::vector<FaceCut> cuts;                    // cuts on the polysurface's faces
    std::vector<std::unique_ptr<ON_Brep>> extra;  // caps at the ends and corner pieces
    for (size_t i = 0; i < n; ++i) {
        const EdgeSetup& e = es[i];
        const int ei = group[i], f1 = e.f1, f2 = e.f2;
        const ON_BrepEdge& E = B.m_E[ei];
        const double R = e.R;
        Strip& S = st[i];
        const double sMid = S.sMid;
        const bool closedEdge = E.IsClosed();
        // The ends at a vertex where no other chosen edge meets this one: the faces meeting there besides
        // the two beside the edge. The fillet stops where it crosses their surfaces (grown, so a fillet
        // adding material, which runs outside them, is still cut).
        struct End {
            int vertex = -1;
            std::vector<int> faces;
        };
        std::vector<End> ends;
        std::vector<int> openEnds;  // vertices where no other face meets the edge
        if (!closedEdge)
            for (int k = 0; k < 2; ++k) {
                if (meetAt(E.m_vi[k]) != Meet::One) continue;
                End en;
                en.vertex = E.m_vi[k];
                for (int f : facesAt(B, en.vertex))
                    if (f != f1 && f != f2) en.faces.push_back(f);
                if (en.faces.empty()) {
                    openEnds.push_back(en.vertex);
                    continue;
                }
                ends.push_back(std::move(en));
            }
        // An end where no other face meets the edge (an open polysurface): the fillet stops where its sides
        // cross the two faces' edges at that corner (the nearer of the two crossings to the middle).
        for (int vtx : openEnds) {
            const ON_Surface& S0 = *S.fillet->m_F[0].SurfaceOf();
            double stop[2] = {0, 0};
            bool found[2] = {false, false};
            const ON_3dPoint Vp = B.m_V[vtx].point;
            for (int k = 0; k < 2; ++k) {
                const int face = k == 0 ? f1 : f2;
                std::unique_ptr<ON_Curve> sideCurve(S0.IsoCurve(1, S0.Domain(0)[k]));
                if (!sideCurve) continue;
                const ON_BrepVertex& V = B.m_V[vtx];
                double bestD = 1e300;
                for (int vi = 0; vi < V.m_ei.Count(); ++vi) {
                    const int oe = V.m_ei[vi];
                    if (oe == ei) continue;
                    const ON_BrepEdge& oedge = B.m_E[oe];
                    bool onFace = false;
                    for (int ti = 0; ti < oedge.m_ti.Count(); ++ti) onFace = onFace || B.m_T[oedge.m_ti[ti]].FaceIndexOf() == face;
                    if (!onFace) continue;
                    for (const auto& h : intersectCurves(*sideCurve, *oedge.EdgeCurveOf(), 10 * tol)) {
                        const double d = h.point.DistanceTo(Vp);
                        if (d < bestD) bestD = d, stop[k] = h.ta, found[k] = true;
                    }
                }
            }
            if (!found[0] || !found[1]) {
                why = "The fillet runs off the faces at an open end of the edge (the radius may be too large).";
                return nullptr;
            }
            const bool low = stop[0] < sMid;
            const double s = low ? std::max(stop[0], stop[1]) : std::min(stop[0], stop[1]);
            ON_Interval dv = S0.Domain(1);
            if (low) dv.m_t[0] = s;
            else dv.m_t[1] = s;
            std::unique_ptr<ON_Surface> trimmed(S0.DuplicateSurface());
            if (!trimmed->Trim(1, dv) || !(S.fillet = brepOf(std::move(trimmed)))) {
                why = "The fillet could not be cut at an open end of the edge.";
                return nullptr;
            }
        }
        const ON_Surface& FS = *S.fillet->m_F[0].SurfaceOf();
        for (int k = 0; k < 2; ++k) S.railFrom[k] = FS.Domain(1).Min(), S.railTo[k] = FS.Domain(1).Max();
        for (const End& en : ends) {
            for (int ef : en.faces) {
                std::unique_ptr<ON_Brep> grownEnd = brepOf(grown(*B.m_F[ef].SurfaceOf(), 0.3));
                if (!grownEnd) continue;
                BrepCuts bc = cutsBetween(*grownEnd, *S.fillet, 0.1 * tol);
                for (auto& c : bc.cuts) {
                    // Only crossings at this end (not some far part of the grown surface).
                    const ON_3dPoint mid = c.curve->PointAt(c.curve->Domain().Mid());
                    if (mid.DistanceTo(B.m_V[en.vertex].point) > 4 * R) continue;
                    // The sides' parameters where it crosses them (its ends, on u = 0 and u = 1).
                    for (const ON_3dPoint q : {c.uvB->PointAtStart(), c.uvB->PointAtEnd()}) {
                        const int side_ = std::abs(q.x - FS.Domain(0).Min()) < std::abs(q.x - FS.Domain(0).Max()) ? 0 : 1;
                        if (q.y < sMid) S.railFrom[side_] = std::max(S.railFrom[side_] == FS.Domain(1).Min() ? q.y : S.railFrom[side_], q.y);
                        else S.railTo[side_] = std::min(S.railTo[side_] == FS.Domain(1).Max() ? q.y : S.railTo[side_], q.y);
                    }
                    if (e.convex) {
                        // Removing material: the end face itself is cut along the same curve.
                        FaceCut onFace;
                        onFace.faceA = ef;
                        onFace.curve.reset(c.curve->DuplicateCurve());
                        onFace.uvA.reset(c.uvA->DuplicateCurve());
                        // (u, v) on the face's own surface: the grown one runs over a wider domain but in the
                        // same parameters, so the curve carries over.
                        cuts.push_back(std::move(onFace));
                        if (std::find(S.endFaces.begin(), S.endFaces.end(), ef) == S.endFaces.end()) S.endFaces.push_back(ef);
                    } else {
                        // Adding material: a flat cap between the fillet's end and the corner.
                        ON_Plane pl;
                        if (!B.m_F[ef].IsPlanar(&pl, tol)) {
                            why = "Filling an inner edge whose end face is curved is not done yet.";
                            return nullptr;
                        }
                        const ON_3dPoint V = B.m_V[en.vertex].point;
                        std::unique_ptr<ON_Curve> arc(c.curve->DuplicateCurve());
                        // V -> one end of the arc, along the arc, back to V.
                        ON_PolyCurve pc;
                        pc.Append(new ON_LineCurve(V, arc->PointAtStart()));
                        pc.Append(arc.release());
                        pc.Append(new ON_LineCurve(pc.PointAtEnd(), V));
                        auto planar = planarSurfaces({&pc}, pl.zaxis, tol);
                        if (planar.breps.empty()) {
                            why = "The end of the fillet could not be closed.";
                            return nullptr;
                        }
                        extra.push_back(std::move(planar.breps[0]));
                    }
                    FaceCut onFillet;
                    onFillet.faceA = 0;
                    onFillet.curve = std::move(c.curve);
                    onFillet.uvA = std::move(c.uvB);
                    S.filletCuts.push_back(std::move(onFillet));
                }
            }
        }
        if (!ends.empty() && S.filletCuts.empty()) {
            why = "The fillet does not reach the faces at the edge's ends.";
            return nullptr;
        }
    }
    // Two edges meeting at an angle: the strips cut each other where they cross.
    for (const auto& [vtx, list] : corners.at) {
        if (meetAt(vtx) != Meet::Two) continue;
        const ON_3dPoint V = B.m_V[vtx].point;
        for (int k = 0; k < 2; ++k) {
            Strip& S = st[list[size_t(k)]];
            const Strip& O = st[list[size_t(1 - k)]];
            const ON_Surface& FS = *S.fillet->m_F[0].SurfaceOf();
            BrepCuts bc = cutsBetween(*O.fillet, *S.fillet, 0.1 * tol);
            bool any = false;
            for (auto& c : bc.cuts) {
                const ON_3dPoint mid = c.curve->PointAt(c.curve->Domain().Mid());
                if (mid.DistanceTo(V) > 4 * es[list[size_t(k)]].R) continue;
                for (const ON_3dPoint q : {c.uvB->PointAtStart(), c.uvB->PointAtEnd()}) {
                    const int side_ = std::abs(q.x - FS.Domain(0).Min()) < std::abs(q.x - FS.Domain(0).Max()) ? 0 : 1;
                    if (q.y < S.sMid) S.railFrom[side_] = std::max(S.railFrom[side_] == FS.Domain(1).Min() ? q.y : S.railFrom[side_], q.y);
                    else S.railTo[side_] = std::min(S.railTo[side_] == FS.Domain(1).Max() ? q.y : S.railTo[side_], q.y);
                }
                {
                    // Card 75F (F07): on a strongly twisted shape the other strip can end (at its side, on a face)
                    // before the cut has crossed this one; the strip then cannot be cut, and the reason is this.
                    const ON_Interval du = FS.Domain(0);
                    const double near = 1e-3 * du.Length();
                    auto onSide = [&](const ON_3dPoint& q) { return std::abs(q.x - du.Min()) < near || std::abs(q.x - du.Max()) < near; };
                    const ON_3dPoint a = c.uvB->PointAtStart(), b = c.uvB->PointAtEnd();
                    if (!c.uvB->IsClosed() && (!onSide(a) || !onSide(b))) S.cornerShort = true;
                }
                FaceCut onFillet;
                onFillet.faceA = 0;
                onFillet.curve = std::move(c.curve);
                onFillet.uvA = std::move(c.uvB);
                S.filletCuts.push_back(std::move(onFillet));
                any = true;
            }
            if (!any) {
                why = chamfer ? "The two chamfers do not meet at the corner." : "The two fillets do not meet at the corner.";
                return nullptr;
            }
        }
    }

    // Cuts on the two faces beside each edge: the strip's sides between its end cuts (exactly its edges),
    // with their (u, v) on each face; where a side stops short of the edge's corner (inside the face) at
    // a lone end, a straight cut on to the corner.
    for (size_t i = 0; i < n; ++i) {
        const EdgeSetup& e = es[i];
        const int ei = group[i];
        const ON_BrepEdge& E = B.m_E[ei];
        const bool closedEdge = E.IsClosed();
        Strip& S = st[i];
        const ON_Surface& FS = *S.fillet->m_F[0].SurfaceOf();
        for (int k = 0; k < 2; ++k) {
            const int face = k == 0 ? e.f1 : e.f2;
            const ON_BrepFace& F = B.m_F[face];
            std::unique_ptr<ON_Curve> rail(FS.IsoCurve(1, FS.Domain(0)[k]));
            if (!rail || (!closedEdge && !rail->Trim(ON_Interval(S.railFrom[k], S.railTo[k])))) {
                why = "The fillet's sides could not be found.";
                return nullptr;
            }
            if (closedEdge) {
                // A closed side on a closed face starts on the face's seam, so its (u, v) runs once across.
                for (int li = 0; li < F.m_li.Count(); ++li) {
                    const ON_BrepLoop& L = B.m_L[F.m_li[li]];
                    for (int ti = 0; ti < L.m_ti.Count(); ++ti) {
                        const ON_BrepTrim& t = B.m_T[L.m_ti[ti]];
                        if (t.m_ei < 0 || B.m_E[t.m_ei].m_ti.Count() != 2) continue;
                        const ON_BrepEdge& se = B.m_E[t.m_ei];
                        if (B.m_T[se.m_ti[0]].FaceIndexOf() != face || B.m_T[se.m_ti[1]].FaceIndexOf() != face) continue;
                        const auto hit = intersectCurves(*rail, *se.EdgeCurveOf(), 10 * tol);
                        if (!hit.empty()) rail->ChangeClosedCurveSeam(hit[0].ta);
                    }
                }
            }
            // Card 77L (A2, the rim between two spheres): a side that crosses the face's seam on its way is laid on the face
            // in pieces, cut there ((u, v) cannot run on across a seam: the side stuck to it and cut nothing off).
            std::vector<double> crossings;
            for (int li = 0; li < F.m_li.Count(); ++li) {
                const ON_BrepLoop& L = B.m_L[F.m_li[li]];
                for (int ti = 0; ti < L.m_ti.Count(); ++ti) {
                    const ON_BrepTrim& t = B.m_T[L.m_ti[ti]];
                    if (t.m_type != ON_BrepTrim::seam || t.m_ei < 0 || B.m_E[t.m_ei].m_ti[0] != t.m_trim_index) continue;
                    for (const CurveHit& hit : intersectCurves(*rail, *B.m_E[t.m_ei].EdgeCurveOf(), 10 * tol))
                        if (hit.point.DistanceTo(rail->PointAtStart()) > 20 * tol && hit.point.DistanceTo(rail->PointAtEnd()) > 20 * tol)
                            crossings.push_back(hit.ta);
                }
            }
            std::sort(crossings.begin(), crossings.end());
            std::vector<std::unique_ptr<ON_Curve>> pieces;
            double from = rail->Domain().Min();
            crossings.push_back(rail->Domain().Max());
            for (const double to : crossings) {
                if (!pieces.empty() && rail->PointAt(to).DistanceTo(rail->PointAt(from)) <= 20 * tol && to - from < 0.5 * rail->Domain().Length()) continue;
                std::unique_ptr<ON_Curve> one(rail->DuplicateCurve());
                if (crossings.size() > 1 && !one->Trim(ON_Interval(from, to))) {
                    why = "The fillet's sides could not be laid on the faces.";
                    return nullptr;
                }
                pieces.push_back(std::move(one));
                from = to;
            }
            for (std::unique_ptr<ON_Curve>& piece : pieces) {
                const ON_Curve& r = *piece;
                // Card 77L: near a sphere's pole (u, v) turns round fast: seeded steps that lost the point look again from
                // everywhere, and the fit takes closer samples until it lies on the side.
                auto foot = [&](double t, double& u, double& v) {
                    double u1 = u, v1 = v;
                    if (nearestOnSurfaceSeeded(*F.SurfaceOf(), r.PointAt(t), u1, v1) > 5 * tol) nearestOnSurface(*F.SurfaceOf(), r.PointAt(t), u1, v1);
                    u = u1, v = v1;
                };
                std::unique_ptr<ON_NurbsCurve> uvc;
                for (int dense = 1; dense <= 8; dense *= 2) {
                    const int ns = 16 * dense * std::max(4, r.SpanCount());
                    std::vector<double> ts;
                    std::vector<ON_3dPoint> uv;
                    double a = 0, b = 0;
                    nearestOnSurface(*F.SurfaceOf(), r.PointAt(r.Domain().ParameterAt(0.5 / ns)), a, b);
                    for (int j = 0; j <= ns; ++j) {
                        const double t = r.Domain().ParameterAt(j == 0 ? 0.5 / ns : (j == ns ? 1 - 0.5 / ns : double(j) / ns));
                        foot(t, a, b);
                        ts.push_back(r.Domain().ParameterAt(double(j) / ns));
                        uv.emplace_back(a, b, 0);
                    }
                    // The ends exactly where they are (on a closed face's seam: the side the neighbours are on).
                    for (int en = 0; en < 2; ++en) {
                        const double t = en == 0 ? r.Domain().Min() : r.Domain().Max();
                        const size_t nb = en == 0 ? 1 : uv.size() - 2;
                        double ua = uv[nb].x, va = uv[nb].y;
                        foot(t, ua, va);
                        const ON_Surface& SF = *F.SurfaceOf();
                        for (int dir = 0; dir < 2; ++dir) {
                            if (!SF.IsClosed(dir)) continue;
                            const ON_Interval d = SF.Domain(dir);
                            double& c = dir == 0 ? ua : va;
                            const double nbv = dir == 0 ? uv[nb].x : uv[nb].y;
                            if (std::abs(c - d.Min()) < 1e-6 * d.Length() || std::abs(c - d.Max()) < 1e-6 * d.Length())
                                c = std::abs(nbv - d.Min()) < std::abs(nbv - d.Max()) ? d.Min() : d.Max();
                        }
                        uv[en == 0 ? 0 : uv.size() - 1] = ON_3dPoint(ua, va, 0);
                    }
                    std::vector<double> rk(size_t(std::max(r.SpanCount(), 0) + 1));
                    if (rk.size() < 2 || !r.GetSpanVector(rk.data())) rk = {ts.front(), ts.back()};
                    if (dense > 1) {
                        std::vector<double> finer;
                        for (size_t k = 0; k + 1 < rk.size(); ++k)
                            for (int q = 0; q < dense; ++q) finer.push_back(rk[k] + (rk[k + 1] - rk[k]) * q / dense);
                        finer.push_back(rk.back());
                        rk = std::move(finer);
                    }
                    std::unique_ptr<ON_NurbsCurve> fit = fitCurveToSamplesWithBreaks(ts, uv, rk, 3);
                    if (!fit) break;
                    uvc = std::move(fit);
                    double off = 0;
                    for (int k = 0; k < 4 * ns; ++k) {
                        const double t = r.Domain().ParameterAt((k + 0.5) / (4 * ns));
                        const ON_3dPoint q = uvc->PointAt(t);
                        off = std::max(off, F.SurfaceOf()->PointAt(q.x, q.y).DistanceTo(r.PointAt(t)));
                    }
                    if (off <= 2 * tol) break;
                }
                if (!uvc) {
                    why = "The fillet's sides could not be laid on the faces.";
                    return nullptr;
                }
                uvc->ChangeDimension(2);
                FaceCut fc;
                fc.faceA = face;
                fc.curve = std::move(piece);
                fc.uvA = std::move(uvc);
                cuts.push_back(std::move(fc));
            }
            // A side stopping inside the face (short of its edges) at a lone end: a straight cut on to the
            // edge's corner. (At a joining vertex the next strip's side or the corner piece goes on.)
            for (int en = 0; en < 2 && !closedEdge; ++en) {
                const ON_3dPoint endPt = en == 0 ? rail->PointAtStart() : rail->PointAtEnd();
                const ON_3dPoint V0 = B.m_V[E.m_vi[0]].point, V1 = B.m_V[E.m_vi[1]].point;
                const int vtx = endPt.DistanceTo(V0) < endPt.DistanceTo(V1) ? E.m_vi[0] : E.m_vi[1];
                if (meetAt(vtx) != Meet::One) continue;
                bool onEdge = false;
                for (int li = 0; li < F.m_li.Count() && !onEdge; ++li) {
                    const ON_BrepLoop& L = B.m_L[F.m_li[li]];
                    for (int ti = 0; ti < L.m_ti.Count() && !onEdge; ++ti) {
                        const ON_BrepTrim& t = B.m_T[L.m_ti[ti]];
                        if (t.m_ei < 0 || t.m_ei == ei) continue;
                        const ON_Curve& ec = *B.m_E[t.m_ei].EdgeCurveOf();
                        onEdge = ec.PointAt(nearestParamOn(ec, endPt)).DistanceTo(endPt) <= 10 * tol;
                    }
                }
                if (onEdge) continue;
                const ON_3dPoint V = B.m_V[vtx].point;
                double ua = 0, va = 0, ub = 0, vb = 0;
                nearestOnSurface(*F.SurfaceOf(), endPt, ua, va);
                nearestOnSurface(*F.SurfaceOf(), V, ub, vb);
                FaceCut seg;
                seg.faceA = face;
                seg.curve = std::make_unique<ON_LineCurve>(endPt, V);
                seg.uvA = std::make_unique<ON_LineCurve>(ON_2dPoint(ua, va), ON_2dPoint(ub, vb));
                // Straight in space and in (u, v) only on a flat face.
                ON_Plane pl;
                if (!F.IsPlanar(&pl, tol)) {
                    why = "The fillet stops inside a curved face; that is not done yet.";
                    return nullptr;
                }
                cuts.push_back(std::move(seg));
            }
        }
    }

    // The corner pieces where three edges meet: the part of the corner ball between the three strips'
    // ends (each end is an arc of that ball), or for chamfers the flat triangle between their ends.
    struct CornerBall {
        int vertex;
        ON_3dPoint c;
        double R;
        ON_3dVector foot[3];  // unit, from the centre to its feet on the three faces
    };
    std::vector<CornerBall> balls;
    for (const auto& [vtx, list] : corners.at) {
        if (meetAt(vtx) != Meet::Three) continue;
        const ON_3dPoint c = centre[vtx], V = B.m_V[vtx].point;
        const double R = es[list[0]].R;
        std::vector<ON_NurbsCurve> arcs;
        std::vector<ON_3dPoint> feet;
        for (size_t i : list) {
            const Strip& S = st[i];
            const double s = std::abs(S.lo - nearestParamOn(*S.ball.C, c)) < std::abs(S.hi - nearestParamOn(*S.ball.C, c)) ? S.lo : S.hi;
            arcs.push_back(S.ball.section(s));
            for (const ON_3dPoint p : {arcs.back().PointAtStart(), arcs.back().PointAtEnd()}) {
                bool seen = false;
                for (const auto& f : feet) seen = seen || f.DistanceTo(p) <= 10 * tol;
                if (!seen) feet.push_back(p);
            }
        }
        if (feet.size() != 3) {
            why = "The corner could not be closed.";
            return nullptr;
        }
        CornerBall cb{vtx, c, R, {}};
        for (int k = 0; k < 3; ++k) {
            cb.foot[k] = feet[size_t(k)] - c;
            cb.foot[k].Unitize();
        }
        balls.push_back(cb);
        if (chamfer && !blend) {
            ON_3dPointArray pts;
            for (const auto& p : feet) pts.Append(p);
            pts.Append(feet[0]);
            const ON_PolylineCurve loop(pts);
            ON_3dVector up = ON_CrossProduct(feet[1] - feet[0], feet[2] - feet[0]);
            up.Unitize();
            auto planar = planarSurfaces({&loop}, up, tol);
            if (planar.breps.empty()) {
                why = "The corner of the chamfers could not be closed.";
                return nullptr;
            }
            extra.push_back(std::move(planar.breps[0]));
            continue;
        }
        // The ball as a sphere turned so the corner piece sits well away from its seam and poles.
        ON_3dVector d = V - c;
        d.Unitize();
        ON_3dVector z = d.Perpendicular(d);
        z.Unitize();
        const ON_3dVector x = -d, y = ON_CrossProduct(z, x);
        ON_Sphere sph;
        sph.plane = ON_Plane(c, x, y);
        sph.radius = R;
        std::unique_ptr<ON_Surface> whole(sph.RevSurfaceForm(true));
        if (!whole) {
            why = "The corner ball could not be made.";
            return nullptr;
        }
        // The arcs' (u, v) on the ball; then only the part of the ball round them (clear of its poles
        // and seam) is kept and cut.
        std::vector<std::vector<double>> arcTs;
        std::vector<std::vector<ON_3dPoint>> arcUVs;
        double lo[2] = {1e300, 1e300}, hi[2] = {-1e300, -1e300};
        // (A blend's sections lie off the ball: each point is taken where its direction from the centre meets the ball.)
        auto onBall = [&](const ON_3dPoint& p) {
            ON_3dVector w = p - c;
            return w.Unitize() ? c + R * w : p;
        };
        for (const auto& arc : arcs) {
            const int ns = 48;
            std::vector<double> ts;
            std::vector<ON_3dPoint> uvs;
            double u = 0, v = 0;
            nearestOnSurface(*whole, onBall(arc.PointAtStart()), u, v);
            for (int j = 0; j <= ns; ++j) {
                const double t = arc.Domain().ParameterAt(double(j) / ns);
                nearestOnSurfaceSeeded(*whole, onBall(arc.PointAt(t)), u, v);
                ts.push_back(t);
                uvs.emplace_back(u, v, 0);
                lo[0] = std::min(lo[0], u), hi[0] = std::max(hi[0], u);
                lo[1] = std::min(lo[1], v), hi[1] = std::max(hi[1], v);
            }
            arcTs.push_back(std::move(ts));
            arcUVs.push_back(std::move(uvs));
        }
        for (int dir = 0; dir < 2; ++dir) {
            const ON_Interval d = whole->Domain(dir);
            const double m = 0.05 * (hi[dir] - lo[dir]) + 1e-6 * d.Length();
            if (!whole->Trim(dir, ON_Interval(std::max(d.Min(), lo[dir] - m), std::min(d.Max(), hi[dir] + m)))) {
                why = "The corner ball could not be made.";
                return nullptr;
            }
        }
        // The point well inside the corner piece (towards the vertex), on the piece's own surface.
        ON_3dPoint inside = c + R * d;
        if (blend) {
            double u = 0, v = 0;
            nearestOnSurface(*whole, inside, u, v);
            std::unique_ptr<ON_Surface> patch = blendCornerPatch(*whole, c, R, arcs, feet, tol, why);
            if (!patch) return nullptr;
            whole = std::move(patch);
            inside = whole->PointAt(u, v);
        }
        std::unique_ptr<ON_Brep> ballBrep = brepOf(std::move(whole));
        if (!ballBrep) {
            why = "The corner ball could not be made.";
            return nullptr;
        }
        std::vector<FaceCut> bcuts;
        for (size_t k = 0; k < arcs.size(); ++k) {
            const auto& arc = arcs[k];
            const auto& ts = arcTs[k];
            const auto& uvs = arcUVs[k];
            std::vector<double> br;
            for (int j = 0; j <= 8; ++j) br.push_back(arc.Domain().ParameterAt(j / 8.0));
            auto uvc = fitCurveToSamplesWithBreaks(ts, uvs, br, 3);
            if (!uvc) {
                why = "The corner ball could not be cut.";
                return nullptr;
            }
            uvc->SetCV(0, uvs.front());
            uvc->SetCV(uvc->CVCount() - 1, uvs.back());
            uvc->ChangeDimension(2);
            FaceCut fc;
            fc.faceA = 0;
            fc.curve.reset(arc.DuplicateCurve());
            fc.uvA = std::move(uvc);
            bcuts.push_back(std::move(fc));
        }
        BrepPieces bp = splitAlong(*ballBrep, bcuts, tol);
        if (!bp.whole || bp.regions < 2) {
            why = "The corner ball could not be cut.";
            return nullptr;
        }
        auto piece = regionBrep(bp, regionAt(bp, 0, inside));
        if (!piece) {
            why = "The corner ball could not be cut.";
            return nullptr;
        }
        extra.push_back(std::move(piece));
    }

    BrepPieces cut = splitAlong(B, cuts, tol);
    if (!cut.whole) {
        why = "The faces could not be cut for the fillet.";
        return nullptr;
    }
    // Drop the pieces on a corner's side: between the two sides of a strip, beyond the ball (fillet) or
    // beyond the straight line between its feet (chamfer); or beyond a corner ball, between its feet.
    auto onCorner = [&](size_t i, const ON_3dPoint& p) {
        const double R = es[i].R;
        const ON_Curve& C = *st[i].ball.C;
        const double s = nearestParamOn(C, p);
        const ON_3dPoint c = C.PointAt(s);
        ON_3dVector v = p - c;
        const double len = v.Length();
        if (!chamfer && len <= R * (1 + 1e-6)) return false;
        if (len < 1e-9 * R) return false;
        ON_3dVector T = C.TangentAt(s);
        if (std::abs(v * T) > 0.3 * len) return false;  // past the ends of the centre's path
        ON_3dPoint P1, P2;
        ON_2dPoint q1, q2;
        st[i].ball.feet(s, P1, P2, q1, q2);
        const ON_3dVector a = P1 - c, b = P2 - c;
        // Card 39C1 (39C item 2): only as far out as the edge (where the faces' tangents at the feet meet). The wedge
        // between the feet runs on for ever: round a pocket's mouth the face beyond the opposite side lies in it (the
        // whole top face was dropped and the ring never closed).
        {
            ON_3dVector ua = a, ub = b;
            if (ua.Unitize() && ub.Unitize()) {
                const double half = 0.5 * std::acos(std::clamp(ua * ub, -1.0, 1.0));
                const double reach = 0.5 * (a.Length() + b.Length()) / std::max(std::cos(half), 1e-3);
                if (len > reach * (1 + 1e-3) + 10 * tol) return false;
            }
        }
        ON_3dVector mid = a + b;
        if (chamfer && mid.Unitize() && v * mid <= 0.5 * ((a + b) * mid) * (1 + 1e-6)) return false;
        const ON_3dVector ab = ON_CrossProduct(a, b);
        return ON_CrossProduct(a, v) * ab >= 0 && ON_CrossProduct(v, b) * ab >= 0;
    };
    auto inCornerBall = [&](const CornerBall& cb, const ON_3dPoint& p) {
        const ON_3dVector v = p - cb.c;
        // Between the three feet: v = x f0 + y f1 + z f2 with x, y, z >= 0.
        const double det = ON_TripleProduct(cb.foot[0], cb.foot[1], cb.foot[2]);
        if (std::abs(det) < 1e-12) return false;
        const double x = ON_TripleProduct(v, cb.foot[1], cb.foot[2]) / det, y = ON_TripleProduct(cb.foot[0], v, cb.foot[2]) / det,
                     z = ON_TripleProduct(cb.foot[0], cb.foot[1], v) / det;
        if (x < -1e-9 || y < -1e-9 || z < -1e-9) return false;
        // (Card 39C1: no farther out than the corner itself.)
        if (v.Length() > B.m_V[cb.vertex].point.DistanceTo(cb.c) * (1 + 1e-3) + 10 * tol) return false;
        if (!chamfer) return v.Length() > cb.R * (1 + 1e-6);
        // Beyond the triangle through the feet.
        ON_3dVector nrm = ON_CrossProduct(cb.foot[1] - cb.foot[0], cb.foot[2] - cb.foot[0]);
        nrm.Unitize();
        if (nrm * cb.foot[0] < 0) nrm = -nrm;
        return v * nrm > cb.R * (cb.foot[0] * nrm) * (1 + 1e-6);
    };
    std::vector<int> keep;
    for (int f = 0; f < cut.whole->m_F.Count(); ++f) {
        const int from = cut.fromFace[size_t(f)];
        const ON_3dPoint p = insidePoint(*cut.whole, f);
        bool drop = false;
        for (size_t i = 0; i < n && !drop; ++i) {
            const bool candidate = from == es[i].f1 || from == es[i].f2 ||
                                   std::find(st[i].endFaces.begin(), st[i].endFaces.end(), from) != st[i].endFaces.end();
            drop = candidate && onCorner(i, p);
        }
        for (const auto& cb : balls) {
            if (drop) break;
            const auto fs = facesAt(B, cb.vertex);
            drop = std::find(fs.begin(), fs.end(), from) != fs.end() && inCornerBall(cb, p);
        }
        if (!drop) keep.push_back(f);
    }
    if (int(keep.size()) == cut.whole->m_F.Count()) {
        why = "Nothing was cut away at the edge.";
        return nullptr;
    }
    std::unique_ptr<ON_Brep> rest(cut.whole->DuplicateFaces(int(keep.size()), keep.data(), false));
    std::vector<std::unique_ptr<ON_Brep>> pieces;
    for (size_t i = 0; i < n; ++i) {
        Strip& S = st[i];
        if (S.filletCuts.empty()) {
            pieces.push_back(std::move(S.fillet));
            continue;
        }
        const ON_Surface& FS = *S.fillet->m_F[0].SurfaceOf();
        BrepPieces fp = splitAlong(*S.fillet, S.filletCuts, tol);
        if (!fp.whole) {
            why = S.cornerShort ? "At a corner the two fillets do not fully cross each other (the shape is twisted there too much "
                                  "for Sophicfire's own fillet); OCCT's fillet (Kernel Auto or OCCT) may do it."
                                : "The fillet could not be cut at the ends.";
            return nullptr;
        }
        const ON_3dPoint onFillet = FS.PointAt(FS.Domain(0).Mid(), std::clamp(S.sMid, FS.Domain(1).Min(), FS.Domain(1).Max()));
        pieces.push_back(regionBrep(fp, regionAt(fp, 0, onFillet)));
        if (!pieces.back()) {
            why = "The fillet could not be cut at the ends.";
            return nullptr;
        }
    }
    if (!rest) {
        why = "The pieces could not be put together.";
        return nullptr;
    }
    std::vector<const ON_Brep*> parts{rest.get()};
    for (const auto& p : pieces) parts.push_back(p.get());
    for (const auto& c : extra) parts.push_back(c.get());
    JoinBrepsResult j = joinBreps(parts, tol);
    if (j.breps.size() != 1 || j.used[0].size() != parts.size()) {
        why = blend ? "The blend did not join the faces." : chamfer ? "The chamfer did not join the faces." : "The fillet did not join the faces.";
        return nullptr;
    }
    std::unique_ptr<ON_Brep> out = std::move(j.breps[0]);
    if (B.IsSolid() && !out->IsSolid()) {
        why = blend    ? "The blended polysurface did not close up."
              : chamfer ? "The chamfered polysurface did not close up."
                        : "The rounded polysurface did not close up.";
        return nullptr;
    }
    if (out->IsSolid()) {
        if (meshVolume(*out) < 0) out->Flip();
        out->SetSolidOrientationForExperts(1);
    }
    return out;
}

}  // namespace

namespace {

// `blend` (with `chamfer`, which sizes it by distance): BlendEdge's smooth sections (three meeting at a corner get a
// corner patch: blendCornerPatch).
FilletResult roundEdges(const ON_Brep& b, const std::vector<int>& edges, double radius, bool chamfer, double tol, bool blend = false)
{
    FilletResult out;
    if (!(radius > tol)) {
        out.failed = edges;
        out.why.assign(edges.size(), chamfer ? "The distance must be larger than the tolerance." : "The radius must be larger than the tolerance.");
        return out;
    }
    // Edges sharing a vertex are done together (docs/commands/fillet_corners.md); the groups one after
    // another, each found again (by its edges' middles) after the earlier ones have changed the polysurface.
    std::vector<std::vector<size_t>> groups;
    {
        std::vector<int> owner(edges.size(), -1);
        for (size_t i = 0; i < edges.size(); ++i) {
            if (owner[i] >= 0) continue;
            owner[i] = int(groups.size());
            groups.push_back({i});
            for (size_t q = 0; q < groups.back().size(); ++q) {
                const ON_BrepEdge& a = b.m_E[edges[groups.back()[q]]];
                for (size_t j = 0; j < edges.size(); ++j) {
                    if (owner[j] >= 0) continue;
                    const ON_BrepEdge& c = b.m_E[edges[j]];
                    bool shares = false;
                    for (int va : {a.m_vi[0], a.m_vi[1]}) shares = shares || (va >= 0 && (va == c.m_vi[0] || va == c.m_vi[1]));
                    if (!shares) continue;
                    owner[j] = owner[i];
                    groups.back().push_back(j);
                }
            }
        }
    }
    std::vector<ON_3dPoint> mids;
    for (int e : edges) mids.push_back(b.m_E[e].PointAt(b.m_E[e].Domain().Mid()));
    auto cur = std::make_unique<ON_Brep>(b);
    bool any = false;
    for (const auto& g : groups) {
        std::vector<int> found;
        for (size_t k : g) {
            int ei = -1;
            double best = 1e300;
            for (int i = 0; i < cur->m_E.Count(); ++i) {
                const ON_BrepEdge& e = cur->m_E[i];
                const double d = e.PointAt(e.Domain().Mid()).DistanceTo(mids[k]);
                if (d < best) best = d, ei = i;
            }
            if (ei >= 0 && best <= 10 * tol) found.push_back(ei);
        }
        std::string why, note;
        std::unique_ptr<ON_Brep> next = found.size() == g.size() ? filletGroup(*cur, found, radius, chamfer, tol, why, note, blend) : nullptr;
        if (next && !note.empty() && std::find(out.notes.begin(), out.notes.end(), note) == out.notes.end()) out.notes.push_back(note);
        if (!next) {
            for (size_t k : g) {
                out.failed.push_back(edges[k]);
                out.why.push_back(why.empty() ? "The edge could not be found again after the others were rounded." : why);
            }
            continue;
        }
        cur = std::move(next);
        any = true;
    }
    if (any) out.brep = std::move(cur);
    return out;
}

}  // namespace

std::vector<int> cornersNotDone(const ON_Brep& b, const std::vector<int>& edges, bool chamfer, std::string& why)
{
    std::vector<EdgeSetup> es(edges.size());
    bool all = true;
    for (size_t i = 0; i < edges.size(); ++i) {
        std::string w, note;
        all = setupEdge(b, edges[i], 1, chamfer, es[i], w, note) && all;
    }
    const Corners c = findCorners(b, edges, all ? &es : nullptr);
    why = c.why;
    return c.bad;
}

FilletResult filletEdges(const ON_Brep& b, const std::vector<int>& edges, double radius, double tol)
{
    return roundEdges(b, edges, radius, false, tol);
}

FilletResult chamferEdges(const ON_Brep& b, const std::vector<int>& edges, double distance, double tol)
{
    return roundEdges(b, edges, distance, true, tol);
}

FilletResult blendEdges(const ON_Brep& b, const std::vector<int>& edges, double distance, double tol)
{
    return roundEdges(b, edges, distance, true, tol, true);
}

namespace {

// Where a surface may be used for FilletSrf: its own domain, widened across (not along) to take in the
// fillet's side when `extend`. `along`: the direction the side runs in.
struct Extent {
    ON_Interval d[2];
    bool inside(const ON_2dPoint& q) const
    {
        const double e0 = 1e-9 * d[0].Length(), e1 = 1e-9 * d[1].Length();
        return q.x >= d[0].Min() - e0 && q.x <= d[0].Max() + e0 && q.y >= d[1].Min() - e1 && q.y <= d[1].Max() + e1;
    }
};

}  // namespace

namespace {

FilletSrfResult roundSurfaces(const ON_Brep& a, const ON_3dPoint& pickA, const ON_Brep& b, const ON_3dPoint& pickB,
                              double R, bool chamfer, bool extend, bool trim, double tol)
{
    FilletSrfResult out;
    if (a.m_F.Count() != 1 || b.m_F.Count() != 1) {
        out.why = chamfer ? "Pick single surfaces (for the edges of a polysurface use ChamferEdge, or take a face out with ExtractSrf)."
                          : "Pick single surfaces (for the edges of a polysurface use FilletEdge, or take a face out with ExtractSrf).";
        return out;
    }
    if (!(R > tol)) {
        out.why = chamfer ? "The distance must be larger than the tolerance." : "The radius must be larger than the tolerance.";
        return out;
    }
    const double size = R;
    const ON_Surface* S[2] = {a.m_F[0].SurfaceOf(), b.m_F[0].SurfaceOf()};
    const ON_3dPoint pick[2] = {pickA, pickB};
    const bool trimmed[2] = {!a.FaceIsSurface(0), !b.FaceIsSurface(0)};
    // Each surface moves towards the other's picked half (that is where the corner is).
    double off[2];
    for (int k = 0; k < 2; ++k) {
        double u, v;
        nearestOnSurface(*S[k], pick[k], u, v);
        const double d = S[k]->NormalAt(u, v) * (pick[1 - k] - pick[k]);
        off[k] = d < 0 ? -R : R;
    }
    Ball ball;
    if (!rollBall(*S[0], off[0], *S[1], off[1], 0.5 * (pickA + pickB), 1.0, 1e300, tol, ball, out.why, false, chamfer)) return out;
    if (chamfer) {
        // The ball whose feet lie `size` from where the surfaces meet: from the angle its arc spans near
        // the picks, d = r tan(angle / 2); rolled again with that radius.
        ON_3dPoint P1, P2;
        ON_2dPoint q1, q2;
        const double s0 = nearestParamOn(*ball.C, 0.5 * (pickA + pickB));
        ball.feet(s0, P1, P2, q1, q2);
        const ON_3dPoint c = ball.C->PointAt(s0);
        ON_3dVector va = P1 - c, vb = P2 - c;
        if (!va.Unitize() || !vb.Unitize()) {
            out.why = "The chamfer could not be placed between the surfaces.";
            return out;
        }
        const double angle = std::acos(std::clamp(va * vb, -1.0, 1.0));
        if (angle < ON_PI / 180) {
            out.why = "The surfaces meet smoothly there; there is nothing to chamfer.";
            return out;
        }
        R = size / std::tan(0.5 * angle);
        for (double& o : off) o = o < 0 ? -R : R;
        Ball again;
        if (!rollBall(*S[0], off[0], *S[1], off[1], 0.5 * (pickA + pickB), 1.0, 1e300, tol, again, out.why, false, true)) return out;
        ball = std::move(again);
    }
    const ON_Curve& C = *ball.C;
    const ON_Interval cd = C.Domain();
    const bool loop = C.IsClosed();
    // The extent of each surface: its domain, widened across towards the fillet's side when extending.
    Extent ext[2];
    for (int k = 0; k < 2; ++k) {
        ext[k].d[0] = S[k]->Domain(0);
        ext[k].d[1] = S[k]->Domain(1);
        if (!extend || trimmed[k]) continue;
        // The side's (u, v) over the centre's whole path; it runs mostly in one direction ("along").
        std::vector<ON_2dPoint> q;
        for (const auto& f : ball.table) q.emplace_back(k == 0 ? f.u1 : f.u2, k == 0 ? f.v1 : f.v2);
        // The direction the side runs in, from its own direction near the picks (out in the grown surfaces
        // the path may bend away, so its whole extent misleads).
        int along = 0;
        {
            const double sm = nearestParamOn(C, 0.5 * (pickA + pickB)), e = 1e-3 * cd.Length();
            ON_3dPoint P1, P2;
            ON_2dPoint a0, a1, b0, b1;
            ball.feet(std::max(cd.Min(), sm - e), P1, P2, a0, b0);
            ball.feet(std::min(cd.Max(), sm + e), P1, P2, a1, b1);
            const ON_2dPoint q0 = k == 0 ? a0 : b0, q1 = k == 0 ? a1 : b1;
            along = std::abs(q1.x - q0.x) / ext[k].d[0].Length() > std::abs(q1.y - q0.y) / ext[k].d[1].Length() ? 0 : 1;
        }
        const int across = 1 - along;
        // Widen across to take in the side where it runs within the surface's own length, and a little
        // past it (so the cut there falls inside the widened surface and divides it).
        double needLo = 1e300, needHi = -1e300;
        for (const auto& p : q) {
            const double alongVal = along == 0 ? p.x : p.y, acrossVal = along == 0 ? p.y : p.x;
            if (!ext[k].d[along].Includes(alongVal)) continue;
            needLo = std::min(needLo, acrossVal), needHi = std::max(needHi, acrossVal);
        }
        const double margin = 0.02 * ext[k].d[across].Length();
        if (needLo <= needHi) {
            if (needLo < ext[k].d[across].Min()) ext[k].d[across].m_t[0] = needLo - margin;
            if (needHi > ext[k].d[across].Max()) ext[k].d[across].m_t[1] = needHi + margin;
        }
        // Only as far as the grown surface the feet lie on reaches.
        const ON_Interval g = ball.G1 && k == 0 ? ball.G1->Domain(across) : ball.G2->Domain(across);
        ext[k].d[across].Intersection(g);
    }
    // Where each side stays on its surface: the run of the centre's path round the point nearest the
    // picks, its ends found by bisection.
    auto footUV = [&](double s, int k) {
        ON_3dPoint P1, P2;
        ON_2dPoint q1, q2;
        ball.feet(s, P1, P2, q1, q2);
        return k == 0 ? q1 : q2;
    };
    const double sNear = nearestParamOn(C, 0.5 * (pickA + pickB));
    // On each surface the fillet must lie between the pick and the other surface (a ball too big for the
    // corner would touch beyond the picked part, on the far side).
    {
        ON_3dPoint P1, P2;
        ON_2dPoint q1, q2;
        ball.feet(sNear, P1, P2, q1, q2);
        for (int k = 0; k < 2; ++k) {
            double u, v;
            nearestOnSurface(k == 0 ? *ball.G1 : *ball.G2, pick[1 - k], u, v);
            const ON_3dPoint towards = (k == 0 ? *ball.G1 : *ball.G2).PointAt(u, v);
            if (((k == 0 ? P1 : P2) - pick[k]) * (towards - pick[k]) <= 0) {
                out.why = "The radius is too large for the corner between the picked parts.";
                return out;
            }
        }
    }
    double lo[2], hi[2];
    bool whole[2] = {false, false};
    for (int k = 0; k < 2; ++k) {
        if (!ext[k].inside(footUV(sNear, k))) {
            out.why = extend ? "The fillet does not fit on the surfaces there (the radius may be too large)."
                             : "The surfaces stop short of the fillet; turn Extend on, or use a smaller radius.";
            return out;
        }
        const int n = 256;
        auto edgeOf = [&](double dir) {
            for (int i = 1; i <= n; ++i) {
                double s = sNear + dir * (cd.Length() * i / n);
                if (!loop && (s < cd.Min() || s > cd.Max())) return dir < 0 ? cd.Min() : cd.Max();
                if (loop) s = cd.Min() + std::fmod(s - cd.Min() + 4 * cd.Length(), cd.Length());
                if (!ext[k].inside(footUV(s, k))) {
                    // Bisect between inS and s (unwrapped).
                    double x0 = sNear + dir * (cd.Length() * (i - 1) / n), x1 = sNear + dir * (cd.Length() * i / n);
                    auto wrap = [&](double x) { return loop ? cd.Min() + std::fmod(x - cd.Min() + 4 * cd.Length(), cd.Length()) : x; };
                    for (int it = 0; it < 50; ++it) {
                        const double xm = 0.5 * (x0 + x1);
                        (ext[k].inside(footUV(wrap(xm), k)) ? x0 : x1) = xm;
                    }
                    return x0;  // unwrapped
                }
            }
            return std::nan("");  // all the way round
        };
        lo[k] = edgeOf(-1);
        hi[k] = edgeOf(1);
        whole[k] = std::isnan(lo[k]) || std::isnan(hi[k]);
    }
    // The fillet: fitted only where both sides are on their surfaces (the path through the grown
    // surfaces runs far beyond; out there they bend a lot and would make the fit heavy or fail).
    double fLo = cd.Min(), fHi = cd.Max();
    if (!(whole[0] && whole[1])) {
        fLo = -1e300, fHi = 1e300;
        for (int k = 0; k < 2; ++k)
            if (!whole[k]) fLo = std::max(fLo, lo[k]), fHi = std::min(fHi, hi[k]);
        if (!(fHi > fLo)) {
            out.why = "The fillet does not fit on the surfaces there.";
            return out;
        }
    }
    std::unique_ptr<ON_Brep> fillet = lightened(fitSectionsAlong([&](double x) { return ball.section(x); }, fLo, fHi, {fLo, fHi}, tol), tol);
    if (!fillet) {
        out.why = chamfer ? "The chamfer could not be made with this distance here; try a smaller distance." : "The fillet could not be made with this radius here (the surfaces turn too sharply for it); try a smaller radius.";
        return out;
    }
    out.fillet = std::move(fillet);
    if (!trim) {
        out.first = std::make_unique<ON_Brep>(a);
        out.second = std::make_unique<ON_Brep>(b);
        return out;
    }
    // Each surface: (widened, when extending) cut along where the ball touches it, the picked piece kept.
    for (int k = 0; k < 2; ++k) {
        const ON_Brep& in = k == 0 ? a : b;
        const ON_Surface& G = k == 0 ? *ball.G1 : *ball.G2;
        std::unique_ptr<ON_Brep> base;
        if (trimmed[k]) base = std::make_unique<ON_Brep>(in);
        else {
            std::unique_ptr<ON_Surface> w(G.DuplicateSurface());
            for (int dir = 0; dir < 2; ++dir)
                if (!G.IsClosed(dir) && !w->Trim(dir, ext[k].d[dir])) w.reset();
            if (!w) {
                out.why = "The surface could not be widened to the fillet.";
                return out;
            }
            const bool rev = in.m_F[0].m_bRev;
            base = brepOf(std::move(w));
            if (base && rev) base->Flip();
        }
        if (!base) {
            out.why = "The surface could not be cut.";
            return out;
        }
        const ON_Surface& BS = *base->m_F[0].SurfaceOf();
        // The side, sampled along its run on this surface; (u, v) kept continuous (unwrapped across a seam).
        double from = whole[k] ? cd.Min() : lo[k], to = whole[k] ? cd.Max() : hi[k];
        if (whole[k]) {
            // A closed run: start where it crosses the surface's seam, if it has one.
            for (int i = 0; i < int(ball.table.size()) - 1; ++i) {
                const ON_2dPoint q0 = footUV(ball.table[size_t(i)].s, k), q1 = footUV(ball.table[size_t(i + 1)].s, k);
                bool jump = false;
                for (int dir = 0; dir < 2; ++dir)
                    if (BS.IsClosed(dir) && std::abs((dir == 0 ? q1.x - q0.x : q1.y - q0.y)) > 0.5 * BS.Domain(dir).Length()) jump = true;
                if (jump) {
                    from = ball.table[size_t(i)].s;
                    to = from + cd.Length();
                    break;
                }
            }
        }
        const int n = 16 * std::max(8, C.SpanCount());
        std::vector<double> ts;
        std::vector<ON_3dPoint> uvs, xyz;
        ON_2dPoint prev;
        for (int i = 0; i <= n; ++i) {
            const double x = from + (to - from) * i / n;
            const double sw = loop ? cd.Min() + std::fmod(x - cd.Min() + 4 * cd.Length(), cd.Length()) : x;
            ON_2dPoint q = footUV(sw, k);
            if (i > 0)
                for (int dir = 0; dir < 2; ++dir) {
                    if (!BS.IsClosed(dir)) continue;
                    const double L = BS.Domain(dir).Length();
                    double& c = dir == 0 ? q.x : q.y;
                    const double pc = dir == 0 ? prev.x : prev.y;
                    while (c - pc > 0.5 * L) c -= L;
                    while (pc - c > 0.5 * L) c += L;
                }
            prev = q;
            ts.push_back(x);
            uvs.emplace_back(q.x, q.y, 0);
        }
        // Ends on the boundary exactly (snap a coordinate that is at a domain end).
        for (size_t e : {size_t(0), uvs.size() - 1}) {
            for (int dir = 0; dir < 2; ++dir) {
                const ON_Interval d = BS.Domain(dir);
                double& c = dir == 0 ? uvs[e].x : uvs[e].y;
                if (std::abs(c - d.Min()) < 1e-6 * d.Length()) c = d.Min();
                if (std::abs(c - d.Max()) < 1e-6 * d.Length()) c = d.Max();
            }
        }
        // A closed run that was unwrapped (it may go round either way): shift it by whole turns so all of
        // it lies in the domain, its ends on the seam.
        for (int dir = 0; dir < 2 && whole[k]; ++dir) {
            if (!BS.IsClosed(dir)) continue;
            const ON_Interval d = BS.Domain(dir);
            double lowest = 1e300;
            for (const auto& q : uvs) lowest = std::min(lowest, dir == 0 ? q.x : q.y);
            const double shift = d.Length() * std::round((d.Min() - lowest) / d.Length());
            for (auto& q : uvs) (dir == 0 ? q.x : q.y) += shift;
        }
        for (const auto& q : uvs) xyz.push_back(BS.PointAt(q.x, q.y));
        std::vector<double> kb{from};
        for (int i = 1; i < 8 * std::max(1, C.SpanCount()); ++i) kb.push_back(from + (to - from) * i / (8 * std::max(1, C.SpanCount())));
        kb.push_back(to);
        auto uvc = fitCurveToSamplesWithBreaks(ts, uvs, kb, 3);
        auto c3 = fitCurveToSamplesWithBreaks(ts, xyz, kb, 3);
        if (!uvc || !c3) {
            out.why = "The surface could not be cut along the fillet.";
            return out;
        }
        uvc->SetCV(0, uvs.front());
        uvc->SetCV(uvc->CVCount() - 1, uvs.back());
        c3->SetCV(0, xyz.front());
        c3->SetCV(c3->CVCount() - 1, xyz.back());
        uvc->ChangeDimension(2);
        std::vector<FaceCut> cuts(1);
        cuts[0].faceA = 0;
        cuts[0].curve = std::move(c3);
        cuts[0].uvA = std::move(uvc);
        BrepPieces bp = splitAlong(*base, cuts, tol);
        if (!bp.whole || bp.regions < 2) {
            out.why = "The surface could not be cut along the fillet.";
            return out;
        }
        double u, v;
        nearestOnSurface(BS, pick[k], u, v);
        auto kept = regionBrep(bp, regionAt(bp, 0, BS.PointAt(u, v)));
        if (!kept) {
            out.why = "The surface could not be cut along the fillet.";
            return out;
        }
        (k == 0 ? out.first : out.second) = std::move(kept);
    }
    return out;
}

}  // namespace

FilletSrfResult filletSurfaces(const ON_Brep& a, const ON_3dPoint& pickA, const ON_Brep& b, const ON_3dPoint& pickB,
                               double radius, bool extend, bool trim, double tol)
{
    return roundSurfaces(a, pickA, b, pickB, radius, false, extend, trim, tol);
}

FilletSrfResult chamferSurfaces(const ON_Brep& a, const ON_3dPoint& pickA, const ON_Brep& b, const ON_3dPoint& pickB,
                                double distance, bool extend, bool trim, double tol)
{
    return roundSurfaces(a, pickA, b, pickB, distance, true, extend, trim, tol);
}

}  // namespace dn

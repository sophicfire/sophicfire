// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Features of a solid (batch 32B, docs/commands/ai_native_features.md). See Features.h.
#include "core/Features.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <numeric>
#include <set>

#include "core/CurveMath.h"
#include "core/Measure.h"
#include "core/PartsByIndex.h"
#include "core/Untrim.h"

namespace dn {

namespace {

constexpr double kDeg = ON_PI / 180;

ON_3dVector unitOf(ON_3dVector v)
{
    v.Unitize();
    return v;
}

// ---- faces and edges -----------------------------------------------------------------------------------------------

enum class Kind { Plane, Cylinder, Cone, Sphere, Torus, Free };

struct FaceGeo {
    Kind kind = Kind::Free;
    ON_Plane plane;
    ON_Cylinder cyl;
    ON_Cone cone;
    ON_Sphere sph;
    ON_Torus tor;
    double radius = 0;           // cylinder, sphere; a torus's tube; a free face's (largest curvature) radius at its middle
    ON_3dPoint mid;              // a point in the middle of its trimmed area
    ON_3dVector n;               // outward normal there
    bool convex = false;         // a curved face bulging out (its axis or centre inside the solid)
    bool inner = false;          // it has inner loops
    std::vector<ON_3dPoint> rim;  // points along its edges
    std::vector<int> edges;       // its edges (every loop)
    std::vector<int> outerEdges;  // its outer loop's edges
};

// Where along the trim its 3D point comes nearest `p`.
double trimParamNear(const ON_BrepTrim& t, const ON_Surface& s, const ON_3dPoint& p)
{
    const ON_Interval d = t.Domain();
    auto dist = [&](double x) {
        const ON_3dPoint uv = t.PointAt(x);
        return s.PointAt(uv.x, uv.y).DistanceTo(p);
    };
    constexpr int kSteps = 16;
    int best = 0;
    double bestD = ON_DBL_MAX;
    for (int i = 0; i <= kSteps; ++i)
        if (const double dd = dist(d.ParameterAt(double(i) / kSteps)); dd < bestD) bestD = dd, best = i;
    double lo = d.ParameterAt(double(std::max(0, best - 1)) / kSteps), hi = d.ParameterAt(double(std::min(kSteps, best + 1)) / kSteps);
    for (int k = 0; k < 30; ++k) {
        const double a = lo + 0.382 * (hi - lo), c = lo + 0.618 * (hi - lo);
        if (dist(a) < dist(c)) hi = c;
        else lo = a;
    }
    return 0.5 * (lo + hi);
}

// The 3D direction into the face from its trim at parameter s (the face lies left of its trims in (u, v)).
ON_3dVector intoFace(const ON_BrepTrim& t, const ON_Surface& s, double x)
{
    const ON_3dPoint uv = t.PointAt(x);
    const ON_3dVector tan = t.TangentAt(x);
    ON_3dPoint p;
    ON_3dVector su, sv;
    if (!s.Ev1Der(uv.x, uv.y, p, su, sv)) return ON_3dVector::ZeroVector;
    return unitOf(-tan.y * su + tan.x * sv);
}

// The face across edge `ei` from face `fi` (-1: none, or the same face along a seam).
int across(const ON_Brep& b, int ei, int fi)
{
    const ON_BrepEdge& e = b.m_E[ei];
    for (int k = 0; k < e.m_ti.Count(); ++k) {
        const ON_BrepTrim& t = b.m_T[e.m_ti[k]];
        const int f = t.m_li >= 0 ? b.m_L[t.m_li].m_fi : -1;
        if (f >= 0 && f != fi) return f;
    }
    return -1;
}

struct Model {
    const ON_Brep& b;
    double tol;   // the model's
    double gtol;  // for recognising shapes (10 x)
    std::vector<FaceGeo> faces;
    std::vector<char> tangent;  // per edge
    std::vector<int> convexity;  // per edge: +1 convex, -1 concave, 0 neither (tangent, an open edge, a seam)
    double boxMid = 0;           // the middle one of the solid's box sizes
    mutable std::vector<double> areas;  // per face, found when first asked (-1: not yet)

    double areaOf(int fi) const
    {
        if (areas.empty()) areas.assign(size_t(b.m_F.Count()), -1);
        double& a = areas[size_t(fi)];
        if (a < 0) {
            std::unique_ptr<ON_Brep> one(b.DuplicateFace(fi, false));
            a = one ? brepAreaQuick(*one) : 0;
        }
        return a;
    }

    Model(const ON_Brep& brep, double t) : b(brep), tol(t), gtol(std::max(10 * t, 1e-6))
    {
        faces.resize(size_t(b.m_F.Count()));
        for (int fi = 0; fi < b.m_F.Count(); ++fi) faces[size_t(fi)] = geoOf(fi);
        tangent.assign(size_t(b.m_E.Count()), 0);
        convexity.assign(size_t(b.m_E.Count()), 0);
        for (int ei = 0; ei < b.m_E.Count(); ++ei) {
            tangent[size_t(ei)] = edgeFacesTangent(b, ei);
            if (!tangent[size_t(ei)]) convexity[size_t(ei)] = convexityOf(ei);
        }
        const ON_BoundingBox box = b.BoundingBox();
        double d[3] = {box.m_max.x - box.m_min.x, box.m_max.y - box.m_min.y, box.m_max.z - box.m_min.z};
        std::sort(d, d + 3);
        boxMid = d[1];
    }

    FaceGeo geoOf(int fi) const
    {
        FaceGeo g;
        const ON_BrepFace& f = b.m_F[fi];
        const ON_Surface* s = f.SurfaceOf();
        const ON_2dPoint uv = faceMiddleUv(b, fi);
        if (s) {
            g.mid = s->PointAt(uv.x, uv.y);
            g.n = outwardNormalAt(b, fi, uv.x, uv.y);
        }
        for (int li = 0; li < f.LoopCount(); ++li) {
            const ON_BrepLoop* l = f.Loop(li);
            if (!l) continue;
            if (l->m_type == ON_BrepLoop::inner) g.inner = true;
            for (int ti = 0; ti < l->TrimCount(); ++ti) {
                const ON_BrepTrim* t = l->Trim(ti);
                const ON_BrepEdge* e = t ? t->Edge() : nullptr;
                if (!e) continue;
                g.edges.push_back(e->m_edge_index);
                if (l->m_type == ON_BrepLoop::outer) g.outerEdges.push_back(e->m_edge_index);
                for (int k = 0; k <= 8; ++k) g.rim.push_back(e->PointAt(e->Domain().ParameterAt(k / 8.0)));
            }
        }
        if (!s) return g;
        if (s->IsPlanar(&g.plane, gtol)) {
            g.kind = Kind::Plane;
        } else if (s->IsCylinder(&g.cyl, gtol)) {
            g.kind = Kind::Cylinder;
            g.radius = g.cyl.circle.Radius();
            const ON_3dPoint o = g.cyl.circle.plane.origin;
            const ON_3dVector a = unitOf(g.cyl.Axis());
            const ON_3dVector out = (g.mid - o) - ((g.mid - o) * a) * a;
            g.convex = out * g.n > 0;
        } else if (s->IsCone(&g.cone, gtol)) {
            g.kind = Kind::Cone;
            const ON_3dPoint apex = g.cone.ApexPoint();
            const ON_3dVector a = unitOf(g.cone.Axis());
            const ON_3dVector out = (g.mid - apex) - ((g.mid - apex) * a) * a;
            g.convex = out * g.n > 0;
        } else if (s->IsSphere(&g.sph, gtol)) {
            g.kind = Kind::Sphere;
            g.radius = g.sph.Radius();
            g.convex = (g.mid - g.sph.Center()) * g.n > 0;
        } else if (s->IsTorus(&g.tor, gtol)) {
            g.kind = Kind::Torus;
            g.radius = g.tor.minor_radius;
            g.convex = (g.mid - tubeCentre(g.tor, g.mid)) * g.n > 0;
        } else {
            g.kind = Kind::Free;
            g.radius = curvatureRadius(*s, uv);
        }
        return g;
    }

    // The point of the torus's tube centre circle nearest p.
    static ON_3dPoint tubeCentre(const ON_Torus& t, const ON_3dPoint& p)
    {
        const ON_3dVector z = unitOf(t.plane.zaxis);
        ON_3dVector v = p - t.plane.origin;
        v -= (v * z) * z;
        if (!v.Unitize()) return t.plane.origin;
        return t.plane.origin + t.major_radius * v;
    }

    // 1 / the largest principal curvature at (u, v) (0 where flat).
    static double curvatureRadius(const ON_Surface& s, const ON_2dPoint& uv, double* smallRatio = nullptr)
    {
        ON_3dPoint p;
        ON_3dVector ds, dt, dss, dst, dtt;
        if (!s.Ev2Der(uv.x, uv.y, p, ds, dt, dss, dst, dtt)) return 0;
        ON_3dVector n = ON_CrossProduct(ds, dt);
        if (!n.Unitize()) return 0;
        double gauss = 0, mean = 0, k1 = 0, k2 = 0;
        ON_3dVector K1, K2;
        if (!ON_EvPrincipalCurvatures(ds, dt, dss, dst, dtt, n, &gauss, &mean, &k1, &k2, K1, K2)) return 0;
        if (smallRatio) *smallRatio = std::abs(k1) > 1e-12 ? std::abs(k2) / std::abs(k1) : 1;
        return std::abs(k1) > 1e-12 ? 1 / std::abs(k1) : 0;
    }

    int convexityOf(int ei) const
    {
        const ON_BrepEdge& e = b.m_E[ei];
        if (e.m_ti.Count() != 2) return 0;
        const ON_BrepTrim* t[2] = {&b.m_T[e.m_ti[0]], &b.m_T[e.m_ti[1]]};
        int fi[2];
        for (int k = 0; k < 2; ++k) fi[k] = t[k]->m_li >= 0 ? b.m_L[t[k]->m_li].m_fi : -1;
        if (fi[0] < 0 || fi[1] < 0 || fi[0] == fi[1]) return 0;
        int votes = 0;
        for (double frac : {0.3, 0.7}) {
            const ON_3dPoint p = e.PointAt(e.Domain().ParameterAt(frac));
            ON_3dVector n[2], w[2];
            bool ok = true;
            for (int k = 0; k < 2; ++k) {
                const ON_Surface* s = b.m_F[fi[k]].SurfaceOf();
                if (!s) {
                    ok = false;
                    break;
                }
                const double x = trimParamNear(*t[k], *s, p);
                const ON_3dPoint uv = t[k]->PointAt(x);
                n[k] = outwardNormalAt(b, fi[k], uv.x, uv.y);
                w[k] = intoFace(*t[k], *s, x);
            }
            if (!ok) continue;
            const double a = n[0] * w[1], c = n[1] * w[0];
            if (a < -0.02 && c < -0.02) ++votes;
            else if (a > 0.02 && c > 0.02) --votes;
        }
        return votes > 0 ? 1 : votes < 0 ? -1 : 0;
    }

    bool isLine(int ei, ON_3dVector* dir = nullptr) const
    {
        const ON_BrepEdge& e = b.m_E[ei];
        if (!e.IsLinear(gtol)) return false;
        if (dir) *dir = unitOf(e.PointAtEnd() - e.PointAtStart());
        return true;
    }

    double length(int ei) const
    {
        const ON_BrepEdge& e = b.m_E[ei];
        return arcLength(e, e.Domain()[0], e.Domain()[1]);
    }

    // The faces across this face's tangent edges, and those edges.
    void tangentAcross(int fi, std::vector<int>& faces, std::vector<int>& edges) const
    {
        std::set<int> fs;
        for (int ei : this->faces[size_t(fi)].edges)
            if (tangent[size_t(ei)]) {
                const int o = across(b, ei, fi);
                if (o < 0) continue;
                fs.insert(o);
                edges.push_back(ei);
            }
        faces.assign(fs.begin(), fs.end());
    }

    // Whether two faces are pieces of the same cylinder, torus or sphere (a surface split along seams).
    bool samePiece(int a, int c) const
    {
        const FaceGeo& x = faces[size_t(a)];
        const FaceGeo& y = faces[size_t(c)];
        if (x.kind != y.kind) return false;
        if (std::abs(x.radius - y.radius) > gtol) return false;
        switch (x.kind) {
        case Kind::Cylinder: return coaxial(x.cyl.circle.plane.origin, x.cyl.Axis(), y.cyl.circle.plane.origin, y.cyl.Axis());
        case Kind::Torus:
            return x.tor.plane.origin.DistanceTo(y.tor.plane.origin) <= gtol && std::abs(x.tor.major_radius - y.tor.major_radius) <= gtol &&
                   std::abs(std::abs(unitOf(x.tor.plane.zaxis) * unitOf(y.tor.plane.zaxis)) - 1) < 1e-6;
        case Kind::Sphere: return x.sph.Center().DistanceTo(y.sph.Center()) <= gtol;
        default: return false;
        }
    }

    bool coaxial(const ON_3dPoint& o1, ON_3dVector a1, const ON_3dPoint& o2, ON_3dVector a2) const
    {
        a1 = unitOf(a1), a2 = unitOf(a2);
        if (std::abs(std::abs(a1 * a2) - 1) > 1e-6) return false;
        const ON_3dVector d = o2 - o1;
        return (d - (d * a1) * a1).Length() <= 2 * gtol;
    }
};

// The angle the points cover round an axis (radians, 2π when all the way round): 2π less the largest gap.
double angularSpan(std::vector<double> angles)
{
    if (angles.size() < 2) return 0;
    std::sort(angles.begin(), angles.end());
    double gap = angles.front() + 2 * ON_PI - angles.back();
    for (size_t i = 1; i < angles.size(); ++i) gap = std::max(gap, angles[i] - angles[i - 1]);
    return 2 * ON_PI - gap;
}

double cylinderSpan(const FaceGeo& g)
{
    const ON_Plane& pl = g.cyl.circle.plane;
    std::vector<double> a;
    for (const ON_3dPoint& p : g.rim) {
        const ON_3dVector v = p - pl.origin;
        a.push_back(std::atan2(v * pl.yaxis, v * pl.xaxis));
    }
    return angularSpan(a);
}

double torusMinorSpan(const FaceGeo& g)
{
    const ON_3dVector z = unitOf(g.tor.plane.zaxis);
    std::vector<double> a;
    for (const ON_3dPoint& p : g.rim) {
        const ON_3dPoint c = Model::tubeCentre(g.tor, p);
        const ON_3dVector r = unitOf(c - g.tor.plane.origin);
        const ON_3dVector w = p - c;
        a.push_back(std::atan2(w * z, w * r));
    }
    return angularSpan(a);
}

// ---- fillets ---------------------------------------------------------------------------------------------------------

std::vector<char> findFillets(const Model& m)
{
    const ON_Brep& b = m.b;
    const int nf = b.m_F.Count();
    std::vector<char> fillet(size_t(nf), 0);
    auto rails = [&](int fi, std::vector<int>& others, std::vector<int>& edges) {
        std::vector<int> fs, es;
        m.tangentAcross(fi, fs, es);
        for (int o : fs)
            if (!m.samePiece(fi, o)) others.push_back(o);
        for (int ei : es)
            if (int o = across(b, ei, fi); o >= 0 && !m.samePiece(fi, o)) edges.push_back(ei);
    };
    for (int fi = 0; fi < nf; ++fi) {
        const FaceGeo& g = m.faces[size_t(fi)];
        std::vector<int> others, edges;
        rails(fi, others, edges);
        if (others.size() < 2) continue;
        switch (g.kind) {
        case Kind::Cylinder: {
            // Along a straight edge: its sides are lines along the axis; it turns less than half a turn (a slot's
            // round end turns half a turn, a boss's side all the way round, and meets its fillets along circles).
            const ON_3dVector axis = unitOf(g.cyl.Axis());
            int axial = 0;
            for (int ei : edges) {
                ON_3dVector d;
                if (m.isLine(ei, &d) && std::abs(std::abs(d * axis) - 1) < 1e-4) ++axial;
            }
            fillet[size_t(fi)] = axial >= 2 && cylinderSpan(g) < 175 * kDeg;
            break;
        }
        case Kind::Torus: {
            int curved = 0;
            for (int ei : edges)
                if (!m.isLine(ei)) ++curved;
            fillet[size_t(fi)] = curved >= 2 && torusMinorSpan(g) < 175 * kDeg;
            break;
        }
        case Kind::Free: {
            // A rounding blend: curved one way, nearly straight the other, its middle within about a quarter turn of
            // its sides (a lofted panel tangent to its neighbours is wider than that).
            const ON_Surface* s = b.m_F[fi].SurfaceOf();
            double ratio = 1;
            const double r = s ? Model::curvatureRadius(*s, faceMiddleUv(b, fi), &ratio) : 0;
            if (r <= 0 || ratio > 0.2) break;
            double nearest = ON_DBL_MAX;
            for (int ei : edges) {
                const ON_BrepEdge& e = b.m_E[ei];
                for (int k = 0; k <= 8; ++k) nearest = std::min(nearest, e.PointAt(e.Domain().ParameterAt(k / 8.0)).DistanceTo(g.mid));
            }
            fillet[size_t(fi)] = nearest <= 1.7 * r;
            break;
        }
        default: break;
        }
    }
    // Corners where fillets meet (a sphere, or a free patch): tangent to two or more fillets of its radius.
    for (int pass = 0; pass < 2; ++pass)
        for (int fi = 0; fi < nf; ++fi) {
            const FaceGeo& g = m.faces[size_t(fi)];
            if (fillet[size_t(fi)] || (g.kind != Kind::Sphere && g.kind != Kind::Free) || g.radius <= 0) continue;
            std::vector<int> others, edges;
            rails(fi, others, edges);
            int alike = 0;
            for (int o : others)
                if (fillet[size_t(o)] && std::abs(m.faces[size_t(o)].radius - g.radius) <= std::max(m.gtol, 0.02 * g.radius)) ++alike;
            if (alike >= 2) fillet[size_t(fi)] = 1;
        }
    return fillet;
}

// ---- chamfers --------------------------------------------------------------------------------------------------------

struct ChamferFace {
    double d1 = 0, d2 = 0;  // set back on the two faces
    int f1 = -1, f2 = -1;
    std::vector<int> edges;  // along its two sides
    bool corner = false;     // a corner where chamfers meet
};

std::map<int, ChamferFace> findChamfers(const Model& m, const std::vector<char>& fillet)
{
    const ON_Brep& b = m.b;
    std::map<int, ChamferFace> out;
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        const FaceGeo& g = m.faces[size_t(fi)];
        if (fillet[size_t(fi)] || g.inner) continue;
        if (g.kind == Kind::Plane) {
            const ON_3dVector nF = g.n;
            double bestLen = 0;
            ChamferFace best;
            for (size_t i = 0; i < g.outerEdges.size(); ++i)
                for (size_t j = i + 1; j < g.outerEdges.size(); ++j) {
                    const int e1 = g.outerEdges[i], e2 = g.outerEdges[j];
                    ON_3dVector d1, d2;
                    if (!m.isLine(e1, &d1) || !m.isLine(e2, &d2) || std::abs(d1 * d2) < 0.996) continue;
                    const int c1 = m.convexity[size_t(e1)], c2 = m.convexity[size_t(e2)];
                    if (c1 == 0 || c1 != c2) continue;
                    const int a = across(b, e1, fi), c = across(b, e2, fi);
                    if (a < 0 || c < 0 || a == c || m.faces[size_t(a)].kind != Kind::Plane || m.faces[size_t(c)].kind != Kind::Plane) continue;
                    const ON_3dVector nA = m.faces[size_t(a)].n, nB = m.faces[size_t(c)].n;
                    const double da = nF * nA, db = nF * nB;
                    if (da < 0.05 || da > 0.995 || db < 0.05 || db > 0.995 || std::abs(nA * nB) > 0.995) continue;
                    const ON_Line l1(b.m_E[e1].PointAtStart(), b.m_E[e1].PointAtEnd());
                    const ON_3dPoint m2 = b.m_E[e2].PointAt(b.m_E[e2].Domain().Mid());
                    const double width = l1.DistanceTo(m2);
                    const double len = std::max(m.length(e1), m.length(e2));
                    if (width > 0.6 * len || width > 0.35 * m.boxMid) continue;
                    if (len <= bestLen) continue;
                    // A strip cut at an edge between bigger faces (a many-sided prism's sides are alike).
                    if (m.areaOf(fi) > 0.5 * std::min(m.areaOf(a), m.areaOf(c))) continue;
                    // The edge it replaced: where the two faces' planes meet.
                    ON_Line x;
                    if (!ON_Intersect(m.faces[size_t(a)].plane, m.faces[size_t(c)].plane, x)) continue;
                    const ON_3dPoint m1 = b.m_E[e1].PointAt(b.m_E[e1].Domain().Mid());
                    bestLen = len;
                    best = {x.DistanceTo(m1, false), x.DistanceTo(m2, false), a, c, {e1, e2}, false};
                }
            if (bestLen > 0) out[fi] = best;
        } else if (g.kind == Kind::Cone && g.edges.size() >= 2) {
            // A conical chamfer at a round edge: between a plane square to its axis and a cylinder round it that bulges
            // out (a boss, a shaft); at a hole's rim it is the hole's countersink instead.
            const ON_3dVector axis = unitOf(g.cone.Axis());
            int plane = -1, cyl = -1;
            int conv = 0;
            bool ok = true;
            for (int ei : g.edges) {
                const int o = across(b, ei, fi);
                if (o < 0 || m.convexity[size_t(ei)] == 0) {
                    ok = false;
                    break;
                }
                if (conv == 0) conv = m.convexity[size_t(ei)];
                else if (conv != m.convexity[size_t(ei)]) ok = false;
                const FaceGeo& og = m.faces[size_t(o)];
                if (og.kind == Kind::Plane && std::abs(std::abs(unitOf(og.plane.zaxis) * axis) - 1) < 1e-4) plane = o;
                else if (og.kind == Kind::Cylinder && og.convex && m.coaxial(og.cyl.circle.plane.origin, og.cyl.Axis(), g.cone.ApexPoint(), axis)) cyl = o;
                else ok = false;
            }
            if (!ok || plane < 0 || cyl < 0) continue;
            const ON_3dPoint apex = g.cone.ApexPoint();
            double rMin = ON_DBL_MAX, rMax = 0, tMin = ON_DBL_MAX, tMax = -ON_DBL_MAX;
            for (const ON_3dPoint& p : g.rim) {
                const ON_3dVector v = p - apex;
                const double t = v * axis;
                const double r = (v - t * axis).Length();
                rMin = std::min(rMin, r), rMax = std::max(rMax, r), tMin = std::min(tMin, t), tMax = std::max(tMax, t);
            }
            const double rc = m.faces[size_t(cyl)].radius;
            ChamferFace c;
            c.f1 = plane, c.f2 = cyl;
            c.d1 = std::abs(rc - (std::abs(rMax - rc) > std::abs(rMin - rc) ? rMax : rMin));
            c.d2 = tMax - tMin;
            for (int ei : g.edges) c.edges.push_back(ei);
            out[fi] = c;
        }
    }
    // Corners: a flat face whose every neighbour is a chamfer.
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        const FaceGeo& g = m.faces[size_t(fi)];
        if (out.count(fi) || fillet[size_t(fi)] || g.kind != Kind::Plane || g.inner || g.edges.size() < 3) continue;
        bool all = true;
        for (int ei : g.edges)
            if (int o = across(b, ei, fi); o < 0 || !out.count(o) || out[o].corner) all = false;
        if (all) {
            ChamferFace c;
            c.corner = true;
            out[fi] = c;
        }
    }
    return out;
}

// ---- holes, slots, pockets, bosses ----------------------------------------------------------------------------------

struct Opening {
    int loop = -1, face = -1;
    std::vector<int> edges;
    std::vector<ON_3dPoint> rim;
    ON_3dPoint centre;
};

Opening openingOf(const ON_Brep& b, int loop)
{
    Opening o;
    o.loop = loop;
    const ON_BrepLoop& L = b.m_L[loop];
    o.face = L.m_fi;
    ON_3dVector sum = ON_3dVector::ZeroVector;
    for (int i = 0; i < L.TrimCount(); ++i) {
        const ON_BrepTrim* t = L.Trim(i);
        const ON_BrepEdge* e = t ? t->Edge() : nullptr;
        if (!e) continue;
        o.edges.push_back(e->m_edge_index);
        for (int k = 0; k < 16; ++k) o.rim.push_back(e->PointAt(e->Domain().ParameterAt(k / 16.0)));
    }
    for (const ON_3dPoint& p : o.rim) sum += ON_3dVector(p);
    o.centre = o.rim.empty() ? ON_3dPoint::UnsetPoint : ON_3dPoint(sum / double(o.rim.size()));
    return o;
}

// The outward normal of the opening's face where the opening is (a curved face: at the loop's first trim).
ON_3dVector openingNormal(const ON_Brep& b, const Opening& o)
{
    const ON_BrepLoop& L = b.m_L[o.loop];
    const ON_BrepTrim* t = L.TrimCount() ? L.Trim(0) : nullptr;
    if (!t) return ON_3dVector::ZeroVector;
    const ON_3dPoint uv = t->PointAt(t->Domain().Mid());
    return outwardNormalAt(b, o.face, uv.x, uv.y);
}

std::vector<double> along(const std::vector<ON_3dPoint>& pts, const ON_3dPoint& o, const ON_3dVector& d)
{
    std::vector<double> t;
    for (const ON_3dPoint& p : pts) t.push_back((p - o) * d);
    return t;
}

double maxOf(const std::vector<double>& v) { return v.empty() ? 0 : *std::max_element(v.begin(), v.end()); }
double minOf(const std::vector<double>& v) { return v.empty() ? 0 : *std::min_element(v.begin(), v.end()); }

Info listOfInts(const std::vector<int>& v)
{
    std::vector<Info> l;
    for (int i : v) l.push_back(Info::of(i));
    return Info::listOf(std::move(l));
}

// A footprint's size in the plane: along the direction of its longest straight edge (else the plane's x).
struct Footprint {
    double length = 0, width = 0;
    ON_3dPoint centre;
    ON_3dVector dir;
};
Footprint footprintOf(const Model& m, const std::vector<int>& edges, const std::vector<ON_3dPoint>& pts, const ON_3dPoint& origin,
                      const ON_3dVector& normal)
{
    Footprint f;
    ON_3dVector u = ON_3dVector::ZeroVector;
    double longest = 0;
    for (int ei : edges) {
        ON_3dVector d;
        if (m.isLine(ei, &d) && m.length(ei) > longest) longest = m.length(ei), u = d;
    }
    if (u.IsZero()) {
        u = ON_CrossProduct(normal, ON_3dVector::ZAxis);
        if (u.Length() < 1e-6) u = ON_3dVector::XAxis;
    }
    u = unitOf(u - (u * normal) * normal);
    const ON_3dVector v = unitOf(ON_CrossProduct(normal, u));
    double lo[2] = {ON_DBL_MAX, ON_DBL_MAX}, hi[2] = {-ON_DBL_MAX, -ON_DBL_MAX};
    for (const ON_3dPoint& p : pts) {
        const double a = (p - origin) * u, c = (p - origin) * v;
        lo[0] = std::min(lo[0], a), hi[0] = std::max(hi[0], a), lo[1] = std::min(lo[1], c), hi[1] = std::max(hi[1], c);
    }
    const double a = hi[0] - lo[0], c = hi[1] - lo[1];
    f.centre = origin + 0.5 * (lo[0] + hi[0]) * u + 0.5 * (lo[1] + hi[1]) * v;
    f.length = std::max(a, c), f.width = std::min(a, c);
    f.dir = a >= c ? u : v;
    return f;
}

struct HoleData {
    double diameter = 0, depth = 0;
    bool through = false;
    ON_3dPoint start;
    ON_3dVector axis;
    int startFace = -1, endFace = -1;
};

}  // namespace

// ---- the whole recognition ------------------------------------------------------------------------------------------

std::vector<char> filletFaces(const ON_Brep& b, double tol)
{
    const Model m(b, tol);
    return findFillets(m);
}

FeatureSet recognizeFeatures(const ON_Brep& b, double tol)
{
    FeatureSet out;
    const int nf = b.m_F.Count();
    out.featureOfFace.assign(size_t(nf), -1);
    if (nf == 0) return out;
    const Model m(b, tol);
    out.filletFace = findFillets(m);
    const std::vector<char>& fillet = out.filletFace;
    const std::map<int, ChamferFace> chamfers = findChamfers(m, fillet);
    std::vector<char> claimed(size_t(nf), 0);  // by a hole, slot, pocket, boss, rib or shell
    for (int fi = 0; fi < nf; ++fi)
        if (fillet[size_t(fi)] || chamfers.count(fi)) claimed[size_t(fi)] = 2;  // listed as fillets and chamfers

    std::vector<Feature> holes, recesses, bosses, ribs, fillets, chamfersOut, shells;
    std::vector<HoleData> holeData;
    std::vector<std::vector<int>> holeLinings;  // every face lining each hole (its fillets too), for the rim fillets

    // Linings of every inner loop (a through hole is found from both ends: once), the smaller first, so a hole in a
    // boss is taken before the boss.
    struct Lining {
        std::vector<int> walls;
        std::vector<int> loops;
    };
    std::vector<Lining> linings;
    std::set<std::vector<int>> seen;
    if (b.IsSolid()) {
        for (int li = 0; li < b.m_L.Count(); ++li) {
            if (b.m_L[li].m_type != ON_BrepLoop::inner) continue;
            const HoleLining h = holeLining(b, li);
            if (!h.ok || h.walls.empty() || !seen.insert(h.walls).second) continue;
            linings.push_back({h.walls, h.loops});
        }
    }
    std::stable_sort(linings.begin(), linings.end(), [](const Lining& a, const Lining& c) { return a.walls.size() < c.walls.size(); });
    // A lining inside a bigger recess is part of it (a counterbored hole's narrow part, found from the step's loop): the
    // bigger one is read whole. Inside a boss it is a feature of its own (a hole in the boss).
    {
        // Batch 33C: from every opening (a boss with a hole through it and the block: from the block's top the lining stands
        // up, from the bottom it goes in; read from its first loop only, the hole was taken as part of it, one cutout).
        auto recess = [&](const Lining& l) {
            for (int loop : l.loops) {
                const Opening o = openingOf(b, loop);
                const ON_3dVector n = openingNormal(b, o);
                double side = 0;
                for (int w : l.walls)
                    if (!claimed[size_t(w)]) side += (m.faces[size_t(w)].mid - o.centre) * n;
                if (side > 0) return false;
            }
            return true;
        };
        std::vector<char> isRecess;
        for (const Lining& l : linings) isRecess.push_back(recess(l));
        std::vector<Lining> kept;
        for (size_t i = 0; i < linings.size(); ++i) {
            bool inside = false;
            for (size_t j = 0; j < linings.size() && !inside; ++j)
                if (j != i && isRecess[j] && linings[j].walls.size() > linings[i].walls.size() &&
                    std::includes(linings[j].walls.begin(), linings[j].walls.end(), linings[i].walls.begin(), linings[i].walls.end()))
                    inside = true;
            if (!inside) kept.push_back(linings[i]);
        }
        linings = std::move(kept);
    }

    for (const Lining& lin : linings) {
        std::vector<int> core;
        for (int w : lin.walls)
            if (!claimed[size_t(w)]) core.push_back(w);
        std::vector<Opening> openings;
        for (int l : lin.loops) openings.push_back(openingOf(b, l));
        // Loops of holes already found (a hole through a boss comes out under it) are not this one's openings.
        openings.erase(std::remove_if(openings.begin(), openings.end(),
                                      [&](const Opening& o) {
                                          for (int ei : o.edges)
                                              for (int k = 0; k < b.m_E[ei].m_ti.Count(); ++k) {
                                                  const ON_BrepTrim& t = b.m_T[b.m_E[ei].m_ti[k]];
                                                  const int f = t.m_li >= 0 ? b.m_L[t.m_li].m_fi : -1;
                                                  if (f >= 0 && f != o.face && claimed[size_t(f)] == 1) return true;
                                              }
                                          return false;
                                      }),
                       openings.end());
        if (core.empty() || openings.empty()) continue;
        const Opening& first = openings[0];
        const ON_3dVector nOut = openingNormal(b, first);
        if (nOut.IsZero()) continue;
        double side = 0;
        for (int w : core) side += (m.faces[size_t(w)].mid - first.centre) * nOut;
        const bool protrusion = side > 0;
        auto claim = [&](const std::vector<int>& faces) {
            for (int f : faces) claimed[size_t(f)] = 1;
        };

        if (!protrusion) {
            // A round hole: cylinders round one axis (bulging in), cones round it, flat steps and bottoms square to it.
            int main = -1;
            for (int w : core)
                if (m.faces[size_t(w)].kind == Kind::Cylinder && (main < 0 || m.faces[size_t(w)].radius < m.faces[size_t(main)].radius)) main = w;
            bool round = main >= 0;
            ON_3dVector axis = main >= 0 ? unitOf(m.faces[size_t(main)].cyl.Axis()) : ON_3dVector::ZeroVector;
            const ON_3dPoint axisAt = main >= 0 ? m.faces[size_t(main)].cyl.circle.plane.origin : ON_3dPoint::Origin;
            for (int w : core) {
                if (!round) break;
                const FaceGeo& g = m.faces[size_t(w)];
                if (g.kind == Kind::Cylinder) round = !g.convex && m.coaxial(g.cyl.circle.plane.origin, g.cyl.Axis(), axisAt, axis);
                else if (g.kind == Kind::Cone) round = m.coaxial(g.cone.ApexPoint(), g.cone.Axis(), axisAt, axis);
                else if (g.kind == Kind::Plane) round = std::abs(std::abs(unitOf(g.plane.zaxis) * axis) - 1) < 1e-4;
                else round = false;
            }
            if (round) {
                // Where it starts: the opening widest round the axis (a counterbore's), else the higher one.
                auto widest = [&](const Opening& o) {
                    double r = 0;
                    for (const ON_3dPoint& p : o.rim) {
                        const ON_3dVector v = p - axisAt;
                        r = std::max(r, (v - (v * axis) * axis).Length());
                    }
                    return r;
                };
                size_t s = 0;
                for (size_t i = 1; i < openings.size(); ++i) {
                    const double wi = widest(openings[i]), ws = widest(openings[s]);
                    if (wi > ws + m.gtol || (std::abs(wi - ws) <= m.gtol && openings[i].centre.z > openings[s].centre.z + m.gtol)) s = i;
                }
                const Opening& start = openings[s];
                ON_3dPoint wallsMid = ON_3dPoint::Origin;
                for (int w : core) wallsMid += ON_3dVector(m.faces[size_t(w)].mid) / double(core.size());
                if ((wallsMid - start.centre) * axis < 0) axis = -axis;
                const double t0 = minOf(along(start.rim, axisAt, axis));
                const ON_3dPoint o = axisAt + t0 * axis;
                const double rMain = m.faces[size_t(main)].radius;
                Feature f;
                f.type = "hole";
                f.faces = core;
                f.edges = start.edges;
                HoleData hd;
                hd.diameter = 2 * rMain;
                hd.start = o;
                hd.axis = axis;
                hd.startFace = start.face;
                hd.through = openings.size() >= 2;
                double mainDepth = 0, deepest = 0;
                Info cb, csk;
                double pointAngle = 0;
                for (int w : core) deepest = std::max(deepest, maxOf(along(m.faces[size_t(w)].rim, o, axis)));
                for (int w : core) {
                    const FaceGeo& g = m.faces[size_t(w)];
                    const std::vector<double> t = along(g.rim, o, axis);
                    const double lo = minOf(t), hi = maxOf(t);
                    if (g.kind == Kind::Cylinder && std::abs(g.radius - rMain) <= m.gtol) mainDepth = std::max(mainDepth, hi);
                    if (g.kind == Kind::Cylinder && g.radius > rMain + m.gtol && lo <= std::max(10 * m.gtol, 0.25 * g.radius)) {
                        cb = Info::mapOf();
                        cb.set("diameter", Info::of(2 * g.radius));
                        cb.set("depth", Info::of(hi));
                    }
                    if (g.kind == Kind::Cone) {
                        double rMax = 0;
                        for (const ON_3dPoint& p : g.rim) {
                            const ON_3dVector v = p - axisAt;
                            rMax = std::max(rMax, (v - (v * axis) * axis).Length());
                        }
                        const double half = std::atan2(g.cone.radius, std::abs(g.cone.height)) / kDeg;
                        if (lo <= std::max(10 * m.gtol, 0.25 * rMain) && rMax > rMain + m.gtol) {
                            csk = Info::mapOf();
                            csk.set("diameter", Info::of(2 * rMax));
                            csk.set("angle", Info::of(2 * half));
                            csk.set("depth", Info::of(hi));
                        } else if (!hd.through && hi >= deepest - m.gtol) {
                            pointAngle = 2 * half;
                        }
                    }
                }
                Opening const* end = nullptr;
                for (size_t i = 0; i < openings.size(); ++i)
                    if (i != s) end = &openings[i];
                if (end) {
                    hd.endFace = end->face;
                    hd.depth = maxOf(along(end->rim, o, axis));
                } else {
                    hd.depth = pointAngle > 0 ? mainDepth : deepest;
                }
                f.info.set("diameter", Info::of(hd.diameter));
                f.info.set("depth", Info::of(hd.depth));
                f.info.set("through", Info::of(hd.through));
                f.info.set("start", Info::of(o));
                f.info.set("axis", Info::of(axis));
                f.info.set("start_face", Info::of(hd.startFace));
                if (hd.endFace >= 0) f.info.set("end_face", Info::of(hd.endFace));
                if (cb.kind == Info::Kind::Map) f.info.set("counterbore", cb);
                if (csk.kind == Info::Kind::Map) f.info.set("countersink", csk);
                if (pointAngle > 0) {
                    f.info.set("point_angle", Info::of(pointAngle));
                    f.info.set("depth_to_tip", Info::of(deepest));
                }
                claim(core);
                holes.push_back(std::move(f));
                holeData.push_back(hd);
                holeLinings.push_back(lin.walls);
                continue;
            }
            // A slot: two flat sides facing each other and two round ends (half cylinders) of half its width.
            // Batch 33C: the way into the solid from the walls themselves, not the start face's normal where the rim
            // begins (on a shaft's round face that leans: a keyway read 5.46 deep and 7.71 wide, along -X): the floor's
            // normal when there is one floor square to every wall; through, the one direction every wall runs along.
            ON_3dVector d = -nOut;
            {
                std::vector<int> planes, cyls;
                for (int w : core) {
                    if (m.faces[size_t(w)].kind == Kind::Plane) planes.push_back(w);
                    else if (m.faces[size_t(w)].kind == Kind::Cylinder) cyls.push_back(w);
                }
                int floorFace = -1, floors = 0;
                for (int f : planes) {
                    const FaceGeo& F = m.faces[size_t(f)];
                    if ((first.centre - F.mid) * F.n <= m.gtol) continue;  // it faces the opening
                    bool square = true;
                    for (int g : planes)
                        if (g != f && std::abs(m.faces[size_t(g)].n * F.n) > 1e-3) square = false;
                    for (int c : cyls)
                        if (std::abs(std::abs(unitOf(m.faces[size_t(c)].cyl.Axis()) * F.n) - 1) > 1e-4) square = false;
                    if (square) floorFace = f, ++floors;
                }
                if (floors == 1 && openings.size() == 1) {
                    d = -m.faces[size_t(floorFace)].n;
                } else if (openings.size() >= 2 && planes.size() >= 2) {
                    ON_3dVector t = ON_3dVector::ZeroVector;
                    for (size_t i = 0; i < planes.size() && t.IsZero(); ++i)
                        for (size_t j = i + 1; j < planes.size() && t.IsZero(); ++j) {
                            const ON_3dVector c = ON_CrossProduct(m.faces[size_t(planes[i])].n, m.faces[size_t(planes[j])].n);
                            if (c.Length() > 1e-3) t = unitOf(c);
                        }
                    bool along = !t.IsZero();
                    for (int g : planes)
                        if (along && std::abs(m.faces[size_t(g)].n * t) > 1e-3) along = false;
                    for (int c : cyls)
                        if (along && std::abs(std::abs(unitOf(m.faces[size_t(c)].cyl.Axis()) * t) - 1) > 1e-4) along = false;
                    if (along) d = t * -nOut >= 0 ? t : -t;
                }
            }
            const bool flatStart = m.faces[size_t(first.face)].kind == Kind::Plane;
            std::vector<int> sides, ends, bottoms, others;
            for (int w : core) {
                const FaceGeo& g = m.faces[size_t(w)];
                if (g.kind == Kind::Plane && std::abs(g.n * d) < 1e-3) sides.push_back(w);
                else if (g.kind == Kind::Plane && std::abs(std::abs(g.n * d) - 1) < 1e-4) bottoms.push_back(w);
                else if (g.kind == Kind::Cylinder && !g.convex && std::abs(std::abs(unitOf(g.cyl.Axis()) * d) - 1) < 1e-4) ends.push_back(w);
                else others.push_back(w);
            }
            const std::vector<double> depthT = [&] {
                std::vector<double> t;
                for (int w : core)
                    for (double x : along(m.faces[size_t(w)].rim, first.centre, d)) t.push_back(x);
                return t;
            }();
            double depth = std::max(0.0, maxOf(depthT) - minOf(along(first.rim, first.centre, d)));
            const bool through = openings.size() >= 2;
            // Batch 33C: cut into a round face square to the way in (a keyway in a shaft): deep from the face's top (the
            // cylinder's line farthest out against d), as a keyway's depth is given.
            const FaceGeo& startGeo = m.faces[size_t(first.face)];
            const bool onShaft = startGeo.kind == Kind::Cylinder && startGeo.convex && std::abs(unitOf(startGeo.cyl.Axis()) * d) < 1e-3;
            if (onShaft && !through) {
                const ON_3dVector a = unitOf(startGeo.cyl.Axis());
                const ON_3dPoint top = startGeo.cyl.circle.plane.origin - startGeo.radius * d;  // on the line farthest out
                double bottom = -ON_DBL_MAX;
                for (int w : core)
                    for (double x : along(m.faces[size_t(w)].rim, top, d)) bottom = std::max(bottom, x);
                (void)a;
                if (bottom > 0) depth = bottom;
            }
            bool slot = false;
            if (flatStart && others.empty() && ends.size() == 2 && sides.size() >= 2) {
                const FaceGeo& c0 = m.faces[size_t(ends[0])];
                const FaceGeo& c1 = m.faces[size_t(ends[1])];
                const double r = c0.radius;
                ON_3dVector a0 = c0.cyl.circle.plane.origin - first.centre, a1 = c1.cyl.circle.plane.origin - first.centre;
                const ON_3dPoint p0 = first.centre + (a0 - (a0 * d) * d), p1 = first.centre + (a1 - (a1 * d) * d);
                const double len = p0.DistanceTo(p1);
                bool sidesOk = std::abs(c1.radius - r) <= m.gtol && len > m.gtol;
                const ON_3dVector dir = unitOf(p1 - p0);
                for (int w : sides) {
                    const FaceGeo& g = m.faces[size_t(w)];
                    const ON_Line axisLine(p0, p1);
                    if (std::abs(g.n * dir) > 1e-3 || std::abs(axisLine.DistanceTo(g.plane.ClosestPointTo(p0), false) - r) > 2 * m.gtol) sidesOk = false;
                }
                if (sidesOk) {
                    slot = true;
                    Feature f;
                    f.type = "slot";
                    f.faces = core;
                    f.edges = first.edges;
                    f.info.set("length", Info::of(len + 2 * r));
                    f.info.set("width", Info::of(2 * r));
                    f.info.set("depth", Info::of(depth));
                    f.info.set("through", Info::of(through));
                    f.info.set("centre", Info::of(ON_3dPoint(0.5 * (ON_3dVector(p0) + ON_3dVector(p1)))));
                    f.info.set("direction", Info::of(dir));
                    f.info.set("into", Info::of(unitOf(d)));  // batch 33C
                    f.info.set("start_face", Info::of(first.face));
                    claim(core);
                    recesses.push_back(std::move(f));
                }
            }
            if (slot) continue;
            Feature f;
            f.type = through ? "cutout" : "pocket";
            f.faces = core;
            f.edges = first.edges;
            // Batch 33C: measured square to the way in (d), not to the start face's normal at the rim.
            const Footprint fp = footprintOf(m, first.edges, first.rim, first.centre, -d);
            // A pocket along a shaft, its length along the shaft's axis, flat-floored: a keyway.
            if (onShaft && !through && std::abs(std::abs(unitOf(startGeo.cyl.Axis()) * fp.dir) - 1) < 1e-3) f.type = "keyway";
            f.info.set("length", Info::of(fp.length));
            f.info.set("width", Info::of(fp.width));
            f.info.set("depth", Info::of(depth));
            f.info.set("centre", Info::of(fp.centre));
            f.info.set("direction", Info::of(fp.dir));
            f.info.set("into", Info::of(unitOf(d)));
            f.info.set("start_face", Info::of(first.face));
            double corner = -1;
            bool cornersAlike = !ends.empty();
            for (int w : ends) {
                if (corner < 0) corner = m.faces[size_t(w)].radius;
                else if (std::abs(corner - m.faces[size_t(w)].radius) > m.gtol) cornersAlike = false;
            }
            if (cornersAlike && corner > 0) f.info.set("corner_radius", Info::of(corner));
            if (!others.empty()) f.info.set("walls", Info::of("not all straight"));
            claim(core);
            recesses.push_back(std::move(f));
            continue;
        }

        // A boss: on a flat face, standing out of it.
        if (m.faces[size_t(first.face)].kind != Kind::Plane || openings.size() != 1) continue;
        const ON_3dVector n = nOut;
        double height = 0;
        for (int w : core)
            for (double t : along(m.faces[size_t(w)].rim, first.centre, n)) height = std::max(height, t);
        int top = -1;
        std::vector<int> sideCyl, sidePlanes;
        bool otherSides = false;
        for (int w : core) {
            const FaceGeo& g = m.faces[size_t(w)];
            if (g.kind == Kind::Plane && g.n * n > 1 - 1e-4) {
                if (std::abs((g.mid - first.centre) * n - height) <= 2 * m.gtol) top = w;
            } else if (g.kind == Kind::Cylinder && g.convex && std::abs(std::abs(unitOf(g.cyl.Axis()) * n) - 1) < 1e-4) {
                sideCyl.push_back(w);
            } else if (g.kind == Kind::Plane && std::abs(g.n * n) < 1e-3) {
                sidePlanes.push_back(w);
            } else {
                otherSides = true;
            }
        }
        Feature f;
        f.type = "boss";
        f.faces = core;
        f.edges = first.edges;
        f.info.set("height", Info::of(height));
        bool roundBoss = !sideCyl.empty() && sidePlanes.empty() && !otherSides;
        for (int w : sideCyl)
            if (!m.samePiece(w, sideCyl[0])) roundBoss = false;
        if (roundBoss) {
            const FaceGeo& g = m.faces[size_t(sideCyl[0])];
            const ON_3dVector v = g.cyl.circle.plane.origin - first.centre;
            f.info.set("diameter", Info::of(2 * g.radius));
            f.info.set("centre", Info::of(first.centre + (v - (v * n) * n)));
        } else {
            const Footprint fp = footprintOf(m, first.edges, first.rim, first.centre, n);
            const bool thin = fp.width <= 0.25 * fp.length && sidePlanes.size() >= 2 && sideCyl.empty();
            if (thin) f.type = "rib";
            f.info.set("length", Info::of(fp.length));
            f.info.set(thin ? "thickness" : "width", Info::of(fp.width));
            f.info.set("centre", Info::of(fp.centre));
            f.info.set("direction", Info::of(fp.dir));
        }
        f.info.set("base_face", Info::of(first.face));
        if (top >= 0) f.info.set("top_face", Info::of(top));
        f.info.set("up", Info::of(n));
        claim(core);
        (f.type == "rib" ? ribs : bosses).push_back(std::move(f));
    }

    // Batch 33C: round holes whose rim is not a loop of its own: a hole on the seam of the face it is drilled into (a
    // radial hole at a shaft's seam) has its rim in the outer loops of the face's two sides. Found from the walls: inward
    // cylinders not claimed, the pieces of one cylinder together, all the way round; a flat floor square to the axis
    // (blind) or a cone (a drill point) at one end.
    if (b.IsSolid()) {
        std::vector<char> used(size_t(nf), 0);
        for (int fi = 0; fi < nf; ++fi) {
            const FaceGeo& g0 = m.faces[size_t(fi)];
            if (used[size_t(fi)] || claimed[size_t(fi)] || g0.kind != Kind::Cylinder || g0.convex) continue;
            std::vector<int> walls;
            for (int fj = fi; fj < nf; ++fj)
                if (!used[size_t(fj)] && !claimed[size_t(fj)] && m.faces[size_t(fj)].kind == Kind::Cylinder && !m.faces[size_t(fj)].convex &&
                    (fj == fi || m.samePiece(fi, fj)))
                    walls.push_back(fj);
            for (int w : walls) used[size_t(w)] = 1;
            ON_3dVector axis = unitOf(g0.cyl.Axis());
            const ON_3dPoint axisAt = g0.cyl.circle.plane.origin;
            const ON_Plane ring(axisAt, axis);
            std::vector<double> ang;  // round the axis, along the walls' edges (finer than the faces' rims)
            for (int w : walls)
                for (int ei : m.faces[size_t(w)].edges) {
                    const ON_BrepEdge& e = b.m_E[ei];
                    for (int q = 0; q <= 64; ++q) {
                        const ON_3dVector v = e.PointAt(e.Domain().ParameterAt(q / 64.0)) - axisAt;
                        ang.push_back(std::atan2(v * ring.yaxis, v * ring.xaxis));
                    }
                }
            if (angularSpan(ang) < 2 * ON_PI - 10 * kDeg) continue;  // not all the way round: a fillet, a slot's end ...
            // What the walls meet at their ends: a floor or a cone (the hole's bottom), else the faces it opens into.
            std::vector<int> bottoms, cones;
            std::vector<std::pair<int, int>> rimEdges;  // (edge, the face across)
            std::set<int> wallSet(walls.begin(), walls.end());
            for (int w : walls)
                for (int ei : m.faces[size_t(w)].edges) {
                    const int o = across(b, ei, w);
                    if (o < 0 || wallSet.count(o)) continue;
                    const FaceGeo& G = m.faces[size_t(o)];
                    if (!claimed[size_t(o)] && G.kind == Kind::Plane && std::abs(std::abs(G.n * axis) - 1) < 1e-4 && m.convexity[size_t(ei)] == -1) {
                        if (std::find(bottoms.begin(), bottoms.end(), o) == bottoms.end()) bottoms.push_back(o);
                    } else if (!claimed[size_t(o)] && G.kind == Kind::Cone && m.coaxial(G.cone.ApexPoint(), G.cone.Axis(), axisAt, axis)) {
                        if (std::find(cones.begin(), cones.end(), o) == cones.end()) cones.push_back(o);
                    } else {
                        rimEdges.push_back({ei, o});
                    }
                }
            if (rimEdges.empty() || bottoms.size() + cones.size() > 1) continue;
            // The rim's edges at each end along the axis.
            std::vector<double> tw;
            for (int w : walls)
                for (double t : along(m.faces[size_t(w)].rim, axisAt, axis)) tw.push_back(t);
            const double lo = minOf(tw), hi = maxOf(tw), midT = 0.5 * (lo + hi);
            std::vector<int> endEdges[2];
            std::vector<ON_3dPoint> endRim[2];
            std::set<int> endFaces[2];
            for (const auto& [ei, o] : rimEdges) {
                const ON_BrepEdge& e = b.m_E[ei];
                const double t = (e.PointAt(e.Domain().Mid()) - axisAt) * axis;
                const int k = t < midT ? 0 : 1;
                endEdges[k].push_back(ei);
                endFaces[k].insert(o);
                for (int q = 0; q <= 8; ++q) endRim[k].push_back(e.PointAt(e.Domain().ParameterAt(q / 8.0)));
            }
            const bool through = !endEdges[0].empty() && !endEdges[1].empty();
            if (!through && bottoms.empty() && cones.empty()) continue;
            // Starts at the open end; through, at the end farther from the solid's middle.
            int s0 = endEdges[0].empty() ? 1 : 0;
            if (through) {
                const ON_3dPoint c = b.BoundingBox().Center();
                auto farOut = [&](int k) {
                    double r = 0;
                    for (const ON_3dPoint& p : endRim[k]) r = std::max(r, p.DistanceTo(c));
                    return r;
                };
                s0 = farOut(1) > farOut(0) + m.gtol ? 1 : 0;
            }
            if (s0 == 1) axis = -axis;  // pointing in from the start
            const double t0 = minOf(along(endRim[s0], axisAt, axis));
            const ON_3dPoint start = axisAt + t0 * axis;
            double depth = 0;
            for (int w : walls) depth = std::max(depth, maxOf(along(m.faces[size_t(w)].rim, start, axis)));
            double pointAngle = 0, toTip = depth;
            if (!cones.empty()) {
                const FaceGeo& c = m.faces[size_t(cones[0])];
                pointAngle = 2 * std::atan2(c.cone.radius, std::abs(c.cone.height)) / kDeg;
                toTip = maxOf(along(c.rim, start, axis));
                toTip = std::max(toTip, (c.cone.ApexPoint() - start) * axis);
            }
            Feature f;
            f.type = "hole";
            f.faces = walls;
            for (int x : bottoms) f.faces.push_back(x);
            for (int x : cones) f.faces.push_back(x);
            std::sort(f.faces.begin(), f.faces.end());
            f.edges = endEdges[s0];
            HoleData hd;
            hd.diameter = 2 * g0.radius;
            hd.start = start;
            hd.axis = axis;
            hd.through = through;
            hd.depth = depth;
            hd.startFace = *endFaces[s0].begin();
            if (through) hd.endFace = *endFaces[1 - s0].begin();
            f.info.set("diameter", Info::of(hd.diameter));
            f.info.set("depth", Info::of(hd.depth));
            f.info.set("through", Info::of(hd.through));
            f.info.set("start", Info::of(start));
            f.info.set("axis", Info::of(axis));
            f.info.set("start_face", Info::of(hd.startFace));
            if (hd.endFace >= 0) f.info.set("end_face", Info::of(hd.endFace));
            if (pointAngle > 0) {
                f.info.set("point_angle", Info::of(pointAngle));
                f.info.set("depth_to_tip", Info::of(toTip));
            }
            for (int x : f.faces) claimed[size_t(x)] = 1;
            holeLinings.push_back(f.faces);
            holes.push_back(std::move(f));
            holeData.push_back(hd);
        }
    }

    // Batch 33C: a notch cut through a wall from one side (a door opening cut up from the floor): flat faces not claimed,
    // joined by concave edges, two of them facing each other across the gap, every one running along one direction (the
    // way through), and the solid open where the gap reaches its side.
    if (b.IsSolid()) {
        std::vector<int> comp(size_t(nf), -1);
        int comps = 0;
        for (int fi = 0; fi < nf; ++fi) {
            if (comp[size_t(fi)] >= 0 || claimed[size_t(fi)] || m.faces[size_t(fi)].kind != Kind::Plane) continue;
            std::vector<int> todo{fi}, members;
            comp[size_t(fi)] = comps;
            while (!todo.empty()) {
                const int x = todo.back();
                todo.pop_back();
                members.push_back(x);
                for (int ei : m.faces[size_t(x)].edges) {
                    if (m.convexity[size_t(ei)] != -1) continue;
                    const int o = across(b, ei, x);
                    if (o < 0 || comp[size_t(o)] >= 0 || claimed[size_t(o)] || m.faces[size_t(o)].kind != Kind::Plane) continue;
                    comp[size_t(o)] = comps;
                    todo.push_back(o);
                }
            }
            ++comps;
            if (members.size() < 3) continue;
            // Two facing each other across the gap.
            int pa = -1, pb = -1;
            for (size_t i = 0; i < members.size() && pa < 0; ++i)
                for (size_t j = 0; j < members.size(); ++j) {
                    const FaceGeo& A = m.faces[size_t(members[i])];
                    const FaceGeo& B = m.faces[size_t(members[j])];
                    if (i == j || A.n * B.n > -1 + 1e-6 || (B.mid - A.mid) * A.n <= m.gtol) continue;
                    pa = members[i], pb = members[j];
                    break;
                }
            if (pa < 0) continue;
            const ON_3dVector side = m.faces[size_t(pa)].n;  // across the gap, from pa
            // The way through: square to every face's normal.
            ON_3dVector t = ON_3dVector::ZeroVector;
            for (int x : members)
                if (const ON_3dVector c = ON_CrossProduct(side, m.faces[size_t(x)].n); c.Length() > 1e-3) {
                    t = unitOf(c);
                    break;
                }
            if (t.IsZero()) continue;
            bool runsThrough = true;
            std::vector<int> heads;  // the faces square to the gap's sides: its end (a door's head)
            for (int x : members) {
                const ON_3dVector n = m.faces[size_t(x)].n;
                if (std::abs(n * t) > 1e-3) runsThrough = false;
                if (std::abs(n * side) < 1e-3) heads.push_back(x);
            }
            if (!runsThrough || heads.empty()) continue;
            // It goes right through: as deep along t as the solid there (each face reaches convex edges at both ends).
            std::vector<double> tt;
            for (int x : members)
                for (double v : along(m.faces[size_t(x)].rim, m.faces[size_t(pa)].mid, t)) tt.push_back(v);
            const double thick = maxOf(tt) - minOf(tt);
            const ON_3dVector up = m.faces[size_t(heads[0])].n;  // from the head out across the gap: the way it opens
            const double width = (m.faces[size_t(pb)].mid - m.faces[size_t(pa)].mid) * side;
            std::vector<double> hh;
            for (int x : members)
                for (double v : along(m.faces[size_t(x)].rim, m.faces[size_t(heads[0])].mid, up)) hh.push_back(v);
            const double height = maxOf(hh);
            // Not a channel's whole inside: the gap is narrow for the solid across it.
            const ON_BoundingBox box = b.BoundingBox();
            const double extent = std::abs(side.x) * (box.m_max.x - box.m_min.x) + std::abs(side.y) * (box.m_max.y - box.m_min.y) +
                                  std::abs(side.z) * (box.m_max.z - box.m_min.z);
            if (!(width > m.gtol) || !(height > m.gtol) || width > 0.75 * extent) continue;
            std::sort(members.begin(), members.end());
            Feature f;
            f.type = "notch";
            f.faces = members;
            std::set<int> rimEdges;
            for (int x : members)
                for (int ei : m.faces[size_t(x)].edges)
                    if (m.convexity[size_t(ei)] == 1) rimEdges.insert(ei);
            f.edges.assign(rimEdges.begin(), rimEdges.end());
            ON_3dVector c = ON_3dVector::ZeroVector;
            for (int x : members) c += ON_3dVector(m.faces[size_t(x)].mid);
            f.info.set("width", Info::of(width));
            f.info.set("height", Info::of(height));
            f.info.set("depth", Info::of(thick));
            f.info.set("through", Info::of(true));
            f.info.set("into", Info::of(t));
            f.info.set("opens_to", Info::of(up));
            f.info.set("centre", Info::of(ON_3dPoint(c / double(members.size()))));
            f.info.set("head_face", Info::of(heads[0]));
            for (int x : members) claimed[size_t(x)] = 1;
            recesses.push_back(std::move(f));
        }
    }

    // Ribs standing between walls (no loop of their own): a thin flat top between two flat sides facing away from each
    // other, both going down to a concave edge.
    for (int fi = 0; fi < nf; ++fi) {
        const FaceGeo& g = m.faces[size_t(fi)];
        if (claimed[size_t(fi)] || g.kind != Kind::Plane || g.inner) continue;
        for (size_t i = 0; i < g.outerEdges.size(); ++i)
            for (size_t j = i + 1; j < g.outerEdges.size(); ++j) {
                const int e1 = g.outerEdges[i], e2 = g.outerEdges[j];
                ON_3dVector d1, d2;
                if (!m.isLine(e1, &d1) || !m.isLine(e2, &d2) || std::abs(d1 * d2) < 0.9999) continue;
                if (m.convexity[size_t(e1)] != 1 || m.convexity[size_t(e2)] != 1) continue;
                const int a = across(b, e1, fi), c = across(b, e2, fi);
                if (a < 0 || c < 0 || a == c || claimed[size_t(a)] || claimed[size_t(c)]) continue;
                const FaceGeo& A = m.faces[size_t(a)];
                const FaceGeo& B = m.faces[size_t(c)];
                if (A.kind != Kind::Plane || B.kind != Kind::Plane || A.n * B.n > -1 + 1e-6 || std::abs(A.n * g.n) > 1e-3) continue;
                const double len = std::min(m.length(e1), m.length(e2));
                const double thickness = std::abs((B.mid - A.mid) * A.n);
                if (thickness > 0.25 * len) continue;
                auto downEdge = [&](const FaceGeo& s) {
                    double h = 0;
                    bool concave = false;
                    for (int ei : s.edges)
                        if (m.convexity[size_t(ei)] == -1) {
                            concave = true;
                            const ON_BrepEdge& e = b.m_E[ei];
                            h = std::max(h, (g.mid - e.PointAt(e.Domain().Mid())) * g.n);
                        }
                    return concave ? h : -1.0;
                };
                const double ha = downEdge(A), hb = downEdge(B);
                if (ha <= m.gtol || hb <= m.gtol) continue;
                Feature f;
                f.type = "rib";
                f.faces = {fi, a, c};
                std::sort(f.faces.begin(), f.faces.end());
                f.edges = {e1, e2};
                std::sort(f.edges.begin(), f.edges.end());
                f.info.set("length", Info::of(len));
                f.info.set("thickness", Info::of(thickness));
                f.info.set("height", Info::of(std::max(ha, hb)));
                f.info.set("centre", Info::of(g.mid));
                f.info.set("direction", Info::of(d1));
                f.info.set("top_face", Info::of(fi));
                f.info.set("up", Info::of(g.n));
                for (int x : f.faces) claimed[size_t(x)] = 1;
                ribs.push_back(std::move(f));
                i = g.outerEdges.size();
                break;
            }
    }

    // A shell: walls of one thickness all round (flat faces facing away from each other, a cylinder inside another),
    // thin for the solid; the inner faces are the shell's.
    if (b.IsSolid() && nf <= 2000) {
        const ON_BoundingBox box = b.BoundingBox();
        const ON_3dPoint centre = box.Center();
        double dims[3] = {box.m_max.x - box.m_min.x, box.m_max.y - box.m_min.y, box.m_max.z - box.m_min.z};
        const double least = *std::min_element(dims, dims + 3);
        struct Pair {
            int inner, outer;
            double t, area;
        };
        std::vector<Pair> pairs;
        auto areaOf = [&](int fi) { return m.areaOf(fi); };
        for (int p = 0; p < nf; ++p) {
            const FaceGeo& P = m.faces[size_t(p)];
            if (P.kind != Kind::Plane && P.kind != Kind::Cylinder) continue;
            int best = -1;
            double bestT = ON_DBL_MAX;
            for (int q = 0; q < nf; ++q) {
                if (q == p) continue;
                const FaceGeo& Q = m.faces[size_t(q)];
                double t = -1;
                if (P.kind == Kind::Plane && Q.kind == Kind::Plane) {
                    if (P.n * Q.n > -1 + 1e-6) continue;
                    t = -((Q.mid - P.mid) * P.n);
                    if (t <= m.gtol) continue;
                    // They face each other across the wall: their boxes in P's plane overlap.
                    const ON_3dVector u = unitOf(P.plane.xaxis), v = unitOf(P.plane.yaxis);
                    auto extent = [&](const FaceGeo& f, double lo[2], double hi[2]) {
                        lo[0] = lo[1] = ON_DBL_MAX, hi[0] = hi[1] = -ON_DBL_MAX;
                        for (const ON_3dPoint& x : f.rim) {
                            const double a = (x - P.mid) * u, c = (x - P.mid) * v;
                            lo[0] = std::min(lo[0], a), hi[0] = std::max(hi[0], a), lo[1] = std::min(lo[1], c), hi[1] = std::max(hi[1], c);
                        }
                    };
                    double l1[2], h1[2], l2[2], h2[2];
                    extent(P, l1, h1);
                    extent(Q, l2, h2);
                    const double ox = std::min(h1[0], h2[0]) - std::max(l1[0], l2[0]);
                    const double oy = std::min(h1[1], h2[1]) - std::max(l1[1], l2[1]);
                    if (ox <= m.gtol || oy <= m.gtol) continue;
                } else if (P.kind == Kind::Cylinder && Q.kind == Kind::Cylinder && P.convex && !Q.convex &&
                           m.coaxial(P.cyl.circle.plane.origin, P.cyl.Axis(), Q.cyl.circle.plane.origin, Q.cyl.Axis())) {
                    t = P.radius - Q.radius;
                    if (t <= m.gtol) continue;
                } else {
                    continue;
                }
                if (t < bestT) bestT = t, best = q;
            }
            if (best < 0) continue;
            // The inner one faces the solid's middle.
            const FaceGeo& Q = m.faces[size_t(best)];
            const bool qInner = Q.n * (centre - Q.mid) > P.n * (centre - P.mid);
            pairs.push_back({qInner ? best : p, qInner ? p : best, bestT, areaOf(p) + areaOf(best)});
        }
        double total = 0;
        for (int fi = 0; fi < nf; ++fi) total += areaOf(fi);
        // The thickness most of the paired area has.
        std::map<long long, std::vector<size_t>> byT;
        for (size_t i = 0; i < pairs.size(); ++i) byT[std::llround(pairs[i].t / (2 * m.gtol))].push_back(i);
        double bestArea = 0;
        const std::vector<size_t>* bestGroup = nullptr;
        for (const auto& [k, group] : byT) {
            double a = 0;
            std::set<int> facesIn;
            for (size_t i : group) facesIn.insert(pairs[i].inner), facesIn.insert(pairs[i].outer);
            for (int fi : facesIn) a += areaOf(fi);
            if (a > bestArea) bestArea = a, bestGroup = &group;
        }
        if (bestGroup) {
            std::set<std::pair<int, int>> distinct;
            for (size_t i : *bestGroup) distinct.insert({std::min(pairs[i].inner, pairs[i].outer), std::max(pairs[i].inner, pairs[i].outer)});
            const double t = pairs[(*bestGroup)[0]].t;
            if (distinct.size() >= 2 && t < 0.4 * least && bestArea >= 0.3 * total) {
                Feature f;
                f.type = "shell";
                std::set<int> inner;
                for (size_t i : *bestGroup) inner.insert(pairs[i].inner);
                f.faces.assign(inner.begin(), inner.end());
                f.info.set("thickness", Info::of(t));
                f.info.set("walls", Info::of(int(distinct.size())));
                shells.push_back(std::move(f));
            }
        }
    }

    // Fillets: the tangent chains of fillet faces.
    {
        std::vector<int> group(size_t(nf), -1);
        int groups = 0;
        for (int fi = 0; fi < nf; ++fi) {
            if (!fillet[size_t(fi)] || group[size_t(fi)] >= 0) continue;
            std::vector<int> todo{fi};
            group[size_t(fi)] = groups;
            std::vector<int> members;
            while (!todo.empty()) {
                const int x = todo.back();
                todo.pop_back();
                members.push_back(x);
                for (int ei : m.faces[size_t(x)].edges)
                    if (int o = across(b, ei, x); o >= 0 && fillet[size_t(o)] && group[size_t(o)] < 0 && m.tangent[size_t(ei)]) {
                        group[size_t(o)] = groups;
                        todo.push_back(o);
                    }
            }
            ++groups;
            std::sort(members.begin(), members.end());
            Feature f;
            f.type = "fillet";
            f.faces = members;
            std::set<int> rails, between;
            double rMin = ON_DBL_MAX, rMax = 0;
            int convex = 0;
            for (int x : members) {
                const FaceGeo& g = m.faces[size_t(x)];
                for (int ei : g.edges)
                    if (int o = across(b, ei, x); o >= 0 && !fillet[size_t(o)] && m.tangent[size_t(ei)]) rails.insert(ei), between.insert(o);
                if (g.radius > 0) rMin = std::min(rMin, g.radius), rMax = std::max(rMax, g.radius);
                if (g.kind == Kind::Cylinder || g.kind == Kind::Torus || g.kind == Kind::Sphere) convex += g.convex ? 1 : -1;
            }
            // A free (variable) face: its radius near each end (its sides that are not tangent).
            if (members.size() == 1 && m.faces[size_t(members[0])].kind == Kind::Free) {
                const int x = members[0];
                const ON_BrepFace& face = b.m_F[x];
                const ON_Surface* s = face.SurfaceOf();
                const ON_2dPoint mid = faceMiddleUv(b, x);
                std::vector<std::pair<ON_3dPoint, double>> ends;
                for (int li = 0; li < face.LoopCount() && s; ++li)
                    for (int ti = 0; ti < face.Loop(li)->TrimCount(); ++ti) {
                        const ON_BrepTrim* t = face.Loop(li)->Trim(ti);
                        if (!t || t->m_ei < 0 || m.tangent[size_t(t->m_ei)]) continue;
                        const ON_3dPoint uv = t->PointAt(t->Domain().Mid());
                        const ON_2dPoint in(uv.x + 0.04 * (mid.x - uv.x), uv.y + 0.04 * (mid.y - uv.y));
                        const double r = Model::curvatureRadius(*s, in);
                        if (r > 0) ends.push_back({s->PointAt(in.x, in.y), r});
                    }
                // The two ends farthest apart.
                double far = -1;
                std::pair<size_t, size_t> pick{0, 0};
                for (size_t i = 0; i < ends.size(); ++i)
                    for (size_t j = i + 1; j < ends.size(); ++j)
                        if (const double dd = ends[i].first.DistanceTo(ends[j].first); dd > far) far = dd, pick = {i, j};
                if (far > 0) {
                    const double ra = ends[pick.first].second, rb = ends[pick.second].second;
                    rMin = std::min({rMin, ra, rb}), rMax = std::max({rMax, ra, rb});
                    if (std::abs(ra - rb) > 0.01 * std::max(ra, rb)) {
                        f.info.set("radius_start", Info::of(ra));
                        f.info.set("radius_end", Info::of(rb));
                        f.info.set("start", Info::of(ends[pick.first].first));
                        f.info.set("end", Info::of(ends[pick.second].first));
                    }
                }
            }
            if (rMax > 0) {
                if (rMax - rMin <= std::max(m.gtol, 0.01 * rMax)) f.info.set("radius", Info::of(0.5 * (rMin + rMax)));
                else f.info.set("radius_min", Info::of(rMin)), f.info.set("radius_max", Info::of(rMax));
            }
            // Free faces: convex when the middle of its sides lies inside it (behind its outward normal).
            if (convex == 0 && !rails.empty()) {
                const FaceGeo& g = m.faces[size_t(members[0])];
                ON_3dVector sum = ON_3dVector::ZeroVector;
                int cnt = 0;
                for (int ei : rails) sum += ON_3dVector(b.m_E[ei].PointAt(b.m_E[ei].Domain().Mid())), ++cnt;
                convex = (ON_3dPoint(sum / double(cnt)) - g.mid) * g.n < 0 ? 1 : -1;
            }
            f.info.set("convex", Info::of(convex > 0));
            f.info.set("at", Info::of(m.faces[size_t(members[0])].mid));
            f.edges.assign(rails.begin(), rails.end());
            f.info.set("between", listOfInts(std::vector<int>(between.begin(), between.end())));
            fillets.push_back(std::move(f));
        }
    }

    // Chamfers: chamfer faces touching each other, one feature.
    {
        std::set<int> done;
        for (const auto& [fi, c] : chamfers) {
            if (done.count(fi)) continue;
            std::vector<int> todo{fi}, members;
            done.insert(fi);
            while (!todo.empty()) {
                const int x = todo.back();
                todo.pop_back();
                members.push_back(x);
                for (int ei : m.faces[size_t(x)].edges)
                    if (int o = across(b, ei, x); o >= 0 && chamfers.count(o) && !done.count(o)) done.insert(o), todo.push_back(o);
            }
            std::sort(members.begin(), members.end());
            Feature f;
            f.type = "chamfer";
            f.faces = members;
            std::set<int> edges, between;
            double dMin = ON_DBL_MAX, dMax = 0;
            const ChamferFace* firstStrip = nullptr;
            for (int x : members) {
                const ChamferFace& cf = chamfers.at(x);
                if (cf.corner) continue;
                if (!firstStrip) firstStrip = &cf;
                edges.insert(cf.edges.begin(), cf.edges.end());
                between.insert(cf.f1), between.insert(cf.f2);
                dMin = std::min({dMin, cf.d1, cf.d2}), dMax = std::max({dMax, cf.d1, cf.d2});
            }
            if (!firstStrip) continue;
            if (dMax - dMin <= std::max(m.gtol, 0.01 * dMax)) {
                f.info.set("distance", Info::of(0.5 * (dMin + dMax)));
            } else if (members.size() == 1) {
                f.info.set("distances", Info::listOf({Info::of(firstStrip->d1), Info::of(firstStrip->d2)}));
                f.info.set("distance_faces", Info::listOf({Info::of(firstStrip->f1), Info::of(firstStrip->f2)}));
            } else {
                f.info.set("distance_min", Info::of(dMin)), f.info.set("distance_max", Info::of(dMax));
            }
            f.info.set("at", Info::of(m.faces[size_t(members[0])].mid));
            f.edges.assign(edges.begin(), edges.end());
            f.info.set("between", listOfInts(std::vector<int>(between.begin(), between.end())));
            chamfersOut.push_back(std::move(f));
        }
    }

    // Patterns of holes alike: in a circle (evenly round it), a row or a grid (evenly spaced).
    std::vector<Feature> patterns;
    std::vector<int> patternOf(holes.size(), -1);
    {
        std::vector<char> grouped(holes.size(), 0);
        auto alike = [&](size_t i, size_t j) {
            const HoleData& a = holeData[i];
            const HoleData& c = holeData[j];
            if (std::abs(a.diameter - c.diameter) > m.gtol || a.through != c.through) return false;
            if (!a.through && std::abs(a.depth - c.depth) > m.gtol) return false;
            if (std::abs(a.axis * c.axis) < 1 - 1e-6) return false;
            const Info* ca = holes[i].info.get("counterbore");
            const Info* cc = holes[j].info.get("counterbore");
            const Info* sa = holes[i].info.get("countersink");
            const Info* sc = holes[j].info.get("countersink");
            return bool(ca) == bool(cc) && bool(sa) == bool(sc);
        };
        for (size_t i = 0; i < holes.size(); ++i) {
            if (grouped[i]) continue;
            std::vector<size_t> g{i};
            for (size_t j = i + 1; j < holes.size(); ++j)
                if (!grouped[j] && alike(i, j)) g.push_back(j);
            if (g.size() < 3) continue;
            const ON_3dVector axis = holeData[i].axis;
            // The centres in the plane square to the axis through the first.
            std::vector<ON_3dPoint> c;
            for (size_t k : g) {
                const ON_3dVector v = holeData[k].start - holeData[i].start;
                c.push_back(holeData[i].start + (v - (v * axis) * axis));
            }
            Feature f;
            f.type = "pattern";
            f.info.set("of", Info::of("hole"));
            bool found = false;
            // A circle through three of them, every one on it, evenly round it.
            for (size_t k = 2; k < c.size() && !found; ++k) {
                const ON_Circle circle(c[0], c[1], c[k]);
                if (!circle.IsValid() || circle.Radius() <= m.gtol) continue;
                // Batch 33B: three in a line gave a "circle" of radius 1e14 (a row of holes listed as circular).
                if (ON_CrossProduct(c[1] - c[0], c[k] - c[0]).Length() <= m.gtol * std::max(c[1].DistanceTo(c[0]), c[k].DistanceTo(c[0])) ||
                    circle.Radius() > 1000.0 * std::max(c[1].DistanceTo(c[0]), c[k].DistanceTo(c[0])))
                    continue;
                bool on = true;
                std::vector<double> ang;
                for (const ON_3dPoint& p : c) {
                    if (std::abs(p.DistanceTo(circle.Center()) - circle.Radius()) > 2 * m.gtol) on = false;
                    const ON_3dVector v = p - circle.Center();
                    ang.push_back(std::atan2(v * circle.plane.yaxis, v * circle.plane.xaxis));
                }
                if (!on) break;
                std::sort(ang.begin(), ang.end());
                std::vector<double> steps;
                for (size_t a = 1; a < ang.size(); ++a) steps.push_back(ang[a] - ang[a - 1]);
                steps.push_back(ang.front() + 2 * ON_PI - ang.back());
                std::sort(steps.begin(), steps.end());
                // All the same step, or the same with one larger gap (part of a circle).
                const double step = steps.front();
                bool even = true;
                for (size_t a = 0; a + 1 < steps.size(); ++a)
                    if (std::abs(steps[a] - step) > 0.5 * kDeg) even = false;
                const bool full = std::abs(steps.back() - step) <= 0.5 * kDeg;
                // Three alike make a circle only all the way round (any three lie on some circle).
                if (!even || (c.size() < 4 && !full)) break;
                found = true;
                f.info.set("arrangement", Info::of("circular"));
                f.info.set("centre", Info::of(circle.Center()));
                f.info.set("radius", Info::of(circle.Radius()));
                f.info.set("angle_step", Info::of(step / kDeg));
                f.info.set("full_circle", Info::of(full));
                f.info.set("axis", Info::of(axis));
            }
            if (!found) {
                // A row or a grid: along the direction to the nearest one, and across it.
                size_t near = 1;
                for (size_t k = 2; k < c.size(); ++k)
                    if (c[k].DistanceTo(c[0]) < c[near].DistanceTo(c[0])) near = k;
                const ON_3dVector u = unitOf(c[near] - c[0]);
                const ON_3dVector v = unitOf(ON_CrossProduct(axis, u));
                auto levels = [&](const ON_3dVector& dir) {
                    std::vector<double> x;
                    for (const ON_3dPoint& p : c) x.push_back((p - c[0]) * dir);
                    std::sort(x.begin(), x.end());
                    std::vector<double> lv{x[0]};
                    for (double y : x)
                        if (y - lv.back() > 2 * m.gtol) lv.push_back(y);
                    return lv;
                };
                const std::vector<double> lu = levels(u), lvv = levels(v);
                auto evenly = [&](const std::vector<double>& l) {
                    for (size_t a = 2; a < l.size(); ++a)
                        if (std::abs((l[a] - l[a - 1]) - (l[1] - l[0])) > 2 * m.gtol) return false;
                    return true;
                };
                if (lu.size() * lvv.size() == c.size() && evenly(lu) && evenly(lvv) && (lu.size() >= 3 || lvv.size() >= 2)) {
                    found = true;
                    const bool row = lvv.size() == 1;
                    f.info.set("arrangement", Info::of(row ? "linear" : "grid"));
                    f.info.set("direction", Info::of(u));
                    f.info.set("count_along", Info::of(int(lu.size())));
                    f.info.set("spacing", Info::of(lu.size() > 1 ? lu[1] - lu[0] : 0.0));
                    if (!row) {
                        f.info.set("across", Info::of(v));
                        f.info.set("count_across", Info::of(int(lvv.size())));
                        f.info.set("spacing_across", Info::of(lvv[1] - lvv[0]));
                    }
                }
            }
            if (!found) continue;
            f.info.set("count", Info::of(int(g.size())));
            std::set<int> faces, edges;
            for (size_t k : g) {
                grouped[k] = 1;
                patternOf[k] = int(patterns.size());
                faces.insert(holes[k].faces.begin(), holes[k].faces.end());
                edges.insert(holes[k].edges.begin(), holes[k].edges.end());
            }
            f.faces.assign(faces.begin(), faces.end());
            f.edges.assign(edges.begin(), edges.end());
            std::vector<int> members;
            for (size_t k : g) members.push_back(int(k));  // hole numbers (holes come first)
            f.info.set("members", listOfInts(members));
            patterns.push_back(std::move(f));
        }
        // Batch 33C: holes alike pointing out from one axis (radial holes round a shaft), evenly round it.
        for (size_t i = 0; i < holes.size(); ++i) {
            if (grouped[i]) continue;
            const HoleData& a = holeData[i];
            std::vector<size_t> g{i};
            for (size_t j = i + 1; j < holes.size(); ++j) {
                const HoleData& c = holeData[j];
                if (grouped[j] || std::abs(a.diameter - c.diameter) > m.gtol || a.through != c.through) continue;
                if (!a.through && std::abs(a.depth - c.depth) > m.gtol) continue;
                g.push_back(j);
            }
            if (g.size() < 3) continue;
            // The common axis: square to every hole's axis, through where two of them cross.
            ON_3dVector shaft = ON_3dVector::ZeroVector;
            size_t second = 0;
            for (size_t k = 1; k < g.size() && shaft.IsZero(); ++k)
                if (const ON_3dVector c = ON_CrossProduct(a.axis, holeData[g[k]].axis); c.Length() > 1e-3) shaft = unitOf(c), second = g[k];
            if (shaft.IsZero()) continue;
            const ON_Line l1(a.start, a.start + a.axis), l2(holeData[second].start, holeData[second].start + holeData[second].axis);
            double s1 = 0, s2 = 0;
            if (!ON_IntersectLineLine(l1, l2, &s1, &s2, 0.0, false)) continue;
            const ON_3dPoint centre = l1.PointAt(s1);
            bool radial = l1.PointAt(s1).DistanceTo(l2.PointAt(s2)) <= 2 * m.gtol;
            const ON_Plane turnPlane(centre, shaft);
            std::vector<double> ang, dist, level;
            for (size_t k : g) {
                const HoleData& h = holeData[k];
                if (std::abs(h.axis * shaft) > 1e-4) radial = false;
                // Its axis line passes through the common axis.
                const ON_3dVector v = h.start - centre;
                const ON_3dVector off = v - (v * shaft) * shaft;
                if (ON_CrossProduct(off, h.axis).Length() > 2 * m.gtol) radial = false;
                ang.push_back(std::atan2(v * turnPlane.yaxis, v * turnPlane.xaxis));
                dist.push_back(off.Length());
                level.push_back(v * shaft);
            }
            if (!radial || maxOf(dist) - minOf(dist) > 2 * m.gtol || maxOf(level) - minOf(level) > 2 * m.gtol) continue;
            std::sort(ang.begin(), ang.end());
            std::vector<double> steps;
            for (size_t k = 1; k < ang.size(); ++k) steps.push_back(ang[k] - ang[k - 1]);
            steps.push_back(ang.front() + 2 * ON_PI - ang.back());
            std::sort(steps.begin(), steps.end());
            const double step = steps.front();
            bool even = step > 0.5 * kDeg;
            for (size_t k = 0; k + 1 < steps.size(); ++k)
                if (std::abs(steps[k] - step) > 0.5 * kDeg) even = false;
            const bool full = std::abs(steps.back() - step) <= 0.5 * kDeg;
            if (!even || (g.size() < 4 && !full)) continue;
            Feature f;
            f.type = "pattern";
            f.info.set("of", Info::of("hole"));
            f.info.set("arrangement", Info::of("circular"));
            f.info.set("radial", Info::of(true));
            f.info.set("centre", Info::of(centre + level[0] * shaft));
            f.info.set("radius", Info::of(0.5 * (minOf(dist) + maxOf(dist))));
            f.info.set("angle_step", Info::of(step / kDeg));
            f.info.set("full_circle", Info::of(full));
            f.info.set("axis", Info::of(shaft));
            f.info.set("count", Info::of(int(g.size())));
            std::set<int> faces, edges;
            std::vector<int> members;
            for (size_t k : g) {
                grouped[k] = 1;
                patternOf[k] = int(patterns.size());
                faces.insert(holes[k].faces.begin(), holes[k].faces.end());
                edges.insert(holes[k].edges.begin(), holes[k].edges.end());
                members.push_back(int(k));
            }
            f.faces.assign(faces.begin(), faces.end());
            f.edges.assign(edges.begin(), edges.end());
            f.info.set("members", listOfInts(members));
            patterns.push_back(std::move(f));
        }
    }

    // Numbered in this order: holes, patterns, slots / pockets / cutouts, bosses, ribs, fillets, chamfers, shell.
    const int holeCount = int(holes.size());
    for (size_t k = 0; k < holes.size(); ++k)
        if (patternOf[k] >= 0) holes[k].info.set("pattern", Info::of(holeCount + patternOf[k]));
    for (auto* list : {&holes, &patterns, &recesses, &bosses, &ribs, &fillets, &chamfersOut, &shells})
        for (Feature& f : *list) {
            std::sort(f.faces.begin(), f.faces.end());
            std::sort(f.edges.begin(), f.edges.end());
            out.features.push_back(std::move(f));
        }
    // Per face: the first feature listing it (a hole rather than its pattern; a pocket rather than the shell).
    for (bool patternsToo : {false, true})
        for (int k = 0; k < int(out.features.size()); ++k)
            if ((out.features[size_t(k)].type == "pattern") == patternsToo)
                for (int fi : out.features[size_t(k)].faces)
                    if (out.featureOfFace[size_t(fi)] < 0) out.featureOfFace[size_t(fi)] = k;
    // A hole's rounded or chamfered rim: the fillets and chamfers lining it.
    for (int k = 0; k < holeCount; ++k) {
        std::set<int> rim;
        for (int w : holeLinings[size_t(k)])
            if (const int g = out.featureOfFace[size_t(w)]; g >= 0 && (out.features[size_t(g)].type == "fillet" || out.features[size_t(g)].type == "chamfer"))
                rim.insert(g);
        if (!rim.empty()) out.features[size_t(k)].info.set("rim", listOfInts(std::vector<int>(rim.begin(), rim.end())));
    }
    return out;
}

Info listFeatures(const Document& doc, const Object& o)
{
    std::unique_ptr<ON_Brep> holder;
    const ON_Brep* b = polysurfaceOf(o, holder);
    Info r = Info::mapOf();
    if (!b) {
        r.set("error", Info::of("Object " + std::to_string(o.id) + " is not a surface or polysurface: list_features reads solids "
                                "(holes, fillets, chamfers, bosses, ribs, slots, pockets, keyways, notches, shells)."));
        return r;
    }
    const FeatureSet fs = recognizeFeatures(*b, doc.absoluteTolerance());
    std::vector<Info> rows;
    for (size_t k = 0; k < fs.features.size(); ++k) {
        const Feature& f = fs.features[k];
        Info row = Info::mapOf();
        row.set("index", Info::of(int(k)));
        row.set("type", Info::of(f.type));
        for (const auto& [key, v] : f.info.map) row.set(key, v);
        row.set("faces", listOfInts(f.faces));
        row.set("edges", listOfInts(f.edges));
        rows.push_back(std::move(row));
    }
    r.set("id", Info::of(double(o.id)));
    r.set("count", Info::of(int(rows.size())));
    const bool none = rows.empty();
    r.set("features", Info::listOf(std::move(rows)));
    r.set("note",
          Info::of(std::string(none ? "No features recognised (holes, fillets, chamfers, bosses, ribs, slots, pockets, keyways, notches, shells). " : "") +
                   "Faces and edges are list_faces' / list_edges' indices: select_parts takes them; send_input feature={\"id\": " +
                   std::to_string(o.id) +
                   ", \"feature\": N} gives a waiting command the feature's faces (RemoveFeature, MoveFace ...) or edges (MoveHole: "
                   "a hole's rim; FilletEdge ...). Numbers and indices may change after an edit: list again. A slot's, pocket's, "
                   "keyway's or cutout's direction is along its length, into the way from its start face into the solid (through, "
                   "for a cutout); a notch opens_to the side it is cut from. A pattern with radial true is holes pointing out "
                   "round an axis (a shaft's radial holes)."));
    return r;
}

FeatureGiven featureInput(const Document& doc, const Prompt& prompt, ObjectId id, int feature)
{
    FeatureGiven g;
    const Object* o = doc.find(id);
    if (!o) {
        g.why = "No object with id " + std::to_string(id) + " (get_scene lists them).";
        return g;
    }
    std::unique_ptr<ON_Brep> holder;
    const ON_Brep* b = polysurfaceOf(*o, holder);
    if (!b || holder) {
        g.why = "Object " + std::to_string(id) + " is not a polysurface: feature= is for solids' features (list_features).";
        return g;
    }
    const FeatureSet fs = recognizeFeatures(*b, doc.absoluteTolerance());
    if (feature < 0 || feature >= int(fs.features.size())) {
        g.why = "Object " + std::to_string(id) + " has " + std::to_string(fs.features.size()) + " features (0 to " +
                std::to_string(int(fs.features.size()) - 1) + "); there is no feature " + std::to_string(feature) +
                ". list_features lists them (numbers may change after an edit).";
        return g;
    }
    const Feature& f = fs.features[size_t(feature)];
    const std::string asked = prompt.text.empty() ? std::string() : " (its prompt: '" + prompt.text + "')";
    const std::string name = f.type + " " + std::to_string(feature);
    auto plural = [](size_t n, const char* w) { return std::to_string(n) + " " + w + (n == 1 ? "" : "s"); };
    if ((prompt.pickFaces && !prompt.pickMeshFaces) || prompt.faceUnderCursor) {
        if (f.faces.empty()) {
            g.why = "Feature " + std::to_string(feature) + " has no faces to give.";
            return g;
        }
        if (f.faces.size() == 1 || !prompt.pickFaces) g.input = Input::pickedFace(id, f.faces[0], facePartPoint(*b, f.faces[0]));
        else {
            std::vector<std::pair<std::uint64_t, int>> parts;
            for (int x : f.faces) parts.emplace_back(id, x);
            g.input = Input::pickedFaces(std::move(parts));
        }
        g.what = "The " + name + "'s " + (g.input->kind == Input::Kind::Face ? std::string("face ") + std::to_string(f.faces[0]) : plural(f.faces.size(), "face")) +
                 " given to the command.";
        return g;
    }
    if ((prompt.pickEdges && !prompt.pickMeshEdges) || prompt.curveUnderCursor) {
        if (f.edges.empty()) {
            g.why = "Feature " + std::to_string(feature) + " (" + f.type + ") has no edges to give" + asked + ".";
            return g;
        }
        if (f.edges.size() == 1 || !prompt.pickEdges) g.input = Input::pickedEdge(id, f.edges[0], edgePartPoint(*b, f.edges[0]));
        else {
            std::vector<std::pair<std::uint64_t, int>> parts;
            for (int x : f.edges) parts.emplace_back(id, x);
            g.input = Input::pickedEdges(std::move(parts));
        }
        g.what = "The " + name + "'s " + (g.input->kind == Input::Kind::Edge ? std::string("edge ") + std::to_string(f.edges[0]) : plural(f.edges.size(), "edge")) +
                 " given to the command.";
        return g;
    }
    g.why = "The command is not asking for faces or edges now" + asked + ". Nothing was given to it.";
    return g;
}

}  // namespace dn

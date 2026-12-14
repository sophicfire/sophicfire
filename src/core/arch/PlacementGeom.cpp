// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 50B: a host's form read for placing (sections, rays, its nearest point, sharp edges), landing a placement on it,
// the checks that refuse one (with the nearest that fits), and the geometry made: the opening prism and the component.
// core/arch/Placement.h.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <numeric>

#include "core/Contour.h"
#include "core/Meshing.h"
#include "core/PointsFromObjects.h"
#include "core/Sketch1001.h"
#include "core/SketchModel.h"
#include "core/SurfaceIntersect.h"
#include "core/SurfaceTools.h"
#include "core/arch/ArchObject.h"
#include "core/arch/ComponentBuild.h"
#include "core/arch/PlacementModel.h"

namespace dn::place::detail {

namespace {

ON_3dPoint flat(const ON_3dPoint& p, double z) { return ON_3dPoint(p.x, p.y, z); }
double cross2(const ON_3dVector& a, const ON_3dVector& b) { return a.x * b.y - a.y * b.x; }
double deg(double rad) { return rad * 180.0 / ON_PI; }

// A curve as a polyline: straight pieces as they are, curved ones finely enough for lengths along it to be true.
void sampleCurve(const ON_Curve& c, double seg, std::vector<ON_3dPoint>& out)
{
    auto add = [&](const ON_3dPoint& p) {
        if (out.empty() || out.back().DistanceTo(p) > 1e-9) out.push_back(p);
    };
    if (const ON_PolyCurve* pc = ON_PolyCurve::Cast(&c)) {
        for (int i = 0; i < pc->Count(); ++i)
            if (const ON_Curve* s = pc->SegmentCurve(i)) sampleCurve(*s, seg, out);
        return;
    }
    ON_SimpleArray<ON_3dPoint> pl;
    if (c.IsPolyline(&pl) >= 2) {
        for (int i = 0; i < pl.Count(); ++i) add(pl[i]);
        return;
    }
    if (c.IsLinear()) {
        add(c.PointAtStart()), add(c.PointAtEnd());
        return;
    }
    const int spans = std::max(1, c.SpanCount());
    std::vector<double> knots(size_t(spans) + 1);
    if (!c.GetSpanVector(knots.data())) {
        const ON_Interval d = c.Domain();
        for (int i = 0; i <= spans; ++i) knots[size_t(i)] = d.ParameterAt(double(i) / spans);
    }
    for (int s = 0; s < spans; ++s) {
        const double t0 = knots[size_t(s)], t1 = knots[size_t(s) + 1];
        double len = 0;
        for (int k = 0; k < 16; ++k) len += c.PointAt(t0 + (t1 - t0) * k / 16).DistanceTo(c.PointAt(t0 + (t1 - t0) * (k + 1) / 16));
        const int n = std::clamp(int(std::ceil(len / seg)), 8, 400);
        for (int k = (s == 0 ? 0 : 1); k <= n; ++k) add(c.PointAt(t0 + (t1 - t0) * k / n));
    }
}

double signedArea(const std::vector<ON_3dPoint>& p)
{
    double a = 0;
    for (size_t i = 0; i < p.size(); ++i) {
        const ON_3dPoint &u = p[i], &v = p[(i + 1) % p.size()];
        a += u.x * v.y - v.x * u.y;
    }
    return a / 2;
}

bool insidePoly(const std::vector<ON_3dPoint>& p, const ON_3dPoint& q)
{
    bool in = false;
    for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++)
        if ((p[i].y > q.y) != (p[j].y > q.y) && q.x < (p[j].x - p[i].x) * (q.y - p[i].y) / (p[j].y - p[i].y) + p[i].x) in = !in;
    return in;
}

const ON_Brep* brepOf(const ON_Geometry& g, std::unique_ptr<ON_Brep>& holder)
{
    if (const ON_Brep* b = ON_Brep::Cast(&g)) return b;
    if (const ON_Extrusion* e = ON_Extrusion::Cast(&g)) {
        holder.reset(e->BrepForm());
        return holder.get();
    }
    return nullptr;
}

// The outward normal of a brep face at (u, v).
bool faceNormal(const ON_BrepFace& f, double u, double v, ON_3dPoint& p, ON_3dVector& n)
{
    ON_3dVector du, dv;
    if (!f.EvNormal(u, v, p, du, dv, n)) return false;
    if (f.m_bRev) n = -n;
    return true;
}

// Separating axes of two convex polygons in a plane (u, v): they overlap by more than `tol`.
bool convexOverlap(const std::vector<ON_2dPoint>& a, const std::vector<ON_2dPoint>& b, double tol)
{
    auto axesOf = [](const std::vector<ON_2dPoint>& p, std::vector<ON_2dVector>& ax) {
        for (size_t i = 0; i < p.size(); ++i) {
            ON_2dVector e = p[(i + 1) % p.size()] - p[i];
            if (e.Length() < 1e-12) continue;
            e.Unitize();
            ax.emplace_back(-e.y, e.x);
        }
    };
    std::vector<ON_2dVector> axes;
    axesOf(a, axes), axesOf(b, axes);
    for (const auto& n : axes) {
        double a0 = 1e300, a1 = -1e300, b0 = 1e300, b1 = -1e300;
        for (const auto& p : a) a0 = std::min(a0, p.x * n.x + p.y * n.y), a1 = std::max(a1, p.x * n.x + p.y * n.y);
        for (const auto& p : b) b0 = std::min(b0, p.x * n.x + p.y * n.y), b1 = std::max(b1, p.x * n.x + p.y * n.y);
        if (std::min(a1, b1) - std::max(a0, b0) <= tol) return false;
    }
    return true;
}

// x across (level), y up the face, z the normal.
ON_Plane frameOn(const ON_3dPoint& centre, const ON_3dVector& normal, double h, const ON_3dVector& across = ON_3dVector::ZeroVector)
{
    ON_3dVector z = normal;
    z.Unitize();
    ON_3dVector x = across;
    if (x.Length() < 1e-9) {
        x = ON_CrossProduct(ON_3dVector::ZAxis, z);
        if (x.Length() < 1e-6) x = ON_3dVector::XAxis;
    }
    x = x - (x * z) * z;
    x.Unitize();
    ON_3dVector y = ON_CrossProduct(z, x);
    y.Unitize();
    ON_Plane pl(centre - (h / 2) * y, x, y);
    return pl;
}

const char* sideOf(double u, double v, double u0, double u1, double h)
{
    const double du = std::min(u - u0, u1 - u) / std::max(u1 - u0, 1e-9), dv = std::min(v, h - v) / std::max(h, 1e-9);
    if (du <= dv) return u - u0 < u1 - u ? "its left side" : "its right side";
    return v < h / 2 ? "its bottom" : "its top";
}

}  // namespace

// ---------------------------------------------------------------- Piece

int Piece::segmentAt(double s) const
{
    const size_t n = closed ? pts.size() : pts.size() - 1;
    auto it = std::upper_bound(at.begin(), at.begin() + long(n) + 1, s);
    int i = int(it - at.begin()) - 1;
    return std::clamp(i, 0, int(n) - 1);
}

double Piece::wrap(double s) const
{
    if (!closed || len <= 0) return s;
    s = std::fmod(s, len);
    return s < 0 ? s + len : s;
}

ON_3dPoint Piece::pointAt(double s) const
{
    s = closed ? wrap(s) : std::clamp(s, 0.0, len);
    const int i = segmentAt(s);
    const ON_3dPoint &a = pts[size_t(i)], &b = pts[(size_t(i) + 1) % pts.size()];
    const double l = at[size_t(i) + 1] - at[size_t(i)];
    return l <= 0 ? a : a + (b - a) * ((s - at[size_t(i)]) / l);
}

ON_3dVector Piece::tangentAt(double s) const
{
    s = closed ? wrap(s) : std::clamp(s, 0.0, len);
    const int i = segmentAt(s);
    ON_3dVector t = pts[(size_t(i) + 1) % pts.size()] - pts[size_t(i)];
    t.z = 0;
    t.Unitize();
    return t;
}

double Piece::nearest(const ON_3dPoint& p, double* dist) const
{
    double best = 1e300, bs = 0;
    const size_t n = closed ? pts.size() : pts.size() - 1;
    for (size_t i = 0; i < n; ++i) {
        const ON_3dPoint a = flat(pts[i], 0), b = flat(pts[(i + 1) % pts.size()], 0), q = flat(p, 0);
        const ON_3dVector ab = b - a;
        const double l2 = ab * ab;
        const double t = l2 > 0 ? std::clamp(((q - a) * ab) / l2, 0.0, 1.0) : 0;
        const double d = q.DistanceTo(a + t * ab);
        if (d < best) best = d, bs = at[i] + t * (at[i + 1] - at[i]);
    }
    if (dist) *dist = best;
    return bs;
}

// ---------------------------------------------------------------- HostView

HostView::HostView(const Document& doc, const ON_Geometry& form)
{
    m_tol = std::max(doc.absoluteTolerance(), 1e-6);
    m_perMm = ON::UnitScale(ON::LengthUnitSystem::Millimeters, doc.units());
    std::unique_ptr<ON_Brep> holder;
    const ON_Brep* b = brepOf(form, holder);
    if (!b) {
        m_why = "it is no polysurface, extrusion or Sketch solid";
        return;
    }
    m_brep.reset(holder ? holder.release() : b->Duplicate());
    if (!m_brep->IsSolid()) {
        m_why = "it is not closed (a host is a closed polysurface, an extrusion or a Sketch solid)";
        return;
    }
    if (m_brep->SolidOrientation() < 0) m_brep->Flip();
    m_box = m_brep->BoundingBox();
    MeshSettings ms = meshQuality(*m_brep, 1);
    ms.maxDeviation = std::max(std::min(ms.maxDeviation, mm(4)), m_tol);
    ms.maxAngle = std::min(ms.maxAngle, 6.0);
    std::vector<MeshSource> src;
    ON_Mesh mesh = closedMesh(*m_brep, ms, nullptr, &src);
    for (int i = 0; i < mesh.m_F.Count(); ++i) {
        const ON_MeshFace& f = mesh.m_F[i];
        const int tris[2][3] = {{f.vi[0], f.vi[1], f.vi[2]}, {f.vi[0], f.vi[2], f.vi[3]}};
        for (int k = 0; k < (f.IsQuad() ? 2 : 1); ++k) {
            Tri t;
            t.a = mesh.Vertex(tris[k][0]), t.b = mesh.Vertex(tris[k][1]), t.c = mesh.Vertex(tris[k][2]);
            t.n = ON_CrossProduct(t.b - t.a, t.c - t.a);
            if (t.n.Length() <= 0) continue;
            t.n.Unitize();
            // Turned to agree with its face (the mesh's own normals point out of the solid).
            if (mesh.HasVertexNormals()) {
                ON_3dVector vn(mesh.m_N[tris[k][0]]);
                vn = vn + ON_3dVector(mesh.m_N[tris[k][1]]) + ON_3dVector(mesh.m_N[tris[k][2]]);
                if (vn * t.n < 0) t.n = -t.n;
            }
            m_tris.push_back(t);
        }
    }
    if (m_tris.empty()) {
        m_why = "it could not be meshed";
        return;
    }
    // Card 50C: the box of what is there (its vertices and the mesh's points), not of the faces' untrimmed surfaces: a
    // Sketch solid's planes reach past its edges, and its base is measured from this box.
    {
        ON_BoundingBox tight;
        for (int i = 0; i < m_brep->m_V.Count(); ++i) tight.Set(m_brep->m_V[i].point, true);
        for (const Tri& t : m_tris) tight.Set(t.a, true), tight.Set(t.b, true), tight.Set(t.c, true);
        if (tight.IsValid()) m_box = tight;
    }
    m_nodes.reserve(m_tris.size() * 2);
    buildNode(0, int(m_tris.size()), 0);
    // Sharp edges: the faces either side turn more than 30 degrees.
    for (int e = 0; e < m_brep->m_E.Count(); ++e) {
        const ON_BrepEdge& E = m_brep->m_E[e];
        if (E.TrimCount() != 2) continue;
        const ON_3dPoint mid = E.PointAt(E.Domain().Mid());
        ON_3dVector ns[2];
        bool ok = true;
        for (int k = 0; k < 2 && ok; ++k) {
            const ON_BrepTrim* tr = E.Trim(k);
            const ON_BrepFace* f = tr ? tr->Face() : nullptr;
            double u = 0, v = 0;
            ON_3dPoint p;
            ok = f && nearestOnSurface(*f, mid, u, v) < mm(50) + 100 * m_tol && faceNormal(*f, u, v, p, ns[k]);
        }
        if (!ok || deg(ON_3dVector::Angle(ns[0], ns[1])) <= 30) continue;
        SharpEdge s;
        double len = 0;
        for (int k = 0; k < 16; ++k) len += E.PointAt(E.Domain().ParameterAt(k / 16.0)).DistanceTo(E.PointAt(E.Domain().ParameterAt((k + 1) / 16.0)));
        const int n = std::clamp(int(len / mm(100)), 2, 80);
        for (int i = 0; i <= n; ++i) s.pts.push_back(E.PointAt(E.Domain().ParameterAt(double(i) / n)));
        s.dir = s.pts.back() - s.pts.front();
        if (s.dir.Length() <= m_tol) continue;
        s.dir.Unitize();
        m_sharp.push_back(std::move(s));
    }
    m_ok = true;
}

int HostView::buildNode(int first, int count, int depth)
{
    Node nd;
    nd.first = first, nd.count = count;
    for (int i = first; i < first + count; ++i) {
        nd.box.Set(m_tris[size_t(i)].a, true), nd.box.Set(m_tris[size_t(i)].b, true), nd.box.Set(m_tris[size_t(i)].c, true);
    }
    const int me = int(m_nodes.size());
    m_nodes.push_back(nd);
    if (count <= 8 || depth > 40) return me;
    const ON_3dVector d = nd.box.Diagonal();
    const int axis = d.x >= d.y && d.x >= d.z ? 0 : d.y >= d.z ? 1 : 2;
    auto key = [axis](const Tri& t) { return (t.a[axis] + t.b[axis] + t.c[axis]) / 3; };
    std::nth_element(m_tris.begin() + first, m_tris.begin() + first + count / 2, m_tris.begin() + first + count,
                     [&](const Tri& a, const Tri& b) { return key(a) < key(b); });
    const int l = buildNode(first, count / 2, depth + 1);
    const int r = buildNode(first + count / 2, count - count / 2, depth + 1);
    m_nodes[size_t(me)].left = l, m_nodes[size_t(me)].right = r;
    return me;
}

bool HostView::ray(const ON_3dPoint& from, const ON_3dVector& dirIn, double& tBest, ON_3dVector& nBest) const
{
    if (!m_ok) return false;
    ON_3dVector dir = dirIn;
    dir.Unitize();
    tBest = 1e300;
    bool hit = false;
    std::vector<int> stack{0};
    while (!stack.empty()) {
        const Node& nd = m_nodes[size_t(stack.back())];
        stack.pop_back();
        // Slab test.
        double t0 = 0, t1 = tBest;
        bool miss = false;
        for (int k = 0; k < 3 && !miss; ++k) {
            const double o = from[k], d = dir[k], lo = nd.box.m_min[k] - m_tol, hi = nd.box.m_max[k] + m_tol;
            if (std::abs(d) < 1e-15) {
                if (o < lo || o > hi) miss = true;
                continue;
            }
            double a = (lo - o) / d, b = (hi - o) / d;
            if (a > b) std::swap(a, b);
            t0 = std::max(t0, a), t1 = std::min(t1, b);
            if (t0 > t1) miss = true;
        }
        if (miss) continue;
        if (nd.left >= 0) {
            stack.push_back(nd.left), stack.push_back(nd.right);
            continue;
        }
        for (int i = nd.first; i < nd.first + nd.count; ++i) {
            const Tri& T = m_tris[size_t(i)];
            const ON_3dVector e1 = T.b - T.a, e2 = T.c - T.a, p = ON_CrossProduct(dir, e2);
            const double det = e1 * p;
            if (std::abs(det) < 1e-18) continue;
            const ON_3dVector s = from - T.a;
            const double u = (s * p) / det;
            if (u < -1e-9 || u > 1 + 1e-9) continue;
            const ON_3dVector q = ON_CrossProduct(s, e1);
            const double v = (dir * q) / det;
            if (v < -1e-9 || u + v > 1 + 1e-9) continue;
            const double t = (e2 * q) / det;
            if (t > 1e-9 && t < tBest) tBest = t, nBest = T.n, hit = true;
        }
    }
    return hit;
}

bool HostView::nearest(const ON_3dPoint& p, ON_3dPoint& on, ON_3dVector& n) const
{
    if (!m_ok) return false;
    ON_3dPoint q;
    if (!closestPointOn(*m_brep, p, q)) return false;
    double best = 1e300;
    bool found = false;
    for (int i = 0; i < m_brep->m_F.Count(); ++i) {
        const ON_BrepFace& f = m_brep->m_F[i];
        if (!f.BoundingBox().IsValid()) continue;
        ON_BoundingBox fb = f.BoundingBox();
        if (fb.MinimumDistanceTo(q) > mm(10) + 100 * m_tol) continue;
        double u = 0, v = 0;
        const double d = nearestOnSurface(f, q, u, v);
        ON_3dPoint fp;
        ON_3dVector fn;
        if (d < best && faceNormal(f, u, v, fp, fn)) best = d, on = q, n = fn, found = true;
    }
    if (found) n.Unitize();
    return found;
}

bool HostView::fromAbove(double x, double y, ON_3dPoint& on, ON_3dVector& n) const
{
    if (!m_ok) return false;
    const double top = m_box.m_max.z + mm(1000), bottom = m_box.m_min.z - mm(1000);
    ON_LineCurve line(ON_3dPoint(x, y, top), ON_3dPoint(x, y, bottom));
    const auto hits = intersectCurveBrep(line, *m_brep, m_tol);
    if (hits.empty()) {
        // The mesh, in case the exact meeting was missed on an edge.
        double t = 0;
        ON_3dVector mn;
        if (!ray(ON_3dPoint(x, y, top), -ON_3dVector::ZAxis, t, mn)) return false;
        on = ON_3dPoint(x, y, top - t);
    } else {
        on = hits[0];
        for (const auto& h : hits)
            if (h.z > on.z) on = h;
    }
    ON_3dPoint q;
    if (!nearest(on, q, n)) return false;
    if (n.z < 0) n = -n;
    return true;
}

const std::vector<Piece>& HostView::sectionAt(double z)
{
    const long long key = std::llround(z / std::max(m_tol, 1e-9));
    if (auto it = m_sections.find(key); it != m_sections.end()) return it->second;
    std::vector<Piece>& out = m_sections[key];
    if (!m_ok) return out;
    const ON_Plane plane(ON_3dPoint(0, 0, z), ON_3dVector::ZAxis);
    const ON_Geometry* g = m_brep.get();
    PlaneCut cut = cutWithPlane({g}, plane, m_tol);
    for (const auto& c : cut.curves) {
        Piece p;
        sampleCurve(*c, mm(20), p.pts);
        for (auto& q : p.pts) q.z = z;
        p.closed = c->IsClosed();
        if (p.closed && p.pts.size() > 2 && p.pts.front().DistanceTo(p.pts.back()) <= 10 * m_tol) p.pts.pop_back();
        if (p.pts.size() < 2 || (p.closed && p.pts.size() < 3)) continue;
        out.push_back(std::move(p));
    }
    // Holes (inside an odd number of others) run clockwise, the rest counterclockwise: the solid is on the left.
    for (size_t i = 0; i < out.size(); ++i) {
        Piece& p = out[i];
        if (!p.closed) continue;
        int inside = 0;
        for (size_t j = 0; j < out.size(); ++j)
            if (j != i && out[j].closed && insidePoly(out[j].pts, p.pts[0])) ++inside;
        p.hole = inside % 2 == 1;
        const double a = signedArea(p.pts);
        if ((a < 0) != p.hole) std::reverse(p.pts.begin(), p.pts.end());
    }
    for (Piece& p : out) {
        const size_t n = p.closed ? p.pts.size() : p.pts.size() - 1;
        p.at.assign(1, 0.0);
        for (size_t i = 0; i < n; ++i) p.at.push_back(p.at.back() + flat(p.pts[i], 0).DistanceTo(flat(p.pts[(i + 1) % p.pts.size()], 0)));
        p.len = p.at.back();
        for (size_t i = 0; i < p.pts.size(); ++i) {
            if (!p.closed && (i == 0 || i + 1 == p.pts.size())) continue;
            const ON_3dVector a = p.pts[i] - p.pts[(i + p.pts.size() - 1) % p.pts.size()], b = p.pts[(i + 1) % p.pts.size()] - p.pts[i];
            if (a.Length() > 0 && b.Length() > 0 && deg(ON_3dVector::Angle(a, b)) > 30) p.kinks.push_back(int(i));
        }
        for (const auto& q : p.pts) p.box.Set(q, true);
    }
    const double t = mm(10);
    std::sort(out.begin(), out.end(), [t](const Piece& a, const Piece& b) {
        const long long ax = std::llround(a.box.m_min.x / t), bx = std::llround(b.box.m_min.x / t);
        if (ax != bx) return ax < bx;
        return a.box.m_min.y < b.box.m_min.y;
    });
    return out;
}

// ---------------------------------------------------------------- landing

double baseHeight(const Document& doc, HostView& v, const Placement& at)
{
    if (!at.level.empty())
        if (const Object* o = arch::byKey(doc, at.level))
            if (auto d = arch::dataOf(*o); d && d->kind == arch::Kind::Level)
                return d->params.num("elevation", d->pts.empty() ? 0 : d->pts[0].z);
    return v.box().m_min.z;
}

namespace {

// The axis's line in plan (a 35A grid line, or a line).
bool axisLine(const Document& doc, const std::string& key, ON_3dPoint& a, ON_3dPoint& b)
{
    const Object* o = arch::byKey(doc, key);
    if (!o || !o->geometry) return false;
    if (auto d = arch::dataOf(*o); d && d->kind == arch::Kind::Grid && d->pts.size() >= 2) {
        a = d->pts[0], b = d->pts[1];
        return a.DistanceTo(b) > 0;
    }
    if (const ON_Curve* c = ON_Curve::Cast(o->geometry.get()); c && c->IsLinear()) {
        a = c->PointAtStart(), b = c->PointAtEnd();
        return a.DistanceTo(b) > 0;
    }
    return false;
}

// Where an infinite line (plan) crosses a piece: lengths along it.
std::vector<double> crossings(const Piece& p, const ON_3dPoint& a, const ON_3dPoint& b)
{
    std::vector<double> out;
    const ON_3dVector d = flat(b, 0) - flat(a, 0);
    const size_t n = p.closed ? p.pts.size() : p.pts.size() - 1;
    for (size_t i = 0; i < n; ++i) {
        const ON_3dPoint s0 = flat(p.pts[i], 0), s1 = flat(p.pts[(i + 1) % p.pts.size()], 0);
        const ON_3dVector e = s1 - s0;
        const double den = cross2(d, e);
        if (std::abs(den) < 1e-12) continue;
        const ON_3dVector w = s0 - flat(a, 0);
        const double u = cross2(d, w) / den;  // along the segment
        if (u < 0 || u >= 1) continue;
        out.push_back(p.at[i] + u * (p.at[i + 1] - p.at[i]));
    }
    return out;
}

}  // namespace

Landing land(const Document& doc, HostView& v, const Placement& at, double w, double h)
{
    Landing L;
    L.w = w, L.h = h;
    L.u0 = -w / 2, L.u1 = w / 2;
    if (!v.ok()) {
        L.lost = v.why();
        return L;
    }
    auto finish = [&](const ON_3dPoint& centre, const ON_3dVector& normal, const ON_3dVector& across) {
        L.frame = frameOn(centre, normal, h, across);
        // The host's thickness behind its middle: the ray in meets the front, then the back.
        const ON_3dVector z = L.frame.zaxis;
        const double R = v.mm(500), step = v.mm(1);
        double t1 = 0, t2 = 0;
        ON_3dVector n;
        if (v.ray(centre + R * z, -z, t1, n) && v.ray(centre + (R - t1 - step) * z, -z, t2, n)) L.thickness = t1 + step + t2 - R;
        L.ok = true;
    };
    switch (at.mode) {
    case Mode::Facade: {
        const double z0 = baseHeight(doc, v, at), zm = z0 + at.z + h / 2;
        const std::vector<Piece>& ps = v.sectionAt(zm);
        L.pieces = int(ps.size());
        if (ps.empty()) {
            L.lost = "the host has no section at its middle height (" + number(zm) + "): it is not that tall there";
            return L;
        }
        if (at.piece < 0 || at.piece >= int(ps.size())) {
            L.lost = "piece " + std::to_string(at.piece) + " of the section at height " + number(zm) + " is gone (the section has " +
                     std::to_string(ps.size()) + (ps.size() == 1 ? " piece" : " pieces") + " there now)";
            return L;
        }
        const Piece& p = ps[size_t(at.piece)];
        double from = 0;
        if (at.from == From::Corner) {
            if (at.anchor.IsValid()) {
                if (!p.kinks.empty()) {
                    // The corner nearest where it was, among those the section leaves the same way (a form made larger
                    // moves its corners further than they are apart).
                    int best = -1;
                    double bestD = 1e300;
                    for (int pass = 0; pass < 2 && best < 0; ++pass)
                        for (int k : p.kinks) {
                            const ON_3dVector out = p.tangentAt(p.at[size_t(k)] + v.tol());
                            if (pass == 0 && at.anchorDir.Length() > 0.5 && out * at.anchorDir < std::cos(ON_PI / 4)) continue;
                            const double d = flat(p.pts[size_t(k)], 0).DistanceTo(flat(at.anchor, 0));
                            if (d < bestD) bestD = d, best = k;
                        }
                    from = p.at[size_t(best)];
                } else {
                    from = p.nearest(at.anchor);
                }
            } else if (!p.kinks.empty()) {
                // Corners counted round the piece from the one nearest its south-west.
                size_t i0 = 0;
                for (size_t k = 0; k < p.kinks.size(); ++k) {
                    const ON_3dPoint &q = p.pts[size_t(p.kinks[k])], &r = p.pts[size_t(p.kinks[i0])];
                    if (q.x + q.y < r.x + r.y - v.tol()) i0 = k;
                }
                const int nk = int(p.kinks.size());
                const int k = ((int(i0) + at.corner) % nk + nk) % nk;
                from = p.at[size_t(p.kinks[size_t(k)])];
            } else {
                size_t i0 = 0;
                for (size_t k = 0; k < p.pts.size(); ++k)
                    if (p.pts[k].x + p.pts[k].y < p.pts[i0].x + p.pts[i0].y - v.tol()) i0 = k;
                from = p.at[i0];
            }
        } else {
            ON_3dPoint a, b;
            if (!axisLine(doc, at.axis, a, b)) {
                L.lost = "its axis is gone";
                return L;
            }
            const auto xs = crossings(p, a, b);
            if (xs.empty()) {
                L.lost = "its axis no longer crosses piece " + std::to_string(at.piece) + " of the section";
                return L;
            }
            from = xs[0];
            const ON_3dPoint ref = at.anchor.IsValid() ? at.anchor : a;
            for (double s : xs)
                if (flat(p.pointAt(s), 0).DistanceTo(flat(ref, 0)) < flat(p.pointAt(from), 0).DistanceTo(flat(ref, 0))) from = s;
        }
        L.from = from;
        L.anchor = p.pointAt(from);
        L.anchorDir = p.tangentAt(from + v.tol());
        double sa = from + at.s;
        if (p.closed) sa = p.wrap(sa);
        else if (sa < 0 || sa > p.len) {
            L.lost = "it is past the end of its piece of the section";
            return L;
        }
        L.along = sa;
        // The corners passed going from where s is measured to the component.
        L.span = 0;
        for (int k : p.kinks) {
            double d = p.at[size_t(k)] - from;
            if (p.closed) d = p.wrap(d);
            const double toward = at.s >= 0 ? at.s : (p.closed ? p.wrap(at.s) : at.s);
            if (d > v.tol() && d < toward - v.tol()) ++L.span;
        }
        if (at.span >= 0 && L.span != at.span) {
            L.lost = "the face it was on is now shorter than S=" + number(at.s) + ": it would go round a corner onto another face (" +
                     std::to_string(L.span) + " corners on from where S is measured, it was " + std::to_string(at.span) + ")";
            return L;
        }
        const ON_3dPoint C = p.pointAt(sa);
        const ON_3dVector t = p.tangentAt(sa), nH(t.y, -t.x, 0);
        ON_3dPoint on;
        ON_3dVector N;
        if (!v.nearest(C, on, N) || N * nH < 0.3) N = nH;
        if (at.panel == Panel::Follow) {
            // Points along the section at its middle height, s - w/2 to s + w/2, with the corners met on the way.
            const int n = std::max(8, int(std::ceil(w / v.mm(150))));
            std::vector<double> ss;
            for (int k = 0; k <= n; ++k) ss.push_back(sa - w / 2 + w * k / n);
            // (only the corners: a curve's own sample points would make the bent panel hundreds of facets)
            for (int k : p.kinks)
                for (double base : {p.at[size_t(k)], p.at[size_t(k)] - p.len, p.at[size_t(k)] + p.len})
                    if (base > sa - w / 2 + v.tol() && base < sa + w / 2 - v.tol() && (p.closed || (base >= 0 && base <= p.len))) ss.push_back(base);
            std::sort(ss.begin(), ss.end());
            for (double s : ss) {
                if (!p.closed && (s < -v.tol() || s > p.len + v.tol())) {
                    L.lost = "it is past the end of its piece of the section";
                    return L;
                }
                const ON_3dVector tt = p.tangentAt(s);
                L.strip.push_back(p.pointAt(s));
                L.stripN.emplace_back(tt.y, -tt.x, 0);
            }
        }
        finish(C, N, t);
        if (at.panel == Panel::Follow && L.strip.size() >= 2) {
            L.u0 = 1e300, L.u1 = -1e300;
            for (const auto& q : L.strip) {
                const double u = (q - C) * L.frame.xaxis;
                L.u0 = std::min(L.u0, u), L.u1 = std::max(L.u1, u);
            }
        }
        return L;
    }
    case Mode::Plan: {
        ON_3dPoint on;
        ON_3dVector N;
        if (!v.fromAbove(at.x, at.y, on, N)) {
            L.lost = "nothing of the host is under (" + number(at.x) + ", " + number(at.y) + ")";
            return L;
        }
        finish(on, N, ON_3dVector::ZeroVector);
        return L;
    }
    case Mode::Point: {
        if (!at.point.IsValid()) {
            L.lost = "it has no point";
            return L;
        }
        ON_3dPoint on;
        ON_3dVector N;
        if (!v.nearest(at.point, on, N)) {
            L.lost = "the host has no nearest point";
            return L;
        }
        const double reach = at.reach > 0 ? at.reach : v.mm(500);
        const double d = on.DistanceTo(at.point);
        if (d > reach + v.tol()) {
            L.lost = "the host's nearest point is now " + number(d) + " away (more than " + number(reach) + ")";
            return L;
        }
        if (at.normal.Length() > 0.5) {
            const double a = deg(ON_3dVector::Angle(N, at.normal));
            if (a > at.turn + 1e-6) {
                L.lost = "the host's normal there turned " + number(std::round(a * 10) / 10) + " degrees (more than " + number(at.turn) + ")";
                return L;
            }
        }
        finish(on, N, ON_3dVector::ZeroVector);
        return L;
    }
    }
    return L;
}

// ---------------------------------------------------------------- checks

Fit check(HostView& v, const Landing& l, const Placement& at, const std::vector<Other>& others)
{
    Fit f;
    auto refuse = [&](std::string why) {
        f.ok = false;
        f.why = std::move(why);
        return f;
    };
    if (!l.ok) return refuse(l.lost);
    const ON_Plane& F = l.frame;
    const double w = l.u1 - l.u0, h = l.h;
    const double bendLimit = v.mm(50);
    const double edgeLimit = std::max(v.mm(200), 2 * bendLimit);
    const double R = std::max(w, h) / 2 + v.mm(300);
    const double e = std::min(w, h) * 0.03;
    // Rays at the host from outside, over the outline.
    double dmin = 1e300, dmax = -1e300;
    double offU = 0, offV = 0;
    int off = 0;
    const int NU = std::max(5, int(std::ceil(w / v.mm(400)))), NV = std::max(5, int(std::ceil(h / v.mm(400))));
    for (int i = 0; i <= NU; ++i)
        for (int j = 0; j <= NV; ++j) {
            const double u = l.u0 + e + (w - 2 * e) * i / NU, vv = e + (h - 2 * e) * j / NV;
            ON_3dPoint p = F.origin + u * F.xaxis + vv * F.yaxis;
            ON_3dVector n = F.zaxis;
            if (at.panel == Panel::Follow && l.strip.size() >= 2) {
                // Along the section the component follows.
                const double s = double(i) / NU;
                const size_t k = std::min(l.strip.size() - 1, size_t(std::lround(s * double(l.strip.size() - 1))));
                p = l.strip[k] + (vv - h / 2) * F.yaxis;
                n = l.stripN[k];
            }
            double t = 0;
            ON_3dVector hn;
            if (!v.ray(p + R * n, -n, t, hn) || t > R + edgeLimit) {
                // Off the host: which side (the middle of the samples that are off).
                offU += (u - (l.u0 + l.u1) / 2) / std::max(w / 2, 1e-9), offV += (vv - h / 2) / std::max(h / 2, 1e-9), ++off;
                continue;
            }
            const double d = R - t;
            if (d > R - v.mm(50)) return refuse("part of the host stands in front of it");
            if (deg(ON_3dVector::Angle(hn, n)) > 50)
                return refuse("it runs over a corner of the host at " + std::string(sideOf(u, vv, l.u0, l.u1, h)) + " (the face turns " +
                              number(std::round(deg(ON_3dVector::Angle(hn, n)))) + " degrees there)");
            dmin = std::min(dmin, d), dmax = std::max(dmax, d);
        }
    if (off) {
        offU /= off, offV /= off;
        const char* side = std::abs(offU) >= std::abs(offV) ? (offU < 0 ? "its left side" : "its right side") : (offV < 0 ? "its bottom" : "its top");
        return refuse("it goes past the host's edge at " + std::string(side));
    }
    f.bendOut = std::max(0.0, dmax), f.bendIn = std::max(0.0, -dmin);
    if (at.panel == Panel::Flat && dmax - dmin > bendLimit)
        return refuse("the surface is too curved for a flat panel here (it bends " + number(std::round((dmax - dmin) / v.mm(1)) * v.mm(1)) +
                      " off it over the component; " + number(bendLimit) + " at most): Panel=Follow bends it with the surface, or make it narrower");
    // Corners.
    const double gap = at.cornerGap >= 0 ? at.cornerGap : v.mm(300);
    const double th = l.thickness > 0 ? l.thickness : v.mm(1000);
    double nearestCorner = 1e300;
    bool over = false;
    for (const SharpEdge& s : v.sharpEdges()) {
        const bool upright = std::abs(s.dir * F.yaxis) > 0.7;
        if (at.mode == Mode::Facade && !upright) continue;  // a facade's top and bottom edges are its edges, not corners
        for (const ON_3dPoint& q : s.pts) {
            const ON_3dVector r = q - F.origin;
            const double uq = r * F.xaxis, vq = r * F.yaxis, dq = r * F.zaxis;
            if (dq < -(th + v.mm(100)) || dq > v.mm(300) + f.bendOut) continue;
            double dv = 0;
            if (at.mode == Mode::Facade) {
                if (vq < 0 || vq > h) continue;
            } else {
                dv = std::max({-vq, vq - h, 0.0});
            }
            const double du = std::max({l.u0 - uq, uq - l.u1, 0.0});
            const double dist = std::hypot(du, dv);
            if (dist < nearestCorner) nearestCorner = dist;
            if (dist <= v.tol()) over = true;
        }
    }
    if (over) return refuse("it runs over a corner of the host");
    if (nearestCorner < gap - v.tol())
        return refuse("it is " + number(std::round(nearestCorner / v.mm(1)) * v.mm(1)) + " from a corner of the host (" + number(gap) +
                      " at least: CornerGap=)");
    // Other openings.
    for (const Other& o : others) {
        if (o.normal * F.zaxis < 0.3 || o.outline.size() < 3) continue;
        ON_3dPoint c(0, 0, 0);
        for (const auto& q : o.outline) c = c + q;
        c = c / double(o.outline.size());
        if (std::abs((c - F.origin) * F.zaxis) > std::max(th, v.mm(1000))) continue;
        std::vector<ON_2dPoint> a{ON_2dPoint(l.u0, 0.0), ON_2dPoint(l.u1, 0.0), ON_2dPoint(l.u1, h), ON_2dPoint(l.u0, h)}, b;
        for (const auto& q : o.outline) b.emplace_back((q - F.origin) * F.xaxis, (q - F.origin) * F.yaxis);
        if (convexOverlap(a, b, v.tol())) return refuse("it overlaps the opening of " + o.name);
    }
    return f;
}

double& nearestFitSeconds()
{
    static double s = 4;
    return s;
}

std::string nearestFit(const Document& doc, HostView& v, const Placement& at, double w, double h, const std::vector<Other>& others,
                       std::string* widthHint)
{
    if (widthHint) widthHint->clear();
    auto fits = [&](Placement p, double ww) {
        p.span = -1;
        const Landing l = land(doc, v, p, ww, h);
        return l.ok && check(v, l, p, others).ok;
    };
    const double step = v.mm(100);
    std::string best;
    double bestD = 1e300;
    int tries = 0;
    // Card 50D: at most a few seconds (a host whose sections are hard to read made MoveComponent hang for minutes).
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(long(1000 * nearestFitSeconds()));
    auto late = [&] { return std::chrono::steady_clock::now() > deadline; };
    auto tryDelta = [&](double da, double db) {
        const double d = std::hypot(da, db);
        if (d >= bestD || ++tries > 700 || late()) return;
        Placement p = at;
        p.span = -1;
        if (at.mode == Mode::Facade) p.s += da, p.z += db;
        else p.x += da, p.y += db;
        if (at.mode == Mode::Facade && p.z < -v.tol()) return;
        if (!fits(p, w)) return;
        bestD = d;
        best = at.mode == Mode::Facade ? "S=" + number(p.s) + " Z=" + number(p.z) : "X=" + number(p.x) + " Y=" + number(p.y);
    };
    if (at.mode == Mode::Point) return {};
    const int far = 80;
    // Along one coordinate first, then the other, then both.
    for (int k = 1; k <= far; ++k) tryDelta(k * step, 0), tryDelta(-k * step, 0);
    for (int k = 1; k <= far / 2; ++k) tryDelta(0, k * step), tryDelta(0, -k * step);
    for (int r = 1; r <= 12 && r * step < bestD; ++r)
        for (int i = -r; i <= r; ++i)
            for (int j = -r; j <= r; ++j)
                if (std::max(std::abs(i), std::abs(j)) == r && i && j) tryDelta(i * step, j * step);
    if (widthHint)
        for (double ww = w - step; ww >= v.mm(300) && !late(); ww -= step)
            if (fits(at, ww)) {
                *widthHint = "Width=" + number(ww);
                break;
            }
    return best;
}

// ---------------------------------------------------------------- geometry

bool kitOf(const Document& doc, const component::Type& t, Kit& kit, std::string& why)
{
    return kitOf(doc, t, json::Value::object(), kit, why);
}

component::Values valuesOf(const Document& doc, const component::Type& t, const json::Value& sizes)
{
    component::Values v = component::defaults(t, [&doc](double x) { return arch::mm(doc, x); });
    if (!sizes.isObject()) return v;
    for (const auto& [k, x] : sizes.fields) {
        const component::Param* p = t.param(k);
        if (!p) continue;
        if (x.isNumber()) {
            v.num[k] = x.n;
            if (p->kind == component::ParamKind::Choice && x.n >= 0 && size_t(x.n) < p->choices.size()) v.text[k] = p->choices[size_t(x.n)];
        } else if (x.isBool()) {
            v.num[k] = x.b ? 1 : 0;
        } else if (x.isString() && p->kind == component::ParamKind::Choice) {
            for (size_t i = 0; i < p->choices.size(); ++i)
                if (p->choices[i] == x.s) v.num[k] = double(i), v.text[k] = x.s;
        }
    }
    return v;
}

bool kitOf(const Document& doc, const component::Type& t, const json::Value& sizes, Kit& kit, std::string& why)
{
    const component::FromMm fromMm = [&doc](double v) { return arch::mm(doc, v); };
    kit = Kit();
    // Card 50C: a style window, door or screen (49B) is built by its own rules; measured here at the origin.
    if (component::isStyleType(t)) {
        if (t.kind != "window" && t.kind != "door" && t.kind != "screen") {
            why = "a style " + t.kind + " is not placed as an opening (style windows, doors and screens are: pointed-window-gothic, rose-window, "
                  "lattice-door-chinese, leak-window ...)";
            return false;
        }
        component::Values over;
        if (sizes.isObject())
            for (const auto& [k, x] : sizes.fields) {
                if (!t.param(k) || k == "width" || k == "height") continue;  // its own size is in modules: width and height are the instance's
                if (x.isNumber()) over.num[k] = x.n;
                else if (x.isString()) over.text[k] = x.s;
                else if (x.isBool()) over.num[k] = x.b ? 1 : 0;
            }
        arch::parts::Kit probe;
        const arch::parts::Made m = component::buildStyle(t, over, fromMm, true, probe);
        if (!m.ok || !(m.width > 0) || !(m.height > 0)) {
            why = t.id + " could not be made" + (m.why.empty() ? std::string() : ": " + m.why);
            return false;
        }
        kit.door = t.kind == "door";
        kit.style = std::make_shared<const component::Type>(t);
        kit.styleOver = over;
        kit.styleW = m.width, kit.styleH = m.height, kit.styleD = m.depth > 0 ? m.depth : fromMm(200);
        return true;
    }
    if (t.kind == "opening") {
        kit.holeOnly = true;
        return true;
    }
    if (t.kind != "window" && t.kind != "door" && t.kind != "frame") {
        why = "a " + t.kind + " type is not placed as an opening (windows, doors, openings and frames are)";
        return false;
    }
    if (t.builder == "arch.opening") {
        component::OpeningKit k;
        if (!component::openingKit(t, fromMm, k, &why)) return false;
        kit.door = k.door, kit.frameWidth = k.frameWidth, kit.frameDepth = k.frameDepth, kit.pane = k.door ? k.leaf : k.glass;
        return true;
    }
    if (t.builder == "facade.opening") {
        component::FacadeKit k;
        if (!component::facadeKit(t, fromMm, k, &why)) return false;
        kit.door = t.kind == "door";
        kit.frameWidth = k.frameWidth, kit.frameDepth = k.frameDepth, kit.mullion = k.mullion, kit.paneWidth = k.paneWidth;
        kit.reveal = k.reveal, kit.pane = fromMm(kit.door ? 40 : 10);
        return true;
    }
    // Sketch types: their frame's width and depth (a door: no bottom member); the instance's own when it has them.
    const component::Values vals = valuesOf(doc, t, sizes);
    const component::Values args = component::arguments(t, vals, fromMm);
    kit.door = t.kind == "door" || args.flag("door", false);
    kit.frameWidth = vals.get("frame_width", fromMm(50));
    kit.frameDepth = vals.get("frame_depth", fromMm(100));
    kit.pane = fromMm(kit.door ? 40 : 10);
    if (vals.has("cols")) {
        const int cols = std::max(1, int(vals.get("cols", 1)));
        kit.mullion = vals.get("divider", fromMm(30));
        kit.paneWidth = -double(cols);  // a count, not a width
    }
    if (t.kind == "frame") kit.pane = 0;
    return true;
}

void sizesOf(const Document& doc, const component::Type& t, const json::Value& sizes, double& w, double& h)
{
    if (component::isStyleType(t)) {  // card 50C: a style part is its own size (set by its module)
        Kit k;
        std::string why;
        w = h = 0;
        if (kitOf(doc, t, sizes, k, why)) w = k.styleW, h = k.styleH;
        return;
    }
    const component::Values vals = component::defaults(t, [&doc](double v) { return arch::mm(doc, v); });
    const bool door = t.kind == "door";
    w = sizes.num("width", vals.get("width", arch::mm(doc, door ? 900 : 1200)));
    h = sizes.num("height", vals.get("height", arch::mm(doc, door ? 2100 : 1500)));
}

double cutDepth(HostView& v, const Landing& l, const Placement& at, bool& through)
{
    const double t = l.thickness > 0 ? l.thickness : 1e300;
    if (at.depth > 0 || l.styleDepth > 0) {
        const double d = at.depth > 0 ? at.depth : l.styleDepth;  // card 50C: a style part sits in a recess its own depth
        through = d >= t - v.tol();
        return through ? t : d;
    }
    if (at.depth > 0) {
        through = at.depth >= t - v.tol();
        return through ? t : at.depth;
    }
    if (t <= v.mm(1000)) {
        through = true;
        return t;
    }
    through = false;
    return v.mm(300);
}

std::unique_ptr<ON_Brep> openingPrism(HostView& v, const Landing& l, const Placement& at, const Fit& fit)
{
    bool through = false;
    const double depth = cutDepth(v, l, at, through);
    const double out = fit.bendOut + v.mm(20) + 10 * v.tol();
    const double in = depth + fit.bendIn + (through ? v.mm(20) : 0);
    const ON_Plane& F = l.frame;
    auto P = [&](double u, double vv) { return F.origin + u * F.xaxis + vv * F.yaxis + out * F.zaxis; };
    SketchModel sm(v.tol(), ON_PI / 180);
    if (!s1001::addPrism(sm, {P(l.u0, 0), P(l.u1, 0), P(l.u1, l.h), P(l.u0, l.h)}, -(out + in) * F.zaxis)) return nullptr;
    return sm.toBrep();
}

namespace {

// A strip of the section between lengths a0 and a1 of the follow points (0 at the strip's start).
void subStrip(const Landing& l, double a0, double a1, std::vector<ON_3dPoint>& pts, std::vector<ON_3dVector>& ns)
{
    std::vector<double> at{0};
    for (size_t i = 1; i < l.strip.size(); ++i) at.push_back(at.back() + l.strip[i].DistanceTo(l.strip[i - 1]));
    auto pointAt = [&](double s, ON_3dPoint& p, ON_3dVector& n) {
        s = std::clamp(s, 0.0, at.back());
        size_t i = 0;
        while (i + 2 < at.size() && at[i + 1] < s) ++i;
        const double f = at[i + 1] > at[i] ? (s - at[i]) / (at[i + 1] - at[i]) : 0;
        p = l.strip[i] + (l.strip[i + 1] - l.strip[i]) * f;
        n = l.stripN[i] * (1 - f) + l.stripN[i + 1] * f;
        n.Unitize();
    };
    ON_3dPoint p;
    ON_3dVector n;
    pointAt(a0, p, n), pts.push_back(p), ns.push_back(n);
    for (size_t i = 0; i < at.size(); ++i)
        if (at[i] > a0 + 1e-9 && at[i] < a1 - 1e-9) pts.push_back(l.strip[i]), ns.push_back(l.stripN[i]);
    pointAt(a1, p, n), pts.push_back(p), ns.push_back(n);
}

double stripLength(const Landing& l)
{
    double s = 0;
    for (size_t i = 1; i < l.strip.size(); ++i) s += l.strip[i].DistanceTo(l.strip[i - 1]);
    return s;
}

}  // namespace

std::unique_ptr<ON_Geometry> buildComponent(HostView& v, const Landing& l, const Placement& at, const Kit& kit)
{
    const ON_Plane& F = l.frame;
    const double h = l.h, W = l.u1 - l.u0;
    if (kit.style) {
        // Card 50C: a style part at the landing, in its own frame (x across, y out of the host, z up the face).
        arch::parts::Kit k;
        k.place.o = F.origin, k.place.x = F.xaxis, k.place.y = F.zaxis, k.place.z = F.yaxis;
        const double perMm = v.mm(1);
        const arch::parts::Made m = component::buildStyle(*kit.style, kit.styleOver, [perMm](double x) { return x * perMm; }, true, k);
        if (!m.ok) return nullptr;
        auto out = std::make_unique<ON_Brep>();
        for (const auto& [g, polys] : k.solids()) {
            (void)polys;
            if (auto b = arch::kit::groupBrep(k, g)) out->Append(*b);
        }
        for (auto& [g, bs] : k.breps())
            for (auto& b : bs)
                if (b) out->Append(*b);
        if (out->m_F.Count() == 0) return nullptr;
        arch::kit::markFacets(*out);
        return out;
    }
    if (kit.holeOnly) {
        ON_Polyline pl;
        for (const auto& [u, vv] : {std::pair<double, double>{l.u0, 0}, {l.u1, 0}, {l.u1, h}, {l.u0, h}, {l.u0, 0}})
            pl.Append(F.origin + u * F.xaxis + vv * F.yaxis);
        return std::make_unique<ON_PolylineCurve>(pl);
    }
    bool through = false;
    const double depth = cutDepth(v, l, at, through);
    const double fd = std::max(std::min(kit.frameDepth, depth), 20 * v.tol());
    const double c = kit.reveal >= 0 ? std::clamp(kit.reveal + fd / 2, fd / 2, std::max(fd / 2, depth - fd / 2)) : (through ? depth / 2 : fd / 2);
    const double fw = std::max(std::min({kit.frameWidth, W / 4, h / 4}), 10 * v.tol());
    const double g = std::min(kit.pane, fd);
    SketchModel sm(v.tol(), ON_PI / 180);
    if (at.panel == Panel::Follow && l.strip.size() >= 2) {
        // Along the section: each member a strip of it (offset into the host), raised up the face.
        const double L = stripLength(l);
        const double zb = F.origin.z;
        auto strip = [&](double a0, double a1, double d0, double d1, double v0, double v1) {
            std::vector<ON_3dPoint> pts;
            std::vector<ON_3dVector> ns;
            subStrip(l, a0, a1, pts, ns);
            std::vector<ON_3dPoint> poly;
            for (size_t i = 0; i < pts.size(); ++i) poly.push_back(flat(pts[i] - d0 * ns[i], zb + v0));
            for (size_t i = pts.size(); i-- > 0;) poly.push_back(flat(pts[i] - d1 * ns[i], zb + v0));
            s1001::addPrism(sm, poly, (v1 - v0) * ON_3dVector::ZAxis);
        };
        const double f0 = c - fd / 2, f1 = c + fd / 2;
        strip(0, fw, f0, f1, 0, h);
        strip(L - fw, L, f0, f1, 0, h);
        strip(fw, L - fw, f0, f1, h - fw, h);
        if (!kit.door) strip(fw, L - fw, f0, f1, 0, fw);
        if (g > 0) strip(fw, L - fw, c - g / 2, c + g / 2, kit.door ? 0 : fw, h - fw);
    } else {
        auto P = [&](double u, double vv, double a) { return F.origin + u * F.xaxis + vv * F.yaxis - a * F.zaxis; };
        auto rect = [&](double u0, double v0, double u1, double v1, double a) {
            return std::vector<ON_3dPoint>{P(u0, v0, a), P(u1, v0, a), P(u1, v1, a), P(u0, v1, a)};
        };
        const double a0 = c - fd / 2, U0 = l.u0, U1 = l.u1;
        if (kit.door) {
            std::vector<ON_3dPoint> u{P(U0, 0, a0),          P(U0 + fw, 0, a0), P(U0 + fw, h - fw, a0), P(U1 - fw, h - fw, a0),
                                      P(U1 - fw, 0, a0),     P(U1, 0, a0),      P(U1, h, a0),           P(U0, h, a0)};
            s1001::addPrism(sm, u, -fd * F.zaxis);
            if (g > 0) s1001::addPrism(sm, rect(U0 + fw, 0, U1 - fw, h - fw, c - g / 2), -g * F.zaxis);
        } else {
            s1001::addPrism(sm, rect(U0, 0, U1, h, a0), -fd * F.zaxis, {rect(U0 + fw, fw, U1 - fw, h - fw, a0)});
            if (g > 0) s1001::addPrism(sm, rect(U0 + fw, fw, U1 - fw, h - fw, c - g / 2), -g * F.zaxis);
            // Mullions: panes about paneWidth wide (or a count of columns).
            int panes = 1;
            if (kit.paneWidth > 0) panes = std::max(1, int(std::lround((W - 2 * fw) / kit.paneWidth)));
            else if (kit.paneWidth < 0) panes = int(-kit.paneWidth);
            const double mw = std::min(kit.mullion > 0 ? kit.mullion : fw, (W - 2 * fw) / (2.0 * panes));
            for (int k = 1; k < panes; ++k) {
                const double u = U0 + fw + (W - 2 * fw) * k / panes;
                s1001::addPrism(sm, rect(u - mw / 2, fw, u + mw / 2, h - fw, c - fd * 0.4), -fd * 0.8 * F.zaxis);
            }
        }
    }
    auto b = sm.toBrep(nullptr, true);
    if (b && !b->IsValid()) b->Compact();
    return b;
}

}  // namespace dn::place::detail

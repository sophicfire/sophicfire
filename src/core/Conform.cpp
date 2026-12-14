// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card BASE-A (docs/commands/base_surface.md): details conformed to a guide. See Conform.h.

#include "core/Conform.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <map>
#include <mutex>

#include "core/CurveMath.h"
#include "core/Deform.h"
#include "core/Document.h"
#include "core/Modifiers.h"
#include "core/QuadRemesh.h"
#include "core/Rebuild.h"
#include "core/SubD.h"
#include "core/VoxelField.h"

namespace dn {

namespace {

ON_BoundingBox boxOfPoints(const std::vector<ON_3dPoint>& pts)
{
    ON_BoundingBox b;
    for (const auto& p : pts) b.Set(p, true);
    return b;
}

// A SubD guide's level: its limit mesh kept under about 40 000 quads, at least one level, at most three.
int levelFor(const ON_SubD& s)
{
    const double faces = std::max(1u, s.FaceCount());
    int l = 1;
    while (l < 3 && faces * std::pow(4.0, l + 1) <= 40000.0) ++l;
    return l;
}

std::shared_ptr<ConformGuide> makeGuide(const ON_Geometry& g)
{
    ON_Mesh m;
    auto out = std::make_shared<ConformGuide>();
    if (const auto* s = ON_SubD::Cast(&g)) {
        out->fromSubD = true;
        out->level = levelFor(*s);
        m = subdSurfaceMesh(*s, out->level);
    } else if (ON_Mesh::Cast(&g) || ON_Brep::Cast(&g) || ON_Extrusion::Cast(&g) || ON_Surface::Cast(&g)) {
        m = meshForRemesh(g);
    } else {
        return nullptr;
    }
    if (m.m_F.Count() == 0) return nullptr;
    if (!m.HasVertexNormals()) m.ComputeVertexNormals();
    const int nv = m.m_V.Count();
    out->points.resize(size_t(nv));
    out->normals.resize(size_t(nv));
    for (int i = 0; i < nv; ++i) {
        out->points[size_t(i)] = ON_3dPoint(m.m_V[i]);
        ON_3dVector n = i < m.m_N.Count() ? ON_3dVector(m.m_N[i]) : ON_3dVector::ZAxis;
        if (!n.Unitize()) n = ON_3dVector::ZAxis;
        out->normals[size_t(i)] = n;
    }
    std::vector<Triangle3> tris;
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        const int c[4] = {F.vi[0], F.vi[1], F.vi[2], F.vi[3]};
        auto add = [&](int a, int b, int d) {
            if (a < 0 || b < 0 || d < 0 || a >= nv || b >= nv || d >= nv || a == b || b == d || a == d) return;
            out->triangles.push_back({a, b, d});
            tris.push_back({out->points[size_t(a)], out->points[size_t(b)], out->points[size_t(d)]});
        };
        add(c[0], c[1], c[2]);
        if (F.IsQuad()) add(c[0], c[2], c[3]);
    }
    if (tris.empty()) return nullptr;
    out->tree = std::make_shared<TriangleTree>(std::move(tris));
    out->diagonal = boxOfPoints(out->points).Diagonal().Length();
    return out;
}

// Where `p` is in triangle (a, b, c): barycentric weights of its nearest point in the triangle's plane, clamped inside.
void barycentric(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, double& u, double& v, double& w)
{
    const ON_3dVector v0 = b - a, v1 = c - a, v2 = p - a;
    const double d00 = v0 * v0, d01 = v0 * v1, d11 = v1 * v1, d20 = v2 * v0, d21 = v2 * v1;
    const double den = d00 * d11 - d01 * d01;
    if (std::abs(den) < 1e-300) {
        u = 1, v = 0, w = 0;
        return;
    }
    v = (d11 * d20 - d01 * d21) / den;
    w = (d00 * d21 - d01 * d20) / den;
    u = 1 - v - w;
    u = std::max(0.0, u), v = std::max(0.0, v), w = std::max(0.0, w);
    const double s = u + v + w;
    if (s > 0) u /= s, v /= s, w /= s;
}

double smoothstep(double x)
{
    x = std::clamp(x, 0.0, 1.0);
    return x * x * (3 - 2 * x);
}

// The detail's open border, as segments (for Falloff).
std::vector<std::pair<ON_3dPoint, ON_3dPoint>> borderOf(const ON_Geometry& g)
{
    std::vector<std::pair<ON_3dPoint, ON_3dPoint>> out;
    if (const auto* m = ON_Mesh::Cast(&g)) {
        const ON_MeshTopology& t = m->Topology();
        for (int e = 0; e < t.m_tope.Count(); ++e)
            if (t.m_tope[e].m_topf_count == 1)
                out.push_back({ON_3dPoint(t.TopVertexPoint(t.m_tope[e].m_topvi[0])), ON_3dPoint(t.TopVertexPoint(t.m_tope[e].m_topvi[1]))});
    } else if (const auto* s = ON_SubD::Cast(&g)) {
        ON_SubDEdgeIterator it(*s);
        for (const ON_SubDEdge* e = it.FirstEdge(); e; e = it.NextEdge())
            if (e->FaceCount() == 1 && e->Vertex(0) && e->Vertex(1)) out.push_back({e->Vertex(0)->SurfacePoint(), e->Vertex(1)->SurfacePoint()});
    } else if (const auto* c = ON_Curve::Cast(&g)) {
        if (!c->IsClosed()) out.push_back({c->PointAtStart(), c->PointAtStart()}), out.push_back({c->PointAtEnd(), c->PointAtEnd()});
    } else if (const auto* b = ON_Brep::Cast(&g)) {
        for (int e = 0; e < b->m_E.Count(); ++e) {
            if (b->m_E[e].m_ti.Count() != 1) continue;
            const ON_BrepEdge& E = b->m_E[e];
            const ON_Interval d = E.Domain();
            ON_3dPoint prev = E.PointAt(d.Min());
            for (int k = 1; k <= 16; ++k) {
                const ON_3dPoint q = E.PointAt(d.ParameterAt(k / 16.0));
                out.push_back({prev, q});
                prev = q;
            }
        }
    }
    return out;
}

double distanceToSegments(const ON_3dPoint& p, const std::vector<std::pair<ON_3dPoint, ON_3dPoint>>& segs)
{
    double best = 1e300;
    for (const auto& [a, b] : segs) {
        const ON_3dVector d = b - a;
        const double L2 = d * d;
        double t = L2 > 0 ? ((p - a) * d) / L2 : 0;
        t = std::clamp(t, 0.0, 1.0);
        best = std::min(best, p.DistanceTo(a + t * d));
    }
    return best;
}

std::vector<const ON_SubDVertex*> verticesSorted(const ON_SubD& s)
{
    std::vector<const ON_SubDVertex*> out;
    ON_SubDVertexIterator it(s);
    for (const ON_SubDVertex* v = it.FirstVertex(); v; v = it.NextVertex()) out.push_back(v);
    std::sort(out.begin(), out.end(), [](const ON_SubDVertex* a, const ON_SubDVertex* b) { return a->m_id < b->m_id; });
    return out;
}

// The control points of `tmpl` (its knots, degree and weights kept) fitted by least squares to the samples q[k] at its
// parameters t[k]; open curves keep their end points (the first and last samples), closed ones stay closed (a periodic
// curve's wrapped points shared). For a rational curve the fit is linear in the weighted points: q W(t) = sum N w P.
// False when the system is singular.
bool fitControlPoints(ON_NurbsCurve& tmpl, const std::vector<double>& t, const std::vector<ON_3dPoint>& q)
{
    const int m = tmpl.CVCount(), d = tmpl.Degree();
    const bool periodic = tmpl.IsPeriodic();
    const bool closed = !periodic && tmpl.IsClosed();
    // unknown index of each control point; -1 fixed (an open curve's ends)
    std::vector<int> u(static_cast<size_t>(m), 0);
    const int nfree = periodic ? m - d : m;
    for (int j = 0; j < m; ++j) u[size_t(j)] = periodic ? j % nfree : j;
    if (closed) u[size_t(m - 1)] = 0;
    const bool fixEnds = !periodic;
    std::vector<double> w(size_t(m), 1.0);
    for (int j = 0; j < m; ++j) w[size_t(j)] = tmpl.Weight(j);
    // the basis: a one-dimensional copy with one unit point at a time
    ON_NurbsCurve unit;
    unit.Create(1, false, tmpl.Order(), m);
    for (int i = 0; i < tmpl.KnotCount(); ++i) unit.SetKnot(i, tmpl.Knot(i));
    const size_t N = t.size();
    std::vector<std::vector<double>> B(N, std::vector<double>(size_t(m), 0.0));
    for (int j = 0; j < m; ++j) {
        for (int i = 0; i < m; ++i) unit.CV(i)[0] = i == j ? 1.0 : 0.0;
        for (size_t k = 0; k < N; ++k) {
            double v = 0;
            unit.Evaluate(t[k], 0, 1, &v);
            B[k][size_t(j)] = v * w[size_t(j)];
        }
    }
    const ON_3dPoint P0 = q.front(), P1 = closed ? q.front() : q.back();
    std::vector<std::vector<double>> A(size_t(nfree), std::vector<double>(size_t(nfree), 0.0));
    std::vector<std::array<double, 3>> r(size_t(nfree), {0, 0, 0});
    for (size_t k = 0; k < N; ++k) {
        double W = 0;
        for (int j = 0; j < m; ++j) W += B[k][size_t(j)];
        std::array<double, 3> rhs = {q[k].x * W, q[k].y * W, q[k].z * W};
        if (fixEnds) {
            // the ends are known: their share moves to the right side
            const double b0 = B[k][0], b1 = closed ? 0.0 : B[k][size_t(m - 1)];
            const double bb = closed ? B[k][0] + B[k][size_t(m - 1)] : 0.0;
            if (closed) {
                for (int c = 0; c < 3; ++c) rhs[size_t(c)] -= bb * P0[c];
            } else {
                for (int c = 0; c < 3; ++c) rhs[size_t(c)] -= b0 * P0[c] + b1 * P1[c];
            }
        }
        for (int a = 0; a < m; ++a) {
            if (fixEnds && (a == 0 || a == m - 1)) continue;
            const int ia = u[size_t(a)];
            const double ba = B[k][size_t(a)];
            if (ba == 0) continue;
            for (int c = 0; c < 3; ++c) r[size_t(ia)][size_t(c)] += ba * rhs[size_t(c)];
            for (int b = 0; b < m; ++b) {
                if (fixEnds && (b == 0 || b == m - 1)) continue;
                A[size_t(ia)][size_t(u[size_t(b)])] += ba * B[k][size_t(b)];
            }
        }
    }
    // the fixed unknowns (an open or closed curve's end index 0, and m-1 when open) are pinned
    std::vector<bool> pinned(size_t(nfree), false);
    if (fixEnds) {
        pinned[0] = true;
        if (!closed) pinned[size_t(m - 1)] = true;
    }
    double scale = 0;
    for (int i = 0; i < nfree; ++i) scale = std::max(scale, A[size_t(i)][size_t(i)]);
    for (int i = 0; i < nfree; ++i) {
        if (pinned[size_t(i)]) {
            std::fill(A[size_t(i)].begin(), A[size_t(i)].end(), 0.0);
            A[size_t(i)][size_t(i)] = 1;
            const ON_3dPoint& p = i == 0 ? P0 : P1;
            r[size_t(i)] = {p.x, p.y, p.z};
        } else {
            A[size_t(i)][size_t(i)] += 1e-10 * std::max(scale, 1e-12);
        }
    }
    // Gaussian elimination with partial pivoting
    for (int col = 0; col < nfree; ++col) {
        int piv = col;
        for (int i = col + 1; i < nfree; ++i)
            if (std::abs(A[size_t(i)][size_t(col)]) > std::abs(A[size_t(piv)][size_t(col)])) piv = i;
        if (std::abs(A[size_t(piv)][size_t(col)]) < 1e-14) return false;
        std::swap(A[size_t(piv)], A[size_t(col)]);
        std::swap(r[size_t(piv)], r[size_t(col)]);
        for (int i = col + 1; i < nfree; ++i) {
            const double f = A[size_t(i)][size_t(col)] / A[size_t(col)][size_t(col)];
            if (f == 0) continue;
            for (int j = col; j < nfree; ++j) A[size_t(i)][size_t(j)] -= f * A[size_t(col)][size_t(j)];
            for (int c = 0; c < 3; ++c) r[size_t(i)][size_t(c)] -= f * r[size_t(col)][size_t(c)];
        }
    }
    std::vector<ON_3dPoint> X(static_cast<size_t>(nfree), ON_3dPoint::Origin);
    for (int i = nfree - 1; i >= 0; --i) {
        std::array<double, 3> s = r[size_t(i)];
        for (int j = i + 1; j < nfree; ++j)
            for (int c = 0; c < 3; ++c) s[size_t(c)] -= A[size_t(i)][size_t(j)] * X[size_t(j)][c];
        X[size_t(i)] = ON_3dPoint(s[0] / A[size_t(i)][size_t(i)], s[1] / A[size_t(i)][size_t(i)], s[2] / A[size_t(i)][size_t(i)]);
    }
    for (int j = 0; j < m; ++j) {
        ON_3dPoint p = X[size_t(u[size_t(j)])];
        if (fixEnds && j == 0) p = P0;
        if (fixEnds && j == m - 1) p = P1;
        if (tmpl.IsRational()) tmpl.SetCV(j, ON_4dPoint(p.x * w[size_t(j)], p.y * w[size_t(j)], p.z * w[size_t(j)], w[size_t(j)]));
        else tmpl.SetCV(j, p);
    }
    return true;
}

// A curve on the guide: its own form kept. Sampled evenly along its length, each sample put where the morph takes it,
// and its control points fitted to them with its own knots, degree and weights (a line or polyline raised to a cubic so
// it can bend with the guide). So whatever the morph leaves alone stays exactly as it was (a rib dropped along a
// direction keeps its outline seen along it) and the curve is no less fair than it was: no staircase from the samples
// landing on different triangles. Only where it lies further than the tolerance from the samples is a knot put in the
// middle of that span, a few rounds at most.
// `settle` (a plain conform: on the guide at the offset): the samples are first evened along the curve and put back on
// the guide from where they are, a few rounds. A curve far from the guide, or inside it, has samples whose nearest
// places jump from one side of a ridge to the other; once near the guide they land continuously.
std::unique_ptr<ON_Geometry> conformCurve(const ON_Curve& c, const Morph& morph, const Morph* settle, double diagonal, double tol,
                                          std::string& why)
{
    ON_NurbsCurve nc;
    if (!c.GetNurbForm(nc) || nc.CVCount() < 2) return why = "this curve cannot be conformed", nullptr;
    if (nc.Degree() < 3 && !nc.IsRational()) nc.IncreaseDegree(3);
    const double fitTol = std::max(tol, 1.5e-3 * diagonal);
    const int most = std::max(48, nc.CVCount());
    std::unique_ptr<ON_NurbsCurve> out;
    for (int round = 0; round < 6; ++round) {
        const int n = std::clamp(12 * nc.CVCount(), 120, 600);
        const double L = arcLength(nc, nc.Domain().Min(), nc.Domain().Max());
        std::vector<double> at(size_t(n) + 1);
        for (int i = 0; i <= n; ++i) at[size_t(i)] = L * i / n;
        std::vector<double> t = parametersAtLengths(nc, at);
        if (t.size() != at.size()) {
            t.resize(at.size());
            for (int i = 0; i <= n; ++i) t[size_t(i)] = nc.Domain().ParameterAt(double(i) / n);
        }
        std::vector<ON_3dPoint> q;
        for (double ti : t) q.push_back(morph(nc.PointAt(ti)));
        if (settle && q.size() > 4) {
            const bool closedQ = nc.IsClosed();
            const int passes = std::max(8, int(q.size()) / 4);
            for (int rnd = 0; rnd < 4; ++rnd) {
                for (int pass = 0; pass < passes; ++pass) {
                    std::vector<ON_3dPoint> sm = q;
                    const size_t m = q.size();
                    for (size_t i = 0; i < m; ++i) {
                        if (!closedQ && (i == 0 || i + 1 == m)) continue;
                        const size_t a = i == 0 ? m - 2 : i - 1, b = i + 1 == m ? 1 : i + 1;  // closed: first == last
                        sm[i] = 0.25 * q[a] + 0.5 * q[i] + 0.25 * q[b];
                    }
                    if (closedQ) sm.back() = sm.front();
                    q.swap(sm);
                }
                for (auto& x : q) x = (*settle)(x);
                if (closedQ) q.back() = q.front();
            }
        }
        auto fitted = std::make_unique<ON_NurbsCurve>(nc);
        if (!fitControlPoints(*fitted, t, q)) break;
        // the spans whose samples lie off the fit
        std::vector<double> bad;
        for (size_t k = 0; k < t.size(); ++k)
            if (fitted->PointAt(t[k]).DistanceTo(q[k]) > fitTol) {
                int span = ON_NurbsSpanIndex(nc.Order(), nc.CVCount(), nc.Knot(), t[k], 0, 0);
                const double a = nc.Knot(nc.Order() - 2 + span), b = nc.Knot(nc.Order() - 1 + span);
                const double mid = 0.5 * (a + b);
                if (b > a && (bad.empty() || std::abs(bad.back() - mid) > 1e-12)) bad.push_back(mid);
            }
        out = std::move(fitted);
        if (bad.empty() || nc.CVCount() + int(bad.size()) > most || nc.IsPeriodic()) break;
        for (double k : bad) nc.InsertKnot(k, 1);
    }
    if (!out) {
        // the fit failed (a curve the knots cannot hold): refitted afresh, evenly
        const int n = 200;
        std::vector<double> at(size_t(n) + 1);
        const double L = arcLength(nc, nc.Domain().Min(), nc.Domain().Max());
        for (int i = 0; i <= n; ++i) at[size_t(i)] = L * i / n;
        const std::vector<double> t = parametersAtLengths(nc, at);
        ON_3dPointArray arr;
        for (double ti : t) arr.Append(morph(nc.PointAt(ti)));
        if (c.IsClosed() && arr.Count() > 1) arr[arr.Count() - 1] = arr[0];
        ON_PolylineCurve poly(arr);
        double dev = 0;
        out = rebuildCurve(poly, std::clamp(nc.CVCount(), 4, most), std::max(3, nc.Degree()), false, dev, why);
        if (!out) return why = "the conformed curve could not be fitted", nullptr;
    }
    return out;
}

}  // namespace

std::shared_ptr<const ConformGuide> conformGuideOf(const std::shared_ptr<const ON_Geometry>& g)
{
    if (!g) return nullptr;
    static std::mutex mu;
    static std::map<const ON_Geometry*, std::pair<std::weak_ptr<const ON_Geometry>, std::shared_ptr<const ConformGuide>>> cache;
    {
        std::lock_guard<std::mutex> lock(mu);
        auto it = cache.find(g.get());
        if (it != cache.end() && !it->second.first.expired() && it->second.first.lock() == g) return it->second.second;
    }
    std::shared_ptr<const ConformGuide> made = makeGuide(*g);
    std::lock_guard<std::mutex> lock(mu);
    for (auto e = cache.begin(); e != cache.end();) e = e->second.first.expired() ? cache.erase(e) : std::next(e);
    if (made) cache[g.get()] = {g, made};
    return made;
}

ConformBinding conformBind(const ConformGuide& g, const ON_3dPoint& p, const ConformSettings& s)
{
    ConformBinding b;
    if (!g.tree) return b;
    int tri = -1;
    ON_3dPoint q = ON_3dPoint::UnsetPoint;
    if (s.alongDirection && s.direction.Length() > 0) {
        ON_3dVector d = s.direction;
        d.Unitize();
        double t = 0;
        if (g.tree->ray(p, d, t, &tri, true)) q = p + t * d;
        else tri = -1;
    }
    if (tri < 0) {
        const TriangleTree::Nearest n = g.tree->nearest(p);
        tri = n.triangle;
        q = n.point;
    }
    if (tri < 0 || tri >= int(g.triangles.size())) return b;
    const auto& T = g.triangles[size_t(tri)];
    b.triangle = tri;
    barycentric(q, g.points[size_t(T[0])], g.points[size_t(T[1])], g.points[size_t(T[2])], b.b0, b.b1, b.b2);
    ON_3dPoint at;
    ON_3dVector n;
    conformAt(g, b, at, n);
    b.height = (p - at) * n;
    return b;
}

void conformAt(const ConformGuide& g, const ConformBinding& b, ON_3dPoint& point, ON_3dVector& normal)
{
    const auto& T = g.triangles[size_t(b.triangle)];
    const ON_3dPoint& a = g.points[size_t(T[0])];
    const ON_3dPoint& c1 = g.points[size_t(T[1])];
    const ON_3dPoint& c2 = g.points[size_t(T[2])];
    point = ON_3dPoint(b.b0 * a.x + b.b1 * c1.x + b.b2 * c2.x, b.b0 * a.y + b.b1 * c1.y + b.b2 * c2.y, b.b0 * a.z + b.b1 * c1.z + b.b2 * c2.z);
    if (g.fromSubD) {
        // A SubD guide is its smooth limit surface: the flat triangle between three limit points bulged out to it (the
        // point projected onto each corner's tangent plane, mixed as the point is: exact at the corners, tangent to the
        // limit normals there), so a detail on it does not take the triangles' facets.
        const ON_3dVector* n3[3] = {&g.normals[size_t(T[0])], &g.normals[size_t(T[1])], &g.normals[size_t(T[2])]};
        const ON_3dPoint* p3[3] = {&a, &c1, &c2};
        const double w3[3] = {b.b0, b.b1, b.b2};
        ON_3dVector bulge(0, 0, 0);
        for (int i = 0; i < 3; ++i) bulge = bulge - w3[i] * (((point - *p3[i]) * *n3[i]) * *n3[i]);
        point = point + 0.75 * bulge;
    }
    normal = b.b0 * g.normals[size_t(T[0])] + b.b1 * g.normals[size_t(T[1])] + b.b2 * g.normals[size_t(T[2])];
    if (!normal.Unitize()) {
        normal = ON_CrossProduct(c1 - a, c2 - a);
        if (!normal.Unitize()) normal = ON_3dVector::ZAxis;
    }
}

std::unique_ptr<ON_Geometry> conformGeometry(const ON_Geometry& in, const ConformGuide& bound, const ConformGuide& shape, const ConformSettings& s,
                                             double tol, std::string& why, ConformStats* stats)
{
    if (!bound.tree || !shape.tree) return why = "the guide has no surface", nullptr;
    const bool follow = bound.sameTopology(shape);
    const auto border = s.falloff > 0 ? borderOf(in) : std::vector<std::pair<ON_3dPoint, ON_3dPoint>>{};
    ConformStats st;
    st.followed = follow;
    // Height=Relief: the detail's lowest point (over its points: a mesh's vertices, a SubD's limit points, a curve's
    // control points, else its box's corners) above the guide where it is bound.
    double reliefBase = 0;
    ConformSettings sb = s;  // how points are bound (Relief: along the normal where the detail's centre sits)
    // Relief: the detail is draped over the guide as it stands along the normal n0 under its centre c: each point is
    // bound where the line through it along n0 meets the guide (so the whole detail lands on the side its centre faces),
    // and keeps its own height along n0 above the detail's lowest point.
    ON_3dPoint reliefC = ON_3dPoint::Origin;
    ON_3dVector reliefN = ON_3dVector::ZAxis;
    if (s.relief) {
        const ON_3dPoint c = in.BoundingBox().Center();
        reliefC = c;
        if (const ConformBinding bc = conformBind(bound, c, s); bc.triangle >= 0) {
            ON_3dPoint foot;
            ON_3dVector n;
            conformAt(bound, bc, foot, n);
            sb.alongDirection = true;
            sb.direction = n;
            reliefN = n;
        }
    }
    if (s.relief) {
        std::vector<ON_3dPoint> pts;
        if (const auto* m = ON_Mesh::Cast(&in))
            for (int i = 0; i < m->VertexCount(); ++i) pts.push_back(ON_3dPoint(m->m_V[i]));
        else if (const auto* sd = ON_SubD::Cast(&in)) {
            ON_SubDVertexIterator it(*sd);
            for (const ON_SubDVertex* v = it.FirstVertex(); v; v = it.NextVertex()) pts.push_back(v->SurfacePoint());
        } else if (const auto* c = ON_Curve::Cast(&in)) {
            ON_NurbsCurve nc;
            if (c->GetNurbForm(nc))
                for (int i = 0; i < nc.CVCount(); ++i) {
                    ON_3dPoint q;
                    nc.GetCV(i, q);
                    pts.push_back(q);
                }
        }
        if (pts.empty()) {
            const ON_BoundingBox bb = in.BoundingBox();
            for (int i = 0; i < 8; ++i) pts.push_back(bb.Corner(i & 1, (i >> 1) & 1, (i >> 2) & 1));
        }
        reliefBase = 1e300;
        for (const auto& q : pts)
            reliefBase = std::min(reliefBase, (q - reliefC) * reliefN);
        if (reliefBase > 1e299) reliefBase = 0;
    }
    const Morph morph = [&](const ON_3dPoint& p) -> ON_3dPoint {
        const ConformBinding b = conformBind(bound, p, sb);
        if (b.triangle < 0) return p;
        ON_3dPoint q;
        ON_3dVector n;
        if (follow) {
            conformAt(shape, b, q, n);
        } else {
            const ConformBinding b2 = conformBind(shape, p, sb);
            if (b2.triangle < 0) return p;
            conformAt(shape, b2, q, n);
        }
        const double own = s.relief ? (p - reliefC) * reliefN - reliefBase : 0.0;  // Relief: its own height along n0
        const double height = (s.keepHeight ? b.height : own) + s.offset;
        const ON_3dPoint target = q + height * n;
        double w = std::clamp(s.amount, 0.0, 1.0);
        if (s.reach > 0) w *= 1.0 - smoothstep((std::abs(s.relief ? b.height - own : b.height) - s.reach) / s.reach);
        if (s.falloff > 0 && !border.empty()) w *= smoothstep(distanceToSegments(p, border) / s.falloff);
        if (w <= 0) return p;
        const ON_3dPoint r = p + w * (target - p);
        ++st.points;
        st.maxMove = std::max(st.maxMove, r.DistanceTo(p));
        return r;
    };

    std::unique_ptr<ON_Geometry> out;
    if (const auto* sd = ON_SubD::Cast(&in); sd && s.limitSurface) {
        // The smooth surface on the guide: each control point's limit point goes where the morph takes it, the control
        // points corrected a few rounds until the limit points are there.
        const auto vs = verticesSorted(*sd);
        std::vector<ON_3dPoint> cp, want;
        for (const ON_SubDVertex* v : vs) {
            cp.push_back(v->ControlNetPoint());
            want.push_back(morph(v->SurfacePoint()));
        }
        std::vector<ON_3dPoint> now = cp;
        for (size_t i = 0; i < vs.size(); ++i) now[i] = cp[i] + (want[i] - vs[i]->SurfacePoint());
        std::unique_ptr<ON_SubD> cur = subdWithControlPoints(*sd, now);
        const double stop = std::max(tol, 1e-4 * bound.diagonal);
        for (int round = 0; cur && round < 6; ++round) {
            const auto cv = verticesSorted(*cur);
            if (cv.size() != now.size()) break;
            double worst = 0;
            for (size_t i = 0; i < cv.size(); ++i) {
                const ON_3dVector d = want[i] - cv[i]->SurfacePoint();
                worst = std::max(worst, d.Length());
                now[i] = now[i] + 0.9 * d;
            }
            if (worst <= stop) break;
            cur = subdWithControlPoints(*sd, now);
        }
        if (!cur) return why = "this SubD cannot be conformed", nullptr;
        out = std::move(cur);
    } else if (const auto* crv = ON_Curve::Cast(&in)) {
        // a plain conform (to the nearest place on the guide, at the offset, all the way): the samples may be evened and
        // put back on it (along a direction the curve keeps its outline seen along it exactly, so it is left as it lands)
        const bool plain = !s.alongDirection && !s.keepHeight && !s.relief && s.amount >= 1 && s.falloff <= 0 && s.reach <= 0;
        const Morph settle = [&](const ON_3dPoint& p) -> ON_3dPoint {
            ConformSettings ns;
            const ConformBinding b = conformBind(shape, p, ns);
            if (b.triangle < 0) return p;
            ON_3dPoint q;
            ON_3dVector n;
            conformAt(shape, b, q, n);
            return q + s.offset * n;
        };
        out = conformCurve(*crv, morph, plain ? &settle : nullptr, bound.diagonal, tol, why);
        if (!out) return nullptr;
    } else {
        // Surfaces get points where they need them to follow the guide; a coarse tolerance keeps them from
        // chasing the guide's tessellation.
        const double dtol = ON_Curve::Cast(&in) || ON_Brep::Cast(&in) || ON_Surface::Cast(&in) ? std::max(tol, 5e-4 * bound.diagonal) : tol;
        Deformed d = deform(in, morph, dtol);
        if (!d.geometry) return why = d.why.empty() ? "could not be conformed" : d.why, nullptr;
        out = std::move(d.geometry);
    }
    if (stats) *stats = st;
    return out;
}

void conformAfterReplace(Document& doc, ObjectId id)
{
    static thread_local int depth = 0;  // a guide conformed to its own detail would go round
    if (depth > 3) return;
    const Object* o = doc.find(id);
    if (!o || !o->geometry || ON_UuidIsNil(o->uuid)) return;
    char buf[64];
    ON_UuidToString(o->uuid, buf);
    std::string u = buf;
    std::transform(u.begin(), u.end(), u.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    const std::shared_ptr<const ON_Geometry> shape = o->geometry;
    std::vector<std::pair<ObjectId, std::vector<size_t>>> users;
    for (const Object& t : doc.objects()) {
        if (!t.modifiers || t.id == id) continue;
        std::vector<size_t> idx;
        for (size_t i = 0; i < t.modifiers->layers.size(); ++i) {
            const Modifier& m = t.modifiers->layers[i];
            if (m.kind != ModKind::Conform || !m.param("Guide")) continue;
            std::string p = m.param("Guide")->text;
            std::transform(p.begin(), p.end(), p.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            if (p == u && m.param("Shape")->geometry != shape) idx.push_back(i);
        }
        if (!idx.empty()) users.emplace_back(t.id, idx);
    }
    ++depth;
    for (const auto& [target, idx] : users) {
        const Object* t = doc.find(target);
        if (!t || !t->modifiers) continue;
        auto n = editedCopy(*t->modifiers, idx.front());
        for (size_t i : idx) n->layers[i].param("Shape")->geometry = shape;
        applyStack(doc, target, n);
    }
    --depth;
}

}  // namespace dn

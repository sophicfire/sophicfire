// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 59B (docs/commands/batch59_curved_architecture.md "59B"): the quality guard, the fitting, FlowLoft, FlowRibbon and
// RuledSrf (see FlowForms.h). The shells and the blob are in FlowShells.cpp, the panels in FlowPanels.cpp.
#include "core/FlowForms.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstdlib>
#include <functional>
#include <map>
#include <numeric>
#include <unordered_map>

#include "core/MoreIntersect.h"
#include "core/SubD.h"
#include "core/SurfaceTools.h"

namespace dn::flow {

namespace {

std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.4g", v);
    return b;
}
std::string pt(const ON_3dPoint& p)
{
    char b[96];
    std::snprintf(b, sizeof b, "%.5g,%.5g,%.5g", p.x, p.y, p.z);
    return b;
}

// Solves A x = b (n x n, three right-hand sides) by elimination with partial pivoting. False when singular.
bool solveDense(std::vector<double> A, std::vector<ON_3dVector>& b, int n)
{
    for (int c = 0; c < n; ++c) {
        int piv = c;
        for (int r = c + 1; r < n; ++r)
            if (std::fabs(A[size_t(r * n + c)]) > std::fabs(A[size_t(piv * n + c)])) piv = r;
        if (std::fabs(A[size_t(piv * n + c)]) < 1e-14) return false;
        if (piv != c) {
            for (int k = 0; k < n; ++k) std::swap(A[size_t(c * n + k)], A[size_t(piv * n + k)]);
            std::swap(b[size_t(c)], b[size_t(piv)]);
        }
        for (int r = c + 1; r < n; ++r) {
            const double f = A[size_t(r * n + c)] / A[size_t(c * n + c)];
            if (f == 0) continue;
            for (int k = c; k < n; ++k) A[size_t(r * n + k)] -= f * A[size_t(c * n + k)];
            b[size_t(r)] -= f * b[size_t(c)];
        }
    }
    for (int r = n - 1; r >= 0; --r) {
        ON_3dVector s = b[size_t(r)];
        for (int k = r + 1; k < n; ++k) s -= A[size_t(r * n + k)] * b[size_t(k)];
        b[size_t(r)] = s / A[size_t(r * n + r)];
    }
    return true;
}

// The non-zero basis values at t: (cv index, value).
std::vector<std::pair<int, double>> basisAt(int order, int cvCount, const double* knot, double t)
{
    const int span = ON_NurbsSpanIndex(order, cvCount, knot, t, 0, 0);
    double B[64] = {0};  // order x order scratch
    ON_EvaluateNurbsBasis(order, knot + span, t, B);
    std::vector<std::pair<int, double>> out;
    for (int m = 0; m < order; ++m) out.emplace_back(span + m, B[m]);
    return out;
}

ON_BoundingBox boxOf(const std::vector<ON_3dPoint>& pts)
{
    ON_BoundingBox b;
    for (const ON_3dPoint& p : pts) b.Set(p, true);
    return b;
}

// ---- self-intersection of a triangle soup
bool segmentCrossesTriangle(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint* t, double eps, ON_3dPoint& at)
{
    const ON_3dVector e1 = t[1] - t[0], e2 = t[2] - t[0], d = b - a;
    const ON_3dVector p = ON_CrossProduct(d, e2);
    const double det = e1 * p;
    // Nearly parallel (neighbouring triangles of a flat strip lie almost in one plane): no crossing read.
    if (std::fabs(det) < 1e-6 * d.Length() * e1.Length() * e2.Length()) return false;
    const ON_3dVector s = a - t[0];
    const double u = (s * p) / det;
    if (u < -1e-9 || u > 1 + 1e-9) return false;  // on its edge counts: grids of the same rows cross on edges
    const ON_3dVector q = ON_CrossProduct(s, e1);
    const double v = (d * q) / det;
    if (v < -1e-9 || u + v > 1 + 1e-9) return false;
    const double w = (e2 * q) / det;
    if (w <= eps || w >= 1 - eps) return false;
    at = a + w * d;
    return true;
}

// `face`: each triangle's face (crossings between two faces near an edge they share are the meshes' chords meeting, not
// the surface crossing itself: `nearEdge` says so).
std::vector<ON_3dPoint> selfCrossings(const std::vector<std::array<ON_3dPoint, 3>>& tris, double size, int most, const std::vector<int>& face = {},
                                      const std::function<bool(const ON_3dPoint&)>& nearEdge = {},
                                      const std::function<bool(size_t, size_t)>& neighbours = {})
{
    std::vector<ON_3dPoint> out;
    if (tris.size() < 2) return out;
    double mean = 0;
    for (const auto& t : tris) mean += (t[0].DistanceTo(t[1]) + t[1].DistanceTo(t[2]) + t[2].DistanceTo(t[0])) / 3;
    mean /= double(tris.size());
    const double cell = std::max(mean * 1.5, size * 1e-4);
    ON_BoundingBox all;
    for (const auto& t : tris)
        for (const auto& p : t) all.Set(p, true);
    auto key = [&](int i, int j, int k) { return (long long)(i) * 73856093LL ^ (long long)(j) * 19349663LL ^ (long long)(k) * 83492791LL; };
    std::unordered_map<long long, std::vector<int>> grid;
    std::vector<std::array<int, 6>> cells(tris.size());
    for (size_t n = 0; n < tris.size(); ++n) {
        ON_BoundingBox b;
        for (const auto& p : tris[n]) b.Set(p, true);
        std::array<int, 6> c{};
        for (int a = 0; a < 3; ++a) {
            c[size_t(a)] = int(std::floor((b.m_min[a] - all.m_min[a]) / cell));
            c[size_t(a + 3)] = int(std::floor((b.m_max[a] - all.m_min[a]) / cell));
        }
        cells[n] = c;
        for (int i = c[0]; i <= c[3]; ++i)
            for (int j = c[1]; j <= c[4]; ++j)
                for (int k = c[2]; k <= c[5]; ++k) grid[key(i, j, k)].push_back(int(n));
    }
    const double share = size * 1e-7 + 1e-12;
    std::vector<int> seen(tris.size(), -1);
    for (size_t n = 0; n < tris.size() && int(out.size()) < most; ++n) {
        const auto& c = cells[n];
        for (int i = c[0]; i <= c[3]; ++i)
            for (int j = c[1]; j <= c[4]; ++j)
                for (int k = c[2]; k <= c[5]; ++k) {
                    const auto it = grid.find(key(i, j, k));
                    if (it == grid.end()) continue;
                    for (int m : it->second) {
                        if (m <= int(n) || seen[size_t(m)] == int(n)) continue;
                        seen[size_t(m)] = int(n);
                        const auto& A = tris[n];
                        const auto& B = tris[size_t(m)];
                        bool touch = false;  // sharing a point (neighbours, seams): not a crossing
                        for (const auto& p : A)
                            for (const auto& q : B)
                                if (p.DistanceTo(q) <= share) touch = true;
                        if (touch || (neighbours && neighbours(n, size_t(m)))) continue;
                        ON_3dPoint at;
                        bool hit = false;
                        for (int e = 0; e < 3 && !hit; ++e) hit = segmentCrossesTriangle(A[size_t(e)], A[size_t((e + 1) % 3)], B.data(), 1e-6, at);
                        for (int e = 0; e < 3 && !hit; ++e) hit = segmentCrossesTriangle(B[size_t(e)], B[size_t((e + 1) % 3)], A.data(), 1e-6, at);
                        if (!hit) continue;
                        if (!face.empty() && face[n] != face[size_t(m)] && nearEdge && nearEdge(at)) continue;
                        bool near = false;
                        for (const ON_3dPoint& o : out) near = near || o.DistanceTo(at) < size * 0.05;
                        if (!near) out.push_back(at);
                        if (int(out.size()) >= most) return out;
                    }
                }
    }
    return out;
}

std::vector<std::array<ON_3dPoint, 3>> trianglesOf(const ON_Mesh& m)
{
    std::vector<std::array<ON_3dPoint, 3>> t;
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        const ON_3dPoint a = m.Vertex(F.vi[0]), b = m.Vertex(F.vi[1]), c = m.Vertex(F.vi[2]), d = m.Vertex(F.vi[3]);
        if (a.DistanceTo(b) > 0 && b.DistanceTo(c) > 0 && a.DistanceTo(c) > 0) t.push_back({a, b, c});
        if (F.IsQuad() && a.DistanceTo(c) > 0 && c.DistanceTo(d) > 0 && a.DistanceTo(d) > 0) t.push_back({a, c, d});
    }
    return t;
}

int knotContinuity(const ON_NurbsSurface& s, int dir, int* weakKnots)
{
    const int order = s.Order(dir), cvs = s.CVCount(dir);
    const double* k = s.Knot(dir);
    const int count = order + cvs - 2;
    int least = order - 2 >= 2 ? 2 : order - 2;  // a degree-1 surface is C0 inside its spans' joints
    if (cvs == order) return 2;                  // one span: smooth inside
    // Interior knots: from index order-1 to count-order.
    for (int i = order - 1; i <= count - order;) {
        int j = i;
        while (j + 1 <= count - order && k[j + 1] == k[i]) ++j;
        const int mult = j - i + 1;
        const int c = order - 1 - mult;
        if (c < 2 && weakKnots) ++*weakKnots;
        least = std::min(least, c);
        i = j + 1;
    }
    return std::max(-1, std::min(2, least));
}

// The parameter of the curve's point nearest p: the best of 400 samples, then narrowed by thirds.
double nearestParam(const ON_Curve& c, const ON_3dPoint& p)
{
    const ON_Interval d = c.Domain();
    const int n = 400;
    int best = 0;
    double bd = 1e300;
    for (int i = 0; i <= n; ++i) {
        const double dd = c.PointAt(d.ParameterAt(double(i) / n)).DistanceTo(p);
        if (dd < bd) bd = dd, best = i;
    }
    double lo = d.ParameterAt(double(std::max(0, best - 1)) / n), hi = d.ParameterAt(double(std::min(n, best + 1)) / n);
    for (int it = 0; it < 40; ++it) {
        const double a = lo + (hi - lo) / 3, b = hi - (hi - lo) / 3;
        if (c.PointAt(a).DistanceTo(p) < c.PointAt(b).DistanceTo(p)) hi = b;
        else lo = a;
    }
    return 0.5 * (lo + hi);
}

}  // namespace

// ------------------------------------------------------------------------------------------------- quality
std::string Quality::text() const
{
    std::string s = std::to_string(faces) + (faces == 1 ? " face, " : " faces, ");
    s += continuityText + ", ";
    s += selfIntersects ? "crosses itself (" + std::to_string(crossings.size()) + " places, first near " + pt(crossings.front()) + "), "
                        : std::string("no self-intersection, ");
    if (flat) s += "flat";
    else s += "smallest radius " + num(minRadius) + " at " + pt(minAt) + " (limit " + num(radiusLimit) + ")";
    if (!sharp.empty()) s += ", " + std::to_string(sharp.size()) + " places tighter than the limit marked";
    s += problems.empty() ? ": fine." : ": not handed over as it is: " + [&] {
        std::string p;
        for (const std::string& q : problems) p += (p.empty() ? "" : "; ") + q;
        return p;
    }() + ".";
    return s;
}

Quality checkQuality(const ON_Geometry& g, const QualityOptions& o, double tol)
{
    Quality q;
    std::unique_ptr<ON_Brep> owned;
    const ON_Brep* b = ON_Brep::Cast(&g);
    if (const auto* x = ON_Extrusion::Cast(&g)) owned.reset(x->BrepForm()), b = owned.get();
    if (const auto* s = ON_Surface::Cast(&g)) {
        owned = std::make_unique<ON_Brep>();
        ON_Surface* copy = static_cast<ON_Surface*>(s->Duplicate());
        owned->Create(copy);
        b = owned.get();
    }
    if (const auto* sd = ON_SubD::Cast(&g)) {
        owned = subdToBrep(*sd, tol);
        b = owned.get();
        int extra = 0;
        ON_SubDVertexIterator vit(*sd);
        for (const ON_SubDVertex* v = vit.FirstVertex(); v; v = vit.NextVertex())
            if (!v->IsCreaseOrCorner() && !v->IsDart() && v->EdgeCount() != 4) ++extra;
        q.extraordinary = extra;
    }
    if (!b || b->m_F.Count() == 0) {
        q.problems.push_back("not a surface");
        return q;
    }
    const ON_BoundingBox box = b->BoundingBox();
    q.size = box.Diagonal().Length();
    q.faces = q.extraordinary >= 0 ? 1 : b->m_F.Count();
    q.radiusLimit = o.minRadius > 0 ? o.minRadius : 0.005 * q.size;
    // Continuity inside the faces.
    int least = 2, weak = 0;
    bool cubic = true;
    for (int f = 0; f < b->m_F.Count() && q.extraordinary < 0; ++f) {
        ON_NurbsSurface ns;
        if (!b->m_F[f].SurfaceOf() || !b->m_F[f].SurfaceOf()->GetNurbForm(ns)) continue;
        const bool planar = b->m_F[f].SurfaceOf()->IsPlanar(nullptr, tol);
        if (planar) continue;
        cubic = cubic && ns.Degree(0) >= 3 && ns.Degree(1) >= 3;
        for (int d = 0; d < 2; ++d) {
            // A straight direction (degree 1 with two points: a ruled surface across) is smooth that way.
            if (ns.Degree(d) == 1 && ns.CVCount(d) == 2) continue;
            least = std::min(least, knotContinuity(ns, d, &weak));
        }
    }
    q.continuity = least;
    if (q.extraordinary >= 0) {
        q.continuity = q.extraordinary > 0 ? 1 : 2;
        q.continuityText = q.extraordinary > 0 ? "G2 except G1 at " + std::to_string(q.extraordinary) + " extraordinary points (SubD)" : "G2 (SubD, no extraordinary points)";
    } else if (least >= 2) {
        q.continuityText = cubic ? "G2 (C2 cubic inside the face" + std::string(q.faces > 1 ? "s" : "") + ")" : "G2 inside the faces";
    } else if (least == 1) {
        q.continuityText = "G1 only at " + std::to_string(weak) + " knots (the curvature may jump there)";
    } else {
        q.continuityText = "G0: a kink at " + std::to_string(weak) + " knots";
        q.problems.push_back("a kink inside a face (C0 knots)");
    }
    if (o.singleFace && q.faces > 1) q.problems.push_back(std::to_string(q.faces) + " faces, not one");
    // Self-intersection on the render-like mesh (trims respected).
    {
        // Each face meshed on its own (the triangle knows its face); the brep's edges sampled to tell chords meeting at
        // a shared edge from a real crossing.
        const double meshTol = std::max(tol, q.size * 0.002);
        // An untrimmed face is cut in a grid of its own (each triangle knows its cell, so neighbours are told apart even
        // where a mesher's long thin triangles overlap a little); a trimmed one is meshed.
        std::vector<std::array<ON_3dPoint, 3>> tris;
        std::vector<int> faceOf;
        struct Cell {
            int i = -1, j = -1, nu = 0, nv = 0;
            bool wu = false, wv = false;
        };
        std::vector<Cell> cellOf;
        for (int f = 0; f < b->m_F.Count(); ++f) {
            const ON_Surface* s = b->m_F[f].SurfaceOf();
            if (s && b->FaceIsSurface(f) && !s->IsPlanar(nullptr, tol)) {
                const ON_Interval du = s->Domain(0), dv = s->Domain(1);
                double lu = 0, lv = 0;
                for (int k = 1; k <= 16; ++k) {
                    lu += s->PointAt(du.ParameterAt(k / 16.0), dv.Mid()).DistanceTo(s->PointAt(du.ParameterAt((k - 1) / 16.0), dv.Mid()));
                    lv += s->PointAt(du.Mid(), dv.ParameterAt(k / 16.0)).DistanceTo(s->PointAt(du.Mid(), dv.ParameterAt((k - 1) / 16.0)));
                }
                // Card 59D: no finer than a 240th of the whole (a polysurface of many small faces, a SubD's NURBS form,
                // was cut into millions of triangles and took minutes).
                const double cell = std::max(std::max({lu, lv, 1e-12}) / 96, q.size / 240);
                const int nu = std::clamp(int(lu / cell), 4, 160), nv = std::clamp(int(lv / cell), 4, 160);
                std::vector<ON_3dPoint> P(static_cast<size_t>((nu + 1) * (nv + 1)));
                for (int i = 0; i <= nu; ++i)
                    for (int j = 0; j <= nv; ++j) P[size_t(i * (nv + 1) + j)] = s->PointAt(du.ParameterAt(double(i) / nu), dv.ParameterAt(double(j) / nv));
                const bool wu = s->IsClosed(0), wv = s->IsClosed(1);
                for (int i = 0; i < nu; ++i)
                    for (int j = 0; j < nv; ++j) {
                        const ON_3dPoint a = P[size_t(i * (nv + 1) + j)], bq = P[size_t((i + 1) * (nv + 1) + j)], c = P[size_t((i + 1) * (nv + 1) + j + 1)],
                                         d = P[size_t(i * (nv + 1) + j + 1)];
                        for (const auto& t : {std::array<ON_3dPoint, 3>{a, bq, c}, std::array<ON_3dPoint, 3>{a, c, d}}) {
                            if (t[0].DistanceTo(t[1]) <= 0 || t[1].DistanceTo(t[2]) <= 0 || t[0].DistanceTo(t[2]) <= 0) continue;
                            tris.push_back(t), faceOf.push_back(f), cellOf.push_back({i, j, nu, nv, wu, wv});
                        }
                    }
                continue;
            }
            std::unique_ptr<ON_Brep> one(b->DuplicateFace(f, false));
            if (!one) continue;
            if (const auto mesh = meshOfBrep(*one, meshTol))
                for (const auto& t : trianglesOf(*mesh)) tris.push_back(t), faceOf.push_back(f), cellOf.push_back({});
        }
        const auto neighbours = [&](size_t x, size_t y) {
            if (faceOf[x] != faceOf[y]) return false;
            const Cell& a = cellOf[x];
            const Cell& c = cellOf[y];
            if (a.i < 0 || c.i < 0) return false;
            auto close = [](int p, int q, int n, bool wrap) {
                int d = std::abs(p - q);
                if (wrap) d = std::min(d, n - d);
                return d <= 1;
            };
            return close(a.i, c.i, a.nu, a.wu) && close(a.j, c.j, a.nv, a.wv);
        };
        std::vector<ON_3dPoint> edgePts;
        double spacing = 0;
        for (int e = 0; e < b->m_E.Count(); ++e) {
            const ON_BrepEdge& E = b->m_E[e];
            const ON_Interval d = E.Domain();
            const int n = 96;
            ON_3dPoint prev = E.PointAt(d.Min());
            for (int i = 0; i <= n; ++i) {
                const ON_3dPoint p = E.PointAt(d.ParameterAt(double(i) / n));
                spacing = std::max(spacing, p.DistanceTo(prev));
                prev = p;
                edgePts.push_back(p);
            }
        }
        const double reach = std::max(4 * meshTol, spacing) + q.size * 0.002;
        // Card 59D: the edge points in cells of the reach (a scan of every point for every candidate was the slow part).
        std::unordered_map<long long, std::vector<int>> edgeGrid;
        auto edgeKey = [&](long long i, long long j, long long k) { return i * 73856093LL ^ j * 19349663LL ^ k * 83492791LL; };
        auto cellOfPt = [&](const ON_3dPoint& p, int a) { return (long long)std::floor((p[a] - box.m_min[a]) / reach); };
        for (size_t k = 0; k < edgePts.size(); ++k) edgeGrid[edgeKey(cellOfPt(edgePts[k], 0), cellOfPt(edgePts[k], 1), cellOfPt(edgePts[k], 2))].push_back(int(k));
        const auto nearEdge = [&](const ON_3dPoint& p) {
            const long long ci = cellOfPt(p, 0), cj = cellOfPt(p, 1), ck = cellOfPt(p, 2);
            for (long long i = ci - 1; i <= ci + 1; ++i)
                for (long long j = cj - 1; j <= cj + 1; ++j)
                    for (long long k = ck - 1; k <= ck + 1; ++k) {
                        auto it = edgeGrid.find(edgeKey(i, j, k));
                        if (it == edgeGrid.end()) continue;
                        for (int e : it->second)
                            if (edgePts[size_t(e)].DistanceTo(p) < reach) return true;
                    }
            return false;
        };
        q.crossings = selfCrossings(tris, q.size, 6, faceOf, nearEdge, neighbours);
        q.selfIntersects = !q.crossings.empty();
        if (q.selfIntersects) q.problems.push_back("it crosses itself near " + pt(q.crossings.front()));
    }
    // Curvature at the samples.
    std::vector<std::pair<double, ON_3dPoint>> tight;
    double minR = 1e300;
    // Card 59D2: concave places seen from outside (outward taken as away from the middle of the box).
    const ON_3dPoint middle = box.Center();
    double areaAll = 0, areaConcave = 0;
    std::vector<std::pair<double, ON_3dPoint>> concave;
    for (int f = 0; f < b->m_F.Count(); ++f) {
        const ON_Surface* s = b->m_F[f].SurfaceOf();
        if (!s || s->IsPlanar(nullptr, tol)) continue;
        const ON_Interval du = s->Domain(0), dv = s->Domain(1);
        ON_BoundingBox fb = b->m_F[f].BoundingBox();
        const int n = o.samples > 0 ? o.samples : std::clamp(int(24 * std::sqrt(std::max(0.05, fb.Diagonal().Length() / std::max(1e-12, q.size)))) + 16, 24, 64);
        for (int i = 0; i <= n; ++i)
            for (int j = 0; j <= n; ++j) {
                const double u = du.ParameterAt((i + 0.0) / n), v = dv.ParameterAt((j + 0.0) / n);
                ON_3dPoint P;
                ON_3dVector Du, Dv, Duu, Duv, Dvv, N, K1, K2;
                if (!s->Ev2Der(u, v, P, Du, Dv, Duu, Duv, Dvv)) continue;
                if (!ON_EvNormal(0, Du, Dv, Duu, Duv, Dvv, N)) continue;
                double gauss, mean, k1, k2;
                if (!ON_EvPrincipalCurvatures(Du, Dv, Duu, Duv, Dvv, N, &gauss, &mean, &k1, &k2, K1, K2)) continue;
                // (The lowest eighth left out: a mass may flare into the ground at its foot.)
                if (o.fairness && P.z > box.m_min.z + 0.125 * (box.m_max.z - box.m_min.z)) {
                    const double dA = ON_CrossProduct(Du, Dv).Length();
                    const double sgn = N * (P - middle) >= 0 ? 1 : -1;  // k < 0 bends away from the outward normal: convex
                    const double kc = std::max(sgn * k1, sgn * k2);  // > 0: bends inward that way (concave)
                    areaAll += dA;
                    if (kc * q.size > 2) areaConcave += dA, concave.emplace_back(kc, P);
                }
                const double k = std::max(std::fabs(k1), std::fabs(k2));
                if (!(k > 1e-12)) continue;
                const double r = 1 / k;
                if (r < minR) minR = r, q.minAt = P;
                if (r < q.radiusLimit) tight.emplace_back(r, P);
            }
    }
    if (minR == 1e300) q.flat = true;
    else q.minRadius = minR;
    std::sort(tight.begin(), tight.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
    for (const auto& [r, p] : tight) {
        bool near = false;
        for (const ON_3dPoint& s : q.sharp) near = near || s.DistanceTo(p) < q.size * 0.08;
        if (!near) q.sharp.push_back(p);
        if (int(q.sharp.size()) >= o.maxMarks) break;
    }
    if (o.fairness && areaAll > 0) {
        q.concave = areaConcave / areaAll;
        std::sort(concave.begin(), concave.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
        for (const auto& [k, p] : concave) {
            bool near = false;
            for (const ON_3dPoint& s : q.dents) near = near || s.DistanceTo(p) < q.size * 0.1;
            if (!near) q.dents.push_back(p);
            if (int(q.dents.size()) >= o.maxMarks) break;
        }
        if (q.concave > 0.01)
            q.problems.push_back("not fair: dented or pinched over " + num(100 * q.concave) + " % of it (worst near " + pt(q.dents.front()) + ")");
    }
    return q;
}

// ------------------------------------------------------------------------------------------------- fitting
std::vector<ON_3dPoint> evenPoints(const ON_Curve& c, int n, bool closed)
{
    const int dense = 2000;
    const ON_Interval d = c.Domain();
    std::vector<ON_3dPoint> P(dense + 1);
    std::vector<double> L(dense + 1, 0);
    for (int i = 0; i <= dense; ++i) {
        P[size_t(i)] = c.PointAt(d.ParameterAt(double(i) / dense));
        if (i) L[size_t(i)] = L[size_t(i - 1)] + P[size_t(i)].DistanceTo(P[size_t(i - 1)]);
    }
    const double total = L.back();
    std::vector<ON_3dPoint> out;
    const int count = closed ? n : n;
    for (int k = 0; k < count; ++k) {
        const double s = total * (closed ? double(k) / n : double(k) / std::max(1, n - 1));
        const auto it = std::lower_bound(L.begin(), L.end(), s);
        size_t i = size_t(std::max<long>(1, long(it - L.begin())));
        if (i > size_t(dense)) i = size_t(dense);
        const double seg = L[i] - L[i - 1];
        const double f = seg > 0 ? (s - L[i - 1]) / seg : 0;
        const double t = d.ParameterAt((double(i - 1) + f) / dense);
        out.push_back(c.PointAt(t));
    }
    return out;
}

double maxDistance(const ON_Curve& c, const std::vector<ON_3dPoint>& pts)
{
    double worst = 0;
    for (const ON_3dPoint& p : pts) {
        worst = std::max(worst, p.DistanceTo(c.PointAt(nearestParam(c, p))));
    }
    return worst;
}

std::unique_ptr<ON_NurbsCurve> fitUniformCubic(const std::vector<ON_3dPoint>& pts, const std::vector<double>& params, int cvs, bool closed)
{
    const int order = 4;
    if (cvs < (closed ? 4 : 4) || pts.size() != params.size() || int(pts.size()) < cvs) return nullptr;
    auto c = std::make_unique<ON_NurbsCurve>(3, false, order, closed ? cvs + 3 : cvs);
    if (closed) ON_MakePeriodicUniformKnotVector(order, cvs + 3, c->m_knot, 1.0);
    else ON_MakeClampedUniformKnotVector(order, cvs, c->m_knot, 1.0);
    const int total = c->CVCount();
    const ON_Interval dom = c->Domain();
    const int n = cvs;  // unknowns (closed: the distinct points)
    std::vector<double> A(static_cast<size_t>(n * n), 0);
    std::vector<ON_3dVector> rhs(static_cast<size_t>(n), ON_3dVector::ZeroVector);
    for (size_t k = 0; k < pts.size(); ++k) {
        double t = dom.ParameterAt(std::clamp(params[k], 0.0, closed ? 1.0 - 1e-12 : 1.0));
        auto row = basisAt(order, total, c->m_knot, t);
        for (auto& [i, v] : row) i = closed ? i % n : i;
        for (const auto& [i, vi] : row) {
            for (const auto& [j, vj] : row) A[size_t(i * n + j)] += vi * vj;
            rhs[size_t(i)] += vi * ON_3dVector(pts[k]);
        }
    }
    if (!closed) {
        // Hold the ends: rows 0 and n-1 become identities.
        for (int e : {0, n - 1}) {
            for (int j = 0; j < n; ++j) A[size_t(e * n + j)] = 0;
            A[size_t(e * n + e)] = 1;
            rhs[size_t(e)] = ON_3dVector(e == 0 ? pts.front() : pts.back());
        }
    }
    // Fairing: the control polygon's second differences kept small (a sharp corner in a section is rounded off a little
    // instead of ringing along the curve: wavy zebra stripes). Weighted to the samples a control point has.
    const double fair = 0.003 * double(pts.size()) / n;
    for (int i = 0; i < n; ++i) {
        if (!closed && (i == 0 || i + 1 >= n)) continue;
        const int a = closed ? (i + n - 1) % n : i - 1, c = closed ? (i + 1) % n : i + 1;
        // d = P[a] - 2 P[i] + P[c]; fair * d^T d adds to the rows of a, i, c.
        const int idx[3] = {a, i, c};
        const double w[3] = {1, -2, 1};
        for (int r = 0; r < 3; ++r) {
            if (!closed && (idx[r] == 0 || idx[r] == n - 1)) continue;  // held ends
            for (int k = 0; k < 3; ++k) A[size_t(idx[r] * n + idx[k])] += fair * w[r] * w[k];
        }
    }
    for (int i = 0; i < n; ++i) A[size_t(i * n + i)] += 1e-10;
    if (!solveDense(A, rhs, n)) return nullptr;
    for (int i = 0; i < total; ++i) c->SetCV(i, ON_3dPoint(rhs[size_t(closed ? i % n : i)]));
    return c->IsValid() ? std::move(c) : nullptr;
}

std::unique_ptr<ON_NurbsCurve> interpolateCubic(const std::vector<ON_3dPoint>& pts, const std::vector<double>& params)
{
    const int K = int(pts.size());
    if (K < 2 || int(params.size()) != K) return nullptr;
    for (int i = 1; i < K; ++i)
        if (!(params[size_t(i)] > params[size_t(i - 1)])) return nullptr;
    const int n = K + 2, order = 4;
    auto c = std::make_unique<ON_NurbsCurve>(3, false, order, n);
    int k = 0;
    for (int r = 0; r < 3; ++r) c->m_knot[k++] = params.front();
    for (int i = 1; i + 1 < K; ++i) c->m_knot[k++] = params[size_t(i)];
    for (int r = 0; r < 3; ++r) c->m_knot[k++] = params.back();
    std::vector<double> A(static_cast<size_t>(n * n), 0);
    std::vector<ON_3dVector> rhs(static_cast<size_t>(n), ON_3dVector::ZeroVector);
    // Rows 0..K-1: through the points; K, K+1: no curvature at the ends.
    for (int i = 0; i < K; ++i) {
        for (const auto& [j, v] : basisAt(order, n, c->m_knot, params[size_t(i)])) A[size_t(i * n + j)] = v;
        rhs[size_t(i)] = ON_3dVector(pts[size_t(i)]);
    }
    // Second derivatives of the basis at the ends, from the curve with one control point at a time.
    for (int e = 0; e < 2; ++e) {
        const double t = e == 0 ? params.front() : params.back();
        for (int j = 0; j < n; ++j) {
            if (e == 0 && j > 2) break;
            if (e == 1 && j < n - 3) continue;
            ON_NurbsCurve unit(*c);
            for (int m = 0; m < n; ++m) unit.SetCV(m, ON_3dPoint(m == j ? 1 : 0, 0, 0));
            ON_3dPoint p;
            ON_3dVector d1, d2;
            unit.Ev2Der(t, p, d1, d2, e == 0 ? 1 : -1);
            A[size_t((K + e) * n + j)] = d2.x;
        }
    }
    if (!solveDense(A, rhs, n)) return nullptr;
    for (int i = 0; i < n; ++i) c->SetCV(i, ON_3dPoint(rhs[size_t(i)]));
    return c->IsValid() ? std::move(c) : nullptr;
}

namespace {

// The fitted curve's largest distance from the samples at their parameters (an upper bound of the true distance).
double residual(const ON_NurbsCurve& c, const std::vector<ON_3dPoint>& pts, const std::vector<double>& params)
{
    double worst = 0;
    const ON_Interval d = c.Domain();
    for (size_t k = 0; k < pts.size(); ++k) worst = std::max(worst, pts[k].DistanceTo(c.PointAt(d.ParameterAt(std::min(params[k], 1.0)))));
    return worst;
}

ON_3dPoint centroid(const std::vector<ON_3dPoint>& p)
{
    ON_3dVector s = ON_3dVector::ZeroVector;
    for (const auto& q : p) s += ON_3dVector(q);
    return ON_3dPoint(s / double(std::max<size_t>(1, p.size())));
}

std::vector<double> evenParams(size_t n, bool closed)
{
    std::vector<double> t(n);
    for (size_t i = 0; i < n; ++i) t[i] = closed ? double(i) / double(n) : double(i) / double(std::max<size_t>(1, n - 1));
    return t;
}

std::unique_ptr<ON_Brep> brepOf(ON_Surface* s)
{
    auto b = std::make_unique<ON_Brep>();
    if (!b->Create(s)) {
        delete s;
        return nullptr;
    }
    return b->IsValid() ? std::move(b) : nullptr;
}

// A ruled surface between two compatible cubics (same knots): u along them, v straight across.
ON_NurbsSurface* ruledOfCompatible(const ON_NurbsCurve& a, const ON_NurbsCurve& b)
{
    auto* s = new ON_NurbsSurface(3, false, a.Order(), 2, a.CVCount(), 2);
    for (int i = 0; i < a.KnotCount(); ++i) s->SetKnot(0, i, a.Knot(i));
    s->SetKnot(1, 0, 0);
    s->SetKnot(1, 1, 1);
    for (int i = 0; i < a.CVCount(); ++i) {
        ON_3dPoint p, q;
        a.GetCV(i, p);
        b.GetCV(i, q);
        s->SetCV(i, 0, p);
        s->SetCV(i, 1, q);
    }
    return s;
}

}  // namespace

// A closed section that winds once round its middle (a plan curve of a mass) sampled at even angles round the middle
// as well as even lengths: a rectangle and an ellipse then meet nearly corner to corner (by length alone their points
// drifted round and the skin sheared: wavy zebra). Otherwise (open, or not once round) even lengths.
static std::vector<ON_3dPoint> polarPoints(const ON_Curve& c, int n, bool closed)
{
    if (!closed) return evenPoints(c, n, closed);
    const std::vector<ON_3dPoint> dense = evenPoints(c, 720, true);
    ON_3dVector nrm(0, 0, 0);
    ON_3dPoint mid(0, 0, 0);
    for (size_t i = 0; i < dense.size(); ++i) {
        const ON_3dPoint& a = dense[i];
        const ON_3dPoint& b = dense[(i + 1) % dense.size()];
        nrm.x += (a.y - b.y) * (a.z + b.z), nrm.y += (a.z - b.z) * (a.x + b.x), nrm.z += (a.x - b.x) * (a.y + b.y);
        mid += a;
    }
    mid /= double(dense.size());
    if (!nrm.Unitize()) return evenPoints(c, n, closed);
    const ON_Plane pl(mid, nrm);
    std::vector<double> ang(dense.size());
    double total = 0;
    for (size_t i = 0; i < dense.size(); ++i) {
        const ON_3dVector v = dense[i] - mid;
        ang[i] = std::atan2(v * pl.yaxis, v * pl.xaxis);
        if (i) {
            double d = ang[i] - ang[i - 1];
            while (d > ON_PI) d -= 2 * ON_PI;
            while (d < -ON_PI) d += 2 * ON_PI;
            if (d <= 0) return evenPoints(c, n, closed);  // not once round (or turning back)
            ang[i] = ang[i - 1] + d;
            total += d;
        }
    }
    if (std::fabs(total - 2 * ON_PI) > 0.2) return evenPoints(c, n, closed);
    // Half by angle, half by length: by angle alone a rectangle's corners got few points (more control points needed).
    const size_t D = dense.size();
    std::vector<double> m(D + 1);
    for (size_t i = 0; i < D; ++i) m[i] = 0.5 * double(i) / double(D) + 0.5 * (ang[i] - ang[0]) / (2 * ON_PI);
    m[D] = 1;
    std::vector<ON_3dPoint> out;
    size_t j = 0;
    for (int k = 0; k < n; ++k) {
        const double t = double(k) / n;
        while (j + 1 < D && m[j + 1] < t) ++j;
        const double f = (t - m[j]) / std::max(1e-15, m[j + 1] - m[j]);
        out.push_back(dense[j] + f * (dense[(j + 1) % D] - dense[j]));
    }
    return out;
}

// ------------------------------------------------------------------------------------------------- FlowLoft
FlowLoftResult flowLoft(const std::vector<const ON_Curve*>& input, const FlowLoftOptions& o, double tol)
{
    FlowLoftResult r;
    std::vector<const ON_Curve*> cs;
    for (const ON_Curve* c : input)
        if (c) cs.push_back(c);
    r.sections = int(cs.size());
    if (cs.size() < 2) {
        r.error = "FlowLoft needs two or more sections (curves).";
        return r;
    }
    int closedCount = 0;
    for (const ON_Curve* c : cs) closedCount += c->IsClosed() ? 1 : 0;
    if (closedCount != 0 && closedCount != int(cs.size())) {
        r.error = "The sections must be all closed or all open (" + std::to_string(closedCount) + " of " + std::to_string(cs.size()) + " are closed).";
        return r;
    }
    const bool closed = closedCount > 0;
    r.closedSections = closed;
    const int M = 160;  // samples a section
    std::vector<std::vector<ON_3dPoint>> S;
    for (const ON_Curve* c : cs) S.push_back(polarPoints(*c, M, closed));
    // Order along the line through the sections' middles (unless kept).
    std::vector<ON_3dPoint> mid;
    for (const auto& s : S) mid.push_back(centroid(s));
    if (!o.keepOrder && cs.size() > 2) {
        size_t a = 0, b = 1;
        double far = -1;
        for (size_t i = 0; i < mid.size(); ++i)
            for (size_t j = i + 1; j < mid.size(); ++j)
                if (mid[i].DistanceTo(mid[j]) > far) far = mid[i].DistanceTo(mid[j]), a = i, b = j;
        ON_3dVector axis = mid[b] - mid[a];
        if (!axis.Unitize()) axis = ON_3dVector::ZAxis;
        std::vector<size_t> idx(S.size());
        std::iota(idx.begin(), idx.end(), 0);
        std::stable_sort(idx.begin(), idx.end(), [&](size_t x, size_t y) { return (mid[x] - mid[a]) * axis < (mid[y] - mid[a]) * axis; });
        std::vector<std::vector<ON_3dPoint>> S2;
        std::vector<ON_3dPoint> m2;
        for (size_t k = 0; k < idx.size(); ++k) {
            r.reordered = r.reordered || idx[k] != k;
            S2.push_back(S[idx[k]]), m2.push_back(mid[idx[k]]);
        }
        S.swap(S2), mid.swap(m2);
    }
    // Directions and seams lined up with the section before (relative to their middles, so they do not twist).
    double sizeAll = 0;
    for (const auto& s : S) sizeAll = std::max(sizeAll, boxOf(s).Diagonal().Length());
    for (size_t k = 1; k < S.size(); ++k) {
        const auto& prev = S[k - 1];
        const auto& cur = S[k];
        const ON_3dVector cp = ON_3dVector(mid[k - 1]), cc = ON_3dVector(mid[k]);
        // Scale the comparison by the sections' sizes so a small section over a big one lines up by shape.
        const double sp = boxOf(prev).Diagonal().Length(), sc = boxOf(cur).Diagonal().Length();
        const double scale = sc > 0 ? sp / sc : 1;
        double best = 1e300;
        int bestShift = 0, bestDir = 1;
        const int shifts = closed ? M : 1;
        for (int dir : {1, -1})
            for (int sh = 0; sh < shifts; ++sh) {
                double cost = 0;
                for (int i = 0; i < M; ++i) {
                    int j = closed ? ((dir * i + sh) % M + M) % M : (dir > 0 ? i : M - 1 - i);
                    const ON_3dVector a = ON_3dVector(prev[size_t(i)]) - cp, b = (ON_3dVector(cur[size_t(j)]) - cc) * scale;
                    cost += (a - b).LengthSquared();
                    if (cost > best) break;
                }
                if (cost < best) best = cost, bestShift = sh, bestDir = dir;
            }
        if (bestShift != 0 || bestDir != 1) {
            std::vector<ON_3dPoint> next(static_cast<size_t>(M));
            for (int i = 0; i < M; ++i) {
                const int j = closed ? ((bestDir * i + bestShift) % M + M) % M : (bestDir > 0 ? i : M - 1 - i);
                next[size_t(i)] = cur[size_t(j)];
            }
            S[k] = next;
            if (bestDir < 0) r.reversed = true;
            if (closed && bestShift != 0) ++r.seamsMoved;
        }
    }
    // Rebuilt to one structure: the fewest uniform cubic points within the deviation.
    const double maxDev = o.maxDeviation > 0 ? o.maxDeviation : std::max(tol, 0.002 * sizeAll);
    const std::vector<double> params = evenParams(size_t(M), closed);
    std::vector<std::unique_ptr<ON_NurbsCurve>> fits;
    const std::vector<int> tries = o.points > 0 ? std::vector<int>{std::clamp(o.points, 4, M / 2)} : std::vector<int>{8, 10, 12, 16, 20, 24, 32, 40, 48, 64, 80};
    for (int n : tries) {
        fits.clear();
        double worst = 0;
        bool ok = true;
        for (const auto& s : S) {
            auto f = fitUniformCubic(s, params, n, closed);
            if (!f) {
                ok = false;
                break;
            }
            worst = std::max(worst, residual(*f, s, params));
            fits.push_back(std::move(f));
        }
        if (!ok) continue;
        r.points = n, r.deviation = worst;
        if (worst <= maxDev) break;
    }
    if (fits.size() != S.size()) {
        r.error = "The sections could not be rebuilt (too short or degenerate?).";
        return r;
    }
    // Across the sections: every control point column interpolated through the sections (chord length on the middles).
    const int K = int(fits.size());
    std::vector<double> v(static_cast<size_t>(K), 0);
    for (int k = 1; k < K; ++k) v[size_t(k)] = v[size_t(k - 1)] + std::max(1e-9 * (sizeAll + 1), mid[size_t(k)].DistanceTo(mid[size_t(k - 1)]));
    for (double& t : v) t /= v.back();
    const ON_NurbsCurve& f0 = *fits.front();
    const int cu = f0.CVCount();
    std::vector<std::unique_ptr<ON_NurbsCurve>> cols;
    for (int i = 0; i < cu; ++i) {
        std::vector<ON_3dPoint> col;
        for (const auto& f : fits) {
            ON_3dPoint p;
            f->GetCV(i, p);
            col.push_back(p);
        }
        auto c = interpolateCubic(col, v);
        if (!c) {
            r.error = "The sections could not be skinned (two at the same place?).";
            return r;
        }
        cols.push_back(std::move(c));
    }
    const ON_NurbsCurve& c0 = *cols.front();
    auto* srf = new ON_NurbsSurface(3, false, 4, 4, cu, c0.CVCount());
    for (int i = 0; i < f0.KnotCount(); ++i) srf->SetKnot(0, i, f0.Knot(i));
    for (int j = 0; j < c0.KnotCount(); ++j) srf->SetKnot(1, j, c0.Knot(j));
    for (int i = 0; i < cu; ++i)
        for (int j = 0; j < c0.CVCount(); ++j) {
            ON_3dPoint p;
            cols[size_t(i)]->GetCV(j, p);
            srf->SetCV(i, j, p);
        }
    if (!srf->IsValid()) {
        delete srf;
        r.error = "The skinned surface is not valid.";
        return r;
    }
    r.brep = brepOf(srf);
    if (!r.brep) {
        r.error = "The skinned surface could not be made a surface object.";
        return r;
    }
    QualityOptions q = o.quality;
    q.singleFace = true;
    r.quality = checkQuality(*r.brep, q, tol);
    if (closed && o.cap) {
        const CapResult c = capPlanarHoles(*r.brep, std::max(tol, maxDev));
        if (c.brep && c.capped > 0) {
            r.brep = std::unique_ptr<ON_Brep>(c.brep->Duplicate());
            r.capped = true;
        }
    }
    return r;
}

// ------------------------------------------------------------------------------------------------- FlowRibbon
RibbonResult flowRibbon(const ON_Curve& centre, const RibbonOptions& o, double tol)
{
    RibbonResult r;
    if (!(o.width > 0)) {
        r.error = "FlowRibbon needs a width (Width=).";
        return r;
    }
    const bool closed = centre.IsClosed();
    r.closed = closed;
    const int M = 240;
    const std::vector<ON_3dPoint> C = evenPoints(centre, M, closed);
    for (size_t i = 1; i < C.size(); ++i) r.length += C[i].DistanceTo(C[i - 1]);
    if (closed) r.length += C.back().DistanceTo(C.front());
    if (!(r.length > 0)) {
        r.error = "The centre curve has no length.";
        return r;
    }
    // Tangents by central differences on the even samples.
    std::vector<ON_3dVector> T(C.size());
    for (size_t i = 0; i < C.size(); ++i) {
        const size_t a = i == 0 ? (closed ? C.size() - 1 : 0) : i - 1;
        const size_t b = i + 1 == C.size() ? (closed ? 0 : i) : i + 1;
        T[i] = C[b] - C[a];
        T[i].Unitize();
    }
    // A frame that does not turn about the curve (double reflection), started level across the curve.
    std::vector<ON_3dVector> W(C.size());
    ON_3dVector w0 = ON_CrossProduct(ON_3dVector::ZAxis, T[0]);
    if (!w0.Unitize()) {
        w0 = ON_CrossProduct(ON_3dVector::YAxis, T[0]);
        w0.Unitize();
    }
    W[0] = w0;
    for (size_t i = 0; i + 1 < C.size(); ++i) {
        const ON_3dVector v1 = C[i + 1] - C[i];
        const double c1 = v1 * v1;
        if (c1 < 1e-24) {
            W[i + 1] = W[i];
            continue;
        }
        const ON_3dVector rL = W[i] - (2 / c1) * (v1 * W[i]) * v1;
        const ON_3dVector tL = T[i] - (2 / c1) * (v1 * T[i]) * v1;
        const ON_3dVector v2 = T[i + 1] - tL;
        const double c2 = v2 * v2;
        ON_3dVector w = c2 < 1e-24 ? rL : rL - (2 / c2) * (v2 * rL) * v2;
        w = w - (w * T[i + 1]) * T[i + 1];
        w.Unitize();
        W[i + 1] = w;
    }
    // A closed curve: the frame's turn round the loop spread along it so it meets itself.
    double holonomy = 0;
    if (closed) {
        ON_3dVector last = W.back();
        // Carried one more step to the start.
        const ON_3dVector v1 = C.front() - C.back();
        const double c1 = v1 * v1;
        if (c1 > 1e-24) {
            const ON_3dVector rL = last - (2 / c1) * (v1 * last) * v1;
            const ON_3dVector tL = T.back() - (2 / c1) * (v1 * T.back()) * v1;
            const ON_3dVector v2 = T.front() - tL;
            const double c2 = v2 * v2;
            last = c2 < 1e-24 ? rL : rL - (2 / c2) * (v2 * rL) * v2;
        }
        const ON_3dVector n0 = ON_CrossProduct(T.front(), W.front());
        holonomy = std::atan2(last * n0, last * W.front());
    }
    const size_t N = C.size();
    std::vector<ON_3dPoint> E[4];  // the edges: (-, +) for a surface; with a thickness top -, top +, bottom +, bottom -
    std::vector<double> params = evenParams(N, closed);
    const double end = o.endWidth > 0 ? o.endWidth : o.width;
    for (size_t i = 0; i < N; ++i) {
        const double s = params[i];
        const double turn = o.twist * ON_PI / 180 * s - holonomy * s;
        ON_3dVector w = W[i];
        const ON_3dVector n = ON_CrossProduct(T[i], W[i]);
        w = std::cos(turn) * W[i] + std::sin(turn) * n;
        ON_3dVector nn = ON_CrossProduct(T[i], w);
        nn.Unitize();
        const double ease = s * s * (3 - 2 * s);
        const double half = 0.5 * (o.width + (end - o.width) * ease);
        if (o.thickness > 0) {
            const double t = 0.5 * o.thickness;
            E[0].push_back(C[i] - half * w + t * nn);
            E[1].push_back(C[i] + half * w + t * nn);
            E[2].push_back(C[i] + half * w - t * nn);
            E[3].push_back(C[i] - half * w - t * nn);
        } else {
            E[0].push_back(C[i] - half * w);
            E[1].push_back(C[i] + half * w);
        }
    }
    const int edges = o.thickness > 0 ? 4 : 2;
    const double limit = std::max(tol, 0.002 * std::max(o.width, end));
    std::vector<std::unique_ptr<ON_NurbsCurve>> fit;
    const std::vector<int> tries = o.points > 0 ? std::vector<int>{std::clamp(o.points, 4, int(N) / 2)}
                                                : std::vector<int>{8, 12, 16, 20, 24, 32, 40, 48, 64, 80, 100};
    for (int n : tries) {
        fit.clear();
        double worst = 0;
        for (int e = 0; e < edges; ++e) {
            auto f = fitUniformCubic(E[e], params, n, closed);
            if (!f) break;
            worst = std::max(worst, residual(*f, E[e], params));
            fit.push_back(std::move(f));
        }
        if (int(fit.size()) != edges) continue;
        r.points = n, r.deviation = worst;
        if (worst <= limit) break;
    }
    if (int(fit.size()) != edges) {
        r.error = "The ribbon's edges could not be fitted.";
        return r;
    }
    // The middle surface.
    {
        std::vector<ON_3dPoint> a, b;
        for (size_t i = 0; i < N; ++i) {
            if (edges == 2) a.push_back(E[0][i]), b.push_back(E[1][i]);
            else a.push_back(0.5 * (E[0][i] + E[3][i])), b.push_back(0.5 * (E[1][i] + E[2][i]));
        }
        auto fa = fitUniformCubic(a, params, r.points, closed), fb = fitUniformCubic(b, params, r.points, closed);
        if (fa && fb) r.surface = brepOf(ruledOfCompatible(*fa, *fb));
    }
    if (edges == 2) {
        r.brep = brepOf(ruledOfCompatible(*fit[0], *fit[1]));
    } else {
        std::vector<std::unique_ptr<ON_Brep>> faces;
        for (int e = 0; e < 4; ++e) faces.push_back(brepOf(ruledOfCompatible(*fit[size_t(e)], *fit[size_t((e + 1) % 4)])));
        std::vector<const ON_Brep*> ptrs;
        for (const auto& f : faces)
            if (f) ptrs.push_back(f.get());
        if (ptrs.size() == 4) {
            JoinBrepsResult j = joinBreps(ptrs, std::max(tol, limit));
            if (j.breps.size() == 1) {
                std::unique_ptr<ON_Brep> solid = std::move(j.breps.front());
                if (!closed) {
                    const CapResult c = capPlanarHoles(*solid, std::max(tol, limit * 2));
                    if (c.brep) solid = std::unique_ptr<ON_Brep>(c.brep->Duplicate());
                }
                r.brep = std::move(solid);
            }
        }
    }
    if (!r.brep) {
        r.error = "The ribbon could not be made (its faces did not join).";
        return r;
    }
    QualityOptions q = o.quality;
    q.singleFace = edges == 2;
    r.quality = checkQuality(*r.brep, q, tol);
    return r;
}

// ------------------------------------------------------------------------------------------------- RuledSrf
RuledResult ruledSurface(const ON_Curve& ain, const ON_Curve& bin, double tol)
{
    RuledResult r;
    std::unique_ptr<ON_Curve> a(ain.DuplicateCurve()), b(bin.DuplicateCurve());
    if (!a || !b) {
        r.error = "Two curves are needed.";
        return r;
    }
    if (a->IsClosed() != b->IsClosed()) {
        r.error = "One curve is closed and the other open: both closed or both open.";
        return r;
    }
    const ON_Interval da = a->Domain();
    if (a->IsClosed()) {
        const double t = nearestParam(*b, a->PointAtStart());
        if (t > b->Domain().Min() + 1e-9 * b->Domain().Length() && t < b->Domain().Max() - 1e-9 * b->Domain().Length()) {
            b->ChangeClosedCurveSeam(t);
            r.seamMoved = true;
        }
        // The same way round: the quarter points closer one way than the other.
        const ON_Interval db = b->Domain();
        double same = 0, other = 0;
        for (double s : {0.2, 0.4, 0.6, 0.8}) {
            same += a->PointAt(da.ParameterAt(s)).DistanceTo(b->PointAt(db.ParameterAt(s)));
            other += a->PointAt(da.ParameterAt(s)).DistanceTo(b->PointAt(db.ParameterAt(1 - s)));
        }
        if (other < same) b->Reverse(), r.reversed = true;
    } else {
        const double same = a->PointAtStart().DistanceTo(b->PointAtStart()) + a->PointAtEnd().DistanceTo(b->PointAtEnd());
        const double other = a->PointAtStart().DistanceTo(b->PointAtEnd()) + a->PointAtEnd().DistanceTo(b->PointAtStart());
        if (other < same) b->Reverse(), r.reversed = true;
    }
    auto srf = std::make_unique<ON_NurbsSurface>();
    if (!srf->CreateRuledSurface(*a, *b) || !srf->IsValid()) {
        r.error = "The ruled surface could not be made.";
        return r;
    }
    // How far from developable: the normal's turn along each ruling.
    const ON_Interval du = srf->Domain(0), dv = srf->Domain(1);
    double worst = 0;
    for (int i = 0; i <= 60; ++i) {
        const double u = du.ParameterAt(double(i) / 60);
        const ON_3dVector n0 = srf->NormalAt(u, dv.Min()), n1 = srf->NormalAt(u, dv.Max());
        if (!n0.IsValid() || !n1.IsValid() || n0.Length() < 0.5 || n1.Length() < 0.5) continue;
        worst = std::max(worst, std::acos(std::clamp(n0 * n1, -1.0, 1.0)) * 180 / ON_PI);
    }
    r.twistDeg = worst;
    r.developable = worst < 0.5;
    r.brep = brepOf(srf.release());
    if (!r.brep) r.error = "The ruled surface is not valid.";
    (void)tol;
    return r;
}

}  // namespace dn::flow

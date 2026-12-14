// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MoreIntersect.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <unordered_map>

#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/Meshing.h"
#include "core/SplitIso.h"
#include "core/SurfaceIntersect.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

using Tri = std::array<ON_3dPoint, 3>;

// ---- Chaining segments that meet end to end into polylines.

// Points closer than `weld` are one point (a grid of cells that size; the 27 cells round a point are searched).
class Welder {
public:
    explicit Welder(double weld) : m_weld(std::max(weld, 1e-300)) {}
    int id(const ON_3dPoint& p)
    {
        const long long cx = cell(p.x), cy = cell(p.y), cz = cell(p.z);
        for (long long dx = -1; dx <= 1; ++dx)
            for (long long dy = -1; dy <= 1; ++dy)
                for (long long dz = -1; dz <= 1; ++dz) {
                    auto it = m_cells.find(key(cx + dx, cy + dy, cz + dz));
                    if (it == m_cells.end()) continue;
                    for (int i : it->second)
                        if (m_points[size_t(i)].DistanceTo(p) <= m_weld) return i;
                }
        const int i = int(m_points.size());
        m_points.push_back(p);
        m_cells[key(cx, cy, cz)].push_back(i);
        return i;
    }
    const ON_3dPoint& point(int i) const { return m_points[size_t(i)]; }
    size_t size() const { return m_points.size(); }

private:
    long long cell(double x) const { return (long long)std::floor(x / m_weld); }
    static std::uint64_t key(long long x, long long y, long long z)
    {
        return (std::uint64_t(x) * 73856093ull) ^ (std::uint64_t(y) * 19349663ull) ^ (std::uint64_t(z) * 83492791ull);
    }
    double m_weld;
    std::vector<ON_3dPoint> m_points;
    std::unordered_map<std::uint64_t, std::vector<int>> m_cells;
};

struct Chain {
    std::vector<ON_3dPoint> points;
    bool closed = false;
};

// The segments joined where their ends meet (within `weld`): chains from an end (or a branch) to an end, then loops.
// Repeated segments count once.
std::vector<Chain> chainSegments(const std::vector<std::pair<ON_3dPoint, ON_3dPoint>>& segs, double weld)
{
    Welder w(weld);
    std::map<std::pair<int, int>, int> seen;
    std::vector<std::pair<int, int>> edges;
    for (const auto& [a, b] : segs) {
        const int i = w.id(a), j = w.id(b);
        if (i == j) continue;
        const auto k = std::minmax(i, j);
        if (seen.emplace(k, int(edges.size())).second) edges.emplace_back(i, j);
    }
    std::vector<std::vector<int>> at(w.size());
    for (size_t e = 0; e < edges.size(); ++e) at[size_t(edges[e].first)].push_back(int(e)), at[size_t(edges[e].second)].push_back(int(e));
    std::vector<bool> used(edges.size(), false);
    std::vector<Chain> out;
    auto walk = [&](int start, int firstEdge) {
        Chain c;
        c.points.push_back(w.point(start));
        int node = start, e = firstEdge;
        while (e >= 0) {
            used[size_t(e)] = true;
            node = edges[size_t(e)].first == node ? edges[size_t(e)].second : edges[size_t(e)].first;
            c.points.push_back(w.point(node));
            if (node == start) {
                c.closed = true;
                break;
            }
            e = -1;
            if (at[size_t(node)].size() != 2) break;  // an end or a branch: the chain stops there
            for (int n : at[size_t(node)])
                if (!used[size_t(n)]) e = n;
        }
        out.push_back(std::move(c));
    };
    for (size_t n = 0; n < at.size(); ++n)
        if (at[n].size() != 2)
            for (int e : at[n])
                if (!used[size_t(e)]) walk(int(n), e);
    for (size_t e = 0; e < edges.size(); ++e)
        if (!used[e]) walk(edges[e].first, int(e));
    return out;
}

std::unique_ptr<ON_Curve> polylineOf(const Chain& c)
{
    if (c.points.size() < 2) return nullptr;
    ON_3dPointArray pts;
    for (const ON_3dPoint& p : c.points) pts.Append(p);
    if (c.closed) *pts.Last() = pts[0];
    if (c.closed && pts.Count() < 4) return nullptr;
    return std::make_unique<ON_PolylineCurve>(pts);
}

// ---- Triangles.

std::vector<Tri> trianglesOf(const ON_Mesh& m)
{
    std::vector<Tri> out;
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        const ON_3dPoint a = m.Vertex(F.vi[0]), b = m.Vertex(F.vi[1]), c = m.Vertex(F.vi[2]);
        out.push_back({a, b, c});
        if (F.IsQuad()) out.push_back({a, c, ON_3dPoint(m.Vertex(F.vi[3]))});
    }
    return out;
}

ON_BoundingBox boxOf(const Tri& t)
{
    ON_BoundingBox b;
    b.Set(t[0], false), b.Set(t[1], true), b.Set(t[2], true);
    return b;
}

ON_BoundingBox grown(ON_BoundingBox b, double d)
{
    b.m_min -= ON_3dVector(d, d, d), b.m_max += ON_3dVector(d, d, d);
    return b;
}

// Where the edge (p, q) crosses the plane (signed distances dp, dq of opposite signs), the same point whichever way
// round the edge is given (so neighbouring triangles agree on it exactly).
ON_3dPoint edgeCrossing(ON_3dPoint p, ON_3dPoint q, double dp, double dq)
{
    if (q.x < p.x || (q.x == p.x && (q.y < p.y || (q.y == p.y && q.z < p.z)))) std::swap(p, q), std::swap(dp, dq);
    const double t = dp / (dp - dq);
    return p + t * (q - p);
}

// The points where triangle t crosses the plane (n, d): two (or none). Corners lying on the plane count as there.
bool planeCut(const Tri& t, const ON_3dVector& n, double d, double eps, ON_3dPoint& a, ON_3dPoint& b)
{
    double s[3];
    for (int i = 0; i < 3; ++i) {
        s[i] = n * ON_3dVector(t[size_t(i)]) - d;
        if (std::abs(s[i]) <= eps) s[i] = 0;
    }
    std::vector<ON_3dPoint> pts;
    for (int i = 0; i < 3; ++i) {
        const int j = (i + 1) % 3;
        if (s[i] == 0) pts.push_back(t[size_t(i)]);
        if ((s[i] < 0 && s[j] > 0) || (s[i] > 0 && s[j] < 0)) pts.push_back(edgeCrossing(t[size_t(i)], t[size_t(j)], s[i], s[j]));
    }
    if (pts.size() < 2) return false;
    if (pts.size() > 2) return false;  // lying in the plane, or only a corner on it: no crossing segment
    a = pts[0], b = pts[1];
    return true;
}

bool planeOf(const Tri& t, ON_3dVector& n, double& d)
{
    n = ON_CrossProduct(t[1] - t[0], t[2] - t[0]);
    if (!n.Unitize()) return false;
    d = n * ON_3dVector(t[0]);
    return true;
}

// The segment where two triangles cross (each cut by the other's plane, the overlap of the two cuts). False when they
// do not, or only touch at a point, or lie in one plane.
bool crossSegment(const Tri& A, const Tri& B, double eps, ON_3dPoint& p, ON_3dPoint& q)
{
    ON_3dVector na, nb;
    double da = 0, db = 0;
    if (!planeOf(A, na, da) || !planeOf(B, nb, db)) return false;
    ON_3dPoint a0, a1, b0, b1;
    if (!planeCut(A, nb, db, eps, a0, a1) || !planeCut(B, na, da, eps, b0, b1)) return false;
    ON_3dVector L = ON_CrossProduct(na, nb);
    if (!L.Unitize()) return false;
    double ta0 = L * ON_3dVector(a0), ta1 = L * ON_3dVector(a1), tb0 = L * ON_3dVector(b0), tb1 = L * ON_3dVector(b1);
    if (ta0 > ta1) std::swap(ta0, ta1), std::swap(a0, a1);
    if (tb0 > tb1) std::swap(tb0, tb1), std::swap(b0, b1);
    // The overlap's ends are actual cut points (an end of one cut or the other).
    const ON_3dPoint lo = ta0 >= tb0 ? a0 : b0, hi = ta1 <= tb1 ? a1 : b1;
    const double tlo = std::max(ta0, tb0), thi = std::min(ta1, tb1);
    if (!(thi - tlo > eps)) return false;
    p = lo, q = hi;
    return true;
}

// Triangles sorted into a grid of boxes for finding those near a box.
class TriGrid {
public:
    TriGrid(const std::vector<Tri>& tris, const ON_BoundingBox& within) : m_tris(tris)
    {
        m_box = within;
        const ON_3dVector size = m_box.Diagonal();
        const double n = std::max(1.0, std::cbrt(double(tris.size())));
        for (int i = 0; i < 3; ++i) {
            m_n[i] = std::clamp(int(std::ceil(n * std::max(size[i], 1e-12) / std::max({size.x, size.y, size.z, 1e-12}))), 1, 64);
            m_step[i] = std::max(size[i], 1e-12) / m_n[i];
        }
        m_cells.resize(size_t(m_n[0]) * size_t(m_n[1]) * size_t(m_n[2]));
        for (size_t t = 0; t < tris.size(); ++t) {
            const ON_BoundingBox b = boxOf(tris[t]);
            if (b.IsDisjoint(m_box)) continue;
            int lo[3], hi[3];
            range(b, lo, hi);
            for (int i = lo[0]; i <= hi[0]; ++i)
                for (int j = lo[1]; j <= hi[1]; ++j)
                    for (int k = lo[2]; k <= hi[2]; ++k) m_cells[index(i, j, k)].push_back(int(t));
        }
        m_stamp.assign(tris.size(), 0);
    }
    template <class F>
    void near(const ON_BoundingBox& b, F visit)
    {
        if (b.IsDisjoint(m_box)) return;
        ++m_now;
        int lo[3], hi[3];
        range(b, lo, hi);
        for (int i = lo[0]; i <= hi[0]; ++i)
            for (int j = lo[1]; j <= hi[1]; ++j)
                for (int k = lo[2]; k <= hi[2]; ++k)
                    for (int t : m_cells[index(i, j, k)]) {
                        if (m_stamp[size_t(t)] == m_now) continue;
                        m_stamp[size_t(t)] = m_now;
                        visit(t);
                    }
    }

private:
    void range(const ON_BoundingBox& b, int lo[3], int hi[3]) const
    {
        for (int i = 0; i < 3; ++i) {
            lo[i] = std::clamp(int(std::floor((b.m_min[i] - m_box.m_min[i]) / m_step[i])), 0, m_n[i] - 1);
            hi[i] = std::clamp(int(std::floor((b.m_max[i] - m_box.m_min[i]) / m_step[i])), 0, m_n[i] - 1);
        }
    }
    size_t index(int i, int j, int k) const { return (size_t(i) * size_t(m_n[1]) + size_t(j)) * size_t(m_n[2]) + size_t(k); }
    const std::vector<Tri>& m_tris;
    ON_BoundingBox m_box;
    int m_n[3] = {1, 1, 1};
    double m_step[3] = {1, 1, 1};
    std::vector<std::vector<int>> m_cells;
    std::vector<unsigned> m_stamp;
    unsigned m_now = 0;
};

void addUnique(std::vector<ON_3dPoint>& pts, const ON_3dPoint& p, double near)
{
    for (const ON_3dPoint& q : pts)
        if (q.DistanceTo(p) <= near) return;
    pts.push_back(p);
}

// ---- Outlines in 2D.

double cross2(const ON_2dPoint& o, const ON_2dPoint& a, const ON_2dPoint& b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); }

bool segHit2(const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& c, const ON_2dPoint& d, double& s, double& t)
{
    const ON_2dVector r = b - a, q = d - c;
    const double den = r.x * q.y - r.y * q.x;
    if (std::abs(den) <= 1e-300) return false;
    const ON_2dVector w = c - a;
    s = (w.x * q.y - w.y * q.x) / den;
    t = (w.x * r.y - w.y * r.x) / den;
    return s > 0 && s < 1 && t >= 0 && t <= 1;
}

}  // namespace

// ---- IntersectSelf

std::vector<ON_3dPoint> curveSelfIntersections(const ON_Curve& c, double tol)
{
    // The curve cut into small pieces (each span in four, so no piece loops on itself); pieces that are not neighbours
    // meeting anywhere, and neighbours meeting other than where they join, give the points.
    std::vector<ON_3dPoint> out;
    const int spans = c.SpanCount();
    if (spans < 1) return out;
    std::vector<double> sv(size_t(spans) + 1);
    if (!c.GetSpanVector(sv.data())) return out;
    constexpr int kCuts = 4;
    std::vector<std::unique_ptr<ON_Curve>> pieces;
    std::vector<ON_BoundingBox> boxes;
    for (int i = 0; i < spans; ++i)
        for (int k = 0; k < kCuts; ++k) {
            const double a = sv[size_t(i)] + (sv[size_t(i) + 1] - sv[size_t(i)]) * k / kCuts;
            const double b = sv[size_t(i)] + (sv[size_t(i) + 1] - sv[size_t(i)]) * (k + 1) / kCuts;
            if (!(b > a)) continue;
            std::unique_ptr<ON_Curve> p(c.DuplicateCurve());
            if (!p || !p->Trim(ON_Interval(a, b))) continue;
            boxes.push_back(grown(p->BoundingBox(), tol));
            pieces.push_back(std::move(p));
        }
    const size_t m = pieces.size();
    const bool closed = c.IsClosed();
    const double near = 10 * tol;
    for (size_t i = 0; i < m; ++i)
        for (size_t j = i + 1; j < m; ++j) {
            if (boxes[i].IsDisjoint(boxes[j])) continue;
            const bool next = j == i + 1, wrap = closed && i == 0 && j == m - 1;
            for (const CurveHit& h : intersectCurves(*pieces[i], *pieces[j], tol)) {
                if (next && h.point.DistanceTo(pieces[i]->PointAtEnd()) <= near) continue;
                if (wrap && h.point.DistanceTo(pieces[i]->PointAtStart()) <= near) continue;
                addUnique(out, h.point, near);
            }
        }
    return out;
}

std::vector<std::unique_ptr<ON_Curve>> brepSelfIntersections(const ON_Brep& b, double tol)
{
    std::vector<std::unique_ptr<ON_Curve>> found;
    constexpr int G = 6;  // patches each way
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        const ON_BrepFace& face = b.m_F[fi];
        const ON_Surface* srf = face.SurfaceOf();
        if (!srf) continue;
        ON_NurbsSurface ns;
        if (!srf->GetNurbForm(ns)) continue;
        const ON_Interval du = srf->Domain(0), dv = srf->Domain(1);
        std::vector<std::unique_ptr<ON_Brep>> patch(G * G);
        std::vector<ON_BoundingBox> box(G * G);
        for (int i = 0; i < G; ++i)
            for (int j = 0; j < G; ++j) {
                std::unique_ptr<ON_NurbsSurface> p(ns.Duplicate());
                if (!p->Trim(0, ON_Interval(du.ParameterAt(double(i) / G), du.ParameterAt(double(i + 1) / G))) ||
                    !p->Trim(1, ON_Interval(dv.ParameterAt(double(j) / G), dv.ParameterAt(double(j + 1) / G))))
                    continue;
                box[size_t(i * G + j)] = grown(p->BoundingBox(), tol);
                auto br = std::make_unique<ON_Brep>();
                ON_Surface* ps = p.release();
                if (!br->Create(ps)) {
                    delete ps;
                    continue;
                }
                patch[size_t(i * G + j)] = std::move(br);
            }
        auto apart = [&](int a, int bb, int d) {
            int g = std::abs(a - bb);
            if (srf->IsClosed(d)) g = std::min(g, G - g);
            return g > 1;
        };
        for (int a = 0; a < G * G; ++a)
            for (int c = a + 1; c < G * G; ++c) {
                if (!patch[size_t(a)] || !patch[size_t(c)]) continue;
                if (!apart(a / G, c / G, 0) && !apart(a % G, c % G, 1)) continue;  // neighbours (or the same place)
                if (box[size_t(a)].IsDisjoint(box[size_t(c)])) continue;
                SurfaceHits h = intersectBreps(*patch[size_t(a)], *patch[size_t(c)], tol);
                for (auto& crv : h.curves) {
                    // Kept when it lies on what the face keeps (its middle inside the trims).
                    const ON_3dPoint mid = crv->PointAt(crv->Domain().Mid());
                    double u = 0, v = 0;
                    nearestOnSurface(*srf, mid, u, v);
                    if (insideTrims(face, u, v)) found.push_back(std::move(crv));
                }
            }
    }
    // Faces of a polysurface that share no corner, passing through each other.
    for (int i = 0; i < b.m_F.Count(); ++i)
        for (int j = i + 1; j < b.m_F.Count(); ++j) {
            auto corners = [&](int f) {
                std::vector<int> vs;
                for (int l = 0; l < b.m_F[f].m_li.Count(); ++l) {
                    const ON_BrepLoop& lp = b.m_L[b.m_F[f].m_li[l]];
                    for (int k = 0; k < lp.m_ti.Count(); ++k)
                        if (const int ti = lp.m_ti[k]; b.m_T[ti].m_ei >= 0) {
                            const ON_BrepEdge& e = b.m_E[b.m_T[ti].m_ei];
                            vs.push_back(e.m_vi[0]), vs.push_back(e.m_vi[1]);
                        }
                }
                return vs;
            };
            const auto ci = corners(i), cj = corners(j);
            bool share = false;
            for (int v : ci) share = share || std::find(cj.begin(), cj.end(), v) != cj.end();
            if (share) continue;
            if (grown(b.m_F[i].BoundingBox(), tol).IsDisjoint(b.m_F[j].BoundingBox())) continue;
            std::unique_ptr<ON_Brep> fa(b.DuplicateFace(i, false)), fb(b.DuplicateFace(j, false));
            if (!fa || !fb) continue;
            for (auto& crv : intersectBreps(*fa, *fb, tol).curves) found.push_back(std::move(crv));
        }
    if (found.size() < 2) return found;
    return joinAll(std::move(found), 10 * tol);
}

// ---- Meshes

std::unique_ptr<ON_Mesh> meshOfBrep(const ON_Brep& b, double)
{
    auto m = std::make_unique<ON_Mesh>(closedMesh(b, displaySettings(b)));
    if (m->FaceCount() == 0) return nullptr;
    return m;
}

std::vector<std::unique_ptr<ON_Curve>> meshIntersections(const ON_Mesh& a, const ON_Mesh& b, double tol)
{
    std::vector<std::unique_ptr<ON_Curve>> out;
    ON_BoundingBox both = grown(a.BoundingBox(), tol);
    if (!both.Intersection(grown(b.BoundingBox(), tol))) return out;
    const std::vector<Tri> ta = trianglesOf(a), tb = trianglesOf(b);
    TriGrid grid(tb, both);
    const double scale = std::max(a.BoundingBox().Diagonal().Length(), b.BoundingBox().Diagonal().Length());
    const double eps = 1e-12 * std::max(scale, 1.0);
    std::vector<std::pair<ON_3dPoint, ON_3dPoint>> segs;
    for (const Tri& A : ta) {
        const ON_BoundingBox bx = grown(boxOf(A), eps);
        if (bx.IsDisjoint(both)) continue;
        grid.near(bx, [&](int t) {
            ON_3dPoint p, q;
            if (crossSegment(A, tb[size_t(t)], eps, p, q)) segs.emplace_back(p, q);
        });
    }
    for (const Chain& c : chainSegments(segs, std::max(1e-9 * scale, 1e-4 * tol)))
        if (auto pl = polylineOf(c)) out.push_back(std::move(pl));
    return out;
}

std::vector<ON_3dPoint> curveMeshIntersections(const ON_Curve& c, const ON_Mesh& m, double tol)
{
    std::vector<ON_3dPoint> out;
    const std::vector<Tri> tris = trianglesOf(m);
    if (tris.empty()) return out;
    ON_BoundingBox all = grown(m.BoundingBox(), tol);
    TriGrid grid(tris, all);
    const ON_Interval dom = c.Domain();
    const int n = 64 * std::max(1, c.SpanCount());
    for (int k = 0; k < n; ++k) {
        const double t0 = dom.ParameterAt(double(k) / n), t1 = dom.ParameterAt(double(k + 1) / n);
        const ON_3dPoint p0 = c.PointAt(t0), p1 = c.PointAt(t1);
        ON_BoundingBox sb;
        sb.Set(p0, false), sb.Set(p1, true);
        sb = grown(sb, tol);
        grid.near(sb, [&](int ti) {
            const Tri& T = tris[size_t(ti)];
            ON_3dVector nrm;
            double d = 0;
            if (!planeOf(T, nrm, d)) return;
            auto f = [&](double t) { return nrm * ON_3dVector(c.PointAt(t)) - d; };
            double fa = f(t0), fb = f(t1);
            if (fa * fb > 0) return;
            double lo = t0, hi = t1;
            for (int it = 0; it < 60 && fa != 0 && fb != 0; ++it) {
                const double mid = 0.5 * (lo + hi), fm = f(mid);
                if ((fm <= 0) == (fa <= 0)) lo = mid, fa = fm;
                else hi = mid, fb = fm;
            }
            // A sample exactly on the plane is the crossing itself (not the middle of the step).
            const ON_3dPoint p = c.PointAt(fa == 0 ? lo : fb == 0 ? hi : 0.5 * (lo + hi));
            // Inside the triangle (barycentric, a little slack for its edges).
            const ON_3dVector e0 = T[1] - T[0], e1 = T[2] - T[0], w = p - T[0];
            const double d00 = e0 * e0, d01 = e0 * e1, d11 = e1 * e1, d20 = w * e0, d21 = w * e1;
            const double den = d00 * d11 - d01 * d01;
            if (!(den > 0)) return;
            const double v = (d11 * d20 - d01 * d21) / den, u = (d00 * d21 - d01 * d20) / den;
            const double slack = 1e-9;
            if (v < -slack || u < -slack || u + v > 1 + slack) return;
            addUnique(out, p, 10 * tol);
        });
    }
    return out;
}

ObjectHits intersectObjects(const ON_Geometry& a, const ON_Geometry& b, double tol)
{
    ObjectHits h;
    const auto* ca = ON_Curve::Cast(&a);
    const auto* cb = ON_Curve::Cast(&b);
    const auto* ba = ON_Brep::Cast(&a);
    const auto* bb = ON_Brep::Cast(&b);
    const auto* ma = ON_Mesh::Cast(&a);
    const auto* mb = ON_Mesh::Cast(&b);
    if (ca && cb) {
        for (const CurveHit& x : intersectCurves(*ca, *cb, tol)) addUnique(h.points, x.point, 10 * tol);
    } else if ((ca && bb) || (cb && ba)) {
        for (const ON_3dPoint& p : intersectCurveBrep(ca ? *ca : *cb, ca ? *bb : *ba, tol)) addUnique(h.points, p, 10 * tol);
    } else if ((ca && mb) || (cb && ma)) {
        h.points = curveMeshIntersections(ca ? *ca : *cb, ca ? *mb : *ma, tol);
    } else if (ba && bb) {
        SurfaceHits s = intersectBreps(*ba, *bb, tol);
        h.curves = std::move(s.curves);
        h.warning = s.warning;
    } else if ((ma || ba) && (mb || bb)) {
        std::unique_ptr<ON_Mesh> made;
        const ON_Mesh* x = ma;
        const ON_Mesh* y = mb;
        if (!x) made = meshOfBrep(*ba, tol), x = made.get();
        std::unique_ptr<ON_Mesh> made2;
        if (!y) made2 = meshOfBrep(*bb, tol), y = made2.get();
        if (x && y) h.curves = meshIntersections(*x, *y, tol);
    }
    return h;
}

// ---- MeshOutline

std::vector<std::unique_ptr<ON_Curve>> meshOutline(const ON_Mesh& m, const OutlineView& view, double tol)
{
    std::vector<std::unique_ptr<ON_Curve>> out;
    if (m.FaceCount() == 0) return out;
    const ON_Plane& pl = view.plane;
    const ON_3dVector n = pl.zaxis;
    auto project = [&](const ON_3dPoint& P) {
        ON_3dPoint q;
        if (view.perspective) {
            const double den = (P - view.eye) * n;
            if (std::abs(den) <= 1e-300) return ON_2dPoint::UnsetPoint;
            q = view.eye + ((pl.origin - view.eye) * n / den) * (P - view.eye);
        } else {
            const double den = view.direction * n;
            q = P - (((P - pl.origin) * n) / den) * view.direction;
        }
        return ON_2dPoint((q - pl.origin) * pl.xaxis, (q - pl.origin) * pl.yaxis);
    };
    // Vertices at one place are one vertex (meshes made per face, or with seams, repeat them).
    const double diag = m.BoundingBox().Diagonal().Length();
    Welder w(std::max(1e-9 * diag, 1e-3 * tol));
    std::vector<int> vid(size_t(m.VertexCount()));
    for (int i = 0; i < m.VertexCount(); ++i) vid[size_t(i)] = w.id(ON_3dPoint(m.Vertex(i)));
    std::vector<ON_2dPoint> v2(w.size());
    for (size_t i = 0; i < w.size(); ++i) {
        v2[i] = project(w.point(int(i)));
        if (!v2[i].IsValid()) return out;
    }
    // Projected triangles, and the faces on each edge with the side of the edge they lie on.
    struct T2 {
        ON_2dPoint a, b, c;
        ON_BoundingBox box;
    };
    std::vector<T2> tris;
    std::map<std::pair<int, int>, std::vector<int>> edgeSides;  // per face on the edge: +1 / -1 (0: flat on screen)
    double span = 0;
    {
        ON_BoundingBox b2;
        for (const ON_2dPoint& p : v2) b2.Set(ON_3dPoint(p.x, p.y, 0), true);
        span = std::max(b2.Diagonal().Length(), 1e-12);
    }
    const double areaEps = 1e-14 * span * span;
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        const int k = F.IsQuad() ? 4 : 3;
        int c[4];
        for (int i = 0; i < k; ++i) c[i] = vid[size_t(F.vi[i])];
        for (int t = 0; t + 2 < k; ++t) {
            const ON_2dPoint &A = v2[size_t(c[0])], &B = v2[size_t(c[t + 1])], &C = v2[size_t(c[t + 2])];
            if (std::abs(cross2(A, B, C)) <= areaEps) continue;
            T2 tt{A, B, C, {}};
            tt.box.Set(ON_3dPoint(A.x, A.y, 0), false), tt.box.Set(ON_3dPoint(B.x, B.y, 0), true), tt.box.Set(ON_3dPoint(C.x, C.y, 0), true);
            tris.push_back(tt);
        }
        ON_2dPoint mid(0, 0);
        for (int i = 0; i < k; ++i) mid += v2[size_t(c[i])];
        mid = mid / double(k);
        for (int i = 0; i < k; ++i) {
            const int p = c[i], q = c[(i + 1) % k];
            if (p == q) continue;
            const double s = cross2(v2[size_t(std::min(p, q))], v2[size_t(std::max(p, q))], mid);
            edgeSides[std::minmax(p, q)].push_back(std::abs(s) <= areaEps ? 0 : s > 0 ? 1 : -1);
        }
    }
    // Candidates: open edges, and edges whose faces lie on the same side of them on screen (the shape folds away there).
    std::vector<std::pair<ON_2dPoint, ON_2dPoint>> cand;
    for (const auto& [e, sides] : edgeSides) {
        bool keep = sides.size() != 2;
        if (!keep) keep = sides[0] == 0 || sides[1] == 0 || sides[0] == sides[1];
        if (!keep) continue;
        if (v2[size_t(e.first)].DistanceTo(v2[size_t(e.second)]) <= 1e-12 * span) continue;
        cand.emplace_back(v2[size_t(e.first)], v2[size_t(e.second)]);
    }
    // A grid over the screen for the triangles and the candidates.
    ON_BoundingBox all;
    for (const T2& t : tris) all.Union(t.box);
    if (!all.IsValid()) return out;
    all = grown(all, 1e-9 * span);
    const int G = std::clamp(int(std::sqrt(double(tris.size()) / 2)), 1, 256);
    const double gx = std::max(all.Diagonal().x, 1e-300) / G, gy = std::max(all.Diagonal().y, 1e-300) / G;
    auto cx = [&](double x) { return std::clamp(int((x - all.m_min.x) / gx), 0, G - 1); };
    auto cy = [&](double y) { return std::clamp(int((y - all.m_min.y) / gy), 0, G - 1); };
    std::vector<std::vector<int>> triCells(size_t(G) * size_t(G)), segCells(size_t(G) * size_t(G));
    for (size_t t = 0; t < tris.size(); ++t)
        for (int i = cx(tris[t].box.m_min.x); i <= cx(tris[t].box.m_max.x); ++i)
            for (int j = cy(tris[t].box.m_min.y); j <= cy(tris[t].box.m_max.y); ++j) triCells[size_t(i * G + j)].push_back(int(t));
    for (size_t s = 0; s < cand.size(); ++s) {
        const auto& [a, b] = cand[s];
        for (int i = cx(std::min(a.x, b.x)); i <= cx(std::max(a.x, b.x)); ++i)
            for (int j = cy(std::min(a.y, b.y)); j <= cy(std::max(a.y, b.y)); ++j) segCells[size_t(i * G + j)].push_back(int(s));
    }
    auto covered = [&](const ON_2dPoint& p) {
        if (p.x < all.m_min.x || p.x > all.m_max.x || p.y < all.m_min.y || p.y > all.m_max.y) return false;
        for (int t : triCells[size_t(cx(p.x) * G + cy(p.y))]) {
            const T2& T = tris[size_t(t)];
            const double s0 = cross2(T.a, T.b, p), s1 = cross2(T.b, T.c, p), s2 = cross2(T.c, T.a, p);
            if ((s0 > 0 && s1 > 0 && s2 > 0) || (s0 < 0 && s1 < 0 && s2 < 0)) return true;
        }
        return false;
    };
    // Each candidate split where others cross it; the pieces with the shape on one side only are the outline.
    std::vector<std::pair<ON_3dPoint, ON_3dPoint>> kept;
    const double off = 1e-7 * span;
    std::vector<unsigned> stamp(cand.size(), 0);
    unsigned now = 0;
    for (size_t s = 0; s < cand.size(); ++s) {
        const auto& [a, b] = cand[s];
        std::vector<double> cuts{0, 1};
        ++now;
        for (int i = cx(std::min(a.x, b.x)); i <= cx(std::max(a.x, b.x)); ++i)
            for (int j = cy(std::min(a.y, b.y)); j <= cy(std::max(a.y, b.y)); ++j)
                for (int o : segCells[size_t(i * G + j)]) {
                    if (size_t(o) == s || stamp[size_t(o)] == now) continue;
                    stamp[size_t(o)] = now;
                    double x = 0, y = 0;
                    if (segHit2(a, b, cand[size_t(o)].first, cand[size_t(o)].second, x, y)) cuts.push_back(x);
                }
        std::sort(cuts.begin(), cuts.end());
        ON_2dVector dir = b - a;
        const double len = dir.Length();
        const ON_2dVector side(-dir.y / len, dir.x / len);
        for (size_t k = 0; k + 1 < cuts.size(); ++k) {
            if ((cuts[k + 1] - cuts[k]) * len <= 1e-10 * span) continue;
            const ON_2dPoint p = a + cuts[k] * dir, q = a + cuts[k + 1] * dir, mid = 0.5 * (p + q);
            if (covered(mid + off * side) != covered(mid - off * side))
                kept.emplace_back(ON_3dPoint(p.x, p.y, 0), ON_3dPoint(q.x, q.y, 0));
        }
    }
    for (Chain& c : chainSegments(kept, 1e-9 * span)) {
        // Straight runs merged.
        std::vector<ON_3dPoint> pts;
        const size_t N = c.points.size();
        for (size_t i = 0; i < N; ++i) {
            const bool end = !c.closed && (i == 0 || i + 1 == N);
            if (!end && i > 0 && i + 1 < N) {
                const ON_Line l(pts.back(), c.points[i + 1]);
                if (l.Length() > 0 && l.DistanceTo(c.points[i]) <= 1e-2 * tol && (c.points[i] - pts.back()) * (c.points[i + 1] - c.points[i]) > 0)
                    continue;
            }
            pts.push_back(c.points[i]);
        }
        if (c.closed && pts.size() > 3) {
            // The loop's start too, when it lies on a straight run (drop it and close at the next point).
            const ON_Line l(pts[pts.size() - 2], pts[1]);
            if (l.Length() > 0 && l.DistanceTo(pts[0]) <= 1e-2 * tol && (pts[0] - pts[pts.size() - 2]) * (pts[1] - pts[0]) > 0) {
                pts.erase(pts.begin());
                pts.back() = pts.front();
            }
        }
        Chain c3;
        c3.closed = c.closed;
        for (const ON_3dPoint& p : pts) c3.points.push_back(pl.PointAt(p.x, p.y));
        if (auto pl3 = polylineOf(c3)) out.push_back(std::move(pl3));
    }
    return out;
}

}  // namespace dn

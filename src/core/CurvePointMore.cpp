// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/CurvePointMore.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <optional>
#include <unordered_map>

#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/Meshing.h"
#include "core/Rebuild.h"
#include "core/SubD.h"

namespace dn {

ON_3dVector SightLine::toViewer(const ON_3dPoint& p) const
{
    ON_3dVector v = perspective ? ON_3dVector(eye - p) : -forward;
    if (!v.Unitize()) v = -forward;
    return v;
}

namespace {

// Runs of a mesh's topology edges for which `wanted` holds, each grown from both ends of its first edge; as topology
// vertex indices (a closed run repeats its first vertex at the end).
std::vector<std::vector<int>> edgeRuns(const ON_MeshTopology& top, const std::function<bool(int)>& wanted)
{
    std::vector<std::vector<int>> out;
    const int ne = top.m_tope.Count();
    std::vector<char> take(size_t(ne), 0), used(size_t(ne), 0);
    for (int e = 0; e < ne; ++e) take[size_t(e)] = wanted(e) ? 1 : 0;
    auto nextEdge = [&](int v) {
        const ON_MeshTopologyVertex& tv = top.m_topv[v];
        for (int k = 0; k < tv.m_tope_count; ++k) {
            const int e = tv.m_topei[k];
            if (take[size_t(e)] && !used[size_t(e)]) return e;
        }
        return -1;
    };
    for (int e0 = 0; e0 < ne; ++e0) {
        if (!take[size_t(e0)] || used[size_t(e0)]) continue;
        used[size_t(e0)] = 1;
        std::vector<int> fwd{top.m_tope[e0].m_topvi[0], top.m_tope[e0].m_topvi[1]}, back;
        for (int dir = 0; dir < 2; ++dir) {
            std::vector<int>& run = dir == 0 ? fwd : back;
            int v = dir == 0 ? fwd.back() : fwd.front();
            if (dir == 1 && fwd.size() > 2 && fwd.back() == fwd.front()) break;  // came round already
            for (int e; (e = nextEdge(v)) >= 0;) {
                used[size_t(e)] = 1;
                v = top.m_tope[e].m_topvi[0] == v ? top.m_tope[e].m_topvi[1] : top.m_tope[e].m_topvi[0];
                run.push_back(v);
                if (dir == 0 && v == fwd.front()) break;
            }
        }
        std::vector<int> run(back.rbegin(), back.rend());
        run.insert(run.end(), fwd.begin(), fwd.end());
        out.push_back(std::move(run));
    }
    return out;
}

ON_3dPoint topPoint(const ON_Mesh& m, const ON_MeshTopology& top, int tv)
{
    return ON_3dPoint(m.Vertex(top.m_topv[tv].m_vi[0]));
}

// A face's normal from its corners (a quad's from its diagonals).
ON_3dVector faceNormal(const ON_Mesh& m, int fi)
{
    const ON_MeshFace& f = m.m_F[fi];
    ON_3dVector n = f.IsTriangle()
                        ? ON_CrossProduct(ON_3dPoint(m.Vertex(f.vi[1])) - ON_3dPoint(m.Vertex(f.vi[0])),
                                          ON_3dPoint(m.Vertex(f.vi[2])) - ON_3dPoint(m.Vertex(f.vi[0])))
                        : ON_CrossProduct(ON_3dPoint(m.Vertex(f.vi[2])) - ON_3dPoint(m.Vertex(f.vi[0])),
                                          ON_3dPoint(m.Vertex(f.vi[3])) - ON_3dPoint(m.Vertex(f.vi[1])));
    n.Unitize();
    return n;
}

ON_3dPoint faceCenter(const ON_Mesh& m, int fi)
{
    const ON_MeshFace& f = m.m_F[fi];
    const int n = f.IsTriangle() ? 3 : 4;
    ON_3dVector s(0, 0, 0);
    for (int k = 0; k < n; ++k) s += ON_3dVector(ON_3dPoint(m.Vertex(f.vi[k])));
    return ON_3dPoint(s / n);
}

// Points within `tol` of the line through the first and last.
bool straight(const std::vector<ON_3dPoint>& pts, double tol)
{
    const ON_Line l(pts.front(), pts.back());
    if (l.Length() <= tol) return false;
    for (const auto& p : pts)
        if (l.DistanceTo(p) > tol) return false;
    return true;
}

// A curve through the points: a line when they lie on one, else a cubic through them (closed when the last is the
// first).
std::unique_ptr<ON_Curve> curveThrough(std::vector<ON_3dPoint> pts, double tol)
{
    // Points nearer than tol to the one before are dropped (the interpolation would kink there).
    std::vector<ON_3dPoint> kept;
    for (const auto& p : pts)
        if (kept.empty() || kept.back().DistanceTo(p) > tol) kept.push_back(p);
    const bool closed = kept.size() > 3 && kept.front().DistanceTo(kept.back()) <= tol;
    if (closed) kept.pop_back();
    if (kept.size() < 2) return nullptr;
    if (!closed && (kept.size() == 2 || straight(kept, tol))) return std::make_unique<ON_LineCurve>(kept.front(), kept.back());
    if (closed && kept.size() < 3) return nullptr;
    if (auto c = curveThroughPoints(kept, kept.size() >= 4 || closed ? 3 : 1, closed)) return c;
    ON_Polyline pl;
    for (const auto& p : kept) pl.Append(p);
    if (closed) pl.Append(kept.front());
    return std::make_unique<ON_PolylineCurve>(pl);
}

// The run cut where it turns by more than about 30 degrees (each piece keeps the corner point).
std::vector<std::vector<ON_3dPoint>> cutAtCorners(const std::vector<ON_3dPoint>& run)
{
    std::vector<std::vector<ON_3dPoint>> out(1);
    const bool closed = run.size() > 3 && run.front().DistanceTo(run.back()) < 1e-12;
    const size_t n = run.size();
    std::vector<size_t> corners;
    auto turn = [&](size_t i, size_t a, size_t b) {
        ON_3dVector u = run[i] - run[a], v = run[b] - run[i];
        return u.Unitize() && v.Unitize() && u * v < 0.866;
    };
    for (size_t i = 1; i + 1 < n; ++i)
        if (turn(i, i - 1, i + 1)) corners.push_back(i);
    const bool seamCorner = closed && turn(0, n - 2, 1);
    if (corners.empty()) return {run};
    std::vector<std::vector<ON_3dPoint>> pieces;
    if (closed && !seamCorner) {
        // Start at the first corner and go round.
        std::vector<ON_3dPoint> round;
        for (size_t k = 0; k + 1 < n; ++k) round.push_back(run[(corners[0] + k) % (n - 1)]);
        round.push_back(round.front());
        std::vector<size_t> c2;
        for (size_t c : corners) c2.push_back((c + (n - 1) - corners[0]) % (n - 1));
        std::sort(c2.begin(), c2.end());
        size_t from = 0;
        for (size_t c : c2) {
            if (c == 0) continue;
            pieces.emplace_back(round.begin() + long(from), round.begin() + long(c) + 1);
            from = c;
        }
        pieces.emplace_back(round.begin() + long(from), round.end());
        return pieces;
    }
    size_t from = 0;
    for (size_t c : corners) {
        pieces.emplace_back(run.begin() + long(from), run.begin() + long(c) + 1);
        from = c;
    }
    pieces.emplace_back(run.begin() + long(from), run.end());
    return pieces;
}

// From (u, v) on `s`, Newton steps to where the surface turns edge-on to the viewer (its normal square to the sight);
// false when it does not get there.
bool ontoOutline(const ON_Surface& s, const SightLine& sight, double& u, double& v)
{
    const ON_Interval du = s.Domain(0), dv = s.Domain(1);
    auto g = [&](double a, double b, double& out) {
        ON_3dPoint p;
        ON_3dVector n;
        if (!s.EvNormal(a, b, p, n)) return false;
        out = n * sight.toViewer(p);
        return true;
    };
    const double hu = 1e-6 * du.Length(), hv = 1e-6 * dv.Length();
    for (int it = 0; it < 20; ++it) {
        double f, fu, fv;
        if (!g(u, v, f)) return false;
        if (std::abs(f) < 1e-11) return true;
        if (!g(std::min(u + hu, du[1]), v, fu) || !g(u, std::min(v + hv, dv[1]), fv)) return false;
        const double gu = (fu - f) / (std::min(u + hu, du[1]) - u + 1e-300);
        const double gv = (fv - f) / (std::min(v + hv, dv[1]) - v + 1e-300);
        const double n2 = gu * gu + gv * gv;
        if (!(n2 > 0)) return false;
        u = std::clamp(u - f * gu / n2, du[0], du[1]);
        v = std::clamp(v - f * gv / n2, dv[0], dv[1]);
    }
    double f;
    return g(u, v, f) && std::abs(f) < 1e-8;
}

}  // namespace

// ---------------------------------------------------------------- Silhouette

std::vector<std::unique_ptr<ON_Curve>> silhouetteCurves(const ON_Geometry& g, const SightLine& sight, double tol)
{
    std::vector<std::unique_ptr<ON_Curve>> out;
    ON_Mesh mesh;
    std::vector<MeshSource> sources;
    const ON_Brep* brep = ON_Brep::Cast(&g);
    std::unique_ptr<ON_Brep> converted;
    if (!brep)
        if (const auto* ex = ON_Extrusion::Cast(&g)) {
            converted.reset(ex->BrepForm());
            brep = converted.get();
        }
    if (brep) {
        MeshSettings s;
        s.maxDeviation = tol;
        s.maxAngle = 5;
        mesh = closedMesh(*brep, s, nullptr, &sources);
    } else if (const auto* m = ON_Mesh::Cast(&g)) {
        mesh = *m;
    } else if (const auto* sd = ON_SubD::Cast(&g)) {
        mesh = subdSurfaceMesh(*sd);
    } else {
        return out;
    }
    if (mesh.FaceCount() == 0) return out;
    const ON_MeshTopology& top = mesh.Topology();
    // Each face turned to the viewer or not; its normal from its corners, turned to agree with the vertex normals
    // (which point to the front) where the mesh has them.
    const int nf = mesh.FaceCount();
    std::vector<char> front(size_t(nf), 0);
    const bool haveNormals = mesh.m_N.Count() == mesh.VertexCount();
    for (int fi = 0; fi < nf; ++fi) {
        ON_3dVector n = faceNormal(mesh, fi);
        if (haveNormals) {
            const ON_MeshFace& f = mesh.m_F[fi];
            ON_3dVector vn(0, 0, 0);
            for (int k = 0; k < 4; ++k) vn += ON_3dVector(mesh.m_N[f.vi[k]]);
            if (n * vn < 0) n = -n;
        }
        front[size_t(fi)] = n * sight.toViewer(faceCenter(mesh, fi)) > 1e-9;
    }
    auto brepFaceOf = [&](int fi) { return sources.empty() ? -1 : sources[size_t(mesh.m_F[fi].vi[0])].face; };
    // Outline edges: open ones, and those between a face turned to the viewer and one turned away.
    std::vector<char> smooth(size_t(top.m_tope.Count()), 0);
    auto outline = [&](int e) {
        const ON_MeshTopologyEdge& te = top.m_tope[e];
        if (te.m_topf_count == 1) return true;
        if (te.m_topf_count != 2) return false;
        const int f0 = te.m_topfi[0], f1 = te.m_topfi[1];
        if (front[size_t(f0)] == front[size_t(f1)]) return false;
        smooth[size_t(e)] = brepFaceOf(f0) >= 0 && brepFaceOf(f0) == brepFaceOf(f1);
        return true;
    };
    const auto runs = edgeRuns(top, outline);
    // Points of a surface's own outline (inside one face) moved onto the true outline, once each.
    std::map<int, ON_3dPoint> moved;
    auto pointOf = [&](int tv, bool onFace) {
        const ON_3dPoint p = topPoint(mesh, top, tv);
        if (!onFace || !brep) return p;
        if (auto it = moved.find(tv); it != moved.end()) return it->second;
        ON_3dPoint q = p;
        const MeshSource& src = sources[size_t(top.m_topv[tv].m_vi[0])];
        if (src.face >= 0 && src.face < brep->m_F.Count())
            if (const ON_Surface* s = brep->m_F[src.face].SurfaceOf()) {
                double u = src.uv.x, v = src.uv.y;
                if (ontoOutline(*s, sight, u, v)) {
                    const ON_3dPoint r = s->PointAt(u, v);
                    // Kept only when it stays near (a few cells' worth); far off means it went to another fold.
                    if (r.DistanceTo(p) < 50 * tol + 0.05 * mesh.BoundingBox().Diagonal().Length()) q = r;
                }
            }
        moved[tv] = q;
        return q;
    };
    std::vector<std::unique_ptr<ON_Curve>> pieces;
    for (const auto& run : runs) {
        // Which of the run's vertices sit on a smooth fold (both edges at it inside one face).
        std::vector<ON_3dPoint> pts;
        for (size_t i = 0; i < run.size(); ++i) {
            bool onFace = true;
            const int tv = run[i];
            const ON_MeshTopologyVertex& v = top.m_topv[tv];
            // A vertex is refined when every outline edge at it is a smooth one.
            for (int k = 0; k < v.m_tope_count; ++k) {
                const int e = v.m_topei[k];
                if (outline(e) && !smooth[size_t(e)]) onFace = false;
            }
            pts.push_back(pointOf(tv, onFace));
        }
        if (run.size() > 2 && run.front() == run.back()) pts.back() = pts.front();
        for (auto& piece : cutAtCorners(pts))
            if (auto c = curveThrough(piece, tol)) pieces.push_back(std::move(c));
    }
    return joinAll(std::move(pieces), tol);
}

// ---------------------------------------------------------------- PointGrid

std::vector<ON_3dPoint> pointGrid(const ON_Plane& plane, const ON_3dPoint& base, int rows, int columns, double dx, double dy)
{
    std::vector<ON_3dPoint> out;
    for (int r = 0; r < rows; ++r)
        for (int c = 0; c < columns; ++c) out.push_back(base + (c * dx) * plane.xaxis + (r * dy) * plane.yaxis);
    return out;
}

// ---------------------------------------------------------------- MarkFoci

namespace {

// The unit vector x minimising |M x| for a symmetric 6 x 6 matrix (the eigenvector of its least eigenvalue), by Jacobi.
std::array<double, 6> leastEigenvector(std::array<std::array<double, 6>, 6> a)
{
    std::array<std::array<double, 6>, 6> v{};
    for (int i = 0; i < 6; ++i) v[size_t(i)][size_t(i)] = 1;
    for (int sweep = 0; sweep < 100; ++sweep) {
        double off = 0;
        for (int p = 0; p < 6; ++p)
            for (int q = p + 1; q < 6; ++q) off += a[size_t(p)][size_t(q)] * a[size_t(p)][size_t(q)];
        if (off < 1e-30) break;
        for (int p = 0; p < 6; ++p)
            for (int q = p + 1; q < 6; ++q) {
                const double apq = a[size_t(p)][size_t(q)];
                if (std::abs(apq) < 1e-300) continue;
                const double theta = (a[size_t(q)][size_t(q)] - a[size_t(p)][size_t(p)]) / (2 * apq);
                const double t = (theta >= 0 ? 1 : -1) / (std::abs(theta) + std::sqrt(theta * theta + 1));
                const double c = 1 / std::sqrt(t * t + 1), s = t * c;
                for (int k = 0; k < 6; ++k) {
                    const double akp = a[size_t(k)][size_t(p)], akq = a[size_t(k)][size_t(q)];
                    a[size_t(k)][size_t(p)] = c * akp - s * akq;
                    a[size_t(k)][size_t(q)] = s * akp + c * akq;
                }
                for (int k = 0; k < 6; ++k) {
                    const double apk = a[size_t(p)][size_t(k)], aqk = a[size_t(q)][size_t(k)];
                    a[size_t(p)][size_t(k)] = c * apk - s * aqk;
                    a[size_t(q)][size_t(k)] = s * apk + c * aqk;
                }
                for (int k = 0; k < 6; ++k) {
                    const double vkp = v[size_t(k)][size_t(p)], vkq = v[size_t(k)][size_t(q)];
                    v[size_t(k)][size_t(p)] = c * vkp - s * vkq;
                    v[size_t(k)][size_t(q)] = s * vkp + c * vkq;
                }
            }
    }
    int best = 0;
    for (int i = 1; i < 6; ++i)
        if (a[size_t(i)][size_t(i)] < a[size_t(best)][size_t(best)]) best = i;
    std::array<double, 6> x{};
    for (int k = 0; k < 6; ++k) x[size_t(k)] = v[size_t(k)][size_t(best)];
    return x;
}

}  // namespace

ConicFoci conicFoci(const ON_Curve& c, double tol)
{
    ConicFoci out;
    ON_Plane plane;
    if (!c.IsPlanar(&plane, tol)) return out;
    if (auto* a = ON_ArcCurve::Cast(&c)) {
        out.kind = "circle";
        out.foci = {a->m_arc.Center()};
        return out;
    }
    // Samples in the plane, centred and scaled to about a unit's size.
    const int n = 60;
    std::vector<ON_2dPoint> q;
    ON_2dPoint mid(0, 0);
    for (int i = 0; i <= n; ++i) {
        double x, y;
        plane.ClosestPointTo(c.PointAt(c.Domain().ParameterAt(double(i) / n)), &x, &y);
        q.emplace_back(x, y);
        mid.x += x, mid.y += y;
    }
    mid.x /= q.size(), mid.y /= q.size();
    double scale = 0;
    for (auto& p : q) p.x -= mid.x, p.y -= mid.y, scale = std::max(scale, std::hypot(p.x, p.y));
    if (!(scale > tol)) return out;
    for (auto& p : q) p.x /= scale, p.y /= scale;
    // A x^2 + B x y + C y^2 + D x + E y + F = 0, least squares with the coefficients a unit vector.
    std::array<std::array<double, 6>, 6> m{};
    for (const auto& p : q) {
        const double r[6] = {p.x * p.x, p.x * p.y, p.y * p.y, p.x, p.y, 1};
        for (int i = 0; i < 6; ++i)
            for (int j = 0; j < 6; ++j) m[size_t(i)][size_t(j)] += r[i] * r[j];
    }
    const auto k = leastEigenvector(m);
    const double A = k[0], B = k[1], C = k[2], D = k[3], E = k[4], F = k[5];
    // Every sample must lie on it (distance by the gradient), else it is not a conic.
    for (const auto& p : q) {
        const double val = A * p.x * p.x + B * p.x * p.y + C * p.y * p.y + D * p.x + E * p.y + F;
        const double gx = 2 * A * p.x + B * p.y + D, gy = B * p.x + 2 * C * p.y + E;
        const double gl = std::hypot(gx, gy);
        if (!(gl > 0) || std::abs(val) / gl * scale > tol) return out;
    }
    // The quadratic part's axes: eigenvectors of [[A, B/2], [B/2, C]].
    const double phi = 0.5 * std::atan2(B, A - C);
    const ON_2dVector e1(std::cos(phi), std::sin(phi)), e2(-std::sin(phi), std::cos(phi));
    const double l1 = A * e1.x * e1.x + B * e1.x * e1.y + C * e1.y * e1.y;
    const double l2 = A * e2.x * e2.x + B * e2.x * e2.y + C * e2.y * e2.y;
    auto world = [&](const ON_2dPoint& p) { return plane.PointAt(p.x * scale + mid.x, p.y * scale + mid.y); };
    const double big = std::max(std::abs(l1), std::abs(l2));
    if (!(big > 0)) return out;  // a line
    const double disc = B * B - 4 * A * C;
    if (std::abs(disc) < 1e-7 * big * big || std::min(std::abs(l1), std::abs(l2)) < 1e-5 * big) {
        // A parabola: l (x')^2 + D' x' + E' y' + F = 0, x' along the axis with the curving, y' along the other.
        const bool firstCurves = std::abs(l1) > std::abs(l2);
        const ON_2dVector ex = firstCurves ? e1 : e2, ey = firstCurves ? e2 : e1;
        const double l = firstCurves ? l1 : l2;
        const double Dp = D * ex.x + E * ex.y, Ep = D * ey.x + E * ey.y;
        if (!(std::abs(Ep) > 1e-12)) return out;
        const double h = -Dp / (2 * l);
        const double kk = (Dp * Dp / (4 * l) - F) / Ep;  // (x' - h)^2 = -(Ep / l) (y' - kk)
        const double p4 = -Ep / l;                       // 4 x focal length (signed: the way it opens)
        const double fy = kk + p4 / 4;
        out.kind = "parabola";
        out.foci = {world(ON_2dPoint(h * ex.x + fy * ey.x, h * ex.y + fy * ey.y))};
        return out;
    }
    // Ellipse or hyperbola: the centre, then l1 x'^2 + l2 y'^2 + F' = 0.
    const double det = 4 * A * C - B * B;
    const ON_2dPoint centre((B * E - 2 * C * D) / det, (B * D - 2 * A * E) / det);
    const double Fp = F + 0.5 * (D * centre.x + E * centre.y);
    const double s1 = -Fp / l1, s2 = -Fp / l2;  // the squared half-axes (negative: that axis is imaginary)
    if (s1 > 0 && s2 > 0) {
        const bool firstMajor = s1 >= s2;
        const double a2 = std::max(s1, s2), b2 = std::min(s1, s2);
        const double cf = std::sqrt(std::max(0.0, a2 - b2));
        if (cf * scale <= tol) {
            out.kind = "circle";
            out.foci = {world(centre)};
            return out;
        }
        const ON_2dVector ax = firstMajor ? e1 : e2;
        out.kind = "ellipse";
        out.foci = {world(ON_2dPoint(centre.x + cf * ax.x, centre.y + cf * ax.y)),
                    world(ON_2dPoint(centre.x - cf * ax.x, centre.y - cf * ax.y))};
        return out;
    }
    if (s1 > 0 || s2 > 0) {
        const ON_2dVector ax = s1 > 0 ? e1 : e2;
        const double cf = std::sqrt(std::abs(s1) + std::abs(s2));
        out.kind = "hyperbola";
        out.foci = {world(ON_2dPoint(centre.x + cf * ax.x, centre.y + cf * ax.y)),
                    world(ON_2dPoint(centre.x - cf * ax.x, centre.y - cf * ax.y))};
    }
    return out;
}

// ---------------------------------------------------------------- DrapePt

namespace {

struct Triangle {
    ON_3dPoint a, b, c;
    int target = 0, face = -1;  // the brep face it was meshed from (-1: a mesh or SubD)
};

// Where the ray o + t d meets the triangle (t any sign); nothing when it misses.
std::optional<double> rayTriangle(const ON_3dPoint& o, const ON_3dVector& d, const Triangle& tr)
{
    const ON_3dVector e1 = tr.b - tr.a, e2 = tr.c - tr.a;
    const ON_3dVector p = ON_CrossProduct(d, e2);
    const double det = e1 * p;
    if (std::abs(det) < 1e-18) return std::nullopt;
    const ON_3dVector s = o - tr.a;
    const double u = (s * p) / det;
    if (u < -1e-9 || u > 1 + 1e-9) return std::nullopt;
    const ON_3dVector q = ON_CrossProduct(s, e1);
    const double v = (d * q) / det;
    if (v < -1e-9 || u + v > 1 + 1e-9) return std::nullopt;
    return (e2 * q) / det;
}

// The hit moved onto the face's true surface along the ray (Newton on S(u, v) = o + t d); the hit itself when that fails.
ON_3dPoint ontoSurface(const ON_Surface& s, const ON_3dPoint& o, const ON_3dVector& d, const ON_3dPoint& hit, double t)
{
    // A start near the hit: the nearest of a coarse grid of the surface's points, then the nearest point.
    const ON_Interval du = s.Domain(0), dv = s.Domain(1);
    double u = du.Mid(), v = dv.Mid(), best = 1e300;
    for (int i = 0; i <= 16; ++i)
        for (int j = 0; j <= 16; ++j) {
            const double uu = du.ParameterAt(i / 16.0), vv = dv.ParameterAt(j / 16.0);
            const double dd = s.PointAt(uu, vv).DistanceTo(hit);
            if (dd < best) best = dd, u = uu, v = vv;
        }
    nearestOnSurfaceSeeded(s, hit, u, v);
    for (int it = 0; it < 30; ++it) {
        ON_3dPoint p;
        ON_3dVector su, sv;
        if (!s.Ev1Der(u, v, p, su, sv)) return hit;
        const ON_3dVector r = p - (o + t * d);
        if (r.Length() < 1e-12) break;
        // Solve [su sv -d] [du dv dt] = -r.
        const ON_3dVector c0 = su, c1 = sv, c2 = -d;
        const double det = ON_TripleProduct(c0, c1, c2);
        if (std::abs(det) < 1e-300) return hit;
        const double x0 = ON_TripleProduct(-r, c1, c2) / det;
        const double x1 = ON_TripleProduct(c0, -r, c2) / det;
        const double x2 = ON_TripleProduct(c0, c1, -r) / det;
        u = std::clamp(u + x0, du[0], du[1]);
        v = std::clamp(v + x1, dv[0], dv[1]);
        t += x2;
    }
    const ON_3dPoint p = s.PointAt(u, v);
    const ON_3dPoint onRay = o + t * d;
    if (p.DistanceTo(onRay) > 1e-7 * (1 + p.DistanceTo(ON_3dPoint::Origin))) return hit;
    return p;
}

}  // namespace

std::vector<ON_3dPoint> drapePoints(const std::vector<std::shared_ptr<const ON_Geometry>>& targets, const ON_Plane& plane,
                                    const ON_3dPoint& a, const ON_3dPoint& b, const SightLine& sight, double spacing,
                                    double tol, int* missed)
{
    std::vector<ON_3dPoint> out;
    if (missed) *missed = 0;
    double ax, ay, bx, by;
    plane.ClosestPointTo(a, &ax, &ay);
    plane.ClosestPointTo(b, &bx, &by);
    const double x0 = std::min(ax, bx), x1 = std::max(ax, bx), y0 = std::min(ay, by), y1 = std::max(ay, by);
    if (!(spacing > 0) || x1 - x0 < tol || y1 - y0 < tol) return out;
    const int nx = int(std::floor((x1 - x0) / spacing + 1e-9)) + 1, ny = int(std::floor((y1 - y0) / spacing + 1e-9)) + 1;
    if (double(nx) * ny > 1e6) return out;
    // Every target's triangles (a brep's per face, to land the points on its surface).
    std::vector<Triangle> tris;
    auto addMesh = [&](const DisplayMesh& m, int target, int face) {
        for (const auto& f : m.faces) {
            tris.push_back({m.vertices[size_t(f[0])], m.vertices[size_t(f[1])], m.vertices[size_t(f[2])], target, face});
            if (f[2] != f[3])
                tris.push_back({m.vertices[size_t(f[0])], m.vertices[size_t(f[2])], m.vertices[size_t(f[3])], target, face});
        }
    };
    for (size_t ti = 0; ti < targets.size(); ++ti) {
        const auto& g = targets[ti];
        if (ON_Brep::Cast(g.get())) {
            if (auto faces = cachedFaceMeshes(g))
                for (size_t fi = 0; fi < faces->size(); ++fi) addMesh((*faces)[fi], int(ti), int(fi));
        } else if (auto m = cachedMesh(g)) {
            addMesh(*m, int(ti), -1);
        }
    }
    // Each triangle filed under the grid cells its shadow on the plane (along the rays) covers.
    auto onPlane = [&](const ON_3dPoint& p, double& x, double& y) {
        ON_3dPoint q = p;
        if (sight.perspective) {
            const ON_3dVector d = p - sight.eye;
            const double den = d * plane.zaxis;
            if (std::abs(den) < 1e-12) return false;
            q = sight.eye + ((plane.origin - sight.eye) * plane.zaxis / den) * d;
        }
        plane.ClosestPointTo(q, &x, &y);
        return true;
    };
    std::unordered_map<long long, std::vector<int>> cells;
    auto key = [&](int i, int j) { return (long long)i * 1000003LL + j; };
    for (int k = 0; k < int(tris.size()); ++k) {
        const Triangle& t = tris[size_t(k)];
        double xs[3], ys[3];
        if (!onPlane(t.a, xs[0], ys[0]) || !onPlane(t.b, xs[1], ys[1]) || !onPlane(t.c, xs[2], ys[2])) continue;
        const double lo_x = std::min({xs[0], xs[1], xs[2]}), hi_x = std::max({xs[0], xs[1], xs[2]});
        const double lo_y = std::min({ys[0], ys[1], ys[2]}), hi_y = std::max({ys[0], ys[1], ys[2]});
        const int i0 = std::max(0, int(std::ceil((lo_x - x0) / spacing - 1e-9)));
        const int i1 = std::min(nx - 1, int(std::floor((hi_x - x0) / spacing + 1e-9)));
        const int j0 = std::max(0, int(std::ceil((lo_y - y0) / spacing - 1e-9)));
        const int j1 = std::min(ny - 1, int(std::floor((hi_y - y0) / spacing + 1e-9)));
        for (int i = i0; i <= i1; ++i)
            for (int j = j0; j <= j1; ++j) cells[key(i, j)].push_back(k);
    }
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) {
            const ON_3dPoint g = plane.PointAt(x0 + i * spacing, y0 + j * spacing);
            ON_3dPoint o = g;
            ON_3dVector d = sight.forward;
            if (sight.perspective) {
                o = sight.eye;
                d = g - sight.eye;
                d.Unitize();
            }
            const auto it = cells.find(key(i, j));
            double bestT = 1e300;
            int best = -1;
            if (it != cells.end())
                for (int k : it->second)
                    if (auto t = rayTriangle(o, d, tris[size_t(k)]); t && (!sight.perspective || *t > 0) && *t < bestT)
                        bestT = *t, best = k;
            if (best < 0) {
                if (missed) ++*missed;
                continue;
            }
            const ON_3dPoint hit = o + bestT * d;
            const Triangle& tr = tris[size_t(best)];
            ON_3dPoint p = hit;
            if (tr.face >= 0)
                if (const auto* b = ON_Brep::Cast(targets[size_t(tr.target)].get()); b && tr.face < b->m_F.Count())
                    if (const ON_Surface* s = b->m_F[tr.face].SurfaceOf()) {
                        const ON_3dPoint q = ontoSurface(*s, o, d, hit, bestT);
                        const double cell = std::max({tr.a.DistanceTo(tr.b), tr.b.DistanceTo(tr.c), tr.c.DistanceTo(tr.a)});
                        if (q.DistanceTo(hit) <= cell + tol) p = q;
                    }
            out.push_back(p);
        }
    return out;
}

// ---------------------------------------------------------------- DupMeshEdge

std::vector<std::unique_ptr<ON_Curve>> meshEdgeCurves(const ON_Mesh& m, MeshEdges kind)
{
    std::vector<std::unique_ptr<ON_Curve>> out;
    const ON_MeshTopology& top = m.Topology();
    auto wanted = [&](int e) {
        const ON_MeshTopologyEdge& te = top.m_tope[e];
        if (kind == MeshEdges::All) return true;
        if (te.m_topf_count == 1) return true;
        if (kind == MeshEdges::Naked) return false;
        // Unwelded: the faces' own vertices at the edge differ.
        std::vector<std::vector<int>> per;
        for (int k = 0; k < te.m_topf_count; ++k) {
            const ON_MeshFace& f = m.m_F[te.m_topfi[k]];
            std::vector<int> vs;
            for (int c = 0; c < 4; ++c) {
                const int vi = f.vi[c];
                const int tv = top.m_topv_map[vi];
                if ((tv == te.m_topvi[0] || tv == te.m_topvi[1]) && std::find(vs.begin(), vs.end(), vi) == vs.end())
                    vs.push_back(vi);
            }
            std::sort(vs.begin(), vs.end());
            per.push_back(vs);
        }
        for (size_t k = 1; k < per.size(); ++k)
            if (per[k] != per[0]) return true;
        return false;
    };
    for (const auto& run : edgeRuns(top, wanted)) {
        ON_Polyline pl;
        for (int tv : run) pl.Append(topPoint(m, top, tv));
        if (pl.Count() < 2) continue;
        if (pl.Count() == 2) out.push_back(std::make_unique<ON_LineCurve>(pl[0], pl[1]));
        else out.push_back(std::make_unique<ON_PolylineCurve>(pl));
    }
    return out;
}

// ---------------------------------------------------------------- ExtendDynamic

namespace {

ON_3dVector endTangent(const ON_Curve& c, bool atEnd)
{
    ON_3dVector t = c.TangentAt(atEnd ? c.Domain()[1] : c.Domain()[0]);
    return atEnd ? t : -t;  // pointing out of the curve
}

}  // namespace

double extensionToward(const ON_Curve& c, bool atEnd, const ON_3dPoint& p)
{
    const ON_3dPoint e = atEnd ? c.PointAtEnd() : c.PointAtStart();
    return std::max(0.0, (p - e) * endTangent(c, atEnd));
}

std::unique_ptr<ON_Curve> extendByLength(const ON_Curve& c, bool atEnd, double length, ExtendKind kind, double tol,
                                         std::string& why)
{
    if (c.IsClosed()) {
        why = "A closed curve has no end to extend.";
        return nullptr;
    }
    if (!(length > 0)) {
        why = "The extension must be longer than 0.";
        return nullptr;
    }
    const double t1 = atEnd ? c.Domain()[1] : c.Domain()[0];
    const ON_3dPoint e = c.PointAt(t1);
    const ON_3dVector tan = endTangent(c, atEnd);
    std::unique_ptr<ON_Curve> piece;  // what is added (Line, Arc)
    if (kind == ExtendKind::Arc) {
        ON_3dVector k = c.CurvatureAt(t1);
        const double kl = k.Length();
        if (kl * length > 1e-9) {
            const double r = 1 / kl;
            const ON_3dVector nrm = k / kl;
            const double phi = std::min(length / r, 2 * ON_PI - 1e-6);
            const ON_3dPoint centre = e + r * nrm;
            const ON_3dPoint end = centre - r * std::cos(phi) * nrm + r * std::sin(phi) * tan;
            ON_Arc arc;
            if (arc.Create(e, tan, end)) piece = std::make_unique<ON_ArcCurve>(arc);
        }
        if (!piece) kind = ExtendKind::Line;  // straight at the end: an arc of no curvature is a line
    }
    if (kind == ExtendKind::Line) {
        if (const auto* l = ON_LineCurve::Cast(&c)) {
            ON_Line longer = l->m_line;
            (atEnd ? longer.to : longer.from) = e + length * tan;
            return std::make_unique<ON_LineCurve>(longer);
        }
        piece = std::make_unique<ON_LineCurve>(e, e + length * tan);
    }
    if (piece) {
        if (!atEnd) piece->Reverse();
        auto poly = std::make_unique<ON_PolyCurve>();
        std::unique_ptr<ON_Curve> self(c.DuplicateCurve());
        if (atEnd) {
            poly->Append(self.release());
            poly->Append(piece.release());
        } else {
            poly->Append(piece.release());
            poly->Append(self.release());
        }
        poly->RemoveNesting();
        return poly;
    }
    // Smooth: the curve's own end piece carried on, its parameter found so the added part is `length` long.
    const ON_Interval dom = c.Domain();
    const double speed = std::max(c.DerivativeAt(t1).Length(), 1e-12);
    double dt = length / speed;
    std::unique_ptr<ON_Curve> best;
    for (int it = 0; it < 30; ++it) {
        std::unique_ptr<ON_Curve> k(c.DuplicateCurve());
        const ON_Interval wanted = atEnd ? ON_Interval(dom[0], dom[1] + dt) : ON_Interval(dom[0] - dt, dom[1]);
        if (!k->Extend(wanted)) {
            why = "The curve could not be extended smoothly; try Type=Line.";
            return nullptr;
        }
        const ON_Interval added = atEnd ? ON_Interval(dom[1], k->Domain()[1]) : ON_Interval(k->Domain()[0], dom[0]);
        const double len = arcLength(*k, added[0], added[1]);
        best = std::move(k);
        if (std::abs(len - length) <= 0.01 * tol) break;
        const double s = std::max(best->DerivativeAt(atEnd ? best->Domain()[1] : best->Domain()[0]).Length(), 1e-12);
        dt = std::max(dt + (length - len) / s, 1e-12);
    }
    return best;
}

// ---------------------------------------------------------------- point clouds

namespace {

// Points sorted by x, to find near ones quickly.
struct SortedPoints {
    std::vector<ON_3dPoint> p;
    explicit SortedPoints(std::vector<ON_3dPoint> pts) : p(std::move(pts))
    {
        std::sort(p.begin(), p.end(), [](const ON_3dPoint& a, const ON_3dPoint& b) { return a.x < b.x; });
    }
    // The distance from p[i] to its nearest other point.
    double nearest(size_t i) const
    {
        double best = 1e300;
        for (size_t k = i + 1; k < p.size() && p[k].x - p[i].x < best; ++k) best = std::min(best, p[k].DistanceTo(p[i]));
        for (size_t k = i; k-- > 0 && p[i].x - p[k].x < best;) best = std::min(best, p[k].DistanceTo(p[i]));
        return best;
    }
};

}  // namespace

double averageSpacing(const ON_PointCloud& c)
{
    const int n = c.PointCount();
    if (n < 2) return 0;
    std::vector<ON_3dPoint> pts(c.m_P.Array(), c.m_P.Array() + n);
    const SortedPoints sp(std::move(pts));
    const size_t step = std::max<size_t>(1, size_t(n) / 2000);
    double sum = 0;
    int count = 0;
    for (size_t i = 0; i < size_t(n); i += step) {
        const double d = sp.nearest(i);
        if (d < 1e299 && d > 0) sum += d, ++count;
    }
    return count ? sum / count : 0;
}

CloudSection cloudSection(const ON_PointCloud& c, const ON_Plane& plane, double thickness, double spacing)
{
    CloudSection out;
    if (!(spacing > 0) || !(thickness > 0)) return out;
    // The slab's points, laid on the plane (2D), thinned so none are nearer than half the spacing.
    std::vector<ON_2dPoint> raw;
    for (int i = 0; i < c.PointCount(); ++i) {
        const ON_3dPoint& p = c.m_P[i];
        if (std::abs(plane.DistanceTo(p)) > thickness / 2) continue;
        double x, y;
        plane.ClosestPointTo(p, &x, &y);
        raw.emplace_back(x, y);
    }
    out.points = int(raw.size());
    if (raw.size() < 3) return out;
    const double thin = spacing / 2;
    std::unordered_map<long long, std::vector<int>> grid;
    auto cellOf = [&](const ON_2dPoint& p, int dx = 0, int dy = 0) {
        return (long long)(std::floor(p.x / thin) + dx) * 2000003LL + (long long)(std::floor(p.y / thin) + dy);
    };
    std::vector<ON_2dPoint> pts;
    for (const auto& p : raw) {
        bool near = false;
        for (int dx = -1; dx <= 1 && !near; ++dx)
            for (int dy = -1; dy <= 1 && !near; ++dy)
                if (auto it = grid.find(cellOf(p, dx, dy)); it != grid.end())
                    for (int k : it->second)
                        if (pts[size_t(k)].DistanceTo(p) < thin) near = true;
        if (near) continue;
        grid[cellOf(p)].push_back(int(pts.size()));
        pts.push_back(p);
    }
    // Chained nearest to nearest, a run stopping where the next point is too far.
    const double gap = 3 * spacing;
    const size_t n = pts.size();
    std::vector<char> used(n, 0);
    // Cells of `gap` for the search.
    std::unordered_map<long long, std::vector<int>> cells;
    auto cell = [&](const ON_2dPoint& p, int dx = 0, int dy = 0) {
        return (long long)(std::floor(p.x / gap) + dx) * 2000003LL + (long long)(std::floor(p.y / gap) + dy);
    };
    for (size_t i = 0; i < n; ++i) cells[cell(pts[i])].push_back(int(i));
    auto nearestFree = [&](const ON_2dPoint& p, const ON_2dVector* heading) {
        int best = -1;
        double bd = gap;
        for (int dx = -1; dx <= 1; ++dx)
            for (int dy = -1; dy <= 1; ++dy)
                if (auto it = cells.find(cell(p, dx, dy)); it != cells.end())
                    for (int k : it->second) {
                        if (used[size_t(k)]) continue;
                        double d = pts[size_t(k)].DistanceTo(p);
                        // Going on the way the run goes costs less than turning back.
                        if (heading && d > 0) {
                            const ON_2dVector w = (pts[size_t(k)] - p) / d;
                            if (w * *heading < -0.3) d *= 3;
                        }
                        if (d < bd) bd = d, best = k;
                    }
        return best;
    };
    std::vector<std::vector<ON_2dPoint>> runs;
    std::vector<bool> closedRun;
    for (size_t s = 0; s < n; ++s) {
        if (used[s]) continue;
        used[s] = 1;
        std::vector<ON_2dPoint> fwd{pts[s]}, back;
        for (int dir = 0; dir < 2; ++dir) {
            std::vector<ON_2dPoint>& run = dir == 0 ? fwd : back;
            for (;;) {
                const ON_2dPoint& at = dir == 0 ? fwd.back() : (back.empty() ? fwd.front() : back.back());
                ON_2dVector heading(0, 0);
                bool haveHeading = false;
                if (dir == 0 && fwd.size() >= 2) heading = fwd.back() - fwd[fwd.size() - 2], haveHeading = heading.Unitize();
                if (dir == 1) {
                    const ON_2dPoint& prev = back.size() >= 2 ? back[back.size() - 2] : (back.size() == 1 ? fwd.front() : (fwd.size() > 1 ? fwd[1] : fwd.front()));
                    heading = at - prev, haveHeading = heading.Unitize();
                }
                const int k = nearestFree(at, haveHeading ? &heading : nullptr);
                if (k < 0) break;
                used[size_t(k)] = 1;
                run.push_back(pts[size_t(k)]);
            }
        }
        std::vector<ON_2dPoint> run(back.rbegin(), back.rend());
        run.insert(run.end(), fwd.begin(), fwd.end());
        if (run.size() < 4) continue;  // a few stray points
        const bool closed = run.size() > 5 && run.front().DistanceTo(run.back()) <= gap;
        runs.push_back(std::move(run));
        closedRun.push_back(closed);
    }
    // Each run smoothed (each point the mean of it and its neighbours), thinned to about two spacings apart, and a
    // cubic put through.
    for (size_t r = 0; r < runs.size(); ++r) {
        const auto& run = runs[r];
        const bool closed = closedRun[r];
        const size_t m = run.size();
        std::vector<ON_3dPoint> smooth;
        for (size_t i = 0; i < m; ++i) {
            if (!closed && (i == 0 || i + 1 == m)) {
                smooth.push_back(plane.PointAt(run[i].x, run[i].y));
                continue;
            }
            const ON_2dPoint& a = run[(i + m - 1) % m];
            const ON_2dPoint& b = run[(i + 1) % m];
            smooth.push_back(plane.PointAt((a.x + run[i].x + b.x) / 3, (a.y + run[i].y + b.y) / 3));
        }
        std::vector<ON_3dPoint> kept{smooth.front()};
        for (size_t i = 1; i < m; ++i)
            if (smooth[i].DistanceTo(kept.back()) >= 2 * spacing || (!closed && i + 1 == m)) kept.push_back(smooth[i]);
        if (closed && kept.size() > 3 && kept.back().DistanceTo(kept.front()) < spacing) kept.pop_back();
        std::unique_ptr<ON_Curve> curve;
        if (kept.size() >= (closed ? 3u : 2u)) curve = curveThroughPoints(kept, kept.size() >= 4 ? 3 : 1, closed);
        if (curve) out.curves.push_back(std::move(curve));
    }
    // Breaks: loose ends of the open runs paired, nearest first, when they face each other across a short gap (up to
    // ten times the gap a run may jump); the far ends of a section across an open sheet are no break.
    std::vector<ON_2dPoint> ends;
    for (size_t r = 0; r < runs.size(); ++r)
        if (!closedRun[r]) ends.push_back(runs[r].front()), ends.push_back(runs[r].back());
    std::vector<char> paired(ends.size(), 0);
    for (;;) {
        double bd = 10 * gap;
        int bi = -1, bj = -1;
        for (size_t i = 0; i < ends.size(); ++i)
            for (size_t j = i + 1; j < ends.size(); ++j)
                if (!paired[i] && !paired[j] && ends[i].DistanceTo(ends[j]) < bd) bd = ends[i].DistanceTo(ends[j]), bi = int(i), bj = int(j);
        if (bi < 0) break;
        paired[size_t(bi)] = paired[size_t(bj)] = 1;
        ++out.breaks;
    }
    return out;
}

std::vector<double> cloudContourOffsets(const ON_PointCloud& c, const ON_3dPoint& base, const ON_3dVector& dir, double interval)
{
    std::vector<double> out;
    if (c.PointCount() == 0 || !(interval > 0)) return out;
    double lo = 1e300, hi = -1e300;
    for (int i = 0; i < c.PointCount(); ++i) {
        const double s = (c.m_P[i] - base) * dir;
        lo = std::min(lo, s), hi = std::max(hi, s);
    }
    const double k0 = std::ceil(lo / interval - 1e-9), k1 = std::floor(hi / interval + 1e-9);
    if (k1 - k0 > 100000) return out;
    for (double k = k0; k <= k1; ++k) out.push_back(k * interval);
    return out;
}

}  // namespace dn

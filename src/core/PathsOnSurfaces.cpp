// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "PathsOnSurfaces.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>

#include "core/CrvOnSrf.h"
#include "core/CurveMath.h"
#include "core/SplitIso.h"
#include "core/ThroughPoints.h"

namespace dn {

// ---- ShortPath

struct ShortPathFinder::Impl {
    const ON_BrepFace& face;
    const ON_Surface& s;
    ON_Interval du, dv;
    bool closed[2] = {false, false};
    bool trimmed = false;
    int nu = 0, nv = 0;
    std::vector<ON_3dPoint> P;   // grid points, nu x nv (i * nv + j)
    std::vector<char> ok;        // grid points the face keeps
    // Which of the face is kept, column by column (a fine raster in u): the v intervals inside the trims.
    int cols = 0;
    std::vector<std::vector<ON_Interval>> keep;
    double scale = 1;            // the face's size

    explicit Impl(const ON_BrepFace& f) : face(f), s(*f.SurfaceOf())
    {
        du = s.Domain(0), dv = s.Domain(1);
        closed[0] = s.IsClosed(0), closed[1] = s.IsClosed(1);
        scale = std::max(f.BoundingBox().Diagonal().Length(), 1e-9);
        // Trimmed beyond its own surface's edges?
        if (f.LoopCount() != 1) trimmed = true;
        else if (const ON_BrepLoop* lp = f.OuterLoop())
            for (int i = 0; i < lp->TrimCount(); ++i) trimmed = trimmed || lp->Trim(i)->m_iso == ON_Surface::not_iso;
        // About how far the surface moves along each direction.
        double a = 0, b = 0;
        int n = 0;
        for (int i = 0; i < 7; ++i)
            for (int j = 0; j < 7; ++j) {
                ON_3dPoint Q;
                ON_3dVector Su, Sv;
                if (!s.Ev1Der(du.ParameterAt((i + 0.5) / 7), dv.ParameterAt((j + 0.5) / 7), Q, Su, Sv)) continue;
                a += Su.Length(), b += Sv.Length(), ++n;
            }
        const double Lu = std::max(n ? a / n * du.Length() : 1.0, 1e-12), Lv = std::max(n ? b / n * dv.Length() : 1.0, 1e-12);
        constexpr double kNodes = 6400;
        nu = std::clamp(int(std::lround(std::sqrt(kNodes * Lu / Lv))), 8, 400);
        nv = std::clamp(int(std::lround(kNodes / nu)), 8, 400);
        P.resize(size_t(nu) * size_t(nv));
        ok.assign(P.size(), 1);
        if (trimmed) {
            cols = 4 * nu;
            keep.resize(size_t(cols) + 1);
            for (int c = 0; c <= cols; ++c) keep[size_t(c)] = isoIntervals(face, IsoLine{0, du.ParameterAt(double(c) / cols)});
        }
        for (int i = 0; i < nu; ++i)
            for (int j = 0; j < nv; ++j) {
                const ON_2dPoint q = node(i, j);
                P[idx(i, j)] = s.PointAt(q.x, q.y);
                ok[idx(i, j)] = inside(q.x, q.y);
            }
    }

    size_t idx(int i, int j) const { return size_t(i) * size_t(nv) + size_t(j); }
    ON_2dPoint node(int i, int j) const
    {
        return ON_2dPoint(du.ParameterAt(closed[0] ? double(i) / nu : double(i) / (nu - 1)),
                          dv.ParameterAt(closed[1] ? double(j) / nv : double(j) / (nv - 1)));
    }
    // (u, v) brought into the domain (round a closed direction, clamped in an open one).
    void wrap(double& u, double& v) const
    {
        for (int d = 0; d < 2; ++d) {
            double& x = d == 0 ? u : v;
            const ON_Interval I = d == 0 ? du : dv;
            if (closed[d]) {
                x = I.Min() + std::fmod(x - I.Min(), I.Length());
                if (x < I.Min()) x += I.Length();
            } else {
                x = std::clamp(x, I.Min(), I.Max());
            }
        }
    }
    bool inside(double u, double v) const
    {
        for (int d = 0; d < 2; ++d) {
            const double x = d == 0 ? u : v;
            const ON_Interval I = d == 0 ? du : dv;
            if (!closed[d] && (x < I.Min() - 1e-9 * I.Length() || x > I.Max() + 1e-9 * I.Length())) return false;
        }
        if (!trimmed) return true;
        wrap(u, v);
        // Between two columns: their intervals' ends in between (when they have as many), else the nearer column's.
        const double x = std::clamp(du.NormalizedParameterAt(u) * cols, 0.0, double(cols));
        const int c0 = std::min(int(x), cols - 1), c1 = c0 + 1;
        const double f = x - c0;
        const auto &k0 = keep[size_t(c0)], &k1 = keep[size_t(c1)];
        const double ev = 1e-6 * dv.Length();
        if (k0.size() == k1.size()) {
            for (size_t i = 0; i < k0.size(); ++i) {
                const double lo = (1 - f) * k0[i].Min() + f * k1[i].Min(), hi = (1 - f) * k0[i].Max() + f * k1[i].Max();
                if (v >= lo - ev && v <= hi + ev) return true;
            }
            return false;
        }
        for (const ON_Interval& in : f < 0.5 ? k0 : k1)
            if (v >= in.Min() - ev && v <= in.Max() + ev) return true;
        return false;
    }
    // Whether the straight (u, v) line from p to q stays on what the face keeps.
    bool clear(const ON_2dPoint& p, const ON_2dPoint& q) const
    {
        if (!trimmed) return inside(p.x, p.y) && inside(q.x, q.y);
        const double cu = std::abs(q.x - p.x) / du.Length() * cols, cv = std::abs(q.y - p.y) / dv.Length() * cols;
        const int n = std::clamp(int(std::ceil(2 * std::max(cu, cv))) + 2, 2, 4000);
        for (int k = 0; k <= n; ++k) {
            const ON_2dPoint r = p + (double(k) / n) * (q - p);
            if (!inside(r.x, r.y)) return false;
        }
        return true;
    }
    ON_3dPoint at(ON_2dPoint q) const
    {
        wrap(q.x, q.y);
        return s.PointAt(q.x, q.y);
    }
    // The place on the surface nearest `target`, by Gauss-Newton steps from (u, v) (unwrapped: the surface is
    // evaluated round a closed direction's seam). Each step is halved until it gets nearer.
    ON_2dPoint project(const ON_3dPoint& target, ON_2dPoint uv) const
    {
        double best = at(uv).DistanceTo(target);
        for (int it = 0; it < 12; ++it) {
            double u = uv.x, v = uv.y;
            wrap(u, v);
            ON_3dPoint Q;
            ON_3dVector Su, Sv;
            if (!s.Ev1Der(u, v, Q, Su, Sv)) break;
            const ON_3dVector r = target - Q;
            const double a = Su * Su, b = Su * Sv, c = Sv * Sv, ru = r * Su, rv = r * Sv;
            const double reg = 1e-12 * (a + c) + 1e-300;
            const double det = (a + reg) * (c + reg) - b * b;
            if (!(std::abs(det) > 0)) break;
            ON_2dVector step(((c + reg) * ru - b * rv) / det, ((a + reg) * rv - b * ru) / det);
            bool moved = false;
            for (int h = 0; h < 8; ++h) {
                ON_2dPoint n = uv + step;
                for (int d = 0; d < 2; ++d)
                    if (!closed[d]) {
                        const ON_Interval I = d == 0 ? du : dv;
                        n[d] = std::clamp(n[d], I.Min(), I.Max());
                    }
                const double dist = at(n).DistanceTo(target);
                if (dist < best) {
                    best = dist, uv = n, moved = true;
                    break;
                }
                step *= 0.5;
            }
            if (!moved || step.Length() < 1e-14 * (du.Length() + dv.Length())) break;
        }
        return uv;
    }

    // The grid route: (u, v) places from a to b (unwrapped), empty when there is none.
    std::vector<ON_2dPoint> route(const ON_2dPoint& a, const ON_2dPoint& b) const
    {
        const size_t N = P.size(), S = N, E = N + 1;
        std::vector<double> dist(N + 2, std::numeric_limits<double>::infinity());
        std::vector<int> from(N + 2, -1);
        const ON_3dPoint PA = at(a), PB = at(b);
        auto cellOf = [&](const ON_2dPoint& q, int& i, int& j) {
            i = int(std::floor(du.NormalizedParameterAt(q.x) * (closed[0] ? nu : nu - 1)));
            j = int(std::floor(dv.NormalizedParameterAt(q.y) * (closed[1] ? nv : nv - 1)));
        };
        // The grid points round a place, with the (u, v) of each as seen from it (across a seam).
        auto around = [&](const ON_2dPoint& q, auto visit) {
            int ci = 0, cj = 0;
            cellOf(q, ci, cj);
            for (int di = -1; di <= 2; ++di)
                for (int dj = -1; dj <= 2; ++dj) {
                    int i = ci + di, j = cj + dj;
                    if (closed[0]) i = (i % nu + nu) % nu;
                    else if (i < 0 || i >= nu) continue;
                    if (closed[1]) j = (j % nv + nv) % nv;
                    else if (j < 0 || j >= nv) continue;
                    if (!ok[idx(i, j)]) continue;
                    ON_2dPoint g = node(i, j);
                    if (closed[0] && std::abs(g.x - q.x) > 0.5 * du.Length()) g.x += g.x < q.x ? du.Length() : -du.Length();
                    if (closed[1] && std::abs(g.y - q.y) > 0.5 * dv.Length()) g.y += g.y < q.y ? dv.Length() : -dv.Length();
                    if (clear(q, g)) visit(idx(i, j), g);
                }
        };
        std::vector<std::pair<size_t, double>> toEnd;
        around(b, [&](size_t n, const ON_2dPoint&) { toEnd.emplace_back(n, P[n].DistanceTo(PB)); });
        using Item = std::pair<double, size_t>;
        std::priority_queue<Item, std::vector<Item>, std::greater<Item>> q;
        dist[S] = 0;
        q.push({0, S});
        static const int kSteps[16][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1},
                                          {1, 2}, {2, 1}, {-1, 2}, {-2, 1}, {1, -2}, {2, -1}, {-1, -2}, {-2, -1}};
        // Start and end close together with a clear line between them: straight there.
        {
            int ai = 0, aj = 0, bi = 0, bj = 0;
            cellOf(a, ai, aj), cellOf(b, bi, bj);
            if (std::abs(ai - bi) <= 2 && std::abs(aj - bj) <= 2 && clear(a, b)) {
                dist[E] = PA.DistanceTo(PB);
                from[E] = int(S);
            }
        }
        while (!q.empty()) {
            const auto [d, n] = q.top();
            q.pop();
            if (d > dist[n]) continue;
            if (n == E) break;
            auto relax = [&](size_t m, double w) {
                if (d + w < dist[m]) {
                    dist[m] = d + w, from[m] = int(n);
                    q.push({dist[m], m});
                }
            };
            if (n == S) {
                around(a, [&](size_t m, const ON_2dPoint&) { relax(m, P[m].DistanceTo(PA)); });
                continue;
            }
            const int i = int(n / size_t(nv)), j = int(n % size_t(nv));
            for (const auto& st : kSteps) {
                int ii = i + st[0], jj = j + st[1];
                if (closed[0]) ii = (ii % nu + nu) % nu;
                else if (ii < 0 || ii >= nu) continue;
                if (closed[1]) jj = (jj % nv + nv) % nv;
                else if (jj < 0 || jj >= nv) continue;
                const size_t m = idx(ii, jj);
                if (!ok[m]) continue;
                if (trimmed) {
                    ON_2dPoint g0 = node(i, j), g1 = node(ii, jj);
                    if (closed[0] && std::abs(g1.x - g0.x) > 0.5 * du.Length()) g1.x += g1.x < g0.x ? du.Length() : -du.Length();
                    if (closed[1] && std::abs(g1.y - g0.y) > 0.5 * dv.Length()) g1.y += g1.y < g0.y ? dv.Length() : -dv.Length();
                    if (!clear(g0, g1)) continue;
                }
                relax(m, P[n].DistanceTo(P[m]));
            }
            for (const auto& [m, w] : toEnd)
                if (m == n) relax(E, w);
        }
        if (from[E] < 0) return {};
        std::vector<size_t> chain;
        for (int n = int(E); n >= 0; n = from[size_t(n)]) chain.push_back(size_t(n));
        std::reverse(chain.begin(), chain.end());
        std::vector<ON_2dPoint> uv;
        for (size_t n : chain) {
            ON_2dPoint g = n == S ? a : n == E ? b : node(int(n / size_t(nv)), int(n % size_t(nv)));
            if (!uv.empty()) {  // unwrapped: each place as seen from the one before
                const ON_2dPoint& p = uv.back();
                for (int d = 0; d < 2; ++d) {
                    if (!closed[d]) continue;
                    const double L = d == 0 ? du.Length() : dv.Length();
                    g[d] += L * std::round((p[d] - g[d]) / L);
                }
            }
            uv.push_back(g);
        }
        return uv;
    }

    // The route pulled straight: Gauss-Seidel rounds moving each point to the surface's place nearest the middle of its
    // neighbours (never off what the face keeps), the points doubled between rounds.
    std::vector<ON_2dPoint> straighten(std::vector<ON_2dPoint> uv) const
    {
        if (uv.size() < 2) return uv;
        // A few points to start from, each chord between them clear of the trims.
        std::vector<ON_2dPoint> pts{uv.front()};
        {
            const size_t want = 16, step = std::max<size_t>(1, (uv.size() - 1) / want);
            size_t k = 0;
            while (k + 1 < uv.size()) {
                size_t m = std::min(uv.size() - 1, k + step);
                while (m > k + 1 && !clear(uv[k], uv[m])) --m;
                pts.push_back(uv[m]);
                k = m;
            }
        }
        std::vector<ON_3dPoint> X;
        for (const ON_2dPoint& q : pts) X.push_back(at(q));
        auto okMove = [&](size_t i, const ON_2dPoint& q) {
            return inside(q.x, q.y) && clear(pts[i - 1], q) && clear(q, pts[i + 1]);
        };
        auto sweep = [&]() {
            double moved = 0;
            for (size_t i = 1; i + 1 < pts.size(); ++i) {
                const ON_3dPoint target = 0.5 * (X[i - 1] + X[i + 1]);
                const ON_2dPoint seed = 0.5 * (pts[i - 1] + pts[i + 1]);
                ON_2dPoint q = project(target, okMove(i, seed) ? seed : pts[i]);
                // Off what the face keeps: only part of the way there, or not at all.
                double f = 1;
                while (f > 0.1 && !okMove(i, pts[i] + f * (q - pts[i]))) f *= 0.5;
                if (f <= 0.1) continue;
                q = pts[i] + f * (q - pts[i]);
                const ON_3dPoint nx = at(q);
                moved = std::max(moved, nx.DistanceTo(X[i]));
                pts[i] = q, X[i] = nx;
            }
            return moved;
        };
        int rounds = 400;
        for (;;) {
            for (int r = 0; r < rounds; ++r)
                if (sweep() <= 1e-9 * scale) break;
            if (pts.size() >= 257) break;
            // Twice as many points: one between every two (the middle of their (u, v) line, put on the surface).
            std::vector<ON_2dPoint> np{pts.front()};
            std::vector<ON_3dPoint> nx{X.front()};
            for (size_t i = 1; i < pts.size(); ++i) {
                ON_2dPoint m = 0.5 * (pts[i - 1] + pts[i]);
                const ON_2dPoint pr = project(0.5 * (X[i - 1] + X[i]), m);
                if (inside(pr.x, pr.y) && clear(pts[i - 1], pr) && clear(pr, pts[i])) m = pr;
                np.push_back(m), nx.push_back(at(m));
                np.push_back(pts[i]), nx.push_back(X[i]);
            }
            pts.swap(np), X.swap(nx);
            rounds = 80;
        }
        return pts;
    }
};

ShortPathFinder::ShortPathFinder(const ON_BrepFace& face) : m(std::make_unique<Impl>(face)) {}
ShortPathFinder::~ShortPathFinder() = default;

bool ShortPathFinder::inside(double u, double v) const { return m->inside(u, v); }

std::vector<ON_3dPoint> ShortPathFinder::coarse(const ON_2dPoint& a, const ON_2dPoint& b) const
{
    std::vector<ON_3dPoint> out;
    for (const ON_2dPoint& q : m->route(a, b)) out.push_back(m->at(q));
    return out;
}

std::vector<ON_2dPoint> ShortPathFinder::straightened(const ON_2dPoint& a, const ON_2dPoint& b) const
{
    return m->straighten(m->route(a, b));
}

std::unique_ptr<ON_NurbsCurve> ShortPathFinder::solve(const ON_2dPoint& a, const ON_2dPoint& b, double tol, std::string& why) const
{
    if (!m->inside(a.x, a.y) || !m->inside(b.x, b.y)) {
        why = "A point lies on a part of the surface that is trimmed away.";
        return nullptr;
    }
    if (m->at(a).DistanceTo(m->at(b)) <= tol) {
        why = "The two points are at the same place.";
        return nullptr;
    }
    const auto r = m->route(a, b);
    if (r.size() < 2) {
        why = "No way across the surface joins the two points.";
        return nullptr;
    }
    const std::vector<ON_2dPoint> uv = m->straighten(r);
    // Fitted: a cubic through points evenly along the straightened route (by length), as few as keep it within half
    // the tolerance of the surface and of the route between them.
    std::vector<double> S{0};
    for (size_t i = 1; i < uv.size(); ++i) S.push_back(S.back() + m->at(uv[i]).DistanceTo(m->at(uv[i - 1])));
    const double L = S.back();
    auto uvAt = [&](double x) {
        const size_t i = std::min<size_t>(size_t(std::upper_bound(S.begin(), S.end(), x) - S.begin()), S.size() - 1);
        const size_t j = i == 0 ? 1 : i;
        const double seg = S[j] - S[j - 1], f = seg > 0 ? std::clamp((x - S[j - 1]) / seg, 0.0, 1.0) : 0.0;
        return uv[j - 1] + f * (uv[j] - uv[j - 1]);
    };
    for (int n = 4; n <= 1024; n *= 2) {
        std::vector<ON_3dPoint> pts;
        for (int i = 0; i <= n; ++i) pts.push_back(m->at(uvAt(L * i / n)));
        std::unique_ptr<ON_NurbsCurve> c = curveFromPoints(pts, 3, true, false);
        if (!c) continue;
        if (c->IsLinear(0.5 * tol)) {  // a straight route: a line
            auto line = std::make_unique<ON_NurbsCurve>();
            if (ON_LineCurve(pts.front(), pts.back()).GetNurbForm(*line)) c = std::move(line);
        }
        // The interpolation's parameters are the running distances between the points.
        std::vector<double> T{0};
        for (size_t i = 1; i < pts.size(); ++i) T.push_back(T.back() + pts[i].DistanceTo(pts[i - 1]));
        const ON_Interval dom = c->Domain();
        double dev = 0, devS = 0;
        for (int i = 0; i < n && std::max(dev, devS) <= 0.5 * tol; ++i) {
            const double t = dom.ParameterAt(0.5 * (T[size_t(i)] + T[size_t(i) + 1]) / T.back());
            const ON_3dPoint q = c->PointAt(t);
            const ON_2dPoint g = uvAt(L * (i + 0.5) / n);
            devS = std::max(devS, q.DistanceTo(m->at(m->project(q, g))));  // off the surface
            dev = std::max(dev, q.DistanceTo(m->at(g)));                  // off the route
        }
        dev = std::max(dev, devS);
        if (dev <= 0.5 * tol) return c;
    }
    why = "The path could not be fitted as a curve on the surface.";
    return nullptr;
}

// ---- PolylineOnMesh

namespace {

ON_3dVector faceNormal(const ON_Mesh& m, int f)
{
    const ON_MeshFace& F = m.m_F[f];
    const ON_3dPoint a = m.Vertex(F.vi[0]), b = m.Vertex(F.vi[1]), c = m.Vertex(F.vi[2]), d = m.Vertex(F.vi[3]);
    ON_3dVector n = ON_CrossProduct(c - a, d - b);
    if (!n.Unitize()) n = ON_3dVector::ZeroVector;
    return n;
}

ON_3dPoint nearestOnTri(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c)
{
    const ON_3dVector ab = b - a, ac = c - a, ap = p - a;
    const double d1 = ab * ap, d2 = ac * ap;
    if (d1 <= 0 && d2 <= 0) return a;
    const ON_3dVector bp = p - b;
    const double d3 = ab * bp, d4 = ac * bp;
    if (d3 >= 0 && d4 <= d3) return b;
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + (d1 / (d1 - d3)) * ab;
    const ON_3dVector cp = p - c;
    const double d5 = ab * cp, d6 = ac * cp;
    if (d6 >= 0 && d5 <= d6) return c;
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + (d2 / (d2 - d6)) * ac;
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) return b + ((d4 - d3) / ((d4 - d3) + (d5 - d6))) * (c - b);
    const double den = 1 / (va + vb + vc);
    return a + ab * (vb * den) + ac * (vc * den);
}

// Whether p lies on face f (within eps).
bool faceHas(const ON_Mesh& m, int f, const ON_3dPoint& p, double eps)
{
    const ON_MeshFace& F = m.m_F[f];
    for (int k = 0; k < (F.IsQuad() ? 2 : 1); ++k) {
        const ON_3dPoint a = m.Vertex(F.vi[0]), b = m.Vertex(F.vi[k == 0 ? 1 : 2]), c = m.Vertex(F.vi[k == 0 ? 2 : 3]);
        if (nearestOnTri(p, a, b, c).DistanceTo(p) <= eps) return true;
    }
    return false;
}

// The walk across the mesh along the plane, leaving face fa by its `which`-th crossing edge, to a face holding b.
bool walkPlane(const ON_Mesh& m, const ON_MeshTopology& top, const ON_3dVector& pn, double d, int fa, int which,
               const ON_3dPoint& b, double eps, std::vector<ON_3dPoint>& out)
{
    int f = fa, entered = -1;
    for (int guard = 0; guard < 4 * m.FaceCount() + 8; ++guard) {
        const ON_MeshFace& F = m.m_F[f];
        const int k = F.IsQuad() ? 4 : 3;
        double sd[4];
        ON_3dPoint P[4];
        for (int i = 0; i < k; ++i) {
            P[i] = m.Vertex(F.vi[i]);
            sd[i] = pn * ON_3dVector(P[i]) - d;
            if (sd[i] == 0) sd[i] = 1e-300;
        }
        std::vector<std::pair<int, ON_3dPoint>> cross;  // topological edge, point
        for (int i = 0; i < k; ++i) {
            const int j = (i + 1) % k;
            if ((sd[i] > 0) == (sd[j] > 0)) continue;
            const int tvi = top.m_topv_map[F.vi[i]], tvj = top.m_topv_map[F.vi[j]];
            int edge = -1;
            for (int e = 0; e < 4 && edge < 0; ++e) {
                const int te = top.m_topf[f].m_topei[e];
                if (te < 0) continue;
                const ON_MeshTopologyEdge& E = top.m_tope[te];
                if ((E.m_topvi[0] == tvi && E.m_topvi[1] == tvj) || (E.m_topvi[0] == tvj && E.m_topvi[1] == tvi)) edge = te;
            }
            if (edge < 0) continue;
            // The same point from either face: the edge's own ends in its own order.
            const ON_MeshTopologyEdge& E = top.m_tope[edge];
            const ON_3dPoint e0 = top.TopVertexPoint(E.m_topvi[0]), e1 = top.TopVertexPoint(E.m_topvi[1]);
            const double s0 = pn * ON_3dVector(e0) - d, s1 = pn * ON_3dVector(e1) - d;
            const double t = std::abs(s0 - s1) > 0 ? std::clamp(s0 / (s0 - s1), 0.0, 1.0) : 0.5;
            cross.emplace_back(edge, e0 + t * (e1 - e0));
        }
        int pick = -1;
        if (entered < 0) {
            if (which < int(cross.size())) pick = which;
        } else {
            for (int c = 0; c < int(cross.size()) && pick < 0; ++c)
                if (cross[size_t(c)].first != entered) pick = c;
        }
        if (pick < 0) return false;
        const auto [edge, pt] = cross[size_t(pick)];
        if (out.empty() || out.back().DistanceTo(pt) > 1e-12) out.push_back(pt);
        const ON_MeshTopologyEdge& E = top.m_tope[edge];
        int next = -1;
        for (int i = 0; i < E.m_topf_count; ++i)
            if (E.m_topfi[i] != f) next = E.m_topfi[i];
        if (next < 0) return false;
        if (faceHas(m, next, b, eps)) {
            if (out.back().DistanceTo(b) > 1e-12) out.push_back(b);
            return true;
        }
        f = next, entered = edge;
    }
    return false;
}

double lengthOf(const std::vector<ON_3dPoint>& p)
{
    double L = 0;
    for (size_t i = 1; i < p.size(); ++i) L += p[i].DistanceTo(p[i - 1]);
    return L;
}

}  // namespace

std::vector<ON_3dPoint> pathOnMesh(const ON_Mesh& m, const ON_3dPoint& a, int fa, const ON_3dPoint& b, int fb)
{
    if (fa < 0 || fb < 0 || fa >= m.FaceCount() || fb >= m.FaceCount() || fa == fb) return {a, b};
    const double eps = 1e-9 * (1 + m.BoundingBox().Diagonal().Length());
    // Every face a lies on (it may lie on an edge or a corner, shared by several); one holding b too: straight there.
    std::vector<int> starts;
    for (int f = 0; f < m.FaceCount(); ++f)
        if (f == fa || faceHas(m, f, a, eps)) {
            if (faceHas(m, f, b, eps)) return {a, b};
            starts.push_back(f);
        }
    ON_3dVector nav = faceNormal(m, fa) + faceNormal(m, fb);
    if (nav.Length() < 1e-6) nav = faceNormal(m, fa);
    ON_3dVector pn = ON_CrossProduct(b - a, nav);
    std::vector<ON_3dPoint> best;
    if (pn.Unitize()) {
        const ON_MeshTopology& top = m.Topology();
        const double d = pn * ON_3dVector(a);
        for (int f : starts)
            for (int which = 0; which < 2; ++which) {
                std::vector<ON_3dPoint> pts{a};
                if (walkPlane(m, top, pn, d, f, which, b, eps, pts) && (best.empty() || lengthOf(pts) < lengthOf(best))) best = pts;
            }
    }
    if (!best.empty()) return best;
    // The straight line pulled onto the mesh.
    std::vector<ON_3dPoint> out;
    if (auto c = pullCurveToMesh(ON_LineCurve(a, b), m, 1e-6 * (1 + m.BoundingBox().Diagonal().Length()))) {
        if (const auto* pl = ON_PolylineCurve::Cast(c.get()))
            for (int i = 0; i < pl->PointCount(); ++i) out.push_back(pl->m_pline[i]);
    }
    if (out.size() < 2) out = {a, b};
    out.front() = a, out.back() = b;
    return out;
}

// ---- Catenary

namespace {

// The chain in its vertical plane: x across from a toward b, y up; a at (0, 0), b at (D, H).
struct Hang {
    ON_3dPoint a;
    ON_3dVector h, up;
    double D = 0, H = 0;
    bool ok = false;
    Hang(const ON_3dPoint& A, const ON_3dPoint& B, ON_3dVector down) : a(A)
    {
        if (!down.Unitize()) return;
        up = -down;
        const ON_3dVector ab = B - A;
        H = ab * up;
        h = ab - H * up;
        D = h.Length();
        ok = D > 1e-9 * (1 + ab.Length()) && h.Unitize();
    }
    ON_3dPoint point(double x, double y) const { return a + x * h + y * up; }
};

// y = c + k cosh((x - x0) / k) through both ends with length L (more than the chord).
struct Shape {
    double k = 1, x0 = 0, c = 0, L = 0;
    double y(double x) const { return c + k * std::cosh((x - x0) / k); }
    // x at length s from a along it.
    double xAt(const Hang&, double s) const { return x0 + k * std::asinh(std::sinh(-x0 / k) + s / k); }
};

bool shapeOf(const Hang& g, double L, Shape& sh)
{
    const double need = std::sqrt(std::max(0.0, L * L - g.H * g.H));
    if (!(need > g.D * (1 + 1e-12))) return false;
    // 2k sinh(D / 2k) = need, falling as k grows: halved in log k.
    auto f = [&](double k) {
        const double z = g.D / (2 * k);
        if (z > 700) return std::numeric_limits<double>::infinity();
        return 2 * k * std::sinh(z) - need;
    };
    double lo = std::log(g.D * 1e-6), hi = std::log(g.D * 1e9);
    if (f(std::exp(hi)) > 0) return false;
    for (int it = 0; it < 200; ++it) {
        const double mid = 0.5 * (lo + hi);
        (f(std::exp(mid)) > 0 ? lo : hi) = mid;
    }
    sh.k = std::exp(0.5 * (lo + hi));
    sh.x0 = 0.5 * g.D - sh.k * std::atanh(std::clamp(g.H / L, -1 + 1e-16, 1 - 1e-16));
    sh.c = -sh.k * std::cosh(-sh.x0 / sh.k);
    sh.L = L;
    return true;
}

}  // namespace

std::vector<ON_3dPoint> catenaryPoints(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dVector& down, double length, int n)
{
    const Hang g(a, b, down);
    Shape sh;
    if (!g.ok || n < 1 || !shapeOf(g, length, sh)) return {};
    std::vector<ON_3dPoint> out;
    for (int i = 0; i <= n; ++i) {
        const double x = i == n ? g.D : sh.xAt(g, length * i / n);
        out.push_back(i == 0 ? a : i == n ? b : g.point(x, sh.y(x)));
    }
    return out;
}

std::unique_ptr<ON_NurbsCurve> catenary(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dVector& down, double length,
                                        double tol, std::string& why)
{
    const Hang g(a, b, down);
    if (!g.ok) {
        why = "The ends lie straight above each other; there is no chain to hang.";
        return nullptr;
    }
    Shape sh;
    if (!(length > a.DistanceTo(b) + tol) || !shapeOf(g, length, sh)) {
        why = "The length must be more than the distance between the ends.";
        return nullptr;
    }
    // Interpolated through points evenly along it, more until the curve lies within half the tolerance between them.
    for (int n = 8; n <= 2048; n *= 2) {
        const auto pts = catenaryPoints(a, b, down, length, n);
        auto c = curveFromPoints(pts, 3, true, false);
        if (!c) break;
        double dev = 0, devS = 0;
        for (int i = 0; i < n && std::max(dev, devS) <= 0.5 * tol; ++i) {
            const double x = sh.xAt(g, length * (i + 0.5) / n);
            const ON_3dPoint q = g.point(x, sh.y(x));
            dev = std::max(dev, c->PointAt(closestParameter(*c, q)).DistanceTo(q));
        }
        dev = std::max(dev, devS);
        if (dev <= 0.5 * tol) return c;
    }
    why = "The chain could not be fitted within the tolerance.";
    return nullptr;
}

double catenaryLengthForParameter(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dVector& down, double k, std::string& why)
{
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const Hang g(a, b, down);
    if (!g.ok) {
        why = "The ends lie straight above each other; there is no chain to hang.";
        return nan;
    }
    if (!(k > 0) || !std::isfinite(k)) {
        why = "The parameter must be more than zero.";
        return nan;
    }
    const double z = g.D / (2 * k);
    if (z > 350) {
        why = "That parameter is too small for these ends: the chain would be endless.";
        return nan;
    }
    return std::hypot(2 * k * std::sinh(z), g.H);
}

bool catenaryFromApex(const ON_3dPoint& apex, const ON_3dPoint& end, const ON_3dVector& down, ON_3dPoint& otherEnd, double& length,
                      std::string& why)
{
    ON_3dVector up = -down;
    if (!up.Unitize()) {
        why = "No direction for gravity.";
        return false;
    }
    const ON_3dVector d = end - apex;
    const double dy = d * up;
    const ON_3dVector h = d - dy * up;
    const double dx = h.Length();
    if (!(dx > 1e-9 * (1 + d.Length()))) {
        why = "The end must lie off to the side of the lowest point.";
        return false;
    }
    if (!(dy > 1e-9 * dx)) {
        why = "The end must lie above the lowest point.";
        return false;
    }
    // k (cosh(dx / k) - 1) = dy, falling as k grows: halved in log k.
    auto f = [&](double k) {
        const double z = dx / k;
        if (z > 700) return std::numeric_limits<double>::infinity();
        return k * (std::cosh(z) - 1) - dy;
    };
    double lo = std::log(dx * 1e-6), hi = std::log(dx * 1e9);
    if (f(std::exp(lo)) < 0 || f(std::exp(hi)) > 0) {
        why = "No chain hangs so.";
        return false;
    }
    for (int it = 0; it < 200; ++it) {
        const double mid = 0.5 * (lo + hi);
        (f(std::exp(mid)) > 0 ? lo : hi) = mid;
    }
    const double k = std::exp(0.5 * (lo + hi));
    otherEnd = apex - h + dy * up;
    length = 2 * k * std::sinh(dx / k);
    return true;
}

double catenaryLengthThrough(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dVector& down, const ON_3dPoint& p,
                             std::string& why)
{
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const Hang g(a, b, down);
    if (!g.ok) {
        why = "The ends lie straight above each other; there is no chain to hang.";
        return nan;
    }
    const double xp = (p - a) * g.h, yp = (p - a) * g.up;
    if (!(xp > 1e-9 * g.D && xp < g.D * (1 - 1e-9))) {
        why = "The point must lie between the two ends.";
        return nan;
    }
    if (!(yp < g.H * xp / g.D - 1e-9 * g.D)) {
        why = "The point must lie below the line between the ends.";
        return nan;
    }
    const double chord = std::hypot(g.D, g.H);
    auto yAt = [&](double L, double& y) {
        Shape sh;
        if (!shapeOf(g, L, sh)) return false;
        y = sh.y(xp);
        return true;
    };
    double lo = chord * (1 + 1e-12), hi = chord * 1.01, y = 0;
    for (int it = 0; it < 80; ++it) {
        if (yAt(hi, y) && y < yp) break;
        lo = hi, hi *= 2;
    }
    if (!(yAt(hi, y) && y < yp)) {
        why = "No chain hangs through that point.";
        return nan;
    }
    for (int it = 0; it < 200; ++it) {
        const double mid = 0.5 * (lo + hi);
        double ym = 0;
        if (!yAt(mid, ym)) {
            lo = mid;
            continue;
        }
        (ym > yp ? lo : hi) = mid;
    }
    return 0.5 * (lo + hi);
}

}  // namespace dn

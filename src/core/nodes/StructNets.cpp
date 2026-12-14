// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72G part 2: structural nets. See StructNets.h. Our own code.
#include "core/nodes/StructNets.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <queue>
#include <unordered_map>

#include "core/SplitIso.h"
#include "core/SurfaceTools.h"
#include "core/nodes/MeshCraft.h"

namespace dn::nodes::nets {

namespace {

ON_3dVector unit(ON_3dVector v)
{
    if (!v.Unitize()) return ON_3dVector::ZeroVector;
    return v;
}

ON_3dVector turned(const ON_3dVector& v, const ON_3dVector& axis, double angle)
{
    const double c = std::cos(angle), s = std::sin(angle);
    return v * c + ON_CrossProduct(axis, v) * s + axis * ((axis * v) * (1 - c));
}

long long edgeKey(int a, int b) { return a < b ? ((long long)a << 32) | (unsigned)b : ((long long)b << 32) | (unsigned)a; }

ON_3dPoint closestOnTriangle(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c)
{
    const ON_3dVector ab = b - a, ac = c - a, ap = p - a;
    const double d1 = ab * ap, d2 = ac * ap;
    if (d1 <= 0 && d2 <= 0) return a;
    const ON_3dVector bp = p - b;
    const double d3 = ab * bp, d4 = ac * bp;
    if (d3 >= 0 && d4 <= d3) return b;
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + ab * (d1 / (d1 - d3));
    const ON_3dVector cp = p - c;
    const double d5 = ab * cp, d6 = ac * cp;
    if (d6 >= 0 && d5 <= d6) return c;
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + ac * (d2 / (d2 - d6));
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
    const double den = 1 / (va + vb + vc);
    return a + ab * (vb * den) + ac * (vc * den);
}

// The triangle of `t` nearest p and the point on it.
int nearestTriangle(const PolyMesh& t, const ON_3dPoint& p, ON_3dPoint& at)
{
    double best = ON_DBL_MAX;
    int which = -1;
    for (size_t f = 0; f < t.f.size(); ++f) {
        const auto& fc = t.f[f];
        const ON_3dPoint q = closestOnTriangle(p, t.v[size_t(fc[0])], t.v[size_t(fc[1])], t.v[size_t(fc[2])]);
        const double d = q.DistanceToSquared(p);
        if (d < best) best = d, which = int(f), at = q;
    }
    return which;
}

ON_3dVector triNormal(const PolyMesh& t, int f)
{
    const auto& fc = t.f[size_t(f)];
    return unit(ON_CrossProduct(t.v[size_t(fc[1])] - t.v[size_t(fc[0])], t.v[size_t(fc[2])] - t.v[size_t(fc[0])]));
}

}  // namespace

// ---------------------------------------------------------------- reciprocal frames

ReciprocalResult reciprocal(const PolyMesh& pm, double engagement, double diameter, bool clockwise, int iterations)
{
    ReciprocalResult r;
    const PolyEdges E = polyEdges(pm);
    const size_t nE = E.ends.size();
    const std::vector<ON_3dVector> vn = pointNormals(pm);
    // Round each point, the edges in turn: in each face, the edge out of the corner follows the edge into it.
    std::vector<std::map<int, int>> succ(pm.v.size());
    std::vector<std::map<int, int>> pred(pm.v.size());
    for (size_t f = 0; f < pm.f.size(); ++f) {
        const int n = int(pm.f[f].size());
        for (int i = 0; i < n; ++i) {
            const int v = pm.f[f][size_t(i)];
            const int eOut = E.faceEdge[f][size_t(i)], eIn = E.faceEdge[f][size_t((i - 1 + n) % n)];
            succ[size_t(v)][eOut] = eIn;
            pred[size_t(v)][eIn] = eOut;
        }
    }
    // support[e][end]: the bar the end rests on (-1: none).
    std::vector<std::array<int, 2>> support(nE, {-1, -1});
    for (size_t v = 0; v < pm.v.size(); ++v) {
        if (succ[v].empty()) continue;
        // Start where nothing comes before (an open edge), else anywhere.
        int start = succ[v].begin()->first;
        for (const auto& [e, n] : succ[v])
            if (!pred[v].count(e)) start = e;
        std::vector<int> seq{start};
        bool closed = false;
        for (size_t guard = 0; guard < 64; ++guard) {
            const auto it = succ[v].find(seq.back());
            if (it == succ[v].end()) break;
            if (it->second == start) {
                closed = true;
                break;
            }
            seq.push_back(it->second);
        }
        const int k = int(seq.size());
        if (k < 3) continue;
        ++r.fans;
        for (int j = 0; j < k; ++j) {
            int s = -1;
            if (!clockwise) s = j + 1 < k ? seq[size_t(j + 1)] : (closed ? seq[0] : -1);
            else s = j > 0 ? seq[size_t(j - 1)] : (closed ? seq[size_t(k - 1)] : -1);
            const int e = seq[size_t(j)];
            const int end = E.ends[size_t(e)].first == int(v) ? 0 : 1;
            support[size_t(e)][size_t(end)] = s;
        }
    }
    std::vector<std::array<ON_3dPoint, 2>> bar(nE);
    for (size_t e = 0; e < nE; ++e) bar[e] = {pm.v[size_t(E.ends[e].first)], pm.v[size_t(E.ends[e].second)]};
    const double t = std::clamp(engagement, 0.0, 0.45);
    double size = 0;
    for (const auto& p : pm.v) size = std::max(size, p.DistanceTo(pm.v[0]));
    // A closed mesh rests on nothing: every end on another bar, the whole frame would climb round after round. The
    // first bar's ends are held where they are.
    bool anchored = false;
    for (size_t e = 0; e < nE && !anchored; ++e) anchored = support[e][0] < 0 || support[e][1] < 0;
    if (!anchored && nE > 0) support[0] = {-1, -1};
    for (int it = 0; it < iterations; ++it) {
        std::vector<std::array<ON_3dPoint, 2>>& next = bar;  // in place (Gauss-Seidel): settles in fewer rounds
        double moved = 0;
        for (size_t e = 0; e < nE; ++e)
            for (int end = 0; end < 2; ++end) {
                const int s = support[e][size_t(end)];
                if (s < 0) continue;
                const int v = end == 0 ? E.ends[e].first : E.ends[e].second;
                const int sEnd = E.ends[size_t(s)].first == v ? 0 : 1;
                const ON_3dPoint Sv = bar[size_t(s)][size_t(sEnd)], Sfar = bar[size_t(s)][size_t(1 - sEnd)];
                const ON_3dPoint target = Sv + t * (Sfar - Sv) + vn[size_t(v)] * diameter;
                moved = std::max(moved, target.DistanceTo(next[e][size_t(end)]));
                next[e][size_t(end)] = target;
            }
        r.moved = moved;
        if (moved <= 1e-13 * std::max(size, 1e-9)) break;
    }
    for (size_t e = 0; e < nE; ++e) {
        NetLine l;
        l.line.Append(bar[e][0]);
        l.line.Append(bar[e][1]);
        const ON_3dVector up = unit(vn[size_t(E.ends[e].first)] + vn[size_t(E.ends[e].second)]);
        l.up = {up, up};
        r.bars.push_back(std::move(l));
        for (int end = 0; end < 2; ++end)
            if (support[e][size_t(end)] >= 0) {
                const int v = end == 0 ? E.ends[e].first : E.ends[e].second;
                r.contacts.push_back(bar[e][size_t(end)] - vn[size_t(v)] * (diameter / 2));
            }
    }
    return r;
}

// ---------------------------------------------------------------- Chebyshev nets

namespace {

struct Node {
    bool ok = false;
    ON_3dPoint p;
    double u = 0, v = 0;
};

bool settle(const ON_BrepFace& face, const ON_Surface& s, Node& n)
{
    const ON_Interval du = s.Domain(0), dv = s.Domain(1);
    const double eu = 1e-7 * du.Length(), ev = 1e-7 * dv.Length();
    if (n.u < du.Min() - eu || n.u > du.Max() + eu || n.v < dv.Min() - ev || n.v > dv.Max() + ev) return false;
    if (!insideTrims(face, n.u, n.v)) return false;
    n.p = s.PointAt(n.u, n.v);
    n.ok = true;
    return true;
}

// From P (at u, v) a step `L` along `dir` on the surface.
bool walkStep(const ON_BrepFace& face, const ON_Surface& s, const Node& P, const ON_3dVector& dir, double L, Node& out)
{
    double u = P.u, v = P.v;
    ON_3dPoint target = P.p + dir * L;
    ON_3dPoint Y = P.p;
    for (int k = 0; k < 8; ++k) {
        nearestOnSurfaceNear(s, target, u, v);
        Y = s.PointAt(u, v);
        ON_3dVector d = Y - P.p;
        if (!d.Unitize()) return false;
        target = P.p + d * L;
    }
    // Off the surface: the nearest point stops at the edge, short of the step.
    if (std::fabs(Y.DistanceTo(P.p) - L) > 1e-3 * L) return false;
    // Nor along the edge: the nearest point slides along it, turning the step away from where it was going.
    if (unit(Y - P.p) * dir < 0.7) return false;
    out.u = u, out.v = v;
    return settle(face, s, out);
}

// The point on the surface `L` from both A and B (not C, the fourth corner): Newton in (u, v).
bool compass(const ON_BrepFace& face, const ON_Surface& s, const Node& A, const Node& B, const Node& C, double L, Node& out)
{
    double u = 0.5 * (A.u + B.u), v = 0.5 * (A.v + B.v);
    const ON_3dPoint guess = A.p + (B.p - C.p);
    nearestOnSurfaceNear(s, guess, u, v);
    const ON_Interval du = s.Domain(0), dv = s.Domain(1);
    for (int k = 0; k < 30; ++k) {
        ON_3dPoint S;
        ON_3dVector Su, Sv;
        if (!s.Ev1Der(u, v, S, Su, Sv)) return false;
        const double f1 = (S - A.p) * (S - A.p) - L * L, f2 = (S - B.p) * (S - B.p) - L * L;
        if (std::fabs(f1) < 1e-14 * L * L && std::fabs(f2) < 1e-14 * L * L) break;
        const double a = 2 * ((S - A.p) * Su), b = 2 * ((S - A.p) * Sv), c = 2 * ((S - B.p) * Su), d = 2 * ((S - B.p) * Sv);
        const double det = a * d - b * c;
        if (std::fabs(det) < 1e-300) return false;
        double su = (d * f1 - b * f2) / det, sv = (-c * f1 + a * f2) / det;
        // Damped: no step longer than a tenth of the domain.
        const double lim = 0.1;
        const double ru = std::fabs(su) / (lim * du.Length()), rv = std::fabs(sv) / (lim * dv.Length());
        const double scale = std::max({1.0, ru, rv});
        u -= su / scale, v -= sv / scale;
        u = std::clamp(u, du.Min() - 0.02 * du.Length(), du.Max() + 0.02 * du.Length());
        v = std::clamp(v, dv.Min() - 0.02 * dv.Length(), dv.Max() + 0.02 * dv.Length());
    }
    out.u = u, out.v = v;
    if (!settle(face, s, out)) return false;
    if (std::fabs(out.p.DistanceTo(A.p) - L) > 1e-5 * L || std::fabs(out.p.DistanceTo(B.p) - L) > 1e-5 * L) return false;
    if (out.p.DistanceTo(C.p) < 0.2 * L) return false;
    return true;
}

}  // namespace

ChebyshevResult chebyshev(const ON_BrepFace& face, const ChebyshevOptions& o)
{
    ChebyshevResult r;
    const ON_Surface* sp = face.SurfaceOf();
    if (!sp || !(o.length > 0)) {
        r.why = "Needs a surface and a Length above 0.";
        return r;
    }
    const ON_Surface& s = *sp;
    const int N = std::clamp(o.count, 1, 400);
    const int W = 2 * N + 1;
    std::vector<Node> g(size_t(W) * size_t(W));
    auto at = [&](int i, int j) -> Node& { return g[size_t(i + N) * size_t(W) + size_t(j + N)]; };
    Node start;
    nearestOnSurface(s, o.start, start.u, start.v);
    if (!settle(face, s, start)) {
        r.why = "Start is not over the kept part of the surface.";
        return r;
    }
    at(0, 0) = start;
    ON_3dPoint P;
    ON_3dVector Su, Sv;
    s.Ev1Der(start.u, start.v, P, Su, Sv);
    const ON_3dVector n = unit(s.NormalAt(start.u, start.v));
    ON_3dVector x = unit(Su - (Su * n) * n);
    if (x.IsZero()) x = unit(ON_CrossProduct(n, ON_3dVector::ZAxis));
    const ON_3dVector d1 = unit(turned(x, n, o.angle * ON_PI / 180)), d2 = unit(turned(d1, n, o.between * ON_PI / 180));
    // The two first lines, both ways.
    for (int fam = 0; fam < 2; ++fam)
        for (int sign : {1, -1}) {
            Node prev = start;
            ON_3dVector dir = (fam == 0 ? d1 : d2) * double(sign);
            for (int k = 1; k <= N; ++k) {
                Node nx;
                if (!walkStep(face, s, prev, dir, o.length, nx)) break;
                dir = unit(nx.p - prev.p);
                if (fam == 0) at(sign * k, 0) = nx;
                else at(0, sign * k) = nx;
                prev = nx;
            }
        }
    // Each quadrant, row by row out from the lines.
    for (int si : {1, -1})
        for (int sj : {1, -1})
            for (int a = 1; a <= N; ++a)
                for (int b = 1; b <= N; ++b) {
                    const int i = si * a, j = sj * b;
                    const Node &A = at(i - si, j), &B = at(i, j - sj), &C = at(i - si, j - sj);
                    if (!A.ok || !B.ok || !C.ok) continue;
                    Node X;
                    if (compass(face, s, A, B, C, o.length, X)) at(i, j) = X;
                }
    // Lines, nodes, quads, angles.
    auto up = [&](const Node& q) { return unit(s.NormalAt(q.u, q.v)); };
    std::vector<int> index(g.size(), -1);
    for (int i = -N; i <= N; ++i)
        for (int j = -N; j <= N; ++j)
            if (at(i, j).ok) {
                index[size_t(i + N) * size_t(W) + size_t(j + N)] = int(r.mesh.v.size());
                r.mesh.v.push_back(at(i, j).p);
                r.nodes.push_back(at(i, j).p);
            }
    auto idx = [&](int i, int j) { return index[size_t(i + N) * size_t(W) + size_t(j + N)]; };
    auto lineOut = [&](std::vector<NetLine>& out, bool alongI) {
        for (int c = -N; c <= N; ++c) {
            NetLine cur;
            auto flush = [&] {
                if (cur.line.Count() >= 2) out.push_back(cur);
                cur = NetLine();
            };
            for (int k = -N; k <= N; ++k) {
                const Node& q = alongI ? at(k, c) : at(c, k);
                if (!q.ok) {
                    flush();
                    continue;
                }
                cur.line.Append(q.p);
                cur.up.push_back(up(q));
            }
            flush();
        }
    };
    lineOut(r.warps, true);
    lineOut(r.wefts, false);
    r.minAngle = 180, r.maxAngle = 0;
    for (int i = -N; i < N; ++i)
        for (int j = -N; j < N; ++j) {
            const int a = idx(i, j), b = idx(i + 1, j), c = idx(i + 1, j + 1), d = idx(i, j + 1);
            if (a >= 0 && b >= 0 && c >= 0 && d >= 0) r.mesh.f.push_back({a, b, c, d});
            if (a >= 0 && b >= 0 && d >= 0) {
                const ON_3dVector e1 = unit(r.mesh.v[size_t(b)] - r.mesh.v[size_t(a)]), e2 = unit(r.mesh.v[size_t(d)] - r.mesh.v[size_t(a)]);
                const double ang = std::acos(std::clamp(e1 * e2, -1.0, 1.0)) * 180 / ON_PI;
                r.minAngle = std::min(r.minAngle, ang), r.maxAngle = std::max(r.maxAngle, ang);
            }
            if (a >= 0 && b >= 0) r.worstLength = std::max(r.worstLength, std::fabs(r.mesh.v[size_t(a)].DistanceTo(r.mesh.v[size_t(b)]) - o.length));
            if (a >= 0 && d >= 0) r.worstLength = std::max(r.worstLength, std::fabs(r.mesh.v[size_t(a)].DistanceTo(r.mesh.v[size_t(d)]) - o.length));
        }
    if (r.maxAngle < r.minAngle) r.minAngle = r.maxAngle = 0;
    r.mesh.resetParents();
    // A face facing the surface's way.
    if (!r.mesh.f.empty()) {
        const ON_3dVector fn = faceNormalOf(r.mesh, 0);
        if (fn * n < 0) r.mesh = flipFaces(r.mesh);
    }
    return r;
}

// ---------------------------------------------------------------- stress lines

StressResult stressLines(const ON_BrepFace& face, const StressOptions& o)
{
    StressResult r;
    const ON_Surface* sp = face.SurfaceOf();
    if (!sp) {
        r.why = "Needs a surface.";
        return r;
    }
    const ON_Surface& s = *sp;
    const ON_Interval du = s.Domain(0), dv = s.Domain(1);
    // True lengths along u and v (the average of a few iso lines).
    auto isoLength = [&](int dir) {
        double sum = 0;
        for (int k = 0; k < 5; ++k) {
            const double c = (dir == 0 ? dv : du).ParameterAt((k + 0.5) / 5);
            ON_3dPoint prev;
            for (int i = 0; i <= 24; ++i) {
                const double t = (dir == 0 ? du : dv).ParameterAt(i / 24.0);
                const ON_3dPoint p = dir == 0 ? s.PointAt(t, c) : s.PointAt(c, t);
                if (i) sum += p.DistanceTo(prev);
                prev = p;
            }
        }
        return sum / 5;
    };
    const double Lu = isoLength(0), Lv = isoLength(1);
    if (!(Lu > 0) || !(Lv > 0)) {
        r.why = "The surface has no size.";
        return r;
    }
    const int res = std::clamp(o.resolution, 8, 256);
    const int nu = Lu >= Lv ? res : std::max(8, int(std::lround(res * Lu / Lv)));
    const int nv = Lv >= Lu ? res : std::max(8, int(std::lround(res * Lv / Lu)));
    const double hx = Lu / (nu - 1), hy = Lv / (nv - 1);
    const auto I = [&](int i, int j) { return size_t(j) * size_t(nu) + size_t(i); };
    std::vector<char> mask(size_t(nu) * size_t(nv), 0), held(mask.size(), 0);
    std::vector<ON_3dPoint> pos(mask.size());
    for (int j = 0; j < nv; ++j)
        for (int i = 0; i < nu; ++i) {
            const double u = du.ParameterAt(double(i) / (nu - 1)), v = dv.ParameterAt(double(j) / (nv - 1));
            mask[I(i, j)] = insideTrims(face, u, v) ? 1 : 0;
            pos[I(i, j)] = s.PointAt(u, v);
        }
    auto inside = [&](int i, int j) { return i >= 0 && j >= 0 && i < nu && j < nv && mask[I(i, j)]; };
    for (int j = 0; j < nv; ++j)
        for (int i = 0; i < nu; ++i) {
            if (!mask[I(i, j)]) continue;
            ++r.cells;
            if (o.supports.empty()) {
                held[I(i, j)] = !inside(i - 1, j) || !inside(i + 1, j) || !inside(i, j - 1) || !inside(i, j + 1);
            } else {
                const double reach = 1.01 * std::max(hx, hy);
                for (const ON_3dPoint& q : o.supports)
                    if (q.DistanceTo(pos[I(i, j)]) <= reach) {
                        held[I(i, j)] = 1;
                        break;
                    }
            }
            r.supported += held[I(i, j)];
        }
    if (!r.supported) {
        r.why = "Nothing holds the slab: give Supports on or near it.";
        return r;
    }
    // Poisson by over-relaxed Gauss-Seidel; missing neighbours left out (a free edge).
    const double wx = 1 / (hx * hx), wy = 1 / (hy * hy);
    auto solve = [&](const std::vector<double>& rhs, std::vector<double>& x) {
        x.assign(mask.size(), 0);
        for (int it = 0; it < 6000; ++it) {
            double change = 0, most = 1e-300;
            for (int j = 0; j < nv; ++j)
                for (int i = 0; i < nu; ++i) {
                    const size_t k = I(i, j);
                    if (!mask[k] || held[k]) continue;
                    double sum = 0, diag = 0;
                    if (inside(i - 1, j)) sum += wx * x[I(i - 1, j)], diag += wx;
                    if (inside(i + 1, j)) sum += wx * x[I(i + 1, j)], diag += wx;
                    if (inside(i, j - 1)) sum += wy * x[I(i, j - 1)], diag += wy;
                    if (inside(i, j + 1)) sum += wy * x[I(i, j + 1)], diag += wy;
                    if (!(diag > 0)) continue;
                    const double nx = (sum + rhs[k]) / diag;
                    const double d = 1.85 * (nx - x[k]);
                    x[k] += d;
                    change = std::max(change, std::fabs(d));
                    most = std::max(most, std::fabs(x[k]));
                }
            if (change < 1e-9 * most) break;
        }
    };
    std::vector<double> M, w;
    solve(std::vector<double>(mask.size(), 1.0), M);
    solve(M, w);
    // The Hessian of w at each node (central differences where the neighbours are there, else the nearest node's).
    std::vector<double> ha(mask.size(), 0), hb(mask.size(), 0), hc(mask.size(), 0);
    std::vector<char> has(mask.size(), 0);
    std::queue<std::pair<int, int>> fill;
    for (int j = 0; j < nv; ++j)
        for (int i = 0; i < nu; ++i) {
            if (!inside(i, j)) continue;
            if (!(inside(i - 1, j) && inside(i + 1, j) && inside(i, j - 1) && inside(i, j + 1) && inside(i - 1, j - 1) && inside(i + 1, j + 1) &&
                  inside(i - 1, j + 1) && inside(i + 1, j - 1)))
                continue;
            const size_t k = I(i, j);
            ha[k] = (w[I(i + 1, j)] - 2 * w[k] + w[I(i - 1, j)]) * wx;
            hc[k] = (w[I(i, j + 1)] - 2 * w[k] + w[I(i, j - 1)]) * wy;
            hb[k] = (w[I(i + 1, j + 1)] - w[I(i + 1, j - 1)] - w[I(i - 1, j + 1)] + w[I(i - 1, j - 1)]) / (4 * hx * hy);
            has[k] = 1;
            fill.push({i, j});
        }
    while (!fill.empty()) {
        const auto [i, j] = fill.front();
        fill.pop();
        const int di[4] = {1, -1, 0, 0}, dj[4] = {0, 0, 1, -1};
        for (int q = 0; q < 4; ++q) {
            const int a = i + di[q], b = j + dj[q];
            if (!inside(a, b) || has[I(a, b)]) continue;
            ha[I(a, b)] = ha[I(i, j)], hb[I(a, b)] = hb[I(i, j)], hc[I(a, b)] = hc[I(i, j)];
            has[I(a, b)] = 1;
            fill.push({a, b});
        }
    }
    double scaleH = 1e-300;
    for (size_t k = 0; k < mask.size(); ++k) scaleH = std::max(scaleH, std::fabs(ha[k]) + std::fabs(hb[k]) + std::fabs(hc[k]));
    // The field at a place in grid units (x 0..nu-1, y 0..nv-1): bilinear, all four nodes inside.
    auto tensorAt = [&](double x, double y, double& a, double& b, double& c) {
        const int i = int(std::floor(x)), j = int(std::floor(y));
        if (!inside(i, j) || !inside(i + 1, j) || !inside(i, j + 1) || !inside(i + 1, j + 1)) return false;
        const double fx = x - i, fy = y - j;
        auto mix = [&](const std::vector<double>& f) {
            return (1 - fx) * (1 - fy) * f[I(i, j)] + fx * (1 - fy) * f[I(i + 1, j)] + (1 - fx) * fy * f[I(i, j + 1)] + fx * fy * f[I(i + 1, j + 1)];
        };
        a = mix(ha), b = mix(hb), c = mix(hc);
        return true;
    };
    // A principal direction in true lengths (dx, dy), family 0 the larger curvature.
    auto dirAt = [&](double x, double y, int fam, ON_2dVector& d) {
        double a, b, c;
        if (!tensorAt(x, y, a, b, c)) return false;
        if (std::sqrt((a - c) * (a - c) + 4 * b * b) < 1e-4 * scaleH) return false;  // an umbilic: no direction
        const double th = 0.5 * std::atan2(2 * b, a - c) + (fam == 1 ? ON_PI / 2 : 0);
        d = ON_2dVector(std::cos(th), std::sin(th));
        return true;
    };
    const double spacing = o.spacing > 0 ? o.spacing : 0.125 * std::max(Lu, Lv);
    const double step = 0.4 * std::min(hx, hy);
    // Places drawn, per family, in cells of the spacing (true lengths).
    std::vector<std::unordered_map<long long, std::vector<ON_2dPoint>>> taken(2);
    auto cellKey = [&](const ON_2dPoint& p, double cell) {
        return ((long long)std::floor(p.x / cell) << 32) ^ ((long long)std::floor(p.y / cell) & 0xFFFFFFFF);
    };
    auto near = [&](int fam, const ON_2dPoint& p, double d) {
        const long long cx = (long long)std::floor(p.x / spacing), cy = (long long)std::floor(p.y / spacing);
        for (long long a = -1; a <= 1; ++a)
            for (long long b = -1; b <= 1; ++b) {
                const auto it = taken[size_t(fam)].find(((cx + a) << 32) ^ ((cy + b) & 0xFFFFFFFF));
                if (it == taken[size_t(fam)].end()) continue;
                for (const auto& q : it->second)
                    if (q.DistanceTo(p) < d) return true;
            }
        return false;
    };
    // Seeds: the nodes, the most bent first.
    std::vector<std::pair<double, std::pair<int, int>>> seeds;
    for (int j = 1; j + 1 < nv; ++j)
        for (int i = 1; i + 1 < nu; ++i)
            if (inside(i, j)) seeds.push_back({-M[I(i, j)], {i, j}});
    std::sort(seeds.begin(), seeds.end());
    const double maxLen = 6 * (Lu + Lv);
    for (int fam = 0; fam < 2; ++fam) {
        auto& out = fam == 0 ? r.first : r.second;
        for (const auto& sd : seeds) {
            if (out.size() >= 400) break;
            const ON_2dPoint seed(sd.second.first * hx, sd.second.second * hy);
            if (near(fam, seed, 0.95 * spacing)) continue;
            ON_2dVector d0;
            if (!dirAt(sd.second.first, sd.second.second, fam, d0)) continue;
            std::vector<ON_2dPoint> halves[2];
            for (int side = 0; side < 2; ++side) {
                ON_2dPoint p = seed;
                ON_2dVector prev = side == 0 ? d0 : -d0;
                double len = 0;
                while (len < maxLen) {
                    ON_2dVector d1;
                    if (!dirAt(p.x / hx, p.y / hy, fam, d1)) break;
                    if (d1 * prev < 0) d1 = -d1;
                    const ON_2dPoint mid = p + d1 * (step / 2);
                    ON_2dVector d2;
                    if (!dirAt(mid.x / hx, mid.y / hy, fam, d2)) break;
                    if (d2 * d1 < 0) d2 = -d2;
                    const ON_2dPoint q = p + d2 * step;
                    if (near(fam, q, 0.45 * spacing)) break;
                    halves[side].push_back(q);
                    prev = d2;
                    p = q;
                    len += step;
                    // Back where it began: a loop.
                    if (len > 4 * step && q.DistanceTo(seed) < step) break;
                }
            }
            std::vector<ON_2dPoint> pts(halves[1].rbegin(), halves[1].rend());
            pts.push_back(seed);
            pts.insert(pts.end(), halves[0].begin(), halves[0].end());
            if (double(pts.size()) * step < 1.5 * spacing) continue;
            NetLine l;
            for (size_t k = 0; k < pts.size(); ++k) {
                if (k % 2 && k + 1 != pts.size()) continue;  // every other point (the step is fine)
                const double u = du.ParameterAt(std::clamp(pts[k].x / Lu, 0.0, 1.0)), v = dv.ParameterAt(std::clamp(pts[k].y / Lv, 0.0, 1.0));
                l.line.Append(s.PointAt(u, v));
                l.up.push_back(unit(s.NormalAt(u, v)));
            }
            for (const auto& q : pts) taken[size_t(fam)][cellKey(q, spacing)].push_back(q);
            out.push_back(std::move(l));
        }
    }
    return r;
}

// ---------------------------------------------------------------- paths on meshes

namespace {

struct TriMesh {
    PolyMesh t;
    std::unordered_map<long long, std::vector<int>> edgeTris;
    explicit TriMesh(const PolyMesh& pm) : t(craft::trianglesOf(pm))
    {
        for (size_t f = 0; f < t.f.size(); ++f)
            for (int i = 0; i < 3; ++i) edgeTris[edgeKey(t.f[f][size_t(i)], t.f[f][size_t((i + 1) % 3)])].push_back(int(f));
    }
};

}  // namespace

PathResult shortestPath(const PolyMesh& pm, const ON_3dPoint& a, const ON_3dPoint& b, int steiner)
{
    PathResult r;
    const TriMesh tm(pm);
    const PolyMesh& t = tm.t;
    if (t.f.empty()) {
        r.why = "The mesh has no faces.";
        return r;
    }
    steiner = std::clamp(steiner, 0, 12);
    // Graph nodes: the mesh's points, then points along each edge, then the two ends.
    struct GNode {
        ON_3dPoint p;
        int ea = -1, eb = -1;  // on edge (ea, eb) at t (a point of the mesh: ea only; an end: neither)
        double t = 0;
        int tri = -1;          // an end: its triangle
    };
    std::vector<GNode> nodes;
    for (size_t i = 0; i < t.v.size(); ++i) nodes.push_back({t.v[i], int(i), -1, 0});
    std::unordered_map<long long, int> edgeFirst;
    for (const auto& [key, tris] : tm.edgeTris) {
        const int ea = int(key >> 32), eb = int(key & 0xFFFFFFFF);
        edgeFirst[key] = int(nodes.size());
        for (int k = 1; k <= steiner; ++k) {
            const double s = double(k) / (steiner + 1);
            nodes.push_back({t.v[size_t(ea)] + s * (t.v[size_t(eb)] - t.v[size_t(ea)]), ea, eb, s});
        }
    }
    ON_3dPoint pa, pb;
    const int ta = nearestTriangle(t, a, pa), tb = nearestTriangle(t, b, pb);
    const int ia = int(nodes.size());
    nodes.push_back({pa, -1, -1, 0, ta});
    const int ib = int(nodes.size());
    nodes.push_back({pb, -1, -1, 0, tb});
    auto faceNodes = [&](int f) {
        std::vector<int> out;
        for (int i = 0; i < 3; ++i) {
            const int x = t.f[size_t(f)][size_t(i)], y = t.f[size_t(f)][size_t((i + 1) % 3)];
            out.push_back(x);
            const int first = edgeFirst[edgeKey(x, y)];
            for (int k = 0; k < steiner; ++k) out.push_back(first + k);
        }
        if (f == ta) out.push_back(ia);
        if (f == tb) out.push_back(ib);
        return out;
    };
    // Node -> faces (for the edges of the graph, made as Dijkstra reaches a node).
    std::vector<std::vector<int>> nodeFaces(nodes.size());
    for (size_t f = 0; f < t.f.size(); ++f)
        for (int n : faceNodes(int(f))) nodeFaces[size_t(n)].push_back(int(f));
    std::vector<double> dist(nodes.size(), ON_DBL_MAX);
    std::vector<int> from(nodes.size(), -1);
    using Item = std::pair<double, int>;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> heap;
    dist[size_t(ia)] = 0;
    heap.push({0, ia});
    while (!heap.empty()) {
        const auto [d, n] = heap.top();
        heap.pop();
        if (d > dist[size_t(n)]) continue;
        if (n == ib) break;
        for (int f : nodeFaces[size_t(n)])
            for (int m : faceNodes(f)) {
                if (m == n) continue;
                const double nd = d + nodes[size_t(n)].p.DistanceTo(nodes[size_t(m)].p);
                if (nd < dist[size_t(m)]) {
                    dist[size_t(m)] = nd;
                    from[size_t(m)] = n;
                    heap.push({nd, m});
                }
            }
    }
    if (dist[size_t(ib)] == ON_DBL_MAX) {
        r.why = "Start and End are on parts of the mesh that do not join.";
        return r;
    }
    std::vector<int> route;
    for (int n = ib; n >= 0; n = from[size_t(n)]) route.push_back(n);
    std::reverse(route.begin(), route.end());
    // Slide each point on an edge along it (convex in t: ternary search), round after round. Each segment then runs
    // straight across the face its two ends share, so the length is the path's true length on the mesh.
    std::vector<GNode> path;
    for (int n : route) path.push_back(nodes[size_t(n)]);
    auto slideOne = [&](std::vector<GNode>& pth, size_t i) {
        GNode& g = pth[i];
        if (g.eb < 0) return 0.0;
        const ON_3dPoint A = pth[i - 1].p, B = pth[i + 1].p, E0 = t.v[size_t(g.ea)], E1 = t.v[size_t(g.eb)];
        // |A - P| + |P - B| for P on the edge is least where the edge, A and B unfolded into one plane about the edge,
        // cross: A and B as (along the edge, off it).
        const ON_3dVector e = E1 - E0;
        const double len = e.Length();
        if (!(len > 0)) return 0.0;
        const ON_3dVector u = e / len;
        const double a = (A - E0) * u, b = (B - E0) * u;
        const double ra = ((A - E0) - a * u).Length(), rb = ((B - E0) - b * u).Length();
        const double s = ra + rb > 1e-300 ? a + (b - a) * ra / (ra + rb) : 0.5 * (a + b);
        const double nt = std::clamp(s / len, 0.0, 1.0);
        const ON_3dPoint np = E0 + nt * (E1 - E0);
        const double moved = np.DistanceTo(g.p);
        g.t = nt, g.p = np;
        return moved;
    };
    auto slideAll = [&](std::vector<GNode>& pth, size_t from, size_t to, int rounds) {
        for (int round = 0; round < rounds; ++round) {
            double change = 0;
            for (size_t i = std::max<size_t>(from, 1); i + 1 < pth.size() && i < to; ++i) change = std::max(change, slideOne(pth, i));
            if (change < 1e-14) break;
        }
    };
    // Points of the mesh the route passes through stay put while sliding; one is let go when the path is shorter round
    // it on either side (it was a node of the graph, not a place the geodesic has to pass): new points on the edges
    // fanning out from it between its two neighbours, slid like the rest.
    std::vector<std::vector<int>> pointTris(t.v.size());
    for (size_t f = 0; f < t.f.size(); ++f)
        for (int x : t.f[f]) pointTris[size_t(x)].push_back(int(f));
    auto trisOf = [&](const GNode& g) -> std::vector<int> {
        if (g.ea < 0) return {g.tri};
        if (g.eb < 0) return pointTris[size_t(g.ea)];
        const auto it = tm.edgeTris.find(edgeKey(g.ea, g.eb));
        return it == tm.edgeTris.end() ? std::vector<int>{} : it->second;
    };
    auto pathLength = [](const std::vector<GNode>& pth, size_t a, size_t b) {
        double l = 0;
        for (size_t i = a; i < b; ++i) l += pth[i].p.DistanceTo(pth[i + 1].p);
        return l;
    };
    slideAll(path, 1, path.size(), 200000);
    // A point slid to the end of its edge is at a point of the mesh: it may be let go round it like the others.
    auto toPoints = [&] {
        for (auto& g : path)
            if (g.eb >= 0 && (g.t < 1e-9 || g.t > 1 - 1e-9)) {
                g.ea = g.t < 0.5 ? g.ea : g.eb, g.eb = -1, g.t = 0;
                g.p = t.v[size_t(g.ea)];
            }
        for (size_t i = 1; i + 1 < path.size(); ++i)
            if (path[i].eb < 0 && path[i].ea >= 0 && path[i - 1].eb < 0 && path[i - 1].ea == path[i].ea) path.erase(path.begin() + long(i--));
    };
    for (int pass = 0; pass < 64; ++pass) {
        toPoints();
        bool changed = false;
        for (size_t i = 1; i + 1 < path.size(); ++i) {
            if (path[i].ea < 0 || path[i].eb >= 0) continue;
            const int v = path[i].ea;
            const auto& around = pointTris[size_t(v)];
            std::vector<int> ta, tb;
            for (int x : trisOf(path[i - 1]))
                if (std::find(around.begin(), around.end(), x) != around.end()) ta.push_back(x);
            for (int x : trisOf(path[i + 1]))
                if (std::find(around.begin(), around.end(), x) != around.end()) tb.push_back(x);
            if (ta.empty() || tb.empty()) continue;
            // Both neighbours in one face: straight across it.
            bool shared = false;
            for (int x : ta) shared = shared || std::find(tb.begin(), tb.end(), x) != tb.end();
            if (shared) {
                path.erase(path.begin() + long(i));
                changed = true;
                --i;
                continue;
            }
            const double now = pathLength(path, i - 1, i + 1);
            std::vector<GNode> best;
            double bestLen = now - 1e-12 * std::max(1.0, now);
            for (int way = 0; way < 2; ++way) {
                // Walk round v from ta[0] to a triangle of tb, through the edges (v, w) between.
                std::vector<GNode> fan;
                int cur = ta[0], prevW = -1;
                bool reached = false;
                for (int step = 0; step < 64 && !reached; ++step) {
                    int ws[2], nw = 0;
                    for (int x : t.f[size_t(cur)])
                        if (x != v && nw < 2) ws[nw++] = x;
                    if (nw < 2) break;
                    const int w = prevW < 0 ? ws[way] : (ws[0] == prevW ? ws[1] : ws[0]);
                    const auto it = tm.edgeTris.find(edgeKey(v, w));
                    int next = -1;
                    if (it != tm.edgeTris.end())
                        for (int x : it->second)
                            if (x != cur) next = x;
                    if (next < 0) break;
                    GNode q;
                    q.ea = v, q.eb = w, q.t = 0.1, q.p = t.v[size_t(v)] + 0.1 * (t.v[size_t(w)] - t.v[size_t(v)]);
                    fan.push_back(q);
                    prevW = w;
                    cur = next;
                    reached = std::find(tb.begin(), tb.end(), cur) != tb.end();
                }
                if (!reached || fan.empty()) continue;
                std::vector<GNode> trial{path[i - 1]};
                trial.insert(trial.end(), fan.begin(), fan.end());
                trial.push_back(path[i + 1]);
                slideAll(trial, 1, trial.size() - 1, 200000);
                const double len = pathLength(trial, 0, trial.size() - 1);
                if (len < bestLen) bestLen = len, best = std::vector<GNode>(trial.begin() + 1, trial.end() - 1);
            }
            if (best.empty()) continue;
            path.erase(path.begin() + long(i));
            path.insert(path.begin() + long(i), best.begin(), best.end());
            changed = true;
        }
        if (!changed) break;
        slideAll(path, 1, path.size(), 200000);
    }
    ON_Polyline line;
    for (const auto& g : path)
        if (line.Count() == 0 || line[line.Count() - 1].DistanceTo(g.p) > 1e-12) line.Append(g.p);
    r.path.line = line;
    for (int i = 0; i < line.Count(); ++i) {
        ON_3dPoint q;
        const int f = nearestTriangle(t, line[i], q);
        r.path.up.push_back(f >= 0 ? triNormal(t, f) : ON_3dVector::ZAxis);
    }
    r.length = line.Length();
    r.ok = line.Count() >= 2;
    if (!r.ok) r.why = "Start and End are the same place on the mesh.";
    return r;
}

std::vector<NetLine> geodesicRays(const PolyMesh& pm, const std::vector<ON_3dPoint>& starts, const std::vector<ON_3dVector>& dirs, double length)
{
    std::vector<NetLine> out;
    const TriMesh tm(pm);
    const PolyMesh& t = tm.t;
    if (t.f.empty() || !(length > 0)) return out;
    for (size_t k = 0; k < starts.size(); ++k) {
        ON_3dPoint p;
        int f = nearestTriangle(t, starts[k], p);
        if (f < 0) continue;
        const ON_3dVector given = dirs.empty() ? ON_3dVector::XAxis : dirs[std::min(k, dirs.size() - 1)];
        ON_3dVector n = triNormal(t, f);
        ON_3dVector d = unit(given - (given * n) * n);
        // A start on an edge or a point of the mesh is in several triangles: the one the direction goes into (or, along a
        // crease, where each triangle turns it just outside itself, the nearest, the direction laid along its side).
        {
            const double near = 1e-9 * (1 + ON_3dVector(p).Length());
            double bestOff = ON_DBL_MAX;
            for (size_t g = 0; g < t.f.size(); ++g) {
                const auto& fc = t.f[g];
                const ON_3dPoint A = t.v[size_t(fc[0])], B = t.v[size_t(fc[1])], C = t.v[size_t(fc[2])];
                if (closestOnTriangle(p, A, B, C).DistanceTo(p) > near) continue;
                const ON_3dVector ng = triNormal(t, int(g));
                const ON_3dVector dg = unit(given - (given * ng) * ng);
                if (dg.IsZero()) continue;
                const double eps = 1e-6 * (A.DistanceTo(B) + B.DistanceTo(C) + C.DistanceTo(A));
                const ON_3dPoint q = p + dg * eps;
                const ON_3dPoint in = closestOnTriangle(q, A, B, C);
                const double off = in.DistanceTo(q) / eps;
                const ON_3dVector along = unit(in - p);
                if (off < bestOff && !along.IsZero()) {
                    bestOff = off, f = int(g), n = ng, d = off < 1e-3 ? dg : along;
                    if (off < 1e-3) break;
                }
            }
        }
        if (d.IsZero()) continue;
        NetLine l;
        l.line.Append(p);
        l.up.push_back(n);
        double left = length;
        long long cameFrom = -1;
        for (int guard = 0; guard < 200000 && left > 1e-12; ++guard) {
            const auto& fc = t.f[size_t(f)];
            // Exit: the edge the ray meets first (not the one it came in by).
            double best = ON_DBL_MAX;
            int ex = -1;
            for (int i = 0; i < 3; ++i) {
                const int a = fc[size_t(i)], b = fc[size_t((i + 1) % 3)];
                if (edgeKey(a, b) == cameFrom) continue;
                const ON_3dPoint A = t.v[size_t(a)], B = t.v[size_t(b)];
                // p + s d = A + u (B - A), in the face's plane: solve with cross products about n.
                const ON_3dVector e = B - A;
                const double den = ON_CrossProduct(d, e) * n;
                if (std::fabs(den) < 1e-15) continue;
                const double s = ON_CrossProduct(A - p, e) * n / den;
                const double u = ON_CrossProduct(A - p, d) * n / den;
                if (s > 1e-12 && u >= -1e-9 && u <= 1 + 1e-9 && s < best) best = s, ex = i;
            }
            if (ex < 0) break;
            if (best >= left) {
                p = p + d * left;
                l.line.Append(p);
                l.up.push_back(n);
                break;
            }
            p = p + d * best;
            left -= best;
            l.line.Append(p);
            l.up.push_back(n);
            const int a = fc[size_t(ex)], b = fc[size_t((ex + 1) % 3)];
            const auto it = tm.edgeTris.find(edgeKey(a, b));
            int g = -1;
            if (it != tm.edgeTris.end())
                for (int x : it->second)
                    if (x != f) g = x;
            if (g < 0) break;
            const ON_3dVector n2 = triNormal(t, g);
            const ON_3dVector axis = unit(t.v[size_t(b)] - t.v[size_t(a)]);
            const double ang = std::atan2(ON_CrossProduct(n, n2) * axis, n * n2);
            d = unit(turned(d, axis, ang));
            d = unit(d - (d * n2) * n2);
            n = n2;
            f = g;
            cameFrom = edgeKey(a, b);
            if (d.IsZero()) break;
        }
        if (l.line.Count() >= 2) out.push_back(std::move(l));
    }
    return out;
}

}  // namespace dn::nodes::nets

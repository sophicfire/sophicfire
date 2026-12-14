// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// RetopoDraw (docs/commands/remesh_retopo.md). See RetopoDraw.h.
#include "core/RetopoDraw.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <set>

#include "core/SubD.h"
#include "core/VoxelField.h"

namespace dn {

namespace {

using V3 = ON_3dVector;
using P3 = ON_3dPoint;

V3 anyAcross(const V3& n)
{
    V3 a = std::abs(n.x) < 0.6 ? V3(1, 0, 0) : V3(0, 1, 0);
    a = ON_CrossProduct(n, a);
    a.Unitize();
    return a;
}

V3 normalAt(const TriangleTree& ref, const P3& p)
{
    const auto q = ref.nearest(p);
    return q.triangle >= 0 ? ref.normal(q.triangle) : V3(0, 0, 1);
}

P3 onRef(const TriangleTree& ref, const P3& p)
{
    const auto q = ref.nearest(p);
    return q.triangle >= 0 ? q.point : p;
}

// The closest points of segments p0-p1 and q0-q1: parameters s, t in [0, 1].
double segmentsClosest(const P3& p0, const P3& p1, const P3& q0, const P3& q1, double& s, double& t)
{
    const V3 d1 = p1 - p0, d2 = q1 - q0, r = p0 - q0;
    const double a = d1 * d1, e = d2 * d2, f = d2 * r;
    if (a <= 1e-300 && e <= 1e-300) {
        s = t = 0;
        return p0.DistanceTo(q0);
    }
    if (a <= 1e-300) {
        s = 0;
        t = std::clamp(f / e, 0.0, 1.0);
    } else {
        const double c = d1 * r;
        if (e <= 1e-300) {
            t = 0;
            s = std::clamp(-c / a, 0.0, 1.0);
        } else {
            const double b = d1 * d2, den = a * e - b * b;
            s = den > 1e-300 ? std::clamp((b * f - c * e) / den, 0.0, 1.0) : 0;
            t = (b * s + f) / e;
            if (t < 0) {
                t = 0;
                s = std::clamp(-c / a, 0.0, 1.0);
            } else if (t > 1) {
                t = 1;
                s = std::clamp((b - c) / a, 0.0, 1.0);
            }
        }
    }
    return (p0 + s * d1).DistanceTo(q0 + t * d2);
}

struct UF {
    std::vector<int> p;
    explicit UF(size_t n) : p(n) { std::iota(p.begin(), p.end(), 0); }
    int find(int x)
    {
        while (p[size_t(x)] != x) x = p[size_t(x)] = p[size_t(p[size_t(x)])];
        return x;
    }
    void join(int a, int b) { p[size_t(find(a))] = find(b); }
};

// The signed turn from direction `in` to `out` about n.
double turn(const V3& in, const V3& out, const V3& n) { return std::atan2(ON_CrossProduct(in, out) * n, in * out); }

std::vector<double> arcLengths(const RetopoLine& l)
{
    std::vector<double> s(l.size(), 0);
    for (size_t i = 1; i < l.size(); ++i) s[i] = s[i - 1] + l[i - 1].DistanceTo(l[i]);
    return s;
}

// The point at arc length `at`.
P3 pointAt(const RetopoLine& l, const std::vector<double>& s, double at)
{
    if (l.empty()) return P3::UnsetPoint;
    if (at <= 0) return l.front();
    if (at >= s.back()) return l.back();
    const size_t k = size_t(std::upper_bound(s.begin(), s.end(), at) - s.begin());
    const double seg = s[k] - s[k - 1];
    const double t = seg > 0 ? (at - s[k - 1]) / seg : 0;
    return l[k - 1] + t * (l[k] - l[k - 1]);
}

}  // namespace

RetopoLine retopoPull(const RetopoLine& line, const TriangleTree& ref, double step)
{
    RetopoLine out;
    if (line.empty()) return out;
    out.push_back(onRef(ref, line[0]));
    for (size_t i = 1; i < line.size(); ++i) {
        const double d = line[i - 1].DistanceTo(line[i]);
        const int n = step > 0 ? std::max(1, int(std::ceil(d / step))) : 1;
        for (int k = 1; k <= n; ++k) out.push_back(onRef(ref, line[i - 1] + (double(k) / n) * (line[i] - line[i - 1])));
    }
    return out;
}

RetopoNet retopoNet(const std::vector<RetopoLine>& lines0, const TriangleTree& ref, double tol, bool symmetryX)
{
    RetopoNet net;
    std::vector<RetopoLine> lines;
    for (const auto& l : lines0)
        if (l.size() >= 2) lines.push_back(l);
    if (symmetryX) {
        const size_t n = lines.size();
        for (size_t i = 0; i < n; ++i) {
            bool onPlane = true;
            for (const P3& p : lines[i]) onPlane = onPlane && std::abs(p.x) < tol;
            if (onPlane) continue;
            RetopoLine m = lines[i];
            for (P3& p : m) p.x = -p.x;
            // A line that is its own mirror image (drawn across the plane) is not added twice.
            bool same = true;
            for (const P3& p : m) {
                double d = 1e300;
                for (size_t k = 0; k + 1 < lines[i].size() && d >= tol; ++k) {
                    const V3 v = lines[i][k + 1] - lines[i][k];
                    const double t = std::clamp((p - lines[i][k]) * v / std::max(v * v, 1e-300), 0.0, 1.0);
                    d = std::min(d, p.DistanceTo(lines[i][k] + t * v));
                }
                if (d >= tol) {
                    same = false;
                    break;
                }
            }
            if (same) continue;
            lines.push_back(std::move(m));
        }
    }
    if (lines.empty()) return net;
    std::vector<std::vector<double>> arc;
    std::vector<char> closed;
    for (const auto& l : lines) {
        arc.push_back(arcLengths(l));
        closed.push_back(l.size() > 3 && l.front().DistanceTo(l.back()) < tol && arc.back().back() > 4 * tol ? 1 : 0);
    }
    // Events along the lines: crossings and ends (s: arc length along the line).
    struct Ev {
        int line;
        double s;
        P3 p;
    };
    std::vector<Ev> ev;
    std::vector<ON_BoundingBox> segBox;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (!closed[i]) {
            ev.push_back({int(i), 0, lines[i].front()});
            ev.push_back({int(i), arc[i].back(), lines[i].back()});
        }
    }
    for (size_t i = 0; i < lines.size(); ++i)
        for (size_t j = i; j < lines.size(); ++j) {
            const auto& A = lines[i];
            const auto& B = lines[j];
            ON_BoundingBox ba, bb;
            for (const P3& p : A) ba.Set(p, ba.IsValid());
            for (const P3& p : B) bb.Set(p, bb.IsValid());
            ba.m_min -= V3(tol, tol, tol), ba.m_max += V3(tol, tol, tol);
            if (!ba.Intersection(bb)) continue;
            for (size_t a = 0; a + 1 < A.size(); ++a) {
                ON_BoundingBox sa;
                sa.Set(A[a], false);
                sa.Set(A[a + 1], true);
                sa.m_min -= V3(tol, tol, tol), sa.m_max += V3(tol, tol, tol);
                for (size_t b = (i == j ? a + 1 : 0); b + 1 < B.size(); ++b) {
                    if (B[b].x < sa.m_min.x && B[b + 1].x < sa.m_min.x) continue;
                    if (B[b].x > sa.m_max.x && B[b + 1].x > sa.m_max.x) continue;
                    if (B[b].y < sa.m_min.y && B[b + 1].y < sa.m_min.y) continue;
                    if (B[b].y > sa.m_max.y && B[b + 1].y > sa.m_max.y) continue;
                    if (B[b].z < sa.m_min.z && B[b + 1].z < sa.m_min.z) continue;
                    if (B[b].z > sa.m_max.z && B[b + 1].z > sa.m_max.z) continue;
                    double s, t;
                    const double d = segmentsClosest(A[a], A[a + 1], B[b], B[b + 1], s, t);
                    if (d >= tol) continue;
                    const double sa1 = arc[i][a] + s * (arc[i][a + 1] - arc[i][a]);
                    const double sb1 = arc[j][b] + t * (arc[j][b + 1] - arc[j][b]);
                    if (i == j) {
                        // A line passing near itself: only where it really comes back (not its own neighbouring points).
                        double gap = std::abs(sa1 - sb1);
                        if (closed[i]) gap = std::min(gap, arc[i].back() - gap);
                        if (gap < 4 * tol) continue;
                    }
                    const P3 mid = 0.5 * ((A[a] + s * (A[a + 1] - A[a])) + (B[b] + t * (B[b + 1] - B[b])));
                    ev.push_back({int(i), sa1, mid});
                    ev.push_back({int(j), sb1, mid});
                }
            }
        }
    // Events at one place are one point of the net.
    UF uf(ev.size());
    for (size_t a = 0; a < ev.size(); ++a)
        for (size_t b = a + 1; b < ev.size(); ++b)
            if (ev[a].p.DistanceTo(ev[b].p) < tol) uf.join(int(a), int(b));
    std::map<int, int> nodeOf;
    std::vector<V3> sum;
    std::vector<int> cnt;
    std::vector<int> evNode(ev.size());
    for (size_t a = 0; a < ev.size(); ++a) {
        const int r = uf.find(int(a));
        auto it = nodeOf.find(r);
        if (it == nodeOf.end()) {
            it = nodeOf.emplace(r, int(sum.size())).first;
            sum.push_back(V3(0, 0, 0));
            cnt.push_back(0);
        }
        evNode[a] = it->second;
        sum[size_t(it->second)] += V3(ev[a].p);
        ++cnt[size_t(it->second)];
    }
    std::vector<P3> pts(sum.size());
    for (size_t k = 0; k < pts.size(); ++k) {
        P3 p = onRef(ref, P3(sum[k] / double(cnt[k])));
        if (symmetryX && std::abs(p.x) < tol) p.x = 0;
        pts[k] = p;
    }
    // Edges: between the net points met one after another along each line, with the line's piece between them.
    struct Edge {
        int a, b;
        RetopoLine piece;
    };
    std::vector<Edge> edges;
    std::vector<std::pair<std::pair<int, int>, P3>> have;
    for (size_t i = 0; i < lines.size(); ++i) {
        std::vector<std::pair<double, int>> on;
        for (size_t a = 0; a < ev.size(); ++a)
            if (ev[a].line == int(i)) on.push_back({ev[a].s, evNode[a]});
        std::sort(on.begin(), on.end());
        std::vector<std::pair<double, int>> seq;
        for (const auto& e : on)
            if (seq.empty() || seq.back().second != e.second) seq.push_back(e);
        if (closed[i] && seq.size() >= 2 && seq.front().second == seq.back().second) seq.pop_back();
        const size_t m = seq.size();
        if (m < 2) continue;
        const size_t count = closed[i] ? m : m - 1;
        const double total = arc[i].back();
        for (size_t k = 0; k < count; ++k) {
            const auto& [s0, a] = seq[k];
            const auto& [s1raw, b] = seq[(k + 1) % m];
            if (a == b) continue;
            const double s1 = (closed[i] && k + 1 == m) ? s1raw + total : s1raw;
            RetopoLine piece;
            const int samples = 8;
            for (int q = 0; q <= samples; ++q) {
                double at = s0 + (s1 - s0) * q / samples;
                if (closed[i] && at > total) at -= total;
                piece.push_back(pointAt(lines[i], arc[i], at));
            }
            piece.front() = pts[size_t(a)];
            piece.back() = pts[size_t(b)];
            // The same two points joined twice along the same way (lines drawn over each other) is one edge; joined two
            // different ways (the two halves of a ring between two crossings) two.
            const auto key = std::make_pair(std::min(a, b), std::max(a, b));
            const P3 mid = piece[piece.size() / 2];
            bool twice = false;
            for (const auto& [k2, m2] : have)
                if (k2 == key && m2.DistanceTo(mid) < 4 * tol) twice = true;
            if (twice) continue;
            have.push_back({key, mid});
            edges.push_back({a, b, std::move(piece)});
        }
    }
    // Loose ends taken off, again until there are none.
    std::vector<char> alive(edges.size(), 1);
    for (bool changed = true; changed;) {
        changed = false;
        std::vector<int> deg(pts.size(), 0);
        for (size_t e = 0; e < edges.size(); ++e)
            if (alive[e]) ++deg[size_t(edges[e].a)], ++deg[size_t(edges[e].b)];
        for (size_t e = 0; e < edges.size(); ++e)
            if (alive[e] && (deg[size_t(edges[e].a)] < 2 || deg[size_t(edges[e].b)] < 2)) alive[e] = 0, changed = true;
    }
    // Points kept, renumbered.
    std::vector<int> renum(pts.size(), -1);
    for (size_t e = 0; e < edges.size(); ++e) {
        if (!alive[e]) continue;
        for (int v : {edges[e].a, edges[e].b})
            if (renum[size_t(v)] < 0) {
                renum[size_t(v)] = int(net.pts.size());
                net.pts.push_back(pts[size_t(v)]);
            }
    }
    std::vector<Edge> kept;
    for (size_t e = 0; e < edges.size(); ++e)
        if (alive[e]) {
            Edge E = edges[e];
            E.a = renum[size_t(E.a)];
            E.b = renum[size_t(E.b)];
            net.edges.push_back({E.a, E.b});
            kept.push_back(std::move(E));
        }
    if (kept.empty()) return net;
    // Round each point, its edges in order anticlockwise about the reference's normal there.
    const size_t np = net.pts.size();
    std::vector<V3> nrm(np);
    for (size_t v = 0; v < np; ++v) nrm[v] = normalAt(ref, net.pts[v]);
    // The direction an edge leaves a point by.
    auto leave = [&](size_t e, int from) {
        const RetopoLine& pc = kept[e].piece;
        const auto s = arcLengths(pc);
        const double at = 0.3 * s.back();
        const P3 q = from == kept[e].a ? pointAt(pc, s, at) : pointAt(pc, s, s.back() - at);
        V3 d = q - net.pts[size_t(from)];
        const V3& n = nrm[size_t(from)];
        d -= n * (n * d);
        d.Unitize();
        return d;
    };
    struct Arm {
        double angle;
        int edge;
        int to;
        V3 dir;
    };
    std::vector<std::vector<Arm>> arms(np);
    for (size_t e = 0; e < kept.size(); ++e)
        for (int side = 0; side < 2; ++side) {
            const int from = side ? kept[e].b : kept[e].a, to = side ? kept[e].a : kept[e].b;
            const V3 d = leave(e, from);
            const V3& n = nrm[size_t(from)];
            const V3 b1 = anyAcross(n), b2 = ON_CrossProduct(n, b1);
            arms[size_t(from)].push_back({std::atan2(d * b2, d * b1), int(e), to, d});
        }
    for (auto& a : arms) std::sort(a.begin(), a.end(), [](const Arm& x, const Arm& y) { return x.angle < y.angle; });
    // Cells: each half-edge's cell on its left, found by turning to the next arm clockwise at each point.
    std::set<std::pair<int, int>> used;  // (edge, from)
    for (size_t e = 0; e < kept.size(); ++e)
        for (int side = 0; side < 2; ++side) {
            int from = side ? kept[e].b : kept[e].a;
            int edge = int(e);
            if (used.count({edge, from})) continue;
            std::vector<int> cyc;
            double turning = 0;
            bool ok = true;
            const int startEdge = edge, startFrom = from;
            V3 inDir;
            bool first = true;
            V3 firstOut;
            for (int guard = 0; guard < 4 * int(kept.size()) + 8; ++guard) {
                used.insert({edge, from});
                cyc.push_back(from);
                const int to = kept[size_t(edge)].a == from ? kept[size_t(edge)].b : kept[size_t(edge)].a;
                const V3 outDir = leave(size_t(edge), from);
                if (first) firstOut = outDir, first = false;
                else turning += turn(inDir, outDir, nrm[size_t(from)]);
                inDir = -leave(size_t(edge), to);
                // At `to`: the arm of this edge, then the one before it (clockwise).
                const auto& A = arms[size_t(to)];
                int idx = -1;
                for (size_t k = 0; k < A.size(); ++k)
                    if (A[k].edge == edge && A[k].to == from) idx = int(k);
                if (idx < 0) {
                    ok = false;
                    break;
                }
                const Arm& nx = A[size_t((idx + int(A.size()) - 1) % int(A.size()))];
                edge = nx.edge;
                from = to;
                if (edge == startEdge && from == startFrom) {
                    turning += turn(inDir, firstOut, nrm[size_t(from)]);
                    break;
                }
            }
            if (!ok || cyc.size() < 3) continue;
            std::set<int> distinct(cyc.begin(), cyc.end());
            if (distinct.size() != cyc.size()) continue;
            if (turning <= 0) continue;  // the outside of an open patch (turning the other way round)
            if (cyc.size() <= 4) net.faces.push_back(cyc);
            else net.holes.push_back(cyc);
        }
    return net;
}

std::vector<RetopoLine> retopoStrip(const RetopoLine& stroke0, const TriangleTree& ref, int segments, double width)
{
    std::vector<RetopoLine> out;
    if (stroke0.size() < 2 || segments < 1 || !(width > 0)) return out;
    const auto s = arcLengths(stroke0);
    const double total = s.back();
    if (!(total > 0)) return out;
    // Samples along the stroke: the stations (rung places) and a few between.
    const int between = 4;
    std::vector<double> at;
    for (int k = 0; k <= segments * between; ++k) at.push_back(total * double(k) / double(segments * between));
    auto frame = [&](double a, P3& p, V3& side) {
        p = onRef(ref, pointAt(stroke0, s, a));
        const double e = std::max(total * 1e-3, 1e-9);
        V3 t = pointAt(stroke0, s, std::min(total, a + e)) - pointAt(stroke0, s, std::max(0.0, a - e));
        const V3 n = normalAt(ref, p);
        side = ON_CrossProduct(n, t);
        side.Unitize();
    };
    RetopoLine left, right;
    std::vector<P3> stationL, stationR;
    for (size_t k = 0; k < at.size(); ++k) {
        P3 p;
        V3 side;
        frame(at[k], p, side);
        const P3 l = onRef(ref, p + 0.5 * width * side), r = onRef(ref, p - 0.5 * width * side);
        left.push_back(l);
        right.push_back(r);
        if (k % size_t(between) == 0) stationL.push_back(l), stationR.push_back(r);
    }
    out.push_back(left);
    out.push_back(right);
    for (size_t k = 0; k < stationL.size(); ++k) {
        RetopoLine rung;
        const int n = 6;
        for (int q = 0; q <= n; ++q) {
            const P3 p = stationL[k] + (double(q) / n) * (stationR[k] - stationL[k]);
            rung.push_back(q == 0 ? stationL[k] : q == n ? stationR[k] : onRef(ref, p));
        }
        out.push_back(std::move(rung));
    }
    return out;
}

std::vector<RetopoLine> retopoFill(const RetopoNet& net, const ON_3dPoint& at, const TriangleTree& ref, std::string* why)
{
    // The holes round `at`, seen in the plane across the normal there; the smallest.
    const V3 n = normalAt(ref, at);
    const V3 b1 = anyAcross(n), b2 = ON_CrossProduct(n, b1);
    int best = -1;
    double bestArea = 1e300;
    for (size_t h = 0; h < net.holes.size(); ++h) {
        const auto& cyc = net.holes[h];
        std::vector<ON_2dPoint> q;
        for (int v : cyc) {
            const V3 d = net.pts[size_t(v)] - at;
            q.push_back(ON_2dPoint(d * b1, d * b2));
        }
        bool inside = false;
        double area = 0;
        for (size_t i = 0, j = q.size() - 1; i < q.size(); j = i++) {
            if ((q[i].y > 0) != (q[j].y > 0) && 0 < (q[j].x - q[i].x) * (0 - q[i].y) / (q[j].y - q[i].y) + q[i].x) inside = !inside;
            area += q[j].x * q[i].y - q[i].x * q[j].y;
        }
        area = std::abs(area) / 2;
        if (inside && area < bestArea) best = int(h), bestArea = area;
    }
    if (best < 0) {
        if (why) *why = "No hole there: fill a cell of more than four sides, enclosed by lines.";
        return {};
    }
    const auto& cyc = net.holes[size_t(best)];
    const int k = int(cyc.size());
    if (k % 2) {
        if (why) *why = "The hole has an odd number of edges (" + std::to_string(k) + "); add or take off a crossing on one side.";
        return {};
    }
    auto P = [&](int i) { return net.pts[size_t(cyc[size_t(((i % k) + k) % k)])]; };
    // How sharply the border turns at each point.
    std::vector<double> sharp(static_cast<size_t>(k));
    for (int i = 0; i < k; ++i) {
        V3 a = P(i) - P(i - 1), b = P(i + 1) - P(i);
        a.Unitize();
        b.Unitize();
        sharp[size_t(i)] = std::acos(std::clamp(a * b, -1.0, 1.0));
    }
    const int half = k / 2;
    int bs = 0, ba = 1;
    double bscore = -1;
    for (int s0 = 0; s0 < k; ++s0)
        for (int a = 1; a < half; ++a) {
            const double sc = sharp[size_t(s0)] + sharp[size_t((s0 + a) % k)] + sharp[size_t((s0 + half) % k)] + sharp[size_t((s0 + half + a) % k)];
            if (sc > bscore + 1e-9) bscore = sc, bs = s0, ba = a;
        }
    const int a = ba, b = half - ba, s0 = bs;
    auto B = [&](int i) { return P(s0 + i); };
    auto R = [&](int j) { return P(s0 + a + j); };
    auto T = [&](int i) { return P(s0 + half + a - i); };
    auto L = [&](int j) { return P(s0 + k - j); };
    const P3 c0 = B(0), c1 = B(a), c2 = T(a), c3 = T(0);
    auto G = [&](int i, int j) {
        const double u = double(i) / a, v = double(j) / b;
        const V3 p = (1 - v) * V3(B(i)) + v * V3(T(i)) + (1 - u) * V3(L(j)) + u * V3(R(j)) -
                     ((1 - u) * (1 - v) * V3(c0) + u * (1 - v) * V3(c1) + u * v * V3(c2) + (1 - u) * v * V3(c3));
        return onRef(ref, P3(p));
    };
    auto dense = [&](const std::vector<P3>& pts) {
        RetopoLine l;
        for (size_t i = 0; i < pts.size(); ++i) {
            if (i) {
                for (int q = 1; q < 4; ++q) l.push_back(onRef(ref, pts[i - 1] + (q / 4.0) * (pts[i] - pts[i - 1])));
            }
            l.push_back(pts[i]);
        }
        return l;
    };
    std::vector<RetopoLine> out;
    for (int i = 1; i < a; ++i) {
        std::vector<P3> pts{B(i)};
        for (int j = 1; j < b; ++j) pts.push_back(G(i, j));
        pts.push_back(T(i));
        out.push_back(dense(pts));
    }
    for (int j = 1; j < b; ++j) {
        std::vector<P3> pts{L(j)};
        for (int i = 1; i < a; ++i) pts.push_back(G(i, j));
        pts.push_back(R(j));
        out.push_back(dense(pts));
    }
    return out;
}

ON_Mesh retopoMesh(const RetopoNet& net)
{
    ON_Mesh m;
    for (size_t i = 0; i < net.pts.size(); ++i) m.SetVertex(int(i), net.pts[i]);
    for (const auto& f : net.faces) {
        if (f.size() == 4) m.SetQuad(m.m_F.Count(), f[0], f[1], f[2], f[3]);
        else if (f.size() == 3) m.SetTriangle(m.m_F.Count(), f[0], f[1], f[2]);
    }
    m.Compact();
    m.ComputeVertexNormals();
    return m;
}

std::unique_ptr<ON_SubD> retopoSubD(const RetopoNet& net, std::string* why)
{
    const ON_Mesh m = retopoMesh(net);
    if (m.m_F.Count() == 0) {
        if (why) *why = "No faces: draw lines that cross, enclosing cells of three or four sides.";
        return nullptr;
    }
    return subdFromMesh(m, false, why);
}

}  // namespace dn

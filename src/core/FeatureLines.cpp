// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card FIT-A (docs/commands/fit_to_reference.md): feature lines of a reference mesh. See FeatureLines.h.
#include "core/FeatureLines.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <numeric>
#include <set>
#include <tuple>

#include "core/CurveFit.h"
#include "core/ThroughPoints.h"

namespace dn {

namespace {

using P3 = ON_3dPoint;
using V3 = ON_3dVector;
constexpr double kDeg = 180.0 / ON_PI;

struct Edge {
    int a = 0, b = 0;
    std::vector<int> faces;
    double turn = 0;     // degrees between the faces' normals
    bool convex = true;
    int kind = -1;       // FeatureKind, -1 not a feature
};

double lengthOf(const std::vector<P3>& p, bool closed)
{
    double l = 0;
    for (size_t i = 1; i < p.size(); ++i) l += p[i - 1].DistanceTo(p[i]);
    if (closed && p.size() > 2) l += p.back().DistanceTo(p.front());
    return l;
}

// The chain resampled to n points evenly by length.
std::vector<P3> resample(const std::vector<P3>& p, int n)
{
    std::vector<P3> out;
    if (p.size() < 2 || n < 2) return p;
    std::vector<double> at(p.size(), 0);
    for (size_t i = 1; i < p.size(); ++i) at[i] = at[i - 1] + p[i - 1].DistanceTo(p[i]);
    const double L = at.back();
    if (!(L > 0)) return std::vector<P3>(size_t(n), p.front());
    size_t j = 1;
    for (int k = 0; k < n; ++k) {
        const double t = L * k / (n - 1);
        while (j + 1 < p.size() && at[j] < t) ++j;
        const double seg = at[j] - at[j - 1];
        const double u = seg > 0 ? std::clamp((t - at[j - 1]) / seg, 0.0, 1.0) : 0.0;
        out.push_back(p[j - 1] + u * (p[j] - p[j - 1]));
    }
    return out;
}

double meanApart(const std::vector<P3>& a, const std::vector<P3>& b)
{
    double s = 0;
    for (size_t i = 0; i < a.size() && i < b.size(); ++i) s += a[i].DistanceTo(b[i]);
    return a.empty() ? 1e300 : s / double(a.size());
}

// The turn (degrees) of a chain at point i (0 at an open chain's ends).
double turnAt(const std::vector<P3>& p, bool closed, size_t i)
{
    const size_t n = p.size();
    if (n < 3 || (!closed && (i == 0 || i + 1 == n))) return 0;
    V3 a = p[i] - p[(i + n - 1) % n], b = p[(i + 1) % n] - p[i];
    if (!a.Unitize() || !b.Unitize()) return 0;
    return std::acos(std::clamp(a * b, -1.0, 1.0)) * 180.0 / ON_PI;
}

// Kinks of a raw chain: turning at least `angle` and at least twice as much as every other point within a few points
// (or a short distance) each way, so a faceted round part (every point turning alike) has none.
std::vector<size_t> kinksOf(const std::vector<P3>& p, bool closed, double angle)
{
    std::vector<size_t> out;
    const size_t n = p.size();
    if (n < 3 || angle <= 0) return out;
    std::vector<double> t(n);
    for (size_t i = 0; i < n; ++i) t[i] = turnAt(p, closed, i);
    for (size_t i = 0; i < n; ++i) {
        if (t[i] < angle) continue;
        double around = 0;
        for (int k = 1; k <= 3; ++k)
            for (int sgn : {-1, 1}) {
                const long j = long(i) + sgn * k;
                if (!closed && (j < 0 || j >= long(n))) continue;
                around = std::max(around, t[size_t((j + long(n)) % long(n))]);
            }
        if (t[i] >= 2 * around) out.push_back(i);
    }
    return out;
}

// Taubin smoothing (a shrink step and an inflate step each pass), ends kept on an open chain, and the points
// `fixed` marks.
void smoothChain(std::vector<P3>& p, bool closed, int passes, const std::vector<char>& fixed = {})
{
    const size_t n = p.size();
    if (n < 3) return;
    for (int it = 0; it < passes; ++it)
        for (double w : {0.5, -0.53}) {
            std::vector<P3> q = p;
            for (size_t i = 0; i < n; ++i) {
                if (!closed && (i == 0 || i + 1 == n)) continue;
                if (i < fixed.size() && fixed[i]) continue;
                const P3& a = p[(i + n - 1) % n];
                const P3& b = p[(i + 1) % n];
                q[i] = p[i] + w * (0.5 * (a + b) - p[i]);
            }
            p.swap(q);
        }
}

V3 endDir(const std::vector<P3>& p, bool atStart)
{
    // Outward at that end, over a few points (a zigzag's last step is noise).
    const size_t n = p.size(), k = std::min<size_t>(n - 1, 4);
    V3 d = atStart ? V3(p[0] - p[k]) : V3(p[n - 1] - p[n - 1 - k]);
    d.Unitize();
    return d;
}

}  // namespace

const char* featureKindName(FeatureKind k)
{
    switch (k) {
    case FeatureKind::Sharp: return "sharp";
    case FeatureKind::Ridge: return "ridge";
    case FeatureKind::Valley: return "valley";
    }
    return "sharp";
}

FeatureLineResult extractFeatureLines(const ON_Mesh& mesh, const FeatureLineSettings& s)
{
    FeatureLineResult R;
    const ON_BoundingBox box = mesh.BoundingBox();
    if (!box.IsValid() || mesh.FaceCount() == 0) {
        R.why = "The mesh has no faces.";
        return R;
    }
    const double diag = box.Diagonal().Length();
    R.diagonal = diag;
    // Points welded by place (a mesh split at its creases has its points doubled there).
    const double weld = 1e-7 * diag + 1e-12;
    std::map<std::tuple<long long, long long, long long>, int> cell;
    std::vector<P3> pts;
    std::vector<int> map(size_t(mesh.VertexCount()), -1);
    for (int i = 0; i < mesh.VertexCount(); ++i) {
        const P3 p = mesh.Vertex(i);
        const auto key = std::make_tuple(std::llround(p.x / weld), std::llround(p.y / weld), std::llround(p.z / weld));
        auto it = cell.find(key);
        if (it == cell.end()) it = cell.emplace(key, int(pts.size())).first, pts.push_back(p);
        map[size_t(i)] = it->second;
    }
    std::vector<std::vector<int>> faces;
    std::vector<V3> normal;
    std::vector<P3> centre;
    for (int f = 0; f < mesh.FaceCount(); ++f) {
        const ON_MeshFace& F = mesh.m_F[f];
        std::vector<int> v;
        for (int k = 0; k < (F.IsQuad() ? 4 : 3); ++k) {
            const int w = map[size_t(F.vi[k])];
            if (std::find(v.begin(), v.end(), w) == v.end()) v.push_back(w);
        }
        if (v.size() < 3) continue;
        V3 n(0, 0, 0);
        P3 c(0, 0, 0);
        for (size_t k = 0; k < v.size(); ++k) {
            const P3 &a = pts[size_t(v[k])], &b = pts[size_t(v[(k + 1) % v.size()])];
            n.x += (a.y - b.y) * (a.z + b.z), n.y += (a.z - b.z) * (a.x + b.x), n.z += (a.x - b.x) * (a.y + b.y);
            c += a;
        }
        if (!n.Unitize()) continue;
        faces.push_back(v), normal.push_back(n), centre.push_back(c / double(v.size()));
    }
    std::map<std::pair<int, int>, int> edgeAt;
    std::vector<Edge> edges;
    for (size_t f = 0; f < faces.size(); ++f)
        for (size_t k = 0; k < faces[f].size(); ++k) {
            int a = faces[f][k], b = faces[f][(k + 1) % faces[f].size()];
            if (a > b) std::swap(a, b);
            auto it = edgeAt.find({a, b});
            if (it == edgeAt.end()) {
                it = edgeAt.emplace(std::make_pair(a, b), int(edges.size())).first;
                Edge e;
                e.a = a, e.b = b;
                edges.push_back(e);
            }
            edges[size_t(it->second)].faces.push_back(int(f));
        }
    R.meshEdges = int(edges.size());
    std::vector<std::vector<int>> at(pts.size());
    std::vector<double> turns;
    for (size_t e = 0; e < edges.size(); ++e) {
        Edge& E = edges[e];
        at[size_t(E.a)].push_back(int(e)), at[size_t(E.b)].push_back(int(e));
        if (E.faces.size() != 2) continue;
        const V3 &n1 = normal[size_t(E.faces[0])], &n2 = normal[size_t(E.faces[1])];
        E.turn = std::acos(std::clamp(n1 * n2, -1.0, 1.0)) * kDeg;
        E.convex = (centre[size_t(E.faces[1])] - pts[size_t(E.a)]) * n1 < 0;
        turns.push_back(E.turn);
    }
    if (!turns.empty()) {
        std::vector<double> t = turns;
        std::nth_element(t.begin(), t.begin() + long(t.size() / 2), t.end());
        R.medianTurn = t[t.size() / 2];
    }
    // Which edges count: turning at least the angle (or the ridge angle) and clearly more than the edges beside them. On
    // each side of the edge, the edges of the faces there (and their neighbours) that run roughly along it without
    // touching it are its "beside" edges; the larger turn among them is that side's. The edge counts when it turns at
    // least Contrast times the smaller of its two sides: a faceted round part turns as much at every facet edge on both
    // sides (not a feature), a crease has flat faces on at least one side, even next to another crease.
    std::vector<std::vector<int>> faceEdges(faces.size());
    for (size_t e = 0; e < edges.size(); ++e)
        for (int f : edges[e].faces) faceEdges[size_t(f)].push_back(int(e));
    const double lowest = s.ridges ? std::min(s.ridgeAngle, s.angle) : s.angle;
    for (size_t e = 0; e < edges.size(); ++e) {
        Edge& E = edges[e];
        if (E.faces.size() != 2 || E.turn < lowest) continue;
        V3 dir = pts[size_t(E.b)] - pts[size_t(E.a)];
        if (!dir.Unitize()) continue;
        double side[2] = {0, 0};
        for (int k = 0; k < 2; ++k) {
            const int f = E.faces[size_t(k)], other = E.faces[size_t(1 - k)];
            std::vector<int> near = {f};
            for (int g : faceEdges[size_t(f)])
                for (int h : edges[size_t(g)].faces)
                    if (h != f && h != other && std::find(near.begin(), near.end(), h) == near.end()) near.push_back(h);
            for (int h : near)
                for (int g : faceEdges[size_t(h)]) {
                    const Edge& G = edges[size_t(g)];
                    if (g == int(e) || G.faces.size() != 2 || G.a == E.a || G.a == E.b || G.b == E.a || G.b == E.b) continue;
                    V3 gd = pts[size_t(G.b)] - pts[size_t(G.a)];
                    if (!gd.Unitize() || std::abs(gd * dir) < 0.85) continue;
                    side[k] = std::max(side[k], G.turn);
                }
        }
        const double med = std::min(side[0], side[1]);
        if (E.turn < s.contrast * med) continue;
        E.kind = E.turn >= s.angle ? int(FeatureKind::Sharp) : E.convex ? int(FeatureKind::Ridge) : int(FeatureKind::Valley);
        ++R.candidateEdges;
    }
    // At each point, the feature edges paired along the straightest way (turning less than `turn`, same kind).
    std::vector<std::map<int, int>> pairOf(pts.size());
    const double cosTurn = std::cos(std::clamp(s.turn, 1.0, 179.0) / kDeg);
    for (size_t v = 0; v < pts.size(); ++v) {
        std::vector<int> es;
        for (int e : at[v])
            if (edges[size_t(e)].kind >= 0) es.push_back(e);
        if (es.size() < 2) continue;
        auto dirOf = [&](int e) {
            const Edge& E = edges[size_t(e)];
            V3 d = pts[size_t(E.a == int(v) ? E.b : E.a)] - pts[v];
            d.Unitize();
            return d;
        };
        std::vector<std::tuple<double, int, int>> cand;
        for (size_t i = 0; i < es.size(); ++i)
            for (size_t j = i + 1; j < es.size(); ++j) {
                if (edges[size_t(es[i])].kind != edges[size_t(es[j])].kind) continue;
                const double straight = -(dirOf(es[i]) * dirOf(es[j]));  // 1: straight on
                if (straight >= cosTurn) cand.emplace_back(-straight, es[i], es[j]);
            }
        std::sort(cand.begin(), cand.end());
        for (const auto& [score, a, b] : cand)
            if (!pairOf[v].count(a) && !pairOf[v].count(b)) pairOf[v][a] = b, pairOf[v][b] = a;
    }
    // Chains.
    struct Chain {
        std::vector<int> pts;
        bool closed = false;
        int kind = 0;
        double turnSum = 0;
        int edges = 0;
    };
    std::vector<Chain> chains;
    std::vector<char> used(edges.size(), 0);
    for (size_t e0 = 0; e0 < edges.size(); ++e0) {
        if (edges[e0].kind < 0 || used[e0]) continue;
        used[e0] = 1;
        Chain c;
        c.kind = edges[e0].kind;
        c.turnSum = edges[e0].turn, c.edges = 1;
        std::vector<int> fwd{edges[e0].a, edges[e0].b};
        // Walk on from the end point `v` arriving by edge `e`.
        auto walk = [&](std::vector<int>& line, int e, int v) {
            while (true) {
                const auto it = pairOf[size_t(v)].find(e);
                if (it == pairOf[size_t(v)].end()) return false;
                const int n = it->second;
                if (used[size_t(n)]) return int(n) == int(e0);
                used[size_t(n)] = 1;
                c.turnSum += edges[size_t(n)].turn, ++c.edges;
                const int w = edges[size_t(n)].a == v ? edges[size_t(n)].b : edges[size_t(n)].a;
                line.push_back(w);
                e = n, v = w;
            }
        };
        const bool closed = walk(fwd, int(e0), edges[e0].b);
        if (closed) {
            fwd.pop_back();  // the start point again
            c.closed = true;
            c.pts = fwd;
        } else {
            std::vector<int> back{edges[e0].a};
            walk(back, int(e0), edges[e0].a);
            std::reverse(back.begin(), back.end());
            back.pop_back();  // edges[e0].a, again at fwd's start
            c.pts = back;
            c.pts.insert(c.pts.end(), fwd.begin(), fwd.end());
        }
        chains.push_back(std::move(c));
    }
    // As lines (points), joined where one carries on another across a small gap, short ones dropped.
    const double gap = s.gap > 0 ? s.gap : 0.01 * diag;
    const double minLength = s.minLength > 0 ? s.minLength : 0.03 * diag;
    std::vector<FeatureLine> lines;
    for (const Chain& c : chains) {
        FeatureLine L;
        L.kind = FeatureKind(c.kind);
        L.closed = c.closed;
        for (int v : c.pts) L.points.push_back(pts[size_t(v)]);
        L.edges = c.edges;
        L.meanAngle = c.edges ? c.turnSum / c.edges : 0;
        lines.push_back(std::move(L));
    }
    // Card CAGE3: the joining with the lines' ends in a grid of cells the gap wide, so a dense mesh's thousands of short
    // ridge pieces join in about linear time (the restart-from-the-first-line loop took minutes on a smooth SubD).
    // The order is kept: each line in turn takes the lowest-numbered line that carries it on, until none does.
    {
        const double cellSize = std::max(gap, 1e-12);
        using Cell = std::tuple<long long, long long, long long>;
        auto cellOf = [&](const P3& p) { return Cell(std::llround(std::floor(p.x / cellSize)), std::llround(std::floor(p.y / cellSize)), std::llround(std::floor(p.z / cellSize))); };
        std::map<Cell, std::vector<int>> ends;  // lines with an end in the cell (stale entries checked when read)
        std::vector<char> alive(lines.size(), 1);
        auto addEnds = [&](int i) {
            if (lines[size_t(i)].closed || lines[size_t(i)].points.size() < 2) return;
            ends[cellOf(lines[size_t(i)].points.front())].push_back(i);
            ends[cellOf(lines[size_t(i)].points.back())].push_back(i);
        };
        for (int i = 0; i < int(lines.size()); ++i) addEnds(i);
        for (int i = 0; i < int(lines.size()); ++i) {
            for (bool joined = true; joined && alive[size_t(i)];) {
                joined = false;
                if (lines[size_t(i)].closed || lines[size_t(i)].points.size() < 2) break;
                const P3 tip = lines[size_t(i)].points.back();
                const Cell c = cellOf(tip);
                std::vector<int> cand;
                for (long long dx = -1; dx <= 1; ++dx)
                    for (long long dy = -1; dy <= 1; ++dy)
                        for (long long dz = -1; dz <= 1; ++dz) {
                            const auto it = ends.find(Cell(std::get<0>(c) + dx, std::get<1>(c) + dy, std::get<2>(c) + dz));
                            if (it != ends.end()) cand.insert(cand.end(), it->second.begin(), it->second.end());
                        }
                std::sort(cand.begin(), cand.end());
                cand.erase(std::unique(cand.begin(), cand.end()), cand.end());
                for (int j : cand) {
                    if (j == i || !alive[size_t(j)] || lines[size_t(j)].closed || lines[size_t(j)].points.size() < 2 || lines[size_t(i)].kind != lines[size_t(j)].kind) continue;
                    for (int flip = 0; flip < 2 && !joined; ++flip) {
                        std::vector<P3> b = lines[size_t(j)].points;
                        if (flip) std::reverse(b.begin(), b.end());
                        const auto& a = lines[size_t(i)].points;
                        if (a.back().DistanceTo(b.front()) > gap) continue;
                        const V3 da = endDir(a, false), db = -endDir(b, true);
                        if (da * db < cosTurn) continue;
                        FeatureLine m = lines[size_t(i)];
                        m.points.insert(m.points.end(), b.begin() + (a.back().DistanceTo(b.front()) < 1e-12 ? 1 : 0), b.end());
                        m.meanAngle = (lines[size_t(i)].meanAngle * lines[size_t(i)].edges + lines[size_t(j)].meanAngle * lines[size_t(j)].edges) /
                                      std::max(1, lines[size_t(i)].edges + lines[size_t(j)].edges);
                        m.edges = lines[size_t(i)].edges + lines[size_t(j)].edges;
                        lines[size_t(i)] = std::move(m);
                        alive[size_t(j)] = 0;
                        ++R.joined;
                        joined = true;
                    }
                    if (joined) break;
                }
                if (joined) ends[cellOf(lines[size_t(i)].points.back())].push_back(i);
            }
        }
        std::vector<FeatureLine> left;
        for (size_t i = 0; i < lines.size(); ++i)
            if (alive[i]) left.push_back(std::move(lines[i]));
        lines = std::move(left);
    }
    {
        std::vector<FeatureLine> kept;
        for (auto& L : lines) {
            L.length = lengthOf(L.points, L.closed);
            if (L.length < minLength || L.points.size() < 2) {
                ++R.droppedShort;
                continue;
            }
            std::vector<char> fixed(L.points.size(), 0);
            for (size_t i : kinksOf(L.points, L.closed, s.kinkAngle)) fixed[i] = 1, L.kinks.push_back(L.points[i]);
            smoothChain(L.points, L.closed, s.smooth, fixed);
            L.length = lengthOf(L.points, L.closed);
            kept.push_back(std::move(L));
        }
        lines.swap(kept);
    }
    // A mirror plane: each line on the far side mirrored over (merged with a line found there), lines on the plane put
    // onto it, lines across it made symmetric; then every near-side line mirrored back.
    if (s.symmetryAxis >= 0 && s.symmetryAxis < 3) {
        const int k = s.symmetryAxis;
        const double c0 = s.symmetryAt, onTol = 0.01 * diag;
        auto mirror = [&](std::vector<P3> p) {
            for (auto& q : p) q[k] = 2 * c0 - q[k];
            return p;
        };
        std::vector<FeatureLine> near, across;
        for (auto& L : lines) {
            double lo = 1e300, hi = -1e300, mean = 0;
            for (const auto& q : L.points) lo = std::min(lo, q[k] - c0), hi = std::max(hi, q[k] - c0), mean += (q[k] - c0) / double(L.points.size());
            if (hi - lo < onTol && std::abs(mean) < onTol) {
                for (auto& q : L.points) q[k] = c0;
                L.onPlane = true;
                across.push_back(L);
            } else if (lo < -onTol && hi > onTol) {
                // Across the plane: averaged with its own mirror image (run either way, whichever matches).
                const int n = std::max<int>(16, int(L.points.size()));
                const auto a = resample(L.points, n);
                auto b = resample(mirror(L.points), n);
                auto br = b;
                std::reverse(br.begin(), br.end());
                const auto& m = meanApart(a, b) < meanApart(a, br) ? b : br;
                std::vector<P3> avg(static_cast<size_t>(n) + 0);
                for (int i = 0; i < n; ++i) avg[size_t(i)] = 0.5 * (a[size_t(i)] + m[size_t(i)]);
                L.points = avg;
                across.push_back(L);
            } else {
                if (mean < 0) {
                    L.points = mirror(L.points);
                    L.kinks = mirror(L.kinks);
                    L.mirrored = true;  // for now: came from the far side
                }
                near.push_back(L);
            }
        }
        // Merge a far-side line with the near-side line it matches (both found: their mean).
        std::vector<char> gone(near.size(), 0);
        for (size_t i = 0; i < near.size(); ++i) {
            if (gone[i] || !near[i].mirrored) continue;
            for (size_t j = 0; j < near.size(); ++j) {
                if (i == j || gone[j] || near[j].mirrored || near[j].kind != near[i].kind || near[j].closed != near[i].closed) continue;
                const int n = std::max<int>(16, int(std::max(near[i].points.size(), near[j].points.size())));
                const auto a = resample(near[j].points, n);
                auto b = resample(near[i].points, n);
                auto br = b;
                std::reverse(br.begin(), br.end());
                const double d1 = meanApart(a, b), d2 = meanApart(a, br);
                if (std::min(d1, d2) > 2 * gap) continue;
                const auto& m = d1 < d2 ? b : br;
                std::vector<P3> avg(static_cast<size_t>(n) + 0);
                for (int q = 0; q < n; ++q) avg[size_t(q)] = 0.5 * (a[size_t(q)] + m[size_t(q)]);
                near[j].points = avg;
                near[j].edges += near[i].edges;
                gone[i] = 1;
                ++R.mergedMirror;
                break;
            }
        }
        lines.clear();
        for (auto& L : across) lines.push_back(L);
        for (size_t i = 0; i < near.size(); ++i) {
            if (gone[i]) continue;
            FeatureLine L = near[i];
            L.mirrored = false;
            FeatureLine M = L;
            M.points = mirror(L.points);
            M.kinks = mirror(L.kinks);
            M.mirrored = true;
            lines.push_back(std::move(L));
            lines.push_back(std::move(M));
        }
        for (auto& L : lines) L.length = lengthOf(L.points, L.closed);
    }
    // Kinks put back exactly (resampling and averaging round them): the nearest point of the line goes onto each.
    for (auto& L : lines)
        for (const P3& k : L.kinks) {
            size_t best = 0;
            double bd = 1e300;
            for (size_t i = 0; i < L.points.size(); ++i)
                if (const double d = L.points[i].DistanceTo(k); d < bd) bd = d, best = i;
            if (bd < 0.05 * diag && !L.points.empty()) L.points[best] = k;
        }
    // Longest first.
    std::stable_sort(lines.begin(), lines.end(), [](const FeatureLine& a, const FeatureLine& b) { return a.length > b.length; });
    R.lines = std::move(lines);
    if (R.lines.empty())
        R.why = R.candidateEdges ? "Feature edges were found but no chain is long enough (MinLength)." : "No edge turns enough (lower Angle or Contrast).";
    return R;
}

namespace {
std::unique_ptr<ON_Curve> smoothCurve(const FeatureLine& line, double tol);
}

// Card FIT-A: a line with kinks is made of one piece between each two kinks (each fitted on its own, straight ones
// straight), joined: its corners stay sharp.
std::unique_ptr<ON_Curve> featureCurve(const FeatureLine& line, double tol)
{
    std::vector<size_t> at;
    for (const P3& k : line.kinks)
        for (size_t i = 0; i < line.points.size(); ++i)
            if (line.points[i].DistanceTo(k) < 1e-9 && (line.closed || (i > 0 && i + 1 < line.points.size()))) {
                at.push_back(i);
                break;
            }
    std::sort(at.begin(), at.end());
    at.erase(std::unique(at.begin(), at.end()), at.end());
    if (at.empty()) return smoothCurve(line, tol);
    // The pieces: from kink to kink (a closed line starting at its first kink, back to it).
    std::vector<std::vector<P3>> pieces;
    const size_t n = line.points.size();
    if (line.closed) {
        for (size_t k = 0; k < at.size(); ++k) {
            std::vector<P3> piece;
            const size_t a = at[k], b = at[(k + 1) % at.size()];
            for (size_t i = a;; i = (i + 1) % n) {
                piece.push_back(line.points[i]);
                if (i == b && piece.size() > 1) break;
            }
            pieces.push_back(std::move(piece));
        }
    } else {
        size_t from = 0;
        for (size_t k = 0; k <= at.size(); ++k) {
            const size_t to = k < at.size() ? at[k] : n - 1;
            pieces.emplace_back(line.points.begin() + long(from), line.points.begin() + long(to) + 1);
            from = to;
        }
    }
    auto poly = std::make_unique<ON_PolyCurve>();
    for (const auto& piece : pieces) {
        if (piece.size() < 2) continue;
        // Straight within the tolerance: a line.
        bool straight = true;
        const ON_Line chord(piece.front(), piece.back());
        for (const auto& q : piece) straight = straight && chord.DistanceTo(q) <= std::max(tol, 1e-9);
        std::unique_ptr<ON_Curve> c;
        if (straight || piece.size() < 4) c = std::make_unique<ON_LineCurve>(chord);
        else {
            FeatureLine part = line;
            part.points = piece;
            part.closed = false;
            part.kinks.clear();
            c = smoothCurve(part, tol);
        }
        if (!c) continue;
        // Ends exactly at the kinks, so the pieces join.
        c->SetStartPoint(piece.front());
        c->SetEndPoint(piece.back());
        poly->AppendAndMatch(c.release());
    }
    if (poly->Count() == 0) return smoothCurve(line, tol);
    if (poly->Count() == 1) return std::unique_ptr<ON_Curve>(poly->HarvestSegment(0));
    return poly;
}

namespace {
std::unique_ptr<ON_Curve> smoothCurve(const FeatureLine& line, double tol)
{
    std::vector<P3> p = line.points;
    if (line.closed && p.size() > 2) p.push_back(p.front());
    if (p.size() < 4) {
        ON_Polyline pl;
        for (const auto& q : p) pl.Append(q);
        if (pl.Count() < 2) return nullptr;
        return std::make_unique<ON_PolylineCurve>(pl);
    }
    // Through a resampled run (at most 80 points), then refitted with as few control points as keep it within tol.
    const int n = std::clamp(int(p.size()), 4, 80);
    std::vector<P3> r = resample(p, n);
    if (line.closed) r.pop_back();
    auto c = curveFromPoints(r, 3, true, line.closed);
    if (!c) {
        ON_Polyline pl;
        for (const auto& q : p) pl.Append(q);
        return std::make_unique<ON_PolylineCurve>(pl);
    }
    if (tol > 0) {
        FitResult f = refitToTolerance(*c, tol, 3, tol * 0.1);
        if (f.curve) return std::move(f.curve);
    }
    return c;
}
}  // namespace

}  // namespace dn

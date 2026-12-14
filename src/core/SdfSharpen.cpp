// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/SdfSharpen.h"

#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace dn {

namespace {

// A point as the mesh keeps it (single precision): two points with one key are one point to the mesh's topology.
struct Key {
    float x, y, z;
    bool operator==(const Key& o) const { return x == o.x && y == o.y && z == o.z; }
};
struct KeyHash {
    size_t operator()(const Key& k) const
    {
        const std::hash<float> h;
        return h(k.x) * 73856093u ^ h(k.y) * 19349663u ^ h(k.z) * 83492791u;
    }
};
Key keyOf(const ON_3dPoint& p) { return {float(p.x) + 0.0f, float(p.y) + 0.0f, float(p.z) + 0.0f}; }

struct Sharpener {
    std::vector<ON_3dPoint>& pts;
    std::vector<std::array<int, 3>>& tris;
    const std::function<double(const ON_3dPoint&)>& f;
    const double h;
    std::vector<std::vector<int>> of;  // the live triangles round each point
    std::vector<char> rim;             // on an open edge: never touched
    std::unordered_set<Key, KeyHash> taken;

    Sharpener(std::vector<ON_3dPoint>& p, std::vector<std::array<int, 3>>& t, const std::function<double(const ON_3dPoint&)>& fn, double step)
        : pts(p), tris(t), f(fn), h(step), of(p.size()), rim(p.size(), 0)
    {
        for (size_t k = 0; k < tris.size(); ++k)
            for (int v : tris[k]) of[size_t(v)].push_back(int(k));
        for (size_t v = 0; v < pts.size(); ++v)
            if (!of[v].empty()) taken.insert(keyOf(pts[v]));
        // Points whose faces are not one closed fan are left alone, whatever asks for them.
        for (size_t v = 0; v < pts.size(); ++v)
            if (!of[v].empty() && ring(int(v)).empty()) rim[v] = 1;
    }

    bool alive(int t) const { return tris[size_t(t)][0] >= 0; }

    // The points round `v` in turn; empty when its faces are not one closed fan.
    std::vector<int> ring(int v) const
    {
        const auto& fan = of[size_t(v)];
        if (fan.size() < 3) return {};
        std::vector<std::pair<int, int>> next;
        next.reserve(fan.size());
        for (int t : fan) {
            const auto& T = tris[size_t(t)];
            const int k = T[0] == v ? 0 : T[1] == v ? 1 : 2;
            next.push_back({T[size_t((k + 1) % 3)], T[size_t((k + 2) % 3)]});
        }
        std::vector<int> r{next[0].first};
        int at = next[0].second;
        while (at != r[0]) {
            if (r.size() >= fan.size()) return {};
            r.push_back(at);
            int found = -1;
            for (const auto& [a, b] : next)
                if (a == at) {
                    if (found >= 0) return {};
                    found = b;
                }
            if (found < 0) return {};
            at = found;
        }
        return r.size() == fan.size() ? r : std::vector<int>{};
    }

    ON_3dVector gradient(const ON_3dPoint& p) const
    {
        const double e = 0.01 * h;
        ON_3dVector g(f(p + ON_3dVector(e, 0, 0)) - f(p - ON_3dVector(e, 0, 0)), f(p + ON_3dVector(0, e, 0)) - f(p - ON_3dVector(0, e, 0)),
                      f(p + ON_3dVector(0, 0, e)) - f(p - ON_3dVector(0, 0, e)));
        g.Unitize();
        return g;
    }

    // How a set of faces sits on the surface: the worst agreement of a face's normal with the field's, the largest
    // distance from the surface at the faces' middles and sides, the smallest height of a face.
    struct Fit {
        double agree = 1, off = 0, total = 0, thin = 1e300;
    };
    void add(Fit& fit, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c) const
    {
        ON_3dVector n = ON_CrossProduct(b - a, c - a);
        const double twice = n.Length();
        const double longest = std::max({a.DistanceTo(b), b.DistanceTo(c), c.DistanceTo(a)});
        fit.thin = std::min(fit.thin, longest > 0 ? twice / longest : 0);
        const ON_3dPoint mid = (a + b + c) / 3.0;
        if (twice > 1e-12 * h * h) {
            n /= twice;
            fit.agree = std::min(fit.agree, n * gradient(mid));
        } else {
            fit.agree = -1;
        }
        for (const ON_3dPoint& p : {mid, 0.5 * (a + b), 0.5 * (b + c), 0.5 * (c + a)}) {
            const double d = std::abs(f(p));
            fit.off = std::max(fit.off, d);
            fit.total += d;
        }
    }
    Fit fitOf(const std::vector<int>& faces, int v = -1, const ON_3dPoint& at = ON_3dPoint::Origin) const
    {
        Fit fit;
        for (int t : faces) {
            const auto& T = tris[size_t(t)];
            auto p = [&](int k) { return T[size_t(k)] == v ? at : pts[size_t(T[size_t(k)])]; };
            add(fit, p(0), p(1), p(2));
        }
        return fit;
    }
    // The change is taken when no face turns against the surface (or not more than one already did), none becomes a
    // needle, and the faces lie no further off the surface than they did.
    bool better(const Fit& was, const Fit& now) const
    {
        if (now.agree < std::min(0.5, was.agree - 1e-9)) return false;
        if (now.thin < std::min(0.002 * h, was.thin)) return false;
        return now.off <= std::max(was.off, 1e-3 * h) + 1e-9 * h;
    }

    bool place(int v, const ON_3dPoint& at)
    {
        const Key k = keyOf(at);
        if (taken.count(k) && !(k == keyOf(pts[size_t(v)]))) return false;
        if (!better(fitOf(of[size_t(v)]), fitOf(of[size_t(v)], v, at))) return false;
        taken.erase(keyOf(pts[size_t(v)]));
        pts[size_t(v)] = at;
        taken.insert(k);
        return true;
    }

    // `v` put on the side a-b of one of its own faces (two points of the same sharp edge, `v` between them): that face
    // would have no area, so the side is cut there instead: the face beyond it is divided in two.
    bool split(int v, const ON_3dPoint& at)
    {
        if (taken.count(keyOf(at)) && !(keyOf(at) == keyOf(pts[size_t(v)]))) return false;
        int face = -1, a = -1, b = -1;
        double best = 0.01 * h;
        for (int t : of[size_t(v)]) {
            const auto& T = tris[size_t(t)];
            const int k = T[0] == v ? 0 : T[1] == v ? 1 : 2;
            const int p = T[size_t((k + 1) % 3)], q = T[size_t((k + 2) % 3)];
            const ON_Line side(pts[size_t(p)], pts[size_t(q)]);
            double u = 0;
            if (!side.ClosestPointTo(at, &u) || u <= 0 || u >= 1) continue;
            if (const double d = side.PointAt(u).DistanceTo(at); d < best) best = d, face = t, a = p, b = q;
        }
        if (face < 0 || rim[size_t(a)] || rim[size_t(b)] || of[size_t(a)].size() <= 3 || of[size_t(b)].size() <= 3) return false;
        int other = -1, d = -1;
        for (int t : of[size_t(a)]) {
            if (t == face) continue;
            const auto& T = tris[size_t(t)];
            for (int k = 0; k < 3; ++k)
                if (T[size_t(k)] == b && T[size_t((k + 1) % 3)] == a) other = t, d = T[size_t((k + 2) % 3)];
        }
        if (other < 0 || d == v) return false;
        const auto r = ring(v);
        if (std::find(r.begin(), r.end(), d) != r.end()) return false;
        std::vector<int> fan = of[size_t(v)];
        fan.push_back(other);
        const Fit was = fitOf(fan);
        std::erase(fan, other);
        std::erase(fan, face);
        Fit now = fitOf(fan, v, at);
        add(now, at, pts[size_t(a)], pts[size_t(d)]);
        add(now, at, pts[size_t(d)], pts[size_t(b)]);
        if (!better(was, now)) return false;
        tris[size_t(face)] = {v, a, d};
        tris[size_t(other)] = {v, d, b};
        std::erase(of[size_t(b)], face);
        std::erase(of[size_t(a)], other);
        of[size_t(d)].push_back(face);
        of[size_t(v)].push_back(other);
        taken.erase(keyOf(pts[size_t(v)]));
        pts[size_t(v)] = at;
        taken.insert(keyOf(at));
        return true;
    }

    // `v` taken into its neighbour `u` (which keeps its place).
    bool merge(int v, int u)
    {
        if (rim[size_t(u)]) return false;
        const auto rv = ring(v), ru = ring(u);
        if (rv.empty() || ru.empty() || ru.size() <= 3) return false;
        // The link condition: the two points share just the two points opposite their edge.
        int shared = 0;
        for (int a : rv) {
            if (std::find(ru.begin(), ru.end(), a) == ru.end()) continue;
            ++shared;
            if (of[size_t(a)].size() <= 3) return false;
        }
        if (shared != 2) return false;
        std::vector<int> keep, gone;
        for (int t : of[size_t(v)]) {
            const auto& T = tris[size_t(t)];
            (T[0] == u || T[1] == u || T[2] == u ? gone : keep).push_back(t);
        }
        if (gone.size() != 2) return false;
        if (keep.size() == 1)  // three faces round `v` become one: not where that face is there already
            for (int t : of[size_t(u)]) {
                const auto &T = tris[size_t(t)], &K = tris[size_t(keep[0])];
                int same = 0;
                for (int a : T)
                    for (int b : K) same += a == (b == v ? u : b);
                if (same == 3) return false;
            }
        if (!better(fitOf(of[size_t(v)]), fitOf(keep, v, pts[size_t(u)]))) return false;
        for (int t : gone) {
            for (int a : tris[size_t(t)]) std::erase(of[size_t(a)], t);
            tris[size_t(t)] = {-1, -1, -1};
        }
        for (int t : keep) {
            for (int& a : tris[size_t(t)])
                if (a == v) a = u;
            of[size_t(u)].push_back(t);
        }
        of[size_t(v)].clear();
        taken.erase(keyOf(pts[size_t(v)]));
        return true;
    }

    // The side a-b of triangle `t` turned to the other diagonal of its two triangles, where that lies on the surface and
    // this one does not.
    // `sliver`: the face is three points in a line; its long side is turned whatever it lies on.
    bool flip(int t, int k, std::vector<int>& touched, bool sliver = false)
    {
        const auto T = tris[size_t(t)];
        const int a = T[size_t(k)], b = T[size_t((k + 1) % 3)], c = T[size_t((k + 2) % 3)];
        const double now = std::abs(f(0.5 * (pts[size_t(a)] + pts[size_t(b)])));
        if (!sliver && now < 5e-3 * h) return false;
        int other = -1, d = -1;
        for (int s : of[size_t(a)]) {
            if (s == t) continue;
            const auto& S = tris[size_t(s)];
            for (int q = 0; q < 3; ++q)
                if (S[size_t(q)] == b && S[size_t((q + 1) % 3)] == a) {
                    if (other >= 0) return false;
                    other = s, d = S[size_t((q + 2) % 3)];
                }
        }
        if (other < 0 || d == c) return false;
        if (!sliver && std::abs(f(0.5 * (pts[size_t(c)] + pts[size_t(d)]))) > 0.5 * now) return false;
        for (int s : of[size_t(c)])
            for (int q : tris[size_t(s)])
                if (q == d) return false;  // already joined elsewhere
        if (of[size_t(a)].size() <= 3 || of[size_t(b)].size() <= 3) return false;
        Fit was, will;
        add(was, pts[size_t(a)], pts[size_t(b)], pts[size_t(c)]);
        add(was, pts[size_t(b)], pts[size_t(a)], pts[size_t(d)]);
        add(will, pts[size_t(a)], pts[size_t(d)], pts[size_t(c)]);
        add(will, pts[size_t(d)], pts[size_t(b)], pts[size_t(c)]);
        if (sliver ? will.agree < 0.5 || will.thin <= 2 * was.thin || will.off > std::max(was.off, 2e-3 * h) : !better(was, will) || will.total >= was.total) return false;
        tris[size_t(t)] = {a, d, c};
        tris[size_t(other)] = {d, b, c};
        std::erase(of[size_t(b)], t);
        std::erase(of[size_t(a)], other);
        of[size_t(d)].push_back(t);
        of[size_t(c)].push_back(other);
        touched.push_back(t), touched.push_back(other);
        return true;
    }

    // The faces without height left along the sharp edges (three points in a line): their long side turned.
    int dropSlivers(const std::vector<char>& close)
    {
        int n = 0;
        std::vector<int> touched;
        for (int pass = 0; pass < 4; ++pass) {
            const int before = n;
            for (size_t t = 0; t < tris.size(); ++t) {
                const auto& T = tris[t];
                if (T[0] < 0 || !(close[size_t(T[0])] || close[size_t(T[1])] || close[size_t(T[2])]) || rim[size_t(T[0])] || rim[size_t(T[1])] || rim[size_t(T[2])]) continue;
                const ON_3dPoint p[3] = {pts[size_t(T[0])], pts[size_t(T[1])], pts[size_t(T[2])]};
                int longest = 0;
                double l2 = 0;
                for (int k = 0; k < 3; ++k)
                    if (const double d = p[k].DistanceToSquared(p[(k + 1) % 3]); d > l2) l2 = d, longest = k;
                const double twice = ON_CrossProduct(p[1] - p[0], p[2] - p[0]).Length();
                if (l2 > 0 && twice / l2 < 5e-3 && twice / std::sqrt(l2) < 2e-3 * h) n += flip(int(t), longest, touched, true);
            }
            if (n == before) break;
        }
        return n;
    }
};

}  // namespace

SharpenResult sharpenFeatures(std::vector<ON_3dPoint>& pts, std::vector<std::array<int, 3>>& tris, std::vector<SharpTarget> targets,
                              const std::function<double(const ON_3dPoint&)>& f, double h)
{
    SharpenResult res;
    if (tris.empty() || !(h > 0)) return res;
    Sharpener s(pts, tris, f, h);
    std::erase_if(targets, [&](const SharpTarget& t) {
        return t.vertex < 0 || size_t(t.vertex) >= pts.size() || s.of[size_t(t.vertex)].empty() || s.rim[size_t(t.vertex)] || !t.at.IsValid();
    });
    if (targets.empty()) return res;
    // The points near a sharp edge: the targets and those round them. Nothing else is looked at.
    std::vector<char> close(pts.size(), 0);
    for (const SharpTarget& t : targets)
        for (int f1 : s.of[size_t(t.vertex)])
            for (int v : tris[size_t(f1)]) close[size_t(v)] = 1;
    std::erase_if(targets, [&](const SharpTarget& t) { return pts[size_t(t.vertex)].DistanceTo(t.at) < 1e-9 * h; });
    // Corners first (the edges then run up to them), the shortest moves first.
    std::stable_sort(targets.begin(), targets.end(), [&](const SharpTarget& a, const SharpTarget& b) {
        if (a.rank != b.rank) return a.rank > b.rank;
        return pts[size_t(a.vertex)].DistanceTo(a.at) < pts[size_t(b.vertex)].DistanceTo(b.at);
    });
    auto moveAll = [&]() {
        bool any = false;
        std::vector<SharpTarget> left;
        for (const SharpTarget& t : targets) {
            const int v = t.vertex;
            if (s.of[size_t(v)].empty()) continue;
            std::vector<std::pair<double, int>> near;
            for (int u : s.ring(v)) near.push_back({pts[size_t(u)].DistanceTo(t.at), u});
            std::sort(near.begin(), near.end());
            const auto into = [&](double within) {
                for (const auto& [d, u] : near) {
                    if (d > within) return false;
                    if (std::abs(f(pts[size_t(u)])) > 1e-3 * h || !s.merge(v, u)) continue;
                    ++res.merged;
                    return true;
                }
                return false;
            };
            // A neighbour already there: the two are one point. No room for a point of its own: between two points of the
            // edge, or taken into a neighbour on the edge.
            if (into(0.1 * h)) {
                any = true;
            } else if (s.place(v, t.at) || s.split(v, t.at)) {
                ++res.moved;
                any = true;
            } else if (into(0.75 * h)) {
                any = true;
            } else {
                // A point with three faces only, in the way on the edge: taken out, then this one fits next round.
                for (const auto& [d, u] : near)
                    if (d < h && s.of[size_t(u)].size() == 3 && s.merge(u, v)) {
                        ++res.merged;
                        any = true;
                        break;
                    }
                left.push_back(t);
            }
        }
        targets = std::move(left);
        return any;
    };
    // The diagonals: every quad of the grid that bends over a sharp edge is cut along it.
    auto flipAll = [&]() {
        bool any = false;
        std::vector<int> look;
        for (size_t t = 0; t < tris.size(); ++t)
            if (s.alive(int(t)) && (close[size_t(tris[t][0])] || close[size_t(tris[t][1])] || close[size_t(tris[t][2])])) look.push_back(int(t));
        for (int pass = 0; pass < 4 && !look.empty(); ++pass) {
            std::vector<int> again;
            for (int t : look)
                for (int k = 0; k < 3 && s.alive(t); ++k) {
                    const auto& T = tris[size_t(t)];
                    if (s.rim[size_t(T[0])] || s.rim[size_t(T[1])] || s.rim[size_t(T[2])]) break;
                    if (s.flip(t, k, again)) {
                        ++res.flipped;
                        any = true;
                        break;
                    }
                }
            std::sort(again.begin(), again.end());
            again.erase(std::unique(again.begin(), again.end()), again.end());
            look = std::move(again);
        }
        return any;
    };
    // One change makes room for the next: round after round until nothing moves.
    for (int round = 0; round < 8; ++round) {
        if (round == 2) {
            // What still lies off the surface beside an edge: straight down onto it.
            std::vector<char> asked(pts.size(), 0);
            for (const SharpTarget& t : targets) asked[size_t(t.vertex)] = 1;
            for (size_t v = 0; v < pts.size(); ++v) {
                if (!close[v] || asked[v] || s.of[v].empty() || s.rim[v] || std::abs(f(pts[v])) < 2e-3 * h) continue;
                ON_3dPoint p = pts[v];
                for (int it = 0; it < 3; ++it) p -= f(p) * s.gradient(p);
                if (std::abs(f(p)) < 1e-3 * h && p.DistanceTo(pts[v]) < 0.5 * h) targets.push_back({int(v), p, 1});
            }
        }
        const bool moved = moveAll();
        const bool flipped = (round < 3 || moved) && flipAll();
        if (round >= 2 && !moved && !flipped) break;
    }
    res.flipped += s.dropSlivers(close);
    res.refused = int(targets.size());
    std::erase_if(tris, [](const std::array<int, 3>& t) { return t[0] < 0; });
    return res;
}

}  // namespace dn

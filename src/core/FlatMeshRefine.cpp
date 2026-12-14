// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card NPICK-2: a flat face's triangles made even. See FlatMeshRefine.h.
#include "FlatMeshRefine.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <unordered_map>
#include <unordered_set>

#include "core/Interrupt.h"

namespace dn {

namespace {

double cross2(const ON_2dPoint& o, const ON_2dPoint& a, const ON_2dPoint& b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); }

// The smallest angle of a triangle (radians) and its longest side.
std::pair<double, double> shapeOf(const ON_2dPoint& A, const ON_2dPoint& B, const ON_2dPoint& C)
{
    const double a = B.DistanceTo(C), b = C.DistanceTo(A), c = A.DistanceTo(B);
    const double longest = std::max({a, b, c});
    if (!(a > 0 && b > 0 && c > 0)) return {0, longest};
    // The smallest angle is across the shortest side.
    const double s = std::min({a, b, c});
    const double p = s == a ? b : s == b ? a : a, q = s == a ? c : s == b ? c : b;
    const double cosv = std::clamp((p * p + q * q - s * s) / (2 * p * q), -1.0, 1.0);
    return {std::acos(cosv), longest};
}

std::uint64_t key(int a, int b) { return (std::uint64_t(std::uint32_t(a)) << 32) | std::uint32_t(b); }

struct Mesher {
    std::vector<ON_2dPoint>& P;
    std::vector<std::array<int, 3>>& T;
    std::unordered_set<std::uint64_t> fixedSides;
    std::unordered_map<std::uint64_t, int> side;  // directed side (a, b) -> the triangle that has it counterclockwise
    std::vector<std::pair<int, int>> outline;
    std::vector<char> onOutline;
    double eps = 0, h = 0;
    bool wide = false;  // card 54-FIX: see indexOutline
    std::uint32_t seed = 12345;
    // The outline's sides by grid cell (side h), to find the ones near a point quickly.
    double cell = 1;
    ON_2dPoint lo;
    std::unordered_map<std::uint64_t, std::vector<int>> cells;

    Mesher(std::vector<ON_2dPoint>& p, std::vector<std::array<int, 3>>& t) : P(p), T(t) {}

    // Three points in a line up to rounding (the outline's points come back from the trims to within about 1e-7 of it).
    bool nearlyFlat(int a, int b, int c) const
    {
        const ON_2dPoint &A = P[size_t(a)], &B = P[size_t(b)], &C = P[size_t(c)];
        const double l = std::max({A.DistanceTo(B), B.DistanceTo(C), C.DistanceTo(A)});
        return std::fabs(cross2(A, B, C)) <= std::max(eps, 1e-6 * l * l);
    }
    bool isFixed(int a, int b) const { return fixedSides.count(key(std::min(a, b), std::max(a, b))) > 0; }
    void link(int ti)
    {
        const auto& t = T[size_t(ti)];
        for (int k = 0; k < 3; ++k) side[key(t[size_t(k)], t[size_t((k + 1) % 3)])] = ti;
    }
    void unlink(int ti)
    {
        const auto& t = T[size_t(ti)];
        for (int k = 0; k < 3; ++k) {
            const auto it = side.find(key(t[size_t(k)], t[size_t((k + 1) % 3)]));
            if (it != side.end() && it->second == ti) side.erase(it);
        }
    }
    int across(int a, int b) const  // the triangle on the other side of (a, b): the one that has (b, a)
    {
        const auto it = side.find(key(b, a));
        return it == side.end() ? -1 : it->second;
    }
    int third(int ti, int a, int b) const
    {
        for (int v : T[size_t(ti)])
            if (v != a && v != b) return v;
        return -1;
    }
    bool inCircle(int a, int b, int c, int d) const
    {
        const ON_2dPoint &A = P[size_t(a)], &B = P[size_t(b)], &C = P[size_t(c)], &D = P[size_t(d)];
        const double ax = A.x - D.x, ay = A.y - D.y, bx = B.x - D.x, by = B.y - D.y, cx = C.x - D.x, cy = C.y - D.y;
        const double det = (ax * ax + ay * ay) * (bx * cy - cx * by) - (bx * bx + by * by) * (ax * cy - cx * ay) + (cx * cx + cy * cy) * (ax * by - bx * ay);
        return det > eps * eps;
    }
    void legalize(std::vector<std::pair<int, int>>& stack)
    {
        size_t guard = 0;
        while (!stack.empty() && guard++ < 60 * (T.size() + 16)) {
            const auto [a, b] = stack.back();
            stack.pop_back();
            if (isFixed(a, b)) continue;
            const auto i1 = side.find(key(a, b)), i2 = side.find(key(b, a));
            if (i1 == side.end() || i2 == side.end()) continue;
            const int t1 = i1->second, t2 = i2->second;
            const int c = third(t1, a, b), d = third(t2, a, b);
            if (c < 0 || d < 0 || c == d) continue;
            // A flat triangle (three points of a straight stretch of outline, from ear clipping) is always flipped away.
            const bool flat = nearlyFlat(a, b, c) || nearlyFlat(b, a, d);
            if (!flat && !inCircle(a, b, c, d)) continue;
            if (cross2(P[size_t(a)], P[size_t(d)], P[size_t(c)]) <= eps || cross2(P[size_t(d)], P[size_t(b)], P[size_t(c)]) <= eps) continue;
            if (side.count(key(c, d)) || side.count(key(d, c))) continue;
            unlink(t1), unlink(t2);
            T[size_t(t1)] = {a, d, c};
            T[size_t(t2)] = {d, b, c};
            link(t1), link(t2);
            stack.push_back({a, d}), stack.push_back({d, b}), stack.push_back({b, c}), stack.push_back({c, a});
        }
        stack.clear();
    }
    void legalizeAll()
    {
        std::vector<std::pair<int, int>> stack;
        for (const auto& t : T)
            for (int k = 0; k < 3; ++k) stack.push_back({t[size_t(k)], t[size_t((k + 1) % 3)]});
        legalize(stack);
    }

    std::uint64_t cellKey(long long i, long long j) const { return (std::uint64_t(std::uint32_t(i)) << 32) | std::uint32_t(j); }
    void indexOutline()
    {
        cells.clear();
        for (int s = 0; s < int(outline.size()); ++s) {
            const ON_2dPoint &A = P[size_t(outline[size_t(s)].first)], &B = P[size_t(outline[size_t(s)].second)];
            // Card 54-FIX (`wide`): small cells, each side put in every cell its diametral circle reaches.
            const long long pad = wide ? (long long)std::ceil(0.5 * A.DistanceTo(B) / cell) + 1 : 1;
            const long long i0 = (long long)std::floor((std::min(A.x, B.x) - lo.x) / cell) - pad, i1 = (long long)std::floor((std::max(A.x, B.x) - lo.x) / cell) + pad;
            const long long j0 = (long long)std::floor((std::min(A.y, B.y) - lo.y) / cell) - pad, j1 = (long long)std::floor((std::max(A.y, B.y) - lo.y) / cell) + pad;
            if ((i1 - i0 + 1) * (j1 - j0 + 1) > 4000000) continue;
            for (long long i = i0; i <= i1; ++i)
                for (long long j = j0; j <= j1; ++j) cells[cellKey(i, j)].push_back(s);
        }
    }
    // The outline's sides near p (within about a cell).
    template <class F>
    void nearSides(const ON_2dPoint& p, F&& f) const
    {
        const long long i = (long long)std::floor((p.x - lo.x) / cell), j = (long long)std::floor((p.y - lo.y) / cell);
        const auto it = cells.find(cellKey(i, j));
        if (it == cells.end()) return;
        for (int s : it->second) f(outline[size_t(s)]);
    }
    double toSide(const ON_2dPoint& p, int a, int b) const
    {
        const ON_2dPoint &A = P[size_t(a)], &B = P[size_t(b)];
        const ON_2dVector ab = B - A;
        const double len2 = ab * ab;
        const double t = len2 > 0 ? std::clamp(((p - A) * ab) / len2, 0.0, 1.0) : 0;
        return (A + t * ab).DistanceTo(p);
    }
    bool nearOutline(const ON_2dPoint& p, double r) const
    {
        bool near = false;
        if (wide) {  // every cell within r
            const long long n = std::min<long long>(64, (long long)std::ceil(r / cell));
            const long long i = (long long)std::floor((p.x - lo.x) / cell), j = (long long)std::floor((p.y - lo.y) / cell);
            for (long long di = -n; di <= n && !near; ++di)
                for (long long dj = -n; dj <= n && !near; ++dj) {
                    const auto it = cells.find(cellKey(i + di, j + dj));
                    if (it == cells.end()) continue;
                    for (int s : it->second)
                        if (toSide(p, outline[size_t(s)].first, outline[size_t(s)].second) < r) {
                            near = true;
                            break;
                        }
                }
            return near;
        }
        nearSides(p, [&](const std::pair<int, int>& s) { near = near || toSide(p, s.first, s.second) < r; });
        return near;
    }
    // Inside the circle that has an outline side as its diameter (Ruppert's encroachment).
    bool encroaches(const ON_2dPoint& p) const
    {
        bool in = false;
        nearSides(p, [&](const std::pair<int, int>& s) {
            const ON_2dPoint &A = P[size_t(s.first)], &B = P[size_t(s.second)];
            const ON_2dPoint m = 0.5 * (A + B);
            in = in || m.DistanceTo(p) < 0.5 * A.DistanceTo(B) * (1 - 1e-9);
        });
        return in;
    }

    // The triangle p lies strictly inside, walking from `start` (-1: none, outside the face or across its outline).
    int locate(const ON_2dPoint& p, int start)
    {
        if (T.empty()) return -1;
        int t = start >= 0 && start < int(T.size()) ? start : 0;
        for (size_t guard = 0; guard < 4 * T.size() + 64; ++guard) {
            const auto& tri = T[size_t(t)];
            seed = seed * 1664525u + 1013904223u;
            const int k0 = int(seed >> 16) % 3;
            int next = -2;
            bool onSide = false;
            for (int j = 0; j < 3; ++j) {
                const int k = (k0 + j) % 3;
                const int a = tri[size_t(k)], b = tri[size_t((k + 1) % 3)];
                const double c = cross2(P[size_t(a)], P[size_t(b)], p);
                if (c < -eps) {
                    if (isFixed(a, b)) return -1;
                    next = across(a, b);
                    if (next < 0) return -1;
                    break;
                }
                if (c <= eps) onSide = true;
            }
            if (next == -2) return onSide ? -1 : t;
            t = next;
        }
        // A walk that went round in circles: look through them all.
        for (size_t ti = 0; ti < T.size(); ++ti) {
            const auto& tri = T[ti];
            if (cross2(P[size_t(tri[0])], P[size_t(tri[1])], p) > eps && cross2(P[size_t(tri[1])], P[size_t(tri[2])], p) > eps &&
                cross2(P[size_t(tri[2])], P[size_t(tri[0])], p) > eps)
                return int(ti);
        }
        return -1;
    }
    void insert(const ON_2dPoint& p, int ti)
    {
        const auto t = T[size_t(ti)];
        const int v = int(P.size());
        P.push_back(p);
        onOutline.push_back(0);
        unlink(ti);
        T[size_t(ti)] = {t[0], t[1], v};
        T.push_back({t[1], t[2], v});
        T.push_back({t[2], t[0], v});
        link(ti), link(int(T.size()) - 2), link(int(T.size()) - 1);
        std::vector<std::pair<int, int>> stack{{t[0], t[1]}, {t[1], t[2]}, {t[2], t[0]}};
        legalize(stack);
    }

    // Triangles of no area left over (three outline points in a line): their inner side flipped with the neighbour across,
    // whatever the circle test says.
    int removeFlats()
    {
        int left = 0;
        for (int pass = 0; pass < 4; ++pass) {
            left = 0;
            for (size_t ti = 0; ti < T.size(); ++ti) {
                const auto t = T[ti];
                if (!nearlyFlat(t[0], t[1], t[2])) continue;
                bool done = false;
                for (int k = 0; k < 3 && !done; ++k) {
                    const int a = t[size_t(k)], b = t[size_t((k + 1) % 3)], c = t[size_t((k + 2) % 3)];
                    if (isFixed(a, b)) continue;
                    const int t2 = across(a, b);
                    if (t2 < 0) continue;
                    const int d = third(t2, a, b);
                    if (d < 0 || d == c) continue;
                    if (cross2(P[size_t(a)], P[size_t(d)], P[size_t(c)]) <= eps || cross2(P[size_t(d)], P[size_t(b)], P[size_t(c)]) <= eps) continue;
                    if (side.count(key(c, d)) || side.count(key(d, c))) continue;
                    unlink(int(ti)), unlink(t2);
                    T[ti] = {a, d, c};
                    T[size_t(t2)] = {d, b, c};
                    link(int(ti)), link(t2);
                    done = true;
                }
                if (!done) ++left;
            }
            if (!left) break;
        }
        return left;
    }

    // Inner points towards the middle of their neighbours, where no triangle round them gets worse; then Delaunay again.
    void smooth(int rounds)
    {
        for (int r = 0; r < rounds && !interrupted(); ++r) {
            std::vector<std::vector<int>> nb(P.size()), at(P.size());
            for (size_t ti = 0; ti < T.size(); ++ti)
                for (int k = 0; k < 3; ++k) {
                    const int a = T[ti][size_t(k)], b = T[ti][size_t((k + 1) % 3)];
                    nb[size_t(a)].push_back(b);
                    at[size_t(a)].push_back(int(ti));
                }
            int moved = 0;
            for (size_t v = 0; v < P.size(); ++v) {
                if (onOutline[v] || nb[v].size() < 3) continue;
                ON_2dPoint mid(0, 0);
                for (int n : nb[v]) mid += P[size_t(n)];
                mid = mid / double(nb[v].size());
                const ON_2dPoint old = P[v];
                double worstBefore = 1e300;
                for (int ti : at[v]) {
                    const auto& t = T[size_t(ti)];
                    worstBefore = std::min(worstBefore, shapeOf(P[size_t(t[0])], P[size_t(t[1])], P[size_t(t[2])]).first);
                }
                for (double w : {1.0, 0.5, 0.25}) {
                    P[v] = old + w * (mid - old);
                    double worst = 1e300;
                    bool ok = true;
                    for (int ti : at[v]) {
                        const auto& t = T[size_t(ti)];
                        if (cross2(P[size_t(t[0])], P[size_t(t[1])], P[size_t(t[2])]) <= eps) {
                            ok = false;
                            break;
                        }
                        worst = std::min(worst, shapeOf(P[size_t(t[0])], P[size_t(t[1])], P[size_t(t[2])]).first);
                    }
                    if (ok && worst >= worstBefore - 1e-9) {
                        ++moved;
                        break;
                    }
                    P[v] = old;
                }
            }
            legalizeAll();
            if (!moved) break;
        }
    }
};

}  // namespace

void refineEven(std::vector<ON_2dPoint>& pts, std::vector<std::array<int, 3>>& tris, const std::set<std::pair<int, int>>& fixed, double h,
                size_t limit, double minAngle)
{
    if (pts.size() < 3 || tris.empty() || !(h > 0)) return;
    Mesher m(pts, tris);
    ON_2dPoint lo(1e300, 1e300), hi(-1e300, -1e300);
    for (const auto& p : pts) lo.x = std::min(lo.x, p.x), lo.y = std::min(lo.y, p.y), hi.x = std::max(hi.x, p.x), hi.y = std::max(hi.y, p.y);
    double area = 0;
    for (const auto& t : tris) area += 0.5 * cross2(pts[size_t(t[0])], pts[size_t(t[1])], pts[size_t(t[2])]);
    if (!(area > 0)) return;
    // A fine spacing on a large face: a coarser one, so the points stay within the limit.
    const double perPoint = 0.5 * std::sqrt(3.0) * h * h;
    if (area / perPoint > double(limit)) h *= std::sqrt(area / perPoint / double(limit));
    const double size = std::max(hi.x - lo.x, hi.y - lo.y);
    m.eps = 1e-12 * size * size;
    m.h = h;
    m.lo = lo;
    m.onOutline.assign(pts.size(), 0);
    double longestSide = 0;
    for (const auto& [a, b] : fixed) {
        m.fixedSides.insert(key(std::min(a, b), std::max(a, b)));
        m.outline.push_back({a, b});
        m.onOutline[size_t(a)] = m.onOutline[size_t(b)] = 1;
        longestSide = std::max(longestSide, pts[size_t(a)].DistanceTo(pts[size_t(b)]));
    }
    // A cell at least as large as any outline side: a point near a side, or in its diametral circle, is then in a cell the
    // side was put in.
    m.cell = std::max({h, longestSide, 1e-9 * size});
    if ((size / m.cell) > 4000) m.cell = size / 4000;
    m.indexOutline();
    for (size_t i = 0; i < tris.size(); ++i) m.link(int(i));
    m.removeFlats();
    m.legalizeAll();  // the outline's triangles Delaunay first

    // 1. A triangular lattice of side h inside, kept off the outline.
    const double dy = 0.5 * std::sqrt(3.0) * h;
    size_t added = 0;
    int hint = 0, row = 0;
    for (double y = lo.y + 0.5 * dy; y < hi.y && added < limit && !interrupted(); y += dy, ++row)
        for (double x = lo.x + (row % 2 ? 0.5 * h : 0.0); x < hi.x && added < limit; x += h) {
            const ON_2dPoint p(x, y);
            if (m.nearOutline(p, 0.6 * h)) continue;
            const int t = m.locate(p, hint);
            if (t < 0) continue;
            hint = t;
            m.insert(p, t);
            ++added;
        }
    m.smooth(4);

    // 2. Poor triangles' circumcentres, then smoothing; a few rounds.
    const double angleLimit = minAngle * ON_PI / 180, longLimit = 1.45 * h;
    std::set<std::array<int, 3>> refused;
    for (int round = 0; round < 6 && added < limit && !interrupted(); ++round) {
        std::vector<std::pair<double, int>> poor;
        for (size_t ti = 0; ti < tris.size(); ++ti) {
            const auto& t = tris[ti];
            const auto [ang, longest] = shapeOf(pts[size_t(t[0])], pts[size_t(t[1])], pts[size_t(t[2])]);
            if (ang < angleLimit || longest > longLimit) poor.push_back({ang - (longest > longLimit ? 1.0 : 0.0), int(ti)});
        }
        if (poor.empty()) break;
        std::sort(poor.begin(), poor.end());
        int now = 0;
        for (const auto& [score, ti] : poor) {
            if (added >= limit) break;
            const auto t = tris[size_t(ti)];
            const ON_2dPoint &A = pts[size_t(t[0])], &B = pts[size_t(t[1])], &C = pts[size_t(t[2])];
            const auto [ang, longest] = shapeOf(A, B, C);
            if (!(ang < angleLimit || longest > longLimit)) continue;  // changed since
            std::array<int, 3> sorted = t;
            std::sort(sorted.begin(), sorted.end());
            if (refused.count(sorted)) continue;
            const double d = 2 * cross2(A, B, C);
            if (!(std::fabs(d) > m.eps)) {
                refused.insert(sorted);
                continue;
            }
            const double a2 = A.x * A.x + A.y * A.y, b2 = B.x * B.x + B.y * B.y, c2 = C.x * C.x + C.y * C.y;
            const ON_2dPoint cc((a2 * (B.y - C.y) + b2 * (C.y - A.y) + c2 * (A.y - B.y)) / d, (a2 * (C.x - B.x) + b2 * (A.x - C.x) + c2 * (B.x - A.x)) / d);
            const double shortest = std::min({A.DistanceTo(B), B.DistanceTo(C), C.DistanceTo(A)});
            const int at = m.encroaches(cc) || m.nearOutline(cc, 0.35 * std::min(h, longest)) ? -1 : m.locate(cc, ti);
            bool tooNear = at < 0;
            if (!tooNear)
                for (int v : tris[size_t(at)]) tooNear = tooNear || pts[size_t(v)].DistanceTo(cc) < 0.3 * std::min(h, std::max(shortest, 0.5 * longest));
            if (tooNear) {
                refused.insert(sorted);
                continue;
            }
            m.insert(cc, at);
            ++added;
            ++now;
        }
        m.smooth(3);
        if (!now) break;
    }
    m.removeFlats();
}

void refineGraded(std::vector<ON_2dPoint>& pts, std::vector<std::array<int, 3>>& tris, const std::set<std::pair<int, int>>& fixed,
                  const std::function<double(const ON_2dPoint&)>& sizeAt, double smallest, size_t limit, double minAngle)
{
    if (pts.size() < 3 || tris.empty() || !(smallest > 0)) return;
    Mesher m(pts, tris);
    ON_2dPoint lo(1e300, 1e300), hi(-1e300, -1e300);
    for (const auto& p : pts) lo.x = std::min(lo.x, p.x), lo.y = std::min(lo.y, p.y), hi.x = std::max(hi.x, p.x), hi.y = std::max(hi.y, p.y);
    const double size = std::max(hi.x - lo.x, hi.y - lo.y);
    if (!(size > 0)) return;
    m.eps = 1e-12 * size * size;
    m.h = smallest;
    m.lo = lo;
    m.onOutline.assign(pts.size(), 0);
    double longestSide = 0;
    for (const auto& [a, b] : fixed) {
        m.fixedSides.insert(key(std::min(a, b), std::max(a, b)));
        m.outline.push_back({a, b});
        m.onOutline[size_t(a)] = m.onOutline[size_t(b)] = 1;
        longestSide = std::max(longestSide, pts[size_t(a)].DistanceTo(pts[size_t(b)]));
    }
    m.wide = true;
    m.cell = std::max({smallest, size / 300, 1e-9 * size});
    m.indexOutline();
    for (size_t i = 0; i < tris.size(); ++i) m.link(int(i));
    m.removeFlats();
    m.legalizeAll();
    auto want = [&](const ON_2dPoint& p) { return std::max(smallest, sizeAt(p)); };
    const double angleLimit = minAngle * ON_PI / 180;
    size_t added = 0;
    // 1. Points spread over the face at the size wanted where they fall (each at least 0.85 of it from every point
    // already there, half of it from the outline), row by row: what the lattice does in refineEven. Without them a
    // fan whose circumcentres all fall by the outline (a long side of a box next to a finely divided one) stays a fan.
    {
        const double hc = std::max(smallest, size / 150);
        std::unordered_map<std::uint64_t, std::vector<int>> near;
        auto cellOf = [&](double v, double o) { return (long long)std::floor((v - o) / hc); };
        auto put = [&](int i) { near[m.cellKey(cellOf(pts[size_t(i)].x, lo.x), cellOf(pts[size_t(i)].y, lo.y))].push_back(i); };
        for (int i = 0; i < int(pts.size()); ++i) put(i);
        auto clear = [&](const ON_2dPoint& p, double r) {
            const long long n = std::min<long long>(40, (long long)std::ceil(r / hc));
            const long long ci = cellOf(p.x, lo.x), cj = cellOf(p.y, lo.y);
            for (long long di = -n; di <= n; ++di)
                for (long long dj = -n; dj <= n; ++dj) {
                    const auto it = near.find(m.cellKey(ci + di, cj + dj));
                    if (it == near.end()) continue;
                    for (int i : it->second)
                        if (pts[size_t(i)].DistanceTo(p) < r) return false;
                }
            return true;
        };
        const double step = std::max(smallest, size / 400);
        int hint = 0;
        for (double y = lo.y + 0.5 * step; y < hi.y && added < limit && !interrupted(); y += step)
            for (double x = lo.x + 0.5 * step; x < hi.x && added < limit;) {
                const ON_2dPoint p(x, y);
                const double hp = want(p);
                x += std::max(step, 0.25 * hp);
                if (m.nearOutline(p, 0.5 * hp) || !clear(p, 0.85 * hp)) continue;
                const int t = m.locate(p, hint);
                if (t < 0) continue;
                hint = t;
                m.insert(p, t);
                put(int(pts.size()) - 1);
                ++added;
            }
        m.smooth(4);
    }
    // 2. Poor or too long triangles' circumcentres, round after round.
    std::set<std::array<int, 3>> refused;
    for (int round = 0; round < 40 && added < limit && !interrupted(); ++round) {
        std::vector<std::pair<double, int>> poor;
        for (size_t ti = 0; ti < tris.size(); ++ti) {
            const auto& t = tris[ti];
            const ON_2dPoint &A = pts[size_t(t[0])], &B = pts[size_t(t[1])], &C = pts[size_t(t[2])];
            const auto [ang, longest] = shapeOf(A, B, C);
            const double h = want((A + B + C) / 3);
            if (ang < angleLimit || longest > 1.45 * h) poor.push_back({ang - longest / h, int(ti)});
        }
        if (poor.empty()) break;
        std::sort(poor.begin(), poor.end());
        int now = 0;
        for (const auto& [score, ti] : poor) {
            if (added >= limit) break;
            const auto t = tris[size_t(ti)];
            const ON_2dPoint &A = pts[size_t(t[0])], &B = pts[size_t(t[1])], &C = pts[size_t(t[2])];
            const auto [ang, longest] = shapeOf(A, B, C);
            const double h = want((A + B + C) / 3);
            if (!(ang < angleLimit || longest > 1.45 * h)) continue;  // changed since
            std::array<int, 3> sorted = t;
            std::sort(sorted.begin(), sorted.end());
            if (refused.count(sorted)) continue;
            const double d = 2 * cross2(A, B, C);
            if (!(std::fabs(d) > m.eps)) {
                refused.insert(sorted);
                continue;
            }
            const double a2 = A.x * A.x + A.y * A.y, b2 = B.x * B.x + B.y * B.y, c2 = C.x * C.x + C.y * C.y;
            const ON_2dPoint cc((a2 * (B.y - C.y) + b2 * (C.y - A.y) + c2 * (A.y - B.y)) / d, (a2 * (C.x - B.x) + b2 * (A.x - C.x) + c2 * (B.x - A.x)) / d);
            const double hc = want(cc);
            const double shortest = std::min({A.DistanceTo(B), B.DistanceTo(C), C.DistanceTo(A)});
            const int at = m.encroaches(cc) || m.nearOutline(cc, std::min(m.cell, 0.35 * std::min(hc, longest))) ? -1 : m.locate(cc, ti);
            bool tooNear = at < 0;
            if (!tooNear)
                for (int v : tris[size_t(at)]) tooNear = tooNear || pts[size_t(v)].DistanceTo(cc) < 0.3 * std::min(hc, std::max(shortest, 0.5 * longest));
            if (tooNear) {
                refused.insert(sorted);
                continue;
            }
            m.insert(cc, at);
            ++added;
            ++now;
        }
        m.smooth(2);
        if (!now || (round >= 3 && size_t(now) * 200 < tris.size())) break;  // the last few: not worth a round each
    }
    m.smooth(4);
    m.removeFlats();
}

std::vector<std::array<int, 3>> earClipPolygon(const std::vector<ON_2dPoint>& poly);  // Meshing.cpp

double outlineDelaunayMinAngle(const std::vector<ON_2dPoint>& poly)
{
    if (poly.size() < 3) return 0;
    std::vector<ON_2dPoint> pts = poly;
    std::vector<std::array<int, 3>> tris = earClipPolygon(pts);
    if (tris.size() + 2 != pts.size()) return 0;
    Mesher m(pts, tris);
    ON_2dPoint lo(1e300, 1e300), hi(-1e300, -1e300);
    for (const auto& p : pts) lo.x = std::min(lo.x, p.x), lo.y = std::min(lo.y, p.y), hi.x = std::max(hi.x, p.x), hi.y = std::max(hi.y, p.y);
    const double size = std::max(hi.x - lo.x, hi.y - lo.y);
    m.eps = 1e-12 * size * size;
    for (size_t k = 0; k < pts.size(); ++k) {
        const int a = int(k), b = int((k + 1) % pts.size());
        m.fixedSides.insert(key(std::min(a, b), std::max(a, b)));
    }
    for (size_t i = 0; i < tris.size(); ++i) m.link(int(i));
    m.legalizeAll();
    double worst = ON_PI;
    for (const auto& t : tris) worst = std::min(worst, shapeOf(pts[size_t(t[0])], pts[size_t(t[1])], pts[size_t(t[2])]).first);
    return worst * 180 / ON_PI;
}

TriangleQuality triangleQuality(const std::vector<ON_3dPoint>& v, const std::vector<std::array<int, 3>>& t)
{
    TriangleQuality q;
    q.triangles = int(t.size());
    if (t.empty()) return q;
    double minA = 1e300, sumMin = 0;
    std::map<std::pair<int, int>, double> edges;
    for (const auto& f : t) {
        const ON_3dPoint &A = v[size_t(f[0])], &B = v[size_t(f[1])], &C = v[size_t(f[2])];
        const double a = B.DistanceTo(C), b = C.DistanceTo(A), c = A.DistanceTo(B);
        double smallest = 0;
        if (a > 0 && b > 0 && c > 0) {
            const double angA = std::acos(std::clamp((b * b + c * c - a * a) / (2 * b * c), -1.0, 1.0));
            const double angB = std::acos(std::clamp((a * a + c * c - b * b) / (2 * a * c), -1.0, 1.0));
            smallest = std::min({angA, angB, ON_PI - angA - angB}) * 180 / ON_PI;
        }
        minA = std::min(minA, smallest);
        sumMin += smallest;
        for (int k = 0; k < 3; ++k) {
            const int x = f[size_t(k)], y = f[size_t((k + 1) % 3)];
            edges[{std::min(x, y), std::max(x, y)}] = v[size_t(x)].DistanceTo(v[size_t(y)]);
        }
    }
    q.minAngle = minA;
    q.meanMinAngle = sumMin / double(t.size());
    double sum = 0, sum2 = 0, shortest = 1e300, longest = 0;
    for (const auto& [e, len] : edges) {
        sum += len, sum2 += len * len;
        shortest = std::min(shortest, len), longest = std::max(longest, len);
    }
    const double n = double(edges.size());
    q.edgeMean = sum / n;
    q.edgeSpread = q.edgeMean > 0 ? std::sqrt(std::max(0.0, sum2 / n - q.edgeMean * q.edgeMean)) / q.edgeMean : 0;
    q.edgeMaxOverMin = shortest > 0 ? longest / shortest : 1e300;
    return q;
}

TriangleQuality triangleQuality(const ON_Mesh& m)
{
    std::vector<ON_3dPoint> v;
    for (int i = 0; i < m.VertexCount(); ++i) v.push_back(m.Vertex(i));
    std::vector<std::array<int, 3>> t;
    for (int i = 0; i < m.FaceCount(); ++i) {
        const ON_MeshFace& f = m.m_F[i];
        if (f.IsTriangle()) t.push_back({f.vi[0], f.vi[1], f.vi[2]});
        else if (v[size_t(f.vi[0])].DistanceTo(v[size_t(f.vi[2])]) <= v[size_t(f.vi[1])].DistanceTo(v[size_t(f.vi[3])])) {
            t.push_back({f.vi[0], f.vi[1], f.vi[2]});
            t.push_back({f.vi[0], f.vi[2], f.vi[3]});
        } else {
            t.push_back({f.vi[0], f.vi[1], f.vi[3]});
            t.push_back({f.vi[1], f.vi[2], f.vi[3]});
        }
    }
    return triangleQuality(v, t);
}

}  // namespace dn

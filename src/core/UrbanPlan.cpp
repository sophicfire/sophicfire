// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 45B: streets, blocks, lots and footprints in a plane (UrbanPlan.h). Our own code.
#include "core/UrbanPlan.h"

#include "core/arch/StraightSkeleton.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <numeric>
#include <unordered_map>

namespace dn::urban {

namespace {

constexpr double kPi = 3.14159265358979323846;

double cross(const ON_2dVector& a, const ON_2dVector& b)
{
    return a.x * b.y - a.y * b.x;
}
double dot(const ON_2dVector& a, const ON_2dVector& b)
{
    return a.x * b.x + a.y * b.y;
}
double len(const ON_2dVector& a)
{
    return std::sqrt(a.x * a.x + a.y * a.y);
}
ON_2dVector unit(const ON_2dVector& a)
{
    const double l = len(a);
    return l > 0 ? ON_2dVector(a.x / l, a.y / l) : ON_2dVector(0, 0);
}
ON_2dVector leftOf(const ON_2dVector& a)
{
    return ON_2dVector(-a.y, a.x);
}
Pt at(const Pt& p, const ON_2dVector& d, double s)
{
    return Pt(p.x + d.x * s, p.y + d.y * s);
}
ON_2dVector dirOf(double angle)
{
    return ON_2dVector(std::cos(angle), std::sin(angle));
}

// splitmix64: a number in [0, 1) from a seed and a few integers (the same on every machine).
double hash01(long long seed, long long a, long long b)
{
    std::uint64_t z = std::uint64_t(seed) * 0x9E3779B97F4A7C15ull + std::uint64_t(a) * 0xBF58476D1CE4E5B9ull + std::uint64_t(b) * 0x94D049BB133111EBull;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    z ^= z >> 31;
    return double(z >> 11) / double(1ull << 53);
}

// An arc round c from angle a0 turning by `sweep` (radians, either way), as segments.
void addArc(std::vector<Seg>& segs, const Pt& c, double r, double a0, double sweep)
{
    if (r <= 0 || std::fabs(sweep) < 1e-12) return;
    const int n = std::max(1, int(std::ceil(std::fabs(sweep) / (kPi / 18))));  // 10 degrees a piece
    Pt prev = at(c, dirOf(a0), r);
    for (int i = 1; i <= n; ++i) {
        const Pt p = at(c, dirOf(a0 + sweep * i / n), r);
        segs.push_back({prev, p});
        prev = p;
    }
}

double angleOf(const ON_2dVector& d)
{
    return std::atan2(d.y, d.x);
}

// The signed turn (radians, left positive) from direction a to direction b.
double turnOf(const ON_2dVector& a, const ON_2dVector& b)
{
    return std::atan2(cross(a, b), dot(a, b));
}

struct CellKey {
    long long x, y;
    bool operator==(const CellKey& o) const { return x == o.x && y == o.y; }
};
struct CellHash {
    size_t operator()(const CellKey& k) const { return size_t(k.x * 73856093LL ^ k.y * 19349663LL); }
};

// A point inside the loops (the first the outline): the middle of the widest chord along a few horizontal and
// vertical lines.
Pt insidePoint(const std::vector<Ring>& rings)
{
    const Ring& o = rings.front();
    double lo[2] = {o[0].x, o[0].y}, hi[2] = {o[0].x, o[0].y};
    for (const Pt& p : o) {
        lo[0] = std::min(lo[0], p.x), hi[0] = std::max(hi[0], p.x);
        lo[1] = std::min(lo[1], p.y), hi[1] = std::max(hi[1], p.y);
    }
    double best = -1;
    Pt bestP = o[0];
    std::vector<double> xs;
    for (int axis = 0; axis < 2; ++axis) {
        const int other = 1 - axis;
        for (int k = 1; k <= 9; ++k) {
            const double c = lo[axis] + (hi[axis] - lo[axis]) * (k / 10.0 + 0.0123456789 * ((k % 3) - 1) + 0.000731);
            xs.clear();
            for (const Ring& r : rings)
                for (size_t i = 0; i < r.size(); ++i) {
                    const Pt& p = r[i];
                    const Pt& q = r[(i + 1) % r.size()];
                    const double pc = axis ? p.y : p.x, qc = axis ? q.y : q.x;
                    if ((pc > c) != (qc > c)) {
                        const double po = other ? p.y : p.x, qo = other ? q.y : q.x;
                        xs.push_back(po + (c - pc) * (qo - po) / (qc - pc));
                    }
                }
            std::sort(xs.begin(), xs.end());
            for (size_t i = 0; i + 1 < xs.size(); i += 2) {
                const double w = xs[i + 1] - xs[i];
                if (w > best) {
                    best = w;
                    const double m = (xs[i] + xs[i + 1]) / 2;
                    bestP = axis ? Pt(m, c) : Pt(c, m);
                }
            }
        }
    }
    return bestP;
}

}  // namespace

// ---------------------------------------------------------------- small geometry

double signedArea(const Ring& r)
{
    double a = 0;
    for (size_t i = 0; i < r.size(); ++i) {
        const Pt& p = r[i];
        const Pt& q = r[(i + 1) % r.size()];
        a += p.x * q.y - q.x * p.y;
    }
    return a / 2;
}

double Region::area() const
{
    double a = std::fabs(signedArea(outer));
    for (const Ring& h : holes) a -= std::fabs(signedArea(h));
    return a;
}

bool inRing(const Ring& r, const Pt& p)
{
    bool in = false;
    for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++) {
        const Pt& a = r[i];
        const Pt& b = r[j];
        if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) in = !in;
    }
    return in;
}

bool Region::contains(const Pt& p) const
{
    if (outer.size() < 3 || !inRing(outer, p)) return false;
    for (const Ring& h : holes)
        if (inRing(h, p)) return false;
    return true;
}

double distToSegment(const Pt& p, const Pt& a, const Pt& b, double* tOut)
{
    const ON_2dVector d = b - a;
    const double l2 = dot(d, d);
    double t = l2 > 0 ? dot(p - a, d) / l2 : 0;
    t = std::clamp(t, 0.0, 1.0);
    if (tOut) *tOut = t;
    const Pt q = at(a, d, t);
    return len(p - q);
}

double distToRing(const Ring& r, const Pt& p)
{
    double best = 1e300;
    for (size_t i = 0; i < r.size(); ++i) best = std::min(best, distToSegment(p, r[i], r[(i + 1) % r.size()]));
    return best;
}

Pt centroid(const Ring& r)
{
    double a = 0, cx = 0, cy = 0;
    for (size_t i = 0; i < r.size(); ++i) {
        const Pt& p = r[i];
        const Pt& q = r[(i + 1) % r.size()];
        const double c = p.x * q.y - q.x * p.y;
        a += c, cx += (p.x + q.x) * c, cy += (p.y + q.y) * c;
    }
    if (std::fabs(a) < 1e-300) return r.empty() ? Pt(0, 0) : r[0];
    return Pt(cx / (3 * a), cy / (3 * a));
}

Ring simplify(const Ring& rin, double tol)
{
    Ring r;
    for (const Pt& p : rin)
        if (r.empty() || len(p - r.back()) > tol) r.push_back(p);
    while (r.size() > 1 && len(r.front() - r.back()) <= tol) r.pop_back();
    bool changed = true;
    while (changed && r.size() > 3) {
        changed = false;
        for (size_t i = 0; i < r.size() && r.size() > 3; ++i) {
            const Pt& a = r[(i + r.size() - 1) % r.size()];
            const Pt& b = r[i];
            const Pt& c = r[(i + 1) % r.size()];
            const ON_2dVector ac = c - a;
            const double l = len(ac);
            const double off = l > 0 ? std::fabs(cross(ac, b - a)) / l : len(b - a);
            if (off <= tol && dot(b - a, ac) > 0 && dot(c - b, ac) > 0) {
                r.erase(r.begin() + long(i));
                changed = true;
                --i;
            }
        }
    }
    return r;
}

Obb orientedBox(const std::vector<Pt>& ptsIn)
{
    Obb best;
    if (ptsIn.empty()) return best;
    // Convex hull (monotone chain).
    std::vector<Pt> pts = ptsIn;
    std::sort(pts.begin(), pts.end(), [](const Pt& a, const Pt& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    std::vector<Pt> h(2 * pts.size());
    size_t k = 0;
    for (size_t i = 0; i < pts.size(); ++i) {
        while (k >= 2 && cross(h[k - 1] - h[k - 2], pts[i] - h[k - 2]) <= 0) --k;
        h[k++] = pts[i];
    }
    for (size_t i = pts.size() - 1, t = k + 1; i-- > 0;) {
        while (k >= t && cross(h[k - 1] - h[k - 2], pts[i] - h[k - 2]) <= 0) --k;
        h[k++] = pts[i];
    }
    h.resize(k > 1 ? k - 1 : k);
    double bestArea = 1e300;
    for (size_t i = 0; i < h.size(); ++i) {
        const ON_2dVector u = unit(h[(i + 1) % h.size()] - h[i]);
        if (len(u) == 0) continue;
        const ON_2dVector v = leftOf(u);
        double u0 = 1e300, u1 = -1e300, v0 = 1e300, v1 = -1e300;
        for (const Pt& p : h) {
            const ON_2dVector d = p - h[0];
            u0 = std::min(u0, dot(d, u)), u1 = std::max(u1, dot(d, u));
            v0 = std::min(v0, dot(d, v)), v1 = std::max(v1, dot(d, v));
        }
        const double a = (u1 - u0) * (v1 - v0);
        if (a < bestArea - 1e-9 * std::max(1.0, bestArea)) {
            bestArea = a;
            Obb o;
            o.c = at(at(h[0], u, (u0 + u1) / 2), v, (v0 + v1) / 2);
            if (u1 - u0 >= v1 - v0) {
                o.u = u, o.hu = (u1 - u0) / 2, o.hv = (v1 - v0) / 2;
            } else {
                o.u = v, o.hu = (v1 - v0) / 2, o.hv = (u1 - u0) / 2;
            }
            best = o;
        }
    }
    if (bestArea == 1e300) best.c = pts[0];
    return best;
}

double epsFor(const std::vector<Pt>& pts)
{
    if (pts.empty()) return 1e-6;
    double x0 = pts[0].x, x1 = x0, y0 = pts[0].y, y1 = y0;
    for (const Pt& p : pts) x0 = std::min(x0, p.x), x1 = std::max(x1, p.x), y0 = std::min(y0, p.y), y1 = std::max(y1, p.y);
    const double ext = std::max({x1 - x0, y1 - y0, std::fabs(x0), std::fabs(x1), std::fabs(y0), std::fabs(y1), 1.0});
    return std::max(1e-6, ext * 1e-7);
}

void addSegments(const Ring& r, std::vector<Seg>& segs)
{
    for (size_t i = 0; i < r.size(); ++i) segs.push_back({r[i], r[(i + 1) % r.size()]});
}

void addSegments(const Region& r, std::vector<Seg>& segs)
{
    addSegments(r.outer, segs);
    for (const Ring& h : r.holes) addSegments(h, segs);
}

// ---------------------------------------------------------------- the arrangement

Arrangement::Arrangement(const std::vector<Seg>& segsIn, double eps)
{
    std::vector<Seg> segs;
    segs.reserve(segsIn.size());
    for (const Seg& s : segsIn)
        if (std::isfinite(s.a.x) && std::isfinite(s.a.y) && std::isfinite(s.b.x) && std::isfinite(s.b.y) && len(s.b - s.a) > eps) segs.push_back(s);
    const size_t n = segs.size();
    if (n == 0) return;

    // Candidate pairs from a grid over the segments' boxes.
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    for (const Seg& s : segs) {
        x0 = std::min({x0, s.a.x, s.b.x}), x1 = std::max({x1, s.a.x, s.b.x});
        y0 = std::min({y0, s.a.y, s.b.y}), y1 = std::max({y1, s.a.y, s.b.y});
    }
    const int gn = std::clamp(int(std::sqrt(double(n))), 1, 256);
    const double cw = std::max((x1 - x0) / gn, eps * 4), ch = std::max((y1 - y0) / gn, eps * 4);
    std::vector<std::vector<int>> cells(size_t(gn) * size_t(gn));
    auto cx = [&](double x) { return std::clamp(int((x - x0) / cw), 0, gn - 1); };
    auto cy = [&](double y) { return std::clamp(int((y - y0) / ch), 0, gn - 1); };
    for (size_t i = 0; i < n; ++i) {
        const Seg& s = segs[i];
        const int ax = cx(std::min(s.a.x, s.b.x) - eps), bx = cx(std::max(s.a.x, s.b.x) + eps);
        const int ay = cy(std::min(s.a.y, s.b.y) - eps), by = cy(std::max(s.a.y, s.b.y) + eps);
        for (int gx = ax; gx <= bx; ++gx)
            for (int gy = ay; gy <= by; ++gy) cells[size_t(gx) * size_t(gn) + size_t(gy)].push_back(int(i));
    }
    std::vector<std::uint64_t> pairs;
    for (const auto& c : cells)
        for (size_t a = 0; a < c.size(); ++a)
            for (size_t b = a + 1; b < c.size(); ++b) {
                const std::uint64_t i = std::uint64_t(std::min(c[a], c[b])), j = std::uint64_t(std::max(c[a], c[b]));
                pairs.push_back(i * n + j);
            }
    std::sort(pairs.begin(), pairs.end());
    pairs.erase(std::unique(pairs.begin(), pairs.end()), pairs.end());

    std::vector<std::vector<double>> par(n, std::vector<double>{0.0, 1.0});
    for (const std::uint64_t key : pairs) {
        const size_t i = size_t(key / n), j = size_t(key % n);
        const Seg& s = segs[i];
        const Seg& t = segs[j];
        if (std::max(s.a.x, s.b.x) + eps < std::min(t.a.x, t.b.x) || std::max(t.a.x, t.b.x) + eps < std::min(s.a.x, s.b.x) ||
            std::max(s.a.y, s.b.y) + eps < std::min(t.a.y, t.b.y) || std::max(t.a.y, t.b.y) + eps < std::min(s.a.y, s.b.y))
            continue;
        double tt = 0;
        if (distToSegment(t.a, s.a, s.b, &tt) <= eps) par[i].push_back(tt);
        if (distToSegment(t.b, s.a, s.b, &tt) <= eps) par[i].push_back(tt);
        if (distToSegment(s.a, t.a, t.b, &tt) <= eps) par[j].push_back(tt);
        if (distToSegment(s.b, t.a, t.b, &tt) <= eps) par[j].push_back(tt);
        const ON_2dVector d1 = s.b - s.a, d2 = t.b - t.a;
        const double den = cross(d1, d2);
        if (std::fabs(den) > 1e-12 * len(d1) * len(d2)) {
            const ON_2dVector w = t.a - s.a;
            const double a = cross(w, d2) / den, b = cross(w, d1) / den;
            if (a > 0 && a < 1 && b > 0 && b < 1) {
                par[i].push_back(a);
                par[j].push_back(b);
            }
        }
    }

    // Points snapped together within eps.
    std::unordered_map<CellKey, std::vector<int>, CellHash> grid;
    auto snap = [&](const Pt& p) {
        const long long gx = (long long)std::floor(p.x / eps), gy = (long long)std::floor(p.y / eps);
        for (long long dx = -1; dx <= 1; ++dx)
            for (long long dy = -1; dy <= 1; ++dy) {
                const auto it = grid.find(CellKey{gx + dx, gy + dy});
                if (it == grid.end()) continue;
                for (const int v : it->second)
                    if (len(m_v[size_t(v)] - p) <= eps) return v;
            }
        m_v.push_back(p);
        grid[CellKey{gx, gy}].push_back(int(m_v.size() - 1));
        return int(m_v.size() - 1);
    };
    std::vector<std::pair<int, int>> edges;
    for (size_t i = 0; i < n; ++i) {
        std::vector<double>& ps = par[i];
        std::sort(ps.begin(), ps.end());
        int prev = -1;
        for (const double t : ps) {
            const int v = snap(at(segs[i].a, segs[i].b - segs[i].a, t));
            if (prev >= 0 && v != prev) edges.push_back({std::min(prev, v), std::max(prev, v)});
            prev = v;
        }
    }
    std::sort(edges.begin(), edges.end());
    edges.erase(std::unique(edges.begin(), edges.end()), edges.end());

    // Dangling edges (an end on nothing) bound no face: taken away until none is left.
    const size_t nv = m_v.size();
    std::vector<std::vector<int>> at_(nv);
    for (size_t e = 0; e < edges.size(); ++e) {
        at_[size_t(edges[e].first)].push_back(int(e));
        at_[size_t(edges[e].second)].push_back(int(e));
    }
    std::vector<int> degree(nv);
    for (size_t v = 0; v < nv; ++v) degree[v] = int(at_[v].size());
    std::vector<unsigned char> alive(edges.size(), 1);
    std::vector<int> queue;
    for (size_t v = 0; v < nv; ++v)
        if (degree[v] == 1) queue.push_back(int(v));
    while (!queue.empty()) {
        const int v = queue.back();
        queue.pop_back();
        if (degree[size_t(v)] != 1) continue;
        for (const int e : at_[size_t(v)])
            if (alive[size_t(e)]) {
                alive[size_t(e)] = 0;
                const int w = edges[size_t(e)].first == v ? edges[size_t(e)].second : edges[size_t(e)].first;
                --degree[size_t(v)];
                if (--degree[size_t(w)] == 1) queue.push_back(w);
                break;
            }
    }

    // Half-edges and the next one round each face (the face on the left).
    std::vector<std::vector<int>> out(nv);
    for (size_t e = 0; e < edges.size(); ++e) {
        if (!alive[e]) continue;
        const int h = int(m_to.size());
        m_to.push_back(edges[e].second);
        m_to.push_back(edges[e].first);
        out[size_t(edges[e].first)].push_back(h);
        out[size_t(edges[e].second)].push_back(h + 1);
    }
    const size_t nh = m_to.size();
    std::vector<int> pos(nh);
    for (size_t v = 0; v < nv; ++v) {
        auto& o = out[v];
        std::sort(o.begin(), o.end(), [&](int a, int b) { return angleOf(m_v[size_t(m_to[size_t(a)])] - m_v[v]) < angleOf(m_v[size_t(m_to[size_t(b)])] - m_v[v]); });
        for (size_t i = 0; i < o.size(); ++i) pos[size_t(o[i])] = int(i);
    }
    m_next.assign(nh, -1);
    for (size_t h = 0; h < nh; ++h) {
        const int v = m_to[h];
        const auto& o = out[size_t(v)];
        const int twin = int(h ^ 1);
        const int k = pos[size_t(twin)];
        m_next[h] = o[size_t((k - 1 + int(o.size())) % int(o.size()))];
    }

    // Cycles; counterclockwise ones are faces, the others the outlines of connected parts (holes in a face round them).
    std::vector<int> cycleOf(nh, -1);
    std::vector<double> cycleArea;
    for (size_t h = 0; h < nh; ++h) {
        if (cycleOf[h] >= 0) continue;
        std::vector<int> cyc;
        int e = int(h);
        double a = 0;
        size_t guard = 0;
        do {
            cycleOf[size_t(e)] = int(m_cycles.size());
            cyc.push_back(e);
            const Pt& p = from(e);
            const Pt& q = to(e);
            a += p.x * q.y - q.x * p.y;
            e = m_next[size_t(e)];
        } while (e != int(h) && ++guard <= nh);
        m_cycles.push_back(std::move(cyc));
        cycleArea.push_back(a / 2);
    }
    // Parts (union-find over the points).
    std::vector<int> parent(nv);
    std::iota(parent.begin(), parent.end(), 0);
    std::function<int(int)> find = [&](int x) {
        while (parent[size_t(x)] != x) x = parent[size_t(x)] = parent[size_t(parent[size_t(x)])];
        return x;
    };
    for (size_t h = 0; h < nh; h += 2) parent[size_t(find(m_to[h]))] = find(m_to[h + 1]);

    m_faceOf.assign(nh, -1);
    const double tiny = eps * eps;
    std::vector<int> faceOfCycle(m_cycles.size(), -1);
    for (size_t c = 0; c < m_cycles.size(); ++c)
        if (cycleArea[c] > tiny) {
            faceOfCycle[c] = int(m_faces.size());
            Face f;
            f.cycles.push_back(int(c));
            f.area = cycleArea[c];
            m_faces.push_back(std::move(f));
        }
    std::vector<Ring> faceRing(m_faces.size());
    std::vector<std::array<double, 4>> faceBox(m_faces.size());
    for (size_t f = 0; f < m_faces.size(); ++f) {
        faceRing[f] = cycleRings({m_faces[f].cycles[0]}).front();
        std::array<double, 4> b{1e300, 1e300, -1e300, -1e300};
        for (const Pt& p : faceRing[f]) b = {std::min(b[0], p.x), std::min(b[1], p.y), std::max(b[2], p.x), std::max(b[3], p.y)};
        faceBox[f] = b;
    }
    for (size_t c = 0; c < m_cycles.size(); ++c) {
        if (faceOfCycle[c] >= 0) continue;
        const int part = find(m_to[size_t(m_cycles[c][0])]);
        const Pt q = from(m_cycles[c][0]);
        int best = -1;
        for (size_t f = 0; f < m_faces.size(); ++f) {
            const auto& b = faceBox[f];
            if (q.x < b[0] || q.x > b[2] || q.y < b[1] || q.y > b[3]) continue;
            if (find(m_to[size_t(m_cycles[size_t(m_faces[f].cycles[0])][0])]) == part) continue;
            if ((best < 0 || m_faces[f].area < m_faces[size_t(best)].area) && inRing(faceRing[f], q)) best = int(f);
        }
        if (best >= 0) {
            faceOfCycle[c] = best;
            m_faces[size_t(best)].cycles.push_back(int(c));
            m_faces[size_t(best)].area += cycleArea[c];
        }
    }
    for (size_t c = 0; c < m_cycles.size(); ++c)
        for (const int h : m_cycles[c]) m_faceOf[size_t(h)] = faceOfCycle[c];
    for (Face& f : m_faces) {
        std::vector<Ring> rings;
        for (const int c : f.cycles) rings.push_back(cycleRings({c}).front());
        f.inside = insidePoint(rings);
    }
}

std::vector<Ring> Arrangement::cycleRings(const std::vector<int>& cycles) const
{
    std::vector<Ring> rings;
    for (const int c : cycles) {
        Ring r;
        for (const int h : m_cycles[size_t(c)]) r.push_back(from(h));
        rings.push_back(std::move(r));
    }
    return rings;
}

std::vector<std::vector<Region>> Arrangement::dissolve(const std::vector<int>& label, int labels) const
{
    std::vector<std::vector<Region>> result(size_t(std::max(0, labels)));
    const size_t nh = m_to.size();
    auto lab = [&](int h) {
        const int f = m_faceOf[size_t(h)];
        return f >= 0 && size_t(f) < label.size() ? label[size_t(f)] : -1;
    };
    std::vector<unsigned char> used(nh, 0);
    std::vector<std::vector<Ring>> outers(result.size()), holes(result.size());
    for (size_t h0 = 0; h0 < nh; ++h0) {
        const int L = lab(int(h0));
        if (L < 0 || L >= labels || used[h0] || lab(int(h0 ^ 1)) == L) continue;
        Ring ring;
        int e = int(h0);
        size_t guard = 0;
        do {
            used[size_t(e)] = 1;
            ring.push_back(from(e));
            int e2 = m_next[size_t(e)];
            size_t g2 = 0;
            while (lab(e2 ^ 1) == L && ++g2 <= nh) e2 = m_next[size_t(e2 ^ 1)];
            e = e2;
        } while (e != int(h0) && ++guard <= nh);
        if (ring.size() < 3) continue;
        const double a = signedArea(ring);
        if (a > 0)
            outers[size_t(L)].push_back(std::move(ring));
        else if (a < 0)
            holes[size_t(L)].push_back(std::move(ring));
    }
    for (size_t L = 0; L < result.size(); ++L) {
        for (Ring& o : outers[L]) result[L].push_back(Region{std::move(o), {}});
        for (Ring& h : holes[L]) {
            // A point just inside the region beside the hole's first edge.
            const ON_2dVector d = unit(h[1] - h[0]);
            const double l = len(h[1] - h[0]);
            const Pt q = at(at(h[0], d, l / 2), leftOf(d), std::max(1e-9, l * 1e-4));
            int best = -1;
            for (size_t i = 0; i < result[L].size(); ++i)
                if (inRing(result[L][i].outer, q) &&
                    (best < 0 || std::fabs(signedArea(result[L][i].outer)) < std::fabs(signedArea(result[L][size_t(best)].outer))))
                    best = int(i);
            if (best >= 0) result[L][size_t(best)].holes.push_back(std::move(h));
        }
    }
    return result;
}

std::vector<std::vector<std::pair<int, double>>> Arrangement::adjacency(const std::vector<int>& label, int labels) const
{
    std::vector<std::map<int, double>> m(size_t(std::max(0, labels)));
    auto lab = [&](int h) {
        const int f = m_faceOf[size_t(h)];
        return f >= 0 && size_t(f) < label.size() ? label[size_t(f)] : -1;
    };
    for (size_t h = 0; h < m_to.size(); ++h) {
        const int a = lab(int(h)), b = lab(int(h ^ 1));
        if (a >= 0 && b >= 0 && a != b && a < labels && b < labels) m[size_t(a)][b] += len(to(int(h)) - from(int(h)));
    }
    std::vector<std::vector<std::pair<int, double>>> out(m.size());
    for (size_t i = 0; i < m.size(); ++i) out[i].assign(m[i].begin(), m[i].end());
    return out;
}

std::vector<Region> regionWhere(const std::vector<Seg>& segs, double eps, const std::function<bool(const Pt&)>& keep)
{
    Arrangement arr(segs, eps);
    std::vector<int> label(size_t(arr.faceCount()), -1);
    for (int f = 0; f < arr.faceCount(); ++f)
        if (keep(arr.faceInside(f))) label[size_t(f)] = 0;
    auto r = arr.dissolve(label, 1);
    std::vector<Region> out;
    for (Region& g : r[0])
        if (g.area() > 1e4 * eps * eps) out.push_back(std::move(g));
    return out;
}

// ---------------------------------------------------------------- offsets

namespace {

// Each edge of a region (outer ring, then holes): its ends.
std::vector<Seg> edgesOf(const Region& r)
{
    std::vector<Seg> e;
    addSegments(r, e);
    return e;
}

// The candidate lines of an offset to the left (inward; `sign` -1: to the right, outward) of each ring by dist[e]:
// each edge's offset line, carried past its ends far enough to meet its neighbour's, and arcs round the corners where
// the offset lines leave a gap (the outside of a turn) or the two edges' distances differ.
void offsetCandidates(const Region& r, const std::vector<double>& dist, double sign, std::vector<Seg>& segs)
{
    std::vector<const Ring*> rings{&r.outer};
    for (const Ring& h : r.holes) rings.push_back(&h);
    double dmax = 0;
    for (const double d : dist) dmax = std::max(dmax, d);
    size_t e0 = 0;
    for (const Ring* ring : rings) {
        const size_t n = ring->size();
        // The turn at each point (point i: from edge i - 1 to edge i).
        std::vector<double> turn(n);
        for (size_t i = 0; i < n; ++i) {
            const Pt& p0 = (*ring)[(i + n - 1) % n];
            const Pt& p1 = (*ring)[i];
            const Pt& p2 = (*ring)[(i + 1) % n];
            turn[i] = turnOf(unit(p1 - p0), unit(p2 - p1));
        }
        auto ext = [&](size_t i) {
            const double t = std::min(std::fabs(turn[i]), 175.0 * kPi / 180);
            return 1.2 * dmax * std::tan(t / 2) + 0.1 * dmax;
        };
        for (size_t i = 0; i < n; ++i) {
            const size_t j = (i + 1) % n;
            const double d = dist[e0 + i];
            const Pt& a = (*ring)[i];
            const Pt& b = (*ring)[j];
            const ON_2dVector u = unit(b - a);
            const ON_2dVector nrm = leftOf(u) * sign;
            if (d > 0) segs.push_back({at(at(a, nrm, d), u, -ext(i)), at(at(b, nrm, d), u, ext(j))});
            const double d2 = dist[e0 + j];
            const ON_2dVector u2 = unit((*ring)[(j + 1) % n] - b);
            const double t = turnOf(u, u2);
            if (d > 0 && d2 > 0 && std::fabs(d - d2) <= 1e-12 * std::max(1.0, d)) {
                if (t * sign < 0) addArc(segs, b, d, angleOf(nrm), t);
            } else {
                if (d > 0) addArc(segs, b, d, angleOf(nrm), -sign * kPi);
                if (d2 > 0) addArc(segs, b, d2, angleOf(leftOf(u2) * sign), sign * kPi);
            }
        }
        e0 += n;
    }
}

}  // namespace

namespace {

// Regions from closed loops (outer counterclockwise, holes clockwise): each hole goes to the smallest outer holding it.
std::vector<Region> regionsOfLoops(std::vector<Ring> loops, double eps)
{
    std::vector<Region> out;
    std::vector<Ring> holes;
    for (Ring& r : loops) {
        if (r.size() < 3) continue;
        const double a = signedArea(r);
        if (a > 1e4 * eps * eps)
            out.push_back(Region{std::move(r), {}});
        else if (a < -1e4 * eps * eps)
            holes.push_back(std::move(r));
    }
    for (Ring& h : holes) {
        int best = -1;
        for (size_t i = 0; i < out.size(); ++i)
            if (inRing(out[i].outer, centroid(h)) && (best < 0 || out[i].area() < out[size_t(best)].area())) best = int(i);
        if (best >= 0) out[size_t(best)].holes.push_back(std::move(h));
    }
    return out;
}

}  // namespace

std::vector<Region> skeletonSetback(const Region& r, const std::vector<double>& dist, std::vector<Seg>* arcs, bool& ok)
{
    ok = false;
    double dmax = 0;
    for (const double d : dist) dmax = std::max(dmax, d);
    if (!(dmax > 0)) {
        ok = true;
        return {r};
    }
    std::vector<arch::skel::Loop> loops;
    size_t e = 0;
    auto add = [&](const Ring& ring) {
        arch::skel::Loop l;
        l.pts.assign(ring.begin(), ring.end());
        for (size_t i = 0; i < ring.size() && e < dist.size(); ++i) l.speeds.push_back(dist[e++] / dmax);
        loops.push_back(std::move(l));
    };
    add(r.outer);
    for (const Ring& h : r.holes) add(h);
    if (e != dist.size()) return {};
    arch::skel::Options opt;
    opt.maxTime = dmax;
    const arch::skel::Result res = arch::skel::compute(loops, opt);
    if (!res.ok) return {};
    ok = true;
    if (arcs)
        for (const arch::skel::Arc& a : res.arcs)
            if (a.a >= 0 && a.b >= 0) arcs->push_back({res.nodes[size_t(a.a)].p, res.nodes[size_t(a.b)].p});
    std::vector<Ring> top;
    for (const auto& loop : res.top) {
        Ring ring;
        for (const int n : loop) ring.push_back(res.nodes[size_t(n)].p);
        top.push_back(std::move(ring));
    }
    return regionsOfLoops(std::move(top), epsFor(r.outer));
}

std::vector<Region> setbackRegion(const Region& r, const std::vector<double>& dist, double eps)
{
    const std::vector<Seg> edges = edgesOf(r);
    if (dist.size() != edges.size()) return {};
    std::vector<Seg> segs = edges;
    offsetCandidates(r, dist, 1, segs);
    return regionWhere(segs, eps, [&](const Pt& p) {
        if (!r.contains(p)) return false;
        for (size_t e = 0; e < edges.size(); ++e)
            if (dist[e] > 0 && distToSegment(p, edges[e].a, edges[e].b) < dist[e]) return false;
        return true;
    });
}

std::vector<Region> inset(const Region& r, double d, double eps)
{
    size_t n = r.outer.size();
    for (const Ring& h : r.holes) n += h.size();
    return setbackRegion(r, std::vector<double>(n, d), eps);
}

std::vector<Region> outset(const Region& r, double d, double eps)
{
    const std::vector<Seg> edges = edgesOf(r);
    std::vector<Seg> segs = edges;
    offsetCandidates(r, std::vector<double>(edges.size(), d), -1, segs);
    return regionWhere(segs, eps, [&](const Pt& p) {
        if (r.contains(p)) return true;
        for (const Seg& e : edges)
            if (distToSegment(p, e.a, e.b) < d) return true;
        return false;
    });
}

std::vector<Region> splitByLine(const Region& r, const Pt& p, const ON_2dVector& dirIn, double eps)
{
    const ON_2dVector dir = unit(dirIn);
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    for (const Pt& q : r.outer) x0 = std::min(x0, q.x), x1 = std::max(x1, q.x), y0 = std::min(y0, q.y), y1 = std::max(y1, q.y);
    const double diag = std::hypot(x1 - x0, y1 - y0) + 1;
    const Pt c((x0 + x1) / 2, (y0 + y1) / 2);
    const Pt m = at(p, dir, dot(c - p, dir));
    std::vector<Seg> segs;
    addSegments(r, segs);
    segs.push_back({at(m, dir, -diag), at(m, dir, diag)});
    Arrangement arr(segs, eps);
    std::vector<int> label(size_t(arr.faceCount()), -1);
    int k = 0;
    for (int f = 0; f < arr.faceCount(); ++f)
        if (r.contains(arr.faceInside(f))) label[size_t(f)] = k++;
    auto parts = arr.dissolve(label, k);
    std::vector<Region> out;
    for (auto& v : parts)
        for (Region& g : v)
            if (g.area() > 1e4 * eps * eps) out.push_back(std::move(g));
    return out;
}

// ---------------------------------------------------------------- roads and blocks

namespace {

// The distance from a road's centre line; past a straight end the road does not reach (infinitely far).
double distToPolyline(const Pt& p, const Road& r)
{
    double best = 1e300;
    const size_t n = r.pts.size();
    const size_t m = r.closed ? n : n - 1;
    for (size_t i = 0; i < m; ++i) {
        const Pt& a = r.pts[i];
        const Pt& b = r.pts[(i + 1) % n];
        if (!r.closed && ((i == 0 && !r.roundStart) || (i == m - 1 && !r.roundEnd))) {
            const ON_2dVector d = b - a;
            const double l2 = dot(d, d);
            const double t = l2 > 0 ? dot(p - a, d) / l2 : 0;
            if ((i == 0 && !r.roundStart && t < 0) || (i == m - 1 && !r.roundEnd && t > 1)) continue;
        }
        best = std::min(best, distToSegment(p, a, b));
    }
    return best;
}

// The nearest point on a road's centre line.
Pt nearestOn(const Pt& p, const Road& r, double& d)
{
    d = 1e300;
    Pt best = p;
    const size_t n = r.pts.size();
    const size_t m = r.closed ? n : n - 1;
    for (size_t i = 0; i < m; ++i) {
        double t = 0;
        const Pt& a = r.pts[i];
        const Pt& b = r.pts[(i + 1) % n];
        const double di = distToSegment(p, a, b, &t);
        if (di < d) d = di, best = at(a, b - a, t);
    }
    return best;
}

// Each road strip's outline candidates: both offset lines of every piece, arcs on the outside of each bend, and caps.
// Each end round or straight as the road says.
void stripSegments(const std::vector<Road>& roads, std::vector<Seg>& segs)
{
    for (size_t ri = 0; ri < roads.size(); ++ri) {
        const Road& r = roads[ri];
        const double h = r.width / 2;
        const size_t n = r.pts.size();
        const size_t m = r.closed ? n : n - 1;
        for (size_t i = 0; i < m; ++i) {
            const Pt& a = r.pts[i];
            const Pt& b = r.pts[(i + 1) % n];
            const ON_2dVector u = unit(b - a), l = leftOf(u);
            segs.push_back({at(a, l, h), at(b, l, h)});
            segs.push_back({at(a, l, -h), at(b, l, -h)});
        }
        for (size_t i = 0; i < n; ++i) {
            if (!r.closed && (i == 0 || i == n - 1)) continue;
            const Pt& p0 = r.pts[(i + n - 1) % n];
            const Pt& p1 = r.pts[i];
            const Pt& p2 = r.pts[(i + 1) % n];
            const ON_2dVector u = unit(p1 - p0), u2 = unit(p2 - p1);
            const double t = turnOf(u, u2);
            if (std::fabs(t) < 1e-9) continue;
            const double side = t > 0 ? -1 : 1;  // the outside of the bend
            addArc(segs, p1, h, angleOf(leftOf(u) * side), t);
        }
        if (!r.closed && n >= 2) {
            for (int end = 0; end < 2; ++end) {
                const Pt& p = end ? r.pts[n - 1] : r.pts[0];
                const Pt& q = end ? r.pts[n - 2] : r.pts[1];
                const ON_2dVector out = unit(p - q), l = leftOf(out);
                if (end ? r.roundEnd : r.roundStart)
                    addArc(segs, p, h, angleOf(l), -kPi);
                else
                    segs.push_back({at(p, l, h), at(p, l, -h)});
            }
        }
    }
}

std::vector<Pt> allPoints(const std::vector<Road>& roads, const Ring& site)
{
    std::vector<Pt> pts(site.begin(), site.end());
    for (const Road& r : roads) pts.insert(pts.end(), r.pts.begin(), r.pts.end());
    return pts;
}

}  // namespace

BlocksResult blocksFromRoads(std::vector<Road> roadsIn, const Ring& siteIn, double minArea)
{
    BlocksResult res;
    Ring site = siteIn;
    if (site.size() >= 3 && signedArea(site) < 0) std::reverse(site.begin(), site.end());
    if (site.size() < 3) site.clear();
    std::vector<Road> roads;
    for (Road& r : roadsIn) {
        std::vector<Pt> pts;
        for (const Pt& p : r.pts)
            if (std::isfinite(p.x) && std::isfinite(p.y) && (pts.empty() || len(p - pts.back()) > 1e-9)) pts.push_back(p);
        if (r.closed && pts.size() > 2 && len(pts.front() - pts.back()) < 1e-9) pts.pop_back();
        if (pts.size() < 2 || !(r.width > 0) || !std::isfinite(r.width)) {
            res.notes.push_back("a road with fewer than two points or no width left out");
            continue;
        }
        r.pts = std::move(pts);
        if (r.closed && r.pts.size() < 3) r.closed = false;
        roads.push_back(std::move(r));
    }
    if (roads.empty()) {
        res.notes.push_back("no roads");
        return res;
    }
    const double eps = epsFor(allPoints(roads, site));

    // Ends: onto another road when near it (a T or a corner), out past the site's edge when near it.
    const std::vector<Road> original = roads;
    for (size_t i = 0; i < roads.size(); ++i) {
        Road& r = roads[i];
        if (r.closed) continue;
        for (int end = 0; end < 2; ++end) {
            Pt& p = end ? r.pts.back() : r.pts.front();
            double bestD = 1e300;
            Pt bestP = p;
            size_t bestJ = 0;
            for (size_t j = 0; j < original.size(); ++j) {
                if (j == i) continue;
                double d = 0;
                const Pt q = nearestOn(p, original[j], d);
                if (d < bestD) bestD = d, bestP = q, bestJ = j;
            }
            const double snapTol = std::max(0.5, 0.25 * r.width);
            if (bestD <= snapTol) {
                p = bestP;
                // A wider road ending on a narrower one: a round end would show past the far side.
                (end ? r.roundEnd : r.roundStart) = r.width <= original[bestJ].width + 1e-9;
                continue;
            }
            if (!site.empty() && (!inRing(site, p) || distToRing(site, p) < r.width)) {
                const Pt q = end ? r.pts[r.pts.size() - 2] : r.pts[1];
                const ON_2dVector out = unit(p - q);
                const Pt far = at(p, out, 2 * r.width + distToRing(site, p));
                if (end)
                    r.pts.push_back(far);
                else
                    r.pts.insert(r.pts.begin(), far);
            }
        }
    }

    std::vector<Seg> segs;
    if (!site.empty()) addSegments(site, segs);
    stripSegments(roads, segs);
    auto inRoad = [&](const Pt& p) {
        for (const Road& r : roads)
            if (distToPolyline(p, r) < r.width / 2) return true;
        return false;
    };
    std::vector<Region> parts = regionWhere(segs, eps, [&](const Pt& p) { return (site.empty() || inRing(site, p)) && !inRoad(p); });
    const double tol = eps * 10;
    for (Region& g : parts) {
        g.outer = simplify(g.outer, tol);
        for (Ring& h : g.holes) h = simplify(h, tol);
        if (g.outer.size() < 3 || g.area() < minArea) continue;
        Block b;
        b.shape = std::move(g);
        const Ring& o = b.shape.outer;
        b.front.assign(o.size(), 0);
        for (size_t e = 0; e < o.size(); ++e) {
            const Pt m((o[e].x + o[(e + 1) % o.size()].x) / 2, (o[e].y + o[(e + 1) % o.size()].y) / 2);
            for (const Road& r : roads)
                if (distToPolyline(m, r) - r.width / 2 < std::max(0.05, 0.02 * r.width)) {
                    b.front[e] = 1;
                    break;
                }
        }
        res.blocks.push_back(std::move(b));
    }
    // Reading order: north to south, then west to east.
    std::sort(res.blocks.begin(), res.blocks.end(), [](const Block& a, const Block& b) {
        const Pt ca = centroid(a.shape.outer), cb = centroid(b.shape.outer);
        if (std::fabs(ca.y - cb.y) > 1e-6) return ca.y > cb.y;
        return ca.x < cb.x;
    });
    for (size_t i = 0; i < res.blocks.size(); ++i) res.blocks[i].id = int(i);
    res.roads = std::move(roads);
    return res;
}

RoadSurfaces roadSurfaces(const BlocksResult& b, const Ring& siteIn, double pavement, double kerbRadius, bool roundBlocks)
{
    RoadSurfaces out;
    Ring site = siteIn;
    if (site.size() >= 3 && signedArea(site) < 0) std::reverse(site.begin(), site.end());
    if (site.size() < 3) site.clear();
    std::vector<Pt> pts = allPoints(b.roads, site);
    for (const Block& k : b.blocks) pts.insert(pts.end(), k.shape.outer.begin(), k.shape.outer.end());
    const double eps = epsFor(pts);
    // Kerbs: each block grown by the pavement, its outer corners rounded to the kerb radius (shrunk, then grown back).
    std::vector<Region> kerbRegions;
    auto largest = [](const std::vector<Region>& v) {
        return *std::max_element(v.begin(), v.end(), [](const Region& x, const Region& y) { return x.area() < y.area(); });
    };
    for (const Block& k : b.blocks) {
        Region kerb;
        kerb.outer = k.shape.outer;
        if (pavement > 0) {
            auto g = outset(Region{k.shape.outer, {}}, pavement, eps);
            if (!g.empty()) kerb = largest(g);
        }
        if (kerbRadius > 0) {
            auto s = inset(Region{kerb.outer, {}}, kerbRadius, eps);
            std::vector<Region> grown;
            for (const Region& piece : s) {
                auto g = outset(piece, kerbRadius, eps);
                grown.insert(grown.end(), g.begin(), g.end());
            }
            if (!grown.empty()) {
                // The rounded kerb together with the block (a sharp block corner may reach past a large radius).
                std::vector<Seg> segs;
                for (const Region& g : grown) addSegments(g.outer, segs);
                addSegments(k.shape.outer, segs);
                // roundBlocks: the block's own corners are rounded too, but not where it meets the site's edge (a road
                // running out of the site ends square).
                auto u = regionWhere(segs, eps, [&](const Pt& p) {
                    if (inRing(k.shape.outer, p) && (!roundBlocks || (!site.empty() && distToRing(site, p) < 1.01 * kerbRadius))) return true;
                    for (const Region& g : grown)
                        if (inRing(g.outer, p)) return true;
                    return false;
                });
                if (!u.empty()) kerb = largest(u);
            }
        }
        kerb.holes.clear();
        kerb.outer = simplify(kerb.outer, eps * 10);
        out.kerbs.push_back(kerb.outer);
        if (pavement > 0) {
            Region pave;
            pave.outer = kerb.outer;
            Ring hole = k.shape.outer;
            std::reverse(hole.begin(), hole.end());
            pave.holes.push_back(std::move(hole));
            out.pavements.push_back(std::move(pave));
        }
        kerbRegions.push_back(std::move(kerb));
    }
    // The carriageway: the road reserve (inside the site) outside every kerb.
    std::vector<Seg> segs;
    if (!site.empty()) addSegments(site, segs);
    stripSegments(b.roads, segs);
    for (const Region& k : kerbRegions) addSegments(k.outer, segs);
    if (roundBlocks)
        for (const Block& k : b.blocks) addSegments(k.shape.outer, segs);
    out.carriageway = regionWhere(segs, eps, [&](const Pt& p) {
        if (!site.empty() && !inRing(site, p)) return false;
        bool reserve = false;
        if (roundBlocks)  // the corners cut off the blocks are carriageway too
            for (const Block& k : b.blocks)
                if (inRing(k.shape.outer, p)) reserve = true;
        for (const Road& r : b.roads)
            if (distToPolyline(p, r) < r.width / 2) {
                reserve = true;
                break;
            }
        if (!reserve) return false;
        for (const Region& k : kerbRegions)
            if (inRing(k.outer, p)) return false;
        return true;
    });
    for (Region& g : out.carriageway) {
        g.outer = simplify(g.outer, eps * 10);
        for (Ring& h : g.holes) h = simplify(h, eps * 10);
    }
    return out;
}

// ---------------------------------------------------------------- lots

bool readLotMethod(const std::string& textIn, LotMethod& m)
{
    std::string t;
    for (const char c : textIn)
        if (!std::isspace((unsigned char)c)) t += char(std::tolower((unsigned char)c));
    // A number (a slider's 2 or 2.0): 0 split, 1 rows, 2 perimeter.
    char* end = nullptr;
    const double v = t.empty() ? -1 : std::strtod(t.c_str(), &end);
    if (end && *end == 0 && std::isfinite(v)) t = std::to_string(std::lround(v));
    if (t == "split" || t == "obb" || t == "0" || t == "recursive") return m = LotMethod::Split, true;
    if (t == "rows" || t == "strip" || t == "strips" || t == "1" || t == "row") return m = LotMethod::Rows, true;
    if (t == "perimeter" || t == "street" || t == "2" || t == "band" || t == "skeleton") return m = LotMethod::Perimeter, true;
    return false;
}

const char* lotMethodName(LotMethod m)
{
    switch (m) {
    case LotMethod::Split: return "split";
    case LotMethod::Rows: return "rows";
    case LotMethod::Perimeter: return "perimeter";
    }
    return "split";
}

std::vector<unsigned char> frontEdges(const Ring& lot, const std::vector<Seg>& street, double eps)
{
    const double tol = std::max(eps * 50, 1e-4);
    std::vector<unsigned char> f(lot.size(), 0);
    auto onStreet = [&](const Pt& p) {
        for (const Seg& s : street)
            if (distToSegment(p, s.a, s.b) <= tol) return true;
        return false;
    };
    for (size_t i = 0; i < lot.size(); ++i) {
        const Pt& a = lot[i];
        const Pt& b = lot[(i + 1) % lot.size()];
        const Pt m((a.x + b.x) / 2, (a.y + b.y) / 2);
        if (onStreet(a) && onStreet(b) && onStreet(m)) f[i] = 1;
    }
    return f;
}

void describeLot(Lot& lot, double cornerAngle)
{
    const Ring& o = lot.shape.outer;
    lot.area = lot.shape.area();
    lot.frontage = 0;
    double longest = -1;
    for (size_t i = 0; i < o.size(); ++i) {
        if (i >= lot.front.size() || !lot.front[i]) continue;
        const ON_2dVector d = o[(i + 1) % o.size()] - o[i];
        const double l = len(d);
        lot.frontage += l;
        if (l > longest) longest = l, lot.facing = unit(ON_2dVector(d.y, -d.x));
    }
    lot.interior = lot.frontage <= 0;
    lot.corner = false;
    // A corner lot: along a connected run of its street edges the street turns left (round the outside of a corner) by
    // more than cornerAngle. The walk starts after a back edge so a run is not cut where the ring starts.
    const size_t n = o.size();
    if (n < 3 || lot.front.size() != n) return;
    size_t start = 0;
    for (size_t i = 0; i < n; ++i)
        if (!lot.front[i]) {
            start = (i + 1) % n;
            break;
        }
    const double lim = cornerAngle * kPi / 180;
    double run = 0;
    bool have = false;
    ON_2dVector prev(0, 0);
    for (size_t k = 0; k < n && !lot.corner; ++k) {
        const size_t i = (start + k) % n;
        const ON_2dVector d = o[(i + 1) % n] - o[i];
        if (!lot.front[i]) {
            if (len(d) > 0.5) have = false, run = 0;
            continue;
        }
        if (len(d) < 1e-9) continue;
        if (have) run += turnOf(prev, unit(d));
        prev = unit(d), have = true;
        if (run > lim) lot.corner = true;
    }
}

namespace {

std::vector<Seg> streetSegments(const Block& b)
{
    std::vector<Seg> s;
    const Ring& o = b.shape.outer;
    for (size_t i = 0; i < o.size(); ++i)
        if (i < b.front.size() && b.front[i]) s.push_back({o[i], o[(i + 1) % o.size()]});
    return s;
}

double frontageOf(const Region& r, const std::vector<Seg>& street, double eps)
{
    const auto f = frontEdges(r.outer, street, eps);
    double l = 0;
    for (size_t i = 0; i < f.size(); ++i)
        if (f[i]) l += len(r.outer[(i + 1) % r.outer.size()] - r.outer[i]);
    return l;
}

// Faces of an arrangement labelled into lots: lots narrower than minFrontage along the street (or smaller than minArea)
// merged into the neighbour they share most boundary with; `keep` labels are never merged (the open inside of a block).
// The lots, dissolved.
std::vector<Region> mergeAndDissolve(const Arrangement& arr, const std::vector<int>& faceLabel, int labels, const std::vector<Seg>& street,
                                     double minFrontage, double minArea, std::vector<unsigned char> keep, double eps)
{
    keep.resize(size_t(labels), 0);
    // Per half-edge: its length when it lies on a street edge with the outside beyond it.
    const double tol = std::max(eps * 50, 1e-4);
    auto onStreet = [&](const Pt& p) {
        for (const Seg& s : street)
            if (distToSegment(p, s.a, s.b) <= tol) return true;
        return false;
    };
    std::vector<double> streetLen(size_t(arr.halfEdgeCount()), 0);
    for (int h = 0; h < arr.halfEdgeCount(); ++h) {
        if (arr.faceOf(h) < 0) continue;
        const int other = arr.faceOf(h ^ 1);
        if (other >= 0 && faceLabel[size_t(other)] >= 0) continue;
        const Pt& a = arr.from(h);
        const Pt& b = arr.to(h);
        if (onStreet(a) && onStreet(b) && onStreet(Pt((a.x + b.x) / 2, (a.y + b.y) / 2))) streetLen[size_t(h)] = len(b - a);
    }
    std::vector<int> rep(static_cast<size_t>(labels));
    std::iota(rep.begin(), rep.end(), 0);
    auto current = [&] {
        std::vector<int> cur(faceLabel.size(), -1);
        for (size_t f = 0; f < faceLabel.size(); ++f)
            if (faceLabel[f] >= 0) cur[f] = rep[size_t(faceLabel[f])];
        return cur;
    };
    for (int round = 0; round < labels; ++round) {
        const std::vector<int> cur = current();
        std::vector<double> area(size_t(labels), 0), front(size_t(labels), 0);
        std::vector<unsigned char> present(size_t(labels), 0);
        for (int f = 0; f < arr.faceCount(); ++f)
            if (cur[size_t(f)] >= 0) area[size_t(cur[size_t(f)])] += arr.faceArea(f), present[size_t(cur[size_t(f)])] = 1;
        for (int h = 0; h < arr.halfEdgeCount(); ++h)
            if (streetLen[size_t(h)] > 0 && cur[size_t(arr.faceOf(h))] >= 0) front[size_t(cur[size_t(arr.faceOf(h))])] += streetLen[size_t(h)];
        int worst = -1;
        for (int L = 0; L < labels; ++L) {
            if (!present[size_t(L)] || keep[size_t(L)]) continue;
            const bool small = front[size_t(L)] < minFrontage - 1e-9 || area[size_t(L)] < minArea;
            if (small && (worst < 0 || area[size_t(L)] < area[size_t(worst)])) worst = L;
        }
        if (worst < 0) break;
        const auto adj = arr.adjacency(cur, labels);
        int into = -1;
        double bestLen = 0;
        for (const auto& [o, l] : adj[size_t(worst)]) {
            if (keep[size_t(o)]) continue;
            if (l > bestLen) bestLen = l, into = o;
        }
        if (into < 0) {
            keep[size_t(worst)] = 1;  // nothing to merge into: it stays as it is
            continue;
        }
        for (int& r : rep)
            if (r == worst) r = into;
    }
    auto parts = arr.dissolve(current(), labels);
    std::vector<Region> out;
    for (auto& v : parts)
        for (Region& g : v)
            if (g.area() > 1e4 * eps * eps) out.push_back(std::move(g));
    return out;
}

// The region cut by `cuts` into pieces, pieces too narrow along the street merged.
std::vector<Region> cutRegion(const Region& r, const std::vector<Seg>& cuts, const std::vector<Seg>& street, double minFrontage, double minArea,
                              double eps)
{
    std::vector<Seg> segs;
    addSegments(r, segs);
    segs.insert(segs.end(), cuts.begin(), cuts.end());
    Arrangement arr(segs, eps);
    std::vector<int> label(size_t(arr.faceCount()), -1);
    int k = 0;
    for (int f = 0; f < arr.faceCount(); ++f)
        if (r.contains(arr.faceInside(f))) label[size_t(f)] = k++;
    return mergeAndDissolve(arr, label, k, street, minFrontage, minArea, {}, eps);
}

struct Ctx {
    const LotParams& p;
    std::vector<Seg> street;
    double eps;
    std::vector<Region> lots;
    std::vector<unsigned char> interior;  // per lot: the open inside of a block
    std::vector<std::string>* notes;
};

void splitLots(Ctx& c, const Region& r, int depth)
{
    const double A = r.area();
    if (A <= c.p.targetArea * 1.5 || depth >= 16) {
        c.lots.push_back(r), c.interior.push_back(0);
        return;
    }
    const Obb o = orientedBox(r.outer);
    const ON_2dVector v = leftOf(o.u);
    const Pt cen = centroid(r.outer);
    for (int axis = 0; axis < 2; ++axis) {
        // First across the long axis (a line along v), then across the short one.
        const ON_2dVector along = axis == 0 ? o.u : v;
        const double half = axis == 0 ? o.hu : o.hv;
        const double jitter =
            c.p.seed == 0 ? 0 : (hash01(c.p.seed, depth * 2 + axis, (long long)std::llround(cen.x * 7 + cen.y * 13)) - 0.5) * 0.24 * half;
        const Pt through = at(o.c, along, jitter);
        auto pieces = splitByLine(r, through, axis == 0 ? v : o.u, c.eps);
        if (pieces.size() < 2) continue;
        bool ok = true;
        for (const Region& g : pieces)
            if (frontageOf(g, c.street, c.eps) < c.p.minFrontage || g.area() < c.p.targetArea * 0.3 || [&] {
                    // No slivers: a piece at most 3.5 times as long as it is wide, and at least most of Min Frontage wide.
                    const Obb q = orientedBox(g.outer);
                    return q.hu > 3.5 * q.hv || 2 * q.hv < 0.8 * c.p.minFrontage;
                }()) {
                ok = false;
                break;
            }
        if (!ok) continue;
        for (const Region& g : pieces) splitLots(c, g, depth + 1);
        return;
    }
    c.lots.push_back(r), c.interior.push_back(0);
}

// A row (lots side by side along u): cut across u every `frontage`, evenly.
void rowLots(Ctx& c, const Region& row, const ON_2dVector& u)
{
    double s0 = 1e300, s1 = -1e300, t0 = 1e300, t1 = -1e300;
    const ON_2dVector v = leftOf(u);
    for (const Pt& p : row.outer) {
        const ON_2dVector d(p.x, p.y);
        s0 = std::min(s0, dot(d, u)), s1 = std::max(s1, dot(d, u));
        t0 = std::min(t0, dot(d, v)), t1 = std::max(t1, dot(d, v));
    }
    const int n = std::clamp(int(std::lround((s1 - s0) / c.p.frontage)), 1, 2000);
    std::vector<Seg> cuts;
    const double pad = (t1 - t0) + 1;
    for (int k = 1; k < n; ++k) {
        const double s = s0 + (s1 - s0) * k / n;
        const Pt m = at(at(Pt(0, 0), u, s), v, (t0 + t1) / 2);
        cuts.push_back({at(m, v, -pad), at(m, v, pad)});
    }
    for (Region& g : cutRegion(row, cuts, c.street, c.p.minFrontage, c.p.targetArea * 0.15, c.eps)) c.lots.push_back(std::move(g)), c.interior.push_back(0);
}

void rowsLots(Ctx& c, const Region& b)
{
    // Two rows back to back along the block's long axis (one row when it is shallow); a block much deeper than two lots
    // keeps an open strip down the middle.
    const Obb o = orientedBox(b.outer);
    const ON_2dVector v = leftOf(o.u);
    const double W = 2 * o.hv, d = c.p.depth;
    std::vector<Region> rows, cores;
    if (W < 1.5 * d) {
        rows.push_back(b);
    } else if (W < 3.2 * d) {
        rows = splitByLine(b, o.c, o.u, c.eps);
    } else {
        for (Region& g : splitByLine(b, at(o.c, v, -(o.hv - d)), o.u, c.eps))
            for (Region& h : splitByLine(g, at(o.c, v, o.hv - d), o.u, c.eps)) {
                double t0 = 1e300, t1 = -1e300;
                for (const Pt& p : h.outer) t0 = std::min(t0, dot(p - o.c, v)), t1 = std::max(t1, dot(p - o.c, v));
                if (t0 > -(o.hv - d) - 1e-6 * W && t1 < (o.hv - d) + 1e-6 * W)
                    cores.push_back(std::move(h));
                else
                    rows.push_back(std::move(h));
            }
    }
    for (const Region& r : rows) rowLots(c, r, o.u);
    for (Region& g : cores) c.lots.push_back(std::move(g)), c.interior.push_back(1);
}

void perimeterLots(Ctx& c, const Region& b)
{
    const double d = c.p.depth;
    // The core (what is deeper than d) and the skeleton's arcs up to d: the arcs part the lots of different streets
    // where the block is shallower than two lots (card 45A's skeleton; the arrangement's inset if it cannot).
    std::vector<Seg> skelArcs;
    bool skelOk = false;
    size_t edges = b.outer.size();
    for (const Ring& h : b.holes) edges += h.size();
    std::vector<Region> core = skeletonSetback(b, std::vector<double>(edges, d), &skelArcs, skelOk);
    if (!skelOk) core = inset(b, d, c.eps);
    if (core.empty() && !skelOk) {
        if (c.notes) c.notes->push_back("a block too shallow for the depth was cut in rows");
        rowsLots(c, b);
        return;
    }
    const Ring& o = b.outer;
    const size_t n = o.size();
    std::vector<double> S(n + 1, 0);
    for (size_t i = 0; i < n; ++i) S[i + 1] = S[i] + len(o[(i + 1) % n] - o[i]);
    const double P = S[n];
    std::vector<double> turn(n);
    for (size_t i = 0; i < n; ++i) turn[i] = turnOf(unit(o[i] - o[(i + n - 1) % n]), unit(o[(i + 1) % n] - o[i]));
    const double lim = c.p.cornerAngle * kPi / 180;
    // Corners: a sharp turn, or a run of turns within a couple of metres (a rounded or chamfered corner) that adds up
    // to one; the corner sits at the run's sharpest point and carries the run's whole turn.
    std::vector<size_t> corners;
    {
        const double near = std::min(2.0, 0.1 * d), small = 5 * kPi / 180;
        std::vector<unsigned char> seen(n, 0);
        for (size_t i = 0; i < n; ++i) {
            if (seen[i] || std::fabs(turn[i]) < small) continue;
            // Grow the run both ways while the neighbours turn the same way and are close.
            size_t a = i, b = i, guard = 0;
            while (guard++ < n && !seen[(a + n - 1) % n] && std::fabs(turn[(a + n - 1) % n]) >= small && (turn[(a + n - 1) % n] > 0) == (turn[i] > 0) &&
                   len(o[a] - o[(a + n - 1) % n]) <= near && (a + n - 1) % n != b)
                a = (a + n - 1) % n;
            while (guard++ < 2 * n && !seen[(b + 1) % n] && std::fabs(turn[(b + 1) % n]) >= small && (turn[(b + 1) % n] > 0) == (turn[i] > 0) &&
                   len(o[(b + 1) % n] - o[b]) <= near && (b + 1) % n != a)
                b = (b + 1) % n;
            double total = 0;
            size_t sharp = a;
            for (size_t k = a;; k = (k + 1) % n) {
                seen[k] = 1;
                total += turn[k];
                if (std::fabs(turn[k]) > std::fabs(turn[sharp])) sharp = k;
                if (k == b) break;
            }
            if (std::fabs(total) > lim) {
                turn[sharp] = total;
                corners.push_back(sharp);
            }
        }
        std::sort(corners.begin(), corners.end());
    }

    // Slots along the outline (start position, label); a convex corner's zone is one lot shared by both streets.
    std::vector<std::pair<double, int>> slots;
    int labels = 0;
    std::vector<Seg> cuts;
    auto pointAt = [&](double s, ON_2dVector& normal) {
        s = std::fmod(std::fmod(s, P) + P, P);
        size_t k = size_t(std::upper_bound(S.begin(), S.end(), s) - S.begin());
        k = k == 0 ? 0 : std::min(k - 1, n - 1);
        const ON_2dVector u = unit(o[(k + 1) % n] - o[k]);
        normal = leftOf(u);
        return at(o[k], u, s - S[k]);
    };
    auto cutAt = [&](double s) {
        ON_2dVector nrm;
        const Pt p = pointAt(s, nrm);
        cuts.push_back({at(p, nrm, -c.eps * 20), at(p, nrm, d * 1.1)});
    };
    if (corners.empty()) {
        const int k = std::clamp(int(std::lround(P / c.p.frontage)), 1, 5000);
        for (int i = 0; i < k; ++i) {
            slots.push_back({P * i / k, labels++});
            if (k > 1) cutAt(P * i / k);
        }
    } else {
        const size_t m = corners.size();
        std::vector<int> cornerLabel(m, -1);
        for (size_t j = 0; j < m; ++j)
            if (turn[corners[j]] > 0) cornerLabel[j] = labels++;
        for (size_t j = 0; j < m; ++j) {
            const size_t a = corners[j], bIdx = corners[(j + 1) % m];
            const double s0 = S[a];
            double L = S[bIdx] - S[a];
            if (L <= 0) L += P;
            // A corner lot reaches along each street to where the bisector meets the core: d tan(turn / 2) (d at a
            // right angle), so the cut lands on the core's corner.
            auto zone = [&](size_t corner) { return std::clamp(d * std::tan(std::fabs(turn[corner]) / 2), 0.6 * d, 1.6 * d); };
            double zA = cornerLabel[j] >= 0 ? std::min(zone(a), L / 2) : 0;
            double zB = cornerLabel[(j + 1) % m] >= 0 ? std::min(zone(bIdx), L / 2) : 0;
            double mid = L - zA - zB;
            if (mid < 0.5 * c.p.frontage) {
                if (zA > 0 && zB > 0)
                    zA = zB = L / 2;
                else if (zA > 0)
                    zA = L;
                else if (zB > 0)
                    zB = L;
                mid = std::max(0.0, L - zA - zB);
            }
            const int k = mid > 1e-9 ? std::clamp(int(std::lround(mid / c.p.frontage)), 1, 5000) : 0;
            if (zA > 0) slots.push_back({s0, cornerLabel[j]});
            for (int i = 0; i < k; ++i) slots.push_back({s0 + zA + mid * i / k, labels++});
            if (zB > 0 && zB < L) slots.push_back({s0 + L - zB, cornerLabel[(j + 1) % m]});
            // Cuts between this chain's slots (the corner lines part the chains).
            if (zA > 0 && zA < L) cutAt(s0 + zA);
            for (int i = 1; i < k; ++i) cutAt(s0 + zA + mid * i / k);
            if (zB > 0 && zB < L && k > 0) cutAt(s0 + L - zB);
        }
        // Corner lines: the bisector at a convex corner, the two normals at a concave one.
        for (const size_t i : corners) {
            const ON_2dVector ua = unit(o[i] - o[(i + n - 1) % n]), ub = unit(o[(i + 1) % n] - o[i]);
            if (turn[i] > 0) {
                const ON_2dVector bis = unit(leftOf(ua) + leftOf(ub));
                const double s = std::max(0.2, dot(bis, leftOf(ua)));
                cuts.push_back({o[i], at(o[i], bis, std::min(d / s, 4 * d) * 1.1)});
            } else {
                cuts.push_back({o[i], at(o[i], leftOf(ua), d * 1.1)});
                cuts.push_back({o[i], at(o[i], leftOf(ub), d * 1.1)});
            }
        }
    }
    for (auto& sl : slots) sl.first = std::fmod(std::fmod(sl.first, P) + P, P);
    std::sort(slots.begin(), slots.end());
    const int coreLabel = labels++;

    std::vector<Seg> segs;
    addSegments(b, segs);
    for (const Region& g : core) addSegments(g, segs);
    segs.insert(segs.end(), cuts.begin(), cuts.end());
    segs.insert(segs.end(), skelArcs.begin(), skelArcs.end());
    Arrangement arr(segs, c.eps);
    std::vector<int> label(size_t(arr.faceCount()), -1);
    double coreArea = 0;
    for (int f = 0; f < arr.faceCount(); ++f) {
        const Pt& p = arr.faceInside(f);
        if (!b.contains(p)) continue;
        bool inCore = false;
        for (const Region& g : core)
            if (g.contains(p)) inCore = true;
        if (inCore) {
            label[size_t(f)] = coreLabel;
            coreArea += arr.faceArea(f);
            continue;
        }
        // The nearest point of the outline: which slot it is in.
        double best = 1e300, s = 0;
        for (size_t k = 0; k < n; ++k) {
            double t = 0;
            const double dk = distToSegment(p, o[k], o[(k + 1) % n], &t);
            if (dk < best) best = dk, s = S[k] + t * (S[k + 1] - S[k]);
        }
        s = std::fmod(s, P);
        auto it = std::upper_bound(slots.begin(), slots.end(), std::make_pair(s, 1 << 30));
        label[size_t(f)] = it == slots.begin() ? slots.back().second : std::prev(it)->second;
    }
    std::vector<unsigned char> keep(size_t(labels), 0);
    const bool openCore = coreArea >= 0.5 * c.p.targetArea;
    if (openCore) {
        keep[size_t(coreLabel)] = 1;
    } else {
        // A small inside: each piece of it joins the lot it touches most.
        const int faces = arr.faceCount();
        std::vector<int> own(static_cast<size_t>(faces));
        std::iota(own.begin(), own.end(), 0);
        const auto adj = arr.adjacency(own, faces);
        for (int pass = 0; pass < faces; ++pass) {
            bool changed = false, left = false;
            for (int f = 0; f < faces; ++f) {
                if (label[size_t(f)] != coreLabel) continue;
                int into = -1;
                double bestLen = 0;
                for (const auto& [g, l] : adj[size_t(f)])
                    if (label[size_t(g)] >= 0 && label[size_t(g)] != coreLabel && l > bestLen) bestLen = l, into = label[size_t(g)];
                if (into >= 0)
                    label[size_t(f)] = into, changed = true;
                else
                    left = true;
            }
            if (!left || !changed) break;
        }
    }
    auto parts = mergeAndDissolve(arr, label, labels, c.street, c.p.minFrontage, c.p.targetArea * 0.15, keep, c.eps);
    for (Region& g : parts) {
        const bool inside = openCore && frontageOf(g, c.street, c.eps) <= 0;
        c.lots.push_back(std::move(g)), c.interior.push_back(inside ? 1 : 0);
    }
}

}  // namespace

std::vector<Lot> subdivideBlock(const Block& block, const LotParams& pIn, std::vector<std::string>* notes)
{
    LotParams p = pIn;
    p.frontage = std::max(p.frontage, 1e-3);
    p.minFrontage = std::clamp(p.minFrontage, 0.0, p.frontage);
    p.depth = std::max(p.depth, 1e-3);
    p.targetArea = std::max(p.targetArea, 1e-3);
    const Region& b = block.shape;
    if (b.outer.size() < 3) return {};
    Ctx c{p, streetSegments(block), epsFor(b.outer), {}, {}, notes};
    switch (p.method) {
    case LotMethod::Split: splitLots(c, b, 0); break;
    case LotMethod::Rows: rowsLots(c, b); break;
    case LotMethod::Perimeter: perimeterLots(c, b); break;
    }
    std::vector<Lot> out;
    for (size_t i = 0; i < c.lots.size(); ++i) {
        Lot l;
        l.shape = std::move(c.lots[i]);
        l.shape.outer = simplify(l.shape.outer, c.eps * 10);
        for (Ring& h : l.shape.holes) h = simplify(h, c.eps * 10);
        if (l.shape.outer.size() < 3) continue;
        l.block = block.id;
        l.front = frontEdges(l.shape.outer, c.street, c.eps);
        describeLot(l, p.cornerAngle);
        if (c.interior[i]) l.interior = true, l.corner = false;
        out.push_back(std::move(l));
    }
    // Numbered round the block (by angle about its centre), the open inside last.
    const Pt bc = centroid(b.outer);
    std::stable_sort(out.begin(), out.end(), [&](const Lot& x, const Lot& y) {
        if (x.interior != y.interior) return !x.interior;
        const Pt cx = centroid(x.shape.outer), cy = centroid(y.shape.outer);
        return std::atan2(cx.y - bc.y, cx.x - bc.x) > std::atan2(cy.y - bc.y, cy.x - bc.x);
    });
    return out;
}

// ---------------------------------------------------------------- footprints

namespace {

Ring rect(const Pt& o, const ON_2dVector& x, const ON_2dVector& y, double x0, double x1, double y0, double y1)
{
    return {at(at(o, x, x0), y, y0), at(at(o, x, x1), y, y0), at(at(o, x, x1), y, y1), at(at(o, x, x0), y, y1)};
}

}  // namespace

bool footprintForLot(const Region& lotIn, std::vector<unsigned char> front, bool corner, const FootprintParams& p, Footprint& out, std::string& why)
{
    Region lot{lotIn.outer, {}};
    if (lot.outer.size() < 3) return why = "a lot needs three corners", false;
    if (signedArea(lot.outer) < 0) {
        std::reverse(lot.outer.begin(), lot.outer.end());
        if (front.size() == lot.outer.size()) {
            // Edge i ran from point i to i + 1; reversed, it is edge n - 2 - i (mod n).
            const size_t n = front.size();
            std::vector<unsigned char> f(n);
            for (size_t i = 0; i < n; ++i) f[(2 * n - 2 - i) % n] = front[i];
            front = f;
        }
    }
    const Ring& o = lot.outer;
    const size_t n = o.size();
    const double eps = epsFor(o);
    const double lotArea = lot.area();
    if (front.size() != n || std::find(front.begin(), front.end(), 1) == front.end()) {
        front.assign(n, 0);
        size_t longest = 0;
        for (size_t i = 1; i < n; ++i)
            if (len(o[(i + 1) % n] - o[i]) > len(o[(longest + 1) % n] - o[longest])) longest = i;
        front[longest] = 1;
    }
    size_t main = n;
    for (size_t i = 0; i < n; ++i)
        if (front[i] && (main == n || len(o[(i + 1) % n] - o[i]) > len(o[(main + 1) % n] - o[main]))) main = i;
    const ON_2dVector x = unit(o[(main + 1) % n] - o[main]), y = leftOf(x);
    // Setbacks: street edges the front; an edge running against the main front the rear; the others the sides.
    std::vector<double> dist(n);
    for (size_t i = 0; i < n; ++i) {
        const ON_2dVector d = unit(o[(i + 1) % n] - o[i]);
        if (front[i])
            dist[i] = p.front;
        else if (dot(d, x) < -std::cos(50 * kPi / 180))
            dist[i] = p.rear;
        else
            dist[i] = p.side;
    }
    bool skelOk = false;
    auto build = skeletonSetback(lot, dist, nullptr, skelOk);
    if (!skelOk) build = setbackRegion(lot, dist, eps);  // the skeleton could not take it: the arrangement's offset
    if (build.empty()) return why = "nothing is left inside the setbacks", false;
    const Region buildable = *std::max_element(build.begin(), build.end(), [](const Region& a, const Region& b) { return a.area() < b.area(); });
    out.buildable = buildable;
    // The buildable area's extent in the lot's frame (x along the main street edge, y away from it).
    const Pt org = o[main];
    double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
    for (const Pt& q : buildable.outer) {
        const ON_2dVector d = q - org;
        x0 = std::min(x0, dot(d, x)), x1 = std::max(x1, dot(d, x));
        y0 = std::min(y0, dot(d, y)), y1 = std::max(y1, dot(d, y));
    }
    const double W = x1 - x0, D = y1 - y0, bArea = buildable.area();
    std::string type;
    for (const char ch : p.type)
        if (!std::isspace((unsigned char)ch)) type += char(std::tolower((unsigned char)ch));
    if (type == "tower") type = "point";
    if (type == "courtyard" || type == "block") type = "perimeter";
    if (type == "lshape" || type == "l-shape") type = "l";
    if (type.empty() || type == "auto") {
        const double dep = p.depth;
        if (W >= 2 * dep + 16 && D >= 2 * dep + 16 && bArea >= 2500)
            type = "perimeter";
        else if (corner && W >= 1.35 * dep && D >= 1.35 * dep)
            type = "l";
        else if (std::max(W, D) / std::max(1e-9, std::min(W, D)) < 1.5 && std::min(W, D) >= 0.8 * p.tower && std::min(W, D) >= 1.6 * dep && bArea >= 450)
            type = "point";
        else if (D >= 0.6 * dep)
            type = "slab";
        else
            type = "full";
    }
    if (type != "slab" && type != "point" && type != "perimeter" && type != "l" && type != "full")
        return why = "unknown footprint type '" + p.type + "' (auto, slab, point, perimeter, l, full)", false;
    out.type = type;

    // The shape at scale k (1: as the rule says; smaller to keep to the site coverage), clipped to the buildable area.
    auto shapeAt = [&](double k) -> std::vector<Region> {
        std::vector<Ring> rings;
        const double dep = std::min(p.depth, D);
        const double xc = (x0 + x1) / 2, yc = (y0 + y1) / 2;
        if (type == "slab") {
            // Along the street, the whole width (a terrace of party walls when there is no side setback); to keep to
            // the coverage first shallower (down to two thirds), then shorter.
            const double kd = std::max(k, 0.67), kl = k / kd;
            const double L = std::min(W, p.maxLength) * kl;
            rings.push_back(rect(org, x, y, xc - L / 2, xc + L / 2, y0, y0 + dep * kd));
        } else if (type == "point") {
            const double t = std::min({p.tower, W, D}) * std::sqrt(k);
            rings.push_back(rect(org, x, y, xc - t / 2, xc + t / 2, yc - t / 2, yc + t / 2));
        } else if (type == "l") {
            // A wing along the main street and one up the side of the other street edge.
            double side = -1, bestL = 0;
            for (size_t i = 0; i < n; ++i)
                if (front[i] && i != main) {
                    const double l = len(o[(i + 1) % n] - o[i]);
                    const Pt m((o[i].x + o[(i + 1) % n].x) / 2, (o[i].y + o[(i + 1) % n].y) / 2);
                    if (l > bestL) bestL = l, side = dot(m - org, x) < xc ? -1 : 1;
                }
            const double dw = std::min(p.depth, W / 2);
            const double La = W * std::sqrt(k), Lb = D * std::sqrt(k);
            if (side < 0) {
                rings.push_back(rect(org, x, y, x0, x0 + La, y0, y0 + dep));
                rings.push_back(rect(org, x, y, x0, x0 + dw, y0, y0 + Lb));
            } else {
                rings.push_back(rect(org, x, y, x1 - La, x1, y0, y0 + dep));
                rings.push_back(rect(org, x, y, x1 - dw, x1, y0, y0 + Lb));
            }
        } else if (type == "perimeter") {
            size_t ne = buildable.outer.size();
            for (const Ring& h : buildable.holes) ne += h.size();
            bool okIn = false;
            auto in = skeletonSetback(buildable, std::vector<double>(ne, p.depth * k), nullptr, okIn);
            if (!okIn) in = inset(buildable, p.depth * k, eps);
            std::vector<Seg> segs;
            addSegments(buildable, segs);
            for (const Region& g : in) addSegments(g, segs);
            return regionWhere(segs, eps, [&](const Pt& q) {
                if (!buildable.contains(q)) return false;
                for (const Region& g : in)
                    if (g.contains(q)) return false;
                return true;
            });
        } else {  // full
            if (k >= 1) return {buildable};
            return inset(buildable, (1 - k) * std::min(W, D) / 4, eps);
        }
        std::vector<Seg> segs;
        addSegments(buildable, segs);
        for (const Ring& r : rings) addSegments(r, segs);
        return regionWhere(segs, eps, [&](const Pt& q) {
            if (!buildable.contains(q)) return false;
            for (const Ring& r : rings)
                if (inRing(r, q)) return true;
            return false;
        });
    };
    auto areaOf = [](const std::vector<Region>& v) {
        double a = 0;
        for (const Region& g : v) a += g.area();
        return a;
    };
    double k = 1;
    std::vector<Region> fp = shapeAt(k);
    const double limit = p.coverage * lotArea;
    for (int it = 0; it < 8 && p.coverage > 0 && !fp.empty() && areaOf(fp) > limit * 1.001; ++it) {
        k *= std::clamp(limit / areaOf(fp), 0.3, 0.999);
        fp = shapeAt(k);
    }
    if (fp.empty() || areaOf(fp) < 30) return why = "the footprint would be too small", false;
    out.shape = *std::max_element(fp.begin(), fp.end(), [](const Region& a, const Region& b) { return a.area() < b.area(); });
    out.shape.outer = simplify(out.shape.outer, eps * 10);
    for (Ring& h : out.shape.holes) h = simplify(h, eps * 10);
    out.area = out.shape.area();
    const int lo = std::max(1, p.minStoreys), hi = std::max(lo, p.maxStoreys);
    out.storeys = std::clamp(int(std::lround(p.far * lotArea / std::max(1.0, out.area))), lo, hi);
    out.height = out.storeys * p.storeyHeight;
    out.gfa = out.storeys * out.area;
    return true;
}

}  // namespace dn::urban

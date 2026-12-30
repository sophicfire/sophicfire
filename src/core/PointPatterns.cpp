// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Patterns from points (PointPatterns.h; batch 24 card M).
#include "core/PointPatterns.h"

#include "core/Interrupt.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <random>
#include <unordered_map>

namespace dn {

namespace {

double cross2(const ON_2dPoint& o, const ON_2dPoint& a, const ON_2dPoint& b)
{
    return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
}

double signedArea(const std::vector<ON_2dPoint>& p)
{
    double a = 0;
    for (size_t i = 0; i < p.size(); ++i) {
        const ON_2dPoint& u = p[i];
        const ON_2dPoint& v = p[(i + 1) % p.size()];
        a += u.x * v.y - v.x * u.y;
    }
    return a / 2;
}

// A uniform random number in [0, 1) from a 64-bit generator, the same on every platform.
double unit(std::mt19937_64& g) { return double(g() >> 11) * (1.0 / 9007199254740992.0); }

bool insidePolygon(const std::vector<ON_2dPoint>& poly, const ON_2dPoint& p)
{
    bool in = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
        const ON_2dPoint& a = poly[i];
        const ON_2dPoint& b = poly[j];
        if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) in = !in;
    }
    return in;
}

}  // namespace

std::vector<int> convexHull2D(const std::vector<ON_2dPoint>& pts)
{
    std::vector<int> idx(pts.size());
    for (size_t i = 0; i < pts.size(); ++i) idx[i] = int(i);
    std::sort(idx.begin(), idx.end(), [&](int a, int b) {
        return pts[size_t(a)].x < pts[size_t(b)].x || (pts[size_t(a)].x == pts[size_t(b)].x && pts[size_t(a)].y < pts[size_t(b)].y);
    });
    idx.erase(std::unique(idx.begin(), idx.end(), [&](int a, int b) { return pts[size_t(a)] == pts[size_t(b)]; }), idx.end());
    if (idx.size() < 3) return idx;
    std::vector<int> h(2 * idx.size());
    size_t k = 0;
    for (int i : idx) {
        while (k >= 2 && cross2(pts[size_t(h[k - 2])], pts[size_t(h[k - 1])], pts[size_t(i)]) <= 0) --k;
        h[k++] = i;
    }
    for (size_t i = idx.size() - 1, t = k + 1; i-- > 0;) {
        const int p = idx[i];
        while (k >= t && cross2(pts[size_t(h[k - 2])], pts[size_t(h[k - 1])], pts[size_t(p)]) <= 0) --k;
        h[k++] = p;
    }
    h.resize(k - 1);
    return h;
}

std::vector<ON_2dPoint> clipConvex(const std::vector<ON_2dPoint>& poly, const ON_2dPoint& at, const ON_2dVector& normal)
{
    std::vector<ON_2dPoint> out;
    const size_t n = poly.size();
    for (size_t i = 0; i < n; ++i) {
        const ON_2dPoint& a = poly[i];
        const ON_2dPoint& b = poly[(i + 1) % n];
        const double da = (a - at) * normal, db = (b - at) * normal;
        if (da <= 0) out.push_back(a);
        if ((da < 0 && db > 0) || (da > 0 && db < 0)) out.push_back(a + (da / (da - db)) * (b - a));
    }
    return out;
}

std::vector<std::vector<ON_2dPoint>> voronoi2D(const std::vector<ON_2dPoint>& pts, const std::vector<ON_2dPoint>& boundaryIn,
                                               double radius, const std::function<bool(double)>& progress)
{
    std::vector<std::vector<ON_2dPoint>> cells(pts.size());
    if (pts.empty() || boundaryIn.size() < 3) return cells;
    std::vector<ON_2dPoint> boundary = boundaryIn;
    if (signedArea(boundary) < 0) std::reverse(boundary.begin(), boundary.end());
    ON_BoundingBox box;
    for (const ON_2dPoint& p : pts) box.Set(ON_3dPoint(p.x, p.y, 0), box.IsValid());
    for (const ON_2dPoint& p : boundary) box.Set(ON_3dPoint(p.x, p.y, 0), true);
    const double w = std::max(box.Diagonal().x, 1e-9), hgt = std::max(box.Diagonal().y, 1e-9);
    if (!std::isfinite(w * hgt)) return cells;  // card 40G: ±1e300 points give no cells, not a hang
    double h = std::max(std::sqrt(w * hgt / double(pts.size())), std::max(w, hgt) * 1e-6);
    auto count = [&](double extent) { return std::max(1.0, std::ceil(extent / h)); };
    while (count(w) * count(hgt) > 8.0 * double(pts.size()) + 64) h *= 1.5;  // a few grid cells a point at most
    const int nx = int(count(w)), ny = int(count(hgt));
    std::vector<std::vector<int>> grid(size_t(nx) * size_t(ny));
    auto cellOf = [&](const ON_2dPoint& p, int& i, int& j) {
        i = std::clamp(int((p.x - box.m_min.x) / h), 0, nx - 1);
        j = std::clamp(int((p.y - box.m_min.y) / h), 0, ny - 1);
    };
    for (size_t k = 0; k < pts.size(); ++k) {
        int i, j;
        cellOf(pts[k], i, j);
        grid[size_t(j) * size_t(nx) + size_t(i)].push_back(int(k));
    }
    const double same = std::max(w, hgt) * 1e-12;
    for (size_t s = 0; s < pts.size(); ++s) {
        if (progress && s % 64 == 0 && !progress(double(s) / double(pts.size()))) return {};
        if (dn::interrupted()) return {};  // card 40G
        const ON_2dPoint& p = pts[s];
        bool dup = false;
        std::vector<ON_2dPoint> cell = boundary;
        if (radius > 0) {
            for (int k = 0; k < 48 && cell.size() >= 3; ++k) {
                const double a = 2 * ON_PI * (k + 0.5) / 48;
                const ON_2dVector n(std::cos(a), std::sin(a));
                cell = clipConvex(cell, p + radius * n, n);
            }
        }
        auto reach = [&] {
            double r = 0;
            for (const ON_2dPoint& q : cell) r = std::max(r, q.DistanceTo(p));
            return r;
        };
        double maxR = reach();
        int ci, cj;
        cellOf(p, ci, cj);
        for (int ring = 0; cell.size() >= 3; ++ring) {
            if (ring > 0 && (ring - 1) * h > 2 * maxR) break;
            if (ci - ring < 0 && cj - ring < 0 && ci + ring >= nx && cj + ring >= ny) break;
            std::vector<std::pair<double, int>> near;
            auto take = [&](int i, int j) {
                if (i < 0 || i >= nx) return;
                for (int o : grid[size_t(j) * size_t(nx) + size_t(i)])
                    if (size_t(o) != s) near.push_back({pts[size_t(o)].DistanceTo(p), o});
            };
            // The ring `ring` cells out, inside the grid only (card 40G: not the whole square round it).
            for (int j = std::max(0, cj - ring); j <= std::min(ny - 1, cj + ring); ++j) {
                if (ring == 0 || std::abs(j - cj) == ring) {
                    for (int i = std::max(0, ci - ring); i <= std::min(nx - 1, ci + ring); ++i) take(i, j);
                } else {
                    take(ci - ring, j);
                    take(ci + ring, j);
                }
            }
            std::sort(near.begin(), near.end());
            for (const auto& [d, o] : near) {
                if (d <= same) {
                    if (size_t(o) < s) dup = true;
                    continue;
                }
                if (d > 2 * maxR) break;
                const ON_2dPoint& q = pts[size_t(o)];
                cell = clipConvex(cell, ON_2dPoint((p.x + q.x) / 2, (p.y + q.y) / 2), q - p);
                if (cell.size() < 3) break;
                maxR = reach();
            }
            if (dup) break;
        }
        if (!dup && cell.size() >= 3) cells[s] = std::move(cell);
    }
    return cells;
}

double metaballField(const std::vector<ON_2dPoint>& pts, const std::vector<double>& charges, const ON_2dPoint& at)
{
    double f = 0;
    for (size_t i = 0; i < pts.size(); ++i) {
        const double q = i < charges.size() ? charges[i] : (charges.empty() ? 1.0 : charges.back());
        const double d2 = std::max((pts[i] - at) * (pts[i] - at), 1e-18);
        f += q / d2;
    }
    return f;
}

std::vector<std::vector<ON_2dPoint>> metaballOutlines(const std::vector<ON_2dPoint>& pts, const std::vector<double>& charges,
                                                      double threshold, double cellIn)
{
    std::vector<std::vector<ON_2dPoint>> out;
    if (pts.empty() || !(threshold > 0)) return out;
    ON_BoundingBox box;
    double reach = 0;
    for (size_t i = 0; i < pts.size(); ++i) {
        box.Set(ON_3dPoint(pts[i].x, pts[i].y, 0), box.IsValid());
        const double q = i < charges.size() ? charges[i] : (charges.empty() ? 1.0 : charges.back());
        if (q > 0) reach = std::max(reach, std::sqrt(q * double(pts.size()) / threshold));
    }
    if (!(reach > 0)) return out;
    box.m_min -= ON_3dVector(reach, reach, 0);
    box.m_max += ON_3dVector(reach, reach, 0);
    const double w = box.Diagonal().x, hgt = box.Diagonal().y;
    double cell = cellIn > 0 ? cellIn : std::max(w, hgt) / 200;
    while (w / cell > 1500 || hgt / cell > 1500) cell *= 1.5;
    const int nx = int(std::ceil(w / cell)), ny = int(std::ceil(hgt / cell));
    std::vector<double> f(size_t(nx + 1) * size_t(ny + 1));
    auto at = [&](int i, int j) { return ON_2dPoint(box.m_min.x + i * cell, box.m_min.y + j * cell); };
    for (int j = 0; j <= ny; ++j)
        for (int i = 0; i <= nx; ++i) f[size_t(j) * size_t(nx + 1) + size_t(i)] = metaballField(pts, charges, at(i, j)) - threshold;
    auto val = [&](int i, int j) { return f[size_t(j) * size_t(nx + 1) + size_t(i)]; };
    // Grid edges: horizontal (i,j)-(i+1,j) id 2*(j*(nx+1)+i); vertical (i,j)-(i,j+1) id +1.
    auto hid = [&](int i, int j) { return 2 * (long long)(j * (nx + 1) + i); };
    auto vid = [&](int i, int j) { return 2 * (long long)(j * (nx + 1) + i) + 1; };
    auto cross = [&](long long id) {
        const long long base = id / 2;
        const int i = int(base % (nx + 1)), j = int(base / (nx + 1));
        const int i2 = id % 2 ? i : i + 1, j2 = id % 2 ? j + 1 : j;
        const double a = val(i, j), b = val(i2, j2);
        const double t = a != b ? a / (a - b) : 0.5;
        const ON_2dPoint p = at(i, j), q = at(i2, j2);
        return p + std::clamp(t, 0.0, 1.0) * (q - p);
    };
    std::vector<std::array<long long, 2>> segs;
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) {
            const double v0 = val(i, j), v1 = val(i + 1, j), v2 = val(i + 1, j + 1), v3 = val(i, j + 1);
            const int c = (v0 > 0) | ((v1 > 0) << 1) | ((v2 > 0) << 2) | ((v3 > 0) << 3);
            if (c == 0 || c == 15) continue;
            const long long b = hid(i, j), r = vid(i + 1, j), t = hid(i, j + 1), l = vid(i, j);
            auto add = [&](long long a, long long e) { segs.push_back({a, e}); };
            switch (c) {
            case 1: case 14: add(l, b); break;
            case 2: case 13: add(b, r); break;
            case 3: case 12: add(l, r); break;
            case 4: case 11: add(r, t); break;
            case 6: case 9: add(b, t); break;
            case 7: case 8: add(l, t); break;
            case 5: case 10: {
                const bool centre = (v0 + v1 + v2 + v3) / 4 > 0;
                if ((c == 5) == centre) {
                    add(l, t);
                    add(b, r);
                } else {
                    add(l, b);
                    add(r, t);
                }
                break;
            }
            default: break;
            }
        }
    std::unordered_map<long long, std::vector<int>> byEdge;
    for (size_t s = 0; s < segs.size(); ++s)
        for (long long e : segs[s]) byEdge[e].push_back(int(s));
    std::vector<bool> used(segs.size(), false);
    for (size_t s0 = 0; s0 < segs.size(); ++s0) {
        if (used[s0]) continue;
        // Walk back to an open end (or round a loop), then forward.
        std::vector<long long> chain{segs[s0][0], segs[s0][1]};
        used[s0] = true;
        for (int dir = 0; dir < 2; ++dir) {
            while (true) {
                const long long end = chain.back();
                int next = -1;
                for (int s : byEdge[end])
                    if (!used[size_t(s)]) next = s;
                if (next < 0) break;
                used[size_t(next)] = true;
                chain.push_back(segs[size_t(next)][0] == end ? segs[size_t(next)][1] : segs[size_t(next)][0]);
            }
            std::reverse(chain.begin(), chain.end());
        }
        std::vector<ON_2dPoint> line;
        for (long long e : chain) line.push_back(cross(e));
        if (line.size() >= 2) out.push_back(std::move(line));
    }
    return out;
}

TreeCells2D quadTree(const std::vector<ON_2dPoint>& pts, bool square, int group)
{
    TreeCells2D t;
    t.cellOf.assign(pts.size(), -1);
    if (pts.empty()) return t;
    group = std::max(group, 1);
    ON_2dPoint lo(pts[0]), hi(pts[0]);
    for (const ON_2dPoint& p : pts) {
        lo.x = std::min(lo.x, p.x), lo.y = std::min(lo.y, p.y);
        hi.x = std::max(hi.x, p.x), hi.y = std::max(hi.y, p.y);
    }
    double w = hi.x - lo.x, h = hi.y - lo.y;
    const double pad = std::max(std::max(w, h) * 1e-6, 1e-9);
    if (square) w = h = std::max(w, h);
    hi = ON_2dPoint(lo.x + w + pad, lo.y + h + pad);
    std::function<void(ON_2dPoint, ON_2dPoint, std::vector<int>, int)> split = [&](ON_2dPoint a, ON_2dPoint b, std::vector<int> in, int depth) {
        if (int(in.size()) <= group || depth >= 16) {
            const int id = int(t.cells.size());
            t.cells.push_back({a, b});
            for (int i : in) t.cellOf[size_t(i)] = id;
            return;
        }
        const ON_2dPoint m((a.x + b.x) / 2, (a.y + b.y) / 2);
        std::vector<int> q[4];
        for (int i : in) {
            const ON_2dPoint& p = pts[size_t(i)];
            q[(p.x >= m.x ? 1 : 0) + (p.y >= m.y ? 2 : 0)].push_back(i);
        }
        split(a, m, q[0], depth + 1);
        split(ON_2dPoint(m.x, a.y), ON_2dPoint(b.x, m.y), q[1], depth + 1);
        split(ON_2dPoint(a.x, m.y), ON_2dPoint(m.x, b.y), q[2], depth + 1);
        split(m, b, q[3], depth + 1);
    };
    std::vector<int> all(pts.size());
    for (size_t i = 0; i < pts.size(); ++i) all[i] = int(i);
    split(lo, hi, all, 0);
    return t;
}

TreeCells3D ocTree(const std::vector<ON_3dPoint>& pts, bool square, int group)
{
    TreeCells3D t;
    t.cellOf.assign(pts.size(), -1);
    if (pts.empty()) return t;
    group = std::max(group, 1);
    ON_BoundingBox box;
    for (const ON_3dPoint& p : pts) box.Set(p, box.IsValid());
    ON_3dVector d = box.Diagonal();
    const double pad = std::max(std::max({d.x, d.y, d.z}) * 1e-6, 1e-9);
    if (square) d.x = d.y = d.z = std::max({d.x, d.y, d.z});
    box.m_max = box.m_min + d + ON_3dVector(pad, pad, pad);
    std::function<void(ON_BoundingBox, std::vector<int>, int)> split = [&](ON_BoundingBox b, std::vector<int> in, int depth) {
        if (int(in.size()) <= group || depth >= 16) {
            const int id = int(t.cells.size());
            t.cells.push_back(b);
            for (int i : in) t.cellOf[size_t(i)] = id;
            return;
        }
        const ON_3dPoint m = b.Center();
        std::vector<int> q[8];
        for (int i : in) {
            const ON_3dPoint& p = pts[size_t(i)];
            q[(p.x >= m.x ? 1 : 0) + (p.y >= m.y ? 2 : 0) + (p.z >= m.z ? 4 : 0)].push_back(i);
        }
        for (int k = 0; k < 8; ++k) {
            ON_BoundingBox c;
            c.m_min = ON_3dPoint(k & 1 ? m.x : b.m_min.x, k & 2 ? m.y : b.m_min.y, k & 4 ? m.z : b.m_min.z);
            c.m_max = ON_3dPoint(k & 1 ? b.m_max.x : m.x, k & 2 ? b.m_max.y : m.y, k & 4 ? b.m_max.z : m.z);
            split(c, q[k], depth + 1);
        }
    };
    std::vector<int> all(pts.size());
    for (size_t i = 0; i < pts.size(); ++i) all[i] = int(i);
    split(box, all, 0);
    return t;
}

std::vector<std::vector<int>> proximity(const std::vector<ON_3dPoint>& pts, int group, double minRadius, double maxRadius)
{
    std::vector<std::vector<int>> out(pts.size());
    group = std::max(group, 0);
    for (size_t i = 0; i < pts.size(); ++i) {
        std::vector<std::pair<double, int>> near;
        for (size_t j = 0; j < pts.size(); ++j) {
            if (j == i) continue;
            const double d = pts[i].DistanceTo(pts[j]);
            if (d < minRadius || (maxRadius > 0 && d > maxRadius)) continue;
            near.push_back({d, int(j)});
        }
        const size_t k = std::min(near.size(), size_t(group));
        std::partial_sort(near.begin(), near.begin() + std::ptrdiff_t(k), near.end());
        for (size_t n = 0; n < k; ++n) out[i].push_back(near[n].second);
    }
    return out;
}

std::vector<std::array<ON_2dPoint, 2>> substrate(const std::vector<ON_2dPoint>& border, int count,
                                                 const std::vector<double>& anglesDegrees, double deviationDegrees,
                                                 std::uint64_t seed)
{
    std::vector<std::array<ON_2dPoint, 2>> cracks;
    if (border.size() < 3 || count <= 0) return cracks;
    std::mt19937_64 rng(seed);
    ON_2dPoint lo = border[0], hi = border[0];
    for (const ON_2dPoint& p : border) {
        lo.x = std::min(lo.x, p.x), lo.y = std::min(lo.y, p.y);
        hi.x = std::max(hi.x, p.x), hi.y = std::max(hi.y, p.y);
    }
    const double size = std::max(hi.x - lo.x, hi.y - lo.y);
    const double eps = size * 1e-9, shortest = size * 1e-3;
    const std::vector<double> angles = anglesDegrees.empty() ? std::vector<double>{90} : anglesDegrees;
    // The nearest thing hit going from o along d (unit), skipping crack `skip`; t along d.
    auto cast = [&](const ON_2dPoint& o, const ON_2dVector& d, int skip) {
        double best = 1e300;
        auto hit = [&](const ON_2dPoint& a, const ON_2dPoint& b) {
            const ON_2dVector e = b - a;
            const double den = d.x * e.y - d.y * e.x;
            if (std::abs(den) < 1e-15) return;
            const ON_2dVector w = a - o;
            const double t = (w.x * e.y - w.y * e.x) / den;
            const double s = (w.x * d.y - w.y * d.x) / den;
            if (t > eps && s >= -1e-12 && s <= 1 + 1e-12) best = std::min(best, t);
        };
        for (size_t i = 0; i < border.size(); ++i) hit(border[i], border[(i + 1) % border.size()]);
        for (size_t i = 0; i < cracks.size(); ++i)
            if (int(i) != skip) hit(cracks[i][0], cracks[i][1]);
        return best;
    };
    auto pick = [&] { return angles[size_t(unit(rng) * double(angles.size())) % angles.size()]; };
    const int seeds = std::min(count, 3);
    for (int attempt = 0; int(cracks.size()) < count && attempt < count * 20 + 100; ++attempt) {
        ON_2dPoint start;
        double ang;
        int parent = -1;
        if (int(cracks.size()) < seeds) {
            start = ON_2dPoint{lo.x + unit(rng) * (hi.x - lo.x), lo.y + unit(rng) * (hi.y - lo.y)};
            if (!insidePolygon(border, start)) continue;
            ang = pick();  // one random number a line: which part of a sum is worked out first differs between systems
            ang += (unit(rng) * 2 - 1) * deviationDegrees;
        } else {
            parent = int(unit(rng) * double(cracks.size())) % int(cracks.size());
            const auto& c = cracks[size_t(parent)];
            const double s = 0.05 + 0.9 * unit(rng);
            start = c[0] + s * (c[1] - c[0]);
            const ON_2dVector dir = c[1] - c[0];
            const double base = std::atan2(dir.y, dir.x) * 180 / ON_PI;
            const double side = unit(rng) < 0.5 ? 1 : -1;
            ang = base + side * pick();
            ang += (unit(rng) * 2 - 1) * deviationDegrees;
        }
        const double a = ang * ON_PI / 180;
        const ON_2dVector d(std::cos(a), std::sin(a));
        const double t1 = cast(start, d, parent);
        if (!(t1 < 1e299)) continue;
        ON_2dPoint from = start;
        if (parent < 0) {
            const double t0 = cast(start, -d, -1);
            if (!(t0 < 1e299)) continue;
            from = start - t0 * d;
        }
        const ON_2dPoint to = start + t1 * d;
        if (from.DistanceTo(to) < shortest) continue;
        cracks.push_back({from, to});
    }
    return cracks;
}

// ---------------------------------------------------------------- 3D

std::vector<std::array<int, 3>> convexHull3D(const std::vector<ON_3dPoint>& pts, const std::function<bool(double)>& progress)
{
    std::vector<std::array<int, 3>> result;
    const int n = int(pts.size());
    if (n < 4) return result;
    ON_BoundingBox box;
    for (const ON_3dPoint& p : pts) box.Set(p, box.IsValid());
    const double eps = std::max(box.Diagonal().Length(), 1e-12) * 1e-10;
    int i0 = 0;
    for (int i = 1; i < n; ++i)
        if (pts[size_t(i)].x < pts[size_t(i0)].x) i0 = i;
    int i1 = -1;
    double best = eps;
    for (int i = 0; i < n; ++i)
        if (const double d = pts[size_t(i)].DistanceTo(pts[size_t(i0)]); d > best) best = d, i1 = i;
    if (i1 < 0) return result;
    int i2 = -1;
    best = eps;
    const ON_3dVector e1 = pts[size_t(i1)] - pts[size_t(i0)];
    for (int i = 0; i < n; ++i)
        if (const double d = ON_CrossProduct(e1, pts[size_t(i)] - pts[size_t(i0)]).Length() / e1.Length(); d > best) best = d, i2 = i;
    if (i2 < 0) return result;
    ON_3dVector nrm = ON_CrossProduct(e1, pts[size_t(i2)] - pts[size_t(i0)]);
    nrm.Unitize();
    int i3 = -1;
    best = eps;
    for (int i = 0; i < n; ++i)
        if (const double d = std::abs(nrm * (pts[size_t(i)] - pts[size_t(i0)])); d > best) best = d, i3 = i;
    if (i3 < 0) return result;

    struct Face {
        int v[3];
        ON_3dVector n;
        double d;
        bool alive = true;
    };
    std::vector<Face> faces;
    std::unordered_map<long long, int> edges;  // directed edge (a, b) -> face
    auto key = [n](int a, int b) { return (long long)a * n + b; };
    auto addFace = [&](int a, int b, int c) {
        Face f{{a, b, c}, ON_CrossProduct(pts[size_t(b)] - pts[size_t(a)], pts[size_t(c)] - pts[size_t(a)]), 0};
        f.n.Unitize();
        f.d = f.n * ON_3dVector(pts[size_t(a)]);
        const int id = int(faces.size());
        faces.push_back(f);
        edges[key(a, b)] = id, edges[key(b, c)] = id, edges[key(c, a)] = id;
    };
    const ON_3dPoint centre = (pts[size_t(i0)] + pts[size_t(i1)] + pts[size_t(i2)] + pts[size_t(i3)]) / 4;
    const int tet[4][3] = {{i0, i1, i2}, {i0, i1, i3}, {i0, i2, i3}, {i1, i2, i3}};
    for (const auto& t : tet) {
        ON_3dVector fn = ON_CrossProduct(pts[size_t(t[1])] - pts[size_t(t[0])], pts[size_t(t[2])] - pts[size_t(t[0])]);
        if (fn * (pts[size_t(t[0])] - centre) > 0) addFace(t[0], t[1], t[2]);
        else addFace(t[0], t[2], t[1]);
    }
    std::vector<char> visible;
    for (int p = 0; p < n; ++p) {
        if (p == i0 || p == i1 || p == i2 || p == i3) continue;
        if (progress && p % 256 == 0 && !progress(double(p) / n)) return {};
        const ON_3dVector pv(pts[size_t(p)]);
        int seed = -1;
        for (size_t f = 0; f < faces.size(); ++f)
            if (faces[f].alive && faces[f].n * pv - faces[f].d > eps) {
                seed = int(f);
                break;
            }
        if (seed < 0) continue;
        visible.assign(faces.size(), 0);
        std::vector<int> stack{seed}, vis;
        visible[size_t(seed)] = 1;
        while (!stack.empty()) {
            const int f = stack.back();
            stack.pop_back();
            vis.push_back(f);
            for (int k = 0; k < 3; ++k) {
                const int a = faces[size_t(f)].v[k], b = faces[size_t(f)].v[(k + 1) % 3];
                const auto it = edges.find(key(b, a));
                if (it == edges.end()) continue;
                const int g = it->second;
                if (!visible[size_t(g)] && faces[size_t(g)].alive && faces[size_t(g)].n * pv - faces[size_t(g)].d > eps) {
                    visible[size_t(g)] = 1;
                    stack.push_back(g);
                }
            }
        }
        std::vector<std::pair<int, int>> horizon;
        for (int f : vis)
            for (int k = 0; k < 3; ++k) {
                const int a = faces[size_t(f)].v[k], b = faces[size_t(f)].v[(k + 1) % 3];
                const auto it = edges.find(key(b, a));
                if (it == edges.end() || !visible[size_t(it->second)]) horizon.push_back({a, b});
            }
        for (int f : vis) {
            faces[size_t(f)].alive = false;
            for (int k = 0; k < 3; ++k) edges.erase(key(faces[size_t(f)].v[k], faces[size_t(f)].v[(k + 1) % 3]));
        }
        for (const auto& [a, b] : horizon) addFace(a, b, p);
    }
    for (const Face& f : faces)
        if (f.alive) result.push_back({f.v[0], f.v[1], f.v[2]});
    return result;
}

ConvexCell boxCell(const ON_BoundingBox& b)
{
    ON_3dPoint c[8];
    for (int k = 0; k < 8; ++k) c[k] = ON_3dPoint(k & 1 ? b.m_max.x : b.m_min.x, k & 2 ? b.m_max.y : b.m_min.y, k & 4 ? b.m_max.z : b.m_min.z);
    return {{c[0], c[2], c[3], c[1]}, {c[4], c[5], c[7], c[6]}, {c[0], c[1], c[5], c[4]},
            {c[2], c[6], c[7], c[3]}, {c[0], c[4], c[6], c[2]}, {c[1], c[3], c[7], c[5]}};
}

ConvexCell clipCell(const ConvexCell& cell, const ON_3dPoint& at, const ON_3dVector& normal)
{
    ConvexCell out;
    std::vector<ON_3dPoint> onPlane;
    double size = 0;
    for (const auto& f : cell)
        for (const ON_3dPoint& p : f) size = std::max(size, p.DistanceTo(at));
    const double eps = std::max(size, 1e-12) * 1e-12;
    for (const auto& f : cell) {
        std::vector<ON_3dPoint> kept;
        const size_t n = f.size();
        for (size_t i = 0; i < n; ++i) {
            const ON_3dPoint& a = f[i];
            const ON_3dPoint& b = f[(i + 1) % n];
            const double da = (a - at) * normal, db = (b - at) * normal;
            if (da <= eps) kept.push_back(a);
            if (std::abs(da) <= eps) onPlane.push_back(a);
            if ((da < -eps && db > eps) || (da > eps && db < -eps)) {
                const ON_3dPoint x = a + (da / (da - db)) * (b - a);
                kept.push_back(x);
                onPlane.push_back(x);
            }
        }
        if (kept.size() >= 3) out.push_back(std::move(kept));
    }
    // The cap: the points on the plane, in order round their middle.
    std::vector<ON_3dPoint> cap;
    const double same = std::max(size, 1e-12) * 1e-9;
    for (const ON_3dPoint& p : onPlane)
        if (std::none_of(cap.begin(), cap.end(), [&](const ON_3dPoint& q) { return q.DistanceTo(p) < same; })) cap.push_back(p);
    if (cap.size() >= 3) {
        ON_3dPoint mid(0, 0, 0);
        for (const ON_3dPoint& p : cap) mid += p;
        mid /= double(cap.size());
        ON_3dVector u, v, nz = normal;
        nz.Unitize();
        u.PerpendicularTo(nz);
        u.Unitize();
        v = ON_CrossProduct(nz, u);
        std::sort(cap.begin(), cap.end(), [&](const ON_3dPoint& a, const ON_3dPoint& b) {
            return std::atan2((a - mid) * v, (a - mid) * u) < std::atan2((b - mid) * v, (b - mid) * u);
        });
        out.push_back(std::move(cap));
    }
    return out;
}

std::vector<ConvexCell> voronoi3D(const std::vector<ON_3dPoint>& pts, const ON_BoundingBox& box,
                                  const std::function<bool(double)>& progress)
{
    std::vector<ConvexCell> cells(pts.size());
    if (pts.empty() || !box.IsValid()) return cells;
    const ON_3dVector d = box.Diagonal();
    const double vol = std::max(d.x, 1e-9) * std::max(d.y, 1e-9) * std::max(d.z, 1e-9);
    if (!std::isfinite(vol) || !std::isfinite(d.Length())) return cells;  // card 40G: ±1e300 boxes give no cells, not a hang
    double h = std::max(std::cbrt(vol / double(pts.size())), d.Length() * 1e-6);
    // Card 40G: a flat box (or one point in a wide one) made a grid of up to 10^12 cells; a few cells a point at most.
    auto count = [&](double extent) { return std::max(1.0, std::ceil(extent / h)); };
    while (count(d.x) * count(d.y) * count(d.z) > 8.0 * double(pts.size()) + 64) h *= 1.5;
    const int nx = int(count(d.x)), ny = int(count(d.y)), nz = int(count(d.z));
    std::vector<std::vector<int>> grid(size_t(nx) * size_t(ny) * size_t(nz));
    auto cellOf = [&](const ON_3dPoint& p, int& i, int& j, int& k) {
        i = std::clamp(int((p.x - box.m_min.x) / h), 0, nx - 1);
        j = std::clamp(int((p.y - box.m_min.y) / h), 0, ny - 1);
        k = std::clamp(int((p.z - box.m_min.z) / h), 0, nz - 1);
    };
    for (size_t s = 0; s < pts.size(); ++s) {
        int i, j, k;
        cellOf(pts[s], i, j, k);
        grid[(size_t(k) * size_t(ny) + size_t(j)) * size_t(nx) + size_t(i)].push_back(int(s));
    }
    const double same = d.Length() * 1e-12;
    for (size_t s = 0; s < pts.size(); ++s) {
        if (progress && s % 16 == 0 && !progress(double(s) / double(pts.size()))) return {};
        if (dn::interrupted()) return {};  // card 40G: the node's time limit and Stop hold in here
        const ON_3dPoint& p = pts[s];
        if (!box.IsPointIn(p)) continue;
        ConvexCell cell = boxCell(box);
        auto reach = [&] {
            double r = 0;
            for (const auto& f : cell)
                for (const ON_3dPoint& q : f) r = std::max(r, q.DistanceTo(p));
            return r;
        };
        double maxR = reach();
        int ci, cj, ck;
        cellOf(p, ci, cj, ck);
        bool dup = false;
        for (int ring = 0; !cell.empty(); ++ring) {
            if (ring > 0 && (ring - 1) * h > 2 * maxR) break;
            // Past every side of the grid: nothing more to find (card 40G: the rings went on to the largest count).
            if (ci - ring < 0 && cj - ring < 0 && ck - ring < 0 && ci + ring >= nx && cj + ring >= ny && ck + ring >= nz) break;
            if (ring > std::max({nx, ny, nz})) break;
            std::vector<std::pair<double, int>> near;
            auto take = [&](int i, int j, int k) {
                if (i < 0 || i >= nx) return;
                for (int o : grid[(size_t(k) * size_t(ny) + size_t(j)) * size_t(nx) + size_t(i)])
                    if (size_t(o) != s) near.push_back({pts[size_t(o)].DistanceTo(p), o});
            };
            // The shell `ring` cells out, inside the grid only (not the whole cube round it).
            for (int k = std::max(0, ck - ring); k <= std::min(nz - 1, ck + ring); ++k)
                for (int j = std::max(0, cj - ring); j <= std::min(ny - 1, cj + ring); ++j) {
                    if (ring == 0 || std::abs(k - ck) == ring || std::abs(j - cj) == ring) {
                        for (int i = std::max(0, ci - ring); i <= std::min(nx - 1, ci + ring); ++i) take(i, j, k);
                    } else {
                        take(ci - ring, j, k);
                        take(ci + ring, j, k);
                    }
                }
            std::sort(near.begin(), near.end());
            for (const auto& [dist, o] : near) {
                if (dist <= same) {
                    if (size_t(o) < s) dup = true;
                    continue;
                }
                if (dist > 2 * maxR) break;
                const ON_3dPoint& q = pts[size_t(o)];
                cell = clipCell(cell, (p + q) / 2, q - p);
                if (cell.size() < 4) break;
                maxR = reach();
            }
            if (dup) break;
        }
        if (!dup && cell.size() >= 4) cells[s] = std::move(cell);
    }
    return cells;
}

ON_Mesh cellMesh(const ConvexCell& cell)
{
    ON_Mesh m;
    std::vector<ON_3dPoint> vs;
    double size = 0;
    for (const auto& f : cell)
        for (const ON_3dPoint& p : f) size = std::max(size, std::abs(p.MaximumCoordinate()));
    const double same = std::max(size, 1.0) * 1e-9;
    auto index = [&](const ON_3dPoint& p) {
        for (size_t i = 0; i < vs.size(); ++i)
            if (vs[i].DistanceTo(p) < same) return int(i);
        vs.push_back(p);
        return int(vs.size() - 1);
    };
    std::vector<std::array<int, 3>> tris;
    for (const auto& f : cell) {
        std::vector<int> ids;
        for (const ON_3dPoint& p : f) {
            const int i = index(p);
            if (ids.empty() || ids.back() != i) ids.push_back(i);
        }
        while (ids.size() > 1 && ids.front() == ids.back()) ids.pop_back();
        for (size_t k = 1; k + 1 < ids.size(); ++k) tris.push_back({ids[0], ids[k], ids[k + 1]});
    }
    for (const ON_3dPoint& p : vs) m.m_V.Append(ON_3fPoint(p));
    for (const auto& t : tris) {
        ON_MeshFace f;
        f.vi[0] = t[0], f.vi[1] = t[1], f.vi[2] = f.vi[3] = t[2];
        m.m_F.Append(f);
    }
    m.ComputeVertexNormals();
    return m;
}

std::vector<std::vector<ON_3dPoint>> facetDome(const std::vector<ON_3dPoint>& pts, const ON_3dPoint& centre, double radius,
                                               const ON_3dVector& upIn)
{
    std::vector<std::vector<ON_3dPoint>> facets;
    ON_3dVector up = upIn;
    if (!up.Unitize() || !(radius > 0)) return facets;
    std::vector<ON_3dPoint> sphere;
    std::vector<int> original;  // which input point each sphere point is (-1: a mirrored one)
    for (size_t i = 0; i < pts.size(); ++i) {
        ON_3dVector d = pts[i] - centre;
        if (!d.Unitize()) continue;
        if (d * up < -1e-9) continue;  // below the base: not part of the dome
        sphere.push_back(centre + radius * d);
        original.push_back(int(i));
        if (d * up > 1e-6) {
            sphere.push_back(centre + radius * (d - 2 * (d * up) * up));
            original.push_back(-1);
        }
    }
    const auto hull = convexHull3D(sphere);
    if (hull.empty()) return facets;
    std::vector<ON_3dPoint> polar(hull.size());
    std::map<std::pair<int, int>, int> edgeFace;
    for (size_t f = 0; f < hull.size(); ++f) {
        const auto& t = hull[f];
        ON_3dVector n = ON_CrossProduct(sphere[size_t(t[1])] - sphere[size_t(t[0])], sphere[size_t(t[2])] - sphere[size_t(t[0])]);
        if (!n.Unitize()) return {};
        const double d = n * (sphere[size_t(t[0])] - centre);
        if (d < radius * 0.02) return {};  // the points do not wrap round the centre
        polar[f] = centre + (radius * radius / d) * n;
        for (int k = 0; k < 3; ++k) edgeFace[{t[size_t(k)], t[size_t((k + 1) % 3)]}] = int(f);
    }
    std::vector<int> faceOf(sphere.size(), -1);
    for (size_t f = 0; f < hull.size(); ++f)
        for (int v : hull[f]) faceOf[size_t(v)] = int(f);
    for (size_t i = 0; i < sphere.size(); ++i) {
        if (original[i] < 0 || faceOf[i] < 0) continue;
        std::vector<ON_3dPoint> loop;
        int f = faceOf[i];
        for (size_t guard = 0; guard < hull.size(); ++guard) {
            loop.push_back(polar[size_t(f)]);
            const auto& t = hull[size_t(f)];
            int k = 0;
            while (t[size_t(k)] != int(i)) ++k;
            const int y = t[size_t((k + 2) % 3)];
            const auto it = edgeFace.find({int(i), y});
            if (it == edgeFace.end()) break;
            f = it->second;
            if (f == faceOf[i]) break;
        }
        // Keep what lies above the base plane.
        std::vector<ON_3dPoint> kept;
        const size_t n = loop.size();
        for (size_t a = 0; a < n; ++a) {
            const ON_3dPoint& p = loop[a];
            const ON_3dPoint& q = loop[(a + 1) % n];
            const double dp = (p - centre) * up, dq = (q - centre) * up;
            if (dp >= 0) kept.push_back(p);
            if ((dp < 0 && dq > 0) || (dp > 0 && dq < 0)) kept.push_back(p + (dp / (dp - dq)) * (q - p));
        }
        if (kept.size() < 3) continue;
        // Anticlockwise seen from outside.
        ON_3dVector nn(0, 0, 0);
        for (size_t a = 0; a < kept.size(); ++a) nn += ON_CrossProduct(ON_3dVector(kept[a]), ON_3dVector(kept[(a + 1) % kept.size()]));
        if (nn * (sphere[i] - centre) < 0) std::reverse(kept.begin(), kept.end());
        facets.push_back(std::move(kept));
    }
    return facets;
}

}  // namespace dn

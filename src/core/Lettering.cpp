// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66F: the lettering region, the stroke check, the name pendant and the name ring. See core/Lettering.h.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <limits>
#include <map>
#include <sstream>

#include "core/CountLimit.h"
#include "core/Boolean.h"
#include "core/CurveMath.h"
#include "core/DirectEdit.h"
#include "core/Jewelry.h"
#include "core/Lettering.h"
#include "core/Measure.h"
#include "core/ScaleDecor.h"
#include "core/SurfaceTools.h"
#include "core/ThroughPoints.h"

namespace dn::lettering {

namespace {

constexpr double kFar = 1e9;

std::string fmt(double v, int d = 2)
{
    char b[64];
    std::snprintf(b, sizeof b, "%.*f", d, v);
    std::string s(b);
    if (s.find('.') != std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    return s == "-0" ? "0" : s;
}

double segDist(const ON_2dPoint& p, const ON_2dPoint& a, const ON_2dPoint& b)
{
    const ON_2dVector ab = b - a, ap = p - a;
    const double L2 = ab * ab;
    const double t = L2 > 0 ? std::clamp((ap * ab) / L2, 0.0, 1.0) : 0.0;
    return p.DistanceTo(a + t * ab);
}

// Squared Euclidean distance transform (Felzenszwalb-Huttenlocher): f holds 0 at features and kFar*kFar elsewhere.
void edt1(std::vector<double>& f, int n, std::vector<double>& d, std::vector<int>& v, std::vector<double>& z)
{
    int k = 0;
    v[0] = 0, z[0] = -std::numeric_limits<double>::infinity(), z[1] = std::numeric_limits<double>::infinity();
    for (int q = 1; q < n; ++q) {
        double s = ((f[size_t(q)] + double(q) * q) - (f[size_t(v[size_t(k)])] + double(v[size_t(k)]) * v[size_t(k)])) / (2.0 * q - 2.0 * v[size_t(k)]);
        while (s <= z[size_t(k)]) {
            --k;
            s = ((f[size_t(q)] + double(q) * q) - (f[size_t(v[size_t(k)])] + double(v[size_t(k)]) * v[size_t(k)])) / (2.0 * q - 2.0 * v[size_t(k)]);
        }
        ++k;
        v[size_t(k)] = q, z[size_t(k)] = s, z[size_t(k) + 1] = std::numeric_limits<double>::infinity();
    }
    k = 0;
    for (int q = 0; q < n; ++q) {
        while (z[size_t(k) + 1] < q) ++k;
        d[size_t(q)] = double(q - v[size_t(k)]) * (q - v[size_t(k)]) + f[size_t(v[size_t(k)])];
    }
}

// The distance (in cells) from every node to the nearest node where `feature` is true.
std::vector<double> distanceTo(const std::vector<char>& feature, int nx, int ny)
{
    const double inf = double(kFar) * kFar;
    std::vector<double> g(feature.size());
    for (size_t i = 0; i < feature.size(); ++i) g[i] = feature[i] ? 0 : inf;
    const int m = std::max(nx, ny);
    std::vector<double> f(size_t(m) + 1), d(size_t(m) + 1), z(size_t(m) + 2);
    std::vector<int> v(size_t(m) + 1);
    for (int x = 0; x < nx; ++x) {
        for (int y = 0; y < ny; ++y) f[size_t(y)] = g[size_t(y) * size_t(nx) + size_t(x)];
        edt1(f, ny, d, v, z);
        for (int y = 0; y < ny; ++y) g[size_t(y) * size_t(nx) + size_t(x)] = d[size_t(y)];
    }
    for (int y = 0; y < ny; ++y) {
        for (int x = 0; x < nx; ++x) f[size_t(x)] = g[size_t(y) * size_t(nx) + size_t(x)];
        edt1(f, nx, d, v, z);
        for (int x = 0; x < nx; ++x) g[size_t(y) * size_t(nx) + size_t(x)] = std::sqrt(d[size_t(x)]);
    }
    return g;
}

// Connected groups of nodes where `on` (8 or 4 neighbours); each group's node indices.
std::vector<std::vector<size_t>> groups(const std::vector<char>& on, int nx, int ny, bool eight)
{
    std::vector<std::vector<size_t>> out;
    std::vector<char> seen(on.size(), 0);
    std::vector<size_t> stack;
    for (size_t s = 0; s < on.size(); ++s) {
        if (!on[s] || seen[s]) continue;
        out.emplace_back();
        stack.assign(1, s);
        seen[s] = 1;
        while (!stack.empty()) {
            const size_t c = stack.back();
            stack.pop_back();
            out.back().push_back(c);
            const int x = int(c % size_t(nx)), y = int(c / size_t(nx));
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    if (!dx && !dy) continue;
                    if (!eight && dx && dy) continue;
                    const int X = x + dx, Y = y + dy;
                    if (X < 0 || Y < 0 || X >= nx || Y >= ny) continue;
                    const size_t q = size_t(Y) * size_t(nx) + size_t(X);
                    if (on[q] && !seen[q]) seen[q] = 1, stack.push_back(q);
                }
        }
    }
    return out;
}

// Points along a closed curve about `step` apart.
std::vector<ON_2dPoint> polygonOf(const ON_Curve& c, double step)
{
    std::vector<ON_2dPoint> out;
    const ON_Interval d = c.Domain();
    const double len = arcLength(c, d.Min(), d.Max());
    const int n = std::clamp(int(std::ceil(len / std::max(1e-12, step))), 16, 20000);
    // Sampled by parameter, then thinned / filled to the step (good enough for outlines of letters).
    std::vector<ON_3dPoint> pts;
    for (int i = 0; i < 4 * n; ++i) pts.push_back(c.PointAt(d.ParameterAt(double(i) / (4 * n))));
    double acc = 0;
    out.emplace_back(pts[0].x, pts[0].y);
    for (size_t i = 1; i < pts.size(); ++i) {
        acc += pts[i].DistanceTo(pts[i - 1]);
        if (acc >= step) out.emplace_back(pts[i].x, pts[i].y), acc = 0;
    }
    return out;
}

}  // namespace

// ---------------------------------------------------------------- Region

Region::Region(const ON_BoundingBox& box, double cell)
{
    if (!box.IsValid() || !(cell > 0)) return;
    m_cell = cell;
    const double pad = 4 * cell;
    m_x0 = box.m_min.x - pad, m_y0 = box.m_min.y - pad;
    m_nx = int(std::ceil((box.m_max.x - box.m_min.x + 2 * pad) / cell)) + 1;
    m_ny = int(std::ceil((box.m_max.y - box.m_min.y + 2 * pad) / cell)) + 1;
    if (double(m_nx) * m_ny > 3.0e7) {
        m_nx = m_ny = 0;
        return;
    }
    m_f.assign(size_t(m_nx) * size_t(m_ny), -kFar);
}

void Region::addStroke(const std::vector<ON_2dPoint>& line, double width)
{
    if (!ok() || line.empty()) return;
    const double r = 0.5 * width, reach = r + 3 * m_cell;
    if (line.size() == 1) return addDisc(line[0], r);
    for (size_t s = 0; s + 1 < line.size(); ++s) {
        const ON_2dPoint a = line[s], b = line[s + 1];
        const int i0 = std::max(0, int(std::floor((std::min(a.x, b.x) - reach - m_x0) / m_cell)));
        const int i1 = std::min(m_nx - 1, int(std::ceil((std::max(a.x, b.x) + reach - m_x0) / m_cell)));
        const int j0 = std::max(0, int(std::floor((std::min(a.y, b.y) - reach - m_y0) / m_cell)));
        const int j1 = std::min(m_ny - 1, int(std::ceil((std::max(a.y, b.y) + reach - m_y0) / m_cell)));
        for (int j = j0; j <= j1; ++j)
            for (int i = i0; i <= i1; ++i) put(i, j, r - segDist(at(i, j), a, b));
    }
}

void Region::addDisc(const ON_2dPoint& c, double radius)
{
    if (!ok()) return;
    const double reach = radius + 3 * m_cell;
    const int i0 = std::max(0, int(std::floor((c.x - reach - m_x0) / m_cell))), i1 = std::min(m_nx - 1, int(std::ceil((c.x + reach - m_x0) / m_cell)));
    const int j0 = std::max(0, int(std::floor((c.y - reach - m_y0) / m_cell))), j1 = std::min(m_ny - 1, int(std::ceil((c.y + reach - m_y0) / m_cell)));
    for (int j = j0; j <= j1; ++j)
        for (int i = i0; i <= i1; ++i) put(i, j, radius - at(i, j).DistanceTo(c));
}

void Region::addRing(const ON_2dPoint& c, double inner, double outer)
{
    if (!ok()) return;
    const double reach = outer + 3 * m_cell;
    const int i0 = std::max(0, int(std::floor((c.x - reach - m_x0) / m_cell))), i1 = std::min(m_nx - 1, int(std::ceil((c.x + reach - m_x0) / m_cell)));
    const int j0 = std::max(0, int(std::floor((c.y - reach - m_y0) / m_cell))), j1 = std::min(m_ny - 1, int(std::ceil((c.y + reach - m_y0) / m_cell)));
    for (int j = j0; j <= j1; ++j)
        for (int i = i0; i <= i1; ++i) {
            const double d = at(i, j).DistanceTo(c);
            put(i, j, std::min(outer - d, d - inner));
        }
    m_holes.push_back({c, ON_2dPoint(inner, 0)});
}

void Region::cutHoles()
{
    for (const auto& [c, r] : m_holes) {
        const double inner = r.x, reach = inner + 3 * m_cell;
        const int i0 = std::max(0, int(std::floor((c.x - reach - m_x0) / m_cell))), i1 = std::min(m_nx - 1, int(std::ceil((c.x + reach - m_x0) / m_cell)));
        const int j0 = std::max(0, int(std::floor((c.y - reach - m_y0) / m_cell))), j1 = std::min(m_ny - 1, int(std::ceil((c.y + reach - m_y0) / m_cell)));
        for (int j = j0; j <= j1; ++j)
            for (int i = i0; i <= i1; ++i) {
                double& f = m_f[size_t(j) * size_t(m_nx) + size_t(i)];
                f = std::min(f, at(i, j).DistanceTo(c) - inner);
            }
    }
}

void Region::addRoundedRect(const ON_2dPoint& lo, const ON_2dPoint& hi, double radius)
{
    if (!ok()) return;
    const ON_2dPoint c = 0.5 * (lo + hi);
    const double hx = 0.5 * (hi.x - lo.x), hy = 0.5 * (hi.y - lo.y), r = std::min({radius, hx, hy});
    const double reach = 3 * m_cell;
    const int i0 = std::max(0, int(std::floor((lo.x - reach - m_x0) / m_cell))), i1 = std::min(m_nx - 1, int(std::ceil((hi.x + reach - m_x0) / m_cell)));
    const int j0 = std::max(0, int(std::floor((lo.y - reach - m_y0) / m_cell))), j1 = std::min(m_ny - 1, int(std::ceil((hi.y + reach - m_y0) / m_cell)));
    for (int j = j0; j <= j1; ++j)
        for (int i = i0; i <= i1; ++i) {
            const ON_2dPoint p = at(i, j);
            const double qx = std::abs(p.x - c.x) - (hx - r), qy = std::abs(p.y - c.y) - (hy - r);
            const double outside = std::hypot(std::max(qx, 0.0), std::max(qy, 0.0)) + std::min(std::max(qx, qy), 0.0);
            put(i, j, r - outside);
        }
}

void Region::addLoops(const std::vector<const ON_Curve*>& loops)
{
    if (!ok()) return;
    std::vector<std::vector<ON_2dPoint>> polys;
    for (const ON_Curve* c : loops)
        if (c && c->IsClosed()) polys.push_back(polygonOf(*c, 0.5 * m_cell));
    if (polys.empty()) return;
    const size_t N = m_f.size();
    std::vector<char> in(N, 0);
    // Inside by crossings along each row (even-odd).
    for (int j = 0; j < m_ny; ++j) {
        const double y = m_y0 + j * m_cell;
        std::vector<double> xs;
        for (const auto& p : polys)
            for (size_t k = 0; k < p.size(); ++k) {
                const ON_2dPoint a = p[k], b = p[(k + 1) % p.size()];
                if ((a.y > y) != (b.y > y)) xs.push_back(a.x + (y - a.y) / (b.y - a.y) * (b.x - a.x));
            }
        std::sort(xs.begin(), xs.end());
        for (size_t k = 0; k + 1 < xs.size(); k += 2) {
            const int i0 = std::max(0, int(std::ceil((xs[k] - m_x0) / m_cell))), i1 = std::min(m_nx - 1, int(std::floor((xs[k + 1] - m_x0) / m_cell)));
            for (int i = i0; i <= i1; ++i) in[size_t(j) * size_t(m_nx) + size_t(i)] = 1;
        }
    }
    std::vector<double> dmin(N, kFar);
    const double reach = 3 * m_cell;
    for (const auto& p : polys)
        for (size_t k = 0; k < p.size(); ++k) {
            const ON_2dPoint a = p[k], b = p[(k + 1) % p.size()];
            const int i0 = std::max(0, int(std::floor((std::min(a.x, b.x) - reach - m_x0) / m_cell)));
            const int i1 = std::min(m_nx - 1, int(std::ceil((std::max(a.x, b.x) + reach - m_x0) / m_cell)));
            const int j0 = std::max(0, int(std::floor((std::min(a.y, b.y) - reach - m_y0) / m_cell)));
            const int j1 = std::min(m_ny - 1, int(std::ceil((std::max(a.y, b.y) + reach - m_y0) / m_cell)));
            for (int j = j0; j <= j1; ++j)
                for (int i = i0; i <= i1; ++i) {
                    double& d = dmin[size_t(j) * size_t(m_nx) + size_t(i)];
                    d = std::min(d, segDist(at(i, j), a, b));
                }
        }
    for (int j = 0; j < m_ny; ++j)
        for (int i = 0; i < m_nx; ++i) {
            const size_t q = size_t(j) * size_t(m_nx) + size_t(i);
            const double d = dmin[q] < kFar ? dmin[q] : reach;
            put(i, j, in[q] ? d : (dmin[q] < kFar ? -d : -kFar));
        }
}

void Region::grow(double by)
{
    if (!ok() || !(by > 0)) return;
    std::vector<char> in(m_f.size()), out(m_f.size());
    for (size_t q = 0; q < m_f.size(); ++q) in[q] = m_f[q] > 0, out[q] = !in[q];
    const auto dIn = distanceTo(in, m_nx, m_ny);  // from outside nodes to the nearest inside one (cells)
    for (size_t q = 0; q < m_f.size(); ++q)
        if (!in[q]) m_f[q] = std::max(m_f[q] + by, by - (dIn[q] - 0.5) * m_cell);
        else m_f[q] += by;
}

void Region::close(double r)
{
    if (!ok() || !(r > 0)) return;
    const size_t N = m_f.size();
    std::vector<char> in(N), grown(N), outGrown(N);
    for (size_t q = 0; q < N; ++q) in[q] = m_f[q] > 0;
    const auto dOut = distanceTo(in, m_nx, m_ny);  // cells to the nearest inside node
    const double rc = r / m_cell;
    for (size_t q = 0; q < N; ++q) grown[q] = in[q] || dOut[q] <= rc, outGrown[q] = !grown[q];
    const auto dBack = distanceTo(outGrown, m_nx, m_ny);  // cells to the nearest node outside the grown shape
    for (size_t q = 0; q < N; ++q)
        if (grown[q]) m_f[q] = std::max(m_f[q], (dBack[q] - 0.5 - rc) * m_cell);
}

void Region::fillHoles()
{
    if (!ok()) return;
    std::vector<char> outside(m_f.size());
    for (size_t q = 0; q < m_f.size(); ++q) outside[q] = !(m_f[q] > 0);
    for (const auto& g : groups(outside, m_nx, m_ny, false)) {
        bool border = false;
        for (size_t q : g) {
            const int x = int(q % size_t(m_nx)), y = int(q / size_t(m_nx));
            if (x == 0 || y == 0 || x == m_nx - 1 || y == m_ny - 1) {
                border = true;
                break;
            }
        }
        if (!border)
            for (size_t q : g) m_f[q] = std::max(m_f[q], 0.5 * m_cell);
    }
}

bool Region::rowEnds(double y, double& x0, double& x1) const
{
    if (!ok()) return false;
    const int j = std::clamp(int(std::lround((y - m_y0) / m_cell)), 0, m_ny - 1);
    int a = -1, b = -1;
    for (int i = 0; i < m_nx; ++i)
        if (inside(i, j)) {
            if (a < 0) a = i;
            b = i;
        }
    if (a < 0) return false;
    x0 = at(a, j).x, x1 = at(b, j).x;
    return true;
}

void Region::unite(const Region& o)
{
    if (o.m_nx != m_nx || o.m_ny != m_ny) return;
    for (size_t q = 0; q < m_f.size(); ++q) m_f[q] = std::max(m_f[q], o.m_f[q]);
    m_holes.insert(m_holes.end(), o.m_holes.begin(), o.m_holes.end());
}

double Region::area() const
{
    size_t n = 0;
    for (double v : m_f) n += v > 0;
    return double(n) * m_cell * m_cell;
}

std::vector<std::unique_ptr<ON_Curve>> Region::outlines(double tol, double cvStep) const
{
    std::vector<std::unique_ptr<ON_Curve>> out;
    if (!ok()) return out;
    Region r = *this;
    r.cutHoles();
    const auto F = [&](int i, int j) { return std::max(-10 * m_cell, std::min(10 * m_cell, r.value(i, j))); };
    // Marching squares: an edge's crossing is keyed by the edge (horizontal 2k, vertical 2k+1 at node k).
    std::map<long long, ON_2dPoint> pt;
    std::multimap<long long, long long> link;
    auto key = [&](int i, int j, bool vertical) { return (((long long)j * m_nx + i) << 1) | (vertical ? 1 : 0); };
    auto cross = [&](int i, int j, bool vertical) {
        const long long k = key(i, j, vertical);
        if (!pt.count(k)) {
            const double a = F(i, j), b = vertical ? F(i, j + 1) : F(i + 1, j);
            const double t = std::clamp(a / (a - b), 0.0, 1.0);
            const ON_2dPoint p0 = at(i, j), p1 = vertical ? at(i, j + 1) : at(i + 1, j);
            pt[k] = p0 + t * (p1 - p0);
        }
        return k;
    };
    for (int j = 0; j + 1 < m_ny; ++j)
        for (int i = 0; i + 1 < m_nx; ++i) {
            const double a = F(i, j), b = F(i + 1, j), c = F(i + 1, j + 1), d = F(i, j + 1);
            const int code = (a > 0) | ((b > 0) << 1) | ((c > 0) << 2) | ((d > 0) << 3);
            if (code == 0 || code == 15) continue;
            // Edges: 0 bottom (i,j)-(i+1,j), 1 right (i+1,j)-(i+1,j+1), 2 top (i,j+1)-(i+1,j+1), 3 left (i,j)-(i,j+1).
            auto E = [&](int e) {
                switch (e) {
                case 0: return cross(i, j, false);
                case 1: return cross(i + 1, j, true);
                case 2: return cross(i, j + 1, false);
                default: return cross(i, j, true);
                }
            };
            auto seg = [&](int e0, int e1) {
                const long long k0 = E(e0), k1 = E(e1);
                link.insert({k0, k1}), link.insert({k1, k0});
            };
            const double centre = 0.25 * (a + b + c + d);
            switch (code) {
            case 1: case 14: seg(3, 0); break;
            case 2: case 13: seg(0, 1); break;
            case 3: case 12: seg(3, 1); break;
            case 4: case 11: seg(1, 2); break;
            case 6: case 9: seg(0, 2); break;
            case 7: case 8: seg(3, 2); break;
            case 5:
                if (centre > 0) seg(3, 2), seg(0, 1);
                else seg(3, 0), seg(1, 2);
                break;
            case 10:
                if (centre > 0) seg(3, 0), seg(1, 2);
                else seg(3, 2), seg(0, 1);
                break;
            default: break;
            }
        }
    // Walk the loops.
    std::map<long long, int> used;
    for (const auto& [k, unused] : pt) {
        (void)unused;
        if (used[k]) continue;
        std::vector<ON_2dPoint> loop;
        long long cur = k, prev = -1;
        for (int guard = 0; guard < 10000000; ++guard) {
            used[cur] = 1;
            loop.push_back(pt[cur]);
            long long next = -1;
            auto range = link.equal_range(cur);
            for (auto it = range.first; it != range.second; ++it)
                if (it->second != prev && !used[it->second]) {
                    next = it->second;
                    break;
                }
            if (next < 0) break;
            prev = cur, cur = next;
        }
        if (loop.size() < 6) continue;
        double area = 0;
        for (size_t q = 0; q < loop.size(); ++q) {
            const ON_2dPoint& p = loop[q];
            const ON_2dPoint& n = loop[(q + 1) % loop.size()];
            area += p.x * n.y - n.x * p.y;
        }
        if (std::abs(0.5 * area) < 4 * m_cell * m_cell) continue;
        // Even spacing (1.5 cells), then a periodic cubic with these as control points: smooth, within a hair.
        std::vector<ON_3dPoint> even;
        double acc = 0;
        const double step = std::max(1.5 * m_cell, cvStep);
        even.emplace_back(loop[0].x, loop[0].y, 0);
        for (size_t q = 1; q <= loop.size(); ++q) {
            const ON_2dPoint& a = loop[q - 1];
            const ON_2dPoint& b = loop[q % loop.size()];
            acc += a.DistanceTo(b);
            if (acc >= step && q < loop.size()) even.emplace_back(b.x, b.y, 0), acc = 0;
        }
        if (even.size() < 6) continue;
        auto c = curveFromPoints(even, 3, false, true);
        if (!c) continue;
        // Clamped at its seam (a periodic knot vector is not taken well by everything downstream: Deform).
        c->ClampEnd(2);
        out.push_back(std::unique_ptr<ON_Curve>(c.release()));
    }
    (void)tol;
    return out;
}

// ---------------------------------------------------------------- the check

StrokeCheck checkRegion(const Region& reg, const CheckLimits& lim, const Line* letters)
{
    StrokeCheck out;
    if (!reg.ok()) return out;
    const Region r = reg.finished();
    const int nx = r.nx(), ny = r.ny();
    const double c = r.cell();
    const size_t N = size_t(nx) * size_t(ny);
    std::vector<char> in(N), outside(N);
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) {
            const size_t q = size_t(j) * size_t(nx) + size_t(i);
            in[q] = r.inside(i, j), outside[q] = !in[q];
        }
    const auto dIn = distanceTo(outside, nx, ny);   // inside nodes: cells to the outside
    const auto dOut = distanceTo(in, nx, ny);       // outside nodes: cells to the inside
    auto P3 = [&](size_t q) {
        const ON_2dPoint p = r.at(int(q % size_t(nx)), int(q / size_t(nx)));
        return ON_3dPoint(p.x, p.y, 0);
    };
    auto letterAt = [&](const ON_3dPoint& p) {
        if (!letters || letters->letters.empty()) return -1;
        int best = -1;
        double bd = 1e300;
        for (size_t k = 0; k < letters->letters.size(); ++k) {
            const auto [a, b] = letters->letters[k];
            const double d = p.x < a ? a - p.x : p.x > b ? p.x - b : 0;
            if (d < bd) bd = d, best = int(k);
        }
        return best;
    };
    // Ridge values (local maxima of the distance across the region) of a group, as widths.
    auto ridgeWidths = [&](const std::vector<size_t>& g, const std::vector<double>& D, const std::vector<char>& mask) {
        std::vector<double> w;
        for (size_t q : g) {
            const int x = int(q % size_t(nx)), y = int(q / size_t(nx));
            bool top = true;
            for (int dy = -1; dy <= 1 && top; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int X = x + dx, Y = y + dy;
                    if (X < 0 || Y < 0 || X >= nx || Y >= ny) continue;
                    const size_t k = size_t(Y) * size_t(nx) + size_t(X);
                    if (mask[k] && D[k] > D[q] + 1e-9) {
                        top = false;
                        break;
                    }
                }
            if (top) w.push_back(2 * std::max(0.5, D[q] - 0.5) * c);
        }
        if (w.empty())
            for (size_t q : g) w.push_back(2 * std::max(0.5, D[q] - 0.5) * c);
        std::sort(w.begin(), w.end());
        return w;
    };
    auto centroid = [&](const std::vector<size_t>& g) {
        ON_3dPoint m(0, 0, 0);
        for (size_t q : g) m += P3(q);
        return m / double(std::max<size_t>(1, g.size()));
    };
    // An opening of `mask` by `rad` (cells): what is not within rad of somewhere at least rad from its edge.
    auto tooNarrow = [&](const std::vector<char>& mask, const std::vector<double>& D, double rad) {
        std::vector<char> core(N, 0), narrow(N, 0);
        for (size_t q = 0; q < N; ++q) core[q] = mask[q] && D[q] - 0.5 >= rad;
        const auto toCore = distanceTo(core, nx, ny);
        for (size_t q = 0; q < N; ++q) narrow[q] = mask[q] && toCore[q] > rad + 0.5;
        return narrow;
    };
    const double minArea = 0.36 * 1;  // (0.6 x the limit) squared, in limit units
    // Strokes.
    {
        const double rad = 0.5 * lim.stroke / c;
        const auto thin = tooNarrow(in, dIn, rad);
        for (const auto& g : groups(thin, nx, ny, true)) {
            if (double(g.size()) * c * c < minArea * lim.stroke * lim.stroke) continue;
            const auto w = ridgeWidths(g, dIn, in);
            const double width = w[std::min(w.size() - 1, w.size() / 5)];
            if (width >= lim.stroke) continue;
            ThinSpot s;
            s.what = "stroke", s.at = centroid(g), s.size = width, s.need = lim.stroke, s.letter = letterAt(s.at);
            out.spots.push_back(s);
        }
        // The thinnest stroke anywhere (the low end of the ridge widths).
        std::vector<size_t> all;
        for (size_t q = 0; q < N; ++q)
            if (in[q]) all.push_back(q);
        if (!all.empty()) {
            const auto w = ridgeWidths(all, dIn, in);
            out.thinnest = w[std::min(w.size() - 1, w.size() / 50)];
        }
    }
    // Counters: closed holes.
    std::vector<char> inCounter(N, 0);
    for (const auto& g : groups(outside, nx, ny, false)) {
        bool border = false;
        double most = 0;
        for (size_t q : g) {
            const int x = int(q % size_t(nx)), y = int(q / size_t(nx));
            if (x == 0 || y == 0 || x == nx - 1 || y == ny - 1) border = true;
            most = std::max(most, dOut[q]);
        }
        if (border) continue;
        const double across = 2 * std::max(0.5, most - 0.5) * c;
        if (out.smallestCounter == 0 || across < out.smallestCounter) out.smallestCounter = across;
        if (across < lim.counter) {
            for (size_t q : g) inCounter[q] = 1;
            ThinSpot s;
            s.what = "counter", s.at = centroid(g), s.size = across, s.need = lim.counter, s.letter = letterAt(s.at);
            out.spots.push_back(s);
        }
    }
    // Gaps: narrow channels of the outside (not counters already said).
    {
        const double rad = 0.5 * lim.gap / c;
        auto narrow = tooNarrow(outside, dOut, rad);
        for (size_t q = 0; q < N; ++q)
            if (inCounter[q]) narrow[q] = 0;
        for (const auto& g : groups(narrow, nx, ny, true)) {
            if (double(g.size()) * c * c < minArea * lim.gap * lim.gap) continue;
            // A gap opens to wider space at both ends (a channel between two strokes); a narrowing that opens at one
            // end only is the corner where two strokes meet, which the metal fills as it should.
            {
                std::vector<char> contact(N, 0);
                for (size_t q : g) {
                    const int x = int(q % size_t(nx)), y = int(q / size_t(nx));
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dx = -1; dx <= 1; ++dx) {
                            const int X = x + dx, Y = y + dy;
                            if (X < 0 || Y < 0 || X >= nx || Y >= ny) continue;
                            const size_t k2 = size_t(Y) * size_t(nx) + size_t(X);
                            if (outside[k2] && !narrow[k2]) contact[k2] = 1;
                        }
                }
                if (groups(contact, nx, ny, true).size() < 2) continue;
            }
            const auto w = ridgeWidths(g, dOut, outside);
            const double width = w[std::min(w.size() - 1, w.size() / 5)];
            if (width >= lim.gap) continue;
            if (out.narrowestGap == 0 || width < out.narrowestGap) out.narrowestGap = width;
            ThinSpot s;
            s.what = "gap", s.at = centroid(g), s.size = width, s.need = lim.gap, s.letter = letterAt(s.at);
            out.spots.push_back(s);
        }
    }
    // Pieces.
    {
        auto pieces = groups(in, nx, ny, true);
        pieces.erase(std::remove_if(pieces.begin(), pieces.end(), [&](const auto& g) { return g.size() < 4; }), pieces.end());
        out.pieces = int(pieces.size());
        if (lim.onePiece && pieces.size() > 1) {
            std::sort(pieces.begin(), pieces.end(), [](const auto& a, const auto& b) { return a.size() > b.size(); });
            for (size_t k = 1; k < pieces.size(); ++k) {
                ThinSpot s;
                s.what = "piece", s.at = centroid(pieces[k]), s.size = double(pieces[k].size()) * c * c, s.need = 0, s.letter = letterAt(s.at);
                out.spots.push_back(s);
            }
        }
    }
    // Worst first in each kind.
    std::stable_sort(out.spots.begin(), out.spots.end(), [](const ThinSpot& a, const ThinSpot& b) {
        if (a.what != b.what) return a.what < b.what;
        return a.need - a.size > b.need - b.size;
    });
    return out;
}

std::string checkText(const StrokeCheck& c, const Line* letters, const std::string& u, int most)
{
    std::ostringstream o;
    auto name = [&](int k) {
        if (!letters || k < 0 || size_t(k) >= letters->letterText.size()) return std::string();
        return std::string(" of '") + letters->letterText[size_t(k)] + "'";
    };
    int n = 0;
    for (const auto& s : c.spots) {
        if (n++ >= most) {
            o << " (" << c.spots.size() - size_t(most) << " more)";
            break;
        }
        if (n > 1) o << "; ";
        const std::string where = " at (" + fmt(s.at.x) + ", " + fmt(s.at.y) + ")";
        if (s.what == "piece") o << "a separate piece" << name(s.letter) << where << " (" << fmt(s.size, 3) << " " << u << "2): it is not joined";
        else if (s.what == "stroke") o << "stroke" << name(s.letter) << " " << fmt(s.size) << " " << u << " wide" << where << ", " << fmt(s.need - s.size) << " under " << fmt(s.need);
        else if (s.what == "counter") o << "counter" << name(s.letter) << " " << fmt(s.size) << " " << u << " across" << where << ", " << fmt(s.need - s.size) << " under " << fmt(s.need) << " (it fills in)";
        else o << "gap" << name(s.letter) << " " << fmt(s.size) << " " << u << where << ", " << fmt(s.need - s.size) << " under " << fmt(s.need) << " (it closes up)";
    }
    return o.str();
}

// ---------------------------------------------------------------- name pendant

const std::vector<std::string>& backingNames()
{
    static const std::vector<std::string> n{"Joined", "Bar", "Plate"};
    return n;
}
std::optional<Backing> backingNamed(const std::string& text)
{
    std::string t;
    for (char ch : text) t += char(std::tolower(static_cast<unsigned char>(ch)));
    for (size_t i = 0; i < backingNames().size(); ++i) {
        std::string n;
        for (char ch : backingNames()[i]) n += char(std::tolower(static_cast<unsigned char>(ch)));
        if (!t.empty() && n.rfind(t, 0) == 0) return Backing(i);
    }
    return std::nullopt;
}

namespace {

// The letters (strokes or outlines) as a region over `box` (made larger by `pad`).
Region lettersRegion(const Line& line, const std::vector<const ON_Curve*>& outlines, double pad, double cell, bool joinDots)
{
    ON_BoundingBox box = line.box;
    for (const ON_Curve* c : outlines)
        if (c) box.Union(c->BoundingBox());
    box.m_min -= ON_3dVector(pad, pad, 0), box.m_max += ON_3dVector(pad, pad, 0);
    Region r(box, cell);
    if (!outlines.empty()) {
        r.addLoops(outlines);
        return r;
    }
    for (const auto& s : line.strokes) r.addStroke(s, line.stroke);
    for (const auto& d : line.dots) {
        ON_2dPoint c = d;
        if (joinDots) {
            // Lowered to sit on its stem: a dot that hangs in the air is a loose piece in a pendant.
            double top = -1e300;
            for (const auto& s : line.strokes)
                for (const auto& q : s)
                    if (std::abs(q.x - d.x) < 0.9 * line.stroke && q.y < d.y) top = std::max(top, q.y);
            if (top > -1e299) c.y = top + 1.05 * line.stroke;
        }
        r.addDisc(c, 0.75 * line.stroke);
    }
    return r;
}

double cellFor(double stroke, double least, const ON_BoundingBox& box)
{
    double cell = std::min(stroke, least) / 9;
    if (box.IsValid()) {
        const double area = (box.m_max.x - box.m_min.x + 20 * stroke) * (box.m_max.y - box.m_min.y + 20 * stroke);
        cell = std::max(cell, std::sqrt(area / 6.0e6));
    }
    return cell;
}

std::unique_ptr<ON_Brep> extrudeOutlines(const std::vector<std::unique_ptr<ON_Curve>>& outlines, double z0, double t, double tol, std::string& why)
{
    std::vector<const ON_Curve*> ptrs;
    for (const auto& c : outlines) ptrs.push_back(c.get());
    PlanarSurfaces faces = planarSurfaces(ptrs, ON_3dVector::ZAxis, tol);
    if (faces.breps.empty()) return why = "The outline could not be filled.", nullptr;
    std::unique_ptr<ON_Brep> joined;
    std::vector<std::unique_ptr<ON_Brep>> solids;
    for (auto& f : faces.breps) {
        f->Translate(ON_3dVector(0, 0, z0));
        if (auto s = extrudeBrep(*f, ON_3dVector(0, 0, t), tol)) solids.push_back(std::move(s));
    }
    if (solids.empty()) {
        // Card 58G (item 15): letters in millimetres in a metre model are a few tolerances high.
        ON_BoundingBox box;
        for (const auto* c : ptrs)
            if (c) box.Union(c->BoundingBox());
        why = "The outline could not be made solid.";
        if (box.IsValid()) why += tooSmallForTolerance(std::max(box.m_max.x - box.m_min.x, box.m_max.y - box.m_min.y), tol, "The outline is");
        return nullptr;
    }
    // Usually one face (one piece); more are kept together in one brep (separate pieces, said by the check).
    joined = std::move(solids[0]);
    for (size_t k = 1; k < solids.size(); ++k) joined->Append(*solids[k]);
    return joined;
}

// A plate with letters standing on it, one solid built from its faces (no Boolean): the plate's bottom, its walls, its
// top with the letters' footprints left open, the letters' walls and tops. The letters must lie inside the plate.
std::unique_ptr<ON_Brep> steppedSolid(const std::vector<std::unique_ptr<ON_Curve>>& plate, const std::vector<std::unique_ptr<ON_Curve>>& letters,
                                      double tp, double rise, double tol)
{
    std::vector<std::unique_ptr<ON_Brep>> faces;
    auto planar = [&](const std::vector<const ON_Curve*>& cs, double z) {
        PlanarSurfaces f = planarSurfaces(cs, ON_3dVector::ZAxis, tol);
        if (f.breps.empty() || f.crossing.size() || f.selfCrossing) return false;
        for (auto& b : f.breps) {
            b->Translate(ON_3dVector(0, 0, z));
            faces.push_back(std::move(b));
        }
        return true;
    };
    auto walls = [&](const std::vector<std::unique_ptr<ON_Curve>>& cs, double z0, double h) {
        for (const auto& c : cs) {
            std::unique_ptr<ON_Curve> d(c->DuplicateCurve());
            d->Translate(ON_3dVector(0, 0, z0));
            std::string why;
            auto w = extrudeCurve(*d, ON_3dVector(0, 0, h), false, tol, why);
            if (!w) return false;
            faces.push_back(std::move(w));
        }
        return true;
    };
    std::vector<const ON_Curve*> p, l, both;
    for (const auto& c : plate) p.push_back(c.get()), both.push_back(c.get());
    for (const auto& c : letters) l.push_back(c.get()), both.push_back(c.get());
    if (p.empty() || l.empty()) return nullptr;
    if (!planar(p, 0) || !walls(plate, 0, tp) || !planar(both, tp) || !walls(letters, tp, rise) || !planar(l, tp + rise)) return nullptr;
    std::vector<const ON_Brep*> ptrs;
    for (const auto& f : faces) ptrs.push_back(f.get());
    JoinBrepsResult j = joinBreps(ptrs, tol);
    if (j.breps.size() != 1 || !j.breps.front()->IsSolid()) return nullptr;
    auto out = std::move(j.breps.front());
    if (out->SolidOrientation() < 0) out->Flip();
    return out;
}

}  // namespace

PendantResult namePendant(const std::string& text, const std::vector<const ON_Curve*>& outlines, const PendantSet& s)
{
    PendantResult out;
    const double tol = std::max(s.tol, 1e-9);
    if (outlines.empty()) {
        if (text.empty()) return out.why = "No text.", std::move(out);
        out.line = layText(text, s.font);
        if (out.line.strokes.empty()) return out.why = "None of the characters are in the font" + (out.line.missing.empty() ? std::string() : " (" + out.line.missing + ")") + ".", std::move(out);
    } else {
        for (const ON_Curve* c : outlines)
            if (c) out.line.box.Union(c->BoundingBox());
        out.line.stroke = s.font.stroke > 0 ? s.font.stroke : 0.09 * s.font.height;
    }
    const Line& line = out.line;
    const double stroke = line.stroke;
    const double least = s.limits.stroke;
    const double tLetters = s.thickness > 0 ? s.thickness : 0.8;
    const double margin = s.plateMargin > 0 ? s.plateMargin : std::max(least, 0.8 * stroke);
    const double hole = s.loopHole > 0 ? s.loopHole : std::max(0.8 * least, 1.1 * (s.font.height / 8));
    const double rim = std::max(least, stroke) * 1.05;
    out.loopHole = hole;
    const double pad = margin + hole + 2 * rim + 4 * stroke;
    const double cell = cellFor(stroke, least, line.box);
    const bool plate = s.backing == Backing::Plate;
    Region letters = lettersRegion(line, outlines, pad, cell, !plate);
    if (!letters.ok()) return out.why = "The text is too large for the grid (make it shorter or the strokes thicker).", std::move(out);
    // The extent of what is there (left and right ends, for the bar and loops).
    double xl = 1e300, xr = -1e300, yl = 0, yr = 0;
    for (int j = 0; j < letters.ny(); ++j)
        for (int i = 0; i < letters.nx(); ++i)
            if (letters.inside(i, j)) {
                const ON_2dPoint p = letters.at(i, j);
                if (p.x < xl) xl = p.x, yl = p.y;
                if (p.x > xr) xr = p.x, yr = p.y;
            }
    if (xl > xr) return out.why = "No letters were drawn.", std::move(out);
    // Our own strokes meet at sharp angles where letters join: the pinholes and wedges there are filled as the metal
    // would fill them (outlines given are left as they are, for the check to judge).
    const double fill = 0.35 * std::min(s.limits.gap, s.limits.counter);
    if (outlines.empty()) letters.close(fill);
    Region whole = letters;
    const double barH = s.barHeight > 0 ? s.barHeight : std::max(1.6 * stroke, 1.6 * least);
    if (s.backing == Backing::Bar) {
        const double top = 0.5 * stroke, bottom = top - barH;
        whole.addRoundedRect(ON_2dPoint(xl - 0.3 * stroke, bottom), ON_2dPoint(xr + 0.3 * stroke, top), 0.5 * barH);
        // Where letters sit down on the bar, the small pockets between their feet and the bar fill as cast.
        if (outlines.empty()) whole.close(0.5 * s.limits.counter);
        yl = yr = 0.5 * (top + bottom);
    } else if (plate) {
        whole.grow(margin);
        whole.fillHoles();
        // The loops at the plate's ends, half way up the letters.
        const double mid = 0.5 * (line.box.m_min.y + line.box.m_max.y);
        yl = yr = mid;
    }
    if (s.loops) {
        // The loops beyond the piece's far ends, on their rows; a short bar joins a loop to the edge when the piece
        // leans away from it on that row (slanted letters, a plate's rounded end).
        double xa = 1e300, xb = -1e300;
        for (int j = 0; j < whole.ny(); ++j) {
            double a = 0, b = 0;
            if (whole.rowEnds(whole.at(0, j).y, a, b)) xa = std::min(xa, a), xb = std::max(xb, b);
        }
        const double R = 0.5 * hole + rim;
        out.loops[0] = ON_3dPoint(xa - R + 0.7 * rim, yl, 0);
        out.loops[1] = ON_3dPoint(xb + R - 0.7 * rim, yr, 0);
        for (int e = 0; e < 2; ++e) {
            const ON_3dPoint& p = out.loops[e];
            double a = 0, b = 0;
            if (!whole.rowEnds(p.y, a, b)) continue;
            const double edge = e == 0 ? a : b, sideOut = e == 0 ? -1 : 1;
            const double from = p.x - sideOut * (R - 0.5 * rim);
            if ((edge - from) * sideOut < -0.1 * rim) whole.addStroke({ON_2dPoint(from, p.y), ON_2dPoint(edge - sideOut * stroke, p.y)}, 2 * rim);
        }
        for (const auto& p : out.loops) whole.addRing(ON_2dPoint(p.x, p.y), 0.5 * hole, R);
    }
    // The check: the letters (raised on a plate) or the whole piece.
    CheckLimits lim = s.limits;
    if (plate) lim.onePiece = false;
    Region checked = plate ? letters : whole;
    out.check = checkRegion(checked, lim, outlines.empty() ? &line : nullptr);
    if (plate) {
        // The plate itself must be one piece.
        CheckLimits pl = s.limits;
        pl.stroke = pl.counter = pl.gap = 1e-9;
        const auto pc = checkRegion(whole, pl, nullptr);
        for (const auto& sp : pc.spots)
            if (sp.what == "piece") out.check.spots.push_back(sp);
        out.check.pieces = pc.pieces;
    }
    // Solids.
    std::string why;
    if (plate) {
        // The plate at least as thick as the least wall, the letters standing half the thickness above it.
        const double tp = s.plateThickness > 0 ? s.plateThickness : std::max(0.7 * tLetters, least);
        const double rise = 0.5 * tLetters;
        Region base = whole;
        auto plateOut = base.outlines(tol, 0.2 * stroke);
        auto letterOut = letters.outlines(tol, 0.2 * stroke);
        if (auto one = steppedSolid(plateOut, letterOut, tp, rise, tol)) {
            out.solids.push_back(std::move(one));
        } else {
            // Built from its faces failed (letters crossing the plate's edge): a Boolean of the two.
            auto plateSolid = extrudeOutlines(plateOut, 0, tp, tol, why);
            auto letterSolid = extrudeOutlines(letterOut, 0.5 * tp, 0.5 * tp + rise, tol, why);
            if (plateSolid && letterSolid) {
                BooleanResult u = booleanSolids(*plateSolid, *letterSolid, BooleanOp::Union, std::min(tol, 0.01 * stroke));
                if (u.error.empty() && u.breps.size() == 1) {
                    out.solids.push_back(std::move(u.breps.front()));
                } else {
                    out.solids.push_back(std::move(plateSolid));
                    out.solids.push_back(std::move(letterSolid));
                }
            } else if (plateSolid) {
                out.solids.push_back(std::move(plateSolid));
            }
        }
        for (auto& c : letterOut) out.outlines.push_back(std::move(c));
        for (auto& p : out.loops) p.z = 0.5 * tp;
    } else {
        auto o = whole.outlines(tol, 0.2 * stroke);
        if (auto solid = extrudeOutlines(o, 0, tLetters, tol, why)) out.solids.push_back(std::move(solid));
        out.outlines = std::move(o);
        for (auto& p : out.loops) p.z = 0.5 * tLetters;
    }
    if (out.solids.empty()) return out.why = why.empty() ? "No solid could be made." : why, std::move(out);
    // The box from the vertices and the outline (a flat face's box is its untrimmed plane's, larger than the piece).
    double zTop = 0;
    for (const auto& b : out.solids) {
        for (int v = 0; v < b->m_V.Count(); ++v) out.box.Set(b->m_V[v].point, out.box.IsValid());
        zTop = std::max(zTop, b->BoundingBox().m_max.z);
        out.volume += std::abs(brepVolume(*b).value);
    }
    {
        Region outer = whole.finished();
        for (const auto& c : outer.outlines(tol, 0.5 * stroke)) out.box.Union(c->BoundingBox());
        out.box.m_max.z = std::max(out.box.m_max.z, zTop);
    }
    return out;
}

// ---------------------------------------------------------------- name ring

// The band with its letters: the part that carries them made flat (X round the band, Y across it, Z out from its inside
// face; the letters, centred on X = Y = 0, cut into or standing on its inside, Z = 0, or outside, Z = thickness) from
// its faces, no Boolean, and bent round the y axis (the top at +z; inside letters run the other way round, so they read
// from inside); the rest of the band turned round the axis; the two joined at their open ends. Null when it does not
// close up (a whole circle bent at once does not stay a valid polysurface, so only the part with the letters is bent).
std::unique_ptr<ON_Brep> wrappedBand(const std::vector<std::shared_ptr<const ON_Curve>>& letterLoops, const RingSet& s, double tol)
{
    const double R = 0.5 * s.inner, t = s.thickness, w = s.width;
    const double Rref = s.inside ? R : R + t;  // where the letters keep their size
    ON_BoundingBox box;
    for (const auto& c : letterLoops) box.Union(c->BoundingBox());
    if (!box.IsValid()) return nullptr;
    // The bent part: the letters and a margin each side, at most three quarters round.
    const double margin = std::max(0.5 * w, 2 * (box.m_max.y - box.m_min.y));
    const double L = std::min(box.m_max.x - box.m_min.x + 2 * margin, 1.5 * ON_PI * Rref);
    if (box.m_max.x - box.m_min.x > L - 0.1 * margin) return nullptr;  // the text is too long for the band
    std::vector<std::unique_ptr<ON_Curve>> letters;
    for (const auto& c : letterLoops) {
        std::unique_ptr<ON_Curve> d(c->DuplicateCurve());
        d->Translate(ON_3dVector(-box.Center().x, -box.Center().y, 0));
        letters.push_back(std::move(d));
    }
    std::vector<std::unique_ptr<ON_Brep>> faces;
    auto planarAt = [&](const std::vector<const ON_Curve*>& cs, double z) {
        PlanarSurfaces f = planarSurfaces(cs, ON_3dVector::ZAxis, tol);
        if (f.breps.empty() || !f.crossing.empty() || f.selfCrossing) return false;
        for (auto& b : f.breps) b->Translate(ON_3dVector(0, 0, z)), faces.push_back(std::move(b));
        return true;
    };
    auto quad = [&](const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, const ON_3dPoint& d) {
        ON_Polyline pl;
        pl.Append(a), pl.Append(b), pl.Append(c), pl.Append(d), pl.Append(a);
        ON_PolylineCurve pc(pl);
        PlanarSurfaces f = planarSurfaces({&pc}, ON_CrossProduct(b - a, d - a), tol);
        if (f.breps.empty()) return false;
        faces.push_back(std::move(f.breps.front()));
        return true;
    };
    ON_Polyline rp;
    rp.Append(ON_3dPoint(-0.5 * L, -0.5 * w, 0)), rp.Append(ON_3dPoint(0.5 * L, -0.5 * w, 0)), rp.Append(ON_3dPoint(0.5 * L, 0.5 * w, 0));
    rp.Append(ON_3dPoint(-0.5 * L, 0.5 * w, 0)), rp.Append(rp[0]);
    ON_PolylineCurve rect(rp);
    std::vector<const ON_Curve*> lp, withRect{&rect};
    for (const auto& c : letters) lp.push_back(c.get()), withRect.push_back(c.get());
    const std::vector<const ON_Curve*> rectOnly{&rect};
    const double zf = s.inside ? 0 : t;  // the face the letters are on
    const double dir = s.engrave ? (s.inside ? 1 : -1) : (s.inside ? -1 : 1);
    const double h = s.engrave ? s.depth : s.raise;
    if (!planarAt(s.inside ? withRect : rectOnly, 0) || !planarAt(s.inside ? rectOnly : withRect, t)) return nullptr;
    if (!quad(ON_3dPoint(-0.5 * L, -0.5 * w, 0), ON_3dPoint(0.5 * L, -0.5 * w, 0), ON_3dPoint(0.5 * L, -0.5 * w, t), ON_3dPoint(-0.5 * L, -0.5 * w, t)) ||
        !quad(ON_3dPoint(-0.5 * L, 0.5 * w, 0), ON_3dPoint(0.5 * L, 0.5 * w, 0), ON_3dPoint(0.5 * L, 0.5 * w, t), ON_3dPoint(-0.5 * L, 0.5 * w, t)))
        return nullptr;
    for (const auto& c : letters) {
        std::unique_ptr<ON_Curve> d(c->DuplicateCurve());
        d->Translate(ON_3dVector(0, 0, zf));
        std::string why;
        auto wall = extrudeCurve(*d, ON_3dVector(0, 0, dir * h), false, tol, why);
        if (!wall) return nullptr;
        faces.push_back(std::move(wall));
    }
    if (!planarAt(lp, zf + dir * h)) return nullptr;
    std::vector<const ON_Brep*> ptrs;
    for (const auto& f : faces) ptrs.push_back(f.get());
    JoinBrepsResult j = joinBreps(ptrs, tol);
    if (j.breps.size() != 1) return nullptr;
    // Bent round: X to the angle, Z out.
    const double sgn = s.inside ? -1 : 1;
    const Morph bend = [=](const ON_3dPoint& p) {
        const double th = sgn * p.x / Rref, r = R + p.z;
        return ON_3dPoint(r * std::sin(th), p.y, r * std::cos(th));
    };
    Deformed d = deform(*j.breps.front(), bend, 0.2 * tol);
    std::unique_ptr<ON_Brep> part(ON_Brep::Cast(d.geometry.release()));
    if (!part) return nullptr;
    // The rest: the band's section turned from where the bent part ends, the rest of the way round.
    const double a = 0.5 * L / Rref;
    ON_Polyline sec;
    for (const auto& [r, y] : {std::pair{R, -0.5 * w}, std::pair{R + t, -0.5 * w}, std::pair{R + t, 0.5 * w}, std::pair{R, 0.5 * w}, std::pair{R, -0.5 * w}})
        sec.Append(ON_3dPoint(r * std::sin(a), y, r * std::cos(a)));
    ON_PolylineCurve section(sec);
    std::string why;
    auto rest = revolveCurve(section, ON_Line(ON_3dPoint(0, 0, 0), ON_3dPoint(0, 1, 0)), 2 * ON_PI - 2 * a, tol, why);
    if (!rest) return nullptr;
    JoinBrepsResult all = joinBreps({part.get(), rest.get()}, 10 * tol);
    if (all.breps.size() != 1) return nullptr;
    auto out = std::move(all.breps.front());
    weld(*out, 10 * tol);
    finishSolid(*out);
    if (!out->IsSolid() || !out->IsValid()) return nullptr;
    if (out->SolidOrientation() < 0) out->Flip();
    return out;
}

RingResult nameRing(const std::string& text, const std::vector<const ON_Curve*>& outlines, const RingSet& s)
{
    RingResult out;
    const double tol = std::max(s.tol, 1e-9);
    if (outlines.empty()) {
        if (text.empty()) return out.why = "No text.", std::move(out);
        out.line = layText(text, s.font);
        if (out.line.strokes.empty()) return out.why = "None of the characters are in the font.", std::move(out);
    } else {
        for (const ON_Curve* c : outlines)
            if (c) out.line.box.Union(c->BoundingBox());
        out.line.stroke = s.font.stroke > 0 ? s.font.stroke : 0.09 * s.font.height;
    }
    const Line& line = out.line;
    const double cell = cellFor(line.stroke, s.limits.stroke, line.box);
    Region letters = lettersRegion(line, outlines, 4 * line.stroke, cell, false);
    if (!letters.ok()) return out.why = "The text is too large for the grid.", std::move(out);
    if (outlines.empty()) letters.close(0.35 * std::min(s.limits.gap, s.limits.counter));
    CheckLimits lim = s.limits;
    lim.onePiece = false;
    out.check = checkRegion(letters, lim, outlines.empty() ? &line : nullptr);
    auto flat = letters.outlines(tol, 0.6 * line.stroke);
    if (flat.empty()) return out.why = "No letters were drawn.", std::move(out);
    std::vector<std::shared_ptr<const ON_Curve>> loops;
    for (auto& c : flat) loops.push_back(std::shared_ptr<const ON_Curve>(c.release()));
    // The band: round the y axis, its top at +z.
    const double R = 0.5 * s.inner;
    const ON_Circle inner(ON_Plane(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::ZAxis), R);
    ShankSpec spec;
    spec.profile = ShankProfile::Flat;
    spec.width = s.width, spec.thickness = s.thickness;
    std::string why;
    auto band = ringShank(inner, spec, 1.0, nullptr, nullptr, why);
    if (!band) return out.why = why.empty() ? "The band could not be made." : why, std::move(out);
    // The face to write on: the inside or the outside, the one whose middle is nearest / farthest from the axis.
    int face = -1;
    double best = s.inside ? 1e300 : -1e300;
    for (int fi = 0; fi < band->m_F.Count(); ++fi) {
        const ON_BrepFace& f = band->m_F[fi];
        const ON_3dPoint m = f.PointAt(f.Domain(0).Mid(), f.Domain(1).Mid());
        ON_3dVector n = f.NormalAt(f.Domain(0).Mid(), f.Domain(1).Mid());
        if (f.m_bRev) n = -n;
        const double r = std::hypot(m.x, m.z);
        // Only faces facing along the radius (not the band's edges).
        const ON_3dVector radial = ON_3dVector(m.x, 0, m.z) / std::max(1e-12, r);
        if (std::abs(n * radial) < 0.7) continue;
        if (s.inside ? r < best : r > best) best = r, face = fi;
    }
    if (face < 0) return out.why = "The band has no face to write on.", std::move(out);
    const ON_BrepFace& f = band->m_F[face];
    std::shared_ptr<const ON_Surface> srf(f.DuplicateSurface());
    double u0 = f.Domain(0).Mid(), v0 = f.Domain(1).Mid();
    {
        // The top of the band, on that face.
        const ON_3dPoint top(0, 0, s.inside ? R : R + s.thickness);
        double bestD = 1e300;
        for (int i = 0; i <= 64; ++i)
            for (int j = 0; j <= 8; ++j) {
                const double u = f.Domain(0).ParameterAt(i / 64.0), v = f.Domain(1).ParameterAt(j / 8.0);
                const double dd = f.PointAt(u, v).DistanceTo(top);
                if (dd < bestD) bestD = dd, u0 = u, v0 = v;
            }
    }
    const scaletools::SheetMap map = scaletools::SheetMap::upright(srf, f.m_bRev, u0, v0, ON_3dVector::YAxis, ON_3dVector::ZAxis);
    out.textLength = line.box.IsValid() ? line.box.m_max.x - line.box.m_min.x : 0;
    out.room = ON_PI * (s.inside ? s.inner : s.inner + 2 * s.thickness) * 0.9;
    if (out.textLength > out.room) out.note = "The text (" + fmt(out.textLength) + ") is longer than the band has room for (" + fmt(out.room) + ").";
    const double letterH = line.box.IsValid() ? line.box.m_max.y - line.box.m_min.y : 0;
    if (letterH > s.width - 0.4) out.note += (out.note.empty() ? "" : " ") + std::string("The letters (") + fmt(letterH) + ") are taller than the band leaves room for (" + fmt(s.width - 0.4) + ").";
    // The quick and sure way: the band made flat with its letters cut or raised (faces only, no Boolean), then bent
    // round; the letters as separate solids on the band's own face only when that fails or when not joined.
    if (s.join)
        if (auto w = wrappedBand(loops, s, tol)) {
            out.band = std::move(w);
            return out;
        }
    scaletools::TextOnSettings ts;
    ts.engrave = s.engrave, ts.depth = s.depth, ts.raise = s.raise, ts.tol = std::max(tol, 0.02 * line.stroke);  // wrapped within a fiftieth of a stroke: lighter letters, quicker Booleans
    auto r = scaletools::textOn(loops, map, ts);
    if (r.letters.empty()) return out.why = r.why.empty() ? "No letters could be made." : r.why, std::move(out);
    if (!s.join) {
        out.band = std::move(band);
        out.letters = std::move(r.letters);
        return out;
    }
    // Joined into the band: all the letters in one Boolean (each one alone remeshes the band every time), else one
    // letter piece at a time.
    const BooleanOp op = s.engrave ? BooleanOp::Difference : BooleanOp::Union;
    const double btol = std::min(tol, 0.01 * (s.engrave ? s.depth : s.raise));
    {
        ON_Brep all;
        for (const auto& l : r.letters) all.Append(*l);
        // OCCT's Boolean when the program has it (the app does): much quicker on letters wrapped round a band.
        if (solidBooleaningInstalled()) {
            std::string why;
            auto d = directBoolean(*band, all, s.engrave ? DirectBooleanOp::Difference : DirectBooleanOp::Union, btol, why);
            if (d.size() == 1 && d.front() && d.front()->IsSolid()) {
                out.band = std::move(d.front());
                return out;
            }
        }
        BooleanResult b = booleanSolids(*band, all, op, btol);
        if (b.error.empty() && b.breps.size() == 1 && b.breps.front()->IsSolid()) {
            out.band = std::move(b.breps.front());
            return out;
        }
    }
    std::unique_ptr<ON_Brep> now = std::move(band);
    for (auto& l : r.letters) {
        BooleanResult b = booleanSolids(*now, *l, op, btol);
        if (b.error.empty() && !b.breps.empty()) {
            size_t k = 0;
            double big = 0;
            for (size_t q = 0; q < b.breps.size(); ++q) {
                const double d = b.breps[q]->BoundingBox().Diagonal().Length();
                if (d > big) big = d, k = q;
            }
            now = std::move(b.breps[k]);
        } else {
            out.letters.push_back(std::move(l));
        }
    }
    out.band = std::move(now);
    return out;
}

}  // namespace dn::lettering

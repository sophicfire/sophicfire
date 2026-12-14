// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/DiffGrowth.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/ThroughPoints.h"

namespace dn {

namespace {

constexpr double kPi = 3.14159265358979323846;

double cross(const ON_2dVector& a, const ON_2dVector& b) { return a.x * b.y - a.y * b.x; }
double orient(const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& c) { return cross(b - a, c - a); }
bool onSegment(const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& p)
{
    return std::min(a.x, b.x) <= p.x && p.x <= std::max(a.x, b.x) && std::min(a.y, b.y) <= p.y && p.y <= std::max(a.y, b.y);
}
// Whether two segments meet (crossing, touching or overlapping).
bool segmentsMeet(const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& c, const ON_2dPoint& d)
{
    const double o1 = orient(a, b, c), o2 = orient(a, b, d), o3 = orient(c, d, a), o4 = orient(c, d, b);
    if (((o1 > 0 && o2 < 0) || (o1 < 0 && o2 > 0)) && ((o3 > 0 && o4 < 0) || (o3 < 0 && o4 > 0))) return true;
    if (o1 == 0 && onSegment(a, b, c)) return true;
    if (o2 == 0 && onSegment(a, b, d)) return true;
    if (o3 == 0 && onSegment(c, d, a)) return true;
    if (o4 == 0 && onSegment(c, d, b)) return true;
    return false;
}

ON_2dPoint closestOnSegment(const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& p)
{
    const ON_2dVector ab = b - a;
    const double len2 = ab.x * ab.x + ab.y * ab.y;
    double t = len2 > 0 ? ((p - a).x * ab.x + (p - a).y * ab.y) / len2 : 0;
    t = std::clamp(t, 0.0, 1.0);
    return a + t * ab;
}

// Points in square cells over their bounding box (counting sort: deterministic and quick to rebuild every step).
struct PointGrid {
    double cell = 12, x0 = 0, y0 = 0;
    int nx = 1, ny = 1;
    std::vector<int> start, items;

    void build(const std::vector<ON_2dPoint>& pts, double cellSize)
    {
        double xlo = std::numeric_limits<double>::infinity(), ylo = xlo, xhi = -xlo, yhi = -xlo;
        for (const auto& p : pts) {
            xlo = std::min(xlo, p.x), ylo = std::min(ylo, p.y), xhi = std::max(xhi, p.x), yhi = std::max(yhi, p.y);
        }
        if (pts.empty()) xlo = ylo = xhi = yhi = 0;
        cell = cellSize;
        // At most about four million cells, however far the points spread.
        const double area = (xhi - xlo) * (yhi - ylo) / (cell * cell);
        if (area > 4e6) cell *= std::sqrt(area / 4e6);
        x0 = xlo, y0 = ylo;
        nx = int((xhi - xlo) / cell) + 1, ny = int((yhi - ylo) / cell) + 1;
        start.assign(size_t(nx) * ny + 1, 0);
        for (const auto& p : pts) ++start[index(p.x, p.y) + 1];
        for (size_t k = 1; k < start.size(); ++k) start[k] += start[k - 1];
        items.assign(pts.size(), 0);
        std::vector<int> fill(start.begin(), start.end() - 1);
        for (int i = 0; i < int(pts.size()); ++i) items[fill[index(pts[i].x, pts[i].y)]++] = i;
    }
    int cx(double x) const { return std::clamp(int(std::floor((x - x0) / cell)), 0, nx - 1); }
    int cy(double y) const { return std::clamp(int(std::floor((y - y0) / cell)), 0, ny - 1); }
    size_t index(double x, double y) const { return size_t(cy(y)) * nx + cx(x); }
    template <class F>
    void near(double x, double y, double r, F&& f) const
    {
        const int i0 = cx(x - r), i1 = cx(x + r), j0 = cy(y - r), j1 = cy(y + r);
        for (int j = j0; j <= j1; ++j)
            for (int i = i0; i <= i1; ++i) {
                const size_t c = size_t(j) * nx + i;
                for (int k = start[c]; k < start[c + 1]; ++k) f(items[k]);
            }
    }
};

// Segments in square cells: each in every cell its bounding box touches.
struct SegGrid {
    double cell = 12, x0 = 0, y0 = 0;
    int nx = 1, ny = 1;
    std::vector<int> start, items;

    template <class Seg>
    void build(int count, Seg seg, double cellSize)
    {
        double xlo = std::numeric_limits<double>::infinity(), ylo = xlo, xhi = -xlo, yhi = -xlo;
        for (int s = 0; s < count; ++s) {
            const auto [a, b] = seg(s);
            xlo = std::min({xlo, a.x, b.x}), ylo = std::min({ylo, a.y, b.y});
            xhi = std::max({xhi, a.x, b.x}), yhi = std::max({yhi, a.y, b.y});
        }
        if (count == 0) xlo = ylo = xhi = yhi = 0;
        cell = cellSize;
        const double area = (xhi - xlo) * (yhi - ylo) / (cell * cell);
        if (area > 4e6) cell *= std::sqrt(area / 4e6);
        x0 = xlo, y0 = ylo;
        nx = int((xhi - xlo) / cell) + 1, ny = int((yhi - ylo) / cell) + 1;
        start.assign(size_t(nx) * ny + 1, 0);
        auto each = [&](int s, auto&& f) {
            const auto [a, b] = seg(s);
            const int i0 = cx(std::min(a.x, b.x)), i1 = cx(std::max(a.x, b.x));
            const int j0 = cy(std::min(a.y, b.y)), j1 = cy(std::max(a.y, b.y));
            for (int j = j0; j <= j1; ++j)
                for (int i = i0; i <= i1; ++i) f(size_t(j) * nx + i);
        };
        for (int s = 0; s < count; ++s) each(s, [&](size_t c) { ++start[c + 1]; });
        for (size_t k = 1; k < start.size(); ++k) start[k] += start[k - 1];
        items.assign(size_t(start.back()), 0);
        std::vector<int> fill(start.begin(), start.end() - 1);
        for (int s = 0; s < count; ++s) each(s, [&](size_t c) { items[fill[c]++] = s; });
    }
    int cx(double x) const { return std::clamp(int(std::floor((x - x0) / cell)), 0, nx - 1); }
    int cy(double y) const { return std::clamp(int(std::floor((y - y0) / cell)), 0, ny - 1); }
    // Every segment in the cells the box touches (a segment may come more than once).
    template <class F>
    void near(double xa, double ya, double xb, double yb, F&& f) const
    {
        if (start.empty()) return;
        const int i0 = cx(std::min(xa, xb)), i1 = cx(std::max(xa, xb)), j0 = cy(std::min(ya, yb)), j1 = cy(std::max(ya, yb));
        for (int j = j0; j <= j1; ++j)
            for (int i = i0; i <= i1; ++i) {
                const size_t c = size_t(j) * nx + i;
                for (int k = start[c]; k < start[c + 1]; ++k) f(items[k]);
            }
    }
};

// The segments of a chain that meet a segment they are not next to; calls hit(s, t) for each pair found.
template <class Hit>
void chainCrossings(const std::vector<ON_2dPoint>& pts, bool closed, Hit&& hit)
{
    const int n = int(pts.size());
    const int segs = closed ? n : n - 1;
    if (segs < 2) return;
    auto seg = [&](int s) { return std::make_pair(pts[s], pts[(s + 1) % n]); };
    double longest = 0;
    for (int s = 0; s < segs; ++s) longest = std::max(longest, pts[s].DistanceTo(pts[(s + 1) % n]));
    SegGrid g;
    g.build(segs, seg, std::max(12.0, longest));
    for (int s = 0; s < segs; ++s) {
        const auto [a, b] = seg(s);
        g.near(a.x, a.y, b.x, b.y, [&](int t) {
            if (t <= s) return;
            if (t == s + 1 || (closed && s == 0 && t == segs - 1)) return;  // neighbours share a point
            const auto [c, d] = seg(t);
            if (segmentsMeet(a, b, c, d)) hit(s, t);
        });
    }
}

}  // namespace

bool polylineSelfIntersects(const std::vector<ON_2dPoint>& pts, bool closed)
{
    bool any = false;
    chainCrossings(pts, closed, [&](int, int) { any = true; });
    return any;
}

// ---------------------------------------------------------------------------------------------------------------------
GrowthSim::GrowthSim(std::vector<ON_2dPoint> seed, bool closed, const GrowthParams& params)
    : m_p(params), m_pts(std::move(seed)), m_closed(closed), m_rng(params.seed)
{
    m_vel.assign(m_pts.size(), ON_2dPoint::Origin);
}

void GrowthSim::setParams(const GrowthParams& p)
{
    const bool reseed = p.seed != m_p.seed;
    m_p = p;
    if (reseed) m_rng.seed(p.seed);
}

bool GrowthSim::fixed(int i) const
{
    return !m_closed && m_p.fixEnds && (i == 0 || i == count() - 1);
}

template <class F>
void GrowthSim::wallsNear(double x0, double y0, double x1, double y1, F&& f) const
{
    if (m_walls.empty()) return;
    auto cxw = [&](double x) { return std::clamp(int(std::floor((x - m_wallLo.x) / m_wallCell)), 0, m_wallNx - 1); };
    auto cyw = [&](double y) { return std::clamp(int(std::floor((y - m_wallLo.y) / m_wallCell)), 0, m_wallNy - 1); };
    const int i0 = cxw(std::min(x0, x1)), i1 = cxw(std::max(x0, x1)), j0 = cyw(std::min(y0, y1)), j1 = cyw(std::max(y0, y1));
    for (int j = j0; j <= j1; ++j)
        for (int i = i0; i <= i1; ++i) {
            const size_t c = size_t(j) * m_wallNx + i;
            for (int k = m_wallStart[c]; k < m_wallStart[c + 1]; ++k) f(m_wallItems[k]);
        }
}

void GrowthSim::buildWallGrid()
{
    SegGrid g;
    g.build(int(m_walls.size()), [&](int s) { return std::make_pair(m_walls[s].a, m_walls[s].b); }, 12.0);
    m_wallLo = ON_2dPoint(g.x0, g.y0);
    m_wallCell = g.cell;
    m_wallNx = g.nx, m_wallNy = g.ny;
    m_wallStart = std::move(g.start);
    m_wallItems = std::move(g.items);
}

bool GrowthSim::wallCrossed(const ON_2dPoint& a, const ON_2dPoint& b) const
{
    bool hit = false;
    wallsNear(a.x, a.y, b.x, b.y, [&](int w) {
        if (!hit && segmentsMeet(a, b, m_walls[w].a, m_walls[w].b)) hit = true;
    });
    return hit;
}

bool GrowthSim::insideBoundary(const ON_2dPoint& p) const
{
    if (m_boundary.empty()) return true;
    bool in = false;
    for (const auto& loop : m_boundary)
        for (size_t i = 0, j = loop.size() - 1; i < loop.size(); j = i++) {
            const ON_2dPoint &a = loop[i], &b = loop[j];
            if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) in = !in;
        }
    return in;
}

bool GrowthSim::setWalls(const std::vector<std::vector<ON_2dPoint>>& boundary,
                         const std::vector<std::pair<std::vector<ON_2dPoint>, bool>>& obstacles)
{
    auto oldWalls = m_walls;
    auto oldBoundary = m_boundary;
    m_walls.clear();
    m_boundary.clear();
    for (const auto& loop : boundary) {
        if (loop.size() < 3) continue;
        m_boundary.push_back(loop);
        for (size_t i = 0; i < loop.size(); ++i) m_walls.push_back({loop[i], loop[(i + 1) % loop.size()]});
    }
    for (const auto& [chain, closed] : obstacles) {
        if (chain.size() < 2) continue;
        const size_t segs = closed ? chain.size() : chain.size() - 1;
        for (size_t i = 0; i < segs; ++i) m_walls.push_back({chain[i], chain[(i + 1) % chain.size()]});
    }
    buildWallGrid();
    bool ok = true;
    const int n = count();
    for (int i = 0; ok && i < n; ++i) ok = insideBoundary(m_pts[i]);
    const int segs = m_closed ? n : n - 1;
    for (int s = 0; ok && s < segs; ++s) ok = !wallCrossed(m_pts[s], m_pts[(s + 1) % n]);
    if (!ok) {
        m_walls = std::move(oldWalls);
        m_boundary = std::move(oldBoundary);
        buildWallGrid();
    }
    return ok;
}

void GrowthSim::setDisturb(bool on, const ON_2dPoint& at, DisturbMode mode, double radius, double strength)
{
    m_disturbOn = on;
    m_disturbAt = at;
    m_disturbMode = mode;
    m_disturbRadius = radius;
    m_disturbStrength = strength;
}

void GrowthSim::applyDisturbance()
{
    const double r = m_disturbRadius, r2 = r * r;
    // At most 0.4 of InsertDistance a step: a point never jumps over the segment next to it.
    const double maxDisp = m_p.insertDistance * 0.4;
    for (int i = 0; i < count(); ++i) {
        if (fixed(i)) continue;
        const double dx = m_pts[i].x - m_disturbAt.x, dy = m_pts[i].y - m_disturbAt.y;
        const double d2 = dx * dx + dy * dy;
        if (d2 > r2 || d2 < 1e-4) continue;
        const double d = std::sqrt(d2);
        const double t = 1.0 - d / r;
        const double mag = m_disturbStrength * 0.15 * t * t * t;
        double mx = 0, my = 0;
        switch (m_disturbMode) {
        case DisturbMode::Push: mx = dx / d * mag, my = dy / d * mag; break;
        case DisturbMode::Pull: mx = -dx / d * mag * 0.6, my = -dy / d * mag * 0.6; break;
        case DisturbMode::Pinch: mx = -dy / d * mag * 0.8, my = dx / d * mag * 0.8; break;
        }
        const double md = std::hypot(mx, my);
        if (md > maxDisp) mx *= maxDisp / md, my *= maxDisp / md;
        m_pts[i].x += mx, m_pts[i].y += my;
        m_vel[i].x += mx * 1.5, m_vel[i].y += my * 1.5;
    }
}

void GrowthSim::physicsStep()
{
    const int n = count();
    if (n < (m_closed ? 3 : 2)) return;
    const std::vector<ON_2dPoint> prev = m_pts;
    if (m_disturbOn) applyDisturbance();

    PointGrid grid;
    grid.build(m_pts, 12.0);
    std::vector<double> fx(n, 0.0), fy(n, 0.0);
    const double repR = m_p.repulsionRadius, repR2 = repR * repR;
    const double wallR = m_p.insertDistance * 2;
    for (int i = 0; i < n; ++i) {
        if (fixed(i)) continue;
        const double px = m_pts[i].x, py = m_pts[i].y;
        // Repulsion from every point near.
        grid.near(px, py, repR, [&](int j) {
            if (j == i) return;
            const double dx = px - m_pts[j].x, dy = py - m_pts[j].y;
            const double d2 = dx * dx + dy * dy;
            if (d2 < 1e-4 || d2 > repR2) return;
            const double d = std::sqrt(d2);
            const double mag = m_p.repulsion * (1.0 - d / repR) / d;
            fx[i] += dx * mag, fy[i] += dy * mag;
        });
        // And from the walls, within twice InsertDistance.
        wallsNear(px - wallR, py - wallR, px + wallR, py + wallR, [&](int w) {
            const ON_2dPoint q = closestOnSegment(m_walls[w].a, m_walls[w].b, m_pts[i]);
            const double dx = px - q.x, dy = py - q.y;
            const double d = std::hypot(dx, dy);
            if (d < 1e-6 || d > wallR) return;
            const double mag = m_p.repulsion * (1.0 - d / wallR) / d;
            fx[i] += dx * mag, fy[i] += dy * mag;
        });
        // Pull towards the neighbours (a spring of rest length 0, stiffness attraction / InsertDistance).
        const bool hasPrev = m_closed || i > 0, hasNext = m_closed || i < n - 1;
        const int prev = (i - 1 + n) % n, next = (i + 1) % n;
        for (int k = 0; k < 2; ++k) {
            if (!(k == 0 ? hasPrev : hasNext)) continue;
            const int ni = k == 0 ? prev : next;
            const double dx = m_pts[ni].x - px, dy = m_pts[ni].y - py;
            if (std::hypot(dx, dy) < 1e-4) continue;
            const double mag = m_p.attraction / m_p.insertDistance;
            fx[i] += dx * mag, fy[i] += dy * mag;
        }
        // Towards the middle of the two neighbours.
        if (hasPrev && hasNext) {
            const double mx = (m_pts[prev].x + m_pts[next].x) * 0.5, my = (m_pts[prev].y + m_pts[next].y) * 0.5;
            fx[i] += (mx - px) * m_p.alignment, fy[i] += (my - py) * m_p.alignment;
        }
    }
    double fastest = 0;
    for (int i = 0; i < n; ++i) {
        if (fixed(i)) {
            m_vel[i] = ON_2dPoint::Origin;
            continue;
        }
        double vx = (m_vel[i].x + fx[i]) * m_p.damping, vy = (m_vel[i].y + fy[i]) * m_p.damping;
        const double spd = std::hypot(vx, vy);
        if (spd > m_p.maxVelocity) vx *= m_p.maxVelocity / spd, vy *= m_p.maxVelocity / spd;
        fastest = std::max(fastest, std::min(spd, m_p.maxVelocity));
        m_vel[i] = ON_2dPoint(vx, vy);
        m_pts[i].x += vx, m_pts[i].y += vy;
    }
    m_lastSpeed = fastest;
    resolveCrossings(prev);
}

void GrowthSim::separateOverlaps()
{
    const int n = count();
    if (n < 6) return;
    const double minSep = m_p.insertDistance * 0.8, minSep2 = minSep * minSep;
    PointGrid grid;
    grid.build(m_pts, 12.0);
    auto near = [&](int a, int b) {
        int d = std::abs(a - b);
        if (m_closed) d = std::min(d, n - d);
        return d <= 2;
    };
    for (int i = 0; i < n; ++i) {
        const double px = m_pts[i].x, py = m_pts[i].y;
        grid.near(px, py, minSep, [&](int j) {
            if (j == i || near(i, j)) return;
            const double dx = px - m_pts[j].x, dy = py - m_pts[j].y;
            const double d2 = dx * dx + dy * dy;
            if (d2 < 1e-4 || d2 >= minSep2) return;
            const double d = std::sqrt(d2);
            const double push = (minSep - d) * 0.5 * 0.3;
            if (!fixed(i)) m_pts[i].x += dx / d * push, m_pts[i].y += dy / d * push;
            if (!fixed(j)) m_pts[j].x -= dx / d * push, m_pts[j].y -= dy / d * push;
            m_vel[i].x *= 0.8, m_vel[i].y *= 0.8, m_vel[j].x *= 0.8, m_vel[j].y *= 0.8;
        });
    }
}

void GrowthSim::resolveCrossings(const std::vector<ON_2dPoint>& prev)
{
    const int n = count();
    for (int pass = 0; pass < 64; ++pass) {
        std::vector<char> bad(size_t(n), 0);
        bool any = false;
        auto mark = [&](int s) {
            bad[size_t(s)] = 1, bad[size_t((s + 1) % n)] = 1;
            any = true;
        };
        chainCrossings(m_pts, m_closed, [&](int s, int t) { mark(s), mark(t); });
        if (!m_walls.empty()) {
            const int segs = m_closed ? n : n - 1;
            for (int s = 0; s < segs; ++s)
                if (wallCrossed(m_pts[s], m_pts[(s + 1) % n])) mark(s);
            for (int i = 0; i < n; ++i)
                if (m_pts[i] != prev[i] && wallCrossed(prev[i], m_pts[i])) bad[size_t(i)] = 1, any = true;
        }
        if (!any) return;
        bool changed = false;
        for (int i = 0; i < n; ++i)
            if (bad[size_t(i)] && m_pts[i] != prev[i]) {
                m_pts[i] = prev[i];
                m_vel[i] = ON_2dPoint::Origin;
                ++m_reverted;
                changed = true;
            }
        if (!changed) return;  // it crossed before this step too (cannot happen from a clean start)
    }
    m_pts = prev;  // still crossing: the whole step taken back
    for (auto& v : m_vel) v = ON_2dPoint::Origin;
}

void GrowthSim::grow()
{
    const int n = count();
    if (n >= m_p.maxPoints) return;
    std::vector<ON_2dPoint> np, nv, prev;
    np.reserve(size_t(n) * 2), nv.reserve(size_t(n) * 2), prev.reserve(size_t(n) * 2);
    const int segs = m_closed ? n : n - 1;
    int total = n;  // the new line's size so far (every old point and the points put in)
    for (int i = 0; i < n; ++i) {
        np.push_back(m_pts[i]), nv.push_back(m_vel[i]), prev.push_back(m_pts[i]);
        if (i >= segs) continue;
        const int ni = (i + 1) % n;
        if (m_pts[i].DistanceTo(m_pts[ni]) > m_p.insertDistance && total < m_p.maxPoints) {
            ++total;
            const ON_2dPoint mid = 0.5 * (m_pts[i] + m_pts[ni]);
            // The jitter: two numbers from the fixed seed, each within +-0.1.
            const double jx = (double(m_rng()) / 4294967296.0 - 0.5) * 0.2;
            const double jy = (double(m_rng()) / 4294967296.0 - 0.5) * 0.2;
            np.push_back(ON_2dPoint(mid.x + jx, mid.y + jy)), nv.push_back(ON_2dPoint::Origin), prev.push_back(mid);
        }
    }
    if (np.size() == size_t(n)) return;
    m_pts = std::move(np), m_vel = std::move(nv);
    ++m_gen;
    resolveCrossings(prev);  // a jittered point that would cross something stays exactly in the middle
}

void GrowthSim::frame()
{
    for (int s = 0; s < std::max(1, m_p.stepsPerFrame); ++s) physicsStep();
    if (m_disturbOn) {
        const std::vector<ON_2dPoint> prev = m_pts;
        separateOverlaps();
        separateOverlaps();
        resolveCrossings(prev);
    }
    if (!growthDone() && m_frame % std::max(1, m_p.growEvery) == 0) grow();
    ++m_frame;
}

// ---------------------------------------------------------------------------------------------------------------------
namespace {

// Solves the cyclic system (x[i-1] + 4 x[i] + x[i+1]) / 6 = d[i] (Sherman-Morrison on the tridiagonal part).
std::vector<double> cyclicSolve(const std::vector<double>& d)
{
    const int n = int(d.size());
    const double a = 1.0 / 6, b = 4.0 / 6, c = 1.0 / 6;
    const double gamma = -b;
    std::vector<double> diag(n, b);
    diag[0] = b - gamma;
    diag[n - 1] = b - a * c / gamma;
    auto tri = [&](std::vector<double> r) {
        std::vector<double> cp(n), x(n);
        cp[0] = c / diag[0];
        r[0] = r[0] / diag[0];
        for (int i = 1; i < n; ++i) {
            const double m = diag[i] - a * cp[i - 1];
            cp[i] = c / m;
            r[i] = (r[i] - a * r[i - 1]) / m;
        }
        x[n - 1] = r[n - 1];
        for (int i = n - 2; i >= 0; --i) x[i] = r[i] - cp[i] * x[i + 1];
        return x;
    };
    std::vector<double> x = tri(d);
    std::vector<double> u(n, 0.0);
    u[0] = gamma, u[n - 1] = c;
    const std::vector<double> z = tri(u);
    const double fact = (x[0] + a * x[n - 1] / gamma) / (1.0 + z[0] + a * z[n - 1] / gamma);
    for (int i = 0; i < n; ++i) x[i] -= fact * z[i];
    return x;
}

// The B-spline basis functions of degree p that are not zero at u, in the knot span `span` (full knot vector U).
void basisFuns(int span, double u, int p, const std::vector<double>& U, double* N)
{
    double left[4], right[4];
    N[0] = 1.0;
    for (int j = 1; j <= p; ++j) {
        left[j] = u - U[size_t(span + 1 - j)];
        right[j] = U[size_t(span + j)] - u;
        double saved = 0.0;
        for (int r = 0; r < j; ++r) {
            const double temp = N[r] / (right[r + 1] + left[j - r]);
            N[r] = saved + right[r + 1] * temp;
            saved = left[j - r] * temp;
        }
        N[j] = saved;
    }
}

}  // namespace

std::unique_ptr<ON_NurbsCurve> uniformInterpolation(const std::vector<ON_3dPoint>& pts, bool closed)
{
    const int n = int(pts.size());
    if (closed) {
        if (n < 3) return nullptr;
        // Periodic cubic, knots 1 apart: the curve at t = k is (P[k] + 4 P[k+1] + P[k+2]) / 6 in openNURBS' layout, so
        // solving the cyclic system for C and putting C[k] at control point k + 1 makes it pass Q[k] at t = k.
        std::vector<ON_3dPoint> C(static_cast<size_t>(n));
        for (int dim = 0; dim < 3; ++dim) {
            std::vector<double> d(static_cast<size_t>(n));
            for (int i = 0; i < n; ++i) d[size_t(i)] = pts[size_t(i)][dim];
            const auto x = cyclicSolve(d);
            for (int i = 0; i < n; ++i) C[size_t(i)][dim] = x[size_t(i)];
        }
        auto c = std::make_unique<ON_NurbsCurve>(3, false, 4, n + 3);
        for (int i = 0; i < n + 3; ++i) c->SetCV(i, C[size_t((i - 1 + n) % n)]);
        for (int i = 0; i < c->KnotCount(); ++i) c->SetKnot(i, double(i - 2));
        return c;
    }
    if (n < 2) return nullptr;
    // Open: global interpolation (parameters k / (n - 1), knots by averaging them), degree 3 (less with few points).
    const int p = std::min(3, n - 1);
    std::vector<double> u(static_cast<size_t>(n));
    for (int k = 0; k < n; ++k) u[size_t(k)] = double(k) / (n - 1);
    std::vector<double> U(size_t(n + p + 1), 0.0);
    for (int k = n; k <= n + p; ++k) U[size_t(k)] = 1.0;
    for (int j = 1; j <= n - 1 - p; ++j) {
        double s = 0;
        for (int i = j; i < j + p; ++i) s += u[size_t(i)];
        U[size_t(j + p)] = s / p;
    }
    // A banded system (half width p): row k has the basis functions at u[k]. Gaussian elimination without pivoting is
    // safe for B-spline collocation (the matrix is totally positive).
    const int w = 2 * p + 1;
    std::vector<double> A(size_t(n) * w, 0.0);
    auto at = [&](int r, int col) -> double& { return A[size_t(r) * w + size_t(col - r + p)]; };
    for (int k = 0; k < n; ++k) {
        int span = p;
        if (k == n - 1) span = n - 1;
        else
            while (span < n - 1 && u[size_t(k)] >= U[size_t(span + 1)]) ++span;
        double N[4] = {0, 0, 0, 0};
        basisFuns(span, u[size_t(k)], p, U, N);
        for (int j = 0; j <= p; ++j) {
            const int col = span - p + j;
            if (std::abs(col - k) <= p) at(k, col) = N[j];
        }
    }
    std::vector<std::array<double, 3>> rhs(static_cast<size_t>(n));
    for (int k = 0; k < n; ++k) rhs[size_t(k)] = {pts[size_t(k)].x, pts[size_t(k)].y, pts[size_t(k)].z};
    for (int k = 0; k < n; ++k) {
        const double piv = at(k, k);
        if (std::abs(piv) < 1e-14) return nullptr;
        for (int r = k + 1; r <= std::min(n - 1, k + p); ++r) {
            const double f = at(r, k) / piv;
            if (f == 0) continue;
            for (int col = k; col <= std::min(n - 1, k + p); ++col) at(r, col) -= f * at(k, col);
            for (int d = 0; d < 3; ++d) rhs[size_t(r)][d] -= f * rhs[size_t(k)][d];
        }
    }
    std::vector<ON_3dPoint> P(static_cast<size_t>(n));
    for (int k = n - 1; k >= 0; --k) {
        std::array<double, 3> v = rhs[size_t(k)];
        for (int col = k + 1; col <= std::min(n - 1, k + p); ++col)
            for (int d = 0; d < 3; ++d) v[d] -= at(k, col) * P[size_t(col)][d];
        P[size_t(k)] = ON_3dPoint(v[0] / at(k, k), v[1] / at(k, k), v[2] / at(k, k));
    }
    auto c = std::make_unique<ON_NurbsCurve>(3, false, p + 1, n);
    for (int i = 0; i < n; ++i) c->SetCV(i, P[size_t(i)]);
    for (int i = 0; i < c->KnotCount(); ++i) c->SetKnot(i, U[size_t(i + 1)]);
    return c;
}

std::unique_ptr<ON_NurbsCurve> curveNearPolyline(const std::vector<ON_3dPoint>& input, bool closed, double tol, int* added)
{
    std::vector<ON_3dPoint> pts = input;
    if (added) *added = 0;
    std::unique_ptr<ON_NurbsCurve> c;
    for (int round = 0; round <= 8; ++round) {
        c = curveThroughPoints(pts, 3, closed);
        if (!c) return nullptr;
        const int n = int(pts.size()), segs = closed ? n : n - 1;
        // InterpCrv puts a knot at every point: span k runs from point k to point k + 1.
        std::vector<double> knots(size_t(c->SpanCount() + 1));
        c->GetSpanVector(knots.data());
        if (int(knots.size()) - 1 != segs) return c;  // not as expected: keep what it made
        std::vector<char> stray(size_t(segs), 0);
        bool any = false;
        for (int k = 0; k < segs; ++k) {
            const ON_Line seg(pts[size_t(k)], pts[size_t((k + 1) % n)]);
            for (int j = 1; j < 8 && !stray[size_t(k)]; ++j) {
                const ON_3dPoint q = c->PointAt(knots[size_t(k)] + (knots[size_t(k + 1)] - knots[size_t(k)]) * j / 8);
                double t = 0;
                seg.ClosestPointTo(q, &t);
                if (q.DistanceTo(seg.PointAt(std::clamp(t, 0.0, 1.0))) > tol) stray[size_t(k)] = 1, any = true;
            }
        }
        if (!any || round == 8) return c;
        std::vector<ON_3dPoint> more;
        for (int k = 0; k < n; ++k) {
            more.push_back(pts[size_t(k)]);
            if (k < segs && stray[size_t(k)]) {
                more.push_back(0.5 * (pts[size_t(k)] + pts[size_t((k + 1) % n)]));
                if (added) ++*added;
            }
        }
        pts = std::move(more);
    }
    return c;
}

// ---------------------------------------------------------------------------------------------------------------------
bool growthPlane(const ON_Curve& c, const ON_Plane& cplane, double tol, ON_Plane& out)
{
    const ON_3dPoint start = c.PointAtStart();
    if (c.IsLinear(tol)) {
        ON_3dVector x = c.PointAtEnd() - start;
        if (!x.Unitize()) return false;
        ON_3dVector z = cplane.zaxis - (cplane.zaxis * x) * x;
        if (!z.Unitize()) {
            z = cplane.yaxis - (cplane.yaxis * x) * x;
            if (!z.Unitize()) return false;
        }
        if (std::abs(z * cplane.zaxis) > 1 - 1e-12) {
            out = cplane;
            out.origin = cplane.origin + ((start - cplane.origin) * cplane.zaxis) * cplane.zaxis;
            out.UpdateEquation();
            return true;
        }
        // Upright to the construction plane as far as it can be: its normal lies in the construction plane.
        const ON_3dVector n = ON_CrossProduct(x, z);
        out = ON_Plane(start, n);
        return out.IsValid();
    }
    ON_Plane pl;
    if (!c.IsPlanar(&pl, tol)) return false;
    if (pl.zaxis * cplane.zaxis < 0) pl.Flip();
    if (std::abs(pl.zaxis * cplane.zaxis) > 1 - 1e-9) {
        out = cplane;
        out.origin = cplane.origin + ((start - cplane.origin) * cplane.zaxis) * cplane.zaxis;
        out.UpdateEquation();
        return true;
    }
    out = pl;
    return true;
}

std::vector<ON_2dPoint> planarSamples(const ON_Curve& c, const ON_Plane& plane, double spacing, bool exact)
{
    std::vector<ON_3dPoint> pts;
    bool closed = c.IsClosed();
    if (!(exact && polylineVertices(c, pts, closed))) {
        pts.clear();
        const double len = arcLength(c, c.Domain()[0], c.Domain()[1]);
        if (!(len > 0)) return {};
        const int segs = std::clamp(int(std::lround(len / std::max(spacing, 1e-9))), closed ? 3 : 1, 200000);
        std::vector<double> lengths;
        for (int i = 0; i < (closed ? segs : segs + 1); ++i) lengths.push_back(len * i / segs);
        for (double t : parametersAtLengths(c, lengths)) pts.push_back(c.PointAt(t));
    }
    std::vector<ON_2dPoint> out;
    for (const auto& p : pts) {
        double u = 0, v = 0;
        plane.ClosestPointTo(p, &u, &v);
        const ON_2dPoint q(u, v);
        if (out.empty() || out.back().DistanceTo(q) > 1e-9) out.push_back(q);
    }
    if (closed && out.size() > 1 && out.back().DistanceTo(out.front()) <= 1e-9) out.pop_back();
    return out;
}

bool ribbonSamples(const ON_Curve& c, double spacing, std::vector<ON_3dPoint>& pts, bool& closed)
{
    pts.clear();
    if (polylineVertices(c, pts, closed) && pts.size() >= 2) {
        // Points in a row at one place make no direction: drop them.
        std::vector<ON_3dPoint> clean;
        for (const auto& p : pts)
            if (clean.empty() || clean.back().DistanceTo(p) > ON_ZERO_TOLERANCE) clean.push_back(p);
        if (closed && clean.size() > 1 && clean.back().DistanceTo(clean.front()) <= ON_ZERO_TOLERANCE) clean.pop_back();
        // Every segment cut into pieces no longer than `spacing`, so the shorter wave has points enough to show.
        pts.clear();
        const size_t n = clean.size(), segs = closed ? n : n - 1;
        for (size_t i = 0; i < n; ++i) {
            pts.push_back(clean[i]);
            if (i >= segs || !(spacing > 0)) continue;
            const ON_3dPoint a = clean[i], b = clean[(i + 1) % n];
            const int pieces = std::min(1000, int(std::ceil(a.DistanceTo(b) / spacing)));
            for (int k = 1; k < pieces; ++k) pts.push_back(a + (b - a) * (double(k) / pieces));
        }
        return pts.size() >= (closed ? 3u : 2u);
    }
    closed = c.IsClosed();
    const double len = arcLength(c, c.Domain()[0], c.Domain()[1]);
    if (!(len > 0) || !(spacing > 0)) return false;
    const int segs = std::clamp(int(std::ceil(len / spacing)), 8, 20000);
    std::vector<double> lengths;
    for (int i = 0; i < (closed ? segs : segs + 1); ++i) lengths.push_back(len * i / segs);
    for (double t : parametersAtLengths(c, lengths)) pts.push_back(c.PointAt(t));
    return pts.size() >= (closed ? 3u : 2u);
}

RibbonResult growthRibbon(const std::vector<ON_3dPoint>& pts3, bool closed, const ON_Plane& plane, const RibbonParams& rp)
{
    RibbonResult r;
    const int n = int(pts3.size());
    if (n < (closed ? 3 : 2)) {
        r.why = "The curve has too few points.";
        return r;
    }
    std::vector<ON_2dPoint> p(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        double u = 0, v = 0;
        plane.ClosestPointTo(pts3[size_t(i)], &u, &v);
        p[size_t(i)] = ON_2dPoint(u, v);
    }
    auto idx = [&](int i) { return closed ? (i % n + n) % n : std::clamp(i, 0, n - 1); };
    // Length along the curve; normals (left of the way it runs) and curvature measured over about 6 units of it (the
    // user's tool measured over two segments 5 apart; the points here may be much closer than that): the chords from
    // the point to the points about 3 back and 3 on, their turn over their length.
    std::vector<double> s(size_t(n), 0.0), k(size_t(n), 0.0);
    std::vector<ON_2dVector> nrm(static_cast<size_t>(n));
    for (int i = 1; i < n; ++i) s[size_t(i)] = s[size_t(i - 1)] + p[size_t(i)].DistanceTo(p[size_t(i - 1)]);
    const double total = closed ? s[size_t(n - 1)] + p[size_t(n - 1)].DistanceTo(p[0]) : s[size_t(n - 1)];
    auto along = [&](int i, int j) {  // the length from point i to point j (j may run past either end when closed)
        double d = s[size_t(idx(j))] - s[size_t(idx(i))];
        if (closed) {
            if (j > i && d < 0) d += total;
            if (j < i && d > 0) d -= total;
        }
        return d;
    };
    const double half = 3.0;
    for (int i = 0; i < n; ++i) {
        int back = i - 1, on = i + 1;
        while (back > i - n / 2 && (closed || back > 0) && -along(i, back) < half) --back;
        while (on < i + n / 2 && (closed || on < n - 1) && along(i, on) < half) ++on;
        const ON_2dPoint pb = p[size_t(idx(back))], po = p[size_t(idx(on))];
        ON_2dVector t = po - pb;
        const double tl = t.Length();
        nrm[size_t(i)] = tl > 1e-12 ? ON_2dVector(-t.y / tl, t.x / tl) : ON_2dVector(0, 1);
        if (!closed && (i == 0 || i == n - 1)) continue;
        const ON_2dVector t1 = p[size_t(i)] - pb, t2 = po - p[size_t(i)];
        const double l1 = t1.Length(), l2 = t2.Length();
        if (l1 > 1e-9 && l2 > 1e-9) {
            const double turn = std::atan2(std::abs(cross(t1, t2)), t1.x * t2.x + t1.y * t2.y);
            k[size_t(i)] = 2 * turn / (l1 + l2);
        }
    }
    std::vector<double> ks(size_t(n), 0.0);
    for (int i = 0; i < n; ++i) {
        double sum = 0;
        int cnt = 0;
        for (int j = -3; j <= 3; ++j) {
            const int q = i + j;
            if (!closed && (q < 0 || q >= n)) continue;
            sum += k[size_t(idx(q))], ++cnt;
        }
        ks[size_t(i)] = sum / cnt;
    }
    // The offset along the normal: two sine waves of the length along the curve, bigger where it is flat (up to 2.5
    // times; the user's tool measures "tight" by the turn between segments 5 apart: 0.3 rad there, 0.06 per unit here),
    // smaller where it bends (0.4 times), and never more than 60% of the radius of curvature.
    std::vector<double> off(static_cast<size_t>(n)), g(size_t(n), 1.0);
    for (int i = 0; i < n; ++i) {
        const double kk = ks[size_t(i)];
        const double kNorm = std::min(kk / 0.06, 1.0);
        const double scale = 2.5 - kNorm * 2.1;
        const double w1 = rp.wavelength > 1e-9 ? std::sin(s[size_t(i)] / rp.wavelength * 2 * kPi) : 0.0;
        const double w2 = rp.wavelength2 > 1e-9 ? std::sin(s[size_t(i)] / rp.wavelength2 * 2 * kPi + 1.7) : 0.0;
        const double o = rp.baseOffset + w1 * rp.waveAmplitude * scale + w2 * rp.wave2Amplitude * scale;
        off[size_t(i)] = o;
        if (kk > 1e-9 && std::abs(o) > 0.6 / kk) g[size_t(i)] = 0.6 / kk / std::abs(o);
    }
    // Where the cap cuts the wave, the cut eased out to both sides (8 passes, never letting a point past its own cap),
    // so the top edge has no kink there; the waves themselves are not smoothed away.
    for (int sp = 0; sp < 8; ++sp) {
        std::vector<double> t(g);
        for (int i = 0; i < n; ++i) {
            if (!closed && (i == 0 || i == n - 1)) continue;
            t[size_t(i)] = std::min(g[size_t(i)], g[size_t(i)] * 0.5 + (g[size_t(idx(i - 1))] + g[size_t(idx(i + 1))]) * 0.25);
        }
        g = std::move(t);
    }
    for (int i = 0; i < n; ++i) off[size_t(i)] *= g[size_t(i)];
    // The top edge: the offsets lightly smoothed (2 passes, half itself and a quarter each neighbour; an open curve's
    // ends stay), then made smaller where it still crosses itself, until it does not.
    std::vector<double> f(size_t(n), 1.0);
    std::vector<ON_2dPoint> top(static_cast<size_t>(n));
    for (int pass = 0;; ++pass) {
        std::vector<ON_2dVector> d(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i) d[size_t(i)] = nrm[size_t(i)] * (off[size_t(i)] * f[size_t(i)]);
        for (int sp = 0; sp < 2; ++sp) {
            std::vector<ON_2dVector> t(d);
            for (int i = 0; i < n; ++i) {
                if (!closed && (i == 0 || i == n - 1)) continue;
                t[size_t(i)] = d[size_t(i)] * 0.5 + (d[size_t(idx(i - 1))] + d[size_t(idx(i + 1))]) * 0.25;
            }
            d = std::move(t);
        }
        for (int i = 0; i < n; ++i) top[size_t(i)] = p[size_t(i)] + d[size_t(i)];
        std::vector<char> hit(size_t(n), 0);
        bool any = false;
        chainCrossings(top, closed, [&](int a, int b) {
            for (int q : {a, b})
                for (int j = -3; j <= 4; ++j) hit[size_t(idx(q + j))] = 1;
            any = true;
        });
        if (!any) {
            // The smooth curve through the points may still cross where they come close: 4 points on every span of it.
            std::vector<ON_3dPoint> flat3;
            for (const auto& q : top) flat3.push_back(ON_3dPoint(q.x, q.y, 0));
            const auto curve = uniformInterpolation(flat3, closed);
            if (!curve) break;
            const ON_Interval dom = curve->Domain();
            const int spans = closed ? n : n - 1;
            std::vector<ON_2dPoint> fine;
            for (int k = 0; k < spans * 4 + (closed ? 0 : 1); ++k) {
                const ON_3dPoint q = curve->PointAt(dom.ParameterAt(double(k) / (spans * 4)));
                fine.push_back(ON_2dPoint(q.x, q.y));
            }
            chainCrossings(fine, closed, [&](int a, int b) {
                for (int q : {a / 4, b / 4})
                    for (int j = -3; j <= 4; ++j) hit[size_t(idx(q + j))] = 1;
                any = true;
            });
            if (!any) break;
        }
        ++r.repairs;
        const bool last = pass >= 60;
        for (int i = 0; i < n; ++i)
            if (hit[size_t(i)]) f[size_t(i)] = last ? 0.0 : f[size_t(i)] * 0.6;
        if (pass > 64) break;  // offsets of 0 everywhere crossing give the bottom edge, which does not cross
    }
    for (int i = 0; i < n; ++i) {
        r.bottomPoints.push_back(plane.PointAt(p[size_t(i)].x, p[size_t(i)].y));
        r.topPoints.push_back(plane.PointAt(top[size_t(i)].x, top[size_t(i)].y) + plane.zaxis * rp.height);
    }
    r.bottom = uniformInterpolation(r.bottomPoints, closed);
    r.top = uniformInterpolation(r.topPoints, closed);
    if (!r.bottom || !r.top || r.bottom->CVCount() != r.top->CVCount()) {
        r.why = "The edges could not be made.";
        return r;
    }
    // The two edges share one knot vector: the surface is straight between them (degree 1 across).
    const int cvs = r.bottom->CVCount();
    auto* srf = new ON_NurbsSurface(3, false, r.bottom->Order(), 2, cvs, 2);
    for (int i = 0; i < r.bottom->KnotCount(); ++i) srf->SetKnot(0, i, r.bottom->Knot(i));
    srf->SetKnot(1, 0, 0.0);
    srf->SetKnot(1, 1, 1.0);
    for (int i = 0; i < cvs; ++i) {
        ON_3dPoint a, b;
        r.bottom->GetCV(i, a);
        r.top->GetCV(i, b);
        srf->SetCV(i, 0, a);
        srf->SetCV(i, 1, b);
    }
    auto brep = std::make_unique<ON_Brep>();
    ON_Surface* s0 = srf;
    if (!brep->Create(s0) || !brep->IsValid()) {
        delete s0;  // null once the brep has taken it
        r.why = "The surface could not be made.";
        return r;
    }
    r.brep = std::move(brep);
    return r;
}

}  // namespace dn

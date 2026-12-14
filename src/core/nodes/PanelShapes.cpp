// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Panels, math shapes, structures, learning and CSV (PanelShapes.h; batch 23 card C). Our own code throughout: the
// patterns, formulas and methods are the textbook ones, written here from their public descriptions.
#include "core/nodes/PanelShapes.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <filesystem>
#include <limits>
#include <map>
#include <set>

#include "core/Tr.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::psl {

// ================================================================ panels

double area(const Polygon2& poly)
{
    double a = 0;
    for (size_t i = 0, n = poly.size(); i < n; ++i) {
        const ON_2dPoint& p = poly[i];
        const ON_2dPoint& q = poly[(i + 1) % n];
        a += p.x * q.y - q.x * p.y;
    }
    return a / 2;
}

namespace {

// Keeps the side of an edge of the unit square: `axis` 0 (u) or 1 (v), `keepAbove` (>= limit) or not.
Polygon2 clipSide(const Polygon2& in, int axis, double limit, bool keepAbove)
{
    Polygon2 out;
    const size_t n = in.size();
    if (n == 0) return out;
    auto inside = [&](const ON_2dPoint& p) { return keepAbove ? p[axis] >= limit - 1e-12 : p[axis] <= limit + 1e-12; };
    for (size_t i = 0; i < n; ++i) {
        const ON_2dPoint& a = in[i];
        const ON_2dPoint& b = in[(i + 1) % n];
        const bool ia = inside(a), ib = inside(b);
        if (ia) out.push_back(a);
        if (ia != ib) {
            const double t = (limit - a[axis]) / (b[axis] - a[axis]);
            ON_2dPoint c = a + t * (b - a);
            c[axis] = limit;
            out.push_back(c);
        }
    }
    return out;
}

// Consecutive repeated points dropped (and the last when it repeats the first).
Polygon2 tidy(const Polygon2& in)
{
    Polygon2 out;
    for (const ON_2dPoint& p : in)
        if (out.empty() || out.back().DistanceTo(p) > 1e-12) out.push_back(p);
    while (out.size() > 1 && out.back().DistanceTo(out.front()) <= 1e-12) out.pop_back();
    return out;
}

}  // namespace

Polygon2 clipToUnitSquare(const Polygon2& poly)
{
    Polygon2 p = clipSide(poly, 0, 0, true);
    p = clipSide(p, 0, 1, false);
    p = clipSide(p, 1, 0, true);
    p = clipSide(p, 1, 1, false);
    return tidy(p);
}

std::vector<Polygon2> patternCells(Pattern pattern, int nu, int nv, bool edges)
{
    std::vector<Polygon2> cells;
    if (nu < 1 || nv < 1) return cells;
    // Cells are made in grid units (one cell = 1 x 1), then scaled into the unit square and cut at its edges.
    std::vector<Polygon2> raw;
    auto quad = [](double u0, double v0, double u1, double v1) {
        return Polygon2{ON_2dPoint(u0, v0), ON_2dPoint(u1, v0), ON_2dPoint(u1, v1), ON_2dPoint(u0, v1)};
    };
    switch (pattern) {
    case Pattern::Quad:
        for (int j = 0; j < nv; ++j)
            for (int i = 0; i < nu; ++i) raw.push_back(quad(i, j, i + 1, j + 1));
        break;
    case Pattern::TriangleA:  // each cell cut from its first corner to the opposite one
    case Pattern::TriangleB:  // each cell cut along its other diagonal
        for (int j = 0; j < nv; ++j)
            for (int i = 0; i < nu; ++i) {
                const ON_2dPoint a(i, j), b(i + 1, j), c(i + 1, j + 1), d(i, j + 1);
                if (pattern == Pattern::TriangleA) {
                    raw.push_back({a, b, c});
                    raw.push_back({a, c, d});
                } else {
                    raw.push_back({a, b, d});
                    raw.push_back({b, c, d});
                }
            }
        break;
    case Pattern::Diamond:
        // A diamond round every grid point whose i + j is even, its corners on the four neighbouring grid points.
        for (int j = 0; j <= nv; ++j)
            for (int i = 0; i <= nu; ++i)
                if ((i + j) % 2 == 0) raw.push_back({ON_2dPoint(i, j - 1), ON_2dPoint(i + 1, j), ON_2dPoint(i, j + 1), ON_2dPoint(i - 1, j)});
        break;
    case Pattern::Staggered:
        // Brick bond: every other row moved half a cell along u.
        for (int j = 0; j < nv; ++j) {
            const double off = (j % 2) ? 0.5 : 0.0;
            for (int i = -1; i <= nu; ++i) raw.push_back(quad(i + off, j, i + 1 + off, j + 1));
        }
        break;
    case Pattern::Hexagon:
        // Pointy-topped hexagons one cell wide, rows one cell apart, every other row moved half a cell.
        for (int j = 0; j <= nv; ++j) {
            const double off = (j % 2) ? 0.5 : 0.0;
            for (int i = -1; i <= nu + 1; ++i) {
                const double cx = i + off, cy = j;
                raw.push_back({ON_2dPoint(cx, cy - 2.0 / 3), ON_2dPoint(cx + 0.5, cy - 1.0 / 3), ON_2dPoint(cx + 0.5, cy + 1.0 / 3),
                               ON_2dPoint(cx, cy + 2.0 / 3), ON_2dPoint(cx - 0.5, cy + 1.0 / 3), ON_2dPoint(cx - 0.5, cy - 1.0 / 3)});
            }
        }
        break;
    }
    for (Polygon2& r : raw) {
        for (ON_2dPoint& p : r) {
            p.x /= nu;
            p.y /= nv;
        }
        const double whole = area(r);
        Polygon2 c = clipToUnitSquare(r);
        if (c.size() < 3) continue;
        const double a = area(c);
        if (a <= 1e-9 * whole) continue;
        if (!edges && a < whole * (1 - 1e-9)) continue;
        cells.push_back(std::move(c));
    }
    return cells;
}

ON_Plane bestPlane(const std::vector<ON_3dPoint>& pts)
{
    ON_3dPoint c(0, 0, 0);
    for (const ON_3dPoint& p : pts) c += p;
    if (!pts.empty()) c = c / double(pts.size());
    ON_3dVector n(0, 0, 0);
    for (size_t i = 0, k = pts.size(); i < k; ++i) {
        const ON_3dPoint& a = pts[i];
        const ON_3dPoint& b = pts[(i + 1) % k];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    if (!n.Unitize()) n = ON_3dVector::ZAxis;
    ON_Plane pl(c, n);
    pl.UpdateEquation();
    return pl;
}

std::vector<ON_3dPoint> flatten(const std::vector<ON_3dPoint>& pts, const ON_Plane& plane)
{
    std::vector<ON_3dPoint> out;
    out.reserve(pts.size());
    for (const ON_3dPoint& p : pts) out.push_back(plane.ClosestPointTo(p));
    return out;
}

double planarity(const std::vector<ON_3dPoint>& pts, const ON_Plane& plane)
{
    double d = 0;
    for (const ON_3dPoint& p : pts) d = std::max(d, std::abs(plane.DistanceTo(p)));
    return d;
}

ON_Mesh* panelMesh(const std::vector<ON_3dPoint>& corners)
{
    const int n = int(corners.size());
    if (n < 3) return nullptr;
    auto* m = new ON_Mesh(n - 2, n, true, false);
    for (const ON_3dPoint& p : corners) m->SetVertex(m->VertexCount(), p);
    for (int i = 1; i + 1 < n; ++i) m->SetTriangle(m->FaceCount(), 0, i, i + 1);
    m->ComputeFaceNormals();
    m->ComputeVertexNormals();
    return m;
}

// ================================================================ math shapes

namespace {

ON_3dPoint torusKnotCentre(double t, int p, int q)
{
    const double R = 2, r = 1;
    return ON_3dPoint((R + r * std::cos(q * t)) * std::cos(p * t), (R + r * std::cos(q * t)) * std::sin(p * t), r * std::sin(q * t));
}

}  // namespace

ON_3dPoint shapePoint(Shape s, double u, double v, const ShapeParams& sp)
{
    const double pi = ON_PI;
    switch (s) {
    case Shape::Klein: {
        // The "bottle" immersion: u along the bottle (0..pi), v round it (0..2 pi).
        const double U = u * pi, V = v * 2 * pi;
        const double cu = std::cos(U), su = std::sin(U), cv = std::cos(V), sv = std::sin(V);
        const double c2 = cu * cu, c3 = c2 * cu, c4 = c2 * c2, c5 = c4 * cu, c6 = c4 * c2, c7 = c6 * cu;
        const double x = -2.0 / 15 * cu * (3 * cv - 30 * su + 90 * c4 * su - 60 * c6 * su + 5 * cu * cv * su);
        const double y = -1.0 / 15 * su *
                         (3 * cv - 3 * c2 * cv - 48 * c4 * cv + 48 * c6 * cv - 60 * su + 5 * cu * cv * su - 5 * c3 * cv * su -
                          80 * c5 * cv * su + 80 * c7 * cv * su);
        const double z = 2.0 / 15 * (3 + 5 * cu * su) * sv;
        return ON_3dPoint(x, y, z);
    }
    case Shape::Mobius: {
        const double U = u * 2 * pi, V = (v - 0.5) * sp.a;  // a: width across the strip
        const double r = 1 + V * std::cos(U / 2);
        return ON_3dPoint(r * std::cos(U), r * std::sin(U), V * std::sin(U / 2));
    }
    case Shape::Enneper: {
        const double U = (u * 2 - 1) * sp.a, V = (v * 2 - 1) * sp.a;  // a: how far from the middle (1.5 crosses itself a little)
        return ON_3dPoint(U - U * U * U / 3 + U * V * V, V - V * V * V / 3 + V * U * U, U * U - V * V);
    }
    case Shape::Boy: {
        // Bryant-Kusner: w on the unit disc, v from the centre out, u round it.
        const std::complex<double> w = std::polar(v, u * 2 * pi);
        const std::complex<double> w3 = w * w * w, w4 = w3 * w, w6 = w3 * w3;
        const std::complex<double> den = w6 + std::sqrt(5.0) * w3 - 1.0;
        const double g1 = -1.5 * std::imag(w * (1.0 - w4) / den);
        const double g2 = -1.5 * std::real(w * (1.0 + w4) / den);
        const double g3 = std::imag((1.0 + w6) / den) - 0.5;
        const double g = g1 * g1 + g2 * g2 + g3 * g3;
        return g > 0 ? ON_3dPoint(g1 / g, g2 / g, g3 / g) : ON_3dPoint::Origin;
    }
    case Shape::Dini: {
        const double U = u * 2 * pi * std::max(sp.a, 0.01), V = 0.05 + v * 1.95;  // a: turns
        const double b = sp.b;                                                     // b: rise per radian
        return ON_3dPoint(std::cos(U) * std::sin(V), std::sin(U) * std::sin(V), std::cos(V) + std::log(std::tan(V / 2)) + b * U);
    }
    case Shape::TorusKnot: {
        const double t = u * 2 * pi, a = v * 2 * pi, h = 1e-4;
        const int p = std::max(sp.p, 1), q = std::max(sp.q, 1);
        const ON_3dPoint c = torusKnotCentre(t, p, q), cm = torusKnotCentre(t - h, p, q), cp = torusKnotCentre(t + h, p, q);
        ON_3dVector d1 = (cp - cm) / (2 * h), d2 = (cp - 2 * c + cm) / (h * h);
        ON_3dVector T = d1, B = ON_CrossProduct(d1, d2);
        if (!T.Unitize()) T = ON_3dVector::XAxis;
        if (!B.Unitize()) B = ON_3dVector::ZAxis;
        const ON_3dVector N = ON_CrossProduct(B, T);
        return c + sp.a * (std::cos(a) * N + std::sin(a) * B);  // a: the tube's radius
    }
    case Shape::Helicoid: {
        const double U = u * 2 * pi * std::max(sp.a, 0.01), V = v * 2 - 1;  // a: turns, b: rise per turn
        return ON_3dPoint(V * std::cos(U), V * std::sin(U), sp.b * U / (2 * pi));
    }
    case Shape::Catenoid: {
        // a: the waist's radius, b: half the height.
        const double c = std::max(sp.a, 1e-6), U = u * 2 * pi, V = (v * 2 - 1) * sp.b;
        return ON_3dPoint(c * std::cosh(V / c) * std::cos(U), c * std::cosh(V / c) * std::sin(U), V);
    }
    case Shape::HyperbolicParaboloid: {
        const double U = u * 2 - 1, V = v * 2 - 1;
        return ON_3dPoint(U, V, sp.a * U * V);  // a: how much it twists
    }
    case Shape::Scherk: {
        // Scherk's first surface z = ln(cos y / cos x), kept away from where it runs off to infinity.
        const double lim = pi / 2 * 0.92, X = (u * 2 - 1) * lim, Y = (v * 2 - 1) * lim;
        return ON_3dPoint(X, Y, std::log(std::cos(Y)) - std::log(std::cos(X)));
    }
    case Shape::Sphere: {
        const double U = u * 2 * pi, V = (v - 0.5) * pi;
        return ON_3dPoint(std::cos(V) * std::cos(U), std::cos(V) * std::sin(U), std::sin(V));
    }
    case Shape::Torus: {
        const double U = u * 2 * pi, V = v * 2 * pi;  // a: the ring's radius, b: the tube's
        const double r = sp.a + sp.b * std::cos(V);
        return ON_3dPoint(r * std::cos(U), r * std::sin(U), sp.b * std::sin(V));
    }
    }
    return ON_3dPoint::Origin;
}

std::vector<std::vector<ON_3dPoint>> shapeGrid(Shape s, int columns, int rows, const ShapeParams& sp)
{
    columns = std::max(columns, 2);
    rows = std::max(rows, 2);
    std::vector<std::vector<ON_3dPoint>> g(static_cast<size_t>(rows), std::vector<ON_3dPoint>(static_cast<size_t>(columns)));
    for (int r = 0; r < rows; ++r)
        for (int c = 0; c < columns; ++c) g[size_t(r)][size_t(c)] = shapePoint(s, double(c) / (columns - 1), double(r) / (rows - 1), sp);
    return g;
}

ON_Mesh* gridMesh(const std::vector<std::vector<ON_3dPoint>>& grid)
{
    const int rows = int(grid.size()), cols = rows ? int(grid[0].size()) : 0;
    if (rows < 2 || cols < 2) return nullptr;
    auto* m = new ON_Mesh((rows - 1) * (cols - 1), rows * cols, true, false);
    double scale = 0;
    for (const auto& row : grid)
        for (const ON_3dPoint& p : row) {
            m->SetVertex(m->VertexCount(), p);
            scale = std::max(scale, p.MaximumCoordinate());
        }
    const double eps = 1e-10 * std::max(scale, 1.0);
    auto at = [&](int r, int c) { return r * cols + c; };
    for (int r = 0; r + 1 < rows; ++r)
        for (int c = 0; c + 1 < cols; ++c) {
            const int idx[4] = {at(r, c), at(r, c + 1), at(r + 1, c + 1), at(r + 1, c)};
            std::vector<int> keep;
            for (int i : idx) {
                const ON_3dPoint p = ON_3dPoint(m->m_V[i]);
                if (!keep.empty() && ON_3dPoint(m->m_V[keep.back()]).DistanceTo(p) <= eps) continue;
                keep.push_back(i);
            }
            if (keep.size() > 1 && ON_3dPoint(m->m_V[keep.front()]).DistanceTo(ON_3dPoint(m->m_V[keep.back()])) <= eps) keep.pop_back();
            if (keep.size() == 4) m->SetQuad(m->FaceCount(), keep[0], keep[1], keep[2], keep[3]);
            else if (keep.size() == 3) m->SetTriangle(m->FaceCount(), keep[0], keep[1], keep[2]);
        }
    m->ComputeFaceNormals();
    m->ComputeVertexNormals();
    return m;
}

// ================================================================ structure

Members spaceTruss(const std::vector<std::vector<ON_3dPoint>>& top, const std::vector<std::vector<ON_3dPoint>>& bottom)
{
    Members m;
    const size_t rows = top.size(), cols = rows ? top[0].size() : 0;
    if (rows < 2 || cols < 2 || bottom.size() != rows - 1) return m;
    for (size_t j = 0; j < rows; ++j)
        for (size_t i = 0; i < cols; ++i) {
            if (i + 1 < cols) m.a.emplace_back(top[j][i], top[j][i + 1]);
            if (j + 1 < rows) m.a.emplace_back(top[j][i], top[j + 1][i]);
        }
    for (size_t j = 0; j + 1 < rows; ++j)
        for (size_t i = 0; i + 1 < cols; ++i) {
            if (bottom[j].size() != cols - 1) return Members{};
            const ON_3dPoint& b = bottom[j][i];
            if (i + 2 < cols) m.b.emplace_back(b, bottom[j][i + 1]);
            if (j + 2 < rows) m.b.emplace_back(b, bottom[j + 1][i]);
            for (const ON_3dPoint& t : {top[j][i], top[j][i + 1], top[j + 1][i + 1], top[j + 1][i]}) m.c.emplace_back(b, t);
        }
    for (const auto& row : top) m.nodes.insert(m.nodes.end(), row.begin(), row.end());
    for (const auto& row : bottom) m.nodes.insert(m.nodes.end(), row.begin(), row.end());
    return m;
}

Members diagrid(const std::vector<std::vector<ON_3dPoint>>& grid, bool rings)
{
    Members m;
    const size_t rows = grid.size(), cols = rows ? grid[0].size() : 0;
    if (rows < 2 || cols < 2) return m;
    for (size_t j = 0; j + 1 < rows; ++j)
        for (size_t i = 0; i + 1 < cols; ++i) {
            if ((i + j) % 2 == 0) m.a.emplace_back(grid[j][i], grid[j + 1][i + 1]);
            else m.a.emplace_back(grid[j][i + 1], grid[j + 1][i]);
        }
    for (size_t j = 0; j < rows; ++j)
        for (size_t i = 0; i < cols; ++i)
            if ((i + j) % 2 == 0) {
                m.nodes.push_back(grid[j][i]);
                if (rings && i + 2 < cols) m.b.emplace_back(grid[j][i], grid[j][i + 2]);
            }
    return m;
}

std::vector<ON_Plane> parallelFrames(const std::vector<ON_3dPoint>& stations, const std::vector<ON_3dVector>& tangents)
{
    std::vector<ON_Plane> frames;
    const size_t n = std::min(stations.size(), tangents.size());
    if (n == 0) return frames;
    ON_3dVector t = tangents[0];
    if (!t.Unitize()) t = ON_3dVector::XAxis;
    ON_3dVector up = std::abs(t * ON_3dVector::ZAxis) > 0.99 ? ON_3dVector::XAxis : ON_3dVector::ZAxis;
    ON_3dVector r = up - (up * t) * t;
    r.Unitize();
    auto frame = [](const ON_3dPoint& o, const ON_3dVector& tz, const ON_3dVector& ry) {
        ON_Plane p;
        p.origin = o;
        p.zaxis = tz;
        p.yaxis = ry;
        p.xaxis = ON_CrossProduct(ry, tz);
        p.xaxis.Unitize();
        p.UpdateEquation();
        return p;
    };
    frames.push_back(frame(stations[0], t, r));
    for (size_t i = 0; i + 1 < n; ++i) {
        ON_3dVector t1 = tangents[i + 1];
        if (!t1.Unitize()) t1 = t;
        const ON_3dVector v1 = stations[i + 1] - stations[i];
        const double c1 = v1 * v1;
        ON_3dVector rL = r, tL = t;
        if (c1 > 1e-24) {
            rL = r - (2 / c1) * (v1 * r) * v1;
            tL = t - (2 / c1) * (v1 * t) * v1;
        }
        const ON_3dVector v2 = t1 - tL;
        const double c2 = v2 * v2;
        ON_3dVector r1 = c2 > 1e-24 ? rL - (2 / c2) * (v2 * rL) * v2 : rL;
        r1 = r1 - (r1 * t1) * t1;  // kept square to the path
        if (!r1.Unitize()) r1 = r;
        frames.push_back(frame(stations[i + 1], t1, r1));
        t = t1;
        r = r1;
    }
    return frames;
}

Members quadTruss(const std::vector<ON_Plane>& frames, double width, double height)
{
    Members m;
    std::vector<std::array<ON_3dPoint, 4>> corners;
    for (const ON_Plane& f : frames) {
        const ON_3dVector x = f.xaxis * (width / 2), y = f.yaxis * (height / 2);
        corners.push_back({f.origin - x - y, f.origin + x - y, f.origin + x + y, f.origin - x + y});
        for (const ON_3dPoint& c : corners.back()) m.nodes.push_back(c);
    }
    for (size_t k = 0; k < corners.size(); ++k) {
        const auto& c = corners[k];
        for (int s = 0; s < 4; ++s) m.b.emplace_back(c[size_t(s)], c[size_t((s + 1) % 4)]);
        if (k + 1 == corners.size()) continue;
        const auto& d = corners[k + 1];
        for (int s = 0; s < 4; ++s) {
            const size_t a = size_t(s), b = size_t((s + 1) % 4);
            m.a.emplace_back(c[a], d[a]);
            if (k % 2 == 0) m.c.emplace_back(c[a], d[b]);
            else m.c.emplace_back(c[b], d[a]);
        }
    }
    return m;
}

// ================================================================ learn

std::uint64_t Random::next()
{
    // splitmix64
    std::uint64_t z = (s += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}
double Random::uniform() { return double(next() >> 11) * (1.0 / 9007199254740992.0); }

namespace {

double dist2(const Vec3& a, const Vec3& b)
{
    const double x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return x * x + y * y + z * z;
}

size_t distinctCount(const std::vector<Vec3>& data)
{
    std::set<Vec3> s(data.begin(), data.end());
    return s.size();
}

using Mat3 = std::array<std::array<double, 3>, 3>;

double det(const Mat3& m)
{
    return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
           m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
}

bool inverse(const Mat3& m, Mat3& out)
{
    const double d = det(m);
    if (!(std::abs(d) > 1e-300)) return false;
    out[0][0] = (m[1][1] * m[2][2] - m[1][2] * m[2][1]) / d;
    out[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) / d;
    out[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) / d;
    out[1][0] = (m[1][2] * m[2][0] - m[1][0] * m[2][2]) / d;
    out[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) / d;
    out[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) / d;
    out[2][0] = (m[1][0] * m[2][1] - m[1][1] * m[2][0]) / d;
    out[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) / d;
    out[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) / d;
    return true;
}

}  // namespace

Clusters kMeans(const std::vector<Vec3>& data, int k, int iterations, std::uint64_t seed)
{
    Clusters c;
    const size_t n = data.size();
    if (n == 0 || k < 1) return c;
    k = int(std::min<size_t>(static_cast<size_t>(k), distinctCount(data)));
    Random rnd(seed);
    // k-means++: the first centre at random, each next one picked with odds by its squared distance to the nearest.
    c.centres.push_back(data[size_t(rnd.next() % n)]);
    std::vector<double> d2(n, std::numeric_limits<double>::max());
    while (int(c.centres.size()) < k) {
        double total = 0;
        for (size_t i = 0; i < n; ++i) {
            d2[i] = std::min(d2[i], dist2(data[i], c.centres.back()));
            total += d2[i];
        }
        size_t pick = n - 1;
        double r = rnd.uniform() * total;
        for (size_t i = 0; i < n; ++i) {
            if (d2[i] <= 0) continue;
            r -= d2[i];
            if (r < 0) {
                pick = i;
                break;
            }
        }
        if (d2[pick] <= 0)  // rounding at the end: the farthest item instead
            pick = size_t(std::max_element(d2.begin(), d2.end()) - d2.begin());
        c.centres.push_back(data[pick]);
    }
    c.labels.assign(n, -1);
    for (c.iterations = 0; c.iterations < std::max(iterations, 1); ++c.iterations) {
        bool changed = false;
        for (size_t i = 0; i < n; ++i) {
            int best = 0;
            double bd = dist2(data[i], c.centres[0]);
            for (int j = 1; j < k; ++j) {
                const double d = dist2(data[i], c.centres[size_t(j)]);
                if (d < bd) {
                    bd = d;
                    best = j;
                }
            }
            if (c.labels[i] != best) {
                c.labels[i] = best;
                changed = true;
            }
        }
        if (!changed && c.iterations > 0) break;
        std::vector<Vec3> sum(static_cast<size_t>(k), Vec3{0, 0, 0});
        std::vector<int> count(static_cast<size_t>(k), 0);
        for (size_t i = 0; i < n; ++i) {
            for (int a = 0; a < 3; ++a) sum[size_t(c.labels[i])][size_t(a)] += data[i][size_t(a)];
            ++count[size_t(c.labels[i])];
        }
        for (int j = 0; j < k; ++j) {
            if (count[size_t(j)] == 0) {
                // An empty cluster takes the item farthest from its own centre.
                size_t far = 0;
                double fd = -1;
                for (size_t i = 0; i < n; ++i) {
                    const double d = dist2(data[i], c.centres[size_t(c.labels[i])]);
                    if (d > fd) {
                        fd = d;
                        far = i;
                    }
                }
                c.centres[size_t(j)] = data[far];
                continue;
            }
            for (int a = 0; a < 3; ++a) c.centres[size_t(j)][size_t(a)] = sum[size_t(j)][size_t(a)] / count[size_t(j)];
        }
    }
    c.weights.assign(static_cast<size_t>(k), 0);
    for (int l : c.labels) c.weights[size_t(l)] += 1.0 / double(n);
    c.probability.assign(n, 1.0);
    return c;
}

Clusters gaussianMixture(const std::vector<Vec3>& data, int k, int iterations, std::uint64_t seed)
{
    Clusters c = kMeans(data, k, 50, seed);
    const size_t n = data.size();
    if (n == 0 || c.centres.empty()) return c;
    k = int(c.centres.size());
    // Kept from collapsing onto a point or a plane: a little added to each covariance, by the data's own spread.
    Vec3 mean{0, 0, 0};
    for (const Vec3& x : data)
        for (int a = 0; a < 3; ++a) mean[size_t(a)] += x[size_t(a)] / double(n);
    double spread = 0;
    for (const Vec3& x : data) spread += dist2(x, mean) / double(n);
    const double reg = 1e-6 * std::max(spread, 1e-12);
    std::vector<Mat3> cov(static_cast<size_t>(k));
    auto fitCov = [&](int j, const std::vector<double>& w, double total) {
        Mat3 s{};
        for (size_t i = 0; i < n; ++i) {
            if (w[i] <= 0) continue;
            Vec3 d;
            for (int a = 0; a < 3; ++a) d[size_t(a)] = data[i][size_t(a)] - c.centres[size_t(j)][size_t(a)];
            for (int a = 0; a < 3; ++a)
                for (int b = 0; b < 3; ++b) s[size_t(a)][size_t(b)] += w[i] * d[size_t(a)] * d[size_t(b)];
        }
        for (int a = 0; a < 3; ++a) {
            for (int b = 0; b < 3; ++b) s[size_t(a)][size_t(b)] /= std::max(total, 1e-300);
            s[size_t(a)][size_t(a)] += reg;
        }
        cov[size_t(j)] = s;
    };
    for (int j = 0; j < k; ++j) {
        std::vector<double> w(n, 0);
        double total = 0;
        for (size_t i = 0; i < n; ++i)
            if (c.labels[i] == j) {
                w[i] = 1;
                total += 1;
            }
        fitCov(j, w, total);
    }
    std::vector<std::vector<double>> r(n, std::vector<double>(static_cast<size_t>(k), 0));
    double last = -std::numeric_limits<double>::infinity();
    Random rnd(seed + 1);
    for (c.iterations = 0; c.iterations < std::max(iterations, 1); ++c.iterations) {
        // E: how much each component accounts for each item (in logs, to stay in range).
        std::vector<Mat3> inv(static_cast<size_t>(k));
        std::vector<double> logNorm(static_cast<size_t>(k));
        for (int j = 0; j < k; ++j) {
            if (!inverse(cov[size_t(j)], inv[size_t(j)])) {
                cov[size_t(j)] = Mat3{{{reg, 0, 0}, {0, reg, 0}, {0, 0, reg}}};
                inverse(cov[size_t(j)], inv[size_t(j)]);
            }
            logNorm[size_t(j)] = -0.5 * (3 * std::log(2 * ON_PI) + std::log(std::max(det(cov[size_t(j)]), 1e-300)));
        }
        double ll = 0;
        for (size_t i = 0; i < n; ++i) {
            double top = -std::numeric_limits<double>::infinity();
            for (int j = 0; j < k; ++j) {
                Vec3 d;
                for (int a = 0; a < 3; ++a) d[size_t(a)] = data[i][size_t(a)] - c.centres[size_t(j)][size_t(a)];
                double q = 0;
                for (int a = 0; a < 3; ++a)
                    for (int b = 0; b < 3; ++b) q += d[size_t(a)] * inv[size_t(j)][size_t(a)][size_t(b)] * d[size_t(b)];
                r[i][size_t(j)] = std::log(std::max(c.weights[size_t(j)], 1e-300)) + logNorm[size_t(j)] - 0.5 * q;
                top = std::max(top, r[i][size_t(j)]);
            }
            double s = 0;
            for (int j = 0; j < k; ++j) s += std::exp(r[i][size_t(j)] - top);
            const double lse = top + std::log(s);
            ll += lse;
            for (int j = 0; j < k; ++j) r[i][size_t(j)] = std::exp(r[i][size_t(j)] - lse);
        }
        // M: weights, means and covariances from those shares.
        for (int j = 0; j < k; ++j) {
            std::vector<double> w(n);
            double total = 0;
            for (size_t i = 0; i < n; ++i) total += (w[i] = r[i][size_t(j)]);
            if (total < 1e-9) {  // a component that lost every item starts again on a random one
                c.centres[size_t(j)] = data[size_t(rnd.next() % n)];
                c.weights[size_t(j)] = 1.0 / double(n);
                std::vector<double> all(n, 1.0);
                fitCov(j, all, double(n));
                continue;
            }
            c.weights[size_t(j)] = total / double(n);
            Vec3 m{0, 0, 0};
            for (size_t i = 0; i < n; ++i)
                for (int a = 0; a < 3; ++a) m[size_t(a)] += w[i] * data[i][size_t(a)] / total;
            c.centres[size_t(j)] = m;
            fitCov(j, w, total);
        }
        if (std::abs(ll - last) <= 1e-10 * std::max(1.0, std::abs(ll))) {
            ++c.iterations;
            break;
        }
        last = ll;
    }
    c.labels.assign(n, 0);
    c.probability.assign(n, 0);
    for (size_t i = 0; i < n; ++i)
        for (int j = 0; j < k; ++j)
            if (r[i][size_t(j)] > c.probability[i]) {
                c.probability[i] = r[i][size_t(j)];
                c.labels[i] = j;
            }
    return c;
}

Fit polynomialFit(const std::vector<double>& x, const std::vector<double>& y, int degree)
{
    Fit f;
    const size_t n = std::min(x.size(), y.size());
    if (degree < 0 || degree > 12) {
        f.why = "degree";
        return f;
    }
    if (n < size_t(degree) + 1) {
        f.why = "points";
        return f;
    }
    // In t = (x - middle) / half-width, so the powers stay near 1.
    double lo = x[0], hi = x[0];
    for (size_t i = 0; i < n; ++i) {
        lo = std::min(lo, x[i]);
        hi = std::max(hi, x[i]);
    }
    const double mid = (lo + hi) / 2, half = (hi - lo) / 2 > 0 ? (hi - lo) / 2 : 1;
    const int m = degree + 1;
    std::vector<std::vector<double>> A(static_cast<size_t>(m), std::vector<double>(static_cast<size_t>(m + 1), 0));
    for (size_t i = 0; i < n; ++i) {
        const double t = (x[i] - mid) / half;
        std::vector<double> pw(static_cast<size_t>(2 * m), 1);
        for (size_t p = 1; p < pw.size(); ++p) pw[p] = pw[p - 1] * t;
        for (int r = 0; r < m; ++r) {
            for (int c = 0; c < m; ++c) A[size_t(r)][size_t(c)] += pw[size_t(r + c)];
            A[size_t(r)][size_t(m)] += pw[size_t(r)] * y[i];
        }
    }
    // Gaussian elimination with partial pivoting.
    for (int col = 0; col < m; ++col) {
        int piv = col;
        for (int r = col + 1; r < m; ++r)
            if (std::abs(A[size_t(r)][size_t(col)]) > std::abs(A[size_t(piv)][size_t(col)])) piv = r;
        if (std::abs(A[size_t(piv)][size_t(col)]) < 1e-12 * double(n)) {
            f.why = "points";
            return f;
        }
        std::swap(A[size_t(piv)], A[size_t(col)]);
        for (int r = 0; r < m; ++r) {
            if (r == col) continue;
            const double k = A[size_t(r)][size_t(col)] / A[size_t(col)][size_t(col)];
            for (int c = col; c <= m; ++c) A[size_t(r)][size_t(c)] -= k * A[size_t(col)][size_t(c)];
        }
    }
    std::vector<double> a(static_cast<size_t>(m));
    for (int r = 0; r < m; ++r) a[size_t(r)] = A[size_t(r)][size_t(m)] / A[size_t(r)][size_t(r)];
    // Back to powers of x: sum a_k ((x - mid) / half)^k expanded with binomials.
    f.coefficients.assign(static_cast<size_t>(m), 0);
    for (int k = 0; k < m; ++k) {
        double binom = 1;  // C(k, j)
        for (int j = 0; j <= k; ++j) {
            if (j > 0) binom = binom * (k - j + 1) / j;
            f.coefficients[size_t(j)] += a[size_t(k)] * binom * std::pow(-mid, k - j) / std::pow(half, k);
        }
    }
    f.ok = true;
    double my = 0;
    for (size_t i = 0; i < n; ++i) my += y[i] / double(n);
    double res = 0, tot = 0;
    for (size_t i = 0; i < n; ++i) {
        double t = (x[i] - mid) / half, v = 0, p = 1;
        for (int k = 0; k < m; ++k, p *= t) v += a[size_t(k)] * p;  // the scaled form: rounds less
        res += (y[i] - v) * (y[i] - v);
        tot += (y[i] - my) * (y[i] - my);
    }
    f.r2 = tot > 1e-300 ? 1 - res / tot : (res < 1e-20 ? 1 : 0);
    return f;
}

double evaluate(const Fit& f, double x)
{
    double v = 0;
    for (size_t k = f.coefficients.size(); k-- > 0;) v = v * x + f.coefficients[k];
    return v;
}

std::vector<int> nearestNeighbours(const std::vector<Vec3>& training, const std::vector<int>& labels, const std::vector<Vec3>& queries,
                                   int k, std::vector<double>* nearest)
{
    std::vector<int> out;
    if (nearest) nearest->clear();
    const size_t n = std::min(training.size(), labels.size());
    if (n == 0) return out;
    k = std::clamp(k, 1, int(n));
    std::vector<std::pair<double, size_t>> d(n);
    for (const Vec3& q : queries) {
        for (size_t i = 0; i < n; ++i) d[i] = {dist2(q, training[i]), i};
        std::partial_sort(d.begin(), d.begin() + k, d.end());
        std::map<int, std::pair<int, double>> votes;  // label: count, summed distance
        for (int i = 0; i < k; ++i) {
            auto& v = votes[labels[d[size_t(i)].second]];
            ++v.first;
            v.second += std::sqrt(d[size_t(i)].first);
        }
        int best = 0, bestCount = -1;
        double bestDist = 0;
        for (const auto& [label, v] : votes)
            if (v.first > bestCount || (v.first == bestCount && v.second < bestDist)) {
                best = label;
                bestCount = v.first;
                bestDist = v.second;
            }
        out.push_back(best);
        if (nearest) nearest->push_back(std::sqrt(d[0].first));
    }
    return out;
}

// ================================================================ CSV

std::vector<std::vector<std::string>> parseCsv(const std::string& text, char sep)
{
    std::vector<std::vector<std::string>> rows;
    std::vector<std::string> row;
    std::string cell;
    bool quoted = false, any = false;
    for (size_t i = 0; i < text.size(); ++i) {
        const char ch = text[i];
        if (quoted) {
            if (ch == '"') {
                if (i + 1 < text.size() && text[i + 1] == '"') {
                    cell += '"';
                    ++i;
                } else quoted = false;
            } else cell += ch;
            continue;
        }
        if (ch == '"' && cell.empty()) {
            quoted = true;
            any = true;
        } else if (ch == sep) {
            row.push_back(std::move(cell));
            cell.clear();
            any = true;
        } else if (ch == '\n' || ch == '\r') {
            if (ch == '\r' && i + 1 < text.size() && text[i + 1] == '\n') ++i;
            row.push_back(std::move(cell));
            cell.clear();
            rows.push_back(std::move(row));
            row.clear();
            any = false;
        } else {
            cell += ch;
            any = true;
        }
    }
    if (any || !cell.empty() || !row.empty()) {
        row.push_back(std::move(cell));
        rows.push_back(std::move(row));
    }
    return rows;
}

std::string writeCsv(const std::vector<std::vector<std::string>>& rows, char sep)
{
    std::string out;
    for (const auto& row : rows) {
        for (size_t i = 0; i < row.size(); ++i) {
            if (i) out += sep;
            const std::string& c = row[i];
            const bool quote = c.find_first_of(std::string{sep, '"', '\n', '\r'}) != std::string::npos ||
                               (!c.empty() && (c.front() == ' ' || c.back() == ' '));
            if (!quote) {
                out += c;
                continue;
            }
            out += '"';
            for (char ch : c) {
                if (ch == '"') out += '"';
                out += ch;
            }
            out += '"';
        }
        out += '\n';
    }
    return out;
}

char separatorOf(const std::string& s)
{
    if (s.empty()) return ',';
    if (s == "tab" || s == "\\t" || s == "\t") return '\t';
    if (s == "space" || s == " ") return ' ';
    if (s.size() == 1 && s[0] != '"' && s[0] != '\n' && s[0] != '\r') return s[0];
    return 0;
}

bool writablePath(const std::string& path, std::string& why)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path p(path);
    if (path.empty()) {
        why = dn::tr("Choose a file to write to.");
        return false;
    }
    if (!p.is_absolute()) {
        why = dn::tr("The path must be a whole path, from the top of the disk.");
        return false;
    }
    if (!p.has_filename() || fs::is_directory(p, ec)) {
        why = dn::tr("The path is a folder, not a file.");
        return false;
    }
    if (!fs::is_directory(p.parent_path(), ec)) {
        why = dn::tr("The file's folder does not exist.");
        return false;
    }
    return true;
}

// ================================================================ display colour

namespace {
const wchar_t* kColourKey = L"dnurbs.display_colour";
}

void setDisplayColour(ON_Geometry& g, const ON_Color& c)
{
    ON_wString s;
    s.Format(L"#%02x%02x%02x", c.Red(), c.Green(), c.Blue());
    g.SetUserString(kColourKey, s);
}

bool displayColour(const ON_Geometry& g, ON_Color& c)
{
    ON_wString s;
    if (!g.GetUserString(kColourKey, s) || s.Length() != 7 || s[0] != L'#') return false;
    unsigned v = 0;
    for (int i = 1; i < 7; ++i) {
        const wchar_t ch = s[i];
        unsigned d;
        if (ch >= L'0' && ch <= L'9') d = unsigned(ch - L'0');
        else if (ch >= L'a' && ch <= L'f') d = unsigned(ch - L'a' + 10);
        else if (ch >= L'A' && ch <= L'F') d = unsigned(ch - L'A' + 10);
        else return false;
        v = v * 16 + d;
    }
    c = ON_Color(int((v >> 16) & 255), int((v >> 8) & 255), int(v & 255));
    return true;
}

ON_Color clusterColour(int i)
{
    static const int rgb[12][3] = {{228, 87, 46},  {41, 128, 185}, {39, 174, 96},  {241, 196, 15}, {142, 68, 173}, {22, 160, 160},
                                   {211, 84, 140}, {120, 144, 60}, {230, 140, 50}, {90, 100, 200}, {150, 90, 60},  {100, 100, 110}};
    const int k = ((i % 12) + 12) % 12;
    return ON_Color(rgb[k][0], rgb[k][1], rgb[k][2]);
}

}  // namespace dn::nodes::psl

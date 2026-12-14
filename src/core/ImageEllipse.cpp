// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39F (docs/commands/batch39_plan.md): ellipses on a reference image and the circle or ellipse in space they
// show (see ImageMeasure.h).
#include <algorithm>
#include <array>
#include <cmath>
#include <deque>

#include "core/ImageMeasure.h"

namespace dn {

namespace {

constexpr double kPi = 3.14159265358979323846;

// a x = b, n x n, Gaussian elimination with partial pivoting.
bool solveLinear(std::vector<double> a, std::vector<double> b, int n, std::vector<double>& x)
{
    for (int c = 0; c < n; ++c) {
        int piv = c;
        for (int r = c + 1; r < n; ++r)
            if (std::fabs(a[size_t(r * n + c)]) > std::fabs(a[size_t(piv * n + c)])) piv = r;
        if (!(std::fabs(a[size_t(piv * n + c)]) > 1e-300)) return false;
        if (piv != c) {
            for (int k = 0; k < n; ++k) std::swap(a[size_t(c * n + k)], a[size_t(piv * n + k)]);
            std::swap(b[size_t(c)], b[size_t(piv)]);
        }
        for (int r = c + 1; r < n; ++r) {
            const double f = a[size_t(r * n + c)] / a[size_t(c * n + c)];
            if (f == 0) continue;
            for (int k = c; k < n; ++k) a[size_t(r * n + k)] -= f * a[size_t(c * n + k)];
            b[size_t(r)] -= f * b[size_t(c)];
        }
    }
    x.assign(size_t(n), 0);
    for (int r = n - 1; r >= 0; --r) {
        double v = b[size_t(r)];
        for (int k = r + 1; k < n; ++k) v -= a[size_t(r * n + k)] * x[size_t(k)];
        x[size_t(r)] = v / a[size_t(r * n + r)];
    }
    for (double v : x)
        if (!std::isfinite(v)) return false;
    return true;
}

// A x^2 + B xy + C y^2 + D x + E y + F = 0 as an ellipse.
std::optional<Ellipse2d> conicEllipse(double A, double B, double C, double D, double E, double F)
{
    const double det = 4 * A * C - B * B;
    if (!(det > 0)) return std::nullopt;
    Ellipse2d e;
    e.cx = (B * E - 2 * C * D) / det;
    e.cy = (B * D - 2 * A * E) / det;
    const double Fc = F + (D * e.cx + E * e.cy) / 2;
    const double root = std::hypot(A - C, B);
    const double l1 = (A + C - root) / 2, l2 = (A + C + root) / 2;  // l1 <= l2: the long axis goes with l1
    if (!(-Fc / l1 > 0) || !(-Fc / l2 > 0)) return std::nullopt;
    e.a = std::sqrt(-Fc / l1), e.b = std::sqrt(-Fc / l2);
    if (std::fabs(B) > 1e-12 * (std::fabs(A) + std::fabs(C))) e.angle = std::atan2(l1 - A, B / 2);
    else e.angle = A <= C ? 0 : kPi / 2;
    return e;
}

// A point's distance to the ellipse (Sampson's first-order estimate), signed: outside > 0.
double ellipseDistance(const Ellipse2d& e, const ON_2dPoint& p)
{
    const double c = std::cos(e.angle), s = std::sin(e.angle);
    const double dx = p.x - e.cx, dy = p.y - e.cy;
    const double u = dx * c + dy * s, v = -dx * s + dy * c;
    const double a2 = e.a * e.a, b2 = e.b * e.b;
    const double F = u * u / a2 + v * v / b2 - 1;
    const double g = 2 * std::sqrt(u * u / (a2 * a2) + v * v / (b2 * b2));
    if (!(g > 1e-300)) return e.b;
    return F / g;
}

double ellipseCost(const Ellipse2d& e, const std::vector<ON_2dPoint>& pts)
{
    double c = 0;
    for (const ON_2dPoint& p : pts) {
        const double d = ellipseDistance(e, p);
        c += d * d;
    }
    return c;
}

}  // namespace

ON_2dPoint Ellipse2d::at(double t) const
{
    const double c = std::cos(angle), s = std::sin(angle);
    const double u = a * std::cos(t), v = b * std::sin(t);
    return ON_2dPoint(cx + u * c - v * s, cy + u * s + v * c);
}

std::optional<Ellipse2d> fitEllipse(const std::vector<ON_2dPoint>& pts, double* rms)
{
    if (pts.size() < 5) return std::nullopt;
    // Normalised: the points' mean at the origin, their spread about 1.
    double mx = 0, my = 0;
    for (const ON_2dPoint& p : pts) mx += p.x, my += p.y;
    mx /= double(pts.size()), my /= double(pts.size());
    double sc = 0;
    for (const ON_2dPoint& p : pts) sc += std::hypot(p.x - mx, p.y - my);
    sc /= double(pts.size());
    if (!(sc > 0)) return std::nullopt;
    // a (x^2 - y^2) + b xy + d x + e y + f = -y^2 (the conic with a + c = 1), least squares.
    std::vector<double> N(25, 0), r(5, 0);
    for (const ON_2dPoint& p : pts) {
        const double x = (p.x - mx) / sc, y = (p.y - my) / sc;
        const double row[5] = {x * x - y * y, x * y, x, y, 1};
        for (int i = 0; i < 5; ++i) {
            for (int j = 0; j < 5; ++j) N[size_t(i * 5 + j)] += row[i] * row[j];
            r[size_t(i)] += row[i] * -(y * y);
        }
    }
    std::vector<double> q;
    if (!solveLinear(N, r, 5, q)) return std::nullopt;
    auto e0 = conicEllipse(q[0], q[1], 1 - q[0], q[2], q[3], q[4]);
    if (!e0) return std::nullopt;
    Ellipse2d e = *e0;
    e.cx = mx + sc * e.cx, e.cy = my + sc * e.cy, e.a *= sc, e.b *= sc;
    // Refined on the points' distances (Levenberg-Marquardt over the centre, the half axes and the angle).
    double cost = ellipseCost(e, pts), lambda = 1e-3;
    for (int it = 0; it < 60 && cost > 1e-24 * sc * sc * double(pts.size()); ++it) {
        const double h[5] = {1e-6 * sc, 1e-6 * sc, 1e-6 * sc, 1e-6 * sc, 1e-7};
        std::vector<double> JtJ(25, 0), Jtr(5, 0);
        std::vector<double> r0(pts.size());
        for (size_t i = 0; i < pts.size(); ++i) r0[i] = ellipseDistance(e, pts[i]);
        std::vector<std::array<double, 5>> J(pts.size());
        for (int k = 0; k < 5; ++k) {
            Ellipse2d f = e;
            double* v[5] = {&f.cx, &f.cy, &f.a, &f.b, &f.angle};
            *v[k] += h[k];
            for (size_t i = 0; i < pts.size(); ++i) J[i][size_t(k)] = (ellipseDistance(f, pts[i]) - r0[i]) / h[k];
        }
        for (size_t i = 0; i < pts.size(); ++i)
            for (int a = 0; a < 5; ++a) {
                Jtr[size_t(a)] -= J[i][size_t(a)] * r0[i];
                for (int b = 0; b < 5; ++b) JtJ[size_t(a * 5 + b)] += J[i][size_t(a)] * J[i][size_t(b)];
            }
        bool better = false, done = false;
        for (int tries = 0; tries < 8 && !better; ++tries) {
            std::vector<double> A = JtJ, d;
            for (int a = 0; a < 5; ++a) A[size_t(a * 5 + a)] *= 1 + lambda;
            if (!solveLinear(A, Jtr, 5, d)) break;
            Ellipse2d f = e;
            f.cx += d[0], f.cy += d[1], f.a += d[2], f.b += d[3], f.angle += d[4];
            if (f.a > 0 && f.b > 0) {
                const double c = ellipseCost(f, pts);
                if (c < cost) {
                    done = cost - c < 1e-10 * cost;
                    e = f, cost = c, better = true, lambda = std::max(lambda / 4, 1e-9);
                }
            }
            if (!better) lambda *= 8;
        }
        if (!better || done) break;
    }
    if (e.b > e.a) std::swap(e.a, e.b), e.angle += kPi / 2;
    e.angle = std::remainder(e.angle, kPi);  // -pi/2 .. pi/2
    if (rms) *rms = std::sqrt(cost / double(pts.size()));
    return e;
}

std::optional<Ellipse2d> fitEllipseRobust(const std::vector<ON_2dPoint>& pts, double* rms, int* used, double minKeep, double seedMiddle)
{
    std::vector<ON_2dPoint> keep = pts;
    double r = 0;
    // Seeded from the middle of an ordered run of points (one side's outline: its ends are where another curve or a
    // straight side takes over), else from all of them.
    std::optional<Ellipse2d> e;
    if (seedMiddle > 0 && seedMiddle < 1 && pts.size() >= 20) {
        const size_t cut = size_t(double(pts.size()) * (1 - seedMiddle) / 2);
        const std::vector<ON_2dPoint> mid(pts.begin() + long(cut), pts.end() - long(cut));
        e = fitEllipse(mid, &r);
        if (e) keep = mid;
    }
    if (!e) e = fitEllipse(keep, &r);
    for (int round = 0; e && round < 10; ++round) {
        std::vector<double> d;
        d.reserve(pts.size());
        for (const ON_2dPoint& p : pts) d.push_back(std::fabs(ellipseDistance(*e, p)));
        std::vector<double> sorted = d;
        std::nth_element(sorted.begin(), sorted.begin() + long(sorted.size() / 2), sorted.end());
        const double spread = 1.4826 * sorted[sorted.size() / 2];
        const double limit = std::max(minKeep, 2.5 * spread);
        std::vector<ON_2dPoint> next;
        for (size_t i = 0; i < pts.size(); ++i)
            if (d[i] <= limit) next.push_back(pts[i]);
        if (next.size() < 6 || next.size() == keep.size()) break;
        keep = std::move(next);
        auto f = fitEllipse(keep, &r);
        if (!f) break;
        e = f;
    }
    if (rms) *rms = r;
    if (used) *used = int(keep.size());
    return e;
}

std::vector<ON_2dPoint> pieceOutline(const RgbImage& img, const ImageBackground& bg, const std::optional<PixelBox>& clip, OutlineSide side)
{
    std::vector<ON_2dPoint> out;
    const auto piece = largestPiece(img, bg, clip);
    if (!piece) return out;
    int x0 = 0, y0 = 0, x1 = img.width - 1, y1 = img.height - 1;
    if (clip) {
        x0 = std::clamp(int(std::floor(clip->left)), 0, img.width - 1), x1 = std::clamp(int(std::ceil(clip->right)), 0, img.width - 1);
        y0 = std::clamp(int(std::floor(clip->top)), 0, img.height - 1), y1 = std::clamp(int(std::ceil(clip->bottom)), 0, img.height - 1);
    }
    const int w = x1 - x0 + 1, h = y1 - y0 + 1;
    auto inMask = [&](int x, int y) { return piece->mask[size_t(y0 + y) * size_t(img.width) + size_t(x0 + x)] != 0; };
    // Outside: the background reached from the box's border (the piece's holes are not).
    std::vector<unsigned char> outside(size_t(w) * size_t(h), 0);
    std::deque<int> todo;
    auto seed = [&](int x, int y) {
        const size_t i = size_t(y) * size_t(w) + size_t(x);
        if (!outside[i] && !inMask(x, y)) outside[i] = 1, todo.push_back(int(i));
    };
    for (int x = 0; x < w; ++x) seed(x, 0), seed(x, h - 1);
    for (int y = 0; y < h; ++y) seed(0, y), seed(w - 1, y);
    while (!todo.empty()) {
        const int i = todo.front();
        todo.pop_front();
        const int x = i % w, y = i / w;
        if (x > 0) seed(x - 1, y);
        if (x < w - 1) seed(x + 1, y);
        if (y > 0) seed(x, y - 1);
        if (y < h - 1) seed(x, y + 1);
    }
    auto inside = [&](int x, int y) { return x >= 0 && y >= 0 && x < w && y < h && !outside[size_t(y) * size_t(w) + size_t(x)]; };
    auto isOut = [&](int x, int y) { return x >= 0 && y >= 0 && x < w && y < h && outside[size_t(y) * size_t(w) + size_t(x)]; };
    // Points against the box's own border are left out (the object cut by the box, not its outline).
    switch (side) {
    case OutlineSide::All:
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                if (!inside(x, y)) continue;
                const double X = x0 + x + 0.5, Y = y0 + y + 0.5;
                if (isOut(x - 1, y)) out.emplace_back(X - 0.5, Y);
                if (isOut(x + 1, y)) out.emplace_back(X + 0.5, Y);
                if (isOut(x, y - 1)) out.emplace_back(X, Y - 0.5);
                if (isOut(x, y + 1)) out.emplace_back(X, Y + 0.5);
            }
        break;
    case OutlineSide::Top:
    case OutlineSide::Bottom:
        for (int x = 1; x < w - 1; ++x) {
            const bool top = side == OutlineSide::Top;
            for (int k = 0; k < h; ++k) {
                const int y = top ? k : h - 1 - k;
                if (!inside(x, y)) continue;
                if (k > 0) out.emplace_back(x0 + x + 0.5, y0 + y + (top ? 0.0 : 1.0));
                break;
            }
        }
        break;
    case OutlineSide::Left:
    case OutlineSide::Right:
        for (int y = 1; y < h - 1; ++y) {
            const bool left = side == OutlineSide::Left;
            for (int k = 0; k < w; ++k) {
                const int x = left ? k : w - 1 - k;
                if (!inside(x, y)) continue;
                if (k > 0) out.emplace_back(x0 + x + (left ? 0.0 : 1.0), y0 + y + 0.5);
                break;
            }
        }
        break;
    }
    return out;
}

double SpaceEllipse::halfExtent(const ON_3dVector& dir) const
{
    const double p = dir * major, q = dir * minor;
    return std::sqrt(a * a * p * p + b * b * q * q);
}

double SpaceEllipse::lowest(const ON_3dVector& dir) const { return ON_3dVector(centre) * dir - halfExtent(dir); }

std::optional<SpaceEllipse> ellipseOnPlane(const Ellipse2d& img, const PixelRay& ray, const ON_Plane& plane)
{
    if (!(img.a > 0) || !(img.b > 0) || !plane.IsValid()) return std::nullopt;
    std::vector<ON_2dPoint> uv;
    const int n = 96;
    for (int i = 0; i < n; ++i) {
        const ON_Line r = ray(img.at(2 * kPi * i / n));
        double t = 0;
        if (!ON_Intersect(r, plane, &t)) return std::nullopt;
        const ON_3dPoint p = r.PointAt(t);
        if (!p.IsValid()) return std::nullopt;
        const ON_3dVector v = p - plane.origin;
        uv.emplace_back(v * plane.xaxis, v * plane.yaxis);
    }
    const auto e = fitEllipse(uv);
    if (!e) return std::nullopt;
    SpaceEllipse s;
    s.centre = plane.origin + e->cx * plane.xaxis + e->cy * plane.yaxis;
    s.normal = plane.zaxis;
    s.major = std::cos(e->angle) * plane.xaxis + std::sin(e->angle) * plane.yaxis;
    s.normal.Unitize(), s.major.Unitize();
    s.minor = ON_CrossProduct(s.normal, s.major);
    s.minor.Unitize();
    s.a = e->a, s.b = e->b;
    return s;
}

std::optional<double> solvePlaneOffset(const Ellipse2d& img, const PixelRay& ray, const ON_3dVector& normal0, double d0,
                                       const std::function<std::optional<double>(const SpaceEllipse&)>& rule)
{
    ON_3dVector normal = normal0;
    if (!normal.Unitize()) return std::nullopt;
    auto at = [&](double d) { return ellipseOnPlane(img, ray, ON_Plane(ON_3dPoint(d * normal), normal)); };
    auto g = [&](double d) -> std::optional<double> {
        const auto e = at(d);
        if (!e) return std::nullopt;
        return rule(*e);
    };
    const auto e0 = at(d0);
    if (!e0) return std::nullopt;
    const double size = std::max(e0->a, 1e-9);
    double a = d0, b = d0 + 0.05 * size;
    auto ga = g(a), gb = g(b);
    for (int i = 0; i < 16 && ga && gb; ++i) {
        if (std::fabs(*gb - *ga) < 1e-300) break;
        const double c = b - *gb * (b - a) / (*gb - *ga);
        if (!std::isfinite(c)) break;
        a = b, ga = gb, b = c, gb = g(b);
        if (gb && std::fabs(b - a) < 1e-9 * (std::fabs(b) + size)) return b;
    }
    if (gb && std::fabs(*gb) < 1e-6 * (std::fabs(b) + size)) return b;
    return std::nullopt;
}

std::optional<ShiftFit> fitShiftAlong(const SpaceEllipse& s, const ON_3dVector& dir0, const std::vector<ON_2dPoint>& pts,
                                      const std::function<ON_2dPoint(const ON_3dPoint&)>& project, double range, double inset)
{
    ON_3dVector dir = dir0;
    if (!dir.Unitize() || pts.size() < 5 || !(range > 0)) return std::nullopt;
    const int n = 180;
    const double cap = 2.0;
    // The drawing of the solid between the ellipse and it moved by t (a cylinder: convex): the convex hull of both
    // ellipses' drawings. Each point's signed distance to its border (outside > 0), less the inset.
    std::vector<ON_2dPoint> both(size_t(2 * n)), hull;
    auto residuals = [&](double t, std::vector<double>& d) {
        for (int i = 0; i < n; ++i) {
            const double u = 2 * kPi * i / n;
            const ON_3dPoint p = s.centre + s.a * std::cos(u) * s.major + s.b * std::sin(u) * s.minor;
            both[size_t(i)] = project(p);
            both[size_t(n + i)] = project(p + t * dir);
        }
        std::vector<ON_2dPoint> v = both;
        std::sort(v.begin(), v.end(), [](const ON_2dPoint& a, const ON_2dPoint& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
        auto cross = [](const ON_2dPoint& o, const ON_2dPoint& a, const ON_2dPoint& b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); };
        hull.assign(2 * v.size(), ON_2dPoint::Origin);
        size_t k = 0;
        for (size_t i = 0; i < v.size(); ++i) {
            while (k >= 2 && cross(hull[k - 2], hull[k - 1], v[i]) <= 0) --k;
            hull[k++] = v[i];
        }
        for (size_t i = v.size() - 1, lower = k + 1; i-- > 0;) {
            while (k >= lower && cross(hull[k - 2], hull[k - 1], v[i]) <= 0) --k;
            hull[k++] = v[i];
        }
        hull.resize(k);  // closed: the last is the first; counterclockwise in x right, y up terms
        d.assign(pts.size(), 0);
        for (size_t q = 0; q < pts.size(); ++q) {
            const ON_2dPoint& p = pts[q];
            double best = 1e300;
            bool inside = true;
            for (size_t i = 0; i + 1 < hull.size(); ++i) {
                const ON_2dPoint& a = hull[i];
                const ON_2dPoint& b = hull[i + 1];
                if (cross(a, b, p) < 0) inside = false;
                const double vx = b.x - a.x, vy = b.y - a.y, wx = p.x - a.x, wy = p.y - a.y;
                const double L = vx * vx + vy * vy;
                const double f = L > 0 ? std::clamp((wx * vx + wy * vy) / L, 0.0, 1.0) : 0.0;
                const double dx = wx - f * vx, dy = wy - f * vy;
                best = std::min(best, dx * dx + dy * dy);
            }
            d[q] = (inside ? -1 : 1) * std::sqrt(best) - inset;
        }
    };
    std::vector<double> d;
    auto cost = [&](double t) {
        residuals(t, d);
        double c = 0;
        for (double v : d) c += std::min(v * v, cap * cap);
        return c;
    };
    const int steps = 160;
    const double h = 2 * range / steps;
    double bestT = -range, bestC = 1e300;
    for (int i = 0; i <= steps; ++i) {
        const double t = -range + i * h;
        const double c = cost(t);
        if (c < bestC) bestC = c, bestT = t;
    }
    // Golden section round the best step.
    double lo = bestT - h, hi = bestT + h;
    const double g = (std::sqrt(5.0) - 1) / 2;
    double x1 = hi - g * (hi - lo), x2 = lo + g * (hi - lo), c1 = cost(x1), c2 = cost(x2);
    for (int i = 0; i < 40; ++i) {
        if (c1 < c2) hi = x2, x2 = x1, c2 = c1, x1 = hi - g * (hi - lo), c1 = cost(x1);
        else lo = x1, x1 = x2, c1 = c2, x2 = lo + g * (hi - lo), c2 = cost(x2);
    }
    ShiftFit f;
    f.offset = (lo + hi) / 2;
    residuals(f.offset, d);
    double sq = 0;
    for (double v : d)
        if (std::fabs(v) < cap) ++f.matched, sq += v * v;
    if (f.matched < 5) return std::nullopt;
    f.rms = std::sqrt(sq / f.matched);
    return f;
}

std::vector<CircleNormal> circleNormals(const Ellipse2d& img, const PixelRay& ray, const ON_3dPoint& through)
{
    std::vector<CircleNormal> out;
    ON_3dVector v = ray(ON_2dPoint(img.cx, img.cy)).Direction();
    if (!v.Unitize()) return out;
    ON_3dVector p1 = ON_CrossProduct(v, std::fabs(v.z) < 0.9 ? ON_3dVector(0, 0, 1) : ON_3dVector(1, 0, 0));
    p1.Unitize();
    const ON_3dVector p2 = ON_CrossProduct(v, p1);
    auto normalOf = [&](double th, double ph) { return -std::cos(th) * v + std::sin(th) * (std::cos(ph) * p1 + std::sin(ph) * p2); };
    auto round = [&](double th, double ph) {
        const auto e = ellipseOnPlane(img, ray, ON_Plane(through, normalOf(th, ph)));
        return e && e->a > 0 ? e->b / e->a : 0.0;
    };
    const double deg = kPi / 180;
    struct Cand {
        double th, ph, r;
    };
    std::vector<Cand> grid;
    grid.push_back({0, 0, round(0, 0)});
    for (double th = 2 * deg; th < 88.5 * deg; th += 2 * deg)
        for (double ph = 0; ph < 2 * kPi - 1e-9; ph += 4 * deg) grid.push_back({th, ph, round(th, ph)});
    std::sort(grid.begin(), grid.end(), [](const Cand& a, const Cand& b) { return a.r > b.r; });
    std::vector<Cand> peaks;
    for (const Cand& c : grid) {
        if (peaks.size() >= 2) break;
        bool far = true;
        for (const Cand& p : peaks)
            if (ON_3dVector::DotProduct(normalOf(c.th, c.ph), normalOf(p.th, p.ph)) > std::cos(12 * deg)) far = false;
        if (far && c.r > 0) peaks.push_back(c);
    }
    for (Cand c : peaks) {
        // Refined in steps on the direction itself (no trouble at the pole).
        ON_3dVector n = normalOf(c.th, c.ph);
        n.Unitize();
        double best = c.r;
        auto roundN = [&](const ON_3dVector& m) {
            const auto e = ellipseOnPlane(img, ray, ON_Plane(through, m));
            return e && e->a > 0 ? e->b / e->a : 0.0;
        };
        for (double step = 2 * deg; step > 0.001 * deg; step /= 2) {
            bool moved = true;
            for (int guard = 0; moved && guard < 200; ++guard) {
                moved = false;
                ON_3dVector q1 = ON_CrossProduct(n, std::fabs(n.z) < 0.9 ? ON_3dVector(0, 0, 1) : ON_3dVector(1, 0, 0));
                q1.Unitize();
                const ON_3dVector q2 = ON_CrossProduct(n, q1);
                for (const ON_3dVector& d : {q1, -q1, q2, -q2}) {
                    ON_3dVector m = n + std::tan(step) * d;
                    m.Unitize();
                    const double r = roundN(m);
                    if (r > best + 1e-13) {
                        n = m, best = r, moved = true;
                        break;
                    }
                }
            }
        }
        if (n * v > 0) n = -n;  // facing the camera
        bool same = false;
        for (const CircleNormal& o : out)
            if (std::fabs(ON_3dVector::DotProduct(o.normal, n)) > std::cos(3 * deg)) same = true;
        if (!same) out.push_back({n, best});
    }
    std::sort(out.begin(), out.end(), [](const CircleNormal& a, const CircleNormal& b) { return a.roundness > b.roundness; });
    // A second normal much less round than the first is no circle's.
    if (out.size() == 2 && out[1].roundness < out[0].roundness - 0.02) out.pop_back();
    return out;
}

}  // namespace dn

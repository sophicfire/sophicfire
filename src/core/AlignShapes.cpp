// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/AlignShapes.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <complex>
#include <map>
#include <set>

namespace dn {

namespace {

constexpr double kTwoPi = 2 * ON_PI;

std::string lowerOf(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

// Angle a brought within (-pi, pi].
double wrapPi(double a)
{
    while (a > ON_PI) a -= kTwoPi;
    while (a <= -ON_PI) a += kTwoPi;
    return a;
}

// A triangle wave of period 1 and height 1, starting at 0 going up (a zigzag).
double triangle(double u) { return 2.0 / ON_PI * std::asin(std::clamp(std::sin(kTwoPi * u), -1.0, 1.0)); }

// The spread of points: eigenvalues (largest first) and their directions.
bool spread(const std::vector<ON_3dPoint>& pts, ON_3dPoint& c, double e[3], ON_3dVector E[3])
{
    if (pts.empty()) return false;
    c = ON_3dPoint(0, 0, 0);
    for (const auto& p : pts) c += p;
    c = c / double(pts.size());
    double xx = 0, yy = 0, zz = 0, xy = 0, yz = 0, zx = 0;
    for (const auto& p : pts) {
        const ON_3dVector d = p - c;
        xx += d.x * d.x, yy += d.y * d.y, zz += d.z * d.z, xy += d.x * d.y, yz += d.y * d.z, zx += d.z * d.x;
    }
    double ev[3];
    ON_3dVector EV[3];
    if (!ON_Sym3x3EigenSolver(xx, yy, zz, xy, yz, zx, &ev[0], EV[0], &ev[1], EV[1], &ev[2], EV[2])) return false;
    int idx[3] = {0, 1, 2};
    std::sort(idx, idx + 3, [&](int a, int b) { return ev[a] > ev[b]; });
    for (int i = 0; i < 3; ++i) e[i] = ev[idx[i]], E[i] = EV[idx[i]], E[i].Unitize();
    return true;
}

// The phase that moves evenly spaced angles (start + step * i) least from the points' own angles.
double bestStart(const std::vector<double>& own, double step)
{
    std::complex<double> s(0, 0);
    for (size_t i = 0; i < own.size(); ++i) s += std::polar(1.0, own[i] - step * double(i));
    return std::abs(s) > 1e-12 ? std::arg(s) : (own.empty() ? 0 : own[0]);
}

// Angles along the order, each the last one plus the turn to it (so an arc's run is continuous).
std::vector<double> unwrapped(const std::vector<ON_2dPoint>& q, const ON_2dPoint& c)
{
    std::vector<double> a;
    for (size_t i = 0; i < q.size(); ++i) {
        const double raw = std::atan2(q[i].y - c.y, q[i].x - c.x);
        a.push_back(i == 0 ? raw : a.back() + wrapPi(raw - a.back()));
    }
    return a;
}

}  // namespace

const char* alignShapeName(AlignShape s)
{
    switch (s) {
    case AlignShape::Circle: return "Circle";
    case AlignShape::Ellipse: return "Ellipse";
    case AlignShape::Polygon: return "Polygon";
    case AlignShape::Wave: return "Wave";
    case AlignShape::ZigZag: return "ZigZag";
    }
    return "Circle";
}

std::optional<AlignShape> alignShapeNamed(const std::string& s)
{
    const std::string t = lowerOf(s);
    if (t.empty()) return std::nullopt;
    for (AlignShape k : {AlignShape::Circle, AlignShape::Ellipse, AlignShape::Polygon, AlignShape::Wave, AlignShape::ZigZag})
        if (lowerOf(alignShapeName(k)).rfind(t, 0) == 0) return k;
    if (t == "hexagon") return AlignShape::Polygon;
    if (t == "zig" || t == "zig-zag" || t == "zig_zag") return AlignShape::ZigZag;
    return std::nullopt;
}

bool bestFitPlane(const std::vector<ON_3dPoint>& pts, ON_3dPoint& centre, ON_3dVector& normal)
{
    if (pts.size() < 3) return false;
    double e[3];
    ON_3dVector E[3];
    if (!spread(pts, centre, e, E)) return false;
    // On a line: the second spread is tiny next to the first.
    if (!(e[1] > 1e-12 * std::max(1.0, e[0])) || e[1] < 1e-8 * e[0]) return false;
    normal = E[2];
    return normal.Unitize();
}

bool fitCircle2d(const std::vector<ON_2dPoint>& p, ON_2dPoint& centre, double& radius)
{
    if (p.size() < 3) return false;
    // Least squares of x^2 + y^2 + D x + E y + F = 0, about the points' middle (better conditioned).
    ON_2dPoint m(0, 0);
    for (const auto& q : p) m += q;
    m = m / double(p.size());
    double Sxx = 0, Sxy = 0, Syy = 0, Sx = 0, Sy = 0, Sxz = 0, Syz = 0, Sz = 0;
    const double n = double(p.size());
    for (const auto& q0 : p) {
        const double x = q0.x - m.x, y = q0.y - m.y, z = x * x + y * y;
        Sxx += x * x, Sxy += x * y, Syy += y * y, Sx += x, Sy += y, Sxz += x * z, Syz += y * z, Sz += z;
    }
    // Normal equations for (D, E, F).
    double A[3][4] = {{Sxx, Sxy, Sx, -Sxz}, {Sxy, Syy, Sy, -Syz}, {Sx, Sy, n, -Sz}};
    for (int c = 0; c < 3; ++c) {
        int piv = c;
        for (int r = c + 1; r < 3; ++r)
            if (std::abs(A[r][c]) > std::abs(A[piv][c])) piv = r;
        if (std::abs(A[piv][c]) < 1e-14 * std::max(1.0, Sxx + Syy)) return false;
        for (int k = 0; k < 4; ++k) std::swap(A[c][k], A[piv][k]);
        for (int r = 0; r < 3; ++r) {
            if (r == c) continue;
            const double f = A[r][c] / A[c][c];
            for (int k = c; k < 4; ++k) A[r][k] -= f * A[c][k];
        }
    }
    const double D = A[0][3] / A[0][0], E = A[1][3] / A[1][1], F = A[2][3] / A[2][2];
    const double cx = -D / 2, cy = -E / 2, r2 = cx * cx + cy * cy - F;
    if (!(r2 > 0) || !std::isfinite(r2)) return false;
    centre = ON_2dPoint(cx + m.x, cy + m.y);
    radius = std::sqrt(r2);
    // A nearly straight run gives a huge circle: refuse it (the points lie on a line).
    double ext = 0;
    for (const auto& q : p) ext = std::max(ext, q.DistanceTo(m));
    return radius < 1e4 * std::max(ext, 1e-12);
}

std::vector<int> orderPoints(const std::vector<ON_3dPoint>& pts, const std::vector<std::pair<int, int>>& links, bool& closed)
{
    const int n = int(pts.size());
    closed = false;
    std::vector<int> order;
    if (n == 0) return order;
    // By the links: every point two neighbours (a loop) or a chain with two ends.
    std::vector<std::set<int>> nb(static_cast<size_t>(n));
    for (auto [a, b] : links)
        if (a >= 0 && b >= 0 && a < n && b < n && a != b) nb[size_t(a)].insert(b), nb[size_t(b)].insert(a);
    int ends = 0, start = 0;
    bool fine = n >= 2;
    for (int i = 0; i < n; ++i) {
        const size_t d = nb[size_t(i)].size();
        if (d == 1) {
            if (ends == 0) start = i;
            ++ends;
        } else if (d != 2) {
            fine = false;
        }
    }
    if (fine && (ends == 0 || ends == 2)) {
        std::vector<char> seen(size_t(n), 0);
        int cur = start, prev = -1;
        while (cur >= 0 && !seen[size_t(cur)]) {
            seen[size_t(cur)] = 1;
            order.push_back(cur);
            int next = -1;
            for (int w : nb[size_t(cur)])
                if (w != prev && !seen[size_t(w)]) {
                    next = w;
                    break;
                }
            prev = cur, cur = next;
        }
        if (int(order.size()) == n) {
            closed = ends == 0 && n >= 3;
            return order;
        }
        order.clear();
    }
    // No usable links: by angle round the middle (a loop, or an arc when one gap is much wider than the rest), or along
    // the main direction (points on a line).
    ON_3dPoint c;
    ON_3dVector z;
    std::vector<int> idx(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) idx[size_t(i)] = i;
    if (bestFitPlane(pts, c, z)) {
        ON_Plane pl(c, z);
        std::vector<double> ang(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i) {
            double x = 0, y = 0;
            pl.ClosestPointTo(pts[size_t(i)], &x, &y);
            ang[size_t(i)] = std::atan2(y, x);
        }
        std::sort(idx.begin(), idx.end(), [&](int a, int b) { return ang[size_t(a)] < ang[size_t(b)]; });
        size_t gapAt = 0;
        double gap = -1;
        for (size_t i = 0; i < idx.size(); ++i) {
            const double a0 = ang[size_t(idx[i])], a1 = ang[size_t(idx[(i + 1) % idx.size()])];
            double g = a1 - a0;
            if (i + 1 == idx.size()) g += kTwoPi;
            if (g > gap) gap = g, gapAt = i;
        }
        const double usual = kTwoPi / double(n);
        if (gap > std::max(3 * usual, ON_PI / 2)) {
            std::rotate(idx.begin(), idx.begin() + long(gapAt + 1) % long(n), idx.end());
            closed = false;
        } else {
            closed = n >= 3;
        }
        return idx;
    }
    double e[3];
    ON_3dVector E[3];
    if (spread(pts, c, e, E)) {
        const ON_3dVector d = E[0];
        std::sort(idx.begin(), idx.end(), [&](int a, int b) { return (pts[size_t(a)] - c) * d < (pts[size_t(b)] - c) * d; });
    }
    return idx;
}

AlignShapeResult alignToShape(const std::vector<ON_3dPoint>& P, bool closed, const AlignShapeOptions& o, const ON_3dVector& fallbackNormal)
{
    AlignShapeResult r;
    r.closed = closed;
    const size_t n = P.size();
    const bool waveLike = o.shape == AlignShape::Wave || o.shape == AlignShape::ZigZag;
    if (n < 2 || (n < 3 && !(waveLike && !closed))) {
        r.why = closed || !waveLike ? "Pick three or more vertices (a loop or a run of them)." : "Pick two or more vertices.";
        return r;
    }
    // The plane the points lie in best; z turned so a loop runs anticlockwise round it.
    ON_3dPoint centre;
    ON_3dVector z;
    bool planar = bestFitPlane(P, centre, z);
    if (planar && waveLike && !closed) {
        // A run along (nearly) one line: its fitted plane is only noise across the line (an edge row of a box gave a
        // twisted wave), so the line's direction and the surface's normal decide instead.
        double e[3];
        ON_3dVector E[3];
        ON_3dPoint c;
        if (spread(P, c, e, E) && e[1] < 1e-4 * e[0]) planar = false;
    }
    // Card FIT-D: a plane normal given: the shape's plane is square to it, through the points' middle (or the centre
    // given).
    if (ON_3dVector gn = o.normal; o.hasNormal && !waveLike && gn.Unitize()) {
        if (!planar) {
            centre = ON_3dPoint(0, 0, 0);
            for (const auto& p : P) centre += p / double(n);
        }
        z = (planar && z * gn < 0) ? -gn : gn;
        if (o.hasCentre) centre = centre - ((centre - o.centre) * z) * z;
        planar = true;
    }
    ON_3dVector lineDir = ON_3dVector::XAxis;
    if (!planar) {
        if (closed || !waveLike) {
            r.why = "The vertices lie on a line: a circle, an ellipse or a polygon needs them spread in a plane (Target=Line lines them up).";
            return r;
        }
        double e[3];
        ON_3dVector E[3];
        // The eigen solver can refuse points exactly on a line (its E then unset): the run's ends give the line then.
        const bool solved = spread(P, centre, e, E);
        lineDir = solved ? E[0] : ON_3dVector::ZeroVector;
        if (!lineDir.IsValid() || !lineDir.Unitize()) {
            centre = ON_3dPoint(0, 0, 0);
            for (const auto& p : P) centre += p / double(n);
            lineDir = P[n - 1] - P[0];
            if (!lineDir.Unitize()) lineDir = ON_3dVector::XAxis;
        }
        z = ON_3dVector::ZeroVector;
        if (o.rowNormal.IsValid() && !o.rowNormal.IsZero()) z = o.rowNormal - (o.rowNormal * lineDir) * lineDir;
        if (!z.Unitize()) z = fallbackNormal - (fallbackNormal * lineDir) * lineDir;
        if (!z.Unitize()) z = lineDir.Perpendicular(lineDir), z.Unitize();
    }
    ON_3dVector x = P[0] - centre;
    x = x - (x * z) * z;
    if (!x.Unitize()) x = z.Perpendicular(z), x.Unitize();
    ON_Plane pl(centre, x, ON_CrossProduct(z, x));
    std::vector<ON_2dPoint> q(n);
    for (size_t i = 0; i < n; ++i) {
        double u = 0, v = 0;
        pl.ClosestPointTo(P[i], &u, &v);
        q[i] = ON_2dPoint(u, v);
    }
    if (planar) {
        double area = 0;  // signed, the chain closed back to its start
        for (size_t i = 0; i < n; ++i) {
            const ON_2dPoint &a = q[i], &b = q[(i + 1) % n];
            area += a.x * b.y - b.x * a.y;
        }
        if (area < 0) {
            pl = ON_Plane(centre, x, -ON_CrossProduct(z, x));  // y the other way: z flipped
            pl.zaxis = -z;
            pl.UpdateEquation();
            for (auto& p : q) p.y = -p.y;
        }
    }
    r.plane = pl;
    auto at = [&](double u, double v, double w = 0) { return pl.origin + pl.xaxis * u + pl.yaxis * v + pl.zaxis * w; };

    // ---- a wave or zigzag along an open chain: a line through the points, offset sideways (or out of the plane)
    if (waveLike && !closed) {
        ON_3dVector d = planar ? ON_3dVector(P[n - 1] - P[0]) : lineDir;
        if (planar) {  // the main direction in the plane, pointing from the first point to the last
            double e[3];
            ON_3dVector E[3];
            ON_3dPoint c;
            spread(P, c, e, E);
            d = E[0] - (E[0] * pl.zaxis) * pl.zaxis;
            if ((P[n - 1] - P[0]) * d < 0) d = -d;
        } else if ((P[n - 1] - P[0]) * d < 0) {
            d = -d;
        }
        if (!d.Unitize()) {
            r.why = "The first and last vertices are at one place.";
            return r;
        }
        const double t0 = (P[0] - centre) * d, t1 = (P[n - 1] - centre) * d;
        const double len = t1 - t0;
        if (!(len > 0)) {
            r.why = "The vertices do not run along a line from the first to the last.";
            return r;
        }
        ON_3dVector side = o.alongNormal ? ON_3dVector(pl.zaxis) : ON_CrossProduct(pl.zaxis, d);
        side.Unitize();
        const int count = o.count > 0 ? o.count : 3;
        const double amp = o.amplitude != 0 ? o.amplitude : 0.1 * len;
        r.points.resize(n);
        for (size_t i = 0; i < n; ++i) {
            const double t = o.even ? double(i) / double(n - 1) : std::clamp(((P[i] - centre) * d - t0) / len, 0.0, 1.0);
            const double f = o.shape == AlignShape::Wave ? std::sin(kTwoPi * count * t) : triangle(count * t + 0.25);  // a zigzag: its corners on the points
            r.points[i] = centre + d * (t0 + t * len) + side * (amp * f);
        }
        r.amplitude = amp, r.count = count, r.radius = len;
        r.ok = true;
        return r;
    }

    // ---- round shapes: the circle through the points first (its centre is the shape's centre)
    ON_2dPoint c2;
    double rad = 0;
    if (!fitCircle2d(q, c2, rad)) {
        r.why = "No circle fits the vertices (they lie on a line).";
        return r;
    }
    // Card 76L-1: a centre given (Center=x,y,z): it, taken onto the plane, rather than the fitted one.
    if (o.hasCentre) {
        double u = 0, v = 0;
        pl.ClosestPointTo(o.centre, &u, &v);
        c2 = ON_2dPoint(u, v);
        if (!(o.radius > 0)) {
            rad = 0;
            for (const auto& p : q) rad += std::hypot(p.x - u, p.y - v);
            rad /= double(n);
        }
    }
    // Ellipse on a loop: centred on the points' middle (a fitted circle's centre is off for a long ellipse).
    else if (o.shape == AlignShape::Ellipse && closed) {
        c2 = ON_2dPoint(0, 0);
        for (const auto& p : q) c2 += p;
        c2 = c2 / double(n);
    }
    pl.origin = at(c2.x, c2.y);
    for (auto& p : q) p = ON_2dPoint(p.x - c2.x, p.y - c2.y);
    {
        // x towards the first point again (from the shape's centre)
        const double a0 = std::atan2(q[0].y, q[0].x);
        pl.Rotate(a0, pl.zaxis, pl.origin);
        for (auto& p : q) {
            const double cx = p.x * std::cos(-a0) - p.y * std::sin(-a0), cy = p.x * std::sin(-a0) + p.y * std::cos(-a0);
            p = ON_2dPoint(cx, cy);
        }
    }
    r.plane = pl;
    const ON_2dPoint O(0, 0);
    // An open arc runs the way its points go (clockwise too): its angles are taken as they unwrap.
    const std::vector<double> own = unwrapped(q, O);
    // The angle each point goes to on a round base (circle, polygon corners' circle, wave's circle).
    auto angles = [&]() {
        std::vector<double> a(n);
        if (closed) {
            const double step = kTwoPi / double(n);
            const double s = o.even ? bestStart(own, step) : 0;
            for (size_t i = 0; i < n; ++i) a[i] = o.even ? s + step * double(i) : own[i];
        } else {
            for (size_t i = 0; i < n; ++i) a[i] = o.even ? own.front() + (own.back() - own.front()) * double(i) / double(n - 1) : own[i];
        }
        return a;
    };
    const double R = o.radius > 0 ? o.radius : rad;
    r.points.resize(n);
    switch (o.shape) {
    case AlignShape::Circle: {
        const auto a = angles();
        for (size_t i = 0; i < n; ++i) r.points[i] = pl.PointAt(R * std::cos(a[i]), R * std::sin(a[i]));
        r.radius = r.radius2 = R;
        break;
    }
    case AlignShape::Ellipse: {
        // The long axis: the points' main spread (a loop), else the plane's x; turned by Rotate.
        double a = R, b = R, alpha = 0;
        if (closed) {
            double sxx = 0, syy = 0, sxy = 0;
            for (const auto& p : q) sxx += p.x * p.x, syy += p.y * p.y, sxy += p.x * p.y;
            sxx /= double(n), syy /= double(n), sxy /= double(n);
            const double tr = sxx + syy, det = sxx * syy - sxy * sxy;
            const double l1 = tr / 2 + std::sqrt(std::max(0.0, tr * tr / 4 - det)), l2 = std::max(0.0, tr - l1);
            alpha = 0.5 * std::atan2(2 * sxy, sxx - syy);
            a = std::sqrt(2 * l1), b = std::sqrt(2 * l2);
            if (o.radius > 0 && a > 0) b *= o.radius / a, a = o.radius;
        }
        if (o.ratio > 0) b = a * o.ratio;
        else if (!closed) b = 0.6 * a;
        if (!(b > 1e-9 * std::max(1.0, a))) {
            r.why = "The ellipse is flat (the vertices lie nearly on a line): give Ratio=.";
            return r;
        }
        alpha += o.rotate * ON_PI / 180.0;
        const double ca = std::cos(alpha), sa = std::sin(alpha);
        // Each point's own parameter on the ellipse (its angle squashed).
        std::vector<double> t(n);
        for (size_t i = 0; i < n; ++i) {
            const double u = q[i].x * ca + q[i].y * sa, v = -q[i].x * sa + q[i].y * ca;
            const double raw = std::atan2(v / b, u / a);
            t[i] = i == 0 ? raw : t[i - 1] + wrapPi(raw - t[i - 1]);
        }
        std::vector<double> use(n);
        if (closed) {
            const double step = kTwoPi / double(n);
            const double s = o.even ? bestStart(t, step) : 0;
            for (size_t i = 0; i < n; ++i) use[i] = o.even ? s + step * double(i) : t[i];
        } else {
            for (size_t i = 0; i < n; ++i) use[i] = o.even ? t.front() + (t.back() - t.front()) * double(i) / double(n - 1) : t[i];
        }
        for (size_t i = 0; i < n; ++i) {
            const double u = a * std::cos(use[i]), v = b * std::sin(use[i]);
            r.points[i] = pl.PointAt(u * ca - v * sa, u * sa + v * ca);
        }
        r.radius = a, r.radius2 = b;
        break;
    }
    case AlignShape::Polygon: {
        const int k = std::max(3, o.sides);
        const double beta0 = o.rotate * ON_PI / 180.0;  // a corner at the first point (turned by Rotate)
        std::vector<ON_2dPoint> V(size_t(k) + 1);
        for (int j = 0; j <= k; ++j) V[size_t(j)] = ON_2dPoint(R * std::cos(beta0 + kTwoPi * j / k), R * std::sin(beta0 + kTwoPi * j / k));
        // A place on the outline: u in corners (0 .. k), linear along each side.
        auto onOutline = [&](double u) {
            u = std::fmod(u, double(k));
            if (u < 0) u += k;
            const int j = std::min(k - 1, int(std::floor(u)));
            const double f = u - j;
            const ON_2dPoint &A = V[size_t(j)], &B = V[size_t(j + 1)];
            return ON_2dPoint(A.x + (B.x - A.x) * f, A.y + (B.y - A.y) * f);
        };
        // The outline's place a ray from the centre at angle th meets.
        auto byAngle = [&](double th) {
            double rel = (th - beta0) / kTwoPi * k;
            rel = std::fmod(rel, double(k));
            if (rel < 0) rel += k;
            const int j = std::min(k - 1, int(std::floor(rel)));
            const ON_2dPoint &A = V[size_t(j)], &B = V[size_t(j + 1)];
            const ON_2dVector d(std::cos(th), std::sin(th)), e(B.x - A.x, B.y - A.y);
            const double den = d.x * e.y - d.y * e.x;  // cross(d, e)
            if (std::abs(den) < 1e-15) return double(j);
            // A + e f on the ray: cross(d, A + e f) = 0.
            const double f = -(d.x * A.y - d.y * A.x) / den;
            return j + std::clamp(f, 0.0, 1.0);
        };
        if (o.even) {
            std::vector<double> u(n);
            if (closed) {
                const double u0 = byAngle(own[0]);
                for (size_t i = 0; i < n; ++i) u[i] = u0 + double(k) * double(i) / double(n);
            } else {
                // From the first point's place to the last's, the way the chain runs.
                const double u0 = byAngle(own.front());
                double span = (own.back() - own.front()) / kTwoPi * k;
                for (size_t i = 0; i < n; ++i) u[i] = u0 + span * double(i) / double(n - 1);
            }
            for (size_t i = 0; i < n; ++i) {
                const ON_2dPoint p = onOutline(u[i]);
                r.points[i] = pl.PointAt(p.x, p.y);
            }
        } else {
            for (size_t i = 0; i < n; ++i) {
                const ON_2dPoint p = onOutline(byAngle(own[i]));
                r.points[i] = pl.PointAt(p.x, p.y);
            }
        }
        r.radius = r.radius2 = R;
        r.count = k;
        break;
    }
    case AlignShape::Wave:
    case AlignShape::ZigZag: {
        // Round a loop: the circle, pushed out and in (or up and down) count times.
        const auto a = angles();
        const int count = o.count > 0 ? o.count : 4;
        const double amp = o.amplitude != 0 ? o.amplitude : 0.1 * R;
        for (size_t i = 0; i < n; ++i) {
            const double u = (a[i] - a[0]) / kTwoPi * count;
            const double f = o.shape == AlignShape::Wave ? std::sin(kTwoPi * u) : triangle(u + 0.25);
            const double rr = o.alongNormal ? R : R + amp * f;
            r.points[i] = pl.PointAt(rr * std::cos(a[i]), rr * std::sin(a[i])) + (o.alongNormal ? pl.zaxis * (amp * f) : ON_3dVector::ZeroVector);
        }
        r.radius = r.radius2 = R;
        r.amplitude = amp, r.count = count;
        break;
    }
    }
    r.ok = true;
    return r;
}

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "DrawPartials.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "core/ArcMath.h"
#include "core/ControlPoints.h"
#include "core/CurveMath.h"
#include "core/CurveTools.h"

namespace dn {

namespace {

struct V2 {
    double x = 0, y = 0;
};
V2 operator-(V2 a, V2 b) { return {a.x - b.x, a.y - b.y}; }
V2 operator+(V2 a, V2 b) { return {a.x + b.x, a.y + b.y}; }
V2 operator*(double s, V2 a) { return {s * a.x, s * a.y}; }
double dot(V2 a, V2 b) { return a.x * b.x + a.y * b.y; }
double len(V2 a) { return std::sqrt(dot(a, a)); }
V2 perp(V2 a) { return {-a.y, a.x}; }

// Solves A x = b (n x n, row major) by elimination with partial pivoting; false when singular.
bool solve(std::vector<double> A, std::vector<double>& b, int n)
{
    for (int c = 0; c < n; ++c) {
        int p = c;
        for (int r = c + 1; r < n; ++r)
            if (std::abs(A[size_t(r * n + c)]) > std::abs(A[size_t(p * n + c)])) p = r;
        if (std::abs(A[size_t(p * n + c)]) < 1e-300) return false;
        if (p != c) {
            for (int k = 0; k < n; ++k) std::swap(A[size_t(c * n + k)], A[size_t(p * n + k)]);
            std::swap(b[size_t(c)], b[size_t(p)]);
        }
        for (int r = c + 1; r < n; ++r) {
            const double f = A[size_t(r * n + c)] / A[size_t(c * n + c)];
            if (f == 0) continue;
            for (int k = c; k < n; ++k) A[size_t(r * n + k)] -= f * A[size_t(c * n + k)];
            b[size_t(r)] -= f * b[size_t(c)];
        }
    }
    for (int r = n - 1; r >= 0; --r) {
        double s = b[size_t(r)];
        for (int k = r + 1; k < n; ++k) s -= A[size_t(r * n + k)] * b[size_t(k)];
        b[size_t(r)] = s / A[size_t(r * n + r)];
    }
    return true;
}

// The tangent-circle problem in the plane's coordinates.
struct TangentProblem {
    const ON_Plane& plane;
    const std::vector<TangentPick>& picks;
    std::optional<double> radius;

    V2 to2(const ON_3dPoint& p) const
    {
        const ON_3dVector d = p - plane.origin;
        return {d * plane.xaxis, d * plane.yaxis};
    }
    V2 dir2(const ON_3dVector& d) const { return {d * plane.xaxis, d * plane.yaxis}; }
    int curves() const
    {
        int k = 0;
        for (const auto& p : picks) k += p.curve ? 1 : 0;
        return k;
    }
    int unknowns() const { return 2 + (radius ? 0 : 1) + curves(); }
    // x: centre (2), radius (unless given), a parameter per curve.
    std::vector<double> residual(const std::vector<double>& x) const
    {
        const V2 c{x[0], x[1]};
        const double r = radius ? *radius : x[2];
        size_t k = radius ? 2 : 3;
        std::vector<double> f;
        for (const auto& p : picks) {
            if (!p.curve) {
                f.push_back(len(c - to2(p.at)) - r);
                continue;
            }
            ON_3dPoint P;
            ON_3dVector D;
            p.curve->Ev1Der(x[k++], P, D);
            const V2 q = to2(P);
            V2 t = dir2(D);
            const double tl = len(t);
            if (tl > 0) t = (1 / tl) * t;
            f.push_back(len(c - q) - r);
            f.push_back(dot(c - q, t));
        }
        return f;
    }
};

double maxAbs(const std::vector<double>& f)
{
    double m = 0;
    for (double v : f) m = std::max(m, std::abs(v));
    return m;
}

// Newton's method from x (damped); true when it converges to within `tol`.
bool newton(const TangentProblem& pb, std::vector<double>& x, double scale, double tol)
{
    const int n = pb.unknowns();
    std::vector<double> f = pb.residual(x);
    for (int it = 0; it < 80; ++it) {
        const double err = maxAbs(f);
        if (err < tol * 1e-3) return true;
        std::vector<double> J(size_t(n * n));
        for (int j = 0; j < n; ++j) {
            std::vector<double> xh = x;
            const double h = 1e-7 * std::max(1.0, std::abs(x[size_t(j)]) + scale * (j < 3 ? 1 : 0));
            xh[size_t(j)] += h;
            const std::vector<double> fh = pb.residual(xh);
            for (int i = 0; i < n; ++i) J[size_t(i * n + j)] = (fh[size_t(i)] - f[size_t(i)]) / h;
        }
        std::vector<double> step(f.begin(), f.end());
        if (!solve(J, step, n)) return false;
        double lambda = 1;
        bool better = false;
        for (int k = 0; k < 20; ++k, lambda *= 0.5) {
            std::vector<double> xn = x;
            for (int i = 0; i < n; ++i) xn[size_t(i)] -= lambda * step[size_t(i)];
            const std::vector<double> fn = pb.residual(xn);
            if (maxAbs(fn) < err) {
                x = xn, f = fn, better = true;
                break;
            }
        }
        if (!better) return maxAbs(f) < tol * 1e-2;
    }
    return maxAbs(f) < tol * 1e-2;
}

// Where two lines (point + direction) cross, if they do.
std::optional<V2> crossLines(V2 p, V2 u, V2 q, V2 v)
{
    const double d = u.x * v.y - u.y * v.x;
    if (std::abs(d) < 1e-12) return std::nullopt;
    const V2 w = q - p;
    const double s = (w.x * v.y - w.y * v.x) / d;
    return p + s * u;
}

// Points at distance r from p on the line (q, unit u).
std::vector<V2> lineCircle2(V2 q, V2 u, V2 p, double r)
{
    const V2 w = q - p;
    const double b = dot(w, u), c = dot(w, w) - r * r, disc = b * b - c;
    if (disc < 0) return {};
    const double s = std::sqrt(disc);
    return {q + (-b - s) * u, q + (-b + s) * u};
}

std::vector<V2> circleCircle2(V2 a, double ra, V2 b, double rb)
{
    const double d = len(b - a);
    if (d < 1e-12 || d > ra + rb || d < std::abs(ra - rb)) return {};
    const double x = (d * d + ra * ra - rb * rb) / (2 * d), h = std::sqrt(std::max(0.0, ra * ra - x * x));
    const V2 u = (1 / d) * (b - a);
    return {a + x * u + h * perp(u), a + x * u - h * perp(u)};
}

std::optional<std::pair<V2, double>> circle3(V2 a, V2 b, V2 c)
{
    const double d = 2 * (a.x * (b.y - c.y) + b.x * (c.y - a.y) + c.x * (a.y - b.y));
    if (std::abs(d) < 1e-14) return std::nullopt;
    const double A = dot(a, a), B = dot(b, b), C = dot(c, c);
    const V2 o{(A * (b.y - c.y) + B * (c.y - a.y) + C * (a.y - b.y)) / d, (A * (c.x - b.x) + B * (a.x - c.x) + C * (b.x - a.x)) / d};
    return std::make_pair(o, len(a - o));
}

bool inDomain(const ON_Curve& c, double t)
{
    if (ON_LineCurve::Cast(&c)) return true;  // a line is touched anywhere along it
    const ON_Interval d = c.Domain();
    const double m = 1e-6 * d.Length();
    return t >= d.Min() - m && t <= d.Max() + m;
}

}  // namespace

std::optional<ON_Circle> tangentCircle(const std::vector<TangentPick>& picks, std::optional<double> radius,
                                       const ON_Plane& plane, double tol, std::vector<ON_3dPoint>* touch)
{
    const size_t want = radius ? 2 : 3;
    if (picks.size() != want || (radius && *radius <= tol)) return std::nullopt;
    TangentProblem pb{plane, picks, radius};
    // Each pick: its parameter near the pick, the point there, and the tangent and normal there (in the plane).
    struct Near {
        double t = 0;
        V2 q, u, n;
    };
    std::vector<Near> near;
    double scale = 0;
    for (const auto& p : picks) {
        Near e;
        if (p.curve) {
            e.t = closestParameter(*p.curve, p.at);
            ON_3dPoint P;
            ON_3dVector D;
            p.curve->Ev1Der(e.t, P, D);
            e.q = pb.to2(P);
            e.u = pb.dir2(D);
            const double l = len(e.u);
            if (l <= 0) return std::nullopt;
            e.u = (1 / l) * e.u;
            e.n = perp(e.u);
        } else {
            e.q = pb.to2(p.at);
        }
        near.push_back(e);
    }
    for (size_t i = 0; i < near.size(); ++i)
        for (size_t j = i + 1; j < near.size(); ++j) scale = std::max(scale, len(near[i].q - near[j].q));
    if (radius) scale = std::max(scale, *radius);
    scale = std::max(scale, 1.0);

    // Starting guesses for the centre (and radius).
    std::vector<std::pair<V2, double>> starts;
    if (radius) {
        const double r = *radius;
        const Near &a = near[0], &b = near[1];
        const bool ca = picks[0].curve, cb = picks[1].curve;
        for (double sa : {1.0, -1.0})
            for (double sb : {1.0, -1.0}) {
                if (ca && cb) {
                    if (auto o = crossLines(a.q + (sa * r) * a.n, a.u, b.q + (sb * r) * b.n, b.u)) starts.push_back({*o, r});
                } else if (ca && sb > 0) {
                    for (V2 o : lineCircle2(a.q + (sa * r) * a.n, a.u, b.q, r)) starts.push_back({o, r});
                } else if (cb && sa > 0) {
                    for (V2 o : lineCircle2(b.q + (sb * r) * b.n, b.u, a.q, r)) starts.push_back({o, r});
                }
            }
        if (!ca && !cb)
            for (V2 o : circleCircle2(a.q, r, b.q, r)) starts.push_back({o, r});
        // Near the picks themselves, too.
        for (double sa : {1.0, -1.0})
            if (ca) starts.push_back({a.q + (sa * r) * a.n, r});
    } else {
        if (auto c3 = circle3(near[0].q, near[1].q, near[2].q)) starts.push_back(*c3);
        bool allCurves = picks[0].curve && picks[1].curve && picks[2].curve;
        if (allCurves) {
            // The circles touching the three tangent lines: (c - q_i) . n_i = s_i r.
            for (int m = 0; m < 8; ++m) {
                std::vector<double> A, b;
                for (int i = 0; i < 3; ++i) {
                    const double s = (m >> i) & 1 ? -1.0 : 1.0;
                    A.insert(A.end(), {near[size_t(i)].n.x, near[size_t(i)].n.y, -s});
                    b.push_back(dot(near[size_t(i)].q, near[size_t(i)].n));
                }
                if (solve(A, b, 3) && b[2] > tol) starts.push_back({V2{b[0], b[1]}, b[2]});
            }
        }
    }

    std::optional<ON_Circle> best;
    double bestScore = ON_DBL_MAX;
    std::vector<ON_3dPoint> bestTouch;
    for (const auto& [c0, r0] : starts) {
        std::vector<double> x{c0.x, c0.y};
        if (!radius) x.push_back(r0);
        for (size_t i = 0; i < picks.size(); ++i)
            if (picks[i].curve) x.push_back(near[i].t);
        if (!newton(pb, x, scale, tol)) continue;
        const double r = radius ? *radius : x[2];
        if (!(r > tol) || !std::isfinite(r)) continue;
        size_t k = radius ? 2 : 3;
        bool ok = true;
        double score = 0;
        std::vector<ON_3dPoint> pts;
        for (const auto& p : picks) {
            if (!p.curve) {
                pts.push_back(p.at);
                continue;
            }
            const double t = x[k++];
            if (!inDomain(*p.curve, t)) {
                ok = false;
                break;
            }
            const ON_3dPoint P = p.curve->PointAt(t);
            pts.push_back(P);
            score += P.DistanceTo(p.at);
        }
        if (!ok || score >= bestScore - 1e-12) continue;
        const ON_3dPoint centre = plane.PointAt(x[0], x[1]);
        ON_Circle circle(ON_Plane(centre, plane.xaxis, plane.yaxis), r);
        // The touching points must lie on the circle (a curve not in the plane has no true solution).
        for (const ON_3dPoint& q : pts)
            if (std::abs(q.DistanceTo(centre) - r) > 10 * tol || std::abs((q - centre) * plane.zaxis) > 10 * tol) ok = false;
        if (!ok) continue;
        best = circle;
        bestScore = score;
        bestTouch = pts;
    }
    if (best && touch) *touch = bestTouch;
    return best;
}

std::optional<ON_Arc> arcBetween(const ON_Circle& circle, const ON_3dPoint& from, const ON_3dPoint& to,
                                 const ON_3dPoint* through, double tol)
{
    if (from.DistanceTo(to) <= tol) return std::nullopt;
    auto angleOf = [&](const ON_3dPoint& p) {
        double u = 0, v = 0;
        circle.Plane().ClosestPointTo(p, &u, &v);
        double a = std::atan2(v, u);
        if (a < 0) a += 2 * ON_PI;
        return a;
    };
    const double a0 = angleOf(from), a1 = angleOf(to);
    double d = a1 - a0;
    if (d <= 0) d += 2 * ON_PI;  // anticlockwise sweep from `from` to `to`
    bool ccw = d <= ON_PI;
    if (through) {
        double dt = angleOf(*through) - a0;
        if (dt < 0) dt += 2 * ON_PI;
        ccw = dt < d;
    }
    ON_Arc arc;
    if (ccw) {
        if (!arc.Create(circle, ON_Interval(a0, a0 + d))) return std::nullopt;
    } else {
        if (!arc.Create(circle, ON_Interval(a1, a1 + 2 * ON_PI - d))) return std::nullopt;
        arc.Reverse();
    }
    return arc;
}

std::optional<ON_Circle> fitCircle(const std::vector<ON_3dPoint>& points, double* maxOff)
{
    const size_t n = points.size();
    if (n < 3) return std::nullopt;
    ON_3dPoint m(0, 0, 0);
    for (const ON_3dPoint& p : points) m += p;
    m = m / double(n);
    // Covariance, and its eigenvectors by Jacobi rotations; the plane's normal is the least spread.
    double C[3][3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
    for (const ON_3dPoint& p : points) {
        const double d[3] = {p.x - m.x, p.y - m.y, p.z - m.z};
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) C[i][j] += d[i] * d[j];
    }
    double V[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (int sweep = 0; sweep < 50; ++sweep) {
        double off = std::abs(C[0][1]) + std::abs(C[0][2]) + std::abs(C[1][2]);
        if (off < 1e-30) break;
        for (int p = 0; p < 2; ++p)
            for (int q = p + 1; q < 3; ++q) {
                if (std::abs(C[p][q]) < 1e-300) continue;
                const double th = 0.5 * std::atan2(2 * C[p][q], C[q][q] - C[p][p]);
                const double c = std::cos(th), s = std::sin(th);
                for (int k = 0; k < 3; ++k) {
                    const double a = C[k][p], b = C[k][q];
                    C[k][p] = c * a - s * b;
                    C[k][q] = s * a + c * b;
                }
                for (int k = 0; k < 3; ++k) {
                    const double a = C[p][k], b = C[q][k];
                    C[p][k] = c * a - s * b;
                    C[q][k] = s * a + c * b;
                }
                for (int k = 0; k < 3; ++k) {
                    const double a = V[k][p], b = V[k][q];
                    V[k][p] = c * a - s * b;
                    V[k][q] = s * a + c * b;
                }
            }
    }
    int lo = 0;
    for (int i = 1; i < 3; ++i)
        if (C[i][i] < C[lo][lo]) lo = i;
    ON_3dVector z(V[0][lo], V[1][lo], V[2][lo]);
    if (!z.Unitize()) return std::nullopt;
    ON_Plane pl(m, z);
    // Algebraic fit in the plane: x^2 + y^2 + D x + E y + F = 0.
    std::vector<double> A(9, 0.0), b(3, 0.0);
    for (const ON_3dPoint& p : points) {
        double u = 0, v = 0;
        pl.ClosestPointTo(p, &u, &v);
        const double row[3] = {u, v, 1}, rhs = -(u * u + v * v);
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j) A[size_t(i * 3 + j)] += row[i] * row[j];
            b[size_t(i)] += row[i] * rhs;
        }
    }
    if (!solve(A, b, 3)) return std::nullopt;
    const double cu = -b[0] / 2, cv = -b[1] / 2, r2 = cu * cu + cv * cv - b[2];
    if (!(r2 > 0)) return std::nullopt;
    ON_Circle c(ON_Plane(pl.PointAt(cu, cv), pl.xaxis, pl.yaxis), std::sqrt(r2));
    if (!c.IsValid()) return std::nullopt;
    if (maxOff) {
        *maxOff = 0;
        for (const ON_3dPoint& p : points) *maxOff = std::max(*maxOff, p.DistanceTo(c.ClosestPointTo(p)));
    }
    return c;
}

std::unique_ptr<ON_NurbsCurve> deformableCircle(const ON_Circle& c, int degree, int count)
{
    if (degree < 1 || count < degree + 1 || count < 3 || c.Radius() <= 0) return nullptr;
    auto make = [&](double rho) {
        ON_3dPointArray pts;
        for (int i = 0; i < count; ++i) {
            const double a = 2 * ON_PI * i / count;
            pts.Append(c.Center() + rho * (std::cos(a) * c.Plane().xaxis + std::sin(a) * c.Plane().yaxis));
        }
        auto n = std::make_unique<ON_NurbsCurve>();
        if (!n->CreatePeriodicUniformNurbs(3, degree + 1, count, pts)) return std::unique_ptr<ON_NurbsCurve>();
        return n;
    };
    auto unit = make(1.0);
    if (!unit) return nullptr;
    const double r = unit->PointAt(unit->Domain()[0]).DistanceTo(c.Center());
    if (r <= 0) return nullptr;
    return make(c.Radius() / r);
}

std::unique_ptr<ON_NurbsCurve> conicCorner(const ON_3dPoint& a, const ON_3dPoint& corner, const ON_3dPoint& b, double rho)
{
    if (!(rho > 0 && rho < 1)) return nullptr;
    const double w = rho / (1 - rho);
    auto n = std::make_unique<ON_NurbsCurve>(3, true, 3, 3);
    n->SetCV(0, ON_4dPoint(a.x, a.y, a.z, 1));
    n->SetCV(1, ON_4dPoint(corner.x * w, corner.y * w, corner.z * w, w));
    n->SetCV(2, ON_4dPoint(b.x, b.y, b.z, 1));
    n->SetKnot(0, 0);
    n->SetKnot(1, 0);
    n->SetKnot(2, 1);
    n->SetKnot(3, 1);
    return n->IsValid() ? std::move(n) : nullptr;
}

void endAndDirection(const ON_Curve& c, bool atEnd, ON_3dPoint& p, ON_3dVector& out)
{
    const ON_Interval d = c.Domain();
    p = atEnd ? c.PointAtEnd() : c.PointAtStart();
    out = atEnd ? c.TangentAt(d.Max()) : -c.TangentAt(d.Min());
    out.Unitize();
}

namespace {

// The curvature vector at the end of `c` (pointing to the centre of curvature).
ON_3dVector endCurvature(const ON_Curve& c)
{
    ON_3dPoint P;
    ON_3dVector D1, D2, T, K;
    c.Ev2Der(c.Domain().Max(), P, D1, D2, -1);
    if (!ON_EvCurvature(D1, D2, T, K)) return ON_3dVector::ZeroVector;
    return K;
}

// The first parameter of `x` past its start (farther than tol from it) where it meets one of `boundaries`.
std::optional<double> firstHit(const ON_Curve& x, const std::vector<const ON_Curve*>& boundaries, double tol)
{
    const ON_3dPoint s = x.PointAtStart();
    std::optional<double> best;
    for (const ON_Curve* b : boundaries) {
        if (!b) continue;
        for (const CurveHit& h : intersectCurves(x, *b, tol)) {
            if (h.point.DistanceTo(s) <= tol || h.ta <= x.Domain().Min()) continue;
            if (!best || h.ta < *best) best = h.ta;
        }
    }
    return best;
}

std::unique_ptr<ON_Curve> reversedCopy(const ON_Curve& c)
{
    std::unique_ptr<ON_Curve> r(c.DuplicateCurve());
    if (r) r->Reverse();
    return r;
}

}  // namespace

std::unique_ptr<ON_Curve> extendCurveTo(const ON_Curve& c, bool atEnd, const std::vector<const ON_Curve*>& boundaries,
                                        double tol, std::string& why, ExtendToKind kind)
{
    if (c.IsClosed()) {
        why = "A closed curve has no end to extend.";
        return nullptr;
    }
    if (!atEnd) {
        auto r = reversedCopy(c);
        if (!r) return nullptr;
        auto out = extendCurveTo(*r, true, boundaries, tol, why, kind);
        if (out) out->Reverse();
        return out;
    }
    auto segs = explodeCurve(c, tol);
    if (segs.empty()) return nullptr;
    const ON_Curve& last = *segs.back();
    // Lines and arcs: both types carry them on as they are (Natural).
    if (ON_LineCurve::Cast(&last) || ON_ArcCurve::Cast(&last)) return extendCurve(c, true, boundaries, tol, why, false);
    if (kind == ExtendToKind::Arc) {
        const ON_3dVector K = endCurvature(last);
        if (K.Length() < 1e-12) return extendCurve(c, true, boundaries, tol, why, true);  // straight there: a line
        ON_3dPoint P;
        ON_3dVector T;
        endAndDirection(last, true, P, T);
        const ON_3dPoint centre = P + K / (K * K);
        ON_3dVector rr = P - centre;
        rr.Unitize();
        const ON_3dVector n = ON_CrossProduct(rr, T);
        auto full = arcCenterStartAngle(centre, P, 2 * ON_PI * (1 - 1e-6), n, tol);
        if (!full) return nullptr;
        const ON_ArcCurve x(*full);
        const auto hit = firstHit(x, boundaries, tol);
        if (!hit) {
            why = "No boundary lies ahead on the circle of curvature at that end.";
            return nullptr;
        }
        auto piece = arcStartDirEnd(P, T, x.PointAt(*hit), tol);  // round the same circle, from the end to the hit
        if (!piece) return nullptr;
        segs.push_back(std::make_unique<ON_ArcCurve>(*piece));
        return curveFromSegments(std::move(segs), false);
    }
    // Smooth: the end span's polynomial carried on.
    ON_NurbsCurve nc;
    if (!last.GetNurbForm(nc)) return nullptr;
    const ON_Interval dom = nc.Domain();
    for (double f : {1.0, 3.0, 9.0}) {
        ON_NurbsCurve longer(nc);
        if (!longer.Extend(ON_Interval(dom.Min(), dom.Max() + f * dom.Length()))) continue;
        ON_NurbsCurve x(longer);
        if (!x.Trim(ON_Interval(dom.Max(), dom.Max() + f * dom.Length()))) continue;
        const auto hit = firstHit(x, boundaries, tol);
        if (!hit) continue;
        if (!longer.Trim(ON_Interval(dom.Min(), *hit))) return nullptr;
        segs.back() = std::make_unique<ON_NurbsCurve>(longer);
        return curveFromSegments(std::move(segs), false);
    }
    why = "No boundary lies ahead of that end as the curve carries on.";
    return nullptr;
}

std::unique_ptr<ON_Curve> extendByArc(const ON_Curve& c, bool atEnd, ArcExtension how, const ON_3dPoint& p,
                                      const ON_3dPoint& center, double tol, std::string& why,
                                      std::optional<ON_Arc>* arcOut)
{
    if (c.IsClosed()) {
        why = "A closed curve has no end to extend.";
        return nullptr;
    }
    std::unique_ptr<ON_Curve> work(atEnd ? c.DuplicateCurve() : reversedCopy(c).release());
    if (!work) return nullptr;
    auto segs = explodeCurve(*work, tol);
    if (segs.empty()) return nullptr;
    ON_3dPoint P;
    ON_3dVector T;
    endAndDirection(*segs.back(), true, P, T);
    std::optional<ON_Arc> arc;
    if (how == ArcExtension::ToPoint) {
        arc = arcStartDirEnd(P, T, p, tol);
        if (!arc) why = "That point lies on the end's tangent line; pick another.";
    } else {
        ON_3dPoint centre;
        if (how == ArcExtension::KeepRadius) {
            const ON_3dVector K = endCurvature(*segs.back());
            if (K.Length() < 1e-12) {
                why = "That end is straight, so it has no radius to keep; use ToPoint or Center.";
                return nullptr;
            }
            centre = P + K / (K * K);
        } else {
            centre = center - ((center - P) * T) * T;  // square to the tangent through the end
            if (centre.DistanceTo(P) <= tol) {
                why = "The centre must lie away from the end.";
                return nullptr;
            }
        }
        ON_3dVector x = P - centre;
        x.Unitize();
        ON_3dVector n = ON_CrossProduct(x, T);
        if (!n.Unitize()) return nullptr;
        ON_3dVector v = p - centre;
        v -= (v * n) * n;
        double a = std::atan2(ON_CrossProduct(x, v) * n, x * v);
        if (a <= 0) a += 2 * ON_PI;
        if (v.Length() <= tol || a < 1e-9 || a > 2 * ON_PI - 1e-9) {
            why = "Pick a point away from the end.";
            return nullptr;
        }
        arc = arcCenterStartAngle(centre, P, a, n, tol);
    }
    if (!arc) {
        if (why.empty()) why = "No arc fits there.";
        return nullptr;
    }
    if (arcOut) {
        *arcOut = *arc;
        if (!atEnd) arcOut->value().Reverse();
    }
    segs.push_back(std::make_unique<ON_ArcCurve>(*arc));
    auto out = curveFromSegments(std::move(segs), false);
    if (out && !atEnd) out->Reverse();
    return out;
}

std::vector<ON_3dPoint> throughPointsOf(const ON_Curve& c)
{
    ON_NurbsCurve n;
    if (!c.GetNurbForm(n)) return {};
    std::vector<ON_3dPoint> out;
    const ON_Interval d = n.Domain();
    double last = ON_UNSET_VALUE;
    for (int i = 0; i < n.KnotCount(); ++i) {
        const double k = n.Knot(i);
        if (k < d.Min() - 1e-12 || k > d.Max() + 1e-12) continue;
        if (last != ON_UNSET_VALUE && std::abs(k - last) <= 1e-12 * std::max(1.0, d.Length())) continue;
        last = k;
        out.push_back(n.PointAt(k));
    }
    if (c.IsClosed() && out.size() >= 2 && out.front().DistanceTo(out.back()) < 1e-9) out.pop_back();
    return out;
}

std::unique_ptr<ON_NurbsCurve> continueThroughPoints(const ON_Curve& c, bool atEnd, const std::vector<ON_3dPoint>& more)
{
    if (c.IsClosed()) return nullptr;
    std::vector<ON_3dPoint> pts = throughPointsOf(c);
    if (pts.size() < 2) return nullptr;
    if (!atEnd) std::reverse(pts.begin(), pts.end());
    pts.insert(pts.end(), more.begin(), more.end());
    ON_NurbsCurve n;
    c.GetNurbForm(n);
    auto out = curveThroughPoints(pts, n.Degree() == 1 ? 1 : 3, false);
    if (out && !atEnd) out->Reverse();
    return out;
}

std::unique_ptr<ON_NurbsCurve> curveThroughControlPoints(const ON_Curve& c)
{
    ON_NurbsCurve n;
    if (!c.GetNurbForm(n)) return nullptr;
    std::vector<ON_3dPoint> pts;
    int count = n.CVCount();
    const bool periodic = n.IsPeriodic();
    if (periodic) count -= n.Degree();  // the wrapped ones once
    for (int i = 0; i < count; ++i) {
        ON_3dPoint p;
        n.GetCV(i, p);
        pts.push_back(p);
    }
    bool closed = periodic;
    if (!periodic && pts.size() >= 4 && pts.front().DistanceTo(pts.back()) < 1e-12) {
        pts.pop_back();
        closed = true;
    }
    return curveThroughPoints(pts, n.Degree() == 1 ? 1 : 3, closed);
}

bool curvePlane(const ON_Curve& c, const ON_Plane& cplane, double tol, ON_Plane& plane)
{
    if (c.IsLinear(tol)) {
        ON_3dVector d = c.PointAtEnd() - c.PointAtStart();
        if (!d.Unitize()) return false;
        ON_3dVector z = cplane.zaxis - (cplane.zaxis * d) * d;
        if (!z.Unitize()) {
            z = cplane.yaxis - (cplane.yaxis * d) * d;
            if (!z.Unitize()) return false;
        }
        plane = ON_Plane(c.PointAtStart(), z);
        return true;
    }
    if (!c.IsPlanar(&plane, tol)) return false;
    if (plane.zaxis * cplane.zaxis < 0) plane.Flip();
    return true;
}

bool& cullControlPolygon()
{
    static bool on = false;
    return on;
}

std::vector<std::vector<ON_3dPoint>> frontControlPolygons(const ON_Geometry& g, const ON_3dPoint& eye, bool parallel,
                                                          const ON_3dVector& viewDir)
{
    const ON_Surface* s = ON_Surface::Cast(&g);
    bool rev = false;
    if (const auto* b = ON_Brep::Cast(&g); b && b->m_F.Count() == 1) {
        s = b->m_F[0].SurfaceOf();
        rev = b->m_F[0].m_bRev;
    }
    if (!s) return controlPolygons(g);
    ON_NurbsSurface ns;
    if (!s->GetNurbForm(ns)) return controlPolygons(g);
    const int nu = ns.CVCount(0), nv = ns.CVCount(1);
    std::vector<ON_3dPoint> cv(size_t(nu * nv));
    std::vector<char> front(size_t(nu * nv));
    for (int i = 0; i < nu; ++i)
        for (int j = 0; j < nv; ++j) {
            ON_3dPoint p;
            ns.GetCV(i, j, p);
            cv[size_t(i + j * nu)] = p;
            const double u = ns.GrevilleAbcissa(0, i), v = ns.GrevilleAbcissa(1, j);
            ON_3dVector N = ns.NormalAt(u, v);
            if (rev) N = -N;
            const ON_3dPoint at = ns.PointAt(u, v);
            const ON_3dVector toEye = parallel ? -viewDir : eye - at;
            front[size_t(i + j * nu)] = N * toEye >= 0;
        }
    std::vector<std::vector<ON_3dPoint>> out;
    auto seg = [&](int a, int b) {
        if (front[size_t(a)] || front[size_t(b)]) out.push_back({cv[size_t(a)], cv[size_t(b)]});
    };
    for (int j = 0; j < nv; ++j)
        for (int i = 0; i + 1 < nu; ++i) seg(i + j * nu, i + 1 + j * nu);
    for (int i = 0; i < nu; ++i)
        for (int j = 0; j + 1 < nv; ++j) seg(i + j * nu, i + (j + 1) * nu);
    return out;
}

std::vector<std::uint64_t>& keptShowEnds()
{
    static std::vector<std::uint64_t> ids;
    return ids;
}

}  // namespace dn

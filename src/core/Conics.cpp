// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/Conics.h"

#include <cmath>

namespace dn {

namespace {

// One quadratic span with control points p0, p1, p2 and middle weight w (ends weight 1).
std::unique_ptr<ON_NurbsCurve> quadratic(const ON_3dPoint& p0, const ON_3dPoint& p1, const ON_3dPoint& p2, double w)
{
    const bool rational = std::abs(w - 1) > 1e-15;
    auto c = std::make_unique<ON_NurbsCurve>(3, rational, 3, 3);
    c->m_knot[0] = c->m_knot[1] = 0;
    c->m_knot[2] = c->m_knot[3] = 1;
    if (rational) {
        c->SetCV(0, ON_4dPoint(p0.x, p0.y, p0.z, 1));
        c->SetCV(1, ON_4dPoint(w * p1.x, w * p1.y, w * p1.z, w));
        c->SetCV(2, ON_4dPoint(p2.x, p2.y, p2.z, 1));
    } else {
        c->SetCV(0, p0);
        c->SetCV(1, p1);
        c->SetCV(2, p2);
    }
    return c;
}

ON_3dVector across(ON_3dVector v, const ON_3dVector& n) { return v - (v * n) * n; }

}  // namespace

std::unique_ptr<ON_NurbsCurve> conicArc(const ON_3dPoint& start, const ON_3dPoint& apex, const ON_3dPoint& end, double rho)
{
    if (!(rho > 0 && rho < 1)) return nullptr;
    const ON_3dVector n = ON_CrossProduct(apex - start, end - start);
    const double size = std::max((apex - start).Length(), (end - start).Length());
    if (!(size > 0) || n.Length() <= 1e-10 * size * size) return nullptr;
    return quadratic(start, apex, end, weightOfRho(rho));
}

std::optional<double> conicRhoThrough(const ON_3dPoint& start, const ON_3dPoint& apex, const ON_3dPoint& end,
                                      const ON_3dPoint& through)
{
    // The point in the triangle's barycentric coordinates (a at start, b at apex, c at end); on the arc they are in
    // the ratio (1-t)^2 : 2 w t (1-t) : t^2, so w = b / (2 sqrt(a c)).
    const ON_3dVector e1 = apex - start, e2 = end - start, d = through - start;
    const double g11 = e1 * e1, g12 = e1 * e2, g22 = e2 * e2;
    const double det = g11 * g22 - g12 * g12;
    if (!(det > 1e-20 * g11 * g22)) return std::nullopt;
    const double r1 = d * e1, r2 = d * e2;
    const double b = (r1 * g22 - r2 * g12) / det, c = (r2 * g11 - r1 * g12) / det, a = 1 - b - c;
    if (!(a > 1e-12 && b > 1e-12 && c > 1e-12)) return std::nullopt;
    const double w = b / (2 * std::sqrt(a * c));
    const double rho = rhoOfWeight(w);
    if (!(rho > 0 && rho < 1)) return std::nullopt;
    return rho;
}

std::optional<ParabolaShape> parabolaFromFocus(const ON_3dPoint& focus, const ON_3dVector& opens, const ON_3dPoint& end,
                                               double& reach, double tol)
{
    ON_3dVector u = opens;
    if (!u.Unitize()) return std::nullopt;
    ON_3dVector e = across(end - focus, u);
    if (e.Length() <= tol || !e.Unitize()) return std::nullopt;
    // On a parabola a point is as far from the focus as from the directrix, which lies 2 f behind the focus.
    const double f = 0.5 * ((end - focus).Length() - (end - focus) * u);
    if (!(f > tol)) return std::nullopt;
    ParabolaShape p{focus - f * u, u, e, f};
    reach = (end - p.vertex) * e;
    return p;
}

std::optional<ParabolaShape> parabolaFromVertex(const ON_3dPoint& vertex, const ON_3dVector& opens, const ON_3dPoint& end,
                                                double& reach, double tol)
{
    ON_3dVector u = opens;
    if (!u.Unitize()) return std::nullopt;
    ON_3dVector e = across(end - vertex, u);
    const double x = e.Length(), y = (end - vertex) * u;
    if (x <= tol || y <= tol || !e.Unitize()) return std::nullopt;
    reach = x;
    return ParabolaShape{vertex, u, e, x * x / (4 * y)};
}

std::optional<ParabolaShape> parabolaThrough(const ON_3dPoint& start, const ON_3dPoint& mid, const ON_3dPoint& end,
                                             double& x0, double& x1, double tol)
{
    ON_3dVector ex = end - start;
    const double len = ex.Length();
    if (len <= tol || !ex.Unitize()) return std::nullopt;
    ON_3dVector ey = across(mid - start, ex);
    const double yb = ey.Length();
    if (yb <= tol || !ey.Unitize()) return std::nullopt;
    const double xb = (mid - start) * ex;
    if (!(xb > tol && xb < len - tol)) return std::nullopt;
    // y = k x (x - len) through (xb, yb); k < 0 as yb > 0, so it opens away from ey.
    const double k = yb / (xb * (xb - len));
    const double f = -1 / (4 * k);
    const double xv = 0.5 * len, yv = -k * xv * xv;
    ParabolaShape p{start + xv * ex + yv * ey, -ey, ex, f};
    x0 = -xv;
    x1 = xv;
    return p;
}

std::unique_ptr<ON_NurbsCurve> parabolaCurve(const ParabolaShape& p, double x0, double x1)
{
    if (!(p.focal > 0) || !(x1 > x0)) return nullptr;
    // The tangents at x0 and x1 meet above the middle, at height x0 x1 / (4 f).
    const ON_3dPoint apex = p.vertex + 0.5 * (x0 + x1) * p.across + (x0 * x1 / (4 * p.focal)) * p.axis;
    return quadratic(p.at(x0), apex, p.at(x1), 1);
}

double HyperbolaShape::c() const { return std::sqrt(a * a + b * b); }

std::unique_ptr<ON_NurbsCurve> hyperbolaBranch(const HyperbolaShape& h, double halfLength, bool other)
{
    if (!(h.a > 0 && h.b > 0 && halfLength > 0)) return nullptr;
    // x = a cosh t, y = b sinh t; the end tangents meet on the axis at a / cosh t1, and the middle weight cosh t1 puts
    // the span's middle on the vertex.
    const double t1 = std::asinh(halfLength / h.b), ch = std::cosh(t1);
    const double s = other ? -1 : 1;
    const ON_Plane& pl = h.plane;
    const ON_3dPoint p0 = pl.origin + s * h.a * ch * pl.xaxis - halfLength * pl.yaxis;
    const ON_3dPoint p2 = pl.origin + s * h.a * ch * pl.xaxis + halfLength * pl.yaxis;
    const ON_3dPoint apex = pl.origin + s * (h.a / ch) * pl.xaxis;
    return quadratic(p0, apex, p2, ch);
}

}  // namespace dn

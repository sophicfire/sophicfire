// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ArcMath.h"

#include <cmath>

namespace dn {

namespace {
bool sweepOk(double angle) { return std::abs(angle) > 1e-9 && std::abs(angle) < 2 * ON_PI - 1e-9; }
std::optional<ON_Arc> checked(const ON_Arc& a, double tol)
{
    if (!a.IsValid() || a.Radius() <= tol || !sweepOk(a.AngleRadians())) return std::nullopt;
    return a;
}
}  // namespace

std::optional<ON_Arc> arcStartPointEnd(const ON_3dPoint& start, const ON_3dPoint& through, const ON_3dPoint& end,
                                       double tol)
{
    if (start.DistanceTo(through) <= tol || through.DistanceTo(end) <= tol || start.DistanceTo(end) <= tol)
        return std::nullopt;
    ON_Arc a;
    if (!a.Create(start, through, end)) return std::nullopt;
    return checked(a, tol);
}

std::optional<ON_Arc> arcStartDirEnd(const ON_3dPoint& start, const ON_3dVector& dir, const ON_3dPoint& end,
                                     double tol)
{
    ON_3dVector chord = end - start, d = dir;
    if (chord.Length() <= tol || !d.Unitize()) return std::nullopt;
    if (ON_CrossProduct(d, chord).Length() <= tol) return std::nullopt;  // along the chord: no arc
    ON_Arc a;
    if (!a.Create(start, d, end)) return std::nullopt;
    return checked(a, tol);
}

std::optional<ON_Arc> arcStartEndRadius(const ON_3dPoint& start, const ON_3dPoint& end, double r,
                                        const ON_3dPoint& side, const ON_Plane& cplane, double tol)
{
    const ON_3dVector chord = end - start;
    const double h = 0.5 * chord.Length();
    if (h <= tol || r < h - tol) return std::nullopt;
    // Unit vector across the chord, towards the side point.
    ON_3dVector u = ON_CrossProduct(cplane.zaxis, chord);
    if (!u.Unitize()) {  // chord along the cplane normal: use the side point's direction
        u = side - start;
        u -= ((u * chord) / (chord * chord)) * chord;
        if (!u.Unitize()) return std::nullopt;
    }
    const ON_3dPoint mid = start + 0.5 * chord;
    if ((side - mid) * u < 0) u = -u;
    const double d = std::sqrt(std::max(0.0, r * r - h * h));
    return arcStartPointEnd(start, mid + (r - d) * u, end, tol);  // the bulge point of the shorter arc
}

std::optional<ON_Arc> arcCenterStartAngle(const ON_3dPoint& center, const ON_3dPoint& start, double angle,
                                          const ON_3dVector& normal, double tol)
{
    ON_3dVector n = normal;
    if (!n.Unitize() || !sweepOk(angle)) return std::nullopt;
    ON_3dVector x = start - center;
    x -= (x * n) * n;
    const double r = x.Length();
    if (r <= tol || !x.Unitize()) return std::nullopt;
    if (angle < 0) n = -n;  // clockwise: the same start, turning the other way
    const ON_Plane plane(center, x, ON_CrossProduct(n, x));
    ON_Arc a;
    if (!a.Create(plane, r, std::abs(angle))) return std::nullopt;
    return checked(a, tol);
}

}  // namespace dn

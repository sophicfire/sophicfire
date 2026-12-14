// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "OrientOnCrv.h"

#include <cmath>

#include "core/CurveMath.h"

namespace dn {

bool curveFrameAt(const ON_Curve& c, const ON_3dPoint& p, const ON_Plane& cplane, bool perpendicular, bool flip,
                  double degrees, ON_Plane& out)
{
    const double t = closestParameter(c, p);
    const ON_3dPoint at = c.PointAt(t);
    ON_3dVector T = c.TangentAt(t);
    if (!T.Unitize() || !at.IsValid()) return false;
    if (flip) T = -T;
    // "Up": the construction plane's z without its part along the tangent (its y where the curve runs along z).
    ON_3dVector up = cplane.zaxis - (cplane.zaxis * T) * T;
    if (up.Length() < 1e-6) up = cplane.yaxis - (cplane.yaxis * T) * T;
    if (!up.Unitize()) return false;
    if (std::abs(degrees) > 0) {
        ON_Xform r;
        r.Rotation(degrees * ON_PI / 180, T, ON_3dPoint::Origin);
        up = r * up;
    }
    const ON_3dVector side = ON_CrossProduct(up, T);  // square to both
    // Not perpendicular: x = T, z = up, so y = z x x = up x T. Perpendicular: z = T, y = up, so x = y x z = up x T.
    out = perpendicular ? ON_Plane(at, side, up) : ON_Plane(at, T, side);
    return out.IsValid();
}

ON_Xform orientOnCurve(const ON_Plane& from, const ON_Curve& c, const ON_3dPoint& p, bool perpendicular, bool flip,
                       double degrees)
{
    ON_Plane to;
    if (!curveFrameAt(c, p, from, perpendicular, flip, degrees, to)) return ON_Xform::Nan;
    ON_Xform xf;
    xf.Rotation(from, to);
    return xf;
}

}  // namespace dn

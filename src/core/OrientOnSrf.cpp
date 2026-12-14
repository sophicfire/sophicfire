// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "OrientOnSrf.h"

#include <algorithm>
#include <cmath>

#include "core/SurfaceTools.h"

namespace dn {

bool faceFrameAt(const ON_BrepFace& face, const ON_3dPoint& p, bool flip, double degrees, ON_Plane& out)
{
    const ON_Surface* s = face.SurfaceOf();
    if (!s) return false;
    double u = 0, v = 0;
    nearestOnSurface(*s, p, u, v);
    ON_3dPoint at;
    ON_3dVector du, dv, n;
    // At a pole (a side collapsed to a point, as a sphere's top) the derivatives give no normal: the frame is taken a
    // hair inside the surface instead (its normal there is the pole's, to within that).
    const ON_Interval d0 = s->Domain(0), d1 = s->Domain(1);
    for (double step : {0.0, 1e-6, 1e-4}) {
        const double uu = std::clamp(u, d0.ParameterAt(step), d0.ParameterAt(1 - step));
        const double vv = std::clamp(v, d1.ParameterAt(step), d1.ParameterAt(1 - step));
        if (!s->Ev1Der(uu, vv, at, du, dv)) return false;
        n = ON_CrossProduct(du, dv);
        if (n.Unitize()) break;
    }
    if (!n.IsUnitVector()) return false;
    if (face.m_bRev) n = -n;
    if (flip) n = -n;
    ON_3dVector x = du - (du * n) * n;
    if (!x.Unitize()) {  // u collapsed here: any direction in the face
        x.PerpendicularTo(n);
        x.Unitize();
    }
    if (std::abs(degrees) > 0) {
        ON_Xform r;
        r.Rotation(degrees * ON_PI / 180, n, ON_3dPoint::Origin);
        x = r * x;
    }
    out = ON_Plane(p, x, ON_CrossProduct(n, x));
    return out.IsValid();
}

ON_Xform orientOnFace(const ON_Plane& from, const ON_BrepFace& face, const ON_3dPoint& p, bool flip, double degrees)
{
    ON_Plane to;
    if (!faceFrameAt(face, p, flip, degrees, to)) return ON_Xform::Nan;
    ON_Xform xf;
    xf.Rotation(from, to);
    return xf;
}

}  // namespace dn

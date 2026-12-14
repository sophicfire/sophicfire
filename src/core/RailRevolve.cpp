// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "RailRevolve.h"

#include <cmath>

#include "core/CurveMath.h"
#include "core/Loft.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

struct Frame {
    ON_3dPoint o;
    ON_3dVector a, x, y;  // the axis, and across it towards the profile's rail end, and round from there
    double rho = 0, h = 0;  // the profile's rail end: its distance from the axis and its height along it
};

bool frameFor(const ON_Curve& profile, const ON_Curve& rail, const ON_Line& axis, Frame& f, std::string& why)
{
    f.o = axis.from;
    f.a = axis.Direction();
    if (!f.a.Unitize()) {
        why = "The axis has no length.";
        return false;
    }
    // The end of the profile nearer the rail.
    const ON_3dPoint s = profile.PointAtStart(), e = profile.PointAtEnd();
    const double ds = s.DistanceTo(rail.PointAt(closestParameter(rail, s))), de = e.DistanceTo(rail.PointAt(closestParameter(rail, e)));
    const ON_3dPoint end = ds <= de ? s : e;
    const ON_3dVector v = end - f.o;
    f.h = v * f.a;
    f.x = v - f.h * f.a;
    f.rho = f.x.Length();
    if (f.rho < 1e-9) {
        why = "The profile's end at the rail lies on the axis: it cannot follow the rail.";
        return false;
    }
    f.x /= f.rho;
    f.y = ON_CrossProduct(f.a, f.x);
    return true;
}

std::unique_ptr<ON_NurbsCurve> placed(const ON_Curve& profile, const ON_Curve& rail, const Frame& f, bool scaleHeight, double s)
{
    const ON_3dVector q = rail.PointAt(s) - f.o;
    const double hq = q * f.a;
    const ON_3dVector rq = q - hq * f.a;
    const double rho = rq.Length();
    if (rho < 1e-9) return nullptr;
    const double k = rho / f.rho, kh = scaleHeight ? k : 1.0, shift = scaleHeight ? 0.0 : hq - f.h;
    const double phi = std::atan2(rq * f.y, rq * f.x);
    // p -> o + R(phi) [k * radial + kh * axial] + shift * a: an affine map, so exact on the control points.
    ON_Xform toOrigin = ON_Xform::TranslationTransformation(-ON_3dVector(f.o));
    ON_Xform scale = ON_Xform::IdentityTransformation;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) scale[i][j] = (i == j ? k : 0.0) + (kh - k) * f.a[i] * f.a[j];
    ON_Xform turn;
    turn.Rotation(phi, f.a, ON_3dPoint::Origin);
    ON_Xform back = ON_Xform::TranslationTransformation(ON_3dVector(f.o) + shift * f.a);
    auto n = std::make_unique<ON_NurbsCurve>();
    if (!profile.GetNurbForm(*n)) return nullptr;
    n->Transform(back * turn * scale * toOrigin);
    return n;
}

}  // namespace

std::unique_ptr<ON_NurbsCurve> railRevolveSection(const ON_Curve& profile, const ON_Curve& rail, const ON_Line& axis,
                                                  bool scaleHeight, double s)
{
    Frame f;
    std::string why;
    if (!frameFor(profile, rail, axis, f, why)) return nullptr;
    return placed(profile, rail, f, scaleHeight, s);
}

RailRevolveResult railRevolve(const ON_Curve& profile, const ON_Curve& rail, const ON_Line& axis, bool scaleHeight, double tol)
{
    RailRevolveResult r;
    Frame f;
    if (!frameFor(profile, rail, axis, f, r.why)) return r;
    const bool closed = rail.IsClosed();
    const ON_Interval d = rail.Domain();
    // The rail must stay off the axis.
    for (int i = 0; i <= 400; ++i) {
        const ON_3dVector q = rail.PointAt(d.ParameterAt(i / 400.0)) - f.o;
        if ((q - (q * f.a) * f.a).Length() < 1e-6 * f.rho) {
            r.why = "The rail passes through the axis.";
            return r;
        }
    }
    const int spans = std::max(1, rail.SpanCount());
    for (int n = std::max(16, 4 * spans); n <= 360; n = std::min(360, n * 2)) {
        const int count = closed ? n : n + 1;
        std::vector<std::unique_ptr<ON_NurbsCurve>> secs;
        std::vector<const ON_Curve*> ptrs;
        for (int i = 0; i < count; ++i) {
            auto c = placed(profile, rail, f, scaleHeight, d.ParameterAt(double(i) / n));
            if (!c) {
                r.why = "The rail passes through the axis.";
                return r;
            }
            ptrs.push_back(c.get());
            secs.push_back(std::move(c));
        }
        LoftResult loft = loftCurves(ptrs, LoftStyle::Normal, closed, tol);
        if (!loft.brep) {
            r.why = loft.error.empty() ? "The surface could not be made." : loft.error;
            return r;
        }
        // Midway between neighbouring sections: the true profile there against the surface.
        const ON_Surface* srf = loft.brep->m_F[0].SurfaceOf();
        double worst = 0;
        for (int i = 0; i < n && worst <= tol; i += std::max(1, n / 24)) {
            auto mid = placed(profile, rail, f, scaleHeight, d.ParameterAt((i + 0.5) / n));
            if (!mid) continue;
            for (int j = 0; j <= 10; ++j) {
                const ON_3dPoint p = mid->PointAt(mid->Domain().ParameterAt(j / 10.0));
                double u = 0, v = 0;
                nearestOnSurface(*srf, p, u, v);
                worst = std::max(worst, p.DistanceTo(srf->PointAt(u, v)));
            }
        }
        if (worst <= tol || n >= 360) {
            r.brep = std::move(loft.brep);
            r.sections = count;
            return r;
        }
    }
    r.why = "The surface could not be made.";
    return r;
}

}  // namespace dn

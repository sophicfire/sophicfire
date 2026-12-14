// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CurveSeam.h"

#include <cmath>

#include "core/CurveMath.h"

namespace dn {

namespace {

// The area vector of a closed curve (half the sum of crosses round it): its direction says which way it goes round.
ON_3dVector areaVector(const ON_Curve& c, ON_3dPoint& middle)
{
    const int n = 400;
    std::vector<ON_3dPoint> p(static_cast<size_t>(n));
    middle = ON_3dPoint::Origin;
    for (int i = 0; i < n; ++i) {
        p[size_t(i)] = c.PointAt(c.Domain().ParameterAt(double(i) / n));
        middle += p[size_t(i)] / n;
    }
    ON_3dVector a = ON_3dVector::ZeroVector;
    for (int i = 0; i < n; ++i) a += ON_CrossProduct(p[size_t(i)] - middle, p[size_t((i + 1) % n)] - middle);
    return 0.5 * a;
}

}  // namespace

bool runsAgainst(const ON_Curve& c, const ON_Curve& ref, const ON_3dVector& up)
{
    if (c.IsClosed() && ref.IsClosed()) {
        ON_Plane plane;
        const ON_3dVector n = ref.IsPlanar(&plane) ? plane.zaxis : up;
        ON_3dPoint m;
        const double a = areaVector(c, m) * n, b = areaVector(ref, m) * n;
        return a * b < 0;
    }
    const double t = c.Domain().Mid();
    const ON_3dPoint p = c.PointAt(t);
    const double s = closestParameter(ref, p);
    return c.TangentAt(t) * ref.TangentAt(s) < 0;
}

std::unique_ptr<ON_Curve> withSeamAt(const ON_Curve& c, const ON_3dPoint& p, double tol, std::string& why)
{
    if (!c.IsClosed()) {
        why = "That curve is open: it has no seam to move.";
        return nullptr;
    }
    const double t = closestParameter(c, p);
    std::unique_ptr<ON_Curve> out(c.DuplicateCurve());
    const ON_3dPoint at = c.PointAt(t);
    if (at.DistanceTo(c.PointAtStart()) <= tol) return out;  // already there
    if (!out->ChangeClosedCurveSeam(t) || out->PointAtStart().DistanceTo(at) > tol) {
        // Some kinds cannot move it in place: as a NURBS curve then.
        auto n = std::make_unique<ON_NurbsCurve>();
        if (!c.GetNurbForm(*n)) {
            why = "The seam of that curve could not be moved.";
            return nullptr;
        }
        const double tn = closestParameter(*n, p);
        if (!n->ChangeClosedCurveSeam(tn) || n->PointAtStart().DistanceTo(at) > tol) {
            why = "The seam of that curve could not be moved.";
            return nullptr;
        }
        out = std::move(n);
    }
    return out;
}

std::vector<std::unique_ptr<ON_Curve>> seamsLinedUp(const std::vector<const ON_Curve*>& curves, const ON_3dVector& up, double tol)
{
    std::vector<std::unique_ptr<ON_Curve>> out;
    for (const ON_Curve* c : curves) out.emplace_back(c->DuplicateCurve());
    for (size_t k = 1; k < out.size(); ++k) {
        const ON_Curve& prev = *out[k - 1];
        if (!out[k]->IsClosed() || !prev.IsClosed()) continue;
        if (runsAgainst(*out[k], prev, up)) out[k]->Reverse();
        ON_3dPoint pm, cm;
        const ON_3dVector n = areaVector(prev, pm);
        areaVector(*out[k], cm);
        // Where the ray from this curve's middle, in the direction the previous one starts from its own middle, crosses
        // it (on a pointed shape lined up with the previous start, that is the point, not a point beside it).
        ON_3dVector d = prev.PointAtStart() - pm, up2 = n.Length() > 0 ? n : up;
        up2.Unitize();
        d -= (d * up2) * up2;
        if (!d.Unitize()) continue;
        const ON_Curve& c = *out[k];
        const ON_Interval dom = c.Domain();
        auto side = [&](double t) { return ON_CrossProduct(c.PointAt(t) - cm, d) * up2; };
        auto ahead = [&](double t) { return (c.PointAt(t) - cm) * d; };
        const int m = 720;
        double best = -1e300, bt = dom.Min();
        for (int i = 0; i < m; ++i) {
            const double t = dom.ParameterAt(double(i) / m), a = ahead(t);
            ON_3dVector r = c.PointAt(t) - cm;
            const double cosA = r.Unitize() ? r * d : -1;
            if (a > 0 && cosA > best) best = cosA, bt = t;
        }
        // The crossing near it: between neighbouring samples where the side changes sign, by halving.
        const double h = dom.Length() / m;
        double lo = bt - h, hi = bt + h;
        if (side(lo) * side(hi) <= 0) {
            for (int it = 0; it < 60; ++it) {
                const double mid = 0.5 * (lo + hi);
                (side(lo) * side(mid) <= 0 ? hi : lo) = mid;
            }
            bt = 0.5 * (lo + hi);
        }
        if (bt < dom.Min()) bt += dom.Length();
        if (bt > dom.Max()) bt -= dom.Length();
        std::string why;
        if (auto moved = withSeamAt(c, c.PointAt(bt), tol, why)) out[k] = std::move(moved);
    }
    return out;
}

}  // namespace dn

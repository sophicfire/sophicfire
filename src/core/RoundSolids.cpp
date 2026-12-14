// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "RoundSolids.h"

#include <cmath>
#include <string>
#include <vector>

#include "core/SurfaceTools.h"

namespace dn {

namespace {

// The straight side turned once round the circle's axis, its flat openings filled.
std::unique_ptr<ON_Brep> turnAndCap(const ON_Circle& base, const ON_3dPoint& from, const ON_3dPoint& to, double tol)
{
    const ON_3dVector n = base.Normal();
    std::string why;
    auto side = revolveCurve(ON_LineCurve(from, to), ON_Line(base.Center(), base.Center() + n), 2 * ON_PI, tol, why);
    if (!side) return nullptr;
    CapResult capped = capPlanarHoles(*side, tol);
    if (!capped.brep || !capped.brep->IsValid() || !capped.brep->IsSolid()) return nullptr;
    return std::move(capped.brep);
}

}  // namespace

std::unique_ptr<ON_Brep> coneSolid(const ON_Circle& base, double height, double tol)
{
    if (std::abs(height) <= tol || base.Radius() <= tol) return nullptr;
    return turnAndCap(base, base.PointAt(0), base.Center() + height * base.Normal(), tol);
}

std::unique_ptr<ON_Brep> truncatedConeSolid(const ON_Circle& base, double height, double topRadius, double tol)
{
    if (std::abs(height) <= tol || base.Radius() <= tol || topRadius <= tol) return nullptr;
    const ON_3dVector up = height * base.Normal();
    if (std::abs(topRadius - base.Radius()) <= tol) {  // straight sides: a cylinder
        std::string why;
        auto b = extrudeCurve(ON_ArcCurve(base), up, true, tol, why);
        return b && b->IsSolid() ? std::move(b) : nullptr;
    }
    const ON_3dPoint top = base.Center() + up + topRadius * base.Plane().xaxis;
    return turnAndCap(base, base.PointAt(0), top, tol);
}

std::unique_ptr<ON_Brep> tubeSolid(const ON_Circle& base, double innerRadius, double height, double tol)
{
    if (std::abs(height) <= tol || innerRadius <= tol || innerRadius >= base.Radius() - tol) return nullptr;
    ON_Circle inner = base;
    inner.radius = innerRadius;
    const ON_ArcCurve a(base), b(inner);
    PlanarSurfaces ring = planarSurfaces({&a, &b}, base.Normal(), tol);
    if (ring.breps.size() != 1) return nullptr;
    auto out = extrudeBrep(*ring.breps[0], height * base.Normal(), tol);
    return out && out->IsValid() && out->IsSolid() ? std::move(out) : nullptr;
}

std::unique_ptr<ON_Brep> torusSolid(const ON_Circle& ring, double tubeRadius, double tol)
{
    if (tubeRadius <= tol || tubeRadius >= ring.Radius() - tol) return nullptr;
    const ON_3dVector x = ring.Plane().xaxis, n = ring.Normal();
    const ON_Circle section(ON_Plane(ring.Center() + ring.Radius() * x, x, n), tubeRadius);
    std::string why;
    auto b = revolveCurve(ON_ArcCurve(section), ON_Line(ring.Center(), ring.Center() + n), 2 * ON_PI, tol, why);
    return b && b->IsValid() && b->IsSolid() ? std::move(b) : nullptr;
}

namespace {

// The flat face inside a closed loop of corners.
std::unique_ptr<ON_Brep> flatFace(std::vector<ON_3dPoint> pts, const ON_3dVector& up, double tol)
{
    ON_Polyline loop;
    for (const ON_3dPoint& p : pts) loop.Append(p);
    loop.Append(pts.front());
    const ON_PolylineCurve c(loop);
    PlanarSurfaces made = planarSurfaces({&c}, up, tol);
    if (made.breps.size() != 1) return nullptr;
    return std::move(made.breps[0]);
}

ON_3dPoint centreOf(const std::vector<ON_3dPoint>& pts)
{
    ON_3dVector sum = ON_3dVector::ZeroVector;
    for (const ON_3dPoint& p : pts) sum += ON_3dVector(p);
    return ON_3dPoint(sum / double(pts.size()));
}

ON_3dVector upOf(const std::vector<ON_3dPoint>& pts)
{
    ON_3dVector n = ON_CrossProduct(pts[0] - centreOf(pts), pts[1] - centreOf(pts));
    n.Unitize();
    return n;
}

std::unique_ptr<ON_Brep> joined(std::vector<std::unique_ptr<ON_Brep>>& faces, double tol)
{
    std::vector<const ON_Brep*> all;
    for (const auto& f : faces) {
        if (!f) return nullptr;
        all.push_back(f.get());
    }
    JoinBrepsResult r = joinBreps(all, tol);
    if (r.breps.size() != 1 || !r.breps[0] || !r.breps[0]->IsValid() || !r.breps[0]->IsSolid()) return nullptr;
    return std::move(r.breps[0]);
}

}  // namespace

std::unique_ptr<ON_Brep> pyramidSolid(const std::vector<ON_3dPoint>& corners, double height, double tol)
{
    if (corners.size() < 3 || std::abs(height) <= tol) return nullptr;
    const ON_3dVector n = upOf(corners);
    const ON_3dPoint tip = centreOf(corners) + height * n;
    std::vector<std::unique_ptr<ON_Brep>> faces;
    faces.push_back(flatFace(corners, -height * n, tol));
    for (size_t i = 0; i < corners.size(); ++i) {
        const ON_3dPoint& a = corners[i], &b = corners[(i + 1) % corners.size()];
        faces.push_back(flatFace({a, b, tip}, ON_CrossProduct(b - a, tip - a), tol));
    }
    return joined(faces, tol);
}

std::unique_ptr<ON_Brep> truncatedPyramidSolid(const std::vector<ON_3dPoint>& corners, double height, double scale, double tol)
{
    if (corners.size() < 3 || std::abs(height) <= tol || scale <= 0) return nullptr;
    const ON_3dVector n = upOf(corners);
    const ON_3dPoint c = centreOf(corners);
    std::vector<ON_3dPoint> top;
    for (const ON_3dPoint& p : corners) top.push_back(c + height * n + scale * (p - c));
    std::vector<std::unique_ptr<ON_Brep>> faces;
    faces.push_back(flatFace(corners, -height * n, tol));
    faces.push_back(flatFace(top, height * n, tol));
    for (size_t i = 0; i < corners.size(); ++i) {
        const size_t j = (i + 1) % corners.size();
        faces.push_back(flatFace({corners[i], corners[j], top[j], top[i]}, ON_CrossProduct(corners[j] - corners[i], top[i] - corners[i]), tol));
    }
    return joined(faces, tol);
}

std::unique_ptr<ON_Brep> ellipsoidSolid(const ON_Plane& frame, double a, double b, double c, double tol)
{
    if (a <= tol || b <= tol || c <= tol) return nullptr;
    // The unit sphere, poles on z, as a NURBS surface, then stretched and placed.
    const ON_ArcCurve half(ON_Arc(ON_3dPoint(0, 0, -1), ON_3dPoint(1, 0, 0), ON_3dPoint(0, 0, 1)));
    std::string why;
    auto unit = revolveCurve(half, ON_Line(ON_3dPoint::Origin, ON_3dPoint(0, 0, 1)), 2 * ON_PI, 1e-6, why);
    if (!unit || unit->m_F.Count() != 1) return nullptr;
    auto* s = new ON_NurbsSurface;
    if (!unit->m_F[0].GetNurbForm(*s)) {
        delete s;
        return nullptr;
    }
    const ON_Xform stretch = ON_Xform::DiagonalTransformation(a, b, c);
    ON_Xform toWorld;
    toWorld.Rotation(ON_xy_plane, frame);
    s->Transform(toWorld * stretch);
    auto out = std::make_unique<ON_Brep>();
    ON_Surface* made = s;
    if (!out->Create(made)) {
        delete made;
        return nullptr;
    }
    if (!out->IsValid() || !out->IsSolid()) return nullptr;
    const double v = untrimmedVolume(*out);
    if (v < 0) out->Flip();
    if (!std::isnan(v)) out->SetSolidOrientationForExperts(1);
    return out;
}

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/TransformCPlane.h"

#include <cmath>

#include "core/commands/CPlaneCommand.h"

namespace dn {

ON_Xform scaleByPlaneXform(const ON_Plane& plane, double fx, double fy)
{
    return ON_Xform::ScaleTransformation(plane, fx, fy, 1.0);
}

ON_Xform scalePositionMove(const ON_3dPoint& centre, const ON_3dPoint& origin, double factor)
{
    const ON_3dPoint to = origin + factor * (centre - origin);
    return ON_Xform::TranslationTransformation(to - centre);
}

ON_3dPoint objectCentre(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    if (!o || !o->geometry) return ON_3dPoint::UnsetPoint;
    const ON_BoundingBox box = o->geometry->BoundingBox();
    return box.IsValid() ? box.Center() : ON_3dPoint::UnsetPoint;
}

ON_Xform remapXform(const ON_Plane& from, const ON_Plane& to)
{
    ON_Xform xf;
    xf.Rotation(from, to);  // origin to origin, axes to axes
    return xf;
}

ON_Plane nudgedCPlane(const ON_Plane& plane, int axis, double distance)
{
    ON_Plane p = plane;
    const ON_3dVector d = axis == 0 ? plane.xaxis : axis == 1 ? plane.yaxis : plane.zaxis;
    p.SetOrigin(plane.origin + distance * d);
    return p;
}

ON_Plane planeInFrame(const ON_Plane& world, const ON_Plane& frame)
{
    ON_Xform toLocal;
    toLocal.Rotation(frame, ON_Plane::World_xy);
    ON_Plane p = world;
    p.Transform(toLocal);
    return p;
}

ON_Plane planeFromFrame(const ON_Plane& local, const ON_Plane& frame)
{
    ON_Xform toWorld;
    toWorld.Rotation(ON_Plane::World_xy, frame);
    ON_Plane p = local;
    p.Transform(toWorld);
    return p;
}

bool samePlane(const ON_Plane& a, const ON_Plane& b, double tol)
{
    return a.origin.DistanceTo(b.origin) <= tol && (a.xaxis - b.xaxis).Length() <= tol && (a.yaxis - b.yaxis).Length() <= tol &&
           (a.zaxis - b.zaxis).Length() <= tol;
}

AutoAlignCPlaneSettings& autoAlignCPlane()
{
    static AutoAlignCPlaneSettings s;
    return s;
}

std::function<void()>& onAutoAlignCPlaneChanged()
{
    static std::function<void()> f;
    return f;
}

std::optional<ON_Plane> autoAlignPlane(const Document& doc, const ON_Plane& now)
{
    const auto sel = doc.selected();
    if (sel.size() != 1) return std::nullopt;
    const Object* o = doc.find(sel.front());
    if (!o || !o->geometry) return std::nullopt;
    const double tol = doc.absoluteTolerance();
    if (const auto* c = ON_Curve::Cast(o->geometry.get())) {
        if (c->IsLinear(tol)) return std::nullopt;  // a line lies in many planes
    } else if (const auto* b = ON_Brep::Cast(o->geometry.get())) {
        if (b->m_F.Count() != 1) return std::nullopt;
    } else {
        return std::nullopt;
    }
    const ON_Plane p = cplaneOnObject(now, *o->geometry, o->geometry->BoundingBox().Center(), tol);
    if (!p.IsValid()) return std::nullopt;
    return p;
}

}  // namespace dn

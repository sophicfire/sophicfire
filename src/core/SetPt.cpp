// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SetPt.h"

#include "core/ControlPoints.h"

namespace dn {

ON_3dPoint setCoordinates(const ON_3dPoint& p, const ON_3dPoint& target, const SetPtAxes& axes, const ON_Plane& frame)
{
    const ON_3dVector d = p - frame.origin, t = target - frame.origin;
    const double u = axes.x ? t * frame.xaxis : d * frame.xaxis;
    const double v = axes.y ? t * frame.yaxis : d * frame.yaxis;
    const double w = axes.z ? t * frame.zaxis : d * frame.zaxis;
    return frame.origin + u * frame.xaxis + v * frame.yaxis + w * frame.zaxis;
}

std::unique_ptr<ON_Geometry> setPtGeometry(const ON_Geometry& g, const std::vector<int>* points, const ON_3dPoint& target,
                                           const SetPtAxes& axes, const ON_Plane& frame, double tol)
{
    if (points) {
        std::vector<ON_3dPoint> pts = controlPoints(g);
        for (int i : *points)
            if (i >= 0 && i < int(pts.size())) pts[size_t(i)] = setCoordinates(pts[size_t(i)], target, axes, frame);
        return withControlPoints(g, pts, tol);
    }
    ON_BoundingBox bb;
    if (!g.GetTightBoundingBox(bb) || !bb.IsValid()) bb = g.BoundingBox();
    const ON_3dPoint c = bb.Center();
    std::unique_ptr<ON_Geometry> out(ON_Geometry::Cast(g.Duplicate()));
    if (!out || !out->Translate(setCoordinates(c, target, axes, frame) - c)) return nullptr;
    return out;
}

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// A width that follows the mouse (Bevel, BevelVertex, MeshBevel; the user, 2026-12-12: only a typed number or a midpoint
// snap changed the preview). The cursor's point is on the construction plane, usually far from a corner up on a solid, so
// its distance was always past the widest bevel. Measured on the line of sight instead: how far the cursor is, as seen,
// from the nearest picked point or edge.

#include <algorithm>
#include <optional>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct CursorWidth {
    double width = 0;
    ON_3dPoint from = ON_3dPoint::UnsetPoint;  // on the picked point or edge
    ON_3dPoint to = ON_3dPoint::UnsetPoint;    // under the cursor, as far away as `from`
};

// `anchors`: the picked edges, and the picked points as lines of no length. `ray`: the line of sight through the cursor
// (unset: none); it is used when `point` is on it (the cursor's plain point) or unset. A point off it (typed) is measured
// straight. Nothing without anchors, or with neither a point nor a ray.
inline std::optional<CursorWidth> widthAtCursor(const std::vector<ON_Line>& anchors, const std::optional<ON_Line>& ray, const ON_3dPoint& point)
{
    bool sight = ray && ray->Length() > 0;
    if (sight && point.IsValid()) {
        const ON_3dPoint on = ray->ClosestPointTo(point);
        sight = on.DistanceTo(point) <= 1e-6 * std::max({1.0, point.MaximumCoordinate(), ray->from.DistanceTo(point)});
    }
    if (!sight && !point.IsValid()) return std::nullopt;
    std::optional<CursorWidth> best;
    for (const ON_Line& a : anchors) {
        CursorWidth w;
        double t = 0;
        if (!sight) {
            if (a.Length() > 0) a.ClosestPointTo(point, &t);
            w.from = a.PointAt(std::clamp(t, 0.0, 1.0)), w.to = point;
        } else {
            double s = 0;
            if (a.Length() > 0 && !ON_IntersectLineLine(*ray, a, &s, &t, 0.0, false)) t = 0;  // seen end on
            w.from = a.PointAt(std::clamp(t, 0.0, 1.0)), w.to = ray->ClosestPointTo(w.from);
        }
        w.width = w.from.DistanceTo(w.to);
        if (!best || w.width < best->width) best = w;
    }
    return best;
}

}  // namespace dn

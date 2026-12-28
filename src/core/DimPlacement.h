// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Which plane a linear dimension lies in when it is made in a view that does not look straight at the construction plane
// (Perspective, isometric; docs/commands/dim_linear.md, section 7): a width or a height on a wall stands upright in the
// wall's plane, a length on the ground lies flat. The line's place is where the mouse ray meets that plane.

#include <optional>
#include <vector>

#include "core/Dimension.h"
#include "core/Document.h"

namespace dn {

enum class DimPlaneMode { Auto, Flat, Upright };
const char* dimPlaneModeName(DimPlaneMode m);

// How the third point was given: with `ray` and not `exact`, only the ray counts (the cursor over nothing); otherwise
// the point itself (typed, or an object snap's). `look`: the way the view looks; unset: not known.
struct DimCursor {
    ON_3dPoint point = ON_3dPoint::UnsetPoint;
    std::optional<ON_Line> ray;
    std::optional<ON_3dVector> look;
    bool exact = true;
    bool loose = false;  // snapped anywhere along a curve (Near): it does not choose the plane
    bool parallel = false;  // a parallel view: the ray reaches both ways
};

// An upright flat face (or an upright dimension) one or both of the points lie on: the level direction along it, and
// whether the face goes on past the first point that way and the other way.
struct UprightFace {
    ON_3dVector along;
    bool both = false;
    bool ahead = false, behind = false;
};
std::vector<UprightFace> uprightFacesAt(const Document& doc, const ON_3dVector& up, const ON_3dPoint& p1, const ON_3dPoint& p2);

struct DimPlacement {
    ON_Plane plane;       // the dimension's; its points are taken onto it
    DimKind kind = DimKind::Auto;
    ON_3dPoint linePoint = ON_3dPoint::UnsetPoint;
    bool upright = false;
    bool height = false;  // one point above the other: only the side it stands out to is chosen
};

// Whether the plane is chosen here at all: a level construction plane, seen neither straight from above nor from below.
// Otherwise dimensions are made in the construction plane as ever (makeLinearDimension).
bool choosesDimPlane(const ON_Plane& cplane, const std::optional<ON_3dVector>& look);
DimPlacement placeDimension(DimKind kind, DimPlaneMode mode, const ON_Plane& cplane, const ON_3dPoint& p1, const ON_3dPoint& p2,
                            const DimCursor& cursor, const std::vector<UprightFace>& faces, double tolerance);
// The dimension of a placement (its points taken onto the plane first). Null when they make no length that way.
std::unique_ptr<ON_DimLinear> makePlacedDimension(const DimPlacement& at, const ON_3dPoint& p1, const ON_3dPoint& p2);
// The mouse ray's point on a plane, in front of the viewer (a parallel view's anywhere along it); unset when it does not
// meet it.
ON_3dPoint rayOnPlane(const DimCursor& cursor, const ON_Plane& plane);

}  // namespace dn

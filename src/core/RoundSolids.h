// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Cone, truncated cone, tube and torus as closed polysurfaces (docs/commands/cone_tube_torus.md).
// Their round parts are exact surfaces of revolution; flat ends are planar faces. Null if a solid cannot be made.

#include <memory>
#include <vector>

#include "opennurbs.h"

namespace dn {

// `base` on its plane; the apex `height` along the circle's normal (negative: the other way).
std::unique_ptr<ON_Brep> coneSolid(const ON_Circle& base, double height, double tol);
std::unique_ptr<ON_Brep> truncatedConeSolid(const ON_Circle& base, double height, double topRadius, double tol);
// Outer wall `base`, inner wall `innerRadius` on the same plane.
std::unique_ptr<ON_Brep> tubeSolid(const ON_Circle& base, double innerRadius, double height, double tol);
// `ring` is the circle through the middle of the tube.
std::unique_ptr<ON_Brep> torusSolid(const ON_Circle& ring, double tubeRadius, double tol);

// Corners of a regular polygon (counterclockwise seen from its `up` side, which is where the height goes for a
// positive height): a pyramid with its tip above their centre. Planar faces, N + 1 of them.
std::unique_ptr<ON_Brep> pyramidSolid(const std::vector<ON_3dPoint>& corners, double height, double tol);
// A top the same shape as the base, `scale` of its size (1: a prism). N + 2 planar faces.
std::unique_ptr<ON_Brep> truncatedPyramidSolid(const std::vector<ON_3dPoint>& corners, double height, double scale, double tol);
// Half axes a, b along `frame`'s x and y, and c along its normal, which runs pole to pole. One exact rational face.
std::unique_ptr<ON_Brep> ellipsoidSolid(const ON_Plane& frame, double a, double b, double c, double tol);

}  // namespace dn

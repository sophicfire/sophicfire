// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// OrientOnCrv (docs/commands/orient_on_crv.md): objects set on a curve, following its direction.

#include "opennurbs.h"

namespace dn {

// The curve's frame at the point of `c` nearest p, as the construction plane `cplane` is carried there:
// - perpendicular false: x along the curve's tangent, z as near the construction plane's z as can be (its part
//   square to the tangent);
// - perpendicular true: z along the tangent, y as near the construction plane's z as can be (a profile drawn flat
//   stands up on the curve, its front edge upward).
// Where the tangent runs along the construction plane's z, its y is used instead. flip: the tangent the other way;
// then turned `degrees` about the tangent. False where the curve has no direction.
bool curveFrameAt(const ON_Curve& c, const ON_3dPoint& p, const ON_Plane& cplane, bool perpendicular, bool flip,
                  double degrees, ON_Plane& out);

// The move taking `from` (the construction plane through the base point) onto the curve's frame at p.
ON_Xform orientOnCurve(const ON_Plane& from, const ON_Curve& c, const ON_3dPoint& p, bool perpendicular, bool flip,
                       double degrees);

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// MatchCrvDir and CrvSeam (docs/commands/crv_seam_dir.md): which way curves run, matched to another; and where a
// closed curve starts.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

// Whether `c` runs against `ref`. Both closed: they go round different ways, seen along the normal of ref's plane
// (`up` when ref is not flat). Otherwise: at c's middle, c's direction and ref's direction at the point of ref
// nearest it are more than 90 degrees apart.
bool runsAgainst(const ON_Curve& c, const ON_Curve& ref, const ON_3dVector& up);

// The closed curve `c` starting at the point of it nearest `p` (same shape; a polyline or polycurve gains a joint
// there when it falls inside a segment; a circle stays a circle). Null, with `why`, for an open curve.
std::unique_ptr<ON_Curve> withSeamAt(const ON_Curve& c, const ON_3dPoint& p, double tol, std::string& why);

// Closed curves lined up: each after the first turned to go round the same way as the one before, and started where
// the ray from its middle, in the direction the one before starts from its own middle, crosses it. Copies, in order.
std::vector<std::unique_ptr<ON_Curve>> seamsLinedUp(const std::vector<const ON_Curve*>& curves, const ON_3dVector& up, double tol);

}  // namespace dn

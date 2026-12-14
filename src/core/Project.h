// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Project (docs/commands/project.md): curves onto surfaces and polysurfaces along a direction.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

// Where `c`, swept along `dir` both ways, meets `target`: curves lying on it (within `tol`), one per
// piece. Parts of `c` that miss `target` give nothing.
std::vector<std::unique_ptr<ON_Curve>> projectCurve(const ON_Curve& c, const ON_Brep& target, const ON_3dVector& dir,
                                                    double tol);

// Loose: each control point of `c` moved along `dir` (either way, the nearer hit) onto the single surface
// `target`; the curve keeps its control points. Null, with `why`, when a control point misses it.
std::unique_ptr<ON_Curve> projectControlPoints(const ON_Curve& c, const ON_Brep& target, const ON_3dVector& dir,
                                               double tol, std::string& why);

}  // namespace dn

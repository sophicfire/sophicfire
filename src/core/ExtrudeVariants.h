// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Extrusions to a point, with a draft angle, and along a curve, for curves and for surfaces
// (docs/commands/extrude_variants.md).

#include <memory>
#include <string>

#include "opennurbs.h"

namespace dn {

// Every point of the profile joined straight to `apex`. Curves: a cone surface (with `cap`, a closed planar
// curve's base is filled too: a solid). Surfaces: the side faces; with `solid` the surface itself as the base.
std::unique_ptr<ON_Brep> extrudeCurveToPoint(const ON_Curve& c, const ON_3dPoint& apex, bool cap, double tol, std::string& why);
std::unique_ptr<ON_Brep> extrudeSurfaceToPoint(const ON_Brep& b, const ON_3dPoint& apex, bool solid, double tol, std::string& why);

// Swept along `v` while the outline draws in by the draft `angle` (radians; positive: into the area the
// profile encloses, so the far end is smaller; for an open curve, to its left seen along v). The profile must
// be planar; the far outline is the profile offset in its plane by height * tan(angle), corners kept sharp.
// With `bothSides` it is swept both ways from the profile, drawing in towards each end.
std::unique_ptr<ON_Brep> extrudeCurveTapered(const ON_Curve& c, const ON_3dVector& v, double angle, bool bothSides,
                                             bool cap, double tol, std::string& why);
std::unique_ptr<ON_Brep> extrudeSurfaceTapered(const ON_Brep& b, const ON_3dVector& v, double angle, bool bothSides,
                                               bool solid, double tol, std::string& why);

// The profile moved (not turned) along `path`, from the path's start to its end.
std::unique_ptr<ON_Brep> extrudeCurveAlong(const ON_Curve& c, const ON_Curve& path, bool cap, double tol, std::string& why);
std::unique_ptr<ON_Brep> extrudeSurfaceAlong(const ON_Brep& b, const ON_Curve& path, bool solid, double tol, std::string& why);

}  // namespace dn

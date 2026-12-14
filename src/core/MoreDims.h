// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// More dimensions (docs/commands/more_dims.md): DimRotated, DimOrdinate, DimCurveLength, DimArea, Centermark and
// DimRecenterText. Each is kept as the nearest openNURBS annotation, so Rhino reads it with the right number:
//   rotated     -> ON_DimLinear (rotated: its dimension line at the given angle)
//   ordinate    -> ON_DimOrdinate (the plane's origin is the base point)
//   centre mark -> ON_Centermark
//   curve length, area -> ON_Leader whose words are the number (no Rhino type of their own in openNURBS here)

#include <memory>
#include <optional>
#include <string>

#include "core/Dimension.h"
#include "opennurbs.h"

namespace dn {

// The distance between p1 and p2 along a direction at `angle` radians from the construction plane's x (turning
// towards its y), the dimension line through `linePoint`. Null when the points make no length that way.
std::unique_ptr<ON_DimLinear> makeRotatedDimension(const ON_Plane& cplane, double angle, const ON_3dPoint& p1,
                                                   const ON_3dPoint& p2, const ON_3dPoint& linePoint);

enum class OrdinateAxis { Auto, X, Y };
// Which coordinate an ordinate shows for a leader pulled from `point` to `leaderPoint`: pulled more across (along the
// plane's x) gives X, more up or down gives Y (the card's rule).
OrdinateAxis ordinateAxisFor(const ON_Plane& plane, const ON_3dPoint& point, const ON_3dPoint& leaderPoint);
// An ordinate dimension: the X or Y coordinate of `point` measured from `base` in `cplane`'s directions, the leader
// ending at `leaderPoint`. Auto chooses by ordinateAxisFor. Null when the leader point is the point itself.
std::unique_ptr<ON_DimOrdinate> makeOrdinateDimension(const ON_Plane& cplane, const ON_3dPoint& base, const ON_3dPoint& point,
                                                      const ON_3dPoint& leaderPoint, OrdinateAxis axis = OrdinateAxis::Auto);

// A centre mark at a circle's (or arc's) centre; `extend`: the lines run out past the circle as well.
std::unique_ptr<ON_Centermark> makeCentermark(const ON_Circle& circle, bool extend);

// The length of a curve, written along it: a leader that runs beside the curve, `offset` from it on the side of
// `location` (the curve's plane when it is planar, otherwise `cplane`), its words the length. Null for a curve of no
// length.
std::unique_ptr<ON_Leader> makeCurveLengthDimension(const ON_Curve& c, const ON_Plane& cplane, const ON_3dPoint& location,
                                                    const std::string& text);
// The length as shown: the style's decimal places.
std::string curveLengthText(const ON_Curve& c, const ON_DimStyle& style = defaultDimStyle());

// An area's leader: the arrow at `target` (on the object), the words at `textPoint`, in a plane through the target
// parallel to `cplane`.
std::unique_ptr<ON_Leader> makeAreaDimension(const ON_3dPoint& target, const ON_3dPoint& textPoint, const ON_Plane& cplane,
                                             const std::string& text);
// The area of a closed planar curve, a surface or polysurface, or a mesh; nothing for anything else (an open curve, one
// not flat).
std::optional<double> areaOf(const ON_Geometry& g, double tolerance);

// Moves a dimension's number to `at` (taken onto its plane): as dragging it does.
bool moveDimensionText(ON_Dimension& d, const ON_3dPoint& at);
// Whether its number was moved off its own place.
bool dimensionTextMoved(const ON_Geometry& g);
// A copy of the dimension with its number back in its own place; null when it is not a dimension or was not moved.
std::unique_ptr<ON_Geometry> recenteredDimension(const ON_Geometry& g);

// Drawing the two kinds Dimension.cpp hands over to here.
DimDrawing ordinateDrawing(const ON_DimOrdinate& d, const ON_DimStyle& style, double scale);
DimDrawing centermarkDrawing(const ON_Centermark& d, const ON_DimStyle& style, double scale);

}  // namespace dn

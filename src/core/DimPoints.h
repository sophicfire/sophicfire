// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// A dimension's (and a leader's) control points, as PointsOn shows them (docs/commands/dim_linear.md, section 8), and the
// dimension with them moved. They stay in the dimension's own plane:
//   linear    the two points measured, the dimension line's two ends (either moves the line), the number
//   radius    the centre, the point on the circle, the leader's end
//   angle     the vertex, the two sides' points, the arc's middle, the number
//   ordinate  the point, the leader's end
//   leader    its points
// Texts, dots and centre marks have none.

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

std::vector<ON_3dPoint> dimensionPoints(const ON_Annotation& a);
// Null (with `why`) when the points no longer make a dimension.
std::unique_ptr<ON_Geometry> withDimensionPoints(const ON_Annotation& a, const std::vector<ON_3dPoint>& points, std::string& why);

// The style an annotation is drawn in, for where its number stands: the document's, set by the window for its own thread;
// without it, DNURBS's own style.
void setDimensionStyleLookup(std::function<const ON_DimStyle*(const ON_Annotation&)> lookup);

}  // namespace dn

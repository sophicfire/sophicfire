// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Revision clouds (docs/commands/rev_cloud.md): a closed planar outline turned into a ring of arcs, each bulging
// outwards, to circle a change on a drawing.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct RevCloudResult {
    std::unique_ptr<ON_PolyCurve> curve;  // closed, all arcs, in the outline's plane; null when refused
    int arcs = 0;
    std::string why;  // why it was refused
};

// Points about every `arcLength` along the closed planar curve `c` (each stretch between its corners divided evenly,
// so corners stay points of the cloud), joined by arcs bulging outwards by a quarter of their chord.
RevCloudResult revCloud(const ON_Curve& c, double arcLength, double tol);
// The same for the polygon through `corners` (closed back to the first; at least three, in one plane).
RevCloudResult revCloudPolygon(const std::vector<ON_3dPoint>& corners, double arcLength, double tol);

// Calligraphy (batch 19, docs/commands/rev_cloud.md 第 7 节): the inner edge of a cloud drawn with a pen's thick and
// thin: the cloud's points moved inwards by `width` (along each point's inward bisector) and joined by arcs bulging
// half as much, so the band between it and the cloud is thin at the points and thick in the middle of each arc. Null
// when `cloud` is not a cloud of arcs.
std::unique_ptr<ON_PolyCurve> calligraphyInner(const ON_PolyCurve& cloud, double width);

// Freehand (batch 19): the points of a dragged stroke kept about every `arcLength` (the first always), for
// revCloudPolygon. `stroke`: the cursor's places as it was dragged, in order.
std::vector<ON_3dPoint> freehandCorners(const std::vector<ON_3dPoint>& stroke, double arcLength);

// The arc length a cloud starts with: a view `viewWidth` wide divided by 40, rounded to a whole number (to one
// significant digit below 1).
double defaultCloudArcLength(double viewWidth);

}  // namespace dn

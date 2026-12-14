// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// PointCloud, ReducePointCloud (docs/commands/point_cloud.md).

#include <vector>

#include "opennurbs.h"

namespace dn {

// One cloud of the points of point objects and clouds; the clouds' colours kept when every piece is a cloud with them.
ON_PointCloud mergePoints(const std::vector<const ON_Geometry*>& pieces);

// PointCloud Add (docs/commands/toolbar_variants_1.md): `target` with the points of `added` after its own. Each added
// piece is a point object (with its display colour) or a cloud. What the target carries per point (colours, normals,
// values) is kept and carried on for the added points: a cloud's own when it has them, else the point object's colour,
// a zero normal, a zero value.
ON_PointCloud addPoints(const ON_PointCloud& target, const std::vector<std::pair<const ON_Geometry*, ON_Color>>& added);
// PointCloud Remove: `c` without the points at `drop` (indices); colours, normals and values kept for the rest.
ON_PointCloud withoutPoints(const ON_PointCloud& c, const std::vector<int>& drop);

// About `fraction` of the points, spread evenly: space is cut into equal cubes (their size found to give that many) and
// the point nearest each occupied cube's middle stays.
ON_PointCloud reduceToFraction(const ON_PointCloud& c, double fraction);

// Points kept so no two are nearer than `spacing` (each in turn stays unless one already kept is that near).
ON_PointCloud reduceToSpacing(const ON_PointCloud& c, double spacing);

}  // namespace dn

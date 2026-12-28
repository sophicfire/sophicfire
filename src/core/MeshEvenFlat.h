// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 58H (docs/commands/batch58_scores.md, item 26): a mesh Boolean's flat faces round the cut meshed again with
// well-shaped triangles. Where a cylinder's facets meet a box's grid the cut leaves long spiky triangles round the hole's
// rim; each flat region of the result (faces in one plane, joined by edges) with poor triangles is cut again on the same
// outline (refineGraded: small triangles next to a finely divided stretch of outline, growing away from it), so the faces
// next to it still meet it point for point and the mesh stays closed.
#include <vector>

#include "opennurbs.h"

namespace dn {

struct EvenFlatResult {
    int regions = 0;           // flat regions meshed again
    int before = 0, after = 0; // their triangles
};
// `m` changed in place (quads become triangles when anything is done). Regions whose worst angle is at least `minAngle`
// degrees, or with fewer than six triangles (a cylinder's facet, thin by nature), are left as they are.
// `before` (a Boolean's inputs): only regions with a point none of them has, that is regions this cut went through, are
// looked at. Without it a form cut again and again (holes opened one ball at a time) had every earlier cut's faces
// worked through once more at each cut, and each cut took longer than the last.
EvenFlatResult evenFlatRegions(ON_Mesh& m, double minAngle = 15, const std::vector<const ON_Mesh*>& before = {});

}  // namespace dn

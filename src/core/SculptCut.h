// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SculptCut (docs/commands/sculpt_ai.md, card SCULPT-AI-H): a mesh cut through by a plane, or by the surface a curve
// makes when it is drawn out along a direction, one side kept and the cut closed with faces. The faces are cut exactly
// at the plane; along a curve the faces are first made finer where they cross it, until the cut lies within a tolerance
// of the curve's surface. Model units throughout.
#pragma once

#include <memory>
#include <string>

#include "opennurbs.h"

namespace dn {

struct SculptCutRequest {
    // One of the two: a plane (through `planeAt`, normal `planeNormal`), or a curve drawn out both ways along
    // `direction` (zero: the normal of the curve's own plane).
    bool byPlane = true;
    ON_3dPoint planeAt = ON_3dPoint::Origin;
    ON_3dVector planeNormal = ON_3dVector::ZAxis;
    const ON_Curve* curve = nullptr;
    ON_3dVector direction = ON_3dVector::ZeroVector;
    // The side kept. A plane: Below (what the normal points away from; the default) or Above. A closed curve: Inside or
    // Outside. An open curve: Left or Right of the curve as it runs, seen with the direction pointing at the eye (its
    // ends are carried on straight). Any cut: Point, the side `keepPoint` is on.
    enum class Keep { Default, Below, Above, Inside, Outside, Left, Right, Point };
    Keep keep = Keep::Default;
    ON_3dPoint keepPoint = ON_3dPoint::Origin;
    bool cap = true;       // the cut closed with faces
    double tolerance = 0;  // a curve's cut: how far the cut line may lie from the curve's surface (0: 0.001 x the size)
};

struct SculptCutResult {
    std::unique_ptr<ON_Mesh> mesh;  // null: `why` says why nothing was cut
    std::string why;
    std::string kept;  // the side kept, in words
    int facesBefore = 0, facesAfter = 0, pointsBefore = 0, pointsAfter = 0;
    int cutPoints = 0;      // points made on the cut
    int refined = 0;        // points added to make the faces finer along a curve before cutting
    int loops = 0;          // closed runs of the cut line
    int openRuns = 0;       // runs that do not close (the mesh was open there)
    double cutLength = 0;   // the cut line's whole length
    double offCurve = 0;    // a curve's cut: how far the cut line lies from the curve's surface, at most
    bool capped = false;    // the cut was closed with faces
    int capFaces = 0;
    double capArea = 0;
    std::string capWhy;     // asked and not closed: why
    bool closedBefore = false, closedAfter = false;
    double volumeBefore = 0, volumeAfter = 0;  // when closed
    double areaBefore = 0, areaAfter = 0;
    ON_BoundingBox box;  // the result's
};

SculptCutResult sculptCut(const ON_Mesh& mesh, const SculptCutRequest& rq);

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// ProjectToTarget (docs/commands/remesh_retopo.md): a SubD or mesh put onto a reference object (a sculpted high mesh,
// a SubD, a surface): its points moved onto the reference, refined a level and moved again, `iterations` times in all.
//
// A SubD is fitted so its smooth (limit) surface lies on the reference: each round moves every control point by how far
// its limit point is from the reference (the nearest point, or along its normal), after a little sliding along the
// surface towards its neighbours (Smooth) so the net does not fold. A mesh's points are moved onto the reference the same
// way and its faces split in four between rounds.

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

class TriangleTree;

struct ProjectToTargetSettings {
    int iterations = 3;     // projections; each after the first comes after one more level of subdivision
    double smooth = 0.2;    // 0..1: how far points slide towards their neighbours' mean (along the surface) per round
    bool alongNormal = false;  // along the point's normal (both ways) instead of to the nearest point
    int rounds = 12;        // fitting rounds for each projection
    // Lines the net's edges follow (the polygroups' borders, the user, 2026-11-17): a SubD control point whose smooth
    // surface point lies on one (within a fifth of an edge) does not slide, so the edge loop along it stays there.
    std::vector<std::vector<ON_3dPoint>> keepOn;
    // Card FIT-B (docs/commands/fit_to_reference.md): control points on creased edges (edges between two faces tagged
    // crease, not open edges) stay where they are, so a crease snapped onto a feature line survives the fit.
    bool keepCreases = true;
    // Card FIT-B: 0..1, a fairness pull each round: every free control point drawn towards its neighbours' mean (in all
    // directions, not only along the surface), balanced against the fit, so panels between feature lines do not pillow
    // or follow a faceted reference's facets. 0: off (the fit alone).
    double fair = 0;
    // Card FIT-B: a half model's open edges on a world plane (x = 0, y = 0 or z = 0, the whole net on one side) slide in
    // that plane only, so the half still meets its mirror image.
    bool keepMirrorPlane = true;
};

// What projectSubDToTarget kept (card FIT-B), for the command's answer.
struct ProjectToTargetReport {
    int creasesBefore = 0, creasesAfter = 0;  // edges between two faces tagged crease
    int fixedPoints = 0;                      // control points held (creases, KeepOn lines), last iteration
    int mirrorPoints = 0;                     // points kept on a mirror plane, last iteration
    std::string mirrorPlanes;                 // "y = 0"
};
// Edges between two faces tagged crease.
int interiorCreaseCount(const ON_SubD& s);

std::unique_ptr<ON_SubD> projectSubDToTarget(const ON_SubD& s, const TriangleTree& target, const ProjectToTargetSettings& p,
                                             std::string* why = nullptr, const std::function<bool(double)>& progress = {},
                                             ProjectToTargetReport* report = nullptr);
ON_Mesh projectMeshToTarget(const ON_Mesh& m, const TriangleTree& target, const ProjectToTargetSettings& p,
                            const std::function<bool(double)>& progress = {});

// A mesh's faces split in four (a point in each edge's middle, one in each quad's middle).
ON_Mesh splitMeshFaces(const ON_Mesh& m);

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 39Y (docs/commands/batch39_plan.md): reading a generated mesh (an image-to-3D result, a scan) for modelling it
// again, so the AI does not write its own parsers:
//  - its skeleton: the centre lines of its bars, legs and frames as branches between ends and junctions, with the
//    section's size (width and thickness, and which way the width runs) at points along each branch;
//  - its sections by given planes, as closed loops with their sizes;
//  - its mirror plane (a vertical one, once up is +z) and the height of its biggest upward-facing area (a seat, a table
//    top, a shelf), for sizing it to a known measure.
//
// Our own code after published ideas: the mesh is filled into voxels (inside where the winding number is over a half),
// thinned to curves by removing simple points (a point whose removal changes no connection: one 26-connected piece of
// the solid around it and one 6-connected piece of the empty space, after Bertrand and Malandain) from the six sides in
// turn, ends kept; short twigs from surface bumps are pruned; branches traced between ends and junctions; each branch's
// section is the mesh cut by the plane across it at that point.

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct SkeletonSettings {
    int cells = 160;         // voxels along the box's longest side (the thinnest part should be 3 or more across)
    double voxel = 0;        // or the voxel size itself (model units; 0: from cells)
    double prune = 2.5;      // twigs shorter than this many times the radius where they leave are dropped
    int sectionsPerBranch = 3;  // sections measured along each branch (at least the middle one)
};

struct SkeletonSection {
    double along = 0;            // distance from the branch's start
    ON_3dPoint at;               // on the centre line
    ON_3dVector tangent;         // the branch's direction there (the cutting plane's normal)
    double width = 0, thickness = 0;  // the section's longer and shorter extent across
    ON_3dVector widthDir;        // which way the width runs
    double area = 0;
    bool found = false;          // false: no closed loop round the point (the cut passes a junction or a hole)
};

struct SkeletonBranch {
    int from = -1, to = -1;           // node indices (the same for a loop)
    std::vector<ON_3dPoint> points;   // the centre line, smoothed, about a voxel apart
    std::vector<double> radius;       // the distance to the surface at each point
    double length = 0;
    std::vector<SkeletonSection> sections;
    // Card 39T4: a flat bar (a strip much wider than thick, but narrow: an armrest, a back slat), not a plate; its
    // sections give its width x thickness.
    bool flat = false;
};

struct SkeletonNode {
    ON_3dPoint at;
    int degree = 0;  // branches meeting there (1: an end)
    bool onPlate = false;  // where bars meet a plate (the plate counts once in degree)
};

// Card 39Y round 2: a plate-like part (a seat, a panel): thinning leaves dozens of short branches in it, so they are
// taken out and the part reported as a plate.
struct SkeletonPlate {
    ON_3dPoint centre;
    ON_3dVector normal;
    double thickness = 0;          // across the plate (twice the mean distance to the surface on its centre lines)
    double width = 0, depth = 0;   // its outline's extents in the plate (longer, shorter)
    ON_3dVector widthDir;
    double area = 0;               // the outline's area
    ON_BoundingBox box;            // the outline's box on the world axes
    std::vector<ON_3dPoint> outline;  // the outline (closed), where the mid-plane cuts the mesh
    int branches = 0;              // centre-line pieces it took in
};

struct MeshSkeletonResult {
    bool ok = false;
    std::string why;
    double voxel = 0;
    int voxelsInside = 0;
    std::vector<SkeletonNode> nodes;
    std::vector<SkeletonBranch> branches;
    std::vector<SkeletonPlate> plates;
    int pruned = 0;
};

MeshSkeletonResult meshSkeleton(const ON_Mesh& mesh, const SkeletonSettings& s, const std::function<bool(double)>& progress = {});

// The section loop of the mesh in `plane` round (or nearest) `near`, with its size; `found` false when the plane misses.
SkeletonSection sectionAround(const ON_Mesh& mesh, const ON_Plane& plane, const ON_3dPoint& near);

// Every closed loop where the plane cuts the mesh.
struct SectionLoop {
    std::vector<ON_3dPoint> points;  // closed: the last is the first
    ON_3dPoint centre;               // the area centre
    double area = 0, perimeter = 0;
    double width = 0, thickness = 0;  // longer and shorter extent in the plane (its own main directions)
    ON_3dVector widthDir;
    ON_BoundingBox box;              // on the world axes
    bool closed = true;
};
std::vector<SectionLoop> meshSectionsAt(const ON_Mesh& mesh, const ON_Plane& plane);

// A vertical mirror plane (normal across z) of the mesh: through `point` with `normal`; `meanError` and `maxError` how far
// the mirrored surface lies from the mesh (model units; mean over points spread by area), `relError` the mean over the
// box's diagonal. Nothing when the mesh has no area.
struct VerticalMirror {
    ON_3dPoint point;
    ON_3dVector normal;
    double angle = 0;       // degrees from the x axis to the normal, about z (0: the plane x = point.x)
    double meanError = 0, maxError = 0, relError = 0;
};
std::optional<VerticalMirror> findVerticalMirror(const ON_Mesh& mesh);

// The height (z) of the mesh's biggest upward-facing area above its lowest 5% (a seat, a table top, a shelf), and that
// area; nothing when none faces up.
struct UpwardLevel {
    double z = 0, area = 0, share = 0;  // share: of all upward-facing area above the lowest 5%
};
std::optional<UpwardLevel> upwardLevel(const ON_Mesh& mesh);

// Skeleton in words (one branch a line) for the command's answer; `maxBranches` lines at most.
std::string skeletonText(const MeshSkeletonResult& r, size_t maxBranches = 60);

}  // namespace dn

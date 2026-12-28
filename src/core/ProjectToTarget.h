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
    // 2026-12-23, meshes only (the user: a ball projected straight onto a bust came out as spikes and fans over the
    // shoulders): a ball has more of its points over the head than the head needs and fewer over the shoulders than
    // they need, and moving points cannot even that out. So a mesh of triangles that started far from its target is
    // made of even triangles again on its way and once it lies on the target (isotropicRemesh, each point put back on
    // the target; the edge its own mean edge made shorter as its area shrinks): about as many faces as before, but not
    // the same ones. 0 as said (Remesh=Auto), 1 always
    // (Yes; quads are cut into triangles for it), -1 never (No: every face kept, only its points moved).
    int remesh = 0;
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
// What projectMeshToTarget did, for the command's answer (2026-12-23, the user: a ball projected straight onto a bust
// came out as spikes and fans, and at times could not be stored at all).
struct ProjectMeshReport {
    // The mesh started far from its target (95 of 100 points further than two of its edges): brought to it in `steps`
    // steps, its points kept spread between them, instead of each point going straight to where it lands.
    bool far = false;
    int steps = 0;
    double startedOff = 0;  // how far 95 of 100 of its points were from the target, model units
    double edge = 0;        // its mean edge then
    int faces = 0;          // of the result
    // Faces more than six times as long as wide (the longest edge over the height on it), before and after.
    int longBefore = 0, longAfter = 0;
    // Faces that came out without area (two corners at one place, or all on a line) and were taken out, their points
    // made one: what is given back can always be stored.
    int collapsed = 0;
    // Made of even triangles again on the target (ProjectToTargetSettings::remesh): `facesIn` faces went in, and
    // `longLanded` of them were more than six times as long as wide when they had landed.
    bool remeshed = false;
    int facesIn = 0, longLanded = 0;
    // 2026-12-27 (the user, a Taihu stone: "is this a broken face?"): places where the target has an opening (a hole
    // through it, a deep hollow) and the mesh a skin over it. The skin's points have nowhere to land but the opening's
    // walls, each on the wall nearest to it, and the faces between them were pulled across the opening as long slivers
    // lying over each other; a Remesh after that left pierced films and loose crumbs. Moving points cannot open a hole.
    // So each such place is found (edges much longer than the mesh's own whose middle is off the target) and said, with
    // where and how wide; where the faces are kept (no remesh, one iteration) its points are put back where they were
    // (`held` of them), so the skin stays a clean cap to be cut open (a ball, MeshBooleanDifference) and projected again.
    struct Span {
        ON_3dPoint centre = ON_3dPoint::Origin;
        double across = 0;
        int faces = 0;
    };
    std::vector<Span> spans;  // the widest first
    int held = 0;
};
// A mesh far from its target is brought to it in steps (see ProjectMeshReport); one already near it goes as before, each
// point to where it lands, three rounds, sliding by `smooth` in between.
ON_Mesh projectMeshToTarget(const ON_Mesh& m, const TriangleTree& target, const ProjectToTargetSettings& p,
                            const std::function<bool(double)>& progress = {}, ProjectMeshReport* report = nullptr);

// A mesh's faces split in four (a point in each edge's middle, one in each quad's middle).
ON_Mesh splitMeshFaces(const ON_Mesh& m);

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 72G part 2 (docs/commands/batch72_node_ecosystem.md, 72G 结构网): structural nets, without Qt. Reciprocal frames
// on a mesh, Chebyshev nets on a surface (the compass method), principal stress lines (a fast plate approximation) and
// shortest paths and straightest geodesics on a mesh. The members are drawn with batch 52's sections
// (structure::memberMesh) by the nodes. Our own code from the textbook methods named at each function.

#include <string>
#include <vector>

#include "core/PolyMesh.h"
#include "opennurbs.h"

namespace dn::nodes::nets {

// A line through points with the surface's normal at each (for a member's depth direction).
struct NetLine {
    ON_Polyline line;
    std::vector<ON_3dVector> up;
};

// ---- reciprocal frames
struct ReciprocalResult {
    std::vector<NetLine> bars;         // one per edge of the mesh
    std::vector<ON_3dPoint> contacts;  // where a bar rests on the next (on the lower bar's axis)
    int fans = 0;                      // points where the bars round it rest on each other
    double moved = 0;                  // the last round's largest change (how settled it is)
};
// Each edge of the mesh a bar; round every point the bars rest on one another in turn (a fan, the reciprocal frame):
// bar j's end lies on bar j + 1 at `engagement` (0..0.45) of its length from the point, `diameter` above it (the bars
// touch). Round open edges the last bar of a fan ends at the point. `clockwise` turns every fan the other way. Found by
// repeating the placement until it settles (bars rest on bars that are themselves moved).
ReciprocalResult reciprocal(const PolyMesh& pm, double engagement, double diameter, bool clockwise, int iterations = 20000);

// ---- Chebyshev nets
struct ChebyshevOptions {
    ON_3dPoint start = ON_3dPoint::Origin;
    double angle = 45;     // degrees: the first family's direction from the surface's u direction at the start
    double between = 90;   // degrees: between the two families at the start
    double length = 1;     // every bar of the net this long
    int count = 40;        // steps each way from the start at most
};
struct ChebyshevResult {
    std::vector<NetLine> warps, wefts;        // the two families
    std::vector<ON_3dPoint> nodes;
    PolyMesh mesh;                            // the net's quads
    double minAngle = 0, maxAngle = 0;        // degrees, between the families at the nodes
    double worstLength = 0;                   // the largest difference of a bar's length from `length`
    std::string why;
};
// A Chebyshev net (a net of equal bars, a woven or lath grid shell): two lines of bars from the start along the two
// directions, walked on the surface `length` at a time, then each further node where two circles of radius `length`
// round its two known neighbours meet on the surface (the compass method, Newton's method in the surface's (u, v)).
// Stops where the net leaves the surface (its domain or trims).
ChebyshevResult chebyshev(const ON_BrepFace& face, const ChebyshevOptions& o);

// ---- principal stress lines (a fast approximation)
struct StressOptions {
    std::vector<ON_3dPoint> supports;  // points (sampled curves) held; empty: every edge simply supported
    double spacing = 0;                // between lines (0: an eighth of the size)
    int resolution = 64;               // grid cells along the longer side
};
struct StressResult {
    std::vector<NetLine> first, second;  // the two families (larger moment first)
    int supported = 0, cells = 0;
    std::string why;
};
// Lines along the principal bending directions of a thin slab under an even load, the way Nervi's ribs follow them:
// the slab's deflection w from two Poisson equations on a grid over the surface's (u, v) at true lengths (Marcus's
// split of the plate equation: ∇²M = -q, ∇²w = -M, M and w 0 where it is held), its curvature tensor (the Hessian of w,
// whose eigenvectors are the principal moment directions), then evenly spaced streamlines of both directions. Not an
// analysis: for the look and the layout of ribs.
StressResult stressLines(const ON_BrepFace& face, const StressOptions& o);

// ---- paths on meshes
struct PathResult {
    NetLine path;
    double length = 0;
    bool ok = false;
    std::string why;
};
// The shortest path along the surface of a mesh between the points nearest a and b: the shortest route through a graph
// of points on the edges (each edge cut in `steiner` + 1), then each point slid along its edge to make the path shortest
// (it is then straight across each face: a geodesic, or through a point where it has to).
PathResult shortestPath(const PolyMesh& pm, const ON_3dPoint& a, const ON_3dPoint& b, int steiner = 3);
// The straightest geodesics from points on a mesh: from the nearest place on the mesh, along the direction laid on the
// face, straight across each face and on across each edge as if the two faces were unfolded flat, `length` long or to
// an open edge.
std::vector<NetLine> geodesicRays(const PolyMesh& pm, const std::vector<ON_3dPoint>& starts, const std::vector<ON_3dVector>& dirs, double length);

}  // namespace dn::nodes::nets

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 34D (docs/commands/ai_freeform.md, 硬表面): hard-surface operations on solids, each answering with what it
// measured on its result so an AI client needs no screenshot:
//
//   groove        a parting line: a groove of a width and depth cut along a curve lying on a solid, across as many faces
//                 as it runs over (the walls follow the surface's normals), its lips rounded, chamfered or blended; the
//                 width and depth measured back along it.
//   recess        a flat face pressed in (or a pad raised) inside its border by a margin or inside a closed curve, the
//                 walls drafted (bevelled), the rim chamfered, rounded or blended, the floor's edges rounded.
//   boolean seams the edges a Boolean union or difference makes (where the solids met), found and rounded in one go.
//   edge chains   the edges round a face, or a tangent chain, with radii spread along the chain by length (variable).
//   rounding      what rounding made, measured with core/SurfaceQuality.h: the new faces, their smallest and largest
//                 radius of curvature and how they meet their neighbours (G0 / G1 / G2).
// No Qt.

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/SolidKernel.h"
#include "opennurbs.h"

namespace dn {

// How edges are finished: left sharp, rounded (a circular fillet, G1), chamfered (flat) or blended (BlendEdge's
// curvature-continuous section, G2; DNURBS's own, no corner balls).
enum class EdgeFinish { None, Fillet, Chamfer, Blend };
const char* edgeFinishName(EdgeFinish f);              // "None", "Fillet", "Chamfer", "Blend"
bool parseEdgeFinish(const std::string& s, EdgeFinish& out);  // case-insensitive, also "round", "g2", "none"

// What rounding made: the faces of `after` that do not lie on `before` (the fillet, chamfer or blend faces), their
// curvature (the smallest radius is the fillet's radius; a chamfer is flat) and the seams round them (core/SurfaceQuality).
struct RoundingReport {
    int faces = 0;
    int flat = 0;                         // new faces without curvature (chamfers)
    double radiusMin = 0, radiusMax = 0;  // over the curved new faces' smallest radii of curvature (0: none curved)
    int seams = 0, g2 = 0, g1 = 0, g0 = 0, gaps = 0;
    double worstAngle = 0;  // degrees, the largest kink at those seams
    std::string text() const;  // "4 new faces, smallest radius 2; their 12 seams: 0 G2, 8 G1, 4 G0 (worst kink 90 deg)"
};
RoundingReport roundingReport(const ON_Brep& before, const ON_Brep& after, double tol);

// Card 37B (a_hard_15): what a chamfer made, measured: the new faces that are flat and those that are not (a chamfer
// along a curved edge, or one a kernel made curved), and on the flat ones the width across and the angle to the faces
// either side (45 / 45 for an equal chamfer between square faces).
struct ChamferReport {
    int faces = 0, planar = 0, curved = 0;
    double widthMin = 0, widthMax = 0;  // across the flat ones
    double angleMin = 0, angleMax = 0;  // degrees between a flat one and the faces along its long sides
    std::string text() const;           // "8 flat (4.243 wide, 45 deg to the faces either side), 8 curved"
};
ChamferReport chamferReport(const ON_Brep& before, const ON_Brep& after, double tol);
// The faces of `after` that do not lie on `before` (what rounding or chamfering made).
std::vector<int> newFaces(const ON_Brep& before, const ON_Brep& after, double tol);

// Edges finished with `finish` and `size` (radius, chamfer distance or blend width) by the kernel the setting asks for
// (roundEdges: OCCT first in the app). `kernel` and `why` as EdgeRoundResult. Null brep with `why` when not done.
EdgeRoundResult finishEdges(const ON_Brep& b, const std::vector<int>& edges, EdgeFinish finish, double size, double tol);

// The edges of `result` lying on both `a` and `b` (within 10 x tol at their middle and quarter points): the seams
// where they met (an old edge of one lying on the other counts too).
std::vector<int> edgesOnBoth(const ON_Brep& result, const std::vector<const ON_Brep*>& a, const std::vector<const ON_Brep*>& b,
                             double tol);
// The same for any number of solids (a union of several): the edges lying on two or more of them.
std::vector<int> edgesWhereMet(const ON_Brep& result, const std::vector<const ON_Brep*>& inputs, double tol);

// ---- groove
struct GrooveOptions {
    double width = 1, depth = 1;
    EdgeFinish lips = EdgeFinish::None;
    double lipSize = 0;     // the lips' radius / chamfer distance / blend width
    double floorRadius = 0; // the floor's edges rounded with this (0: sharp)
};
struct GrooveResult {
    std::unique_ptr<ON_Brep> brep;
    std::string why;                  // set when nothing was made
    std::vector<std::string> notes;
    int facesCrossed = 0;             // faces of the solid the path runs over
    double pathLength = 0;
    bool closedPath = false;
    // Measured on the result at stations along the path: width at half depth, depth at the middle.
    int stations = 0, stationsCut = 0;
    double widthMin = 0, widthMax = 0, depthMin = 0, depthMax = 0;
    int lipEdges = 0, floorEdges = 0;
    std::string kernel;               // who rounded the lips
    RoundingReport rounding;          // what the lips' (and floor's) rounding made
    ChamferReport chamfer;            // card 37B: the lips' chamfers measured (finish chamfer)
    std::string text() const;
};
// The cutter: a closed solid swept along `path` (lying on the solid, or near it: each point taken to the nearest point of
// `body`), its section a rectangle `width` across, from `depth` under the surface to well above it, square to the
// surface's normal there (smoothed over about a width, so the groove turns round a sharp edge). Open paths whose ends
// are within a width of an edge of the solid run on past it. Null with `why`.
std::unique_ptr<ON_Brep> grooveCutter(const ON_Brep& body, const ON_Curve& path, double width, double depth, double tol,
                                      std::string& why, int* facesCrossed = nullptr);
// Batch 35: the cutter for a closed path in one plane that runs round the solid's sides (the surface's normal in the
// path's plane all along): a flat ring between the path offset inward by `depth` and outward past the surface, `width`
// thick across the plane. Sharp corners stay sharp. Null when the path is not such a ring (cutGroove then sweeps).
std::unique_ptr<ON_Brep> planarRingCutter(const ON_Brep& body, const ON_Curve& path, double width, double depth, double tol,
                                          std::string& why, int* facesCrossed = nullptr);
GrooveResult cutGroove(const ON_Brep& body, const ON_Curve& path, const GrooveOptions& o, double tol);

// ---- recess
struct RecessOptions {
    double depth = 1;       // > 0 pressed in; < 0 a pad raised by -depth
    double margin = 0;      // inset from the face's border (when no curve is given)
    double draft = 0;       // degrees the walls lean (0: square to the face): wider at the top, a bevel
    EdgeFinish rim = EdgeFinish::None;
    double rimSize = 0;
    double floorRadius = 0;
};
struct RecessResult {
    std::unique_ptr<ON_Brep> brep;
    std::string why;
    std::vector<std::string> notes;
    double depthMeasured = 0;   // from the face's plane to the floor (or pad's top), at the region's middle
    double floorArea = 0;       // the floor's (pad top's) area
    double outlineLength = 0;   // the region's border at the face
    int rimEdges = 0, floorEdges = 0;
    std::string kernel;
    RoundingReport rounding;
    ChamferReport chamfer;  // card 37B: the rim's chamfers measured (finish chamfer)
    std::string text() const;
};
// Face `face` (flat) of solid `body` pressed in inside its border inset by `margin`, or inside `region` (a closed curve,
// put flat on the face's plane) when given.
RecessResult recessFace(const ON_Brep& body, int face, const ON_Curve* region, const RecessOptions& o, double tol);

// ---- edge chains
// The edges of a face's outer loop (each between two faces), in order round it.
std::vector<int> faceLoopEdges(const ON_Brep& b, int face);
// The chain's edges' radii at their ends for `radii` spread evenly along the chain's length (one value: all the same;
// two: start to end; more: evenly placed along it). The chain is `edges` in order, end to end.
std::vector<EdgeShape> chainShapes(const ON_Brep& b, const std::vector<int>& edges, const std::vector<double>& radii);
// The chain's length.
double chainLength(const ON_Brep& b, const std::vector<int>& edges);

// ---- mirrored features (ribs, bosses with their holes)
// The part of `body` inside `region` (a box round a feature: a rib, a boss and the hole through it) put again at its
// mirror image across `plane`: what was there is cut away (the box's mirror image taken out) and the feature's piece
// mirrored into its place, so a boss with a hole comes over with the hole. The region must lie on one side of the plane;
// the base round the feature is taken to be symmetric (the piece includes the region's margin of it).
struct MirrorRegionResult {
    std::unique_ptr<ON_Brep> brep;
    std::string why;
    double volumeBefore = 0, volumeAfter = 0, pieceVolume = 0;
    ON_BoundingBox region, mirrored;
    std::string text() const;
};
MirrorRegionResult mirrorRegion(const ON_Brep& body, const ON_BoundingBox& region, const ON_Plane& plane, double tol);
// The box round these faces of `b`, grown by `margin` every way.
ON_BoundingBox facesBox(const ON_Brep& b, const std::vector<int>& faces, double margin);

// ---- measuring along rays
// The nearest crossing of the ray (origin, unit dir) with the brep's faces within `reach` (on its display mesh, then
// moved onto the face along the ray); negative when there is none.
double rayToBrep(const ON_Brep& b, const ON_3dPoint& origin, const ON_3dVector& dir, double reach);
// Card DCUT-4: rays from each origin along one direction, the brep meshed once (rayToBrep meshes it every call).
std::vector<double> raysToBrep(const ON_Brep& b, const std::vector<ON_3dPoint>& origins, const ON_3dVector& dir, double reach);
// Card 77L: rayToBrep for many rays of any direction, the brep meshed once (which must stay as it is meanwhile).
std::function<double(const ON_3dPoint& origin, const ON_3dVector& dir, double reach)> brepRays(const ON_Brep& b);

}  // namespace dn

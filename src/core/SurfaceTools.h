// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Making surfaces (Breps) from curves. See docs/commands/extrude_crv.md.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

// The curve swept straight along `v`: one face per segment (polylines and polycurves give a
// polysurface whose faces share their edges). With `cap`, a closed planar curve also gets planar
// faces at both ends and becomes a closed polysurface (a solid); when it cannot be capped, `why`
// says so and the result is left open. Null if no surface can be made.
std::unique_ptr<ON_Brep> extrudeCurve(const ON_Curve& c, const ON_3dVector& v, bool cap, double tol, std::string& why);

// What these breps are, as a command's closing line says it: "1 solid made.", "2 polysurfaces made.",
// "1 solid and 1 surface made." (closed ones are solids, more than one face a polysurface). Batch 28B.
std::string brepsMadeText(const std::vector<const ON_Brep*>& breps);

// Whether a curve that lies in a plane (and is not a straight line) has that plane along `dir`: extruded that
// way it would only sweep flat over its own plane (docs/commands/extrude_crv.md, batch 28B). `normal` gets the
// plane's normal, a direction that works.
bool extrudesFlat(const ON_Curve& c, const ON_3dVector& dir, double tol, ON_3dVector* normal = nullptr);

// A surface or polysurface swept straight along `v`: side faces from its open edges, plus a moved copy
// of itself; an open surface so becomes a closed solid (normals turned out). Null if it fails.
std::unique_ptr<ON_Brep> extrudeBrep(const ON_Brep& b, const ON_3dVector& v, double tol);

// The volume enclosed by a closed brep whose faces are all untrimmed (one third of the integral of
// p . n over the faces; Gauss quadrature per span). Positive when the normals point out. NaN when a
// face is trimmed (not handled yet).
double untrimmedVolume(const ON_Brep& b);

// The curve turned round `axis` by `angle` radians (right-hand rule along the axis; negative turns the
// other way; at most a full turn). One face per segment, joined. A full turn of a profile whose ends lie
// on the axis, or of a closed profile, gives a closed solid. `why` gets a warning (e.g. the profile
// crosses the axis). Null if no surface can be made.
//
// Batch 19 (docs/commands/revolve.md 第 9 节), `opt` when given: the profile first turned by `startAngle` (radians, the
// same way round as `angle`); `splitAtTangents` false: segments meeting smoothly made one face (mergeTangentSegments);
// `deformable`: each face a plain cubic NURBS surface (no weights round the axis) with `pointCount` control points
// round, so its points can be dragged freely (a close fit of the circle, not exact).
struct RevolveOptions {
    double startAngle = 0;
    bool splitAtTangents = true;
    bool deformable = false;
    int pointCount = 8;
    // Card 35L-B (docs/commands/ai_modeling_logic.md): a NURBS profile with corners inside it cut at them, each smooth
    // piece its own face, and said in `why` (the Revolve command; other callers keep one face per curve).
    bool splitAtKinks = false;
};
std::unique_ptr<ON_Brep> revolveCurve(const ON_Curve& c, const ON_Line& axis, double angle, double tol, std::string& why,
                                      const RevolveOptions* opt = nullptr);

// Batch 19 (ExtrudeCrv / Revolve SplitAtTangents=No): the curve with each run of segments that meet smoothly (within
// half a degree) made one NURBS curve; segments meeting at a corner stay apart. A curve with no such run comes back as
// a copy.
std::unique_ptr<ON_Curve> mergeTangentSegments(const ON_Curve& c, double tol);

// Flat surfaces bounded by closed planar curves (PlanarSrf, docs/commands/planar_srf.md). Curves on
// the same plane that sit inside one another alternate: outer boundary, hole, island, hole, ...;
// separate ones give separate surfaces, and so do curves crossing each other (each its own face, no
// holes). A curve crossing itself gives faces bounded by its outer outline (everything it encloses is
// filled). Open and non-planar curves are left out and counted.
// Normals point to the side of `up` (curves in a plane containing `up` keep their own plane's side).
struct PlanarSurfaces {
    std::vector<std::unique_ptr<ON_Brep>> breps;
    std::vector<size_t> outer;  // per brep: the input curve that is its outer boundary
    size_t open = 0, nonPlanar = 0, selfCrossing = 0;  // selfCrossing: outline could not be found
    // N-G2: input curves that cross a larger curve in their plane (a hole over the outline's edge). Each gets a surface of
    // its own and takes no part in holes; the larger keeps its other holes.
    std::vector<size_t> crossing;
};
PlanarSurfaces planarSurfaces(const std::vector<const ON_Curve*>& curves, const ON_3dVector& up, double tol);

// Cap (docs/commands/cap.md): the brep with each planar opening (a loop of edges that belong to only
// one face) filled by a planar face sharing those edges. Loops in one plane nested inside each other
// make one face with holes. When it closes up, it becomes a solid with outward normals.
struct CapResult {
    std::unique_ptr<ON_Brep> brep;  // null when nothing was capped
    int capped = 0;                 // openings filled
    int nonPlanar = 0;              // openings left because they are not flat
    int openings = 0;               // openings found
};
// Card NODEDRAG: `outward` false leaves a closed result's normals as the faces round the openings have them (no mesh made
// to find the inside: the caller knows it, as Pipe does from its path).
CapResult capPlanarHoles(const ON_Brep& b, double tol, bool outward = true);
// Which of these objects should be capped together: those with openings in one plane, one inside the
// other (e.g. an open box and a tube standing in it: the box's top becomes a face with a hole). Groups of
// indices, each in order; objects on their own are groups of one.
std::vector<std::vector<size_t>> capGroups(const std::vector<const ON_Brep*>& breps, double tol);

// Explode: each face of a polysurface as a surface of its own (trims and holes kept). Empty when there
// is only one face.
// keepBroken (exploding a broken object, docs/commands/open_broken_objects.md): faces that come out not valid are kept
// too (else left out).
std::vector<std::unique_ptr<ON_Brep>> explodeBrep(const ON_Brep& b, bool keepBroken = false);

// Join: surfaces and polysurfaces whose open edges lie on each other end to end become one (shared
// edges, faces turned to agree, a solid with outward normals when it closes up).
struct JoinBrepsResult {
    std::vector<std::unique_ptr<ON_Brep>> breps;  // one per group of two or more inputs
    std::vector<std::vector<int>> used;           // for each result, the inputs it was made from
    int partial = 0;  // pairs of inputs that touch along part of an edge only (not joined)
};
JoinBrepsResult joinBreps(const std::vector<const ON_Brep*>& breps, double tol);

// Merges vertices within tol of each other, then edges between the same two vertices along the same
// path, so neighbouring faces share their edges.
void weld(ON_Brep& b, double tol);
// Faces turned so that across every shared edge they agree; then, when closed, normals out.
void orientFaces(ON_Brep& b);
void finishSolid(ON_Brep& b);

// Signed volume from the display mesh (positive when normals point out); NaN if it has no faces.
double meshVolume(const ON_Brep& b);

// The nearest point of a surface to p: from the best few of a 10 x 10 grid of samples, damped Newton steps (see
// nearestOnSurfaceNear): its (u, v) and the distance.
double nearestOnSurface(const ON_Surface& s, const ON_3dPoint& p, double& u, double& v);
// The same from (u, v) (updated) only: the nearby nearest point. Each Newton step is halved until the distance drops,
// so it never jumps past the answer (far from a curved surface an undamped step overshoots and can stop on the edge).
double nearestOnSurfaceNear(const ON_Surface& s, const ON_3dPoint& p, double& u, double& v);
// Moves (u, v), from a nearby start, to where the line crosses the surface (Gauss-Newton on the miss across the line;
// clamped to the domain). False when it does not settle on the line.
bool surfaceOnLine(const ON_Surface& s, const ON_Line& line, double& u, double& v);
// A point found on a face's display mesh under a view ray, moved onto the surface itself along that ray (the mesh is
// flat between its points, and a point read off the screen there is off in a perspective view). Unchanged if that fails.
ON_3dPoint ontoSurfaceAlong(const ON_Surface& s, const ON_Line& ray, const ON_3dPoint& approx);

}  // namespace dn

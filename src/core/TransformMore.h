// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// MoveUVN, NudgeUVN, OrientCrvToEdge, FixedLengthCrvEdit, Splop, Maelstrom (docs/commands/transform_uvn_more.md):
// the geometry behind them, without the commands' prompts.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"
#include "core/Deform.h"

namespace dn {

class Document;
using ObjectId = std::uint64_t;

// The three directions a control point moves along in MoveUVN / NudgeUVN, all of unit length. On a surface: the
// surface's U and V directions and its outward normal at the point's place on the surface (its Greville point). On a
// curve: the tangent, the normal (towards the bend; across the curve in the construction plane where it is straight)
// and the binormal.
struct UVNFrame {
    ON_3dPoint at;  // the place on the curve or surface the directions are taken at
    ON_3dVector u, v, n;
};
// The frame of control point `index` (as numbered by controlPoints) of a curve or a single surface. False for anything
// else (meshes, SubD, polysurfaces, points) or a point whose place has no directions.
bool uvnFrame(const ON_Geometry& g, int index, const ON_Plane& cplane, UVNFrame& out);
// `g` with the control points at `indices` moved by du, dv, dn along each one's own frame. Null if not possible.
std::unique_ptr<ON_Geometry> movedUVN(const ON_Geometry& g, const std::vector<int>& indices, double du, double dv, double dn,
                                      const ON_Plane& cplane, double tol = 0.001);
// Every object with selected control points, its points moved so (one call is one change of each object). `moved`
// counts the points moved; the result says what could not be moved ("" when all went well).
std::string applyUVN(Document& doc, double du, double dv, double dn, const ON_Plane& cplane, int& moved);

// FixedLengthCrvEdit: the curve with control point `index` moved to `to`, then scaled about `to` back to `length`
// (the moved point stays where it was put; the rest follow). Null when the moved curve has no length.
std::unique_ptr<ON_Curve> fixedLengthEdit(const ON_Curve& c, int index, const ON_3dPoint& to, double length);

// OrientCrvToEdge: the plane a curve lies in, at the middle of its box (the construction plane through that middle when
// the curve is not flat).
ON_Plane curveOwnPlane(const ON_Curve& c, const ON_Plane& cplane);
// The plane standing across an edge at p: origin p, its normal along the edge's direction there, its x along `up`
// (the surface's normal next to the edge) squared to the edge.
ON_Plane acrossEdgePlane(const ON_Curve& edge, const ON_3dPoint& p, const ON_3dVector& up);

// Maelstrom: about the axis through `plane`'s origin along its normal, each point turns by `angle` (radians) times a
// share that is 1 at the axis and falls smoothly to 0 at `radius` from it; nothing turns further out.
double maelstromShare(double distance, double radius);
Morph maelstromMorph(const ON_Plane& plane, double radius, double angle);

// Splop: the move taking a reference frame (`from`: its origin the point of the objects that lands, its normal their
// up) onto the face at p, its normal there, scaled by `scale` and turned by `degrees` about the normal.
ON_Xform splopXform(const ON_Plane& from, const ON_BrepFace& face, const ON_3dPoint& p, double scale, double degrees);
// Rigid=No: the same placing, but the objects bend with the face: a point's offset across `from` is walked along the
// face from p (as far as the face's parameters go), its height along `from`'s normal set off along the face's normal there.
Morph splopMorph(const ON_Plane& from, const ON_BrepFace& face, const ON_3dPoint& p, double scale, double degrees);

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The control points PointsOn shows for each kind of curve, and writing moved points back.
// See docs/commands/points_on.md.

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

class Document;
using ObjectId = std::uint64_t;

// Lines: both ends. Polylines: the vertices (a closed one's start and end count once). NURBS curves:
// their control points. Arcs, circles, polycurves and other curves: the control points of their
// NURBS form. A single surface, trimmed or not (docs/commands/points_on_surfaces.md, points_on_trimmed.md):
// the control points of its NURBS form, those that stay together (the two sides of a seam, a side collapsed to a point) once.
// A closed solid of flat faces with straight edges (SolidPtOn, docs/commands/solid_pt_on.md): its corners.
std::vector<ON_3dPoint> controlPoints(const ON_Geometry& g);
// A single surface's grid of control points: for (i, j), index[i + j * nu] is its number in controlPoints(g). False for
// anything else.
bool controlPointGrid(const ON_Geometry& g, int& nu, int& nv, std::vector<int>& index);
// The polygon through the control points as drawn (closed and periodic curves wrap round).
std::vector<ON_3dPoint> controlPolygon(const ON_Geometry& g);
// The lines of the control net to draw: a curve's one polygon; a surface's rows and columns.
std::vector<std::vector<ON_3dPoint>> controlPolygons(const ON_Geometry& g);
// `indices` and every control point on their rows (`alongU`) and / or columns (`alongV`), sorted (SelU, SelV,
// SelUV: docs/commands/sel_u_v.md). A curve has one row, and no columns. A point at a tip does not lie on
// one line: it stays as it is, and `tips` counts it.
std::vector<int> controlPointsInLine(const ON_Geometry& g, const std::vector<int>& indices, bool alongU, bool alongV, int& tips);
// NextU, PrevU, NextV, PrevV (docs/commands/point_stepping.md): the control point next to `index` along U (dir 0) or V
// (dir 1), `step` +1 or -1. A curve runs along U only. A closed direction wraps round; an open one stops at its end
// (`atEnd` set, `index` given back). -1 when `g` has no such direction (a curve's V; meshes, point clouds, solids).
int nextControlPoint(const ON_Geometry& g, int index, int dir, int step, bool& atEnd);
// `g` with control point i moved to points[i]. Lines and polylines keep their type; NURBS curves keep
// degree, knots and weights; other curves become a NURBS curve; a surface becomes one NURBS surface with
// its edges made anew (a trimmed one's within `tol`, its trims staying where they are on the surface).
// Null if the count does not match or the edges cannot be made.
std::unique_ptr<ON_Geometry> withControlPoints(const ON_Geometry& g, const std::vector<ON_3dPoint>& points, double tol = 0.001);
// `g` with the control points at `indices` transformed by `xf`.
std::unique_ptr<ON_Geometry> withPointsTransformed(const ON_Geometry& g, const std::vector<int>& indices,
                                                   const ON_Xform& xf, double tol = 0.001);

// What Move, Rotate, Scale and Mirror act on: the selected objects, and the objects whose control
// points are selected (only those points move).
std::vector<ObjectId> transformTargets(const Document& doc);
// A target after `xf`: only its selected control points when it is not itself selected; whole otherwise.
// Null when that is not possible.
std::unique_ptr<ON_Geometry> transformedTarget(const Document& doc, ObjectId id, const ON_Xform& xf);
// What to say when control points could not be applied to a trimmed surface.
inline const char* const kPointsNotMoved = "Control points not moved: the trimmed edges could not be remade on the changed surface.";
// Why the last withControlPoints (or withPointsTransformed) on this thread gave nothing: a solid's corners
// (SolidPtOn) say what stood in the way; anything else gives kPointsNotMoved.
std::string pointsNotMovedWhy();
// A brep ready for a change its circles and extrusions cannot follow (a non-uniform scale, a deformation): those
// surfaces and edge curves made NURBS. False if a trimmed face lies on such a surface (its trims would no longer fit).
bool bakeToNurbs(ON_Brep& b);
// Whether `id` is a target only through its control points.
bool movesPointsOnly(const Document& doc, ObjectId id);

}  // namespace dn

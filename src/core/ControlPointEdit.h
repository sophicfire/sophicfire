// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Adding and removing control points by where they are (docs/commands/control_point_edit.md): a control point put on
// a side of the control polygon, an edit point or a kink put on the curve. All are knot insertions or removals.

#include <string>
#include <vector>

#include <opennurbs.h>

namespace dn {

// The side of a curve's control polygon nearest `at`: the side from control point `side - 1` to `side`, and how far
// along it (0 to 1) the point nearest `at` lies (measured in space). False for fewer than two control points.
bool nearestPolygonSide(const ON_NurbsCurve& c, const ON_3dPoint& at, int& side, double& along);

// Adds a control point on the control polygon where it is nearest `at`: one knot inserted at the parameter that
// makes one of the new control points land exactly there. The curve keeps its shape exactly; the points next to the
// new one (degree - 1 of them) slide along their polygon sides, as knot insertion does. `index` is the new point's
// number. False (with `why`) on a curve that cannot take it.
bool insertControlPoint(ON_NurbsCurve& c, const ON_3dPoint& at, int& index, std::string& why);
// The same on a surface for a whole row: in parameter `dir` (0 U, 1 V) on the net side nearest `at`.
bool insertControlRow(ON_NurbsSurface& s, int dir, const ON_3dPoint& at, std::string& why);

// Adds a knot at t (an edit point: the curve passes there, as it did): one more control point, the same shape.
bool insertEditPoint(ON_NurbsCurve& c, double t, std::string& why);
// Makes the knot at t as many times repeated as the degree: the shape stays, but the control point there can then
// be pulled into a sharp corner. A t at (or very near) an existing knot takes that knot.
bool insertKink(ON_NurbsCurve& c, double t, std::string& why);
// How many times the knot at t is repeated (0: not a knot).
int knotMultiplicityAt(const ON_NurbsCurve& c, double t);

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Changing the control structure of curves and surfaces (docs/commands/knots_degree.md): adding and removing knots,
// changing the degree. The NURBS forms are edited in place; `dir` is the parameter (0 U, 1 V) the knot lies in.

#include <memory>
#include <string>
#include <vector>

#include <opennurbs.h>

namespace dn {

// Why this object cannot be edited at all ("" if it can): a polysurface, a periodic curve or surface, or neither kind.
std::string knotEditRefusal(const ON_Geometry& g);

// The NURBS form of a curve, or of a single-face brep's surface over the same parameters.
std::unique_ptr<ON_NurbsCurve> curveForm(const ON_Curve& c);
bool surfaceForm(const ON_Brep& b, ON_NurbsSurface& out);
// `b` with its surface replaced by `n` (same parameters; trims stay where they are in them).
std::unique_ptr<ON_Brep> brepWithForm(const ON_Brep& b, const ON_NurbsSurface& n, double tol);

// The different knot values strictly between the two ends.
std::vector<double> interiorKnots(const ON_NurbsCurve& c);
std::vector<double> interiorKnots(const ON_NurbsSurface& s, int dir);

// Adds one knot at t, exactly the same shape. At an existing knot this raises its multiplicity (`raised`), up to degree - 1.
bool insertKnot(ON_NurbsCurve& c, double t, bool& raised, std::string& why);
bool insertKnot(ON_NurbsSurface& s, int dir, double t, bool& raised, std::string& why);

// Takes one copy of the knot at t away. Only the control points next to it change, placed so the shape stays as close
// as it can; `deviation` is how far it moved (for a surface, at most this).
bool removeKnot(ON_NurbsCurve& c, double t, double& deviation, std::string& why);
bool removeKnot(ON_NurbsSurface& s, int dir, double t, double& deviation, std::string& why);

// Deleting control points is removing knots: for each point, the knot nearest it (so the same local change, and what
// stays stays). On a curve any points but the two ends; on a surface whole rows or columns, not the outer ones.
// `geometry` is null if nothing could be deleted; then `why` says what was wrong.
struct DeletedPoints {
    std::unique_ptr<ON_Geometry> geometry;
    int removed = 0;
    double deviation = 0;
    std::string why;
};
DeletedPoints deleteControlPoints(const ON_Geometry& g, const std::vector<int>& indices, double tol);

// Raising is exact and adds control points. Lowering keeps the number of control points and the two ends, and fits the
// shape as closely as it can.
bool changeDegree(ON_NurbsCurve& c, int degree, double& deviation, std::string& why);
bool changeDegree(ON_NurbsSurface& s, int dir, int degree, double& deviation, std::string& why);

}  // namespace dn

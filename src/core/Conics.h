// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Parabolas, hyperbolas and conic arcs as exact degree-2 NURBS curves (docs/commands/conics.md).
// A conic arc is one rational quadratic span: its three control points are the start, the point where the
// tangents at both ends meet, and the end; the middle weight decides the kind (below 1 an ellipse arc, 1 a
// parabola, above 1 a hyperbola).

#include <memory>
#include <optional>

#include <opennurbs.h>

namespace dn {

// rho in (0, 1): how full the arc is, the middle weight being rho / (1 - rho). Null when the three points lie on
// one line or rho is out of range.
std::unique_ptr<ON_NurbsCurve> conicArc(const ON_3dPoint& start, const ON_3dPoint& apex, const ON_3dPoint& end, double rho);
// The rho of the conic arc from `start` to `end` with tangents meeting at `apex` that passes through `through`
// (taken in the triangle's plane); nothing when no such arc passes there (the point outside the triangle).
std::optional<double> conicRhoThrough(const ON_3dPoint& start, const ON_3dPoint& apex, const ON_3dPoint& end,
                                      const ON_3dPoint& through);
// rho of a weight and back.
inline double rhoOfWeight(double w) { return w / (1 + w); }
inline double weightOfRho(double rho) { return rho / (1 - rho); }

// A parabola: y = x^2 / (4 f) in the frame at its vertex, `axis` the way it opens, `across` along x.
struct ParabolaShape {
    ON_3dPoint vertex;
    ON_3dVector axis;
    ON_3dVector across;
    double focal = 0;  // vertex to focus
    ON_3dPoint focus() const { return vertex + focal * axis; }
    ON_3dPoint at(double x) const { return vertex + x * across + (x * x / (4 * focal)) * axis; }
};
// From the focus, the direction it opens in, and a point it reaches (which fixes how wide it is); `reach` is
// that point's x. Nothing when the point lies on the axis.
std::optional<ParabolaShape> parabolaFromFocus(const ON_3dPoint& focus, const ON_3dVector& opens, const ON_3dPoint& end,
                                               double& reach, double tol);
// The same from the vertex; the end point must lie on the side it opens to.
std::optional<ParabolaShape> parabolaFromVertex(const ON_3dPoint& vertex, const ON_3dVector& opens, const ON_3dPoint& end,
                                                double& reach, double tol);
// Through start, a point and end, with its axis square to the line from start to end (in the plane of the three).
// Nothing when the three lie on one line or the middle point is not between the ends along that line.
std::optional<ParabolaShape> parabolaThrough(const ON_3dPoint& start, const ON_3dPoint& mid, const ON_3dPoint& end,
                                             double& x0, double& x1, double tol);
// The piece of the parabola from x0 to x1: one quadratic span (all weights 1).
std::unique_ptr<ON_NurbsCurve> parabolaCurve(const ParabolaShape& p, double x0, double x1);

// A hyperbola x^2/a^2 - y^2/b^2 = 1 in `plane` (x along the axis through the foci).
struct HyperbolaShape {
    ON_Plane plane;
    double a = 0, b = 0;
    double c() const;  // centre to focus
};
// One branch (the one on +x, or with `other` the one on -x), from y = -h to y = h: a rational quadratic span.
std::unique_ptr<ON_NurbsCurve> hyperbolaBranch(const HyperbolaShape& h, double halfLength, bool other);

}  // namespace dn

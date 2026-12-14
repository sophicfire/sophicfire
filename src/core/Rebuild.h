// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Rebuild (docs/commands/rebuild.md): curves and surfaces refitted with a chosen number of control
// points and degree, knots evenly spaced.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

// `c` refitted (least squares, by arc length) with `points` control points of `degree`, knots evenly
// spaced. Open curves keep their end points (and, with `keepTangents`, their end directions); closed
// curves become periodic (closed and smooth). `deviation`: how far the original lies from the result at
// most. Null, with `why`, when the settings do not fit (fewer points than degree + 1).
std::unique_ptr<ON_NurbsCurve> rebuildCurve(const ON_Curve& c, int points, int degree, bool keepTangents,
                                            double& deviation, std::string& why);

// A surface refitted the same way in its own (u, v) parameters (periodic in a closed direction).
std::unique_ptr<ON_NurbsSurface> rebuildSurface(const ON_Surface& s, int uPoints, int vPoints, int uDegree, int vDegree,
                                                double& deviation, std::string& why);

// A single surface (trimmed or not) rebuilt: the surface refitted, trims kept. Null, with `why`.
std::unique_ptr<ON_Brep> rebuildFace(const ON_Brep& b, int uPoints, int vPoints, int uDegree, int vDegree, double tol,
                                     double& deviation, std::string& why);

// A clamped surface of `degree` with uPoints x vPoints control points (evenly spaced knots over
// us.front()..us.back() and vs.front()..vs.back()) fitted by least squares to the grid Q[i][j] at (us[i], vs[j]).
std::unique_ptr<ON_NurbsSurface> fitSurfaceToGrid(const std::vector<double>& us, const std::vector<double>& vs,
                                                  const std::vector<std::vector<ON_3dPoint>>& Q, int uPoints, int vPoints,
                                                  int degree);

// The point of `s` nearest `p` by Newton from (u, v) (updated); the distance.
double nearestOnSurfaceSeeded(const ON_Surface& s, const ON_3dPoint& p, double& u, double& v);

// A clamped curve of `degree` with `points` control points (evenly spaced knots over ts.front()..ts.back())
// fitted by least squares to the samples pts[k] at ts[k].
std::unique_ptr<ON_NurbsCurve> fitCurveToSamples(const std::vector<double>& ts, const std::vector<ON_3dPoint>& pts, int points,
                                                 int degree);

// The same fits with the knots given as break points (clamped; each interior break a single knot).
std::unique_ptr<ON_NurbsCurve> fitCurveToSamplesWithBreaks(const std::vector<double>& ts, const std::vector<ON_3dPoint>& pts,
                                                           const std::vector<double>& breaks, int degree);
std::unique_ptr<ON_NurbsSurface> fitSurfaceToGridWithBreaks(const std::vector<double>& us, const std::vector<double>& vs,
                                                            const std::vector<std::vector<ON_3dPoint>>& Q,
                                                            const std::vector<double>& breaksU, const std::vector<double>& breaksV,
                                                            int degree);

// RebuildUV (docs/commands/surface_rebuild_family.md): `n` refitted in direction `dir` only (0 U, 1 V) with `points`
// control points, evenly spaced knots, its degree kept; the other direction's knots and point count stay as they are.
// Each row of control points across `dir` is fitted as one curve in all of them together (homogeneous numbers when
// rational), by the surface's own parameter, ends kept; a closed direction becomes periodic. Null, with `why`.
std::unique_ptr<ON_NurbsSurface> rebuildSurfaceDirection(const ON_NurbsSurface& n, int dir, int points, std::string& why);

// fitSurfaceToGridWithBreaks with a degree of its own in each direction; `keepEnds`: each row's end points are its
// first and last samples (so the edges run through the grid's edge samples and the corners are exact).
std::unique_ptr<ON_NurbsSurface> fitSurfaceToGridWithBreaks(const std::vector<double>& us, const std::vector<double>& vs,
                                                            const std::vector<std::vector<ON_3dPoint>>& Q,
                                                            const std::vector<double>& breaksU, const std::vector<double>& breaksV,
                                                            int uDegree, int vDegree, bool keepEnds);

}  // namespace dn

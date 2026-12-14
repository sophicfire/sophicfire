// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 24 card I (docs/commands/curve_nodes.md): the curve nodes that cover what a Grasshopper user expects in the
// Curve tab (analysis, division, primitives, splines, utilities). Every kind is in the "Curve" category with a
// sub-group (NodeKind::group: Primitives, Splines, Analysis, Divide, Utilities) the node library shows as small
// headings. Keys start with "curve." (the first curve nodes, batch 22, are "crv."). Added with addKindSource, so no
// shared file lists them; each file's kinds live in KindsCurveAnalysis.cpp, KindsCurvePrimitive.cpp and
// KindsCurveSpline.cpp. Only this card's files include this header.

#include <string>
#include <vector>

#include "core/nodes/KindsCommon.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib::crv {

// A kind in the Curve category with its sub-group, and its sentence for the library (wrap `text` in
// QT_TRANSLATE_NOOP where it is written).
NodeKind ck(const char* key, const char* name, const char* group, const char* text);

// The curve on input `i`, else an error ("Curve takes a curve.").
const ON_Curve* needCurve(RunArgs& a, size_t i, std::string& error, const char* port = "Curve");
// The first face of a surface or polysurface on input `i` (a warning when there are more), else an error.
const ON_BrepFace* needFace(RunArgs& a, size_t i, std::shared_ptr<const ON_Brep>& keep, std::string& error);

ON_3dVector unitTangent(const ON_Curve& c, double t);
// A unit vector square to `d` (any, but always the same one for the same d).
ON_3dVector anyPerpendicular(const ON_3dVector& d);
// The curvature vector at t (towards the centre of curvature, length 1 / radius); zero where the curve is straight.
ON_3dVector curvatureAt(const ON_Curve& c, double t);
// Frames along a curve. Curvature (Frenet) frame: X the tangent, Y towards the centre of curvature, Z the binormal.
ON_Plane curvatureFrame(const ON_Curve& c, double t);
// Horizontal frame: X the tangent, Y level (square to the world Z and the tangent), Z = X x Y.
ON_Plane horizontalFrame(const ON_Curve& c, double t);
// Perpendicular frames: the plane's normal (Z) is the tangent, so a circle on it is a cross section; X turns as little
// as it can from one frame to the next (rotation minimising frames, by double reflection). `ts` increasing. align:
// for a closed curve, the twist left between the last frame and the first is spread evenly over all.
std::vector<ON_Plane> perpFrames(const ON_Curve& c, const std::vector<double>& ts, bool align);

// The curve's length (whole domain) and the length from its start to t.
double lengthOf(const ON_Curve& c);
double lengthTo(const ON_Curve& c, double t);
// The parameters of `count` equal lengths (count + 1 of them for an open curve, count for a closed one).
std::vector<double> equalLengths(const ON_Curve& c, int count);
// A copy of the part of c from t0 to t1 (t0 < t1); null when nothing is left.
std::unique_ptr<ON_Curve> piece(const ON_Curve& c, double t0, double t1);
// The plane the curve lies in (within tol), else false.
bool curvePlane(const ON_Curve& c, double tol, ON_Plane& out);
// Points along the curve: n + 1 of them over the whole domain (n per span at least `perSpan`).
std::vector<ON_3dPoint> samples(const ON_Curve& c, int perSpan, std::vector<double>* params = nullptr);
// Vertices of a curve that is a polyline (a closed one's last vertex left out, `closed` says so); else false.
bool polyVertices(const ON_Curve& c, std::vector<ON_3dPoint>& v, bool& closed);
// A polyline curve from vertices (closed: back to the first).
std::unique_ptr<ON_PolylineCurve> polylineOf(const std::vector<ON_3dPoint>& v, bool closed);
// Degrees and radians.
inline double deg(double r) { return r * 180.0 / ON_PI; }
inline double rad(double d) { return d * ON_PI / 180.0; }
// The plane nearest the points (through their centre, square to the direction they spread least); false when they
// do not spread in two directions.
bool fitPlane(const std::vector<ON_3dPoint>& pts, ON_Plane& out);
// Values from a whole-list input.
std::vector<double> numbers(const Data& d);
std::vector<ON_3dPoint> points(const Data& d);

// Each file's kinds.
std::vector<NodeKind> analysisKinds();
std::vector<NodeKind> divisionKinds();
std::vector<NodeKind> primitiveKinds();
std::vector<NodeKind> splineKinds();
std::vector<NodeKind> utilityKinds();
// The words of this card's names, ports and sub-groups (for tools/i18n; the editor translates each).
const std::vector<std::string>& curveMoreWords();

}  // namespace dn::nodes::kindlib::crv

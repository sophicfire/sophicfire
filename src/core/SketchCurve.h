// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Freehand curves: Sketch, SketchOnSurface, SketchOnPolygonMesh (docs/commands/sketch_curve.md, batch 19). Not the
// Sketch menu's push-pull tools (SketchInfer.h, docs/commands/sketch_*.md).
//
// A stroke is the points the mouse went through while dragged. It is fitted by least squares with a cubic of evenly
// spaced knots (periodic when closed), its parameters by chord length, with the fewest control points that keep every
// point of the stroke within the fit tolerance.

#include <memory>
#include <optional>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct DisplayMesh;

// The stroke without points closer than `step` to the one kept before them (the last point always kept).
std::vector<ON_3dPoint> thinStroke(const std::vector<ON_3dPoint>& pts, double step);

// The fitted curve (cubic; periodic when `closed`), every point within `tol` of it (or as near as half as many control
// points as points get, for a stroke more jagged than `tol`). Null when there are fewer than
// two distinct points (three when closed).
std::unique_ptr<ON_NurbsCurve> fitSketch(const std::vector<ON_3dPoint>& pts, bool closed, double tol);

// How far the points lie from the curve at most.
double sketchDeviation(const ON_Curve& c, const std::vector<ON_3dPoint>& pts);

// Whether a stroke from first to last point should close: the ends within `closeDistance` and the stroke at least
// four times as long.
bool sketchShouldClose(const std::vector<ON_3dPoint>& pts, double closeDistance);

// Sketch's point for a mouse ray: where it meets the construction plane; when the ray runs nearly along it (within
// about 6 degrees), where it meets the plane through the construction plane's origin facing the ray.
ON_3dPoint sketchPlanePoint(const ON_Plane& cplane, const ON_Line& ray);

// The nearest place a ray meets a mesh (its triangles; quads split), and the face. Nothing when it misses.
std::optional<ON_3dPoint> rayHitMesh(const ON_Mesh& m, const ON_Line& ray, int* face = nullptr);
std::optional<ON_3dPoint> rayHitDisplayMesh(const DisplayMesh& m, const ON_Line& ray);

// Where a ray meets a face of a brep: its display mesh (`mesh`, of that face alone) gives the place, Newton on the
// surface makes it exact. (u, v) on the face's surface.
struct SurfaceHit {
    ON_2dPoint uv;
    ON_3dPoint point;
};
std::optional<SurfaceHit> rayHitFace(const ON_BrepFace& f, const DisplayMesh& mesh, const ON_Line& ray);

// SketchOnSurface: a curve lying on `s` (within tol / 2) along a smooth fit (within fitTol) of the stroke's points
// `pts` on the face, at `uv` there (the same count). The fit is made in space, then laid on the face as Pull does
// (pullCurve); when that does not give one piece with the same ends, through its nearest points (fitCurveOnSurface).
std::unique_ptr<ON_Curve> sketchOnSurface(const ON_BrepFace& f, const std::vector<ON_3dPoint>& pts,
                                          const std::vector<ON_2dPoint>& uv, bool closed, double fitTol, double tol);

// SketchOnPolygonMesh: the stroke (points on the mesh) with points added between any two more than `step` apart,
// each pulled to the nearest place on the mesh.
std::vector<ON_3dPoint> pullStrokeToMesh(const ON_Mesh& m, const std::vector<ON_3dPoint>& pts, double step);

}  // namespace dn

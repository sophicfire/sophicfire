// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Patch, Drape, Heightfield, TweenSurfaces, SrfPtGrid and DevLoft (docs/commands/surface_patch_drape.md).

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct DisplayMesh;

// A picture as grey values (Heightfield): row 0 at the top, 0 black to 1 white (colours by their brightness).
struct GrayImage {
    int width = 0, height = 0;
    std::vector<float> values;  // width * height, row by row
    float at(int x, int y) const { return values[size_t(y) * size_t(width) + size_t(x)]; }
    // Bilinear between the pixels' middles; u from the left edge (0) to the right (1), v from the bottom (0) to the top.
    double sample(double u, double v) const;
};

// --- Patch ---------------------------------------------------------------------------------------------------------
// The inputs: curves (the outer boundary and lines inside), points, and surface edges (each with the face it bounds,
// for AdjustTangency).
struct PatchInput {
    std::vector<const ON_Curve*> curves;
    std::vector<ON_3dPoint> points;
    std::vector<const ON_Curve*> edges;
    std::vector<const ON_BrepFace*> edgeFaces;  // one per edge (may be null)
};
struct PatchOptions {
    int uSpans = 10, vSpans = 10;
    double stiffness = 1;        // larger: flatter; smaller: closer to the inputs
    bool adjustTangency = false;  // along edges: run on smoothly from the face they bound
    bool autoTrim = true;         // trimmed by the outer closed loop
};
struct PatchResult {
    std::unique_ptr<ON_Brep> brep;
    double deviation = 0;  // the farthest an input (curve, edge or point) is from the surface
    bool trimmed = false;
    std::string why;
};
// A cubic surface over the plane the inputs lie nearest (its normal on `up`'s side), its height above that plane
// fitted by least squares to the inputs with a thin plate's bending energy (times Stiffness) keeping it smooth.
PatchResult patchSurface(const PatchInput& in, const PatchOptions& o, const ON_3dVector& up, double tol);

// --- Drape ---------------------------------------------------------------------------------------------------------
struct DrapeView {
    bool perspective = false;
    ON_3dPoint eye = ON_3dPoint::Origin;          // a perspective view's eye
    ON_3dVector forward = -ON_3dVector::ZAxis;    // the way the view looks (unit)
};
struct DrapeResult {
    std::unique_ptr<ON_Brep> brep;
    int columns = 0, rows = 0;  // points each way (the surface's control points)
    int hits = 0;               // points that landed on something
    std::string why;
};
// A rectangle (corners a and b in `plane`) dropped along the view onto the meshes: a grid of points `spacing` apart,
// each the first place its ray meets (the rectangle's own point where it meets nothing), as a cubic's control points.
DrapeResult drapeSurface(const std::vector<std::shared_ptr<const DisplayMesh>>& meshes, const ON_Plane& plane,
                         const ON_3dPoint& a, const ON_3dPoint& b, const DrapeView& view, double spacing);

// --- Heightfield ---------------------------------------------------------------------------------------------------
struct HeightfieldResult {
    std::unique_ptr<ON_Brep> brep;  // Output=Surface
    std::unique_ptr<ON_Mesh> mesh;  // Output=Mesh
    std::string why;
};
// The picture over the rectangle (corners a and b in `plane`, its left edge at the smaller x): columns x rows points,
// each raised along the plane's normal by its grey value times `height` (white highest).
HeightfieldResult heightfield(const GrayImage& img, const ON_Plane& plane, const ON_3dPoint& a, const ON_3dPoint& b,
                              int columns, int rows, double height, bool mesh);

// --- TweenSurfaces -------------------------------------------------------------------------------------------------
enum class TweenSrfMatch { None, Refit, SamplePoints };
struct TweenSurfacesResult {
    std::vector<std::unique_ptr<ON_NurbsSurface>> surfaces;
    std::string why;
};
// `count` surfaces evenly between a and b. None: their control points as they are (built alike); Refit: made alike
// first (degrees raised, knots merged); SamplePoints: samples x samples points of each, the surfaces through them.
TweenSurfacesResult tweenSurfaces(const ON_Surface& a, const ON_Surface& b, int count, TweenSrfMatch match, int samples);

// --- SrfPtGrid -----------------------------------------------------------------------------------------------------
// A surface from a grid of points (grid[row][column]; u along a row): through them (`through`, degree up to `degree`
// each way), or with them as its control points. Null when the grid is too small or two points coincide.
std::unique_ptr<ON_NurbsSurface> surfaceFromGrid(const std::vector<std::vector<ON_3dPoint>>& grid, bool through, int degree);
// A surface through a grid of points (degree 3, as surfaceFromGrid) that closes on itself: along u when `closedU` (each
// row's first and last point the same), along v when `closedV`. The grid is carried on round the seam before the
// surface is found, and the surface then cut back to the grid: so it leaves and meets its seam as it runs everywhere
// else (a surface through the grid alone ends each way as if nothing followed, a slight kink at the seam). Roadmap
// item 10: a three.js ParametricGeometry rebuilt from its function's points. Null when it cannot be made.
// us, vs (when given): the surface's parameter at each column and each row of the grid (grid[r][c] is the surface's
// point at (us[c], vs[r])).
std::unique_ptr<ON_NurbsSurface> surfaceThroughGrid(const std::vector<std::vector<ON_3dPoint>>& grid, bool closedU, bool closedV,
                                                    std::vector<double>* us = nullptr, std::vector<double>* vs = nullptr);

// --- DevLoft -------------------------------------------------------------------------------------------------------
struct DevLoftResult {
    std::unique_ptr<ON_Brep> brep;
    std::vector<ON_Line> rulings;  // a few of the straight lines across, to show
    double deviation = 0;          // the most the surface turns along one ruling (degrees; 0 developable)
    std::string why;
};
// A ruled surface between two curves whose rulings join points where the curves' tangents and the ruling lie in one
// plane, so it unrolls flat; where no such point is near, the best one there is (its turn reported).
DevLoftResult developableLoft(const ON_Curve& a, const ON_Curve& b, double tol);

}  // namespace dn

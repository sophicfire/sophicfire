// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Reading a form in numbers (docs/commands/sculpt_ai.md, card SCULPT-AI-C): the curvature at places or over a region,
// the loops a plane cuts, and the depth and normals seen along a direction as a grid. For AI clients, which cannot judge
// a shaded picture closely: is this place round or hollow, how wide is the neck here, how deep is the eye socket.
// All of it reads a mesh of the object (a mesh as it is, a SubD's smooth surface, a surface's fine mesh); nothing changes.

#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

// The mesh the readings are taken on; empty with `why` when the object has none (a curve, a point).
ON_Mesh probeMesh(const ON_Geometry& g, std::string& why);

// Curvature at one place of the surface, from a paraboloid fitted to the mesh's points round it. Positive bulges out
// (towards the surface's front), negative is hollow: a ball of radius r is +1/r both ways, a bowl's inside -1/r.
struct ProbeCurvature {
    bool ok = false;
    ON_3dPoint at = ON_3dPoint::UnsetPoint;      // the place on the mesh (its nearest point to what was asked)
    ON_3dVector normal = ON_3dVector::ZeroVector;
    double distance = 0;                         // from what was asked to `at`
    double k1 = 0, k2 = 0;                       // principal, k1 >= k2
    double mean = 0, gauss = 0;
    const char* shape = "flat";                  // convex, concave, saddle, ridge, valley, flat
    double radius = 0;                           // of the points fitted
};
struct ProbeRegion {
    bool ok = false;
    std::string why;
    int points = 0;
    double meanMin = 0, meanMedian = 0, meanMax = 0;  // of the mean curvature
    double convex = 0, concave = 0, saddle = 0, flat = 0;  // parts of the points (ridges count convex, valleys concave)
    ProbeCurvature sharpest, flattest;                // the largest and the smallest |k|
};
class CurvatureProbe {
public:
    explicit CurvatureProbe(const ON_Mesh& mesh);
    ~CurvatureProbe();
    CurvatureProbe(const CurvatureProbe&) = delete;
    CurvatureProbe& operator=(const CurvatureProbe&) = delete;
    ProbeCurvature at(const ON_3dPoint& p) const;
    ProbeRegion region(const ON_3dPoint& centre, double radius) const;
    double edgeLength() const;  // the mesh's mean edge length

private:
    struct Impl;
    Impl* d;
};

// What is seen along a direction, as a grid: for each cell the surface's depth (from the plane touching the object on the
// viewer's side, along the direction; model units) and its normal in the view's own axes (x right, y up, z to the viewer).
struct ProbeView {
    bool ok = false;
    std::string why;
    int columns = 0, rows = 0;       // row 0 is the top
    ON_3dVector right, up, toViewer;  // the view's axes in the model
    ON_3dPoint corner;                // the top-left corner of the grid, on the near plane
    double cell = 0;                  // a cell's side, model units
    double depthMax = 0;              // the deepest seen
    std::vector<double> depth;        // rows x columns; negative: nothing there
    std::vector<ON_3dVector> normal;  // unit; zero where nothing is
    int filled = 0;
};
// `direction`: the way the viewer looks (Top is 0,0,-1). `resolution`: cells along the longer side. With `centre` and
// `radius` only that part (a square of side 2 x radius round the centre, as the view sees it).
ProbeView probeView(const ON_Mesh& mesh, const ON_3dVector& direction, int resolution, const ON_3dPoint* centre = nullptr, double radius = 0);

}  // namespace dn

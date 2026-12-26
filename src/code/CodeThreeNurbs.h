// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card THREE-JS2 (docs/commands/three_js_scripts_2.md): three.js geometry made as NURBS. dn.addThree(..., {as: 'nurbs'})
// reads each geometry's own `parameters` (three.js keeps them on every built-in geometry) and each curve's own numbers in
// JavaScript (code/CodeThreeLib.cpp: arcs as rational quadratics, Catmull-Rom and spline curves as their cubic pieces,
// NURBSCurve / NURBSSurface as they are) and hands a spec here, in three.js's own (local) coordinates; this side makes the
// curves, surfaces and solids with Sophicfire's own geometry (revolve, extrude, planar surfaces, fillet and chamfer,
// pipe, sweep) and turns them by the object's world matrix, three.js's Y-up to the model's Z-up and the scale.

#include <QJsonObject>
#include <QString>
#include <QStringList>

#include <memory>
#include <vector>

#include "opennurbs.h"

namespace dn::code {

struct ThreeNurbsMade {
    std::vector<std::unique_ptr<ON_Geometry>> geometry;  // empty: not made (why says so; the caller makes a mesh)
    QString kind;      // "solid", "surface", "polysurface", "curve" (several: the first one's)
    bool exact = true; // false: within the model's tolerance or an approximation (note says which)
    QStringList notes;
    QString why;
    // Roadmap item 10 (the user, 2026-12-23: "出不了精确 NURBS 的曲面，就重建"): a form with no exact NURBS, made again
    // the way it is generated (a circle swept along a torus knot's curve, a surface through a function's u, v points).
    // deviation: the farthest any of `checked` points of the three.js form lies from the NURBS made, in the model's
    // units (below 0: not measured). Within the model's tolerance it counts as made (as: 'auto' keeps it).
    bool rebuilt = false;
    double deviation = -1;
    int checked = 0;
    // Where on the one surface made each of the spec's check points belongs (its u, v), when the maker knows it: the
    // nearest point is then looked for from there (a surface that goes through itself has other sheets near).
    std::vector<ON_2dPoint> checkStarts;
};

// The transform from three.js's local coordinates to the model's: `matrix` three.js's Matrix4.elements (16 numbers,
// column by column; empty: none), then Y-up to Z-up ((x, y, z) -> (x, -z, y)) when yUp, then the scale.
ON_Xform threeModelXform(const QJsonArray& matrix, bool yUp, double scale);

// One spec (see code/CodeThreeLib.cpp's specOf) made and turned by `xf`. tol: the model's absolute tolerance.
ThreeNurbsMade threeNurbs(const QJsonObject& spec, const ON_Xform& xf, double tol);

// Roadmap item 10, the triangles' route (dn.rebuildMesh): how far `points` lie at most from the objects made (NURBS
// polysurfaces; a SubD is measured on its NURBS form), `counted` the points measured. Below 0: nothing to measure on.
double farthestFromMade(const std::vector<const ON_Geometry*>& made, const std::vector<ON_3dPoint>& points, double tol, int& counted);

}  // namespace dn::code

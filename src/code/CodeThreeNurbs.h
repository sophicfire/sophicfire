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
};

// The transform from three.js's local coordinates to the model's: `matrix` three.js's Matrix4.elements (16 numbers,
// column by column; empty: none), then Y-up to Z-up ((x, y, z) -> (x, -z, y)) when yUp, then the scale.
ON_Xform threeModelXform(const QJsonArray& matrix, bool yUp, double scale);

// One spec (see code/CodeThreeLib.cpp's specOf) made and turned by `xf`. tol: the model's absolute tolerance.
ThreeNurbsMade threeNurbs(const QJsonObject& spec, const ON_Xform& xf, double tol);

}  // namespace dn::code

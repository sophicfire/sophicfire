// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Curvature, Radius, Diameter (docs/commands/point_curvature.md): how much a curve or a surface bends at one point.

#include "opennurbs.h"

namespace dn {

struct CurveBend {
    bool ok = false;
    bool isArc = false;       // the piece picked is a circle or arc (also one drawn as NURBS, within the tolerance)
    bool straight = false;    // no bend there
    double radius = 0;        // the arc's, else the curvature radius at the point
    ON_3dPoint point;         // the point on the curve
    ON_3dPoint center;        // the arc's centre, else the curvature circle's
    ON_3dVector tangent;      // unit
    double curvature = 0;     // 1 / radius
};

// At parameter `t` of `c`: of the piece of a polycurve there, the whole piece when it is an arc.
CurveBend curveBendAt(const ON_Curve& c, double t, double tol);

struct SurfaceBend {
    bool ok = false;
    bool degenerate = false;  // a pole or a pinched point
    ON_3dPoint point;
    ON_3dVector normal;       // the face's, unit
    // The direction it bends most and least, with the curvature (1 / radius, >= 0) and the centre side of each.
    ON_3dVector most, least;
    double kMost = 0, kLeast = 0;
    bool flatMost = false, flatLeast = false;
    ON_3dPoint centerMost, centerLeast;
    double gauss = 0, mean = 0;  // signed against the face's normal
};

// At (u, v) of `s`; `reversed`: the face's normal is the surface's turned over. `size`: the object's size, to tell
// "flat" (a radius more than 1e8 times it).
SurfaceBend surfaceBendAt(const ON_Surface& s, double u, double v, bool reversed, double size);

}  // namespace dn

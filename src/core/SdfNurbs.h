// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 37C (docs/commands/batch37_plan.md, docs/commands/sdf.md): an SDF object turned into NURBS surfaces, and how far
// a surface lies from an SDF object.
//
// SDFToNURBS (and SDFToMesh Output=NURBS): the field is meshed (dual contouring), laid out again as tidy quads
// (QuadRemesh, hard edges kept as creases), and the quads made a SubD whose control points are moved until its smooth
// surface passes through the quads' points put exactly on the field's surface (each point's limit point fitted, a few
// rounds). That SubD becomes one NURBS patch per quad, joined into a closed polysurface (subdToBrep). The result says how
// far it lies from the field (sampled over every face, measured with the field itself) and its volume against the
// field's.

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/Sdf.h"

namespace dn {

// How far points lie from an SDF object's surface, in model units: the field's value over its gradient's length at each
// point (to first order the distance to the surface; exact for a sphere or a box's face).
struct SdfDeviation {
    double max = 0, mean = 0;
    ON_3dPoint at = ON_3dPoint::UnsetPoint;  // where the largest is
    int samples = 0;
};
double sdfWorldDistance(const SdfObject& o, const ON_3dPoint& world);  // signed, negative inside
SdfDeviation sdfDeviation(const SdfObject& o, const std::vector<ON_3dPoint>& world);
// Points spread over a polysurface's faces (an n x n grid of each face's domain, inside its trims).
std::vector<ON_3dPoint> brepSamplePoints(const ON_Brep& b, int n = 5);

struct SdfNurbsSettings {
    int quads = 600;       // about how many quads (one NURBS patch each)
    int resolution = 0;    // the mesh's cells along the longest side (0: the object's own)
    int fitRounds = 30;    // limit-point fitting rounds
};
struct SdfNurbsResult {
    std::unique_ptr<ON_Brep> brep;  // in the model (the object's place)
    std::string why;
    SdfDeviation deviation;
    double volume = 0;     // the polysurface's
    double sdfVolume = 0;  // the field's (its fine mesh's)
    int faces = 0;
    int fitted = 0;        // patches fitted through limit points (not openNURBS's exact ones)
    double fitMiss = 0;    // largest distance left between a fitted limit point and the field's surface
    std::string net;       // the quad net's quality (describeQuality)
    std::string log;       // each way's deviation
    int tries = 0;         // ways tried (hard edges at 30 degrees, 55, none, more quads) until one was close enough
    // " deviation from the SDF max 0.08, mean 0.01 (2016 points); volume 4188.4 (SDF 4188.8, -0.01 %)"
    std::string text() const;
};
SdfNurbsResult sdfToNurbs(const SdfObject& o, const SdfNurbsSettings& s, double tol,
                          const std::function<bool(double)>& progress = {});

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The curvature colours (docs/commands/curvature_analysis.md).

#include <memory>
#include <vector>

#include "core/Meshing.h"

namespace dn {

enum class CurvatureStyle { Gaussian = 0, Mean = 1, MinRadius = 2, MaxRadius = 3 };
const char* curvatureStyleName(CurvatureStyle s);

// The fine display mesh of a surface or polysurface with the two principal curvatures at each vertex (signed against
// the vertex normal; NaN where there are none, at a point a side collapses to).
struct CurvatureMesh {
    std::shared_ptr<const DisplayMesh> mesh;
    std::vector<double> k1, k2;
};
std::shared_ptr<const CurvatureMesh> cachedCurvatureMesh(const std::shared_ptr<const ON_Geometry>& g);
// Lets go of them all (made again when drawn); about how much memory they took (ClearAnalysisMeshes).
size_t clearCurvatureMeshes();

// The value shown: Gaussian and mean curvature; the smaller and larger radius of curvature (infinite where flat).
double curvatureValue(CurvatureStyle s, double k1, double k2);

// The range that leaves out the most extreme 2% (of the area) at either end. Gaussian and mean are made even about zero, so zero is
// always the middle colour. False if there is nothing to go by.
bool autoCurvatureRange(const std::vector<std::shared_ptr<const ON_Geometry>>& objects, CurvatureStyle s, double& lo, double& hi);

// Where a value falls in the range, 0 (blue) to 1 (red). Radii run the other way: a small radius is red.
double curvatureShade(CurvatureStyle s, double value, double lo, double hi);
// Blue, green, red for 0, 0.5, 1 (r, g, b in 0..1).
void curvatureColour(double t, float rgb[3]);

}  // namespace dn

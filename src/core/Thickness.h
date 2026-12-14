// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// ThicknessAnalysis (docs/commands/thickness.md): how thick a closed object's wall is at each point of its finer mesh,
// measured along the surface's normal into the object to the far side.

#include <memory>
#include <vector>

#include "core/Meshing.h"

namespace dn {

struct ThicknessMesh {
    // The draft angle colours' finer mesh, its long triangles cut smaller (no edge longer than a sixtieth of the object).
    std::shared_ptr<const DisplayMesh> mesh;
    std::vector<double> thickness;            // at each vertex; NaN where the ray meets nothing
    std::vector<double> area;                 // the area round each vertex (a third of each triangle's)
};

// Made once per geometry (closed polysurfaces and meshes; null for others).
std::shared_ptr<const ThicknessMesh> cachedThicknessMesh(const std::shared_ptr<const ON_Geometry>& g);
// Lets go of them all (made again when drawn); about how much memory they took (ClearAnalysisMeshes).
size_t clearThicknessMeshes();

// Red (thin, below `lo`) through yellow, green to blue (thick, above `hi`).
void thicknessColour(double value, double lo, double hi, float rgb[3]);

struct ThicknessSummary {
    bool any = false;
    double thinnest = 0, thickest = 0;
    double thinShare = 0;  // the share of the surface thinner than the limit given
};
ThicknessSummary summarizeThickness(const std::vector<std::shared_ptr<const ON_Geometry>>& objects, double thinBelow);

}  // namespace dn

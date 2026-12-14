// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 45F: ScatterBrush's scattering (core/commands/ScatterBrushCommands.cpp), kept apart so tests reach it: trees and
// people on a mesh by a density per face (0..1), `perMetre` model units a metre, the same seed giving the same places.
#include <memory>
#include <utility>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct ScatterResult {
    ON_Mesh trees, people;
    int treeCount = 0, peopleCount = 0;
};
ScatterResult scatterByDensity(const ON_Mesh& mesh, const std::vector<double>& density, double perMetre, unsigned seed);

// A mesh marked with the user string kShowVertexColours ("1": ScatterBrush's painted site, its Trees and People) drawn in
// its point colours in the viewport: one piece a colour (each face its first point's colour, by 1/32 steps). Empty for
// any other geometry (unmarked meshes cost one user-string lookup).
extern const wchar_t* const kShowVertexColours;
std::vector<std::pair<ON_Color, std::shared_ptr<const ON_Geometry>>> vertexColourPieces(const std::shared_ptr<const ON_Geometry>& g);

}  // namespace dn

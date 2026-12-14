// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// CreateSolid (docs/commands/create_solid.md): surfaces and polysurfaces that together close off spaces become one
// closed solid per space. Every input is cut where it meets the others; around each edge of the pieces the faces
// are taken in turn, and the space between two neighbours gathers the sides of the pieces facing it. A space whose
// sides close round it with outward normals is kept; the one outside everything, and pieces sticking out, are not.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct CreateSolidResult {
    std::vector<std::unique_ptr<ON_Brep>> solids;  // closed, normals out; empty when no space is closed off
    std::string why;                               // set when nothing was made
};

CreateSolidResult createSolids(const std::vector<const ON_Brep*>& inputs, double tol);

}  // namespace dn

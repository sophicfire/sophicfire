// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// ExtractSrf (docs/commands/extract_srf.md): taking faces out of a polysurface.

#include <memory>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct Extracted {
    std::vector<std::unique_ptr<ON_Brep>> faces;  // each chosen face on its own
    std::vector<std::unique_ptr<ON_Brep>> rest;   // what is left, one brep per connected piece (none if all were taken)
};
// The faces `which` of `b` taken out (duplicates of them), and the rest.
Extracted extractFaces(const ON_Brep& b, std::vector<int> which);

}  // namespace dn

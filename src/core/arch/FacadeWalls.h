// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// A storey's outside walls, as a building made by rule has them (solids on the storey's plan, their openings cut through),
// read back as walls and openings: ArchFromBuilding (ArchFromBuilding.h) makes wall, window and door objects of them.
// Read from the geometry, so a building made again and one baked from the node come out alike. Our own code.

#include <string>
#include <vector>

#include "core/UrbanPlan.h"
#include "opennurbs.h"

namespace dn::arch::frombuilding {

struct FacadeOpening {
    double s0 = 0, s1 = 0;  // along the wall from its start
    double z0 = 0, z1 = 0;  // heights in the model
};
struct FacadeWall {
    ON_2dPoint a, b;        // its outer line in plan, the building on the left
    double z0 = 0, z1 = 0;
    double thickness = 0;   // to its inner face (0: none found)
    int solid = -1;         // the solid its outer face was read from
    std::vector<FacadeOpening> openings;
};

// The walls on every side of `plan` (its outer ring and its courtyards), read from the outer faces of `solids`. Only a
// storey that wall objects can show as it is: every side one upright flat face on the plan line, of one height, every
// opening a rectangle away from the wall's ends. Else nothing, and why.
std::vector<FacadeWall> readFacades(const dn::urban::Region& plan, const std::vector<const ON_Brep*>& solids, double metre, double tol, std::string& why);

}  // namespace dn::arch::frombuilding

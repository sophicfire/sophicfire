// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 65F (docs/commands/batch65_arch_style_quality.md "65F"): masses handed to Building Rules (arch.building) as one
// building: each carries the attributes "group" (masses with the same number are one building) and "role" ("main",
// "gate" or empty), which Building Rules reads (core/arch/BuildingShape.h buildGroup). ArchStyle Typology=Regroup and the
// style sheet use it for a layout of separate halls.

#include <memory>
#include <string>
#include <vector>

#include "core/nodes/NodeValue.h"

class ON_Geometry;

namespace dn::nodes {

// Card 74K: what the programme says on a mass for Building Rules: its use (function: public, retail ...), its storeys and
// their heights (metres), its windows (a window word and a window ratio); empty / 0 where not said. Each said one becomes
// the attribute of that name (function, storeys, ground_height, storey_height, window, window_ratio).
struct MassUse {
    std::string function, window;
    int storeys = 0;
    double groundHeight = 0, storeyHeight = 0, windowRatio = 0;
    bool empty() const { return function.empty() && window.empty() && storeys <= 0 && groundHeight <= 0 && storeyHeight <= 0 && windowRatio <= 0; }
};

// The mass as a node value with its group and role (group < 0: as it is, no attributes).
// Card 74C1: `relation` (stack, front_back, wrap, face, roof, inside: how an existing mass and the new ones meet) as the
// attribute "relation" when said.
// Card 74J: the building's use said on the mass (card 74K: with its storeys and windows, MassUse).
Value groupedMass(const std::shared_ptr<const ON_Geometry>& g, int group, const std::string& role, const std::string& relation = {},
                  const MassUse& use = {});
// Masses with their groups and roles (lists of the same length, or empty: none grouped).
Data groupedMasses(const std::vector<std::shared_ptr<const ON_Geometry>>& masses, const std::vector<int>& groups, const std::vector<std::string>& roles,
                   const std::vector<std::string>& relations = {}, const std::vector<MassUse>& uses = {});

}  // namespace dn::nodes

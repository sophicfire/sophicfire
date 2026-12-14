// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 43B: what the per-element code (ElementCode.cpp) borrows from the Attributes nodes (KindsAttributes.cpp).
#include <string>
#include <vector>

#include "core/nodes/Attributes.h"

namespace dn::nodes::attr {

// The geometry with only the points (or faces, `d`) marked in `keep`, its attributes carried by nearest from `g`'s (as
// Delete by Group does); null and `error` when it cannot be done (null without an error: nothing is left).
GeomPtr keepElementsCarrying(const GeomPtr& g, Domain d, const std::vector<unsigned char>& keep, std::string& error);

}  // namespace dn::nodes::attr

namespace dn::nodes::attr {

// Card 44B: corner or edge (or point) flags as face flags, a face flagged when any of its corners, edges or points is
// (KindsPolyEdit.cpp): Delete and Split by Group on corner and edge groups, and remove() on corners and edges.
std::vector<unsigned char> facesTouching(const ON_Geometry& g, Domain d, const std::vector<unsigned char>& flags);

}  // namespace dn::nodes::attr

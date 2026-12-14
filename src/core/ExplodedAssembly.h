// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 45F (docs/commands/procedural_architecture.md, "45F 一键配方"): ExplodedAssembly's parts. The selected objects
// become the parts of an exploded axon (card 42B, by part); an object made of several pieces (a polysurface with
// separate lumps, a mesh of disjoint pieces) gives one part per piece, so a product modelled as one object comes apart
// too. Each part is named after its object (its name; unnamed ones P1, P2 ... bottom first), a piece "name 1", "name 2".
#include <string>
#include <vector>

#include "core/Diagram.h"

namespace dn {

class Document;

// The diagram step (one tile) whose objects are the parts.
DiagramStep explodedAssemblyStep(const Document& doc, const std::vector<ObjectId>& ids, const std::string& title);
// A request ready to draw: the step, Kind Exploded by part, the gap (times a part's height; < 0 the style's).
DiagramRequest explodedAssemblyRequest(const Document& doc, const std::vector<ObjectId>& ids, double gap = -1);

}  // namespace dn

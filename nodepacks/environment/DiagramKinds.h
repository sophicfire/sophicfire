// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 41D: the diagram kinds (DiagramKinds.cpp), added to the Environment pack's kinds when it is loaded. Each packs
// an analysis result into an analysis layer (JSON text, docs/commands/diagram.md section 10) that the Diagram command
// draws in the diagram grammar; the app reads the layers from the computed graph, so changing a parameter redraws.
#include <cstdint>

#include "sophicfire/NodePlugin.h"

namespace sfenv {
// Sun Diagram, Field Diagram, Wind Diagram, Sight Diagram; static data, valid while the library is loaded.
const SfKindInfo* diagramKinds(uint32_t* count);
}  // namespace sfenv

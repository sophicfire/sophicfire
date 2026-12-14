// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 49A (docs/commands/arch_styles.md): the Style input of Building Rules, Roof and Tiles. A kind calls
// withStyleInput(kind) last (after withLengths): a Style input (text: a style's name, or a style as JSON, as Architectural
// Style gives it) is added at the end and the run is wrapped. Inside the run, styleNow() is the whole style (null when
// the input is empty) and styleSetByHand(name) says whether the node's own input was set (typed on the node, or linked
// with a value other than its default): those keep their values, the style fills the rest.

#include <string>

#include "core/arch/ArchStyle.h"
#include "core/nodes/NodeGraph.h"

namespace dn::wfc {
struct Rules;
}

namespace dn::nodes {

void withStyleInput(NodeKind& k);
// Tile by Rules' facade set under a style: its bay and storey (unless set by hand) and tile weights by its windows.
void styleFacadeTiles(const dn::json::Value& style, dn::wfc::Rules& rules, double& width, double& height);
const dn::json::Value* styleNow();
bool styleSetByHand(const std::string& input);

}  // namespace dn::nodes

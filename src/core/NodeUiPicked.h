// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 66N-2 (docs/commands/batch66_jewelry_language.md, 66N item 12, "参数面板"): a parameter panel. A few inputs of a
// graph picked (the nodes chosen on the canvas) into a small window of their own: only their controls, a small 3-D view
// of what the graph previews and an "Add to model" button. It is a 72A layout (core/NodeUi.h), so it is kept in the graph
// and its window floats over the main window like any graph window; 72A's full window is still there for the rest.

#include <string>
#include <vector>

#include "core/NodeUi.h"

namespace dn::nodeui {

// The panel of the inputs of `nodes` a control can be bound to (in reading order); empty items when none of them has one.
Layout pickedLayout(const nodes::Graph& g, const std::vector<nodes::NodeId>& nodes, const std::string& title = {});

}  // namespace dn::nodeui

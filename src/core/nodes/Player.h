// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 22, node player card (docs/commands/nodes.md, 第二步): what NodePlayer asks and what it bakes. NodePlayer runs a
// graph (a .dnnodes file, or the model's own) without the editor: it asks for the inputs marked "ask in NodePlayer" on
// the command line, in reading order on the canvas (top to bottom, then left to right), computes, and adds the results
// to the model as one undo step.

#include <string>
#include <vector>

#include "core/nodes/NodeGraph.h"

namespace dn::nodes {

// Kinds NodePlayer can ask for: number, slider, integer, boolean, text, Pick from Model.
bool playerAskable(const std::string& kind);
// Whether NodePlayer asks for this node: its "player.ask" setting, else on for sliders and picks.
bool playerAsks(const Node& node);
// Whether NodePlayer adds this node's results: its "player.bake" setting ("1"). When no node has it, the ends of the
// graph are added: previewed nodes whose results feed no other node (Pick from Model left out).
bool playerBakes(const Node& node);
// What NodePlayer calls the node: its "name" setting, else the input it feeds ("Radius"), else its kind's name.
std::string playerName(const Graph& graph, const Node& node);
// The nodes asked for, in order.
std::vector<NodeId> playerInputs(const Graph& graph);
// The nodes whose results are added.
std::vector<NodeId> playerOutputs(const Graph& graph);

}  // namespace dn::nodes

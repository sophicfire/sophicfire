// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 38C (docs/commands/batch38_nodes_from_gh.md): the `nodes` tool's ops take a node by the name op=build gave it,
// not only by its id. Rebuilding the user's brick wall through MCP, every op after build (set, prop, script, reference
// ...) wanted the numeric id, which changes on every rebuild; the names stay (they are the nodes' "name" setting, kept in
// .dnnodes files and through undo). And a script node's ports given through MCP are checked, not silently made Any.

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "core/nodes/NodeGraph.h"
#include "core/nodes/ScriptNode.h"

namespace dn::nodes {

// A node given as an id ("12", or a number) or a name. Digits only: that id as it is (an op says when there is no such
// node). A name: the one node named so (any case), else 0 and `why`: no node of that name (with the names there are), or
// several (with their ids). Card NODEAI: no node named so: the one node whose kind is called so ("Divide Curve", or its
// key), else `why` with the nearest names and kind titles ("did you mean ...").
NodeId resolveNodeRef(const Graph& g, const std::string& ref, std::string* why);

// The named nodes of the graph as "name = id" by id ("cols = 1, sx = 2"), or "(no node has a name)".
std::string namedNodesText(const Graph& g);

// A script node's ports as "name:Type" or "name:Type:list", separated by ';' (the editor's form). Types any case (Any,
// Number, Integer, Boolean, Text, Point, Vector, Plane, Geometry: those a script node keeps); a third field other than "list" (or "item"),
// an unknown type or an empty name is refused with `why` (nullopt).
std::optional<std::vector<ScriptPort>> readPortsChecked(const std::string& text, std::string* why);

// What a node graph about to be opened would run beyond plain nodes, looked for inside subnets too: its Python script
// nodes ("Bricks (node 7): Python, 41 lines: import math") and its command nodes that work with files (`fileCommand`
// says which commands do). Opening a graph with neither is like opening a model (the MCP gate lets it through at Full
// without asking); with either, the one question names them.
struct GraphRisks {
    int nodes = 0;  // every node, inside subnets too
    std::vector<std::string> scripts, fileCommands;
    // Card 75B: the Python code of those script nodes, whole and in graph order (each one after "#node <where>\n"): what
    // a node tool's trust is kept for (core/NodeTools.h scriptDigest).
    std::string pythonCode;
    bool any() const { return !scripts.empty() || !fileCommands.empty(); }
};
GraphRisks graphRisks(const Graph& g, const std::function<bool(const std::string& command)>& fileCommand);

}  // namespace dn::nodes

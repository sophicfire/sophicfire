// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/nodes/Player.h"

#include <algorithm>

#include "core/nodes/NodeKinds.h"

namespace dn::nodes {

bool playerAskable(const std::string& kind)
{
    return kind == "number" || kind == "slider" || kind == "integer" || kind == "boolean" || kind == "text" || kind == "model.pick";
}

bool playerAsks(const Node& node)
{
    if (!playerAskable(node.kind)) return false;
    const std::string v = node.prop("player.ask");
    if (!v.empty()) return v == "1";
    return node.kind == "slider" || node.kind == "model.pick";
}

// Batch 24 card N: Context Bake nodes are added unless switched off.
bool playerBakes(const Node& node) { return node.prop("player.bake") == "1" || (node.kind == "ctx.bake" && node.prop("player.bake") != "0"); }

std::string playerName(const Graph& graph, const Node& node)
{
    const std::string own = node.prop("name");
    if (!own.empty()) return own;
    for (const Link& l : graph.links())
        if (l.from == node.id) return l.in;
    const NodeKind* k = findKind(node.kind);
    return k ? k->name : node.kind;
}

std::vector<NodeId> playerInputs(const Graph& graph)
{
    std::vector<const Node*> asked;
    for (const Node& n : graph.nodes())
        if (playerAsks(n)) asked.push_back(&n);
    std::stable_sort(asked.begin(), asked.end(), [](const Node* a, const Node* b) {
        // Rows of about a node's height read top to bottom, each left to right.
        const long ra = long(a->y / 40), rb = long(b->y / 40);
        return ra != rb ? ra < rb : a->x < b->x;
    });
    std::vector<NodeId> out;
    for (const Node* n : asked) out.push_back(n->id);
    return out;
}

std::vector<NodeId> playerOutputs(const Graph& graph)
{
    std::vector<NodeId> chosen, previewed;
    for (const Node& n : graph.nodes()) {
        if (playerBakes(n)) chosen.push_back(n.id);
        // By default the ends of the graph: previewed nodes whose results go nowhere else (not Pick from Model, which
        // would add the picked objects again).
        const bool feeds = std::any_of(graph.links().begin(), graph.links().end(), [&](const Link& l) { return l.from == n.id; });
        if (n.preview && !feeds && n.kind != "model.pick") previewed.push_back(n.id);
    }
    return chosen.empty() ? previewed : chosen;
}

}  // namespace dn::nodes

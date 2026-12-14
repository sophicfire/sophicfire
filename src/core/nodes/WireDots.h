// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 44F (docs/commands/nodes.md, 转折点): reroute points ("dots", kind `reroute`) as a wire's bends. Several can sit on one
// wire, in order from its source; taking one away keeps the wire (its source linked on to what it fed).

#include <utility>
#include <vector>

#include "core/nodes/NodeGraph.h"

namespace dn::nodes {

constexpr const char* kRerouteKind = "reroute";
bool isRerouteNode(const Node& n);
// The links that carry on past the reroute points in `removing`: from the first source upstream that stays to every input
// fed through them (several dots in a row walked through). Links whose source or target goes too are left out.
std::vector<Link> linksPastDots(const Graph& g, const std::vector<NodeId>& removing);
// Removes these reroute points (others in `ids` are left alone), their wires kept; how many went.
int dissolveDots(Graph& g, const std::vector<NodeId>& ids);
// Reroute points along `link` at these places (scene coordinates of each dot's top-left), in order from its source; their
// ids (none when the link is not there).
std::vector<NodeId> addDots(Graph& g, const Link& link, const std::vector<std::pair<double, double>>& at);

}  // namespace dn::nodes

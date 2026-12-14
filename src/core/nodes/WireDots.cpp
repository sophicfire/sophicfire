// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 44F: reroute points as a wire's bends (WireDots.h).
#include "core/nodes/WireDots.h"

#include <algorithm>
#include <set>

namespace dn::nodes {

bool isRerouteNode(const Node& n) { return n.kind == kRerouteKind; }

std::vector<Link> linksPastDots(const Graph& g, const std::vector<NodeId>& removing)
{
    const std::set<NodeId> gone(removing.begin(), removing.end());
    auto dot = [&](NodeId id) {
        const Node* n = g.node(id);
        return n && isRerouteNode(*n) && gone.count(id);
    };
    // The sources feeding a removed dot, walked up through removed dots (a dot takes one wire; several are all kept).
    auto sources = [&](NodeId id) {
        std::vector<std::pair<NodeId, std::string>> out;
        std::vector<NodeId> todo{id};
        std::set<NodeId> seen;
        while (!todo.empty()) {
            const NodeId at = todo.back();
            todo.pop_back();
            if (!seen.insert(at).second) continue;
            for (const Link& l : g.linksInto(at, "In")) {
                if (dot(l.from)) todo.push_back(l.from);
                else if (!gone.count(l.from)) out.emplace_back(l.from, l.out);
            }
        }
        return out;
    };
    std::vector<Link> out;
    for (const Link& l : g.links()) {
        if (!dot(l.from) || gone.count(l.to)) continue;
        for (const auto& [from, port] : sources(l.from)) {
            const Link past{from, port, l.to, l.in};
            if (std::find(out.begin(), out.end(), past) == out.end()) out.push_back(past);
        }
    }
    return out;
}

int dissolveDots(Graph& g, const std::vector<NodeId>& ids)
{
    std::vector<NodeId> dots;
    for (NodeId id : ids)
        if (const Node* n = g.node(id); n && isRerouteNode(*n)) dots.push_back(id);
    if (dots.empty()) return 0;
    const std::vector<Link> keep = linksPastDots(g, dots);
    for (NodeId id : dots) g.remove(id);
    g.addLinks(keep);
    return int(dots.size());
}

std::vector<NodeId> addDots(Graph& g, const Link& link, const std::vector<std::pair<double, double>>& at)
{
    const std::vector<Link> into = g.linksInto(link.to, link.in);
    if (std::find(into.begin(), into.end(), link) == into.end() || at.empty()) return {};
    std::vector<NodeId> made;
    for (const auto& [x, y] : at)
        if (const NodeId r = g.add(kRerouteKind, x, y)) made.push_back(r);
    if (made.size() != at.size()) {
        for (NodeId r : made) g.remove(r);
        return {};
    }
    g.disconnect(link);
    NodeId from = link.from;
    std::string out = link.out;
    for (NodeId r : made) {
        g.addLink(from, out, r, "In");
        from = r;
        out = "Out";
    }
    g.addLink(from, out, link.to, link.in);
    return made;
}

}  // namespace dn::nodes

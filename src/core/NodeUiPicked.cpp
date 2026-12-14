// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66N-2: a parameter panel of a few picked inputs (NodeUiPicked.h).
#include "core/NodeUiPicked.h"

#include <algorithm>

namespace dn::nodeui {

Layout pickedLayout(const nodes::Graph& g, const std::vector<nodes::NodeId>& chosen, const std::string& title)
{
    Layout l;
    l.title = title.empty() ? "Parameters" : title;
    l.width = 320;
    l.root.type = "column";
    for (const Item& it : bindableInputs(g))
        if (std::find(chosen.begin(), chosen.end(), it.node) != chosen.end()) l.root.items.push_back(it);
    if (l.root.items.empty()) return l;
    const std::vector<Item> outs = bindableOutputs(g);
    const bool geometry = std::any_of(outs.begin(), outs.end(), [](const Item& i) { return i.type == "view3d"; });
    if (geometry) {
        Item view;
        view.type = "view3d";
        view.height = 180;
        l.root.items.push_back(view);
        Item bake;
        bake.type = "button";
        bake.action = "bake";
        l.root.items.push_back(bake);
    }
    l.height = 120 + 46 * int(l.root.items.size()) + (geometry ? 180 : 0);
    normalise(l);
    return l;
}

}  // namespace dn::nodeui

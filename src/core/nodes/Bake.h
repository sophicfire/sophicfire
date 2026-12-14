// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Bake (docs/commands/nodes.md, section 4 item 7): a graph's results put into the model as ordinary objects.

#include <optional>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/nodes/NodeGraph.h"

namespace dn::nodes {

// The nodes Bake takes: these, or (when none are given) every node whose preview is on.
std::vector<NodeId> bakeNodes(const Graph& graph, const std::vector<NodeId>& chosen);
// Adds those nodes' geometry to `doc` on its current layer as one undo step named "Bake", and selects what it added.
// Returns the new objects (none: nothing to bake, and no undo step).
// Batch 28A (docs/commands/mcp_ai_followups.md): `out` names one output (a Grid's Cells): only that output of each node
// is baked (empty: every output, as before).
// Card 34E (docs/commands/ai_freeform.md): every object a bake adds carries the user text kBakeKey, "nodes=7,9;
// out=Box; bake=2; graph=15" (the nodes and output baked, the how-manyeth bake of them, the graph's version), so a bake
// is tied to the graph: the next bake of the same nodes can take the earlier one's place (bakeLinked).
std::vector<ObjectId> bake(const Graph& graph, const std::vector<NodeId>& chosen, Document& doc, const std::string& out = {});

constexpr const char* kBakeKey = "dnurbs.bake";
// Card 66N-2: an object carrying this user text (Bake Layer Group) is baked into the model group of that name; the objects
// one bake gives the same name become one group, and the text is taken off them.
constexpr const char* kBakeGroupKey = "dnurbs.bake.group";

// Card 34E: a bake tied to the graph. With `replace`, the objects an earlier bake of the same nodes (and output) left in
// the model are taken out in the same undo step, so changing a parameter and baking again leaves only the new result.
struct LinkedBake {
    std::vector<ObjectId> ids;       // added
    int version = 0;                 // this bake of these nodes: 1, 2 ...
    unsigned graphVersion = 0;       // Graph::revision when baked
    std::vector<ObjectId> replaced;  // taken out (replace)
    std::vector<ObjectId> earlier;   // an earlier bake's objects still in the model (not replace)
    int earlierVersion = 0;          // which bake those (or the replaced ones) were
};
// Card 37A (docs/commands/batch37_plan.md): where a bake goes. `offset` moves what is baked; `at` (when set) places it
// so the bottom centre of its bounding box (x and y the middle, z the lowest) is there, then `offset` on top. Model
// definitions (layers, blocks ...) are not moved. The graph's preview stays where it is.
// Card 38B (docs/commands/batch38_nodes_from_gh.md): `layer` (a full name, "Parent::Child"; made when missing) and
// `colour` put what is baked on that layer in that colour; an object that carries its own layer or colour (Object
// Attributes, a display tag) keeps it. Empty / unset: the current layer, by layer, as before.
struct BakePlace {
    ON_3dVector offset = ON_3dVector::ZeroVector;
    bool hasAt = false;
    ON_3dPoint at = ON_3dPoint::Origin;
    std::string layer;
    std::optional<ON_Color> colour;
    bool moves() const { return hasAt || !offset.IsZero(); }
};
LinkedBake bakeLinked(const Graph& graph, const std::vector<NodeId>& chosen, Document& doc, const std::string& out, bool replace,
                      const BakePlace& place = {});
// The move a BakePlace makes of geometry whose bounding box is `box`.
ON_Xform bakeMove(const BakePlace& place, const ON_BoundingBox& box);
// The objects in `doc` an earlier bake of these nodes (and output) put there, and the latest bake number among them.
std::vector<ObjectId> bakedEarlier(const Document& doc, const std::vector<NodeId>& nodes, const std::string& out, int* latest = nullptr);

// Batch 28A: how many things each output of the nodes Bake takes has to bake (geometry, points, model definitions),
// outputs with none left out; `baked` false for those `out` leaves out.
struct BakeCount {
    NodeId node = 0;
    std::string output;
    int count = 0;
    bool baked = true;
};
std::vector<BakeCount> bakeCounts(const Graph& graph, const std::vector<NodeId>& chosen, const std::string& out = {});

// Batch 28A: empty when `out` is empty or an output (any case) of every node Bake takes; else why, naming their outputs.
std::string checkBakeOutput(const Graph& graph, const std::vector<NodeId>& chosen, const std::string& out);

}  // namespace dn::nodes

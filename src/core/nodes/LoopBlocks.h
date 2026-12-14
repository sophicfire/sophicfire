// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 43C (docs/commands/nodes_loops.md, docs/commands/batch43_plan.md): blocks, subnets whose inside is computed in a
// way of their own.
//
//   Loop      (card 38A, Subnet.h) the inside again and again, each iteration fed what the one before gave.
//   For Each  the inside once per piece of its Pieces input (each item, each branch, each connected piece of a geometry,
//             each point or face group of a geometry, or N times), every output collecting one branch per piece {i;...}.
//             Inside, Piece gives the piece, its index and how many there are (Loop Index gives the index too).
//   Branch    the inside computed for one side only: a Choose node inside passes its If True or its If False input on, by
//             the Branch's Condition, and only what the outputs need through the side taken is computed; the nodes of the
//             other side are not run (each says so in a note).
//
// All of them are edited as a subnet is (double-click to go inside; their ports are the Subnet Input and Output nodes),
// nest, freeze inside (41A), say which iteration and which node failed (the node's warnings, and the inside kept from the
// first iteration that failed, so the problems list goes to the node), add the time each node inside took over all
// iterations (the timing heat map), stop at Stop and at the node time limit, and can keep any one iteration's inside to
// look at (prop "subnet.show" = the iteration).

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/nodes/NodeKinds.h"
#include "core/nodes/Subnet.h"

namespace dn::nodes {

constexpr const char* kForEachKind = "foreach";
constexpr const char* kBranchKind = "branch";
constexpr const char* kLoopPiece = "loop.piece";       // inside a For Each: Piece, Index, Count
constexpr const char* kBranchChoose = "branch.choose";  // inside a Branch: If True / If False -> Value
constexpr const char* kForEachPieces = "Pieces";
constexpr const char* kForEachBy = "By";
constexpr const char* kForEachCount = "Count";
constexpr const char* kBranchCondition = "Condition";
// Loop and For Each: the iteration (0 ...) whose inside is kept for the editor (and MCP op=enter / op=data) to show;
// absent or below 0: the last one (or the first that failed).
constexpr const char* kSubnetShowProp = "subnet.show";

enum class Block { Subnet, Loop, ForEach, Branch, Cache };  // Cache: card 44B (NodeCache.h)
Block blockOf(const std::string& kind);  // Subnet for any kind that is not one of the others
inline Block blockOf(const Node& n) { return blockOf(n.kind); }
bool isForEachNode(const Node& n);
bool isBranchNode(const Node& n);
const char* blockWord(Block b);                          // "subnet", "loop", "foreach", "branch", "cache"
std::optional<Block> readBlock(const std::string& text);  // and back ("for each", "for-each", "if" too)
// The kind key for these ports ("foreach" with none, else "foreach:<hash>" ...) and the kind.
std::string blockKindKey(const SubnetPorts& p, Block b);
NodeKind blockKind(const std::string& key, const SubnetPorts& p, Block b);
NodeKind forEachKind(const std::string& key, const SubnetPorts& p);
NodeKind branchKind(const std::string& key, const SubnetPorts& p);
// A subnet made another block (its inside and links kept; the block's own ports come and go). False when not a subnet.
bool setBlock(Graph& g, NodeId id, Block b);

// How For Each cuts its Pieces into pieces: by item, branch, connected piece, group or count. Each piece is the tree its
// Piece node gives. Exposed for the tests; `error` when By is not one of those words.
std::vector<Tree> forEachPieces(const Tree& pieces, const std::string& by, std::string& error, std::vector<std::string>* names = nullptr);

namespace blocks {
// ---- shared by Subnet.cpp's Loop and Blocks.cpp (not for other files)
Tree outputTree(const Graph& inner, const SubnetPort& p);
std::string nodeTitle(const Graph& g, const Node& n);

// Watches the iterations of a block's inside: adds the time each inner node took over all iterations, keeps the
// inside of the iteration asked for (subnet.show) or else of the first one that failed (its nodes' errors and warnings
// said with the iteration), and says each failing node once on the block (at most 20 lines).
class IterationWatch {
public:
    IterationWatch(RunArgs& a, const std::string& word);  // word: "Iteration" or "Piece" (what a line starts with)
    // After iteration `it` computed `inner`.
    void after(long long it, const Graph& inner);
    // The inside to keep (the one asked for, else the first that failed, else `last`) with the summed times.
    void keep(Graph&& last);
    bool failed() const { return m_failedAt >= 0; }

private:
    RunArgs& m_a;
    std::string m_word;
    long long m_show = -1, m_failedAt = -1;
    bool m_shown = false;
    std::optional<Graph> m_kept;
    std::map<NodeId, double> m_ms;
    std::map<NodeId, int> m_runs;
    std::map<NodeId, unsigned> m_seen;  // the revision of each inner node's state last counted
    std::vector<std::string> m_said;
};

// Whether the block must stop now (Stop, the progress callback said stop, or the node time limit passed): `error` set.
bool mustStop(RunArgs& a, const std::string& what, double fraction, std::string& error);
}  // namespace blocks

}  // namespace dn::nodes

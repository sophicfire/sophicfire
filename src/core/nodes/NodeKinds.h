// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The kinds of node there are (docs/commands/nodes.md, 节点): the basic ones (numbers, sliders, points, lists,
// expressions, Pick from Model) are always there; command nodes are added from the registry (CommandNodes.h) at
// start-up. Step 2 adds more kinds with registerKind.

#include <atomic>
#include <chrono>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "core/nodes/NodeGraph.h"

namespace dn {
class Document;
}

namespace dn::nodes {

// What a run may use.
struct EvalContext {
    // The model (Pick from Model reads its objects; command nodes take its units and tolerance). May be null.
    const Document* model = nullptr;
    // Long work's progress (0..1) and what it is doing; false when the person stopped it. Without it work runs to the end.
    std::function<bool(const std::string& what, double fraction)> progress;
    // ---- batch 23
    // Background computing: runs a kind that needs the model's thread (needsMainThread) there and waits for it; null:
    // runs it where the evaluator is (the tests, NodePlayer, the editor's own thread).
    std::function<bool(const NodeKind& kind, RunArgs& args, std::string& error)> runOnMain;
    // Inside a subnet: what each of its Subnet Input nodes gives (by the inner node's id). Null outside subnets.
    const std::map<NodeId, Tree>* subnetInputs = nullptr;
    int depth = 0;  // how many subnets deep this run is (a saved node that holds itself stops at a limit)
    // ---- card N-A (docs/commands/node_editor_gh.md): Stop, from any thread (null: none), and when the node being run must
    // be done (its time limit). The Evaluator opens a dn::InterruptScope with them round every run; a kind run on the
    // model's thread (runOnMain) opens its own there.
    const std::atomic<bool>* cancel = nullptr;
    std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::time_point::max();
    // Card 38A: inside a Loop, the iteration being computed (0 ...); -1 outside loops (Loop Index then gives 0).
    int loopIndex = -1;
    // Card 43C (LoopBlocks.h): inside a For Each, the piece being computed and how many there are (null outside one); inside
    // a Branch, its condition (1 true, 0 false; -1 outside one: Choose then passes If True on).
    const Tree* forEachPiece = nullptr;
    int forEachCount = 0;
    const std::string* forEachName = nullptr;  // By group: the group's name
    int branchCondition = -1;
};

// Every kind of node, basic ones first (in the order a menu lists them), then the command nodes registered.
// A deque: a kind found stays where it is when more are registered.
const std::deque<NodeKind>& nodeKinds();
const NodeKind* findKind(const std::string& key);
// Adds a kind (or replaces the one with its key). Step 2's extra node kinds come in here.
void registerKind(NodeKind kind);

// The tree nodes and the Panel (TreeNodes.cpp; batch 22 card C), listed after the basic kinds.
std::vector<NodeKind> treeKinds();
// ---- batch 22, node player card: kinds another file adds, given as a function called when the list of kinds is first
// used (safe from a static initialiser: `const bool added = addKindSource([] { return std::vector<NodeKind>{...}; });`).
bool addKindSource(std::function<std::vector<NodeKind>()> source);
// Kinds made from a node's own settings (a script node's ports, Node::props). A maker
// for keys starting with `prefix` ("script:") makes the kind for such a node when its kind is not known yet (a file
// read, an undo); ensureKind registers it. Returns the kind (null when unknown and no maker can make it).
void registerKindMaker(const std::string& prefix, std::function<std::optional<NodeKind>(const Node&)> make);
const NodeKind* ensureKind(const Node& node);

// The basic categories in the order the editor shows them.
const std::vector<std::string>& basicCategories();

// A sentence on what a basic kind does (English; the window translates), empty when it has none (KindsWords.cpp).
std::string kindDescription(const std::string& key);
// Batch 23 card C: gives a kind another file adds its sentence (kindDescription then has it). Wrap the text in
// QT_TRANSLATE_NOOP("DNURBS", ...) where it is written so the window can translate it.
void addKindDescription(const std::string& key, const std::string& text);
// The English words the basic kinds' names, ports and categories use, each wrapped for translation (KindsWords.cpp).
const std::vector<std::string>& kindWords();

// List Item's index rule: past the end it wraps round to the start, below 0 it counts from the end.
long long wrapIndex(long long index, long long size);

}  // namespace dn::nodes

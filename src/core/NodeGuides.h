// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 27D (docs/commands/mcp_ai_modeling.md): the node guides AI clients read through MCP (describe_node, nodes_kinds).
// One English entry per node kind in data/mcp/node_guides.json, built into the core as text (CMake writes
// generated/core/NodeGuidesData.inc). Each has a small example graph; tests/test_node_guides.cpp builds and runs every
// one and checks the output it states.

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace dn::nodes {
struct NodeKind;
class Graph;
}  // namespace dn::nodes

namespace dn {

// A node of an example graph: a name the links use, its kind, and inputs set as typed ("0,0,0", "5", "1;2;3").
struct NodeGuideNode {
    std::string name;
    std::string kind;
    std::vector<std::pair<std::string, std::string>> set;
    std::string metres;  // card 46A: props "metres", the inputs whose values are written in metres ("X Size,Y Size")
};

struct NodeGuideLink {
    std::string from, out, to, in;  // "a.Line -> b.Curve"
};

// What the example gives: an output of one of its nodes, how many items, the first items as typed (numbers compared
// with a small tolerance, points piece by piece), or the kind of geometry of the first item ("Curve", "Polysurface" ...).
struct NodeGuideCheck {
    std::string node, output;
    int count = -1;
    std::vector<std::string> values;
    std::string geometry;
    bool metres = false;  // card 77F: the values are lengths in metres (arch.medial): given in the model's units
};

// Card 77F: a small file the example reads: its text, or its bytes (base64), or the model after `setup`, saved (3dm).
struct NodeGuideFile {
    std::string path, text, base64;
    bool model = false;
};

struct NodeGuide {
    std::string kind;  // the kind's key ("crv.divide.length")
    std::string what;  // one or two sentences
    std::vector<std::pair<std::string, std::string>> inputs, outputs;  // port name, what it is (in the kind's order)
    std::vector<NodeGuideNode> nodes;
    std::vector<NodeGuideLink> links;
    NodeGuideCheck check;
    std::string notes;
    // Card 77F. An example with settings or an inside (a script's code, a loop's inner graph, a Pick's layer) is one build
    // request, as `nodes op=build` takes it (JSON: {"nodes": [...], "links": [...]}); empty for the plain ones above.
    std::string build;
    std::vector<std::string> setup;     // run_command lines before the graph (the objects it reads)
    std::vector<NodeGuideFile> files;   // files the example reads, written before it
    std::string needs;                  // "Full": what the example does needs the Full permission (Python)
};

// The guides' JSON text: the file named by DNURBS_NODE_GUIDES when set (for writing them), otherwise the built-in.
std::string nodeGuidesText();
std::vector<NodeGuide> parseNodeGuides(const std::string& text, std::string* why = nullptr);
const std::vector<NodeGuide>& nodeGuides();
// The guide for a kind's key (or its English name; case does not matter); nullptr when it has none. Card N-G3: a
// command node ("cmd:...") without a guide of its own gets the general one for command nodes (kCommandNodeGuide).
const NodeGuide* findNodeGuide(const std::string& keyOrName);
// The command node whose guide stands for all command nodes: how Options and Steps are written, with an example.
constexpr const char* kCommandNodeGuide = "cmd:mesh.mesh_cylinder";
// Whether `g` is the guide describe_node gives for the kind `key`: its own, or the general one for a command node.
bool nodeGuideCovers(const NodeGuide& g, const std::string& key);

// The guide as JSON text (what describe_node answers): its words, and each port with its type and default taken from
// the kind itself (so they are always right), then the example as calls of the MCP tool `nodes`.
// unitsPerMetre (card 58H): the model's units in a metre; values the example writes in metres are then given in them
// (0: unknown, written as metres with a note).
std::string nodeGuideJson(const NodeGuide& g, const nodes::NodeKind& kind, double unitsPerMetre = 0);
// Card N-G3: nodes_kinds' search. The kinds offered (not private or hidden) that hold any of the query's words (lower
// case, singular, small words dropped, as find_commands reads them) in their key, name, category, description or own
// guide; best first: words in the name or key count most, then a kind holding every word. With several words, the
// kinds holding fewer than half as many as the best one are left out ("section brep plane" lists the few that are about
// all three, not every kind with "plane"). An empty query lists every kind.
struct NodeKindHit {
    int score = 0;
    int found = 0;  // how many of the words it holds
    const nodes::NodeKind* kind = nullptr;
};
std::vector<NodeKindHit> searchNodeKinds(const std::string& query);

// A kind's ports in one line each way: "Curve:Geometry, Length:Number" (wholeList inputs marked "(list)").
std::string nodePortsText(const nodes::NodeKind& kind, bool inputs);

// Builds the example in `graph`: false and `why` when a kind, port or value is not right. `ids` gets each node's id by name.
bool buildNodeGuideExample(const NodeGuide& g, nodes::Graph& graph, std::vector<std::pair<std::string, unsigned long long>>* ids,
                           std::string* why);

}  // namespace dn

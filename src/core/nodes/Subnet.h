// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 23, node editor card G (docs/commands/nodes.md, 子网): subnets and saved subnet nodes ("My Nodes").
//
// A subnet is one node that holds a graph of its own. Inside, a Subnet Input node stands for each of its inputs and a
// Subnet Output node for each output (their "name" and "type" props); the ports are those nodes, top to bottom. The
// inner graph is kept on the subnet node as text (props "subnet.graph", the ports in "subnet.ports"), so files, the
// clipboard and the graph's undo carry it with no change to the file format. A subnet's kind is made from its ports
// ("subnet:<hash>", like a script node's), and it runs once on whole trees: each input's tree goes to its Subnet Input,
// the inner graph is computed with the usual rules, and each Subnet Output's tree comes out. So data trees behave as if
// the nodes were outside.
//
// A subnet can be saved as a node kind in the user nodes folder (a .dnnode file of kind "subnet": name, category,
// description, colour, version, the inner graph and the ports). It is listed under My Nodes with the key
// "user:<pack>/<file name>"; every node of that kind runs the saved graph, so saving it again changes them all.
// Unlock turns one such node back into a subnet of its own.

#include <optional>
#include <string>
#include <vector>

#include "core/nodes/NodeKinds.h"

namespace dn::nodes {

constexpr const char* kSubnetKind = "subnet";         // an empty subnet; one with ports is "subnet:<hash>"
constexpr const char* kSubnetInput = "subnet.in";     // inside: one of the subnet's inputs (props name, type)
constexpr const char* kSubnetOutput = "subnet.out";   // inside: one of its outputs (props name, type)
constexpr const char* kSubnetGraphProp = "subnet.graph";
constexpr const char* kSubnetPortsProp = "subnet.ports";
constexpr double kSubnetNodeWidth = 190;  // the canvas's node width (NodeItem::kWidth), for laying out

struct SubnetPort {
    std::string name;
    Type type = Type::Any;
    NodeId node = 0;  // the Subnet Input / Output node inside
    bool operator==(const SubnetPort&) const = default;
};
struct SubnetPorts {
    std::vector<SubnetPort> inputs, outputs;
    bool operator==(const SubnetPorts&) const = default;
};

// ---- card 38A: loops
// A Loop is a subnet whose inside is computed again and again, each time (iteration) seeing what the time before gave:
//   - a Subnet Input and a Subnet Output of the same name are a state: the first iteration gets the Loop's input of that
//     name, every later one what the output gave the iteration before; the Loop's output of that name is the last one.
//   - an output with no input of its name collects: each iteration's tree goes under its iteration number {i;...}.
//   - an input with no output of its name is the same every iteration.
//   - Loop Index (inside) gives the iteration's number; Loop Stop (inside) ends the loop when its Stop is true, the
//     iteration that says so kept or not (its Keep).
// The Loop node's own first input is Max Iterations (at most that many) and its last output Iterations (how many were
// kept). Loops nest: a Loop inside a Loop's inside runs whole in every iteration of the outer one.
// Its kind is "loop" with no ports, else "loop:<hash>" (as a subnet's), and isSubnetNode is true for it (it is edited
// as a subnet is: go inside, ports from the Subnet Input and Output nodes).
constexpr const char* kLoopKind = "loop";
constexpr const char* kLoopIndex = "loop.index";
constexpr const char* kLoopStop = "loop.stop";
constexpr const char* kLoopMax = "Max Iterations";
constexpr const char* kLoopCount = "Iterations";
bool isLoopNode(const Node& n);
bool isLoopKey(const std::string& kind);
// The names that are states: inputs that have an output of the same name.
std::vector<std::string> loopStates(const SubnetPorts& p);
NodeKind loopKind(const std::string& key, const SubnetPorts& p);
// A subnet made a Loop (or a Loop a subnet), its inside and links kept (a Loop's Max Iterations and Iterations come and
// go). False when it is neither.
bool setLoop(Graph& g, NodeId id, bool loop);

bool isSubnetNode(const Node& n);  // "subnet" or "subnet:..." (or a Loop, card 38A)
bool isSubnetKey(const std::string& kind);
bool isSubnetIo(const Node& n);    // a Subnet Input or Output node
// What the canvas calls the node: a subnet's or a saved node's name, "Input: Radius" for a Subnet Input ... empty for
// other nodes (they use their kind's name).
std::string subnetTitle(const Node& n);
// Card 77H: the title a node shows on the canvas when it has one of its own (empty: its kind's): the "title" prop any node
// may be given (the editor's Rename, nodes op=rename), else a subnet's title, else an input's name (a Slider called
// count_a reads "count_a", not "Slider", so a graph of several sliders can be read).
std::string nodeOwnTitle(const Node& n, const NodeKind* kind);

// The ports a graph gives a subnet: its Subnet Input and Output nodes, top to bottom (then left to right), named by
// their "name" prop. Names are made unique and non-empty in `inner` first (" 2", " 3" ... added).
SubnetPorts normaliseSubnetPorts(Graph& inner);
SubnetPorts subnetPortsOf(const Graph& inner);
std::string writeSubnetPorts(const SubnetPorts& p);
SubnetPorts readSubnetPorts(const std::string& text);
std::string subnetKindKey(const SubnetPorts& p, bool loop = false);  // "subnet" when there are no ports, else "subnet:<hash>" ("loop" ...)
NodeKind subnetKind(const std::string& key, const SubnetPorts& p);

// A subnet node's (or a saved node's) inner graph, read; false and `why` when it has none or it cannot be read.
bool innerGraphOf(const Graph& g, NodeId id, Graph& inner, std::string* why = nullptr);
// Puts `inner` into the subnet node `id`: its text, its ports and kind (links of ports whose names stay are kept). The
// node computes again when `recompute` (a value or link inside changed, not just a place). False when not a subnet.
bool setInnerGraph(Graph& g, NodeId id, Graph& inner, bool recompute = true);
// Renames one of the subnet's ports: the Subnet Input / Output inside and the links outside follow. False and `why`
// when there is no such port or the name is taken or empty.
bool renameSubnetPort(Graph& g, NodeId id, bool output, const std::string& from, const std::string& to, std::string* why = nullptr);

// Packs these nodes into one subnet node in their place (named `name`): links crossing the selection's edge become its
// inputs and outputs (one per source port), named after the ports they came to (inputs) or from (outputs). Returns the
// new node's id; 0 and `why` when there are no such nodes.
NodeId makeSubnet(Graph& g, const std::vector<NodeId>& ids, const std::string& name, std::string* why = nullptr);
// Unpacks a subnet (not a saved node: unlock it first) into its parent graph where it was; returns the nodes added.
std::vector<NodeId> explodeSubnet(Graph& g, NodeId id, std::string* why = nullptr);
// Every subnet inside `g` (at any depth) has its kinds ready (parsing the inner graphs makes the kinds a script node or a
// subnet inside needs): call on the model's thread before computing elsewhere.
void prepareInnerKinds(const Graph& g);

// ---- saved subnet nodes ("My Nodes")
// Card 44F: a parameter of a saved node: one input of a node inside (a slider's Value, a Circle's Radius) shown on the saved
// node as an input of its own, after the Subnet Input ports, with a label, group, description, range and default. What
// comes into it (or its default) is set on that inner input before the inside is computed.
struct AssetParam {
    std::string name;         // the saved node's input (unique among its inputs; links and files name it)
    std::string label;        // what the panel shows (empty: the name)
    std::string group;        // the panel's section (empty: none)
    std::string description;  // a line on what it does
    NodeId node = 0;          // the node inside
    std::string port;         // its input
    Type type = Type::Number;
    Data defaults;            // the value it starts from
    bool ranged = false;      // numbers: kept between min and max
    double min = 0, max = 0;
    int decimals = -1;        // shown rounded to this many places (-1: as typed)
    bool operator==(const AssetParam& o) const;
};
struct SubnetAsset {
    std::string name, category, description;
    unsigned colour = 0;  // 0xRRGGBB, 0: the default
    int version = 1;
    std::string graph;    // the inner graph's text
    SubnetPorts ports;
    std::vector<AssetParam> params;    // card 44F: in the panel's order
    std::vector<SubnetAsset> history;  // card 44F: earlier versions kept (oldest first, at most kAssetHistory)
};
constexpr int kAssetHistory = 8;
constexpr const char* kAssetVersionProp = "asset.version";  // card 44F: the version a node of a saved kind was made with
bool isAssetFile(const std::string& text);  // a .dnnode of kind "subnet"
std::string writeAssetFile(const SubnetAsset& a);
bool readAssetFile(const std::string& text, SubnetAsset& a, std::string* why = nullptr);
// The kind a saved subnet makes (its key "user:<pack>/<file name>"); kept, so assetOf finds it.
NodeKind makeAssetKind(const std::string& key, const SubnetAsset& a);
std::optional<SubnetAsset> assetOf(const std::string& key);
bool isAssetKey(const std::string& key);
// The asset a subnet node would save as (its name and the inner graph and ports); the rest left as given.
std::optional<SubnetAsset> assetFromSubnet(const Graph& g, NodeId id, std::string* why = nullptr);
// Writes it into `folder` (the user nodes folder) as <name>.dnnode and registers its kind at once; the key, or empty
// and `why`. A file already there for that name is replaced (its version goes up by one unless given higher).
std::string saveAsset(const std::string& folder, SubnetAsset a, std::string* why = nullptr);
// The node becomes a node of that saved kind (its links kept where the port names are the same).
bool useAsset(Graph& g, NodeId id, const std::string& key);
// A saved node made into a subnet of its own, to edit (prop "asset.from" remembers where it came from).
bool unlockAsset(Graph& g, NodeId id, std::string* why = nullptr);
// After a saved kind changed: every node of that kind (and subnets or saved nodes holding one) computes again, losing
// links of ports the kind no longer has.
void refreshKindUsers(Graph& g, const std::string& key);

// ---- card 44F: parameters and versions of saved nodes
// The inputs inside that can be made parameters: each slider / number / integer / boolean node's value, and every other
// node's input that is not linked and holds a number, integer, yes/no, text, point or vector (set or by default).
std::vector<AssetParam> assetParamCandidates(const Graph& inner);
// Checks and completes parameters against the inside: the node and input are there, names unique (and not a Subnet
// Input's), the type from the input, the default from the value inside when not given, a slider's range when none given.
bool resolveAssetParams(const Graph& inner, const SubnetPorts& ports, std::vector<AssetParam>& params, std::string* why = nullptr);
// A parameter's value kept in its range and of its type.
Data clampParam(const AssetParam& p, Data d);
// The latest version of a saved kind (0: not one). Light: no copy of the asset.
int assetVersion(const std::string& key);
// "user:<pack>/<name>@v<N>": an earlier version kept in the kind's file, registered as a kind of its own (not listed).
std::string assetVersionKey(const std::string& key, int version);
// The saved kind a version key is of ("user:My Nodes/Arch" for "...Arch@v2"), and the version (0 when not a version key).
std::string assetBaseKey(const std::string& key, int* version = nullptr);
// What readGraph gives a node of a saved kind stamped with an older version that the kind's file still holds: that
// version's key, so a graph saved with it opens as it was (its links and values kept); else `kind`.
std::string pinnedAssetKind(const std::string& kind, const std::string& stamp);
// Nodes on an older version than their kind's latest (pinned when opened): what to offer an update for.
struct StaleAsset {
    NodeId id = 0;
    std::string base;  // the saved kind
    int from = 0, to = 0;
};
std::vector<StaleAsset> staleAssetNodes(const Graph& g);
// The node made a node of the latest version (links and values of inputs still there kept). False when not stale.
bool updateAssetNode(Graph& g, NodeId id);
// A saved kind (or one of its versions) described for describe_node: name, version, inputs, parameters by group with
// label, description, range, default; its outputs. Empty when `key` is not a saved subnet kind.
std::string assetDescriptionJson(const std::string& key);

}  // namespace dn::nodes

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 34E (docs/commands/ai_freeform.md): a node graph set up in one request. 33E's node tasks took 20.5 MCP calls on
// average because every add, set and connect was a call of its own; `nodes op=build` gives the whole graph (or the
// changes to one) as data, in the same shape as describe_node's examples, and it is made as one undo step:
//
//   {"nodes": [{"name": "cols", "kind": "slider", "set": {"Min": 1, "Max": 40, "Value": 12}},
//              {"name": "sx", "kind": "list.series", "set": {"Step": 1500}},
//              {"name": "pt", "kind": "point", "watch": true},
//              {"name": "cols", "set": {"Value": 16}},           (no kind: a node already there, by name or id)
//              {"name": "rails", "kind": "model.pick", "refs": {"object_ids": [12, 13]}}],  (card 37A; or {"layer": "Rails"})
//    (card 38A: a subnet or Loop is filled with "inside": a request of the same shape for its own graph, where
//     {"name": "s_in", "kind": "subnet.in", "port": "Sum"} and {"name": "s_out", "kind": "subnet.out", "port": "Sum"}
//     are its ports (a Loop's input and output of one name carry a state), with loop.index and loop.stop)
//    "links": ["cols.Value -> sx.Count", "sx.Series -> pt.X", "sz.Series -> pt.Z [graft]",
//              {"from": "sx", "out": "Series", "to": "pt", "in": "Y", "mods": "graft"}],
//    "disconnect": ["pt.Y"], "remove": ["old"], "clear": false}
//
// Nodes are named: the name is kept on the node (its "name" setting), so later requests (and op=params) find it by
// name instead of by id. Everything is tried on a copy first: a request with any mistake changes nothing and says
// which entry was wrong. Templates (common parametric patterns, data/mcp/node_templates.json) are build requests with
// parameters: each parameter is a slider node of its name.

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "core/nodes/Json.h"
#include "core/nodes/NodeGraph.h"

namespace dn::nodes {

struct BuildOptions {
    // Asked for each new node's kind: empty to allow it, else why not (the window refuses script nodes and file
    // commands here: they need Full permission and the user's yes, through their own ops).
    std::function<std::string(const NodeKind&)> allowKind;
    // Asked for each setting given in "props": empty to allow it, else why not.
    std::function<std::string(const Node&, const std::string& key)> allowProp;
    // Where new nodes start on the canvas (left of the first column); placed in columns by how far down the links they are.
    double x = 0, y = 0;
    // Put before every name of the request ("f1_"): a template loaded twice side by side.
    std::string prefix;
    // Card 37A: a Pick from Model node's "refs": {"object_ids": [ids]} — the objects' UUIDs (the window looks them up in the
    // model), or `why` (an id not in the model). Without it, refs by objects are refused; by name / layer / type works.
    std::function<std::vector<std::string>(const std::vector<long long>& objectIds, std::string& why)> objectRefs;
    // Card 38A: building the inside of a subnet or Loop (a node's "inside"): Subnet Input / Output nodes may be made
    // ({"name": "sum_in", "kind": "subnet.in", "port": "Sum", "type": "Number"}).
    bool inside = false;
};

struct BuildResult {
    bool ok = false;
    std::string error;                            // which entry was wrong and why (nothing was changed)
    std::vector<std::pair<std::string, NodeId>> names;  // every node the request named, with its id
    std::vector<NodeId> added, edited, removed;
    int links = 0;
    std::vector<std::string> notes;  // done as asked but worth knowing (a slider's range widened to take a value ...)
};

// Applies the request to `g`. A request that fails part way leaves `g` part done: try it on a copy first (the window
// does, then applies it again to its graph inside one undo step).
BuildResult buildGraph(Graph& g, const json::Value& request, const BuildOptions& options = {});

// The node a request names: a name given to one (its "name" setting, any case) or its id as a number. 0: none, or the
// name is on several nodes (`why` says which).
NodeId findNamedNode(const Graph& g, const std::string& ref, std::string* why = nullptr);

// Sets the named parameters (slider, number or integer nodes named so; a slider's range widens to take the value),
// as op=params does: {"columns": 16, "max_size": 900}. Fails (nothing changed) when a name is not found.
BuildResult setParams(Graph& g, const json::Value& values);

// ---- templates ----------------------------------------------------------------------------------------------------
struct TemplateParam {
    std::string name, what;
    double value = 0, min = 0, max = 1;
    bool integer = false;
};

struct GraphTemplate {
    std::string name, what;
    std::vector<TemplateParam> params;
    json::Value graph;            // the build request (nodes and links) without the parameters' sliders
    std::vector<std::string> watch;  // "node.Output" whose counts and sizes answers report after a change
    std::string bake;             // the node to bake (its name)
    std::string tryChange;        // an example change ("{\"columns\": 16}") and what it does, for the listing
};

const std::vector<GraphTemplate>& graphTemplates();
const GraphTemplate* findGraphTemplate(const std::string& name);
// The template as a build request: its parameters' sliders (values from `params`, else the defaults) first, then its
// nodes and links, and each watched node marked. Fails when `params` names a parameter it has not.
std::optional<json::Value> templateRequest(const GraphTemplate& t, const json::Value* params, std::string* why);
// One template written out for the listing (op=templates): name, what, parameters with defaults and ranges, the try.
json::Value templateJson(const GraphTemplate& t);
// Card 37A: the templates whose name and description fit plain words ("attractor facade", "components on a surface"),
// best first; none for words that only touch them in passing (find_commands lists them above the commands).
std::vector<const GraphTemplate*> templatesForQuery(const std::string& query);
// One template as a line: how to load it, what it makes, its parameters.
std::string templateLine(const GraphTemplate& t);
// "## Templates" with every template's line (get_guide topic=nodes, and topic=templates).
std::string templatesGuideText();

}  // namespace dn::nodes

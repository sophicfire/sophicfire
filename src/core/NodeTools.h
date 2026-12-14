// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 71F (docs/commands/batch71_blender_unreal.md, "71F 节点图变成一个工具"): a node graph saved as a tool, a command
// of its own made while the program runs.
//
// The idea of using a node group as a tool comes from Blender's public documentation (concepts only: no code, names or
// pictures of it are used). Everything here is our own.
//
// A tool is the graph's text (.dnnodes) with what the command asks for:
//   - each Pick from Model node is a "select objects" prompt (geometry inputs, in reading order on the canvas);
//   - each Number, Integer, Slider and Boolean node, each Value List and each unlinked input that has a list of values
//     (Port::choices) is an option, typed Name=Value as any command's option (numbers, Yes/No toggles, choices).
// Running it: the inputs are put into a copy of the graph, the graph is computed and what NodePlayer would add (the
// nodes marked for baking, else the previewed ends of the graph) is added to the model as one undo step. With Live=Yes
// the results carry construction history (core/History.h) and are computed again whenever an input object changes.
//
// Tools are kept in the asset library (core/Assets.h): an asset of kind "node_tool" in the user's asset folder
// (<settings>/assets/tool-<command>.json), its payload {"tool": {...}} as written by writeTool. They are read back at
// start-up (loadFolder) and registered as commands (createCommand finds them, implementedCommands lists them); a tool
// file can be exported and imported. Plain C++, no Qt; answers in English.

#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/CommandGuides.h"
#include "core/CommandSchema.h"
#include "core/Document.h"
#include "core/nodes/Json.h"
#include "core/nodes/NodeGraph.h"

namespace dn::assets {
struct Asset;
}

namespace dn::nodetools {

constexpr const char* kAssetKind = "node_tool";
constexpr const char* kFileExtension = ".sftool";  // an exported tool: the asset record as JSON
constexpr const char* kLiveOption = "Live";        // every tool's own option: results kept live (history)

// One input of a tool.
struct ToolInput {
    // Card 77J (71F): Text (a Text node's value), Colour (a Colour Swatch: "#rrggbb" or "r,g,b"), Point (a Point node with
    // X, Y, Z unlinked: "x,y,z"); a Graph Mapper is a Choice of its graph type (port "prop:graph.type").
    enum class Kind { Geometry, Number, Integer, Toggle, Choice, Text, Colour, Point };
    Kind kind = Kind::Number;
    nodes::NodeId node = 0;
    // Choice on a node's input (Port::choices): that input's name. Empty: the node's own value (a Number's Value, a
    // Value List's selected item).
    std::string port;
    std::string name;   // the option's name (letters and digits: "Height"), or the geometry input's name
    std::string label;  // what the graph calls it ("Height", "Roof")
    std::string def;    // the default, as typed ("5", "Yes", "Large")
    // Choice: the values typed (spaces as '_'), and what each gives the graph (a Value List: the item's index; a port: the
    // value text).
    std::vector<std::string> choices, values;
    double min = -std::numeric_limits<double>::infinity(), max = std::numeric_limits<double>::infinity();
    bool isOption() const { return kind != Kind::Geometry; }
};
const char* kindWord(ToolInput::Kind k);  // "geometry", "number", "integer", "toggle", "choice", "text", "colour", "point"

struct NodeTool {
    std::string command;               // the command's name ("StackedBoxes"): letters, digits and _, starting with a letter
    std::string name, nameZh;          // shown names (English, Chinese)
    std::string description, descriptionZh;
    std::string icon = "generated";    // "generated" (drawn from its name), or a built-in icon's id (assets/icons/<id>.svg)
    std::string menu;                  // the menu it is listed in (a registry menu id: "menu.tools"), empty: none
    bool toolbar = true;               // on the Node Tools toolbar
    bool live = false;                 // results kept live by default (Live=Yes)
    std::string author;
    std::string graph;                 // the .dnnodes text
    std::vector<ToolInput> inputs;     // geometry inputs first, then options, each in reading order
    std::vector<const ToolInput*> geometryInputs() const;
    std::vector<const ToolInput*> options() const;
    const ToolInput* option(const std::string& name) const;  // by name, case-insensitive
};

// ---- making a tool
// Everything in the graph that can be an input (see the top of this file), with names made unique; geometry first.
std::vector<ToolInput> candidateInputs(const nodes::Graph& graph);
// Why `name` cannot be a tool's command name (empty: it can). A name taken by a built-in command, a window command
// (`taken`, may be empty) or another tool (unless `replacing` names it) is refused.
std::string checkCommandName(const std::string& name, const std::function<bool(const std::string&)>& taken = {},
                             const std::string& replacing = {});
// A tool of `graphText`: the inputs chosen by their nodes (empty: every candidate). Nothing and `why` when the graph is
// not readable, has nothing to add, or the name is not a command name.
struct MakeRequest {
    std::string graph, command, name, nameZh, description, descriptionZh, icon = "generated", menu, author;
    bool toolbar = true, live = false;
    std::vector<nodes::NodeId> inputs;  // the nodes chosen as inputs (empty: all candidates)
    std::map<nodes::NodeId, std::string> names;  // own names for some inputs (option names)
};
std::optional<NodeTool> makeTool(const MakeRequest& r, std::string* why = nullptr,
                                 const std::function<bool(const std::string&)>& taken = {});

// ---- the record
json::Value toolJson(const NodeTool& t);
bool readTool(const json::Value& v, NodeTool& out, std::string* why = nullptr);
// As an asset of the library (kind node_tool, id "tool-<command in lower case>").
assets::Asset toolAsset(const NodeTool& t);
std::optional<NodeTool> toolOfAsset(const assets::Asset& a, std::string* why = nullptr);

// ---- the tools known now (commands)
// Adds (or replaces) a tool as a command; false and `why` when its name is not free.
bool registerTool(const NodeTool& t, std::string* why = nullptr, const std::function<bool(const std::string&)>& taken = {});
bool unregisterTool(const std::string& command);
const NodeTool* findTool(const std::string& command);  // case-insensitive; null when none
std::vector<NodeTool> tools();                           // in the order registered
// Told after tools were added, replaced or removed (the window's menus and toolbar).
void setToolsChanged(std::function<void()> f);
// Names the window has as its own commands (not made by createCommand: AssetLibrary, panels ...); used when a call gives
// no `taken` of its own.
void setNameTaken(std::function<bool(const std::string&)> f);

// ---- kept in the user's settings folder (the asset library's user folder)
void setFolder(const std::string& folder);
const std::string& folder();
// Writes the tool's asset file into folder() and registers it (one that has the same command is replaced).
bool saveTool(const NodeTool& t, std::string* why = nullptr, const std::function<bool(const std::string&)>& taken = {});
// Reads every node_tool asset of folder() and registers it; how many. Problems (a file not read, a name taken) in `why`.
int loadFolder(std::vector<std::string>* problems = nullptr, const std::function<bool(const std::string&)>& taken = {});
// Removes the tool's file from folder() and the command.
bool deleteTool(const std::string& command, std::string* why = nullptr);
// The tool as a file to give someone (the asset record, .sftool), and read back (saved into folder() and registered).
// Card 75B: a tool with Python script nodes is asked about first (allowScripts with "import"); a no leaves it out
// (nothing written) and `why` says so. Asked nothing (no ScriptTrust::ask), it is imported but not allowed: it asks
// again before it runs.
bool exportTool(const std::string& command, const std::string& path, std::string* why = nullptr);
std::optional<NodeTool> importTool(const std::string& path, std::string* why = nullptr, const std::function<bool(const std::string&)>& taken = {});

// ---- Python script nodes (card 75B, docs/commands/batch75_leftover_fixes.md, L67)
// A tool whose graph has Python script nodes (inside subnets too) runs that Python with the person's rights each time it
// computes. Such a tool runs only once the person said yes to that exact code: a tool made here from the node editor is
// trusted as it is saved (trustScripts); one imported from a file (ImportNodeTool, an asset pack, a file put in the
// folder) or saved from graph text an AI client gave is asked about at import and, if not yet allowed, at its first run.
// The yes is kept for the code's SHA-256 (scriptDigest), so a changed script is asked about again; the window keeps it
// in its settings (setScriptTrust), never in the tool's own file.
std::vector<std::string> pythonScripts(const NodeTool& t);  // "Bricks (node 7): Python, 41 lines: import math" per node
bool hasPython(const NodeTool& t);
std::string scriptDigest(const NodeTool& t);  // SHA-256 (hex) of the tool's Python code; empty when it has none
struct ScriptTrust {
    std::function<bool(const std::string& digest)> known;          // a yes kept from before
    std::function<void(const std::string& digest)> remember;       // keep a yes
    // Ask the person (when = "import" or "run"); false: no, or nobody to ask. Null: nobody is asked (a no).
    std::function<bool(const NodeTool& t, const std::vector<std::string>& scripts, const std::string& when)> ask;
};
void setScriptTrust(ScriptTrust trust);
// True when the tool has no Python, or its code was allowed (this session or kept). Never asks.
bool scriptsAllowed(const NodeTool& t);
// Marks the tool's code as allowed (kept through ScriptTrust::remember too).
void trustScripts(const NodeTool& t);
// scriptsAllowed, else asks (ScriptTrust::ask) and keeps a yes; false and `why` when it may not run.
bool allowScripts(const NodeTool& t, const std::string& when, std::string* why = nullptr);

// ---- running
// The values of a run: option name -> value as typed (canonical: "5", "Yes", "Large"); missing ones take the default.
using Values = std::map<std::string, std::string>;
// Card 77J (71F): the values of a tool's last run (this session), which its next run starts from; forget() drops them.
const Values* lastValues(const std::string& command);
void rememberValues(const std::string& command, const Values& v);
void forgetValues(const std::string& command = {});
// Checks a typed value for an option; the canonical text, or nothing and `why`.
std::optional<std::string> readValue(const ToolInput& in, const std::string& typed, std::string* why = nullptr);
struct RunResult {
    bool ok = false;
    std::string why;
    std::vector<std::shared_ptr<const ON_Geometry>> geometry;  // to add, in order (the slots of live results)
    std::vector<std::string> notes;                            // node errors, Context Print lines
    std::shared_ptr<nodes::Graph> graph;                       // the computed copy (model definitions live in it)
    std::vector<nodes::NodeId> outputs;                        // the nodes whose results are added
    // Card 77J (71F): per geometry, which output it is (outputKey: the output node's name, else its id, and the item's
    // place among that node's results), so live results are matched to their objects by output, not by order.
    std::vector<double> keys;
};
double outputKey(const nodes::Graph& g, nodes::NodeId node, size_t item);
// Card 75B: a tool with Python not allowed yet (scriptsAllowed) is not computed: ok false and `why` says so.
// The graph computed with these inputs: `picks` are the objects (lasting ids as text, "{...}") for each geometry input in
// order, `values` the options. `model` is what Pick from Model reads.
RunResult compute(const NodeTool& t, const Document& model, const std::vector<std::vector<std::string>>& picks, const Values& values);
// Adds a computed run's results to `doc` (model definitions, then objects with their attributes); the new objects.
std::vector<ObjectId> addResults(Document& doc, const RunResult& r, int* definitions = nullptr);

// ---- for AI clients and the help
// The tool's structure in describe_command's form (steps, options with kinds, values and defaults).
CommandSchema schemaOf(const NodeTool& t);
// A guide for it (what it does, an example line, its options).
CommandGuide guideOf(const NodeTool& t);
// "StackedBoxes Height=5 Flip=No Size=Small" (the example line), and one line per input.
// Card 77K: a tool's options start from its last finished run's values (this session); forgotten here (tests).
void forgetLastValues();
std::string exampleLine(const NodeTool& t);
std::string describe(const NodeTool& t);

}  // namespace dn::nodetools

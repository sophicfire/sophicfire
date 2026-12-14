// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 22, node player card (docs/commands/nodes.md, 第二步): the Python script node, and node kinds kept as files.
//
// A script node runs a few lines of Python with the computer's own python3 (the one the Script Editor uses, batch 20;
// no Python is built into DNURBS). Its inputs and outputs are the person's: names (Python names), types and whether an
// input takes its whole list. Each input comes in as a Python variable (numbers, text, True/False, points and vectors as
// Point / Vector, tuples with .x .y .z, planes as Plane, geometry as an object to pass on); after the code has run each
// output is read back by name (a list gives several values, a tuple of 2 or 3 numbers is a point). What the code
// prints comes out of the Log output; an exception is the node's error, with its line.
//
// The ports are kept on the node (Node::props "script.inputs", "script.outputs"), the code in "script.code"; a node
// whose ports differ from the starting ones gets a kind of its own ("script:<hash of the ports>") made from them, so a
// file or an undo brings it back (registerKindMaker).
//
// A script node can be saved as a node kind: one file per kind ("dnurbs-node-kind", .dnnode) in the user nodes folder.
// Each folder there is a node pack (the files directly in it are the pack "My Nodes"); packs are read at start and can
// be turned off. Their kinds have keys "user:<pack>/<file name>" and the category "User".

#include <cstdint>
#include <functional>
#include <memory>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "core/nodes/NodeKinds.h"

namespace dn::nodes {

// ---- Python
// The python3 used (set by the window from its setting scripting/python; else looked for in the usual places).
void setPythonExecutable(const std::string& path);
std::string pythonExecutable();

struct ScriptPort {
    std::string name;
    Type type = Type::Any;
    bool list = false;  // an input that takes its whole list as a Python list (not one item per run)
    bool operator==(const ScriptPort&) const = default;
};

struct ScriptSpec {
    std::vector<ScriptPort> inputs, outputs;
    std::string code;
    bool js = false;  // card 38A: JavaScript (a "script.js" node), not Python
    // A saved kind's: its name and a line on what it does.
    std::string name, description;
};

constexpr const char* kScriptKind = "script";
// ---- card 38A: the JavaScript script node ("script.js", "script.js:<hash>"). Its code runs in DNURBS's own sandboxed
// JavaScript engine (37F's run_code engine and its `dn` library), on a model of its own made for the run: each geometry
// input is an object there and comes in as {id, kind} that dn takes (dn.surfaceAt, dn.closestPoint, dn.isocurve ...);
// numbers, text and switches as they are, points and vectors as [x, y, z], planes as {origin, x, y, z}, a whole-list
// input as a list, an empty input as null. The outputs are declared already: the code assigns them (a number, a point
// [x, y, z], text, a dn result or {id} for geometry, or a list of these). It needs no Python, reads and writes no
// files, and is not asked about: it is a modeling tool like any node.
constexpr const char* kJsScriptKind = "script.js";
bool isJsScriptNode(const Node& node);
// Python only (the nodes that need Full permission and the user's yes).
bool isPythonScriptNode(const Node& node);
// The starting JavaScript node: inputs x and y, output a, "if (x !== null && y !== null) a = x + y;".
ScriptSpec defaultJsScript();
constexpr const char* kScriptLog = "Log";  // the script node's last output: what the code printed

// The ports as kept on a node: "x:Number;y:Any:list" (name, type, then "list" for a whole-list input).
std::string writePorts(const std::vector<ScriptPort>& ports);
std::vector<ScriptPort> readPorts(const std::string& text);
// A Python name (letters, digits, _; not starting with a digit; not a Python keyword), and not "Log".
bool validPortName(const std::string& name, std::string* why = nullptr);
// A type from its English word ("Number" ...); Any when unknown.
Type typeFromName(const std::string& name);

// The starting script node: inputs x and y, output a, code "a = x + y" once both have something (an empty input is None).
ScriptSpec defaultScript();
// A script node's spec from its settings (the starting one's where unset).
ScriptSpec scriptSpecOf(const Node& node);
// The kind key for these ports: "script" for the starting ports, else "script:<hash>".
std::string scriptKindKey(const ScriptSpec& spec);
// Changes a script node's ports and code as one change: checks the names (false and `why` when one is not a Python name
// or two are the same), registers the kind for the ports, and keeps the links of ports still there.
bool setScriptSpec(Graph& graph, NodeId id, const ScriptSpec& spec, std::string* why = nullptr);
bool isScriptNode(const Node& node);  // Python or JavaScript

// What one run of Python gave.
struct ScriptResult {
    bool ok = false;
    std::string error;  // why not ("line 3: NameError: ..."), or that python3 could not be run
    std::string log;    // what the code printed
    std::map<std::string, Data> outputs;
    std::vector<std::string> warnings;  // values that could not be read back
};
// Runs `code` with the inputs as Python variables (a whole-list input as a list) and reads `outputs` back. Stops after
// `timeoutSeconds`, or when `progress` says so. Card 39D: the code reads geometry inputs with `dn` (dn.surface_at,
// dn.closest_point ...: core/GeometryEval, as the JavaScript node's dn), each call answered while it runs.
ScriptResult runPython(const std::string& code, const std::vector<std::pair<ScriptPort, Data>>& inputs,
                       const std::vector<ScriptPort>& outputs, const std::function<bool(const std::string&, double)>& progress = {},
                       double timeoutSeconds = 20);
// Results are kept for the same code and inputs (geometry by identity), so computing again costs nothing; cleared here.
void clearScriptCache();

// ---- card 40A (docs/commands/batch40_plan.md): Python workers that stay, and run_code's dn in Python.
// Runs `fn` on the model's thread (the window's, when a node is computed on another thread); null: runs it right here.
using OnMain = std::function<void(const std::function<void()>&)>;
// The code once per item (each a list of inputs as runPython takes them), all in one request to a python3 worker that
// stays between runs (a few are kept, one per run at a time; one that ran too long, was stopped or broke is killed and
// a new one started). Each item runs in fresh variables in a child the worker forks for the request, so nothing the code
// does stays for the next run. `timeoutSeconds` is each item's; the progress is the items done. dn's making functions
// (dn.circle, dn.loft, dn.move ...: run_code's dn, DnSession) run on a model of the run's own through `onMain`.
std::vector<ScriptResult> runPythonBatch(const std::string& code, const std::vector<std::vector<std::pair<ScriptPort, Data>>>& items,
                                         const std::vector<ScriptPort>& outputs,
                                         const std::function<bool(const std::string&, double)>& progress = {}, const OnMain& onMain = {},
                                         double timeoutSeconds = 20);
#define DNURBS_PYTHON_WORKERS 1
// The idle workers end (and are waited for). DNURBS does this at its end too.
void shutdownPythonWorkers();
struct PythonWorkerCounts {
    int started = 0;  // workers started since DNURBS began
    int idle = 0;
    std::vector<int> pids;  // the idle ones'
};
PythonWorkerCounts pythonWorkerCounts();

// run_code's dn for the Python node: a model of its own and the JavaScript engine with dn loaded, for one run of a node
// (src/code makes it: setDnSessionMaker). Made, called and ended on the model's thread (OnMain).
class DnSession {
public:
    virtual ~DnSession() = default;
    // dn.<path>(...) once for each list of arguments in `calls` (JSON text: a list of lists; geometry as {"id", "kind"});
    // the answers as JSON text (a list, one per call), or false and `error`.
    virtual bool call(const std::string& path, const std::string& calls, std::string& answers, std::string& error) = 0;
    // Puts geometry into the session's model: its id (0 when it could not).
    virtual std::uint64_t add(const Value::Geometry& geometry) = 0;
    // An object's geometry as it is now (null when there is none).
    virtual Value::Geometry geometry(std::uint64_t id) const = 0;
};
using DnSessionMaker = std::function<std::unique_ptr<DnSession>(double seconds)>;
void setDnSessionMaker(DnSessionMaker make);
// Card 38A: The JavaScript engine lives outside the core (src/code): it hands itself in here. Without it a JavaScript node fails
// saying so.
using JsRunner = std::function<ScriptResult(const std::string& code, const std::vector<std::pair<ScriptPort, Data>>& inputs,
                                             const std::vector<ScriptPort>& outputs, double timeoutSeconds)>;
void setJavaScriptRunner(JsRunner run);
bool javaScriptAvailable();
// Card 40A: every item of a node in one go (one model for all of them, each item's objects taken out after it).
using JsBatchRunner = std::function<std::vector<ScriptResult>(const std::string& code,
                                                              const std::vector<std::vector<std::pair<ScriptPort, Data>>>& items,
                                                              const std::vector<ScriptPort>& outputs, double timeoutSeconds)>;
void setJavaScriptBatchRunner(JsBatchRunner run);

// ---- node kinds as files and node packs
constexpr const char* kKindFileFormat = "dnurbs-node-kind";
constexpr const char* kKindFileExtension = ".dnnode";
constexpr const char* kMyNodesPack = "My Nodes";
// Card 41A: spec.js kinds are written with "language": "javascript" (version 2) and run in the JavaScript engine.
std::string writeKindFile(const ScriptSpec& spec);
// A name the JavaScript engine or the script's wrapper uses (a JavaScript port may not be called so).
bool isJavaScriptWord(const std::string& name);
bool readKindFile(const std::string& text, ScriptSpec& spec, std::string* why = nullptr);
// The kind a saved script makes (its key given), whose run is the saved code.
NodeKind makeUserKind(const std::string& key, const ScriptSpec& spec);
// A file name made from a node's name ("Add Numbers" -> "Add_Numbers.dnnode").
std::string kindFileName(const std::string& name);
// Saves the spec as a kind in `folder` (made when missing); the file's path, or empty and `why`.
std::string saveKindFile(const std::string& folder, const ScriptSpec& spec, std::string* why = nullptr);

struct NodePack {
    std::string name;    // "My Nodes", or the folder's name
    std::string folder;  // its folder
    bool enabled = true;
    std::vector<std::string> kinds;     // the keys of its kinds, read or not (when turned off)
    std::vector<std::string> problems;  // files that could not be read, and why
};
// Reads the user nodes folder: every pack, registering the kinds of the enabled ones (a pack turned off since is still
// listed; its kinds stay out of the library and fail when run). Read again, it brings in new files.
std::vector<NodePack> loadNodePacks(const std::string& folder, const std::set<std::string>& disabled);
// The packs as last loaded; whether a kind belongs to a pack that is off (the library leaves it out).
const std::vector<NodePack>& nodePacks();
bool kindHidden(const std::string& key);
// Batch 23, plugins card (docs/commands/plugins.md): node packs plugins bring (their name "Plugin: <name>", folder, and
// whether the plugin is on), read with the user's packs by every loadNodePacks after this.
struct PluginNodePack {
    std::string name, folder;
    bool enabled = true;
};
void setPluginNodePacks(std::vector<PluginNodePack> packs);
// A saved kind's description (empty for other kinds).
std::string userKindDescription(const std::string& key);
// Kinds the library lists only through their starting kind (a script node's own "script:<hash>").
bool kindPrivate(const std::string& key);

}  // namespace dn::nodes

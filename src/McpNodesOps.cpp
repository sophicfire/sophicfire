// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card NODEAI (docs/commands/nodes_for_ai.md): the slim `nodes` tool and one op described (see McpNodesOps.h).
#include "McpNodesOps.h"

#include <QJsonDocument>
#include <QStringList>

#include <string>
#include <vector>

#include "core/nodes/NodeAi.h"

namespace dnmcp::nodesops {

namespace {

struct OpLine {
    const char* op;
    const char* args;     // its arguments, space-separated (the full tool's names)
    const char* what;     // what it does
    const char* example;  // a call's arguments as JSON
};

// Every op the bridge offers, one line each; the argument descriptions come from the full tool.
const std::vector<OpLine>& opLines()
{
    static const std::vector<OpLine> lines = {
        // The common ones (the slim tool's description names them too).
        {"state", "wait_s ids full", "The graph: a node a line (id, kind, inputs with values or links, outputs with counts and first values, errors), "
                                     "groups, loops. A graph of more than 60 nodes: its nodes with an error or warnings, its starts and its ends, the "
                                     "others counted by kind with their ids; ids=[...] lists the nodes you name, full=true every node. Read Only.", R"({"op": "state"})"},
        {"build", "nodes links disconnect remove clear frames subnets prefix bake replace wait_s",
         "A whole graph, or changes to one, in one call and one undo step; tried on a copy first, so a mistake changes nothing and names "
         "the entry. nodes=[{name, kind, set: {Port: value}, props, preview, mods, watch, x, y}] (leave out kind to change a node there, "
         "by name); links=[\"a.Out -> b.In [graft]\"]. Answers the names and ids, the nodes made or changed, and 'changes' (the watched "
         "results before -> after).",
         R"({"op": "build", "nodes": [{"name": "n", "kind": "slider", "set": {"Min": 1, "Max": 20, "Value": 6}}, {"name": "c", "kind": "crv.circle"}], "links": ["n.Value -> c.Radius"]})"},
        {"add", "kind name x y", "Adds one node of a kind (nodes_kinds finds keys); name= names it so later calls can use the name. Answers its id "
                                 "and its ports.", R"({"op": "add", "kind": "crv.divide.length", "name": "div"})"},
        {"set", "id port value wait_s",
         "An input's own value (used when no link feeds it; a linked input keeps the value and warns that the link wins). value as typed: "
         "a number, text, '1,2,3', Yes/No; several with ';' or a JSON list. port may be left out when the node has one input. Answers the "
         "nodes it touched.", R"({"op": "set", "id": "div", "port": "Length", "value": 2.5})"},
        {"connect", "from out to in add mods wait_s",
         "An output into an input (names in any case; out or in may be left out when the node has one). Replaces the input's links "
         "(the answer's replaced says which) unless add=true; mods=graft|flatten sets the input's modifiers in the same step. Warns when "
         "the types do not convert.", R"({"op": "connect", "from": "crv", "out": "Curve", "to": "div", "in": "Curve"})"},
        {"disconnect", "to in from out", "Takes the links into an input off (from= [out=]: only that one).", R"({"op": "disconnect", "to": "div", "in": "Curve"})"},
        {"remove", "id ids", "Takes nodes out (with their links), one undo step.", R"({"op": "remove", "ids": ["div", 7]})"},
        {"problems", "", "Every node that fails or warns (inside subnets too), upstream first, with its reasons and the nodes feeding it. "
                         "Read Only.", R"({"op": "problems"})"},
        {"find", "query limit", "Nodes by name (English or Chinese), kind, id or an input's value, inside subnets too. Read Only.",
         R"({"op": "find", "query": "Brick"})"},
        {"data", "id port side offset count attributes domain in_group item",
         "All of an output (or what an input receives, side=in), page by page (at most 500 items; next_offset). Read Only.",
         R"({"op": "data", "id": "div", "port": "Points", "count": 50})"},
        {"bake", "ids id out replace offset at layer color", "The previewed geometry, or these nodes' (ids=[...], or id= for one: only that node's "
                                                         "output, not the nodes before it), becomes model objects (one undo step); "
                                                         "out=NAME bakes only that output; the answer gives the new ids and the count per output.",
         R"({"op": "bake", "ids": ["div"], "out": "Points"})"},
        {"undo", "", "Undoes the graph's last change (its own undo, not the model's).", R"({"op": "undo"})"},
        {"redo", "", "Redoes it.", R"({"op": "redo"})"},
        // The others.
        {"open", "", "Shows the node editor and answers the graph (as state).", R"({"op": "open"})"},
        {"kinds", "filter query", "Kinds by words; nodes_kinds is better (ports and guides). Read Only.", R"({"op": "kinds", "filter": "divide"})"},
        {"move", "id x y", "Moves a node on the canvas.", R"({"op": "move", "id": "div", "x": 400, "y": 120})"},
        {"preview", "id ids on mode", "Shows a node's result in the viewports or not (ids: several in one step); mode=selected draws only the "
                                      "selected nodes', mode=all every node's own preview again.", R"({"op": "preview", "ids": ["div"], "on": false})"},
        {"freeze", "id ids on", "A frozen node keeps its result and is not computed again when what feeds it changes; on=false computes it "
                                "again.", R"({"op": "freeze", "ids": ["slow"], "on": true})"},
        {"select", "ids", "Selects nodes in the editor.", R"({"op": "select", "ids": ["div"]})"},
        {"group", "ids name", "Groups nodes under a name.", R"({"op": "group", "ids": ["a", "b"], "name": "Grid"})"},
        {"prop", "id key value", "A node's setting (an unknown key is refused); key=wire.<input> value=faint|hidden|normal draws that wire so.",
         R"({"op": "prop", "id": "pts", "key": "wire.Points", "value": "faint"})"},
        {"modifier", "id side port mods", "A port's tree modifiers (graft, flatten, simplify, reverse, applied in order; empty: none). Set "
                                          "them before connecting, or give mods= on connect.", R"({"op": "modifier", "id": "pts", "side": "in", "port": "Z", "mods": "graft"})"},
        {"pick", "id object_ids mode", "A Pick from Model node takes the objects selected in the model (or object_ids).", R"({"op": "pick", "id": "rails"})"},
        {"reference", "id name object_ids object_name layer type mode",
         "Makes (or changes) a Pick from Model node from model objects in one step: object_ids, or object_name / layer / type patterns "
         "(also objects added later).", R"({"op": "reference", "object_ids": [12, 13], "name": "rails"})"},
        {"pickpoints", "id indices near_points on_points region mode clear list",
         "A Pick Points node's picks on its Geometry input (indices, near_points, on_points, region rules); no arguments reads them back.",
         R"({"op": "pickpoints", "id": "anchors", "region": {"mode": "BelowZ", "z": 0.1}})"},
        {"templates", "", "The ready graph templates with their parameters. Read Only.", R"({"op": "templates"})"},
        {"template", "name params clear bake replace prefix", "Loads a template (its parameters become sliders of those names).",
         R"({"op": "template", "name": "twisting_tower", "params": {"floors": 20}})"},
        {"params", "values bake replace", "Sets named sliders (a value outside a slider's range widens it) and says what the results did.",
         R"({"op": "params", "values": {"floors": 30}})"},
        {"subnet", "ids name block", "Packs nodes into a subnet (block=loop|foreach|branch for those).", R"({"op": "subnet", "ids": ["a", "b"], "name": "Panel"})"},
        {"explode", "id", "Unpacks a subnet.", R"({"op": "explode", "id": "Panel"})"},
        {"enter", "id", "Goes inside a subnet (later ops work there).", R"({"op": "enter", "id": "Panel"})"},
        {"exit", "levels", "Goes up out of a subnet.", R"({"op": "exit"})"},
        {"rename", "id name", "Gives a node the title it shows on the canvas (any node: a slider called \"Rib count\" reads so, not \"Slider\"; name=\"\" gives "
         "the kind's title back); renames a subnet (or its port). The node's id and its handle name stay as they were.", R"({"op": "rename", "id": "Panel", "name": "Facade Panel"})"},
        {"watch", "id port side on", "Pins a bubble with a port's value on the canvas, so the user sees where you look (at most 12).",
         R"({"op": "watch", "id": "div", "port": "Points"})"},
        {"handles", "id", "The handles the user drags in the viewports and the op=set each one maps to. Read Only.", R"({"op": "handles", "id": "box"})"},
        {"explain", "ids selected subnet", "The graph described for explaining it: summary, inputs, flow, outputs, frames, problems, slowest. "
                                           "Read Only.", R"({"op": "explain"})"},
        {"comment", "ids title text colour group delete_frame", "A comment frame around nodes (group=N changes one).",
         R"({"op": "comment", "ids": ["a", "b"], "title": "Grid", "text": "the columns"})"},
        {"tip", "to in", "A port's hover text. Read Only.", R"({"op": "tip", "to": "div", "in": "Length"})"},
        {"bypass", "ids on", "Bypassed nodes pass their first matching input on instead of running.", R"({"op": "bypass", "ids": ["slow"]})"},
        {"collapse", "ids on", "Collapsed nodes are drawn as their title bars only (on=false opens them again); build takes \"collapsed\": true on a node.",
         R"({"op": "collapse", "ids": ["slow"]})"},
        {"align", "mode ids", "Lines nodes up: left, right, top, bottom, hspread, vspread or tidy.", R"({"op": "align", "mode": "tidy"})"},
        {"duplicate", "ids", "Copies nodes beside them.", R"({"op": "duplicate", "ids": ["div"]})"},
        {"copy", "ids", "Gives the nodes as text (never the system clipboard).", R"({"op": "copy", "ids": ["div"]})"},
        {"paste", "text x y", "Adds the nodes op=copy gave.", R"({"op": "paste", "text": "<from copy>"})"},
        {"examples", "", "The built-in example graphs. Read Only.", R"({"op": "examples"})"},
        {"example", "name", "Opens one example graph and explains it.", R"({"op": "example", "name": "grid"})"},
        {"savekind", "name description language code inputs outputs id", "Saves a script as a node kind in My Nodes.",
         R"({"op": "savekind", "name": "Offset Rows", "language": "javascript", "code": "...", "inputs": "P:Point:list", "outputs": "Q"})"},
        {"asset", "id name expose", "Saves a subnet as a My Node with parameters.", R"({"op": "asset", "id": "Panel", "name": "Panel"})"},
        {"assetparams", "id", "What a subnet can show as parameters. Read Only.", R"({"op": "assetparams", "id": "Panel"})"},
        {"assetupdate", "id", "Makes a saved node its kind's latest version.", R"({"op": "assetupdate", "id": 12})"},
        {"reroute", "to in from points", "Dots along a wire at canvas places.", R"({"op": "reroute", "to": "div", "in": "Curve", "points": [[300, 80]]})"},
        {"dissolve", "ids", "Takes reroute dots away (the wire kept).", R"({"op": "dissolve", "ids": [21]})"},
        {"wedge", "action id params metrics show context mode sample seed cap variant best sort limit format variants group",
         "Tries many variants of the graph and compares them: action=define|state|run|results|apply|options|export|window|clear|stop.",
         R"({"op": "wedge", "action": "define", "params": [{"id": "n", "values": "4..12:2"}], "metrics": [{"id": "area", "out": "Area", "summary": "sum", "goal": "max"}]})"},
        {"save_tool", "command name name_zh description description_zh icon menu toolbar live inputs names",
         "Saves the graph as a command of its own in the user's asset library (its inputs become options).",
         R"({"op": "save_tool", "command": "Louvres", "menu": "Tools"})"},
        {"loop_round", "id round wait_s", "Shows one round of a canvas loop: the nodes inside it keep round r's values (0: the first) to read with op=data; "
                                          "the loop's own results do not change.", R"({"op": "loop_round", "id": "end", "round": 3})"},
        {"loop_storyboard", "id stream limit replace", "Draws a loop's kept rounds into the storyboard's frames.", R"({"op": "loop_storyboard", "id": "end"})"},
        {"ui", "action tool target entry layout fields parent index title value",
         "The graph's own window (controls bound to nodes, results): action=get|auto|set|add|remove|move|edit|clear|open|value|click|pick.",
         R"({"op": "ui", "action": "auto"})"},
        {"physics", "id action steps seconds near particle target keep index",
         "A Live Solver node: action=play|pause|reset|status|step|grab|release; answers residuals per goal.",
         R"({"op": "physics", "id": "solver", "action": "step", "steps": 200})"},
        {"image", "path format scale width scope ids margin inline max_width",
         "A picture of the graph to look at after building or changing it: drawn in full detail whatever the editor's zoom (every port's "
         "name and value, slider values, panel text, frame titles and notes, each wire's input end marked with an arrow), on white. PNG "
         "comes back as an image too; svg keeps text as text; pdf. No path: a temporary file (Read Only); a path elsewhere needs Full "
         "and the user's yes. Answers the path and the size.",
         R"({"op": "image", "scale": 2})"},
        {"progress", "", "How far a long compute is (does not wait). Read Only.", R"({"op": "progress"})"},
        {"cancel", "", "Stops a long compute.", R"({"op": "cancel"})"},
        {"stop", "", "Stops the editor's computing.", R"({"op": "stop"})"},
        {"limits", "runs objects memory_mb seconds", "Reads or sets the limits a node stops at (results, objects, memory, seconds).",
         R"({"op": "limits", "runs": 200000})"},
        {"profile", "top", "The latest pass's slowest nodes (ms, share, items). Read Only.", R"({"op": "profile", "top": 10})"},
        {"close", "", "Closes the node editor.", R"({"op": "close"})"},
        {"save", "path", "Saves the graph as a .dnnodes file (Full; the user is asked).", R"({"op": "save", "path": "/Users/me/graphs/wall.dnnodes"})"},
        {"load", "path", "Opens a .dnnodes file (Full; asked only when it has script or file-command nodes).", R"({"op": "load", "path": "/Users/me/graphs/wall.dnnodes"})"},
        {"script", "id code inputs outputs", "A Script node's code and ports (Python: Full, asked; script.js: Modeling).",
         R"({"op": "script", "id": "js", "code": "Q = P.map(p => [p[0], p[1], 2]);", "inputs": "P:Point:list", "outputs": "Q"})"},
    };
    return lines;
}

QJsonObject propNamed(const QJsonObject& props, const QString& name) { return props.value(name).toObject(); }

}  // namespace

QStringList describedNodesOps()
{
    QStringList ops;
    for (const OpLine& l : opLines()) ops << QString::fromLatin1(l.op);
    return ops;
}

QJsonObject slimNodesTool(const QJsonObject& full)
{
    QJsonObject t = full;
    const QJsonObject schema = full.value(QStringLiteral("inputSchema")).toObject();
    const QJsonObject props = schema.value(QStringLiteral("properties")).toObject();
    t["description"] = QStringLiteral(
        "Sophicfire's node editor: parametric graphs whose nodes compute geometry from numbers and other geometry; change a number and "
        "everything after it follows. A node is taken by its id, by the name given with build or add name=, or by its kind's name when one "
        "node has it; ports in any case. Common ops: build nodes=[{name, kind, set}] links=[\"a.Out -> b.In\"] (a graph or changes to one, "
        "one call, one undo step); add kind [name] [x y]; set id port value; connect from out to in [add] [mods] (out / in may be left out "
        "when the node has one); disconnect to in; remove id|ids; state (every node); problems (failing or warning nodes, upstream first); "
        "find query; data id port (all of an output, by pages); bake [ids] [out]; undo, redo. An edit answers only the nodes it touched "
        "(computed again, an error come or gone), with warnings (a set on a linked input, types that do not convert, the link a connect "
        "replaced); full=true lists every node. More than 40 touched (a value at the head of a long chain): the changed nodes, the first "
        "with an error or warning and the ends are listed, the rest counted with their ids (computed_again). A node line: id, kind, "
        "inputs 'Name:Type = value' or 'Name:Type <- 3.Points', outputs "
        "'Name:Type xN: first values', error, warnings. Other ops (preview, freeze, prop, modifier, reference, template, params, subnet, "
        "explain, comment, image, wedge, ui, physics, save_tool, pickpoints, limits, profile, save, load, script ...): describe_tool name=nodes "
        "op=NAME gives one op's arguments and an example; get_guide topic=nodes the method; nodes_kinds finds kinds; describe_node KIND "
        "shows one in an example. Modeling permission (reading ops: Read Only).");
    // The arguments of the common ops, the rest offered through describe_tool (still taken: the full schema is what
    // arguments are checked against).
    const QStringList keep = {"op", "id", "ids", "kind", "name", "x", "y", "port", "value", "from", "out", "to", "in", "add", "mods",
                              "full", "nodes", "links", "query", "wait_s"};
    const QHash<QString, QString> shorter = {
        {"op", "state, build, add, set, connect, disconnect, remove, problems, find, data, bake, undo, redo; the others: describe_tool name=nodes op=NAME."},
        {"id", "The node: its id, or a name (build's or add's name=, or its kind's when one node has it)."},
        {"ids", "Several nodes, by id or name."},
        {"kind", "add: the kind's key ('crv.divide.length'; nodes_kinds finds them)."},
        {"name", "add, build entries: a name for the node, used in later calls instead of its id."},
        {"x", "add, move: place on the canvas."},
        {"y", "add, move: place on the canvas."},
        {"port", "set, data, modifier: the port's name (any case)."},
        {"value", "set: as typed: a number, text, '1,2,3', Yes/No; several with ';' or a JSON list."},
        {"from", "connect: the node the link comes from (id or name)."},
        {"out", "connect: its output (left out: its only one); bake: the one output to bake."},
        {"to", "connect, disconnect: the node the link goes into (id or name)."},
        {"in", "connect, disconnect: its input (left out on connect: its only one)."},
        {"add", "connect: keep the input's links and add this one after them."},
        {"mods", "connect: the input's modifiers in the same step, 'graft' or 'flatten,simplify'."},
        {"full", "An edit's answer lists every node, not only the ones it touched (or, past 40 touched, the ones that say something)."},
        {"nodes", "build: [{\"name\": \"cols\", \"kind\": \"slider\", \"set\": {\"Min\": 1, \"Max\": 40, \"Value\": 12}}, ...]; no kind: a node there, by name."},
        {"links", "build: [\"cols.Value -> sx.Count\", \"a.Series -> b.Z [graft]\"], names or ids."},
        {"query", "find: words a node's name, kind, id or input value contains."},
        {"wait_s", "Seconds the answer waits for the compute (default 60)."}};
    QJsonObject slim;
    for (const QString& k : keep) {
        if (!props.contains(k)) continue;
        QJsonObject p = propNamed(props, k);
        p.remove(QStringLiteral("enum"));  // op: the ops are named in the description; the full list is describe_tool's
        if (shorter.contains(k)) p["description"] = shorter.value(k);
        slim[k] = p;
    }
    QJsonObject s{{"type", "object"}, {"properties", slim}, {"additionalProperties", true}};
    if (schema.contains(QStringLiteral("required"))) s["required"] = schema.value(QStringLiteral("required"));
    t["inputSchema"] = s;
    return t;
}

QJsonArray withSlimNodesTool(QJsonArray tools)
{
    for (qsizetype i = 0; i < tools.size(); ++i)
        if (tools[i].toObject().value(QStringLiteral("name")).toString() == u"nodes") tools[i] = slimNodesTool(tools[i].toObject());
    return tools;
}

std::optional<QJsonObject> describeNodesOp(const QJsonObject& full, const QString& opIn, QString* why)
{
    const QString op = opIn.trimmed().toLower();
    const OpLine* line = nullptr;
    for (const OpLine& l : opLines())
        if (op == QLatin1String(l.op)) line = &l;
    if (!line) {
        std::vector<std::string> names;
        for (const OpLine& l : opLines()) names.push_back(l.op);
        if (why)
            *why = QStringLiteral("nodes has no op \"%1\"%2. Its ops: %3.")
                       .arg(opIn, QString::fromStdString(dn::nodes::didYouMean(op.toStdString(), names)), describedNodesOps().join(QStringLiteral(", ")));
        return std::nullopt;
    }
    const QJsonObject props = full.value(QStringLiteral("inputSchema")).toObject().value(QStringLiteral("properties")).toObject();
    QJsonArray args;
    for (const QString& a : QString::fromLatin1(line->args).split(u' ', Qt::SkipEmptyParts)) {
        const QJsonObject p = props.value(a).toObject();
        QJsonObject x{{"name", a}};
        if (p.contains(QStringLiteral("type"))) x["type"] = p.value(QStringLiteral("type"));
        if (p.contains(QStringLiteral("description"))) x["description"] = p.value(QStringLiteral("description"));
        args.append(x);
    }
    return QJsonObject{{"tool", "nodes"},
                       {"op", QString::fromLatin1(line->op)},
                       {"what", QString::fromUtf8(line->what)},
                       {"arguments", args},
                       {"example", QJsonDocument::fromJson(QByteArray(line->example)).object()}};
}

}  // namespace dnmcp::nodesops

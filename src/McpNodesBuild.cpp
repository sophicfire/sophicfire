// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 34E (docs/commands/ai_freeform.md): the `nodes` tool's parametric ops (see McpNodesBuild.h).
#include "McpNodesBuild.h"

#include <QJsonObject>
#include <QString>
#include <QStringList>

#include "core/nodes/GraphBuild.h"  // card 37A: templates for find_commands

namespace dnmcp::nodesbuild {

namespace {

QJsonObject prop(const char* type, const QString& description) { return {{"type", type}, {"description", description}}; }

}  // namespace

QJsonArray extendNodesTool(QJsonArray tools)
{
    for (qsizetype i = 0; i < tools.size(); ++i) {
        QJsonObject t = tools[i].toObject();
        if (t.value(QStringLiteral("name")).toString() != u"nodes") continue;
        QJsonObject schema = t.value(QStringLiteral("inputSchema")).toObject();
        QJsonObject props = schema.value(QStringLiteral("properties")).toObject();
        QJsonObject op = props.value(QStringLiteral("op")).toObject();
        QJsonArray ops = op.value(QStringLiteral("enum")).toArray();
        for (const char* o : {"build", "template", "templates", "params", "subnet", "explode", "enter", "exit", "rename", "reference",
                              // Card 40E: explain, annotate, the editor's own ops, examples, a script saved as a kind.
                              "explain", "comment", "tip", "bypass", "collapse", "align", "duplicate", "copy", "paste", "examples", "example", "savekind",
                              "asset", "assetparams", "assetupdate", "reroute", "dissolve"})  // card 44F
            if (!ops.contains(QString::fromLatin1(o))) ops.append(QString::fromLatin1(o));
        op["enum"] = ops;
        props["op"] = op;
        props["nodes"] = QJsonObject{
            {"type", "array"},
            {"items", QJsonObject{{"type", "object"}}},
            {"description",
             QStringLiteral("build: the nodes, each {\"name\": \"cols\", \"kind\": \"slider\", \"set\": {\"Min\": 1, \"Max\": 40, \"Value\": 12}} "
                            "(name: letters, digits, _ -; kept on the node so later calls use it in place of the id). Leave out kind to change a node "
                            "already there (by name or \"id\"). Also \"props\" {setting: value}, \"preview\" false, \"mods\" {\"Z\": \"graft\"}, "
                            "\"watch\" true or an output's name (reported after every change), \"collapsed\" true, \"x\", \"y\". Values: numbers, text as typed, "
                            "[x, y, z], or a list (one value per element).")}};
        props["links"] = QJsonObject{
            {"type", "array"},
            {"description", QStringLiteral("build: links \"a.Output -> b.Input\", with modifiers \"a.Series -> b.Z [graft]\" (set in the same "
                                           "step), or {\"from\", \"out\", \"to\", \"in\", \"mods\"}; names or ids.")}};
        props["disconnect"] = QJsonObject{{"type", "array"}, {"description", QStringLiteral("build: inputs to unlink, \"b.Input\".")}};
        props["remove"] = QJsonObject{{"type", "array"}, {"description", QStringLiteral("build: nodes to take out first (names or ids).")}};
        props["clear"] = prop("boolean", QStringLiteral("build, template: empty the graph first."));
        props["params"] = prop("object", QStringLiteral("template: its parameters to start from, {\"columns\": 12} (nodes op=templates lists them)."));
        props["values"] = prop("object", QStringLiteral("params: named sliders (or number nodes) to set, {\"max_size\": 900, \"columns\": 16}; a "
                                                        "value outside a slider's range widens it."));
        props["bake"] = QJsonObject{
            {"description", QStringLiteral("build, template, params: true bakes after computing (a template's own result node, else the watched "
                                           "nodes), or a list of node names / ids.")}};
        props["replace"] = prop("boolean", QStringLiteral("bake (and bake=true): take out what the last bake of the same nodes (and out) "
                                                          "left in the model, in the same undo step; default false (both stay)."));
        props["prefix"] = prop("string", QStringLiteral("build, template: put before every name (a template loaded twice: \"b_\")."));
        props["levels"] = prop("integer", QStringLiteral("exit: how many subnet levels up (default 1)."));
        // Card 40I (docs/commands/batch40_plan.md): how many of the slowest nodes profile lists.
        props["top"] = prop("integer", QStringLiteral("profile: how many of the slowest nodes to list (default 20, at most 500)."));
        // Card 40J: find's words and how many it lists.
        props["query"] = prop("string", QStringLiteral("find: words a node's name (English or Chinese), kind, id or input value must all "
                                                       "contain (\"Brick\", \"12.5\", \"\u9664\"); kinds: the same as filter."));
        props["limit"] = prop("integer", QStringLiteral("find: at most this many nodes (default 50, at most 1000)."));
        // Card 40K: data's page size, and the port data and watch take.
        props["count"] = prop("integer", QStringLiteral("data: how many items a page gives (default 100, at most 500)."));
        props["port"] = prop("string", QStringLiteral("set, modifier, data, watch: the input's (or output's) name; data and watch take "
                                                      "an output unless side=in (a node with one output: it may be left out)."));
        props["side"] = prop("string", QStringLiteral("modifier, data, watch: in or out (data and watch: out by default)."));
        // Card 43A (docs/commands/nodes_attributes.md): data reads a geometry's attributes.
        props["attributes"] = prop("boolean", QStringLiteral("data: true reads the attributes of one geometry of the port (item=) page by page: one row per element "
                                                             "of domain= (point, corner, face, edge, whole), only in_group= members when given."));
        props["domain"] = prop("string", QStringLiteral("data attributes=true: point, corner, face, edge or whole (default: the first attribute's)."));
        props["in_group"] = prop("string", QStringLiteral("data attributes=true: only the elements in this group (its name)."));
        props["item"] = prop("integer", QStringLiteral("data attributes=true: which geometry of the port (0 first)."));
        // Card 43C (docs/commands/nodes_loops.md).
        props["block"] = prop("string", QStringLiteral("subnet: what the packed nodes become: subnet (default), loop, foreach (once per piece) or "
                                                       "branch (one side only)."));
        props["on"] = prop("boolean", QStringLiteral("preview: show it or not; watch: put the bubble on (default) or take it off; freeze: "
                                                 "freeze (default) or thaw."));
        // Card 38C (docs/commands/batch38_nodes_from_gh.md): a script node's ports (the window read them, the schema did not
        // offer them), and nodes by name in every op.
        props["inputs"] = QJsonObject{
            {"description", QStringLiteral("script, savekind: the Script node's inputs, \"name:Type\" or \"name:Type:list\" (the whole list at once) "
                                           "separated by ';' (\"P:Point:list;L:Number\"), or a list of those or of {\"name\", \"type\", "
                                           "\"list\"}. Types: Any, Number, Integer, Boolean, Text, Point, Vector, Plane, Geometry. Links "
                                           "into ports still there are kept. save_tool (card 71F): the ids of the nodes it asks for "
                                           "(default every Pick from Model, Number, Slider, Boolean, Value List and input with fixed values).")}};
        props["outputs"] = QJsonObject{{"description", QStringLiteral("script, savekind: the Script node's outputs, as inputs (no :list); Log is its own.")}};
        props["id"] = QJsonObject{{"description", QStringLiteral("The node: the name op=build gave it (\"cols\") or its id. Also from, to, and "
                                                                 "the entries of ids take names. An unknown name is refused with the names there are.")}};
        props["from"] = QJsonObject{{"description", QStringLiteral("connect, wiredrop: the node the link comes from (name or id).")}};
        props["to"] = QJsonObject{{"description", QStringLiteral("connect, disconnect, reroute, tip: the node the link goes into (name or id).")}};
        props["ids"] = QJsonObject{{"type", "array"}, {"description", QStringLiteral("remove, select, group, bake, subnet, preview, freeze ...: nodes by name or id.")}};
        props["path"] = prop("string", QStringLiteral("save, load: the .dnnodes file (absolute). Full permission; save asks the user once; load runs "
                                                      "without asking unless the file has Python script nodes or file-command nodes, "
                                                      "then the question lists them (one question, one call)."));
        // Card 37A (docs/commands/batch37_plan.md): model objects into the graph; where a bake goes.
        props["object_ids"] = QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}},
                                          {"description", QStringLiteral("reference, pick: the model objects' ids (get_scene); without them, the selection.")}};
        props["object_name"] = prop("string", QStringLiteral("reference: take every object whose name matches (* and ?), also ones added later."));
        props["layer"] = prop("string", QStringLiteral("reference: take every object on this layer (full path or name; its sublayers too). "
                                                       "bake (and bake=true): put what is baked on this layer (made when missing)."));
        props["color"] = prop("string", QStringLiteral("bake (and bake=true): the baked objects' colour: #rrggbb, r,g,b or a name."));
        props["type"] = prop("string", QStringLiteral("reference: only objects of this kind: Curve, Surface, Polysurface, Mesh, SubD, Point."));
        props["mode"] = prop("string", QStringLiteral("reference, pick: replace (default), add or remove the given objects. preview: selected "
                                                   "(only the selected nodes' results drawn) or all. align: left, right, top, bottom, hspread, "
                                                   "vspread or tidy (laid out by data flow; ids, else all)."));
        // Card 40E (docs/commands/batch40_plan.md): explaining and annotating a graph, frames in build, a kind saved.
        props["frames"] = QJsonObject{
            {"type", "array"},
            {"items", QJsonObject{{"type", "object"}}},
            {"description", QStringLiteral("build: comment frames made in the same undo step, [{\"title\": \"Grid\", \"text\": \"what these "
                                           "nodes do\", \"nodes\": [\"cols\", \"sx\"], \"colour\": \"#d8c27a\"}]; nodes by this request's names "
                                           "(or ids already there).")}};
        props["subnets"] = QJsonObject{  // card NODEGAP2
            {"type", "array"},
            {"items", QJsonObject{{"type", "object"}}},
            {"description", QStringLiteral("build: steps packed into subnets in the same undo step, [{\"name\": \"Ratio\", \"nodes\": "
                                           "[\"w\", \"h\", \"ratio\"]}]; nodes by this request's names (or ids already there); links "
                                           "into and out of them become the subnet's inputs and outputs; packed before the frames, so a frame lists the "
                                           "subnet by its name.")}};
        props["name"] = prop("string", QStringLiteral("group: its name; template: which; rename: the new name; savekind: the node kind's "
                                                      "name; example: which example (op=examples lists them)."));
        props["code"] = prop("string", QStringLiteral("script: a Script node's code; savekind: the kind's code (JavaScript or Python)."));
        props["title"] = prop("string", QStringLiteral("comment: the frame's title."));
        props["text"] = prop("string", QStringLiteral("comment: the frame's text under the title (several lines with \\n). paste: the text "
                                                      "op=copy gave."));
        props["colour"] = prop("string", QStringLiteral("comment: the frame's colour, #rrggbb (color works too)."));
        props["group"] = prop("integer", QStringLiteral("comment: the frame to change (its number from state's groups or explain's frames)."));
        props["delete_frame"] = prop("boolean", QStringLiteral("comment group=N delete_frame=true: take that frame away (the nodes stay)."));
        props["subnet"] = QJsonObject{{"description", QStringLiteral("explain: a subnet (name or id) whose inside to explain.")}};
        props["selected"] = prop("boolean", QStringLiteral("explain: only the nodes selected in the editor."));
        props["language"] = prop("string", QStringLiteral("savekind: javascript (sandboxed, Modeling; write this by default) or python "
                                                          "(Full; the user is asked)."));
        props["description"] = prop("string", QStringLiteral("savekind: what the node does, in a line (shown in the library and nodes_kinds)."));
        // Card 41A: how a wire is drawn, as the editor's port menu sets it.
        props["key"] = prop("string", QStringLiteral("prop: the setting's key. wire.<input> with value normal, faint or hidden: how the "
                                                     "wire into that input is drawn (faint: thin and see-through; hidden: a stub at each "
                                                     "end with the other node's name); the node is not computed again."));
        // Card 40K: data's first item as well, so it has no one type.
        props["offset"] = QJsonObject{{"description", QStringLiteral("bake (and bake=true): move what is baked by [dx, dy, dz]; the graph "
                                                                     "stays. data: the first item to give, counted across branches "
                                                                     "(default 0; the answer's next_offset).")}};
        props["at"] = QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}},
                                  {"description", QStringLiteral("bake (and bake=true): put the bottom centre of what is baked at [x, y, z].")}};
        // Card 44F: reroute points along a wire.
        props["points"] = QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "array"}}},
                                      {"description", QStringLiteral("reroute to= in= [from=]: dots along that wire at these canvas places [[x, y], ...], "
                                                                     "from its source on (dissolve ids= takes dots away, the wire kept).")}};
        // Card 44F: a subnet saved as a My Node with a parameter panel.
        props["expose"] = QJsonObject{
            {"type", "array"},
            {"items", QJsonObject{{"type", "object"}}},
            {"description", QStringLiteral("asset: the inner inputs shown as the saved node's parameters, in order: [{\"node\": <id or name inside>, "
                                           "\"port\": \"Radius\" (a slider's Value when left out), \"name\", \"label\", \"group\", "
                                           "\"description\", \"min\", \"max\", \"default\", \"decimals\"}]; op=assetparams id=<subnet> lists "
                                           "the candidates.")}};
        schema["properties"] = props;
        t["inputSchema"] = schema;
        t["description"] =
            t.value(QStringLiteral("description")).toString() +
            QStringLiteral(
                " Parametric in one call (card 34E): build nodes=[...] links=[...] makes a whole graph (or changes one: nodes without "
                "kind are the ones there, by name) as one undo step, computed once; a mistake changes nothing and names the entry. "
                "templates lists ready patterns (attractor_facade, twisting_tower, surface_panels); template name=... params={...} loads "
                "one (its parameters are sliders of those names). params values={...} sets named sliders. Every change answers "
                "'changes': each watched result's item count, sizes (largest side, area or length) and extent before -> after. "
                "bake=true (with replace=true) bakes the result in place of the last bake of the same nodes; baked objects carry the "
                "user text dnurbs.bake (nodes, bake number, graph version). Subnets (Cluster): subnet ids=[...] name=..., explode id, "
                "enter id, exit, rename id name. Model objects in (card 37A): reference object_ids=[12,13] (or the selection; "
                "object_name=Rail* / layer=Facade / type=Curve take every match, also later ones) makes a Pick from Model node in one "
                "call (name=rails names it; id=N mode=add|remove changes one); it follows its objects when they change and says how "
                "many were deleted; in build a node {\"kind\": \"model.pick\", \"refs\": {\"object_ids\": [12]}}. Templates also "
                "attractor_facade with attractor=1 (a point), surface_components (modules bent onto a curved surface); "
                "get_guide topic=templates and find_commands list them. bake offset=[dx,dy,dz] or at=[x,y,z] places the bake; "
                "layer=Bricks color=#c86432 bakes onto that layer in that colour. "
                "Card 38C: every op takes a node by its build name as well as its id (id=\"cols\", from=\"sx\", ids=[\"a\", \"b\"]); "
                "names stay through a rebuild, ids do not. script id code inputs outputs sets a Script node's code and ports in one "
                "call (inputs=\"P:Point:list;L:Number\"). The model itself is saved to a path with save_as path=. "
                // Card 38A: several links into one input, loops, JavaScript script nodes.
                "Several links into one input (in links, one after another) all stay and join in that order (lists into one list). "
                "A loop ({\"kind\": \"loop\", \"inside\": {nodes, links}}) computes its inside again and again: inside, subnet.in and "
                "subnet.out nodes of the same \"port\" carry a state from one iteration to the next, loop.index gives the iteration, "
                "loop.stop ends it (describe_node loop). Card 43C: kind foreach runs its inside once per piece of Pieces (By item, "
                "branch, connected, group or count; inside loop.piece gives Piece, Index, Count), each output a branch {i} per piece; "
                "kind branch computes one side: branch.choose inside passes If True or If False on by its Condition, the other side "
                "is not run (describe_node foreach / branch); op=subnet block=foreach|branch|loop; prop subnet.show=N keeps "
                "iteration N's inside (op=enter, op=data read it). "
                // Card 43D: attributes, Element Code and the Environment results as attributes, for one-call graphs.
                "Attributes (cards 43A-43D): geometry carries values on each point or face (@name) and groups; Element Code "
                "(attr.code, Domain point|face|whole, Code one string with \\n) reads and writes them per element on all cores "
                "(describe_node attr.code gives the language). Environment results come as attributes: env.sun_hours_faces "
                "(@sun_hours on mesh faces, Sun from native:Environment/sun.path's Vectors), env.radiation_faces (@radiation, a "
                "clear sky without weather), env.wind_points (points with @wind_speed, @wind, @comfort, group unsafe), "
                "env.sunlight_code (国标日照 window points with @sun_hours, @floor, @facing, groups pass / fail; no pack needed). "
                "An attribute-driven graph: analysis -> attr.code (@w = 1.5; if @sun_hours < 2 { @w = 2.4 }; @g:group = ...) -> "
                "group.delete / group.split / foreach By=group (Piece's Name is the group) -> attr.get (values as lists) -> "
                "geometry nodes; op=data id port attributes=true [domain] [in_group] reads the rows. A script.js node runs JavaScript sandboxed in Sophicfire (Modeling permission, "
                "not asked): its inputs are variables, geometry as {id, kind} read with dn.surfaceAt / dn.closestPoint / dn.isocurve / "
                "dn.pointAtLength; it is given its code with op=script or props script.code / script.inputs / script.outputs in build. "
                // Card 39D: which language.
                "Write script.js by default; a Python script node (kind script, Full permission, the user's yes, asked once for a build's props "
                "script.code too; dn.surface_at, "
                "dn.closest_point ... in Python's names, each also taking a list in one call) only when the user's graph already "
                "has Python script nodes or the user asks for Python (describe_node script). "
                // Card 40E.
                "Explaining and annotating (card 40E): explain [ids=[...] | selected=true | subnet=X] describes the graph for "
                "explaining it: summary, inputs (with their values), flow (stages: what each node takes from where and gives), "
                "outputs, frames (comment frames with the author's notes), not_in_a_frame, problems, slowest, kinds (what each kind "
                "does). comment ids=[...] title= text= [colour=#rrggbb] puts a comment frame around nodes (group=N changes one, "
                "delete_frame=true takes it away); build frames=[{title, text, nodes:[names]}] makes them with the graph in one "
                "undo step (subnets=[{name, nodes:[names]}] packs steps into subnets the same way). tip to=X in=Port gives a port's hover text. bypass ids [on], collapse ids [on] (drawn as title bars; build's \"collapsed\": true does the same), align mode=left|right|top|bottom|"
                "hspread|vspread|tidy [ids], duplicate ids, copy ids (gives text), paste text= [x y] (never the system "
                "clipboard). savekind name= description= language=javascript code= inputs= outputs= (or id= of a script node) "
                "saves a script as a node kind in My Nodes; it is then in nodes_kinds and added like any kind (python: Full, asked). "
                "examples lists the built-in example graphs (one per node category, each with frames); example name= opens one.");
        tools[i] = t;
    }
    return tools;
}

const char* const kSaveAsExample = "{\"path\": \"/Users/me/models/tower.3dm\"}";
const char* const kSaveAsExampleNote =
    "The model saved as /Users/me/models/tower.3dm after the user allows it in Sophicfire (one question, answered in the same call).";

QJsonObject saveAsTool()
{
    const QJsonObject props{
        {"path", prop("string", QStringLiteral("The .3dm file's full path (.3dm is added when it has no suffix); its folder must be there. A file "
                                               "there is replaced (the question says so)."))}};
    return {{"name", "save_as"},
            {"description",
             QStringLiteral("Saves the model as a .3dm file at path, in one call: Sophicfire asks the user once (as SaveAs does, saying the "
                            "path and whether a file is replaced) and answers when they have chosen, with the file's size. Afterwards "
                            "the window works on that file. Full permission. Other formats: run_command Export. A node graph is saved "
                            "with nodes op=save path=. The user may answer \"Yes, and new files in this folder\": for the rest of the session "
                            "new files in that folder (and files you wrote there) are then saved, exported and rendered to without the "
                            "question, and the answer says so; a file that was there before is still asked about. So keep one output "
                            "folder for a job, and save early.")},
            {"inputSchema", QJsonObject{{"type", "object"}, {"properties", props}, {"required", QJsonArray{"path"}}}}};
}

std::optional<QJsonObject> saveAsCall(const QString& name, const QJsonObject& args, const std::function<QJsonObject(const QJsonObject&)>& ask)
{
    if (name != u"save_as") return std::nullopt;
    auto text = [](const QString& t, bool error) {
        QJsonObject r{{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", error && !t.startsWith(QStringLiteral("error:")) ? QStringLiteral("error: ") + t : t}}}}};
        if (error) r["isError"] = true;
        return r;
    };
    const QString path = args.value(QStringLiteral("path")).toString();
    if (path.trimmed().isEmpty()) return text(QStringLiteral("save_as: give path, the .3dm file's full path."), true);
    const QJsonObject r = ask({{"cmd", "save_as"}, {"path", path}});
    if (!r.value(QStringLiteral("ok")).toBool())
        return text(r.value(QStringLiteral("error")).toString(QStringLiteral("save_as failed.")), true);
    return text(QStringLiteral("saved %1 (%2 objects, %3 bytes). %4")
                    .arg(r.value(QStringLiteral("saved")).toString())
                    .arg(r.value(QStringLiteral("objects")).toInt())
                    .arg(r.value(QStringLiteral("bytes")).toInteger())
                    .arg(r.value(QStringLiteral("note")).toString()),
                false);
}

QString templatesForQuery(const QString& query)
{
    QStringList lines;
    for (const auto* t : dn::nodes::templatesForQuery(query.toStdString())) lines << QString::fromStdString(dn::nodes::templateLine(*t));
    if (lines.isEmpty()) return {};
    return QStringLiteral("Node templates (a whole parametric graph in one call, its parameters as sliders):\n") + lines.join(QLatin1Char('\n')) +
           QStringLiteral("\n\n");
}

}  // namespace dnmcp::nodesbuild

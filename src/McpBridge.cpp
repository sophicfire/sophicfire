// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "McpBridge.h"
#include "core/Provenance.h"  // card PROV: get_state's app

#include <algorithm>
#include <cstdio>
#include <optional>
#include <vector>
#include <iostream>
#include <map>
#include <string>
#include <utility>

#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QSet>
#include <QElapsedTimer>
#include <QImage>
#include <QJsonArray>
#include <QRegularExpression>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QHash>
#include <QThread>
#include <QFile>
#include <QProcess>
#ifdef Q_OS_WIN
#include <fcntl.h>
#include <io.h>
#else
#include <poll.h>
#endif
#include "AppPlaces.h"
#include "core/Interrupt.h"  // the memory a headless Sophicfire may use
#include <cstring>

#include "core/IntentPlace.h"  // card N-G3: placement ops for find_commands
#include "core/Intents.h"
#include "core/arch/MassPhrase.h"  // card 59G: intent with no op=
#include "core/ModelingGuide.h"
#include "core/Modifiers.h"  // card 58H: modifiers for find_commands
#include "core/PlanExpect.h"
#include "McpIntentPlace.h"  // batch 33B
#include "McpIntentFreeform.h"  // batch 34B
#include "McpIntentSubD.h"   // card 34C
#include "McpBuilding.h"  // card 35C
#include "McpIntentHard.h"   // card 34D
#include "McpIntentForm.h"   // card 61A
#include "McpIntentJewelry.h"  // card 66G
#include "McpIntentVehicle.h"  // card 67E
#include "McpIntentDesign.h"  // card 74D
#include "McpIntentArch.h"   // card 35B
#include "McpNodesBuild.h"   // card 34E
#include "McpNodesOps.h"     // card NODEAI: the slim nodes tool, one op described
#include "McpLook.h"  // card 39M2a
#include "McpModelingLogic.h"  // cards 35L-0 / 35L-A
#include "McpDiagram.h"  // card 41C
#include "McpStoryboard.h"  // card 39X2
#include "McpMesh.h"  // card 39N: reference_mesh
#include "McpSculpt.h"  // card SCULPT-AI-A: sculpt
#include "McpCode.h"  // card 37F: run_code, describe_script_api
#include "McpStyles.h"  // card 49A: describe_style, find_styles
#include "McpDesignMoves.h"  // card 74B: find_moves, describe_move, apply_move
#include "McpComponents.h"  // card 50A: describe_component
#include "McpSchedule.h"  // card 51B: schedule
#include "McpDrawings.h"  // batch 57: drawings and sheets
#include "McpDesignOptions.h"  // card 51C: design_options
#include "McpStructSystem.h"  // card 52E: structure
#include "McpModifiers.h"  // card 62A: modifiers
#include "McpParams.h"  // card 62C: params, relations op=keep
#include "McpAdjustLast.h"  // card 71C: adjust_last
#include "McpFields.h"  // card 62D: fields
#include "McpCloners.h"  // card 62E: cloners
#include "McpExport.h"  // card 71A: export
#include "McpRenderWindow.h"  // card THREE-RENDER: render_window
#include "McpAssets.h"  // card 71E: assets
#include "McpExplore.h"  // card 72C: explore
#include "McpCloth.h"  // card 63A: cloth
#include "McpMusic.h"  // card 64A: read_music
#include "McpDesignLoop.h"  // batch 55: design_loop
#include "core/PausedDomains.h"  // card PAUSEAI: domains paused for AI clients

namespace {
// Card CMDFIX2 (9): batch's caps (were 100 each). A long command file of a car runs to a few hundred lines; past 500 a
// client should split it (one undo step each), so a mistake does not hold the window for minutes.
constexpr qsizetype kBatchMaxLines = 500;   // command lines
constexpr qsizetype kBatchMaxCalls = 1000;  // command lines and their inline inputs together
}  // namespace

namespace dnmcp {
// Card 45G: words that mean an analysis sheet or procedural architecture, and where those are.
QString analysisAndArchitectureHint(const QString& query)
{
    const QString q = query.toLower();
    auto any = [&](std::initializer_list<const char*> words) {
        for (const char* w : words)
            if (q.contains(QString::fromUtf8(w))) return true;
        return false;
    };
    QString out;
    if (any({"sun", "shadow", "wind", "radiation", "sightline", "sight line", "daylight", "solar", "日照", "阴影", "风速", "风向", "风环境", "通风", "辐射", "视线", "大寒", "冬至"}))
        out += QStringLiteral("Analysis sheets (sun and shadow, sun hours, radiation, wind, sight lines; China's sunlight code 国标日照 "
                              "sunlight_code, facade radiation, annual wind) are drawn by the diagram tool, not a command: "
                              "diagram op=analysis ids=[the buildings] analyses=[\"sunlight_code\"] context_layer=... "
                              "export=/full/path.png (describe_tool diagram). In a node graph: the env.* nodes (nodes_kinds sun).\n");
    const bool arch = any({"building", "storey", "roof", "facade", "terrain", "contour", "hillside", "grading", "lots", "street block", "openstreetmap", ".osm",
                           "canopy", "tensile", "wave function", "floor area ratio", "urban", "parcel", "flats", "apartment",
                           "楼", "屋顶", "立面", "地形", "等高线", "台地", "地块", "街区", "街坊", "道路", "膜", "拼块", "容积率", "场地", "户型", "地图"});
    if (arch)  // card 46D: the task table first
        out += QStringLiteral("get_guide topic=building_tasks: which node or command does each building and site task (street blocks, lots, "
                              "a building by rule with flats, roofs, terrain and pads, a map, recipes, analyses, diagrams), each with an "
                              "example in a millimetre model.\n");
    if (arch)
        out += QStringLiteral("Procedural architecture is in the node editor's Architecture nodes (nodes tool; describe_node KIND): "
                              "arch.building (a mass to storeys, slabs, walls, windows, balconies, roofs, flats), arch.roof, arch.skeleton, "
                              "urban.blocks / urban.lots / urban.footprints (roads to blocks, lots, footprints), terrain.* "
                              "(plane, from_contours, grade, mask, drape, contours, preset), tile.wfc (facade and paving tiles), "
                              "recipe.canopy, recipe.pillow, arch.osm; the ImportOSM command reads a downloaded .osm file. Lengths "
                              "are the model's units (a 3.2 m storey is 3200 in millimetres; Metre=1 types metres).\n");
    // Card 59E-2: curved and non-orthogonal architecture as said: intent op=mass, the guide's method.
    if (any({"twist", "lean", "tilt", "walkable", "sloped roof", "warped", "flowing", "fluid", "hadid", "gehry", "crumple", "pixel", "stacked box",
             "curved building", "curved architecture", "free-form building", "blob", "扭转", "倾斜", "斜屋面", "坡屋面", "流动", "哈迪德", "盖里",
             "皱板", "像素", "曲面建筑", "错叠"}))
        out += QStringLiteral("A curved or non-orthogonal mass as said, and the building on it: intent op=mass say=\"a tower twisted 30 degrees\" "
                              "(\"lean 10 degrees north\", \"a walkable sloped roof\", \"flowing like Hadid\", \"a crumpled metal roof like Gehry\", "
                              "\"pixel-stacked housing\", \"make it a building\"; Chinese too); MassForm Ops= Form= and BuildingFromMass do the same "
                              "as commands; check checks=[\"curved\"] checks it; get_guide topic=curved_buildings gives the method.\n");
    if (!out.isEmpty()) out += QStringLiteral("\nCommands:\n");
    return out;
}
}  // namespace dnmcp

namespace {

const char* const kProtocol = "2025-06-18";  // the MCP version we speak; an older one the client asks for is answered in kind

QString socketPathFor(const char* given)
{
    if (given && *given) return dn::controlChannelName(QString::fromUtf8(given));
    const QByteArray env = qgetenv("DNURBS_CONTROL_SOCKET");
    if (!env.isEmpty()) return dn::controlChannelName(QString::fromUtf8(env));
    // Set but empty (a test that lost its instance's socket): never fall back to the user's own Sophicfire.
    if (qEnvironmentVariableIsSet("DNURBS_CONTROL_SOCKET")) return QString();
    return dn::defaultControlChannel();
}

void send(const QJsonObject& message)
{
    const QByteArray line = QJsonDocument(message).toJson(QJsonDocument::Compact);
    std::fwrite(line.constData(), 1, size_t(line.size()), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
}

void logLine(const QString& text)  // standard error: the client keeps it as the server's log
{
    std::fprintf(stderr, "sophicfire-mcp: %s\n", text.toUtf8().constData());
    std::fflush(stderr);
}

QJsonObject textResult(const QString& text, bool error = false)
{
    // Batch 30C (docs/commands/ai_native_schema.md): every refusal starts with "error:", as a failed command's answer does
    // (a permission refusal did not).
    const QString shown = error && !text.startsWith(QStringLiteral("error:")) ? QStringLiteral("error: ") + text : text;
    QJsonObject r{{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", shown}}}}};
    if (error) r["isError"] = true;
    return r;
}

QString pretty(const QJsonValue& v)
{
    if (v.isObject()) return QString::fromUtf8(QJsonDocument(v.toObject()).toJson(QJsonDocument::Indented));
    if (v.isArray()) return QString::fromUtf8(QJsonDocument(v.toArray()).toJson(QJsonDocument::Indented));
    return v.toVariant().toString();
}

// One row as compact JSON on one line, its index or id, kind and type first (batch 26A: a solid's 500 faces stay readable).
QString compactRow(const QJsonObject& o)
{
    static const QStringList plain = {QStringLiteral("index"), QStringLiteral("id"), QStringLiteral("kind"), QStringLiteral("type")};
    // Card 60A: a part's names right after its index.
    static const QStringList part = {QStringLiteral("index"), QStringLiteral("name"), QStringLiteral("long_name"), QStringLiteral("id"),
                                     QStringLiteral("kind"), QStringLiteral("type")};
    const QStringList& first = o.contains(QStringLiteral("index")) && o.contains(QStringLiteral("long_name")) ? part : plain;
    QStringList parts;
    auto add = [&](const QString& k) {
        const QJsonValue v = o.value(k);
        QByteArray j = v.isObject()  ? QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact)
                       : v.isArray() ? QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact)
                                     : QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact).mid(1).chopped(1);
        parts << QLatin1Char('"') + k + QStringLiteral("\":") + QString::fromUtf8(j);
    };
    for (const QString& k : first)
        if (o.contains(k)) add(k);
    for (auto it = o.begin(); it != o.end(); ++it)
        if (!first.contains(it.key())) add(it.key());
    return QLatin1Char('{') + parts.join(QLatin1Char(',')) + QLatin1Char('}');
}

// An answer whose `listKey` is a list of rows: its other fields one a line, then each row on its own line.
QString rowsText(const QJsonObject& r, const QString& listKey)
{
    QStringList lines;
    for (auto it = r.begin(); it != r.end(); ++it)
        if (it.key() != listKey && it.key() != u"ok") lines << it.key() + QStringLiteral(": ") + compactRow(QJsonObject{{"v", it.value()}}).mid(5).chopped(1);
    lines << listKey + QStringLiteral(" (one a line):");
    for (const auto& v : r.value(listKey).toArray()) lines << compactRow(v.toObject());
    return lines.join(QLatin1Char('\n'));
}

// A tool's description: name, what it does, its arguments (JSON Schema).
QJsonObject tool(const char* name, const QString& description, QJsonObject properties = {}, QJsonArray required = {})
{
    QJsonObject schema{{"type", "object"}, {"properties", properties}};
    if (!required.isEmpty()) schema["required"] = required;
    return {{"name", name}, {"description", description}, {"inputSchema", schema}};
}

QJsonObject prop(const char* type, const QString& description) { return {{"type", type}, {"description", description}}; }

QJsonArray toolList()
{
    const QJsonObject view = prop("string", QStringLiteral("A viewport's name: Perspective, Top, Front, Right (or another shown)."));
    QJsonObject point{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"minItems", 3}, {"maxItems", 3},
                      {"description", QStringLiteral("A point in the model: x, y, z.")}};
    // Batch 29C (docs/commands/mcp_ai_round3.md): filters for a mesh's or SubD's parts (list_faces, list_edges, list_vertices).
    QJsonObject nearPoint = point;
    nearPoint["description"] = QStringLiteral("A mesh's or SubD's parts nearest this point first (their centres), at most count of them.");
    QJsonObject normalDir = point;
    normalDir["description"] = QStringLiteral("Only a mesh's or SubD's parts facing within angle degrees of this direction ([0,0,1]: facing up).");
    // Card 34C (docs/commands/ai_freeform.md): a mesh's or SubD's parts by a condition.
    const QJsonObject whereProp{
        {"type", "object"},
        {"description", QStringLiteral("A mesh's or SubD's parts by a condition (every key given must hold): {\"z\": 0} lying in that plane, every corner on it (or \"x\", \"y\", "
                                       "or \"plane\": {\"origin\", \"normal\"}); \"centre\": {\"z\": 300} the parts whose centre is there (a side face across "
                                       "that height; card 39G3; nothing picked: the answer names the nearest parts); \"side\": \"+x\" one half; \"boundary\": true on an open edge; \"loop\": e / "
                                       "\"ring\": e the edge loop / ring through edge e (faces: the strip it crosses); \"normal\": [x, y, z] with \"angle\"; "
                                       "\"box\": {\"min\", \"max\"} (card 39B2: tests one point of each part, its centre as list_faces / list_edges / list_vertices give it: a SubD's or mesh's face the "
                                       "average of its control-net corners, an edge its midpoint, a vertex its point; a polysurface's face its middle point on the face; a part is taken when that point "
                                       "is inside, whatever its corners do: a box round a few faces' centres can leave out a big face whose centre is outside and take a small one beside them); "
                                       "\"group\": \"name\" a face group (name_object), \"group_border\": \"name\" the edges "
                                       "round it; \"creased\": true; \"extraordinary\": true (points with other than 4 edges); \"outline\": true with a plane: "
                                       "only the outer border of the faces lying in it (a footprint's rim, not the edges across the bottom); \"tol\". A polysurface's faces "
                                       "and edges too (card 35L-B): \"type\" (line, arc, circle, curve; plane, cylinder ...), \"radius\", \"x\"/\"y\"/\"z\", "
                                       "\"normal\", \"box\", \"side\", \"open\": each list_faces / list_edges row's find_again gives one that finds it after edits.")}};
    // Card 39H3 (McpPartsFilters.h): the parts in a plane, and the edges in a loop with an edge.
    const QJsonObject planeProp{{"type", "object"}, {"description", QStringLiteral("Only the parts lying in this plane: {\"z\": 30} (or x, y) or {\"origin\": [x, y, z], \"normal\": [x, y, z]}; \"tol\" inside it is how near counts. The answer says how many matched.")}};
    const QJsonObject loopProp{{"description", QStringLiteral("Only the edges in a loop with this edge: an index (a polysurface: the boundary loop through it of its planar, more level face; a SubD or mesh: its edge loop), {\"edge\": e, \"face\": f} (face f's loop) or {\"edge\": e, \"tangent\": true} (the tangent chain); the answer says which loop.")}};
    auto filtered = [&](QJsonObject props) {
        props["near"] = nearPoint;
        props["count"] = prop("integer", QStringLiteral("With near: how many (default 10, at most 500)."));
        props["normal"] = normalDir;
        props["angle"] = prop("number", QStringLiteral("With normal: the largest angle in degrees (default 30)."));
        props["where"] = whereProp;  // card 34C
        props["plane"] = planeProp;  // card 39H3
        props["loop"] = loopProp;
        // Card 60A (core/PartNames.h): only the parts named.
        props["names"] = QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", QJsonArray{"string", "integer"}}}},
                                     {"description", QStringLiteral("Only these parts, by name (name or long_name: \"top\", \"hole1.wall\", an edge \"side.north|top\"; "
                                                                    "a SubD's \"face@12\") or index. A name that is gone is refused with the most similar part now.")}};
        return props;
    };
    return {
        tool("get_state", QStringLiteral("What Sophicfire is doing now: the command running (if any) and its prompt (while a long command computes: 'computing' with what it is at, its percent and the seconds so far; send_input key=Escape stops it), how many objects and how many are selected, the model's units (what numbers in commands mean) and its tolerance (Units Tolerance=0.001 sets it: a metre model turned into millimetres keeps 1 mm, too coarse for fine work). Read Only.")),
        tool("get_scene", QStringLiteral("Every object in the model: id, kind (Mesh, Brep, NurbsCurve ...), layer, name, selected, hidden, locked, "
                                         "and its bounding box on the world axes (min, max) and size (x, y, z), in the model's units; its tags and how many "
                                         "of its faces are named (name_object); modifiers (its layer count), cloner, field (card 62F). A 'live' line first "
                                         "names the document's parameters and kept relations: change a result through them. In a model of more than "
                                         "120 objects the alike ones (same kind, layer and name: a row of windows, the bricks) are one row with their "
                                         "ids as ranges, their count and the box round them all. Read Only."),
             {{"all", prop("boolean", QStringLiteral("Every object on its own row, however many."))},
              {"layer", prop("string", QStringLiteral("Only the objects on this layer (its name or full path, any case), each on its own row."))},
              {"name", prop("string", QStringLiteral("Only the objects whose name contains this (any case), each on its own row."))}}),
        // Batch 26A (docs/commands/mcp_knowledge.md): what an object is, and a polysurface's faces and edges by index.
        tool("get_object",
             QStringLiteral("Details of objects by id: box, size and centre; for a curve its degree, control points, closed, planar, length, "
                            "start and end with the unit tangents there, start_tangent and end_tangent (centre and radius for an arc or circle); for a hatch its "
                            "pattern, pattern_scale, pattern_angle_degrees and area; for a surface or polysurface whether it is valid "
                            "and closed (a solid), its face, edge and open-edge counts, area, and volume and volume centroid when closed, "
                            "and how its surfaces are built (one face: surface = degree, control_points, spans, rational, trimmed, "
                            "closed_uv, kinks; more: surfaces = the totals); its colour (#rrggbb, colour_from object or layer); "
                            "for a mesh or SubD its counts and whether it is closed; for text its words, position and height; for a block "
                            "instance its block, insertion point and transform; its tags and named faces; made_by: the command that "
                            "made it, its input and options, the objects it came from, the commands that changed it since, and "
                            "whether and how it can be made again (history); modifiers (card 62A): its modifier stack, the base "
                            "and each layer's id, type, on/off and values (the modifiers tool changes them), a layer's mask (card 62D); a field "
                            "object (card 62D): its layers and handles (the fields tool changes and samples it); a cloner (card 62E): its mode, values, "
                            "sources, effectors and clones (each one's index, place, scale, turn and variant; many summed up, the cloners tool "
                            "pages them). Give ids (a list) or "
                            "id (one). Model units, 6 "
                            "significant digits. Read Only."),
             {{"ids", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}, {"description", QStringLiteral("Object ids (get_scene).")}}},
              // Batch 28A (docs/commands/mcp_ai_followups.md): one id is taken as well.
              {"id", prop("integer", QStringLiteral("One object's id (the same as ids=[id])."))}}),
        tool("list_faces",
             QStringLiteral("A surface's or polysurface's faces, one row each by index: type (plane, cylinder, cone, sphere, torus, "
                            "freeform; radius and axis where they have one), a point in the face's middle and the outward normal there, "
                            "area, box, the neighbouring faces and those it meets tangent, and whether it looks like a fillet. "
                            "A free-form face has curvature (shape convex / concave / saddle / single-curved / mixed, gaussian_sign, "
                            "radius_min and radius_max of curvature); a free-form fillet (FilletEdge's) is type fillet with its radius. "
                            "A mesh's or SubD's faces too (batch 29C): centre, normal, corners and edges (indices), neighbours; "
                            "filter them with near=[x,y,z] (nearest first, at most count) or normal=[x,y,z] (facing within angle "
                            "degrees, default 30), so a big mesh lists only what you need. At most 500 "
                            "rows a call: when there are more, call again with from = the answer's 'next'. Each face has a lasting name "
                            "(card 60A): name, short and unique in the solid (top, bottom, side.north, wall, hole1.wall, fillet2, top.a "
                            "after a split), and long_name, where it came from (ExtrudeCrv#12/side:crv3.seg2); booleans, fillets, "
                            "chamfers, pushes and face moves keep them where the face can be followed (merged_from: the names merged into "
                            "it). Every tool taking faces takes names too: names survive edits, indices do not (indices are Sophicfire's "
                            "own: a SubD's the faces Ctrl+Shift picks, named face@<id>). names=[...] lists only those. Read Only."),
             filtered({{"id", prop("integer", QStringLiteral("The object's id."))},
              {"ids", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}, {"maxItems", 1},
                                  {"description", QStringLiteral("Or a list of one id (batch 28A: as get_object takes them).")}}},
              {"from", prop("integer", QStringLiteral("The first face index to list (default 0; use 'next' from the last answer)."))}})),
        tool("list_edges",
             QStringLiteral("A surface's or polysurface's edges, one row each by index: type (line, arc with centre and radius, curve), "
                            "start, end, length, the faces on its two sides, whether they meet tangent there, and whether it is an open "
                            "(naked) edge; a joined edge's continuity (G0, G1 or G2; gap when its sides are apart), angle_degrees (the "
                            "largest angle between the faces) and curvature_difference (across it, a share of the larger: 0 for G2, "
                            "1 for a plane meeting a fillet).A mesh's or SubD's edges too (batch 29C): start, end, centre, length, vertices, faces, open, "
                            "and for a SubD whether it is creased; near / normal filter them as list_faces does. plane={\"z\": 30} keeps those lying in a plane, "
                            "loop=e those in a loop with edge e (a face's boundary loop, or {\"edge\": e, \"tangent\": true} a tangent chain); "
                            "'matched' says how many (card 39H3). At most 500 rows a "
                            "call; continue with from = 'next'. Each edge has a lasting name from the two faces it joins (card 60A): "
                            "\"side.north|top\" (\"top|open\" for an open edge, .2 for a second edge between the same faces; a SubD's "
                            "edge@<id>); give names, not indices, to the tools taking edges: names survive edits, indices do not. Read Only."),
             filtered({{"id", prop("integer", QStringLiteral("The object's id."))},
              {"ids", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}, {"maxItems", 1},
                                  {"description", QStringLiteral("Or a list of one id (batch 28A: as get_object takes them).")}}},
              {"from", prop("integer", QStringLiteral("The first edge index to list (default 0; use 'next' from the last answer)."))}})),
        // Batch 29C (docs/commands/mcp_ai_round3.md): a mesh's or SubD's vertices by index.
        tool("list_vertices",
             QStringLiteral("A mesh's or SubD's vertices, one row each by index: point, normal (of the faces round it), neighbouring "
                            "vertices, faces, and for a SubD whether it is a corner. A SubD's are its control net's points (the ones "
                            "Ctrl+Shift picks), a mesh's its corners (at one place counted once, as a click on a mesh vertex takes "
                            "them). near=[x,y,z] lists the nearest first (at most count), normal=[x,y,z] those facing within angle "
                            "degrees. At most 500 rows a call; continue with from = 'next'. A SubD's vertices are named vertex@<id> (lasting across "
                            "its edits); a mesh's have indices only, which change after an edit. Read Only."),
             filtered({{"id", prop("integer", QStringLiteral("The mesh's or SubD's id."))},
              {"from", prop("integer", QStringLiteral("The first row to list (default 0; use 'next' from the last answer)."))}}),
             {"id"}),
        tool("get_history", QStringLiteral("The last lines of Sophicfire's command history (what was typed and what each command said). "
                                           "kind=actions (card 71D): instead, what was done, each action as one command line that runs again "
                                           "as typed: toolbar and menu commands with their inputs, gumball drags (Move, Rotate3D, Scale1D ...), "
                                           "Layers and Properties panel edits (-Layer, SetObjectName, SetObjectColor, ChangeLayer), modifier "
                                           "panel edits (AddModifier, EditModifiers), node editor values (NodeSet), with SelNone / SelID / "
                                           "SelName lines for the selection they work on. Objects picked inside a command are words: #3+#5 at a "
                                           "select prompt, #3@x,y,z a curve, #3/e2@x,y,z an edge, #3/f0@x,y,z a face. '# note: ...' lines were "
                                           "done by hand with no command form; they are never run. [AI] marks an AI client's own lines. "
                                           "format=macro or python gives the same lines as a command file (ReadCommandFile) or a Script Editor "
                                           "script. kind=revisions (card 77K): the document's revisions, one line each: its number, who made it "
                                           "([AI]: an AI client's request or a command it started; user: the rest) and what it was (undo steps, "
                                           "undo and redo, and changes outside the undo history: guides, BalloonLab, the node graph, named items). "
                                           "Read Only."),
             {{"lines", prop("integer", QStringLiteral("How many lines (default 30)."))},
              {"kind", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"history", "actions", "revisions"}}, {"description", QStringLiteral("history (default): the command history as said; actions: what was done, as command lines; revisions: each change with who made it.")}}},
              {"format", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"lines", "macro", "python"}}, {"description", QStringLiteral("With kind=actions: lines (default), macro (a command file's text) or python (a script's text).")}}}}),
        tool("screenshot", QStringLiteral("A picture of the whole Sophicfire window, or of one viewport. Read Only."),
             {{"view", view},
              {"width", prop("integer", QStringLiteral("One viewport drawn again this many pixels wide (16 to 4096), whatever the window's size (Perspective when no view= is given); height alone or both work too, the other side following the view's shape. For a closer look at details ask for more pixels here, not with max_width."))},
              {"height", prop("integer", QStringLiteral("One viewport drawn again this many pixels high (16 to 4096); with width, the picture has that shape and shows all the view did, with more round it on the longer side."))},
              {"max_width", prop("integer", QStringLiteral("The picture scaled down to at most this many pixels wide (default 1400; with width= or height=, the size asked). It never makes a picture larger: width= does. A headless Sophicfire (no window) draws its viewport this wide when no width= is given."))}}),
        tool("find_commands", QStringLiteral("Search Sophicfire's commands (they follow Rhino's names: Circle, Box, ExtrudeCrv, BooleanUnion, SDFNew ...) by words; gives each one's name, id, label, menu, its one-line 'what' and whether it has a guide (describe_command). Each word counts where it is found (the name, the label, the 'what', the menu), best first; a command that has none of the words is not listed, so plain words work ('array along a curve', 'round the edges of a solid'). Read Only."),
             {{"query", prop("string", QStringLiteral("Words to look for, e.g. 'fillet edge' or 'sphere'."))},
              {"limit", prop("integer", QStringLiteral("At most this many (default 20)."))}},
             {"query"}),
        // Batch 26B (docs/commands/mcp_knowledge.md).
        tool("describe_command",
             QStringLiteral("How to use one command. First its structure as JSON, exported from the command itself when Sophicfire was "
                            "built (every command has one): how it takes objects ('selection first', 'selection or asks', 'asks', "
                            "'none'), the MCP permission it needs, whether it needs OCCT, its steps in order (each prompt's words, what "
                            "it wants: objects of which kinds, a curve, edges, faces, a point, a number, Enter ...; the options offered "
                            "there; what the walk gave it), its options (kind toggle / choice / number / text / action, values, "
                            "default, remembered across runs or not), and what it made. Then the hand-written guide when there is one: "
                            "what it does, a runnable example (with 'setup' lines, 'select' and any 'then' inputs), what it makes, notes. "
                            "Read it before using a command you are not sure of. Given an MCP tool's name (push_face) it describes the "
                            "tool, as describe_tool does. Read Only."),
             {{"name", prop("string", QStringLiteral("The command's name, e.g. 'FilletEdge' (or an MCP tool's name)."))}}, {"name"}),
        // Batch 30A (docs/commands/ai_native_schema.md): the tools described too, with an example call each.
        tool("describe_tool",
             QStringLiteral("How to call one of these MCP tools: what it does, each argument (type, required or not, the values it "
                            "takes, what it is) and an example call with its arguments as JSON. With no name: every tool's name and "
                            "example. name=intent op=window: that one intent op only (intent's full description is long). Read Only."),
             {{"name", prop("string", QStringLiteral("The tool's name, e.g. 'push_face'; leave it out for all of them."))},
              {"op", prop("string", QStringLiteral("With name=intent or name=nodes: only this op (its arguments, what it does, an example). With name=check (a check's "
                                                    "name), diagram, reference_image, sculpt or render_window: the arguments that op takes, in full."))},
              {"arg", prop("string", QStringLiteral("Only this argument of the tool, in full (tools/list shortens the long ones)."))},
              {"full", prop("boolean", QStringLiteral("name=intent: every op with all its arguments described at once (about 140 KB), not the list of ops."))}}),
        // Batch 27C (docs/commands/mcp_ai_modeling.md): the modeling guide, also served as MCP resources.
        tool("get_guide",
             QStringLiteral("Sophicfire's modeling guide for AI clients, by topic: short steps and runnable examples written as the tool calls "
                            "to make (run_command, select, send_input). With no topic: the topics, one line each (basics, curves, surfaces, "
                            "solids, fillets, mesh_subd, sdf, tracery, nodes, organise, drawings, architecture, building_tasks, code, creative, errors, logic, styles, cad_files, ifc_files); topic=logic/levels reads one section. Read the topic before a task of its kind; building_tasks is the table of which node or command does each building and site task (blocks, lots, a building by rule, roofs, terrain, maps, analyses, diagrams). "
                            "The same text is offered as resources (dnurbs://guide/TOPIC). Read Only."),
             {{"topic", prop("string", QStringLiteral("A topic's name, e.g. 'solids'; leave it out for the list."))}}),
        tool("get_markup", QStringLiteral("The newest problem the user marked up in Sophicfire (Markup): their notes, where they circled, and the marked picture. Read Only.")),
        tool("get_camera", QStringLiteral("A viewport's camera: eye, target, lens (mm, 35 mm equivalent); no view: the active one. Read Only."),
             {{"view", prop("string", QStringLiteral("A viewport's name: Perspective, Top, Front, Right (or another shown); leave it out for the active one."))}}),
        tool("get_render_request",
             QStringLiteral("The picture and prompt the user prepared in Sophicfire's AI Render panel and sent to you: a clean picture of their view "
                            "(a white model or another display mode), maybe a line drawing and a depth picture, and the prompt in English (for "
                            "the picture model) and Chinese. Use them to make the rendering with your picture tool, keeping the model's shapes "
                            "and the camera as in the picture. Read Only.")),
        tool("run_command",
             QStringLiteral("Runs Sophicfire commands as if typed on its command line: ONE COMMAND A LINE (separate commands with newlines), "
                            "each followed by its inputs separated by spaces: points as x,y,z, numbers, options as Name=Value or the option's "
                            "word, Enter to finish a command that keeps asking (Array, -Layer). Numbers are in the model's units (get_state "
                            "'units', usually millimeters). Examples: 'Circle 0,0,0 10'; 'Box 0,0,0 10,10,0 5' (corner, opposite corner, "
                            "height); 'Sphere 0,0,0 8' (centre, radius); 'Move 0,0,0 0,0,5' and 'Array 3 1 1 600 Enter' act on the selection "
                            "(select first); 'ChangeLayer New Walls' moves the selection to a new layer; '-Layer New Glass #4aa3df Color "
                            "Walls 200,200,200 Current Glass Enter' makes layers and sets their colours; 'ZoomExtents'; "
                            "'SDFNew Shape=Sphere 0,0,0 10'. find_commands looks names up. A command left waiting for input says so in "
                            "'prompt': continue it with send_input. Answers first with 'error: why' when the command failed or was cancelled, "
                            "then one line per new, changed and removed object (id, kind, size x y z), then the prompt and the history lines. "
                            "Each change is one undo step in Sophicfire. Modeling permission; file commands (Open, Save, Export ...) need Full, and those that write files (Save, Export ...) the user's yes too."),
             {{"command", prop("string", QStringLiteral("One or more lines of commands."))}}, {"command"}),
        tool("send_input",
             QStringLiteral("Gives the command that is waiting (see get_state's prompt) one input: text (a number, an option such as 'Shape=Box', "
                            "coordinates '1,2,3'; Enter is pressed after it unless enter=false), a key alone (Enter, Escape, Tab, Delete ...; Escape also stops a command that is computing), "
                            "or a click at a model point in a viewport, or part: a face or an edge by name or index ({\"id\": 3, \"face\": \"top\"} or "
                            "{\"id\": 3, \"edge\": \"side.north|top\"}, names and indices from list_faces / list_edges) for a command waiting for a face or an edge "
                            "(FilletEdge, MoveFace, ExtractSrf, DupEdge ...): as a click at the face's middle or the edge's midpoint, but "
                            "never the face next to it; a mesh's or SubD's face, edge or vertex the same way ({\"id\": 4, \"vertex\": 7}; "
                            "InsertEdge, ExtractMeshFaces, DeleteMeshFaces, mesh edge and vertex commands; a SubD command that collects "
                            "parts, such as Crease or Bevel, adds it to its picks: Enter when all are given); or feature: a solid's whole feature by its list_features number ({\"id\": 3, \"feature\": 2}: its faces to a command waiting for faces, its edges, such as a hole's rim for MoveHole, to one waiting for edges); or object: a whole object by id ({\"id\": 3}; a curve with {\"id\": 3, \"end\": "
                            "\"start\"} or \"end\" for the end it starts from) for a command waiting for a curve or for objects (Sweep1's "
                            "rail and cross-sections, ArrayCrv's path, Loft's curves, Project's surfaces ...): as a click on it, with no "
                            "view involved; objects a command collects can be given all at once with objects=[ids] (BooleanDifference's "
                            "cutters), then send_input key=Enter. A click whose "
                            "point the view does not show (behind it, off its edges, on a solid's face turned away) turns the view to it "
                            "for the click and turns it back after, and says so: the camera (one matched to a reference image) is kept "
                            "(card 39B2); part=, object= and feature= never move the view. Enter with no command waiting does nothing through MCP (it does not repeat the last "
                            "command: use run_command). Modeling permission."),
             {{"text", prop("string", QStringLiteral("Typed, then Enter."))},
              {"enter", prop("boolean", QStringLiteral("Press Enter after the text (default true)."))},
              {"key", prop("string", QStringLiteral("A key alone: Enter, Escape, Tab, Backspace, Delete, Up, Down, Left, Right, Space."))},
              {"click", point},
              {"view", view},
              // Batch 27A (docs/commands/mcp_ai_modeling.md): a face or an edge by index.
              {"part", QJsonObject{{"type", "object"},
                                   {"properties", QJsonObject{{"id", prop("integer", QStringLiteral("The object's id."))},
                                                              // Card 60A: by name too.
                                                              {"face", QJsonObject{{"type", QJsonArray{"integer", "string"}}, {"description", QStringLiteral("A face by name (list_faces' name or long_name: \"top\") or index.")}}},
                                                              {"edge", QJsonObject{{"type", QJsonArray{"integer", "string"}}, {"description", QStringLiteral("An edge by name (\"side.north|top\") or index (list_edges).")}}},
                                                              // Batch 29C: a mesh's or SubD's vertex.
                                                              {"vertex", QJsonObject{{"type", QJsonArray{"integer", "string"}}, {"description", QStringLiteral("A mesh's or SubD's vertex index (list_vertices), or a SubD's vertex@<id>.")}}},
                                                              // Batch 33A (docs/commands/ai_native_intents.md): where on the face.
                                                              {"at", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}},
                                                                                 {"description", QStringLiteral("With face: the point [x, y, z] on the face the click is at (left out: the face's middle), e.g. where RoundHole puts the hole.")}}}}},
                                   {"required", QJsonArray{"id"}},
                                   {"description", QStringLiteral("A face or an edge of a polysurface, mesh or SubD (or a mesh's or SubD's vertex) by name or index: id and face, edge or vertex.")}}},
              // Batch 32B (docs/commands/ai_native_features.md): a feature by its list_features number.
              {"feature", QJsonObject{{"type", "object"},
                                      {"properties", QJsonObject{{"id", prop("integer", QStringLiteral("The solid's id."))},
                                                                 {"feature", prop("integer", QStringLiteral("The feature's number (list_features)."))}}},
                                      {"required", QJsonArray{"id", "feature"}},
                                      {"description", QStringLiteral("A whole feature of a solid (list_features): a command waiting for faces gets its faces, one waiting for edges its edges (a hole's rim for MoveHole), as a click (one) or a box (several) gives them.")}}},
              // Batch 28A (docs/commands/mcp_ai_followups.md): a whole object by id.
              {"object", QJsonObject{{"type", "object"},
                                     {"properties", QJsonObject{{"id", prop("integer", QStringLiteral("The object's id (get_scene)."))},
                                                                {"end", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"start", "end"}},
                                                                                    {"description", QStringLiteral("For a curve: as a click near its start or its end (the end ArrayCrv and Sweep1 go from); left out: its middle.")}}}}},
                                     {"required", QJsonArray{"id"}},
                                     {"description", QStringLiteral("An object by id for a command waiting for a curve or for objects, as a click on it.")}}},
              // Batch 32D (docs/commands/ai_native_features.md): several objects in one call (BooleanDifference's cutters ...).
              {"objects", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}},
                                      {"description", QStringLiteral("Several objects by id for a command collecting objects (BooleanDifference's "
                                                                     "cutters, Loft's curves ...): each given as object= would, in order; then "
                                                                     "send_input key=Enter when all are given.")}}}}),
        tool("select", QStringLiteral("Selects objects by id (from get_scene or run_command), or by name (the whole name, any case) or "
                                      "tag (batch 32C: name_object gives them): mode set (only these, the default), add, remove, or "
                                      "none. ids=\"all\" is every object a click could pick (shown, not locked). Modeling permission."),
             // Batch 33C: "all" as well (the guides' select: "all"); any other value that is not a list is refused.
             {{"ids", QJsonObject{{"type", QJsonArray{"array", "string"}},
                                  {"items", QJsonObject{{"type", "integer"}}},
                                  {"description", QStringLiteral("Object ids (a list, from get_scene), or \"all\" (or \"none\": nothing selected, as mode none).")}}},
              {"mode", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"set", "add", "remove", "none"}}}},
              {"name", prop("string", QStringLiteral("The objects with this name (find_objects finds parts of names)."))},
              {"tag", prop("string", QStringLiteral("The objects with this tag."))}}),
        // Batch 27A (docs/commands/mcp_ai_modeling.md): faces and edges by index.
        tool("select_parts",
             QStringLiteral("Picks a polysurface's faces or edges by name or index (from list_faces / list_edges: faces=[\"top\", \"hole1.wall\"], "
                            "edges=[\"side.north|top\"]; names survive edits, indices do not), as the user's Ctrl+Shift "
                            "clicks do: mode set (only these, the default), add or remove. Faces and edges are picked one kind at a "
                            "time; the objects' selection is cleared. FilletEdge and ChamferEdge then start with the picked edges "
                            "(run_command 'FilletEdge Radius=2' rounds them at once, one undo step: no Enter more; without a size it waits for one); the gumball shows on picked faces, and Delete or "
                            "ExtractSrf take the picked faces at once. "
                            "A SubD's faces, edges or vertices (list_vertices) are picked the same way: Crease, Bevel, ExtrudeSubD, "
                            "MergeFaces ... start with them, and Move or the gumball moves them. A mesh's faces, edges or vertices "
                            "go to a command waiting for them (ExtractMeshFaces, DeleteMeshFaces ...) as a box over them would. "
                            "A command that does not take picked parts gets them with send_input part= while it waits. A wrong "
                            "index or name changes nothing and says so (a name gone since: the most similar part now, not taken). "
                            "Picked parts stay picked (the gumball and the part dots show in screenshots and overlays) until cleared: "
                            "mode=none, or an empty list (faces=[]), clears every picked part of every object; so do select mode=none "
                            "and send_input key=Escape with no command running (card 39B2). "
                            "A mesh's or SubD's parts by a condition (card 34C): where={\"z\": 0} (with kind=edges: the edges on the "
                            "ground), {\"loop\": 12}, {\"ring\": 12}, {\"boundary\": true}, {\"normal\": [1, 0, 0]}, {\"box\": ...}; "
                            "group=\"handle\" a named face group; mirror=\"x\" adds each part's partner across the plane. Modeling permission."),
             {{"id", prop("integer", QStringLiteral("The object's id."))},
              // Card 60A: names as well as indices.
              {"faces", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", QJsonArray{"integer", "string"}}}}, {"description", QStringLiteral("Faces by name (list_faces' name or long_name) or index.")}}},
              {"edges", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", QJsonArray{"integer", "string"}}}}, {"description", QStringLiteral("Edges by name (\"side.north|top\") or index (list_edges).")}}},
              // Batch 29C: a mesh's or SubD's vertices.
              {"vertices", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", QJsonArray{"integer", "string"}}}}, {"description", QStringLiteral("A mesh's or SubD's vertex indices (list_vertices), or a SubD's vertex@<id> names.")}}},
              {"mode", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"set", "add", "remove", "none"}},
                                   {"description", QStringLiteral("none (card 39B2), or an empty list with set: clears every picked part of every object (id not needed).")}}},
              // Card 34C (docs/commands/ai_freeform.md): by a condition, a group, and mirrored.
              {"where", whereProp},
              {"plane", planeProp},  // card 39H3
              {"loop", loopProp},
              {"kind", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"faces", "edges", "vertices"}}, {"description", QStringLiteral("With where, plane or mirror and no list: which parts (default faces; edges with loop).")}}},
              {"group", prop("string", QStringLiteral("A SubD's or mesh's face group (name_object faces=[...] name=...): its faces (edges, vertices: theirs)."))},
              // Card 39I (docs/commands/callout.md): a callout's scope.
              {"callout", prop("integer", QStringLiteral("A callout's number (callouts list): its scope picked (its faces or edges, found again after edits; a whole object; a region: the objects in it)."))},
              {"mirror", QJsonObject{{"description", QStringLiteral("Add each part's partner across this plane: \"x\", \"y\", \"z\" (square to that axis: its Symmetry plane, else the world plane when the object reaches across it, else its box centre; the answer says which; \"y:world\" or \"y:box\" chooses) or {\"origin\", \"normal\"}.")},
                                     {"anyOf", QJsonArray{QJsonObject{{"type", "string"}}, QJsonObject{{"type", "object"}}}}}}}),  // id: not with mode none (39B2)
        // Card 39I (docs/commands/callout.md): callouts, numbered notes in the scene (not objects).
        tool("callouts",
             QStringLiteral("The user's callouts: numbered notes put in the 3D scene (not objects), each with a point, a scope (faces, edges or "
                            "vertices of an object, found again after edits; a whole object; or a region: a sphere, a cage of control points, "
                            "a polyhedron) and a kind: change (to be changed), keep (do NOT touch what is in its scope), ask (a question). "
                            "op=list (default, Read Only): every callout with its number, kind, status (open / done), text, author, "
                            "anchor, scope as it is now (indices found again, or a note that a part is no longer there), what a region "
                            "holds now (inside_now), replies and the camera it was made from. Read them before changing the model; work "
                            "on the open ones; leave keep scopes as they are; when one is done, op=reply number=N done=true text=what you did. "
                            "op=add (Modeling): put your own, usually kind=ask, at=[x,y,z] or part={\"id\":3,\"face\":5} (edge, vertex, faces ...) "
                            "or id= (a whole object) or a region: sphere={\"centre\":[x,y,z],\"radius\":r}, box={\"min\":[..],\"max\":[..],\"plane\"?:"
                            "{origin,x,y}}, cage={\"plane\"?,\"size\":[dx,dy,dz],\"points\":[nx,ny,nz],\"degree\":1|3,\"control_points\"?:[...]} or "
                            "polyhedron={\"points\":[[x,y,z],...],\"faces\":[[i,j,k,...],...]} (closed, faces counterclockwise from outside); text=. "
                            "op=update number=N: kind, text (your own callouts only), done, at, a new region, move_points=[{\"index\":i,\"to\":[x,y,z]}], "
                            "to_points=true (a sphere turned into points). op=delete number=N: only callouts you put (the user's: reply done). "
                            "Each change is one undo step. select_parts callout=N picks a callout's scope."),
             {{"op", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"list", "add", "update", "reply", "delete"}}, {"description", QStringLiteral("list (default), add, update, reply or delete.")}}},
              {"number", prop("integer", QStringLiteral("The callout's number (update, reply, delete)."))},
              {"kind", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"change", "keep", "ask"}}, {"description", QStringLiteral("change, keep or ask (add: default ask).")}}},
              {"text", prop("string", QStringLiteral("The note (add, update) or the reply (reply)."))},
              {"done", prop("boolean", QStringLiteral("reply / update: marked done (true) or open again (false)."))},
              {"at", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"description", QStringLiteral("The point it points at, [x, y, z].")}}},
              {"id", prop("integer", QStringLiteral("add: a whole object as the scope."))},
              {"part", QJsonObject{{"type", "object"}, {"description", QStringLiteral("add: {\"id\": 3, \"face\": 5} (or edge, vertex, faces, edges, vertices: lists).")}}},
              {"sphere", QJsonObject{{"type", "object"}, {"description", QStringLiteral("A sphere region: {\"centre\": [x,y,z], \"radius\": r}.")}}},
              {"box", QJsonObject{{"type", "object"}, {"description", QStringLiteral("A box region: {\"min\": [x,y,z], \"max\": [x,y,z]} (in plane's coordinates when \"plane\": {origin, x, y} is given).")}}},
              {"cage", QJsonObject{{"type", "object"}, {"description", QStringLiteral("A cage region (control points as CageEdit's box cage): {\"plane\"?: {origin,x,y}, \"size\": [dx,dy,dz], \"points\": [nx,ny,nz] (2..6), \"degree\": 1|3, \"control_points\"?: [[x,y,z]...] (point (i,j,k) at (i*ny+j)*nz+k)}.")}}},
              {"polyhedron", QJsonObject{{"type", "object"}, {"description", QStringLiteral("A polyhedron region: {\"points\": [[x,y,z]...], \"faces\": [[i,j,k,...]...]}, closed.")}}},
              {"move_points", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "object"}}}, {"description", QStringLiteral("update: [{\"index\": i, \"to\": [x,y,z]}] the region's points (a polyhedron's or a cage's) moved.")}}},
              {"to_points", prop("boolean", QStringLiteral("update: a sphere region turned into about 26 points to edit freely."))}}),
        tool("push_face",
             QStringLiteral("Pushes a solid's faces (names or indices from list_faces: faces=[\"top\"]) along their outward normals by a distance (negative "
                            "pulls in), as dragging the gumball's normal arrow does: the neighbouring faces stretch to follow (fillets "
                            "too). boolean auto (the default): pushed out into another solid it joins it, pushed in through another "
                            "it carves it; none: only the faces move. One undo step. Answers the new box and the pushed faces' new "
                            "indices and names; the faces keep their names (indices may change). Several solids in one call: targets=[{id, faces, "
                            "distance (optional, else the call's)}, ...] instead of id and faces, pushed one after another (each its own "
                            "undo step; it stops at the first refused). Modeling permission."),
             {{"id", prop("integer", QStringLiteral("The solid's id."))},
              {"faces", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", QJsonArray{"integer", "string"}}}}, {"description", QStringLiteral("Faces by name (list_faces) or index.")}}},
              {"distance", prop("number", QStringLiteral("How far, in the model's units; positive out, negative in."))},
              {"boolean", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"auto", "none"}}, {"description", QStringLiteral("auto (default) or none.")}}},
              // Batch 32D (docs/commands/ai_native_features.md): several solids at once.
              {"targets", QJsonObject{{"type", "array"},
                                      {"items", QJsonObject{{"type", "object"},
                                                            {"properties", QJsonObject{{"id", prop("integer", QStringLiteral("A solid's id."))},
                                                                                       {"faces", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", QJsonArray{"integer", "string"}}}}}},
                                                                                       {"distance", prop("number", QStringLiteral("This solid's distance (else the call's)."))}}},
                                                            {"required", QJsonArray{"id", "faces"}}}},
                                      {"description", QStringLiteral("Several solids' faces in one call, instead of id and faces.")}}}},
             {"distance"}),
        tool("undo", QStringLiteral("Undoes the last change in Sophicfire (the user can redo it). Modeling permission.")),
        tool("redo", QStringLiteral("Redoes what was undone. Modeling permission.")),
        tool("set_camera", QStringLiteral("Sets a viewport's camera (eye, target, lens), or puts a saved named view on it: to frame a picture. Modeling permission."),
             {{"view", view}, {"eye", point}, {"target", point}, {"lens", prop("number", QStringLiteral("Lens in mm (35 mm equivalent)."))},
              {"named_view", prop("string", QStringLiteral("A saved named view's name."))}},
             {"view"}),
    };
}

// Batch 27D (docs/commands/mcp_ai_modeling.md): the node editor, node guides and Python scripts.
QJsonArray withNodeTools(QJsonArray list)
{
    const QJsonObject idProp = prop("integer", QStringLiteral("A node's id (from the answers)."));
    QJsonObject value{{"description", QStringLiteral("set: the value as typed: a number, text, a point '1,2,3', Yes/No; several separated by ';' (or a JSON list).")}};
    QJsonObject ops{{"type", "string"},
                    {"enum", QJsonArray{"open", "state", "kinds", "add", "set", "connect", "disconnect", "remove", "move", "preview", "select",
                                        "group", "pick", "undo", "redo", "bake", "save", "load", "stop", "close", "prop", "modifier", "script",
                                        "progress", "cancel", "limits", "profile", "find", "problems", "data", "watch", "freeze", "handles", "pickpoints",
                                        "wedge", "save_tool", "tool_inputs", "loop_storyboard", "loop_round", "ui", "physics", "image"}},
                    {"description", QStringLiteral("What to do (see the tool's description).")}};
    // Batch 30D: the description says how a tree against a plain list multiplies the runs.
    list.append(tool(
        "nodes",
        QStringLiteral(
            "Works Sophicfire's node editor: parametric graphs (like Grasshopper) whose nodes compute geometry from numbers and other "
            "geometry; change a number and everything after it follows. ops: open (show the editor and the graph), state (the "
            "graph), kinds filter= (kinds by words; nodes_kinds is better), add kind= [x y] (gives the new node's id and ports), "
            "set id port value (an input's own value, used when no link feeds it), connect from out to in [mods] [add] (an output to an input; "
            "it replaces the input's links, add=true keeps them: several links join in wiring order, lists into one list; mods=graft or flatten sets that input's modifiers in the same step, so the pairing is never computed "
            "without them), disconnect to in, remove id (or ids, several), move id x y, preview id (or ids, several in one step) on (shown in the viewports; preview mode=selected draws only the selected nodes' results, mode=all every node's own preview again), "
            "freeze ids on=true|false (a frozen node keeps the result it has and is not computed again when what feeds it changes, so a slow part stays put while you change the rest; state marks it frozen; on=false computes it again), "
            "select ids, group ids name, pick id (a Pick from Model node takes the objects selected in the model), "
            "pickpoints id (a Pick Points node, pt.pick: points picked on its Geometry input without baking; indices=[..] (its candidates: "
            "points, curve ends and kinks, vertices; list=true lists them), near_points=[[x,y,z],..] (the candidate nearest each), on_points=[[x,y,z],..] "
            "(the nearest point on the curves, surfaces, meshes), region={mode:BelowZ|InBox|NearGeometry|LowestN|HighestN, z, tolerance, "
            "corner_a, corner_b, distance, count, plane_z} (the candidates the rule takes); mode=set|add|remove, clear=true; no arguments: "
            "reads the picks back. On a Points by Region node, pt.pick.region, region= sets its rule. Anchors for a physics graph: "
            "Points by Region BelowZ into Anchor's Point), undo, redo "
            "(the graph's own), bake [ids] [out] (the previewed geometry, or these nodes', becomes model objects; one undo step; "
            "out=Cells bakes only that output, and the answer says how many each output had), "
            "stop, close, prop id key value (a node's setting; an unknown key is refused), modifier id side=in|out port mods "
            "(graft, flatten, simplify, reverse, applied in the order given: flatten,graft gives every item a branch of its own; "
            "set them before connecting), save path / load path (.dnnodes; Full permission; save asks the user, load only when it has script or file nodes), "
            "save_tool command=Name [name= name_zh= description= menu=Tools toolbar=true live=false inputs=[node ids] names={id: name}] (the graph "
            "becomes a command of its own, kept in the user's asset library: its Pick from Model nodes ask for objects, its Number, Slider, "
            "Boolean and Value List nodes and inputs with fixed values become options Name=Value; run it with run_command, describe_command "
            "shows it. Any other input of any node, also inside a subnet, is made an option by naming it: expose=[{\"node\": 7, \"port\": "
            "\"Factor\", \"name\": \"Scale\", \"min\": 0.1, \"max\": 10, \"help\": \"how many times larger\"}] (\"node\": \"9/3\" is node 3 inside "
            "subnet 9), no value node needed; help={\"Height\": \"...\"} and ranges={\"Height\": [0, 50]} for options by name (a value outside "
            "its range is refused, never clamped); outputs=[{\"node\": 12, \"port\": \"Area\", \"name\": \"Area\"}] is what the tool reports: "
            "each run answers \"Area = 5400; ...\", and a live result (Live=Yes) keeps them current (get_object made_by.history.tool, "
            "set_history_value by an option's name). tool_inputs lists what the graph offers: options by themselves, what expose= can name, "
            "what outputs= can report with the values now), ui action=get|auto|set|add|remove|move|edit|clear|open|value|click|pick [tool=Name] (card 72A: the graph's own "
            "window, so the user works it without the node editor and a tool's panel: containers column, columns, tabs/tab, group; controls "
            "slider, number, dropdown, toggle, colour, file, pick, button bound to node= [port=]; results value, text, table, chart, view3d; "
            "get lists the layout, its items' ids and values; add entry={\"type\":\"slider\",\"node\":3,\"min\":0,\"max\":20} parent= index=; "
            "edit target=u4 fields={...}; value target=u4 value=8 computes the window's graph and answers its results), script id code (a Script node's "
            "Python; Full, asked), image [path] [format=png|svg|pdf] [scale=2|width=] [scope=all|selected|group:NAME|ids] (a picture of the graph in full detail whatever the editor's zoom: every port's name and value, slider values, frame notes, each wire's input end marked; a PNG also comes back as an image; no path: a temporary file, Read Only). An edit (set, connect, disconnect, remove, prop ...) answers only the nodes it touched (computed again, an error come or gone) with warnings (a set on a linked input, types that do not convert, the link a connect replaced); full=true lists every node. Nodes are taken by id, by name (add name=, build) or by their kind's name when one node has it; ports in any case. Answers list each node on a line: id, kind, inputs 'Name:Type = value' or 'Name:Type <- "
            "3.Points' (fed by node 3's output Points), outputs 'Name:Type xN: first values', and any error. Lists flow "
            "item by item: a node given 5 points runs 5 times; a node that gives a list on each run (Divide Curve on 6 curves) "
            "puts each run's list in a branch of its own ({0;0} ... {0;5}), and a run that cannot compute leaves an empty item "
            "so lists stay in step. A JSON list as value gives one value per element ([\"{0;0;4}\", \"{0;?;4}\"]). A tree of several branches against one plain list runs once per "
            "branch for every item of the list (5 branches x 25 numbers -> 125 runs, and the node warns): Flatten the tree's "
            "input (modifier) to pair them one to one. Limits: a node that would make more than 100,000 results, a recompute that "
            "would hold more than 20,000 objects, a node taking Sophicfire above 2 GB or running over 60 s stops with an error saying "
            "what it would have made and how to fix the graph; limits [runs objects memory_mb seconds] reads or sets them. An answer "
            "waits for the graph to compute at most wait_s seconds (default 60): then it says computing and progress; ask progress "
            "(not waiting) or cancel (stops it; Esc in the editor). Slow? profile first: profile [top=20] gives the latest pass's "
            "node_ms (the computed nodes' times together) and wall_ms (by the clock; much more than node_ms means the time went "
            "between nodes, not into them), then the slowest nodes one a line (id, kind, name, ms, percent of the graph's time, "
            "items, the subnet it is in; earlier_pass: not computed again in the latest pass). describe_node KIND tells how a kind "
            "is used, with an example graph. After changing the graph, look at problems first: problems lists every node that "
            "failed or warns (inside subnets too), upstream first (fix the first ones first), each with its reasons, the nodes "
            "feeding it (upstream) and the problems upstream of it (upstream_problems). find query= [limit=50] finds nodes by "
            "name (English or Chinese), kind, id or an input's value, inside subnets too (subnet: where), each as state gives "
            "it. state gives only an output's first items: data id port [side=out|in] [offset=0] [count=100] reads all of it, "
            "page by page (at most 500 items a page; items, next_offset), each item as it is (numbers, points [x,y,z], text; "
            "geometry: kind, bbox, size and id when it is a model object). watch id port [side] on=true|false pins a bubble "
            "with the value beside the port on the canvas, so the user sees where you look (at most 12). handles [id] lists the "
            "handles the user drags in the viewports (a node's, or those shown for the selected nodes): handle, shape (arrow, ring, "
            "angle, point, vector, plane), input, value, grip [x,y,z], and set: the op=set (id, port) that changes the same value "
            "(a slider's Value when a slider feeds it; X, Y, Z of a point node); prop key=handles.arrows value=\"Height:z\" gives a "
            "number input an arrow, handles.pin=1 shows a node's handles unselected. "
            "wedge action=... tries many variants of the graph and compares them (card 44E): define params=[{id, values}] "
            "(sliders, numbers, integers, booleans; values a list [10,20,30] or text '10..30:5' / '10..30 step 5' / 'yes,no') "
            "metrics=[{id, out, summary=first|sum|mean|min|max|count, goal=max|min, label}] (a yes/no list with summary=mean is a "
            "pass rate) [show=[ids] context=[ids]: what the thumbnails draw] [mode=all|random sample seed cap] makes (or, with id, "
            "changes) a Wedge node; state gives the count, how many are cached and a time estimate; run [wait_s] computes every "
            "combination (or the seeded sample, at most cap) in the background, reading the cache first, and answers the table "
            "(rows sorted by sort=<metric label>, limit) with the best per metric; results reads it again; apply variant=<n> or "
            "best=<metric label> writes its values into the graph (one undo step); export [format=png,svg,pdf,csv] writes the "
            "comparison sheet and table and gives the files; window shows the Wedge window and gives a picture of it; clear "
            "forgets the cached variants; stop. Loops (card 72B): a loop.start and a loop.end, the end's Loop input wired from the "
            "start's Loop output, run the nodes between them again round after round (streams A, B ...: set Streams on both; Rounds, "
            "Until, Max Seconds, Keep on the end); answers list loops: one line per Loop End with its rounds and why it stopped "
            "(rounds, until, max rounds, time, error: after round N); stop stops a long one. loop_storyboard id=<loop end> [stream=A] "
            "[limit=8] [replace=true] draws the rounds it kept (Keep true) from one view into the storyboard's frames. Card 77J: Tolerance "
            "on the end (> 0) stops the loop by itself once a round moves nothing more than it (settled: after round N); Stop keeps "
            "the rounds done (stopped: after round N); loop_round [id=<loop end>] round=r makes the nodes inside show round r (0: the "
            "first) and answers their values. Physics (card 72D): "
            "physics id=<phys.live node> action=play|pause|reset|status|step|grab|release: step [steps=100] [seconds=30] runs that many "
            "solver iterations now; grab near=[x,y,z] (or particle=i) target=[x,y,z] [keep=true: another hand] [steps=N] pulls the nearest "
            "particle there (the rest follow); release [index=k]; every answer gives residuals (per goal kind: goals, max, mean, "
            "in the goal's own measure), worst_residual, grabs and stopped_by (rest, steps, time, stop, diverged). Modeling permission "
            "(state, kinds, progress, profile, find, problems, data and handles: Read Only)."),
        {{"op", ops},
         {"id", idProp},
         {"ids", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}}},
         {"kind", prop("string", QStringLiteral("add: the node kind's key, e.g. 'crv.divide.length' (nodes_kinds finds them)."))},
         {"x", prop("number", QStringLiteral("add, move: place on the canvas."))},
         {"y", prop("number", QStringLiteral("add, move: place on the canvas."))},
         {"port", prop("string", QStringLiteral("set, modifier: the input's (or output's) name."))},
         {"value", value},
         {"from", prop("integer", QStringLiteral("connect: the node the link comes from."))},
         {"out", prop("string", QStringLiteral("connect: its output's name; bake: the one output to bake (e.g. 'Cells'), others left out."))},
         {"to", prop("integer", QStringLiteral("connect, disconnect: the node the link goes into."))},
         {"in", prop("string", QStringLiteral("connect, disconnect: its input's name."))},
         {"add", prop("boolean", QStringLiteral("connect: keep the input's links and add this one after them."))},
         // Card NODEAI (docs/commands/nodes_for_ai.md): an edit answers only the nodes it touched; full=true every node.
         {"full", prop("boolean", QStringLiteral("set, connect, disconnect, remove, prop, modifier ...: the answer lists every node of the graph, "
                                                 "not only the ones the edit touched (computed again, an error come or gone). state: every node of "
                                                 "a graph of more than 60 nodes too."))},
         {"on", prop("boolean", QStringLiteral("preview: show it or not."))},
         {"name", prop("string", QStringLiteral("group: its name."))},
         {"key", prop("string", QStringLiteral("prop: the setting's key."))},
         {"side", prop("string", QStringLiteral("modifier: in or out."))},
         {"mods", prop("string", QStringLiteral("modifier, connect: e.g. 'graft' or 'flatten,simplify' (empty: none); on connect, the input's."))},
         // Card N-A (docs/commands/node_editor_gh.md): how long an answer waits for the compute, and the limits.
         {"wait_s", prop("number", QStringLiteral("How many seconds the answer waits for the graph to compute (default 60, at most 600; 0: not at all)."))},
         {"runs", prop("integer", QStringLiteral("limits: results one node may make (default 100000)."))},
         {"objects", prop("integer", QStringLiteral("limits: geometry objects one recompute may hold (default 20000)."))},
         {"memory_mb", prop("number", QStringLiteral("limits: a node taking Sophicfire above this many MB stops (default 2048)."))},
         {"seconds", prop("number", QStringLiteral("limits: seconds one node may compute (default 60)."))},
         {"path", prop("string", QStringLiteral("save, load: a .dnnodes file. image: where the picture goes (left out: a temporary file; "
                                                "outside the temporary folder needs Full and the user's yes)."))},
         {"code", prop("string", QStringLiteral("script: a Script node's Python code."))},
         {"filter", prop("string", QStringLiteral("kinds: words to look for."))},
         // Batch 33C: query as well (nodes_kinds calls it so).
         {"query", prop("string", QStringLiteral("kinds: the same as filter (as nodes_kinds names it)."))},
         // Card 44E: wedge.
         {"action", prop("string", QStringLiteral("wedge: define, state, run, results, apply, options (variants=[numbers] group=: baked as design options, card 51C), export, window, clear, stop. ui (card 72A): get, inputs, auto, set, add, remove, move, edit, clear, open, value, click, pick, state, close."))},
         {"params", QJsonObject{{"type", "array"}, {"description", QStringLiteral("wedge define: [{\"id\": 3, \"values\": [10, 20, 30]}] or values '10..30:5'.")}}},
         // Card 51C: wedge action=options.
         {"variants", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}, {"description", QStringLiteral("wedge options: the variants' numbers from the results (default all) baked as design options V03 ... (design_options compares them).")}}},
         {"group", prop("string", QStringLiteral("wedge options: the design option group they go into (default Wedge)."))},
         {"metrics", QJsonObject{{"type", "array"}, {"description", QStringLiteral("wedge define: [{\"id\": 9, \"out\": \"Pass\", \"summary\": \"mean\", \"goal\": \"max\", \"label\": \"pass rate\"}].")}}},
         {"show", QJsonObject{{"type", "array"}, {"description", QStringLiteral("wedge define: the nodes whose geometry the thumbnails draw (default every previewed node).")}}},
         {"context", QJsonObject{{"type", "array"}, {"description", QStringLiteral("wedge define: nodes drawn faint as context in the thumbnails.")}}},
         {"mode", prop("string", QStringLiteral("wedge: all (every combination) or random (a seeded sample). pickpoints: set (default), add or remove."))},
         {"sample", prop("integer", QStringLiteral("wedge random: how many variants."))},
         {"seed", prop("integer", QStringLiteral("wedge random: the seed (the same seed, the same sample)."))},
         {"cap", prop("integer", QStringLiteral("wedge: never more variants than this in a run (default 200)."))},
         {"variant", prop("integer", QStringLiteral("wedge apply: the variant's number from the results."))},
         {"best", prop("string", QStringLiteral("wedge apply: the best variant of this metric (its label)."))},
         {"sort", prop("string", QStringLiteral("wedge results: sort the rows by this metric (best first)."))},
         // Card 71F: save_tool.
         {"command", prop("string", QStringLiteral("save_tool: the tool's command name (letters, digits and _, starting with a letter)."))},
         {"name_zh", prop("string", QStringLiteral("save_tool: the tool's Chinese name."))},
         {"description_zh", prop("string", QStringLiteral("save_tool: what it does, in Chinese."))},
         {"icon", prop("string", QStringLiteral("save_tool: a built-in icon's id (solid.box ...); default generated (drawn from its name)."))},
         {"menu", prop("string", QStringLiteral("save_tool: the menu it is listed in (Tools, Solid ... or menu.tools); default none."))},
         {"toolbar", prop("boolean", QStringLiteral("save_tool: on the Node Tools toolbar (default true)."))},
         {"live", prop("boolean", QStringLiteral("save_tool: results kept live by default (Live=Yes)."))},
         {"names", QJsonObject{{"type", "object"}, {"description", QStringLiteral("save_tool: own names for inputs, {\"<node id>\": \"Height\"}.")}}},
         // Card TOOL-IF (docs/commands/tool_interface.md).
         {"expose", QJsonObject{{"type", "array"},
                                {"items", QJsonObject{{"type", "object"}}},
                                {"description", QStringLiteral("save_tool: inputs of any node made options by naming them, [{\"node\": 7, \"port\": \"Factor\", "
                                                               "\"name\": \"Scale\", \"min\": 0.1, \"max\": 10, \"help\": \"how many times larger\"}]; "
                                                               "\"node\": \"9/3\" is node 3 inside subnet 9. The input must not be linked and holds a number, a "
                                                               "whole number, yes / no or a text (tool_inputs lists them).")}}},
         {"help", QJsonObject{{"type", "object"}, {"description", QStringLiteral("save_tool: a line on what an option does, by its name: {\"Height\": \"how far up\"}.")}}},
         {"ranges", QJsonObject{{"type", "object"}, {"description", QStringLiteral("save_tool: a number option's range, by its name: {\"Height\": [0, 50]} (null for a side without a limit). A value outside it is refused.")}}},
         {"outputs", QJsonObject{{"type", "array"},
                                 {"items", QJsonObject{{"type", QJsonArray{"object", "integer"}}}},
                                 {"description", QStringLiteral("save_tool: what the tool reports after each run, [{\"node\": 12, \"port\": \"Area\", \"name\": "
                                                                "\"Area\", \"help\": \"...\"}] (a node id alone: its first output). A result that only feeds a "
                                                                "reported node (a Volume node) is still added.")}}},
         {"auto_inputs", prop("boolean", QStringLiteral("save_tool: false leaves out the options the graph gives by itself (value nodes), keeping only inputs=[...] and expose=[...]; default true."))},
         {"limit", prop("integer", QStringLiteral("wedge results: at most this many rows (default 30); loop_storyboard: at most this many frames (default 8)."))},
         // Card 72B: loop_storyboard.
         {"stream", prop("string", QStringLiteral("loop_storyboard: the stream whose kept rounds are drawn (A, B ...; default A)."))},
         {"replace", prop("boolean", QStringLiteral("loop_storyboard: replace a storyboard that already has frames (one undo step)."))},
         // Card 77F: loop_round's round was not offered, so every call was refused ("does not know the argument round").
         {"round", prop("integer", QStringLiteral("loop_round: which round the nodes inside the loop show (0: the first)."))},
         // Card 72A: ui.
         {"entry", QJsonObject{{"type", "object"}, {"description", QStringLiteral("ui add: the item to add, {\"type\": \"slider\", \"node\": 3, \"label\": \"Height\", \"min\": 0, \"max\": 20}.")}}},
         {"layout", QJsonObject{{"type", "object"}, {"description", QStringLiteral("ui set: the whole layout, {\"title\": ..., \"root\": {\"type\": \"column\", \"items\": [...]}}.")}}},
         {"fields", QJsonObject{{"type", "object"}, {"description", QStringLiteral("ui edit: the item's fields to change (label, min, max, step, collapsed ...); without target the layout's title, width, height.")}}},
         {"parent", prop("string", QStringLiteral("ui add / move: the container's id (default the root)."))},
         {"tool", prop("string", QStringLiteral("ui: a node tool's window instead of the node editor graph's."))},
         {"title", prop("string", QStringLiteral("ui auto / edit: the window's title."))},
         // Card 72D: physics grab / step.
         {"steps", prop("integer", QStringLiteral("physics step (or grab): how many solver iterations to run now (default 100)."))},
         {"near", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"description", QStringLiteral("physics grab: [x,y,z]: grab the particle nearest this point.")}}},
         {"particle", prop("integer", QStringLiteral("physics grab: the particle's number (instead of near)."))},
         {"keep", prop("boolean", QStringLiteral("physics grab: add a hand, keeping the others."))},
         // Merge of 72A and 72D: target and index serve both ops.
         {"target", QJsonObject{{"type", QJsonArray{"string", "array"}}, {"description", QStringLiteral("ui: the item's id (u4) to edit, remove, move, set or click. physics grab: [x,y,z], where the hand pulls the particle.")}}},
         {"index", prop("integer", QStringLiteral("ui add / move: the place in the container (default last). physics release: the hand to let go (default all)."))},
         {"format", prop("string", QStringLiteral("wedge export: png, svg, pdf, csv (several with ','). image: png (default), svg or pdf."))},
         // Card NODEIMG (docs/commands/node_image_export.md): a picture of the graph.
         {"scale", prop("number", QStringLiteral("image: PNG pixels per canvas unit (default 2; 1, 2 or 4)."))},
         {"width", prop("integer", QStringLiteral("image: the PNG's width in pixels instead of scale (100 to 16000)."))},
         {"scope", prop("string", QStringLiteral("image: all (default), selected, group:NAME (a comment frame's title or number), or ids with ids=[...]."))},
         {"margin", prop("number", QStringLiteral("image: canvas units around what is drawn (default 40)."))},
         {"inline", prop("boolean", QStringLiteral("image: also give a PNG back as an image (default true)."))},
         {"max_width", prop("integer", QStringLiteral("image: the widest the PNG given back may be (default 1600; the file keeps its own size)."))},
         // Card NPICK: pickpoints' arguments.
         {"indices", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}, {"description", QStringLiteral("pickpoints: the candidates to pick, by their index (list=true lists them).")}}},
         {"near_points", QJsonObject{{"type", "array"}, {"description", QStringLiteral("pickpoints: [[x,y,z], ...]: the candidate nearest each point is picked.")}}},
         {"on_points", QJsonObject{{"type", "array"}, {"description", QStringLiteral("pickpoints: [[x,y,z], ...]: the nearest point on the input's curves, surfaces, meshes is picked (it follows them).")}}},
         {"region", QJsonObject{{"type", "object"}, {"description", QStringLiteral("pickpoints: {mode: BelowZ|InBox|NearGeometry|LowestN|HighestN, z, tolerance, corner_a, corner_b, distance, count, plane_z}.")}}},
         {"list", prop("boolean", QStringLiteral("pickpoints: list the candidates (index and point, the first 500)."))},
         {"clear", prop("boolean", QStringLiteral("pickpoints: take every pick off first."))}},
        {"op"}));
    list.append(tool("nodes_kinds",
                     QStringLiteral("Finds node kinds by words (English: 'divide curve', 'cylinder', 'range', 'move'); gives each kind's key (for nodes "
                                    "add), name, category, inputs and outputs with their types, its one line and whether describe_node has a "
                                    "guide with an example. Read Only."),
                     {{"query", prop("string", QStringLiteral("Words to look for."))},
                      // Batch 33C: filter as well (the nodes tool's op=kinds calls it so).
                      {"filter", prop("string", QStringLiteral("The same as query (as nodes op=kinds names it)."))},
                      {"limit", prop("integer", QStringLiteral("At most this many (default 20)."))},
                      // Card 44F: the table of the most used kinds by task.
                      {"common", prop("boolean", QStringLiteral("true: the most used kinds by task (points, planes, curves, lists ...) and the "
                                                                 "concept words naming one kind exactly, in one table; no query needed."))}}));
    list.append(tool("describe_node",
                     QStringLiteral("How to use one node kind: what it does, its inputs and outputs (type, default, what each is), and a small "
                                    "example graph as nodes calls with what it gives; kinds=[...] gives several in one call. Read Only."),
                     {{"kind", prop("string", QStringLiteral("The kind's key ('crv.divide.length') or name ('Divide by Length')."))},
                      {"kinds", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}},
                                            {"description", QStringLiteral("Several kinds at once (card 58A), each answered in turn.")}}}}));
    list.append(tool("run_script",
                     QStringLiteral("Runs a Python 3 script in Sophicfire's script runner and answers what it printed and how it ended. The script "
                                    "works Sophicfire through the module dnurbs (import dnurbs; dnurbs.command('Box 0,0,0 10,10,0 5') runs a line and waits, "
                                    "dnurbs.scene() lists the objects, dnurbs.state(), dnurbs.history(n), dnurbs.request({...}) any control request) and can do anything a program can. Full "
                                    "permission only, and the user is asked each time in Sophicfire; prefer run_command and nodes."),
                     {{"language", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"python"}}}},
                      {"code", prop("string", QStringLiteral("The script."))},
                      {"timeout", prop("integer", QStringLiteral("Seconds to wait before stopping it (default 120, at most 600)."))}},
                     {"code"}));
    return list;
}

// Batch 31A (docs/commands/ai_native_plan_check.md): plan, a list of calls previewed on a copy of the model or run as one
// undo step.
QJsonArray withPlanTool(QJsonArray list)
{
    QJsonObject num{{"type", "number"}};
    QJsonObject vec{{"type", "array"}, {"items", num}, {"minItems", 3}, {"maxItems", 3}};
    QJsonObject expect{
        {"type", "object"},
        {"properties",
         QJsonObject{{"new", prop("integer", QStringLiteral("How many new objects the call makes."))},
                     {"changed", prop("integer", QStringLiteral("How many objects it changes."))},
                     {"removed", prop("integer", QStringLiteral("How many it removes."))},
                     {"id", prop("integer", QStringLiteral("Check this object (or \"$N\") instead of the call's new ones (or, none new, its changed ones)."))},
                     {"kind", prop("string", QStringLiteral("Each checked object's kind: Brep, Extrusion, Mesh, SubD, NurbsCurve ..."))},
                     {"closed", prop("boolean", QStringLiteral("Each one closed (a solid) or not."))},
                     {"valid", prop("boolean", QStringLiteral("Each one valid or not."))},
                     {"size", QJsonObject{{"type", "array"}, {"items", num}, {"description", QStringLiteral("The size x, y, z of the box round them (model units).")}}},
                     {"min", QJsonObject{{"type", "array"}, {"items", num}, {"description", QStringLiteral("The box's lowest corner.")}}},
                     {"max", QJsonObject{{"type", "array"}, {"items", num}, {"description", QStringLiteral("The box's highest corner.")}}},
                     {"volume", prop("number", QStringLiteral("Their volume (closed ones), within tol or 0.1%."))},
                     {"area", prop("number", QStringLiteral("Their area, within tol or 0.1%."))},
                     {"tol", prop("number", QStringLiteral("How far size, min and max may be off (default 0.01)."))}}},
        {"description", QStringLiteral("What the call should do; a field that does not hold fails the call (dry_run: told; run: all taken back).")}};
    QJsonObject call{{"type", "object"},
                     {"properties", QJsonObject{{"tool", prop("string", QStringLiteral("The tool: run_command, send_input, select, select_parts, push_face, nodes, set_camera, "
                                                                                        "run_script, or a reading tool (get_scene, get_object, list_faces ...)."))},
                                                {"arguments", QJsonObject{{"type", "object"}, {"description", QStringLiteral("Its arguments, as the tool takes them alone (or put them beside tool).")}}},
                                                {"expect", expect}}},
                     {"required", QJsonArray{"tool"}}};
    list.append(tool(
        "plan",
        QStringLiteral(
            "Runs a list of calls as one: the same calls as the single tools take ({\"tool\": \"run_command\", \"command\": \"Box "
            "0,0,0 40,20,0 6\"}, {\"tool\": \"select\", \"ids\": [\"$1\"]}, {\"tool\": \"send_input\", \"key\": \"Enter\"} ...), "
            "in order. \"$N\" in a later call is call N's first new object's id (\"$N.1\" its second), also as a word in a command. "
            "mode dry_run (the default): run on a copy of the model and taken back, the user's model, window and undo history "
            "unchanged; answers each call's result (new, changed and removed objects with their sizes, error: with the call and "
            "why, expect not met); a call that needs the user (a file command, run_script, nodes save/load/script) is told, not "
            "run. mode run: done for real as ONE undo step (undo once takes the whole plan back; the history shows '[AI] plan: "
            "…'); a call that fails, an expect not met, or a command left waiting at the end takes every call back, and the "
            "answer says which call and why. Each call may carry expect ({\"new\": 1, \"kind\": \"Brep\", \"closed\": true, "
            "\"size\": [40, 20, 6], \"tol\": 0.01}). Ids made in a dry run are the ids the same run makes next. Preview first, "
            "then run. Modeling permission (steps that need Full ask the user as usual in a run)."),
        {{"calls", QJsonObject{{"type", "array"}, {"items", call}, {"minItems", 1}, {"maxItems", 100}, {"description", QStringLiteral("The calls in order (at most 100).")}}},
         {"mode", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"dry_run", "run"}}, {"description", QStringLiteral("dry_run (default): preview on a copy; run: for real, one undo step.")}}}},
        {"calls"}));
    // Card 60C (docs/commands/batch60_ai_reliability.md): batch, command lines done together or not at all. A tool of its
    // own rather than run_command commands=[...]: run_command answers one command's changes and what is waiting, a batch
    // answers per command and is one undo step; and rather than plan's mode=run: a batch runs for real by default, takes
    // command lines only, counts by command (inputs given inline), and says the revision it rolled back to. It runs on
    // plan's own machinery (the window's plan begin / end), so the undo step and the taking back are the same.
    QJsonObject inputItem{{"description", QStringLiteral("An input the command waits for: text typed (\"10\", \"0,0,5\", \"Enter\"), or "
                                                         "send_input's arguments ({\"key\": \"Enter\"}, {\"object\": {\"id\": 3}}, "
                                                         "{\"part\": {\"id\": 3, \"edge\": 2}}).")}};
    QJsonObject commandItem{
        {"description", QStringLiteral("A command line (\"Box 0,0,0 40,20,0 6\"), or {\"command\": line, \"inputs\": [...]} for one "
                                       "that waits for input after its line.")},
        {"type", QJsonArray{"string", "object"}},
        {"properties", QJsonObject{{"command", prop("string", QStringLiteral("The command line."))},
                                   {"inputs", QJsonObject{{"type", "array"}, {"items", inputItem},
                                                          {"description", QStringLiteral("What it waits for, in order.")}}}}}};
    list.append(tool(
        "batch",
        QStringLiteral(
            "Runs command lines in order as ONE undo step, all or nothing: {\"commands\": [\"Box 0,0,0 40,20,0 6\", \"Move 0,0,0 0,0,10\", "
            "...]} (at most 500 lines, 1000 with their inputs). All succeed: one undo step ('[AI] batch: Box, Move ...'), undo once takes it all back. Any fails (an error, "
            "or a command left waiting for input): every command is taken back, the model, its undo history and its revision "
            "as they were before the batch, and the answer says which command failed (its number and line), why, and the revision it is back at. "
            "stop_on_error=false: a failed command is noted and the rest run on; what the others did is kept as one undo step and the "
            "answer lists each command's result (ok, or failed and why). A "
            "command that asks for more after its line is given its inputs inline: {\"command\": \"Polyline\", \"inputs\": "
            "[\"0,0,0\", \"10,0,0\", \"Enter\"]}; one left waiting without them fails the batch (nothing is asked of the "
            "user). Commands work on what the previous ones left selected (SelLast selects what the last one made). "
            "dry_run=true: run on a copy and taken back, each command's result reported. Undo and Redo are not taken (a batch "
            "is one step; undo it afterwards). For tools other than commands (select by id, push_face, \"$N\" ids, expect "
            "checks) use plan. Modeling permission."),
        {{"commands", QJsonObject{{"type", "array"}, {"items", commandItem}, {"minItems", 1}, {"maxItems", int(kBatchMaxLines)},
                                  {"description", QStringLiteral("The command lines in order (at most 500; 1000 with their inputs).")}}},
         {"dry_run", prop("boolean", QStringLiteral("true: run on a copy and taken back (the model unchanged); default false: for real."))},
         {"stop_on_error", prop("boolean", QStringLiteral("default true: the first command that fails stops the batch and everything is taken back. "
                                                          "false: it is noted and the rest run on; the others' work is kept and each command's result listed."))}},
        {"commands"}));
    return list;
}

// ---- Batch 31B (docs/commands/ai_native_plan_check.md): the check tool -------------------------------------------
// Checks answered with pass / fail and numbers, so a client checks its result before handing it in. Read only: the
// window answers it (cmd "check", core/ModelCheck.h). Its definition, its instructions paragraph and its answer's text.
QJsonObject checkTool()
{
    QJsonObject idList{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}};
    QJsonObject ids = idList, against = idList;
    ids["description"] = QStringLiteral("The objects to check (get_scene); left out: every object shown.");
    against["description"] = QStringLiteral("clearance: the other group; left out: the pairs among ids.");
    QJsonObject point{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}, {"minItems", 3}, {"maxItems", 3}};
    QJsonObject expectOne{{"type", "object"},
                          {"description", QStringLiteral("A requirement, as a plan step's expect: id (left out: each object), kind, closed, valid, "
                                                         "size [x,y,z] (the box), min, max, centre, volume, area, length, radius, faces, edges; "
                                                         "tol for lengths (default 10 x the model's tolerance), rel_tol for volume and area "
                                                         "(default 0.001).")}};
    QJsonObject expect{{"description", QStringLiteral("One requirement or a list of them.")},
                       {"anyOf", QJsonArray{expectOne, QJsonObject{{"type", "array"}, {"items", expectOne}}}}};
    QJsonObject symOrigin = point, symNormal = point;
    symOrigin["description"] = QStringLiteral("A point on the plane (default: the objects' box centre).");
    symNormal["description"] = QStringLiteral("The plane's normal (instead of plane).");
    QJsonObject symmetry{{"description", QStringLiteral("The symmetry check's mirror plane goes HERE (symmetry=\"x\", not plane=; plane= is "
                                                        "taken as it too): 'x', 'y' or 'z' (the plane across that axis, through the objects' box "
                                                        "centre: 'x' is the YZ plane), or {plane, origin, normal}.")},
                         {"anyOf", QJsonArray{QJsonObject{{"type", "string"}},
                                              QJsonObject{{"type", "object"},
                                                          {"properties", QJsonObject{{"plane", QJsonObject{{"type", "string"}}},
                                                                                     {"origin", symOrigin},
                                                                                     {"normal", symNormal}}}}}}};
    QJsonObject checks{{"type", "array"},
                       {"items", QJsonObject{{"type", "string"},
                                             {"enum", QJsonArray{"valid", "closed", "volume", "area", "box", "clearance", "wall", "expect",
                                                                 "printable", "symmetry", "capacity", "continuity", "curvature",
                                                                 "fairness", "reflection", "draft", "deviation", "volume_diff", "building", "openings",
                                                                 "tracery", "curved", "style_fit", "vehicle_package", "vehicle_surface",
                                                                 "vehicle_anatomy", "mesh_health", "base_surface", "likeness"}}}},  // card PAUSEAI: paused ones taken out below
                       {"description", QStringLiteral("Which checks; left out: valid, closed, volume, area and box (with ids: openings, the open rims and recess mouths counted), plus those the other "
                                                      "arguments ask for (against or clearance: clearance; min_wall: wall; expect; symmetry; "
                                                      "level: continuity; min_radius: curvature; max_inflections: fairness; min_draft: "
                                                      "draft; max_deviation: deviation).")}};
    QJsonObject direction = point;
    direction["description"] = QStringLiteral("draft: the pull direction (default [0, 0, 1]); reflection: the direction looked along "
                                              "(default: head-on at each point).");
    return tool("check",
                QStringLiteral("Checks objects (or the whole model) and answers each check with pass or fail and its numbers: valid (where "
                               "not), closed (open edges and where), volume, area, box (the same numbers as get_object); clearance between "
                               "ids and against (intersect / touch / clear, the overlap volume, the nearest distance and its two points; "
                               "clearance=0.5 requires at least 0.5); wall (the thinnest wall and where, sampled along the normals, with "
                               "the sampling's accuracy; min_wall the least allowed); expect (dimension requirements, several at once); "
                               "printable (closed, normals consistent and facing out, no self-intersection, walls at least min_wall); "
                               "symmetry about a plane (the largest deviation and where); capacity (batch 33C: what a container holds "
                               "standing upright, +Z up, filled until it spills: a cup's or box's inside volume, in ml too in millimetres, "
                               "and the level it fills to). wall works on closed SubD too (on its smooth surface). Surface quality "
                               "(batch 34A; a SubD on its NURBS form): continuity (each seam of a polysurface, or where two surfaces' "
                               "open edges meet: the gap (G0), the angle between the faces (G1) and the curvature difference across it "
                               "(G2), largest values and where, each seam graded G0 / G1 / G2; level=\"G2\" requires it); reflection "
                               "(the zebra as numbers: how far the reflected stripes jump and how their turning changes across each "
                               "seam: broken, kinked or smooth); curvature (Gaussian and mean ranges, convex positive; shape convex / "
                               "concave / saddle / single-curved (convex, concave, wavy) / mixed; the smallest radius of curvature and where; where the "
                               "curvature changes sign; min_radius the least allowed, for bending a panel); fairness (section curves' "
                               "curvature combs, or a curve's own: inflections_total over all the sections and most_in_one_section, "
                               "and variation, one number for how fair, lower is fairer; max_inflections limits most_in_one_section, "
                               "max_inflections_total the total); draft (the smallest angle to the pull direction, two-sided; min_draft); "
                               "deviation (between ids and against, or two ids: surface and surface, a point cloud or mesh and a "
                               "surface, before and after a rebuild: the largest distance, where, and the mean; max_deviation; together=true: several ids as one shape against a reference; card FIT-C, for fitting a model to a reference: "
                               "way=\"to\" (ids to against: how far ours strays) / \"from\" (against to ids: what of the reference we miss) / \"both\", "
                               "half=\"y\" (only the side of the world plane y = 0 where the ids lie: a half model), regions=[{name, box | faces | ids}] "
                               "each with mean, p95 and max and the worst named, and the sides: too_much (the ids outside the reference: share of the area, mean, max and where) "
                               "and too_little (inside it), signed_mean; ids alone in a model with references (SetReference): against them, as way=\"both\"; "
                               "colour_map=true colours the model in bands (DeviationMap)); "
                               "volume_diff (card SCULPT-AI-D: the ids against against, or the model's references, by volume on a grid of cells: "
                               "too_much, the volume the ids fill and the reference does not, and too_little, each with its share and the "
                               "largest places with centre, size, thickness and deepest point; cell= the cells' size). Each "
                               "says how it was sampled. Building (card 35C): building={\"reach\": true, \"exits\": [1, null], \"door_width\": [850, null], "
                               "\"wwr\": {\"S\": [0.3, 0.5]}, \"cross_vent\": true, \"max_symmetry\": 50, \"scale\": true ...} checks the "
                               "rooms and walls read_building reads (which room, door or facade fails, and its numbers). Curved "
                               "architecture (card 59E-2): curved checks each mass (a building's piece: the masses it was built on): "
                               "fairness (at most 2 inflections in a section), min_radius (the tightest radius, at least 1 m), panels "
                               "(its surface cut into 1.5 m panels counted flat / cold-bent / folded, and Crumple's or Planarize's own "
                               "panels by their tags; none folded), headroom (each floor cut 1.2 m up: the part under 2.2 m clear, at "
                               "most 10 %), walkable_roof (the sloped roof's steepest slope against 1:12; a walkable one needs its "
                               "railings); each pass or fail with by how much; curved={...} changes the limits. Check before "
                               "handing in a result. Style fit (card 61A): style_fit measures a style's recognition criteria (3-5 traits one sees "
                               "at a glance, each a number: fillet tiers, the share of hard edges, split lines, holes through, flat share, "
                               "proportions ...) on each id and says which pass and by how much the others miss; style= a form language "
                               "(or an architectural style) by name or as JSON, kind=form|arch, mix=; card 65G: for an architectural style each missed "
                               "criterion also says what moves its measure (try ArchMove Move=... : get_guide topic=style_loop). Jewelry (card 66E): "
                               "process= (casting, resin_print or metal_print, data/jewelry/production.json) runs jewelry_ready (also checks=[\"jewelry_ready\"], casting): "
                               "the ids (or the model) taken as one piece, whether it can be made: walls, prong, wire, bead and post "
                               "diameters, stone gaps, stones buried in or poking through metal, prongs gripping above the girdle and "
                               "spaced evenly, the ring's inside (no knife edge, comfort fit), parts floating free, overhangs, where the "
                               "sprues go, weight and carats; each finding by how much, where ([x, y, z]) and which object. ")
                    + (dn::paused::checkItemDomain("vehicle_package") ? QString() : QStringLiteral("Vehicles (card 67A): "
                               "vehicle_package checks each vehicle package among the ids (or in the model; the parts Vehicle made) "
                               "as it is now: the people fit (headroom, shoulder and knee room, leg reach), the front tyres turn "
                               "inside their wheel arches, ground clearance, approach and departure angles and the turning circle "
                               "(cars and road vehicles); wing aspect ratio, tailplane and fin areas and volumes, belly clearance, "
                               "tail rotor and propeller clearances (aircraft); beam, freeboard and form stability (boats); each "
                               "item by name with its number and limit. style_fit kind=vehicle style=sedan measures a category's "
                               "criteria on each package. vehicle_surface (card 67B) checks the body surfaces as reflections "
                               "show them: closed and light (control points), curvature continuous (G2) across the centre plane, "
                               "the highlight lines' flow (G1 and G2 breaks, and wobbles: bumps and dents), the zebra numbers "
                               "(Gaussian sign changes, inflections) and the wheels seen through their arches; each finding by where "
                               "it is on the vehicle (\"door left, 0.62 m up\"). vehicle_anatomy (card 67F) checks a car's anatomy against its "
                               "category's typical ranges: the A, B, C (D) pillars there and their widths, the windscreen's rake, the cowl "
                               "point's height and its distance behind the front axle, the side glass's height, the wipers parked on the "
                               "cowl at the glass's foot, the mirrors at the A pillar's foot, the handles on the shoulder line inside a "
                               "door, the door cuts at the pillars and clear of the arches, the grille between the headlamps, the lamps in "
                               "the corners, the bonnet's shut lines, no fitting floating off the body or sunk into it. "))
                    + QStringLiteral("mesh_health (card 54C) reads a mesh's (or a solid's, "
                               "SubD's, as meshed) health before SDFFromObjects: shells, open and non-manifold edges, faces cutting through each "
                               "other, flipped faces, open sheets with a suggested Thickness. Read Only."),
                {{"ids", ids},
                 {"id", prop("integer", QStringLiteral("One object (the same as ids=[id])."))},
                 {"checks", checks},
                 {"all", prop("boolean", QStringLiteral("A check of the whole model (no ids): every row, the passing ones too (left out when there are more than 40 rows)."))},
                 {"against", against},
                 {"clearance", prop("number", QStringLiteral("clearance: the least gap required between the groups."))},
                 {"min_wall", prop("number", QStringLiteral("wall, printable: the thinnest wall allowed."))},
                 {"expect", expect},
                 {"symmetry", symmetry},
                 {"plane", QJsonObject{{"description", QStringLiteral("The same as symmetry= (the symmetry check's mirror plane).")}}},
                 {"seams", prop("boolean", QStringLiteral("continuity, reflection: list every seam (worst first). Left out: the counts, the "
                                                          "worst of each kind and the 3 worst seams only (card 37E)."))},
                 {"tol", prop("number", QStringLiteral("symmetry's allowed deviation, the slack for clearance and walls, expect's default "
                                                       "for lengths, and continuity's G0 distance (default 10 x the model's tolerance)."))},
                 // Batch 34A (docs/commands/ai_freeform.md): surface quality.
                 {"level", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"G0", "G1", "G2"}},
                                       {"description", QStringLiteral("continuity, reflection: every seam at least this.")}}},
                 {"angle_tol", prop("number", QStringLiteral("continuity: degrees within which faces count as tangent, G1 (default 2)."))},
                 {"curvature_tol", prop("number", QStringLiteral("continuity: the share within which the curvature across a seam counts as "
                                                                 "equal, G2 (default 0.05)."))},
                 {"direction", direction},
                 {"min_radius", prop("number", QStringLiteral("curvature: the smallest radius of curvature allowed."))},
                 {"max_inflections", prop("integer", QStringLiteral("fairness: at most this many inflections in any one section (most_in_one_section)."))},
                 {"max_inflections_total", prop("integer", QStringLiteral("fairness: at most this many inflections over all the sections."))},
                 {"min_draft", prop("number", QStringLiteral("draft: degrees required."))},
                 {"max_deviation", prop("number", QStringLiteral("deviation: the largest distance allowed."))},
                 {"cell", prop("number", QStringLiteral("volume_diff: the cells' size in model units (left out: the two shapes' longest side / 96)."))},
                 {"curved", QJsonObject{{"type", "object"},
                                        {"description", QStringLiteral("curved (card 59E-2): its limits, each optional: min_radius (1 m), max_inflections (2 in one "
                                                                       "section), panel (1.5 m), bend_limit (1.5: % of a panel's diagonal its corners may be off "
                                                                       "a plane and still be cold-bent), max_folded (0: share of the panels that may need a fold), "
                                                                       "min_headroom (2.2 m), max_low (0.1: share of the floor area under it), storey_height "
                                                                       "(3.5 m: floors on a mass not yet built on), max_slope (\"1:12\" or 0.083), walkable "
                                                                       "(true: a walkable sloped roof is required). Lengths in model units.")},
                                        {"properties", QJsonObject{{"min_radius", QJsonObject{{"type", "number"}}}, {"max_inflections", QJsonObject{{"type", "integer"}}},
                                                                   {"panel", QJsonObject{{"type", "number"}}}, {"bend_limit", QJsonObject{{"type", "number"}}},
                                                                   {"max_folded", QJsonObject{{"type", "number"}}}, {"min_headroom", QJsonObject{{"type", "number"}}},
                                                                   {"max_low", QJsonObject{{"type", "number"}}}, {"storey_height", QJsonObject{{"type", "number"}}},
                                                                   {"max_slope", QJsonObject{{"anyOf", QJsonArray{QJsonObject{{"type", "number"}}, QJsonObject{{"type", "string"}}}}}},
                                                                   {"walkable", QJsonObject{{"type", "boolean"}}}}}}},
                 {"together", prop("boolean", QStringLiteral("deviation: the ids taken together as one shape against against (a frame and its seat against one reference mesh); left out, each id against each, so each id's far side is the part the others cover."))},
                 // Card FIT-C (docs/commands/fit_to_reference.md): deviation for fitting.
                 {"way", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"to", "from", "both"}},
                                     {"description", QStringLiteral("deviation for fitting (card FIT-C): \"to\" the ids (our model) to against (the reference; left out: the model's references), \"from\" the reference to ours, \"both\"; each with mean, p95 and max, weighted by area, and the sides (too_much: ours outside the reference; too_little: inside it). The ids taken together.")}}},
                 {"half", QJsonObject{{"description", QStringLiteral("deviation: a half model: \"y\" keeps only points on the side of the world plane y = 0 where the ids lie (\"+y\" / \"-y\" says which), or {\"axis\": \"y\", \"at\": 0, \"side\": 1}.")},
                                      {"anyOf", QJsonArray{QJsonObject{{"type", "string"}}, QJsonObject{{"type", "object"}}}}}},
                 {"regions", QJsonObject{{"type", "array"}, {"description", QStringLiteral("deviation: regions measured on their own, each {\"name\", \"box\": {\"min\": [x,y,z], \"max\": [x,y,z]}} or {\"name\", \"faces\": [our SubD's face ids]} or {\"name\", \"ids\": [some of the ids]}; the answer lists each and names the worst by p95.")},
                                         {"items", QJsonObject{{"type", "object"}}}}},
                 {"colour_map", prop("boolean", QStringLiteral("deviation: also colour our model by its distance to the reference (DeviationMap: band meshes green near to red far, one undo step; delete them when done)."))},
                 {"bands", prop("integer", QStringLiteral("colour_map: how many bands (2..10, default 5)."))},
                 {"colour_top", prop("number", QStringLiteral("colour_map: the distance the last band starts at (default: the p95 of ours to the reference)."))},
                 {"building", dnmcp::building::checkProperty()},  // card 35C
                 // Card BASE-B (docs/commands/base_surface.md): a base surface's quality as numbers.
                 {"base_surface", QJsonObject{{"description", QStringLiteral("base_surface (card BASE-B): a SubD base surface (or a mesh cage) in ids judged as a clean working base, each item pass / warn / fail with where: openings (cut into the base; small ones belong in the detail layer), feature_lines (creased chains, or your loops, run end to end), loops_through (edge loops that run end to end instead of stopping at poles), fair_lines (curvature sign changes along each structure line: bumps across the surface, wiggles along it: the zebra as numbers), spacing (even faces per panel), poles (at corners, not mid-panel), budget (faces against a low-poly budget), symmetry (half model on its plane, or whole and symmetric), density (card CAGE4: is the loop density moderate: the surface turn per span, about 8-20 deg holds a bend, over 25 too coarse, under 3 on tiny faces too dense, and face sizes stepping at most 1.5x between neighbours; per region too coarse / good / too dense with where to add or remove a loop; support pairs at tight turns count as good), and with against=[reference]: proportions and deviation (half model handled). Its limits, all optional: {\"loops\": [[edge ids in order], ...], \"openings_allowed\": 2, \"budget\": 400, \"max_wobbles\": 2, \"mirror\": \"y\" | \"none\", \"density\": {\"coarse\": 25, \"good\": [8, 20], \"dense\": 3, \"grading\": 1.5, \"tiny\": 0.012}}; true takes the defaults.")},
                                              {"anyOf", QJsonArray{QJsonObject{{"type", "object"}}, QJsonObject{{"type", "boolean"}}}}}},
                 // Card LIKE (docs/commands/likeness.md): does it look like the reference.
                 {"likeness", QJsonObject{{"description", QStringLiteral("likeness (card LIKE): does ids look like the reference (against=[mesh or object], else the SetReference objects, else images), compared the way one draws from a subject, the biggest difference first. Silhouettes in the side, top and front views (orthographic; rear is front's mirror image): overlap (IoU), ours outside (over) and missing (under), and the largest gaps along the outline: which edge, from-to as % of the length or height, how far, the named region / SectionCage station / named loop it falls on and the station edit that fixes it; a half model (y >= 0) against a whole reference is mirrored by itself. An overlay picture comes with the answer (inline, and PNG files whose paths are given): grey both, red ours outside, blue missing, gaps numbered, the reference's turns in green. Options, all optional: {\"views\": [\"side\", \"top\", \"front\", \"rear\"], \"length_axis\": \"x\" (\"y\"; \"z\" for a tall subject, a column, tower or vase: side and front then look across its height), \"half\": \"auto\" | \"none\" | \"y\", \"landmarks\": true (suggested from the outlines: ends, highest and lowest points, the top outline's bends) or [{\"name\": \"nose tip\", \"ours\": [x, y, z], \"ref\": [x, y, z]}] (point objects named landmark:NAME and landmark.ref:NAME are read too), each difference as shares of length, width, height, biggest first; \"lines\": [{\"name\": \"roof\", \"ours\": curve id or \"#ID/loop:NAME\", \"ref\": curve id or {\"view\": \"side\", \"edge\": \"top\"} (the reference's outline) or left out (line quality alone); or \"target\": {\"view\": \"side\", \"pixels\": [[x, y], ...]} (a line traced on the image placed for that view, e.g. a roof's eave or a sculpture's ridge drawn over a photo: compared in that view) or \"ref_points\": [[x, y, z], ...]; \"views\": [\"side\", \"top\"] also gives the distance in each view, both lines flattened (mean and max); a named loop takes its chain nearest the target, and ours is cut to the target's span}]: how far apart, where each bends most, where ours is flatter or tighter, kinks, wobbles, flat spots, inflections and evenness (0..1, how evenly the curvature changes: taut lines 0.7 and up); \"turns\": true: where the reference's surface turns (creases, ridges, valleys, rounds: angle and radius, the view it shows best) and for each whether ours turns there (missing, softened, sharpened, misplaced; ours' crease, named loop or tight loop pair there) and the turns only ours has (ExtractFeatureLines Output=Turns adds them as curves turn.N); \"images\": [{\"view\": \"side\", \"path\": \"/abs.png\", \"origin\": [x, y, z], \"width\": W}] or {\"view\": \"side\", \"viewport\": \"Front\"} (an image placed with reference_image op=place mode=plane is used by itself when there is no reference mesh); \"limits\": {\"iou\": 0.92, \"gap\": 0.02, \"landmark\": 0.02, \"evenness\": 0.7}, \"resolution\": 480, \"pictures\": false | \"/folder\", \"inline\": false}; true takes the defaults. get_guide topic=likeness gives the loop.")},
                                          {"anyOf", QJsonArray{QJsonObject{{"type", "object"}}, QJsonObject{{"type", "boolean"}}}}}},
                 // Card 61A: style_fit.
                 {"style", QJsonObject{{"description", QStringLiteral("style_fit: the style whose recognition criteria are measured: a name "
                                                                      "(restrained-industrial, pierced-mass ...) or a style written as JSON.")}}},
                 {"kind", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"form", "arch", "vehicle"}},
                                      {"description", QStringLiteral("style_fit: which library the style is in (left out: form languages, then architectural styles).")}}},
                 {"mix", prop("string", QStringLiteral("style_fit: a mix laid over the style (\"pierced-mass 0.3\")."))},
                 {"process", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"casting", "resin_print", "metal_print"}},
                                         {"description", QStringLiteral("jewelry_ready (card 66E): how the piece is made; given, it runs jewelry_ready.")}}},
                 {"tracery", prop("string", QStringLiteral("Card 47F: a tracery graph, design, pattern or solid by name: pass when its tangencies, "
                                                           "claimed symmetry and bar widths hold (the numbers as relations tracery= gives them)."))}});
}

const char* const kCheckInstructions =
    "\n\nCheck before handing in: when a result has requirements (sizes, a gap between parts, a wall thickness, printable, "
    "symmetric), check answers them with numbers instead of measuring by hand or judging a screenshot: check "
    "ids=[3] expect={\"kind\": \"Brep\", \"closed\": true, \"size\": [40, 20, 6], \"tol\": 0.01}; check ids=[3] "
    "against=[4] clearance=0.5; check ids=[3] checks=[\"printable\"] min_wall=1.2; check ids=[3] symmetry=\"x\". "
    "Fix what failed (the answer says where), then check again."
    "\n\nSurfaces by numbers, not screenshots: check ids=[3] checks=[\"continuity\"] level=\"G2\" says how every seam "
    "meets (G0 / G1 / G2, the worst gap, angle and curvature difference and where; two surfaces: ids=[3, 4]); "
    "checks=[\"curvature\"] the shape and the smallest radius; checks=[\"fairness\"] inflections and variation (after "
    "Rebuild, Fair or Smooth it should go down); checks=[\"reflection\"] the zebra stripes; checks=[\"draft\"] "
    "direction=[0,0,1]; checks=[\"deviation\"] ids=[3] against=[4]. list_edges gives each edge's continuity, list_faces "
    "each free-form face's curvature.";

// The answer: whether all passed, what failed (one a line), then each result on its own line.
QString checkText(const QJsonObject& r, bool allSeams = true)
{
    QStringList lines;
    const bool pass = r.value(QStringLiteral("pass")).toBool();
    lines << QStringLiteral("%1: %2 (%3)").arg(pass ? QStringLiteral("PASS") : QStringLiteral("FAIL"), r.value(QStringLiteral("summary")).toString(),
                                              r.value(QStringLiteral("units")).toString());
    const QJsonArray failed = r.value(QStringLiteral("failed")).toArray();
    if (!failed.isEmpty()) {
        lines << QStringLiteral("failed:");
        for (const auto& f : failed) lines << QStringLiteral("- ") + f.toString();
    }
    // Batch 32A: what the default set left out of an object (a curve's closed and volume ...).
    const QJsonArray skipped = r.value(QStringLiteral("not_checked")).toArray();
    if (!skipped.isEmpty()) {
        lines << QStringLiteral("not checked:");
        for (const auto& f : skipped) lines << QStringLiteral("- ") + f.toString();
    }
    lines << QStringLiteral("results (one a line):");
    QStringList shortened;  // card 37E: continuity's per-seam list only with seams=true (its 3 worst kept)
    for (const auto& v : r.value(QStringLiteral("results")).toArray())
        lines << compactRow(allSeams ? v.toObject() : dnmcp::logic::seamListShort(v.toObject(), shortened));
    if (!shortened.isEmpty()) lines << QStringLiteral("(%1; seams=true lists every seam)").arg(shortened.join(QStringLiteral("; ")));
    return lines.join(QLatin1Char('\n'));
}
// ---- end of batch 31B's block ------------------------------------------------------------------------------------

// ---- Batch 32B (docs/commands/ai_native_features.md): list_features -----------------------------------------------
// A solid's features (holes, patterns, slots, pockets, bosses, ribs, fillets, chamfers, shell), read from its faces by
// the window (cmd "features", core/Features.h). send_input feature= (below, with part=) gives one to a waiting command.
QJsonObject featuresTool()
{
    return tool("list_features",
                QStringLiteral("A solid's features, one row each with its number (index): holes (diameter, depth, through or blind, "
                               "start point and axis, the face it starts on, counterbore / countersink sizes, drill point, the "
                               "pattern it belongs to), patterns of holes (circular: centre, radius, angle step; linear or grid: "
                               "direction and spacing), slots, pockets and cutouts (length, width, depth, centre), bosses and ribs "
                               "(height, diameter or length and width / thickness, centre), fillets (radius, both ends when variable; "
                               "convex or not; the faces it joins), chamfers (distances), and a shell's wall thickness. Each row "
                               "lists its faces and edges by list_faces' / list_edges' indices: select_parts takes them, and "
                               "send_input feature={\"id\": ID, \"feature\": N} gives them to a waiting command (RemoveFeature, "
                               "MoveFace ... get its faces; MoveHole gets a hole's rim edge, FilletEdge a feature's edges). When "
                               "editing an existing part, read this first instead of guessing from list_faces which faces make a "
                               "hole. Numbers and indices may change after an edit: list again. Read Only."),
                {{"id", prop("integer", QStringLiteral("The solid's id (get_scene)."))}}, {"id"});
}

const char* const kFeaturesInstructions =
    "\n\nFeatures: when editing an existing part, call list_features first: it names the holes (diameter, depth, through, "
    "counterbore, the pattern they belong to), slots, pockets, bosses, ribs, fillets, chamfers and a shell's thickness, with "
    "their faces and edges. A command waiting for faces or edges takes a whole feature with send_input "
    "feature={\"id\": 3, \"feature\": 2} (MoveHole, RemoveFeature, FilletEdge ...), as part= takes one face or edge.";
// ---- end of batch 32B's block ------------------------------------------------------------------------------------
// ---- Batch 32C (docs/commands/ai_native_features.md): names, tags, where objects came from, relations ---------------
// find_objects and relations read; name_object and set_history_value change the model as one undo step each. The window
// answers them (src/MainWindowMcpDesign.cpp, core/ObjectDesign.h). Their definitions, instructions and answers' text.
QJsonArray designTools()
{
    QJsonObject strings{{"description", QStringLiteral("A tag or a list of tags.")},
                        {"anyOf", QJsonArray{QJsonObject{{"type", "string"}}, QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}}}}}};
    QJsonObject ids{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}};
    QJsonObject faces{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}, {"description", QStringLiteral("Face indices (list_faces).")}};
    QJsonObject idsTwo = ids;
    idsTwo["description"] = QStringLiteral("The parts (get_scene ids): every two of them are compared. One id: it and every part near it.");
    QJsonObject tagsSet = strings, tagsAdd = strings, tagsRemove = strings;
    tagsSet["description"] = QStringLiteral("The tags it has from now on (replacing its tags).");
    tagsAdd["description"] = QStringLiteral("Tags added to the ones it has.");
    tagsRemove["description"] = QStringLiteral("Tags taken off.");
    QJsonObject findTag = strings, findFaceTag = strings;
    findTag["description"] = QStringLiteral("Objects with this tag (a list: all of them).");
    findFaceTag["description"] = QStringLiteral("Objects with a face tagged so (the faces are listed).");
    return {
        tool("find_objects",
             QStringLiteral("Finds objects by name (a part of it, any case; exact=true: the whole name), tag, kind (Brep, Mesh, "
                            "NurbsCurve ..., or curve, surface, polysurface, solid, mesh), layer, size (min_size / max_size: the "
                            "box's largest side), or by a face's name or tag. One row an object: id, kind, name, tags, layer, size, "
                            "the faces that matched, what made it. Read Only."),
             {{"name", prop("string", QStringLiteral("A part of the name (any case)."))},
              {"exact", prop("boolean", QStringLiteral("name is the whole name (any case)."))},
              {"tag", findTag},
              {"tags", findTag},
              {"kind", prop("string", QStringLiteral("Brep, Extrusion, Mesh, SubD, NurbsCurve ... or curve, surface, polysurface, solid, mesh."))},
              {"layer", prop("string", QStringLiteral("The layer's name or full name (Parent::Child)."))},
              {"min_size", prop("number", QStringLiteral("The box's largest side at least this."))},
              {"max_size", prop("number", QStringLiteral("The box's largest side at most this."))},
              {"face_name", prop("string", QStringLiteral("Objects with a face named so (a part of the name, any case)."))},
              {"face_tag", findFaceTag},
              {"limit", prop("integer", QStringLiteral("At most this many rows (default 200)."))}}),
        tool("name_object",
             QStringLiteral("Names and tags objects, or their faces: name (an object's name is the 3dm file's own, which Rhino "
                            "shows too; empty takes it off), tags (replace), add_tags, remove_tags; with face or faces (indices "
                            "from list_faces) the faces of one object are named and tagged instead (a SubD's faces given one name make a face "
                            "group: select_parts group=, intent ops group=; it follows edits). Kept in the 3dm file. "
                            "get_scene lists names and tags, select takes name= and tag=, find_objects finds them. Name the parts "
                            "of an assembly when it is done. One undo step. Modeling permission."),
             {{"id", prop("integer", QStringLiteral("One object (get_scene)."))},
              {"ids", ids},
              {"name", prop("string", QStringLiteral("The name (empty: none)."))},
              {"tags", tagsSet},
              {"add_tags", tagsAdd},
              {"remove_tags", tagsRemove},
              {"face", prop("integer", QStringLiteral("Label this face of the object (list_faces) instead of the object."))},
              {"faces", faces}}),
        tool("relations",
             QStringLiteral("How parts sit together, for every two of ids: touching, overlapping or apart and the gap (the "
                            "nearest distance); faces against each other (which faces, plane or cylinder, the area in contact); "
                            "coaxial faces (the axis, the radii); coplanar faces facing the same way (flush); faces facing each "
                            "other across a gap (and the gap); tangent faces; parallel axes; mirror symmetric about a plane. "
                            "Face numbers are list_faces'. Read before changing one part of an assembly. "
                            "Tracery (card 47F): tracery=\"Tracery1\" (a graph, design, pattern or solid; or tracery=true with id= one of "
                            "its objects) answers whether its construction holds instead: every touch and tangent step's distance from "
                            "touching, the symmetry its centre lines have (Cn or Dn, against the order the products claim) and whether "
                            "the bars keep their width. Card 62C: op=keep makes a relation read here a kept constraint (ids=[A, B]: A "
                            "follows B: its face stays on B's when B moves or is pushed; relation=contact|coaxial|follow|aim), op=list_kept, "
                            "op=release. Read Only (keep and release: Modeling). "
                            "Card 72F: kind=spaces reads the building as a graph of spaces instead: rooms (card 35A's rooms, or solids "
                            "named \"Room ...\"), else a Building Rules / BuildingFromMass building's flats, corridors and cores, else the "
                            "closed solids as masses, are cells; walls and slabs between two of them shared faces; doors, windows and "
                            "stairs openings. query=summary (every cell: function, level, area, beside, connected, windows, walk from the "
                            "entrance), adjacent (sharing a wall or slab; room= one), connected (through a door, stair or open side), "
                            "route (the shortest walk from the entrance, or from=, to room=, through which rooms), no_window (rooms "
                            "without a window to the outside), circulation (level=, 0 the ground: its corridors and halls and how long "
                            "their walk is), all. geometry=true adds the plans, walls and openings to draw it."),
             {{"ids", idsTwo},
              {"kind", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"parts", "spaces"}},
                                   {"description", QStringLiteral("Card 72F: spaces reads the building's spaces as a graph (parts: how parts sit together, the default).")}}},
              {"query", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"summary", "adjacent", "connected", "route", "no_window", "circulation", "all"}},
                                    {"description", QStringLiteral("kind=spaces: what to answer (default summary).")}}},
              {"room", prop("string", QStringLiteral("kind=spaces: the room (cell) asked about, by name or part of it."))},
              {"from", prop("string", QStringLiteral("kind=spaces, route: walk from this room (default: the entrance)."))},
              {"level", prop("integer", QStringLiteral("kind=spaces, circulation: the level (0 the lowest; default 0)."))},
              {"entrance", prop("string", QStringLiteral("kind=spaces: the room entered from outside (default: those with a door out)."))},
              {"source", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"auto", "rooms", "rules", "masses", "objects"}},
                                     {"description", QStringLiteral("kind=spaces: what cells are made of (default auto: rooms, else a Building Rules building, else masses; card 53E objects: the rooms of a building made into architecture objects, lit by its curtain walls, with its columns by room).")}}},
              {"gap", prop("number", QStringLiteral("kind=spaces: two rooms this far apart (a wall between) share a face (model units; default 500 mm)."))},
              {"open_plan", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"auto", "yes", "no"}},
                                        {"description", QStringLiteral("kind=spaces: cells side by side (and stacked) open to each other; auto: when no door is given at all.")}}},
              {"geometry", prop("boolean", QStringLiteral("kind=spaces: add the cells' plans, the walls' lines and the openings' points."))},
              {"tracery", QJsonObject{{"description", QStringLiteral("Card 47F: a tracery graph, design, pattern or solid by name (or true "
                                                                     "with id): its tangencies, symmetry and bar widths.")},
                                      {"anyOf", QJsonArray{QJsonObject{{"type", "string"}}, QJsonObject{{"type", "boolean"}}}}}},
              {"id", prop("integer", QStringLiteral("One part: compared with every part near it."))},
              {"tol", prop("number", QStringLiteral("How close counts as touching, coaxial or coplanar (default 10 x the model's tolerance)."))},
              {"op", dnmcp::params::relationsProperties().value(QStringLiteral("op"))},
              {"relation", dnmcp::params::relationsProperties().value(QStringLiteral("relation"))},
              {"index", dnmcp::params::relationsProperties().value(QStringLiteral("index"))},
              {"face_a", dnmcp::params::relationsProperties().value(QStringLiteral("face_a"))},
              {"face_b", dnmcp::params::relationsProperties().value(QStringLiteral("face_b"))},
              {"point", dnmcp::params::relationsProperties().value(QStringLiteral("point"))},
              {"axis", dnmcp::params::relationsProperties().value(QStringLiteral("axis"))},
              {"constraint", dnmcp::params::relationsProperties().value(QStringLiteral("constraint"))}},
             QJsonArray{}),
        tool("set_history_value",
             QStringLiteral("Changes one value of an object made with construction history (get_object's made_by.history.values: "
                            "an extrusion's distance, a pipe's radius ...) and makes it (and the others its command made at the "
                            "same time) again from its parents, keeping its id. One undo step. Modeling permission. An object a code "
                            "generator made (made_by.generator, card CODEGEN): key is one of its parameters; the generator's script runs "
                            "again with the value (the objects keep their ids, the steps done on them since are made again), at Modeling "
                            "while the script is unchanged since it was saved. A live result of a node tool (made_by.history.tool): key is "
                            "one of the tool's options (tool.options), value as the option is typed (\"Large\", \"Yes\", 12, a text); a "
                            "value outside its range is refused; the answer has the options and what the tool reports now (reports) and "
                            "reported before (reports_before)."),
             {{"id", prop("integer", QStringLiteral("The object (get_object says made_by.history or made_by.generator)."))},
              {"key", prop("string", QStringLiteral("The value's name, as made_by.history.values (or made_by.generator.values) lists it; a node tool's result: an option's name (made_by.history.tool.options)."))},
              {"value", QJsonObject{{"type", QJsonArray{"number", "string", "boolean", "array"}},
                                    {"description", QStringLiteral("Its new value (a number; a generator's parameter or a node tool's option may also be text, Yes/No, a point [x,y,z] or a list).")}}}},
             QJsonArray{"id", "key", "value"}),
    };
}

const char* const kDesignInstructions =
    "\n\nThe model as a design: get_object's made_by says which command made an object, with what input and options, from "
    "which objects and what changed it since; made_by.history (construction history) means it can be changed and made "
    "again (set_history_value, or by changing its parents). Name the parts of an assembly when it is done (name_object "
    "id=3 name=\"left leg\" tags=[\"leg\"]; faces too: name_object id=3 face=5 name=\"mount\"), then find them again with "
    "find_objects or select name=\"left leg\" / tag=\"leg\". Before changing one part of an assembly, read relations "
    "ids=[3, 4]: which faces touch, what is coaxial or flush, the gaps; keep those relations when you change it, and "
    "check them again after.";

// relations' answer: one line a pair, then each pair's details on a line.
QString relationsText(const QJsonObject& r)
{
    QStringList lines;
    if (r.contains(QStringLiteral("near"))) lines << QStringLiteral("parts near it: %1").arg(r.value(QStringLiteral("near")).toInt());
    lines << QStringLiteral("tolerance: %1").arg(r.value(QStringLiteral("tolerance")).toDouble());
    for (const auto& v : r.value(QStringLiteral("summary")).toArray()) lines << QStringLiteral("- ") + v.toString();
    lines << QStringLiteral("pairs (one a line):");
    for (const auto& v : r.value(QStringLiteral("pairs")).toArray()) {
        QJsonObject p = v.toObject();
        p.remove(QStringLiteral("summary"));
        lines << compactRow(p);
    }
    return lines.join(QLatin1Char('\n'));
}
// ---- end of batch 32C's block ------------------------------------------------------------------------------------

// ---- Batch 33A (docs/commands/ai_native_intents.md): intent -----------------------------------------------------------
// One tool, op= says which intent. The ops and their arguments are core/Intents' table; the window works out an intent's
// calls on the model (cmd "intent", src/MainWindowMcpIntent.cpp) and Bridge::intentCall runs them as plan runs its calls.
QJsonObject intentArgSchema(const dn::IntentArg& a)
{
    const QString name = QString::fromLatin1(a.name);
    QJsonObject p = prop(a.type, QString::fromUtf8(a.what));
    QJsonObject num{{"type", "number"}};
    QJsonObject idOrName{{"type", QJsonArray{"integer", "string"}}};
    if (name == u"op") {
        QJsonArray ops;
        for (const dn::IntentOp& o : dn::intentOps()) ops.append(QString::fromLatin1(o.op));
        p["enum"] = ops;
    } else if (name == u"id") {
        p["type"] = QJsonArray{"integer", "string"};
    } else if (name == u"on") {
        p["properties"] = QJsonObject{{"id", QJsonObject{{"type", QJsonArray{"integer", "string"}}, {"description", QStringLiteral("The solid's id or name.")}}},
                                      {"face", QJsonObject{{"type", QJsonArray{"integer", "string"}}, {"description", QStringLiteral("The face's index (list_faces) or name.")}}}};
        p["required"] = QJsonArray{"id"};
    } else if (name == u"at") {
        p["items"] = num, p["minItems"] = 3, p["maxItems"] = 3;
    } else if (name == u"offset" || name == u"size") {
        p["items"] = num, p["minItems"] = 2, p["maxItems"] = 2;
    } else if (name == u"edges") {
        p["items"] = QJsonObject{{"type", "integer"}};
    } else if (name == u"open_faces") {
        p["items"] = idOrName;
    } else if (name == u"face") {
        p["type"] = QJsonArray{"integer", "string"};
    } else if (name == u"counterbore") {
        p["properties"] = QJsonObject{{"diameter", num}, {"depth", num}};
        p["required"] = QJsonArray{"diameter", "depth"};
    } else if (name == u"countersink") {
        p["properties"] = QJsonObject{{"diameter", num}, {"angle", num}};
        p["required"] = QJsonArray{"diameter"};
    } else if (name == u"plane") {
        QJsonObject vec{{"type", "array"}, {"items", num}, {"minItems", 3}, {"maxItems", 3}};
        p["properties"] = QJsonObject{{"origin", vec}, {"normal", vec}};
        p["required"] = QJsonArray{"origin", "normal"};
    } else if (name == u"shape") {
        p["enum"] = QJsonArray{"round", "rect"};
    } else if (name == u"keep") {
        p["enum"] = QJsonArray{"both", "above", "below"};
    }
    return p;
}

QJsonObject intentTool()
{
    QJsonObject props;
    for (const dn::IntentArg& a : dn::intentAllArguments()) props[QString::fromLatin1(a.name)] = intentArgSchema(a);
    QStringList ops;
    for (const dn::IntentOp& o : dn::intentOps()) ops << QString::fromLatin1(o.op);
    return tool("intent",
                QStringLiteral("Says what you want done to a part, by index and name instead of coordinates; Sophicfire works out the "
                               "points and runs the commands it comes to (shown one by one in Sophicfire, marked [AI]) as one undo step, "
                               "all taken back if one fails. The answer lists the new and changed objects and the calls it expanded "
                               "to (run_command, send_input ...: the same calls work on their own or in a plan). ops: %1. "
                               "E.g. op=hole on={\"id\": 3, \"face\": 5} diameter=6 through=true; op=fillet id=3 feature=0 "
                               "radius=1; op=cut_plane id=3 plane={\"origin\": [0, 0, 5], \"normal\": [0, 0, 1]} keep=above. "
                               "dry_run=true says what it would do and leaves the model as it was. describe_tool intent lists every "
                               "op with its arguments; describe_tool name=intent op=NAME gives one in full with an example.")
                    .arg(ops.join(QStringLiteral(", "))),
                props, {"op"});
}

// describe_tool intent: each op with its arguments and an example.
QJsonArray intentOpsJson()
{
    QJsonArray out;
    for (const dn::IntentOp& o : dn::intentOps()) {
        QJsonArray args, needs;
        for (const dn::IntentArg& a : o.args) args.append(QString::fromLatin1(a.name));
        for (const char* n : o.needs) needs.append(QString::fromLatin1(n));
        out.append(QJsonObject{{"op", QString::fromLatin1(o.op)},
                               {"what", QString::fromUtf8(o.what)},
                               {"arguments", args},
                               {"needs", needs},
                               {"example", QJsonObject{{"arguments", QJsonDocument::fromJson(o.example).object()},
                                                       {"what_it_does", QString::fromUtf8(o.exampleNote)}}}});
    }
    return out;
}

const char* const kIntentInstructions =
    "\n\nIntents: for a usual feature on a part say what you want with the intent tool instead of working out points: "
    "op=hole (on={\"id\", \"face\"}, diameter, depth or through, counterbore / countersink), fillet / chamfer (edges, "
    "feature= or face=), boss / pocket, shell (open_faces, thickness), cut_plane (plane or face, keep above / below / "
    "both). It is one undo step; its answer lists the calls it ran, and dry_run=true previews it. describe_tool intent "
    "shows every op.";
// ---- end of batch 33A's block ------------------------------------------------------------------------------------

// Batch 33A + 33B merged: one intent tool. Its arguments are both sides' (an argument both use keeps both descriptions
// and the union of their values); op lists every op; each op checks its own arguments when called.
QStringList placementIntentOps()
{
    QStringList out;
    for (const auto& v : dnmcp::intentOpsDescribed()) out << v.toObject().value(QStringLiteral("op")).toString();
    return out;
}

QStringList allIntentOps()
{
    QStringList out;
    for (const dn::IntentOp& o : dn::intentOps()) out << QString::fromLatin1(o.op);
    return out + placementIntentOps() + dnmcp::freeform::opNames() + dnmcp::subdIntentOps()  // batch 34B, card 34C
           + dnmcp::hard::opNames()  // card 34D
           + dnmcp::formstyle::opNames()  // card 61A
           + dnmcp::jewelry::opNames()  // card 66G
           + (dn::paused::intentOpDomain("vehicle") ? QStringList() : dnmcp::vehicle::opNames())  // card 67E; PAUSEAI
           + dnmcp::design::opNames()  // card 74D
           + dnmcp::arch::opNames();  // card 35B
}

QJsonObject mergedIntentTool()
{
    QJsonObject a = intentTool();
    const QJsonObject b = dnmcp::intentTool();
    QJsonObject schema = a.value(QStringLiteral("inputSchema")).toObject();
    QJsonObject props = schema.value(QStringLiteral("properties")).toObject();
    const QJsonObject bProps = b.value(QStringLiteral("inputSchema")).toObject().value(QStringLiteral("properties")).toObject();
    // Batch 34B: the free-form ops' arguments (McpIntentFreeform.cpp) are merged the same way, after the placement ones.
    auto mergeIn = [&props](const QJsonObject& bProps) {
    for (auto it = bProps.begin(); it != bProps.end(); ++it) {
        if (!props.contains(it.key())) {
            props[it.key()] = it.value();
            continue;
        }
        if (it.key() == u"op") continue;
        QJsonObject mine = props.value(it.key()).toObject();
        const QJsonObject theirs = it.value().toObject();
        if (mine == theirs) continue;
        const QString da = mine.value(QStringLiteral("description")).toString(), db = theirs.value(QStringLiteral("description")).toString();
        // Same type and both enumerated: one enum with both sides' values; otherwise either shape is accepted.
        if (mine.contains(QStringLiteral("enum")) && theirs.contains(QStringLiteral("enum"))
            && mine.value(QStringLiteral("type")) == theirs.value(QStringLiteral("type"))) {
            QJsonArray values = mine.value(QStringLiteral("enum")).toArray();
            for (const auto& v : theirs.value(QStringLiteral("enum")).toArray())
                if (!values.contains(v)) values.append(v);
            mine["enum"] = values;
        } else if (mine.value(QStringLiteral("type")) != theirs.value(QStringLiteral("type")) || mine.contains(QStringLiteral("enum"))
                   || theirs.contains(QStringLiteral("enum")) || mine.contains(QStringLiteral("anyOf")) || theirs.contains(QStringLiteral("anyOf"))) {
            QJsonObject x = mine, y = theirs;
            x.remove(QStringLiteral("description")), y.remove(QStringLiteral("description"));
            mine = QJsonObject{{"anyOf", QJsonArray{x, y}}};
        }
        mine["description"] = da.isEmpty() ? db : db.isEmpty() || da == db ? da : da + QStringLiteral(" ") + db;
        props[it.key()] = mine;
    }
    };
    mergeIn(bProps);
    mergeIn(dnmcp::freeform::intentProperties());  // batch 34B
    mergeIn(dnmcp::subdIntentProperties());  // card 34C
    mergeIn(dnmcp::hard::intentProperties());  // card 34D
    mergeIn(dnmcp::formstyle::intentProperties());  // card 61A
    mergeIn(dnmcp::jewelry::intentProperties());  // card 66G
    if (!dn::paused::intentOpDomain("vehicle")) mergeIn(dnmcp::vehicle::intentProperties());  // card 67E; PAUSEAI: not while paused
    mergeIn(dnmcp::design::intentProperties());  // card 74D
    mergeIn(dnmcp::arch::intentProperties());  // card 35B
    mergeIn(dnmcp::components::intentProperties());  // card 50D: op=openings
    QJsonObject op = props.value(QStringLiteral("op")).toObject();
    op["type"] = QStringLiteral("string");
    op["enum"] = QJsonArray::fromStringList(allIntentOps());
    if (!op.contains(QStringLiteral("description")))
        op["description"] = QStringLiteral("Which intent; describe_tool intent lists each with its arguments; describe_tool name=intent op=NAME gives one in full with an example.");
    props["op"] = op;
    schema["properties"] = props;
    a["inputSchema"] = schema;
    a["description"] = a.value(QStringLiteral("description")).toString() + QStringLiteral(" Placement: ")
                       + b.value(QStringLiteral("description")).toString()
                       + QStringLiteral(" Free-form buildings (batch 34B): envelope (a closed smooth shell through sections, Loft or Sweep1 + "
                                        "Cap), floors (slabs from a mass by storey height, each floor's area), panelize (quad, planar-quad or "
                                        "triangle panels with joints; warp, sizes and types counted), unroll (flat with cut sizes), blend and "
                                        "match (surface edges G1 / G2), rebuild and fair (lighter, smoother within a deviation). Curved architecture (card 59B): "
                                        "flow_loft (one smooth face through a few sections), flow_blob (blocks to a soft SubD at their size), ribbon (a band "
                                        "ground - wall - roof), shell_roof (a thin shell on supports nudged toward its compression-only form), ruled, crumple "
                                        "(cold-bent and folded panels), planarize (flat panels, the deviation said), flow_check (the quality guard).")
                       + QStringLiteral(" SubD (card 34C): op=subd_from_blocks (a cage from boxes and cylinders), thicken (an even wall, or a "
                                        "group's region), smooth, crease (where / group_border, bevel), grow (a region along a path), bridge (two "
                                        "face groups joined); each answers the numbers measured on the smooth surface.")
                       + QStringLiteral(" Architecture (card 35B): levels, walls, room, door, window, windows (by wwr), slab, stair, roof, set "
                                        "(change parameters, before -> after), name_many (names by a rule) and layout (a room programme as one "
                                        "plan); each answers the building's numbers that changed.")
                       + QStringLiteral(" Components (card 50D): openings puts doors, windows and skylights on any host as said "
                                        "(say=\"third floor, south facade, 1.2 m from the left corner, window A\"; storey= side= "
                                        "from_corner= spacing= count=), asking back when a choice is open.");
    return a;
}

// 2026-12-23: the intent tool as tools/list gives it. The full one (65 ops, 206 arguments, 44 KB: a seventh of the whole
// tool list) went to every client on every connection, and a client uses a handful of its ops in a session. tools/list
// now names the ops by family and gives the arguments of the commonest ones; every other argument is still taken (the
// full definition stays what a call is checked against and what describe_tool intent gives), and describe_tool
// name=intent op=NAME gives one op: what it does, its arguments, an example. The same as the nodes tool (card NODEAI).
QJsonObject slimIntentTool(const QJsonObject& full)
{
    QJsonObject t = full;
    const QJsonObject schema = full.value(QStringLiteral("inputSchema")).toObject();
    const QJsonObject props = schema.value(QStringLiteral("properties")).toObject();
    QStringList solid;
    for (const dn::IntentOp& o : dn::intentOps()) solid << QString::fromLatin1(o.op);
    const std::vector<std::pair<QString, QStringList>> families = {
        {QStringLiteral("features on a solid"), solid},
        {QStringLiteral("placing parts and features"), placementIntentOps()},
        {QStringLiteral("free-form and curved buildings"), dnmcp::freeform::opNames()},
        {QStringLiteral("SubD"), dnmcp::subdIntentOps()},
        {QStringLiteral("hard surface"), dnmcp::hard::opNames()},
        {QStringLiteral("form languages"), dnmcp::formstyle::opNames()},
        {QStringLiteral("jewelry"), dnmcp::jewelry::opNames()},
        {QStringLiteral("vehicles"), dn::paused::intentOpDomain("vehicle") ? QStringList() : dnmcp::vehicle::opNames()},
        {QStringLiteral("design moves"), dnmcp::design::opNames()},
        {QStringLiteral("architecture"), dnmcp::arch::opNames()},
    };
    QStringList lines, named;
    for (const auto& [what, ops] : families) {
        if (ops.isEmpty()) continue;
        lines << QStringLiteral("%1: %2").arg(what, ops.join(QStringLiteral(", ")));
        named += ops;
    }
    QStringList rest;  // an op no family above names
    for (const auto& v : props.value(QStringLiteral("op")).toObject().value(QStringLiteral("enum")).toArray())
        if (!named.contains(v.toString())) rest << v.toString();
    if (!rest.isEmpty()) lines << QStringLiteral("and: %1").arg(rest.join(QStringLiteral(", ")));
    // Within 2000 characters (a client may cut a description there), the examples last.
    t["description"] = QStringLiteral(
                           "Says what you want done, by ids, faces, edges, features and names instead of coordinates: Sophicfire works out the "
                           "points and runs its own commands for it (marked [AI] in its history) as ONE undo step, all taken back if a step "
                           "fails. The answer lists the new and changed objects, what was measured after, and the calls it expanded to. "
                           "dry_run=true does it on a copy and leaves the model as it was. op= picks the intent; %1. Every op has its own "
                           "arguments: describe_tool name=intent op=NAME gives one op's arguments and an example, read it before an op's "
                           "first use (the arguments listed here are the commonest ops'; the others are taken too). Modeling permission. "
                           "E.g. op=hole on={\"id\": 3, \"face\": 5} diameter=6 through=true; op=fillet id=3 feature=0 radius=1; "
                           "op=mass say=\"a twisted tower\" size=[30, 30] height=120 building=true.")
                           .arg(lines.join(QStringLiteral("; ")));
    // The arguments listed: a short line each. No type where an op or another takes it in several shapes (the full
    // definition, which a call is checked against, has them all).
    struct Kept {
        const char* name;
        const char* type;  // "" none
        const char* what;
    };
    static const Kept kept[] = {
        {"op", "string", "The intent: one of the ops the description names."},
        {"id", "", "The object worked on: its id (get_scene) or its name."},
        {"ids", "array", "Several objects, by id or name."},
        {"on", "object", "Where on a part: {\"id\": 3, \"face\": 5}, the middle of face 5 of object 3 (list_faces); the object by id or name, the face by index or name."},
        {"at", "array", "A point [x, y, z] in world coordinates, where an op takes one (hole: on the face instead of its middle)."},
        {"say", "string", "mass, jewelry, openings: the brief's own words, Chinese or English."},
        {"dry_run", "boolean", "Done on a copy and answered; the model stays as it was."},
        {"face", "", "A face's index or name (list_faces)."},
        {"edges", "", "Edge indices (list_edges), or \"all\"."},
        {"feature", "", "A feature's number (list_features): a hole, a boss, a fillet chain."},
        {"radius", "number", "fillet, round_corners: the radius."},
        {"distance", "number", "chamfer: how far along each face from the edge. gap: the gap wanted."},
        {"diameter", "number", "hole: its diameter."},
        {"depth", "number", "hole, pocket, groove, recess: how deep from the face."},
        {"through", "", "hole, pocket: right through the solid (true)."},
        {"height", "number", "boss: how far it stands out. floors: the storey height. mass: the mass's height."},
        {"size", "", "boss, pocket: [width, length] on the face. mass: the footprint [w, d]."},
        {"thickness", "number", "shell, thicken, walls, slab: the thickness."},
        {"open_faces", "array", "shell: the faces left open (indices or names); none: a closed hollow."},
        {"plane", "", "cut_plane, mirror: {\"origin\": [x, y, z], \"normal\": [x, y, z]}, or {\"z\": 30}."},
        {"keep", "", "cut_plane: both (the default), above or below."},
        {"building", "boolean", "mass: build on the mass (walls on its own surface, windows, roof, floors)."},
    };
    QJsonObject slim;
    for (const Kept& k : kept) {
        const QString name = QString::fromLatin1(k.name);
        if (!props.contains(name)) continue;
        QJsonObject p{{"description", QString::fromUtf8(k.what)}};
        if (*k.type) p["type"] = QString::fromLatin1(k.type);
        slim[name] = p;
    }
    if (props.contains(QStringLiteral("expected_revision"))) slim["expected_revision"] = props.value(QStringLiteral("expected_revision"));
    QJsonObject sch{{"type", "object"}, {"properties", slim}, {"additionalProperties", true}};
    if (schema.contains(QStringLiteral("required"))) sch["required"] = schema.value(QStringLiteral("required"));
    t["inputSchema"] = sch;
    return t;
}

// A text cut at the last sentence that ends within cap characters (not inside brackets, not after "e.g."); no such
// place in its last two fifths: at a word, with " ...".
QString cutAtSentence(const QString& s, qsizetype cap)
{
    if (s.size() <= cap) return s;
    auto open = [&s](qsizetype n) {
        int depth = 0;
        for (qsizetype i = 0; i < n; ++i) {
            const QChar c = s[i];
            if (c == u'(' || c == u'[' || c == u'{') ++depth;
            else if (c == u')' || c == u']' || c == u'}') --depth;
        }
        return depth > 0;
    };
    for (qsizetype k = cap - 1; k >= cap * 3 / 5; --k) {
        if (s[k] != u'.' || k + 1 >= s.size() || !(s[k + 1] == u' ' || s[k + 1] == u'\n')) continue;
        const QStringView before = QStringView(s).left(k);
        if (before.endsWith(u"e.g") || before.endsWith(u"E.g") || before.endsWith(u"i.e") || before.endsWith(u"..")) continue;
        if (open(k)) continue;
        return s.left(k + 1);
    }
    const qsizetype k = s.lastIndexOf(u' ', cap - 5);
    return s.left(k > 0 ? k : cap - 4) + QStringLiteral(" ...");
}

// 2026-12-23 (docs/commands/mcp_tool_list.md): what tools/list gives. The full definitions came to 316 KB (about 80 000
// tokens before the user has said a word), and a client that cuts a description short (the Claude apps do) cut it in
// the middle of a sentence with nothing to say there was more. So: the two tools with many ops (nodes, intent) are
// given slim; a description over kToolCap characters ends at a sentence, names the tool's ops and says where the rest
// is; an argument's description over kArgCap ends at a sentence and says where the rest is. Nothing is lost: a call is
// still checked against the full definition, describe_tool NAME gives a tool in full, describe_tool name=NAME arg=ARG
// one argument. DNURBS_MCP_FULL_TOOLS=1 gives the full definitions in tools/list as before.
constexpr qsizetype kToolCap = 2000, kArgCap = 400;

// 2026-12-24 (docs/commands/feedback_0_4_0.md): the compact tool set, for a client that puts every listed tool into its
// context (the list is about 245 KB): `Sophicfire --mcp --tools compact`, or DNURBS_MCP_TOOLS=compact. tools/list then
// gives the tools nearly every session uses, as they are listed otherwise, and one more, use_tool, which calls any
// other tool by name (each named there with its first sentence; describe_tool NAME gives its arguments). Nothing is
// lost: every tool is still there and checked as before.
bool s_compactTools = false;
bool compactTools() { return s_compactTools || qEnvironmentVariable("DNURBS_MCP_TOOLS").compare(QStringLiteral("compact"), Qt::CaseInsensitive) == 0; }

const QStringList& coreToolNames()
{
    static const QStringList names{"get_state",     "get_scene",        "get_object",    "find_objects", "list_faces", "list_edges", "run_command",
                                   "send_input",    "select",           "select_parts",  "screenshot",   "set_camera", "find_commands",
                                   "describe_command", "describe_tool", "get_guide",     "undo",         "redo",       "check",      "intent",
                                   "run_code",      "batch",            "save_as",       "export",       "name_object"};
    return names;
}

QJsonArray compactToolList(const QJsonArray& listed)
{
    QJsonArray out;
    QStringList others, lines;
    for (const auto& v : listed) {
        const QJsonObject t = v.toObject();
        const QString name = t.value(QStringLiteral("name")).toString();
        if (coreToolNames().contains(name)) {
            out.append(t);
            continue;
        }
        others << name;
        QString first = t.value(QStringLiteral("description")).toString();
        if (const qsizetype dot = first.indexOf(QStringLiteral(". ")); dot > 0) first.truncate(dot);
        if (first.size() > 150) first = first.left(147).trimmed() + QStringLiteral("...");
        lines << QStringLiteral("%1: %2").arg(name, first);
    }
    out.append(QJsonObject{
        {"name", "use_tool"},
        {"description", QStringLiteral("Calls one of Sophicfire's other tools by name: name=TOOL arguments={...}, answered as that tool answers. "
                                       "describe_tool name=TOOL gives its arguments and an example first. The other tools: ") +
                            lines.join(QStringLiteral("; ")) + QStringLiteral(".")},
        {"inputSchema",
         QJsonObject{{"type", "object"},
                     {"properties", QJsonObject{{"name", QJsonObject{{"type", "string"}, {"enum", QJsonArray::fromStringList(others)}, {"description", "The tool to call."}}},
                                                {"arguments", QJsonObject{{"type", "object"}, {"description", "That tool's arguments, as describe_tool gives them."}, {"additionalProperties", true}}}}},
                     {"required", QJsonArray{"name"}}}}});
    return out;
}

// use_tool's call turned into the call it stands for (the tool's name and its arguments); false with `why` when no tool is named.
bool unwrapUseTool(QString& tool, QJsonObject& given, QString& why)
{
    if (tool != u"use_tool") return true;
    const QString name = given.value(QStringLiteral("name")).toString().trimmed();
    QJsonValue args = given.value(QStringLiteral("arguments"));
    if (args.isString()) args = QJsonDocument::fromJson(args.toString().toUtf8()).object();  // arguments given as JSON text
    if (name.isEmpty() || name == u"use_tool") {
        why = QStringLiteral("use_tool takes name=TOOL (one of the tools its description names) and arguments={...}.");
        return false;
    }
    tool = name;
    given = args.toObject();
    return true;
}

// 2026-12-25 (roadmap 16, item 4; docs/commands/mcp_tool_list.md): the five large tools that work by op (check, diagram,
// reference_image, sculpt, render_window: 38 to 73 arguments each, 65 KB of the list together). Nearly every argument
// of theirs says first which op it is for ("physics quake: metres the ground moves", "mask rule=cavity: how strong").
// tools/list keeps that start and leaves the rest to describe_tool name=TOOL op=OP (an op's arguments in full) and
// arg=ARG (one): every argument is still listed with its type and values, a call is still checked against the full
// definition. Kept whole: the arguments the commonest ops need (named here) and those that are for no one op.
const QHash<QString, QStringList>& briefArgTools()
{
    static const QHash<QString, QStringList> kept{
        {QStringLiteral("check"), {"ids", "id", "checks", "expect", "all"}},
        {QStringLiteral("diagram"), {"op", "kind", "source", "style", "ids"}},
        {QStringLiteral("reference_image"), {"op", "path", "mode", "points", "known"}},
        {QStringLiteral("sculpt"), {"op", "id", "brush", "points", "radius", "depth", "by", "strength", "on"}},
        {QStringLiteral("render_window"), {"op", "scene", "code", "path", "material"}},
    };
    return kept;
}

// The words an op tool's ops go by: its op argument's values, or (check has no op) its checks' values.
QStringList opWordsOf(const QJsonObject& props)
{
    QJsonArray values = props.value(QStringLiteral("op")).toObject().value(QStringLiteral("enum")).toArray();
    if (values.isEmpty()) values = props.value(QStringLiteral("checks")).toObject().value(QStringLiteral("items")).toObject().value(QStringLiteral("enum")).toArray();
    QStringList out;
    for (const auto& v : values) out << v.toString();
    return out;
}

QStringList wordsOf(const QString& text)
{
    static const QRegularExpression word(QStringLiteral("[A-Za-z0-9_]+"));
    QStringList out;
    auto it = word.globalMatch(text);
    while (it.hasNext()) out << it.next().captured();
    return out;
}

// What an argument is for: the start of its description up to the first colon, when that names what it belongs to
// ("show add/update", "probe section", "kind=exploded / program_stack", "colour_map"): within 70 characters, no
// sentence end, no quote, brackets closed, and in it one of the tool's ops, a name=value, or nothing but another
// argument's name. Empty: an argument for no one op ("A viewport's name: Perspective, Top ...", "true: nothing is
// changed"). The card a thing came with ("(card 42D)") is left out of it.
QString argFor(const QString& description, const QJsonObject& props)
{
    const qsizetype colon = description.indexOf(u':');
    if (colon <= 0 || colon > 70) return {};
    QString head = description.left(colon);
    if (head.contains(QStringLiteral(". ")) || head.contains(u'"') || head.contains(u'\'')) return {};
    int depth = 0;
    for (const QChar c : head) {
        if (c == u'(') ++depth;
        else if (c == u')') --depth;
        if (depth < 0) return {};
    }
    if (depth != 0) return {};
    static const QRegularExpression card(QStringLiteral("\\s*\\(card [^)]*\\)"));
    head.remove(card);
    head = head.trimmed();
    if (head.isEmpty()) return {};
    if (head.contains(u'=') || props.contains(head)) return head;
    const QStringList ops = opWordsOf(props);
    for (const QString& w : wordsOf(head))
        if (ops.contains(w, Qt::CaseInsensitive)) return head;
    return {};
}

// Does the argument `name` of `tool`, described so, belong to `op`? One whose start names the op does, one that names
// other ops does not; one that names another argument (kind=exploded, colour_map) goes with that argument. One that
// says nothing of the kind: an argument named as an op is that op's (check's building, tracery, expect); sculpt's are
// its stroke's but for the object, the try and the radius; any other is for every op.
bool argIsFor(const QString& tool, const QString& name, const QString& description, const QString& op, const QJsonObject& props, int depth = 0)
{
    if (name == u"op") return true;
    const QStringList ops = opWordsOf(props);
    const QString head = argFor(description, props);
    if (head.isEmpty()) {
        if (ops.contains(name, Qt::CaseInsensitive)) return name.compare(op, Qt::CaseInsensitive) == 0;
        static const QStringList sculptShared{QStringLiteral("id"), QStringLiteral("dry"), QStringLiteral("radius")};
        if (tool == u"sculpt" && !sculptShared.contains(name)) return op.compare(QStringLiteral("stroke"), Qt::CaseInsensitive) == 0;
        return true;
    }
    bool namesAnOp = false;
    for (const QString& w : wordsOf(head)) {
        if (w.compare(op, Qt::CaseInsensitive) == 0) return true;
        if (ops.contains(w, Qt::CaseInsensitive)) namesAnOp = true;
    }
    if (namesAnOp) return false;
    if (depth >= 2) return true;
    auto of = [&](const QString& other) {
        return argIsFor(tool, other, props.value(other).toObject().value(QStringLiteral("description")).toString(), op, props, depth + 1);
    };
    if (props.contains(head) && head != name) return of(head);
    static const QRegularExpression given(QStringLiteral("([A-Za-z_]+)="));
    auto it = given.globalMatch(head);
    while (it.hasNext())
        if (const QString other = it.next().captured(1); props.contains(other) && other != name) return of(other);
    return true;
}

// What a tool's own text says of one op: its pieces (sentences, and the parts between semicolons) that name the op
// ("op=NAME"; a check: the check's name), in their order, at most `cap` characters.
QString opTextOf(const QString& description, const QString& op, bool byOpEquals, qsizetype cap)
{
    QStringList pieces;
    int depth = 0;
    qsizetype from = 0;
    for (qsizetype i = 0; i < description.size(); ++i) {
        const QChar c = description[i];
        if (c == u'(' || c == u'[' || c == u'{') ++depth;
        else if (c == u')' || c == u']' || c == u'}') depth = qMax(0, depth - 1);
        const bool ends = depth == 0 && (c == u'.' || c == u';') && (i + 1 == description.size() || description[i + 1] == u' ');
        if (!ends) continue;
        pieces << description.mid(from, i + 1 - from).trimmed();
        from = i + 1;
    }
    if (from < description.size()) pieces << description.mid(from).trimmed();
    const QString name = QRegularExpression::escape(op);
    const QRegularExpression names(byOpEquals ? QStringLiteral("\\bop=%1(?![A-Za-z0-9_])").arg(name)
                                               : QStringLiteral("(?<![A-Za-z0-9_=])%1(?![A-Za-z0-9_])").arg(name));
    QString out;
    for (const QString& piece : pieces) {
        if (!names.match(piece).hasMatch()) continue;
        if (out.size() + piece.size() + 1 > cap) {
            if (out.isEmpty()) out = cutAtSentence(piece, cap);
            break;
        }
        out += (out.isEmpty() ? QString() : QStringLiteral(" ")) + piece;
    }
    return out;
}

QJsonArray listedTools(QJsonArray tools)
{
    if (qEnvironmentVariableIntValue("DNURBS_MCP_FULL_TOOLS") > 0) return tools;
    tools = dnmcp::nodesops::withSlimNodesTool(std::move(tools));
    for (qsizetype i = 0; i < tools.size(); ++i) {
        QJsonObject t = tools[i].toObject();
        const QString name = t.value(QStringLiteral("name")).toString();
        if (name == u"nodes") continue;
        if (name == u"intent") {
            tools[i] = slimIntentTool(t);
            continue;
        }
        bool changed = false;
        QJsonObject schema = t.value(QStringLiteral("inputSchema")).toObject();
        QJsonObject props = schema.value(QStringLiteral("properties")).toObject();
        const auto brief = briefArgTools().constFind(name);
        const bool briefTool = brief != briefArgTools().constEnd();
        for (auto it = props.begin(); it != props.end(); ++it) {
            QJsonObject p = it.value().toObject();
            const QString d = p.value(QStringLiteral("description")).toString();
            if (briefTool && !brief->contains(it.key())) {
                // What it is for and its type and values; an object's fields are describe_tool's (arg=).
                if (const QString head = argFor(d, props); !head.isEmpty()) {
                    p["description"] = head;
                    p.remove(QStringLiteral("properties"));
                    it.value() = p;
                    changed = true;
                    continue;
                }
                if (p.contains(QStringLiteral("properties")) && QJsonDocument(p).toJson(QJsonDocument::Compact).size() > 600) {
                    p.remove(QStringLiteral("properties"));
                    p["description"] = cutAtSentence(d, kArgCap - 70) + QStringLiteral(" (More: describe_tool name=%1 arg=%2.)").arg(name, it.key());
                    it.value() = p;
                    changed = true;
                    continue;
                }
            }
            // select_parts' where is how parts are picked by a condition, read in most sessions: kept whole there; the
            // list_ tools' where says the same and is cut like the others.
            if (d.size() <= kArgCap || (name == u"select_parts" && it.key() == u"where")) continue;
            p["description"] = cutAtSentence(d, kArgCap - 70) + QStringLiteral(" (More: describe_tool name=%1 arg=%2.)").arg(name, it.key());
            it.value() = p;
            changed = true;
        }
        // A tool listed with brief arguments says so, and where an op's arguments are read in full.
        const QString briefNote = !briefTool ? QString()
                                  : name == u"check" ? QStringLiteral(" An argument described here by a few words only is for the check they name: describe_tool name=check "
                                                                      "op=NAME (the check's name) gives that check's arguments in full.")
                                                     : QStringLiteral(" An argument described here by a few words only is for the op they name: describe_tool name=%1 op=NAME "
                                                                      "gives that op's arguments in full; read it before an op's first use.").arg(name);
        if (const QString d = t.value(QStringLiteral("description")).toString(); d.size() + briefNote.size() > kToolCap) {
            QStringList ops;
            for (const auto& v : props.value(QStringLiteral("op")).toObject().value(QStringLiteral("enum")).toArray()) ops << v.toString();
            QString tail = QStringLiteral(" More of this text: describe_tool name=%1; one argument in full: describe_tool name=%1 arg=NAME.").arg(name);
            if (!ops.isEmpty() && ops.join(QStringLiteral(", ")).size() <= 420)
                tail = QStringLiteral(" Its ops: %1.").arg(ops.join(QStringLiteral(", "))) + tail;
            t["description"] = cutAtSentence(d, kToolCap - tail.size() - briefNote.size()) + tail + briefNote;
            changed = true;
        } else if (briefTool) {
            t["description"] = d + briefNote;
            changed = true;
        }
        if (!changed) continue;
        schema["properties"] = props;
        t["inputSchema"] = schema;
        tools[i] = t;
    }
    return tools;
}

// ---- card 60C (docs/commands/batch60_ai_reliability.md): the document's revision through MCP -----------------------
// The tools that change the document take expected_revision (refused when the document has moved on since); the
// reading ones say the revision they read. Both lists are the bridge's: the window adds the revision to every answer.
const QStringList& revisionCheckedTools()
{
    static const QStringList t = {QStringLiteral("run_command"), QStringLiteral("send_input"), QStringLiteral("push_face"), QStringLiteral("undo"),
                                  QStringLiteral("redo"), QStringLiteral("nodes"), QStringLiteral("run_script"), QStringLiteral("run_code"),
                                  QStringLiteral("plan"), QStringLiteral("batch"), QStringLiteral("intent"), QStringLiteral("name_object"),
                                  QStringLiteral("set_history_value"), QStringLiteral("callouts"), QStringLiteral("design_options"),
                                  QStringLiteral("modifiers"), QStringLiteral("params"),
                                  QStringLiteral("fields"), QStringLiteral("cloners"),  // cards 62A, 62C, 62D, 62E
                                  QStringLiteral("adjust_last"),  // card 71C
                                  QStringLiteral("cloth"),  // card 63A
                                  QStringLiteral("design_loop")};  // batch 55 (keep, rationale)
    return t;
}
const QStringList& revisionReadingTools()
{
    static const QStringList t = {QStringLiteral("get_scene"), QStringLiteral("get_object"), QStringLiteral("list_faces"), QStringLiteral("list_edges"),
                                  QStringLiteral("list_vertices"), QStringLiteral("read_building"), QStringLiteral("find_objects"),
                                  QStringLiteral("relations"), QStringLiteral("list_features"), QStringLiteral("get_history"), QStringLiteral("check"),
                                  QStringLiteral("view_proportions")};  // get_state: its answer carries "revision" itself
    return t;
}
QJsonArray withExpectedRevision(QJsonArray list)
{
    for (qsizetype i = 0; i < list.size(); ++i) {
        QJsonObject t = list.at(i).toObject();
        if (!revisionCheckedTools().contains(t.value(QStringLiteral("name")).toString())) continue;
        QJsonObject schema = t.value(QStringLiteral("inputSchema")).toObject();
        QJsonObject props = schema.value(QStringLiteral("properties")).toObject();
        props["expected_revision"] = prop("integer", QStringLiteral("The document's revision this call is meant for (get_state and the reading tools say it): "
                                                                    "refused, nothing done, when the document has changed since (the user or another call), "
                                                                    "saying what changed."));
        schema["properties"] = props;
        t["inputSchema"] = schema;
        list[i] = t;
    }
    return list;
}
// ---- end of card 60C's block -----------------------------------------------------------------------------------------

// MCP tool annotations: which tools only read, and that the rest change only the open model, undoably. Clients that ask
// the user before every call without them (ChatGPT asked to approve each look, and an approval left waiting lapsed and
// dropped the connection: the user, 2026-12-07) can then let reading run and ask less. Hints only: what a tool may do is
// still the permission set in Sophicfire.
QJsonArray withHints(QJsonArray list)
{
    static const QSet<QString> reads{
        "get_state",      "get_scene",           "get_object",  "list_faces",   "list_edges",     "list_vertices",  "get_history",
        "screenshot",     "find_commands",       "describe_command", "describe_tool", "get_guide",  "get_markup",     "get_camera",
        "get_render_request", "nodes_kinds",     "describe_node", "list_features", "find_objects", "view_proportions",
        "describe_script_api", "describe_style", "find_styles", "compare_styles", "find_moves",     "describe_move",  "describe_component"};
    // Beyond the open model: files written, or code run.
    static const QSet<QString> outside{"run_script", "run_code", "save_as", "export"};
    for (auto&& v : list) {
        QJsonObject t = v.toObject();
        const QString name = t.value(QStringLiteral("name")).toString();
        QJsonObject a = t.value(QStringLiteral("annotations")).toObject();
        const bool read = reads.contains(name);
        a[QStringLiteral("readOnlyHint")] = read;
        if (!read) a[QStringLiteral("destructiveHint")] = outside.contains(name);
        a[QStringLiteral("openWorldHint")] = false;
        t[QStringLiteral("annotations")] = a;
        v = t;
    }
    return list;
}

// ---- card PAUSEAI: domains paused for AI clients (data/mcp/paused_domains.json) -----
// Not advertised: their tools left out of the list, their values out of the enums that name them (check's items and
// style_fit kind, the styles' kind, reference_image's op; intent's op is built without them).
QJsonArray withoutPaused(QJsonArray list)
{
    using Test = const dn::paused::Domain* (*)(const std::string&);
    auto filtered = [](QJsonObject p, Test paused) {
        QJsonArray kept;
        for (const auto& v : p.value(QStringLiteral("enum")).toArray())
            if (!paused(v.toString().toStdString())) kept.append(v);
        p["enum"] = kept;
        return p;
    };
    QJsonArray out;
    for (const auto& v : list) {
        QJsonObject t = v.toObject();
        const QString name = t.value(QStringLiteral("name")).toString();
        if (dn::paused::toolDomain(name.toStdString())) continue;
        QJsonObject schema = t.value(QStringLiteral("inputSchema")).toObject();
        QJsonObject props = schema.value(QStringLiteral("properties")).toObject();
        if (name == u"check") {
            QJsonObject checks = props.value(QStringLiteral("checks")).toObject();
            checks["items"] = filtered(checks.value(QStringLiteral("items")).toObject(), dn::paused::checkItemDomain);
            props["checks"] = checks;
        }
        if (props.value(QStringLiteral("kind")).toObject().contains(QStringLiteral("enum")) &&
            (name == u"check" || name == u"describe_style" || name == u"find_styles" || name == u"compare_styles" || name == u"write_style"))
            props["kind"] = filtered(props.value(QStringLiteral("kind")).toObject(), dn::paused::styleKindDomain);
        if (name == u"reference_image" && props.value(QStringLiteral("op")).toObject().contains(QStringLiteral("enum"))) {
            props["op"] = filtered(props.value(QStringLiteral("op")).toObject(), dn::paused::referenceImageOpDomain);
            // The arguments only a paused op reads ("vehicle: the wheel's diameter ..."), left out with it.
            for (const QString& k : props.keys()) {
                const QString d = props.value(k).toObject().value(QStringLiteral("description")).toString();
                const qsizetype colon = d.indexOf(u':');
                if (colon > 0 && colon < 24 && !d.left(colon).contains(u' ') && dn::paused::referenceImageOpDomain(d.left(colon).toStdString()))
                    props.remove(k);
            }
        }
        schema["properties"] = props;
        t["inputSchema"] = schema;
        out.append(t);
    }
    return out;
}

// The refusal of a call that reaches a paused domain, before anything is done: a paused tool, command (run_command, a
// batch's or a plan's lines, describe_command), check item, style kind, intent or reference_image op, guide topic or
// node kind. The window refuses the same on its own paths (commands typed, command files, scripts, nodes ...).
std::optional<QString> pausedRefusal(const QString& tool, const QJsonObject& a)
{
    namespace pz = dn::paused;
    auto said = [](const std::string& name, const pz::Domain& d) { return QStringLiteral("error: %1. Nothing was done.").arg(QString::fromStdString(pz::message(name, d))); };
    if (const pz::Domain* d = pz::toolDomain(tool.toStdString())) return said("The " + tool.toStdString() + " tool", *d);
    // Card FORMUSE: a paused form language named anywhere in the call (FormStyle Style=, intent style= or mix=, a
    // language's parent, describe_style name= ...).
    {
        std::string named;
        if (const pz::Domain* d = pz::formStyleNamedIn(QJsonDocument(a).toJson(QJsonDocument::Compact).toStdString(), &named))
            return said("The form language " + named, *d);
    }
    auto commandLines = [&](const QString& text) -> std::optional<QString> {
        if (const std::string c = pz::firstPausedCommandIn(text.toStdString()); !c.empty())
            return QStringLiteral("error: %1. Nothing was done.").arg(QString::fromStdString(pz::commandMessage(c)));
        return std::nullopt;
    };
    if (tool == u"run_command") return commandLines(a.value(QStringLiteral("command")).toString());
    if (tool == u"describe_command") {
        if (const QString n = a.value(QStringLiteral("name")).toString().trimmed(); !n.isEmpty() && pz::commandPaused(n.toStdString()))
            return QStringLiteral("error: %1.").arg(QString::fromStdString(pz::commandMessage(n.toStdString())));
        return std::nullopt;
    }
    if (tool == u"describe_tool") {
        const QString n = a.value(QStringLiteral("name")).toString().trimmed();
        if (const pz::Domain* d = pz::toolDomain(n.toStdString())) return said("The " + n.toStdString() + " tool", *d);
        if (n == u"intent")
            if (const QString op = a.value(QStringLiteral("op")).toString().trimmed(); !op.isEmpty())
                if (const pz::Domain* d = pz::intentOpDomain(op.toStdString())) return said("intent op=" + op.toStdString(), *d);
        return std::nullopt;
    }
    if (tool == u"batch") {
        for (const auto& v : a.value(QStringLiteral("commands")).toArray()) {
            const QString line = v.isObject() ? v.toObject().value(QStringLiteral("command")).toString() : v.toString();
            if (auto r = commandLines(line)) return QStringLiteral("error: batch: %1").arg(r->mid(7));
        }
        return std::nullopt;
    }
    if (tool == u"plan" || tool == u"design_loop") {  // each call of a plan as the call alone would be
        for (const auto& v : a.value(QStringLiteral("calls")).toArray()) {
            const QJsonObject c = v.toObject();
            QJsonObject args = c.value(QStringLiteral("arguments")).toObject();
            for (auto it = c.begin(); it != c.end(); ++it)
                if (it.key() != u"tool" && it.key() != u"arguments") args[it.key()] = it.value();
            if (auto r = pausedRefusal(c.value(QStringLiteral("tool")).toString(), args)) return r;
        }
        return std::nullopt;
    }
    if (tool == u"check") {
        for (const auto& v : a.value(QStringLiteral("checks")).toArray())
            if (const pz::Domain* d = pz::checkItemDomain(v.toString().toStdString())) return said("check " + v.toString().toStdString(), *d);
        if (const pz::Domain* d = pz::styleKindDomain(a.value(QStringLiteral("kind")).toString().toStdString())) return said("check kind=" + a.value(QStringLiteral("kind")).toString().toStdString(), *d);
        return std::nullopt;
    }
    if (tool == u"describe_style" || tool == u"find_styles" || tool == u"compare_styles" || tool == u"write_style") {
        if (const pz::Domain* d = pz::styleKindDomain(a.value(QStringLiteral("kind")).toString().toStdString()))
            return said(tool.toStdString() + " kind=" + a.value(QStringLiteral("kind")).toString().toStdString(), *d);
        return std::nullopt;
    }
    if (tool == u"intent") {
        if (const pz::Domain* d = pz::intentOpDomain(a.value(QStringLiteral("op")).toString().toStdString())) return said("intent op=" + a.value(QStringLiteral("op")).toString().toStdString(), *d);
        return std::nullopt;
    }
    if (tool == u"reference_image") {
        if (const pz::Domain* d = pz::referenceImageOpDomain(a.value(QStringLiteral("op")).toString().toStdString()))
            return said("reference_image op=" + a.value(QStringLiteral("op")).toString().toStdString(), *d);
        return std::nullopt;
    }
    if (tool == u"get_guide") {
        const std::string topic = a.value(QStringLiteral("topic")).toString().trimmed().section(QRegularExpression(QStringLiteral("[/.]")), 0, 0).toStdString();
        if (const pz::Domain* d = pz::guideTopicDomain(topic)) return said("The guide topic " + topic, *d);
        return std::nullopt;
    }
    if (tool == u"describe_node" || (tool == u"nodes" && a.value(QStringLiteral("op")).toString() == u"add")) {
        const std::string kind = a.value(QStringLiteral("kind")).toString().trimmed().toStdString();
        if (const pz::Domain* d = pz::nodeKindDomain(kind)) return said("The node kind " + kind, *d);
        return std::nullopt;
    }
    if (tool == u"assets") {
        const std::string kind = a.value(QStringLiteral("kind")).toString().trimmed().toStdString();
        if (const pz::Domain* d = pz::assetKindDomain(kind)) return said("Assets of kind " + kind, *d);
        return std::nullopt;
    }
    return std::nullopt;
}
// ---- end of card PAUSEAI's block -------------------------------------------------------------------------------------

QJsonArray allTools()
{
    QJsonArray list = dnmcp::logic::extendPlanTool(withPlanTool(dnmcp::nodesbuild::extendNodesTool(withNodeTools(toolList()))));  // batch 31A: plan; card 34E: nodes build; 35L: steps by level
    list.append(checkTool());  // batch 31B
    list.append(featuresTool());  // batch 32B
    for (const auto& t : designTools()) list.append(t);  // batch 32C
    list.append(mergedIntentTool());  // batch 33A + 33B: one intent tool
    list.append(dnmcp::building::tool());  // card 35C
    for (const auto& t : dnmcp::logic::tools()) list.append(t);  // cards 35L-0 / 35L-A: view_proportions, reference_image
    for (const auto& t : dnmcp::mesh::tools()) list.append(t);  // card 39N: reference_mesh; card 39Y: mesh_skeleton
    list.append(dnmcp::sculpt::tool());  // card SCULPT-AI-A: strokes by numbers
    list.append(dnmcp::storyboard::tool());  // card 39X2: the storyboard
    list.append(dnmcp::diagram::tool());     // card 41C: step diagrams
    for (const auto& t : dnmcp::code::tools()) list.append(t);  // card 37F: run_code, describe_script_api
    list.append(dnmcp::nodesbuild::saveAsTool());  // card 38C: save_as path=
    for (const auto& t : dnmcp::styles::tools()) list.append(t);  // card 49A: describe_style, find_styles
    for (const auto& t : dnmcp::designmoves::tools()) list.append(t);  // card 74B: find_moves, describe_move, apply_move
    for (const auto& t : dnmcp::components::tools()) list.append(t);  // card 50A: describe_component
    list.append(dnmcp::schedule::tool());  // card 51B: the live area schedule
    list.append(dnmcp::drawings::tool());  // card 57E: drawings and sheets
    list.append(dnmcp::options::tool());  // card 51C: design options
    list.append(dnmcp::structsys::tool());  // card 52E: the structural-system assistant
    list.append(dnmcp::modifiers::tool());  // card 62A: modifier stacks
    list.append(dnmcp::params::tool());  // card 62C: live parameters
    list.append(dnmcp::fields::tool());  // card 62D: field objects
    list.append(dnmcp::cloners::tool());  // card 62E: cloners and effectors
    list.append(dnmcp::exporting::tool());  // card 71A: glTF and USD export
    list.append(dnmcp::renderwindow::tool());  // card THREE-RENDER: the render window
    list.append(dnmcp::adjust::tool());   // card 71C: adjust the last step
    list.append(dnmcp::assets::tool());  // card 71E: the asset library
    list.append(dnmcp::explore::tool());  // card 72C: exploring a design space
    list.append(dnmcp::cloth::tool());  // card 63A: pattern pieces and seams (card PAUSEAI: left out below while paused)
    list.append(dnmcp::music::tool());  // card 64A: scores as data
    list.append(dnmcp::designloop::tool());  // batch 55: the AI's design loop
    return withoutPaused(withHints(withExpectedRevision(dnmcp::logic::extendStructureTools(list))));  // card PAUSEAI; card 39L: relations declared, check structure, plan ask; 60C: expected_revision
}

// Said to the client when it connects (after the other paragraphs).
const char* const kNodesInstructions =
    "\n\nNodes and scripts: for parametric work (a row of columns that follows a curve's length, a grid that follows a count) "
    "build a node graph with the nodes tool instead of many commands: nodes_kinds finds kinds and their ports, describe_node "
    "KIND shows one used in an example, then nodes op=add / set / connect; read each answer's outputs and errors, change a "
    "number with op=set and the graph computes again; op=bake makes the result model objects (out=NAME bakes one output, "
    "e.g. a grid's Cells without its points). run_script runs Python (Full "
    "permission, the user is asked each time): use it only when commands and nodes cannot do it.";

// Card 62F (docs/commands/batch62_live_modeling.md "62F"): after the 62A-62E paragraphs, the one rule they share and
// the intent-to-tool lines. UTF-8 (the Chinese intents).
const char* const kLiveInstructions =
    "\n\n想改结果，就改参数 (to change a result, change its values; card 62F): prefer modifiers, params, fields and cloners "
    "to deleting and remaking geometry; rebuild only when no value can say the change. Read first: get_object (modifier "
    "stack, sharing, cloner), params op=list (what each parameter drives), relations op=list_kept. Intent -> tool:\n"
    "- 层高改了全楼跟着 (storey height, the building follows) -> params op=define, op=link (history=, transform=z, "
    "modifier=m1.Spacing), then op=set;\n"
    "- 从左到右逐渐变大 (bigger left to right) -> a Linear field + a Field effector (ScaleFrom/ScaleTo) on a cloner; Index "
    "effector for one row;\n"
    "- near the entrance open -> a Sphere field (small Falloff for a sharp edge) + a Field effector Variant=2 (Threshold 0.5);\n"
    "- 门的开合 (a door opening) -> a 0..1 parameter, params op=drive to the angle, op=link transform=rotate pivot= the hinge;\n"
    "- keep it on that -> relations op=keep ids=[part, host] (relation=contact face_a= face_b= to stay on a face as it changes);\n"
    "- same window, one with a sun-shade -> Copy Reference=Yes, the shade kept on that copy; edit all by modifiers "
    "op=edit_base;\n"
    "- between scheme A and B, 30% -> modifiers op=add type=MorphBlend params={Target or Option, Weight: 0.3} (on a copy of A in a "
    "new option to keep A);\n"
    "- twist less, more columns -> modifiers op=set / cloners op=set, or a parameter linked to that value;\n"
    "- a row whose count and spacing are parameters (柱距, 根数) -> cloners op=add mode=Linear, then params op=link id=<cloner> "
    "modifier=\"Count\" / \"Spacing\".\n"
    "Avoid: Delete-and-remake, modifiers op=collapse, cloners op=bake, and direct edits of a stacked object's result (they "
    "bake its stack: op=edit_base first). get_guide live_modeling has more.";

// Card 71G (docs/commands/batch71_blender_unreal.md "71G"): one line for each batch-71 tool or op the paragraphs above
// do not say (export and live sync are in exporting::kInstructions, assets in assets::kInstructions).
const char* const kBatch71Instructions =
    "\n\nAfter a command (card 71C): adjust_last lists the values the last step can change; adjust_last options={\"Radius\": 5} "
    "runs it again on the same inputs with the new value, still one undo step: no undo and redo. What the user did (card "
    "71D): get_history kind=actions gives every action as a command line that runs again (format=macro for a command file). "
    "A node graph as a command (card 71F): nodes op=save_tool command=Name name_zh= saves the node editor's graph as a tool; "
    "then run_command \"Name Height=8\" on the selected objects, describe_command Name shows its options. get_guide "
    "topic=assets and topic=node_tools give the ways.";

// Batch 30A (docs/commands/ai_native_schema.md): an example call of each tool (its arguments) and what it does there.
struct ToolExample {
    const char* tool;
    const char* arguments;  // JSON
    const char* note;
};
const std::vector<ToolExample>& toolExamples()
{
    static std::vector<ToolExample> e = {  // not const: cards 35L-0 / 35L-A add theirs below
        {"get_state", "{}", "What runs now, its prompt, the selection's size, the units and the tolerance."},
        {"get_scene", "{}", "Every object, one a line: id, kind, layer, box and size."},
        {"get_object", "{\"id\": 3}", "Object 3's details (closed, volume, area ...); ids=[3, 4] for several."},
        {"list_faces", "{\"id\": 3}", "Object 3's faces by index; a big mesh: {\"id\": 5, \"near\": [0, 0, 10], \"count\": 5}."},
        {"list_edges", "{\"id\": 3}", "Object 3's edges by index (type, ends, faces on each side, tangent, open)."},
        {"list_vertices", "{\"id\": 4, \"normal\": [0, 0, 1], \"angle\": 20}", "Mesh or SubD 4's vertices facing up."},
        {"get_history", "{\"lines\": 20}", "The last 20 lines of the command history."},
        {"get_history", "{\"kind\": \"actions\", \"lines\": 15}", "The last 15 actions the user took, as command lines (card 71D)."},
        {"get_history", "{\"kind\": \"revisions\", \"lines\": 10}", "The last 10 revisions, each marked [AI] or user (card 77K)."},
        {"screenshot", "{\"view\": \"Perspective\", \"max_width\": 1000}", "A picture of the Perspective viewport."},
        {"screenshot", "{\"from\": \"SW\", \"width\": 2400}", "The model from the south-west, drawn 2400 pixels wide to see its details (2026-12-24)."},
        {"find_commands", "{\"query\": \"round the edges of a solid\"}", "Command names for plain words (FilletEdge first)."},
        {"describe_command", "{\"name\": \"FilletEdge\"}", "FilletEdge's steps, options and its guide."},
        {"describe_tool", "{\"name\": \"push_face\"}", "push_face's arguments and an example."},
        {"get_guide", "{\"topic\": \"solids\"}", "The modeling guide's steps and examples for solids."},
        {"get_markup", "{}", "The newest problem the user marked up."},
        {"get_camera", "{\"view\": \"Perspective\"}", "The Perspective viewport's eye, target and lens."},
        {"get_render_request", "{}", "The picture and prompt the user prepared for an AI rendering."},
        {"run_command", "{\"command\": \"Box 0,0,0 40,20,0 10\"}", "A box 40 x 20 x 10 from the origin; the answer lists the new object's id."},
        {"send_input", "{\"part\": {\"id\": 3, \"edge\": 4}}",
         "To FilletEdge waiting for edges: edge 4 of object 3 (list_edges); then {\"key\": \"Enter\"}. Also {\"text\": \"5\"}, "
         "{\"click\": [10, 0, 0]}, {\"object\": {\"id\": 2}}, {\"objects\": [4, 5]} (BooleanDifference's cutters, then Enter)."},
        {"select", "{\"ids\": [3, 4], \"mode\": \"set\"}", "Only objects 3 and 4 selected, for commands that work on the selection."},
        {"select_parts", "{\"id\": 3, \"edges\": [0, 4]}", "Edges 0 and 4 of object 3 picked; then run_command 'FilletEdge Radius=2' rounds them (no Enter)."},
        {"callouts", "{\"op\": \"add\", \"kind\": \"ask\", \"part\": {\"id\": 3, \"face\": 5}, \"text\": \"Is this the face to round?\"}",
         "A purple question on face 5 of object 3 the user sees in the view; op=list reads the user's callouts, op=reply number=1 done=true text=... marks one done."},
        {"push_face", "{\"id\": 3, \"faces\": [5], \"distance\": 10}",
         "Face 5 of solid 3 (the top, from list_faces) pushed out by 10; boolean left out is auto (joins or carves what it reaches)."},
        {"undo", "{}", "Undoes the last change."},
        {"redo", "{}", "Redoes it."},
        {"set_camera", "{\"view\": \"Perspective\", \"eye\": [120, -160, 90], \"target\": [20, 10, 5], \"lens\": 50}",
         "The Perspective camera looking at the model from the front right."},
        {"nodes", "{\"op\": \"add\", \"kind\": \"crv.divide.length\", \"x\": 200, \"y\": 100}",
         "Adds a Divide by Length node; then {\"op\": \"connect\", \"from\": 1, \"out\": \"Curve\", \"to\": 2, \"in\": \"Curve\"}."},
        {"nodes_kinds", "{\"query\": \"divide curve\"}", "Node kinds for dividing a curve, with their ports."},
        {"describe_node", "{\"kind\": \"crv.divide.length\"}", "How the kind is used, with an example graph."},
        {"run_script", "{\"code\": \"import dnurbs\\nprint(dnurbs.scene())\"}", "Prints the scene from Python (Full permission; the user is asked)."},
        // Batch 31A (docs/commands/ai_native_plan_check.md).
        {"plan",
         "{\"mode\": \"dry_run\", \"calls\": [{\"tool\": \"run_command\", \"command\": \"Box 0,0,0 40,20,0 6\", \"expect\": {\"new\": 1, \"closed\": true, "
         "\"size\": [40, 20, 6]}}, {\"tool\": \"run_command\", \"command\": \"Cylinder 20,10,-1 4 8\"}, {\"tool\": \"select\", \"ids\": [\"$1\"]}, "
         "{\"tool\": \"run_command\", \"command\": \"BooleanDifference\"}, {\"tool\": \"select\", \"ids\": [\"$2\"]}, "
         "{\"tool\": \"send_input\", \"key\": \"Enter\", \"expect\": {\"new\": 1, \"removed\": 2, \"closed\": true}}]}",
         "A box with a hole through it, previewed on a copy: each call's result and whether its expect holds; the model is "
         "unchanged. The same calls with \"mode\": \"run\" make it as one undo step, or take it all back when a call fails."},
        {"batch",  // card 60C
         "{\"commands\": [\"Box 0,0,0 40,20,0 6\", \"Sphere 20,10,6 5\", {\"command\": \"Polyline\", \"inputs\": [\"0,0,0\", \"40,0,0\", \"40,20,0\", \"Enter\"]}]}",
         "A box, a ball on it and a polyline along two of its sides, as one undo step; if any of them failed, none would be "
         "left and the answer would say which one and why. \"dry_run\": true tries them on a copy."},
        {"list_features", "{\"id\": 3}",  // batch 32B
         "Solid 3's holes, fillets, chamfers, bosses ... one a line with their faces and edges; then e.g. run_command 'MoveHole' "
         "and send_input {\"feature\": {\"id\": 3, \"feature\": 0}} to give it hole 0."},
        {"check", "{\"ids\": [3], \"against\": [4], \"clearance\": 0.5}",  // batch 31B
         "Whether objects 3 and 4 are at least 0.5 apart (the nearest distance and where). Also {\"ids\": [3], \"expect\": {\"size\": [40, 20, 6], "
         "\"closed\": true}}, {\"ids\": [3], \"checks\": [\"printable\"], \"min_wall\": 1.2}, {\"ids\": [3], \"checks\": [\"wall\"]}, "
         "{\"ids\": [3], \"symmetry\": \"x\"}."},
        // Batch 32C (docs/commands/ai_native_features.md).
        {"find_objects", "{\"tag\": \"leg\", \"kind\": \"solid\"}", "The solids tagged leg; also {\"name\": \"bracket\"}, {\"min_size\": 50}, {\"face_name\": \"mount\"}."},
        {"name_object", "{\"id\": 3, \"name\": \"left leg\", \"tags\": [\"leg\", \"oak\"]}",
         "Object 3 named left leg and tagged leg and oak; {\"id\": 3, \"face\": 5, \"name\": \"mount\"} names its face 5."},
        {"relations", "{\"ids\": [3, 4]}", "How parts 3 and 4 sit together: touching faces, coaxial, flush, gaps, symmetric. Card 72F: "
                                           "{\"kind\": \"spaces\", \"query\": \"route\", \"room\": \"Bed 1\"} walks from the entrance to Bed 1 "
                                           "(rooms passed, length); {\"kind\": \"spaces\"} lists every room's neighbours, doors, windows and walk."},
        // Batch 33A (docs/commands/ai_native_intents.md); each op's own example: describe_tool intent.
        {"intent", "{\"op\": \"hole\", \"on\": {\"id\": 3, \"face\": 5}, \"diameter\": 6, \"through\": true}",
         "A D6 hole right through solid 3, square to its face 5, in the face's middle; one undo step. The answer lists the "
         "calls it ran (RoundHole ...)."},
        {"read_building", dnmcp::building::kExampleArguments, dnmcp::building::kExampleNote},  // card 35C
        {"schedule", dnmcp::schedule::kExampleArguments, dnmcp::schedule::kExampleNote},  // card 51B
        {"drawings", dnmcp::drawings::kExampleArguments, dnmcp::drawings::kExampleNote},  // card 57E
        {"design_options", dnmcp::options::kExampleArguments, dnmcp::options::kExampleNote},  // card 51C
        {"structure", dnmcp::structsys::kExampleArguments, dnmcp::structsys::kExampleNote},  // card 52E
        {"modifiers", dnmcp::modifiers::kExampleArguments, dnmcp::modifiers::kExampleNote},  // card 62A
        {"params", dnmcp::params::kExampleArguments, dnmcp::params::kExampleNote},  // card 62C
        {"fields", dnmcp::fields::kExampleArguments, dnmcp::fields::kExampleNote},  // card 62D
        {"cloners", dnmcp::cloners::kExampleArguments, dnmcp::cloners::kExampleNote},  // card 62E
        {"export", dnmcp::exporting::kExampleArguments, dnmcp::exporting::kExampleNote},  // card 71A
        {"render_window", dnmcp::renderwindow::kExampleArguments, dnmcp::renderwindow::kExampleNote},  // card THREE-RENDER
        {"adjust_last", dnmcp::adjust::kExampleArguments, dnmcp::adjust::kExampleNote},  // card 71C
        {"assets", dnmcp::assets::kExampleArguments, dnmcp::assets::kExampleNote},  // card 71E
        {"explore", dnmcp::explore::kExampleArguments, dnmcp::explore::kExampleNote},  // card 72C
        {"cloth", dnmcp::cloth::kExampleArguments, dnmcp::cloth::kExampleNote},  // card 63A
        {"read_music", dnmcp::music::kExampleArguments, dnmcp::music::kExampleNote},  // card 64A
        {"design_loop", dnmcp::designloop::kExampleArguments, dnmcp::designloop::kExampleNote},  // batch 55
        {"run_code", "{\"code\": \"for (let i = 0; i < 5; i++) dn.box([i * 30, 0, 0], [i * 30 + 20, 20, 10 + i * 5]);\"}",  // card 37F
         "Five boxes in a row, each 5 taller, as one undo step; the answer lists them. describe_script_api lists dn."},
        {"describe_script_api", "{\"name\": \"loft\"}", "dn.loft's form and an example that runs (query= searches by words)."},
        {"describe_style", "{\"name\": \"classical\"}",  // card 49A
         "The classical style's every layer and where it sits (what inherits from it); name=schema the format, style={...} checks one you wrote."},
        {"find_styles", "{\"query\": \"pilotis ribbon windows\"}", "The styles matching those words, best first (modernist), each with why."},
        {"write_style", "{\"phrase\": \"like Wright but with a flat roof\", \"id\": \"wright-flat\"}",  // card 49F
         "Wright's style read from the words with its roof made flat, kept in this document as wright-flat (one undo step); ArchStyle Style=wright-flat uses it."},
        {"compare_styles", "{\"ids\": [1], \"styles\": [\"classical\", \"modernist\", \"chinese-courtyard\"]}",  // card 49F
         "Mass 1 as three buildings side by side, one tile a style in the diagram grammar (a picture); nothing added to the model."},
        {"describe_component", "{\"name\": \"arch-window\"}",  // card 50A
         "The window type's parameters (defaults in millimetres; * an instance sets it), its recipe and the commands using it; no name lists them all."},
        {"save_as", dnmcp::nodesbuild::kSaveAsExample, dnmcp::nodesbuild::kSaveAsExampleNote},  // card 38C
        {"set_history_value", "{\"id\": 7, \"key\": \"distance\", \"value\": 20}",
         "Extrusion 7 (made with history) made again 20 long; get_object's made_by.history.values lists the keys."},
    };
    static const bool logic = [] {  // cards 35L-0 / 35L-A: view_proportions, reference_image
        for (const auto& x : dnmcp::logic::examples()) e.push_back({x.tool, x.arguments, x.note});
        for (const auto& x : dnmcp::mesh::examples()) e.push_back({x.tool, x.arguments, x.note});  // card 39N
        for (const auto& x : dnmcp::sculpt::examples()) e.push_back({x.tool, x.arguments, x.note});  // card SCULPT-AI-A
        for (const auto& x : dnmcp::storyboard::examples()) e.push_back({x.tool, x.arguments, x.note});  // card 39X2
        for (const auto& x : dnmcp::diagram::examples()) e.push_back({x.tool, x.arguments, x.note});     // card 41C
        for (const auto& x : dnmcp::designmoves::examples()) e.push_back({x.tool, x.arguments, x.note});  // card 74B
        return true;
    }();
    (void)logic;
    return e;
}
const ToolExample* toolExample(const QString& name)
{
    for (const auto& e : toolExamples())
        if (name == QLatin1String(e.tool)) return &e;
    return nullptr;
}

QJsonArray allTools();

// ---- batch 32A (decision 3 of docs/commands/ai_native_features.md): arguments a tool does not know ---------------
// An argument no tool reads was ignored without a word (select all=true selected nothing; nodes_kinds filter= listed
// every kind): it is an error now, naming the tool's own arguments. Empty when all are known (or there is no such
// tool: call() says so).
QString unknownArguments(const QString& tool, const QJsonObject& args)
{
    static const QHash<QString, QStringList> known = [] {
        QHash<QString, QStringList> k;
        for (const auto& v : allTools()) {
            const QJsonObject t = v.toObject();
            k.insert(t.value(QStringLiteral("name")).toString(),
                     t.value(QStringLiteral("inputSchema")).toObject().value(QStringLiteral("properties")).toObject().keys());
        }
        return k;
    }();
    const auto it = known.find(tool);
    if (it == known.end()) return {};
    QStringList unknown;
    for (auto a = args.begin(); a != args.end(); ++a)
        if (!it->contains(a.key())) unknown << a.key();
    if (unknown.isEmpty()) return {};
    const QString theirs = it->isEmpty() ? QStringLiteral("it takes no arguments") : QStringLiteral("its arguments: %1").arg(it->join(QStringLiteral(", ")));
    return QStringLiteral("error: %1 does not know %2 %3 (%4; describe_tool %1 shows them with an example). Nothing was done.")
        .arg(tool, unknown.size() == 1 ? QStringLiteral("the argument") : QStringLiteral("the arguments"), unknown.join(QStringLiteral(", ")), theirs);
}
// ---- end of batch 32A's block --------------------------------------------------------------------------------------

// ---- card 60C: an argument of the wrong type -------------------------------------------------------------------------
// A known argument given as the wrong kind of value (a string where a number is meant, a number where a list is) was
// read as nothing and the tool ran without it. It is an error now, naming the tool's arguments with their types. A
// schema with no type takes anything (nodes id: a number or a node's name); "type": [..] any of them. Checked after
// 59G's readings of guessed arguments, so those keep working. intent is left to its own check (its arguments depend
// on op: dn::intentArgumentError).
namespace strict {
QString kindOf(const QJsonValue& v)
{
    switch (v.type()) {
    case QJsonValue::String: return QStringLiteral("a string");
    case QJsonValue::Double: return std::floor(v.toDouble()) == v.toDouble() ? QStringLiteral("an integer") : QStringLiteral("a number");
    case QJsonValue::Bool: return QStringLiteral("true/false");
    case QJsonValue::Array: return QStringLiteral("a list");
    case QJsonValue::Object: return QStringLiteral("an object");
    default: return QStringLiteral("null");
    }
}
QStringList typesOf(const QJsonObject& schema)
{
    const QJsonValue t = schema.value(QStringLiteral("type"));
    QStringList types;
    if (t.isString()) types << t.toString();
    for (const auto& x : t.toArray()) types << x.toString();
    return types;
}
bool fitsType(const QJsonValue& v, const QString& type)
{
    if (type == u"string") return v.isString();
    if (type == u"number") return v.isDouble();
    if (type == u"integer") return v.isDouble() && std::floor(v.toDouble()) == v.toDouble();
    if (type == u"boolean") return v.isBool();
    if (type == u"array") return v.isArray();
    if (type == u"object") return v.isObject();
    if (type == u"null") return v.isNull();
    return true;
}
// Empty when `v` fits `schema` (one level into a list's items); else what was expected.
QString misfit(const QJsonValue& v, const QJsonObject& schema)
{
    const QStringList types = typesOf(schema);
    if (types.isEmpty()) return {};
    bool fits = false;
    for (const QString& t : types) fits = fits || fitsType(v, t);
    if (!fits) return types.join(QStringLiteral(" or "));
    if (v.isArray() && types.contains(QStringLiteral("array"))) {
        const QJsonObject items = schema.value(QStringLiteral("items")).toObject();
        const QStringList itemTypes = typesOf(items);
        if (itemTypes.isEmpty() || itemTypes.contains(QStringLiteral("object")) || itemTypes.contains(QStringLiteral("array"))) return {};
        for (const auto& x : v.toArray()) {
            bool ok = false;
            for (const QString& t : itemTypes) ok = ok || fitsType(x, t);
            if (!ok) return QStringLiteral("a list of %1 (one item is %2)").arg(itemTypes.join(QStringLiteral(" or ")), kindOf(x));
        }
    }
    return {};
}
// The deliberate readings of a single value for a list (batch 28A: get_object ids=3, list_faces ids=3).
bool singleForList(const QString& tool, const QString& arg)
{
    return arg == u"ids" && (tool == u"get_object" || tool == u"list_faces" || tool == u"list_edges" || tool == u"list_vertices");
}
QString typeName(const QJsonObject& schema)
{
    const QStringList types = typesOf(schema);
    if (types.isEmpty()) return QStringLiteral("any");
    if (types == QStringList{QStringLiteral("array")}) {
        const QStringList items = typesOf(schema.value(QStringLiteral("items")).toObject());
        return items.isEmpty() ? QStringLiteral("list") : QStringLiteral("list of %1").arg(items.join(QStringLiteral("/")));
    }
    return types.join(QStringLiteral("/"));
}
}  // namespace strict

QString wrongTypes(const QString& tool, const QJsonObject& args)
{
    if (tool == u"intent") return {};
    static const QHash<QString, QJsonObject> schemas = [] {
        QHash<QString, QJsonObject> k;
        for (const auto& v : allTools()) {
            const QJsonObject t = v.toObject();
            k.insert(t.value(QStringLiteral("name")).toString(), t.value(QStringLiteral("inputSchema")).toObject().value(QStringLiteral("properties")).toObject());
        }
        return k;
    }();
    const auto it = schemas.find(tool);
    if (it == schemas.end()) return {};
    QStringList bad;
    for (auto a = args.begin(); a != args.end(); ++a) {
        const QJsonObject s = it->value(a.key()).toObject();
        if (s.isEmpty() || a.value().isNull()) continue;  // unknown: unknownArguments says so; null: as if left out
        QString want = strict::misfit(a.value(), s);
        if (!want.isEmpty() && strict::singleForList(tool, a.key()) && a.value().isDouble()) want.clear();
        if (!want.isEmpty()) bad << QStringLiteral("%1 is %2 (given %3)").arg(a.key(), want, strict::kindOf(a.value()));
    }
    if (bad.isEmpty()) return {};
    QStringList theirs;
    const QStringList keys = it->keys();
    for (const QString& k : keys) theirs << QStringLiteral("%1 (%2)").arg(k, strict::typeName(it->value(k).toObject()));
    return QStringLiteral("error: %1: %2. Its arguments: %3 (describe_tool %1 shows them with an example). Nothing was done.")
        .arg(tool, bad.join(QStringLiteral("; ")), theirs.join(QStringLiteral(", ")));
}
// ---- end of card 60C's block -----------------------------------------------------------------------------------------

// ---- card 59G: the arguments AI clients guessed in scoring 59E-2, read as what they meant ---------------------------
// screenshot zoom= / zoom_extents= / camera="SW", set_camera direction=[x, y, z] / from= / to=, intent text= and no op=:
// each cost an error and a second call. Read as the tool's own arguments, said in the answer ("read as ..."); anything
// else unknown is still refused (unknownArguments).
QJsonObject readGuessedArguments(const QString& tool, QJsonObject a, QStringList& said)
{
    auto truthy = [](const QJsonValue& v) {
        if (v.isBool()) return v.toBool();
        if (v.isDouble()) return v.toDouble() != 0;
        const QString s = v.toString().trimmed().toLower();
        return !s.isEmpty() && s != u"false" && s != u"no" && s != u"0" && s != u"none";
    };
    if (tool == u"screenshot" || tool == u"set_camera") {
        for (const char* k : {"zoom", "zoom_extents", "zoom_to_fit", "zoomextents", "extents", "frame", "fit_view", "fit_all"})
            if (a.contains(QLatin1String(k))) {
                const QJsonValue v = a.take(QLatin1String(k));
                if (!a.contains(QStringLiteral("fit")) && truthy(v)) a["fit"] = true;
                said << QStringLiteral("%1= read as fit=true").arg(QLatin1String(k));
            }
        for (const char* k : {"camera", "direction", "look_from", "from_side", "view_from"}) {
            if (!a.contains(QLatin1String(k))) continue;
            const QJsonValue v = a.value(QLatin1String(k));
            if (v.isString()) {
                a.remove(QLatin1String(k));
                if (!a.contains(QStringLiteral("from"))) a["from"] = v;
                said << QStringLiteral("%1=\"%2\" read as from=\"%2\"").arg(QLatin1String(k), v.toString());
            } else if (tool == u"set_camera" && v.isArray() && v.toArray().size() == 3 && !a.contains(QStringLiteral("eye"))) {
                // A direction looked along: the eye back from the target (or the origin), then framed.
                a.remove(QLatin1String(k));
                const QJsonArray d = v.toArray(), t = a.value(QStringLiteral("target")).toArray();
                const double len = std::sqrt(d[0].toDouble() * d[0].toDouble() + d[1].toDouble() * d[1].toDouble() + d[2].toDouble() * d[2].toDouble());
                if (len > 0) {
                    const double tx = t.size() == 3 ? t[0].toDouble() : 0, ty = t.size() == 3 ? t[1].toDouble() : 0, tz = t.size() == 3 ? t[2].toDouble() : 0;
                    a["target"] = QJsonArray{tx, ty, tz};
                    a["eye"] = QJsonArray{tx - d[0].toDouble() / len * 1000, ty - d[1].toDouble() / len * 1000, tz - d[2].toDouble() / len * 1000};
                    if (!a.contains(QStringLiteral("fit"))) a["fit"] = true;
                    said << QStringLiteral("%1=[x, y, z] read as the direction looked along (eye back from the target), framed").arg(QLatin1String(k));
                }
            }
        }
        for (const auto& [from, to] : {std::pair<const char*, const char*>{"position", "eye"}, {"camera_position", "eye"}, {"look_at", "target"}, {"to", "target"},
                                       {"center", "target"}, {"centre", "target"}})
            if (a.contains(QLatin1String(from)) && !a.contains(QLatin1String(to)) && a.value(QLatin1String(from)).isArray()) {
                a[QLatin1String(to)] = a.take(QLatin1String(from));
                said << QStringLiteral("%1= read as %2=").arg(QLatin1String(from), QLatin1String(to));
            }
        if (a.value(QStringLiteral("from")).isArray() && !a.contains(QStringLiteral("eye"))) {
            a["eye"] = a.take(QStringLiteral("from"));
            said << QStringLiteral("from=[x, y, z] read as eye=");
        }
    }
    if (tool == u"intent") {
        for (const char* k : {"text", "prompt", "description", "words", "phrase"})
            if (a.contains(QLatin1String(k)) && !a.contains(QStringLiteral("say")) && a.value(QLatin1String(k)).isString()) {
                a["say"] = a.take(QLatin1String(k));
                said << QStringLiteral("%1= read as say=").arg(QLatin1String(k));
            }
        if (!a.contains(QStringLiteral("op"))) {
            bool mass = a.contains(QStringLiteral("ops")) || a.contains(QStringLiteral("form"));
            bool notBuilding = false;
            if (!mass && a.value(QStringLiteral("say")).isString()) {
                const std::string words = a.value(QStringLiteral("say")).toString().toStdString();
                const auto R = dn::arch::mass::say::read(words, 1000);
                mass = !R.empty() || !R.ask.empty();
                // Card 58H (batch46 line 253): a shape's words ("a twisted vase", "a flowing bench") read as a mass only
                // when they name architecture (or building=, storeys=, height= are given); else the op is asked for.
                const bool archArgs = a.contains(QStringLiteral("building")) || a.contains(QStringLiteral("storeys")) ||
                                      a.contains(QStringLiteral("height"));
                if (mass && !archArgs && !dn::arch::mass::say::namesArchitecture(words)) mass = false, notBuilding = true;
            }
            if (mass) {
                a["op"] = QStringLiteral("mass");
                said << QStringLiteral("no op=: the words are a mass's, read as op=mass");
            } else if (notBuilding) {
                said << QStringLiteral("no op=: the words describe a form but name no building, so they were not read as "
                                       "op=mass (a building's mass). Say which op= (describe_tool intent lists them): op=form_style "
                                       "for an object in a form language, op=mass building=true for a building");
            }
        }
    }
    return a;
}

// The note said before a tool's own answer.
QJsonObject withNote(QJsonObject r, const QStringList& said)
{
    if (said.isEmpty()) return r;
    QJsonArray c = r.value(QStringLiteral("content")).toArray();
    c.prepend(QJsonObject{{"type", "text"}, {"text", QStringLiteral("(%1.)").arg(said.join(QStringLiteral("; ")))}});
    r["content"] = c;
    return r;
}

// 2026-12-23 (roadmap item 15): a call that took 2 s or more says so, after its answer, so a client knows what is slow
// here and plans by it (it had no way to tell a 0.1 s call from a 40 s one).
QJsonObject withTime(QJsonObject r, qint64 ms)
{
    if (ms < 2000) return r;
    QJsonArray c = r.value(QStringLiteral("content")).toArray();
    c.append(QJsonObject{{"type", "text"}, {"text", QStringLiteral("(this call took %1 s)").arg(double(ms) / 1000.0, 0, 'f', 1)}});
    r["content"] = c;
    return r;
}

// describe_tool's answer for one tool (nullopt when there is no such tool).
std::optional<QJsonObject> describeTool(const QString& name)
{
    for (const auto& v : allTools()) {
        const QJsonObject t = v.toObject();
        if (t.value(QStringLiteral("name")).toString().compare(name, Qt::CaseInsensitive) != 0) continue;
        const QJsonObject schema = t.value(QStringLiteral("inputSchema")).toObject();
        const QJsonArray required = schema.value(QStringLiteral("required")).toArray();
        QJsonArray args;
        const QJsonObject props = schema.value(QStringLiteral("properties")).toObject();
        for (auto it = props.begin(); it != props.end(); ++it) {
            const QJsonObject p = it.value().toObject();
            QJsonObject a{{"name", it.key()}, {"type", p.value(QStringLiteral("type"))}, {"required", required.contains(it.key())}};
            if (p.contains(QStringLiteral("enum"))) a["values"] = p.value(QStringLiteral("enum"));
            if (p.contains(QStringLiteral("properties"))) {
                QStringList fields;
                const QJsonObject sub = p.value(QStringLiteral("properties")).toObject();
                for (auto f = sub.begin(); f != sub.end(); ++f) fields << f.key();
                a["fields"] = QJsonArray::fromStringList(fields);
            }
            if (p.contains(QStringLiteral("description"))) a["description"] = p.value(QStringLiteral("description"));
            args.append(a);
        }
        QJsonObject o{{"tool", t.value(QStringLiteral("name"))}, {"what", t.value(QStringLiteral("description"))}, {"arguments", args}};
        if (const ToolExample* e = toolExample(t.value(QStringLiteral("name")).toString()))
            o["example"] = QJsonObject{{"arguments", QJsonDocument::fromJson(e->arguments).object()}, {"what_it_does", QString::fromUtf8(e->note)}};
        if (t.value(QStringLiteral("name")).toString() == u"intent") {  // batch 33A + 33B: each op with its arguments and an example
            QJsonArray ops = intentOpsJson();
            for (const auto& v : dnmcp::intentOpsDescribed()) ops.append(v);
            for (const auto& v : dnmcp::freeform::opsDescribed()) ops.append(v);  // batch 34B
            for (const auto& v : dnmcp::subdIntentOpsDescribed()) ops.append(v);  // card 34C
            for (const auto& v : dnmcp::hard::opsDescribed()) ops.append(v);  // card 34D
            for (const auto& v : dnmcp::formstyle::opsDescribed()) ops.append(v);  // card 61A
            for (const auto& v : dnmcp::jewelry::opsDescribed()) ops.append(v);  // card 66G
            if (!dn::paused::intentOpDomain("vehicle"))
                for (const auto& v : dnmcp::vehicle::opsDescribed()) ops.append(v);  // card 67E; PAUSEAI: not while paused
            for (const auto& v : dnmcp::design::opsDescribed()) ops.append(v);  // card 74D
            for (const auto& v : dnmcp::arch::opsDescribed()) ops.append(v);  // card 35B
            o["ops"] = ops;
        }
        return o;
    }
    return std::nullopt;
}

// ---- 2026-12-23 (docs/commands/mcp_tool_list.md): answers that fit ---------------------------------------------------
// What a tool call answers goes into the AI client's context whole, and a client refuses or files away an answer that
// is too long (one at about 25 000 tokens). Measured on a building of 321 objects: check with no ids 141 KB (1584
// passing rows), get_scene 66 KB, the command that made it 27 KB (one line an object, its own words last),
// describe_tool intent 141 KB. So, in what goes back to the client (not in what the bridge's own code reads):
// - a run of more than kManyRows "new:" or "changed:" lines: the alike ones (same kind, name, layer) are one line with
//   their ids as ranges and their sizes' range; a long "new object ids" list is written as ranges;
// - get_scene on more than kManyObjects objects: the alike ones are one row (ids, count, the box round them all);
//   all=true lists every object, layer= / name= only those;
// - check on the whole model (no ids) with more than kManyRows rows: the passing rows are left out and counted
//   (all=true keeps them); a run of "not checked" lines that say the same is one line;
// - any answer over kAnswerCap characters ends at a line with what was left out (4 x that with all=true / full=true).
// DNURBS_MCP_FULL_ANSWERS=1 gives the answers as before (scripts that read every row: tools/eval/evallib.py sets it).
constexpr int kManyRows = 40, kManyObjects = 120;
constexpr qsizetype kAnswerCap = 90000;

bool fullAnswers() { return qEnvironmentVariableIntValue("DNURBS_MCP_FULL_ANSWERS") > 0; }

// Ids as ranges: 2, 3, 4, 7, 9, 10 -> "2-4, 7, 9, 10".
QString idRanges(QList<qint64> ids)
{
    std::sort(ids.begin(), ids.end());
    QStringList parts;
    for (qsizetype i = 0; i < ids.size();) {
        qsizetype j = i;
        while (j + 1 < ids.size() && ids[j + 1] == ids[j] + 1) ++j;
        if (j - i >= 2) parts << QStringLiteral("%1-%2").arg(ids[i]).arg(ids[j]);
        else
            for (qsizetype k = i; k <= j; ++k) parts << QString::number(ids[k]);
        i = j + 1;
    }
    return parts.join(QStringLiteral(", "));
}

// A run of "new: id ..." (or "changed: id ...") lines with the alike ones as one line.
QStringList alikeObjectLines(const QStringList& run)
{
    static const QRegularExpression re(QStringLiteral("^(new|changed): id (\\d+) (\\S+)(?: (\\S+) x (\\S+) x (\\S+))?( .*)?$"));
    struct Group {
        QString word, kind, rest;
        QList<qint64> ids;
        double lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0};
        bool sized = false;
        QStringList lines;  // as they were, for a group of one or two
    };
    QList<Group> groups;
    QHash<QString, int> at;
    for (const QString& line : run) {
        const auto m = re.match(line);
        if (!m.hasMatch()) return run;  // not the lines this knows: left as they are
        const QString key = m.captured(1) + QLatin1Char('|') + m.captured(3) + QLatin1Char('|') + m.captured(7);
        auto it = at.find(key);
        if (it == at.end()) {
            it = at.insert(key, int(groups.size()));
            Group g;
            g.word = m.captured(1), g.kind = m.captured(3), g.rest = m.captured(7);
            groups.append(g);
        }
        Group& g = groups[*it];
        g.ids << m.captured(2).toLongLong();
        g.lines << line;
        if (!m.captured(4).isEmpty()) {
            const double v[3] = {m.captured(4).toDouble(), m.captured(5).toDouble(), m.captured(6).toDouble()};
            for (int k = 0; k < 3; ++k) {
                g.lo[k] = g.sized ? std::min(g.lo[k], v[k]) : v[k];
                g.hi[k] = g.sized ? std::max(g.hi[k], v[k]) : v[k];
            }
            g.sized = true;
        }
    }
    QStringList out;
    for (const Group& g : groups) {
        if (g.ids.size() < 3) {
            out << g.lines;
            continue;
        }
        QString line = QStringLiteral("%1: %2 x %3%4: ids %5").arg(g.word).arg(g.ids.size()).arg(g.kind, g.rest, idRanges(g.ids));
        if (g.sized) {
            QStringList size;
            bool same = true;
            for (int k = 0; k < 3; ++k) {
                same = same && g.lo[k] == g.hi[k];
                size << (g.lo[k] == g.hi[k] ? QString::number(g.lo[k], 'g', 6) : QStringLiteral("%1..%2").arg(QString::number(g.lo[k], 'g', 4), QString::number(g.hi[k], 'g', 4)));
            }
            line += QStringLiteral("; %1 %2").arg(same ? QStringLiteral("each") : QStringLiteral("sizes"), size.join(QStringLiteral(" x ")));
        }
        out << line;
    }
    return out;
}

// get_scene's rows with the alike ones as one row: the same in everything but id, box, size, selected and named faces.
QStringList alikeSceneRows(const QList<QJsonObject>& rows, int* groupsMade)
{
    struct Group {
        QJsonObject shared;
        QList<qint64> ids;
        double lo[3], hi[3], slo[3], shi[3];
        int selected = 0;
        QList<QJsonObject> firstTwo;  // as they were, for a group of one or two
    };
    QList<Group> groups;
    QHash<QString, int> at;
    auto three = [](const QJsonValue& v, double* out) {
        const QJsonArray a = v.toArray();
        for (int k = 0; k < 3; ++k) out[k] = a.at(k).toDouble();
        return a.size() == 3;
    };
    for (const QJsonObject& row : rows) {
        QJsonObject shared = row;
        for (const char* k : {"id", "min", "max", "size", "selected", "named_faces", "stamp"}) shared.remove(QLatin1String(k));
        const QString key = QString::fromUtf8(QJsonDocument(shared).toJson(QJsonDocument::Compact));
        double mn[3] = {0, 0, 0}, mx[3] = {0, 0, 0}, sz[3] = {0, 0, 0};
        const bool boxed = three(row.value(QStringLiteral("min")), mn) && three(row.value(QStringLiteral("max")), mx) && three(row.value(QStringLiteral("size")), sz);
        const auto it = boxed ? at.constFind(key) : at.constEnd();  // an object with no box is a row of its own
        if (it == at.constEnd()) {
            Group g;
            g.shared = shared;
            g.firstTwo << row;
            g.ids << row.value(QStringLiteral("id")).toInteger();
            g.selected += row.value(QStringLiteral("selected")).toBool();
            for (int k = 0; k < 3; ++k) g.lo[k] = mn[k], g.hi[k] = mx[k], g.slo[k] = g.shi[k] = sz[k];
            groups.append(g);
            if (boxed) at.insert(key, int(groups.size()) - 1);
            continue;
        }
        Group& g = groups[*it];
        if (g.firstTwo.size() < 2) g.firstTwo << row;
        g.ids << row.value(QStringLiteral("id")).toInteger();
        g.selected += row.value(QStringLiteral("selected")).toBool();
        for (int k = 0; k < 3; ++k) {
            g.lo[k] = std::min(g.lo[k], mn[k]), g.hi[k] = std::max(g.hi[k], mx[k]);
            g.slo[k] = std::min(g.slo[k], sz[k]), g.shi[k] = std::max(g.shi[k], sz[k]);
        }
    }
    QStringList out;
    for (const Group& g : groups) {
        if (g.ids.size() < 3) {
            for (const QJsonObject& row : g.firstTwo) out << compactRow(row);
            continue;
        }
        if (groupsMade) ++*groupsMade;
        auto arr = [](const double* v) { return QJsonArray{v[0], v[1], v[2]}; };
        QJsonObject row = g.shared;
        row["ids"] = idRanges(g.ids);
        row["count"] = int(g.ids.size());
        if (g.selected) row["selected"] = g.selected == g.ids.size() ? QJsonValue(true) : QJsonValue(QStringLiteral("%1 of them").arg(g.selected));
        row["min"] = arr(g.lo), row["max"] = arr(g.hi);  // the box round them all
        if (g.slo[0] == g.shi[0] && g.slo[1] == g.shi[1] && g.slo[2] == g.shi[2]) row["each_size"] = arr(g.slo);
        else row["sizes_from"] = arr(g.slo), row["sizes_to"] = arr(g.shi);
        out << compactRow(row);
    }
    return out;
}

// One text of an answer, made to fit (see above). tool and args: the call it answers.
QString fitText(const QString& tool, const QJsonObject& args, const QString& text)
{
    const bool all = args.value(QStringLiteral("all")).toBool() || args.value(QStringLiteral("full")).toBool();
    QStringList lines = text.split(QLatin1Char('\n'));
    bool changed = false;
    // 1. runs of "new:" / "changed:" lines
    {
        QStringList out;
        for (qsizetype i = 0; i < lines.size();) {
            qsizetype indent = 0;  // a call inside a batch or a plan is written two spaces in
            while (indent < lines[i].size() && lines[i][indent] == u' ') ++indent;
            const QStringView body = QStringView(lines[i]).mid(indent);
            const QString word = (body.startsWith(u"new: id ") ? QStringLiteral("new: id ") : body.startsWith(u"changed: id ") ? QStringLiteral("changed: id ") : QString());
            if (word.isEmpty()) {
                out << lines[i++];
                continue;
            }
            const QString start = QString(indent, u' ') + word;
            QStringList run;
            qsizetype j = i;
            for (; j < lines.size() && lines[j].startsWith(start); ++j) run << lines[j].mid(indent);
            if (run.size() > kManyRows) {
                const QStringList grouped = alikeObjectLines(run);
                if (grouped.size() < run.size()) {
                    out << QString(indent, u' ')
                               + QStringLiteral("(%1 %2 objects: the alike ones (same kind, name and layer) are one line, with their ids; get_object ids=[..] gives any of them)")
                                     .arg(run.size()).arg(word.startsWith(u'n') ? QStringLiteral("new") : QStringLiteral("changed"));
                    changed = true;
                }
                for (const QString& g : grouped) out << QString(indent, u' ') + g;
            } else {
                out << lines.mid(i, j - i);
            }
            i = j;
        }
        lines = out;
    }
    // 2. a long list of ids
    static const QRegularExpression idList(QStringLiteral("^(new object ids|removed object ids): \\[ ([-\\d, ]+) \\]$"));
    for (QString& line : lines) {
        const auto m = idList.match(line);
        if (!m.hasMatch()) continue;
        QList<qint64> ids;
        for (const QString& t : m.captured(2).split(QLatin1Char(','), Qt::SkipEmptyParts)) ids << t.trimmed().toLongLong();
        if (ids.size() <= kManyRows) continue;
        line = QStringLiteral("%1: %2 (%3 ids)").arg(m.captured(1), idRanges(ids)).arg(ids.size());
        changed = true;
    }
    // 3. get_scene: the alike objects as one row
    if (tool == u"get_scene" && !all && !args.contains(QStringLiteral("layer")) && !args.contains(QStringLiteral("name"))) {
        const qsizetype head = lines.indexOf(QStringLiteral("objects (one a line):"));
        qsizetype end = head + 1;
        QList<QJsonObject> rows;
        while (head >= 0 && end < lines.size() && lines[end].startsWith(QStringLiteral("{\"id\":"))) {
            rows << QJsonDocument::fromJson(lines[end].toUtf8()).object();
            ++end;
        }
        if (rows.size() > kManyObjects) {
            int groups = 0;
            const QStringList grouped = alikeSceneRows(rows, &groups);
            if (groups > 0) {
                QStringList out = lines.mid(0, head);
                out << QStringLiteral("objects (%1; the alike ones, same kind, layer and name, are one row: ids as ranges, count, min and max the box round them "
                                      "all, each_size or sizes_from / sizes_to; get_scene all=true lists every object, layer= or name= only those, each on "
                                      "its own row):")
                           .arg(rows.size());
                out << grouped << lines.mid(end);
                lines = out;
                changed = true;
            }
        }
    }
    // 4. check on the whole model: the passing rows left out; "not checked" lines that say the same as one
    if (tool == u"check" && !all && !args.contains(QStringLiteral("ids")) && !args.contains(QStringLiteral("id"))) {
        const qsizetype head = lines.indexOf(QStringLiteral("results (one a line):"));
        qsizetype end = head + 1;
        while (head >= 0 && end < lines.size() && lines[end].startsWith(u'{')) ++end;
        if (head >= 0 && end - head - 1 > kManyRows) {
            QStringList kept;
            int passed = 0;
            for (qsizetype i = head + 1; i < end; ++i) {
                if (QJsonDocument::fromJson(lines[i].toUtf8()).object().value(QStringLiteral("pass")).toBool()) ++passed;
                else kept << lines[i];
            }
            if (passed > 0) {
                QStringList out = lines.mid(0, head);
                out << QStringLiteral("results (the rows that did not pass; the %1 that passed are left out of a check of the whole model: check ids=[..] "
                                      "gives an object's numbers, all=true every row):")
                           .arg(passed);
                if (kept.isEmpty()) out << QStringLiteral("(none)");
                out << kept << lines.mid(end);
                lines = out;
                changed = true;
            }
        }
        static const QRegularExpression skipped(QStringLiteral("^- object (\\d+) (.*)$"));
        QStringList out;
        for (qsizetype i = 0; i < lines.size();) {
            const auto m = skipped.match(lines[i]);
            if (!m.hasMatch()) {
                out << lines[i++];
                continue;
            }
            QList<qint64> ids{m.captured(1).toLongLong()};
            qsizetype j = i + 1;
            for (; j < lines.size(); ++j) {
                const auto n = skipped.match(lines[j]);
                if (!n.hasMatch() || n.captured(2) != m.captured(2)) break;
                ids << n.captured(1).toLongLong();
            }
            if (ids.size() > 3) {
                out << QStringLiteral("- objects %1 (%2 of them), each %3").arg(idRanges(ids)).arg(ids.size()).arg(m.captured(2));
                changed = true;
            } else {
                out << lines.mid(i, j - i);
            }
            i = j;
        }
        lines = out;
    }
    QString fitted = changed ? lines.join(QLatin1Char('\n')) : text;
    // 5. the net
    const qsizetype cap = all ? 4 * kAnswerCap : kAnswerCap;
    if (fitted.size() > cap) {
        qsizetype k = fitted.lastIndexOf(QLatin1Char('\n'), cap);
        if (k < cap / 2) k = cap;
        const qsizetype whole = fitted.size();
        fitted = fitted.left(k) + QStringLiteral("\n(This answer is cut here: %1 of its %2 characters are shown, so that it fits an AI client's context. Ask for less at "
                                                 "a time: fewer ids, a filter (layer=, name=, query=), a limit, one part or one op.)")
                                      .arg(k).arg(whole);
    }
    return fitted;
}

// A tool call's answer as it goes back to the client.
QJsonObject fitForClient(const QString& tool, const QJsonObject& args, QJsonObject result)
{
    if (fullAnswers()) return result;
    QJsonArray content = result.value(QStringLiteral("content")).toArray();
    bool changed = false;
    for (qsizetype i = 0; i < content.size(); ++i) {
        QJsonObject c = content[i].toObject();
        if (c.value(QStringLiteral("type")).toString() != u"text") continue;
        const QString was = c.value(QStringLiteral("text")).toString();
        if (was.size() < 2000) continue;
        const QString now = fitText(tool, args, was);
        if (now == was) continue;
        c["text"] = now;
        content[i] = c;
        changed = true;
    }
    if (changed) result["content"] = content;
    return result;
}

// What initialize gives as the server's instructions; get_guide topic=start gives the same text (clients cut it short).
QString serverInstructions()
{
    return
                    QStringLiteral("Sophicfire is a NURBS modeler like Rhino. Commands follow Rhino's names and are run as typed on the command line "
                                   "(run_command), units are the model's (get_state). Look before and after changing things (get_scene, "
                                   "screenshot). The user sees every step in Sophicfire, marked [AI], and can undo it. What you may do is set by "
                                   "the user in Sophicfire (Tools > MCP Permissions).")
                        // Batch 26B (docs/commands/mcp_knowledge.md): how to use the commands.
                        + QStringLiteral(
                            "\n\nLook first: before changing an object, look at it: get_scene gives every object's size, "
                            "get_object its details (closed, volume ...), list_faces and list_edges a solid's faces and edges by index "
                            "(type, where, neighbours, tangent, fillets), each with a lasting name (top, hole1.wall, side.north|top). Names survive edits; indices don't."
                            // 2026-12-23 (docs/commands/mcp_tool_list.md): a client may cut this text short (the Claude
                            // desktop app's Code tab at 4096 characters of 44 143, measured), so what comes first has to
                            // stand alone: which tool for what, and where the rest is read. Kept within the first 2000.
                            "\n\nWhich tool (this text is long and some clients show only its start: get_guide topic=start gives all of it):\n"
                            "- a command by its name: run_command (describe_command NAME: its steps and options; find_commands: names by plain words);\n"
                            "- a usual feature on a part, parts put in place, a building, a SubD form: intent (describe_tool name=intent op=NAME);\n"
                            "- calls that belong together: plan or batch, all or nothing, one undo step; a result with requirements (sizes, gaps, walls, "
                            "continuity): check before handing in;\n"
                            "- parametric work: nodes; geometry worked out by code: run_code; from a reference image or a vague brief: get_guide topic=logic first;\n"
                            "- before a task of a kind: get_guide (no topic: the topics). tools/list keeps long descriptions short: describe_tool NAME gives "
                            "a tool in full with an example call, describe_tool name=NAME arg=ARG one argument."
                            "\n\nUsing commands:\n"
                            "- Numbers are in the model's units (get_state 'units', usually millimeters). Z is up; the Top view looks down "
                            "on the XY plane. Points are typed x,y,z with no spaces ('10,0,5'); 'x,y' alone is on the construction plane "
                            "(z 0 by default). A number where a point or distance is asked is a length (a radius, a height).\n"
                            "- One command a line: the name, then its inputs in the order it asks, separated by spaces. The prompt "
                            "lists its options in brackets ('( Solid=No Radius=1 )'). Every command takes options as Name=Value "
                            "('ExtrudeCrv Solid=Yes 10', 'Polygon NumSides=6 ...'): it sets the option to that value, whatever it "
                            "was (some options are remembered between runs, others start from their default each time: "
                            "describe_command says which; give the ones you need each time). Options written "
                            "right after the command's name also reach later prompts ('Copy InPlace=Yes', 'Rotate Copy=Yes ...') "
                            "and commands that run at once on the selection; one no prompt offered is reported as not used. "
                            "Typing an option's name alone still works (a Yes/No option flips). describe_command shows the form "
                            "each command takes.\n"
                            "- Some commands work on what is selected first (Move, Copy, BooleanUnion, Join, ExtrudeCrv ...): select by id "
                            "with select (ids from get_scene or from what run_command made), then run them. Others ask for their objects "
                            "after they start; a command that needs an edge or a face (FilletEdge, MoveFace, ExtractSrf ...) is given it "
                            "with send_input part= (below) or click=[x,y,z] at a point on that edge or face. A command waiting for a "
                            "curve or for objects (Sweep1's rail and cross-sections, ArrayCrv's path, Project's surfaces) is given each "
                            "by id with send_input object={\"id\": 3} (a curve's end: {\"id\": 3, \"end\": \"start\"}), then "
                            "send_input key=Enter when it collects several. A click the view does not show turns the view to it for the click, then back: the camera stays as it was.\n"
                            "- A command still waiting shows its prompt in run_command's answer and in get_state: give it the next input "
                            "with send_input (text, Enter to finish or accept, a click), or key Escape to cancel it. Don't start a new "
                            "command while one waits unless you mean to cancel it. With nothing waiting, Enter does nothing (it does not "
                            "repeat the last command through MCP): run_command it again.\n"
                            "- Not sure how a command is used? describe_command NAME gives its structure, exported from the command "
                            "itself for every command (how it takes objects, its steps in order and what each wants, its options with "
                            "their kinds, values, defaults and whether they are remembered), then its hand-written guide with an "
                            "example that runs when it has one; find_commands finds names by plain words ('array along a curve'). "
                            "describe_tool NAME gives one of these tools' arguments and an example call (push_face, send_input ...).\n"
                            // Card 59G: scoring 59E-2 / 59G clients went the long way round for curved buildings.
                            "- A curved or non-orthogonal building (flowing, twisted, leaning, a walkable slope, pixel-stacked, crumpled): "
                            "intent op=mass say=\"<the brief's words>\" size=[w, d] height= building=true makes the mass and the building on it "
                            "(BuildingFromMass) in one call and answers with check curved's summary; then screenshot from=\"SW\". "
                            "get_guide topic=curved_buildings gives the method.")
                        // Batch 27A (docs/commands/mcp_ai_modeling.md): faces and edges by index.
                        + QStringLiteral(
                            "\n\nFaces and edges by name: rather than clicking on a face or an edge, use the names (or indices) from "
                            "list_faces / list_edges. select_parts picks them before a command (FilletEdge and ChamferEdge start "
                            "with picked edges); send_input part={\"id\":…, \"edge\":\"side.north|top\"} (or \"face\":\"top\") gives one to a command "
                            "waiting for it; push_face pushes a solid's faces by a distance (joining or carving what it reaches). "
                            "Names survive edits; indices don't: a face keeps its name through booleans, fillets, chamfers, pushes and "
                            "face moves (a split one becomes top.a / top.b, a cutter's faces hole1.wall ...; an edge is named by its two "
                            "faces), so there is no need to list again after every edit. Use the short name; the long_name when two "
                            "could be meant or to see where a face came from. A name that is gone is refused with the most similar part "
                            "now and why: decide yourself, nothing is guessed.")
                        // Batch 29C (docs/commands/mcp_ai_round3.md): meshes and SubD by index too.
                        + QStringLiteral(
                            " Meshes and SubD too: list_faces, list_edges and list_vertices give their parts (a big mesh: filter "
                            "with near=[x,y,z] or normal=[x,y,z]); select_parts picks a SubD's faces, edges or vertices as "
                            "Ctrl+Shift does (then Crease, Bevel, ExtrudeSubD ... or Move), and send_input part= gives one to "
                            "InsertEdge, ExtractMeshFaces, DeleteMeshFaces and the like.")

                        // Card 39I (docs/commands/callout.md): the user's callouts.
                        + QStringLiteral(
                            "\n\nCallouts: the user may put numbered notes in the scene (get_scene says how many are open). Before "
                            "changing the model read them (callouts op=list): change = to be changed, keep = do NOT touch what is in its "
                            "scope, ask = a question. When one is done, callouts op=reply number=N done=true text=what you did. To ask "
                            "the user about a place, callouts op=add kind=ask.")
                        // Batch 27C (docs/commands/mcp_ai_modeling.md): the modeling guide.
                        + QStringLiteral("\n\nModeling guide: before a task, read get_guide for its topic (get_guide with no topic lists them: "
                                         "basics, solids, fillets, sdf ...; buildings, sites, terrain, maps and analyses by node: building_tasks): steps and examples that run. run_command answers start with "
                                         "'error:' and the reason when the command failed or was cancelled, and list each new or changed "
                                         "object with its id, kind and size.")
                        + QString::fromLatin1(kNodesInstructions)
                        // Batch 31A (docs/commands/ai_native_plan_check.md): plan.
                        + QStringLiteral(
                            "\n\nPlan before doing: several calls that belong together (a part made in a few commands) go in one "
                            "plan call, written as the single tools take them, each with an optional expect ({\"new\": 1, "
                            "\"closed\": true, \"size\": [40, 20, 6]}); \"$1\" in a later call is call 1's new object's id. "
                            "mode=dry_run runs them on a copy of the model and answers each call's result, the model and its undo "
                            "history unchanged; then mode=run does them as one undo step, and a call that fails or an expect "
                            "not met takes all of them back and says which call and why.")
                        // Card 60C (docs/commands/batch60_ai_reliability.md): batch, the revision, strict arguments.
                        + QStringLiteral(
                            "\n\nAll or nothing: several command lines in a row go in one batch call ({\"commands\": [\"Box ...\", "
                            "\"Move ...\"]}): one undo step, or, if any fails, every one taken back and the answer says which and why. "
                            "Revision: the reading tools (get_scene, get_object, list_faces ..., get_state) say the document's revision; "
                            "give it back as expected_revision on a changing call (run_command, batch, plan, push_face ...) and it is "
                            "refused if the user (or anyone) changed the model since, saying what changed: read again, then act. "
                            "An argument a tool does not know or of the wrong type is an error listing the tool's arguments.")

                        + QString::fromLatin1(kCheckInstructions)  // batch 31B
                        + QString::fromLatin1(kFeaturesInstructions)  // batch 32B
                        + QString::fromLatin1(kDesignInstructions)  // batch 32C
                        + QString::fromLatin1(kIntentInstructions)  // batch 33A
                        + QString::fromLatin1(dnmcp::kIntentInstructions)  // batch 33B
                        + QString::fromLatin1(dnmcp::freeform::kInstructions)  // batch 34B
                        + QString::fromLatin1(dnmcp::kSubDIntentInstructions)  // card 34C
                        + QString::fromLatin1(dnmcp::hard::kInstructions)  // card 34D
                        + QString::fromLatin1(dnmcp::formstyle::kInstructions)  // card 61A
                        + QString::fromLatin1(dnmcp::jewelry::kInstructions)  // card 66G
                        + (dn::paused::intentOpDomain("vehicle") ? QString() : QString::fromLatin1(dnmcp::vehicle::kInstructions))  // card 67E; PAUSEAI
                        + QString::fromLatin1(dnmcp::design::kInstructions)  // card 74D
                        + QString::fromLatin1(dnmcp::arch::kInstructions)  // card 35B
                        + QString::fromLatin1(dnmcp::building::kInstructions)  // card 35C
                        + QString::fromLatin1(dnmcp::components::kInstructions)  // card 50D
                        + QString::fromLatin1(dnmcp::schedule::kInstructions)  // card 51B
                        + QString::fromLatin1(dnmcp::drawings::kInstructions)  // card 57E
                        + QString::fromLatin1(dnmcp::options::kInstructions)  // card 51C
                        + QString::fromLatin1(dnmcp::structsys::kInstructions)  // card 52E
                        + QString::fromLatin1(dnmcp::modifiers::kInstructions)  // card 62A
                        + QString::fromUtf8(dnmcp::params::kInstructions)  // card 62C
                        + QString::fromLatin1(dnmcp::fields::kInstructions)  // card 62D
                        + QString::fromLatin1(dnmcp::cloners::kInstructions)  // card 62E
                        + QString::fromLatin1(dnmcp::exporting::kInstructions)  // card 71A
                        + QString::fromLatin1(dnmcp::renderwindow::kInstructions)  // card THREE-RENDER
                        + QString::fromUtf8(dnmcp::assets::kInstructions)  // card 71E
                        + QString::fromUtf8(dnmcp::explore::kInstructions)  // card 72C
                        + (dn::paused::toolDomain("cloth") ? QString() : QString::fromUtf8(dnmcp::cloth::kInstructions))  // card 63A; PAUSEAI
                        + QString::fromUtf8(dnmcp::music::kInstructions)  // card 64A
                        + QString::fromUtf8(dnmcp::designloop::kInstructions)  // batch 55
                        + QStringLiteral(" From a score's structure to space (card 64D): get_guide topic=music_space (which music.map_* node for "
                                         "which intent; a facade, a plan sequence, a pattern); diagram source=music name= draws the four steps "
                                         "score -> rhythm -> grid -> mass.")
                        + QString::fromLatin1(kBatch71Instructions)  // card 71G
                        + QString::fromUtf8(kLiveInstructions)  // card 62F
                        + QString::fromLatin1(dnmcp::logic::kInstructions)  // cards 35L-0 / 35L-A
                        + QString::fromLatin1(dnmcp::code::kInstructions);
}

// 2026-12-24: with the compact tool set, the instructions are their lead alone (which tool for what, written on
// 2026-12-23 to stand by itself) and where the rest is read; the whole text is 45 000 characters.
QString compactInstructions()
{
    const QString all = serverInstructions();
    const QString mark = QStringLiteral("describe_tool name=NAME arg=ARG one argument.");
    const qsizetype at = all.indexOf(mark);
    return (at > 0 ? all.left(at + mark.size()) : cutAtSentence(all, 2000)) +
           QStringLiteral("\n\nThis Sophicfire lists a compact tool set: the tools used most. Every other tool (plan, nodes, render_window, "
                          "reference_image, list_vertices, set_history_value ...) is called through use_tool name=TOOL arguments={...}; "
                          "use_tool's description names them, describe_tool name=TOOL gives one's arguments. The rest of this text (points and "
                          "options, picking faces and edges, plans, checks, nodes, the modeling logic): get_guide topic=start.");
}

class Bridge {
public:
    explicit Bridge(QString path) : m_path(std::move(path)) {}

    void handle(const QJsonObject& msg)
    {
        const QJsonValue id = msg.value(QStringLiteral("id"));
        const QString method = msg.value(QStringLiteral("method")).toString();
        if (id.isUndefined()) return;  // a notification (initialized, cancelled ...): nothing to answer
        auto reply = [&](const QJsonObject& result) { send({{"jsonrpc", "2.0"}, {"id", id}, {"result", result}}); };
        if (method == u"initialize") {
            const QJsonObject params = msg.value(QStringLiteral("params")).toObject();
            m_client = params.value(QStringLiteral("clientInfo")).toObject().value(QStringLiteral("name")).toString();
            QString version = params.value(QStringLiteral("protocolVersion")).toString();
            if (version.isEmpty() || version > QLatin1String(kProtocol)) version = QString::fromLatin1(kProtocol);
            reply({{"protocolVersion", version},
                   {"capabilities", QJsonObject{{"tools", QJsonObject{{"listChanged", false}}},
                                                {"resources", QJsonObject{{"listChanged", false}, {"subscribe", false}}}}},
                   {"serverInfo", QJsonObject{{"name", "sophicfire"}, {"title", "Sophicfire"}, {"version", QCoreApplication::applicationVersion()}}},
                   {"instructions", compactTools() ? compactInstructions() : serverInstructions()}});
            return;
        }
        if (method == u"ping") return reply({});
        // Batch 27C: the modeling guide's topics as resources (the same text as get_guide). The list is there without a
        // window, like tools/list; reading one is a tool call's worth and held to Allow AI Control like the tools.
        if (method == u"resources/list") {
            QJsonArray list;
            for (const auto& t : dn::modelingGuide().topics)
                if (!dn::paused::guideTopicDomain(t.name))  // card PAUSEAI
                list.append(QJsonObject{{"uri", QString::fromStdString(dn::guideTopicUri(t))},
                                        {"name", QString::fromStdString(t.name)},
                                        {"title", QString::fromStdString(t.title)},
                                        {"description", QString::fromStdString(t.summary)},
                                        {"mimeType", "text/markdown"}});
            return reply({{"resources", list}});
        }
        if (method == u"resources/templates/list") return reply({{"resourceTemplates", QJsonArray{}}});
        if (method == u"resources/read") {
            const QString uri = msg.value(QStringLiteral("params")).toObject().value(QStringLiteral("uri")).toString();
            const dn::GuideTopic* t = dn::guideTopicForUri(uri.toStdString());
            if (t && dn::paused::guideTopicDomain(t->name)) t = nullptr;  // card PAUSEAI: not offered
            if (!t)
                return send({{"jsonrpc", "2.0"}, {"id", id},
                             {"error", QJsonObject{{"code", -32002}, {"message", QStringLiteral("Resource not found: %1").arg(uri)}, {"data", QJsonObject{{"uri", uri}}}}}});
            const QJsonObject r = ask({{"cmd", "hello"}});
            if (!r.value(QStringLiteral("ok")).toBool())
                return send({{"jsonrpc", "2.0"}, {"id", id}, {"error", QJsonObject{{"code", -32603}, {"message", errorOf(r)}}}});
            return reply({{"contents", QJsonArray{QJsonObject{{"uri", uri}, {"mimeType", "text/markdown"}, {"text", QString::fromStdString(dn::guideTopicText(*t))}}}}});
        }
        // Card NODEAI (docs/commands/nodes_for_ai.md): the nodes tool slim; its full definition is describe_tool's and
        // what arguments are checked against.
        // full=true (no client sends it; the tests and a curious reader do): the definitions in full, as calls are checked.
        if (method == u"tools/list")
            {
                const bool full = msg.value(QStringLiteral("params")).toObject().value(QStringLiteral("full")).toBool();
                const QJsonArray listed = full ? allTools() : listedTools(allTools());
                return reply({{"tools", !full && compactTools() ? compactToolList(listed) : listed}});  // 2026-12-24: the compact set
            }
        if (method == u"tools/call") {
            const QJsonObject params = msg.value(QStringLiteral("params")).toObject();
            QString tool = params.value(QStringLiteral("name")).toString();
            QJsonObject given = params.value(QStringLiteral("arguments")).toObject();
            if (QString why; !unwrapUseTool(tool, given, why)) return reply(textResult(why, true));  // 2026-12-24: the compact set's use_tool
            // 2026-12-24 (docs/commands/feedback_0_4_0.md): a client that gave a progress token is sent
            // notifications/progress while the call takes long (noteProgress).
            m_progressToken = params.value(QStringLiteral("_meta")).toObject().value(QStringLiteral("progressToken"));
            m_callTimer.start();
            m_progressLastMs = 0;
            m_progressLast = 0;
            m_progressText.clear();
            const QJsonObject result = fitForClient(tool, given, checkedCall(tool, given));  // 59G guesses, 32A unknown, 60C types and revision; 2026-12-23: made to fit
            m_progressToken = QJsonValue(QJsonValue::Undefined);
            reply(result);
            return;
        }
        send({{"jsonrpc", "2.0"}, {"id", id}, {"error", QJsonObject{{"code", -32601}, {"message", QStringLiteral("Unknown method %1").arg(method)}}}});
    }

    // 2026-12-23, `--mcp --headless`: what to do when the Sophicfire this bridge started is no longer there. `revive`
    // says why it ended and starts a new one (empty when it is still running).
    void setRevive(std::function<QString()> revive) { m_revive = std::move(revive); }
    // Nobody is left to read this bridge's answers: its AI client has gone (set while waiting for the window).
    bool clientGone() const { return m_clientGone; }
    // Whether the other end of standard output is gone: a pipe with no reader (the AI client quit or was killed). A
    // file or a terminal never is. Standard input at its end is no sign of it: a script may write its requests, close,
    // and still read the answers.
    static bool nobodyReads()
    {
#ifdef Q_OS_WIN
        return false;  // not looked at on Windows yet: there the wait for the window's answer runs out first
#else
        struct pollfd out = {1, POLLOUT, 0};
        return ::poll(&out, 1, 0) > 0 && (out.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0;
#endif
    }
    // Card 37F: the window's own tools for run_code (mcpToolsInProcess): requests go to `direct`, as a plan's calls do.
    void setDirect(std::function<QJsonObject(const QJsonObject&)> direct)
    {
        m_direct = std::move(direct);
        m_inPlan = true;
    }
    // Card 59G: the camera request that looks from a side (a compass word or "top") about 30 degrees down, framed.
    static QJsonObject lookFrom(const QString& view, const QString& from)
    {
        static const QHash<QString, double> bearings = {{"n", 0}, {"ne", 45}, {"e", 90}, {"se", 135}, {"s", 180}, {"sw", 225}, {"w", 270}, {"nw", 315},
                                                        {"north", 0}, {"northeast", 45}, {"east", 90}, {"southeast", 135}, {"south", 180},
                                                        {"southwest", 225}, {"west", 270}, {"northwest", 315}};
        QString k = from.trimmed().toLower();
        k.remove(QLatin1Char('-')).remove(QLatin1Char(' ')).remove(QLatin1Char('_'));
        // Card 62F: Rhino's elevation names look straight at the model (no tilt): front from the south (-y), back from the
        // north, right from the east, left from the west.
        static const QHash<QString, double> elevations = {{"front", 180}, {"back", 0}, {"right", 90}, {"left", 270}};
        double ex = 0, ey = -0.05, ez = 1;
        if (k != u"top" && k != u"plan" && k != u"above") {
            const auto it = bearings.find(k);
            const auto elev = elevations.find(k);
            if (it == bearings.end() && elev == elevations.end())
                return {{"error", QStringLiteral("error: from is a compass word (SW, SE, NE, NW, S, N, E, W), an elevation (Front, Back, "
                                                 "Right, Left) or \"top\" (not \"%1\"). Nothing was done.").arg(from)}};
            const bool compass = it != bearings.end();
            const double b = (compass ? it.value() : elev.value()) * M_PI / 180, el = (compass ? 30 : 0) * M_PI / 180;
            ex = std::sin(b) * std::cos(el), ey = std::cos(b) * std::cos(el), ez = std::sin(el);
        }
        return {{"cmd", "view"}, {"name", view}, {"action", "camera"}, {"eye", QJsonArray{ex * 1000, ey * 1000, ez * 1000}}, {"target", QJsonArray{0, 0, 0}}, {"fit", true}};
    }
    QJsonObject callTool(const QString& name, const QJsonObject& given) { return checkedCall(name, given); }

    // One tool call as a client makes it: card 59G's guessed arguments read as meant, batch 32A's unknown ones and card
    // 60C's wrong types refused, 60C's expected_revision checked (refused when the document has moved on), and the
    // revision the call read or left said in its answer.
    QJsonObject checkedCall(const QString& tool, const QJsonObject& given)
    {
        QStringList guessed;  // card 59G
        QJsonObject args = readGuessedArguments(tool, given, guessed);
        // Card PAUSEAI: a call reaching a paused domain is refused first (its tool and arguments are not listed: said
        // paused, not "unknown").
        if (const auto why = pausedRefusal(tool, args)) return withNote(textResult(*why, true), guessed);
        if (const QString why = unknownArguments(tool, args); !why.isEmpty()) return textResult(why, true);  // batch 32A
        if (const QString why = wrongTypes(tool, args); !why.isEmpty()) return textResult(why, true);       // card 60C
        if (args.contains(QStringLiteral("expected_revision"))) {
            const QJsonValue want = args.take(QStringLiteral("expected_revision"));
            if (!want.isNull())
                if (auto refused = staleRevision(tool, want.toInteger())) return withNote(*refused, guessed);
        }
        m_seenRevision = -1;
        m_gaveUp.clear();
        m_writeNote.clear();
        m_memoryNote.clear();
        QElapsedTimer took;
        took.start();
        QJsonObject r = call(tool, args);
        const qint64 tookMs = took.elapsed();
        if (!m_memoryNote.isEmpty()) {  // 2026-12-25: said after the tool's own answer
            QJsonArray c = r.value(QStringLiteral("content")).toArray();
            c.append(QJsonObject{{"type", "text"}, {"text", std::exchange(m_memoryNote, QString())}});
            r["content"] = c;
        }
        if (!m_writeNote.isEmpty()) {  // 2026-12-24: said after the tool's own answer
            QJsonArray c = r.value(QStringLiteral("content")).toArray();
            c.append(QJsonObject{{"type", "text"}, {"text", QStringLiteral("(%1)").arg(std::exchange(m_writeNote, QString()))}});
            r["content"] = c;
        }
        // 2026-12-23: a request of this call was given up on (the window still working after the wait): that is the
        // call's answer, whatever the tool made of the requests after it (send_input went on to compare the scene
        // and said "none new" of a remesh still running).
        if (!m_gaveUp.isEmpty()) return withNote(textResult(std::exchange(m_gaveUp, {}), true), guessed);
        r = withTime(r, tookMs);
        const bool reading = revisionReadingTools().contains(tool), changing = revisionCheckedTools().contains(tool);
        // 2026-12-23: check's first line is its verdict ("PASS: ..." / "FAIL: ..."), so its revision goes last, as for a
        // changing tool (it had "revision: N" first, and the verdict second).
        if (m_seenRevision >= 0 && ((reading && !r.value(QStringLiteral("isError")).toBool()) || changing))
            r = withRevision(r, m_seenRevision, reading && tool != u"check");
        return withNote(r, guessed);
    }

private:
    std::function<QJsonObject(const QJsonObject&)> m_direct;  // card 37F
    QString m_writeNote;  // 2026-12-24: the window's write_note of this call
    QString m_memoryNote;  // 2026-12-25: the window's memory_note of this call
    // 2026-12-24: progress for a client that gave a token with its tools/call (MCP notifications/progress): what the
    // window says its work is at, or that it is still working, with the seconds so far; at most one every `everyMs`.
    QJsonValue m_progressToken{QJsonValue::Undefined};
    QElapsedTimer m_callTimer;
    qint64 m_progressLastMs = 0;
    double m_progressLast = 0;
    QString m_progressText;
    bool wantsProgress() const { return !m_direct && (m_progressToken.isString() || m_progressToken.isDouble()); }
    void noteProgress(qint64 everyMs)
    {
        if (!wantsProgress()) return;
        const qint64 ms = m_callTimer.elapsed();
        if (ms - m_progressLastMs < everyMs) return;
        m_progressLastMs = ms;
        const double value = std::max(double(ms) / 1000.0, m_progressLast + 0.001);  // always more than the one before
        m_progressLast = value;
        send({{"jsonrpc", "2.0"},
              {"method", "notifications/progress"},
              {"params", QJsonObject{{"progressToken", m_progressToken},
                                     {"progress", value},
                                     {"message", QStringLiteral("%1 (%2 s so far)").arg(m_progressText.isEmpty() ? QStringLiteral("Sophicfire is working on it") : m_progressText).arg(ms / 1000)}}}});
    }
    std::function<QString()> m_revive;  // 2026-12-23: headless: why the Sophicfire ended, and a new one started
    bool m_clientGone = false;
    QString m_path, m_client;
    QLocalSocket m_socket;
    QByteArray m_pending;
    qint64 m_seq = 0;  // 2026-12-23: the number of the last request sent (ask)
    QString m_gaveUp;  // 2026-12-23: why a request of the tool call under way was given up on; its later requests are not sent
    // Card 39M2a: what was on screen when the command still waiting began (its picks and clicks came in later calls), so
    // the call that ends it tells what the whole command changed on screen.
    QJsonObject m_lookAtStart;

    // One request to the window; its answer, or {"ok": false, "error": why}.
    // How long one request waits for its answer: 600 s; DNURBS_MCP_WAIT_MS sets another (tests of what happens after
    // the wait ran out, without waiting ten minutes).
    static int defaultWaitMs()
    {
        static const int ms = [] {
            bool ok = false;
            const int v = qEnvironmentVariableIntValue("DNURBS_MCP_WAIT_MS", &ok);
            return ok && v >= 100 ? v : 600000;
        }();
        return ms;
    }
    QJsonObject ask(QJsonObject req, int waitMs = defaultWaitMs())
    {
        if (m_direct) {  // card 37F: answered in this process (run_code's dn.intent ...)
            req["via"] = "mcp";
            return seen(m_direct(req));
        }
        if (!m_gaveUp.isEmpty()) return {{"ok", false}, {"still_running", true}, {"error", m_gaveUp}};  // not sent: each would wait as long again
        if (m_clientGone) return {{"ok", false}, {"error", QStringLiteral("The AI client has gone.")}};
        if (m_socket.state() != QLocalSocket::ConnectedState) {
            m_socket.abort();
            m_socket.connectToServer(m_path);
            if (!m_socket.waitForConnected(1500)) {
                if (const QString ended = m_revive ? m_revive() : QString(); !ended.isEmpty()) {
                    m_gaveUp = ended;  // the tool call's whole answer
                    return {{"ok", false}, {"error", ended}};
                }
                return {{"ok", false},
                        {"error", QStringLiteral("Sophicfire is not reachable: it is not running, or Tools > Allow AI Control is off in it. Ask the user to "
                                                 "open Sophicfire and turn on Tools > Allow AI Control.")}};
            }
        }
        req["via"] = "mcp";
        req["client"] = m_client;
        if (wantsProgress()) req["want_progress"] = true;  // 2026-12-24: the window says what long work is at
        req["bridge_tools"] = 39;  // batch 39 (storyboard ...): a window tells an older bridge, still connected, by its absence
        // 2026-12-23: every request numbered and its answer told by the number. Before, answers were paired with
        // requests by their order alone: a command that took longer than the wait (QuadRemesh on 414,000 faces: 664 s)
        // was given up on, its answer came later and was read as the answer to the next request, and every answer
        // after it was the one before's (shifted or empty answers, "objects removed"), until the client was started
        // again.
        const qint64 seq = ++m_seq;
        req["seq"] = seq;
        m_socket.write(QJsonDocument(req).toJson(QJsonDocument::Compact) + '\n');
        m_socket.flush();
        QElapsedTimer t;
        t.start();
        for (;;) {
            while (!m_pending.contains('\n')) {
                // In slices of a second: between them a look at whether anybody still reads the answers.
                if (!m_socket.waitForReadyRead(int(std::clamp<qint64>(waitMs - t.elapsed(), 1, 1000)))) {
                    if (m_socket.state() != QLocalSocket::ConnectedState) {
                        m_pending.clear();
                        // Headless: the Sophicfire this bridge started ended (stopped for its memory, or it crashed).
                        if (const QString ended = m_revive ? m_revive() : QString(); !ended.isEmpty()) {
                            m_socket.abort();
                            m_gaveUp = ended;
                            return {{"ok", false}, {"error", ended}};
                        }
                        return {{"ok", false}, {"error", QStringLiteral("Sophicfire closed the connection (AI control turned off, or Sophicfire quit).")}};
                    }
                    // 2026-12-23: the AI client quit or was killed while this waited: nobody will read the answer. The
                    // wait ends here (before, it went on for up to ten minutes, and with it a headless Sophicfire at
                    // full CPU); the bridge then ends and takes its headless Sophicfire with it.
                    if (nobodyReads()) {
                        m_socket.abort();
                        m_pending.clear();
                        m_clientGone = true;
                        logLine(QStringLiteral("the AI client has gone while Sophicfire was still working: no more waiting"));
                        return {{"ok", false}, {"error", QStringLiteral("The AI client has gone.")}};
                    }
                    if (t.elapsed() >= waitMs) {
                        // Given up on: the connection is let go with it, so its answer, when it comes, goes nowhere
                        // (a window older than the numbers would otherwise still shift the answers). The command
                        // itself goes on in Sophicfire; the next request connects again and waits for it to finish.
                        m_socket.abort();
                        m_pending.clear();
                        m_gaveUp = QStringLiteral("Sophicfire has not answered after %1 s: it is still working on this (it was not cancelled, and "
                                                         "what it makes will be in the model when it finishes). The next call waits until it is done, "
                                                         "or, for a command that shows its progress, is answered meanwhile: get_state then has "
                                                         "'computing' (what, percent, seconds so far) until it is done, and send_input key=Escape "
                                                         "stops it. Do not run it again.")
                                       .arg(waitMs >= 1000 ? QString::number(waitMs / 1000) : QString::number(waitMs / 1000.0));
                        return {{"ok", false}, {"still_running", true}, {"error", m_gaveUp}};
                    }
                    noteProgress(5000);  // 2026-12-24: every 5 s of waiting, to a client that asked
                    continue;
                }
                m_pending += m_socket.readAll();
            }
            const qsizetype end = m_pending.indexOf('\n');
            const QByteArray line = m_pending.left(end);
            m_pending.remove(0, end + 1);
            const QJsonDocument doc = QJsonDocument::fromJson(line);
            if (!doc.isObject()) return QJsonObject{{"ok", false}, {"error", QStringLiteral("Sophicfire answered something unreadable.")}};
            // An answer with another request's number is a late one: dropped, and the wait goes on. (A window older
            // than the numbers gives none back: taken as it comes, as before.)
            const QJsonValue got = doc.object().value(QStringLiteral("seq"));
            if (got.isDouble() && got.toInteger() != seq) continue;
            // 2026-12-24: a line saying what the work is at (ControlServer::progress), not the answer: passed on.
            if (doc.object().contains(QStringLiteral("progress")) && !doc.object().contains(QStringLiteral("ok"))) {
                const QJsonObject pr = doc.object().value(QStringLiteral("progress")).toObject();
                m_progressText = pr.value(QStringLiteral("what")).toString();
                if (const double f = pr.value(QStringLiteral("fraction")).toDouble(); f > 0 && f < 1) m_progressText += QStringLiteral(", %1%").arg(qRound(f * 100));
                noteProgress(1000);
                continue;
            }
            QJsonObject r = doc.object();
            r.remove(QStringLiteral("seq"));
            return seen(r);
        }
    }
    // Card 60C: the revision the window's answer says, kept for the call's own answer.
    QJsonObject seen(QJsonObject r)
    {
        if (r.value(QStringLiteral("revision")).isDouble()) m_seenRevision = r.value(QStringLiteral("revision")).toInteger();
        // 2026-12-24: what a question about writing a file came to (the user allowed the folder for the session).
        if (const QString n = r.value(QStringLiteral("write_note")).toString(); !n.isEmpty()) m_writeNote = n;
        // 2026-12-25: a headless Sophicfire near its memory limit asked the work under way to stop (MainWindowHeadless.cpp).
        if (const QString n = r.value(QStringLiteral("memory_note")).toString(); !n.isEmpty()) m_memoryNote = n;
        return r;
    }

    // Batch 32A (decision 4 of docs/commands/ai_native_features.md): a number or a point typed at the Command prompt with
    // no command waiting is not run as a command (an "8" left over from a cancelled command started "Dot8"). Only
    // through MCP; the user's own typing is as before.
    QString numberAtIdlePrompt(const QString& text)
    {
        static const QRegularExpression number(QStringLiteral("^[-+]?(\\d+\\.?\\d*|\\.\\d+)([eE][-+]?\\d+)?$"));
        const QString first = text.trimmed().section(QLatin1Char(' '), 0, 0, QString::SectionSkipEmpty);
        if (first.isEmpty()) return {};
        const QStringList parts = first.split(QLatin1Char(','));
        for (const QString& p : parts)
            if (!number.match(p.trimmed()).hasMatch()) return {};
        const QJsonObject state = ask({{"cmd", "state"}});
        if (!state.value(QStringLiteral("ok")).toBool() || !state.value(QStringLiteral("running")).toString().isEmpty()) return {};
        return QStringLiteral("error: no command is waiting, so \"%1\" was not typed (at the Command prompt it would start a command). "
                              "Start the command with run_command first (get_state shows what is waiting).").arg(first);
    }

    static QString errorOf(const QJsonObject& r) { return r.value(QStringLiteral("error")).toString(QStringLiteral("refused")); }

    // Every object's row of `scene` with its change stamp (batch 27C), by id.
    QHash<qint64, QJsonObject> sceneRows()
    {
        QHash<qint64, QJsonObject> rows;
        for (const auto& v : ask({{"cmd", "scene"}, {"stamps", true}}).value(QStringLiteral("objects")).toArray()) {
            const QJsonObject o = v.toObject();
            rows.insert(qint64(o.value(QStringLiteral("id")).toDouble()), o);
        }
        return rows;
    }

    int historyTotal() { return ask({{"cmd", "history"}, {"lines", 0}}).value(QStringLiteral("total")).toInt(); }

    // Card 39M2a: the window's `look` (an older Sophicfire has none: empty, and nothing is said of it).
    QJsonObject lookNow()
    {
        QJsonObject r = ask({{"cmd", "look"}});
        if (!r.value(QStringLiteral("ok")).toBool()) return {};
        r.remove(QStringLiteral("ok"));
        return r;
    }

    // What is known before a call that runs or continues a command: the history's length, the objects, and which `run`
    // had already ended (its outcome is not told again).
    struct Before {
        int history = 0;
        QHash<qint64, QJsonObject> rows;
        int endedRun = 0;
        qint64 lostNames = 0;  // card 39J3: face names lost before the call
        QJsonObject look;      // card 39M2a: what was on screen (views, display modes, selection, panel, windows)
    };
    Before before()
    {
        Before b;
        b.history = historyTotal();
        b.rows = sceneRows();
        const QJsonObject state = ask({{"cmd", "state"}});
        b.endedRun = state.value(QStringLiteral("last_run")).toObject().value(QStringLiteral("run")).toInt();
        b.lostNames = state.value(QStringLiteral("face_names_lost")).toObject().value(QStringLiteral("serial")).toInteger();
        b.look = lookNow();
        return b;
    }

    // One object as a line of the answer (batch 27C): id, kind, size from its bounding box (model units).
    static QString objectLine(qint64 id, const QJsonObject& row)
    {
        QStringList size;
        for (const auto& v : row.value(QStringLiteral("size")).toArray()) size << QString::number(v.toDouble(), 'g', 6);
        QString line = QStringLiteral("id %1 %2").arg(id).arg(row.value(QStringLiteral("kind")).toString());
        if (size.size() == 3) line += QLatin1Char(' ') + size.join(QStringLiteral(" x "));
        if (row.contains(QStringLiteral("name"))) line += QStringLiteral(" \"%1\"").arg(row.value(QStringLiteral("name")).toString());
        if (row.value(QStringLiteral("layer")).toString() != u"Default") line += QStringLiteral(" layer %1").arg(row.value(QStringLiteral("layer")).toString());
        if (row.value(QStringLiteral("hidden")).toBool()) line += QStringLiteral(" (hidden)");
        if (row.value(QStringLiteral("layer_off")).toBool()) line += QStringLiteral(" (layer off)");  // card 39M2a
        if (row.value(QStringLiteral("layer_locked")).toBool()) line += QStringLiteral(" (layer locked)");
        return line;
    }

    // After something was typed or run: waits for the lines being played to finish, then tells what came of it.
    // Batch 27C: a structured part first: "error: why" when the command failed or was cancelled (the command-line
    // player's own outcome, passed on by the window, not read from the history's words), then one line per new, changed
    // and removed object; then where things stand and the history lines the call added.
    QJsonObject outcome(const Before& b)
    {
        QElapsedTimer t;
        t.start();
        QJsonObject state;
        QString lastPrompt;
        qint64 sameSince = 0;
        do {
            state = ask({{"cmd", "state"}});
            if (!state.value(QStringLiteral("playing")).toBool()) break;
            // A command waiting for input (the same prompt for half a second) is handed back to the client.
            const QString prompt = state.value(QStringLiteral("running")).toString() + QLatin1Char('|') + state.value(QStringLiteral("prompt")).toString();
            if (!state.value(QStringLiteral("running")).toString().isEmpty() && prompt == lastPrompt) {
                if (t.elapsed() - sameSince >= 500) break;
            } else {
                lastPrompt = prompt, sameSince = t.elapsed();
            }
            QThread::msleep(60);
        } while (t.elapsed() < 120000);
        const QJsonObject hist = ask({{"cmd", "history"}, {"lines", 400}});
        const int total = hist.value(QStringLiteral("total")).toInt();
        const QJsonArray lines = hist.value(QStringLiteral("lines")).toArray();
        QStringList added;
        const int fresh = std::max(0, total - b.history);
        for (int i = std::max(0, int(lines.size()) - fresh); i < lines.size(); ++i) {
            const QString l = lines.at(i).toString();
            // Not the channel's own lines ([AI] ..., the macro player's start and end).
            if (!l.startsWith(QStringLiteral("[AI]")) && !l.startsWith(QStringLiteral("ReadCommandFile:"))) added << l;
        }
        const QHash<qint64, QJsonObject> after = sceneRows();
        QList<qint64> madeIds, changedIds, goneIds;
        for (auto it = after.begin(); it != after.end(); ++it) {
            const auto was = b.rows.constFind(it.key());
            if (was == b.rows.cend()) madeIds << it.key();
            else if (was->value(QStringLiteral("stamp")) != it->value(QStringLiteral("stamp"))) changedIds << it.key();
        }
        for (auto it = b.rows.begin(); it != b.rows.end(); ++it)
            if (!after.contains(it.key())) goneIds << it.key();
        std::sort(madeIds.begin(), madeIds.end());
        std::sort(changedIds.begin(), changedIds.end());
        std::sort(goneIds.begin(), goneIds.end());

        QStringList out;
        const QJsonObject run = state.value(QStringLiteral("last_run")).toObject();
        if (!run.isEmpty() && run.value(QStringLiteral("run")).toInt() != b.endedRun && !run.value(QStringLiteral("ok")).toBool(true)) {
            QString why = run.value(QStringLiteral("error")).toString().trimmed();
            out << QStringLiteral("error: %1").arg(why.isEmpty() ? QStringLiteral("the command did not finish") : why);
        }
        // Batch 31C (docs/commands/ai_native_plan_check.md): words left over after a command that finished are told
        // apart, not as an error (the command did its work).
        if (!run.isEmpty() && run.value(QStringLiteral("run")).toInt() != b.endedRun && run.contains(QStringLiteral("note")))
            out << QStringLiteral("note: %1").arg(run.value(QStringLiteral("note")).toString());
        for (qint64 i : madeIds) out << QStringLiteral("new: ") + objectLine(i, after.value(i));
        for (qint64 i : changedIds) out << QStringLiteral("changed: ") + objectLine(i, after.value(i));
        for (qint64 i : goneIds) out << QStringLiteral("removed: id %1 %2").arg(i).arg(b.rows.value(i).value(QStringLiteral("kind")).toString());
        if (madeIds.isEmpty() && changedIds.isEmpty() && goneIds.isEmpty()) out << QStringLiteral("objects: none new, changed or removed");
        // Card 39M2a (docs/commands/command_sweep_report.md 3.3, 4.1): what changed on screen. A view, display mode,
        // selection or panel command that changed no object and said nothing of its own is told by what changed (or that
        // nothing did); a window a call opened is named with how to work it, whatever else was said.
        {
            const QJsonObject now = lookNow();
            const bool stillWaiting = !state.value(QStringLiteral("running")).toString().isEmpty();
            if (stillWaiting && m_lookAtStart.isEmpty()) m_lookAtStart = b.look;
            const QJsonObject from = !stillWaiting && !m_lookAtStart.isEmpty() ? m_lookAtStart : b.look;
            if (!stillWaiting) m_lookAtStart = {};
            dnmcp::look::Changes seen = dnmcp::look::changes(from, now);
            seen.windows = dnmcp::look::changes(b.look, now).windows;  // a window is told by the call that opened it
            static const QRegularExpression echoOrCancelled(QStringLiteral("^(Command: .*|\\S+: cancelled\\.?)$"));
            bool ownWords = false;
            for (const QString& l : added) ownWords = ownWords || !echoOrCancelled.match(l.trimmed()).hasMatch();
            const bool objects = !madeIds.isEmpty() || !changedIds.isEmpty() || !goneIds.isEmpty();
            const bool waiting = stillWaiting;
            const bool failed = !out.isEmpty() && out.first().startsWith(QStringLiteral("error:"));
            if (!objects && !ownWords && !waiting) {
                out << seen.screen;
                if (seen.screen.isEmpty() && seen.windows.isEmpty() && !failed && !b.look.isEmpty()) out << dnmcp::look::nothingChangedLine();
            }
            out << seen.windows;
        }
        out << dnmcp::logic::lostFaceNameLines(state.value(QStringLiteral("face_names_lost")).toObject(), b.lostNames);  // card 39J3
        out << dnmcp::logic::structureChangedLines([this](const QJsonObject& q) { return ask(q); }, !madeIds.isEmpty() || !changedIds.isEmpty() || !goneIds.isEmpty());  // card 39L
        const QString running = state.value(QStringLiteral("running")).toString();
        QJsonArray made, gone;
        for (qint64 i : madeIds) made.append(i);
        for (qint64 i : goneIds) gone.append(i);
        out << QStringLiteral("running: %1").arg(running.isEmpty() ? QStringLiteral("(none)") : running)
            << QStringLiteral("prompt: %1").arg(state.value(QStringLiteral("prompt")).toString())
            << QStringLiteral("new object ids: %1").arg(pretty(made).simplified())
            << QStringLiteral("removed object ids: %1").arg(pretty(gone).simplified());
        if (state.contains(QStringLiteral("computing"))) out << QStringLiteral("(The command is computing, not waiting for input: get_state shows 'computing' until it is done; send_input key=Escape stops it.)");
        else if (!running.isEmpty()) out << QStringLiteral("(The command is waiting for input: continue with send_input, or send_input key=Escape to stop it.)");
        if (!added.isEmpty()) out << QString() << QStringLiteral("history:") << added;
        // Card 42D (42C's C10): a command that failed (or was cancelled) and changed nothing is an error to the client too,
        // not only in its words: a client that reads isError alone took a failed Boolean for done.
        // A command stopped on purpose (send_input key=Escape: "... was cancelled" and no reason) is not a failure.
        const bool failedRun = !out.isEmpty() && out.first().startsWith(QStringLiteral("error:")) && !out.first().endsWith(QStringLiteral(" was cancelled")) &&
                               running.isEmpty() && made.isEmpty() && gone.isEmpty() && changedIds.isEmpty();
        QJsonObject result = textResult(out.join(QLatin1Char('\n')).trimmed());
        if (failedRun) result["isError"] = true;
        return result;
    }

    static QJsonArray asPoint(const QJsonValue& v) { return v.toArray(); }

    QJsonObject imageResult(const QString& base64, int maxWidth, const QString& caption = {})
    {
        QImage img;
        img.loadFromData(QByteArray::fromBase64(base64.toLatin1()), "PNG");
        if (img.isNull()) return textResult(QStringLiteral("No picture came back."), true);
        if (maxWidth > 0 && img.width() > maxWidth) img = img.scaledToWidth(maxWidth, Qt::SmoothTransformation);
        QByteArray png;
        QBuffer buf(&png);
        buf.open(QIODevice::WriteOnly);
        img.save(&buf, "PNG");
        QJsonArray content;
        if (!caption.isEmpty()) content.append(QJsonObject{{"type", "text"}, {"text", caption}});
        content.append(QJsonObject{{"type", "image"}, {"data", QString::fromLatin1(png.toBase64())}, {"mimeType", "image/png"}});
        return {{"content", content}};
    }

    // Batch 27D: nodes, nodes_kinds, describe_node, run_script; nothing when `name` is none of them.
    std::optional<QJsonObject> nodesCall(const QString& name, const QJsonObject& a)
    {
        if (name == u"nodes") {
            QJsonObject req = a;
            req["cmd"] = "nodes";
            const QString op = a.value(QStringLiteral("op")).toString(QStringLiteral("state"));
            req["op"] = op;
            const QJsonObject r = ask(req);
            if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
            if (op == u"image") {
                // Card NODEIMG: where the picture is and how big; a PNG comes back as an image too (as screenshot's).
                QString caption = QStringLiteral("Node graph picture (%1 nodes, %2): %3").arg(r.value(QStringLiteral("nodes")).toInt())
                                      .arg(r.value(QStringLiteral("format")).toString(), r.value(QStringLiteral("path")).toString());
                if (r.contains(QStringLiteral("width")))
                    caption += QStringLiteral("\n%1 x %2 pixels at scale %3").arg(r.value(QStringLiteral("width")).toInt()).arg(r.value(QStringLiteral("height")).toInt())
                                   .arg(r.value(QStringLiteral("scale")).toDouble(), 0, 'g', 3);
                else
                    caption += QStringLiteral("\n%1 x %2 points").arg(r.value(QStringLiteral("width_pt")).toInt()).arg(r.value(QStringLiteral("height_pt")).toInt());
                for (const auto& n : r.value(QStringLiteral("notes")).toArray()) caption += QStringLiteral("\nnote: ") + n.toString();
                if (r.value(QStringLiteral("still_computing")).toBool()) caption += QStringLiteral("\nnote: still computing: some values may not be in yet");
                if (r.contains(QStringLiteral("png")))
                    return imageResult(r.value(QStringLiteral("png")).toString(), a.value(QStringLiteral("max_width")).toInt(1600), caption);
                return textResult(caption);
            }
            if (r.contains(QStringLiteral("kinds"))) return textResult(rowsText(r, QStringLiteral("kinds")));
            if (r.contains(QStringLiteral("nodes"))) return textResult(rowsText(r, QStringLiteral("nodes")));
            if (op == u"add" && r.contains(QStringLiteral("node")))
                return textResult(QStringLiteral("added node %1 (%2 nodes in the graph):\n%3")
                                      .arg(r.value(QStringLiteral("id")).toInteger())
                                      .arg(r.value(QStringLiteral("nodes_in_graph")).toInt())
                                      .arg(compactRow(r.value(QStringLiteral("node")).toObject())));
            QJsonObject shown = r;
            shown.remove(QStringLiteral("ok"));
            return textResult(compactRow(shown));
        }
        if (name == u"nodes_kinds") {
            const QJsonValue words = a.contains(QStringLiteral("query")) ? a.value(QStringLiteral("query")) : a.value(QStringLiteral("filter"));
            if (a.value(QStringLiteral("common")).toBool()) {  // card 44F
                const QJsonObject r = ask({{"cmd", "nodes_kinds"}, {"common", true}});
                if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
                return textResult(r.value(QStringLiteral("table")).toString());
            }
            if (words.toString().trimmed().isEmpty())
                return textResult(QStringLiteral("nodes_kinds: give query (words to look for, e.g. 'divide curve'), or common=true for the table of the "
                                                 "most used kinds."),
                                  true);
            const QJsonObject r = ask({{"cmd", "nodes_kinds"}, {"query", words}, {"limit", a.value(QStringLiteral("limit")).toInt(20)}});
            if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
            return textResult(rowsText(r, QStringLiteral("kinds")));
        }
        if (name == u"describe_node") {
            // Card 58A (batch46 L01): kinds=[...] several in one call (each asked on its own, so a paused kind is refused
            // as when asked alone), else kind=.
            QJsonArray kinds = a.value(QStringLiteral("kinds")).toArray();
            if (a.value(QStringLiteral("kind")).isArray()) kinds = a.value(QStringLiteral("kind")).toArray();
            if (kinds.isEmpty()) {
                if (a.value(QStringLiteral("kind")).toString().trimmed().isEmpty())
                    return textResult(QStringLiteral("describe_node: give kind (a key or name), or kinds=[...] for several."), true);
                kinds.append(a.value(QStringLiteral("kind")));
            }
            QStringList parts;
            bool failed = false;
            for (const auto& k : kinds) {
                const QJsonObject r = ask({{"cmd", "describe_node"}, {"kind", k}});
                const bool ok = r.value(QStringLiteral("ok")).toBool();
                failed = failed || !ok;
                const QString text = !ok ? errorOf(r)
                                         : r.value(QStringLiteral("guide")).isString() ? r.value(QStringLiteral("guide")).toString()
                                                                                       : r.value(QStringLiteral("message")).toString();
                parts << (kinds.size() > 1 ? QStringLiteral("== %1 ==\n").arg(k.toString()) + text : text);
            }
            return textResult(parts.join(QStringLiteral("\n\n")), failed && kinds.size() == 1);
        }
        if (name == u"run_script") {
            // Started (the user is asked in DNURBS first; the client waits for the answer), then read back until it ends.
            QJsonObject r = ask({{"cmd", "script"}, {"action", "run"}, {"language", a.value(QStringLiteral("language")).toString(QStringLiteral("python"))},
                                 {"code", a.value(QStringLiteral("code"))}});
            if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
            const int limit = std::clamp(a.value(QStringLiteral("timeout")).toInt(120), 1, 600) * 1000;
            QElapsedTimer t;
            t.start();
            bool stopped = false;
            for (int settled = 0;;) {
                QThread::msleep(150);
                r = ask({{"cmd", "script"}, {"action", "status"}});
                if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
                if (!r.value(QStringLiteral("running")).toBool() && (!r.value(QStringLiteral("ended")).toString().isEmpty() || ++settled > 5)) break;
                if (t.elapsed() > limit) {
                    r = ask({{"cmd", "script"}, {"action", "stop"}});
                    stopped = true;
                    break;
                }
            }
            const QString ended = stopped ? QStringLiteral("stopped after %1 s (timeout)").arg(limit / 1000) : r.value(QStringLiteral("ended")).toString();
            const QString out = r.value(QStringLiteral("output")).toString();
            return textResult(QStringLiteral("ended: %1\noutput:\n%2").arg(ended, out.isEmpty() ? QStringLiteral("(nothing printed)") : out),
                              stopped || ended != u"exit code 0");
        }
        return std::nullopt;
    }

    // Batch 31A (docs/commands/ai_native_plan_check.md): plan. The calls run one by one as the single tools run them
    // (call() below); the window keeps a copy of the document from the start (plan begin) and at the end either merges
    // the calls' undo steps into one or puts the copy back (plan end). Nothing when `name` is not plan.
    static QString textOf(const QJsonObject& result)
    {
        return result.value(QStringLiteral("content")).toArray().at(0).toObject().value(QStringLiteral("text")).toString();
    }
    static dn::json::Value toCore(const QJsonValue& v)
    {
        const QByteArray text = v.isObject() ? QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact)
                                             : QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact);
        auto parsed = dn::json::parse(text.toStdString());
        if (!parsed) return {};
        return v.isObject() ? *parsed : (parsed->items.empty() ? dn::json::Value() : parsed->items.front());
    }
    static QJsonObject fromCore(const dn::json::Value& v)
    {
        return QJsonDocument::fromJson(QByteArray::fromStdString(dn::json::write(v))).object();
    }

    // ---- card 60C (docs/commands/batch60_ai_reliability.md): batch, command lines all or nothing ---------------------
    // Each line becomes a run_command call of a plan and each inline input a send_input call; the plan runs them as one
    // undo step (labelled "batch") or takes them all back; the answer counts by command and says the revision before
    // and after.
    QString m_planLabel;     // the label a plan begins with (empty: "plan")
    int m_planFailedAt = 0;  // how the last plan ended: the call that failed (0: none; -1: it never began)
    QString m_planFailWhy, m_planUndo;
    // Card CMDFIX2 (9): batch stop_on_error=false. The plan goes on past a call that fails (its command's other calls
    // skipped, a command it left waiting stopped) and keeps what the others did; each failed call and why, by call.
    bool m_planGoOn = false;
    std::vector<int> m_planGroupOf;           // each call's command (from 1), so a failed command's inputs are skipped
    std::vector<std::pair<int, QString>> m_planCallErrors;
    // Batch 55: called just before a plan ends (a design_loop variant measured while it stands in the copy), with what
    // each call made and the call that failed (0: none).
    std::function<void(const std::vector<std::vector<long long>>&, int)> m_planBeforeEnd;

    std::optional<QJsonObject> batchCall(const QString& name, const QJsonObject& a)
    {
        if (name != u"batch") return std::nullopt;
        auto refuse = [](const QString& why) { return textResult(QStringLiteral("error: batch: %1 Nothing was done.").arg(why), true); };
        const QJsonArray commands = a.value(QStringLiteral("commands")).toArray();
        const bool dry = a.value(QStringLiteral("dry_run")).toBool();
        // Card CMDFIX2 (9): stop_on_error (default true).
        const QJsonValue stopV = a.value(QStringLiteral("stop_on_error"));
        if (!stopV.isUndefined() && !stopV.isNull() && !stopV.isBool()) return refuse(QStringLiteral("stop_on_error is true or false."));
        const bool stopOnError = stopV.toBool(true);
        if (commands.isEmpty()) return refuse(QStringLiteral("give commands, a list of command lines (\"Box 0,0,0 10,10,0 5\") or {\"command\": line, \"inputs\": [...]}."));
        if (commands.size() > kBatchMaxLines)
            return refuse(QStringLiteral("at most %1 commands (%2 given): split it into batches of %1 or fewer.").arg(kBatchMaxLines).arg(commands.size()));
        QJsonArray calls;
        struct Where {
            int command;  // from 1
            int input;    // from 1; 0: the command's line
        };
        std::vector<Where> where;
        QStringList lines;
        for (qsizetype i = 0; i < commands.size(); ++i) {
            const int n = int(i) + 1;
            const QJsonValue v = commands.at(i);
            QString line;
            QJsonArray inputs;
            if (v.isString()) {
                line = v.toString();
            } else if (v.isObject()) {
                const QJsonObject o = v.toObject();
                for (auto k = o.begin(); k != o.end(); ++k)
                    if (k.key() != u"command" && k.key() != u"inputs")
                        return refuse(QStringLiteral("command %1 does not know %2 (it takes command and inputs).").arg(n).arg(k.key()));
                if (!o.value(QStringLiteral("command")).isString()) return refuse(QStringLiteral("command %1: command is the command line (a string).").arg(n));
                if (o.contains(QStringLiteral("inputs")) && !o.value(QStringLiteral("inputs")).isArray())
                    return refuse(QStringLiteral("command %1: inputs is a list (\"10\", \"Enter\", {\"object\": {\"id\": 3}} ...).").arg(n));
                line = o.value(QStringLiteral("command")).toString();
                inputs = o.value(QStringLiteral("inputs")).toArray();
            } else {
                return refuse(QStringLiteral("command %1 is %2: give a command line or {\"command\": line, \"inputs\": [...]}.").arg(n).arg(strict::kindOf(v)));
            }
            line = line.trimmed();
            if (line.isEmpty()) return refuse(QStringLiteral("command %1 is empty.").arg(n));
            const QString first = line.section(QLatin1Char(' '), 0, 0).toLower();
            if (first == u"undo" || first == u"redo" || first == u"_undo" || first == u"_redo")
                return refuse(QStringLiteral("command %1 is %2, which a batch does not take (a batch is one undo step: undo it afterwards).").arg(n).arg(line.section(QLatin1Char(' '), 0, 0)));
            lines << line;
            calls.append(QJsonObject{{"tool", "run_command"}, {"command", line}});
            where.push_back({n, 0});
            for (qsizetype j = 0; j < inputs.size(); ++j) {
                const QJsonValue in = inputs.at(j);
                QJsonObject c{{"tool", "send_input"}};
                if (in.isString()) {
                    const QString t = in.toString().trimmed();
                    if (t.compare(QStringLiteral("Escape"), Qt::CaseInsensitive) == 0 || t.compare(QStringLiteral("Esc"), Qt::CaseInsensitive) == 0)
                        c["key"] = QStringLiteral("Escape");
                    else if (dnmcp::logic::enterWord(t) || t.isEmpty())
                        c["key"] = QStringLiteral("Enter");
                    else
                        c["text"] = t;
                } else if (in.isObject()) {
                    const QJsonObject o = in.toObject();
                    if (const QString why = unknownArguments(QStringLiteral("send_input"), o); !why.isEmpty())
                        return refuse(QStringLiteral("command %1, input %2: %3").arg(n).arg(j + 1).arg(why.mid(7).section(QStringLiteral(" Nothing was done."), 0, 0)));
                    for (auto k = o.begin(); k != o.end(); ++k) c[k.key()] = k.value();
                } else {
                    return refuse(QStringLiteral("command %1, input %2 is %3: give text (\"10\", \"Enter\") or send_input's arguments ({\"key\": \"Enter\"}).")
                                      .arg(n).arg(j + 1).arg(strict::kindOf(in)));
                }
                calls.append(c);
                where.push_back({n, int(j) + 1});
            }
        }
        if (calls.size() > kBatchMaxCalls)
            return refuse(QStringLiteral("at most %1 commands and inputs together (%2 given): split it.").arg(kBatchMaxCalls).arg(calls.size()));
        const QJsonObject before = ask({{"cmd", "state"}});
        if (!before.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(before), true);
        const qint64 rev0 = before.value(QStringLiteral("revision")).toInteger();
        const int undo0 = before.value(QStringLiteral("undo")).toObject().value(QStringLiteral("steps")).toInt();

        // "call N" of the plan said as the batch's command (and input).
        auto renamed = [&](const QString& text) {
            static const QRegularExpression callN(QStringLiteral("\\bcall (\\d+)\\b"));
            QString out;
            qsizetype at = 0;
            for (auto it = callN.globalMatch(text); it.hasNext();) {
                const auto m = it.next();
                out += text.mid(at, m.capturedStart() - at);
                const int k = m.captured(1).toInt();
                if (k >= 1 && k <= int(where.size()))
                    out += where[k - 1].input ? QStringLiteral("command %1 (input %2)").arg(where[k - 1].command).arg(where[k - 1].input)
                                              : QStringLiteral("command %1").arg(where[k - 1].command);
                else
                    out += m.captured(0);
                at = m.capturedEnd();
            }
            return out + text.mid(at);
        };
        m_planLabel = QStringLiteral("batch");
        m_planFailedAt = -1, m_planFailWhy.clear(), m_planUndo.clear();
        m_planGoOn = !stopOnError;  // card CMDFIX2 (9)
        m_planGroupOf.clear();
        for (const Where& w : where) m_planGroupOf.push_back(w.command);
        const auto ran = planCall(QStringLiteral("plan"), {{"calls", calls}, {"mode", dry ? "dry_run" : "run"}});
        m_planLabel.clear();
        m_planGoOn = false;
        m_planGroupOf.clear();
        const auto callErrors = std::exchange(m_planCallErrors, {});
        const QString planText = ran ? textOf(*ran) : QString();
        if (m_planFailedAt < 0) return textResult(renamed(planText).replace(QStringLiteral("plan:"), QStringLiteral("batch:")), true);  // refused before it began

        const QJsonObject after = ask({{"cmd", "state"}});
        const qint64 rev1 = after.value(QStringLiteral("revision")).toInteger(rev0);
        const int undo1 = after.value(QStringLiteral("undo")).toObject().value(QStringLiteral("steps")).toInt(undo0);
        const int total = int(commands.size());
        QStringList head;
        QString why = renamed(m_planFailWhy);
        if (m_planFailedAt && (why.contains(QStringLiteral("waiting")) || why.contains(QStringLiteral("waits"))))
            why += QStringLiteral(" (in a batch a command's inputs go with it: {\"command\": line, \"inputs\": [...]})");
        if (m_planFailedAt) {
            const Where w = where[std::clamp(m_planFailedAt, 1, int(where.size())) - 1];
            const QString which = w.input ? QStringLiteral("command %1 of %2 (its input %3)").arg(w.command).arg(total).arg(w.input)
                                          : QStringLiteral("command %1 of %2").arg(w.command).arg(total);
            head << QStringLiteral("error: %1%2 %3: %4").arg(dry ? QStringLiteral("dry run: ") : QString(), which, dry ? QStringLiteral("fails") : QStringLiteral("failed"), why)
                 << QStringLiteral("  the command: %1").arg(lines.value(w.command - 1));
            if (!dry) head << QStringLiteral("rolled back: all %1 commands taken back, the model as it was before the batch, at revision %2 with the undo history as it was "
                                             "(%3 steps; nothing to undo).").arg(total).arg(rev1).arg(undo1);
            else head << QStringLiteral("dry run: the commands after it were not run; the model, its undo history and revision %1 are as they were.").arg(rev1);
        } else if (!callErrors.empty()) {
            // Card CMDFIX2 (9): stop_on_error=false and some failed: each command's result, the others' work kept.
            std::map<int, QString> failedCmd;  // command -> why (its first failed call)
            for (const auto& [call, why] : callErrors) {
                const Where w = where[std::clamp(call, 1, int(where.size())) - 1];
                if (!failedCmd.count(w.command))
                    failedCmd[w.command] = (w.input ? QStringLiteral("its input %1: ").arg(w.input) : QString()) + renamed(why);
            }
            const int bad = int(failedCmd.size());
            head << QStringLiteral("error: %1%2 of %3 commands failed (stop_on_error=false: the others ran%4).")
                        .arg(dry ? QStringLiteral("dry run: ") : QString()).arg(bad).arg(total)
                        .arg(dry ? QStringLiteral(" on a copy and were taken back")
                                 : QStringLiteral(" and are kept as one undo step (%1); revision %2 now (was %3)")
                                       .arg(m_planUndo.isEmpty() ? QStringLiteral("[AI] batch") : m_planUndo).arg(rev1).arg(rev0));
            head << QStringLiteral("results:");
            for (int c = 1; c <= total; ++c) {
                const auto f = failedCmd.find(c);
                head << (f == failedCmd.end() ? QStringLiteral("  command %1: ok: %2").arg(c).arg(lines.value(c - 1))
                                              : QStringLiteral("  command %1: FAILED: %2\n    why: %3").arg(c).arg(lines.value(c - 1), f->second));
            }
        } else if (dry) {
            head << QStringLiteral("dry run: all %1 commands ran on a copy of the model and were taken back; the model, its undo history and revision %2 are as they were. "
                                   "Run it with dry_run=false (the default) to keep it.").arg(total).arg(rev1);
        } else {
            head << QStringLiteral("batch done: %1 commands as one undo step (%2); undo once takes them all back. Revision %3 now (was %4).")
                        .arg(total).arg(m_planUndo.isEmpty() ? QStringLiteral("[AI] batch") : m_planUndo).arg(rev1).arg(rev0);
        }
        if ((m_planFailedAt || dry) && (rev1 != rev0 || undo1 != undo0))
            head << QStringLiteral("warning: the document is at revision %1 with %2 undo steps, not %3 and %4 as before the batch: something else changed it meanwhile.")
                        .arg(rev1).arg(undo1).arg(rev0).arg(undo0);
        // The plan's warnings (an option not used ...) and its report, by command.
        const qsizetype split = planText.indexOf(QStringLiteral("\n\n"));
        for (const QString& l : planText.left(split < 0 ? planText.size() : split).split(QLatin1Char('\n')))
            if (l.startsWith(QStringLiteral("warning:"))) head << renamed(l);
        QString text = head.join(QLatin1Char('\n'));
        if (split >= 0) text += QStringLiteral("\n\n") + renamed(planText.mid(split + 2));
        // Card CMDFIX2 (9): with stop_on_error=false an error only when nothing ran.
        const bool allFailed = !callErrors.empty() && [&] {
            QSet<int> bad;
            for (const auto& ce : callErrors) bad.insert(where[std::clamp(ce.first, 1, int(where.size())) - 1].command);
            return bad.size() == total;
        }();
        return textResult(text, m_planFailedAt != 0 || allFailed);
    }

    std::optional<QJsonObject> planCall(const QString& name, const QJsonObject& given)
    {
        if (name != u"plan") return std::nullopt;
        dnmcp::logic::PlanLevels levels([this] { return sceneRows(); }, [this](const QJsonObject& q) { return ask(q); },  // cards 35L-0 / 35L-A: steps by level; 35L-D: told to the window
                                        [](const QString& t, const QString& k) { return unknownArguments(t, {{k, 0}}).isEmpty(); });  // 37D: a call's own arguments
        QJsonObject a;
        if (const auto said = levels.read(given, a)) return textResult(*said, said->startsWith(QStringLiteral("error:")));
        if (const QString bad = dnmcp::logic::planExtras(a); !bad.isEmpty()) return textResult(bad, true);  // card 39J1
        const QString mode = a.value(QStringLiteral("mode")).toString(QStringLiteral("dry_run"));
        if (mode != u"dry_run" && mode != u"run") return textResult(QStringLiteral("plan: mode is dry_run (the default) or run."), true);
        const bool dry = mode == u"dry_run";
        const QJsonArray calls = a.value(QStringLiteral("calls")).toArray();
        if (calls.isEmpty()) return textResult(QStringLiteral("plan: give calls, a list of {\"tool\": ..., its arguments, \"expect\": {...}}."), true);
        const qsizetype maxCalls = m_planLabel == u"batch" ? kBatchMaxCalls : 100;  // card CMDFIX2 (9): a batch's own cap
        if (calls.size() > maxCalls) return textResult(QStringLiteral("plan: at most %1 calls (%2 given).").arg(maxCalls).arg(calls.size()), true);
        // The tools a plan may call: those that change the model as one step each, and the reading ones.
        static const QStringList changing = {QStringLiteral("run_command"), QStringLiteral("send_input"), QStringLiteral("select"),
                                             QStringLiteral("select_parts"), QStringLiteral("push_face"), QStringLiteral("nodes"),
                                             QStringLiteral("set_camera"), QStringLiteral("run_script"),
                                             QStringLiteral("name_object"), QStringLiteral("set_history_value"),  // batch 32C
                                             QStringLiteral("intent"),  // batch 33A
                                             QStringLiteral("run_code"),  // card 37F
                                             QStringLiteral("params")};  // batch 55: a live parameter set in a sweep's variant
        static const QStringList reading = {QStringLiteral("get_state"), QStringLiteral("get_scene"), QStringLiteral("get_object"),
                                            QStringLiteral("list_faces"), QStringLiteral("list_edges"), QStringLiteral("list_vertices"),
                                            QStringLiteral("get_history"), QStringLiteral("list_features"),  // batch 32B
                                            QStringLiteral("find_objects"), QStringLiteral("relations"),  // batch 32C
                                            QStringLiteral("read_building"),  // card 35C
                                            QStringLiteral("view_proportions")};  // cards 35L-0 / 35L-A
        struct Step {
            QString tool;
            QJsonObject args;
            QJsonValue expect;
        };
        std::vector<Step> steps;
        QStringList names;
        for (qsizetype i = 0; i < calls.size(); ++i) {
            const QJsonObject c = calls.at(i).toObject();
            Step st;
            st.tool = c.value(QStringLiteral("tool")).toString(c.value(QStringLiteral("name")).toString()).trimmed();
            if (c.value(QStringLiteral("arguments")).isObject()) {
                st.args = c.value(QStringLiteral("arguments")).toObject();
            } else {
                st.args = c;
                for (const char* k : {"tool", "expect", "arguments"}) st.args.remove(QLatin1String(k));
                if (!c.contains(QStringLiteral("tool"))) st.args.remove(QStringLiteral("name"));  // card 37D: name_object's own name kept
            }
            st.expect = c.value(QStringLiteral("expect"));
            if (st.tool == u"undo" || st.tool == u"redo" || st.tool == u"plan")
                return textResult(QStringLiteral("plan: call %1 is %2, which a plan does not take (a plan is one step; undo it afterwards). Nothing was run.").arg(i + 1).arg(st.tool), true);
            if (!changing.contains(st.tool) && !reading.contains(st.tool))
                return textResult(QStringLiteral("plan: call %1: '%2' is not a tool a plan takes (%3, %4). Nothing was run.")
                                      .arg(i + 1).arg(st.tool, changing.join(QStringLiteral(", ")), reading.join(QStringLiteral(", "))), true);
            if (const QString why = unknownArguments(st.tool, st.args); !why.isEmpty())  // batch 32A
                return textResult(QStringLiteral("plan: call %1: %2").arg(i + 1).arg(why.mid(7)), true);
            if (!st.expect.isUndefined() && !st.expect.isNull() && !st.expect.isObject())
                return textResult(QStringLiteral("plan: call %1: expect is an object, e.g. {\"new\": 1, \"size\": [40, 20, 6]}. Nothing was run.").arg(i + 1), true);
            if (st.tool == u"run_command") names << st.args.value(QStringLiteral("command")).toString().simplified().section(u' ', 0, 0);
            else if (!reading.contains(st.tool) && st.tool != u"select" && st.tool != u"send_input" && st.tool != u"set_camera") names << st.tool;
            steps.push_back(std::move(st));
        }
        names.removeAll(QString());
        QString summary = names.join(QStringLiteral(", "));
        if (summary.size() > 120) summary = summary.left(117) + QStringLiteral("...");

        QJsonObject beginReq{{"cmd", "plan"}, {"action", "begin"}, {"mode", mode}, {"steps", int(steps.size())}, {"summary", summary}};
        if (!m_planLabel.isEmpty()) beginReq["label"] = m_planLabel;  // card 60C: a batch's undo step says "batch"
        const QJsonObject begun = ask(beginReq);
        if (!begun.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(begun), true);

        std::vector<std::vector<long long>> made;  // each call's new objects, for "$N"
        dnmcp::logic::PlanWaiting waiting;         // card 37D: and those of a command a call started, made on a later call
        QStringList report;
        struct InPlan {  // batch 33A: an intent called from the plan runs as part of it
            bool& flag;
            explicit InPlan(bool& f) : flag(f) { flag = true; }
            ~InPlan() { flag = false; }
        } inPlan(m_inPlan);
        int failedAt = 0;      // the call that failed (error or, in a run, expect not met), from 1
        QString failWhy;
        QList<int> unmet, needUser;
        QStringList unusedOptions;  // card 39G3: "option ... was not used" said by a call
        const bool goOn = m_planGoOn;  // card CMDFIX2 (9)
        m_planCallErrors.clear();
        int skipGroup = 0;
        // A call that failed: with goOn, noted, its command's other calls skipped, a command left waiting stopped, and
        // the plan goes on (false); otherwise the plan stops there (true).
        auto failCall = [&](int n, const QString& why) {
            if (!goOn) {
                failedAt = n, failWhy = why;
                return true;
            }
            m_planCallErrors.push_back({n, why});
            if (size_t(n) <= m_planGroupOf.size()) skipGroup = m_planGroupOf[size_t(n) - 1];
            for (int tries = 0; tries < 4; ++tries) {
                if (ask({{"cmd", "state"}}).value(QStringLiteral("running")).toString().isEmpty()) break;
                ask({{"cmd", "key"}, {"key", "Escape"}});
                QThread::msleep(80);
            }
            return false;
        };
        for (size_t i = 0; i < steps.size(); ++i) {
            const Step& st = steps[i];
            const int n = int(i) + 1;
            if (skipGroup && i < m_planGroupOf.size() && m_planGroupOf[i] == skipGroup) {  // card CMDFIX2 (9)
                made.emplace_back();
                report << QStringLiteral("call %1: skipped (its command failed)").arg(n);
                continue;
            }
            skipGroup = 0;
            if (levels.skips(i)) {  // cards 35L-0 / 35L-A: a level not run now
                made.push_back(levels.skippedMade(i)), report << levels.skippedLine(i);
                continue;
            }
            const QJsonObject named = levels.resolve(st.args, i);
            std::string why = levels.unresolved(named).toStdString();  // card 37D: "$name" of nothing
            const QJsonObject args = fromCore(dn::planResolveReferences(toCore(named), made, &why));
            QString shown = QString::fromUtf8(QJsonDocument(args).toJson(QJsonDocument::Compact));
            if (shown.size() > 160) shown = shown.left(157) + QStringLiteral("...");
            report << QStringLiteral("call %1: %2 %3").arg(n).arg(st.tool, shown);
            if (!why.empty()) {
                made.emplace_back();
                report << QStringLiteral("  error: %1").arg(QString::fromStdString(why));
                if (failCall(n, QString::fromStdString(why))) break;
                continue;
            }
            const QHash<qint64, QJsonObject> was = sceneRows();
            const QJsonObject result = call(st.tool, args);
            const QString text = textOf(result);
            const QHash<qint64, QJsonObject> now = sceneRows();
            std::vector<long long> madeIds, changedIds;
            int gone = 0;
            for (auto it = now.begin(); it != now.end(); ++it) {
                const auto before = was.constFind(it.key());
                if (before == was.cend()) madeIds.push_back(it.key());
                else if (before->value(QStringLiteral("stamp")) != it->value(QStringLiteral("stamp"))) changedIds.push_back(it.key());
            }
            std::vector<long long> goneIds;  // card 39B2
            for (auto it = was.begin(); it != was.end(); ++it)
                if (!now.contains(it.key())) ++gone, goneIds.push_back(it.key());
            std::sort(madeIds.begin(), madeIds.end());
            std::sort(changedIds.begin(), changedIds.end());
            made.push_back(madeIds);
            std::sort(goneIds.begin(), goneIds.end());
            const QString followed = dnmcp::logic::followReplaced(i, goneIds, made);  // card 39B2: "$N" after DeleteInput
            const QJsonObject stateNow = ask({{"cmd", "state"}});  // card 37D: a command that waits, its object made later
            const QString waitingNow = stateNow.value(QStringLiteral("running")).toString();
            const QString madeFor = waiting.after(i, st.tool, waitingNow, made);
            // A JSON answer (select) on one line.
            const QJsonDocument asJson = QJsonDocument::fromJson(text.toUtf8());
            const QString said = asJson.isObject() ? QString::fromUtf8(asJson.toJson(QJsonDocument::Compact)) : text;
            for (const QString& line : said.split(QLatin1Char('\n'))) {
                // The plain id lists repeat the new / removed lines above them; the prompt only matters while a command waits.
                if (line.startsWith(QStringLiteral("new object ids:")) || line.startsWith(QStringLiteral("removed object ids:")) ||
                    line == u"running: (none)" || line == u"prompt: " || line == u"prompt: Command" || line.trimmed().isEmpty())
                    continue;
                report << QStringLiteral("  ") + line;
                if ((line.contains(QStringLiteral(" not used")) && line.contains(QStringLiteral("option"))) || line.contains(QStringLiteral("没有用上")))  // card 39G3
                    unusedOptions << QStringLiteral("call %1: %2").arg(n).arg(line.trimmed()), levels.optionUnused(i, line.trimmed());
            }
            while (!report.isEmpty() && report.last().trimmed().isEmpty()) report.removeLast();
            const bool needs = text.startsWith(QStringLiteral("error: needs the user:"));
            const bool failed = !needs && (result.value(QStringLiteral("isError")).toBool() || text.startsWith(QStringLiteral("error:")));
            if (needs) {
                needUser << n;
                continue;
            }
            if (failed) {
                if (failCall(n, text.section(QLatin1Char('\n'), 0, 0).mid(6).trimmed())) break;
                continue;
            }
            if (!madeFor.isEmpty()) report << madeFor;
            if (!followed.isEmpty()) report << followed;
            QStringList nextTools;  // card 39K-bug: a command left waiting that no later call gives its input stops the plan here
            for (size_t k = i + 1; k < steps.size(); ++k) nextTools << steps[k].tool;
            const QString promptNow = stateNow.value(QStringLiteral("prompt")).toString();
            QString stop = waiting.stuck(waitingNow, promptNow, nextTools, text);
            if (stop.isEmpty()) stop = waiting.stops(waitingNow, promptNow, n, i + 1 < steps.size() ? steps[i + 1].tool : QString());
            if (!stop.isEmpty()) {  // card 37D: a command left waiting, the next call not giving it its input
                report << QStringLiteral("  error: ") + stop;
                if (failCall(n, stop)) break;
                continue;
            }
            if (st.expect.isObject()) {
                dn::PlanStepFacts facts;
                facts.made = int(madeIds.size()), facts.changed = int(changedIds.size()), facts.removed = gone;
                QJsonArray ids;
                const dn::json::Value want = toCore(st.expect);
                if (const dn::json::Value* idV = want.get("id")) {
                    const dn::json::Value id = dn::planResolveReferences(*idV, made, &why);
                    if (id.isNumber()) ids.append(qint64(id.n));
                } else {
                    for (long long id : madeIds.empty() ? changedIds : madeIds) ids.append(id);
                }
                if (!ids.isEmpty()) {
                    for (const auto& v : ask({{"cmd", "object"}, {"ids", ids}}).value(QStringLiteral("objects")).toArray()) {
                        const QJsonObject o = v.toObject();
                        if (o.contains(QStringLiteral("error"))) continue;
                        dn::PlanObjectFacts f;
                        f.id = o.value(QStringLiteral("id")).toInteger();
                        f.kind = o.value(QStringLiteral("kind")).toString().toStdString();
                        const QJsonObject box = o.value(QStringLiteral("box")).toObject();
                        const QJsonArray mn = box.value(QStringLiteral("min")).toArray(), mx = box.value(QStringLiteral("max")).toArray();
                        if (mn.size() == 3 && mx.size() == 3) {
                            f.hasBox = true;
                            for (int k = 0; k < 3; ++k) f.min[k] = mn.at(k).toDouble(), f.max[k] = mx.at(k).toDouble();
                        }
                        if (o.value(QStringLiteral("closed")).isBool()) f.closed = o.value(QStringLiteral("closed")).toBool();
                        if (o.value(QStringLiteral("valid")).isBool()) f.valid = o.value(QStringLiteral("valid")).toBool();
                        if (o.value(QStringLiteral("volume")).isDouble()) f.volume = o.value(QStringLiteral("volume")).toDouble();
                        if (o.value(QStringLiteral("area")).isDouble()) f.area = o.value(QStringLiteral("area")).toDouble();
                        facts.targets.push_back(std::move(f));
                    }
                }
                const std::vector<std::string> off = dn::planExpectMismatches(want, facts);
                if (off.empty()) {
                    report << QStringLiteral("  expect: met");
                } else {
                    unmet << n;
                    for (const std::string& line : off) report << QStringLiteral("  expect not met: ") + QString::fromStdString(line);
                    if (!dry && failCall(n, QStringLiteral("expect not met (%1)").arg(QString::fromStdString(off.front())))) break;
                }
            }
            report << levels.after(i, madeIds, changedIds, [this](const QString& t, const QJsonObject& x) { return call(t, x); });  // 35L
        }
        // A command still waiting at the end is stopped (in a run that is a failure: the plan did not finish it).
        QString left;
        for (int tries = 0; tries < 4; ++tries) {
            const QJsonObject state = ask({{"cmd", "state"}});
            const QString running = state.value(QStringLiteral("running")).toString();
            if (running.isEmpty()) break;
            if (tries == 0) left = QStringLiteral("%1 was left waiting for input (%2)").arg(running, state.value(QStringLiteral("prompt")).toString());
            ask({{"cmd", "key"}, {"key", "Escape"}});
            QThread::msleep(80);
        }
        if (!left.isEmpty() && !failedAt && !dry) {
            const QString w = left + QStringLiteral(": finish it in the plan (send_input key=Enter, or its last input)");
            if (goOn) m_planCallErrors.push_back({int(steps.size()), w});  // card CMDFIX2 (9): the rest is kept
            else failedAt = int(steps.size()), failWhy = w;
        }
        const bool keep = !dry && !failedAt;
        const QString assumed = dnmcp::logic::recordAssumptions([this](const QJsonObject& q) { return ask(q); }, a, dry, failedAt);  // card 39J1
        const QString structured = levels.finishStructure([this](const QJsonObject& q) { return ask(q); }, a, made, dry, failedAt);  // card 39L
        const auto tried = dnmcp::logic::tryOverlay([this](const QString& t, const QJsonObject& x) { return call(t, x); }, a, dry, failedAt);
        report << dnmcp::logic::planReferenceLines(made, levels.names(), sceneRows());  // card 39J3: "$N" and "$name", before a preview is taken back
        if (auto before = std::exchange(m_planBeforeEnd, nullptr)) before(made, failedAt);  // batch 55
        const QJsonObject ended = ask({{"cmd", "plan"}, {"action", "end"}, {"keep", keep},
                                       {"note", failedAt ? QStringLiteral("call %1 failed: %2").arg(failedAt).arg(failWhy) : QString()}});
        m_planFailedAt = failedAt, m_planFailWhy = failWhy, m_planUndo = ended.value(QStringLiteral("undo")).toString();  // card 60C: for batch
        auto list = [](const QList<int>& l) {
            QStringList s;
            for (int i : l) s << QString::number(i);
            return s.join(QStringLiteral(", "));
        };
        QStringList head;
        if (dry) {
            if (failedAt)
                head << QStringLiteral("error: call %1 of %2 fails: %3 (dry run: the calls after it were not run)").arg(failedAt).arg(steps.size()).arg(failWhy);
            else
                head << QStringLiteral("dry run: all %1 calls ran on a copy of the model").arg(steps.size());
            if (!unmet.isEmpty()) head << QStringLiteral("expect not met at call %1 (a run would stop there and take everything back)").arg(list(unmet));
            if (!needUser.isEmpty()) head << QStringLiteral("needs the user at call %1: not previewed (a run asks the user there; what follows was previewed without it)").arg(list(needUser));
            if (!left.isEmpty() && !failedAt) head << QStringLiteral("at the end %1: a run would fail; finish the command in the plan").arg(left);
            head << QStringLiteral("The model, the window and the undo history are as they were. Ids a run makes next are the ones shown here.");
        } else if (failedAt) {
            head << QStringLiteral("error: call %1 of %2 failed: %3").arg(failedAt).arg(steps.size()).arg(failWhy)
                 << QStringLiteral("Every call was taken back: the model is as it was before the plan (nothing to undo).");
        } else {
            head << QStringLiteral("plan done: %1 calls as one undo step (%2); undo once takes the whole plan back.")
                        .arg(steps.size()).arg(ended.value(QStringLiteral("undo")).toString(QStringLiteral("[AI] plan")));
            if (!ended.value(QStringLiteral("ok")).toBool()) head << QStringLiteral("(the window said: %1)").arg(errorOf(ended));
        }
        for (const QString& w : unusedOptions)  // card 39G3: not silent
            head << QStringLiteral("warning: %1 It ran without that option: check what it made (describe_command lists the command's options).").arg(w);
        if (!assumed.isEmpty()) head << assumed;  // card 39J1
        if (!structured.isEmpty()) head << structured;  // card 39L
        return dnmcp::logic::withOverlay(textResult(levels.strategyHead() + head.join(QLatin1Char('\n')) + levels.text(dry, failedAt) + QStringLiteral("\n\n") + report.join(QLatin1Char('\n')), !dry && failedAt), tried);
    }

    // ---- Batch 33A (docs/commands/ai_native_intents.md): intent. The window says what the intent comes to (its calls,
    // in stages when the later calls depend on what the first made); they run here one by one as plan runs its calls,
    // inside a plan of their own (one undo step "[AI] intent: ...", all taken back when one fails, a copy with
    // dry_run) or, called from a plan, as part of that plan.
    bool m_inPlan = false;

    // ---- card 60C: the revision -------------------------------------------------------------------------------------
    qint64 m_seenRevision = -1;  // the revision in the window's last answer during this call (-1: none)
    // The call refused when the document is no longer at `want`: what changed since, and the revision to read again at.
    std::optional<QJsonObject> staleRevision(const QString& tool, qint64 want)
    {
        const QJsonObject r = ask({{"cmd", "revision"}, {"since", want}});
        if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
        if (!r.value(QStringLiteral("changed")).toBool()) return std::nullopt;
        const qint64 now = r.value(QStringLiteral("revision")).toInteger();
        return textResult(QStringLiteral("error: %1 not done: expected_revision=%2, but the document has changed: %3. Nothing was done. Read what you "
                                         "need again (get_scene, get_object ...; their answers say the revision) and call again with expected_revision=%4.")
                              .arg(tool).arg(want).arg(r.value(QStringLiteral("text")).toString()).arg(now),
                          true);
    }
    // The answer with a line "revision: N": first for a reading tool (its rows, often one JSON object, read to the end
    // by clients), last for a changing one (its first line says "error:" when it failed). An answer that is one JSON
    // object gets a "revision" key instead.
    static QJsonObject withRevision(QJsonObject r, qint64 revision, bool first)
    {
        QJsonArray c = r.value(QStringLiteral("content")).toArray();
        for (qsizetype n = 0; n < c.size(); ++n) {
            const qsizetype i = first ? n : c.size() - 1 - n;
            QJsonObject item = c.at(i).toObject();
            if (item.value(QStringLiteral("type")).toString() != u"text") continue;
            QString text = item.value(QStringLiteral("text")).toString();
            const QJsonDocument asJson = QJsonDocument::fromJson(text.toUtf8());
            if (asJson.isObject()) {
                QJsonObject o = asJson.object();
                if (!o.contains(QStringLiteral("revision"))) o["revision"] = revision;
                text = QString::fromUtf8(QJsonDocument(o).toJson(text.contains(QLatin1Char('\n')) ? QJsonDocument::Indented : QJsonDocument::Compact)).trimmed();
            } else if (first) {
                // (Not a second time: get_object's and get_scene's own text starts with the line already.)
                const QString line = QStringLiteral("revision: %1\n").arg(revision);
                if (!text.startsWith(line)) text = line + text;
            } else {
                text += QStringLiteral("%1revision: %2").arg(text.endsWith(QLatin1Char('\n')) ? QString() : QStringLiteral("\n")).arg(revision);
            }
            item["text"] = text;
            c[i] = item;
            r["content"] = c;
            return r;
        }
        c.append(QJsonObject{{"type", "text"}, {"text", QStringLiteral("revision: %1").arg(revision)}});
        r["content"] = c;
        return r;
    }

    std::optional<QJsonObject> intentCall(const QString& name, const QJsonObject& a)
    {
        if (name != u"intent") return std::nullopt;
        const dn::json::Value coreArgs = toCore(a);
        if (const std::string why = dn::intentArgumentError(coreArgs); !why.empty()) return textResult(QString::fromStdString(why), true);
        const QString op = a.value(QStringLiteral("op")).toString();
        const bool dry = a.value(QStringLiteral("dry_run")).toBool();
        if (m_inPlan && a.contains(QStringLiteral("dry_run")))
            return textResult(QStringLiteral("error: intent in a plan takes no dry_run (the plan's mode says whether it is a preview). Nothing was done."), true);
        QJsonObject args = a;
        args.remove(QStringLiteral("dry_run"));
        QJsonObject ex = ask({{"cmd", "intent"}, {"args", args}, {"stage", 0}, {"made", QJsonArray{}}});
        if (!ex.value(QStringLiteral("ok")).toBool())
            return textResult(QStringLiteral("error: intent op=%1: %2 Nothing was done.").arg(op, errorOf(ex)), true);
        const QString summary = ex.value(QStringLiteral("summary")).toString();
        if (!m_inPlan) {
            const QJsonObject begun = ask({{"cmd", "plan"}, {"action", "begin"}, {"mode", dry ? "dry_run" : "run"},
                                           {"steps", ex.value(QStringLiteral("steps")).toArray().size()}, {"summary", summary}, {"label", QStringLiteral("intent %1").arg(op)}});
            if (!begun.value(QStringLiteral("ok")).toBool()) return textResult(QStringLiteral("error: ") + errorOf(begun), true);
        }
        const QHash<qint64, QJsonObject> first = sceneRows();
        std::vector<std::vector<long long>> made;
        QStringList expanded, notes, said;
        QString failWhy;
        int failedAt = 0, stage = 0;
        for (const auto& n : ex.value(QStringLiteral("notes")).toArray()) notes << n.toString();
        for (;;) {
            for (const auto& v : ex.value(QStringLiteral("steps")).toArray()) {
                const QJsonObject st = v.toObject();
                const QString tool = st.value(QStringLiteral("tool")).toString();
                std::string why;
                const QJsonObject callArgs = fromCore(dn::planResolveReferences(toCore(st.value(QStringLiteral("args")).toObject()), made, &why));
                const int n = int(made.size()) + 1;
                expanded << QStringLiteral("%1. %2 %3").arg(n).arg(tool, QString::fromUtf8(QJsonDocument(callArgs).toJson(QJsonDocument::Compact)));
                if (!why.empty()) {
                    failedAt = n, failWhy = QString::fromStdString(why);
                    break;
                }
                const QHash<qint64, QJsonObject> was = sceneRows();
                const QJsonObject result = call(tool, callArgs);
                const QHash<qint64, QJsonObject> now = sceneRows();
                std::vector<long long> madeIds;
                for (auto it = now.begin(); it != now.end(); ++it)
                    if (!was.contains(it.key())) madeIds.push_back(it.key());
                std::sort(madeIds.begin(), madeIds.end());
                made.push_back(madeIds);
                const QString text = textOf(result);
                if (result.value(QStringLiteral("isError")).toBool() || text.startsWith(QStringLiteral("error:"))) {
                    failedAt = n;
                    failWhy = text.section(QLatin1Char('\n'), 0, 0);
                    if (failWhy.startsWith(QStringLiteral("error:"))) failWhy = failWhy.mid(6).trimmed();
                    break;
                }
            }
            if (failedAt || !ex.value(QStringLiteral("more")).toBool()) break;
            ++stage;
            QJsonArray madeJson;
            for (const auto& ids : made) {
                QJsonArray l;
                for (long long id : ids) l.append(qint64(id));
                madeJson.append(l);
            }
            ex = ask({{"cmd", "intent"}, {"args", args}, {"stage", stage}, {"made", madeJson}, {"carry", ex.value(QStringLiteral("carry"))}});
            if (!ex.value(QStringLiteral("ok")).toBool()) {
                failedAt = int(made.size()) + 1, failWhy = errorOf(ex);
                break;
            }
            for (const auto& n : ex.value(QStringLiteral("notes")).toArray()) notes << n.toString();
        }
        // A command still waiting at the end did not finish: stopped, and the intent failed.
        for (int tries = 0; tries < 4; ++tries) {
            const QJsonObject state = ask({{"cmd", "state"}});
            const QString running = state.value(QStringLiteral("running")).toString();
            if (running.isEmpty()) break;
            if (tries == 0 && !failedAt)
                failedAt = int(made.size()), failWhy = QStringLiteral("%1 was left waiting for input (%2)").arg(running, state.value(QStringLiteral("prompt")).toString());
            ask({{"cmd", "key"}, {"key", "Escape"}});
            QThread::msleep(80);
        }
        // What the whole intent did, read before the plan ends (a preview's copy is put back then).
        const QHash<qint64, QJsonObject> last = sceneRows();
        QList<qint64> newIds, changedIds, removedIds;
        for (auto it = last.begin(); it != last.end(); ++it) {
            const auto before = first.constFind(it.key());
            if (before == first.cend()) newIds << it.key();
            else if (before->value(QStringLiteral("stamp")) != it->value(QStringLiteral("stamp"))) changedIds << it.key();
        }
        for (auto it = first.begin(); it != first.end(); ++it)
            if (!last.contains(it.key())) removedIds << it.key();
        std::sort(newIds.begin(), newIds.end());
        std::sort(changedIds.begin(), changedIds.end());
        std::sort(removedIds.begin(), removedIds.end());
        QHash<qint64, QJsonObject> details;
        if (!failedAt) {
            QJsonArray ids;
            for (qint64 id : newIds + changedIds) ids.append(id);
            if (!ids.isEmpty())
                for (const auto& v : ask({{"cmd", "object"}, {"ids", ids}}).value(QStringLiteral("objects")).toArray())
                    details.insert(v.toObject().value(QStringLiteral("id")).toInteger(), v.toObject());
        }
        auto line = [&](qint64 id, const QJsonObject& row) {
            QString l = objectLine(id, row);
            const QJsonObject d = details.value(id);
            if (d.value(QStringLiteral("closed")).isBool()) l += d.value(QStringLiteral("closed")).toBool() ? QStringLiteral(", closed") : QStringLiteral(", open");
            if (d.value(QStringLiteral("volume")).isDouble()) l += QStringLiteral(", volume %1").arg(d.value(QStringLiteral("volume")).toDouble(), 0, 'g', 7);
            return l;
        };
        QStringList result;
        for (qint64 id : newIds) result << QStringLiteral("new: ") + line(id, last.value(id));
        for (qint64 id : changedIds) result << QStringLiteral("changed: ") + line(id, last.value(id));
        for (qint64 id : removedIds) result << QStringLiteral("removed: ") + objectLine(id, first.value(id));
        QString undo;
        if (!m_inPlan) {
            const bool keep = !dry && !failedAt;
            const QJsonObject ended = ask({{"cmd", "plan"}, {"action", "end"}, {"keep", keep},
                                           {"note", failedAt ? QStringLiteral("call %1 failed: %2").arg(failedAt).arg(failWhy) : QString()}});
            undo = ended.value(QStringLiteral("undo")).toString();
        }
        QStringList head;
        const QString what = summary.isEmpty() ? op : summary;
        if (failedAt) {
            head << QStringLiteral("error: intent %1 failed at call %2: %3").arg(what).arg(failedAt).arg(failWhy);
            head << (m_inPlan ? QStringLiteral("(the plan takes it back)")
                              : dry ? QStringLiteral("Dry run: the model is as it was.")
                                    : QStringLiteral("Every call was taken back: the model is as it was before the intent (nothing to undo)."));
        } else if (dry) {
            head << QStringLiteral("dry run: intent %1 works; on the model it would make these changes (the model, the window and the "
                                   "undo history are as they were; ids a run makes next are the ones shown):").arg(what);
        } else if (m_inPlan) {
            head << QStringLiteral("intent %1 done (part of the plan).").arg(what);
        } else {
            head << QStringLiteral("intent %1 done as one undo step (%2): undo once takes it all back.").arg(what, undo.isEmpty() ? QStringLiteral("[AI] intent") : undo);
        }
        QString text = head.join(QLatin1Char('\n'));
        if (!result.isEmpty() && !failedAt) text += QLatin1Char('\n') + result.join(QLatin1Char('\n'));
        for (const QString& n : notes) text += QStringLiteral("\nnote: ") + n;
        text += QStringLiteral("\n\nExpanded to these calls (each works on its own, or in a plan; \"$N\" is call N's new object):\n") +
                expanded.join(QLatin1Char('\n'));
        return textResult(text, bool(failedAt));
    }
    // ---- end of batch 33A's block --------------------------------------------------------------------------------

    QJsonObject call(const QString& name, const QJsonObject& a)
    {
        if (auto r = dnmcp::code::call(name, a, [this](const QJsonObject& q) { return ask(q); })) return *r;  // card 37F
        if (auto r = nodesCall(name, a)) return *r;
        if (auto r = dnmcp::styles::call(name, a, [this](const QJsonObject& q) { return ask(q); })) return *r;  // cards 49A, 49F
        if (auto r = dnmcp::designmoves::call(name, a, [this](const QJsonObject& q) { return ask(q); })) return *r;  // card 74B
        if (auto r = dnmcp::components::call(name, a, [this](const QJsonObject& q) { return ask(q); })) return *r;  // cards 50A, 50D
        if (auto r = dnmcp::nodesbuild::saveAsCall(name, a, [this](const QJsonObject& q) { return ask(q); })) return *r;  // card 38C
        if (auto r = planCall(name, a)) return *r;  // batch 31A
        if (auto r = batchCall(name, a)) return *r;  // card 60C
        if (name == u"intent") {
            // One intent tool: the placement ops (batch 33B, McpIntentPlace.cpp) and the part-feature ops (batch 33A,
            // core/Intents); an op neither knows is refused with every op named.
            const QString op = a.value(QStringLiteral("op")).toString();
            // Card 37D: every intent runs inside a plan, as part of its one undo step (the plan's mode says whether it is a preview).
            if (m_inPlan && a.contains(QStringLiteral("dry_run")))
                return textResult(QStringLiteral("error: intent in a plan takes no dry_run (the plan's mode says whether it is a preview). Nothing was done."), true);
            if (dnmcp::subdIntentOps().contains(op)) {  // card 34C: the SubD ops
                const dnmcp::IntentHost host{[this](const QJsonObject& r) { return ask(r); },
                                             [this](const QString& t, const QJsonObject& args) { return call(t, args); }};
                return dnmcp::subdIntentCall(host, a);
            }
            if (placementIntentOps().contains(op)) {
                const dnmcp::IntentHost host{[this](const QJsonObject& r) { return ask(r); },
                                             [this](const QString& t, const QJsonObject& args) { return call(t, args); }};
                return dnmcp::intentCall(host, a);
            }
            if (dnmcp::arch::opNames().contains(op)) {  // card 35B (McpIntentArch.cpp)
                const dnmcp::IntentHost host{[this](const QJsonObject& r) { return ask(r); },
                                             [this](const QString& t, const QJsonObject& args) { return call(t, args); }};
                return dnmcp::arch::call(host, a);
            }
            if (dnmcp::formstyle::opNames().contains(op)) {  // card 61A (McpIntentForm.cpp)
                const dnmcp::IntentHost host{[this](const QJsonObject& r) { return ask(r); },
                                             [this](const QString& t, const QJsonObject& args) { return call(t, args); }};
                return dnmcp::formstyle::call(host, a);
            }
            if (dnmcp::vehicle::opNames().contains(op)) {  // card 67E (McpIntentVehicle.cpp)
                const dnmcp::IntentHost host{[this](const QJsonObject& r) { return ask(r); },
                                             [this](const QString& t, const QJsonObject& args) { return call(t, args); }};
                return dnmcp::vehicle::call(host, a);
            }
            if (dnmcp::jewelry::opNames().contains(op)) {  // card 66G (McpIntentJewelry.cpp)
                const dnmcp::IntentHost host{[this](const QJsonObject& r) { return ask(r); },
                                             [this](const QString& t, const QJsonObject& args) { return call(t, args); }};
                return dnmcp::jewelry::call(host, a);
            }
            if (dnmcp::design::opNames().contains(op)) {  // card 74D (McpIntentDesign.cpp)
                const dnmcp::IntentHost host{[this](const QJsonObject& r) { return ask(r); },
                                             [this](const QString& t, const QJsonObject& args) { return call(t, args); }};
                return dnmcp::design::call(host, a);
            }
            if (dnmcp::hard::opNames().contains(op)) {  // card 34D (McpIntentHard.cpp)
                const dnmcp::IntentHost host{[this](const QJsonObject& r) { return ask(r); },
                                             [this](const QString& t, const QJsonObject& args) { return call(t, args); }};
                return dnmcp::hard::call(host, a);
            }
            if (dnmcp::freeform::opNames().contains(op)) {  // batch 34B (McpIntentFreeform.cpp)
                const dnmcp::IntentHost host{[this](const QJsonObject& r) { return ask(r); },
                                             [this](const QString& t, const QJsonObject& args) { return call(t, args); }};
                return dnmcp::freeform::call(host, a);
            }
            if (!dn::intentOp(op.toStdString()))
                return textResult((op.isEmpty() ? QStringLiteral("error: intent needs op=, one of %1") : QStringLiteral("error: intent has no op '%2'; op= is one of %1"))
                                          .arg(allIntentOps().join(QStringLiteral(", ")), op)
                                      + QStringLiteral(" (describe_tool intent lists them; describe_tool name=intent op=NAME shows one with an example). Nothing was done."), true);
            if (auto r = intentCall(name, a)) return *r;  // batch 33A
        }
        if (name == u"check") {  // batch 31B: the window checks (read only)
            QJsonObject req = a;
            req.remove(QStringLiteral("all"));  // 2026-12-23: the bridge's own (every row of a whole-model check: fitText)
            req["cmd"] = QStringLiteral("check");
            // Card 47F: the tracery check (its construction's relations), answered here and taken out of the rest
            QString traceryText;
            {
                QJsonArray wanted = req.value(QStringLiteral("checks")).toArray();
                bool asked = req.contains(QStringLiteral("tracery"));
                for (int i = int(wanted.size()) - 1; i >= 0; --i)
                    if (wanted.at(i).toString() == u"tracery") wanted.removeAt(i), asked = true;
                if (asked) {
                    QJsonObject tq{{"cmd", "tracery_relations"}, {"name", req.value(QStringLiteral("tracery")).toString()}};
                    if (req.contains(QStringLiteral("tol"))) tq["tol"] = req.value(QStringLiteral("tol"));
                    if (!req.contains(QStringLiteral("tracery"))) {
                        if (req.contains(QStringLiteral("id"))) tq["id"] = req.value(QStringLiteral("id"));
                        else if (!req.value(QStringLiteral("ids")).toArray().isEmpty()) tq["id"] = req.value(QStringLiteral("ids")).toArray().at(0);
                    }
                    const QJsonObject r = ask(tq);
                    if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
                    traceryText = QStringLiteral("tracery %1: %2 - %3\n").arg(r.value(QStringLiteral("name")).toString(),
                                                                             r.value(QStringLiteral("holds")).toBool() ? QStringLiteral("pass") : QStringLiteral("FAIL"),
                                                                             r.value(QStringLiteral("summary")).toString());
                    req.remove(QStringLiteral("tracery"));
                    req["checks"] = wanted;
                    if (wanted.isEmpty()) return textResult(traceryText.trimmed());
                }
            }
            // Card 37E: plane= (a natural guess) is the symmetry plane; seams= only shapes the answer.
            if (req.contains(QStringLiteral("plane")) && !req.contains(QStringLiteral("symmetry"))) req["symmetry"] = req.take(QStringLiteral("plane"));
            req.remove(QStringLiteral("seams"));
            const QString structure = dnmcp::logic::takeStructureCheck([this](const QJsonObject& q) { return ask(q); }, req);  // card 39L
            if (!structure.isEmpty() && req.value(QStringLiteral("checks")).toArray().isEmpty()) return textResult(structure.trimmed());
            QJsonObject r = ask(req);
            if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
            // Card LIKE: the overlay picture inline, its files named
            QString likenessPng = r.take(QStringLiteral("picture_png")).toString();
            QString likenessLines;
            // Card CAGE3: the structure drawing (likeness.drawing=true) is the picture shown; its files and the
            // sections' reasons listed.
            if (const QString drawingPng = r.take(QStringLiteral("drawing_png")).toString(); !drawingPng.isEmpty()) likenessPng = drawingPng;
            if (r.contains(QStringLiteral("drawing_pictures"))) {
                QStringList paths;
                for (const auto& p : r.take(QStringLiteral("drawing_pictures")).toArray()) paths << p.toString();
                likenessLines += QStringLiteral("\nstructure drawing (ours left, the reference right; black outline, sections with red centre crosses, orange turn lines, "
                                                "green ticks the other's stations): ") +
                                 paths.join(QStringLiteral(", ")) + QStringLiteral(" (both views: ") + r.take(QStringLiteral("drawing")).toString() + QStringLiteral(")");
                for (const auto& s : r.take(QStringLiteral("drawing_sections")).toArray()) likenessLines += QStringLiteral("\n  ") + s.toString();
            }
            if (r.contains(QStringLiteral("pictures"))) {
                QStringList paths;
                for (const auto& p : r.take(QStringLiteral("pictures")).toArray()) paths << p.toString();
                const QString all = r.take(QStringLiteral("picture")).toString();
                if (!paths.isEmpty())
                    likenessLines += QStringLiteral("\nlikeness pictures (grey both, red ours outside, blue missing, gaps numbered): ") + paths.join(QStringLiteral(", ")) +
                                     QStringLiteral(" (all views: ") + all + QStringLiteral(")");
            }
            for (const auto& n : r.take(QStringLiteral("likeness_notes")).toArray()) likenessLines += QStringLiteral("\n") + n.toString();
            const QString text = traceryText + structure + checkText(r, a.value(QStringLiteral("seams")).toBool(false)) + likenessLines;
            if (!likenessPng.isEmpty()) return imageResult(likenessPng, 1100, text);
            return textResult(text);
        }
        if (name == u"read_building") return dnmcp::building::call([this](const QJsonObject& r) { return ask(r); }, a);  // card 35C
        // Card 67E: reference_image op=vehicle build=true: the reading (read only), then its Vehicle line run as run_command
        // runs it (Modeling; one undo step).
        if (name == u"reference_image" && a.value(QStringLiteral("op")).toString() == u"vehicle" && a.value(QStringLiteral("build")).toBool()) {
            QJsonObject req = a;
            req.remove(QStringLiteral("op"));
            req.remove(QStringLiteral("build"));
            req["cmd"] = QStringLiteral("vehicle_image");
            const QJsonObject r = ask(req);
            if (!r.value(QStringLiteral("ok")).toBool()) return textResult(QStringLiteral("reference_image op=vehicle: ") + errorOf(r), true);
            const QString line = r.value(QStringLiteral("line")).toString();
            if (line.isEmpty()) return textResult(r.value(QStringLiteral("text")).toString() + QStringLiteral("\nNothing built: no Vehicle line came of the reading."), true);
            const QJsonObject built = call(QStringLiteral("run_command"), {{"command", line}});
            QStringList t;
            for (const auto& v : built.value(QStringLiteral("content")).toArray()) t << v.toObject().value(QStringLiteral("text")).toString();
            return textResult(r.value(QStringLiteral("text")).toString() + QStringLiteral("\n\nBuilt: run_command \"%1\"\n").arg(line) + t.join(QLatin1Char('\n')),
                              built.value(QStringLiteral("isError")).toBool());
        }
        if (auto r = dnmcp::logic::call([this](const QJsonObject& q) { return ask(q); }, name, a)) return *r;  // cards 35L-0 / 35L-A
        if (auto r = dnmcp::mesh::call([this](const QString& t, const QJsonObject& x) { return call(t, x); }, name, a)) return *r;  // card 39N
        if (auto r = dnmcp::sculpt::call([this](const QString& t, const QJsonObject& x) { return call(t, x); }, [this](const QJsonObject& q) { return ask(q); }, name, a))
            return *r;  // card SCULPT-AI-A
        if (auto r = dnmcp::storyboard::call([this](const QJsonObject& q) { return ask(q); }, name, a)) return *r;  // card 39X2
        if (auto r = dnmcp::diagram::call([this](const QJsonObject& q) { return ask(q); }, name, a)) return *r;     // card 41C
        if (auto r = dnmcp::schedule::call([this](const QJsonObject& q) { return ask(q); }, name, a)) return *r;    // card 51B
        if (auto r = dnmcp::drawings::call([this](const QJsonObject& q) { return ask(q); }, name, a)) return *r;    // card 57E
        if (auto r = dnmcp::options::call([this](const QJsonObject& q) { return ask(q); }, name, a)) return *r;     // card 51C
        if (auto r = dnmcp::structsys::call([this](const QJsonObject& q) { return ask(q); }, name, a)) return *r;   // card 52E
        if (auto r = dnmcp::modifiers::call([this](const QJsonObject& q) { return ask(q); }, name, a)) return *r;  // card 62A
        if (auto r = dnmcp::params::call([this](const QJsonObject& q) { return ask(q); }, name, a)) return *r;  // card 62C (and relations op=keep ...)
        if (auto r = dnmcp::fields::call([this](const QJsonObject& q) { return ask(q); }, name, a)) return *r;  // card 62D
        if (auto r = dnmcp::cloners::call([this](const QJsonObject& q) { return ask(q); }, name, a)) return *r;  // card 62E
        if (auto r = dnmcp::exporting::call([this](const QJsonObject& q) { return ask(q); }, name, a)) return *r;  // card 71A
        if (auto r = dnmcp::renderwindow::call([this](const QJsonObject& q) { return ask(q); }, name, a)) return *r;  // card THREE-RENDER
        if (auto r = dnmcp::adjust::call([this](const QJsonObject& q) { return ask(q); }, name, a)) return *r;  // card 71C
        if (auto r = dnmcp::assets::call([this](const QJsonObject& q) { return ask(q); }, name, a)) return *r;  // card 71E
        if (auto r = dnmcp::explore::call([this](const QJsonObject& q) { return ask(q); }, name, a)) return *r;  // card 72C
        if (auto r = dnmcp::cloth::call([this](const QJsonObject& q) { return ask(q); }, name, a)) return *r;  // card 63A
        if (auto r = dnmcp::music::call([this](const QJsonObject& q) { return ask(q); }, name, a)) return *r;  // card 64A
        if (name == u"design_loop") {  // batch 55: the variants are dry-run plans
            dnmcp::designloop::Host h;
            h.ask = [this](const QJsonObject& q) { return ask(q); };
            h.call = [this](const QString& t, const QJsonObject& x) { return call(t, x); };
            h.plan = [this](const QJsonArray& calls, bool dry, const QString& label,
                            const std::function<void(const std::vector<long long>&, int)>& before) {
                m_planBeforeEnd = [&before](const std::vector<std::vector<long long>>& made, int failedAt) {
                    std::vector<long long> all;
                    for (const auto& m : made) all.insert(all.end(), m.begin(), m.end());
                    before(all, failedAt);
                };
                m_planLabel = label;
                m_planFailedAt = -1, m_planFailWhy.clear(), m_planUndo.clear();
                const auto r = planCall(QStringLiteral("plan"), {{"calls", calls}, {"mode", dry ? "dry_run" : "run"}});
                m_planLabel.clear();
                m_planBeforeEnd = nullptr;
                dnmcp::designloop::PlanOutcome o;
                o.failedAt = m_planFailedAt, o.why = m_planFailWhy, o.text = r ? textOf(*r) : QString();
                if (o.failedAt < 0 && o.why.isEmpty()) o.why = o.text.section(QLatin1Char('\n'), 0, 0);
                return o;
            };
            return *dnmcp::designloop::call(h, name, a);
        }
        if (name == u"list_features") {  // batch 32B: the window recognises them (read only)
            if (!a.value(QStringLiteral("id")).isDouble()) return textResult(QStringLiteral("Give the solid's id (get_scene lists them)."), true);
            const QJsonObject r = ask({{"cmd", "features"}, {"id", a.value(QStringLiteral("id"))}});
            if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
            return textResult(rowsText(r, QStringLiteral("features")));
        }
        auto simple = [&](const QJsonObject& req, const QString& key = {}) {
            const QJsonObject r = ask(req);
            if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
            QJsonObject shown = r;
            shown.remove(QStringLiteral("ok"));
            return textResult(pretty(key.isEmpty() ? QJsonValue(shown) : r.value(key)));
        };
        if (name == u"get_state") {
            const QJsonObject r = ask({{"cmd", "state"}});
            if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
            const QJsonObject hello = ask({{"cmd", "hello"}});
            QJsonObject shown = r;
            shown.remove(QStringLiteral("ok"));
            shown.remove(QStringLiteral("window"));
            shown.remove(QStringLiteral("tab"));
            shown["permission"] = hello.value(QStringLiteral("permission"));
            // Card PROV: which Sophicfire this is (the bridge is the same program as the window it talks to).
            shown["app"] = QJsonObject{{"name", QString::fromUtf8(dn::provenance::appName())},
                                       {"version", QString::fromUtf8(dn::provenance::version())},
                                       {"build", QString::fromUtf8(dn::provenance::buildId())}};
            return textResult(pretty(shown));
        }
        // Rows one a line (batch 26A): objects, faces, edges.
        auto rows = [&](const QJsonObject& req, const QString& key) {
            const QJsonObject r = ask(req);
            if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
            return textResult(rowsText(r, key));
        };
        if (name == u"get_scene") {
            QJsonObject r = ask({{"cmd", "scene"}});
            if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
            // 2026-12-23: only a layer's objects, or those of a name (in a big model the alike ones are one row: fitText).
            if (const QString layer = a.value(QStringLiteral("layer")).toString().trimmed(), named = a.value(QStringLiteral("name")).toString().trimmed();
                !layer.isEmpty() || !named.isEmpty()) {
                QJsonArray kept;
                const QJsonArray every = r.value(QStringLiteral("objects")).toArray();
                for (const auto& v : every) {
                    const QJsonObject o = v.toObject();
                    if (!layer.isEmpty() && o.value(QStringLiteral("layer")).toString().compare(layer, Qt::CaseInsensitive) != 0
                        && o.value(QStringLiteral("layer_path")).toString().compare(layer, Qt::CaseInsensitive) != 0)
                        continue;
                    if (!named.isEmpty() && !o.value(QStringLiteral("name")).toString().contains(named, Qt::CaseInsensitive)) continue;
                    kept.append(o);
                }
                r["objects"] = kept;
                r["shown"] = QStringLiteral("%1 of the model's %2 objects").arg(kept.size()).arg(every.size());
            }
            QString text = rowsText(r, QStringLiteral("objects"));
            // Card 39I (docs/commands/callout.md): the user's callouts still open.
            const QJsonObject c = ask({{"cmd", "callouts"}, {"op", "list"}});
            if (const int open = c.value(QStringLiteral("open")).toInt(); open > 0)
                text += QStringLiteral("\n%1 open callout%2 (callouts op=list reads them; keep ones must not be touched).").arg(open).arg(open == 1 ? QString() : QStringLiteral("s"));
            text += dnmcp::logic::sceneAssumptions([this](const QJsonObject& q) { return ask(q); });  // card 39J1
            text += dnmcp::logic::sceneStructure([this](const QJsonObject& q) { return ask(q); });    // card 39L
            return textResult(text);
        }
        // Card 39I (docs/commands/callout.md): callouts.
        if (name == u"callouts") {
            QJsonObject req = a;
            req["cmd"] = QStringLiteral("callouts");
            QJsonObject r = ask(req);
            if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
            r.remove(QStringLiteral("ok"));
            return textResult(QString::fromUtf8(QJsonDocument(r).toJson(QJsonDocument::Compact)));
        }
        // Batch 28A (docs/commands/mcp_ai_followups.md): get_object takes id as well as ids; list_faces / list_edges take
        // ids of one as well as id.
        if (name == u"get_object") {
            QJsonArray ids = a.value(QStringLiteral("ids")).toArray();
            if (a.value(QStringLiteral("ids")).isDouble()) ids = {a.value(QStringLiteral("ids"))};
            if (a.contains(QStringLiteral("id"))) ids.prepend(a.value(QStringLiteral("id")));
            if (ids.isEmpty()) return textResult(QStringLiteral("Give id (one object) or ids (a list), from get_scene."), true);
            return rows({{"cmd", "object"}, {"ids", ids}}, QStringLiteral("objects"));
        }
        if (name == u"list_faces" || name == u"list_edges" || name == u"list_vertices") {  // list_vertices: batch 29C
            QJsonValue id = a.value(QStringLiteral("id"));
            if (id.isUndefined()) {
                const QJsonValue ids = a.value(QStringLiteral("ids"));
                const QJsonArray list = ids.isArray() ? ids.toArray() : QJsonArray{ids};
                if (list.size() > 1) return textResult(QStringLiteral("%1 lists one object at a time: give id (or ids with one id).").arg(name), true);
                if (!list.isEmpty() && !list.at(0).isUndefined()) id = list.at(0);
            }
            if (id.isUndefined()) return textResult(QStringLiteral("Give the object's id (get_scene lists them)."), true);
            const QString what = name == u"list_faces" ? QStringLiteral("faces") : name == u"list_edges" ? QStringLiteral("edges") : QStringLiteral("vertices");
            QJsonObject req{{"cmd", what}, {"id", id}, {"from", a.value(QStringLiteral("from")).toInt(0)}};
            // Batch 29C (docs/commands/mcp_ai_round3.md): a mesh's or SubD's parts filtered by a point or a direction.
            for (const char* k : {"near", "count", "normal", "angle", "where", "plane", "loop", "names"})  // where: 34C; plane, loop: 39H3; names: 60A
                if (a.contains(QLatin1String(k))) req[QLatin1String(k)] = a.value(QLatin1String(k));
            return rows(req, what);
        }
        if (name == u"get_history" && a.value(QStringLiteral("kind")).toString() == u"actions") {  // card 71D
            const QString format = a.value(QStringLiteral("format")).toString(QStringLiteral("lines"));
            const QJsonObject r = ask({{"cmd", "history"}, {"kind", "actions"}, {"lines", a.value(QStringLiteral("lines")).toInt(30)}, {"format", format}});
            if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
            if (format == u"macro" || format == u"python") return textResult(r.value(QStringLiteral("text")).toString());
            QStringList lines;
            for (const auto& v : r.value(QStringLiteral("lines")).toArray()) lines << v.toString();
            return textResult((lines.isEmpty() ? QStringLiteral("(no actions yet)") : lines.join(QLatin1Char('\n'))) +
                              QStringLiteral("\n\n(%1 actions in all; prompt: %2)").arg(r.value(QStringLiteral("total")).toInt()).arg(r.value(QStringLiteral("prompt")).toString()));
        }
        if (name == u"get_history" && a.value(QStringLiteral("kind")).toString() == u"revisions") {  // card 77K
            const QJsonObject r = ask({{"cmd", "history"}, {"kind", "revisions"}, {"lines", a.value(QStringLiteral("lines")).toInt(30)}});
            if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
            QStringList lines;
            for (const auto& v : r.value(QStringLiteral("lines")).toArray()) lines << v.toString();
            return textResult((lines.isEmpty() ? QStringLiteral("(no changes yet)") : lines.join(QLatin1Char('\n'))) +
                              QStringLiteral("\n\n(revision %1 now; [AI]: made by an AI client's request or a command it started; user: the rest)")
                                  .arg(r.value(QStringLiteral("revision")).toInteger()));
        }
        if (name == u"get_history") {
            const QJsonObject r = ask({{"cmd", "history"}, {"lines", a.value(QStringLiteral("lines")).toInt(30)}});
            if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
            QStringList lines;
            for (const auto& v : r.value(QStringLiteral("lines")).toArray()) lines << v.toString();
            return textResult(lines.join(QLatin1Char('\n')) + QStringLiteral("\n\nprompt: ") + r.value(QStringLiteral("prompt")).toString());
        }
        if (name == u"screenshot") {
            QJsonObject req{{"cmd", "screenshot"}};
            if (a.contains(QStringLiteral("view"))) req["view"] = a.value(QStringLiteral("view"));
            if (a.contains(QStringLiteral("display"))) req["display"] = a.value(QStringLiteral("display"));  // card 37E
            // 2026-12-24: a size asked (the viewport drawn again off the screen); max_width goes along for a headless
            // Sophicfire, whose viewport has no size of its own worth keeping.
            const bool sized = a.value(QStringLiteral("width")).toInt(0) > 0 || a.value(QStringLiteral("height")).toInt(0) > 0;
            for (const char* k : {"width", "height", "max_width"})
                if (a.contains(QLatin1String(k))) req[QLatin1String(k)] = a.value(QLatin1String(k));
            if (sized && !a.contains(QStringLiteral("view"))) req["view"] = QStringLiteral("Perspective");
            if (a.contains(QStringLiteral("from"))) {  // card 59G: from a side, framed
                QJsonObject cam = lookFrom(a.value(QStringLiteral("view")).toString(QStringLiteral("Perspective")), a.value(QStringLiteral("from")).toString());
                if (cam.contains(QStringLiteral("error"))) return textResult(cam.value(QStringLiteral("error")).toString(), true);
                const QJsonObject f = ask(cam);
                if (!f.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(f), true);
                if (!a.contains(QStringLiteral("view"))) req["view"] = QStringLiteral("Perspective");
            } else if (a.contains(QStringLiteral("fit"))) {  // card 37D: framed first (as set_camera fit=)
                const QJsonObject f = ask({{"cmd", "view"}, {"name", a.value(QStringLiteral("view")).toString(QStringLiteral("Perspective"))}, {"action", "camera"}, {"fit", a.value(QStringLiteral("fit"))}});
                if (!f.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(f), true);
                if (!a.contains(QStringLiteral("view"))) req["view"] = QStringLiteral("Perspective");
            }
            QString composed;
            if (a.contains(QStringLiteral("compose"))) {  // card 48D: framed on a root rectangle's eye first, then cut to the root rectangle
                const QJsonObject spec = a.value(QStringLiteral("compose")).toObject();
                const QJsonObject f = ask({{"cmd", "view"}, {"name", a.value(QStringLiteral("view")).toString(QStringLiteral("Perspective"))}, {"action", "camera"}, {"compose", spec}});
                if (!f.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(f), true);
                if (!a.contains(QStringLiteral("view"))) req["view"] = QStringLiteral("Perspective");
                const QJsonObject info = f.value(QStringLiteral("compose")).toObject();
                if (spec.value(QStringLiteral("crop")).toBool(true) && info.value(QStringLiteral("frame")).toArray().size() == 4) req["crop"] = info.value(QStringLiteral("frame"));
                composed = QStringLiteral("Composed: %1 (%2, %3 of the frame) at pixel %4, %5 of the view; ")
                               .arg(info.value(QStringLiteral("point")).toString())
                               .arg(info.value(QStringLiteral("u")).toDouble(), 0, 'f', 3)
                               .arg(info.value(QStringLiteral("v")).toDouble(), 0, 'f', 3)
                               .arg(info.value(QStringLiteral("landed")).toArray().at(0).toDouble(), 0, 'f', 1)
                               .arg(info.value(QStringLiteral("landed")).toArray().at(1).toDouble(), 0, 'f', 1) +
                           (req.contains(QStringLiteral("crop")) ? QStringLiteral("the picture cut to the root rectangle. ") : QStringLiteral("the whole view. "));
            }
            QJsonObject r = ask(req);
            if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
            // Card 59G: a view that shows nothing of the model (scoring 59E-2: the first screenshot after a mass was made
            // off the view, then set_camera, then a second screenshot) is framed and shot again, and the answer says so.
            const QString emptyNote = r.value(QStringLiteral("note")).toString();
            if (req.contains(QStringLiteral("view")) && !a.contains(QStringLiteral("fit")) && !a.contains(QStringLiteral("from")) && !a.contains(QStringLiteral("compose")) &&
                (emptyNote.contains(QStringLiteral("shows nothing of the model")) || emptyNote.contains(QStringLiteral("only a dot")))) {
                const QJsonObject f = ask({{"cmd", "view"}, {"name", req.value(QStringLiteral("view")).toString()}, {"action", "camera"}, {"fit", true}});
                if (f.value(QStringLiteral("ok")).toBool()) {
                    const QJsonObject again = ask(req);
                    if (again.value(QStringLiteral("ok")).toBool()) {
                        r = again;
                        composed += QStringLiteral("The view showed nothing of the model: framed it (fit=true) and shot again. ");
                    }
                }
            }
            return imageResult(r.value(QStringLiteral("png")).toString(), a.value(QStringLiteral("max_width")).toInt(sized ? 0 : 1400),
                               composed + r.value(QStringLiteral("note")).toString());
        }
        if (name == u"find_commands") {
            QJsonObject r = simple({{"cmd", "commands"}, {"query", a.value(QStringLiteral("query"))}, {"limit", a.value(QStringLiteral("limit")).toInt(20)}});
            // Batch 33A (docs/commands/ai_native_intents.md): an intent that does what the words say, named first.
            const std::string query = a.value(QStringLiteral("query")).toString().toStdString();
            const auto ops = dn::intentOpsForQuery(query);
            // Card N-G3: the placement ops too ("drop to the ground", "put on top of"), described as describe_tool does.
            const auto places = dn::intent::placeOpsForQuery(query);
            const QStringList freeformOps = dnmcp::freeform::opsForQuery(QString::fromStdString(query));  // batch 34B
            if ((!ops.empty() || !places.empty() || !freeformOps.isEmpty()) && !r.value(QStringLiteral("isError")).toBool()) {
                QStringList lines;
                // Batch 34B: the free-form ops ("loft a shell", "cut floors", "panelize") first: their words are specific.
                for (const QString& p : freeformOps)
                    for (const QJsonValue& v : dnmcp::freeform::opsDescribed())
                        if (v.toObject().value(QStringLiteral("op")).toString() == p) {
                            const QJsonObject d = v.toObject(), ex = d.value(QStringLiteral("example")).toObject();
                            lines << QStringLiteral("- intent op=%1: %2 E.g. %3").arg(p, d.value(QStringLiteral("what")).toString(),
                                                                                QString::fromUtf8(QJsonDocument(ex.value(QStringLiteral("arguments")).toObject()).toJson(QJsonDocument::Compact)));
                        }
                for (const dn::IntentOp* o : ops)
                    lines << QStringLiteral("- intent op=%1: %2 E.g. %3").arg(QString::fromLatin1(o->op), QString::fromUtf8(o->what), QString::fromUtf8(o->example));
                const QJsonArray described = dnmcp::intentOpsDescribed();
                for (const std::string& p : places)
                    for (const QJsonValue& v : described)
                        if (v.toObject().value(QStringLiteral("op")).toString() == QString::fromStdString(p)) {
                            const QJsonObject d = v.toObject(), ex = d.value(QStringLiteral("example")).toObject();
                            lines << QStringLiteral("- intent op=%1: %2 E.g. %3").arg(QString::fromStdString(p), d.value(QStringLiteral("what")).toString(),
                                                                                QString::fromUtf8(QJsonDocument(ex.value(QStringLiteral("arguments")).toObject()).toJson(QJsonDocument::Compact)));
                        }
                const QString head = QStringLiteral("The intent tool does this by index, without working out points (one undo step; "
                                                    "describe_tool intent shows its arguments):\n") + lines.join(QLatin1Char('\n')) +
                                     QStringLiteral("\n\nCommands:\n");
                QJsonArray content = r.value(QStringLiteral("content")).toArray();
                QJsonObject c0 = content.at(0).toObject();
                c0["text"] = head + c0.value(QStringLiteral("text")).toString();
                content.replace(0, c0);
                r["content"] = content;
            }
            // Card 39J2 (McpIntentSubD.cpp): cup / socket / opening words: the socket method first.
            if (const QString hint = dnmcp::subdSocketHintForQuery(a.value(QStringLiteral("query")).toString()); !hint.isEmpty() && !r.value(QStringLiteral("isError")).toBool()) {
                QJsonArray content = r.value(QStringLiteral("content")).toArray();
                QJsonObject c0 = content.at(0).toObject();
                c0["text"] = hint + c0.value(QStringLiteral("text")).toString();
                content.replace(0, c0);
                r["content"] = content;
            }
            // Card 45G: sun, wind, radiation, sight (and the Chinese sunlight code) are drawn by the diagram tool, and
            // batch 45's procedural architecture lives in nodes: the 45G scoring run found neither by find_commands.
            if (const QString hint = dnmcp::analysisAndArchitectureHint(a.value(QStringLiteral("query")).toString()); !hint.isEmpty() && !r.value(QStringLiteral("isError")).toBool()) {
                QJsonArray content = r.value(QStringLiteral("content")).toArray();
                QJsonObject c0 = content.at(0).toObject();
                c0["text"] = hint + c0.value(QStringLiteral("text")).toString();
                content.replace(0, c0);
                r["content"] = content;
            }
            // Card 50D (McpComponents.cpp): doors, windows, skylights and placing them: how to say it.
            if (const QString hint = dnmcp::components::hintForQuery(a.value(QStringLiteral("query")).toString()); !hint.isEmpty() && !r.value(QStringLiteral("isError")).toBool()) {
                QJsonArray content = r.value(QStringLiteral("content")).toArray();
                QJsonObject c0 = content.at(0).toObject();
                c0["text"] = hint + c0.value(QStringLiteral("text")).toString();
                content.replace(0, c0);
                r["content"] = content;
            }
            // Card 58H (batch46 line 259): modifiers (live, editable layers on an object) the words ask for.
            if (const auto kinds = dn::modifierKindsForQuery(query); !kinds.empty() && !r.value(QStringLiteral("isError")).toBool()) {
                QStringList lines;
                for (size_t i = 0; i < kinds.size() && i < 8; ++i)
                    lines << QStringLiteral("- %1: %2").arg(QString::fromUtf8(kinds[i]->name), QString::fromUtf8(kinds[i]->about));
                const QString head = QStringLiteral("Modifiers (a live layer on the object, changed or removed later; the modifiers tool: "
                                                    "op=add id=ID type=%1 params={...}, op=types lists every type's values):\n")
                                         .arg(QString::fromUtf8(kinds[0]->name)) +
                                     lines.join(QLatin1Char('\n')) + QStringLiteral("\n\n");
                QJsonArray content = r.value(QStringLiteral("content")).toArray();
                QJsonObject c0 = content.at(0).toObject();
                c0["text"] = head + c0.value(QStringLiteral("text")).toString();
                content.replace(0, c0);
                r["content"] = content;
            }
            // Card 37A (McpNodesBuild.cpp): node templates that fit the words, above everything else.
            if (const QString tpl = dnmcp::nodesbuild::templatesForQuery(a.value(QStringLiteral("query")).toString()); !tpl.isEmpty() && !r.value(QStringLiteral("isError")).toBool()) {
                QJsonArray content = r.value(QStringLiteral("content")).toArray();
                QJsonObject c0 = content.at(0).toObject();
                c0["text"] = tpl + c0.value(QStringLiteral("text")).toString();
                content.replace(0, c0);
                r["content"] = content;
            }
            // 2026-12-23: every hint put first ends with its own "Commands:" line, so an answer with two of them had the
            // line twice and the second hint read as part of the command list ("panelize the facade": the buildings'
            // hint, "Commands:", then the intent that does it). One stays: the one before the commands.
            if (!r.value(QStringLiteral("isError")).toBool()) {
                QJsonArray content = r.value(QStringLiteral("content")).toArray();
                QJsonObject c0 = content.at(0).toObject();
                const QString text = c0.value(QStringLiteral("text")).toString(), line = QStringLiteral("\nCommands:\n");
                const qsizetype last = text.lastIndexOf(line);
                if (last > 0 && text.left(last).contains(line)) {
                    c0["text"] = text.left(last).replace(line, QStringLiteral("\n")) + text.mid(last);
                    content.replace(0, c0);
                    r["content"] = content;
                }
            }
            return r;
        }
        if (name == u"get_guide") {
            // Static text built into DNURBS; still held to Allow AI Control (and the permission, read only) like every tool.
            const QJsonObject r = ask({{"cmd", "hello"}});
            if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
            const QString topic = a.value(QStringLiteral("topic")).toString().trimmed();
            if (topic.isEmpty()) return textResult(QString::fromStdString(dn::guideTopicList()));
            // 2026-12-23: the server's instructions in full, for a client that showed only their start.
            if (topic.compare(QStringLiteral("start"), Qt::CaseInsensitive) == 0 || topic.compare(QStringLiteral("instructions"), Qt::CaseInsensitive) == 0)
                return textResult(serverInstructions());
            if (const auto text = dn::guideText(topic.toStdString())) return textResult(QString::fromStdString(*text));  // 35L: also topic/section
            // Card 58G (item 29): "sketch" is the Sketch objects (SketchWall, SketchRoof, push / pull), whose method is in
            // architecture, not the p5-style sketches the word count found (creative); that topic is named too.
            if (topic.compare(QStringLiteral("sketch"), Qt::CaseInsensitive) == 0 || topic.compare(QStringLiteral("sketches"), Qt::CaseInsensitive) == 0)
                if (const auto text = dn::guideText("architecture"))
                    return textResult(QStringLiteral("(No topic '%1': Sketch objects (SketchWall, SketchRoof, SketchPushPull, SketchDoor ...: walls, roofs and "
                                                     "openings pushed and pulled) are in architecture, below; p5-style code sketches are get_guide "
                                                     "topic=creative. find_commands query=\"sketch wall\" finds the Sketch commands.)\n\n")
                                          .arg(topic) +
                                      QString::fromStdString(*text));
            // Card 59G: a word that is no topic ("pixel"): the topic whose name, title and summary say it most is given
            // (scoring 59E-2 spent a call on the topic list); several equally: the list.
            {
                const QString word = topic.toLower();
                const dn::GuideTopic* best = nullptr;
                int bestHits = 0, ties = 0;
                for (const dn::GuideTopic& t : dn::modelingGuide().topics) {
                    if (dn::paused::guideTopicDomain(t.name)) continue;  // card PAUSEAI
                    const QString hay = QString::fromStdString(t.name + " " + t.title + " " + t.summary).toLower();
                    const QString all = hay + QLatin1Char(' ') + QString::fromStdString(dn::guideTopicText(t)).toLower();
                    const int hits = (hay.contains(word) ? 100 : 0) + int(all.count(word));
                    if (hits > bestHits) best = &t, bestHits = hits, ties = 0;
                    else if (hits == bestHits && hits > 0) ++ties;
                }
                if (best && ties == 0)
                    return textResult(QStringLiteral("(No topic '%1': the topic that says most about it is %2.)\n\n").arg(topic, QString::fromStdString(best->name)) +
                                      QString::fromStdString(dn::guideTopicText(*best)));
            }
            return textResult(QStringLiteral("No topic '%1'. ").arg(topic) + QString::fromStdString(dn::guideTopicList()), true);
        }
        // Batch 30A (docs/commands/ai_native_schema.md): a tool's own description. Answered here, without the window (as
        // tools/list is): it tells nothing about the model.
        if (name == u"describe_tool") {
            const QString n = a.value(QStringLiteral("name")).toString().trimmed();
            if (n.isEmpty()) {
                QStringList lines{QStringLiteral("The tools, each with an example call (describe_tool NAME tells its arguments):")};
                for (const auto& v : allTools()) {
                    const QString t = v.toObject().value(QStringLiteral("name")).toString();
                    const ToolExample* e = toolExample(t);
                    QString ex = e ? QString::fromUtf8(e->arguments) : QStringLiteral("{}");
                    lines << QStringLiteral("- %1 %2").arg(t, ex);
                }
                return textResult(lines.join(QLatin1Char('\n')));
            }
            if (const QString arg = a.value(QStringLiteral("arg")).toString().trimmed(); !arg.isEmpty()) {
                // 2026-12-23: one argument in full (tools/list shortens the long ones and points here).
                const auto d = describeTool(n);
                if (!d) return textResult(QStringLiteral("No tool named %1. describe_tool with no name lists them.").arg(n), true);
                QStringList names;
                for (const auto& v : d->value(QStringLiteral("arguments")).toArray()) {
                    const QJsonObject one = v.toObject();
                    names << one.value(QStringLiteral("name")).toString();
                    if (names.last().compare(arg, Qt::CaseInsensitive) != 0) continue;
                    QJsonObject out{{"tool", d->value(QStringLiteral("tool"))}, {"argument", one}};
                    for (const auto& t : allTools())  // its shape too (an object's fields, a list's items)
                        if (t.toObject().value(QStringLiteral("name")) == d->value(QStringLiteral("tool"))) {
                            QJsonObject shape = t.toObject().value(QStringLiteral("inputSchema")).toObject().value(QStringLiteral("properties"))
                                                    .toObject().value(names.last()).toObject();
                            shape.remove(QStringLiteral("description"));
                            if (shape.contains(QStringLiteral("properties")) || shape.contains(QStringLiteral("items")) || shape.contains(QStringLiteral("anyOf")))
                                out["shape"] = shape;
                        }
                    return textResult(pretty(out));
                }
                return textResult(QStringLiteral("%1 has no argument \"%2\". Its arguments: %3.").arg(n, arg, names.join(QStringLiteral(", "))), true);
            }
            if (const QString op = a.value(QStringLiteral("op")).toString().trimmed(); !op.isEmpty() && n.compare(QStringLiteral("nodes"), Qt::CaseInsensitive) == 0) {
                // Card NODEAI: one of the nodes tool's ops.
                QString why;
                for (const auto& v : allTools())
                    if (v.toObject().value(QStringLiteral("name")).toString() == u"nodes")
                        if (const auto d = dnmcp::nodesops::describeNodesOp(v.toObject(), op, &why)) return textResult(pretty(*d));
                return textResult(why, true);
            }
            // 2026-12-25: one op of a tool listed with brief arguments (check: one check, by its name as op=): the
            // arguments that op takes, in full, with those that are for no one op.
            if (const auto d = describeTool(n); d && briefArgTools().contains(d->value(QStringLiteral("tool")).toString())) {
                if (const QString op = a.value(QStringLiteral("op")).toString().trimmed(); !op.isEmpty()) {
                    const QString tool = d->value(QStringLiteral("tool")).toString();
                    QJsonObject props;
                    for (const auto& v : allTools())
                        if (v.toObject().value(QStringLiteral("name")).toString() == tool)
                            props = v.toObject().value(QStringLiteral("inputSchema")).toObject().value(QStringLiteral("properties")).toObject();
                    const QStringList ops = opWordsOf(props);
                    if (!ops.contains(op, Qt::CaseInsensitive))
                        return textResult(QStringLiteral("%1 has no %2 \"%3\". It has: %4.").arg(tool, tool == u"check" ? QStringLiteral("check") : QStringLiteral("op"), op,
                                                                                               ops.join(QStringLiteral(", "))), true);
                    QJsonArray own, general;
                    for (const auto& v : d->value(QStringLiteral("arguments")).toArray()) {
                        const QJsonObject one = v.toObject();
                        const QString arg = one.value(QStringLiteral("name")).toString(), text = one.value(QStringLiteral("description")).toString();
                        if (!argIsFor(tool, arg, text, op, props)) continue;
                        bool every = true;
                        for (const QString& other : ops) every = every && argIsFor(tool, arg, text, other, props);
                        (every ? general : own).append(one);
                    }
                    const bool isCheck = tool == u"check";
                    QJsonObject out{{"tool", tool}, {isCheck ? "check" : "op", op}};
                    if (const QString what = opTextOf(d->value(QStringLiteral("what")).toString(), op, !isCheck, 1600); !what.isEmpty()) out["what"] = what;
                    out["arguments"] = own;
                    out[isCheck ? "arguments_for_every_check" : "arguments_for_every_op"] = general;
                    out["more"] = QStringLiteral("The tool's whole text (what it answers, examples): describe_tool name=%1. One argument's shape: describe_tool name=%1 arg=NAME.").arg(tool);
                    return textResult(pretty(out));
                }
            }
            if (const QString op = a.value(QStringLiteral("op")).toString().trimmed(); !op.isEmpty()) {  // card 37E: one intent op
                QJsonObject one;
                if (const QString why = dnmcp::logic::intentOpDescription(n, describeTool(n).value_or(QJsonObject{}), op, one); !why.isEmpty()) return textResult(why, true);
                return textResult(pretty(one));
            }
            if (const auto d = describeTool(n)) {
                // 2026-12-23: intent in full is 141 KB (65 ops, 206 arguments described twice over). Its ops, one a
                // line, come first; one op in full is op=NAME, everything at once full=true.
                if (d->contains(QStringLiteral("ops")) && !a.value(QStringLiteral("full")).toBool()) {
                    const QJsonArray ops = d->value(QStringLiteral("ops")).toArray();
                    QStringList lines{QStringLiteral("intent: says what you want done by ids, faces, edges, features and names; one undo step; dry_run=true tries it on a "
                                                     "copy. Its %1 ops, each with what it does and [its arguments]. One op in full (its arguments described, what "
                                                     "it needs, an example that runs): describe_tool name=intent op=NAME. Everything at once (about 140 KB): "
                                                     "describe_tool name=intent full=true.")
                                          .arg(ops.size()),
                                      QString()};
                    for (const auto& v : ops) {
                        const QJsonObject o = v.toObject();
                        QStringList names;
                        for (const auto& x : o.value(QStringLiteral("arguments")).toArray()) names << x.toString();
                        lines << QStringLiteral("- %1: %2 [%3]").arg(o.value(QStringLiteral("op")).toString(),
                                                                    cutAtSentence(o.value(QStringLiteral("what")).toString(), 220), names.join(QStringLiteral(", ")));
                    }
                    return textResult(lines.join(QLatin1Char('\n')));
                }
                return textResult(pretty(*d));
            }
            return textResult(QStringLiteral("No tool named %1. describe_tool with no name lists them; describe_command describes a Sophicfire command.").arg(n), true);
        }
        if (name == u"describe_command") {
            const QString n = a.value(QStringLiteral("name")).toString().trimmed();
            const QJsonObject r = ask({{"cmd", "describe"}, {"name", n}});
            if (!r.value(QStringLiteral("ok")).toBool()) {
                // No command by that name: an MCP tool's (push_face, select_parts ...) is described instead.
                if (const auto d = describeTool(n); d && r.value(QStringLiteral("no_such_command")).toBool())
                    return textResult(QStringLiteral("%1 is an MCP tool, not a Sophicfire command:\n").arg(n) + pretty(*d));
                return textResult(errorOf(r), true);
            }
            QString text;
            if (r.value(QStringLiteral("structure")).isString())
                text = QStringLiteral("Structure (exported from the command when Sophicfire was built; steps in order):\n") +
                       r.value(QStringLiteral("structure")).toString();
            if (r.value(QStringLiteral("guide")).isString())
                text += (text.isEmpty() ? QString() : QStringLiteral("\n\n")) +
                        QStringLiteral("Guide (hand-written: an example that runs, what it makes, tips):\n") + r.value(QStringLiteral("guide")).toString();
            else if (r.contains(QStringLiteral("message")))
                text += (text.isEmpty() ? QString() : QStringLiteral("\n\n")) + r.value(QStringLiteral("message")).toString();
            if (r.value(QStringLiteral("note")).isString()) text = r.value(QStringLiteral("note")).toString() + QStringLiteral("\n\n") + text;  // batch 32A
            return textResult(text);
        }
        if (name == u"get_markup") {
            const QJsonObject r = ask({{"cmd", "markup"}});
            if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
            if (!r.contains(QStringLiteral("png"))) return textResult(r.value(QStringLiteral("notes")).toString());
            return imageResult(r.value(QStringLiteral("png")).toString(), 1400, r.value(QStringLiteral("notes")).toString());
        }
        if (name == u"get_camera") return simple({{"cmd", "view"}, {"name", a.value(QStringLiteral("view"))}, {"action", "camera"}});
        if (name == u"get_render_request") {
            const QJsonObject r = ask({{"cmd", "render_request"}});
            if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
            const QString text = QStringLiteral("AI Render request from Sophicfire (template: %1)\n\nPrompt (English, for the picture model):\n%2\n\n"
                                                "Prompt (Chinese, the user's words):\n%3\n\nPictures below: the view%4. Keep the shapes and the camera.")
                                     .arg(r.value(QStringLiteral("template")).toString(), r.value(QStringLiteral("prompt_en")).toString(),
                                          r.value(QStringLiteral("prompt_zh")).toString(),
                                          QString(r.contains(QStringLiteral("lines_png")) ? QStringLiteral(", then its line drawing") : QString()) +
                                              (r.contains(QStringLiteral("depth_png")) ? QStringLiteral(", then its depth picture (near white)") : QString()));
            QJsonObject out = imageResult(r.value(QStringLiteral("png")).toString(), 0, text);
            QJsonArray content = out.value(QStringLiteral("content")).toArray();
            for (const char* k : {"lines_png", "depth_png"})
                if (r.contains(QLatin1String(k))) {
                    const QJsonArray more = imageResult(r.value(QLatin1String(k)).toString(), 0).value(QStringLiteral("content")).toArray();
                    for (const auto& c : more) content.append(c);
                }
            out["content"] = content;
            return out;
        }
        if (name == u"run_command" || name == u"undo" || name == u"redo") {
            const QString text = name == u"undo" ? QStringLiteral("Undo") : name == u"redo" ? QStringLiteral("Redo") : a.value(QStringLiteral("command")).toString();
            if (text.trimmed().isEmpty()) return textResult(QStringLiteral("No command given."), true);
            if (const QString why = numberAtIdlePrompt(text); !why.isEmpty()) return textResult(why, true);
            // Card 39J3: "Enter" alone (after a Polyline that closed itself ...) is the key, not a command named Enter.
            if (dnmcp::logic::enterWord(text)) return call(QStringLiteral("send_input"), {{"key", "Enter"}});
            const Before b = before();
            const QJsonObject r = ask({{"cmd", "run"}, {"text", text}});
            if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
            // Batch 31C: a file command the user is asked to allow in DNURBS: said at once, not waited for.
            if (r.contains(QStringLiteral("waiting_for_user"))) return textResult(r.value(QStringLiteral("waiting_for_user")).toString());
            return outcome(b);
        }
        if (name == u"send_input") {
            // Card 39J3: text "Enter" is the key (typed, at the Command prompt it ran the command it spelt the start of).
            if (dnmcp::logic::enterWord(a.value(QStringLiteral("text")).toString()) && !a.contains(QStringLiteral("key")))
                return call(QStringLiteral("send_input"), {{"key", "Enter"}});
            const Before b = before();
            QJsonObject r;
            QString said;  // batch 28A: what the window said before the outcome (the view turned, a note)
            if (a.contains(QStringLiteral("click"))) {
                // Batch 28A: "turn": a point the view does not show has the view turned to it first.
                r = ask({{"cmd", "view"}, {"name", a.value(QStringLiteral("view")).toString(QStringLiteral("Perspective"))}, {"action", "click"},
                         {"at", asPoint(a.value(QStringLiteral("click")))}, {"turn", true}});
                said = r.value(QStringLiteral("turned")).toString();
            } else if (a.contains(QStringLiteral("object"))) {  // batch 28A: a whole object by id
                QJsonObject req = a.value(QStringLiteral("object")).toObject();
                if (a.value(QStringLiteral("object")).isDouble()) req = {{"id", a.value(QStringLiteral("object"))}};
                req["cmd"] = "give_object";
                r = ask(req);
                if (r.contains(QStringLiteral("selected")))
                    said = QStringLiteral("Object %1 selected for the command (send_input key=Enter when all are given).").arg(r.value(QStringLiteral("selected")).toInteger());
                else if (r.contains(QStringLiteral("at")))
                    said = QStringLiteral("Object given to the command at %1.").arg(compactRow(QJsonObject{{"v", r.value(QStringLiteral("at"))}}).mid(5).chopped(1));
                if (r.contains(QStringLiteral("note"))) said += QLatin1Char(' ') + r.value(QStringLiteral("note")).toString();
            } else if (a.contains(QStringLiteral("feature"))) {  // batch 32B: a feature's faces or edges (list_features)
                QJsonObject req = a.value(QStringLiteral("feature")).toObject();
                req["cmd"] = "part";
                if (!req.contains(QStringLiteral("feature"))) req["feature"] = QJsonValue();  // said wrong below, not taken as part=
                r = ask(req);
                said = r.value(QStringLiteral("given")).toString();
            } else if (a.contains(QStringLiteral("objects"))) {  // batch 32D: several objects by id, in order
                const QJsonArray ids = a.value(QStringLiteral("objects")).toArray();
                if (ids.isEmpty()) return textResult(QStringLiteral("objects is a list of ids: [3, 4, 5] (get_scene lists them)."), true);
                QStringList given;
                for (const auto& v : ids) {
                    r = ask({{"cmd", "give_object"}, {"id", v}});
                    if (!r.value(QStringLiteral("ok")).toBool()) {
                        const QString e = errorOf(r);
                        r = QJsonObject{{"ok", false}, {"error", QStringLiteral("object %1: %2 (given before it: %3)")
                                                                  .arg(QString::number(v.toInteger()), e,
                                                                       given.isEmpty() ? QStringLiteral("none") : given.join(QStringLiteral(", ")))}};
                        break;
                    }
                    given << QString::number(v.toInteger());
                }
                if (r.value(QStringLiteral("ok")).toBool())
                    said = QStringLiteral("Objects %1 given to the command (send_input key=Enter when all are given).").arg(given.join(QStringLiteral(", ")));
            } else if (a.contains(QStringLiteral("part"))) {  // batch 27A: a face or an edge by index
                QJsonObject req = a.value(QStringLiteral("part")).toObject();
                req["cmd"] = "part";
                r = ask(req);
                if (r.contains(QStringLiteral("picked"))) said = r.value(QStringLiteral("picked")).toString();  // batch 29C: a SubD part collected
                else if (r.contains(QStringLiteral("part"))) said = QStringLiteral("Given %1.").arg(r.value(QStringLiteral("part")).toString());  // card 60A
            } else if (a.contains(QStringLiteral("text"))) {
                if (const QString why = numberAtIdlePrompt(a.value(QStringLiteral("text")).toString()); !why.isEmpty()) return textResult(why, true);
                r = ask({{"cmd", "type"}, {"text", a.value(QStringLiteral("text"))}});
                if (r.value(QStringLiteral("ok")).toBool() && !r.contains(QStringLiteral("waiting_for_user")) && a.value(QStringLiteral("enter")).toBool(true))
                    r = ask({{"cmd", "key"}, {"key", "Enter"}});
            } else if (a.contains(QStringLiteral("key"))) {
                r = ask({{"cmd", "key"}, {"key", a.value(QStringLiteral("key"))}});
            } else {
                return textResult(QStringLiteral("Give text, key, click, part, feature, object or objects."), true);
            }
            if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
            if (r.contains(QStringLiteral("waiting_for_user"))) return textResult(r.value(QStringLiteral("waiting_for_user")).toString());  // batch 31C
            // Roadmap 15, item 2: Escape while a command computes asked it to stop (it has not stopped yet).
            if (r.contains(QStringLiteral("stopping"))) return textResult(r.value(QStringLiteral("stopping")).toString());
            // Batch 28A: Enter with nothing waiting did nothing (it does not repeat the last command through MCP).
            if (r.contains(QStringLiteral("nothing"))) return textResult(r.value(QStringLiteral("nothing")).toString());
            if (said.isEmpty()) return outcome(b);
            QJsonObject out = outcome(b);
            const QString rest = out.value(QStringLiteral("content")).toArray().at(0).toObject().value(QStringLiteral("text")).toString();
            // After the "error:" line when there is one (answers start with it), else first.
            const qsizetype nl = rest.indexOf(QLatin1Char('\n'));
            if (rest.startsWith(QStringLiteral("error:")) && nl > 0) return textResult(rest.left(nl) + QLatin1Char('\n') + said + rest.mid(nl));
            return textResult(said + QLatin1Char('\n') + rest);
        }
        if (name == u"select") {
            QJsonObject req{{"cmd", "select"}, {"ids", a.value(QStringLiteral("ids"))}, {"mode", a.value(QStringLiteral("mode")).toString(QStringLiteral("set"))}};
            // Card 58G (item 25): ids="none" (the surfaces topic's own example) is mode none: nothing selected.
            if (a.value(QStringLiteral("ids")).toString().trimmed().compare(QStringLiteral("none"), Qt::CaseInsensitive) == 0) {
                req["ids"] = QJsonArray();
                req["mode"] = QStringLiteral("none");
            }
            for (const char* k : {"name", "tag", "tags"})  // batch 32C: by name and tag
                if (a.contains(QLatin1String(k))) req[QLatin1String(k)] = a.value(QLatin1String(k));
            return simple(req);
        }
        // Batch 32C (docs/commands/ai_native_features.md): names, tags, relations, history values.
        if (name == u"find_objects") {
            QJsonObject req = a;
            req["cmd"] = QStringLiteral("find_objects");
            return rows(req, QStringLiteral("objects"));
        }
        if (name == u"relations" && a.value(QStringLiteral("kind")).toString() == u"spaces") {  // card 72F
            QJsonObject req = a;
            req["cmd"] = QStringLiteral("spaces");
            const QJsonObject r = ask(req);
            if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
            QJsonObject rest = r;
            rest.remove(QStringLiteral("ok"));
            const QString summary = rest.take(QStringLiteral("text")).toString();
            return textResult(summary + QStringLiteral("\n") + QString::fromUtf8(QJsonDocument(rest).toJson(QJsonDocument::Compact)));
        }
        if (name == u"relations") {
            if (auto r = dnmcp::logic::structureTool([this](const QJsonObject& q) { return ask(q); }, name, a)) return *r;  // card 39L: declared=true
            if (a.contains(QStringLiteral("tracery")) && a.value(QStringLiteral("tracery")) != QJsonValue(false)) {  // card 47F
                QJsonObject req{{"cmd", "tracery_relations"}};
                if (a.value(QStringLiteral("tracery")).isString()) req["name"] = a.value(QStringLiteral("tracery"));
                if (a.contains(QStringLiteral("id"))) req["id"] = a.value(QStringLiteral("id"));
                else if (!a.value(QStringLiteral("ids")).toArray().isEmpty()) req["id"] = a.value(QStringLiteral("ids")).toArray().at(0);
                if (a.contains(QStringLiteral("tol"))) req["tol"] = a.value(QStringLiteral("tol"));
                const QJsonObject r = ask(req);
                if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
                QJsonObject rest = r;
                rest.remove(QStringLiteral("ok"));
                const QString summary = rest.take(QStringLiteral("summary")).toString();
                return textResult(QStringLiteral("%1 (%2): %3\n%4")
                                      .arg(r.value(QStringLiteral("name")).toString(), r.value(QStringLiteral("holds")).toBool() ? QStringLiteral("holds")
                                                                                                                               : QStringLiteral("does NOT hold"),
                                           summary, QString::fromUtf8(QJsonDocument(rest).toJson(QJsonDocument::Compact))));
            }
            QJsonArray ids = a.value(QStringLiteral("ids")).toArray();
            if (a.contains(QStringLiteral("id"))) ids.prepend(a.value(QStringLiteral("id")));
            if (ids.isEmpty()) return textResult(QStringLiteral("relations: give ids, two or more parts (or one: it and the parts near it)."), true);
            QJsonObject req{{"cmd", "relations"}, {"ids", ids}};
            if (a.contains(QStringLiteral("tol"))) req["tol"] = a.value(QStringLiteral("tol"));
            const QJsonObject r = ask(req);
            if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
            return textResult(relationsText(r));
        }
        if (name == u"name_object") {
            QJsonObject req = a;
            req["cmd"] = QStringLiteral("name_object");
            return simple(req);
        }
        if (name == u"set_history_value") {
            QJsonObject req = a;
            req["cmd"] = QStringLiteral("history_value");
            return simple(req);
        }
        // Batch 27A (docs/commands/mcp_ai_modeling.md): faces and edges by index.
        if (name == u"select_parts" && a.contains(QStringLiteral("callout"))) {  // card 39I: a callout's scope
            const QJsonObject r = ask({{"cmd", "callouts"}, {"op", "select"}, {"number", a.value(QStringLiteral("callout"))}});
            if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
            QJsonObject o = r;
            o.remove(QStringLiteral("ok"));
            return textResult(QStringLiteral("Callout %1's scope picked: ").arg(a.value(QStringLiteral("callout")).toInt()) +
                              QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)));
        }
        if (name == u"select_parts") {
            QJsonObject req{{"cmd", "parts"}, {"id", a.value(QStringLiteral("id"))}, {"mode", a.value(QStringLiteral("mode")).toString(QStringLiteral("set"))}};
            for (const char* k : {"where", "kind", "group", "mirror", "plane", "loop"})  // card 34C; plane, loop: card 39H3
                if (a.contains(QLatin1String(k))) req[QLatin1String(k)] = a.value(QLatin1String(k));
            for (const char* k : {"faces", "edges", "vertices"})  // vertices: batch 29C (a mesh's or SubD's)
                if (a.contains(QLatin1String(k))) req[QLatin1String(k)] = a.value(QLatin1String(k));
            const Before b = before();
            const QJsonObject r = ask(req);
            if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
            QString key = QStringLiteral("edges");
            for (const QString& k : {QStringLiteral("faces"), QStringLiteral("vertices")})
                if (r.contains(k)) key = k;
            const QJsonArray picked = r.value(key).toArray();
            QStringList each;
            for (const auto& v : picked) {
                const QJsonObject p = v.toObject();
                QString one = QStringLiteral("%1:%2").arg(p.value(QStringLiteral("id")).toInteger()).arg(p.value(QStringLiteral("index")).toInt());
                if (p.contains(QStringLiteral("name"))) one += QStringLiteral(" '%1'").arg(p.value(QStringLiteral("name")).toString());  // card 60A
                each << one;
            }
            // Batch 29C: a mesh's parts go to the waiting command; what it did then follows.
            if (r.value(QStringLiteral("given")).toBool()) {
                const QJsonObject after = outcome(b);
                const QString rest = after.value(QStringLiteral("content")).toArray().at(0).toObject().value(QStringLiteral("text")).toString();
                return textResult(QStringLiteral("Given %1 (object:index): %2\n%3\n\n%4")
                                      .arg(key, each.join(QStringLiteral(", ")), r.value(QStringLiteral("note")).toString(), rest));
            }
            return textResult(QStringLiteral("Picked %1 (object:index 'name'): %2\n%3%4")
                                  .arg(key, each.isEmpty() ? QStringLiteral("none") : each.join(QStringLiteral(", ")),
                                       r.contains(QStringLiteral("named")) ? r.value(QStringLiteral("named")).toString() + QStringLiteral(".\n") : QString(),
                                       r.value(QStringLiteral("note")).toString()));
        }
        if (name == u"push_face") {
            const Before b = before();
            // Batch 32D: targets=[{id, faces, distance?}, ...] pushes several solids, one after another.
            if (a.contains(QStringLiteral("targets"))) {
                if (a.contains(QStringLiteral("id")) || a.contains(QStringLiteral("faces")))
                    return textResult(QStringLiteral("Give targets, or id and faces, not both."), true);
                const QJsonArray targets = a.value(QStringLiteral("targets")).toArray();
                if (targets.isEmpty()) return textResult(QStringLiteral("targets is a list of {id, faces, distance (optional)}."), true);
                QStringList lines;
                int pushed = 0;
                for (const auto& tv : targets) {
                    const QJsonObject t = tv.toObject();
                    const QJsonValue d = t.contains(QStringLiteral("distance")) ? t.value(QStringLiteral("distance")) : a.value(QStringLiteral("distance"));
                    const QJsonObject r = ask({{"cmd", "push_face"}, {"id", t.value(QStringLiteral("id"))}, {"faces", t.value(QStringLiteral("faces"))},
                                               {"distance", d}, {"boolean", a.value(QStringLiteral("boolean")).toString(QStringLiteral("auto"))}});
                    const QString idText = QString::number(t.value(QStringLiteral("id")).toInteger());
                    if (!r.value(QStringLiteral("ok")).toBool()) {
                        lines << QStringLiteral("error: solid %1: %2 (%3 of %4 pushed before it; the rest not tried)")
                                     .arg(idText, errorOf(r)).arg(pushed).arg(targets.size());
                        break;
                    }
                    ++pushed;
                    lines << QStringLiteral("solid %1: how %2, size %3, faces %4")
                                 .arg(idText, r.value(QStringLiteral("how")).toString(),
                                      compactRow(QJsonObject{{"v", r.value(QStringLiteral("size"))}}).mid(5).chopped(1),
                                      compactRow(QJsonObject{{"v", r.value(QStringLiteral("faces"))}}).mid(5).chopped(1));
                }
                const QJsonObject after = outcome(b);
                const QString rest = after.value(QStringLiteral("content")).toArray().at(0).toObject().value(QStringLiteral("text")).toString();
                return textResult(lines.join(QLatin1Char('\n')) + QStringLiteral("\n\n") + rest, pushed < targets.size());
            }
            if (!a.contains(QStringLiteral("id")) || !a.contains(QStringLiteral("faces")))
                return textResult(QStringLiteral("Give id and faces (or targets=[{id, faces}, ...] for several solids)."), true);
            QJsonObject req{{"cmd", "push_face"}, {"id", a.value(QStringLiteral("id"))}, {"faces", a.value(QStringLiteral("faces"))},
                            {"distance", a.value(QStringLiteral("distance"))}, {"boolean", a.value(QStringLiteral("boolean")).toString(QStringLiteral("auto"))}};
            const QJsonObject r = ask(req);
            if (!r.value(QStringLiteral("ok")).toBool()) return textResult(errorOf(r), true);
            QStringList lines;
            for (const char* k : {"how", "joined", "carved", "min", "max", "size", "faces", "named"})  // named: card 60A
                if (r.contains(QLatin1String(k))) lines << QLatin1String(k) + QStringLiteral(": ") + compactRow(QJsonObject{{"v", r.value(QLatin1String(k))}}).mid(5).chopped(1);
            const QJsonObject after = outcome(b);
            const QString rest = after.value(QStringLiteral("content")).toArray().at(0).toObject().value(QStringLiteral("text")).toString();
            return textResult(lines.join(QLatin1Char('\n')) + QStringLiteral("\n") + r.value(QStringLiteral("note")).toString() + QStringLiteral("\n\n") + rest);
        }
        if (name == u"set_camera") {
            const QString view = a.value(QStringLiteral("view")).toString(QStringLiteral("Perspective"));
            if (a.contains(QStringLiteral("named_view")))
                return simple({{"cmd", "namedview"}, {"name", a.value(QStringLiteral("named_view"))}, {"viewport", view}});
            QJsonObject req{{"cmd", "view"}, {"name", view}, {"action", "camera"}};
            if (a.contains(QStringLiteral("from"))) {  // card 59G: from a side, framed
                req = lookFrom(view, a.value(QStringLiteral("from")).toString());
                if (req.contains(QStringLiteral("error"))) return textResult(req.value(QStringLiteral("error")).toString(), true);
                if (a.contains(QStringLiteral("lens"))) req["lens"] = a.value(QStringLiteral("lens"));
                return simple(req);
            }
            for (const char* k : {"eye", "target", "lens", "fit", "compose"})  // fit: card 37D; compose: card 48D
                if (a.contains(QLatin1String(k))) req[QLatin1String(k)] = a.value(QLatin1String(k));
            return simple(req);
        }
        return textResult(QStringLiteral("Unknown tool %1.").arg(name), true);
    }
};

}  // namespace

std::function<QJsonObject(const QString&, const QJsonObject&)> mcpToolsInProcess(std::function<QJsonObject(const QJsonObject&)> ask)
{
    auto bridge = std::make_shared<Bridge>(QString());
    bridge->setDirect(std::move(ask));
    return [bridge](const QString& name, const QJsonObject& args) { return bridge->callTool(name, args); };
}

namespace {
// Card 60D (docs/commands/batch60_ai_reliability.md): `--mcp --headless` starts a Sophicfire of its own with no window
// (`--headless`, the same program, its window never shown) on a socket of its own, and bridges to it as to a window.
struct HeadlessChild {
    QProcess proc;
    QString socket;
    bool own = false;  // the socket path was made here (removed at the end)
    QString checkpointInfo;  // 2026-12-25: where it says which copy of the model it keeps (MainWindow::headlessCheckpoint)
};

// 2026-12-25: what a headless Sophicfire that ended unasked kept of its model: {} when nothing (or nothing readable).
// "file" the copy (or, with "saved_file", the model's own saved file), "original" the model's own file, "revision",
// "objects", "at" (ms since the epoch).
QJsonObject keptCopy(const QString& infoPath)
{
    if (infoPath.isEmpty()) return {};
    QFile f(infoPath);
    if (!f.open(QIODevice::ReadOnly)) return {};
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    return QFileInfo::exists(o.value(QStringLiteral("file")).toString()) ? o : QJsonObject();
}

// One request on its own connection (the quit at the end); {} when nothing answers.
QJsonObject askOnce(const QString& path, const QJsonObject& req, int ms)
{
    QLocalSocket s;
    s.connectToServer(path);
    if (!s.waitForConnected(1000)) return {};
    s.write(QJsonDocument(req).toJson(QJsonDocument::Compact) + '\n');
    s.flush();
    QByteArray got;
    QElapsedTimer t;
    t.start();
    while (!got.contains('\n') && t.elapsed() < ms && s.waitForReadyRead(int(std::max<qint64>(1, ms - t.elapsed())))) got += s.readAll();
    return QJsonDocument::fromJson(got.left(got.indexOf('\n'))).object();
}

// `kept` (keptCopy): the model the one before this kept is opened in it, in place of the --open file.
bool startHeadless(HeadlessChild& c, int argc, char** argv, const char* socketPath, const QJsonObject& kept = {})
{
    QStringList args{QStringLiteral("--headless")};
    for (int i = 1; i < argc; ++i) {  // the options meant for the headless Sophicfire go on to it
        const QByteArray a = argv[i];
        if ((a == "--open" || a == "--files" || a == "--read-files" || a == "--recovery-dir" || a == "--language" || a == "--registry") && i + 1 < argc) {
            const QString value = QString::fromUtf8(argv[++i]);
            if (a == "--open" && !kept.isEmpty()) continue;
            args << QString::fromUtf8(a) << value;
        }
    }
    if (!kept.isEmpty()) {
        const QString file = kept.value(QStringLiteral("file")).toString(), original = kept.value(QStringLiteral("original")).toString();
        if (kept.value(QStringLiteral("saved_file")).toBool()) args << QStringLiteral("--open") << file;
        else {
            args << QStringLiteral("--recover") << file;
            if (!original.isEmpty()) args << QStringLiteral("--recover-as") << original;
        }
    }
    c.checkpointInfo.clear();
    c.socket = socketPath && *socketPath ? dn::controlChannelName(QString::fromUtf8(socketPath)) : QString();
    if (c.socket.isEmpty()) {  // a short one of its own (a socket path is at most 104 bytes)
        c.socket = dn::ownControlChannel(QStringLiteral("sophicfire-headless-%1").arg(QCoreApplication::applicationPid()));
        c.own = true;
    }
    args << QStringLiteral("--control-socket") << c.socket << QStringLiteral("--parent-pid") << QString::number(QCoreApplication::applicationPid());
    c.proc.setStandardOutputFile(QProcess::nullDevice());  // standard output is the MCP channel: never the child's
    c.proc.setProcessChannelMode(QProcess::ForwardedErrorChannel);  // its log goes into this one's
    QElapsedTimer t;
    t.start();
    c.proc.start(QCoreApplication::applicationFilePath(), args);
    if (!c.proc.waitForStarted(10000)) {
        logLine(QStringLiteral("headless: could not start %1").arg(QCoreApplication::applicationFilePath()));
        return false;
    }
    while (t.elapsed() < 60000) {
        if (c.proc.state() == QProcess::NotRunning) {
            logLine(QStringLiteral("headless: Sophicfire ended at start (exit code %1)").arg(c.proc.exitCode()));
            return false;
        }
        if (const QJsonObject state = askOnce(c.socket, {{"cmd", "state"}}, 2000); state.value(QStringLiteral("ok")).toBool()) {
            c.checkpointInfo = state.value(QStringLiteral("checkpoint_info")).toString();
            logLine(QStringLiteral("headless Sophicfire ready in %1 ms (pid %2, socket %3)").arg(t.elapsed()).arg(c.proc.processId()).arg(c.socket));
            return true;
        }
        QThread::msleep(100);
    }
    logLine(QStringLiteral("headless: Sophicfire did not answer in 60 s"));
    c.proc.kill();
    return false;
}

// `hurry`: the AI client went while the headless Sophicfire was still working on its command: nobody waits for what it
// makes, so it gets 5 s to answer the quit request (30 s otherwise), then the signal, then it is killed.
void endHeadless(HeadlessChild& c, bool hurry)
{
    if (c.proc.state() == QProcess::NotRunning) return;
    const QJsonObject r = askOnce(c.socket, {{"cmd", "quit"}}, hurry ? 5000 : 30000);
    const QString kept = r.value(QStringLiteral("recovery")).toString();
    logLine(r.isEmpty() ? QStringLiteral("headless Sophicfire did not answer the quit request (still working)")
            : kept.isEmpty() ? QStringLiteral("headless Sophicfire quit: nothing unsaved")
                             : QStringLiteral("headless Sophicfire quit: unsaved changes kept in %1").arg(kept));
    if (!c.proc.waitForFinished(hurry ? 3000 : 15000)) {
        c.proc.terminate();  // it keeps the changes on this signal too, when its event loop turns
        if (!c.proc.waitForFinished(hurry ? 5000 : 10000)) {
            logLine(QStringLiteral("headless Sophicfire did not quit: killed"));
            c.proc.kill();
            c.proc.waitForFinished(5000);
        }
    }
    if (c.own) QFile::remove(c.socket);
}
}  // namespace

int runMcpBridge(int argc, char** argv, const char* socketPath)
{
#ifdef Q_OS_WIN  // MCP's messages are lines of bytes: no line ends changed on the way
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("Sophicfire"));
    QCoreApplication::setApplicationVersion(QStringLiteral(DNURBS_APP_VERSION));  // card RELEASE: project() in CMakeLists.txt
    bool headless = false;
    for (int i = 1; i < argc; ++i) headless = headless || !std::strcmp(argv[i], "--headless");
    for (int i = 1; i + 1 < argc; ++i)  // 2026-12-24: --tools compact
        if (!std::strcmp(argv[i], "--tools")) s_compactTools = !qstricmp(argv[i + 1], "compact");
    HeadlessChild child;
    if (headless && !startHeadless(child, argc, argv, socketPath)) return 6;
    Bridge bridge(headless ? child.socket : socketPathFor(socketPath));
    if (headless)
        bridge.setRevive([&child, argc, argv, socketPath]() -> QString {
            // Still running (it only closed the connection): nothing to say here.
            if (child.proc.state() != QProcess::NotRunning && !child.proc.waitForFinished(3000)) return {};
            const bool crashed = child.proc.exitStatus() == QProcess::CrashExit;
            const int code = child.proc.exitCode();
            const double limit = dn::headlessMemoryLimitMB();
            const QString why = !crashed && code == 4
                                    ? QStringLiteral("it used more memory than a headless Sophicfire may (%1 GB on this machine; DNURBS_HEADLESS_MEMORY_MB sets "
                                                     "another limit) and was stopped before it took the machine down")
                                          .arg(limit / 1024.0, 0, 'f', 1)
                                    : crashed ? QStringLiteral("it crashed") : QStringLiteral("it quit (exit code %1)").arg(code);
            logLine(QStringLiteral("headless Sophicfire ended: %1").arg(why));
            // 2026-12-25: the model it kept as it went (a copy written whenever the model had changed and nothing was
            // being done) is opened in the new one, so what is lost is the command under way and what came after the
            // copy, not the model.
            const QString keptInfo = child.checkpointInfo;
            const QJsonObject kept = keptCopy(keptInfo);
            const QString copy = kept.value(QStringLiteral("file")).toString();
            const qint64 age = (QDateTime::currentMSecsSinceEpoch() - kept.value(QStringLiteral("at")).toInteger()) / 1000;
            bool again = startHeadless(child, argc, argv, socketPath, kept);
            const bool reopened = again && !kept.isEmpty();
            // The note of the one that ended: a saved file opened again needs it no more (a kept copy's goes when the
            // new one has kept its own; one that could not be opened stays, named below).
            if (reopened && kept.value(QStringLiteral("saved_file")).toBool()) QFile::remove(keptInfo);
            if (!again && !kept.isEmpty()) again = startHeadless(child, argc, argv, socketPath);  // the copy itself could not be opened
            const QString smaller = QStringLiteral("Go on in smaller steps (fewer copies at once, coarser meshes, lower subdivision), and save_as now and then.");
            if (reopened) {
                logLine(QStringLiteral("headless Sophicfire started again with %1").arg(copy));
                const QString what = kept.value(QStringLiteral("saved_file")).toBool()
                                         ? QStringLiteral("The model had no unsaved changes when it was last looked at (%1 s before): its file %2 is open again in a new "
                                                          "Sophicfire").arg(age).arg(copy)
                                         : QStringLiteral("The model as it was %1 s before (%2 objects; a copy is kept whenever the model has changed and nothing is being "
                                                          "done) is open again in a new Sophicfire, with unsaved changes").arg(age).arg(kept.value(QStringLiteral("objects")).toInt());
                return QStringLiteral("The headless Sophicfire this connection worked in has ended: %1. The command under way did not finish. %2: get_scene shows "
                                      "what is there. What was made after that copy is lost, and so are the undo steps, the selection and ids of objects made "
                                      "after it; revisions count from the start again. %3").arg(why, what, smaller);
            }
            return QStringLiteral("The headless Sophicfire this connection worked in has ended: %1. The command under way did not finish, and the model "
                                  "that was open is lost (%2). %3")
                .arg(why, kept.isEmpty() ? QStringLiteral("it was not saved, and no copy of it had been kept yet")
                                         : QStringLiteral("its kept copy %1 could not be opened").arg(copy),
                     again ? QStringLiteral("A new, empty Sophicfire has been started: get_state shows it. Build the model again in smaller steps "
                                            "(fewer copies at once, coarser meshes, lower subdivision), and save_as now and then.")
                           : QStringLiteral("A new one could not be started: start the MCP server again."));
        });
    logLine(QStringLiteral("ready"));
    struct End {
        HeadlessChild* c;
        const Bridge* bridge;
        ~End() { if (c) endHeadless(*c, bridge->clientGone()); }
    } end{headless ? &child : nullptr, &bridge};
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty()) continue;
        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(line), &err);
        if (err.error != QJsonParseError::NoError || !doc.isObject()) {
            send({{"jsonrpc", "2.0"}, {"id", QJsonValue::Null}, {"error", QJsonObject{{"code", -32700}, {"message", "Parse error"}}}});
            continue;
        }
        bridge.handle(doc.object());
        if (bridge.clientGone()) break;  // nobody reads the answers any more
    }
    return 0;
}

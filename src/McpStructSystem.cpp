// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 52E: MCP's structure tool (McpStructSystem.h).
#include "McpStructSystem.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QStringList>

namespace dnmcp::structsys {

namespace {

QJsonObject textResult(const QString& text, bool error = false)
{
    const QString shown = error && !text.startsWith(QStringLiteral("error:")) ? QStringLiteral("error: ") + text : text;
    QJsonObject r{{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", shown}}}}};
    if (error) r["isError"] = true;
    return r;
}
QJsonObject prop(const char* type, const QString& description) { return {{"type", type}, {"description", description}}; }

}  // namespace

const char* const kExampleArguments = "{\"op\": \"compare\", \"ids\": [12]}";
const char* const kExampleNote =
    "Form 12 read (curvature, supports, span, rise), its deviation from the compression-only shape found, 52A's candidates laid "
    "out in memory and compared (member length, nodes, panels, not flat, what to leave, checks out of range), with each one's "
    "reasons and risks and why the first ranks above the next; nothing drawn. Then {\"op\": \"layout\", \"ids\": [12], \"system\": "
    "\"steel_gridshell\"} draws one (one undo step) and {\"op\": \"diagram\", \"ids\": [12], \"system\": \"steel_gridshell\", "
    "\"kind\": \"steps\", \"image\": true} shows it as a step diagram.";

const char* const kInstructions =
    "\n\nStructure (card 52E): for a free form, structure suggests possible structural systems for a concept (never a design: "
    "say it needs a structural engineer). Ask first, build after: op=suggest reads the form and ranks candidates with reasons "
    "and risks; op=funicular says how far the form is from a compression-only shape (small: a shell can be thin; large: it "
    "bends, so honestly recommend a regular frame + skin or changing the form, do not force a shell); op=compare lays two or "
    "three out in memory and compares their numbers; op=layout draws the chosen one; op=diagram draws it in the user's "
    "diagram grammar; op=systems lists the systems with representative works. get_guide topic=structure gives the method.";

QJsonObject tool()
{
    const QJsonObject pt{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}};
    return {{"name", "structure"},
            {"description",
             QStringLiteral(
                 "The structural-system assistant (batch 52) for a free form: concept only, to be confirmed by a structural engineer. "
                 "op=suggest: the form's features (curvature shares dome / saddle / single / flat, supports, span, rise, rise/span, "
                 "cantilever, openings) and the candidate systems ranked (score, reasons, risks, rule-of-thumb sizes, two works each), "
                 "with the deviation below when deviation=true (default). op=funicular: the deviation from the compression-only form on "
                 "the same supports (largest and where, 90th percentile, small / medium / large, zones, marks). op=layout: draws one "
                 "system on the form (StructureLayout: members, supports, shells; one undo step) with its quick numbers (what to leave, "
                 "checks against common ranges, panel flatness). op=compare: 52A's candidates (or systems=[...]) laid out in memory "
                 "and compared side by side, with why the first ranks above the next; draw=true lays them out on the document. "
                 "op=diagram: the structure in the diagram grammar (kind steps: form, supports, force flow, primary, secondary, skin "
                 "with the quick-number card; axon, section, plan, views), image=true answers the picture, path= writes .png / .svg / "
                 ".pdf. op=systems: the 16 systems with their representative works (name, author, year, why). Lengths in metres in "
                 "the answers; ids, ground, spacing and supports in model units. Not check's 'structure' (card 39L, the part structure).")},
            {"inputSchema",
             QJsonObject{{"type", "object"},
                         {"properties",
                          QJsonObject{{"op", QJsonObject{{"type", "string"},
                                                         {"enum", QJsonArray{"suggest", "funicular", "layout", "compare", "diagram", "systems"}},
                                                         {"description", QStringLiteral("suggest (default), funicular, layout, compare, diagram, systems.")}}},
                                      {"ids", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}},
                                                          {"description", QStringLiteral("The form: surfaces, polysurfaces, SubD or meshes (default: the selection).")}}},
                                      {"system", prop("string", QStringLiteral("layout, diagram: the system (an id such as steel_gridshell, thin_concrete_shell, "
                                                                               "regular_skin, or a name; default 52A's first candidate). systems: only this one."))},
                                      {"systems", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}},
                                                              {"description", QStringLiteral("compare: these systems (default 52A's candidates); suggest: systems added to "
                                                                                             "the list.")}}},
                                      {"count", prop("integer", QStringLiteral("suggest, compare draw=true: how many candidates (default 3; 0 all). "
                                                                               "regular_skin is always listed."))},
                                      {"deviation", prop("boolean", QStringLiteral("suggest, compare, layout: rank with 52B's deviation (default true)."))},
                                      {"ground", prop("number", QStringLiteral("The ground level, a z in model units (default the form's lowest point)."))},
                                      {"supports", QJsonObject{{"type", "array"}, {"items", pt},
                                                               {"description", QStringLiteral("Support points [[x,y,z], ...] in model units, for a form that does not "
                                                                                              "touch the ground (default: found).")}}},
                                      {"use", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"auto", "roof", "floors"}},
                                                          {"description", QStringLiteral("Only a roof, or floors inside (default auto).")}}},
                                      {"material", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"default", "steel", "timber", "concrete"}},
                                                               {"description", QStringLiteral("The material the sizes are for (default each system's own).")}}},
                                      {"grid", prop("string", QStringLiteral("layout, compare, diagram: the grid source instead of the system's own: triangles, "
                                                                             "quads, curvature, geodesic, slices, arches, ribs, diagrid."))},
                                      {"spacing", prop("number", QStringLiteral("layout, compare, diagram: the grid spacing in model units (default the system's)."))},
                                      {"storeys", prop("integer", QStringLiteral("layout: storeys a diagrid module (default the data's)."))},
                                      {"direction", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"auto", "x", "y"}},
                                                                {"description", QStringLiteral("layout: the way arches and trusses span (default the short way).")}}},
                                      {"density", prop("integer", QStringLiteral("funicular: about how many points the net has (100 to 8000, default 1000)."))},
                                      {"mode", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"auto", "compression", "tension"}},
                                                           {"description", QStringLiteral("funicular: compression or tension net (default auto: a saddle with free "
                                                                                          "edges is compared with a tension net).")}}},
                                      {"draw", prop("boolean", QStringLiteral("compare: lay the candidates out side by side on the document (default false: "
                                                                              "in memory only)."))},
                                      {"solids", prop("boolean", QStringLiteral("layout, compare draw=true: members also as solids (default true)."))},
                                      {"live", prop("boolean", QStringLiteral("layout: redraw when the form changes (default true)."))},
                                      {"kind", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"steps", "axon", "section", "plan", "views", "compare"}},
                                                           {"description", QStringLiteral("diagram: steps (form -> supports -> force flow -> primary -> secondary -> "
                                                                                          "skin, with the quick-number card; default), axon, section, plan, "
                                                                                          "views (the three side by side), or compare (the compared systems "
                                                                                          "side by side, a card under each).")}}},
                                      {"zh", prop("boolean", QStringLiteral("diagram: captions in Chinese."))},
                                      {"flow", prop("boolean", QStringLiteral("diagram axon / section / plan: draw the force flow too (default true)."))},
                                      {"image", prop("boolean", QStringLiteral("diagram, compare: answer the picture (PNG; compare: the systems side by side)."))},
                                      {"path", prop("string", QStringLiteral("diagram, compare: write the picture to this file (.png, .svg or .pdf)."))},
                                      {"json", prop("boolean", QStringLiteral("Add the numbers as JSON after the text (default true)."))}}}}}};
}

std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& args)
{
    if (name != u"structure") return std::nullopt;
    const QString op = args.value(QStringLiteral("op")).toString(QStringLiteral("suggest"));
    static const QStringList ops = {QStringLiteral("suggest"), QStringLiteral("funicular"), QStringLiteral("layout"),
                                    QStringLiteral("compare"), QStringLiteral("diagram"),   QStringLiteral("systems")};
    if (!ops.contains(op)) return textResult(QStringLiteral("structure: op is suggest (default), funicular, layout, compare, diagram or systems."), true);
    QJsonObject req = args;
    req["cmd"] = QStringLiteral("struct_system");
    req["op"] = op;
    const QJsonObject r = ask(req);
    if (!r.value(QStringLiteral("ok")).toBool()) return textResult(r.value(QStringLiteral("error")).toString(QStringLiteral("refused")), true);
    QString out = r.value(QStringLiteral("text")).toString();
    if (const QString w = r.value(QStringLiteral("written")).toString(); !w.isEmpty()) out = QStringLiteral("written: %1\n").arg(w) + out;
    if (args.value(QStringLiteral("json")).toBool(true) && r.value(QStringLiteral("data")).isObject())
        out += QStringLiteral("\n\nJSON:\n") + QString::fromUtf8(QJsonDocument(r.value(QStringLiteral("data")).toObject()).toJson(QJsonDocument::Compact));
    QJsonArray content{QJsonObject{{"type", "text"}, {"text", out}}};
    if (r.contains(QStringLiteral("png"))) content.append(QJsonObject{{"type", "image"}, {"data", r.value(QStringLiteral("png")).toString()}, {"mimeType", "image/png"}});
    return QJsonObject{{"content", content}};
}

}  // namespace dnmcp::structsys

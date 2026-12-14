// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 57E: MCP's drawings tool (McpDrawings.h).
#include "McpDrawings.h"

#include <QJsonArray>
#include <QStringList>

namespace dnmcp::drawings {

namespace {

QJsonObject textResult(const QString& text, bool error = false)
{
    const QString shown = error && !text.startsWith(QStringLiteral("error:")) ? QStringLiteral("error: ") + text : text;
    QJsonObject r{{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", shown}}}}};
    if (error) r["isError"] = true;
    return r;
}
QJsonObject prop(const char* type, const QString& description) { return {{"type", type}, {"description", description}}; }

const QStringList& ops()
{
    static const QStringList o{QStringLiteral("list"), QStringLiteral("create"), QStringLiteral("change"), QStringLiteral("delete"),
                               QStringLiteral("draw"), QStringLiteral("export"), QStringLiteral("make_set")};
    return o;
}

}  // namespace

const char* const kExampleArguments =
    "{\"op\": \"make_set\", \"sections\": 2, \"elevations\": [\"south\", \"east\"], \"axon\": true, \"paper\": \"A1\", "
    "\"path\": \"/tmp/drawings.pdf\"}";
const char* const kExampleNote =
    "Makes a plan of every floor, two sections (across and along the building), the south and east elevations and an axon "
    "diagram, lays them on two A1 sheets (plans and axon; sections and elevations) at a scale they fit, and writes a two-page "
    "PDF; the answer lists each drawing (scale, paper size, objects cut, time) and each sheet. Then {\"op\": \"export\", "
    "\"path\": \"/tmp/drawings.pdf\"} writes them again after a change; {\"op\": \"draw\", \"name\": \"A-101\", \"image\": true} "
    "shows a sheet; {\"op\": \"create\", \"drawing\": {\"name\": \"Section C\", \"kind\": \"section\", \"line\": [[0, 5000], "
    "[30000, 5000]]}} adds one.";

const char* const kInstructions =
    "\n\nDrawings and sheets (batch 57): drawings makes architectural line drawings to scale from the model: plans (cut "
    "1.2 m above a floor, the cut walls and columns black, doors with swings, windows as glass lines, what is below in "
    "thinner pens), sections along a line (the cut black, the earth hatched, what is behind in lighter pens) and "
    "elevations (the silhouette heavier, glass light), each annotated by itself (grids with bubbles, dimension chains, "
    "level marks, room names and areas, section marks, a north arrow, a numbered title with the scale). Sheets put them on "
    "A0-A4 paper at true scale with a border, title block and scale bar, next to 51D diagram views (an axon) and pictures; "
    "export writes all sheets as one multi-page PDF (vector), SVG files or PNG pictures. The drawings and sheets are kept "
    "in the file and drawn again from the model each time: after changing the model, export again. Start with "
    "op=make_set; read op=list; look at a sheet with op=draw image=true.";

QJsonObject tool()
{
    QJsonObject annotate{{"type", "object"},
                         {"description", QStringLiteral("Which annotation it draws (each true by default): grids, dims, levels, rooms, marks "
                                                        "(section marks on plans), north, title.")}};
    QJsonObject drawing{
        {"type", "object"},
        {"description",
         QStringLiteral("A drawing (op=create: a new one, name optional; op=change: only the fields that change). Fields: name; kind "
                        "plan | section | elevation; plan: level (\"2F\", a level's name, or its number from 1 at the bottom) or z, "
                        "cut (metres above the floor, default 1.2), overhead (what is above the cut, dashed); section: line "
                        "[[x,y],[x,y]] (it looks to the left of the first -> second point), or axis x | y and at (a coordinate; "
                        "default through the middle); elevation: facing south | north | east | west or degrees (0 = south, "
                        "anticlockwise); depth (model units; how far to look; 0 all); scale (n of 1:n, default 100); layers "
                        "(full names; empty all shown); hidden (hidden lines dashed); poche black | grey | none; title; number; "
                        "annotate {...}.")}};
    QJsonObject sheet{
        {"type", "object"},
        {"description",
         QStringLiteral("A sheet (op=create / change). Fields: name; paper A0 | A1 | A2 | A3 | A4 (default A1); portrait; title "
                        "(the title block's, default its name); number (\"A-101\"); date; author; items: the drawings' or 51D "
                        "diagram views' names in order, or objects {\"view\": name, \"at\": [x, y] (mm from the paper's lower "
                        "left), \"width\": mm (diagrams and pictures), \"caption\": text} or {\"image\": \"/path.png\", "
                        "\"width\": mm}. Laid out in rows from the top left when no at is given; what does not fit is "
                        "named with the room it needs.")}};
    QJsonObject props{
        {"op", QJsonObject{{"type", "string"}, {"enum", QJsonArray::fromStringList(ops())},
                           {"description", QStringLiteral("list (default; Read Only), create, change, delete, draw, export, make_set.")}}},
        {"drawing", drawing},
        {"sheet", sheet},
        {"name", prop("string", QStringLiteral("op=change / delete / draw: the drawing's or sheet's name."))},
        {"project", prop("string", QStringLiteral("The project's name on every title block (create, change, make_set)."))},
        {"sheets", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}},
                               {"description", QStringLiteral("op=export: the sheets to write, in order (default all).")}}},
        {"path", prop("string", QStringLiteral("op=export, make_set: the file: .pdf (one page per sheet), .svg or .png (one file per "
                                               "sheet, -1, -2 ... added when there are several)."))},
        {"dpi", prop("integer", QStringLiteral(".png: dots per inch (default 100)."))},
        {"image", prop("boolean", QStringLiteral("op=draw, export, make_set: also answer a picture (the drawing, or the first sheet)."))},
        {"place", prop("boolean", QStringLiteral("op=draw (a drawing): also put its lines into the model beside the building, on the "
                                                 "layer Drawings::<name> (replacing an earlier placing)."))},
        {"layout", prop("boolean", QStringLiteral("op=draw (a sheet): also put it on a page layout of its name."))},
        {"levels", QJsonObject{{"description", QStringLiteral("make_set: the floors to plan: \"all\" (default) or names / numbers.")},
                               {"anyOf", QJsonArray{QJsonObject{{"type", "string"}}, QJsonObject{{"type", "array"}}}}}},
        {"sections", prop("integer", QStringLiteral("make_set: 0, 1 (across) or 2 (across and along; default)."))},
        {"elevations", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}},
                                   {"description", QStringLiteral("make_set: the sides (default [\"south\", \"east\"]).")}}},
        {"axon", prop("boolean", QStringLiteral("make_set: an axon diagram view (51D) on the plans' sheet (default true)."))},
        {"paper", prop("string", QStringLiteral("make_set: the sheets' paper (default A1)."))},
        {"scale", prop("integer", QStringLiteral("make_set: n of 1:n (default: the largest of 1:50, 1:100, 1:200, 1:250, 1:500 that fits)."))},
        {"replace", prop("boolean", QStringLiteral("make_set: replace drawings and sheets of the same names (default true)."))},
        {"annotate", annotate},
    };
    return {{"name", "drawings"},
            {"description",
             QStringLiteral("Architectural drawings to scale and sheets (batch 57): plans, sections and elevations drawn from the model "
                            "in pens (cut black, seen lighter, hidden dashed) with grids, dimensions, levels, room areas, section "
                            "marks, north arrows and titles; laid on A0-A4 sheets with a border, title block and scale bar next to "
                            "51D diagram views; exported as a multi-page vector PDF, SVG or PNG. Kept in the file and drawn again "
                            "from the model each time. op=make_set does the usual set in one call. Lengths in model units; paper "
                            "in mm.")},
            {"inputSchema", QJsonObject{{"type", "object"}, {"properties", props}}}};
}

std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& args)
{
    if (name != u"drawings") return std::nullopt;
    const QString op = args.value(QStringLiteral("op")).toString(QStringLiteral("list"));
    if (!ops().contains(op)) return textResult(QStringLiteral("drawings: op is list, create, change, delete, draw, export or make_set."), true);
    if (op == u"create" && !args.value(QStringLiteral("drawing")).isObject() && !args.value(QStringLiteral("sheet")).isObject())
        return textResult(QStringLiteral("drawings op=create: give drawing={...} or sheet={...}."), true);
    if ((op == u"change" || op == u"delete" || op == u"draw") && args.value(QStringLiteral("name")).toString().isEmpty())
        return textResult(QStringLiteral("drawings op=%1: give name (op=list lists them).").arg(op), true);
    if (op == u"change" && !args.value(QStringLiteral("drawing")).isObject() && !args.value(QStringLiteral("sheet")).isObject() &&
        !args.contains(QStringLiteral("project")))
        return textResult(QStringLiteral("drawings op=change: give drawing={...} or sheet={...} with the fields that change."), true);
    if (op == u"export" && args.value(QStringLiteral("path")).toString().isEmpty())
        return textResult(QStringLiteral("drawings op=export: give path (.pdf, .svg or .png)."), true);
    QJsonObject req = args;
    req["cmd"] = QStringLiteral("drawings");
    req["op"] = op;
    const QJsonObject r = ask(req);
    if (!r.value(QStringLiteral("ok")).toBool()) return textResult(r.value(QStringLiteral("error")).toString(QStringLiteral("refused")), true);
    QJsonArray content{QJsonObject{{"type", "text"}, {"text", r.value(QStringLiteral("text")).toString()}}};
    if (r.contains(QStringLiteral("png"))) content.append(QJsonObject{{"type", "image"}, {"data", r.value(QStringLiteral("png")).toString()}, {"mimeType", "image/png"}});
    return QJsonObject{{"content", content}};
}

}  // namespace dnmcp::drawings

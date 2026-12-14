// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 35C (docs/commands/arch_objects_semantics.md): MCP's read_building and check's building requirements
// (src/McpBuilding.h). Messages are for the AI client (not translated).
#include "McpBuilding.h"

#include <algorithm>

#include <QJsonArray>
#include <QJsonDocument>
#include <QStringList>

namespace dnmcp::building {

namespace {

QJsonObject textResult(const QString& text, bool error = false)
{
    const QString shown = error && !text.startsWith(QStringLiteral("error:")) ? QStringLiteral("error: ") + text : text;
    QJsonObject r{{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", shown}}}}};
    if (error) r["isError"] = true;
    return r;
}

QJsonObject prop(const char* type, const QString& description) { return {{"type", type}, {"description", description}}; }

QJsonObject idList(const QString& description)
{
    return {{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}, {"description", description}};
}

QJsonObject rangeProp(const QString& description)
{
    return {{"description", description},
            {"anyOf", QJsonArray{QJsonObject{{"type", "number"}},
                                 QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", QJsonArray{"number", "null"}}}}, {"minItems", 2}, {"maxItems", 2}}}}};
}

QString compact(const QJsonValue& v)
{
    if (v.isObject()) return QString::fromUtf8(QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact));
    if (v.isArray()) return QString::fromUtf8(QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact));
    return QString::fromUtf8(QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact)).mid(1).chopped(1);
}

std::vector<dn::ObjectId> idsOf(const QJsonValue& v)
{
    std::vector<dn::ObjectId> out;
    const QJsonArray list = v.isArray() ? v.toArray() : v.isDouble() ? QJsonArray{v} : QJsonArray{};
    for (const auto& x : list)
        if (x.isDouble()) out.push_back(dn::ObjectId(x.toDouble()));
    return out;
}

// A range: [min, max] (either null) or a number (exactly it; `atLeast`: at least it).
std::optional<dn::arch::Range> rangeOf(const QJsonValue& v, const QString& key, QString& why, bool atLeast = false)
{
    if (v.isUndefined() || v.isNull()) return std::nullopt;
    dn::arch::Range r;
    if (v.isDouble()) {
        r.lo = v.toDouble();
        if (!atLeast) r.hi = v.toDouble();
        return r;
    }
    const QJsonArray a = v.toArray();
    if (!v.isArray() || a.size() != 2 || !(a[0].isDouble() || a[0].isNull()) || !(a[1].isDouble() || a[1].isNull())) {
        why = QStringLiteral("%1 is [min, max] (either may be null) or a number.").arg(key);
        return std::nullopt;
    }
    if (a[0].isDouble()) r.lo = a[0].toDouble();
    if (a[1].isDouble()) r.hi = a[1].toDouble();
    return r;
}

std::vector<std::string> namesOf(const QJsonValue& v)
{
    std::vector<std::string> out;
    if (v.isString()) out.push_back(v.toString().toStdString());
    for (const auto& x : v.toArray())
        if (x.isString()) out.push_back(x.toString().toStdString());
    return out;
}

void recognizeOf(const QJsonObject& req, dn::arch::RecognizeOptions& o, QString& why)
{
    o.walls = idsOf(req.value(QStringLiteral("walls")));
    o.rooms = idsOf(req.value(QStringLiteral("rooms")));
    if (req.value(QStringLiteral("tol")).isDouble()) o.tol = req.value(QStringLiteral("tol")).toDouble();
    if (req.value(QStringLiteral("opening_tol")).isDouble()) o.openingTol = req.value(QStringLiteral("opening_tol")).toDouble();
    // find=false (the eval judge's): only the walls and rooms given, nothing else read.
    if (req.value(QStringLiteral("find")).isBool() && !req.value(QStringLiteral("find")).toBool()) o.findWalls = o.findRooms = o.readOthers = false;
    for (const char* k : {"walls", "rooms"}) {
        const QJsonValue v = req.value(QLatin1String(k));
        if (!v.isUndefined() && !v.isNull() && !v.isArray() && !v.isDouble())
            why = QStringLiteral("%1 is a list of object ids (get_scene).").arg(QLatin1String(k));
    }
}

void routeOf(const QJsonObject& req, dn::arch::RouteOptions& r, QString& why)
{
    if (const auto w = rangeOf(req.value(QStringLiteral("door_width")), QStringLiteral("door_width"), why, true)) r.doorWidth = *w;
    if (req.value(QStringLiteral("floor_tol")).isDouble()) r.floorTol = req.value(QStringLiteral("floor_tol")).toDouble();
    r.entrance = req.value(QStringLiteral("entrance")).toString().toStdString();
}

std::optional<dn::arch::BuildingQuery::Group> groupOf(const QJsonValue& v, const char* key, QString& why)
{
    if (v.isUndefined() || v.isNull()) return std::nullopt;
    dn::arch::BuildingQuery::Group g;
    if (v.isArray()) {
        g.ids = idsOf(v);
        return g;
    }
    if (!v.isObject()) {
        why = QStringLiteral("%1 is {\"ids\": [...], ...} or a list of ids.").arg(QLatin1String(key));
        return std::nullopt;
    }
    const QJsonObject o = v.toObject();
    g.ids = idsOf(o.value(QStringLiteral("ids")));
    const QString axis = o.value(QStringLiteral("axis")).toString(QStringLiteral("x")).toLower();
    g.axis = axis == u"y" ? 1 : axis == u"z" ? 2 : 0;
    g.at = o.value(QStringLiteral("at")).toString(QStringLiteral("center")).toStdString();
    if (g.at == "centre") g.at = "center";
    g.tol = o.value(QStringLiteral("tol")).toDouble(g.tol);
    g.together = o.value(QStringLiteral("together")).toBool(false);
    g.landing = o.value(QStringLiteral("landing")).toDouble(g.landing);
    return g;
}

// The top-level keys in the order shown.
const QStringList& order()
{
    static const QStringList k = {QStringLiteral("source"),      QStringLiteral("units"),       QStringLiteral("summary"),
                                  QStringLiteral("mass_buildings"),  // card 59G: BuildingFromMass's buildings
                                  QStringLiteral("old_new"),  // card 74C1: the old and new parts
                                  QStringLiteral("repeated_units"),  // card 74C3: one unit repeated
                                  QStringLiteral("notes"),       QStringLiteral("levels"),      QStringLiteral("rooms"),
                                  QStringLiteral("openings"),    QStringLiteral("openings_more"), QStringLiteral("circulation"),
                                  QStringLiteral("facades"),     QStringLiteral("components"),  // card 50D
                                  QStringLiteral("adjacency"),   QStringLiteral("climate"),
                                  QStringLiteral("stairs"),      QStringLiteral("ramps"),       QStringLiteral("scale"),
                                  QStringLiteral("order"),       QStringLiteral("composition"), QStringLiteral("skin"),
                                  QStringLiteral("levels_of"),   QStringLiteral("grid"),        QStringLiteral("stacked"),
                                  QStringLiteral("stairs_of"),   QStringLiteral("shading")};
    return k;
}

void writeValue(QStringList& lines, const QString& indent, const QString& key, const QJsonValue& v)
{
    const QJsonArray a = v.toArray();
    if (v.isArray() && !a.isEmpty() && a.first().isObject()) {
        lines << indent + key + QStringLiteral(" (%1, one a line):").arg(a.size());
        for (const auto& row : a) lines << indent + QStringLiteral("  ") + compact(row);
        return;
    }
    if (v.isObject()) {
        lines << indent + key + QLatin1Char(':');
        const QJsonObject o = v.toObject();
        for (auto it = o.begin(); it != o.end(); ++it) writeValue(lines, indent + QStringLiteral("  "), it.key(), it.value());
        return;
    }
    lines << indent + key + QStringLiteral(": ") + compact(v);
}

}  // namespace

const char* const kExampleArguments = "{\"include\": [\"rooms\", \"circulation\", \"facades\", \"climate\"], \"entrance\": \"Hall\"}";
const char* const kExampleNote =
    "The building read from the model: each room's area, size, clear height, level, depth from the entrance and walk to it; "
    "which rooms are not reached and why; each facade's window-to-wall ratio and rhythm; each room's sides open to the "
    "outside, daylight and cross ventilation. Also {\"include\": [\"all\"]}, {\"include\": [\"climate\"], \"sun\": "
    "{\"azimuth\": 180, \"altitude\": 70}}, {\"include\": [\"order\"], \"columns\": [12, 13, 14]}.";

QJsonObject tool()
{
    QJsonObject include{{"type", "array"},
                        {"items", QJsonObject{{"type", "string"},
                                              {"enum", QJsonArray{"summary", "levels", "rooms", "openings", "circulation", "facades",
                                                                  "adjacency", "order", "scale", "composition", "skin", "climate", "stairs", "components",
                                                                  "all"}}}},
                        {"description", QStringLiteral("Sections to answer; left out: summary, levels, rooms, circulation and facades (and components when "
                                                       "the model has placed components). components (card 50D): every door and window "
                                                       "with its type and type name, host and placement (S, Z, level, piece, corner; X, Y), "
                                                       "facing, and each type's window-to-wall ratio over the facades and side by side.")}};
    QJsonObject sun{{"type", "object"},
                    {"description", QStringLiteral("climate: a sun to test the windows against: azimuth (degrees clockwise from north, "
                                                   "+Y; south 180) and altitude (degrees above level). Answers which windows it shines "
                                                   "on and how much of each a shade over it keeps in shadow.")},
                    {"properties", QJsonObject{{"azimuth", prop("number", QStringLiteral("Degrees from north, clockwise."))},
                                               {"altitude", prop("number", QStringLiteral("Degrees above level."))}}}};
    QJsonObject group{{"description", QStringLiteral("A group of objects read on its own: {\"ids\": [...], \"axis\": \"x\", \"at\": "
                                                     "\"center\"|\"min\"|\"max\", \"tol\": 10, \"together\": false, \"landing\": 800}, or "
                                                     "a list of ids.")},
                      {"anyOf", QJsonArray{QJsonObject{{"type", "object"}}, QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}}}}};
    QJsonObject g = group, lv = group, st = group, stk = group;
    g["description"] = QStringLiteral("grid: these objects' grid lines along an axis (their box centre, min or max), the bays and "
                                      "the rhythm (equal, symmetric A B A, alternating A B A B, irregular). ") + group.value(QStringLiteral("description")).toString();
    lv["description"] = QStringLiteral("levels_of: these objects' levels (bottoms; at=\"max\": tops) within tol.");
    st["description"] = QStringLiteral("steps: a stair's treads (up-facing level faces) of these objects (together=true: all as one "
                                       "stair): rises, goings, landings (treads deeper than landing), slope.");
    stk["description"] = QStringLiteral("stacked: which of these objects above the lowest have nothing right under them "
                                        "(columns, windows over windows).");
    QJsonObject shading{{"type", "object"},
                        {"description", QStringLiteral("shading: {\"side\": \"S\", \"altitudes\": [70, 25]}: each window on that side, "
                                                       "the deepest shade over it and the share of its height in shadow for a sun "
                                                       "square to the facade at each altitude (to_sill: kept off the glass down to the "
                                                       "sill).")}};
    return {{"name", "read_building"},
            {"description",
             QStringLiteral(
                 "Reads the building in the model, as an architect would (card 35C): rooms are closed solids named 'Room <name>', "
                 "walls are solids with rectangular openings cut through them (a door from the floor, a window over a sill), +Y "
                 "north. Answers facts and numbers, no judgement: the room table (area m2, width, length, aspect, clear height, "
                 "level, double height); levels; openings (door or window, size, sill over the floor, the side it looks to, the "
                 "rooms on each side); circulation (rooms as points and doors as links: which rooms are reached from outside, "
                 "the depth from the entrance (doors passed), the path and the walk to each, exits, doors narrower than "
                 "door_width, and why a room is not reached); facades (each side's wall, window and door area, window-to-wall "
                 "ratio, the openings' columns, rows, bays and rhythm, alignment, symmetry); adjacency (rooms side by side and "
                 "the doors between); climate (each room's sides open to the outside, daylight, cross ventilation, window to "
                 "floor; with sun: the sun on each window and how shaded); stairs and ramps (rises, goings, 2R+G, slope); scale "
                 "(door, sill, clear height, corridor, stair, ramp and guard sizes outside the normal ranges); order (columns' "
                 "grid lines and rhythm, facades' rhythm); composition (plan symmetry deviation, base / body / top shares, the "
                 "main mass's share); skin (panels' sizes, warp, types). Buildings BuildingFromMass made (intent op=mass "
                 "building=true) are read in mass_buildings: each storey's level, height and floor area (and the part under 2.2 m "
                 "clear), the facade (a curtain wall's panels flat / cold-bent / curved, glass m2, module; or windows), the roof "
                 "(slope, walkable) and the pieces by part. With design options (51C) only the shared objects and the primary options "
                 "are read (option= reads another). check checks=[\"building\"] building={...} checks "
                 "requirements against these. Read Only.")},
            {"inputSchema",
             QJsonObject{{"type", "object"},
                         {"properties",
                          QJsonObject{{"include", include},
                                      {"walls", idList(QStringLiteral("The wall solids (left out: every polysurface with an opening, or named Wall ...)."))},
                                      {"rooms", idList(QStringLiteral("The rooms (left out: the closed solids named 'Room ...')."))},
                                      {"room", prop("string", QStringLiteral("Only rooms whose name has this (rooms, routes, climate)."))},
                                      {"entrance", prop("string", QStringLiteral("circulation: walk from this room (a name or part of one); "
                                                                                 "left out: from every door to the outside."))},
                                      {"door_width", rangeProp(QStringLiteral("circulation: doors walked through are at least this wide "
                                                                              "(or [min, max]); the others are listed as narrow."))},
                                      {"floor_tol", prop("number", QStringLiteral("An opening is a door when its sill is within this of "
                                                                                  "the room's floor (default 100 mm)."))},
                                      {"tol", prop("number", QStringLiteral("How far a room's side may be from an opening's end (default 50 mm)."))},
                                      {"facade_depth", prop("number", QStringLiteral("facades: wall faces within this of the outermost one "
                                                                                     "count as the facade (default 50 mm)."))},
                                      {"sun", sun},
                                      {"shades", idList(QStringLiteral("climate, shading: the shades (left out: every other solid)."))},
                                      {"panels", idList(QStringLiteral("skin: the panels (left out: objects named Panel ...)."))},
                                      {"stairs", idList(QStringLiteral("stairs: the stairs and ramps (left out: solids with three or more "
                                                                       "tread levels, or named Stair ...)."))},
                                      {"columns", idList(QStringLiteral("order: the columns (left out: slender upright solids)."))},
                                      {"among", idList(QStringLiteral("adjacency: every pair of these rooms (side by side or not), with "
                                                                      "the gap and the side shared along X and Y."))},
                                      {"grid", g},
                                      {"levels_of", lv},
                                      {"steps", st},
                                      {"stacked", stk},
                                      {"shading", shading},
                                      {"limit", prop("integer", QStringLiteral("Rows a list (default 60)."))},
                                      {"option", prop("string", QStringLiteral("Design options (card 51C): read this option's scheme "
                                                                             "(\"B\" or \"Tower/B\") instead of the primary "
                                                                             "one; left out: the shared objects and each group's "
                                                                             "primary option (the hidden options are never read)."))}}}}}};
}

const char* const kInstructions =
    "\n\nBuildings (card 35C): model a room as a closed solid named 'Room <name>' filling its clear floor area from floor to "
    "ceiling, walls as solids with rectangular openings cut through them (+Y north). read_building then reads the building "
    "back as numbers: the room table, levels, circulation from the entrance (what is reached, depth, walk, and why a room "
    "is not reached), facades' window-to-wall ratio and rhythm, each room's daylight and cross ventilation, scale outside "
    "the normal ranges, symmetry. Read it after building or changing a plan, and check requirements before handing in: "
    "check checks=[\"building\"] building={\"reach\": true, \"exits\": [1, null], \"door_width\": [850, null], "
    "\"wwr\": {\"S\": [0.3, 0.5]}, \"cross_vent\": true, \"max_symmetry\": 50} answers pass or fail with which room or "
    "facade and its numbers.";

QJsonObject call(const std::function<QJsonObject(const QJsonObject&)>& ask, const QJsonObject& args)
{
    QJsonObject req = args;
    req["cmd"] = QStringLiteral("building");
    const QJsonObject r = ask(req);
    if (!r.value(QStringLiteral("ok")).toBool())
        return textResult(r.value(QStringLiteral("error")).toString(QStringLiteral("the building could not be read")), true);
    QStringList lines;
    for (const QString& k : order())
        if (r.contains(k)) writeValue(lines, QString(), k, r.value(k));
    lines << QStringLiteral("(lengths in %1, areas in %1² unless named _m2; +Y is north)").arg(r.value(QStringLiteral("units")).toString());
    return textResult(lines.join(QLatin1Char('\n')));
}

QJsonObject checkProperty()
{
    QJsonObject sideRanges{{"type", "object"},
                           {"description", QStringLiteral("wwr: side (N, S, E, W) -> [min, max] window-to-wall ratio.")}};
    QJsonObject perRoom{{"type", "object"}, {"description", QStringLiteral("Room name (or part of one) -> [min, max].")}};
    QJsonObject depth = perRoom, area = perRoom;
    depth["description"] = QStringLiteral("depth: room name part -> [min, max] doors passed from outside (a bedroom deep: [2, null]).");
    area["description"] = QStringLiteral("area: room name part -> [min, max] plan area in m2.");
    QJsonObject roomsOrAll{{"description", QStringLiteral("true: every room; or a list of room names (parts).")},
                           {"anyOf", QJsonArray{QJsonObject{{"type", "boolean"}}, QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}}}}}};
    QJsonObject cv = roomsOrAll, dl = roomsOrAll;
    cv["description"] = QStringLiteral("cross_vent: these rooms (true: every room) have openings to the outside on two opposite sides.");
    dl["description"] = QStringLiteral("daylight: these rooms (true: every room) have a window to the outside.");
    return {{"type", "object"},
            {"description", QStringLiteral("checks=[\"building\"]: requirements on the building read_building reads (rooms named "
                                           "'Room <name>', walls with openings): reach, exits, door_width, max_distance, "
                                           "corridor_width, max_slope, wwr, max_symmetry (symmetry_axis x|y), scale, cross_vent, "
                                           "daylight, depth, area, clear_height, clashes; also walls, rooms (ids), entrance, floor_tol, tol. With architecture "
                                           "objects (intent walls, window ...) a 'no clashes' row is always there (a wall ending in a "
                                           "door or window, a stair running into a wall).")},
            {"properties",
             QJsonObject{{"clashes", prop("boolean", QStringLiteral("No wall ends inside a door or window, no stair runs into a wall "
                                                                    "(architecture objects; asked alone it is the only requirement)."))},
                         {"reach", prop("boolean", QStringLiteral("Every room walked to from outside through doors (a failing answer "
                                                                  "names the room and its openings)."))},
                         {"exits", rangeProp(QStringLiteral("Doors to the outside ([min, max] or exactly)."))},
                         {"door_width", rangeProp(QStringLiteral("Every door's width ([min, max])."))},
                         {"max_distance", prop("number", QStringLiteral("The longest walk from the entrance (or the nearest exit) to a "
                                                                        "room's middle, door to door in plan."))},
                         {"corridor_width", rangeProp(QStringLiteral("Corridors' clear width (rooms named corridor, passage, "
                                                                     "hallway, gallery, or long and thin)."))},
                         {"max_slope", prop("number", QStringLiteral("Stairs (rise over going) and ramps at most this (1:12 is 0.0833)."))},
                         {"wwr", sideRanges},
                         {"max_symmetry", prop("number", QStringLiteral("The plan's symmetry deviation (rooms and openings mirrored "
                                                                        "across the middle) at most this."))},
                         {"symmetry_axis", prop("string", QStringLiteral("x (default: left-right, mirrored across X) or y."))},
                         {"scale", prop("boolean", QStringLiteral("No door, sill, clear height, corridor, stair, ramp or guard outside "
                                                                  "its normal range."))},
                         {"cross_vent", cv},
                         {"daylight", dl},
                         {"depth", depth},
                         {"area", area},
                         {"clear_height", rangeProp(QStringLiteral("Every room's clear height."))},
                         {"walls", idList(QStringLiteral("The wall solids (left out: found)."))},
                         {"rooms", idList(QStringLiteral("The rooms (left out: named 'Room ...')."))},
                         {"entrance", prop("string", QStringLiteral("max_distance from this room."))},
                         {"floor_tol", prop("number", QStringLiteral("An opening is a door within this of the floor (100 mm)."))},
                         {"tol", prop("number", QStringLiteral("A room's side from an opening's end (50 mm)."))}}}};
}

std::optional<dn::arch::BuildingRequirements> requirementsOf(const QJsonValue& v, QString& why)
{
    if (v.isUndefined() || v.isNull()) return std::nullopt;
    if (!v.isObject()) {
        why = QStringLiteral("building is an object of requirements: {\"reach\": true, \"wwr\": {\"S\": [0.3, 0.5]} ...}.");
        return std::nullopt;
    }
    const QJsonObject o = v.toObject();
    static const QStringList known = {QStringLiteral("reach"), QStringLiteral("exits"), QStringLiteral("door_width"), QStringLiteral("max_distance"),
                                      QStringLiteral("corridor_width"), QStringLiteral("max_slope"), QStringLiteral("wwr"), QStringLiteral("max_symmetry"),
                                      QStringLiteral("symmetry_axis"), QStringLiteral("scale"), QStringLiteral("cross_vent"), QStringLiteral("daylight"),
                                      QStringLiteral("depth"), QStringLiteral("area"), QStringLiteral("clear_height"), QStringLiteral("walls"),
                                      QStringLiteral("rooms"), QStringLiteral("entrance"), QStringLiteral("floor_tol"), QStringLiteral("tol"),
                                      QStringLiteral("clashes")};  // card 37E
    QStringList unknown;
    for (auto it = o.begin(); it != o.end(); ++it)
        if (!known.contains(it.key())) unknown << it.key();
    if (!unknown.isEmpty()) {
        why = QStringLiteral("building does not know %1 (its requirements: %2).").arg(unknown.join(QStringLiteral(", ")), known.join(QStringLiteral(", ")));
        return std::nullopt;
    }
    dn::arch::BuildingRequirements r;
    recognizeOf(o, r.recognize, why);
    r.route.floorTol = o.value(QStringLiteral("floor_tol")).isDouble() ? std::optional<double>(o.value(QStringLiteral("floor_tol")).toDouble()) : std::nullopt;
    r.route.entrance = o.value(QStringLiteral("entrance")).toString().toStdString();
    r.reach = o.value(QStringLiteral("reach")).toBool(false);
    r.clashes = o.value(QStringLiteral("clashes")).toBool(false);  // card 37E
    r.exits = rangeOf(o.value(QStringLiteral("exits")), QStringLiteral("exits"), why);
    r.doorWidth = rangeOf(o.value(QStringLiteral("door_width")), QStringLiteral("door_width"), why, true);
    if (o.value(QStringLiteral("max_distance")).isDouble()) r.maxDistance = o.value(QStringLiteral("max_distance")).toDouble();
    r.corridorWidth = rangeOf(o.value(QStringLiteral("corridor_width")), QStringLiteral("corridor_width"), why, true);
    if (o.value(QStringLiteral("max_slope")).isDouble()) r.maxSlope = o.value(QStringLiteral("max_slope")).toDouble();
    const QJsonObject wwr = o.value(QStringLiteral("wwr")).toObject();
    for (auto it = wwr.begin(); it != wwr.end(); ++it) {
        const QString side = it.key().toUpper();
        if (side != u"N" && side != u"S" && side != u"E" && side != u"W") {
            why = QStringLiteral("wwr's sides are N, S, E and W (not %1).").arg(it.key());
            continue;
        }
        if (const auto rg = rangeOf(it.value(), QStringLiteral("wwr ") + side, why)) r.wwr[side.toStdString()] = *rg;
    }
    if (o.value(QStringLiteral("max_symmetry")).isDouble()) r.maxSymmetry = o.value(QStringLiteral("max_symmetry")).toDouble();
    r.symmetryAxis = o.value(QStringLiteral("symmetry_axis")).toString(QStringLiteral("x")).toLower().toStdString();
    r.scale = o.value(QStringLiteral("scale")).toBool(false);
    auto rooms = [&](const char* key) -> std::optional<std::vector<std::string>> {
        const QJsonValue x = o.value(QLatin1String(key));
        if (x.isBool()) return x.toBool() ? std::optional<std::vector<std::string>>(std::vector<std::string>{}) : std::nullopt;
        if (x.isArray() || x.isString()) return namesOf(x);
        return std::nullopt;
    };
    r.crossVent = rooms("cross_vent");
    r.daylight = rooms("daylight");
    for (const char* key : {"depth", "area"}) {
        const QJsonObject per = o.value(QLatin1String(key)).toObject();
        for (auto it = per.begin(); it != per.end(); ++it)
            if (const auto rg = rangeOf(it.value(), QLatin1String(key) + QLatin1Char(' ') + it.key(), why))
                (std::string(key) == "depth" ? r.depth : r.area)[it.key().toStdString()] = *rg;
    }
    r.clearHeight = rangeOf(o.value(QStringLiteral("clear_height")), QStringLiteral("clear_height"), why, true);
    return r;
}

dn::arch::BuildingQuery queryOf(const QJsonObject& req, QString& why)
{
    dn::arch::BuildingQuery q;
    recognizeOf(req, q.recognize, why);
    routeOf(req, q.route, why);
    const QJsonValue inc = req.value(QStringLiteral("include"));
    for (const auto& x : inc.isArray() ? inc.toArray() : inc.isString() ? QJsonArray{inc} : QJsonArray{})
        for (const QString& part : x.toString().split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            const std::string s = part.trimmed().toLower().toStdString();
            const auto& known = dn::arch::buildingSections();
            if (std::find(known.begin(), known.end(), s) == known.end()) {
                QStringList all;
                for (const auto& k : known) all << QString::fromStdString(k);
                why = QStringLiteral("read_building has no section '%1' (include: %2).").arg(part.trimmed(), all.join(QStringLiteral(", ")));
            }
            q.include.insert(s);
        }
    q.room = req.value(QStringLiteral("room")).toString().toStdString();
    if (req.value(QStringLiteral("facade_depth")).isDouble()) q.facadeDepth = req.value(QStringLiteral("facade_depth")).toDouble();
    if (req.value(QStringLiteral("limit")).isDouble()) q.limit = req.value(QStringLiteral("limit")).toInt();
    const QJsonValue sun = req.value(QStringLiteral("sun"));
    if (sun.isObject()) {
        dn::arch::Sun s;
        s.azimuth = sun.toObject().value(QStringLiteral("azimuth")).toDouble(s.azimuth);
        s.altitude = sun.toObject().value(QStringLiteral("altitude")).toDouble(s.altitude);
        q.sun = s;
    } else if (!sun.isUndefined() && !sun.isNull()) {
        why = QStringLiteral("sun is {\"azimuth\": 180, \"altitude\": 60} (degrees; azimuth clockwise from north).");
    }
    q.shades = idsOf(req.value(QStringLiteral("shades")));
    q.panels = idsOf(req.value(QStringLiteral("panels")));
    q.stairIds = idsOf(req.value(QStringLiteral("stairs")));
    q.columns = idsOf(req.value(QStringLiteral("columns")));
    q.among = idsOf(req.value(QStringLiteral("among")));
    q.grid = groupOf(req.value(QStringLiteral("grid")), "grid", why);
    q.levels = groupOf(req.value(QStringLiteral("levels_of")), "levels_of", why);
    q.stairs = groupOf(req.value(QStringLiteral("steps")), "steps", why);
    q.stacked = groupOf(req.value(QStringLiteral("stacked")), "stacked", why);
    if (q.levels && !req.value(QStringLiteral("levels_of")).toObject().contains(QStringLiteral("tol"))) q.levels->tol = 20;
    const QJsonObject sh = req.value(QStringLiteral("shading")).toObject();
    if (!sh.isEmpty()) {
        q.shadingSide = sh.value(QStringLiteral("side")).toString(QStringLiteral("S")).toUpper().toStdString();
        for (const auto& a : sh.value(QStringLiteral("altitudes")).toArray()) q.altitudes.push_back(a.toDouble());
    }
    return q;
}

}  // namespace dnmcp::building

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 35B (docs/commands/arch_objects_semantics.md): MCP's `intent` tool, the architecture ops (see McpIntentArch.h).
// The answers are English, for the AI client.
#include "McpIntentArch.h"

#include <algorithm>

#include <QHash>
#include <QJsonDocument>

namespace dnmcp::arch {
namespace {

QJsonObject textResult(const QString& text, bool error = false)
{
    const QString shown = error && !text.startsWith(QStringLiteral("error:")) ? QStringLiteral("error: ") + text : text;
    QJsonObject r{{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", shown}}}}};
    if (error) r["isError"] = true;
    return r;
}

QJsonObject prop(const char* type, const QString& description) { return {{"type", type}, {"description", description}}; }

struct Op {
    const char* name;
    QStringList args;
    const char* what;
    const char* example;
    const char* exampleNote;
};

// The examples run one after another on an empty model (tests/mcp/test_intent_arch.py), the layout's on its own.
const std::vector<Op>& ops()
{
    static const std::vector<Op> t = {
        {"levels", {"count", "storey_height", "elevation", "name"},
         "Levels (storeys): count= of them storey_height= apart, on top of the highest one (or from elevation=). Walls, rooms, "
         "stairs and slabs stand on them; change a storey height later with op=set and everything on it follows.",
         R"({"op": "levels", "count": 2, "storey_height": 3300})", "Level 1 at 0 and Level 2 at 3300."},
        {"walls", {"points", "closed", "corners", "room", "thickness", "height", "location", "level", "base_offset"},
         "Walls along a polyline (points=[[x, y], ...], closed=true for a ring), round a rectangle (corners=[[x0, y0], [x1, y1]], a "
         "ring) or round a room (room=, outside its outline). One wall object a segment, joined at the corners; a wall ending on "
         "another stops at its face (a T). location= center (default), inside (left of the line: inside a counterclockwise ring) or "
         "outside; height= a number or \"storey\" (default: up to the next level).",
         R"({"op": "walls", "corners": [[0, 0], [10000, 6000]], "thickness": 200, "location": "inside"})",
         "Four 200 walls inside a 10 x 6 m footprint, one undo step."},
        {"room", {"name", "use", "level", "at", "outline", "corners", "walls", "volume"},
         "A room: the space walls close round a point (at=[x, y]), or an outline (outline=[[x, y], ...] or corners=[[x0, y0], [x1, "
         "y1]]; walls=true or {thickness: ...} puts walls round it). Its area, perimeter and clear height are worked out and follow "
         "the walls. volume=true also makes a closed solid \"Room <name>\" filling it (for checks that read rooms as solids); it "
         "follows the room.",
         R"({"op": "room", "name": "Living", "use": "living", "at": [2000, 3000]})", "The space round (2000, 3000) is room Living; the answer gives its area."},
        {"door", {"wall", "along", "at", "position", "between", "room", "side", "width", "height", "swing", "params"},
         "A door: in a wall (wall= with along= from its start or at=[x, y]), between two rooms (between=[\"Living\", \"Hall\"], "
         "\"outside\" for a door out: in the wall they share, its middle unless position=0..1), or in a room's wall on a side "
         "(room= side=N/S/E/W, an outside wall first). Width, height; it is cut through its wall and follows it. The answer says "
         "which rooms it joins and how many rooms are reached from outside now. Sizes as for every op: width=, height= beside op "
         "(or in params={...}, the shape set takes). With room= or between=, along= / at= say where in that wall it goes.",
         R"({"op": "door", "between": ["Living", "outside"], "width": 1000})", "A 1000 door from Living to the outside in their shared wall."},
        {"window", {"wall", "along", "at", "position", "between", "room", "side", "width", "height", "sill", "params"},
         "A window: like door (wall=, room= side=, between=), with sill= its bottom above the wall's foot. room= side= takes the "
         "room's outside wall that way; along= (from that wall's start) or at=[x, y] put it there (the nearest place it fits, "
         "said in a note). width=, height=, sill= beside op or in params={...}. The answer gives the room's daylight and the "
         "facade's window-to-wall ratio before -> after.",
         R"({"op": "window", "room": "Living", "side": "N", "width": 1500, "height": 1500, "sill": 900})", "A 1500 window in Living's north wall."},
        {"windows", {"wall", "room", "side", "count", "spacing", "wwr", "width", "height", "sill", "min_width", "widen", "params"},
         "A row of windows on the outside walls of a wall=, a room= (with side=) or a whole side= (every outside wall looking N, S, "
         "E or W; NE, SE, SW, NW for walls off the axes): count= in each stretch, or one each spacing= (default 3000), evenly "
         "spaced; wwr= sets their width so the facade's window-to-wall ratio (openings over the facade) comes to it. Places taken "
         "by doors are left out. A wwr= below what the facade has makes its windows there narrower instead (each keeps its "
         "middle, height and sill; the smallest taken out first when the rest would go below min_width=, default 600), and "
         "says which. A wwr= above it with no free wall for new windows (or widen=true) widens the windows already there "
         "instead, each keeping its middle, as far as its neighbours and the wall's ends let it (a note says when the wwr "
         "is not reached).",
         R"({"op": "windows", "side": "S", "wwr": 0.3, "height": 1500, "sill": 900})", "The south facade brought to a window-to-wall ratio of 0.3."},
        {"slab", {"room", "rooms", "outline", "level", "thickness", "top_offset", "grow"},
         "A floor slab: following a room (room= or rooms=[...]), on an outline, or (neither) round the walls of level=. Its top is at "
         "its level; stairs coming up through it cut their hole. Answers its area, thickness and holes.",
         R"({"op": "slab", "level": "Level 2", "outline": [[0, 0], [10000, 0], [10000, 6000], [0, 6000]], "thickness": 200})",
         "The floor of Level 2 over the footprint."},
        {"stair", {"from", "to", "at", "toward", "direction", "width", "shape", "max_riser", "step_rule", "going", "risers", "max_flight", "landing", "gap", "rails", "rail_height"},
         "A stair between two levels (from=, to=; default the lowest and the next): its first riser's left end at=[x, y], going up "
         "toward=[x, y] or direction=N/S/E/W. Risers = the levels' height over max_riser= (175) rounded up, going from step_rule= "
         "(2R+G, 630); straight with a landing past max_flight= risers, or shape=u. Answers risers, riser, going, 2R+G, run and slope.",
         R"({"op": "stair", "from": "Level 1", "to": "Level 2", "at": [500, 500], "direction": "N", "width": 1000})",
         "A straight stair from Level 1 up to Level 2 going north."},
        {"roof", {"walls", "outline", "type", "pitch", "overhang", "thickness", "parapet_height", "parapet_thickness", "teeth", "ridge", "level", "base_height", "base_offset"},
         "A roof on walls (walls=[ids]; neither walls nor outline: the top level's walls) or an outline: type= gable, hip, flat "
         "(parapet), mono or sawtooth, pitch= degrees, overhang=. It follows the walls. Answers its base, ridge height and plan area.",
         R"({"op": "roof", "type": "hip", "pitch": 30, "overhang": 500})", "A hip roof at 30 degrees on the top level's walls."},
        {"set", {"id", "ids", "kind", "params", "keep_head"},
         "Change architecture objects' parameters (id= or a name, ids=[...], or kind= every wall / level / window ...): params= "
         "{\"thickness\": 250}, {\"storey_height\": 3600}, {\"width\": 1500, \"sill\": 600}, {\"name\": \"Kitchen\"} ... (get_object "
         "lists an object's parameters under arch; the same keys also work beside id=, as door and window take them). A wall's "
         "place too: {\"start\": [x, y], \"end\": [x, y]} or {\"offset\": d} (square to it, + to its left). A window's sill "
         "with keep_head=true keeps its head where it was (its height takes the difference); {\"head\": h} sets the top. What "
         "hangs on it follows (walls, windows, stairs, rooms). Answers each parameter before -> after (a roof's type too) and the "
         "building's numbers that moved (room areas, wwr, risers ...), and any clash it made.",
         R"({"op": "set", "id": "Level 1", "params": {"storey_height": 3600}})", "Level 1's storey 3600: Level 2 rises, the walls and the stair follow."},
        {"move", {"id", "ids", "wall", "between", "room", "side", "by", "through", "target"},
         "Move architecture objects (card 36A): id= / ids= (anything: walls, doors, rooms, stairs, levels with by=[0, 0, dz]) "
         "or one wall by where it is (between=[\"Living\", \"Study\"]: the wall they share; room= side=E: that room's east "
         "wall). by=[dx, dy] moves them; through=[x, y] moves one wall square to itself until its centre line passes the point; "
         "target={\"room\": \"Living\", \"area\": 30} moves one wall square to itself until that room beside it has that "
         "area (m2). The walls joined to a moved wall stretch, its doors and windows stay in it, the rooms either side change: "
         "the answer gives every number before -> after.",
         R"({"op": "move", "room": "Living", "side": "E", "by": [1000, 0]})", "Living's east wall 1000 further east: the walls joined to it stretch, Living grows."},
        {"delete", {"id", "ids", "between", "kind", "side", "room"},
         "Delete architecture objects (card 36A): id= / ids= (names or ids), between=[room, room] (the wall they share), or "
         "kind= (wall, door, window, room, slab, stair, roof ...) with side= (the doors / windows / outer walls looking that "
         "way) or room= (the doors and windows of a room). What hangs on them goes too (a wall's doors and windows, a room's "
         "slab); two rooms no wall keeps apart any more become one (the larger keeps its name): the answer says each. A level "
         "with objects on it is refused.",
         R"({"op": "delete", "kind": "window", "side": "N"})", "The north window taken out (its hole closes); the answer gives the north facade's wwr before -> after."},
        {"space_windows", {"wall", "room", "side", "mode", "per"},
         "Space a wall's windows evenly in one call (card 37E): wall=, room= (with side=) or side= (every outside wall looking that "
         "way). mode=gaps (default): equal clear gaps between the windows and to the stretch's ends; mode=centres: their middles "
         "equally apart. The stretch is the wall's whole outside run (per=wall, default) or each room's part of it (per=room); doors "
         "stay and split it. Widths, heights and sills are kept; the answer gives each window's along before -> after and the "
         "facade's rhythm.",
         R"({"op": "space_windows", "side": "S"})", "The south windows evenly spaced, equal gaps."},
        {"split_room", {"room", "x", "y", "at", "direction", "area", "side", "name", "use", "thickness", "door_to", "door_width"},
         "Split a room in two with a new wall across it (card 37E): room=, the wall's line x= or y= (or at=[x, y] with direction=NS "
         "or EW, or area= m2 for the new part with side=N/S/E/W). The part on side= (default E or N) becomes a new room "
         "(name=, default '<room> B'; use=), the room keeps the rest; the wall is as thick as the thinnest wall round the room "
         "unless thickness=. door_to= a room (or \"outside\") puts a door from the new room into it (door_width=). Answers both "
         "rooms' areas and their doors.",
         R"({"op": "split_room", "room": "Living", "x": 4000, "name": "Study"})", "A wall across Living at x 4000; the east part is room Study."},
        {"name_many", {"ids", "kind", "name_has", "rule", "order", "start", "per_level"},
         "Name many objects in one go by a rule: rule= with {n} (1, 2 ...), {nn} (01), {letter} (A, B ...), {level}, {level_name}, "
         "{level_n} (101, 102 ... 201), {side} (N/S/E/W of the middle), {use}, {kind}, {Kind}, {old}; which: ids=, kind= (room, "
         "wall, door, window, level, slab, stair, roof, solid, any) or name_has=; order= rows (north to south, west to east; "
         "default), columns, x, -x, y, -y, level, area, -area, id; per_level=true counts again on each level.",
         R"({"op": "name_many", "kind": "room", "rule": "Room {n}", "order": "rows"})", "Every room named Room 1, Room 2 ... row by row from the north-west."},
        {"layout", {"rooms", "origin", "size", "wall_thickness", "inner_thickness", "storey_height", "door_width", "door_height", "exit_width", "exits", "entrance", "level", "volumes", "windows", "plan", "wing", "storeys", "stair"},
         "A room programme placed as ONE arrangement that meets it (no optimising): rooms=[{name, area (m2, at least), adjacent: "
         "[names], connect: [names or \"outside\"], orientation: N/S/E/W, corridor: true (the spine, width=)}]. With a corridor the "
         "rooms line both its sides, each with a door onto it, and it gets exits= doors out at its ends (exit_width=); without one "
         "the rooms sit in one or two bands joined by doors from the entrance= room. size=[x, y] fixes the footprint (rooms grow to "
         "fill it), else it follows the areas. Builds walls, rooms and doors (windows=true a window each, volumes=true each room's "
         "solid) and answers which requirements the built plan meets (areas, adjacency, doors, orientation, every room reached). "
         "plan=L (a south and a west wing) or plan=courtyard (four wings round an open court; wing= a wing's depth) puts the "
         "rooms in a chain round the wings, each opening into the next, the entrance= room with the door out (no corridor). "
         "storeys=[{rooms: [...]}, {rooms: [...]}] builds one programme a level on the same footprint (size= or the lowest "
         "storey's), a room with stair: true on each (added when none) at the same place, a stair from each level to the next "
         "in it (stair={width, shape: u or straight}) and the upper floors' slabs; upper rooms are reached by the stair. "
         "Try dry_run=true first.",
         R"({"op": "layout", "origin": [20000, 0], "rooms": [{"name": "Hall", "area": 8, "connect": ["outside", "Living", "Bed"]}, {"name": "Living", "area": 25, "orientation": "S", "adjacent": ["Kitchen"]}, {"name": "Kitchen", "area": 10, "connect": ["Living"]}, {"name": "Bed", "area": 14, "orientation": "N"}]})",
         "A four-room house beside the first: the arrangement, built, and which requirements it meets (call it with dry_run=true first to see it without keeping it)."},
        // Card 50D (core/arch/PlacementIntent.h): doors and windows as an architect says where they go.
        {"openings", {"say", "host", "component", "placement", "storey", "level", "storey_height", "side", "corner", "from_corner", "measure", "spacing",
                   "count", "s", "z", "sill", "x", "y", "at", "width", "height", "panel", "depth", "piece", "params"},
         "Place doors, windows and skylights (component types: describe_component) on a host the way it is said, in English or "
         "Chinese: say=\"third floor, south facade, 1.2 m from the left corner, full-height window A\" / \"one every 3.6 m along "
         "this curved wall\" / \"two skylights on the roof\" / \"三层南立面，离左角 1.2 米，落地窗 A\" / \"这面曲墙每 3.6 米一扇\" / "
         "\"屋顶上两个天窗\"; or by arguments, which win over the words: storey= (1 the ground floor; on 35A levels, else "
         "storey_height=, default 3000 mm, said), side= (the run of the section looking that way: its left corner seen from "
         "outside is where S starts), from_corner= (to the near edge; corner=\"right\" from the right; measure=\"middle\" to its "
         "middle), spacing= (an array along S, centred), count=, sill=, width=, height=, component= (a type's id, alias or "
         "name; \"window A\" finds a type tagged A). Roof words or placement=\"plan\" put them in plan (x= y=, or count= spread "
         "along the roof). Host: host=, or the one selected, or the only closed solid. A choice left open (two hosts, two runs "
         "looking that way, a type several could be, a round section with no corner) is asked back with the candidates; a "
         "placement that does not fit is refused with the nearest that fits (the others are still placed). id= is taken as host=. The answer gives "
         "what was read, each placement (S, Z, piece, corner) and each component's id.",
         R"({"op": "openings", "host": 1, "say": "second floor, south facade, 1.2 m from the left corner, three windows 3 m apart", "width": 1200, "height": 1500})",
         "Three 1200 x 1500 windows on the south face of solid 1, the first one's left edge 1.2 m from the south-west corner, storey 2 (z 3000 + the sill 900)."},
        // Card 59E-2 (core/arch/MassIntent.cpp): curved and non-orthogonal masses as said, and the building on them.
        {"mass", {"say", "ops", "form", "host", "size", "at", "height", "storeys", "storey_height", "building", "style", "function", "structure", "floors", "facade", "form_style"},
         "A curved or non-orthogonal mass as it is said, in English or Chinese, made as true geometry (MassForm): say=\"a tower "
         "twisted 30 degrees\" / \"lean 10 degrees north from the 5th floor\" / \"a walkable sloped roof rising north\" / \"a warped "
         "roof\" / \"flowing, low at both ends, high in the middle\" / \"a swept volume like Hadid\" / \"a mountain-like tower\" / "
         "\"a cluster of volumes like Gehry\" / \"a ribbon from the ground over the roof\" / \"a crumpled metal roof\" / "
         "\"pixel-stacked housing\" / \"leaning stacked boxes\" / \"扭转 30 度的塔\" / \"向北倾斜 10 度\" / \"能走上去的斜屋面\" / "
         "\"两头低中间高的流动形体\" / \"像哈迪德那样一体的流线体\" / \"像山一样的塔\" / \"盖里那样的一簇体块\" / \"揉皱的金属板屋面\" / "
         "\"像素堆叠的住宅\"; sizes in the words too (\"40 x 25 m, 120 m tall, 30 "
         "storeys\"). The words become 59A operations (ops=, as MassForm Ops= takes them: \"twist 30; lean 10 toward=N\") and a "
         "59D form (form=, as MassForm Form= takes it: \"flow swell=0.15 top=0.6\"); give those to say it exactly (they win over the "
         "words). On host= (a closed curve or closed solid; or the selected footprints; or size=[w, d] at=[x, y]: a rectangle). "
         "building=true, or \"make it a building\" / \"把这个体块变成楼\" in the words, builds on the mass (BuildingFromMass: walls on "
         "its own surface, windows, its own roof, floors; style= a library style for storeys and windows, named also by the words "
         "\"like Hadid\"; function= residential, office or retail; structure= regular draws a frame, default none); with no ops "
         "or form, the building goes on host= or the selected or only mass. A choice the words leave open (flowing: one mass or a "
         "ribbon; a sloped roof: walkable or warped; a twist with no angle; a lean with no side; two forms) is asked back with "
         "candidates and nothing is made. The answer gives what was read, the MassForm line made, each mass's faces, height, "
         "storeys and roof slope (walkable or not), and the building's storeys and areas. Then look (screenshot) and check "
         "checks=[\"curved\"]. Card 61D: a sculptor's manner or a sculpture method said (\"塞拉的板做成一个展亭\", \"a pavilion of "
         "Serra's steel bands\", \"参考摩尔做一个入口雕塑\"), or form_style= a form language (find_styles kind=form), makes the mass in "
         "that language: it runs on a plain box of the size said (else the use's: a pavilion 14 x 9 m, 4.2 m high; an entrance "
         "sculpture 4.5 m tall) and answers its steps and style_fit; a sculpture said without whose manner, or a name the library "
         "lacks, is asked back.",
         R"({"op": "mass", "say": "a block leaning 10 degrees north from the 4th floor, 30 x 20 m, 40 m tall"})",
         "A 30 x 20 m block 40 m tall, from its 4th storey up leaning 10 degrees toward the north (sloped planar walls); the answer reads the words back and gives the MassForm line."},
    };
    return t;
}

const Op* opNamed(const QString& n)
{
    for (const Op& o : ops())
        if (n == QLatin1String(o.name)) return &o;
    return nullptr;
}

}  // namespace

QStringList opNames()
{
    QStringList n;
    for (const Op& o : ops()) n << QLatin1String(o.name);
    return n;
}

QJsonObject intentProperties()
{
    QJsonObject ref{{"anyOf", QJsonArray{QJsonObject{{"type", "integer"}}, QJsonObject{{"type", "string"}}}}};
    QJsonObject point{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}};
    QJsonObject points{{"type", "array"}, {"items", point}};
    auto with = [](QJsonObject o, const QString& d) {
        o["description"] = d;
        return o;
    };
    return QJsonObject{
        {"storey_height", prop("number", QStringLiteral("levels: the storeys' height. layout: the level's storey height when one is made."))},
        {"elevation", prop("number", QStringLiteral("levels: the first new level's floor height (default: on top of the highest)."))},
        {"points", with(points, QStringLiteral("walls: the wall line's points [[x, y], ...]."))},
        {"closed", prop("boolean", QStringLiteral("walls: back to the first point too (a ring)."))},
        {"corners", with(points, QStringLiteral("walls, room: a rectangle's two corners [[x0, y0], [x1, y1]]."))},
        {"room", with(ref, QStringLiteral("walls: walls round this room. door, window, windows: the room's wall (with side=). slab: follow this room."))},
        {"thickness", prop("number", QStringLiteral("walls, slab, roof: thickness."))},
        {"location", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"center", "inside", "outside"}}, {"description", QStringLiteral("walls: where the wall lies on its line.")}}},
        {"level", prop("string", QStringLiteral("walls, room, slab, roof, layout: the level (its name)."))},
        {"base_offset", prop("number", QStringLiteral("walls: above its level; roof: above the walls' top."))},
        {"use", prop("string", QStringLiteral("room: living, kitchen, bedroom, corridor ..."))},
        {"at", with(point, QStringLiteral("room: a point inside walls. door, window: where on the wall. stair: the first riser's left end."))},
        {"outline", with(points, QStringLiteral("room, slab, roof: a closed outline [[x, y], ...]."))},
        {"walls", QJsonObject{{"description", QStringLiteral("room: true or {\"thickness\": t} puts walls round the outline. roof: the walls it sits on (ids).")}}},
        {"volume", prop("boolean", QStringLiteral("room: also a closed solid 'Room <name>' filling it (it follows the room)."))},
        {"wall", with(ref, QStringLiteral("door, window, windows: the wall (id or name)."))},
        {"along", prop("number", QStringLiteral("door, window: its middle's distance from the wall's start."))},
        {"position", prop("number", QStringLiteral("door, window: where along the shared stretch, 0 to 1 (default 0.5)."))},
        {"between", QJsonObject{{"type", "array"}, {"items", ref}, {"description", QStringLiteral("door, window: two rooms (or \"outside\"): in the wall they share.")}}},
        {"side", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"N", "S", "E", "W", "NE", "SE", "SW", "NW"}}, {"description", QStringLiteral("door, window, windows, move, delete: the room's (or the building's) side; NE ... NW for walls off the axes.")}}},
        {"sill", prop("number", QStringLiteral("window, windows: the bottom above the wall's foot."))},
        {"swing", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"left", "right"}}, {"description", QStringLiteral("door: which side it hinges.")}}},
        {"spacing", prop("number", QStringLiteral("windows: one window each this far (default 3000)."))},
        {"wwr", prop("number", QStringLiteral("windows: the facade's window-to-wall ratio to reach (0..0.95)."))},
        {"rooms", QJsonObject{{"type", "array"}, {"description", QStringLiteral("slab: rooms to follow. layout: the programme [{name, area, adjacent, connect, orientation, corridor, width}].")}}},
        {"top_offset", prop("number", QStringLiteral("slab: its top above the level."))},
        {"grow", prop("number", QStringLiteral("slab: past the room's outline."))},
        {"from", prop("string", QStringLiteral("stair: the level it starts on."))},
        {"to", prop("string", QStringLiteral("stair: the level it goes up to."))},
        {"toward", with(point, QStringLiteral("stair: a point it goes up towards."))},
        {"direction", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"N", "S", "E", "W"}}, {"description", QStringLiteral("stair: the way it goes up.")}}},
        {"shape", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"straight", "u"}}, {"description", QStringLiteral("stair: straight (a landing past max_flight) or u.")}}},
        {"max_riser", prop("number", QStringLiteral("stair: risers at most this high (175)."))},
        {"step_rule", prop("number", QStringLiteral("stair: 2 risers + 1 going (630)."))},
        {"going", prop("number", QStringLiteral("stair: a fixed going."))},
        {"risers", prop("integer", QStringLiteral("stair: a fixed number of risers."))},
        {"max_flight", prop("integer", QStringLiteral("stair: a straight stair with more risers gets a landing halfway."))},
        {"landing", prop("number", QStringLiteral("stair: the landing's length."))},
        {"gap", prop("number", QStringLiteral("stair: between a U stair's flights."))},
        {"rails", prop("boolean", QStringLiteral("stair: handrails."))},
        {"rail_height", prop("number", QStringLiteral("stair: the rails' height."))},
        {"type", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"gable", "hip", "flat", "mono", "sawtooth"}}, {"description", QStringLiteral("roof: its type.")}}},
        {"pitch", prop("number", QStringLiteral("roof: degrees."))},
        {"overhang", prop("number", QStringLiteral("roof: past the walls."))},
        {"parapet_height", prop("number", QStringLiteral("roof (flat): 0 for none."))},
        {"parapet_thickness", prop("number", QStringLiteral("roof (flat)."))},
        {"teeth", prop("integer", QStringLiteral("roof (sawtooth)."))},
        {"ridge", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"long", "short"}}, {"description", QStringLiteral("roof: the ridge along the long or the short side.")}}},
        {"base_height", prop("number", QStringLiteral("roof (on an outline): above its level."))},
        {"params", prop("object", QStringLiteral("set: the parameters to change, {\"thickness\": 250} ... door, window, windows: their sizes "
                                                 "({\"width\", \"height\", \"sill\"}) may come here too; set takes them beside id= as well."))},
        {"keep_head", prop("boolean", QStringLiteral("set: a window's new sill keeps its head where it was (its height follows)."))},
        {"widen", prop("boolean", QStringLiteral("windows: widen the windows there to wwr= instead of adding new ones."))},
        {"mode", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"gaps", "centres"}}, {"description", QStringLiteral("space_windows: equal clear gaps (default) or middles equally apart.")}}},
        {"per", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"wall", "room"}}, {"description", QStringLiteral("space_windows: the wall's whole outside run (default) or each room's part of it.")}}},
        {"x", prop("number", QStringLiteral("split_room: the new wall's line x = this (it runs north-south)."))},
        {"y", prop("number", QStringLiteral("split_room: the new wall's line y = this (it runs east-west)."))},
        {"area", prop("number", QStringLiteral("split_room: the new room's area (m2), on side=."))},
        {"door_to", with(ref, QStringLiteral("split_room: a door from the new room into this room (or \"outside\")."))},
        {"door_width", prop("number", QStringLiteral("split_room: that door's width (900). layout: the doors (900)."))},
        {"name_has", prop("string", QStringLiteral("name_many: objects whose name has this."))},
        {"by", with(point, QStringLiteral("move: by [dx, dy] (or [dx, dy, dz])."))},
        {"through", with(point, QStringLiteral("move: one wall square to itself, its centre line through this point."))},
        {"target", prop("object", QStringLiteral("move: one wall square to itself until a room beside it has an area: {\"room\": \"Living\", \"area\": 30} (m2)."))},
        {"min_width", prop("number", QStringLiteral("windows with a lower wwr: windows are not narrowed below this (600); the smallest are taken out instead."))},
        {"plan", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"bar", "L", "courtyard"}}, {"description", QStringLiteral("layout: bar (bands, default), L or courtyard (rooms in a chain round the wings).")}}},
        {"wing", prop("number", QStringLiteral("layout plan=L / courtyard: a wing's outer depth."))},
        {"storeys", QJsonObject{{"anyOf", QJsonArray{QJsonObject{{"type", "array"}}, QJsonObject{{"type", "integer"}}}},
                                {"description", QStringLiteral("layout: one programme a storey, the lowest first: [{\"rooms\": [...]}, ...]; a room with stair: true holds the stair. mass: how many storeys (a number).")}}},
        // Card 59E-2: op=mass.
        {"ops", prop("string", QStringLiteral("mass: 59A operations as MassForm Ops= takes them, ';' between: \"twist 30 about=NE; lean 10 toward=N from=5\" (lengths in model units); they win over say=."))},
        {"form", prop("string", QStringLiteral("mass: a 59D form as MassForm Form= takes it: \"flow swell=0.15 top=0.6 toward=E\", \"crumple fold=0.45 billow=0.5\", \"ribbon rise=1 width=1.1\" (lengths in model units); \"none\": no form. Wins over say=. "
                                                "The keys (scoring 59E-2 found them unexplained): flow: sections (5), round (plan corners, a length), swell "
                                                "(the middle sections this share wider; below 0 a waist), sway (a length the sections drift toward=, as a bow), "
                                                "waves (sway's half waves up the height), ends (low at both ends, high in the middle: the long side's ends "
                                                "this share of the crest's height, e.g. ends=0.4), top (the top section's size against the foot), twist (degrees); "
                                                "ruled: top, twist; blob: blocks, softness 0..1, variation; ribbon: rise (its top over the height), width "
                                                "(against the plan's depth), thickness, twist; shell: supports, rise, edge (the edges' arches), nudge; plate; "
                                                "crumple: amount, fold, billow (0..1), panel (a length), blocks, softness; shards: count, angle, overshoot; "
                                                "capsules: count, size, cores; sweep (one swept volume, ground, walls and roof one surface, rising out of "
                                                "the ground at one end): rise, width, swell, sway, top (the far end's height), twist, toward; peak (a "
                                                "mountain narrowing to a small top): top, sway, twist, toward; cluster (a few volumes in large billowing "
                                                "panels): blocks, variation, billow, twist; any: seed."))},
        {"building", prop("boolean", QStringLiteral("mass: build on the mass (BuildingFromMass): walls on its own surface, windows, its own roof, floors."))},
        {"function", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"auto", "residential", "office", "retail", "public", "mixed", "mixed-office"}}, {"description", QStringLiteral("mass: the building's use (default by the words, else auto; public: a museum, library, cultural centre: 59F's curtain wall).")}}},
        {"structure", prop("string", QStringLiteral("mass: the building's structure: none (default), regular (52C's frame + skin), auto, or a system id."))},
        {"floors", prop("boolean", QStringLiteral("mass: 51A's floors for the area schedule too (default true)."))},
        {"form_style", prop("string", QStringLiteral("mass: card 61D: a form language (id or name, or a mix \"steel-band+crumpled-sheet:0.3\") made into the mass: a pavilion or sculpture of it."))},
        // Card 59G: the facade on the same call (scoring 59G: a client wanted windows on a tall housing tower and had to go to BuildingFromMass).
        {"facade", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"auto", "curtainwall", "windows"}},
                               {"description", QStringLiteral("mass: the building's facade: auto (default: a curtain wall on 10+ storeys, 30 m+, offices, public buildings and "
                                                              "walls that slope, twist or curve; else windows), curtainwall, or windows.")}}},
        {"style", prop("string", QStringLiteral("mass: a library style for the building's storeys, windows and materials (zaha-hadid, frank-gehry, mvrdv ...; find_styles finds them); default the one the words name."))},
        {"stair", prop("object", QStringLiteral("layout with storeys: the stair {\"width\": 1000, \"shape\": \"u\" or \"straight\"}."))},
        {"rule", prop("string", QStringLiteral("name_many: the name with {n}, {nn}, {letter}, {level}, {level_n}, {side}, {use}, {kind}, {old}."))},
        {"order", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"rows", "columns", "x", "-x", "y", "-y", "level", "area", "-area", "id"}}, {"description", QStringLiteral("name_many: the order {n} counts in.")}}},
        {"start", prop("integer", QStringLiteral("name_many: the first number (1)."))},
        {"per_level", prop("boolean", QStringLiteral("name_many: count again on each level."))},
        {"origin", with(point, QStringLiteral("layout: the footprint's corner."))},
        {"size", with(point, QStringLiteral("layout: the footprint's outer size [x, y] (default: from the areas). mass: a rectangle footprint [width, depth] (at=[x, y] its corner)."))},
        {"wall_thickness", prop("number", QStringLiteral("layout: the outer walls (200)."))},
        {"inner_thickness", prop("number", QStringLiteral("layout: the partitions (as the outer walls)."))},
        {"door_height", prop("number", QStringLiteral("layout: the doors (2100)."))},
        {"exit_width", prop("number", QStringLiteral("layout: the doors out (1200)."))},
        {"exits", prop("integer", QStringLiteral("layout: doors out of the corridor's ends (0, 1 or 2; default 2)."))},
        {"entrance", prop("string", QStringLiteral("layout without a corridor: the room with the door out."))},
        {"volumes", prop("boolean", QStringLiteral("layout: each room's solid too ('Room <name>', following its room)."))},
        {"windows", QJsonObject{{"description", QStringLiteral("layout: true or {\"width\", \"height\", \"sill\"}: a window in each room's outside wall.")}}},
    };
}

QJsonArray opsDescribed()
{
    QJsonArray out;
    for (const Op& o : ops())
        out.append(QJsonObject{{"op", QLatin1String(o.name)},
                               {"arguments", QJsonArray::fromStringList(o.args)},
                               {"what", QString::fromUtf8(o.what)},
                               {"example", QJsonObject{{"arguments", QJsonDocument::fromJson(o.example).object()}, {"what_it_does", QString::fromUtf8(o.exampleNote)}}}});
    return out;
}

QString argumentsError(const QJsonObject& a)
{
    const QString name = a.value(QStringLiteral("op")).toString();
    const Op* o = opNamed(name);
    if (!o) return QStringLiteral("error: intent has no op '%1'. Nothing was done.").arg(name);
    QStringList unknown;
    // Card 37E: set takes an object's parameters beside id= too (they join params=; a key the object does not have is
    // refused by set itself, naming the keys it has).
    if (name != u"set")
        for (auto it = a.begin(); it != a.end(); ++it)
            if (it.key() != u"op" && it.key() != u"dry_run" && it.key() != u"name" && !o->args.contains(it.key())) unknown << it.key();
    // name: levels and room take it (any architecture object can be named on making it).
    if (a.contains(QStringLiteral("name")) && !o->args.contains(QStringLiteral("name")) && name != u"walls" && name != u"door" && name != u"window" &&
        name != u"slab" && name != u"stair" && name != u"roof")
        unknown << QStringLiteral("name");
    if (!unknown.isEmpty())
        return QStringLiteral("error: intent op=%1 does not know %2 %3 (its arguments: %4, dry_run; describe_tool name=intent op=%1 shows them with an example). Nothing was done.")
            .arg(name, unknown.size() == 1 ? QStringLiteral("the argument") : QStringLiteral("the arguments"), unknown.join(QStringLiteral(", ")),
                 o->args.join(QStringLiteral(", ")));
    return {};
}

QJsonObject call(const IntentHost& host, const QJsonObject& given)
{
    // Card 58A (batch46 L20): op=openings names its host host=, op=place its object id=: id= is taken as host= here.
    QJsonObject a = given;
    if (a.value(QStringLiteral("op")).toString() == u"openings" && a.contains(QStringLiteral("id")) && !a.contains(QStringLiteral("host"))) {
        a.insert(QStringLiteral("host"), a.value(QStringLiteral("id")));
        a.remove(QStringLiteral("id"));
    }
    if (const QString why = argumentsError(a); !why.isEmpty()) return textResult(why, true);
    const QString name = a.value(QStringLiteral("op")).toString();
    const bool dry = a.value(QStringLiteral("dry_run")).toBool(false);
    const QString label = QStringLiteral("intent %1").arg(name);
    auto sceneNow = [&] {
        QHash<qint64, QJsonObject> rows;
        for (const auto& v : host.ask({{"cmd", "scene"}, {"stamps", true}}).value(QStringLiteral("objects")).toArray()) {
            const QJsonObject r = v.toObject();
            rows.insert(qint64(r.value(QStringLiteral("id")).toDouble()), r);
        }
        return rows;
    };
    const QJsonObject begun = host.ask({{"cmd", "plan"}, {"action", "begin"}, {"mode", dry ? "dry_run" : "run"}, {"steps", 1},
                                        {"summary", QString()}, {"label", label}});
    if (!begun.value(QStringLiteral("ok")).toBool()) return textResult(begun.value(QStringLiteral("error")).toString(QStringLiteral("refused")), true);
    const QHash<qint64, QJsonObject> before = sceneNow();
    QJsonObject args = a;
    args.remove(QStringLiteral("op"));
    args.remove(QStringLiteral("dry_run"));
    const QJsonObject r = host.ask({{"cmd", "arch"}, {"op", name}, {"args", args}});
    const bool ok = r.value(QStringLiteral("ok")).toBool();
    const QString error = r.value(QStringLiteral("error")).toString(QStringLiteral("refused"));
    const QHash<qint64, QJsonObject> after = sceneNow();
    QStringList objects;
    for (auto it = after.begin(); it != after.end(); ++it) {
        const auto was = before.constFind(it.key());
        QStringList size;
        for (const auto& v : it->value(QStringLiteral("size")).toArray()) size << QString::number(v.toDouble(), 'g', 6);
        QString line = QStringLiteral("id %1 %2 %3").arg(it.key()).arg(it->value(QStringLiteral("arch")).toString(it->value(QStringLiteral("kind")).toString()),
                                                                     size.join(QStringLiteral(" x ")));
        const QString nm = it->value(QStringLiteral("name")).toString();
        if (!nm.isEmpty()) line += QStringLiteral(" \"%1\"").arg(nm);
        if (was == before.cend()) objects << QStringLiteral("new: ") + line;
        else if (was->value(QStringLiteral("stamp")) != it->value(QStringLiteral("stamp"))) objects << QStringLiteral("changed: ") + line;
    }
    for (auto it = before.begin(); it != before.end(); ++it)
        if (!after.contains(it.key())) objects << QStringLiteral("removed: id %1 %2").arg(it.key()).arg(it->value(QStringLiteral("kind")).toString());
    std::sort(objects.begin(), objects.end(), [](const QString& x, const QString& y) {
        auto key = [](const QString& s) { return s.section(QLatin1Char(' '), 2, 2).toLongLong(); };
        return key(x) < key(y);
    });
    if (objects.size() > 30) {
        const int n = int(objects.size());
        objects = objects.mid(0, 12) + QStringList{QStringLiteral("... %1 more ...").arg(n - 24)} + objects.mid(n - 12);
    }
    // The undo step's name: what the op made, in a few words ("room 7 Living").
    QString summary = r.value(QStringLiteral("result")).toArray().at(0).toString().section(QLatin1Char(':'), 0, 0).trimmed();
    if (summary.size() > 60) summary = summary.left(57) + QStringLiteral("...");
    const QJsonObject ended = host.ask({{"cmd", "plan"}, {"action", "end"}, {"keep", ok && !dry}, {"steps", 1}, {"summary", summary.isEmpty() ? label : summary},
                                        {"note", ok ? QString() : QStringLiteral("%1 failed: %2").arg(label, error)}});
    QStringList out;
    if (!ok) {
        out << QStringLiteral("error: intent %1: %2").arg(name, error) << QStringLiteral("Nothing was done: the model is as it was.");
        return textResult(out.join(QLatin1Char('\n')), true);
    }
    if (dry)
        out << QStringLiteral("dry run: intent %1 works; done on a copy, the model, the window and the undo history are as they were (a run makes the same ids):").arg(name);
    else
        out << QStringLiteral("intent %1 done as one undo step (%2); undo once takes it back.").arg(name, ended.value(QStringLiteral("undo")).toString(QStringLiteral("[AI] ") + label));
    out << QStringLiteral("result:");
    for (const auto& v : r.value(QStringLiteral("result")).toArray()) out << QStringLiteral("  ") + v.toString();
    const QJsonArray changes = r.value(QStringLiteral("changes")).toArray();
    if (!changes.isEmpty()) {
        out << QStringLiteral("changed (before -> after; the objects' parameters and the building as read_building reads it):");
        for (const auto& v : changes) out << QStringLiteral("  ") + v.toString();
    }
    for (const auto& v : r.value(QStringLiteral("notes")).toArray()) out << QStringLiteral("note: ") + v.toString();
    out << QStringLiteral("objects:");
    if (objects.isEmpty()) out << QStringLiteral("  none new, changed or removed");
    for (const QString& l : objects) out << QStringLiteral("  ") + l;
    return textResult(out.join(QLatin1Char('\n')));
}

const char* const kInstructions =
    "\n\nArchitecture (card 35B): intent builds and changes architecture objects whose parameters stay with them (walls, "
    "rooms, doors, windows, slabs, stairs, roofs on levels): op=levels count= storey_height=; op=walls corners=[[x0, y0], [x1, "
    "y1]] (or points= closed=, or room=) thickness= location=inside; op=room name= at=[x, y] (the space the walls close) or "
    "outline=; op=door between=[\"Living\", \"Hall\"] (or [\"Hall\", \"outside\"], or room= side=S, or wall= along=); op=window "
    "room= side= width= sill=; op=windows side=S wwr=0.3 (or count= / spacing=); op=slab, op=stair from= to= at= direction=, "
    "op=roof type= pitch=; op=set id= params={...} changes any parameter (storey height, wall thickness, window width) and what "
    "hangs on it follows; op=move between=[\"Living\", \"Study\"] target={\"room\": \"Living\", \"area\": 30} (or by=[dx, dy]) "
    "moves a wall and everything joined to it follows; op=delete id= (or between=, or kind=window side=E) deletes objects and "
    "says what went with them and which rooms became one; op=windows side=N wwr=0.25 below the facade's ratio narrows its "
    "windows; op=name_many rule=\"Room {n}\" order=rows names many objects at once. op=layout rooms=[{name, area, "
    "adjacent, connect, orientation, corridor}] size=[x, y] places a whole programme as one arrangement (rooms, walls, doors; "
    "dry_run=true first) and says which requirements are met; plan=L or plan=courtyard, storeys=[{rooms}, {rooms}] with the "
    "stairs aligned. Each answers the areas, risers, window-to-wall ratios it "
    "measured and every number of the building that changed, before -> after; read_building and check building read these "
    "objects directly. Curved and non-orthogonal masses (card 59E-2): op=mass say=\"a tower twisted 30 degrees\" (\"lean 10 "
    "degrees north\", \"a walkable sloped roof\", \"flowing like Hadid\", \"像素堆叠的住宅\") makes the mass as true geometry, "
    "building=true (or \"make it a building\") builds on it; a choice left open is asked back with candidates.";

}  // namespace dnmcp::arch

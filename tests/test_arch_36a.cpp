// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 36A (docs/commands/batch36_gaps.md): the gaps batch 35 left in architecture. The intents that move a wall, delete
// objects and bring a facade's window-to-wall ratio down; stairs joining storeys in the circulation; facade alignment
// storey by storey; layout's L, courtyard and storeys; walls off the X / Y axes read by the way they look.
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <string>

#include "core/ArchRecognize.h"
#include "core/ArchSemantics.h"
#include "core/Boolean.h"
#include "core/Document.h"
#include "core/ObjectInfo.h"
#include "core/arch/ArchIntent.h"
#include "core/arch/ArchObject.h"
#include "testing.h"

namespace {

using dn::arch::intent::Answer;

ON_3dPoint P(double x, double y, double z) { return ON_3dPoint(x, y, z); }

dn::json::Value J(const std::string& text)
{
    auto v = dn::json::parse(text);
    CHECK(v.has_value());
    return v ? *v : dn::json::Value::object();
}

Answer run(dn::Document& doc, const std::string& op, const std::string& args)
{
    doc.beginUndo("intent " + op);
    Answer a = dn::arch::intent::run(doc, op, J(args));
    doc.endUndo();
    if (!a.ok()) std::fprintf(stderr, "  intent %s: %s\n", op.c_str(), a.error.c_str());
    return a;
}

bool has(const std::vector<std::string>& lines, const std::string& part)
{
    for (const auto& l : lines)
        if (l.find(part) != std::string::npos) return true;
    return false;
}

const dn::arch::Room* roomNamed(const dn::arch::BuildingModel& m, const std::string& name)
{
    for (const auto& r : m.rooms)
        if (r.name == name || r.label == name) return &r;
    return nullptr;
}

double areaM2(const dn::arch::BuildingModel& m, const std::string& name)
{
    const dn::arch::Room* r = roomNamed(m, name);
    return r ? r->area * 1e-6 : -1;
}

const dn::arch::Facade* facadeOf(const std::vector<dn::arch::Facade>& fs, const std::string& side)
{
    for (const auto& f : fs)
        if (f.side == side) return &f;
    return nullptr;
}

// The 35D change tasks' house: 14000 x 6000, three rooms in a row, partitions at 5000 and 10000, a door out, doors
// between, windows south (wwr 0.3) and north (wwr 0.4).
void rowHouse(dn::Document& doc, const char* a = "Living", const char* b = "Study", const char* c = "Bedroom")
{
    CHECK(run(doc, "levels", R"({"count": 1, "storey_height": 3000})").ok());
    CHECK(run(doc, "walls", R"({"corners": [[0, 0], [14000, 6000]], "thickness": 200, "location": "inside"})").ok());
    CHECK(run(doc, "walls", R"({"points": [[5000, 200], [5000, 5800]], "thickness": 100})").ok());
    CHECK(run(doc, "walls", R"({"points": [[10000, 200], [10000, 5800]], "thickness": 100})").ok());
    CHECK(run(doc, "room", std::string(R"({"name": ")") + a + R"(", "at": [2500, 3000]})").ok());
    CHECK(run(doc, "room", std::string(R"({"name": ")") + b + R"(", "at": [7500, 3000]})").ok());
    CHECK(run(doc, "room", std::string(R"({"name": ")") + c + R"(", "at": [12000, 3000]})").ok());
    CHECK(run(doc, "door", std::string(R"({"room": ")") + a + R"(", "side": "S", "width": 1000})").ok());
    CHECK(run(doc, "door", std::string(R"({"between": [")") + a + R"(", ")" + b + R"("], "width": 900})").ok());
    CHECK(run(doc, "door", std::string(R"({"between": [")") + b + R"(", ")" + c + R"("], "width": 900})").ok());
    CHECK(run(doc, "windows", R"({"side": "S", "wwr": 0.3, "height": 1500, "sill": 900})").ok());
    CHECK(run(doc, "windows", R"({"side": "N", "wwr": 0.4, "height": 1500, "sill": 900})").ok());
}

int countKind(const dn::Document& doc, dn::arch::Kind k)
{
    int n = 0;
    for (const dn::Object& o : doc.objects()) n += dn::arch::kindOf(o) == k ? 1 : 0;
    return n;
}

// Two storeys of objects: ground Living (west) + Hall (east, door out, the stair), upper Bedroom + Landing; a U stair
// in the Hall up to the Landing, the upper slab.
void twoStoreys(dn::Document& doc)
{
    CHECK(run(doc, "levels", R"({"count": 2, "storey_height": 3300})").ok());
    for (const char* lv : {"Level 1", "Level 2"}) {
        CHECK(run(doc, "walls", std::string(R"({"corners": [[0, 0], [10000, 7000]], "thickness": 200, "location": "inside", "level": ")") + lv + "\"}").ok());
        CHECK(run(doc, "walls", std::string(R"({"points": [[5000, 200], [5000, 6800]], "thickness": 100, "level": ")") + lv + "\"}").ok());
    }
    CHECK(run(doc, "room", R"({"name": "Living", "at": [2500, 3500], "level": "Level 1"})").ok());
    CHECK(run(doc, "room", R"({"name": "Hall", "at": [7500, 3500], "level": "Level 1"})").ok());
    CHECK(run(doc, "room", R"({"name": "Bedroom", "at": [2500, 3500], "level": "Level 2"})").ok());
    CHECK(run(doc, "room", R"({"name": "Landing", "at": [7500, 3500], "level": "Level 2"})").ok());
    CHECK(run(doc, "door", R"({"room": "Hall", "side": "S", "width": 1000, "position": 0.8})").ok());
    CHECK(run(doc, "door", R"({"between": ["Living", "Hall"]})").ok());
    CHECK(run(doc, "door", R"({"between": ["Bedroom", "Landing"]})").ok());
    CHECK(run(doc, "stair", R"({"from": "Level 1", "to": "Level 2", "at": [6800, 1500], "direction": "N", "width": 1000, "shape": "u"})").ok());
    CHECK(run(doc, "slab", R"({"level": "Level 2", "outline": [[0, 0], [10000, 0], [10000, 7000], [0, 7000]], "thickness": 200})").ok());
}

}  // namespace

TEST(arch36a_move_wall)
{
    // a_chg_01: the living room to 30 m2 from the study, by moving the partition between them.
    dn::Document doc;
    rowHouse(doc);
    const auto m0 = dn::arch::recognize(doc, {});
    const double living = areaM2(m0, "Living"), study = areaM2(m0, "Study"), bed = areaM2(m0, "Bedroom");
    const int doors = countKind(doc, dn::arch::Kind::Door);
    Answer a = run(doc, "move", R"({"between": ["Living", "Study"], "target": {"room": "Living", "area": 30}})");
    CHECK(a.ok());
    const auto m1 = dn::arch::recognize(doc, {});
    CHECK(std::abs(areaM2(m1, "Living") - 30) < 0.05);
    CHECK(std::abs((areaM2(m1, "Study") - study) - (living - 30)) < 0.05);  // the study gave what the living room took
    CHECK(std::abs(areaM2(m1, "Bedroom") - bed) < 0.01);
    CHECK(countKind(doc, dn::arch::Kind::Door) == doors && dn::arch::circulation(m1, {}).unreached.empty());
    // The answer: the rooms' areas before -> after.
    CHECK(has(a.changes, "Living area m2: ") && has(a.changes, "-> 30"));
    // The door in the moved wall stayed in it (still between Living and Study).
    bool doorBetween = false;
    for (const auto& op : m1.openings)
        if (op.low.size() + op.high.size() == 2) {
            const auto* r1 = roomNamed(m1, "Living");
            const auto* r2 = roomNamed(m1, "Study");
            const bool l = std::count(op.low.begin(), op.low.end(), r1->id) + std::count(op.high.begin(), op.high.end(), r1->id);
            const bool s = std::count(op.low.begin(), op.low.end(), r2->id) + std::count(op.high.begin(), op.high.end(), r2->id);
            doorBetween = doorBetween || (l && s);
        }
    CHECK(doorBetween);
    // by= and set offset= move it the same way; through= puts its line through a point.
    Answer b = run(doc, "move", R"({"between": ["Living", "Study"], "by": [-500, 0]})");
    CHECK(b.ok());
    CHECK(std::abs(areaM2(dn::arch::recognize(doc, {}), "Living") - (30 - 0.5 * 5.6)) < 0.05);
    dn::ObjectId wall = 0;
    for (const dn::Object& o : doc.objects())
        if (dn::arch::kindOf(o) == dn::arch::Kind::Wall) {
            const dn::Info d = dn::arch::details(doc, o);
            if (const dn::Info* r = d.get("rooms"))
                if (r->get("left") && r->get("right") && (r->get("left")->text == "Living" || r->get("right")->text == "Living") &&
                    (r->get("left")->text == "Study" || r->get("right")->text == "Study"))
                    wall = o.id;
        }
    CHECK(wall != 0);
    Answer c = run(doc, "set", "{\"id\": " + std::to_string(wall) + R"(, "params": {"start": [5000, 200], "end": [5000, 5800]}})");
    CHECK(c.ok());
    CHECK(std::abs(areaM2(dn::arch::recognize(doc, {}), "Living") - living) < 0.05);
    Answer d = run(doc, "move", "{\"id\": " + std::to_string(wall) + R"(, "through": [6000, 3000]})");
    CHECK(d.ok());
    CHECK(std::abs(areaM2(dn::arch::recognize(doc, {}), "Living") - (living + 5.6)) < 0.05);
    // Refused: a target room not beside the wall; nothing to move.
    CHECK(!run(doc, "move", "{\"id\": " + std::to_string(wall) + R"(, "target": {"room": "Bedroom", "area": 20}})").ok());
    CHECK(!run(doc, "move", R"({"between": ["Living", "Bedroom"], "by": [100, 0]})").ok());
}

TEST(arch36a_delete)
{
    // a_chg_02: the wall between Bed 1 and Bed 2 deleted: one room (the larger keeps its name), its door with it.
    dn::Document doc;
    rowHouse(doc, "Living", "Bed 1", "Bed 2");
    const int doors = countKind(doc, dn::arch::Kind::Door), windows = countKind(doc, dn::arch::Kind::Window);
    Answer a = run(doc, "delete", R"({"between": ["Bed 1", "Bed 2"]})");
    CHECK(a.ok());
    CHECK(has(a.lines, "between Bed 1 | Bed 2") || has(a.lines, "between Bed 2 | Bed 1"));
    CHECK(has(a.notes, "one space now"));
    CHECK(has(a.notes, "went with its wall"));
    const auto m = dn::arch::recognize(doc, {});
    CHECK(m.rooms.size() == 2);
    CHECK(countKind(doc, dn::arch::Kind::Door) == doors - 1 && countKind(doc, dn::arch::Kind::Window) == windows);
    const double merged = std::max(areaM2(m, "Bed 1"), areaM2(m, "Bed 2"));
    CHECK(merged > 48.5 && merged < 49.5);
    // a_chg_14: every window on the east facade taken out (none there in this house: add one first).
    CHECK(run(doc, "window", R"({"room": "Bed 1", "side": "E", "width": 1200, "height": 1200, "sill": 900})").ok() ||
          run(doc, "window", R"({"room": "Bed 2", "side": "E", "width": 1200, "height": 1200, "sill": 900})").ok());
    const auto fe = dn::arch::facades(dn::arch::recognize(doc, {}), 50);
    CHECK(facadeOf(fe, "E") && facadeOf(fe, "E")->windows == 1);
    Answer e = run(doc, "delete", R"({"kind": "window", "side": "E"})");
    CHECK(e.ok() && has(e.lines, "1 deleted"));
    const auto fe2 = dn::arch::facades(dn::arch::recognize(doc, {}), 50);
    CHECK(facadeOf(fe2, "E") && facadeOf(fe2, "E")->windows == 0);
    // A room deleted: it is gone (its walls stay); a level holding objects is refused; nothing named: refused.
    Answer r = run(doc, "delete", R"({"id": "Living"})");
    CHECK(r.ok());
    CHECK(dn::arch::recognize(doc, {}).rooms.size() == 1);
    CHECK(!run(doc, "delete", R"({"id": "Level 1"})").ok());
    CHECK(!run(doc, "delete", R"({"id": "Nowhere"})").ok());
}

TEST(arch36a_windows_lower_wwr)
{
    // a_chg_12: the north facade from 0.4 to 0.25, the same windows narrower; the south one as it was.
    dn::Document doc;
    rowHouse(doc);
    const auto f0 = dn::arch::facades(dn::arch::recognize(doc, {}), 50);
    const int north = facadeOf(f0, "N")->windows;
    const double south = facadeOf(f0, "S")->wwr;
    CHECK(std::abs(facadeOf(f0, "N")->wwr - 0.4) < 0.005);
    Answer a = run(doc, "windows", R"({"side": "N", "wwr": 0.25})");
    CHECK(a.ok());
    CHECK(has(a.lines, "narrowed"));
    const auto f1 = dn::arch::facades(dn::arch::recognize(doc, {}), 50);
    CHECK(std::abs(facadeOf(f1, "N")->wwr - 0.25) < 0.003);
    CHECK(facadeOf(f1, "N")->windows == north);
    CHECK(std::abs(facadeOf(f1, "S")->wwr - south) < 1e-6);
    // Lower still with a wide min_width: some taken out, and the answer says which.
    Answer b = run(doc, "windows", R"({"side": "N", "wwr": 0.1, "min_width": 2000})");
    CHECK(b.ok());
    CHECK(has(b.lines, "taken out"));
    const auto f2 = dn::arch::facades(dn::arch::recognize(doc, {}), 50);
    CHECK(std::abs(facadeOf(f2, "N")->wwr - 0.1) < 0.003);
    CHECK(facadeOf(f2, "N")->windows < north);
    // Below what the doors alone make: refused, nothing changed.
    CHECK(!run(doc, "windows", R"({"side": "S", "wwr": 0.01})").ok());
}

TEST(arch36a_stair_in_circulation)
{
    dn::Document doc;
    twoStoreys(doc);
    const auto m = dn::arch::recognize(doc, {});
    const auto c = dn::arch::circulation(m, {});
    CHECK(c.stairs.size() == 1);
    if (c.stairs.size() != 1) return;
    const auto* hall = roomNamed(m, "Hall");
    const auto* landing = roomNamed(m, "Landing");
    const auto* bedroom = roomNamed(m, "Bedroom");
    CHECK(hall && landing && bedroom);
    if (!hall || !landing || !bedroom) return;
    CHECK(c.stairs[0].from == hall->id && c.stairs[0].to == landing->id);
    CHECK(std::abs(c.stairs[0].rise - 3300) < 1);
    // Every room reached: the upper ones by the stair (one step more than the hall), walking up its length.
    CHECK(c.unreached.empty());
    CHECK(c.depth.at(landing->id) == c.depth.at(hall->id) + 1 && c.depth.at(bedroom->id) == c.depth.at(landing->id) + 1);
    CHECK(c.stairs[0].walk > 3000);
    CHECK(c.distance.at(landing->id) > c.distance.at(hall->id) + c.stairs[0].walk * 0.9);
    // check building reach passes on the two storeys.
    dn::arch::BuildingRequirements req;
    req.reach = true;
    std::string err;
    const auto rows = dn::arch::buildingChecks(doc, req, err);
    CHECK(err.empty() && rows.size() == 1 && rows[0].pass);
    // read_building lists the stair.
    dn::arch::BuildingQuery q;
    q.include = {"circulation"};
    const dn::Info info = dn::arch::readBuilding(doc, q);
    const dn::Info* circ = info.get("circulation");
    CHECK(circ && circ->get("stairs") && circ->get("stairs")->list.size() == 1);
    // Without the stair the upper rooms are not reached.
    CHECK(run(doc, "delete", R"({"kind": "stair"})").ok());
    CHECK(dn::arch::circulation(dn::arch::recognize(doc, {}), {}).unreached.size() == 2);
}

TEST(arch36a_facade_storeys)
{
    // a_chg_16: the ground floor's door and window, the upper window off to one side; then moved over the lower one.
    dn::Document doc;
    twoStoreys(doc);
    CHECK(run(doc, "window", R"({"room": "Living", "side": "S", "width": 1500, "height": 1500, "sill": 900, "position": 0.5})").ok());
    Answer up = run(doc, "window", R"({"room": "Bedroom", "side": "S", "width": 1500, "height": 1500, "sill": 900, "position": 0.1})");
    CHECK(up.ok() && !up.made.empty());
    auto fs = dn::arch::facades(dn::arch::recognize(doc, {}), 50);
    const dn::arch::Facade* s = facadeOf(fs, "S");
    CHECK(s && s->windows == 2 && s->doors == 1);
    if (!s) return;
    CHECK(s->aligned == 0 && s->unaligned.size() == 1);  // the upper window has nothing under it
    CHECK(s->storeys.size() == 2);
    if (s->storeys.size() == 2) {
        CHECK(s->storeys[0].openings == 2 && s->storeys[0].rows.size() == 2);  // door (0) and window (900)
        CHECK(s->storeys[1].openings == 1 && s->storeys[1].rows.size() == 1 && std::abs(s->storeys[1].rows[0] - 900) < 1);
    }
    // The ground window's place along its wall, given to the upper one.
    double along = -1;
    for (const dn::Object& o : doc.objects())
        if (dn::arch::kindOf(o) == dn::arch::Kind::Window && o.id != up.made[0]) along = dn::arch::dataOf(o)->facts.num("along", -1);
    CHECK(along > 0);
    CHECK(run(doc, "set", "{\"id\": " + std::to_string(up.made[0]) + ", \"params\": {\"along\": " + std::to_string(along) + "}}").ok());
    fs = dn::arch::facades(dn::arch::recognize(doc, {}), 50);
    s = facadeOf(fs, "S");
    CHECK(s && s->aligned == 1 && s->unaligned.empty());  // the door beside the ground window does not count against it
}

TEST(arch36a_layout_shapes)
{
    // L: five rooms in a chain round two wings; courtyard: six round a court. Every room reached, areas near asked.
    for (const char* plan : {"L", "courtyard"}) {
        dn::Document doc;
        const bool court = std::string(plan) == "courtyard";
        std::string rooms = R"([{"name": "Hall", "area": 12}, {"name": "Living", "area": 30}, {"name": "Kitchen", "area": 14}, {"name": "Study", "area": 12}, {"name": "Bed", "area": 16}])";
        if (court) rooms = R"([{"name": "Hall", "area": 14}, {"name": "Living", "area": 30}, {"name": "Kitchen", "area": 16}, {"name": "Study", "area": 14}, {"name": "Bed 1", "area": 18}, {"name": "Bed 2", "area": 18}])";
        Answer a = run(doc, "layout", std::string(R"({"plan": ")") + plan + R"(", "rooms": )" + rooms + R"(, "windows": true})");
        CHECK(a.ok());
        CHECK(has(a.lines, court ? "courtyard: four wings" : "L: a south wing"));
        CHECK(has(a.lines, "met:"));
        const auto m = dn::arch::recognize(doc, {});
        CHECK(m.rooms.size() == (court ? 6u : 5u));
        const auto c = dn::arch::circulation(m, {});
        CHECK(c.unreached.empty() && c.exits == 1);
        for (const auto& o : dn::arch::outlooks(m)) {
            CHECK(o.daylight);
            if (!o.daylight) {
                std::fprintf(stderr, "  %s: no daylight in room %llu\n", plan, (unsigned long long)o.room);
                for (const auto& l : a.lines) std::fprintf(stderr, "  %s\n", l.c_str());
                for (const auto& l : a.notes) std::fprintf(stderr, "  note %s\n", l.c_str());
            }
        }
        if (has(a.lines, "NOT met")) for (const auto& l : a.lines) std::fprintf(stderr, "  %s\n", l.c_str());
        double total = 0;
        for (const auto& r : m.rooms) total += r.area * 1e-6;
        CHECK(total > (court ? 100 : 80));
        if (court) {
            // The court is open: a closed ring of walls round it with no room in it.
            CHECK(countKind(doc, dn::arch::Kind::Wall) >= 8 + 6);
        } else {
            CHECK(countKind(doc, dn::arch::Kind::Wall) == 6 + 4);
        }
    }
    // A corridor with plan=L is refused.
    dn::Document doc;
    CHECK(!run(doc, "layout", R"({"plan": "L", "rooms": [{"name": "Corridor", "corridor": true}, {"name": "A"}, {"name": "B"}]})").ok());
}

TEST(arch36a_layout_storeys)
{
    // Two storeys on one footprint, the stair room at the same place, a stair up, the upper slab; the upper rooms reached.
    dn::Document doc;
    Answer a = run(doc, "layout", R"({"size": [12000, 8000], "storeys": [
        {"rooms": [{"name": "Hall", "area": 12, "stair": true, "connect": ["outside"]}, {"name": "Living", "area": 30}, {"name": "Kitchen", "area": 14}]},
        {"rooms": [{"name": "Landing", "area": 10, "stair": true}, {"name": "Bed 1", "area": 16}, {"name": "Bed 2", "area": 14}, {"name": "Bath", "area": 6}]}],
        "windows": true})");
    CHECK(a.ok());
    CHECK(has(a.lines, "stair ") && has(a.lines, "slab "));
    CHECK(!has(a.lines, "NOT met: every room reached"));
    CHECK(countKind(doc, dn::arch::Kind::Level) == 2 && countKind(doc, dn::arch::Kind::Stair) == 1 && countKind(doc, dn::arch::Kind::Slab) == 1);
    const auto m = dn::arch::recognize(doc, {});
    CHECK(m.rooms.size() == 7);
    const auto c = dn::arch::circulation(m, {});
    CHECK(c.unreached.empty() && c.exits >= 1);
    CHECK(c.stairs.size() == 1);
    if (c.stairs.size() == 1) {
        const auto* hall = roomNamed(m, "Hall");
        const auto* landing = roomNamed(m, "Landing");
        CHECK(hall && landing && c.stairs[0].from == hall->id && c.stairs[0].to == landing->id);
    }
    // The same name on two storeys is refused.
    dn::Document d2;
    CHECK(!run(d2, "layout", R"({"storeys": [{"rooms": [{"name": "A", "area": 12}, {"name": "B", "area": 12}]}, {"rooms": [{"name": "A", "area": 12}]}]})").ok());
}

TEST(arch36a_angled_walls)
{
    // A house turned 30 degrees: its walls look SE, NE, NW, SW; a window in the south-east wall is on the SE facade and
    // its room looks SE.
    dn::Document doc;
    const double c30 = std::cos(ON_PI / 6), s30 = std::sin(ON_PI / 6);
    auto R = [&](double x, double y) { return "[" + std::to_string(x * c30 - y * s30) + ", " + std::to_string(x * s30 + y * c30) + "]"; };
    CHECK(run(doc, "levels", R"({"count": 1, "storey_height": 3000})").ok());
    CHECK(run(doc, "walls", "{\"points\": [" + R(0, 0) + ", " + R(10000, 0) + ", " + R(10000, 6000) + ", " + R(0, 6000) + R"(], "closed": true, "thickness": 200, "location": "inside"})").ok());
    CHECK(run(doc, "room", "{\"name\": \"Living\", \"at\": " + R(5000, 3000) + "}").ok());
    CHECK(run(doc, "window", R"({"room": "Living", "side": "SE", "width": 2000, "height": 1500, "sill": 900})").ok());
    CHECK(run(doc, "door", R"({"room": "Living", "side": "NW", "width": 1000})").ok());
    const auto m = dn::arch::recognize(doc, {});
    CHECK(m.openings.size() == 2);
    for (const auto& op : m.openings) CHECK(op.angled && (op.facing == "SE" || op.facing == "NW"));
    const auto fs = dn::arch::facades(m, 50);
    const dn::arch::Facade* se = facadeOf(fs, "SE");
    CHECK(se && se->windows == 1 && se->wallArea > 20e6 && se->wwr > 0.05);
    for (const char* main : {"N", "E", "S", "W"}) CHECK(facadeOf(fs, main) && facadeOf(fs, main)->windows == 0 && facadeOf(fs, main)->wallArea == 0);
    const auto outs = dn::arch::outlooks(m);
    CHECK(outs.size() == 1 && outs[0].daylight && outs[0].sides == "NWSE");
    CHECK(outs[0].crossVent);  // SE and NW are opposite
    CHECK(dn::arch::circulation(m, {}).unreached.empty());

    // The same wall as plain geometry (a box less its hole, turned 30 degrees) with a room solid: the hole is found and
    // looks SE.
    dn::Document plain;
    ON_3dPoint w0[8] = {P(0, -200, 0), P(10000, -200, 0), P(10000, 0, 0), P(0, 0, 0), P(0, -200, 3000), P(10000, -200, 3000), P(10000, 0, 3000), P(0, 0, 3000)};
    std::unique_ptr<ON_Brep> wall(ON_BrepBox(w0));
    ON_3dPoint h0[8] = {P(4000, -300, 900), P(6000, -300, 900), P(6000, 100, 900), P(4000, 100, 900),
                        P(4000, -300, 2400), P(6000, -300, 2400), P(6000, 100, 2400), P(4000, 100, 2400)};
    std::unique_ptr<ON_Brep> hole(ON_BrepBox(h0));
    dn::BooleanResult br = dn::booleanSets({wall.get()}, {hole.get()}, dn::BooleanOp::Difference, plain.absoluteTolerance());
    CHECK(br.error.empty() && br.breps.size() == 1);
    if (br.breps.empty()) return;
    ON_Xform turn;
    turn.Rotation(ON_PI / 6, ON_3dVector::ZAxis, ON_3dPoint::Origin);
    br.breps.front()->Transform(turn);
    plain.add(*br.breps.front());
    ON_3dPoint r0[8] = {P(0, 0, 0), P(10000, 0, 0), P(10000, 6000, 0), P(0, 6000, 0), P(0, 0, 3000), P(10000, 0, 3000), P(10000, 6000, 3000), P(0, 6000, 3000)};
    std::unique_ptr<ON_Brep> room(ON_BrepBox(r0));
    room->Transform(turn);
    plain.setObjectName(plain.add(*room), "Room Living");
    const auto mp = dn::arch::recognize(plain, {});
    CHECK(mp.source == "geometry" && mp.openings.size() == 1);
    if (mp.openings.size() == 1) {
        const auto& op = mp.openings[0];
        CHECK(op.angled && op.facing == "SE" && !op.door);
        CHECK(std::abs(op.width - 2000) < 1 && std::abs(op.sill - 900) < 1 && std::abs(op.height - 1500) < 1);
        CHECK(op.low.size() + op.high.size() == 1);  // the room on one side, outside on the other
    }
    const auto pf = dn::arch::facades(mp, 50);
    CHECK(facadeOf(pf, "SE") && facadeOf(pf, "SE")->windows == 1);
}

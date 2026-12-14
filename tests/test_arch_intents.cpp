// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 35B (docs/commands/arch_objects_semantics.md): architecture objects read by 35C's semantics through the provider
// (the same numbers as the same plan built of plain solids), the intent ops (doors between rooms, windows by wwr, set,
// batch naming, room volumes) and layout (the 11-room double-corridor plan of a_circ_02, and a small house).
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
#include "core/arch/ArchLayout.h"
#include "core/arch/ArchObject.h"
#include "testing.h"

namespace {

using dn::arch::intent::Answer;

ON_3dPoint P(double x, double y, double z) { return ON_3dPoint(x, y, z); }

std::unique_ptr<ON_Brep> box(const ON_3dPoint& lo, const ON_3dPoint& hi)
{
    ON_3dPoint c[8] = {P(lo.x, lo.y, lo.z), P(hi.x, lo.y, lo.z), P(hi.x, hi.y, lo.z), P(lo.x, hi.y, lo.z),
                       P(lo.x, lo.y, hi.z), P(hi.x, lo.y, hi.z), P(hi.x, hi.y, hi.z), P(lo.x, hi.y, hi.z)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}

dn::json::Value J(const std::string& text)
{
    auto v = dn::json::parse(text);
    CHECK(v.has_value());
    return v ? *v : dn::json::Value::object();
}

// One op in its own undo step (as the window does it).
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
        if (r.name == name) return &r;
    return nullptr;
}

// The small house of objects: two rooms, a door between, a door out, a north window.
void objectHouse(dn::Document& doc)
{
    CHECK(run(doc, "levels", R"({"count": 1, "storey_height": 3000})").ok());
    CHECK(run(doc, "walls", R"({"corners": [[0, 0], [10000, 6000]], "thickness": 200, "location": "inside"})").ok());
    CHECK(run(doc, "walls", R"({"points": [[4000, 0], [4000, 6000]], "thickness": 200})").ok());
    CHECK(run(doc, "room", R"({"name": "Living", "at": [2000, 3000]})").ok());
    CHECK(run(doc, "room", R"({"name": "Bed", "at": [7000, 3000]})").ok());
    CHECK(run(doc, "door", R"({"between": ["Living", "Bed"]})").ok());
    CHECK(run(doc, "door", R"({"room": "Living", "side": "S", "width": 1000})").ok());
    CHECK(run(doc, "window", R"({"room": "Bed", "side": "N", "width": 1500, "height": 1200, "sill": 900})").ok());
}

}  // namespace

TEST(arch_provider_matches_plain_geometry)
{
    dn::Document objects;
    objectHouse(objects);
    const dn::arch::BuildingModel mo = dn::arch::recognize(objects, {});
    CHECK(mo.source == "objects");
    CHECK(mo.rooms.size() == 2 && mo.openings.size() == 3 && mo.levels.size() == 1);
    for (const auto& op : mo.openings) CHECK(op.object != 0);
    // The same plan of plain solids, as the 33E tasks build it: one wall box less the rooms and the openings' cutters.
    dn::Document plain;
    std::unique_ptr<ON_Brep> outer = box(P(0, 0, 0), P(10000, 6000, 3000));
    std::vector<std::unique_ptr<ON_Brep>> cutters;
    for (const auto& r : mo.rooms) cutters.push_back(box(P(r.box.m_min.x, r.box.m_min.y, -10), P(r.box.m_max.x, r.box.m_max.y, 3010)));
    for (const auto& op : mo.openings) {
        ON_3dPoint lo, hi;
        lo[op.axis] = op.through[0] - 10, hi[op.axis] = op.through[1] + 10;
        lo[1 - op.axis] = op.along[0], hi[1 - op.axis] = op.along[1];
        lo.z = op.door ? -10 : op.sill, hi.z = op.head;
        cutters.push_back(box(lo, hi));
    }
    std::vector<const ON_Brep*> second;
    for (const auto& c : cutters) second.push_back(c.get());
    dn::BooleanResult br = dn::booleanSets({outer.get()}, second, dn::BooleanOp::Difference, plain.absoluteTolerance());
    CHECK(br.error.empty() && br.breps.size() == 1);
    if (br.breps.empty()) return;
    plain.add(*br.breps.front());
    for (const auto& r : mo.rooms) {
        const dn::ObjectId id = plain.add(*box(P(r.box.m_min.x, r.box.m_min.y, 0), P(r.box.m_max.x, r.box.m_max.y, 3000)));
        plain.setObjectName(id, r.name);
    }
    const dn::arch::BuildingModel mg = dn::arch::recognize(plain, {});
    CHECK(mg.source == "geometry");
    CHECK(mg.rooms.size() == 2 && mg.openings.size() == 3);
    // Rooms: areas, sizes, levels.
    for (const auto& r : mo.rooms) {
        const dn::arch::Room* g = roomNamed(mg, r.name);
        CHECK(g != nullptr);
        if (!g) continue;
        CHECK(std::abs(r.area - g->area) < 1e-3 * r.area);
        CHECK(std::abs(r.shortSide - g->shortSide) < 1 && std::abs(r.longSide - g->longSide) < 1 && std::abs(r.height - g->height) < 1);
    }
    CHECK(std::abs(mo.levels[0].height - mg.levels[0].height) < 1);
    // Circulation: the same rooms reached, depths, walking distances and exits.
    const auto co = dn::arch::circulation(mo, {}), cg = dn::arch::circulation(mg, {});
    CHECK(co.exits == 1 && cg.exits == 1 && co.unreached.empty() && cg.unreached.empty());
    for (const auto& r : mo.rooms) {
        const dn::arch::Room* g = roomNamed(mg, r.name);
        if (!g) continue;
        CHECK(co.depth.at(r.id) == cg.depth.at(g->id));
        CHECK(std::abs(co.distance.at(r.id) - cg.distance.at(g->id)) < 1);
    }
    // Outlook and facades: daylight, sides, window-to-wall ratio per side.
    auto outlookOf = [](const dn::arch::BuildingModel& m, const std::string& name) {
        for (const auto& o : dn::arch::outlooks(m))
            if (const dn::arch::Room* r = roomNamed(m, name); r && r->id == o.room) return o;
        return dn::arch::Outlook{};
    };
    for (const char* n : {"Room Living", "Room Bed"}) {
        const auto a = outlookOf(mo, n), b = outlookOf(mg, n);
        CHECK(a.sides == b.sides && a.daylight == b.daylight && std::abs(a.windowArea - b.windowArea) < 1);
    }
    CHECK(outlookOf(mo, "Room Bed").daylight && outlookOf(mo, "Room Bed").sides == "N" && outlookOf(mo, "Room Living").sides == "S");
    const auto fo = dn::arch::facades(mo, 50), fg = dn::arch::facades(mg, 50);
    CHECK(fo.size() == fg.size());
    for (size_t i = 0; i < std::min(fo.size(), fg.size()); ++i) {
        CHECK(fo[i].side == fg[i].side);
        CHECK(std::abs(fo[i].wallArea - fg[i].wallArea) < 1e-4 * std::max(1.0, fg[i].wallArea));
        CHECK(std::abs(fo[i].wwr - fg[i].wwr) < 1e-6 && fo[i].windows == fg[i].windows && fo[i].doors == fg[i].doors);
    }
    // Adjacency: the door between them on both.
    const auto ao = dn::arch::adjacency(mo), ag = dn::arch::adjacency(mg);
    CHECK(ao.size() == 1 && ag.size() == 1);
    if (ao.size() == 1 && ag.size() == 1) CHECK(ao[0].doors.size() == 1 && ag[0].doors.size() == 1);
    // check building on the objects: reach and the area requirement.
    dn::arch::BuildingRequirements req;
    req.reach = true;
    req.area["Living"] = dn::arch::Range{20.0, std::nullopt};
    std::string err;
    const auto rows = dn::arch::buildingChecks(objects, req, err);
    CHECK(err.empty() && rows.size() == 2);
    for (const auto& r : rows) CHECK(r.pass);
    // Ids given (the judge's way): the plain room solids with the object walls read together.
    dn::arch::RecognizeOptions only;
    for (const dn::Object& o : objects.objects())
        if (dn::arch::kindOf(o) == dn::arch::Kind::Wall) only.walls.push_back(o.id);
    const auto mw = dn::arch::recognize(objects, only);
    CHECK(mw.source == "objects" && mw.walls.size() == 5 && mw.openings.size() == 3);
}

TEST(arch_intents_doors_windows_set_names)
{
    dn::Document doc;
    objectHouse(doc);
    // A door between rooms that share no wall is refused, saying why; nothing half-made.
    Answer bad = run(doc, "door", R"({"between": ["Bed", "outside"], "width": 20000})");
    CHECK(!bad.ok() && bad.error.find("no room") != std::string::npos);
    // Windows on the whole south side to a window-to-wall ratio of 0.3.
    Answer w = run(doc, "windows", R"({"side": "S", "wwr": 0.3, "height": 1500, "sill": 900})");
    CHECK(w.ok() && !w.made.empty());
    {
        const auto m = dn::arch::recognize(doc, {});
        for (const auto& f : dn::arch::facades(m, 50))
            if (f.side == "S") {
                CHECK(std::abs(f.wwr - 0.3) < 0.005);
            }
    }
    CHECK(has(w.changes, "S facade wwr: "));
    // set: the storey height; what moved is said before -> after.
    Answer s = run(doc, "set", R"({"id": "Level 1", "params": {"storey_height": 3300}})");
    CHECK(s.ok());
    CHECK(has(s.changes, "storey_height: 3000 -> 3300"));
    CHECK(has(s.changes, "S facade wwr: "));  // the facade grew, the windows did not
    // set by kind: every wall 250 thick; the rooms shrink and the answer says so.
    Answer t = run(doc, "set", R"({"kind": "wall", "params": {"thickness": 250}})");
    CHECK(t.ok() && has(t.changes, "Room Living area m2: "));
    // Batch naming: the rooms by rows (north to south, west to east): Living is west.
    Answer n = run(doc, "name_many", R"({"kind": "room", "rule": "Room {n}", "order": "x"})");
    CHECK(n.ok() && n.lines.size() == 3);
    CHECK(has(n.lines, "Living -> Room 1") && has(n.lines, "Bed -> Room 2"));
    // Windows by level number: {level_n}.
    Answer nw = run(doc, "name_many", R"({"kind": "window", "rule": "W{level_n}", "order": "x"})");
    CHECK(nw.ok() && has(nw.lines, "-> W101"));
    // Unknown placeholders are refused before anything is renamed.
    CHECK(!run(doc, "name_many", R"({"kind": "room", "rule": "R{colour}"})").ok());
}

TEST(arch_room_volume_follows)
{
    dn::Document doc;
    objectHouse(doc);
    Answer v = run(doc, "room", R"({"name": "Store", "corners": [[12000, 0], [15000, 3000]], "walls": {"thickness": 200}, "volume": true})");
    CHECK(v.ok());
    dn::ObjectId vol = 0, store = 0;
    for (const dn::Object& o : doc.objects()) {
        if (o.name == "Room Store") vol = o.id;
        if (o.name == "Store") store = o.id;
    }
    CHECK(vol && store);
    if (!vol || !store) return;
    CHECK(std::abs(dn::objectBox(doc, *doc.find(vol)).m_max.z - 3000) < 1);
    // The provider reads the room once (its volume is the room's).
    const auto m = dn::arch::recognize(doc, {});
    int stores = 0;
    for (const auto& r : m.rooms)
        if (r.label == "Store") ++stores;
    CHECK(stores == 1);
    // The storey grows: the volume follows in the same step.
    CHECK(run(doc, "set", R"({"id": "Level 1", "params": {"storey_height": 3500}})").ok());
    CHECK(std::abs(dn::objectBox(doc, *doc.find(vol)).m_max.z - 3500) < 1);
    // Renamed: the volume too. Deleted: the volume goes.
    CHECK(run(doc, "set", R"({"id": "Store", "params": {"name": "Pantry"}})").ok());
    CHECK(doc.find(vol) && doc.find(vol)->name == "Room Pantry");
    doc.beginUndo("Delete");
    doc.remove(store);
    doc.endUndo();
    CHECK(!doc.find(vol));
}

TEST(arch_layout_double_corridor)
{
    // a_circ_02: an office floor 30000 x 14000, a corridor 2000 wide the whole length with an exit at each end, 10
    // offices of at least 12 m2 each opening onto it; room volumes for the judge.
    dn::Document doc;
    std::string rooms = R"([{"name": "Corridor", "corridor": true, "width": 2000})";
    for (int i = 1; i <= 10; ++i) rooms += R"(, {"name": "Office )" + std::to_string(i) + R"(", "area": 12, "connect": ["Corridor"]})";
    rooms += "]";
    const std::string args = R"({"size": [30000, 14000], "rooms": )" + rooms + R"(, "exits": 2, "exit_width": 1300, "volumes": true})";
    Answer a = run(doc, "layout", args);
    CHECK(a.ok());
    CHECK(has(a.lines, "met") && !has(a.lines, "NOT met"));
    const auto m = dn::arch::recognize(doc, {});
    CHECK(m.source == "objects" && m.rooms.size() == 11);
    const dn::arch::Room* c = roomNamed(m, "Room Corridor");
    CHECK(c && std::abs(c->shortSide - 2000) < 1 && c->longSide >= 29000);
    int offices = 0;
    for (const auto& r : m.rooms)
        if (r.label.rfind("Office", 0) == 0) {
            ++offices;
            CHECK(r.area >= 12e6);
        }
    CHECK(offices == 10);
    const auto circ = dn::arch::circulation(m, {});
    CHECK(circ.unreached.empty() && circ.exits == 2);
    int doors = 0;
    for (const auto& op : m.openings) doors += op.door ? 1 : 0;
    CHECK(doors == 12);
    // The volumes: 11 closed solids named Room ..., 3000 high.
    int vols = 0;
    for (const dn::Object& o : doc.objects())
        if (!dn::arch::isArch(o) && o.name.rfind("Room ", 0) == 0) {
            ++vols;
            const ON_Brep* b = ON_Brep::Cast(o.geometry.get());
            CHECK(b && b->IsSolid());
            CHECK(std::abs(dn::objectBox(doc, *doc.find(o.id)).m_max.z - 3000) < 1);
        }
    CHECK(vols == 11);
    // The judge's way: walls given (those with openings), rooms the volumes.
    dn::arch::RecognizeOptions o;
    for (const dn::Object& x : doc.objects()) {
        if (dn::arch::kindOf(x) == dn::arch::Kind::Wall || dn::arch::kindOf(x) == dn::arch::Kind::Door) o.walls.push_back(x.id);
        if (!dn::arch::isArch(x) && x.name.rfind("Room ", 0) == 0) o.rooms.push_back(x.id);
    }
    const auto mj = dn::arch::recognize(doc, o);
    const auto cj = dn::arch::circulation(mj, {});
    CHECK(mj.rooms.size() == 11 && cj.unreached.empty() && cj.exits == 2);
}

TEST(arch_layout_house)
{
    // No corridor: a hall with the door out, rooms reached through doors; orientation and adjacency checked.
    dn::Document doc;
    Answer a = run(doc, "layout", R"({"rooms": [
        {"name": "Hall", "area": 8, "connect": ["outside", "Living"]},
        {"name": "Living", "area": 25, "orientation": "S", "adjacent": ["Kitchen"]},
        {"name": "Kitchen", "area": 10, "connect": ["Living"]},
        {"name": "Bed", "area": 14, "orientation": "N"}], "windows": true})");
    CHECK(a.ok());
    CHECK(!has(a.lines, "NOT met"));
    const auto m = dn::arch::recognize(doc, {});
    CHECK(m.rooms.size() == 4);
    CHECK(dn::arch::circulation(m, {}).unreached.empty());
    for (const auto& r : m.rooms) CHECK(r.area >= 0.97 * (r.label == "Living" ? 25e6 : r.label == "Bed" ? 14e6 : r.label == "Kitchen" ? 10e6 : 8e6));
    // Every room has its window.
    for (const auto& o : dn::arch::outlooks(m)) CHECK(o.daylight);
    // A programme naming a room it does not have is refused.
    CHECK(!run(doc, "layout", R"({"rooms": [{"name": "A", "connect": ["B"]}]})").ok());
}

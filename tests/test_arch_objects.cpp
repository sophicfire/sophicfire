// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 35A (docs/commands/arch_objects_semantics.md): architecture objects. Parameters to geometry, what follows a
// change (levels, walls moved and deleted, rooms, doors), the file, undo, copies, and the commands.
#include <cmath>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Meshing.h"
#include "core/ObjectInfo.h"
#include "core/arch/ArchObject.h"
#include "testing.h"

namespace {

using dn::arch::Kind;
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

double volume(const ON_Geometry* g)
{
    const ON_Brep* b = ON_Brep::Cast(g);
    if (!b) return 0;
    dn::MeshSettings s;
    s.maxDeviation = 0.01;
    s.maxAngle = 10;
    const dn::DisplayMesh m = dn::meshBrep(*b, s);
    double v = 0;
    auto tri = [&](int i, int j, int k) {
        v += ON_3dVector(m.vertices[size_t(i)]) * ON_CrossProduct(ON_3dVector(m.vertices[size_t(j)]), ON_3dVector(m.vertices[size_t(k)])) / 6;
    };
    for (const auto& f : m.faces) {
        tri(f[0], f[1], f[2]);
        if (f[2] != f[3]) tri(f[0], f[2], f[3]);
    }
    return std::abs(v);
}
bool near(double a, double b, double rel = 2e-3) { return std::abs(a - b) <= rel * std::max(1.0, std::abs(b)); }
double fact(const dn::Document& doc, dn::ObjectId id, const char* k)
{
    const dn::Object* o = doc.find(id);
    const auto d = o ? dn::arch::dataOf(*o) : std::nullopt;
    return d ? d->facts.num(k, -1) : -1;
}
double param(const dn::Document& doc, dn::ObjectId id, const char* k)
{
    const dn::Object* o = doc.find(id);
    const auto d = o ? dn::arch::dataOf(*o) : std::nullopt;
    return d ? d->params.num(k, -1) : -1;
}
dn::json::Value J(const char* text)
{
    auto v = dn::json::parse(text);
    return v ? *v : dn::json::Value::object();
}
std::vector<dn::ObjectId> ofKind(const dn::Document& doc, Kind k)
{
    std::vector<dn::ObjectId> out;
    for (const auto& o : doc.objects())
        if (dn::arch::kindOf(o) == k) out.push_back(o.id);
    return out;
}
ON_BoundingBox box(const dn::Document& doc, dn::ObjectId id) { return dn::objectBox(doc, *doc.find(id)); }
// Moves an object as Move does: its geometry transformed, in an undo step of its own.
void moveBy(dn::Document& doc, dn::ObjectId id, const ON_3dVector& v)
{
    doc.beginUndo("Move");
    const dn::Object* o = doc.find(id);
    std::unique_ptr<ON_Geometry> g(o->geometry->Duplicate());
    ON_Xform xf = ON_Xform::TranslationTransformation(v);
    g->Transform(xf);
    doc.replace(id, *g, &xf);
    doc.endUndo();
}

// A 10 x 6 m house of four 200 walls (centre lines on the rectangle), two levels.
struct House {
    dn::Document doc;
    std::vector<dn::ObjectId> levels, walls;
    House()
    {
        doc.beginUndo("setup");
        levels = dn::arch::addLevels(doc, 3, 0, 3000);
        walls = dn::arch::addWalls(doc, {P(0, 0), P(10000, 0), P(10000, 6000), P(0, 6000)}, true, J("{\"thickness\": 200}"));
        doc.endUndo();
    }
};

}  // namespace

TEST(arch_levels_and_walls)
{
    House h;
    CHECK(h.levels.size() == 3 && h.walls.size() == 4);
    CHECK(near(param(h.doc, h.levels[1], "elevation"), 3000) && near(param(h.doc, h.levels[2], "elevation"), 6000));
    CHECK(h.doc.find(h.levels[0])->name == "Level 1");
    // Mitred corners: each wall's volume is its centre line's length x thickness x height.
    for (size_t i = 0; i < 4; ++i) {
        const dn::Object* o = h.doc.find(h.walls[i]);
        const ON_Brep* b = ON_Brep::Cast(o->geometry.get());
        CHECK(b && b->IsValid() && b->IsSolid());
        const double L = i % 2 == 0 ? 10000 : 6000;
        CHECK(near(volume(o->geometry.get()), L * 200 * 3000));
        CHECK(near(fact(h.doc, h.walls[i], "height"), 3000));
    }
    const dn::Info d = dn::arch::details(h.doc, *h.doc.find(h.walls[0]));
    CHECK(d.get("joins") && d.get("joins")->get("start")->text.rfind("corner", 0) == 0);
    // Not a level that is there: refused.
    std::string why;
    CHECK(dn::arch::addWalls(h.doc, {P(0, 0), P(100, 0)}, false, J("{\"level\": \"Level 9\"}"), &why).empty() && !why.empty());
    CHECK(dn::arch::create(h.doc, Kind::Wall, J("{\"colour\": 3}"), {P(0, 0), P(1, 0)}, &why) == 0 && why.find("colour") != std::string::npos);
}

TEST(arch_rooms_doors_and_moving_a_wall)
{
    House h;
    auto& doc = h.doc;
    doc.beginUndo("rooms");
    const auto part = dn::arch::addWalls(doc, {P(4000, 0), P(4000, 6000)}, false, J("{}"));
    const dn::ObjectId living = dn::arch::addRoomAt(doc, P(2000, 3000), J("{\"name\": \"Living\", \"use\": \"living\"}"));
    const dn::ObjectId bed = dn::arch::addRoomAt(doc, P(7000, 3000), J("{\"name\": \"Bedroom\"}"));
    doc.endUndo();
    CHECK(part.size() == 1 && living && bed);
    // T joins: the partition stops at the outer walls' inner faces.
    CHECK(near(fact(doc, living, "area"), 3800.0 * 5800) && near(fact(doc, bed, "area"), 5800.0 * 5800));
    CHECK(near(fact(doc, living, "clear_height"), 3000));
    // A door in the partition: cut through it, between the two rooms.
    doc.beginUndo("door");
    const double before = volume(doc.find(part[0])->geometry.get());
    const dn::ObjectId door = dn::arch::addOpening(doc, Kind::Door, part[0], J("{\"along\": 3000}"), std::nullopt);
    doc.endUndo();
    CHECK(door != 0);
    CHECK(near(before - volume(doc.find(part[0])->geometry.get()), 900.0 * 2100 * 200, 5e-3));
    const dn::Info dd = dn::arch::details(doc, *doc.find(door));
    CHECK(dd.get("connects") && dd.get("connects")->list.size() == 2);
    if (dd.get("connects") && dd.get("connects")->list.size() == 2)
        CHECK((dd.get("connects")->list[0].text == "Living") != (dd.get("connects")->list[1].text == "Living"));
    // A window in an outer wall looks outside.
    doc.beginUndo("window");
    const dn::ObjectId win = dn::arch::addOpening(doc, Kind::Window, h.walls[0], J("{}"), P(2000, 0, 0));
    doc.endUndo();
    CHECK(win && dn::arch::details(doc, *doc.find(win)).get("facing")->text == "south");
    // Move the partition 1 m east: the rooms' areas follow, the door stays in it (same distance along it).
    const size_t steps = doc.undoCount();
    moveBy(doc, part[0], ON_3dVector(1000, 0, 0));
    CHECK(doc.undoCount() == steps + 1);
    CHECK(near(fact(doc, living, "area"), 4800.0 * 5800) && near(fact(doc, bed, "area"), 4800.0 * 5800));
    CHECK(near(param(doc, door, "along"), 3000));
    const ON_BoundingBox db = box(doc, door);
    CHECK(std::abs(db.Center().x - 5000) < 1 && std::abs(db.Center().y - 3000) < 1);
    // One undo takes all of it back.
    doc.undo();
    CHECK(near(fact(doc, living, "area"), 3800.0 * 5800));
    CHECK(std::abs(box(doc, door).Center().x - 4000) < 1);
    doc.redo();
    // Move the door along its wall: it slides (it does not leave the wall).
    moveBy(doc, door, ON_3dVector(300, 1000, 0));
    CHECK(near(param(doc, door, "along"), 4000));
    CHECK(std::abs(box(doc, door).Center().x - 5000) < 1);
    // Delete the partition: its door goes with it and the two rooms are one.
    doc.beginUndo("Delete");
    doc.remove(part[0]);
    doc.endUndo();
    CHECK(!doc.find(door));
    CHECK((doc.find(living) != nullptr) != (doc.find(bed) != nullptr));
    const dn::ObjectId kept = doc.find(living) ? living : bed;
    CHECK(near(fact(doc, kept, "area"), 9800.0 * 5800));
    doc.undo();
    CHECK(doc.find(door) && doc.find(living) && doc.find(bed));
}

TEST(arch_storey_height_propagates)
{
    House h;
    auto& doc = h.doc;
    doc.beginUndo("more");
    const dn::ObjectId win = dn::arch::addOpening(doc, Kind::Window, h.walls[1], J("{\"sill\": 900}"), std::nullopt);
    const dn::ObjectId stair = dn::arch::create(doc, Kind::Stair, J("{\"width\": 1000}"), {P(1000, 1000), P(4000, 1000)});
    const dn::ObjectId slab = dn::arch::create(doc, Kind::Slab, J("{\"level\": \"Level 2\"}"), {P(0, 0), P(10000, 0), P(10000, 6000), P(0, 6000)});
    const auto upper = dn::arch::addWalls(doc, {P(0, 0, 3000), P(10000, 0, 3000)}, false, J("{}"));
    doc.endUndo();
    CHECK(win && stair && slab && upper.size() == 1);
    // 3000 / 175: 18 risers of 166.7, going 630 - 2 x 166.7.
    CHECK(near(fact(doc, stair, "risers"), 18) && near(fact(doc, stair, "riser"), 3000.0 / 18));
    CHECK(near(fact(doc, stair, "going"), 630 - 2 * 3000.0 / 18));
    // The slab on level 2 has the stair's hole.
    CHECK(near(fact(doc, slab, "holes"), 1));
    CHECK(near(box(doc, upper[0]).m_min.z, 3000));
    // Level 1's storey 3000 -> 3600: its walls, the stair, level 2 and what stands on it follow, in one undo step.
    const size_t steps = doc.undoCount();
    doc.beginUndo("ArchSet");
    dn::arch::Report r;
    std::string why;
    CHECK(dn::arch::setParams(doc, h.levels[0], J("{\"storey_height\": 3600}"), &why, &r));
    doc.endUndo();
    CHECK(doc.undoCount() == steps + 1);
    CHECK(near(fact(doc, h.walls[0], "height"), 3600));
    CHECK(near(param(doc, h.levels[1], "elevation"), 3600) && near(param(doc, h.levels[2], "elevation"), 6600));
    CHECK(near(box(doc, upper[0]).m_min.z, 3600));
    CHECK(near(fact(doc, stair, "risers"), 21));
    CHECK(near(box(doc, slab).m_max.z, 3600));
    CHECK(near(box(doc, win).m_min.z, 900, 1e-2));
    CHECK(!r.changes.empty());
    bool saidRisers = false;
    for (const auto& c : r.changes) saidRisers = saidRisers || c.find("risers: 18 -> 21") != std::string::npos;
    CHECK(saidRisers);
    doc.undo();
    CHECK(near(fact(doc, h.walls[0], "height"), 3000) && near(param(doc, h.levels[1], "elevation"), 3000));
    CHECK(near(fact(doc, stair, "risers"), 18));
    // A level moved up with Move: the one below reaches it (its storey grows), its walls go up.
    moveBy(doc, h.levels[1], ON_3dVector(0, 0, 300));
    CHECK(near(param(doc, h.levels[1], "elevation"), 3300) && near(param(doc, h.levels[0], "storey_height"), 3300));
    CHECK(near(fact(doc, h.walls[0], "height"), 3300) && near(box(doc, upper[0]).m_min.z, 3300));
}

TEST(arch_file_copy_release_roof)
{
    House h;
    auto& doc = h.doc;
    doc.beginUndo("more");
    const dn::ObjectId door = dn::arch::addOpening(doc, Kind::Door, h.walls[0], J("{\"along\": 2000}"), std::nullopt);
    const dn::ObjectId room = dn::arch::addRoomAt(doc, P(5000, 3000), J("{\"name\": \"Hall\"}"));
    const dn::ObjectId roof = dn::arch::create(doc, Kind::Roof, J(("{\"walls\": [" + std::to_string(h.walls[0]) + "," + std::to_string(h.walls[1]) + "," +
                                                                    std::to_string(h.walls[2]) + "," + std::to_string(h.walls[3]) + "], \"overhang\": 0}").c_str()),
                                               {});
    doc.endUndo();
    CHECK(door && room && roof);
    // A gable over 10.2 x 6.2 (the walls' outer faces), from the walls' top, ridge along the long side.
    CHECK(near(fact(doc, roof, "base"), 3000) && near(fact(doc, roof, "ridge_height"), 3000 + 3100 * std::tan(ON_PI / 6)));
    // Saved and read back: still architecture objects, nothing to make again.
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_arch_objects.3dm").string();
    CHECK(dn::write3dm(doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    CHECK(ofKind(back, Kind::Wall).size() == 4 && ofKind(back, Kind::Door).size() == 1 && ofKind(back, Kind::Level).size() == 3);
    const auto rooms = ofKind(back, Kind::Room);
    CHECK(rooms.size() == 1 && back.find(rooms[0])->name == "Hall" && near(fact(back, rooms[0], "area"), 9800.0 * 5800));
    back.beginUndo("check");
    const dn::arch::Report again = dn::arch::update(back);
    back.endUndo();
    CHECK(again.rebuilt.empty() && again.removed.empty());
    std::filesystem::remove(path);
    // A copy of the door, moved along: a second door in the same wall.
    doc.beginUndo("Copy");
    std::unique_ptr<ON_Geometry> g(doc.find(door)->geometry->Duplicate());
    g->Transform(ON_Xform::TranslationTransformation(ON_3dVector(4000, 0, 0)));
    const dn::ObjectId copy = doc.add(*g);
    doc.endUndo();
    CHECK(dn::arch::kindOf(*doc.find(copy)) == Kind::Door && near(param(doc, copy, "along"), 6000));
    const dn::Info wd = dn::arch::details(doc, *doc.find(h.walls[0]));
    CHECK(wd.get("openings") && wd.get("openings")->list.size() == 2);
    // Made plain: the wall and its doors keep their geometry and lose their parameters.
    doc.beginUndo("ArchRelease");
    CHECK(dn::arch::release(doc, {h.walls[0]}) == 3);
    doc.endUndo();
    CHECK(!dn::arch::isArch(*doc.find(h.walls[0])) && doc.find(door) && !dn::arch::isArch(*doc.find(door)));
    // get_object's entry.
    const dn::Info rd = dn::arch::details(doc, *doc.find(room));
    CHECK(rd.get("kind")->text == "room" && rd.get("facts")->get("area"));
}

TEST(arch_roof_types_and_slab_on_room)
{
    House h;
    auto& doc = h.doc;
    doc.beginUndo("roofs");
    const std::vector<ON_3dPoint> outline{P(0, 0), P(10000, 0), P(10000, 6000), P(0, 6000)};
    for (const char* t : {"gable", "hip", "flat", "mono", "sawtooth"}) {
        const dn::ObjectId id = dn::arch::create(doc, Kind::Roof, J((std::string("{\"type\": \"") + t + "\", \"level\": \"Level 3\"}").c_str()), outline);
        CHECK(id != 0);
        if (!id) continue;
        const ON_Brep* b = ON_Brep::Cast(doc.find(id)->geometry.get());
        CHECK(b && b->IsValid());
        CHECK(near(fact(doc, id, "base"), 6000));
    }
    const dn::ObjectId room = dn::arch::addRoomAt(doc, P(5000, 3000), J("{}"));
    const dn::ObjectId slab = dn::arch::create(doc, Kind::Slab, J(("{\"room\": " + std::to_string(room) + "}").c_str()), {});
    doc.endUndo();
    CHECK(room && slab && near(fact(doc, slab, "area"), 9800.0 * 5800));
    // An outer wall moved on its own: the walls joined to it stretch to stay joined; the room and its slab follow.
    moveBy(doc, h.walls[1], ON_3dVector(1000, 0, 0));
    CHECK(near(fact(doc, h.walls[0], "length"), 11000) && near(fact(doc, h.walls[2], "length"), 11000));
    CHECK(near(fact(doc, room, "area"), 10800.0 * 5800) && near(fact(doc, slab, "area"), 10800.0 * 5800));
}

TEST(arch_commands)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::vector<std::string> said;
    run.onMessage([&](const std::string& m) { said.push_back(m); });
    auto line = [&](const std::string& name, const std::string& args, std::vector<std::string> inputs) {
        std::vector<std::pair<std::string, std::string>> held;
        std::string rest;
        for (const auto& w : inputs) {
            if (auto nv = dn::CommandRunner::optionAssignment(w)) held.push_back(*nv);
        }
        run.holdOptions(held);
        run.start(name, args);
        for (const auto& w : inputs) {
            if (dn::CommandRunner::optionAssignment(w)) continue;
            if (w == "Enter") run.input(dn::Input::enter());
            else run.typed(w);
        }
        return !run.active();
    };
    CHECK(line("ArchLevel", "", {"Count=2", "Height=3200"}));
    CHECK(ofKind(doc, Kind::Level).size() == 2);
    CHECK(line("ArchWall", "", {"Thickness=250", "0,0", "8000,0", "8000,5000", "0,5000", "Close"}));
    CHECK(ofKind(doc, Kind::Wall).size() == 4);
    CHECK(near(fact(doc, ofKind(doc, Kind::Wall)[0], "height"), 3200) && near(fact(doc, ofKind(doc, Kind::Wall)[0], "thickness"), 250));
    CHECK(line("ArchRoom", "", {"Name=Studio", "4000,2500"}));
    const auto rooms = ofKind(doc, Kind::Room);
    CHECK(rooms.size() == 1 && doc.find(rooms[0])->name == "Studio" && near(fact(doc, rooms[0], "area"), 7750.0 * 4750));
    doc.setSelection({ofKind(doc, Kind::Wall)[0]});
    CHECK(line("ArchDoor", "", {"Width=1000", "Along=2000"}));
    CHECK(ofKind(doc, Kind::Door).size() == 1 && near(param(doc, ofKind(doc, Kind::Door)[0], "width"), 1000));
    CHECK(near(param(doc, ofKind(doc, Kind::Door)[0], "along"), 2000));
    CHECK(line("ArchStair", "", {"Width=900", "1000,1000", "5000,1000"}));
    CHECK(ofKind(doc, Kind::Stair).size() == 1 && near(fact(doc, ofKind(doc, Kind::Stair)[0], "risers"), 19));
    doc.setSelection(ofKind(doc, Kind::Wall));
    CHECK(line("ArchRoof", "", {"Type=Hip", "Pitch=35"}));
    CHECK(ofKind(doc, Kind::Roof).size() == 1);
    doc.setSelection({ofKind(doc, Kind::Level)[0]});
    CHECK(line("ArchSet", "", {"StoreyHeight=3500"}));
    CHECK(near(fact(doc, ofKind(doc, Kind::Wall)[0], "height"), 3500));
    CHECK(near(fact(doc, ofKind(doc, Kind::Stair)[0], "risers"), 20));
    doc.setSelection({ofKind(doc, Kind::Wall)[1]});
    CHECK(line("ArchSet", "", {"Thickness=300"}));
    CHECK(near(fact(doc, ofKind(doc, Kind::Wall)[1], "thickness"), 300));
    doc.setSelection({ofKind(doc, Kind::Wall)[0]});
    CHECK(line("ArchRelease", "", {}));
    CHECK(ofKind(doc, Kind::Wall).size() == 3 && ofKind(doc, Kind::Door).empty());
    // get_object reports the kind and its parameters.
    const dn::Info info = dn::objectDetails(doc, *doc.find(rooms[0]));
    CHECK(info.get("arch") && info.get("arch")->get("kind")->text == "room");
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 35C (docs/commands/arch_objects_semantics.md): a building read from plain geometry and its semantics, on
// made-up plans: a house with a room nobody can walk into, a symmetric facade, a stair, a cross-ventilated flat,
// a shaded window, grids and rhythms, and check's building requirements.
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>

#include "core/ArchRecognize.h"
#include "core/ArchSemantics.h"
#include "core/Boolean.h"
#include "core/Document.h"
#include "core/ModelCheck.h"
#include "testing.h"

namespace {

using dn::arch::Face;
using dn::arch::Solid;

ON_3dPoint P(double x, double y, double z) { return ON_3dPoint(x, y, z); }

std::unique_ptr<ON_Brep> box(const ON_3dPoint& lo, const ON_3dPoint& hi)
{
    ON_3dPoint c[8] = {P(lo.x, lo.y, lo.z), P(hi.x, lo.y, lo.z), P(hi.x, hi.y, lo.z), P(lo.x, hi.y, lo.z),
                       P(lo.x, lo.y, hi.z), P(hi.x, lo.y, hi.z), P(hi.x, hi.y, hi.z), P(lo.x, hi.y, hi.z)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}

dn::ObjectId addRoom(dn::Document& doc, const std::string& name, const ON_3dPoint& lo, const ON_3dPoint& hi)
{
    const dn::ObjectId id = doc.add(*box(lo, hi));
    doc.setObjectName(id, name);
    return id;
}

// A wall solid: an outer box less room voids and opening cutters (as the 33E tasks build it).
dn::ObjectId addWalls(dn::Document& doc, const ON_3dPoint& lo, const ON_3dPoint& hi, const std::vector<std::pair<ON_3dPoint, ON_3dPoint>>& cuts)
{
    std::unique_ptr<ON_Brep> outer = box(lo, hi);
    std::vector<std::unique_ptr<ON_Brep>> cutters;
    std::vector<const ON_Brep*> second;
    for (const auto& [a, b] : cuts) {
        cutters.push_back(box(a, b));
        second.push_back(cutters.back().get());
    }
    dn::BooleanResult r = dn::booleanSets({outer.get()}, second, dn::BooleanOp::Difference, doc.absoluteTolerance());
    CHECK(r.error.empty());
    CHECK(r.breps.size() == 1);
    if (r.breps.empty()) return 0;
    return doc.add(*r.breps.front());
}

// The six faces of a box (as list_faces gives them), and an opening's faces in a wall thin along Y (head, jambs, sill).
void boxFaces(std::vector<Face>& out, const ON_3dPoint& lo, const ON_3dPoint& hi)
{
    for (int k = 0; k < 3; ++k)
        for (int sgn : {-1, 1}) {
            Face f;
            f.plane = true;
            f.normal = ON_3dVector::ZeroVector;
            f.normal[k] = sgn;
            ON_3dPoint a = lo, b = hi;
            if (sgn < 0) b[k] = lo[k];
            else a[k] = hi[k];
            f.box = ON_BoundingBox(a, b);
            f.area = 1;
            for (int j = 0; j < 3; ++j)
                if (j != k) f.area *= hi[j] - lo[j];
            out.push_back(f);
        }
}
void holeFaces(std::vector<Face>& out, const ON_3dPoint& lo, const ON_3dPoint& hi, bool door)
{
    auto face = [&](const ON_3dVector& n, const ON_3dPoint& a, const ON_3dPoint& b) {
        Face f;
        f.plane = true;
        f.normal = n;
        f.box = ON_BoundingBox(a, b);
        out.push_back(f);
    };
    face(ON_3dVector(0, 0, -1), P(lo.x, lo.y, hi.z), P(hi.x, hi.y, hi.z));
    face(ON_3dVector(1, 0, 0), P(lo.x, lo.y, lo.z), P(lo.x, hi.y, hi.z));
    face(ON_3dVector(-1, 0, 0), P(hi.x, lo.y, lo.z), P(hi.x, hi.y, hi.z));
    if (!door) face(ON_3dVector(0, 0, 1), P(lo.x, lo.y, lo.z), P(hi.x, hi.y, lo.z));
}
Solid solid(dn::ObjectId id, const std::string& name, const ON_3dPoint& lo, const ON_3dPoint& hi)
{
    Solid s;
    s.id = id;
    s.name = name;
    s.box = ON_BoundingBox(lo, hi);
    s.closed = true;
    s.volume = (hi.x - lo.x) * (hi.y - lo.y) * (hi.z - lo.z);
    return s;
}

bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

// A house 10000 x 6000, walls 200, 2800 high: Hall (west), Living (south-east), Store (north-east). One door from the
// south into the hall, a door hall -> living, windows in the living's south wall and the store's north wall. The store
// has no door: nobody can walk into it.
dn::ObjectId houseWalls(dn::Document& doc, bool storeDoor)
{
    std::vector<std::pair<ON_3dPoint, ON_3dPoint>> cuts = {
        {P(200, 200, -10), P(4900, 5800, 2820)},     // Hall
        {P(5100, 200, -10), P(9800, 2900, 2820)},    // Living
        {P(5100, 3100, -10), P(9800, 5800, 2820)},   // Store
        {P(1000, -10, -10), P(2000, 210, 2100)},     // entrance door (south)
        {P(4890, 1000, -10), P(5110, 1900, 2100)},   // hall -> living
        {P(6000, -10, 900), P(8000, 210, 2100)},     // living window (south)
        {P(6000, 5790, 900), P(7500, 6010, 2100)},   // store window (north)
    };
    if (storeDoor) cuts.push_back({P(4890, 4000, -10), P(5110, 4900, 2100)});  // hall -> store
    const dn::ObjectId w = addWalls(doc, P(0, 0, 0), P(10000, 6000, 2800), cuts);
    addRoom(doc, "Room Hall", P(200, 200, 0), P(4900, 5800, 2800));
    addRoom(doc, "Room Living", P(5100, 200, 0), P(9800, 2900, 2800));
    addRoom(doc, "Room Store", P(5100, 3100, 0), P(9800, 5800, 2800));
    return w;
}

}  // namespace

// Row 4 of the card: a plan with a room nobody can walk into: circulation says which, and what its walls have.
TEST(arch_house_unreachable_room)
{
    dn::Document doc;
    const dn::ObjectId wallId = houseWalls(doc, false);
    const dn::arch::BuildingModel m = dn::arch::recognize(doc);
    CHECK(m.rooms.size() == 3);
    CHECK(m.walls.size() == 1 && m.walls.front().solid.id == wallId);
    CHECK(m.openings.size() == 4);
    int doors = 0;
    for (const auto& op : m.openings) doors += op.door ? 1 : 0;
    CHECK(doors == 2);
    CHECK(m.levels.size() == 1 && std::abs(m.levels.front().height - 2800) < 1);
    for (const auto& op : m.openings) {
        if (op.door && op.axis == 1) {  // the entrance: south, into the hall only
            CHECK(op.facing == "S");
            CHECK(op.low.empty() && op.high.size() == 1);
            CHECK(std::abs(op.width - 1000) < 1 && std::abs(op.height - 2100) < 1);
        }
        if (!op.door) CHECK(std::abs(op.sillAboveFloor - 900) < 1);
    }
    const dn::arch::Circulation c = dn::arch::circulation(m, {});
    CHECK(c.exits == 1);
    CHECK(c.reached.size() == 2);
    CHECK(c.unreached.size() == 1);
    dn::ObjectId hall = 0, living = 0, store = 0;
    for (const auto& r : m.rooms) (r.label == "Hall" ? hall : r.label == "Living" ? living : store) = r.id;
    CHECK(!c.unreached.empty() && c.unreached.front() == store);
    CHECK(c.depth.at(hall) == 1 && c.depth.at(living) == 2);
    CHECK(c.path.at(living).size() == 2 && c.path.at(living).front() == hall);
    CHECK(c.distance.count(living) && c.distance.at(living) > c.distance.at(hall));
    CHECK(c.missingDoor.at(store).size() == 1 && !m.openings[size_t(c.missingDoor.at(store).front())].door);
    // A door 1000 wide at least: the inner door (900) is left out, the living is cut off too.
    dn::arch::RouteOptions wide;
    wide.doorWidth.lo = 1000;
    const dn::arch::Circulation cw = dn::arch::circulation(m, wide);
    CHECK(cw.narrow.size() == 1 && cw.unreached.size() == 2);
    // Outlook: the store has daylight from the north, the living from the south; none is cross-ventilated.
    for (const auto& o : dn::arch::outlooks(m)) {
        if (o.room == store) CHECK(o.sides == "N" && o.daylight);
        if (o.room == living) CHECK(o.sides == "S" && o.daylight && !o.crossVent);
        if (o.room == hall) CHECK(o.sides == "S" && !o.daylight);
    }
    // The south facade: a 1000x2100 door and a 2000x1200 window in a 10000 x 2800 wall.
    for (const auto& f : dn::arch::facades(m, 50)) {
        if (f.side != "S") continue;
        CHECK(f.doors == 1 && f.windows == 1);
        const double open = 1000 * 2100 + 2000 * 1200;
        CHECK(std::abs(f.wwr - open / (10000.0 * 2800)) < 1e-3);
    }
    // Card 35D: the hall -> living door has a room on both sides: it is on no facade (only the 3 openings to the outside are).
    int onFacades = 0;
    for (const auto& f : dn::arch::facades(m, 50)) onFacades += f.doors + f.windows;
    CHECK(onFacades == 3);
    // Adjacency: hall next to living and store (a 200 wall apart), living next to store; one door hall -> living.
    const auto adj = dn::arch::adjacency(m);
    CHECK(adj.size() == 3);
    for (const auto& a : adj)
        if ((a.a == hall && a.b == living) || (a.a == living && a.b == hall)) CHECK(a.doors.size() == 1 && std::abs(a.gap[0] - 200) < 1);
    // check: reach fails and names the store; with a door into it, it passes.
    dn::CheckRequest q;
    q.checks = {"building"};
    q.building = dn::arch::BuildingRequirements{};
    q.building->reach = true;
    q.building->exits = dn::arch::Range{1.0, 1.0};
    const dn::Info r = dn::runChecks(doc, q);
    CHECK(r.get("pass") && !r.get("pass")->flag);
    const std::string json = r.json();
    CHECK(has(json, "Room Store not reached"));
    CHECK(has(json, "window"));
    dn::Document doc2;
    houseWalls(doc2, true);
    const dn::Info r2 = dn::runChecks(doc2, q);
    CHECK(r2.get("pass") && r2.get("pass")->flag);
    // read_building answers the room table and the routes.
    dn::arch::BuildingQuery bq;
    bq.include = {"all"};
    const std::string all = dn::arch::readBuilding(doc, bq).json();
    CHECK(has(all, "\"unreached\":[\"Room Store\"]"));
    CHECK(has(all, "\"why_unreached\""));
    CHECK(has(all, "\"facades\""));
    CHECK(has(all, "\"path\":[\"Room Hall\",\"Room Living\"]"));
}

// A symmetric facade (three equal windows, equal bays) and the same with one window moved: symmetry, rhythm.
TEST(arch_symmetric_facade)
{
    auto wall = [](double third) {
        Solid w = solid(1, "", P(0, 0, 0), P(12000, 200, 3000));
        boxFaces(w.faces, P(0, 0, 0), P(12000, 200, 3000));
        for (double x : {1500.0, 5250.0, third}) holeFaces(w.faces, P(x, 0, 900), P(x + 1500, 200, 2100), false);
        w.facesRead = true;
        return w;
    };
    const auto m = dn::arch::recognizeSolids({wall(9000)}, {}, 50, 2);
    CHECK(m.openings.size() == 3);
    for (const auto& f : dn::arch::facades(m, 50))
        if (f.side == "S") {
            CHECK(f.windows == 3);
            CHECK(f.rhythm == "equal");
            CHECK(f.bays.size() == 2 && std::abs(f.bays[0] - 3750) < 1);
            CHECK(f.symmetry && *f.symmetry < 1);
            CHECK(f.rows.size() == 1);
        }
    CHECK(dn::arch::composition(m).symmetryX && *dn::arch::composition(m).symmetryX < 1);
    const auto m2 = dn::arch::recognizeSolids({wall(8000)}, {}, 50, 2);
    for (const auto& f : dn::arch::facades(m2, 50))
        if (f.side == "S") {
            CHECK(f.rhythm == "irregular");
            CHECK(f.symmetry && std::abs(*f.symmetry - 1000) < 1);
        }
    CHECK(std::abs(*dn::arch::composition(m2).symmetryX - 1000) < 1);
}

// A stair: 16 risers of 175 (2800), goings 280: 2R+G 630, within the normal ranges; a steep one is listed.
TEST(arch_stair_scale)
{
    auto stair = [](double rise, double going) {
        Solid s = solid(9, "Stair", P(0, 0, 0), P(6000, 1100, 16 * rise));
        for (int i = 0; i < 16; ++i) {
            Face f;
            f.plane = true;
            f.normal = ON_3dVector(0, 0, 1);
            f.box = ON_BoundingBox(P(i * going, 0, rise * (i + 1)), P(i < 15 ? (i + 1) * going : 6000, 1100, rise * (i + 1)));
            s.faces.push_back(f);
        }
        s.facesRead = true;
        return s;
    };
    const auto sts = dn::arch::stairs({stair(175, 280)}, false, 800);
    CHECK(sts.size() == 1 && sts[0].error.empty());
    CHECK(sts[0].rises.size() == 16 && std::abs(sts[0].meanRise - 175) < 1e-6);
    CHECK(sts[0].goings.size() == 15 && std::abs(sts[0].goings[0] - 280) < 1e-6);
    CHECK(std::abs(sts[0].slope - 2800.0 / (15 * 280)) < 1e-6);
    // Card 35D: a handrail's flat top (40 wide) at its own height is not a tread (35A's stairs with rails read 23 risers for 19).
    Solid railed = stair(175, 280);
    Face rail;
    rail.plane = true;
    rail.normal = ON_3dVector(0, 0, 1);
    rail.box = ON_BoundingBox(P(1000, 0, 1990), P(2000, 40, 1990));
    railed.faces.push_back(rail);
    const auto rs = dn::arch::stairs({railed}, false, 800);
    CHECK(rs.size() == 1 && rs[0].rises.size() == 16 && std::abs(rs[0].meanRise - 175) < 1e-6);
    dn::arch::BuildingModel m;
    auto items = dn::arch::scaleItems(m, sts, {});
    CHECK(std::none_of(items.begin(), items.end(), [](const auto& i) { return i.outside; }));
    const auto steep = dn::arch::stairs({stair(220, 220)}, false, 800);
    items = dn::arch::scaleItems(m, steep, {});
    CHECK(std::count_if(items.begin(), items.end(), [](const auto& i) { return i.outside; }) == 3);  // rise 220, going 220, 2R+G 660
}

// Three flats side by side, each with windows north and south: all cross-ventilated; one without a north window is not.
TEST(arch_cross_ventilation)
{
    Solid w = solid(1, "", P(0, 0, 0), P(15800, 9400, 3000));
    boxFaces(w.faces, P(0, 0, 0), P(15800, 200, 3000));
    boxFaces(w.faces, P(0, 9200, 0), P(15800, 9400, 3000));
    for (double x : {1700.0, 6900.0, 12100.0}) {
        holeFaces(w.faces, P(x, 0, 900), P(x + 1800, 200, 2300), false);
        if (x < 12000) holeFaces(w.faces, P(x, 9200, 900), P(x + 1800, 9400, 2100), false);
    }
    w.facesRead = true;
    std::vector<Solid> rooms;
    for (int i = 0; i < 3; ++i)
        rooms.push_back(solid(dn::ObjectId(10 + i), "Room Flat " + std::to_string(i + 1), P(200 + 5200 * i, 200, 0), P(5200 + 5200 * i, 9200, 3000)));
    const auto m = dn::arch::recognizeSolids({w}, rooms, 50, 2);
    CHECK(m.openings.size() == 5);
    int vented = 0;
    for (const auto& o : dn::arch::outlooks(m)) vented += o.crossVent ? 1 : 0;
    CHECK(vented == 2);
    for (const auto& o : dn::arch::outlooks(m))
        if (o.room == 12) CHECK(o.sides == "S" && !o.crossVent && o.daylight);
}

// A south window with a shade 600 deep, 300 over its head: the high summer sun is kept off the glass, the low winter
// sun mostly reaches it; a sun from the north does not reach it at all.
TEST(arch_sun_shading)
{
    Solid w = solid(1, "", P(0, 0, 0), P(6000, 200, 3000));
    boxFaces(w.faces, P(0, 0, 0), P(6000, 200, 3000));
    holeFaces(w.faces, P(2000, 0, 900), P(4000, 200, 2100), false);
    w.facesRead = true;
    const auto m = dn::arch::recognizeSolids({w}, {}, 50, 2);
    const Solid shade = solid(2, "Shade", P(1500, -600, 2400), P(4500, 0, 2500));
    const auto s = dn::arch::shading(m, {shade}, "S", {70, 25});
    CHECK(s.size() == 1 && s[0].depth && std::abs(*s[0].depth - 600) < 1e-6);
    // 600 tan 70 = 1648 >= 2400 - 900 = 1500: kept off down to the sill. Winter: 600 tan 25 = 280 - 300 under the head: 0.
    CHECK(s[0].toSill[0].second && !s[0].toSill[1].second);
    CHECK(s[0].shaded[1].second < 1e-9);
    dn::arch::Sun summer;
    summer.azimuth = 180, summer.altitude = 70;
    auto sw = dn::arch::sunOnWindows(m, {shade}, summer);
    CHECK(sw.size() == 1 && sw[0].facesSun && sw[0].shaded > 0.99);
    dn::arch::Sun north;
    north.azimuth = 0, north.altitude = 30;
    sw = dn::arch::sunOnWindows(m, {shade}, north);
    CHECK(sw.size() == 1 && !sw[0].facesSun);
}

// Grids and rhythm, levels, stacking.
TEST(arch_order_rhythm)
{
    CHECK(dn::arch::gridOf({0, 3000, 6000, 9000}, 10).rhythm == "equal");
    CHECK(dn::arch::gridOf({0, 3000, 7000, 10000}, 10).rhythm == "symmetric");
    CHECK(dn::arch::gridOf({0, 3000, 4000, 7000, 8000}, 10).rhythm == "alternating");
    CHECK(dn::arch::gridOf({0, 3000, 4000, 9000}, 10).rhythm == "irregular");
    const auto g = dn::arch::gridOf({0, 4, 3000, 3005, 6000}, 10);
    CHECK(g.lines.size() == 3 && std::abs(g.lines[0] - 2) < 1e-9);
    std::vector<Solid> cols;
    for (int i = 0; i < 3; ++i)
        for (int f = 0; f < 2; ++f) cols.push_back(solid(dn::ObjectId(20 + i * 2 + f), "", P(i * 4000, 0, f * 3000), P(i * 4000 + 300, 300, f * 3000 + 2800)));
    CHECK(dn::arch::stacked(cols, 10).lone.empty());
    cols.push_back(solid(40, "", P(2000, 0, 3000), P(2300, 300, 5800)));
    CHECK(dn::arch::stacked(cols, 10).lone.size() == 1);
    const auto lv = dn::arch::levelsOf(cols, false, 20);
    CHECK(lv.size() == 2 && std::abs(lv[1] - 3000) < 1e-9);
}

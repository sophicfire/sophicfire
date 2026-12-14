// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 53D (docs/commands/batch53_plan.md): a BuildingFromMass building made into architecture objects: levels, slabs,
// rooms (as many as card 72F reads from the building), stairs, columns and beams from the structure, curtain walls from
// the record; the pieces taken out, the run no longer live, one undo step, a storey height changed and all above follow.
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/CommandSearch.h"
#include "core/Document.h"
#include "core/ObjectInfo.h"
#include "core/SolidOrientation.h"
#include "core/SpaceGraph.h"
#include "core/arch/ArchFromBuilding.h"
#include "core/arch/ArchObject.h"
#include "core/arch/MassBuilding.h"
#include "core/arch/Schedule.h"
#include "testing.h"

namespace {

using dn::arch::Kind;

ON_Brep* box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    ON_3dPoint c[8] = {ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y0, z0), ON_3dPoint(x1, y1, z0), ON_3dPoint(x0, y1, z0),
                       ON_3dPoint(x0, y0, z1), ON_3dPoint(x1, y0, z1), ON_3dPoint(x1, y1, z1), ON_3dPoint(x0, y1, z1)};
    return ON_BrepBox(c);
}
std::string us(const dn::Object& o, const char* k)
{
    for (const auto& [a, b] : o.userStrings)
        if (a == k) return b;
    return {};
}
std::vector<dn::ObjectId> ofKind(const dn::Document& doc, Kind k)
{
    std::vector<dn::ObjectId> out;
    for (const auto& o : doc.objects())
        if (dn::arch::kindOf(o) == k) out.push_back(o.id);
    return out;
}
dn::ObjectId named(const dn::Document& doc, const std::string& name)
{
    for (const auto& o : doc.objects())
        if (o.name == name) return o.id;
    return 0;
}
int pieces(const dn::Document& doc, const char* part, const char* kind = nullptr)
{
    int n = 0;
    for (const auto& o : doc.objects())
        if (us(o, "building.part") == part && (!kind || us(o, "building.kind") == kind)) ++n;
    return n;
}
double param(const dn::Document& doc, dn::ObjectId id, const char* k)
{
    const auto d = dn::arch::dataOf(*doc.find(id));
    return d ? d->params.num(k, -1) : -1;
}
double fact(const dn::Document& doc, dn::ObjectId id, const char* k)
{
    const auto d = dn::arch::dataOf(*doc.find(id));
    return d ? d->facts.num(k, -1) : -1;
}

// Surface weight: the breps' faces and their surfaces' control points (all objects, or the architecture objects).
std::pair<int, long> weight(const dn::Document& doc, bool archOnly)
{
    int faces = 0;
    long cvs = 0;
    for (const auto& o : doc.objects()) {
        if (archOnly && !dn::arch::isArch(o)) continue;
        const ON_Brep* b = ON_Brep::Cast(o.geometry.get());
        if (!b) continue;
        faces += b->m_F.Count();
        for (int i = 0; i < b->m_S.Count(); ++i) {
            ON_NurbsSurface ns;
            if (b->m_S[i] && b->m_S[i]->GetNurbForm(ns)) cvs += long(ns.CVCount(0)) * ns.CVCount(1);
        }
    }
    return {faces, cvs};
}

// A 5-storey BuildingFromMass building on a 40 x 15 m box (metres).
dn::ObjectId building(dn::Document& doc, bool office)
{
    doc.setUnits(ON::LengthUnitSystem::Meters);
    doc.beginUndo("mass");
    const dn::ObjectId mass = doc.add(*std::unique_ptr<ON_Brep>(box(0, 0, 0, 40, 15, office ? 22 : 16.2)), 0);
    doc.endUndo();
    dn::arch::massbuilding::Options mo;
    mo.function = office ? "office" : "residential";
    mo.facade = office ? "curtainwall" : "windows";
    mo.storeys = 5;
    doc.beginUndo("building");
    const auto made = dn::arch::massbuilding::make(doc, {mass}, mo);
    doc.endUndo();
    CHECK(made.ok && made.storeys == 5);
    return mass;
}

}  // namespace

TEST(arch53_from_building_homes)
{
    dn::Document doc;
    const dn::ObjectId mass = building(doc, false);
    std::string err;
    const dn::space::Graph before = dn::space::graphOf(doc, {}, err);
    CHECK(err.empty() && before.source == "rules");
    const size_t objectsBefore = doc.objects().size();
    const int stairPieces = pieces(doc, "stair"), slabPieces = pieces(doc, "slab", "floor");
    CHECK(stairPieces == 4 && slabPieces == 6);

    double wallBefore = 0;
    for (const auto& o : doc.objects())
        if (us(o, "building.part") == "wall") wallBefore += dn::signedSolidVolume(*ON_Brep::Cast(o.geometry.get()));
    const auto w0 = weight(doc, false);
    doc.beginUndo("ArchFromBuilding");
    const auto r = dn::arch::frombuilding::convert(doc, {mass}, {});
    doc.endUndo();
    const auto w1 = weight(doc, false), wa = weight(doc, true);
    std::printf("  breps: %d faces / %ld CVs before, %d / %ld after (the objects: %d faces, %ld CVs)\n", w0.first, w0.second, w1.first, w1.second, wa.first, wa.second);
    std::printf("  %s\n", r.said.c_str());
    CHECK(r.ok && r.buildings == 1);
    CHECK(r.levels == 6 && r.levelsKept == 5);  // 51A's five, and the roof's
    CHECK(r.slabs == 6 && r.slabsKept == 5);    // 51A's mass floors, and the roof slab
    CHECK(r.stairs == 4 && ofKind(doc, Kind::Stair).size() == 4);
    CHECK(r.columns > 20 && r.beams > 20);
    CHECK(r.curtainWalls == 0);
    CHECK(pieces(doc, "stair") == 0 && pieces(doc, "slab", "floor") == 0);
    // The outside walls, windows and the way in as objects: four walls a storey, every opening a window (the way in, under
    // its canopy, a door), standing where the pieces stood.
    CHECK(r.walls == 20 && r.windows == 149 && r.doors == 1);
    CHECK(pieces(doc, "wall") == 0 && pieces(doc, "glass") == 0 && pieces(doc, "frame") == 0);
    CHECK(pieces(doc, "balcony") > 0 && pieces(doc, "partition") > 0);  // these stay pieces
    double walls = 0;
    int holes = 0, thin = 0;
    for (dn::ObjectId id : ofKind(doc, Kind::Wall)) {
        const ON_Brep* b = ON_Brep::Cast(doc.find(id)->geometry.get());
        CHECK(b && b->IsValid() && b->IsSolid());
        walls += b ? dn::signedSolidVolume(*b) : 0;
        holes += int(fact(doc, id, "openings"));
        thin += !(std::abs(param(doc, id, "thickness") - 0.3) < 1e-9);
    }
    CHECK(holes == 150 && thin == 0);
    int twoPanes = 0;  // the pieces' windows were divided: so are these
    for (dn::ObjectId id : ofKind(doc, Kind::Window)) {
        const ON_Brep* b = ON_Brep::Cast(doc.find(id)->geometry.get());
        CHECK(b && b->IsValid() && b->IsSolid());
        twoPanes += param(doc, id, "panes") >= 2;
    }
    CHECK(twoPanes > 100);
    // As much wall as the pieces had, less the corners, where they stood in each other (0.3 x 0.3, four a storey).
    std::printf("  walls %.2f m3 before, %.2f after\n", wallBefore, walls);
    CHECK(std::abs(wallBefore - 4 * 0.3 * 0.3 * (3.3 + 4 * 2.7) - walls) < 1e-3 * walls);
    // The rooms are the cells 72F read: as many, and 72F now reads them from the rooms.
    CHECK(r.rooms == int(before.cells.size()));
    const dn::space::Graph after = dn::space::graphOf(doc, {}, err);
    std::printf("  72F before: %zu cells (%s), after: %zu cells (%s)\n", before.cells.size(), before.source.c_str(), after.cells.size(), after.source.c_str());
    CHECK(err.empty() && after.cells.size() == before.cells.size());
    CHECK(named(doc, "Unit 301") != 0);
    // No longer live: the run's args say Live=no, the structure's too; read_building's summary still there.
    bool live = false, summary = false, structLive = false;
    for (const auto& o : doc.objects()) {
        live = live || us(o, "mass.building.args").find("Live=yes") != std::string::npos;
        summary = summary || !us(o, "mass.building.summary").empty();
        structLive = structLive || us(o, "struct.layout.args").find("Live=yes") != std::string::npos;
    }
    CHECK(!live && summary && !structLive);
    CHECK(dn::arch::massbuilding::stale(doc).empty());
    // Columns stand on each level up to the next; beams joined to them.
    const auto cols = ofKind(doc, Kind::Column);
    int joined = 0;
    for (dn::ObjectId b : ofKind(doc, Kind::Beam)) {
        const auto d = dn::arch::dataOf(*doc.find(b));
        joined += !d->params.str("start_column").empty() && !d->params.str("end_column").empty();
    }
    std::printf("  %zu columns, %zu beams (%d joined to columns at both ends)\n", cols.size(), ofKind(doc, Kind::Beam).size(), joined);
    CHECK(joined > 10);
    // A storey higher: the levels, stairs and columns above follow.
    const dn::ObjectId l2 = named(doc, "2F"), l5 = named(doc, "5F"), rf = named(doc, "RF");
    CHECK(l2 && l5 && rf);
    const double e5 = param(doc, l5, "elevation"), eR = param(doc, rf, "elevation");
    const dn::ObjectId stair4 = named(doc, "Stair 4F");
    CHECK(stair4 != 0);
    const double risers = fact(doc, stair4, "risers");
    const dn::ObjectId wall2 = named(doc, "Wall 2F-1"), wall3 = named(doc, "Wall 3F-1");
    CHECK(wall2 && wall3);
    const double h2 = fact(doc, wall2, "height"), z3 = doc.find(wall3)->geometry->BoundingBox().m_min.z;
    CHECK(std::abs(h2 - 2.7) < 1e-6);  // it stands under the next slab
    std::string why;
    doc.beginUndo("taller");
    CHECK(dn::arch::setParams(doc, l2, dn::json::parse("{\"storey_height\": 3.6}").value(), &why));
    doc.endUndo();
    CHECK(std::abs(fact(doc, wall2, "height") - (h2 + 0.6)) < 1e-6 && std::abs(doc.find(wall3)->geometry->BoundingBox().m_min.z - (z3 + 0.6)) < 1e-6);
    CHECK(std::abs(param(doc, l5, "elevation") - (e5 + 0.6)) < 1e-6 && std::abs(param(doc, rf, "elevation") - (eR + 0.6)) < 1e-6);
    CHECK(fact(doc, named(doc, "Stair 2F"), "risers") > risers);  // the taller storey's stair has more risers
    doc.undo();
    // One undo step takes it all back.
    doc.undo();
    CHECK(doc.objects().size() == objectsBefore && pieces(doc, "stair") == stairPieces && ofKind(doc, Kind::Stair).empty());
    std::printf("  converted in %.2f s\n", r.seconds);
}

TEST(arch53_from_building_curtain_wall_office)
{
    dn::Document doc;
    const dn::ObjectId mass = building(doc, true);
    const int cwPieces = pieces(doc, "wall", "spandrel");
    CHECK(cwPieces == 4);  // 2F-5F (the ground storey has none)
    const auto w0 = weight(doc, false);
    doc.beginUndo("ArchFromBuilding");
    dn::arch::frombuilding::Options o;
    o.columns = "grid";
    const auto r = dn::arch::frombuilding::convert(doc, {mass}, o);
    doc.endUndo();
    const auto w1 = weight(doc, false), wa = weight(doc, true);
    std::printf("  breps: %d faces / %ld CVs before, %d / %ld after (the objects: %d faces, %ld CVs)\n", w0.first, w0.second, w1.first, w1.second, wa.first, wa.second);
    std::printf("  %s\n", r.said.c_str());
    CHECK(r.ok && r.curtainWalls >= 1);
    CHECK(pieces(doc, "wall", "spandrel") == 0 && pieces(doc, "glass", "curtain-flat") == 0);
    const auto cws = ofKind(doc, Kind::CurtainWall);
    double glass = 0;
    int storeys = 0;
    for (dn::ObjectId id : cws) glass += fact(doc, id, "glass_area"), storeys = std::max(storeys, int(fact(doc, id, "storeys")));
    std::printf("  %zu curtain walls, %d storeys, glass %.0f m2; %d columns, %d beams on a grid\n", cws.size(), storeys, glass, r.columns, r.beams);
    CHECK(glass > 1000 && storeys >= 4);
    CHECK(r.columns >= 10 && r.beams >= 10);
    // Parts leaves out what is not asked for.
    doc.undo();
    o.parts = "levels slabs";
    doc.beginUndo("again");
    const auto r2 = dn::arch::frombuilding::convert(doc, {mass}, o);
    doc.endUndo();
    std::printf("  Parts=levels slabs: %s\n", r2.said.c_str());
    CHECK(r2.ok && r2.rooms == 0 && r2.curtainWalls == 0 && r2.columns == 0 && r2.slabs == 6);
    o.parts = "roofs";
    CHECK(!dn::arch::frombuilding::convert(doc, {mass}, o).ok);
    // Nothing selected that is a building.
    dn::Document empty;
    const auto r3 = dn::arch::frombuilding::convert(empty, {}, {});
    CHECK(!r3.ok && !r3.why.empty());
}

// A storey wall objects cannot show as it is stays pieces, and the answer says which and why; the others are made.
TEST(arch53_from_building_walls_left)
{
    for (const char* style : {"alpine-chalet", "moorish"}) {
        dn::Document doc;
        doc.setUnits(ON::LengthUnitSystem::Millimeters);
        doc.beginUndo("mass");
        const dn::ObjectId mass = doc.add(*std::unique_ptr<ON_Brep>(box(0, 0, 0, 30000, 15000, 12800)), 0);
        dn::arch::massbuilding::Options mo;
        mo.function = "residential", mo.facade = "windows", mo.storeys = 4, mo.style = style;
        CHECK(dn::arch::massbuilding::make(doc, {mass}, mo).ok);
        const int before = pieces(doc, "wall");
        dn::arch::frombuilding::Options o;
        o.parts = "levels walls";
        const auto r = dn::arch::frombuilding::convert(doc, {mass}, o);
        doc.endUndo();
        std::printf("  %s: %s\n", style, r.said.c_str());
        CHECK(r.ok && before > 0 && r.slabs == 0 && r.rooms == 0);
        CHECK(r.said.find("left as pieces") != std::string::npos && pieces(doc, "wall") > 0);
        if (std::string(style) == "alpine-chalet") CHECK(r.walls == 12 && r.windows > 60 && pieces(doc, "glass") > 0);
        else CHECK(r.walls == 0 && r.windows == 0 && pieces(doc, "wall") == before);
    }
}

TEST(arch53_from_building_command)
{
    dn::Document doc;
    building(doc, false);
    dn::CommandRunner run(doc);
    std::vector<std::string> said;
    run.onMessage([&](const std::string& m) { said.push_back(m); });
    // A wall piece selected, Enter: the building is made into objects in one undo step.
    for (const auto& o : doc.objects())
        if (us(o, "building.part") == "wall") {
            doc.setSelection({o.id});
            break;
        }
    run.holdOptions({{"Columns", "Grid"}, {"Spacing", "7.5"}});
    run.start("ArchFromBuilding", "");
    if (run.active()) run.input(dn::Input::enter());
    CHECK(!run.active());
    CHECK(ofKind(doc, Kind::Room).size() == 38 && ofKind(doc, Kind::Stair).size() == 4 && !ofKind(doc, Kind::Column).empty());
    bool told = false;
    for (const auto& s : said) told = told || s.find("made into objects") != std::string::npos;
    CHECK(told);
    doc.undo();
    CHECK(ofKind(doc, Kind::Room).empty() && pieces(doc, "stair") == 4);
}

// ---- 53E: the space graph from the objects, the schedule's components

TEST(arch53_space_graph_from_objects)
{
    dn::arch::installSpaceSource53();  // as at start (card 72F's test takes its own hook off)
    // Homes: the rooms are the cells, every flat reached through the doors the rule leaves.
    dn::Document doc;
    const dn::ObjectId mass = building(doc, false);
    std::string err;
    const dn::space::Graph before = dn::space::graphOf(doc, {}, err);
    doc.beginUndo("ArchFromBuilding");
    CHECK(dn::arch::frombuilding::convert(doc, {mass}, {}).ok);
    doc.endUndo();
    dn::space::DocOptions objects;
    objects.from = "objects";
    const dn::space::Graph g = dn::space::graphOf(doc, objects, err);
    CHECK(err.empty() && g.source == "objects" && g.cells.size() == before.cells.size());
    const auto walks = g.walks();
    int units = 0, reached = 0, windowed = 0;
    for (const auto& c : g.cells) {
        if (c.name.rfind("Unit ", 0) != 0) continue;
        ++units;
        reached += walks[size_t(c.index)] >= 0;
        windowed += c.windows > 0;
    }
    std::printf("  homes from objects: %zu cells, %d flats, %d reached, %d with a window; %s\n", g.cells.size(), units, reached, windowed,
                g.notes.empty() ? "" : g.notes.front().c_str());
    CHECK(units == 24 && reached == units);
    bool told = false;
    for (const auto& n : g.notes) told = told || n.find("columns") != std::string::npos;
    CHECK(told);
    // auto is the objects too; with nothing of batch 53 the rooms way answers as before.
    CHECK(dn::space::graphOf(doc, {}, err).source == "objects");
    dn::Document plain;
    dn::space::DocOptions o2;
    o2.from = "objects";
    dn::space::graphOf(plain, o2, err);
    CHECK(err.find("no architecture objects") != std::string::npos);

    // Offices behind a curtain wall: their windows are the curtain wall object's.
    dn::Document off;
    const dn::ObjectId m2 = building(off, true);
    off.beginUndo("ArchFromBuilding");
    CHECK(dn::arch::frombuilding::convert(off, {m2}, {}).ok);
    off.endUndo();
    err.clear();
    const dn::space::Graph h = dn::space::graphOf(off, {}, err);
    int floors = 0, lit = 0, fromCw = 0;
    for (const auto& c : h.cells)
        if (c.function == "office" || c.function == "storey") {
            ++floors;
            lit += c.windows > 0;
        }
    for (const auto& op : h.openings)
        if (op.kind == dn::space::OpeningKind::Window && op.source && dn::arch::kindOf(*off.find(op.source)) == Kind::CurtainWall) ++fromCw;
    const auto hw = h.walks();
    int reachedAll = 0;
    for (const auto& c : h.cells) reachedAll += hw[size_t(c.index)] >= 0;
    std::printf("  offices from objects: %zu cells, %d floors, %d with a window (%d windows from the curtain wall), %d reached\n", h.cells.size(), floors, lit,
                fromCw, reachedAll);
    CHECK(h.source == "objects" && floors == 5 && lit == floors && fromCw >= floors && reachedAll == int(h.cells.size()));
}

TEST(arch53_schedule_components)
{
    dn::Document doc;
    const dn::ObjectId mass = building(doc, true);
    const auto t0 = dn::arch::schedule::compute(doc);
    CHECK(t0.curtain && t0.curtain->objects == 0 && !t0.components);
    const double glass0 = t0.curtain ? t0.curtain->glassM2 : 0;
    doc.beginUndo("ArchFromBuilding");
    CHECK(dn::arch::frombuilding::convert(doc, {mass}, {}).ok);
    doc.endUndo();
    const auto t = dn::arch::schedule::compute(doc);
    CHECK(t.components && t.curtain && t.curtain->objects == 1 && t.curtain->buildings == 0);
    std::printf("  curtain wall glass: %.0f m2 as pieces, %.0f m2 as an object\n", glass0, t.curtain ? t.curtain->glassM2 : 0);
    CHECK(t.curtain && std::abs(t.curtain->glassM2 - glass0) < 0.25 * glass0);
    const auto& c = *t.components;
    std::printf("  components: %d columns, %d beams (%.0f m), %d curtain walls (%.0f m2), %d stairs\n", c.columns, c.beams, c.beamM, c.curtainWalls, c.curtainM2, c.stairs);
    CHECK(c.columns > 0 && c.beams > 0 && c.beamM > 100 && c.curtainWalls == 1 && c.curtainM2 > 1000 && c.stairs == 4);
    const std::string csv = dn::arch::schedule::csv(t);
    CHECK(csv.find("\ncomponents,columns,beams") != std::string::npos);
    const std::string js = dn::json::write(dn::arch::schedule::toJson(t));
    CHECK(js.find("\"components\"") != std::string::npos && js.find("\"curtain_walls_m2\"") != std::string::npos);
    // The floor areas stay those of the mass floors (no slab counted twice).
    CHECK(std::abs(t.gfa - t0.gfa) < 1);
}

// Card 53E: find_commands takes Chinese words (no spaces): the Chinese name first, then a label that holds the word.
TEST(arch53_find_commands_chinese)
{
    std::vector<dn::CommandSearchEntry> e(4);
    e[0].name = "ArchColumn", e[0].label = "Column", e[0].zh = "\xE6\x9F\xB1\n\xE6\x9F\xB1";  // 柱
    e[1].name = "ArchBeam", e[1].label = "Beam Between Columns", e[1].zh = "\xE6\xA2\x81\n\xE6\x9F\xB1\xE9\x97\xB4\xE6\xA2\x81";  // 梁 / 柱间梁
    e[2].name = "ArchFromBuilding", e[2].label = "Building to Objects",
    e[2].zh = "\xE6\xA5\xBC\xE8\xBD\xAC\xE5\xAF\xB9\xE8\xB1\xA1\n\xE7\x94\x9F\xE6\x88\x90\xE7\x9A\x84\xE6\xA5\xBC\xE8\xBD\xAC\xE6\x88\x90\xE5\xAF\xB9\xE8\xB1\xA1";  // 楼转对象 / 生成的楼转成对象
    e[3].name = "Point", e[3].label = "Single Point";
    const std::vector<size_t> col = dn::searchCommands(e, "\xE6\x9F\xB1");  // 柱
    CHECK(col.size() == 2 && col[0] == 0 && col[1] == 1);
    const std::vector<size_t> conv = dn::searchCommands(e, "\xE8\xBD\xAC\xE6\x88\x90\xE5\xAF\xB9\xE8\xB1\xA1");  // 转成对象
    CHECK(conv.size() == 1 && conv[0] == 2);
    CHECK(dn::searchCommands(e, "\xE5\xB9\x95\xE5\xA2\x99").empty());  // 幕墙: none of these
    // English words split from Chinese next to them; English as before.
    const std::vector<size_t> mix = dn::searchCommands(e, "column \xE6\x9F\xB1");
    CHECK(!mix.empty() && mix[0] == 0);
    CHECK(dn::searchWords("ArchColumn\xE6\x9F\xB1").size() == 2);
    // Only the label known in Chinese (an empty name line), and a command whose name holds the word (圆柱体): the label wins.
    e[0].zh = "\n\xE6\x9F\xB1";
    e[3].name = "Cylinder", e[3].zh = "\xE5\x9C\x86\xE6\x9F\xB1\xE4\xBD\x93";
    const std::vector<size_t> col2 = dn::searchCommands(e, "\xE6\x9F\xB1");
    CHECK(col2.size() == 3 && col2[0] == 0);
}

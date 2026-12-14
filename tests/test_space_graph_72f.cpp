// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72F (docs/commands/batch72_node_ecosystem.md, "72F"): the space graph (core/SpaceGraph.h). Masses side by side
// and stacked; card 35B's layouts (a corridor plan, two storeys with a stair); a Building Rules building (in memory and
// through BuildingFromMass in the document); the JSON round trip, the batch 53 hook and the two nodes.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <string>

#include "core/ArchRecognize.h"
#include "core/ArchSemantics.h"
#include "core/Document.h"
#include "core/SpaceGraph.h"
#include "core/arch/ArchIntent.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/MassBuilding.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/Evaluator.h"
#include "testing.h"
#include "timing.h"

namespace sp = dn::space;
namespace bld = dn::arch::building;
using namespace dn::nodes;

namespace {

sp::Region rect(double x0, double y0, double x1, double y1)
{
    sp::Region r;
    r.outer = {sp::Pt(x0, y0), sp::Pt(x1, y0), sp::Pt(x1, y1), sp::Pt(x0, y1)};
    return r;
}

sp::CellIn cell(const std::string& name, double x0, double y0, double x1, double y1, double z0, double z1, const std::string& function = {})
{
    sp::CellIn c;
    c.name = name, c.function = function;
    c.plan = {rect(x0, y0, x1, y1)};
    c.z0 = z0, c.z1 = z1;
    return c;
}

bool hasName(const sp::Graph& g, const std::vector<int>& cells, const std::string& name)
{
    for (int c : cells)
        if (g.cells[size_t(c)].name == name) return true;
    return false;
}

dn::json::Value J(const std::string& text)
{
    auto v = dn::json::parse(text);
    CHECK(v.has_value());
    return v ? *v : dn::json::Value::object();
}

bool layout(dn::Document& doc, const std::string& args)
{
    doc.beginUndo("intent layout");
    const auto a = dn::arch::intent::run(doc, "layout", J(args));
    doc.endUndo();
    if (!a.ok()) std::fprintf(stderr, "  layout: %s\n", a.error.c_str());
    return a.ok();
}

ON_Brep* box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    ON_3dPoint c[8] = {ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y0, z0), ON_3dPoint(x1, y1, z0), ON_3dPoint(x0, y1, z0), ON_3dPoint(x0, y0, z1), ON_3dPoint(x1, y0, z1), ON_3dPoint(x1, y1, z1), ON_3dPoint(x0, y1, z1)};
    return ON_BrepBox(c);
}

}  // namespace

TEST(space72f_1_masses)
{
    // Three 6 x 5 m boxes in a row (metres: mm = 0.001), a fourth on the middle one, a fifth apart. No doors: open plan.
    std::vector<sp::CellIn> cs = {cell("A", 0, 0, 6, 5, 0, 3), cell("B", 6, 0, 12, 5, 0, 3), cell("C", 12, 0, 18, 5, 0, 3), cell("D", 6, 0, 12, 5, 3.3, 6.3),
                                  cell("E", 30, 0, 34, 4, 0, 3)};
    sp::Options o;
    o.mm = 0.001;
    sp::Graph g = sp::build(cs, {}, o);
    CHECK(g.cells.size() == 5 && g.levels.size() == 2);
    CHECK(g.openPlan);
    const int A = g.find("A"), B = g.find("B"), C = g.find("C"), D = g.find("D"), E = g.find("E");
    CHECK(A >= 0 && B >= 0 && C >= 0 && D >= 0 && E >= 0);
    if (A < 0 || B < 0 || C < 0 || D < 0 || E < 0) return;
    CHECK(g.beside(B).size() == 2 && hasName(g, g.beside(B), "A") && hasName(g, g.beside(B), "C"));
    CHECK(g.beside(A).size() == 1 && g.beside(E).empty());
    CHECK(g.stacked(B).size() == 1 && g.stacked(B)[0] == D);
    // Faces: 2 walls between cells, a slab (B under D, 30 m2), outside walls round each.
    int walls = 0, slabs = 0;
    double slabArea = 0, outside = 0;
    for (const sp::Face& f : g.faces) {
        if (!f.level && f.b >= 0) ++walls;
        if (f.level && f.b >= 0) ++slabs, slabArea += f.area;
        if (!f.level && f.b < 0) outside += ON_2dVector(f.p1 - f.p0).Length();
    }
    CHECK(walls == 2 && slabs == 1 && std::abs(slabArea - 30) < 1e-6);
    // Outside: A 17 (6 + 6 + 5), B 12, C 17, D 22, E 16.
    CHECK(std::abs(outside - (17 + 12 + 17 + 22 + 16)) < 1e-6);
    CHECK(std::abs(g.cells[size_t(A)].outsideWall - 17) < 1e-6 && std::abs(g.cells[size_t(B)].outsideWall - 12) < 1e-6);
    // Open plan: an entrance assumed in the largest ground cell (A, B and C are equal: the first), D reached up the stair.
    CHECK(g.entrances().size() == 1);
    const sp::Route r = g.route(-1, D);
    CHECK(r.ok);
    if (r.ok) {
        std::printf("  route to D: %.2f m through", r.length);
        for (int c : r.cells) std::printf(" %s", g.cells[size_t(c)].name.c_str());
        std::printf("\n");
        CHECK(r.cells.back() == D && hasName(g, r.cells, "B"));
        CHECK(r.length > 6.6);  // at least the stair's walk (2 x 3.3)
    }
    CHECK(!g.route(-1, E).ok);  // apart: not reached
    const auto w = g.walks();
    CHECK(w[size_t(E)] < 0 && w[size_t(C)] > 0);
    // Shut: no open sides, nothing joined.
    o.openPlan = "no";
    const sp::Graph shut = sp::build(cs, {}, o);
    CHECK(!shut.openPlan && shut.connected(B).empty());
    // A wall 0.3 m thick between two rooms (their edges 0.3 apart) is still one face; 0.8 apart is not (gap 0.5 m).
    std::vector<sp::CellIn> two = {cell("L", 0, 0, 5, 4, 0, 3), cell("R", 5.3, 0, 10, 4, 0, 3), cell("F", 10.8, 0, 14, 4, 0, 3)};
    const sp::Graph t = sp::build(two, {}, o);
    CHECK(t.beside(0).size() == 1 && t.beside(0)[0] == 1);
    CHECK(t.beside(2).empty());
    // A door given on the shared wall: connected through it, and open plan stays off.
    sp::OpeningIn door;
    door.kind = sp::OpeningKind::Door;
    door.at = ON_3dPoint(5.15, 2, 0);
    sp::Options o2;
    o2.mm = 0.001;
    const sp::Graph withDoor = sp::build(two, {door}, o2);
    CHECK(!withDoor.openPlan && withDoor.connected(0).size() == 1 && withDoor.openings.size() == 2 && withDoor.openings[0].face >= 0 && withDoor.openings[1].assumed);  // and the assumed way in
    // A window put on the nearest outside wall.
    sp::OpeningIn win;
    win.kind = sp::OpeningKind::Window;
    win.at = ON_3dPoint(2.5, -0.15, 0.9);
    const sp::Graph withWin = sp::build(two, {door, win}, o2);
    CHECK(withWin.cells[0].windows == 1 && withWin.cells[1].windows == 0);
    CHECK(withWin.noWindow().size() == 2);
}

TEST(space72f_2_corridor_plan)
{
    // An office floor 30 x 14 m, a corridor 2 m wide its whole length, 10 offices off it, windows; card 35B builds it.
    dn::Document doc;
    std::string rooms = R"([{"name": "Corridor", "corridor": true, "width": 2000})";
    for (int i = 1; i <= 10; ++i) rooms += R"(, {"name": "Office )" + std::to_string(i) + R"(", "area": 12, "connect": ["Corridor"]})";
    rooms += "]";
    CHECK(layout(doc, R"({"size": [30000, 14000], "rooms": )" + rooms + R"(, "exits": 2, "windows": true})"));
    testing::Stopwatch watch;
    std::string err;
    const sp::Graph g = sp::graphOf(doc, {}, err);
    const double secs = watch.wall();
    CHECK(err.empty());
    std::printf("  corridor plan: %zu cells, %zu faces, %zu openings in %.3f s\n", g.cells.size(), g.faces.size(), g.openings.size(), secs);
    for (const std::string& l : sp::summaryLines(g)) std::printf("    %s\n", l.c_str());
    CHECK(g.source == "rooms" && g.cells.size() == 11 && g.levels.size() == 1);
    const int corridor = g.find("Corridor");
    CHECK(corridor >= 0);
    if (corridor < 0) return;
    CHECK(g.cells[size_t(corridor)].circulation);
    // Every office beside and joined to the corridor; offices side by side but not joined to each other.
    for (int i = 1; i <= 10; ++i) {
        const int o = g.find("Office " + std::to_string(i));
        CHECK(o >= 0);
        if (o < 0) continue;
        CHECK(hasName(g, g.beside(o), "Corridor"));
        const auto con = g.connected(o);
        CHECK(con.size() == 1 && con[0] == corridor);
        CHECK(g.cells[size_t(o)].windows >= 1);
        CHECK(g.beside(o).size() >= 2);  // the corridor and an office next to it
    }
    // Two exits; the corridor has no window; every office reached through the corridor.
    CHECK(g.entrances().size() == 2);
    const auto nw = g.noWindow();
    CHECK(nw.size() == 1 && nw[0] == corridor);
    const int o5 = g.find("Office 5");
    const sp::Route r = g.route(-1, o5);
    CHECK(r.ok && r.cells.size() == 2 && r.cells[0] == corridor && r.cells[1] == o5);
    if (r.ok) std::printf("  entrance -> Office 5: %.1f m\n", r.length / 1000);
    // The same reach as card 35C's circulation.
    const auto m = dn::arch::recognize(doc, {});
    const auto circ = dn::arch::circulation(m, {});
    const auto walks = g.walks();
    CHECK(circ.unreached.empty());
    for (double w : walks) CHECK(w >= 0);
    // The ground's circulation: the corridor's walk from exit to exit through the offices' doors, close to 30 m.
    const sp::CirculationReading cr = g.circulation(0);
    std::printf("  circulation: %.1f m, %.1f m2\n", cr.length / 1000, cr.area * 1e-6);
    CHECK(cr.cells.size() == 1 && cr.length > 25000 && cr.length < 31000);
    // The answer: route, adjacent and no_window.
    sp::Ask ask;
    ask.query = "route", ask.room = "Office 5";
    const auto ans = sp::answer(g, ask, err);
    CHECK(err.empty() && ans.get("route") && ans.get("route")->flag("reached"));
    ask.query = "adjacent", ask.room = "Office 1";
    CHECK(sp::answer(g, ask, err).get("beside") != nullptr && err.empty());
    ask.query = "no_window", ask.room.clear();
    const auto nwa = sp::answer(g, ask, err);
    CHECK(nwa.get("no_window_circulation") && nwa.get("no_window_circulation")->items.size() == 1 && nwa.get("no_window_rooms")->items.empty());
    ask.query = "route", ask.room = "Office";
    sp::answer(g, ask, err);
    CHECK(err.find("10 cells") != std::string::npos);  // ambiguous: says which
    err.clear();
    ask.query = "nonsense";
    sp::answer(g, ask, err);
    CHECK(!err.empty());
}

TEST(space72f_3_storeys_stair)
{
    // Two storeys on one footprint (card 36A), the stair from the hall to the landing.
    dn::Document doc;
    CHECK(layout(doc, R"({"size": [12000, 8000], "storeys": [
        {"rooms": [{"name": "Hall", "area": 12, "stair": true, "connect": ["outside"]}, {"name": "Living", "area": 30}, {"name": "Kitchen", "area": 14}]},
        {"rooms": [{"name": "Landing", "area": 10, "stair": true}, {"name": "Bed 1", "area": 16}, {"name": "Bed 2", "area": 14}, {"name": "Bath", "area": 6}]}],
        "windows": true})"));
    std::string err;
    const sp::Graph g = sp::graphOf(doc, {}, err);
    CHECK(err.empty() && g.cells.size() == 7 && g.levels.size() == 2);
    const int hall = g.find("Hall"), landing = g.find("Landing"), bed = g.find("Bed 1");
    CHECK(hall >= 0 && landing >= 0 && bed >= 0);
    if (hall < 0 || landing < 0 || bed < 0) return;
    // The stair joins hall and landing; the landing sits on the hall (a slab between them).
    CHECK(hasName(g, g.connected(hall), "Landing"));
    CHECK(hasName(g, g.stacked(landing), "Hall"));
    int stairs = 0;
    for (const sp::Opening& x : g.openings) stairs += x.kind == sp::OpeningKind::Stair;
    CHECK(stairs == 1);
    const sp::Route r = g.route(-1, bed);
    CHECK(r.ok);
    if (r.ok) {
        std::printf("  entrance -> Bed 1: %.1f m through", r.length / 1000);
        for (int c : r.cells) std::printf(" %s", g.cells[size_t(c)].name.c_str());
        std::printf("\n");
        CHECK(r.cells.front() == hall && hasName(g, r.cells, "Landing") && r.cells.back() == bed);
    }
    // From a room: Kitchen to Bed 1 goes through the hall too.
    const sp::Route k = g.route(g.find("Kitchen"), bed);
    CHECK(k.ok && hasName(g, k.cells, "Landing"));
    // Without the stair the upper rooms are not reached.
    doc.beginUndo("delete stair");
    const auto d = dn::arch::intent::run(doc, "delete", J(R"({"kind": "stair"})"));
    doc.endUndo();
    CHECK(d.ok());
    const sp::Graph g2 = sp::graphOf(doc, {}, err);
    const auto w = g2.walks();
    int unreached = 0;
    for (double x : w) unreached += x < 0;
    CHECK(unreached == 4);
}

namespace {

bld::Building slabBuilding(int storeys)
{
    bld::Input in;
    in.footprint.outer = {bld::Pt(0, 0), bld::Pt(48, 0), bld::Pt(48, 16), bld::Pt(0, 16)};
    in.height = 3.0 * storeys + 1.2;
    in.storeys = storeys;
    bld::Rules r;
    r.function = "residential";
    r.storeys = storeys;
    r.units = "on";
    return bld::build(in, r, 0.001);
}

}  // namespace

TEST(space72f_4_building_rules)
{
    testing::Stopwatch buildWatch;
    const bld::Building B = slabBuilding(5);
    const double buildSecs = buildWatch.wall();
    CHECK(B.ok && !B.units.empty());
    if (!B.ok) return;
    std::vector<sp::PieceIn> pieces;
    for (const bld::Piece& p : B.pieces) {
        if (!p.brep) continue;
        sp::PieceIn x;
        x.part = bld::partName(p.part), x.kind = p.kind, x.storey = p.storey, x.function = p.function, x.unit = p.unit, x.geometry = p.brep.get();
        pieces.push_back(x);
    }
    testing::Stopwatch watch;
    std::vector<sp::CellIn> cells;
    std::vector<sp::OpeningIn> openings;
    std::vector<std::string> notes;
    sp::fromPieces(pieces, 1, 0.3, cells, openings, notes);
    sp::Options o;
    o.mm = 0.001;
    const sp::Graph g = sp::build(cells, openings, o);
    const double secs = watch.wall();
    std::printf("  building by rule: %zu flats; graph %zu cells, %zu faces, %zu openings in %.2f s (building %.2f s)\n", B.units.size(), g.cells.size(),
                g.faces.size(), g.openings.size(), secs, buildSecs);
    for (const std::string& l : sp::summaryLines(g)) std::printf("    %s\n", l.c_str());
    CHECK(watch.within(10, "space graph of a 5-storey building"));
    CHECK(g.levels.size() == 5);
    int units = 0, corridors = 0, cores = 0, lobbies = 0;
    for (const sp::Cell& c : g.cells) {
        units += c.kind == "unit", corridors += c.kind == "corridor", cores += c.kind == "core", lobbies += c.kind == "lobby";
    }
    std::printf("  %d flats, %d corridors, %d cores, %d lobbies\n", units, corridors, cores, lobbies);
    CHECK(units == int(B.units.size()));
    CHECK(corridors >= 4 && cores >= 5 && lobbies >= 1);
    // Slabs: each flat over the flat below it (2F to 5F: 3 x 8), the cores' and the corridors' floors too.
    int slabs = 0;
    for (const sp::Face& f : g.faces) slabs += f.level && f.b >= 0;
    std::printf("  %d slabs between cells\n", slabs);
    CHECK(slabs >= 3 * 8 + 4);
    // Every flat joined to a corridor, has a window, and is reached from the entrance (up the cores' stairs).
    const auto walks = g.walks();
    int flatsReached = 0, flatsLit = 0, flatsOnCorridor = 0;
    for (const sp::Cell& c : g.cells) {
        if (c.kind != "unit") continue;
        flatsReached += walks[size_t(c.index)] >= 0;
        flatsLit += c.windows > 0;
        bool onCorridor = false;  // a flat across where a core cuts the corridor opens onto both pieces
        for (int o2 : g.connected(c.index)) onCorridor = onCorridor || g.cells[size_t(o2)].kind == "corridor";
        flatsOnCorridor += onCorridor;
    }
    std::printf("  flats reached %d, with windows %d, onto a corridor %d\n", flatsReached, flatsLit, flatsOnCorridor);
    CHECK(flatsReached == units && flatsLit == units && flatsOnCorridor == units);
    // Corridors have no window; a flat on the top storey is beside other flats and the corridor.
    int corridorsDark = 0;
    for (int c : g.noWindow()) corridorsDark += g.cells[size_t(c)].kind == "corridor";
    CHECK(corridorsDark == corridors);
    const int top = g.find("Unit 501");
    CHECK(top >= 0);
    if (top >= 0) {
        const sp::Route r = g.route(-1, top);
        CHECK(r.ok && r.cells.size() >= 6);  // lobby, core 1F .. core 5F, corridor, flat
        if (r.ok) {
            std::printf("  entrance -> Unit 501: %.1f m through", r.length);
            for (int c : r.cells) std::printf(" %s", g.cells[size_t(c)].name.c_str());
            std::printf("\n");
        }
        int stairsOnIt = 0;
        for (int k : r.openings) stairsOnIt += g.openings[size_t(k)].kind == sp::OpeningKind::Stair;
        CHECK(stairsOnIt == 4);
    }
    // The ground's circulation is its lobby.
    const sp::CirculationReading cr = g.circulation(0);
    CHECK(!cr.cells.empty() && cr.length > 0);
    const sp::CirculationReading c2 = g.circulation(2);
    std::printf("  ground circulation %.1f m, 3F corridor %.1f m\n", cr.length, c2.length);
    CHECK(c2.length > 20);  // a double-loaded corridor along a 48 m slab
}

TEST(space72f_5_document_rules_and_hook)
{
    // BuildingFromMass on a box: its flats and corridors made again in memory.
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    doc.beginUndo("mass");
    const dn::ObjectId mass = doc.add(*std::unique_ptr<ON_Brep>(box(0, 0, 0, 40, 15, 16.2)), 0);
    doc.endUndo();
    dn::arch::massbuilding::Options mo;
    mo.function = "residential";
    mo.structure = "none";
    mo.floors = false;
    mo.facade = "windows";
    doc.beginUndo("building");
    const auto made = dn::arch::massbuilding::make(doc, {mass}, mo);
    doc.endUndo();
    CHECK(made.ok);
    testing::Stopwatch watch;
    std::string err;
    const sp::Graph g = sp::graphOf(doc, {}, err);
    std::printf("  BuildingFromMass: %zu cells on %zu levels from %s in %.2f s\n", g.cells.size(), g.levels.size(), g.source.c_str(), watch.wall());
    CHECK(err.empty() && g.source == "rules");
    int units = 0;
    for (const sp::Cell& c : g.cells) units += c.kind == "unit";
    CHECK(units > 0);
    sp::DocOptions massesOnly;
    massesOnly.from = "masses";
    massesOnly.ids = {mass};
    const sp::Graph gm = sp::graphOf(doc, massesOnly, err);
    CHECK(err.empty() && gm.cells.size() == 1 && gm.source == "masses");
    sp::DocOptions bad;
    bad.from = "rooms";
    sp::graphOf(doc, bad, err);
    CHECK(err.find("no rooms") != std::string::npos);
    // Batch 53's hook: a source asked first; its cells and openings (with their cells set) used as they are.
    sp::setSpaceSource([](const dn::Document&, const sp::DocOptions&, std::vector<sp::CellIn>& cells, std::vector<sp::OpeningIn>& openings, std::string& source,
                          std::vector<std::string>&) {
        cells = {cell("Hall", 0, 0, 4, 4, 0, 3000), cell("Room", 4, 0, 8, 4, 0, 3000)};
        sp::OpeningIn d;
        d.kind = sp::OpeningKind::Door, d.a = 0, d.b = 1, d.at = ON_3dPoint::UnsetPoint;
        sp::OpeningIn out;
        out.kind = sp::OpeningKind::Door, out.a = 0, out.b = -1, out.at = ON_3dPoint::UnsetPoint;
        openings = {d, out};
        source = "objects53";
        return true;
    });
    err.clear();
    const sp::Graph h = sp::graphOf(doc, {}, err);
    sp::setSpaceSource(nullptr);
    CHECK(err.empty() && h.source == "objects53" && h.cells.size() == 2 && h.connected(1).size() == 1 && h.route(-1, 1).ok);
}

TEST(space72f_6_json_and_nodes)
{
    std::vector<sp::CellIn> cs = {cell("A", 0, 0, 6, 5, 0, 3), cell("B", 6, 0, 12, 5, 0, 3), cell("C", 6, 0, 12, 5, 3.3, 6.3)};
    sp::Options o;
    o.mm = 0.001;
    const sp::Graph g = sp::build(cs, {}, o);
    sp::Graph back;
    std::string why;
    CHECK(sp::fromJson(sp::toJson(g), back, why));
    CHECK(back.cells.size() == g.cells.size() && back.faces.size() == g.faces.size() && back.openings.size() == g.openings.size());
    CHECK(std::abs(back.route(-1, 2).length - g.route(-1, 2).length) < 1e-6);
    CHECK(dn::json::write(sp::answer(back, {}, why)) == dn::json::write(sp::answer(g, {}, why)));
    CHECK(!sp::fromJson(dn::json::Value::object(), back, why));

    // The nodes: three boxes (with names) into Space Graph, its Graph into Space Query.
    dn::Document model;
    Graph ng;
    Evaluator ev(ng);
    EvalContext ctx;
    ctx.model = &model;  // millimetres
    namespace at = dn::nodes::attr;
    auto named = [](ON_Brep* b, const char* name) {
        auto a = std::make_shared<at::Attributes>();
        const Value v = Value::text(name);
        a->columns.push_back(at::makeColumn("name", at::Domain::Detail, at::AType::Text, 1, &v));
        return at::withAttributes(Value::geometry(std::shared_ptr<const ON_Geometry>(b)), a);
    };
    const NodeId sg = ng.add("space.graph"), sq = ng.add("space.query");
    CHECK(sg && sq);
    ng.setValue(sg, "Spaces", {named(box(0, 0, 0, 6000, 5000, 3000), "Hall"), named(box(6000, 0, 0, 12000, 5000, 3000), "Living"),
                               named(box(6000, 0, 3300, 12000, 5000, 6300), "Bedroom")});
    CHECK(ng.connect(sg, "Graph", sq, "Graph"));
    ng.setValue(sq, "Room", {Value::text("Bedroom")});
    ev.runAll(ctx);
    const NodeState* s = ng.state(sg);
    CHECK(s && s->error.empty());
    if (!s || !s->error.empty()) {
        if (s) std::printf("  space.graph: %s\n", s->error.c_str());
        return;
    }
    CHECK(s->outputs[0].size() == 3 && s->outputs[2].size() == 3 && s->outputs[5].size() == 1 && s->outputs[6].size() == 2 && s->outputs[9].size() == 1);
    CHECK(*s->outputs[2][0].asText() == "Hall");
    const at::AttrPtr pa = at::attributesOf(s->outputs[0][0]);
    CHECK(pa && pa->find("area_m2") && std::abs(pa->find("area_m2")->num[0] - 30) < 1e-6);
    const NodeState* q = ng.state(sq);
    CHECK(q && q->error.empty());
    if (q && q->error.empty()) {
        CHECK(q->outputs[0].size() == 3 && *q->outputs[0].back().asText() == "Bedroom");  // Hall (the entrance), Living, up the stair
        CHECK(q->outputs[1].size() == 1 && q->outputs[2].size() == 1 && *q->outputs[2][0].asNumber() > 6600);
    }
    for (const char* query : {"adjacent", "connected", "no_window", "circulation", "summary"}) {
        ng.setValue(sq, "Query", {Value::text(query)});
        ng.setValue(sq, "Room", {Value::text("Living")});
        ev.runAll(ctx);
        q = ng.state(sq);
        CHECK(q && q->error.empty() && q->outputs[3].size() == 1);
    }
    ng.setValue(sq, "Query", {Value::text("adjacent")});
    ev.runAll(ctx);
    CHECK(ng.state(sq)->outputs[0].size() == 2);  // Hall beside, Bedroom above
    ng.setValue(sq, "Query", {Value::text("bogus")});
    ev.runAll(ctx);
    CHECK(!ng.state(sq)->error.empty());
}

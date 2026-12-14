// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 57 (docs/commands/batch57_plan.md): architectural drawings and sheets. Card 57A: a plan, a section and an
// elevation made from a small 35A house (walls, a partition, a door, a window, a slab, two rooms): the cut walls filled
// black, the door's leaf and swing, the window's three lines, the slab cut in the section, the ground line and the
// earth, the elevation's outline; the same paper size in millimetre and metre models; kept in the document (JSON,
// undo); placed into the model and placed again; the DrawingView command.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <unistd.h>
#include <memory>
#include <string>
#include <vector>

#include "core/ArchDrawings.h"
#include "core/ArchDrawingsImpl.h"
#include "core/DrawingSheets.h"
#include "core/Layouts.h"
#include "core/Print.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/History.h"
#include "core/LayerNames.h"
#include "core/ToolsFiles.h"
#include "core/arch/ArchObject.h"
#include "testing.h"

namespace {

namespace dw = dn::drawings;
using Kind = dn::arch::Kind;

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
dn::json::Value J(const char* t) { return *dn::json::parse(t); }

struct House {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    std::vector<dn::ObjectId> walls;
    dn::ObjectId door = 0, window = 0, partition = 0, slab = 0;
    explicit House(bool openings = true)
    {
        run.onMessage([this](const std::string& s) { said.push_back(s); });
        player.onMessage([this](const std::string& s) { said.push_back(s); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
        doc.beginUndo("house");
        dn::arch::addLevels(doc, 3, 0, 3000);
        walls = dn::arch::addWalls(doc, {P(0, 0), P(10000, 0), P(10000, 6000), P(0, 6000)}, true, J("{\"thickness\": 200, \"location\": \"center\"}"));
        partition = dn::arch::addWalls(doc, {P(4000, 0), P(4000, 6000)}, false, J("{\"thickness\": 200, \"location\": \"center\"}")).front();
        if (openings) {
            door = dn::arch::addOpening(doc, Kind::Door, partition, J("{\"along\": 3000, \"width\": 900}"), std::nullopt);
            window = dn::arch::addOpening(doc, Kind::Window, walls[0], J("{\"width\": 1500, \"sill\": 900, \"height\": 1500}"), P(2000, 0, 0));
        }
        dn::arch::addRoomAt(doc, P(2000, 3000), J("{\"name\": \"Living\", \"use\": \"living\"}"));
        dn::arch::addRoomAt(doc, P(7000, 3000), J("{\"name\": \"Bedroom\", \"use\": \"bedroom\"}"));
        std::string why;
        slab = dn::arch::create(doc, Kind::Slab, J("{\"level\": \"Level 2\", \"thickness\": 200}"), {P(-100, -100, 3000), P(10100, -100, 3000), P(10100, 6100, 3000), P(-100, 6100, 3000)}, &why);
        doc.endUndo();
    }
    std::string line(const std::string& text)
    {
        const size_t from = said.size();
        player.play(dn::commandFileLines(text), "test");
        std::string out;
        for (size_t i = from; i < said.size(); ++i) out += said[i] + "\n";
        if (std::getenv("DN57_VERBOSE")) std::printf("> %s\n%s", text.c_str(), out.c_str()), std::fflush(stdout);
        return out;
    }
};

double ringArea(const std::vector<ON_2dPoint>& r)
{
    double s = 0;
    for (size_t i = 0; i < r.size(); ++i) s += r[i].x * r[(i + 1) % r.size()].y - r[(i + 1) % r.size()].x * r[i].y;
    return std::abs(s) / 2;
}
bool inside(const std::vector<ON_2dPoint>& r, const ON_2dPoint& p)
{
    bool in = false;
    for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++)
        if ((r[i].y > p.y) != (r[j].y > p.y) && p.x < (r[j].x - r[i].x) * (p.y - r[i].y) / (r[j].y - r[i].y) + r[i].x) in = !in;
    return in;
}
// Even-odd area of a fill: a ring inside an odd number of others is a hole.
double fillArea(const dw::Drawing& d, const std::string& what)
{
    double a = 0;
    for (const auto& f : d.fills) {
        if (f.what != what) continue;
        for (size_t i = 0; i < f.rings.size(); ++i) {
            if (f.rings[i].empty()) continue;
            int around = 0;
            for (size_t j = 0; j < f.rings.size(); ++j)
                if (j != i && !f.rings[j].empty() && inside(f.rings[j], f.rings[i][0])) ++around;
            a += (around % 2 ? -1 : 1) * ringArea(f.rings[i]);
        }
    }
    return a;
}
int countPen(const dw::Drawing& d, dw::Pen p)
{
    int n = 0;
    for (const auto& l : d.lines) n += l.pen == p;
    return n;
}
double length(const dw::Line& l)
{
    double s = 0;
    for (size_t i = 1; i < l.pts.size(); ++i) s += l.pts[i].DistanceTo(l.pts[i - 1]);
    return s;
}
dw::View view(const std::string& name, dw::Kind k)
{
    dw::View v;
    v.name = name;
    v.kind = k;
    return v;
}

}  // namespace

TEST(drawings_57a_plan_cut_door_window)
{
    House h;
    dw::View v = view("1F Plan", dw::Kind::Plan);
    v.level = "1F";
    const auto t0 = std::chrono::steady_clock::now();
    const dw::Drawing d = dw::draw(h.doc, v);
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    CHECK(d.ok);
    CHECK(std::abs(d.cutZ - 1200) < 1e-6 && std::abs(d.floorZ) < 1e-6 && d.levelName == "Level 1");
    // The walls' cut: the ring of the outer walls and the partition, less the door and the window.
    const double walls = (10200.0 * 6200 - 9800.0 * 5800) + 200.0 * 5800;
    const double poche = fillArea(d, "poche");
    CHECK(poche > walls - 200 * (900 + 1500) - 2e5 && poche < walls - 200 * 900 + 2e5);
    for (const auto& f : d.fills) CHECK(f.what != "poche" || f.color == ON_Color(0, 0, 0));
    CHECK(countPen(d, dw::Pen::Cut) >= 2);
    // The door: a leaf 900 long (near) and its swing (far); the window: three glass lines 1500 long.
    int leaf = 0, swing = 0, glass = 0;
    for (const auto& l : d.lines) {
        if (l.pen == dw::Pen::Near && std::abs(length(l) - 900) < 1) ++leaf;
        if (l.pen == dw::Pen::Far && std::abs(length(l) - 900 * ON_PI / 2) < 5) ++swing;
        if (l.pen == dw::Pen::Glass && std::abs(length(l) - 1500) < 1) ++glass;
    }
    if (std::getenv("DN57_VERBOSE")) {
        std::printf("poche %.0f (walls %.0f) leaf %d swing %d glass %d\n", poche, walls, leaf, swing, glass);
        for (const auto& l : d.lines) std::printf("  pen %d len %.1f pts %zu\n", int(l.pen), length(l), l.pts.size());
        for (const auto& f : d.fills) std::printf("  fill %s rings %zu\n", f.what.c_str(), f.rings.size());
        for (dn::ObjectId id : {h.window, h.door})
            if (const auto* o = h.doc.find(id)) {
                const auto od = dn::arch::dataOf(*o);
                std::printf("  %s: %s pts %zu z %.0f\n", dw::whatOf(*o).c_str(), od ? dn::json::write(od->params).c_str() : "-", od ? od->pts.size() : 0, od && !od->pts.empty() ? od->pts[0].z : -1.0);
            }
    }
    CHECK(leaf == 1 && swing == 1 && glass == 3);
    // At 1:100 the house is about 102 x 62 mm on paper, with its title under it.
    if (std::getenv("DN57_VERBOSE")) std::printf("paper %.1f x %.1f\n", d.paperWidth(), d.paperHeight());
    CHECK(d.paperWidth() > 100 && d.paperWidth() < 175 && d.paperHeight() > 62 && d.paperHeight() < 130);
    bool title = false;
    for (const auto& t : d.labels) title = title || (t.what == "title" && t.text == "1F Plan");
    CHECK(title);
    CHECK(secs < 2.0);
    // The second floor: the slab's edge seen below the cut (nothing cut there but the slab's own walls: none).
    v.level = "2";
    const dw::Drawing d2 = dw::draw(h.doc, v);
    CHECK(d2.levelName == "Level 2" && std::abs(d2.floorZ - 3000) < 1e-6);
    // A floor that is not there.
    v.level = "9F";
    const dw::Drawing d9 = dw::draw(h.doc, v);
    CHECK(!d9.ok && !d9.notes.empty() && has(d9.notes[0], "no floor 9F"));
    // Without openings the cut is the whole wall.
    House plain(false);
    v.level = "1F";
    CHECK(fillArea(dw::draw(plain.doc, v), "poche") > poche + 200 * 2000);
}

TEST(drawings_57a_section_and_elevation)
{
    House h;
    dw::View s = view("Section A", dw::Kind::Section);  // along x through the middle, looking north
    const dw::Drawing d = dw::draw(h.doc, s);
    CHECK(d.ok);
    CHECK(std::abs(d.forward.y - 1) < 1e-9 && std::abs(d.right.x - 1) < 1e-9);
    // Cut: the two end walls, the partition and the slab, black.
    CHECK(d.cutObjects >= 4);
    int black = 0;
    for (const auto& f : d.fills) black += f.what == "poche" && f.color == ON_Color(0, 0, 0);
    CHECK(black >= 4);
    // The slab's cut lies at 2800..3000 in the drawing's y.
    bool slab = false;
    for (const auto& f : d.fills)
        for (const auto& r : f.rings) {
            double y0 = 1e9, y1 = -1e9;
            for (const auto& p : r) y0 = std::min(y0, p.y), y1 = std::max(y1, p.y);
            slab = slab || (std::abs(y0 - 2800) < 1 && std::abs(y1 - 3000) < 1);
        }
    CHECK(slab);
    // The ground: one heavy line at z 0 and the earth hatched under it; the north wall seen behind.
    CHECK(countPen(s.kind == dw::Kind::Section ? d : d, dw::Pen::Ground) == 1 && countPen(d, dw::Pen::Thin) > 20);
    CHECK(countPen(d, dw::Pen::Near) + countPen(d, dw::Pen::Far) > 0);
    // Along y, looking east.
    s.axis = "y";
    const dw::Drawing dy = dw::draw(h.doc, s);
    CHECK(dy.ok && std::abs(dy.forward.x - 1) < 1e-9);
    // A cut line given: from (5000,-2000) to (5000,8000) looks west.
    s.line = std::array<ON_3dPoint, 2>{P(5000, -2000), P(5000, 8000)};
    const dw::Drawing dl = dw::draw(h.doc, s);
    CHECK(dl.ok && std::abs(dl.forward.x + 1) < 1e-9);

    dw::View e = view("South", dw::Kind::Elevation);
    const dw::Drawing de = dw::draw(h.doc, e);
    CHECK(de.ok && de.cutObjects == 0 && countPen(de, dw::Pen::Outline) > 0 && countPen(de, dw::Pen::Ground) == 1);
    CHECK(de.paperWidth() > 102 && de.paperHeight() > 30);
    // The window seen in the south wall (far lines inside the outline).
    CHECK(countPen(de, dw::Pen::Far) + countPen(de, dw::Pen::Near) >= 4);
    e.facing = "west";
    CHECK(dw::draw(h.doc, e).ok);
    e.facing = "up";
    const dw::Drawing bad = dw::draw(h.doc, e);
    CHECK(!bad.ok && has(bad.notes[0], "facing"));
}

// A floor's partitions as one object (as BuildingFromMass makes them): its box spans both ways, but one of its walls
// runs along the middle; the default section line keeps clear of it rather than cutting the wall in its own plane.
TEST(drawings_57a_section_line_clear_of_joined_walls)
{
    dn::Document doc;
    ON_Brep parts;
    for (double x : {4900.0, 9900.0, 14900.0}) {
        const ON_3dPoint c[8] = {P(x, 0, 0), P(x + 200, 0, 0), P(x + 200, 6000, 0), P(x, 6000, 0),
                                 P(x, 0, 3000), P(x + 200, 0, 3000), P(x + 200, 6000, 3000), P(x, 6000, 3000)};
        std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
        parts.Append(*b);
    }
    doc.beginUndo("partitions");
    const dn::ObjectId id = doc.add(parts);
    doc.setObjectUserStrings(id, {{"building.part", "partition"}});
    doc.endUndo();
    dw::View s = view("Section B", dw::Kind::Section);
    s.axis = "y";
    const auto ab = dw::sectionLine(doc, s);
    CHECK(ab.has_value());
    if (ab) {
        const double x = (*ab)[0].x;
        CHECK(std::abs((*ab)[1].x - x) < 1e-9);
        CHECK(x < 9900 - 300 || x > 10100 + 300);
        CHECK(std::abs(x - 10000) < 2600);  // still near the middle
    }
    // The drawing cuts the walls across, not along: no black fill as long as a wall.
    const dw::Drawing d = dw::draw(doc, s);
    CHECK(d.ok);
    double widest = 0;
    for (const auto& f : d.fills)
        if (f.what == "poche")
            for (const auto& r : f.rings) {
                double x0 = 1e300, x1 = -1e300;
                for (const auto& q : r) x0 = std::min(x0, q.x), x1 = std::max(x1, q.x);
                widest = std::max(widest, x1 - x0);
            }
    CHECK(widest < 1000);
}

TEST(drawings_57a_units_and_masses)
{
    // A plain mass 20 x 12 x 9 m, in millimetres and in metres: the same paper size; its cut light grey.
    for (int metres = 0; metres < 2; ++metres) {
        dn::Document doc;
        if (metres) doc.changeUnits(ON::LengthUnitSystem::Meters, 0.001);
        const double u = metres ? 1.0 : 1000.0;
        const ON_3dPoint c[8] = {P(0, 0, 0), P(20 * u, 0, 0), P(20 * u, 12 * u, 0), P(0, 12 * u, 0), P(0, 0, 9 * u), P(20 * u, 0, 9 * u), P(20 * u, 12 * u, 9 * u), P(0, 12 * u, 9 * u)};
        std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
        doc.beginUndo("box");
        doc.add(*b);
        doc.endUndo();
        dw::View p = view("Plan", dw::Kind::Plan);
        p.scale = 200;
        const dw::Drawing d = dw::draw(doc, p);
        CHECK(d.ok && std::abs(d.cutZ - 1.2 * u) < 1e-9);
        CHECK(std::abs(fillArea(d, "poche") - 240 * u * u) < 1e-6 * u * u);
        int poches = 0;
        for (const auto& f : d.fills) poches += f.what == "poche" && f.color == ON_Color(208, 208, 208);
        CHECK(poches == 1);
        // 20 m at 1:200 is 100 mm; the title under it adds a little height.
        double x0 = 1e300, x1 = -1e300;
        for (const auto& f : d.fills)
            if (f.what == "poche")
            for (const auto& r : f.rings)
                for (const auto& q : r) x0 = std::min(x0, q.x), x1 = std::max(x1, q.x);
        CHECK(std::abs((x1 - x0) / d.unitsPerMm - 100) < 1e-6);
        dw::View e = view("East", dw::Kind::Elevation);
        e.facing = "east";
        e.scale = 200;
        const dw::Drawing de = dw::draw(doc, e);
        CHECK(de.ok && de.paperHeight() > 45 && de.paperHeight() < 75);
        // Poche grey and none.
        p.poche = "none";
        for (const auto& f : dw::draw(doc, p).fills) CHECK(f.what != "poche");
    }
}

TEST(drawings_57a_kept_placed_and_command)
{
    House h;
    dw::Set set;
    dw::View p = view("1F Plan", dw::Kind::Plan);
    p.level = "1F";
    p.layers = {"Default"};
    p.annotate.dims = false;
    dw::View s = view("Section A", dw::Kind::Section);
    s.line = std::array<ON_3dPoint, 2>{P(0, 3000), P(10000, 3000)};
    s.depth = 4000;
    dw::View e = view("South", dw::Kind::Elevation);
    e.facing = "90";
    e.scale = 50;
    set.views = {p, s, e};
    const auto back = dw::parseSet(dw::setJson(set));
    CHECK(back && *back == set);
    // Changes name only what changes; bad fields are refused with a reason.
    dw::View c = p;
    std::string why;
    CHECK(dw::parseView(J("{\"cut\": 1.5, \"scale\": \"1:200\"}"), c, &why) && c.cut == 1.5 && c.scale == 200 && c.level == "1F");
    CHECK(!dw::parseView(J("{\"kind\": \"perspective\"}"), c, &why) && has(why, "plan, section or elevation"));
    CHECK(!dw::parseView(J("{\"scael\": 100}"), c, &why) && has(why, "no such key"));
    CHECK(!dw::parseView(J("{\"facing\": \"up\"}"), c, &why) && has(why, "facing"));
    CHECK(!dw::parseView(J("{\"annotate\": {\"dim\": true}}"), c, &why) && has(why, "annotate.dim"));
    // Kept in the document, undoable.
    h.doc.beginUndo("views");
    dw::store(h.doc, set, "views");
    h.doc.endUndo();
    CHECK(dw::read(h.doc) == set);
    CHECK(h.doc.undo());
    CHECK(dw::read(h.doc).views.empty());
    CHECK(h.doc.redo());
    CHECK(dw::read(h.doc).views.size() == 3);
    CHECK(dw::freeName(set, "1F Plan") == "1F Plan 2" && dw::freeName(set, "x") == "x");

    // Placed beside the model, then placed again (replaced, not doubled).
    dw::View plan = view("P", dw::Kind::Plan);
    const dw::Drawing d = dw::draw(h.doc, plan);
    h.doc.beginUndo("place");
    const auto ids = dw::place(h.doc, d, dw::defaultPlace(h.doc, d));
    h.doc.endUndo();
    CHECK(!ids.empty());
    const dn::Object* first = h.doc.find(ids.front());
    CHECK(first && dn::layerFullName(h.doc, first->layer) == "Drawings::P");
    double minX = 1e300;
    for (auto id : ids) {
        const auto* g = h.doc.find(id)->geometry.get();
        // A text's own box needs its style: its plane's origin stands for it.
        minX = std::min(minX, ON_Text::Cast(g) ? ON_Text::Cast(g)->Plane().origin.x : g->BoundingBox().m_min.x);
    }
    if (std::getenv("DN57_VERBOSE"))
        for (auto id : ids) {
            const auto* g = h.doc.find(id)->geometry.get();
            if (g->BoundingBox().m_min.x < 10200) std::printf("low: %s %.0f\n", g->ClassId()->ClassName(), g->BoundingBox().m_min.x);
        }
    CHECK(minX > 10200);
    h.doc.beginUndo("place");
    const auto again = dw::place(h.doc, dw::draw(h.doc, plan), dw::defaultPlace(h.doc, d));
    h.doc.endUndo();
    int placed = 0;
    for (const auto& o : h.doc.objects())
        for (const auto& [k, v] : o.userStrings) placed += k == dw::kPlacedKey;
    CHECK(placed == int(again.size()) && again.size() == ids.size());

    // The command.
    std::string out = h.line("DrawingView Name=\"Ground floor\" New=Plan Level=1F Scale=50 Enter");
    CHECK(has(out, "Ground floor kept") && has(out, "1:50"));
    out = h.line("DrawingView New=Section Axis=y Enter");
    CHECK(has(out, "Section B kept"));  // Section A is the one made above
    out = h.line("DrawingView New=Elevation Facing=north Enter");
    CHECK(has(out, "North Elevation kept"));
    out = h.line("DrawingView List Enter");
    CHECK(has(out, "Ground floor (plan, 1F, cut 1.2 m, 1:50)") && has(out, "North Elevation (elevation, north"));
    out = h.line("DrawingView Place=\"Section A\" Enter");
    CHECK(has(out, "placed in the model"));
    out = h.line("DrawingView Delete=\"North Elevation\" Enter");
    CHECK(has(out, "deleted") && dw::read(h.doc).findView("North Elevation") < 0);
    out = h.line("DrawingView New=Elevation Facing=up Enter");
    CHECK(has(out, "facing is"));
}

// ---------------------------------------------------------------- 57B: annotation

namespace {

std::vector<const dw::Label*> labelsOf(const dw::Drawing& d, const std::string& what)
{
    std::vector<const dw::Label*> out;
    for (const auto& l : d.labels)
        if (l.what == what) out.push_back(&l);
    return out;
}
bool hasLabel(const dw::Drawing& d, const std::string& what, const std::string& text)
{
    for (const auto& l : d.labels)
        if (l.what == what && l.text == text) return true;
    return false;
}
// A label's box on paper (mm, the drawing's own coordinates / unitsPerMm), rough widths.
ON_BoundingBox labelBox(const dw::Drawing& d, const dw::Label& l)
{
    const double k = d.unitsPerMm;
    const double w = 0.62 * l.height * double(l.text.size()) * k, hgt = l.height * k;
    double x0 = l.at.x - (l.align == 1 ? w / 2 : l.align == 2 ? w : 0);
    ON_BoundingBox b;
    if (std::abs(l.angle) < 0.1) {
        b.Set(ON_3dPoint(x0, l.at.y, 0), false);
        b.Set(ON_3dPoint(x0 + w, l.at.y + hgt, 0), true);
    } else {  // upright text: x and y swapped
        x0 = l.at.y - (l.align == 1 ? w / 2 : l.align == 2 ? w : 0);
        b.Set(ON_3dPoint(l.at.x - hgt, x0, 0), false);
        b.Set(ON_3dPoint(l.at.x, x0 + w, 0), true);
    }
    return b;
}

}  // namespace

TEST(drawings_57b_plan_dims_rooms_north)
{
    House h;
    dw::View v = view("1F Plan", dw::Kind::Plan);
    v.level = "1F";
    const dw::Drawing d = dw::draw(h.doc, v);
    CHECK(d.ok);
    // Rooms: name and area (Living 4000 x 6000 less half walls: ~ 3.9 x 5.8 = 22.6 m2).
    const auto rooms = labelsOf(d, "room");
    CHECK(rooms.size() >= 4);
    CHECK(hasLabel(d, "room", "Living"));
    CHECK(hasLabel(d, "room", "Bedroom"));
    bool area = false;
    for (const auto* l : rooms) area = area || (has(l->text, "m²") && (has(l->text, "22.") || has(l->text, "23.")));
    CHECK(area);
    // The overall dimension 10200 (the walls' outer faces) and 6200; the chains' pieces add up to it.
    std::vector<double> dims;
    for (const auto* l : labelsOf(d, "dim")) dims.push_back(std::atof(l->text.c_str()));
    CHECK(std::find(dims.begin(), dims.end(), 10200.0) != dims.end() || std::find(dims.begin(), dims.end(), 10000.0) != dims.end());
    CHECK(std::find(dims.begin(), dims.end(), 6200.0) != dims.end() || std::find(dims.begin(), dims.end(), 6000.0) != dims.end());
    // The window's chain: 1500 for the window.
    CHECK(std::find(dims.begin(), dims.end(), 1500.0) != dims.end());
    // North arrow, level text, the title.
    CHECK(!labelsOf(d, "north").empty());
    CHECK(!labelsOf(d, "title").empty());
    // No dimension text over another.
    const auto ds = labelsOf(d, "dim");
    int overlaps = 0;
    for (size_t i = 0; i < ds.size(); ++i)
        for (size_t j = i + 1; j < ds.size(); ++j) {
            ON_BoundingBox a = labelBox(d, *ds[i]), b = labelBox(d, *ds[j]);
            ON_BoundingBox x;
            if (x.Intersection(a, b) && x.Diagonal().x > 1e-6 && x.Diagonal().y > 1e-6) ++overlaps;
        }
    CHECK(overlaps == 0);
    // Dimensions sit outside the building (below or to the left of it).
    for (const auto* l : ds) CHECK(l->at.y < -100 || l->at.x < -100 || l->at.x > 10100 || l->at.y > 6100);
}

TEST(drawings_57b_grids_from_columns)
{
    House h(false);
    h.doc.beginUndo("columns");
    std::string why;
    for (double x : {0.0, 5000.0, 10000.0})
        for (double y : {0.0, 6000.0}) dn::arch::create(h.doc, Kind::Column, J("{\"width\": 400, \"depth\": 400, \"height\": 3000}"), {P(x, y, 0)}, &why);
    h.doc.endUndo();
    dw::View v = view("1F Plan", dw::Kind::Plan);
    v.level = "1F";
    const dw::Drawing d = dw::draw(h.doc, v);
    CHECK(d.ok);
    // Three bubbles along x (1, 2, 3) and two along y (A, B).
    CHECK(hasLabel(d, "grid", "1"));
    CHECK(hasLabel(d, "grid", "2"));
    CHECK(hasLabel(d, "grid", "3"));
    CHECK(hasLabel(d, "grid", "A"));
    CHECK(hasLabel(d, "grid", "B"));
    CHECK(!hasLabel(d, "grid", "4"));
    CHECK(countPen(d, dw::Pen::Grid) >= 5);
    // The grid chain: 5000, 5000.
    int fives = 0;
    for (const auto* l : labelsOf(d, "dim")) fives += l->text == "5000";
    CHECK(fives >= 2);
}

TEST(drawings_57b_section_levels_and_marks)
{
    House h;
    dw::View s = view("Section A", dw::Kind::Section);
    s.axis = "x";
    dw::View p = view("1F Plan", dw::Kind::Plan);
    p.level = "1F";
    const std::vector<dw::View> set{p, s};
    const dw::Drawing d = dw::draw(h.doc, s, &set);
    CHECK(d.ok);
    // Level marks: ±0.000 and +3.000 (metres), with the levels' names.
    CHECK(hasLabel(d, "level", "±0.000"));
    CHECK(hasLabel(d, "level", "+3.000"));
    bool named = false;
    for (const auto* l : labelsOf(d, "level")) named = named || has(l->text, "1F") || has(l->text, "Level 1");
    CHECK(named);
    // The plan shows where the section cuts: its letter twice, at both ends.
    const dw::Drawing pd = dw::draw(h.doc, p, &set);
    int marks = 0;
    for (const auto* l : labelsOf(pd, "mark")) marks += l->text == "A";
    CHECK(marks == 2);
    // A storey chain on the side: 3000.
    bool storey = false;
    for (const auto* l : labelsOf(d, "dim")) storey = storey || l->text == "3000";
    CHECK(storey);
}

TEST(drawings_57b_switches_off)
{
    House h;
    dw::View v = view("1F Plan", dw::Kind::Plan);
    v.level = "1F";
    v.annotate = dw::Annotate{false, false, false, false, false, false, false};
    const dw::Drawing d = dw::draw(h.doc, v);
    CHECK(d.ok);
    CHECK(d.labels.empty());
    // Annotation off: the drawing is smaller on paper than with it on.
    dw::View on = view("1F Plan", dw::Kind::Plan);
    on.level = "1F";
    const dw::Drawing e = dw::draw(h.doc, on);
    CHECK(e.paperWidth() > d.paperWidth() + 10);
    CHECK(e.paperHeight() > d.paperHeight() + 10);
}

// ---------------------------------------------------------------- 57C: sheets

namespace {

dw::SheetItem item(const std::string& n)
{
    dw::SheetItem it;
    it.view = n;
    return it;
}
dw::Set houseSet(House& h)
{
    dw::Set s;
    dw::View p = view("1F Plan", dw::Kind::Plan);
    p.level = "1F";
    dw::View q = view("2F Plan", dw::Kind::Plan);
    q.level = "2F";
    dw::View a = view("Section A", dw::Kind::Section);
    dw::View e = view("South Elevation", dw::Kind::Elevation);
    s.views = {p, q, a, e};
    dw::SheetDef sh;
    sh.name = "A-101";
    sh.title = "Plans and section";
    sh.items = {item("1F Plan"), item("2F Plan"), item("Section A"), item("South Elevation")};
    s.sheets = {sh};
    s.project = "Test house";
    (void)h;
    return s;
}
bool overlap(const ON_BoundingBox& a, const ON_BoundingBox& b)
{
    return a.m_min.x < b.m_max.x - 1e-6 && b.m_min.x < a.m_max.x - 1e-6 && a.m_min.y < b.m_max.y - 1e-6 && b.m_min.y < a.m_max.y - 1e-6;
}
bool pageHasText(const dn::PrintSheet& p, const std::string& t)
{
    for (const auto& x : p.texts)
        if (x.text == t) return true;
    return false;
}

}  // namespace

TEST(drawings_57c_sheet_layout)
{
    House h;
    const dw::Set set = houseSet(h);
    const auto r = dw::renderSheet(h.doc, set, set.sheets[0], {}, 0, 2);
    CHECK(r.ok);
    CHECK(std::abs(r.page.width - 841) < 1e-9);
    CHECK(std::abs(r.page.height - 594) < 1e-9);
    CHECK(r.placed.size() == 4);
    CHECK(r.notes.empty());
    // Nothing over another, nothing off the paper or over the title block (A1: 180 x 40 at the lower right, 10 / 20 margins).
    const ON_BoundingBox tb(ON_3dPoint(841 - 10 - 180, 10, 0), ON_3dPoint(841 - 10, 10 + 40, 0));
    for (size_t i = 0; i < r.placed.size(); ++i) {
        const auto& a = r.placed[i].rect;
        CHECK(a.m_min.x >= 20 && a.m_max.x <= 831 && a.m_min.y >= 10 && a.m_max.y <= 584);
        CHECK(!overlap(a, tb));
        for (size_t j = i + 1; j < r.placed.size(); ++j) CHECK(!overlap(a, r.placed[j].rect));
        CHECK(r.placed[i].scale == 100);
    }
    // The title block: project, title, number, scale, page.
    CHECK(pageHasText(r.page, "Test house"));
    CHECK(pageHasText(r.page, "Plans and section"));
    CHECK(pageHasText(r.page, "A-101"));
    CHECK(pageHasText(r.page, "1:100"));
    CHECK(pageHasText(r.page, "1 / 2"));
    CHECK(r.scaleText == "1:100");
    // True scale: the 1F plan's 10.2 m building is 102 mm (+ its annotation) wide on paper.
    CHECK(r.placed[0].rect.m_max.x - r.placed[0].rect.m_min.x > 102);
    // The scale bar: 0 and 5 m (50 mm at 1:100) marked.
    CHECK(pageHasText(r.page, "0"));
    CHECK(pageHasText(r.page, "5 m"));
}

TEST(drawings_57c_overflow_and_mixed_scales)
{
    House h;
    dw::Set set = houseSet(h);
    set.sheets[0].paper = "A4";
    for (auto& v : set.views) v.scale = 50;
    auto r = dw::renderSheet(h.doc, set, set.sheets[0]);
    CHECK(r.placed.size() < 4);
    CHECK(!r.notes.empty());
    CHECK(has(r.notes.front(), "needs") && has(r.notes.front(), "A4"));
    // Mixed scales: "as shown".
    set.sheets[0].paper = "A1";
    set.views[2].scale = 200;
    r = dw::renderSheet(h.doc, set, set.sheets[0]);
    CHECK(r.scaleText == "as shown");
    // Portrait: taller than wide.
    set.sheets[0].portrait = true;
    r = dw::renderSheet(h.doc, set, set.sheets[0]);
    CHECK(r.page.height > r.page.width);
    // A missing drawing is noted, the rest placed.
    set.sheets[0].items.push_back(item("Nothing"));
    r = dw::renderSheet(h.doc, set, set.sheets[0]);
    bool noted = false;
    for (const auto& n : r.notes) noted = noted || has(n, "Nothing");
    CHECK(noted);
}

TEST(drawings_57c_kept_command_layout)
{
    House h;
    dw::Set set = houseSet(h);
    h.doc.beginUndo("set");
    dw::store(h.doc, set, "set");
    h.doc.endUndo();
    // JSON round trip.
    const auto back = dw::parseSet(dw::setJson(set));
    CHECK(back && *back == set);
    CHECK(dw::read(h.doc) == set);
    // The command: a new sheet, items added and removed, listed, put on a page layout.
    std::string out = h.line("DrawingSheet New=\"B-1\" Paper=A3 Items=\"1F Plan,Section A\" Enter");
    CHECK(has(out, "B-1"));
    set = dw::read(h.doc);
    CHECK(set.findSheet("b-1") >= 0);
    CHECK(set.sheets[size_t(set.findSheet("B-1"))].paper == "A3");
    CHECK(set.sheets[size_t(set.findSheet("B-1"))].items.size() == 2);
    h.line("DrawingSheet Name=B-1 Add=\"South Elevation\" Remove=\"Section A\" Enter");
    set = dw::read(h.doc);
    const auto& b = set.sheets[size_t(set.findSheet("B-1"))];
    CHECK(b.items.size() == 2 && b.items[1].view == "South Elevation");
    out = h.line("DrawingSheet List Enter");
    CHECK(has(out, "A-101") && has(out, "B-1"));
    out = h.line("DrawingSheet Layout=B-1 Enter");
    CHECK(has(out, "objects"));
    bool page = false;
    for (const auto& p : h.doc.pages()) page = page || (p.name == "B-1" && std::abs(p.width - 420) < 1e-6);
    CHECK(page);
    size_t onPage = 0;
    for (const auto& o : h.doc.objects()) onPage += !ON_UuidIsNil(o.space);
    CHECK(onPage > 50);
    // Again: replaced, not doubled.
    h.line("DrawingSheet Layout=B-1 Enter");
    size_t again = 0;
    for (const auto& o : h.doc.objects()) again += !ON_UuidIsNil(o.space);
    CHECK(again == onPage);
    h.line("DrawingSheet Delete=B-1 Enter");
    CHECK(dw::read(h.doc).findSheet("B-1") < 0);
    h.doc.undo();
    CHECK(dw::read(h.doc).findSheet("B-1") >= 0);
}


// ---------------------------------------------------------------- pictures (DN57_OUT=<folder>: PDFs to look at)

TEST(drawings_57_pictures)
{
    const char* out = std::getenv("DN57_OUT");
    if (!out) return;
    House h;
    h.doc.beginUndo("columns");
    std::string why;
    for (double x : {0.0, 4000.0, 10000.0})
        for (double y : {0.0, 6000.0}) dn::arch::create(h.doc, Kind::Column, J("{\"width\": 300, \"depth\": 300, \"height\": 3000}"), {P(x, y, 0)}, &why);
    h.doc.endUndo();
    dw::Set set = houseSet(h);
    dw::SheetDef two;
    two.name = "A-201";
    two.title = "Sections and elevations";
    dw::View b = view("Section B", dw::Kind::Section);
    b.axis = "y";
    dw::View e = view("East Elevation", dw::Kind::Elevation);
    e.facing = "east";
    set.views.push_back(b);
    set.views.push_back(e);
    two.items = {item("Section A"), item("Section B"), item("South Elevation"), item("East Elevation")};
    set.sheets[0].items = {item("1F Plan"), item("2F Plan")};
    set.sheets.push_back(two);
    for (const auto& v : set.views) {
        const dw::Drawing d = dw::draw(h.doc, v, &set.views);
        dn::PrintSheet p;
        p.name = v.name;
        p.width = d.paperWidth() + 20, p.height = d.paperHeight() + 20;
        dw::addDrawing(p, d, ON_2dPoint(10, 10));
        std::string name = v.name;
        for (auto& c : name) c = c == ' ' ? '_' : c;
        CHECK(dn::writePdf({p}, std::string(out) + "/drawing_" + name + ".pdf"));
    }
    const auto rs = dw::renderSheets(h.doc, set);
    std::vector<dn::PrintSheet> pages;
    for (const auto& r : rs) {
        pages.push_back(r.page);
        for (const auto& n : r.notes) std::printf("note: %s\n", n.c_str());
    }
    CHECK(dn::writePdf(pages, std::string(out) + "/sheets.pdf"));
    CHECK(dw::writeSheets(rs, std::string(out) + "/sheets.svg"));
}
// ---------------------------------------------------------------- 57D: export

namespace {

std::string slurp(const std::string& path)
{
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return {};
    std::string s;
    char buf[65536];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) s.append(buf, n);
    std::fclose(f);
    return s;
}
size_t count(const std::string& s, const std::string& part)
{
    size_t n = 0;
    for (size_t at = s.find(part); at != std::string::npos; at = s.find(part, at + 1)) ++n;
    return n;
}
std::string scratch(const std::string& name)
{
    const char* t = std::getenv("TMPDIR");
    std::string folder = t ? t : "/tmp";
    for (char& c : folder)
        if (c == '\\') c = '/';  // (these names are written into JSON texts)
    return folder + "/dn57_" + std::to_string(::getpid()) + "_" + name;
}

}  // namespace

TEST(drawings_57d_pdf_two_pages)
{
    House h;
    dw::Set set = houseSet(h);
    set.views[2].hidden = true;  // dashed lines
    dw::SheetDef two;
    two.name = "A-201";
    two.items = {item("Section A"), item("South Elevation")};
    set.sheets.push_back(two);
    const auto rs = dw::renderSheets(h.doc, set);
    CHECK(rs.size() == 2);
    const std::string path = scratch("set.pdf");
    std::vector<std::string> written;
    std::string why;
    const auto t0 = std::chrono::steady_clock::now();
    CHECK(dw::writeSheets(rs, path, &written, &why));
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    CHECK(secs < 3);
    CHECK(written.size() == 1);
    const std::string pdf = slurp(path);
    CHECK(pdf.rfind("%PDF-", 0) == 0);
    CHECK(count(pdf, "/Type /Page ") + count(pdf, "/Type /Page\n") + count(pdf, "/Type /Page/") >= 2 || count(pdf, "/MediaBox") == 2);
    // A1 landscape: 841 x 594 mm = 2383.937 x 1683.7795 pt.
    CHECK(has(pdf, "/MediaBox [0 0 2383.937 1683.7795]"));
    // Poché with holes (even-odd), dashes (hidden / grid), bold words.
    CHECK(has(pdf, "f*"));
    CHECK(has(pdf, "] 0 d"));
    CHECK(has(pdf, "/Helvetica-Bold"));
    std::remove(path.c_str());
}

TEST(drawings_57d_svg_and_print_unchanged)
{
    House h;
    dw::Set set = houseSet(h);
    set.views[2].hidden = true;
    const auto rs = dw::renderSheets(h.doc, set);
    const std::string path = scratch("set.svg");
    std::vector<std::string> written;
    std::string why;
    CHECK(dw::writeSheets(rs, path, &written, &why));
    CHECK(written.size() == 1);
    const std::string svg = slurp(path);
    CHECK(has(svg, "viewBox=\"0 0 841 594\""));
    CHECK(has(svg, "width=\"841mm\""));
    CHECK(has(svg, "fill-rule=\"evenodd\""));
    CHECK(has(svg, "stroke-dasharray"));
    CHECK(has(svg, "class=\"cut\""));
    CHECK(has(svg, "A-101"));
    std::remove(path.c_str());
    // .png without a window: refused with a reason; an unknown ending too.
    CHECK(!dw::writeSheets(rs, scratch("x.docx"), &written, &why));
    CHECK(has(why, ".pdf"));
    // Print's PDF of a sheet that uses none of the new things is as before: no bold font, no even-odd fill, no dashes.
    dn::PrintSheet plain;
    plain.width = 210, plain.height = 297;
    dn::PrintPath p;
    p.points = {ON_2dPoint(10, 10), ON_2dPoint(100, 10), ON_2dPoint(100, 100)};
    plain.paths.push_back(p);
    dn::PrintText t;
    t.text = "plain";
    t.at = ON_2dPoint(20, 20);
    plain.texts.push_back(t);
    const std::string bytes = dn::pdfBytes({plain});
    CHECK(!has(bytes, "Helvetica-Bold"));
    CHECK(!has(bytes, "f*"));
    CHECK(!has(bytes, "] 0 d"));
}

TEST(drawings_57d_export_command)
{
    House h;
    dw::Set set = houseSet(h);
    h.doc.beginUndo("set");
    dw::store(h.doc, set, "set");
    h.doc.endUndo();
    const std::string path = scratch("cmd.pdf");
    const std::string out = h.line("ExportSheets Path=\"" + path + "\" Enter");
    CHECK(has(out, "1 sheet"));
    CHECK(slurp(path).rfind("%PDF-", 0) == 0);
    std::remove(path.c_str());
}
// ---------------------------------------------------------------- 57E: the MCP tool's work

TEST(drawings_57e_make_set_and_export)
{
    House h;
    const std::string path = scratch("make.pdf");
    dw::RequestHooks hooks;
    hooks.ai = true;
    h.doc.beginUndo("make_set");
    const auto r = dw::request(h.doc, J(("{\"op\": \"make_set\", \"project\": \"House\", \"path\": \"" + path + "\"}").c_str()), hooks);
    h.doc.endUndo();
    CHECK(r.ok);
    if (!r.ok || std::getenv("DN57_VERBOSE")) std::printf("%s%s\n", r.error.c_str(), r.text.c_str());
    const dw::Set set = dw::read(h.doc);
    // Plans of 1F and 2F (3F has nothing cut), sections A and B, south and east elevations; the axon as a 51D view.
    CHECK(set.findView("1F Plan") >= 0);
    CHECK(set.findView("2F Plan") < 0 && has(r.text, "2F Plan: nothing cut"));  // the walls stop at the slab
    CHECK(set.findView("Section A") >= 0 && set.findView("Section B") >= 0);
    CHECK(set.findView("South Elevation") >= 0 && set.findView("East Elevation") >= 0);
    CHECK(set.sheets.size() == 2);
    CHECK(has(r.text, "A-101") && has(r.text, "A-201"));
    CHECK(!has(r.text, "needs"));
    CHECK(r.written.size() == 1);
    CHECK(slurp(path).rfind("%PDF-", 0) == 0);
    // The axon placed on the first sheet.
    CHECK(has(r.text, "Axon (diagram"));
    // Read back; draw a sheet as a picture; change a drawing; delete one (taken off its sheet).
    auto l = dw::request(h.doc, J("{\"op\": \"list\"}"), hooks);
    CHECK(l.ok && has(l.text, "Section A") && has(l.text, "A-201"));
    auto d = dw::request(h.doc, J("{\"op\": \"draw\", \"name\": \"A-101\", \"image\": true}"), hooks);
    CHECK(d.ok && d.picture && std::abs(d.picture->width - 841) < 1e-6);
    h.doc.beginUndo("c");
    auto c = dw::request(h.doc, J("{\"op\": \"change\", \"name\": \"Section A\", \"drawing\": {\"scale\": 200, \"hidden\": true}}"), hooks);
    h.doc.endUndo();
    CHECK(c.ok);
    CHECK(dw::read(h.doc).views[size_t(dw::read(h.doc).findView("Section A"))].scale == 200);
    h.doc.beginUndo("d");
    auto del = dw::request(h.doc, J("{\"op\": \"delete\", \"name\": \"East Elevation\"}"), hooks);
    h.doc.endUndo();
    CHECK(del.ok && has(del.text, "sheet"));
    // Errors say what to do.
    auto bad = dw::request(h.doc, J("{\"op\": \"draw\", \"name\": \"Nope\"}"), hooks);
    CHECK(!bad.ok && has(bad.error, "op=list"));
    auto badField = dw::request(h.doc, J("{\"op\": \"create\", \"drawing\": {\"kind\": \"roof\"}}"), hooks);
    CHECK(!badField.ok);
    // Export after a change in the model: drawn again.
    h.doc.beginUndo("move");
    std::string why;
    dn::arch::addWalls(h.doc, {P(0, 3000), P(4000, 3000)}, false, J("{\"thickness\": 100, \"location\": \"center\"}"));
    h.doc.endUndo();
    auto ex = dw::request(h.doc, J(("{\"op\": \"export\", \"path\": \"" + path + "\"}").c_str()), hooks);
    CHECK(ex.ok && has(ex.text, "exported 2 sheet"));
    std::remove(path.c_str());
}

// DN57_PERF=1: the live test's building (BuildingFromMass + ArchFromBuilding on a 40 x 15 x 16.2 m box), each kind of
// drawing timed.
TEST(drawings_57_perf)
{
    if (!std::getenv("DN57_PERF")) return;
    House h(false);
    h.doc.beginUndo("clear");
    std::vector<dn::ObjectId> all;
    for (const auto& o : h.doc.objects()) all.push_back(o.id);
    for (auto id : all) h.doc.remove(id);
    h.doc.endUndo();
    h.line("Box 0,0,0 40000,15000,0 16200");
    h.line("SelLast");
    h.line("BuildingFromMass Function=Residential Structure=None Facade=Windows");
    h.line("SelNone");
    h.line("ArchFromBuilding Parts=all Columns=Grid Spacing=8400 Enter");
    std::printf("objects %zu\n", h.doc.objects().size());
    for (const char* kind : {"plan", "section", "elevation"}) {
        dw::View v = view(kind, *dw::kindFromName(kind));
        v.level = "2F";
        v.scale = 200;
        const auto t0 = std::chrono::steady_clock::now();
        const dw::Drawing d = dw::draw(h.doc, v);
        std::printf("%s: %.2f s (draw says %.2f), %zu lines, cut %d seen %d\n", kind,
                    std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(), d.seconds, d.lines.size(), d.cutObjects, d.seenObjects);
    }
}

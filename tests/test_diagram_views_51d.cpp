// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 51D (docs/commands/batch51_light_bim.md, "51D 活的图解视图"): live diagram views. A view is kept in the document
// (DNURBS.DiagramViews: undoable, saved in the 3dm), drawn again from the model each time: a plan cut at a floor (its
// rooms' uses as programme colours), a section, an axonometric (no hidden edges by default: black dashes are the step
// before), an elevation, the schedule's card, a design option drawn as if primary, the comparison of a group; a sheet
// puts several in a grid under a title band. A changed model gives a changed drawing and a changed signature.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/DesignOptions.h"
#include "core/DiagramViews.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/History.h"
#include "core/LayerNames.h"
#include "core/ToolsFiles.h"
#include "core/arch/ArchObject.h"
#include "core/arch/Schedule.h"
#include "testing.h"

namespace {

namespace dv = dn::dviews;

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
bool near(double a, double b, double t) { return std::abs(a - b) <= t; }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    Session()
    {
        run.onMessage([this](const std::string& s) { said.push_back(s); });
        player.onMessage([this](const std::string& s) { said.push_back(s); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
        dn::setHistoryMessages([this](const std::string& s) { said.push_back(s); });
        player.play(dn::commandFileLines("FloorsFromMass First=4500 Typical=3600 Cut=1200 Headroom=2200 Thickness=200 Rooms=No Escape"), "reset");
        said.clear();
    }
    ~Session() { dn::setHistoryMessages(nullptr); }
    std::string line(const std::string& text)
    {
        const size_t from = said.size();
        player.play(dn::commandFileLines(text), "test");
        std::string out;
        for (size_t i = from; i < said.size(); ++i) out += said[i] + "\n";
        if (std::getenv("DN51D_VERBOSE")) std::printf("> %s\n%s", text.c_str(), out.c_str()), std::fflush(stdout);
        return out;
    }
    dn::ObjectId box(double x0, double y0, double z0, double x1, double y1, double z1, int layer = -1)
    {
        const ON_3dPoint c[8] = {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0), P(x0, y0, z1), P(x1, y0, z1), P(x1, y1, z1), P(x0, y1, z1)};
        std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
        doc.beginUndo("add");
        const dn::ObjectId id = doc.add(*b, layer);
        doc.endUndo();
        return id;
    }
    void views(const dv::Set& s) { dv::store(doc, s, "views"); }
};

int count(const dn::DiagramSheet& sh, const std::string& layer)
{
    int n = 0;
    for (const auto& t : sh.tiles)
        for (const auto& it : t.items) n += it.layer == layer;
    return n;
}

bool anyText(const dn::DiagramSheet& sh, const std::string& part)
{
    for (const auto& t : sh.tiles)
        for (const auto& it : t.items)
            if (it.kind == dn::DiagramItem::Kind::Text && has(it.text, part)) return true;
    return false;
}

// The area of the cut caps (section layer polygons) in sheet units squared.
double capArea(const dn::DiagramSheet& sh, std::string* role = nullptr)
{
    double a = 0;
    for (const auto& t : sh.tiles)
        for (const auto& it : t.items) {
            if (it.layer != "section" || it.kind != dn::DiagramItem::Kind::Polygon || it.rings.empty()) continue;
            const auto& r = it.rings[0];
            double s = 0;
            for (size_t i = 0; i < r.size(); ++i) s += r[i].x * r[(i + 1) % r.size()].y - r[(i + 1) % r.size()].x * r[i].y;
            a += std::abs(s) / 2;
            if (role && !it.role.empty()) *role = it.role;
        }
    return a;
}

dv::View view(const std::string& name, dv::Kind k)
{
    dv::View v;
    v.name = name;
    v.kind = k;
    return v;
}

}  // namespace

TEST(diagram_views_51d_kept_in_the_document)
{
    Session s;
    CHECK(dv::kindNames().size() == 9 && dv::kindFromName("Axon") == dv::Kind::Axon && !dv::kindFromName("render"));
    CHECK(dv::kindTitle(dv::Kind::Plan) == "PLAN  平面");
    dv::Set set;
    dv::View p = view("三层平面功能", dv::Kind::Plan);
    p.level = "3";
    p.cut = 1.5;
    p.layers = {"Massing"};
    dv::View sec = view("Section A", dv::Kind::Section);
    sec.line = std::array<ON_3dPoint, 2>{P(0, 5000), P(30000, 5000)};
    sec.hidden = "light";
    dv::View el = view("南立面虚实", dv::Kind::Elevation);
    el.group = "Tower", el.option = "B";
    set.views = {p, sec, el};
    dv::Sheet sh;
    sh.name = "Scheme";
    sh.views = {"三层平面功能", "Section A", "南立面虚实"};
    set.sheets = {sh};
    // JSON both ways.
    const auto back = dv::parseSet(dv::setJson(set));
    CHECK(back && *back == set);
    // A change names only what changes; wrong fields are refused with a reason.
    dv::View c = p;
    std::string why;
    CHECK(dv::parseView(*dn::json::parse("{\"cut\": 1.2, \"style\": \"lineage\"}"), c, &why) && c.cut == 1.2 && c.style == "lineage" && c.level == "3");
    CHECK(!dv::parseView(*dn::json::parse("{\"kind\": \"render\"}"), c, &why) && has(why, "kind"));
    CHECK(!dv::parseView(*dn::json::parse("{\"facing\": \"up\"}"), c, &why) && has(why, "facing"));
    CHECK(!dv::parseView(*dn::json::parse("{\"hidden\": \"dashed\"}"), c, &why) && has(why, "hidden"));
    CHECK(!dv::parseView(*dn::json::parse("{\"colour\": 1}"), c, &why) && has(why, "no field colour"));
    CHECK(dv::freeName(set, "Section A") == "Section A 2" && dv::freeName(set, "New") == "New");
    // Kept as document text, one undo step; undo takes it away.
    s.views(set);
    CHECK(dv::read(s.doc) == set);
    s.doc.undo();
    CHECK(dv::read(s.doc).views.empty());
    s.doc.redo();
    CHECK(dv::read(s.doc).views.size() == 3);
    // Saved in the 3dm and read back.
    const std::string path = (std::filesystem::temp_directory_path() / "dn51d_views.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document d2;
    CHECK(dn::read3dm(d2, path));
    CHECK(dv::read(d2) == set);
    std::filesystem::remove(path);
    CHECK(has(dv::describe(p), "plan, 3, cut 1.5 m") && has(dv::describe(sh), "Section A"));
}

TEST(diagram_views_51d_axon_no_hidden_edges_by_default)
{
    Session s;
    s.box(0, 0, 0, 20000, 12000, 9000);
    s.box(6000, 3000, 9000, 14000, 9000, 24000);
    dv::View a = view("Axon", dv::Kind::Axon);
    dv::Drawn d = dv::draw(s.doc, a);
    CHECK(d.sheet.tiles.size() == 1 && count(d.sheet, "line") > 0 && count(d.sheet, "fill") > 0);
    CHECK(count(d.sheet, "hidden") == 0);  // not black dashes: those mean the step before
    CHECK(d.problems.empty());
    CHECK(d.sheet.tiles.front().title == "AXON  Axon");
    // Very light grey, solid.
    a.hidden = "light";
    d = dv::draw(s.doc, a);
    CHECK(count(d.sheet, "hidden") > 0);
    bool light = true;
    for (const auto& t : d.sheet.tiles)
        for (const auto& it : t.items)
            if (it.layer == "hidden") light = light && it.dash.empty() && it.strokeColor.r > 150;
    CHECK(light);
    // As the style draws them.
    a.hidden = "style";
    d = dv::draw(s.doc, a);
    bool dashed = false;
    for (const auto& t : d.sheet.tiles)
        for (const auto& it : t.items) dashed = dashed || (it.layer == "hidden" && !it.dash.empty());
    CHECK(dashed);
    // Any style: the view takes it; an unknown one is said and the default used.
    a.hidden = "none";
    a.style = "no-such-style";
    d = dv::draw(s.doc, a);
    CHECK(!d.notes.empty() && has(d.notes.front(), "no style no-such-style"));
    CHECK(&dv::viewStyle(a) == &dv::viewStyle(a));  // kept for the run
}

TEST(diagram_views_51d_plan_cut_at_a_floor_with_uses)
{
    Session s;
    // A podium 30 x 20 m, 9 m high, and a tower 12 x 12 m on it to 30 m.
    const dn::ObjectId pod = s.box(0, 0, 0, 30000, 20000, 9000);
    const dn::ObjectId tower = s.box(0, 0, 9000, 12000, 12000, 30000);
    s.doc.setSelection({pod, tower});
    std::string said = s.line("FloorsFromMass Levels=New Ground=0 First=4500 Typical=3600 Rooms=Yes Use=residential Enter");
    CHECK(has(said, "FloorsFromMass:"));
    const auto floors = dv::floors(s.doc);
    CHECK(floors.size() >= 6);
    dv::View p = view("一层", dv::Kind::Plan);
    p.level = "1";
    dv::Drawn low = dv::draw(s.doc, p);
    p.name = "四层", p.level = "4";
    dv::Drawn high = dv::draw(s.doc, p);
    for (const auto& n : high.notes) std::printf("  note: %s\n", n.c_str());
    // Cut through the floor: caps, the podium's floor about 600 / 144 m2 of the tower's.
    std::string role;
    const double aLow = capArea(low.sheet), aHigh = capArea(high.sheet, &role);
    CHECK(aLow > 0 && aHigh > 0);
    // One scale for both? Each view is scaled to its tile, so compare the shapes by the numbers instead.
    CHECK(!low.numbers.empty() && !high.numbers.empty());
    CHECK(has(low.numbers.front(), "600") && has(high.numbers.front(), "144"));
    // The rooms' use is the cap's colour (residential: res).
    CHECK(role == "program:res");
    CHECK(has(high.sheet.tiles.front().caption, "cut +1.2 m"));
    // A floor that is not there: said, with the floors there are.
    p.level = "99F";
    dv::Drawn none = dv::draw(s.doc, p);
    CHECK(!none.notes.empty() && has(none.notes.front(), "no floor 99F"));
    // No level: seen from above.
    p.level.clear();
    dv::Drawn roof = dv::draw(s.doc, p);
    CHECK(capArea(roof.sheet) == 0 && count(roof.sheet, "fill") > 0);
}

TEST(diagram_views_51d_section_elevation_layers)
{
    Session s;
    const int massing = s.doc.addLayer(dn::Layer{"Massing"});
    const int trees = s.doc.addLayer(dn::Layer{"Context"});
    s.box(0, 0, 0, 20000, 12000, 15000, massing);
    s.box(30000, 0, 0, 40000, 10000, 6000, trees);
    dv::View sec = view("Section", dv::Kind::Section);
    sec.line = std::array<ON_3dPoint, 2>{P(-5000, 6000), P(45000, 6000)};
    dv::Drawn d = dv::draw(s.doc, sec);
    CHECK(capArea(d.sheet) > 0);
    CHECK(has(d.sheet.tiles.front().caption, "looking north"));
    // Only the Massing layer: less is cut.
    auto caps = [](const dn::DiagramSheet& sh) {
        int n = 0;
        for (const auto& t : sh.tiles)
            for (const auto& it : t.items) n += it.layer == "section" && it.kind == dn::DiagramItem::Kind::Polygon;
        return n;
    };
    CHECK(caps(d.sheet) == 2);
    sec.layers = {"Massing"};
    d = dv::draw(s.doc, sec);
    CHECK(caps(d.sheet) == 1);
    sec.layers = {"Nope"};
    d = dv::draw(s.doc, sec);
    CHECK(!d.notes.empty() && has(d.notes.front(), "no layer Nope"));
    // An elevation from the south: drawn, the side said.
    dv::View el = view("南立面", dv::Kind::Elevation);
    d = dv::draw(s.doc, el);
    CHECK(count(d.sheet, "line") > 0 && has(d.sheet.tiles.front().caption, "south side"));
    el.facing = "east";
    d = dv::draw(s.doc, el);
    CHECK(has(d.sheet.tiles.front().caption, "east side"));
}

TEST(diagram_views_51d_design_option_and_comparison)
{
    Session s;
    const dn::ObjectId a = s.box(0, 0, 0, 30000, 10000, 20000);
    const dn::ObjectId b = s.box(0, 0, 0, 12000, 12000, 45000);
    s.doc.beginUndo("options");
    dn::options::put(s.doc, "Tower", "A", {a});
    dn::options::put(s.doc, "Tower", "B", {b});
    s.doc.endUndo();
    CHECK(s.doc.isVisible(*s.doc.find(a)) && !s.doc.isVisible(*s.doc.find(b)));
    // As the model: A. Option B asked for: B, drawn although its layer is off.
    dv::View v = view("Axon", dv::Kind::Axon);
    auto sources = [](const dn::DiagramSheet& sh) {
        std::set<int> src;
        for (const auto& t : sh.tiles)
            for (const auto& it : t.items)
                if (it.source >= 0) src.insert(it.source);
        return src.size();
    };
    dv::Drawn d = dv::draw(s.doc, v);
    CHECK(sources(d.sheet) == 1);
    const double hA = d.sheet.height;
    v.group = "Tower", v.option = "B";
    d = dv::draw(s.doc, v);
    CHECK(sources(d.sheet) == 1 && has(d.sheet.tiles.front().caption, "option Tower B"));
    (void)hA;
    v.option = "Z";
    d = dv::draw(s.doc, v);
    CHECK(!d.notes.empty() && has(d.notes.front(), "no option Z"));
    // The comparison: a tile an option.
    dv::View c = view("方案比较", dv::Kind::Options);
    d = dv::draw(s.doc, c);
    CHECK(d.sheet.tiles.size() == 2 && anyText(d.sheet, "OPTION A"));
    // No groups: a tile saying so.
    Session t;
    d = dv::draw(t.doc, c);
    CHECK(d.sheet.tiles.size() == 1 && !d.notes.empty());
}

TEST(diagram_views_51d_cards_and_sheet)
{
    Session s;
    const dn::ObjectId m = s.box(0, 0, 0, 30000, 20000, 12000);
    s.doc.setSelection({m});
    s.line("FloorsFromMass Levels=New Ground=0 First=4000 Typical=4000 Rooms=Yes Use=office Enter");
    dv::Set set;
    dv::View plan = view("二层平面", dv::Kind::Plan);
    plan.level = "2";
    dv::View axon = view("轴测", dv::Kind::Axon);
    dv::View card = view("面积", dv::Kind::Schedule);
    dv::View st = view("结构", dv::Kind::Structure);
    dv::View steps = view("分步体量 1–4", dv::Kind::Steps);
    set.views = {plan, axon, card, st, steps};
    dv::Sheet sh;
    sh.name = "汇报";
    sh.title = "SCHEME  方案";
    sh.caption = "Live: drawn again from the model";
    sh.views = {"二层平面", "轴测", "面积", "结构", "分步体量 1–4", "gone"};
    set.sheets = {sh};
    s.views(set);
    // The schedule card: GFA of three 600 m2 floors.
    dv::Drawn c = dv::draw(s.doc, card);
    CHECK(!c.numbers.empty() && has(c.numbers.front(), "GFA 1,800 m2"));
    CHECK(anyText(c.sheet, "SCHEDULE"));
    // The structure card without a structure, the steps without a storyboard: tiles saying so.
    dv::Drawn sd = dv::draw(s.doc, st);
    CHECK(sd.sheet.tiles.size() == 1 && !sd.notes.empty() && has(sd.notes.front(), "no structure"));
    dv::Drawn stp = dv::draw(s.doc, steps);
    CHECK(stp.sheet.tiles.size() == 1 && has(stp.notes.front(), "storyboard"));
    // The sheet: three columns of the style's tiles, the band on top, the missing view noted.
    dv::Drawn d = dv::drawSheet(s.doc, dv::read(s.doc), sh);
    const double U = dn::diagramStyle().tileWidth;
    CHECK(near(d.sheet.width, 3 * U, 1e-6));
    CHECK(anyText(d.sheet, "SCHEME  方案") && anyText(d.sheet, "Live: drawn again"));
    CHECK(d.sheet.tiles.size() == 1 + 5);  // the band and a tile a view
    CHECK(!d.notes.empty() && has(d.notes.back(), "no view gone"));
    // Every cell inside the sheet, none overlapping the band.
    bool inside = true;
    for (size_t i = 1; i < d.sheet.tiles.size(); ++i) {
        const auto& t = d.sheet.tiles[i];
        for (const auto& it : t.items) {
            const ON_BoundingBox b = it.box();
            if (b.IsValid()) inside = inside && b.m_min.y >= 79 && b.m_max.x <= d.sheet.width + 1 && b.m_max.y <= d.sheet.height + 1;
        }
    }
    CHECK(inside);
    // Plans are numbered on the sheet: the plan 01, the axon 02.
    CHECK(d.sheet.tiles[1].number == "1-01" && d.sheet.tiles[2].number == "2-02");
    // SVG out.
    const std::string svg = dn::diagramSvg(d.sheet);
    CHECK(has(svg, "<svg") && has(svg, "SCHEME"));
}

TEST(diagram_views_51d_live_signature_and_redraw)
{
    Session s;
    const dn::ObjectId m = s.box(0, 0, 0, 30000, 20000, 12000);
    s.doc.setSelection({m});
    s.line("FloorsFromMass Levels=New Ground=0 First=4000 Typical=4000 Enter");
    dv::View plan = view("二层平面", dv::Kind::Plan);
    plan.level = "2";
    const unsigned long long before = dv::signature(s.doc);
    dv::Drawn d0 = dv::draw(s.doc, plan);
    CHECK(has(d0.numbers.front(), "600"));
    // Selecting changes nothing a view draws.
    s.doc.setSelection({});
    CHECK(dv::signature(s.doc) == before);
    // The form made narrower: the floors are cut again, the view draws the new area.
    const ON_3dPoint c[8] = {P(0, 0, 0), P(15000, 0, 0), P(15000, 20000, 0), P(0, 20000, 0),
                             P(0, 0, 12000), P(15000, 0, 12000), P(15000, 20000, 12000), P(0, 20000, 12000)};
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
    s.doc.beginUndo("narrower");
    s.doc.replace(m, *b);
    s.doc.endUndo();
    CHECK(dv::signature(s.doc) != before);
    dv::Drawn d1 = dv::draw(s.doc, plan);
    CHECK(!d1.numbers.empty() && has(d1.numbers.front(), "300"));
    // A role set: a change too.
    const unsigned long long mid = dv::signature(s.doc);
    s.doc.beginUndo("role");
    s.doc.setObjectUserStrings(m, {{"Diagram.Role", "program:off"}});
    s.doc.endUndo();
    CHECK(dv::signature(s.doc) != mid);
}

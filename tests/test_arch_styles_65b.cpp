// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 65B (docs/commands/batch65_arch_style_quality.md "65B"): an architectural style's signature moves. The library of
// forty generic moves on the shared executor (61A's FormMoves table, marked arch); the format (moves.ops, the schema's
// enum the library's); the 40 styles' moves; every move made on a slab building (done, or stepped down / a gap with
// why), keeping its pieces' parts, storeys and kinds; On and Levels; mass moves stepping down on low masses (and 65A's
// leftover: the stack on a one-storey plot); order and `after`; the arch.move node and the ArchMove command.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <string>

#include "core/ToolsFiles.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/FormMoves.h"
#include "core/arch/ArchFit.h"
#include "core/arch/ArchPreviews.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/StyleMoves.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeGraph.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace bld = dn::arch::building;
namespace mv = dn::arch::moves;
namespace pv = dn::arch::previews;
namespace st = dn::arch::style;
using Json = dn::json::Value;

namespace {

const std::vector<std::string> kForty = {"wang-shu",        "li-xiaodong",        "dong-gong",     "zhang-ke",         "zhang-lei",
                                         "tadao-ando",      "kengo-kuma",         "sanaa",         "toyo-ito",         "sou-fujimoto",
                                         "le-corbusier",    "mies-van-der-rohe",  "alvar-aalto",   "louis-kahn",       "frank-lloyd-wright",
                                         "frank-gehry",     "zaha-hadid",         "rem-koolhaas",  "daniel-libeskind", "big-bjarke-ingels",
                                         "peter-zumthor",   "alvaro-siza",        "herzog-de-meuron", "carlo-scarpa",  "luis-barragan",
                                         "huizhou",         "beijing-siheyuan",   "jiangnan",      "lingnan",          "hakka-tulou",
                                         "modernist",       "brutalism",          "minimalism",    "international-style", "high-tech",
                                         "classical",       "neoclassical",       "gothic",        "art-deco",         "baroque"};

// A rectangular mass's input, in metres.
bld::Input slabInput(double w = 30, double d = 18, double h = 12)
{
    bld::Input in;
    in.footprint.outer = {bld::Pt(0, 0), bld::Pt(w, 0), bld::Pt(w, d), bld::Pt(0, d)};
    in.height = h;
    return in;
}

// The style (neutral unless named) with `move` added, its rules (metres, simple detail).
bool rulesWith(const std::string& base, const Json& move, bld::Rules& r, std::string& why)
{
    Json style, withIt;
    if (!st::resolve(base, style, why)) return false;
    if (!mv::withMove(style, move, withIt, why)) return false;
    r = bld::Rules{};
    r.unit = 1;
    r.detail = "simple";
    r.units = "off";
    st::toRules(withIt, r, [](const std::string&) { return false; });
    return true;
}

Json moveOf(const std::string& op, std::initializer_list<std::pair<const char*, Json>> fields = {})
{
    Json m = Json::object();
    m.set("op", Json::string(op));
    for (const auto& [k, v] : fields) m.set(k, v);
    return m;
}

int countKind(const bld::Building& B, bld::Part part, const std::string& kind, int storey = -1)
{
    int n = 0;
    for (const auto& p : B.pieces)
        if (p.part == part && p.kind == kind && (storey < 0 || p.storey == storey) && p.brep && p.brep->m_F.Count() > 0) ++n;
    return n;
}

bool said(const std::vector<std::string>& lines, const std::string& part)
{
    return std::any_of(lines.begin(), lines.end(), [&](const std::string& l) { return l.find(part) != std::string::npos; });
}

struct Run {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    Run()
    {
        doc.setUnits(ON::LengthUnitSystem::Meters);
        run.onMessage([this](const std::string& m) { said.push_back(m); });
        player.onMessage([this](const std::string& m) { said.push_back(m); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    void line(const std::string& text) { player.play(dn::commandFileLines(text), "test"); }
    std::string all() const
    {
        std::string s;
        for (const auto& x : said) s += x + "\n";
        return s;
    }
};

}  // namespace

TEST(arch65b_library_on_the_shared_executor)
{
    mv::ensureRegistered();
    const auto& lib = mv::library();
    CHECK(lib.size() == 57);  // card 74C8: ground_plane, below_grade, entrance_cover; card 73A: awnings, 73D: recess_loggia; card 74C4: six site elements; 74C5: roof_lantern, clerestory; 74C6: roof_plane, wavy_roof; 74C7: column_forest; 74C9: bridge
    std::set<std::string> groups, ops;
    for (const mv::Info& i : lib) {
        groups.insert(i.group);
        ops.insert(i.op);
        const dn::form::MoveKind* k = dn::form::moveKind(mv::kArchPrefix + i.op);
        CHECK(k && k->arch && k->made && k->translate);
        CHECK(!i.what.empty() && !i.whatZh.empty() && !i.params.empty() && !i.where.empty());
        CHECK(i.stage == "mass" || i.stage == "building");
    }
    CHECK(ops.size() == 57);
    CHECK((groups == std::set<std::string>{"mass", "plan", "wall", "skin", "roof", "site"}));
    // The format's enum is the library.
    const Json& sc = st::schema();
    const Json* moves = sc.get("layers") ? sc.get("layers")->get("moves") : nullptr;
    CHECK(moves != nullptr);
    std::set<std::string> enumOps;
    if (moves)
        if (const Json* f = moves->get("ops")->get("items")->get("fields")->get("op"))
            for (const Json& v : f->get("values")->items) enumOps.insert(v.s);
    CHECK(enumOps == ops);
    // describe_style name=moves lists them; the form languages' list does not.
    const std::string text = mv::movesText();
    for (const std::string& op : ops) CHECK(text.find("- " + op + " (") != std::string::npos);
    const std::string forms = dn::form::movesText();
    CHECK(forms.find("light_slits") == std::string::npos && forms.find("fillet") != std::string::npos);
    // a form language's twist is still its own (the style moves do not take its name)
    const dn::form::MoveKind* twist = dn::form::moveKind("twist");
    CHECK(twist && !twist->arch);
    // the layer's in the styles' layer list
    bool layer = false;
    for (const auto& [l, zh] : st::layers()) layer = layer || (l == "moves" && zh == "手法");
    CHECK(layer);
}

TEST(arch65b_forty_styles_have_moves)
{
    std::map<std::string, int> used;
    for (const std::string& id : kForty) {
        Json s, ops;
        std::string why;
        CHECK(st::resolve(id, s, why));
        CHECK(st::validate(s).empty());
        CHECK(mv::movesOf(s, ops, why));
        CHECK(!ops.items.empty());
        if (ops.items.empty()) std::printf("  %s: no moves\n", id.c_str());
        bool massDone = false;
        for (const Json& o : ops.items) {
            const mv::Info* i = mv::info(o.str("op"));
            CHECK(i != nullptr);
            if (!i) continue;
            ++used[i->op];
            // mass and plan moves first
            if (i->stage == "building") massDone = true;
            else CHECK(!massDone);
            CHECK(!o.str("name").empty());
        }
    }
    // the styles use a good share of the library
    CHECK(used.size() >= 30);
}

TEST(arch65b_every_move_on_a_slab)
{
    // Each move alone on a neutral building on the slab: done, or said why not; the pieces keep their parts and storeys.
    for (const mv::Info& i : mv::library()) {
        bld::Rules r;
        std::string why;
        CHECK(rulesWith("neutral", moveOf(i.op), r, why));
        CHECK(r.moves != nullptr);
        const bld::Building B = bld::build(slabInput(), r, 0.001);
        CHECK(B.ok);
        if (!B.ok) {
            std::printf("  %s: %s\n", i.op.c_str(), B.why.c_str());
            continue;
        }
        CHECK(!B.moves.empty());
        const bool done = said(B.moves, ". " + i.op + ": done") || said(B.moves, ". " + i.op + " (");
        CHECK(done);
        if (!done || !B.moveGaps.empty()) {
            std::printf("  %s:\n", i.op.c_str());
            for (const auto& l : B.moves) std::printf("    %s\n", l.c_str());
        }
        CHECK(B.moveGaps.empty());
        const int n = int(B.storeys.size());
        for (const auto& p : B.pieces) {
            CHECK(p.brep != nullptr && p.storey >= 0 && p.storey <= n);
            CHECK(p.faces.size() == size_t(p.brep ? p.brep->m_F.Count() : 0));
        }
    }
}

TEST(arch65b_on_and_levels)
{
    // light slits on the south facade of the second storey only: that storey's walls rebuilt, the others as they were.
    bld::Rules plain, r;
    std::string why;
    CHECK(rulesWith("neutral", moveOf("deep_eaves"), plain, why));
    plain.moves = nullptr;
    const bld::Building B0 = bld::build(slabInput(), plain, 0.001);
    CHECK(rulesWith("neutral", moveOf("light_slits", {{"on", Json::string("S")}, {"levels", Json::string("2")}, {"count", Json::number(3)}}), r, why));
    const bld::Building B = bld::build(slabInput(), r, 0.001);
    CHECK(B0.ok && B.ok);
    CHECK(said(B.moves, "1 walls"));
    // one new wall on storey index 1 with 3 openings: glass panes there; storey 0's pieces untouched
    int walls1 = 0;
    for (const auto& p : B.pieces)
        if (p.part == bld::Part::Wall && p.storey == 1 && p.kind == "wall") ++walls1;
    CHECK(walls1 >= 1);
    auto faces = [](const bld::Building& b, int storey) {
        long n = 0;
        for (const auto& p : b.pieces)
            if (p.storey == storey && p.brep) n += p.brep->m_F.Count();
        return n;
    };
    CHECK(faces(B, 0) == faces(B0, 0));
    CHECK(faces(B, 1) != faces(B0, 1));
    CHECK(faces(B, 2) == faces(B0, 2));
    // the slit glass: three tall narrow panes on storey 1's south face (y = 0)
    int slits = 0;
    for (const auto& p : B.pieces)
        if (p.part == bld::Part::Glass && p.storey == 1 && p.brep)
            for (int f = 0; f < p.brep->m_F.Count(); ++f) {
                const ON_BoundingBox bb = p.brep->m_F[f].BoundingBox();
                if (bb.m_max.y < 0.5 && bb.m_max.x - bb.m_min.x < 0.4 && bb.m_max.z - bb.m_min.z > 2) ++slits;
            }
    CHECK(slits >= 3);
}

TEST(arch65b_step_down_gaps_and_order)
{
    std::string why;
    bld::Rules r;
    // a one-storey mass: pilotis and a void step down (said), the building is made
    CHECK(rulesWith("neutral", moveOf("pilotis"), r, why));
    bld::Building B = bld::build(slabInput(12, 9, 3), r, 0.001);
    CHECK(B.ok && said(B.moves, "pilotis: skipped") && !said(B.warnings, "pilotis") && B.moveGaps.empty());
    CHECK(rulesWith("neutral", moveOf("pierced_void"), r, why));
    B = bld::build(slabInput(12, 9, 7), r, 0.001);
    CHECK(B.ok && said(B.moves, "needs one under it and one over it"));
    // a court in a plan too narrow for it
    CHECK(rulesWith("neutral", moveOf("atrium"), r, why));
    B = bld::build(slabInput(30, 9, 9), r, 0.001);
    CHECK(B.ok && said(B.moves, "too small for an atrium"));
    // a move with a wrong word is a gap (never skipped silently)
    CHECK(rulesWith("neutral", moveOf("light_slits", {{"mode", Json::string("sideways")}}), r, why));
    B = bld::build(slabInput(), r, 0.001);
    CHECK(B.ok && B.moveGaps.size() == 1 && said(B.moveGaps, "mode is vertical"));
    // 65A's leftover: Koolhaas's stack and BIG's pull on the low plot step down instead of failing
    for (const char* id : {"rem-koolhaas", "big-bjarke-ingels"}) {
        const pv::Tile t = pv::makeTile(id, "plot");
        CHECK(t.ok);
        if (!t.ok) std::printf("  %s on the plot: %s\n", id, t.why.c_str());
        const pv::Tile h = pv::makeTile(id, "house");
        CHECK(h.ok);
        if (!h.ok) std::printf("  %s on the house: %s\n", id, h.why.c_str());
    }
    // order: mass and plan moves first; `after` puts a move after the one it names
    Json style = Json::object(), layer = Json::object(), ops = Json::array();
    Json a = moveOf("floor_ledges", {{"after", Json::string("slits")}});
    Json b = moveOf("light_slits", {{"name", Json::string("slits")}});
    ops.push(a), ops.push(b), ops.push(moveOf("terraces"));
    layer.set("ops", ops);
    style.set("moves", layer);
    Json out;
    CHECK(mv::movesOf(style, out, why));
    CHECK(out.items.size() == 3 && out.items[0].str("op") == "terraces" && out.items[1].str("op") == "light_slits" && out.items[2].str("op") == "floor_ledges");
    Json bad = style;
    Json ops2 = Json::array();
    ops2.push(moveOf("floor_ledges", {{"after", Json::string("nothing")}}));
    Json l2 = Json::object();
    l2.set("ops", ops2);
    bad.set("moves", l2);
    CHECK(!mv::movesOf(bad, out, why) && why.find("names no move") != std::string::npos);
    Json unknown = Json::object(), l3 = Json::object(), ops3 = Json::array();
    ops3.push(moveOf("teleport"));
    l3.set("ops", ops3);
    unknown.set("moves", l3);
    CHECK(!mv::movesOf(unknown, out, why) && why.find("is no move") != std::string::npos);
    // a style's validation catches a wrong field in a move
    Json s;
    CHECK(st::resolve("minimalism", s, why));
    Json w;
    CHECK(mv::withMove(s, moveOf("light_slits", {{"widht", Json::number(0.3)}}), w, why));
    bool caught = false;
    for (const std::string& e : st::validate(w)) caught = caught || (e.find("widht") != std::string::npos && e.find("did you mean width") != std::string::npos);
    CHECK(caught);
}

TEST(arch65b_styles_read_on_the_slab)
{
    // the signature moves show in the measures (style_fit on the sheet's building)
    auto measureOf = [](const pv::Tile& t, const std::string& m) {
        for (const auto& r : t.fit.rows)
            if (r.measure == m) return r.value;
        return -1.0;
    };
    const pv::Tile ando = pv::makeTile("tadao-ando", "slab");
    CHECK(ando.ok && measureOf(ando, "wall_beyond_mass") >= 1 && measureOf(ando, "slit_share") >= 0.3 && measureOf(ando, "court_share") >= 0.08);
    const pv::Tile li = pv::makeTile("li-xiaodong", "slab");
    CHECK(li.ok && measureOf(li, "lattice_share") >= 0.5);
    const pv::Tile kahn = pv::makeTile("louis-kahn", "slab");
    CHECK(kahn.ok && measureOf(kahn, "round_openings") >= 1);
    const pv::Tile wang = pv::makeTile("wang-shu", "slab");
    CHECK(wang.ok && measureOf(wang, "roof_folds") >= 3 && measureOf(wang, "opening_variety") >= 0.6);
    const pv::Tile barr = pv::makeTile("luis-barragan", "slab");
    CHECK(barr.ok && measureOf(barr, "wall_beyond_mass") >= 1 && measureOf(barr, "court_share") >= 0.1);
    for (const pv::Tile* t : {&ando, &li, &kahn, &wang, &barr})
        if (t->ok) std::printf("  %s: %d / %d criteria\n", t->id.c_str(), t->fit.passed, t->fit.total());
}

TEST(arch65b_node_and_command)
{
    // arch.move adds a move to a style; chained, two; into Building Rules, the building is made with them
    dn::nodes::Graph g;
    const auto a = g.add("arch.move");
    const auto b = g.add("arch.move");
    const auto c = g.add("arch.building");
    g.setValue(a, "Style", {dn::nodes::Value::text("minimalism")});
    g.setValue(a, "Move", {dn::nodes::Value::text("light_slits")});
    g.setValue(a, "On", {dn::nodes::Value::text("S")});
    g.setValue(b, "Move", {dn::nodes::Value::text("floor_ledges")});
    g.setValue(b, "Params", {dn::nodes::Value::text("{\"depth\": 1.2}")});
    CHECK(g.connect(a, "Style", b, "Style"));
    CHECK(g.connect(b, "Style", c, "Style"));
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    const ON_3dPoint k[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(30, 0, 0), ON_3dPoint(30, 18, 0), ON_3dPoint(0, 18, 0),
                             ON_3dPoint(0, 0, 12), ON_3dPoint(30, 0, 12), ON_3dPoint(30, 18, 12), ON_3dPoint(0, 18, 12)};
    std::shared_ptr<const ON_Geometry> box(ON_BrepBox(k));
    g.setValue(c, "Masses", {dn::nodes::Value::geometry(box)});
    g.setValue(c, "Detail", {dn::nodes::Value::text("simple")});
    dn::nodes::EvalContext ec;
    ec.model = &doc;
    dn::nodes::Evaluator ev(g);
    ev.runAll(ec);
    const auto* sb = g.state(b);
    CHECK(sb && sb->error.empty());
    if (sb && sb->outputs.size() >= 2) {
        CHECK(sb->outputs[1].size() == 3);  // minimalism's long window, then the two added
        const auto s = dn::json::parse(dn::nodes::toText(sb->outputs[0][0]));
        CHECK(s && s->get("moves"));
    }
    const auto* sc = g.state(c);
    CHECK(sc && sc->error.empty());
    // a wrong move or wrong params are refused with why
    g.setValue(a, "Move", {dn::nodes::Value::text("teleport")});
    ev.runAll(ec);
    CHECK(g.state(a) && g.state(a)->error.find("is no move") != std::string::npos);
    g.setValue(a, "Move", {dn::nodes::Value::text("light_slits")});
    g.setValue(a, "Params", {dn::nodes::Value::text("{\"widht\": 0.3}")});
    ev.runAll(ec);
    CHECK(g.state(a) && g.state(a)->error.find("widht") != std::string::npos);

    // ArchMove on a box: the building made with the move, the masses hidden; List, Describe; remembered options
    Run R;
    R.line("Box 0,0,0 30,18,0 12");
    CHECK(R.doc.objects().size() == 1);
    R.doc.setSelection({});
    R.line("ArchMove List");
    CHECK(R.all().find("light_slits (光缝)") != std::string::npos);
    if (R.all().find("light_slits (光缝)") == std::string::npos) std::printf("  said: %s\n", R.all().substr(0, 600).c_str());
    R.line("ArchMove Describe=folded_roof");
    CHECK(R.all().find("Parameters: folds") != std::string::npos);
    const auto mass = R.doc.objects().front().id;
    R.doc.setSelection({mass});
    R.line("ArchMove Move=deep_eaves Style=minimalism Params={\"depth\":2}");
    const std::string out = R.all();
    CHECK(out.find("ArchMove: deep_eaves added to") != std::string::npos);
    CHECK(out.find("Moves in order: 1 long_window, 2 deep_eaves") != std::string::npos);
    CHECK(R.doc.objects().size() > 5);
    // every piece keeps Building Rules' name (building / storey / part): the eaves are the roof's
    bool hidden = false, named = true;
    int roofs = 0;
    for (const auto& o : R.doc.objects()) {
        if (o.id == mass) {
            hidden = o.hidden;
            continue;
        }
        const bool ok = o.name.rfind("Building 1 / ", 0) == 0 && (o.name.find("F / ") != std::string::npos);
        named = named && ok;
        if (!ok) std::printf("  object named \"%s\"\n", o.name.c_str());
        roofs += o.name == "Building 1 / RF / roof";
    }
    CHECK(hidden);
    CHECK(named);
    CHECK(roofs >= 2);  // the roof and the eave plate over it
    // a wrong move is refused and not remembered; the last good one is
    R.said.clear();
    R.line("ArchMove Move=teleport");
    CHECK(R.all().find("no move \"teleport\"") != std::string::npos);
    R.line("Escape");
    R.said.clear();
    R.doc.setSelection({});
    R.line("ArchMove Describe");
    CHECK(R.all().find("deep_eaves (深出檐") != std::string::npos);
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 48B (docs/commands/proportions.md): proportion systems as data, analysis with its errors and random baseline,
// control lines as construction step graphs. A constructed golden / root-2 / ad quadratum layout is found within
// tolerance; random layouts find no more than chance; generated lines are exact and step based; the cai-fen numbers;
// the style hook (proportion.ratios); the classical facade; the command and its guide example.
//
// DNURBS_PROPORTIONS_OUT=<folder> writes the drawings (SVG) and reports there.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>
#include <string>

#include "core/Command.h"
#include "core/CommandGuides.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Proportion.h"
#include "core/ToolsFiles.h"
#include "core/TraceryDoc.h"
#include "core/arch/ArchStyle.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeKinds.h"
#include "testing.h"

namespace dn::nodes::kindlib {
const std::vector<std::string>& proportionWords();
}

using namespace dn;
namespace pr = dn::proportion;

namespace {

const double kPhi = (1 + std::sqrt(5.0)) / 2;

bool near(double a, double b, double tol = 1e-9) { return std::fabs(a - b) <= tol * std::max(1.0, std::max(std::fabs(a), std::fabs(b))); }

void writeOut(const std::string& name, const std::string& text)
{
    const char* dir = std::getenv("DNURBS_PROPORTIONS_OUT");
    if (!dir || !*dir) return;
    std::ofstream f(std::string(dir) + "/" + name);
    f << text;
}

const pr::Relation* findKind(const pr::Analysis& a, const std::string& kind, const std::string& target = {})
{
    for (const pr::Relation& r : a.relations)
        if (r.kind == kind && (target.empty() || r.target == target)) return &r;
    return nullptr;
}

const tracery::ItemResult* item(const tracery::Evaluation& e, const std::string& n) { return e.item(n); }

}  // namespace

TEST(proportions_48b_systems_data)
{
    const auto& s = pr::systems();
    CHECK(s.size() == 11);  // card 48D: dynamic, last
    const std::vector<std::string> ids = {"golden", "root2", "root3", "whole", "ad-quadratum", "ad-triangulum", "regulating-lines", "figure-series", "cai-fen", "tatami"};
    for (size_t i = 0; i < ids.size() && i < s.size(); ++i) CHECK(s[i].id == ids[i]);
    for (const pr::System& x : s) {
        const auto p = pr::validateSystem(x.json);
        if (!p.empty()) std::printf("  %s: %s\n", x.id.c_str(), p.front().c_str());
        CHECK(p.empty());
        CHECK(!x.generator.empty());
    }
    // a wrong system is refused with the field named
    auto bad = json::parse(R"({"id": "Bad Id", "name": "x", "name_zh": "x", "family": "shape", "summary": "s", "summary_zh": "s", "ratios": [{"name": "r", "value": 0.5}], "colour": 1})");
    CHECK(bad);
    if (bad) {
        const auto p = pr::validateSystem(*bad);
        auto has = [&](const std::string& w) { return std::any_of(p.begin(), p.end(), [&](const std::string& x) { return x.find(w) != std::string::npos; }); };
        CHECK(has("id:") && has("family:") && has("ratios[0].value") && has("colour"));
    }
    // ratios as written
    CHECK(near(pr::findSystem("golden")->ratios[0].value, kPhi, 1e-9));
    CHECK(near(pr::findSystem("root2")->ratios[0].value, std::sqrt(2.0), 1e-9));
    CHECK(near(pr::findSystem("root3")->ratios[0].value, std::sqrt(3.0), 1e-9));
    CHECK(near(pr::findSystem("ad-triangulum")->ratios[0].value, 2 / std::sqrt(3.0), 1e-9));
    // names, aliases, either language
    CHECK(pr::findSystem("modulor") && pr::findSystem("modulor")->id == "figure-series");
    CHECK(pr::findSystem("材分制（《营造法式》）") && pr::findSystem("材分制（《营造法式》）")->id == "cai-fen");
    CHECK(pr::findSystem("Ad Quadratum") && pr::findSystem("Ad Quadratum")->id == "ad-quadratum");
    CHECK(pr::findSystem("tracés régulateurs") && pr::findSystem("tracés régulateurs")->id == "regulating-lines");
    CHECK(pr::findSystem("nothing-like-it") == nullptr);
    const auto half = pr::resolveSystemName("1:2");
    CHECK(half && half->system->id == "whole" && half->ratio == "1:2");
    // the figure series: our own numbers, each term the sum of the two below it
    const pr::System* fs = pr::findSystem("figure-series");
    const auto terms = pr::seriesTerms(*fs);
    CHECK(terms.size() == 22);
    auto term = [&](bool blue, int k) {
        for (const auto& t : terms)
            if (t.blue == blue && t.k == k) return t.metres;
        return 0.0;
    };
    CHECK(near(term(false, 0), 1.8, 1e-12) && near(term(true, 0), 2 * 1.8 / kPhi, 1e-9));
    CHECK(near(term(false, 2), term(false, 1) + term(false, 0), 1e-9));
    CHECK(near(term(true, 1), term(true, 0) + term(true, -1), 1e-9));
    CHECK(near(term(false, 1), 2.912461, 1e-6));
}

TEST(proportions_48b_cai_fen)
{
    const pr::System* cf = pr::findSystem("cai-fen");
    CHECK(cf && cf->grades.size() == 8 && cf->fenPerCai == 15);
    if (!cf) return;
    // the eight grades in cun (Yingzao Fashi): height 9, 8.25, 7.5, 7.2, 6.6, 6, 5.25, 4.5; width two thirds of it
    const double h[8] = {9, 8.25, 7.5, 7.2, 6.6, 6, 5.25, 4.5};
    for (int g = 0; g < 8; ++g) {
        CHECK(cf->grades[size_t(g)].grade == g + 1);
        CHECK(near(cf->grades[size_t(g)].heightCun, h[g], 1e-12));
        CHECK(near(cf->grades[size_t(g)].widthCun / cf->grades[size_t(g)].heightCun, 10.0 / 15.0, 1e-12));
        // one fen = height / 15 cun; a cun a tenth of the chi (0.312 m assumed)
        CHECK(near(pr::fenMetres(*cf, g + 1), h[g] / 15 * 0.0312, 1e-12));
    }
    CHECK(near(pr::fenMetres(*cf, 1), 0.01872, 1e-12));  // 0.6 cun
    CHECK(near(pr::fenMetres(*cf, 8), 0.00936, 1e-12));  // 0.3 cun
    CHECK(near(pr::fenMetres(*cf, 3, 0.30), 0.5 * 0.030, 1e-12));
    CHECK(pr::fenMetres(*cf, 9) == 0);
    CHECK(cf->rules.size() == 4);
    // a hall measured in whole cai of grade 3 (1 cai = 15 fen = 0.234 m): the module test finds it and the grade
    const double cai = pr::fenMetres(*cf, 3) * 15;
    pr::Layout l;
    l.metersPerUnit = 1;
    l.rects = {{"outline", "outline", 0, 0, 5 * 16 * cai, 30 * cai},
               {"bay 1", "bay", 0, 0, 16 * cai, 30 * cai},
               {"bay 2", "bay", 16 * cai, 0, 32 * cai, 30 * cai},
               {"bay 3", "bay", 32 * cai, 0, 48 * cai, 30 * cai},
               {"bay 4", "bay", 48 * cai, 0, 64 * cai, 30 * cai},
               {"bay 5", "bay", 64 * cai, 0, 80 * cai, 30 * cai},
               {"ground", "storey", 0, 0, 80 * cai, 15 * cai},
               {"upper", "storey", 0, 15 * cai, 80 * cai, 30 * cai},
               {"door", "opening", 6 * cai, 0, 10 * cai, 11 * cai}};
    pr::Options o;
    o.systems = {{cf, {}}};
    o.trials = 60;
    const pr::Analysis a = pr::analyze(l, o);
    const pr::Relation* m = findKind(a, "module");
    CHECK(m != nullptr);
    CHECK(a.caiGrade == 3);
    if (m) CHECK(m->points >= 5);
    const pr::Relation* rule = findKind(a, "rule");
    CHECK(rule && rule->text.rfind("Kept", 0) == 0);  // 15 cai storey under a 16 cai bay
    writeOut("caifen_report.txt", pr::reportText(a));
}

TEST(proportions_48b_constructed_layout_found)
{
    // A golden outline; three bays 1 : √2 : 1; root-2 windows; a square tile whose corner and a key point lie on the
    // outline's rising diagonal; a smaller golden panel nested in the outline's corner (parallel diagonals).
    const double W = 16180, H = 10000;
    const double a = W / (2 + std::sqrt(2.0));
    pr::Layout l;
    l.metersPerUnit = 0.001;
    l.source = "a constructed layout";
    l.rects = {{"outline", "outline", 0, 0, W, H},
               {"bay 1", "bay", 0, 0, a, H},
               {"bay 2", "bay", a, 0, a + a * std::sqrt(2.0), H},
               {"bay 3", "bay", a + a * std::sqrt(2.0), 0, W, H},
               {"window 1", "opening", 1500, 2000, 2500, 2000 + 1000 * std::sqrt(2.0)},
               {"window 2", "opening", W - 2500, 2000, W - 1500, 2000 + 1000 * std::sqrt(2.0)},
               {"tile", "part", 9708.7378640777 - 3000, 3000, 9708.7378640777, 6000},
               {"panel", "part", 0, 0, 4045, 2500}};
    l.points = {{"k", 3000 * W / H, 3000}};
    pr::Options o;
    o.trials = 150;
    const pr::Analysis an = pr::analyze(l, o);
    CHECK(an.ok);
    const pr::Relation* golden = findKind(an, "shape", "φ");
    CHECK(golden != nullptr);
    if (golden) CHECK(std::fabs(golden->error) < 1e-4);
    const pr::Relation* root2 = nullptr;
    for (const auto& r : an.relations)
        if (r.kind == "shape" && r.target == "√2" && r.parts.size() == 1 && r.parts[0].rfind("W", 0) == 0) root2 = &r;
    CHECK(root2 != nullptr);
    if (root2) {
        CHECK(std::fabs(root2->error) < 1e-6);
        CHECK(std::find(root2->systems.begin(), root2->systems.end(), "root2") != root2->systems.end());
        CHECK(std::find(root2->systems.begin(), root2->systems.end(), "ad-quadratum") != root2->systems.end());
    }
    const pr::Relation* row = findKind(an, "row");
    CHECK(row && row->target == "1 : √2 : 1");
    const pr::Relation* diag = nullptr;
    for (const auto& r : an.relations)
        if (r.kind == "diagonal" && r.parts.size() == 1 && r.parts[0] == "outline" && r.points >= 2) diag = &r;
    CHECK(diag != nullptr);
    const pr::Relation* par = findKind(an, "parallel");
    CHECK(par != nullptr);  // the panel and the outline: both golden
    if (par) CHECK(par->text.find("share a corner") != std::string::npos);
    // the windows (two of a kind) are one type
    int windows = 0;
    for (const auto& t : an.types)
        if (t.kind == "opening") {
            ++windows;
            CHECK(t.members.size() == 2);
        }
    CHECK(windows == 1);
    // more than random layouts of the same parts
    CHECK(an.baseline.trials == 150);
    CHECK(double(an.relations.size()) > an.baseline.p90);
    CHECK(an.baseline.verdict.find("chance") != std::string::npos || an.baseline.verdict.find("rules") != std::string::npos);
    // the same layout 3% off: the root-2 windows are no longer found at 1%, but are at 4%
    pr::Layout off = l;
    off.rects[4].y1 = off.rects[4].y0 + 1000 * std::sqrt(2.0) * 1.03;
    off.rects[5].y1 = off.rects[5].y0 + 1000 * std::sqrt(2.0) * 1.03;
    o.trials = 0;
    auto hasRoot2Window = [](const pr::Analysis& x) {
        for (const auto& r : x.relations)
            if (r.kind == "shape" && r.target == "√2" && r.parts[0].rfind("W", 0) == 0) return true;
        return false;
    };
    CHECK(!hasRoot2Window(pr::analyze(off, o)));
    o.tolerance = 0.04;
    CHECK(hasRoot2Window(pr::analyze(off, o)));
    // JSON and the table
    const json::Value j = pr::analysisJson(an);
    CHECK(j.get("relations") && j.get("relations")->items.size() == an.relations.size());
    CHECK(j.get("baseline") && j.get("baseline")->get("random_mean"));
    CHECK(pr::reportTable(an).size() == an.relations.size());
    CHECK(pr::reportColumns().size() == pr::reportTable(an)[0].size());
    // the drawing: in the grammar, no dashes anywhere, red only on the overlay
    const DiagramSheet sh = pr::analysisSheet(an);
    CHECK(sh.tiles.size() == 1);
    int red = 0;
    for (const DiagramItem& it : sh.tiles[0].items) {
        CHECK(it.dash.empty());
        if (it.stroke && it.strokeColor == diagramStyle("lineage").color("op")) {
            ++red;
            CHECK(it.layer == "overlay" || it.layer == "mark");
        }
        if (it.stroke) CHECK(it.width <= 1.6);
    }
    CHECK(red > 4);
    writeOut("constructed.svg", diagramSvg(sh));
    writeOut("constructed_report.txt", pr::reportText(an));
}

TEST(proportions_48b_random_layouts_find_little)
{
    // Rectangles at random sizes and places: most such layouts find no more than the baseline says chance does.
    std::mt19937 rng(48021);
    std::uniform_real_distribution<double> U(0, 1);
    int chance = 0, total = 0;
    double meanFound = 0;
    for (int t = 0; t < 8; ++t) {
        pr::Layout l;
        l.rects.push_back({"outline", "outline", 0, 0, 1000 + 600 * U(rng), 700});
        const double ow = l.rects[0].x1;
        for (int i = 0; i < 7; ++i) {
            const double w = 40 + 260 * U(rng), h = 40 + 260 * U(rng);
            const double x = (ow - w) * U(rng), y = (700 - h) * U(rng);
            l.rects.push_back({"r" + std::to_string(i), i < 4 ? "opening" : "part", x, y, x + w, y + h});
        }
        pr::Options o;
        o.trials = 120;
        o.seed = 4801 + unsigned(t);
        const pr::Analysis a = pr::analyze(l, o);
        ++total;
        meanFound += double(a.relations.size());
        if (double(a.relations.size()) <= a.baseline.p90) ++chance;
        if (t == 0) writeOut("random_report.txt", pr::reportText(a));
    }
    meanFound /= total;
    std::printf("  random layouts: %d of %d within the 90%% chance band, %.1f relations found on average\n", chance, total, meanFound);
    CHECK(chance >= 6);
    CHECK(meanFound < 6);
}

TEST(proportions_48b_control_lines_exact)
{
    pr::Frame f;
    f.width = 16180, f.height = 10000;
    std::string why;
    // golden: the cut by construction (half the side raised, swung down) at L/phi
    auto g = pr::controlGraph(*pr::findSystem("golden"), f, "G", &why);
    CHECK(g.has_value());
    if (g) {
        const tracery::Evaluation e = tracery::evaluate(*g);
        CHECK(e.ok());
        CHECK(item(e, "G") && near(item(e, "G")->value.p.x, 16180 / kPhi, 1e-12) && std::fabs(item(e, "G")->value.p.y) < 1e-9);
        CHECK(item(e, "G2") && near(item(e, "G2")->value.p.x, 16180 - 16180 / kPhi, 1e-12));
        // step based: roots and steps, and its text reads back the same
        int roots = 0, steps = 0;
        for (const auto& it : g->items) (it.root() ? roots : steps)++;
        CHECK(roots >= 3 && steps >= 10);
        for (const auto& it : g->items)
            if (it.name == "G") CHECK(it.op == "meet");
        const auto back = tracery::fromText(tracery::toText(*g), "G2");
        CHECK(back && back->items.size() == g->items.size() && back->products.size() == g->products.size());
        // every product an exact segment or arc
        for (const auto& p : e.products)
            for (const auto& c : p.curves) {
                const ON_NurbsCurve n = tracery::toNurbs(*g, c);
                CHECK(n.IsValid());
                if (c.isArc) CHECK(n.IsRational() && n.Degree() == 2);
            }
        // portrait frames work the long side up
        pr::Frame p = f;
        std::swap(p.width, p.height);
        auto gp = pr::controlGraph(*pr::findSystem("golden"), p, "GP", &why);
        CHECK(gp && tracery::evaluate(*gp).ok());
        if (gp) CHECK(near(tracery::evaluate(*gp).item("G")->value.p.y, 16180 / kPhi, 1e-12));
    }
    // root rectangles: the square's diagonal swung down
    auto r3 = pr::controlGraph(*pr::findSystem("root3"), f, "R", &why);
    CHECK(r3.has_value());
    if (r3) {
        const tracery::Evaluation e = tracery::evaluate(*r3);
        CHECK(e.ok());
        CHECK(near(item(e, "R2")->value.p.x, 10000 * std::sqrt(2.0), 1e-12));
        CHECK(near(item(e, "R3")->value.p.x, 10000 * std::sqrt(3.0), 1e-12));
    }
    // ad quadratum: nested squares through the midpoints, each 1/√2 of the last
    pr::Frame q;
    q.width = q.height = 30;
    q.levels = 4;
    auto aq = pr::controlGraph(*pr::findSystem("ad-quadratum"), q, "Q", &why);
    CHECK(aq.has_value());
    if (aq) {
        const tracery::Evaluation e = tracery::evaluate(*aq);
        CHECK(e.ok());
        auto P = [&](const std::string& n) { return item(e, n)->value.p; };
        CHECK(near(P("Q1_0").x, 15, 1e-12) && near(P("Q1_0").y, 0, 1e-12));
        CHECK(near(P("Q2_0").x, 22.5, 1e-12) && near(P("Q2_0").y, 7.5, 1e-12));
        for (int k = 1; k <= 3; ++k) {
            auto side = [&](int lv) {
                const auto a = P("Q" + std::to_string(lv) + "_0"), b = P("Q" + std::to_string(lv) + "_1");
                return std::hypot(b.x - a.x, b.y - a.y);
            };
            CHECK(near(side(k) / side(k + 1), std::sqrt(2.0), 1e-12));
        }
    }
    // ad triangulum: the apex by two circles, at √3/2 of the base
    auto at = pr::controlGraph(*pr::findSystem("ad-triangulum"), q, "T", &why);
    CHECK(at && tracery::evaluate(*at).ok());
    if (at) CHECK(near(tracery::evaluate(*at).item("T")->value.p.y, 15 * std::sqrt(3.0), 1e-12));
    // regulating lines: the perpendicular from the next corner to the diagonal
    auto rl = pr::controlGraph(*pr::findSystem("regulating-lines"), f, "L", &why);
    CHECK(rl.has_value());
    if (rl) {
        const tracery::Evaluation e = tracery::evaluate(*rl);
        CHECK(e.ok());
        const auto X = item(e, "X")->value.p;
        CHECK(near(X.y, 10000, 1e-12));
        CHECK(std::fabs((X.x - 16180) * 16180 + (X.y - 0) * 10000) < 1e-6 * 16180 * 16180);
    }
    // whole-number ratio 1:2 on a double square: one line across the middle
    pr::Frame d;
    d.width = 20, d.height = 10, d.ratio = "1:2";
    auto wr = pr::controlGraph(*pr::findSystem("whole"), d, "W", &why);
    CHECK(wr && tracery::evaluate(*wr).ok() && near(tracery::evaluate(*wr).item("U1")->value.p.x, 10, 1e-12));
    // series and modules: lines at the terms / steps
    pr::Frame m;
    m.width = 9000, m.height = 6000, m.metersPerUnit = 0.001;
    auto se = pr::controlGraph(*pr::findSystem("figure-series"), m, "F", &why);
    if (!se) std::printf("  series: %s\n", why.c_str());
    CHECK(se && tracery::evaluate(*se).ok());
    if (se) CHECK(near(tracery::evaluate(*se).item("Xr0")->value.p.x, 1800, 1e-12));
    auto cf = pr::controlGraph(*pr::findSystem("cai-fen"), m, "C", &why);
    CHECK(cf && tracery::evaluate(*cf).ok());
    if (cf) CHECK(near(tracery::evaluate(*cf).item("Ch")->value.p.y, 15 * pr::fenMetres(*pr::findSystem("cai-fen"), 3) * 1000, 1e-12));
    auto ta = pr::controlGraph(*pr::findSystem("tatami"), m, "K", &why);
    CHECK(ta && tracery::evaluate(*ta).ok() && near(tracery::evaluate(*ta).item("X1")->value.p.x, 910, 1e-12));
    // into a document: one graph, its curves on Proportions::golden; a root changed moves the cut (still the rule)
    Document doc;
    std::string name;
    auto gd = pr::controlGraph(*pr::findSystem("golden"), f, "Proportion", &why);
    const auto ids = pr::addControlGraph(doc, *gd, "golden", &name);
    CHECK(!ids.empty() && name == "Proportion1");
    const Object* o = doc.find(ids.front());
    CHECK(o && doc.layers()[size_t(o->layer)].name == "golden" && doc.layers()[size_t(doc.layers()[size_t(o->layer)].parent)].name == "Proportions");
    auto kept = tracery::loadGraph(doc, name);
    CHECK(kept.has_value());
    if (kept) {
        CHECK(tracery::setRoot(*kept, "W", "20000"));
        const tracery::ApplyResult r = tracery::applyGraph(doc, *kept, "test");
        CHECK(near(r.eval.item("G")->value.p.x, 20000 / kPhi, 1e-12));
        CHECK(r.objects.size() == ids.size());
    }
    // the Gothic section set out ad quadratum
    const tracery::Graph gs = pr::gothicSectionGraph(30);
    const tracery::Evaluation ge = tracery::evaluate(gs);
    if (!ge.ok()) std::printf("  gothic: %s failed\n", ge.firstFailure.c_str());
    CHECK(ge.ok());
    if (ge.ok()) {
        CHECK(near(ge.item("M3")->value.p.y, 30, 1e-12));                       // the nave vault's apex at S
        CHECK(near(ge.item("AA")->value.p.y, 15, 1e-12));                       // the aisle vault's apex at S/2
        CHECK(near(ge.item("SL")->value.p.x, 7.5 + 30.0 / 72, 1e-12));          // the nave vault springs from the pier's face
        CHECK(near(ge.item("KN")->value.r, ge.item("KN")->value.p.x - ge.item("SL")->value.p.x, 1e-12));  // centred on the springing line
        CHECK(ge.item("Ridge")->value.p.y > 33);
        int built = 0, construction = 0;
        for (const auto& p : ge.products) (p.name.rfind("c_", 0) == 0 ? construction : built) += int(p.curves.size());
        CHECK(construction >= 20 && built >= 20);
        const DiagramSheet sh = pr::graphSheet(gs, ge, "AD QUADRATUM  方形法剖面", "A nave and two aisles in a governing square.");
        for (const DiagramItem& it : sh.tiles[0].items) CHECK(it.dash.empty());
        writeOut("gothic_section.svg", diagramSvg(sh));
        writeOut("gothic_section.txt", tracery::toText(gs));
    }
    // drawings of every system (for the docs' pictures)
    for (const pr::System& s : pr::systems()) {
        pr::Frame fr = f;
        fr.metersPerUnit = 0.001;
        if (s.generator == "ad_quadratum" || s.generator == "ad_triangulum") fr.height = fr.width;
        auto gg = pr::controlGraph(s, fr, "S", &why);
        CHECK(gg.has_value());
        if (!gg) continue;
        const tracery::Evaluation e = tracery::evaluate(*gg);
        if (!e.ok()) std::printf("  %s: %s failed\n", s.id.c_str(), e.firstFailure.c_str());
        CHECK(e.ok());
        writeOut("lines_" + s.id + ".svg", diagramSvg(pr::graphSheet(*gg, e, "CONTROL LINES  控制线", s.name)));
    }
}

TEST(proportions_48b_style_hook)
{
    // every name the style schema allows in proportion.ratios is a system (or a ratio of one)
    const json::Value& schema = arch::style::schema();
    const json::Value* fields = schema.get("layers") ? schema.get("layers")->get("proportion") : nullptr;
    if (!fields) fields = schema.get("proportion");
    const json::Value* ratios = fields ? fields->get("ratios") : nullptr;
    const json::Value* items = ratios ? ratios->get("items") : nullptr;
    const json::Value* values = items ? items->get("values") : nullptr;
    CHECK(values && values->isArray() && values->items.size() >= 10);
    if (values)
        for (const json::Value& v : values->items) {
            const auto r = pr::resolveSystemName(v.s);
            if (!r) std::printf("  style ratio %s names no system\n", v.s.c_str());
            CHECK(r.has_value());
        }
    auto ofStyle = [](const std::string& name) {
        json::Value s;
        std::string why;
        std::vector<std::string> out;
        if (!arch::style::resolve(name, s, why)) return out;
        std::vector<std::string> unknown;
        for (const auto& r : pr::systemsOfStyle(s, &unknown)) out.push_back(r.ratio.empty() ? r.system->id : r.system->id + " " + r.ratio);
        for (const auto& u : unknown) out.push_back("?" + u);
        return out;
    };
    CHECK((ofStyle("classical") == std::vector<std::string>{"golden", "whole 1:2"}));
    CHECK((ofStyle("modernist") == std::vector<std::string>{"golden", "figure-series"}));
    CHECK((ofStyle("chinese-courtyard") == std::vector<std::string>{"cai-fen"}));
    CHECK((ofStyle("beaux-arts") == std::vector<std::string>{"golden", "whole 1:2"}));  // its parent's
    // the options a style gives an analysis: every ratio system, and its own (series and modules too)
    json::Value args = json::Value::object();
    args.set("style", json::Value::string("modernist"));
    pr::Options o;
    std::string why;
    std::vector<std::string> notes;
    CHECK(pr::optionsFrom(args, o, why, &notes));
    CHECK(std::any_of(o.systems.begin(), o.systems.end(), [](const pr::SystemRef& r) { return r.system->id == "figure-series"; }));
    CHECK(std::any_of(o.systems.begin(), o.systems.end(), [](const pr::SystemRef& r) { return r.system->id == "root2"; }));
    CHECK(notes.size() == 1 && notes[0].find("figure-series") != std::string::npos);
}

TEST(proportions_48b_classical_facade)
{
    pr::Layout l;
    std::string why;
    CHECK(pr::styledFacade("classical", l, why));
    if (!why.empty()) std::printf("  %s\n", why.c_str());
    int storeys = 0, bays = 0, openings = 0, outline = 0;
    for (const auto& r : l.rects) {
        storeys += r.kind == "storey";
        bays += r.kind == "bay";
        openings += r.kind == "opening";
        outline += r.kind == "outline";
    }
    std::printf("  classical facade: %d storeys, %d bays, %d windows (%s)\n", storeys, bays, openings, l.source.c_str());
    CHECK(outline == 1 && storeys >= 4 && openings >= 10);
    CHECK(bays >= 5 && bays % 2 == 1);  // the classical style's odd bays
    json::Value args = json::Value::object();
    args.set("style", json::Value::string("classical"));
    pr::Options o;
    std::vector<std::string> notes;
    CHECK(pr::optionsFrom(args, o, why, &notes));
    pr::Analysis a = pr::analyze(l, o);
    for (const std::string& n : notes) a.notes.insert(a.notes.begin(), n);
    CHECK(a.ok && !a.relations.empty());
    CHECK(a.baseline.trials == 200);
    const pr::Relation* row = findKind(a, "row");
    CHECK(row && row->target == "equal");  // the classical style's equal bays
    std::printf("  classical: %zu relations, random %.1f (p90 %d)\n", a.relations.size(), a.baseline.mean, a.baseline.p90);
    writeOut("classical.svg", diagramSvg(pr::analysisSheet(a, "PROPORTIONS  古典立面比例", "The classical style's 48 x 12 m slab (49A), its long facade read from the parts Building Rules made.")));
    writeOut("classical_report.txt", pr::reportText(a) + "\n" + json::write(pr::analysisJson(a), 1));
}

TEST(proportions_48b_command)
{
    Document doc;
    CommandRunner run(doc);
    std::vector<std::string> said;
    run.onMessage([&](const std::string& m) { said.push_back(m); });
    // Analyze typed-in rectangles, JSON out
    run.holdOptions({{"Mode", "Analyze"},
                     {"Rects", "outline:0,0,16180,10000;opening:2000,2000,3000,3414.2136;opening:12000,2000,13000,3414.2136"},
                     {"Output", "Json"},
                     {"Trials", "30"},
                     {"Draw", "Yes"},
                     {"Diagram", "No"}});
    CHECK(run.start("Proportions"));
    CHECK(!run.active());
    std::string jsonText;
    for (const auto& s : said)
        if (!s.empty() && s[0] == '{') jsonText = s;
    auto j = json::parse(jsonText);
    CHECK(j && j->flag("ok"));
    if (j) {
        CHECK(j->get("relations") && !j->get("relations")->items.empty());
        CHECK(j->get("objects") && !j->get("objects")->items.empty());  // drawn on Proportions::Analysis
    }
    const size_t afterFirst = doc.objects().size();
    // again: the last analysis' lines replaced, not added to
    run.holdOptions({{"Rects", "outline:0,0,16180,10000;opening:2000,2000,3000,3414.2136"}, {"Output", "Text"}, {"Trials", "0"}});
    CHECK(run.start("Proportions"));
    CHECK(!run.active());
    CHECK(doc.objects().size() <= afterFirst);
    // Generate: ad quadratum on a 30 m frame (the model in millimetres), at the origin in the front view
    said.clear();
    run.holdOptions({{"Mode", "Generate"}, {"System", "ad-quadratum"}, {"Width", "30000"}, {"Height", "30000"}, {"Output", "Text"}, {"Diagram", "No"}});
    CHECK(run.start("Proportions"));
    CHECK(!run.active());
    const auto graphs = tracery::graphNames(doc);
    CHECK(graphs.size() == 1 && graphs[0] == "Proportion1");
    // the lines stand in the front view (x, z)
    bool vertical = false;
    for (const auto& [id, key] : tracery::productObjects(doc, "Proportion1"))
        if (const Object* o = doc.find(id)) {
            ON_BoundingBox b = o->geometry->BoundingBox();
            CHECK(std::fabs(b.m_min.y) < 1e-6 && std::fabs(b.m_max.y) < 1e-6);
            vertical = vertical || b.m_max.z > 29999;
        }
    CHECK(vertical);
    // the Gothic example
    run.holdOptions({{"Example", "Gothic"}, {"Width", "30000"}, {"Diagram", "No"}});
    CHECK(run.start("Proportions"));
    CHECK(!run.active());
    const auto g2 = tracery::graphNames(doc);
    CHECK(std::find(g2.begin(), g2.end(), "GothicSection1") != g2.end());
    // the systems listed
    said.clear();
    run.holdOptions({{"Mode", "Systems"}});
    CHECK(run.start("Proportions"));
    CHECK(!run.active());
    bool listed = false;
    for (const auto& s : said) listed = listed || s.find("cai-fen") != std::string::npos;
    CHECK(listed);
    // a wrong system is refused, the command keeps waiting
    said.clear();
    run.holdOptions({{"Mode", "Analyze"}, {"Systems", "golden,nonsense"}});
    run.start("Proportions");
    bool refused = false;
    for (const auto& s : said) refused = refused || s.find("No proportion system \"nonsense\"") != std::string::npos;
    CHECK(refused);
    run.input(Input::escape());
    // put the remembered settings back for later tests
    run.holdOptions({{"Mode", "Analyze"}, {"Systems", "All"}, {"Output", "Text"}, {"Trials", "200"}, {"Draw", "Yes"}, {"Diagram", "Show"}});
    run.start("Proportions");
    run.input(Input::escape());
}

TEST(proportions_48b_guide_example)
{
    std::string why;
    const auto guides = parseCommandGuides(commandGuidesText(), &why);
    CHECK(why.empty());
    int found = 0;
    for (const CommandGuide& g : guides) {
        if (g.name != "Proportions") continue;
        ++found;
        Document doc;
        CommandRunner run(doc);
        CommandFilePlayer player(run);
        std::vector<std::string> said;
        run.onMessage([&](const std::string& m) { said.push_back(m); });
        run.onFinished([&](const std::string&) { player.commandEnded(true); });
        run.onCancelled([&](const std::string&) { player.commandEnded(false); });
        for (const std::string& s : g.setup) player.play(commandFileLines(s), "guide");
        if (g.select == "all")
            for (const auto& o : doc.objects()) doc.select(o.id);
        const size_t before = doc.objects().size();
        player.play(commandFileLines(g.example), "guide");
        CHECK(!run.active());
        const auto makes = readGuideMakes(g.makes);
        size_t want = 0;
        for (const auto& [what, n] : makes.added) want += size_t(n);
        int closed = 0, open = 0;
        for (size_t i = before; i < doc.objects().size(); ++i)
            if (const ON_Curve* c = ON_Curve::Cast(doc.objects()[i].geometry.get())) (c->IsClosed() ? closed : open)++;
        std::printf("  guide: %s -> %zu objects (wants %zu): %d closed curves, %d curves\n", g.example.c_str(), doc.objects().size() - before, want, closed,
                    open);
        for (const auto& s : said) std::printf("    | %s\n", s.substr(0, 300).c_str());
        CHECK(doc.objects().size() - before == want);
    }
    CHECK(found == 1);
}

TEST(proportions_48b_nodes)
{
    using namespace dn::nodes;
    const auto& w = kindlib::proportionWords();
    auto has = [&](const std::string& s) { return std::find(w.begin(), w.end(), s) != w.end(); };
    for (const char* key : {"proportion.analyze", "proportion.lines"}) {
        const NodeKind* k = nullptr;
        for (const NodeKind& n : nodeKinds())
            if (n.key == key) k = &n;
        CHECK(k != nullptr);
        if (!k) continue;
        bool ok = has(k->name) && has(k->category) && !kindDescription(k->key).empty();
        for (const Port& p : k->inputs) ok = ok && has(p.name);
        for (const Port& p : k->outputs) ok = ok && has(p.name);
        CHECK(ok);
    }
    // Control Lines (the golden cut on a frame), and Proportion Analysis of a golden outline with root-2 windows standing
    // in the front plane
    Graph g;
    const NodeId lines = g.add("proportion.lines");
    const NodeId an = g.add("proportion.analyze");
    g.setValue(lines, "System", {Value::text("golden")});
    auto rect = [](double x0, double z0, double x1, double z1) {
        ON_Polyline p;
        p.Append(ON_3dPoint(x0, 0, z0));
        p.Append(ON_3dPoint(x1, 0, z0));
        p.Append(ON_3dPoint(x1, 0, z1));
        p.Append(ON_3dPoint(x0, 0, z1));
        p.Append(ON_3dPoint(x0, 0, z0));
        return Value::geometry(std::make_shared<ON_PolylineCurve>(p));
    };
    g.setValue(an, "Outline", {rect(0, 0, 16180, 10000)});
    g.setValue(an, "Openings", {rect(1000, 1000, 2000, 2414.2136), rect(5000, 1000, 6000, 2414.2136)});
    g.setValue(an, "Trials", {Value::integer(20)});
    Evaluator ev(g);
    EvalContext ctx;
    Document model;
    ctx.model = &model;
    ev.runAll(ctx);
    const NodeState* sl = g.state(lines);
    const NodeState* sa = g.state(an);
    CHECK(sl && sl->error.empty() && sl->outputs.size() >= 3 && sl->outputs[0].size() > 5 && sl->outputs[1].size() == 4);
    CHECK(sa && sa->error.empty());
    if (sa && sa->error.empty() && sa->outputs.size() == 7 && !sa->outputs[6].empty()) {
        const std::string* data = sa->outputs[6][0].asText();
        CHECK(data && data->find("\"φ\"") != std::string::npos);
        CHECK(!sa->outputs[3].empty());  // the relation lines
    }
    if (sa && !sa->error.empty()) std::printf("  analysis node: %s\n", sa->error.c_str());
}

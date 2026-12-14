// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 48D (docs/commands/proportions.md section 10): dynamic symmetry, root rectangles and armatures after the user's
// own tool. The data; every root x armature x orientation builds a graph that works out with no failed step and agrees
// with the catalogue; the eyes, rebates, whirling squares (phi: one spiral round the eye) are exact and follow the roots
// when they change; picks (names, globs, groups, A&B, one side, a rectangle's eye) and the crop; the reverse reading
// against random layouts; compose; the drawing's grammar; the command, run_code and the node.
//
// DNURBS_DYNAMIC_OUT=<folder> writes the drawings (SVG) and reports there.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>
#include <set>
#include <string>

#include "core/Command.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/DynamicSymmetry.h"
#include "core/Proportion.h"
#include "core/TraceryDoc.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeKinds.h"
#include "testing.h"

using namespace dn;
namespace pr = dn::proportion;
namespace dy = dn::proportion::dynamic;

namespace {

const double kPhi = (1 + std::sqrt(5.0)) / 2;

void writeOut(const std::string& name, const std::string& text)
{
    const char* dir = std::getenv("DNURBS_DYNAMIC_OUT");
    if (!dir || !*dir) return;
    std::ofstream f(std::string(dir) + "/" + name);
    f << text;
}

dy::Set make(const std::string& root, const std::string& arm, const std::string& pick = {}, double width = 1000, bool portrait = false, int n = 0,
             const std::string& crop = {})
{
    dy::Spec s;
    s.root = root, s.armature = arm, s.pick = pick, s.width = width, s.portrait = portrait, s.crop = crop;
    if (n > 0) s.n = n, s.mad = n;
    std::string why;
    auto set = dy::build(s, "T", &why);
    if (!set) std::printf("  build %s %s: %s\n", root.c_str(), arm.c_str(), why.c_str());
    return set ? *set : dy::Set{};
}

// the graph's value of a point item
std::optional<tracery::Vec2> graphPoint(const tracery::Evaluation& e, const std::string& name)
{
    const tracery::ItemResult* r = e.item(name);
    if (!r || r->status != tracery::Status::Ok || r->value.kind != tracery::Value::Kind::Point) return std::nullopt;
    return r->value.p;
}
double dist(tracery::Vec2 a, tracery::Vec2 b) { return std::hypot(a.x - b.x, a.y - b.y); }

}  // namespace

TEST(dynamic_48d_data)
{
    const pr::System* s = pr::findSystem("dynamic");
    CHECK(s && s->family == "dynamic" && s->generator == "dynamic");
    if (s) CHECK(pr::validateSystem(s->json).empty());
    CHECK(pr::findSystem("armature") == s && pr::findSystem("动态对称") == s);
    CHECK(dy::roots().size() == 14);
    CHECK(dy::armatures().size() == 10);
    const std::vector<std::string> ids = {"basic", "mad", "stacked", "rebated", "overlapping", "overlapping_mad", "theme", "reciprocals", "whirling", "side_by_side"};
    for (size_t i = 0; i < ids.size() && i < dy::armatures().size(); ++i) CHECK(dy::armatures()[i].id == ids[i]);
    // the roots' values
    CHECK(std::fabs(dy::findRoot("phi")->value - kPhi) < 1e-9);
    CHECK(std::fabs(dy::findRoot("√φ")->value - std::sqrt(kPhi)) < 1e-9);
    for (int k = 2; k <= 9; ++k) CHECK(std::fabs(dy::findRoot("root" + std::to_string(k))->value - std::sqrt(double(k))) < 1e-9);
    CHECK(dy::findRoot("3:2")->value == 1.5 && dy::findRoot("5:4")->value == 1.25 && std::fabs(dy::findRoot("4:3")->value - 4.0 / 3) < 1e-9);
    CHECK(dy::findRoot("square")->value == 1 && dy::findRoot("Φ")->id == "phi" && dy::findRoot("√5")->id == "root5");
    CHECK(dy::findRoot("7:5") && dy::findRoot("7:5")->id == "custom" && std::fabs(dy::findRoot("7:5")->value - 1.4) < 1e-12);
    CHECK(dy::findRoot("0.5")->value == 2 && !dy::findRoot("nothing") && !dy::findRoot("0"));
    CHECK(dy::findArmature("Side by side")->id == "side_by_side" && dy::findArmature("whirling squares")->id == "whirling");
    CHECK(dy::findArmature("旋转正方形")->id == "whirling" && dy::findArmature("Overlapping + MAD")->id == "overlapping_mad" && !dy::findArmature("spiral galaxy"));
    // a wrong dynamic block is refused with the field named
    auto bad = json::parse(R"({"id": "dyn", "name": "x", "name_zh": "x", "family": "dynamic", "summary": "s", "summary_zh": "s",
                               "dynamic": {"roots": [{"id": "r", "value": 0.5}], "armatures": [{"id": "a", "name": "A", "params": ["colour"]}]}})");
    CHECK(bad);
    if (bad) {
        const auto p = pr::validateSystem(*bad);
        auto has = [&](const std::string& w) { return std::any_of(p.begin(), p.end(), [&](const std::string& x) { return x.find(w) != std::string::npos; }); };
        CHECK(has("dynamic.roots[0].value") && has("colour"));
    }
}

// Every root x armature x orientation: the graph validates, works out with no failed step, and every catalogue point
// and line the graph has agrees with it; every crossing lies on the lines it names.
TEST(dynamic_48d_all_build_exact)
{
    int sets = 0, checked = 0, worst = 0;
    double maxErr = 0;
    for (const dy::Root& r : dy::roots())
        for (const dy::ArmatureInfo& a : dy::armatures())
            for (bool portrait : {false, true}) {
                dy::Spec s;
                s.root = r.id, s.armature = a.id, s.width = 1000, s.portrait = portrait;
                s.pick = "eyes,centre,rects";
                std::string why;
                auto set = dy::build(s, "T", &why);
                if (!set) std::printf("  %s %s: %s\n", r.id.c_str(), a.id.c_str(), why.c_str());
                CHECK(set.has_value());
                if (!set) continue;
                ++sets;
                const auto problems = tracery::validate(set->graph);
                if (!problems.empty()) std::printf("  %s %s: %s\n", r.id.c_str(), a.id.c_str(), problems.front().c_str());
                CHECK(problems.empty());
                const tracery::Evaluation e = tracery::evaluate(set->graph);
                if (!e.ok()) std::printf("  %s %s %s: step %s failed\n", r.id.c_str(), a.id.c_str(), portrait ? "upright" : "", e.firstFailure.c_str());
                CHECK(e.ok());
                // the frame's ratio
                CHECK(std::fabs(std::max(set->W, set->H) / std::min(set->W, set->H) - r.value) < 1e-9);
                CHECK(portrait == (set->H > set->W) || r.value == 1);
                for (const dy::Point& p : set->points) {
                    if (p.graph.empty()) continue;
                    const auto g = graphPoint(e, p.graph);
                    CHECK(g.has_value());
                    if (!g) continue;
                    maxErr = std::max(maxErr, dist(*g, p.p) / 1000);
                    ++checked;
                }
                for (const dy::Line& l : set->lines) {
                    const auto ga = graphPoint(e, l.from), gb = graphPoint(e, l.to);
                    CHECK(ga && gb);
                    if (ga && gb) maxErr = std::max(maxErr, std::max(dist(*ga, l.a), dist(*gb, l.b)) / 1000);
                }
                // every crossing on its lines (at least two)
                for (const dy::Point& p : set->points) {
                    if (p.kind != "crossing") continue;
                    if (p.lines.size() < 2) ++worst;
                }
                // names unique
                std::set<std::string> names;
                for (const dy::Line& l : set->lines) CHECK(names.insert(l.name).second);
                for (const dy::Point& p : set->points) CHECK(names.insert(p.name).second);
            }
    std::printf("  %d sets, %d points checked against the graph, worst %.2e of the width; crossings on fewer than two lines: %d\n", sets, checked, maxErr, worst);
    CHECK(sets == 14 * 10 * 2);
    CHECK(maxErr < 1e-9);
    CHECK(worst == 0);
}

// The eyes, the reciprocals and the rebates are where the geometry says, and follow the root and the frame.
TEST(dynamic_48d_eyes_rebates)
{
    for (const char* root : {"phi", "root2", "root5", "3:2"}) {
        const dy::Set s = make(root, "basic");
        const double r = s.spec.ratio, W = s.W, H = s.H;
        const double t = r * r / (r * r + 1);  // the eye toward UR: t along the diagonal
        const dy::Point* e = s.point("eye_UR");
        CHECK(e && std::fabs(e->p.x - t * W) < 1e-9 && std::fabs(e->p.y - t * H) < 1e-9);
        const dy::Point* ell = s.point("eye_LL");
        CHECK(ell && std::fabs(ell->p.x - (1 - t) * W) < 1e-9 && std::fabs(ell->p.y - (1 - t) * H) < 1e-9);
        // the reciprocal from LR is perpendicular to the diagonal and cuts off the reciprocal rectangle (H / r wide)
        const dy::Line* rec = s.line("recip_LR");
        CHECK(rec && !rec->extra);
        if (rec) CHECK(std::fabs((rec->b.x - rec->a.x) * W + (rec->b.y - rec->a.y) * H) < 1e-6);
        const dy::SubRect* rl = s.rect("reciprocal_R");
        CHECK(rl && std::fabs((rl->x1 - rl->x0) - H / r) < 1e-9);
        if (rl) std::printf("  %s reciprocal_R %.12g..%.12g (W %.12g H %.12g r %.12g) %s\n", root, rl->x0, rl->x1, W, H, r, s.rect("reciprocal_R")->left.c_str());
        // its shape: the whole's, turned
        if (rl) CHECK(std::fabs((rl->y1 - rl->y0) / (rl->x1 - rl->x0) - r) < 1e-9);
    }
    // rebated squares on root 5: the squares H wide; between them a gap (2H < W)
    const dy::Set r5 = make("root5", "rebated");
    CHECK(r5.line("rebate_L") && std::fabs(r5.line("rebate_L")->a.x - r5.H) < 1e-9);
    CHECK(r5.line("rebate_R") && std::fabs(r5.line("rebate_R")->a.x - (r5.W - r5.H)) < 1e-9);
    CHECK(r5.rect("between") && !r5.rect("overlap"));
    // root 5 less a square is two golden reciprocals: rest_L is (sqrt5 - 1) : 1 = 2 / phi
    const dy::SubRect* rest = r5.rect("rest_L");
    CHECK(rest && std::fabs((rest->x1 - rest->x0) / (rest->y1 - rest->y0) - 2 / kPhi) < 1e-9);
    // on phi the squares overlap
    const dy::Set ph = make("phi", "rebated");
    CHECK(ph.rect("overlap") && ph.line("ov_d1") && ph.line("ov_d2"));
    // upright: the rebates are level
    const dy::Set up = make("root2", "rebated", {}, 600, true);
    CHECK(up.line("rebate_B") && std::fabs(up.line("rebate_B")->a.y - up.W) < 1e-9 && up.rect("square_T"));
    // MAD names: fractions reduced, a line one element whoever draws it
    const dy::Set mad = make("phi", "mad", {}, 1000, false, 4);
    CHECK(mad.line("LL_top_1_4") && mad.line("LL_top_1_2") && mad.line("UR_bottom_3_4") && !mad.line("LL_top_2_4"));
    CHECK(mad.line("v_1_2") && mad.line("h_3_4"));
    const dy::Set theme = make("phi", "theme", {}, 1000, false, 4);
    CHECK(theme.line("LL_top_1_4"));  // the same family (the user's tool draws the same lines)
    // the root changed in the graph: everything follows
    dy::Set g = make("phi", "basic", "eye_UR");
    tracery::Graph graph = g.graph;
    CHECK(tracery::setRoot(graph, "r", "2.2360679775"));
    CHECK(tracery::setRoot(graph, "W", "2000"));
    const tracery::Evaluation e = tracery::evaluate(graph);
    CHECK(e.ok());
    const auto eye = graphPoint(e, "eye_UR");
    const double r = 2.2360679775, t = r * r / (r * r + 1);
    CHECK(eye && std::fabs(eye->x - t * 2000) < 1e-6 && std::fabs(eye->y - t * 2000 / r) < 1e-6);
}

// Whirling squares: on phi each square phi times smaller, the remainder holding the eye, the arcs one spiral (each
// starts where the one before ended, tangent there); on root 2 the honest note.
TEST(dynamic_48d_whirling)
{
    for (const char* eye : {"UR", "UL", "LR", "LL"}) {
        dy::Spec sp;
        sp.root = "phi", sp.armature = "whirling", sp.n = 10, sp.eye = eye, sp.width = 1618.0339887;
        std::string why;
        auto s = dy::build(sp, "W", &why);
        CHECK(s.has_value());
        if (!s) continue;
        CHECK(s->arcs.size() == 10);
        const dy::Point* E = s->point(std::string("eye_") + eye);
        CHECK(E);
        double side = 0;
        int joined = 0, tangent = 0;
        for (size_t k = 0; k < s->arcs.size(); ++k) {
            const dy::Arc& a = s->arcs[k];
            CHECK(std::fabs(std::fabs(a.sweep) - ON_PI / 2) < 1e-9);  // quarter arcs
            if (k > 0) {
                CHECK(std::fabs(a.r * kPhi - side) < 1e-6 * side);  // each square 1/phi of the one before
                const dy::Arc& b = s->arcs[k - 1];
                const tracery::Vec2 end{b.c.x + b.r * std::cos(b.a0 + b.sweep), b.c.y + b.r * std::sin(b.a0 + b.sweep)};
                const tracery::Vec2 start{a.c.x + a.r * std::cos(a.a0), a.c.y + a.r * std::sin(a.a0)};
                joined += dist(end, start) < 1e-6;
                // tangent: both centres on the radius through the joint
                const double c1 = (end.x - b.c.x) * (start.y - a.c.y) - (end.y - b.c.y) * (start.x - a.c.x);
                tangent += std::fabs(c1) < 1e-6 * b.r * a.r;
                // the turn keeps its sense
                CHECK((a.sweep > 0) == (b.sweep > 0));
            }
            side = a.r;
        }
        CHECK(joined == 9 && tangent == 9);
        // the last remainder holds the eye and is small
        const dy::SubRect* last = s->rect("wrest10");
        CHECK(last && E);
        if (last && E) {
            CHECK(E->p.x >= last->x0 - 1e-9 && E->p.x <= last->x1 + 1e-9 && E->p.y >= last->y0 - 1e-9 && E->p.y <= last->y1 + 1e-9);
            CHECK(last->x1 - last->x0 < 0.01 * s->W);
        }
        CHECK(s->notes.empty());
        const tracery::Evaluation ev = tracery::evaluate(s->graph);
        CHECK(ev.ok());
        // the graph's arcs are exact rational arcs, the same as the catalogue's
        int arcs = 0;
        for (const tracery::ProductResult& p : ev.products)
            if (p.name.rfind("warc", 0) == 0)
                for (const tracery::ProductCurve& c : p.curves) {
                    ++arcs;
                    const ON_NurbsCurve nc = tracery::toNurbs(s->graph, c);
                    CHECK(nc.IsRational() || nc.Order() == 3);
                    CHECK(std::fabs(c.r - s->arc(p.name)->r) < 1e-9);
                }
        CHECK(arcs == 10);
    }
    // root 2: the squares do not whirl round the eye, and the report says so
    const dy::Set r2 = make("root2", "whirling", {}, 1000, false, 8);
    bool said = false;
    for (const std::string& n : r2.notes) said = said || n.find("do not whirl") != std::string::npos || n.find("one spiral only for phi") != std::string::npos;
    CHECK(said);
    writeOut("whirl_phi.svg", diagramSvg(dy::sheet(make("phi", "whirling", "warc*,eye_UR,wcut1,wcut2", 1618, false, 8))));
}

// Picks: names, aliases, A&B, globs, groups, corner:, side:, rect:, "-"; picked crossings become meet steps; the rest
// faint, or gone with show=picked.
TEST(dynamic_48d_picks)
{
    dy::Set s = make("root5", "rebated", "square_R, rest_L.eye_UR, LL_UR&recip_LR, sqR_*, -sqR_d2, corner:UL, nothing_here");
    CHECK(s.isPicked("square_R") && s.isPicked("sqR_d1") && !s.isPicked("sqR_d2"));
    CHECK(s.isPicked("rest_L.eye_UR"));
    CHECK(s.isPicked("UL_LR") || s.isPicked("sqL_d2"));  // corner:UL gives the lines from UL
    CHECK(s.pickNotes.size() == 1 && s.pickNotes[0].find("nothing_here") != std::string::npos);
    // LL_UR & recip_LR is the eye toward UR (the reciprocal is an extra line here, met anyway)
    const dy::Point* e = s.point("eye_UR");
    bool eyePicked = false;
    for (const std::string& n : s.picked)
        if (const dy::Point* p = s.point(n)) eyePicked = eyePicked || (e && dist(p->p, e->p) < 1e-9);
    CHECK(eyePicked);
    // the graph: picked points have steps and rings, the picked rectangle its outline, the rest faint
    const tracery::Evaluation ev = tracery::evaluate(s.graph);
    CHECK(ev.ok());
    int rings = 0, picked = 0, faint = 0;
    for (const auto& [n, role] : s.role) rings += role == "mark", picked += role == "picked", faint += role == "faint";
    CHECK(rings == 2 && picked >= 4 + 2 && faint > 5);
    const dy::Point* rest = s.point("rest_L.eye_UR");
    CHECK(rest && !rest->graph.empty());
    if (rest) {
        const auto g = graphPoint(ev, rest->graph);
        CHECK(g && dist(*g, rest->p) < 1e-9);
        // rest_L of root 5 is a 2/phi rectangle: its eye at t = r^2 / (r^2 + 1) along its diagonal
        const dy::SubRect* r = s.rect("rest_L");
        const double rr = (r->x1 - r->x0) / (r->y1 - r->y0), t = rr * rr / (rr * rr + 1);
        CHECK(std::fabs(rest->p.x - (r->x0 + t * (r->x1 - r->x0))) < 1e-9 && std::fabs(rest->p.y - t * (r->y1 - r->y0)) < 1e-9);
    }
    // a crossing picked by name: a meet step
    dy::Set m = make("phi", "mad", "x_LL_UR__UL_right_1_2", 1000, false, 4);
    if (m.picked.empty()) {
        // the name differs when another line is first through it: pick by A&B
        m = make("phi", "mad", "LL_UR&UL_right_1_2", 1000, false, 4);
    }
    CHECK(m.picked.size() == 1);
    if (!m.picked.empty()) {
        const dy::Point* p = m.point(m.picked[0]);
        CHECK(p && p->step.rfind("meet ", 0) == 0);
        const auto g = graphPoint(tracery::evaluate(m.graph), p->graph);
        CHECK(g && dist(*g, p->p) < 1e-9);
    }
    // groups and side
    const dy::Set w = make("phi", "whirling", "spiral, eyes", 1000, false, 6);
    CHECK(std::count_if(w.picked.begin(), w.picked.end(), [](const std::string& n) { return n.rfind("warc", 0) == 0; }) == 6);
    CHECK(std::count_if(w.picked.begin(), w.picked.end(), [](const std::string& n) { return n.rfind("eye_", 0) == 0; }) == 4);
    const dy::Set left = make("phi", "mad", "side:left", 1000, false, 4);
    for (const std::string& n : left.picked)
        if (const dy::Line* l = left.line(n)) CHECK(l->a.x <= left.W / 2 + 1e-9 && l->b.x <= left.W / 2 + 1e-9);
    // show=picked: only the picked lines and the frame are products
    dy::Spec sp;
    sp.root = "phi", sp.armature = "mad", sp.pick = "LL_top_1_4,eye_UR", sp.show = "picked";
    auto only = dy::build(sp, "T");
    CHECK(only);
    if (only) {
        int lines = 0;
        for (const tracery::Product& p : only->graph.products) lines += p.kind == "segment";
        CHECK(lines == 1 + 4);
    }
}

// Crop: half an armature, the lines cut at the crop's edge by meet steps; one corner's fan.
TEST(dynamic_48d_crop)
{
    const dy::Set s = make("phi", "mad", {}, 1000, false, 4, "left");
    CHECK(s.cx1 == 0.5);
    int cut = 0;
    for (const dy::Line& l : s.lines) {
        CHECK(l.a.x <= s.W / 2 + 1e-9 && l.b.x <= s.W / 2 + 1e-9);
        cut += l.to.find("_c1") != std::string::npos || l.from.find("_c0") != std::string::npos;
    }
    CHECK(cut > 4);
    CHECK(s.line("crop_right"));
    for (const dy::Point& p : s.points) CHECK(p.p.x <= s.W / 2 + 1e-9);
    const tracery::Evaluation e = tracery::evaluate(s.graph);
    CHECK(e.ok());
    // the frame changed: the cut ends follow
    tracery::Graph g = s.graph;
    CHECK(tracery::setRoot(g, "W", "3000"));
    const tracery::Evaluation e2 = tracery::evaluate(g);
    CHECK(e2.ok());
    for (const dy::Line& l : s.lines)
        if (l.to.find("_c1") != std::string::npos) {
            const auto p = graphPoint(e2, l.to);
            CHECK(p && std::fabs(p->x - 1500) < 1e-6);
        }
    // a corner's fan only, the rest left out
    const dy::Set fan = make("phi", "mad", "corner:LL", 1000, false, 6);
    CHECK(fan.picked.size() >= 10);
    for (const std::string& n : fan.picked)
        if (const dy::Line* l = fan.line(n)) CHECK(l->from == "LL" || l->to == "LL");
    writeOut("crop_left.svg", diagramSvg(dy::sheet(make("phi", "mad", "corner:LL,eyes", 1000, false, 4, "left"))));
}

// The reverse reading: a facade made on the phi whirling squares (an entrance on the eye, windows on the cuts) is well
// beyond chance there; random layouts mostly are not.
TEST(dynamic_48d_analysis)
{
    const double W = 16180.339887, H = 10000;
    pr::Layout l;
    l.rects.push_back({"outline", "outline", 0, 0, W, H});
    // the whirling squares round eye_LR (cut from the left first, then the top ...)
    const dy::Set s = make("phi", "whirling", {}, W, false, 6);
    dy::Spec sp;
    sp.root = "phi", sp.armature = "whirling", sp.width = W, sp.eye = "LR", sp.n = 6;
    const auto ws = dy::build(sp, "A");
    CHECK(ws);
    if (!ws) return;
    const dy::Point* eye = ws->point("eye_LR");
    const dy::SubRect* q1 = ws->rect("wsq1");
    const dy::SubRect* q2 = ws->rect("wsq2");
    CHECK(eye && q1 && q2);
    if (!eye || !q1 || !q2) return;
    // an entrance (a door) centred on the eye, a tall window filling square 2's width, a block on square 1
    l.rects.push_back({"door", "opening", eye->p.x - 600, eye->p.y - 1100, eye->p.x + 600, eye->p.y + 1100});
    l.rects.push_back({"hall", "part", q1->x0 + 800, q1->y0 + 800, q1->x1, q1->y1 - 800});
    l.rects.push_back({"win", "opening", q2->x0, q2->y0 + 1000, q2->x1, q2->y1 - 1000});
    l.points.push_back({"entrance", eye->p.x, eye->p.y});
    dy::AnalyzeOptions o;
    o.trials = 200;
    const dy::Analysis a = dy::analyze(l, o);
    CHECK(a.ok);
    if (!a.ok) {
        std::printf("  %s\n", a.why.c_str());
        return;
    }
    std::printf("%s\n", dy::reportText(a).c_str());
    CHECK(a.root == "φ");
    const dy::ArmatureResult* wr = nullptr;
    for (const dy::ArmatureResult& r : a.armatures)
        if (r.armature == "whirling") wr = &r;
    CHECK(wr && wr->verdict == "well beyond chance" && wr->eye == "LR");
    bool onEye = false;
    if (wr)
        for (const dy::Hit& h : wr->hits) onEye = onEye || (h.what == "point entrance" && h.element == "eye_LR" && h.text.find("right of centre") != std::string::npos);
    CHECK(onEye);
    CHECK(a.armatures.front().armature == "whirling");
    writeOut("analysis.svg", diagramSvg(dy::analysisSheet(a)));
    writeOut("analysis.txt", dy::reportText(a, 20) + "\n" + json::write(dy::analysisJson(a), 1));
    // random layouts of three parts and a point: the whirl is seldom beyond chance
    std::mt19937 rng(9);
    std::uniform_real_distribution<double> u(0, 1);
    int beyond = 0;
    for (int k = 0; k < 10; ++k) {
        pr::Layout r;
        r.rects.push_back({"outline", "outline", 0, 0, W, H});
        for (int i = 0; i < 3; ++i) {
            const double w = 800 + 3000 * u(rng), h = 800 + 4000 * u(rng);
            const double x = u(rng) * (W - w), y = u(rng) * (H - h);
            r.rects.push_back({"p" + std::to_string(i), "part", x, y, x + w, y + h});
        }
        r.points.push_back({"p", u(rng) * W, u(rng) * H});
        dy::AnalyzeOptions ro;
        ro.trials = 100, ro.armatures = {"whirling"};
        const dy::Analysis ra = dy::analyze(r, ro);
        CHECK(ra.ok);
        beyond += ra.ok && ra.armatures.front().verdict == "well beyond chance";
    }
    std::printf("  random layouts well beyond chance on the whirl: %d of 10\n", beyond);
    CHECK(beyond <= 2);
}

TEST(dynamic_48d_compose)
{
    // a 1600 x 900 picture, a phi frame in it (900 high, 1456 wide, centred), the eye toward UR
    const dy::Composition c = dy::compose("phi", "whirling", "eye_UR", 1600, 900);
    CHECK(c.ok);
    const double fw = 900 * kPhi, t = kPhi * kPhi / (kPhi * kPhi + 1);
    CHECK(std::fabs(c.frameW - fw) < 1e-6 && std::fabs(c.frameH - 900) < 1e-6 && std::fabs(c.frameX - (1600 - fw) / 2) < 1e-6 && std::fabs(c.frameY) < 1e-9);
    CHECK(std::fabs(c.u - t) < 1e-9 && std::fabs(c.v - t) < 1e-9);
    CHECK(std::fabs(c.px - (c.frameX + t * fw)) < 1e-6 && std::fabs(c.py - (1 - t) * 900) < 1e-6);
    // the picture's own ratio, u,v fractions, an unknown name
    const dy::Composition own = dy::compose("auto", "basic", "0.25,0.75", 1000, 500);
    CHECK(own.ok && own.frameW == 1000 && own.frameH == 500 && std::fabs(own.px - 250) < 1e-9 && std::fabs(own.py - 125) < 1e-9);
    CHECK(!dy::compose("phi", "basic", "no_such_point", 1000, 500).ok);
    // upright picture: the root's long side upright
    const dy::Composition up = dy::compose("root2", "basic", "centre", 600, 1000);
    CHECK(up.ok && std::fabs(up.frameH / up.frameW - std::sqrt(2.0)) < 1e-9);
}

// The drawing: the user's grammar (no dashes; red only for what is picked, on the overlay and the marks).
TEST(dynamic_48d_sheet)
{
    const dy::Set s = make("root2", "mad", "LL_top_1_4,LL_top_1_2,eye_UR,cell_2_3", 1000, false, 4);
    const DiagramSheet sh = dy::sheet(s);
    CHECK(sh.tiles.size() == 1);
    const DiagramColor op = DiagramColor::parse("#E8472B");
    int red = 0;
    for (const DiagramItem& it : sh.tiles[0].items) {
        CHECK(it.dash.empty());
        const bool isRed = (it.stroke && it.strokeColor == op) || (it.kind == DiagramItem::Kind::Text && it.fillColor == op);
        if (isRed && it.kind != DiagramItem::Kind::Text) {
            CHECK(it.layer == "overlay" || it.layer == "mark");
            ++red;
        }
    }
    CHECK(red >= 4);
    const std::string svg = diagramSvg(sh);
    CHECK(svg.find("stroke-dasharray") == std::string::npos);
    writeOut("mad_root2.svg", svg);
    for (const char* arm : {"basic", "rebated", "whirling", "mad", "stacked", "side_by_side", "overlapping_mad", "theme", "reciprocals", "overlapping"})
        for (const char* root : {"phi", "root2", "root5"}) {
            const std::string pick = std::string(arm) == "whirling" ? "spiral,eye_UR" : std::string(arm) == "rebated" ? "rebates,square_R,eyes" : "diagonals,eyes";
            writeOut(std::string("arm_") + root + "_" + arm + ".svg", diagramSvg(dy::sheet(make(root, arm, pick, 1000, false, std::string(arm) == "whirling" ? 8 : 0))));
        }
}

// The command: Mode=Generate System=dynamic puts the graph in (picked red, the rest faint), JSON names everything; Analyze
// with Systems=dynamic reads the armatures; run_code's dn.proportions ops; the node.
TEST(dynamic_48d_command_script_node)
{
    Document doc;
    CommandRunner run(doc);
    std::vector<std::string> said;
    run.onMessage([&](const std::string& m) { said.push_back(m); });
    run.holdOptions({{"Mode", "Generate"}, {"System", "dynamic"}, {"Root", "root5"}, {"Armature", "rebated"}, {"Pick", "square_R,rest_L.eye_UR,rebate_R"},
                     {"Width", "22360.679775"}, {"Height", "Auto"}, {"Diagram", "No"}, {"Output", "Text"}});
    CHECK(run.start("Proportions"));
    CHECK(!run.active());
    const auto graphs = tracery::graphNames(doc);
    CHECK(graphs.size() == 1 && graphs[0] == "Armature1");
    if (graphs.size() != 1 || graphs[0] != "Armature1") {
        for (const std::string& g : graphs) std::printf("    graph %s\n", g.c_str());
        for (const std::string& m : said) std::printf("    | %s\n", m.substr(0, 400).c_str());
        std::fflush(stdout);
    }
    int red = 0, faint = 0;
    for (const auto& [id, key] : tracery::productObjects(doc, "Armature1"))
        if (const Object* o = doc.find(id)) {
            const ON_Color c = o->color;
            red += c == ON_Color(232, 71, 43);
            faint += c == ON_Color(128, 131, 136);
            const ON_BoundingBox b = o->geometry->BoundingBox();
            CHECK(std::fabs(b.m_min.y) < 1e-6);  // the front view: x, z
        }
    CHECK(red >= 4 + 1 + 1 && faint > 4);
    bool told = false;
    for (const std::string& m : said) told = told || (m.find("rest_L.eye_UR") != std::string::npos && m.find("Armature1") != std::string::npos);
    CHECK(told);
    // its height came from the root
    bool tall = false;
    for (const auto& [id, key] : tracery::productObjects(doc, "Armature1"))
        if (const Object* o = doc.find(id)) tall = tall || std::fabs(o->geometry->BoundingBox().m_max.z - 10000) < 1e-3;
    CHECK(tall);
    // JSON out
    said.clear();
    run.holdOptions({{"Mode", "Generate"}, {"System", "dynamic"}, {"Root", "phi"}, {"Armature", "whirling"}, {"N", "6"}, {"Eye", "LL"}, {"Pick", "spiral,eye_LL"},
                     {"Output", "Json"}, {"Width", "16180"}});
    CHECK(run.start("Proportions"));
    std::string jt;
    for (const std::string& m : said)
        if (!m.empty() && m[0] == '{') jt = m;
    auto j = json::parse(jt);
    CHECK(j && j->str("armature") == "whirling" && j->get("arcs") && j->get("arcs")->items.size() == 6);
    if (j) CHECK(j->get("picked") && j->get("picked")->items.size() == 7);
    // Analyze with Systems=dynamic: the armature section
    said.clear();
    run.holdOptions({{"Mode", "Analyze"}, {"Systems", "dynamic"}, {"Armature", "whirling,rebated"}, {"Root", "Auto"},
                     {"Rects", "outline:0,0,16180,10000;opening:9500,6000,10500,8000;point:10000,7236"}, {"Trials", "40"}, {"Output", "Json"},
                     {"Draw", "Yes"}, {"Diagram", "No"}});
    CHECK(run.start("Proportions"));
    CHECK(!run.active());
    jt.clear();
    for (const std::string& m : said)
        if (!m.empty() && m[0] == '{') jt = m;
    j = json::parse(jt);
    CHECK(j && j->get("dynamic") && j->get("dynamic")->get("armatures") && j->get("dynamic")->get("armatures")->items.size() == 2);
    // put the remembered settings back for later tests
    run.holdOptions({{"Mode", "Analyze"}, {"Systems", "All"}, {"Output", "Text"}, {"Trials", "200"}, {"Draw", "Yes"}, {"Diagram", "Show"}, {"System", "golden"},
                     {"Width", "Auto"}, {"Root", "Auto"}, {"Armature", "basic"}, {"N", "4"}, {"Eye", "UR"}});
    run.start("Proportions");
    run.input(Input::escape());

    // run_code's ops
    Document d2;
    json::Value args = json::Value::object();
    args.set("root", json::Value::string("root2"));
    args.set("armature", json::Value::string("mad"));
    args.set("mad", json::Value::number(4));
    args.set("pick", json::Value::string("eye_UR,LL_top_1_4"));
    const json::Value cat = pr::scriptCall(d2, "dynamic", args);
    CHECK(cat.flag("ok") && cat.get("lines") && cat.get("picked")->items.size() == 2 && d2.objects().empty());
    args.set("system", json::Value::string("dynamic"));
    const json::Value gen = pr::scriptCall(d2, "generate", args);
    CHECK(gen.flag("ok") && gen.str("graph") == "Armature1" && !d2.objects().empty());
    CHECK(pr::scriptWrites("generate", args) && !pr::scriptWrites("dynamic", args));
    const json::Value lst = pr::scriptCall(d2, "armatures", json::Value::object());
    CHECK(lst.get("roots") && lst.get("roots")->items.size() == 14 && lst.get("armatures")->items.size() == 10);
    json::Value ca = json::Value::object();
    ca.set("root", json::Value::string("phi")), ca.set("at", json::Value::string("eye_UR")), ca.set("width", json::Value::number(1600)), ca.set("height", json::Value::number(900));
    const json::Value comp = pr::scriptCall(d2, "compose", ca);
    CHECK(comp.flag("ok") && comp.get("pixel") && comp.get("frame"));

    // the node: System dynamic, Root, Armature, Pick, Options
    using namespace dn::nodes;
    Graph g;
    const NodeId lines = g.add("proportion.lines");
    g.setValue(lines, "System", {Value::text("dynamic")});
    g.setValue(lines, "Root", {Value::text("phi")});
    g.setValue(lines, "Armature", {Value::text("whirling")});
    g.setValue(lines, "Pick", {Value::text("spiral,eye_UR")});
    g.setValue(lines, "Options", {Value::text("n=5 eye=UR")});
    Evaluator ev(g);
    EvalContext ctx;
    Document model;
    ctx.model = &model;
    ev.runAll(ctx);
    const NodeState* st = g.state(lines);
    CHECK(st && st->error.empty());
    if (st && st->error.empty()) {
        const NodeKind* k = findKind("proportion.lines");
        auto out = [&](const std::string& n) -> const std::vector<Value>* {
            for (size_t i = 0; i < k->outputs.size(); ++i)
                if (k->outputs[i].name == n && i < st->outputs.size()) return &st->outputs[i];
            return nullptr;
        };
        CHECK(out("Picked") && out("Picked")->size() == 5);
        CHECK(out("Points") && out("Points")->size() == 1);
        CHECK(out("Names") && out("Names")->size() == 6);
        CHECK(out("Frame") && out("Frame")->size() == 4);
    }
    if (st && !st->error.empty()) std::printf("  node: %s\n", st->error.c_str());
}

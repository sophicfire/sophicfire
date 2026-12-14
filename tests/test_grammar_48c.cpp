// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 48C (docs/commands/grammar.md): the shape grammar engine. The library passes its schema check and bad grammars
// are told why; a seed gives the same derivation every time; the ice-ray grammar makes no slivers and keeps its angle
// and area rules; its skeleton gives closed, separate bars with 47C/47D's trimBars and Frame cut (one opening per
// piece); stepping, undoing and replaying (also from JSON) give the same shapes; card 47C's recursive fill and card
// 45B's lot split written as grammars give what the originals give; the commands, run_code's calls and the guide.
//
// DNURBS_GRAMMAR_OUT=<folder> writes drawings (SVG) there.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <set>
#include <string>

#include "core/Command.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Grammar.h"
#include "core/GrammarDoc.h"
#include "core/TraceryMotifs.h"
#include "core/UrbanPlan.h"
#include "testing.h"

using namespace dn;
namespace gr = dn::grammar;
using gr::Vec2;

namespace {

constexpr double kPi = 3.14159265358979323846;

void writeOut(const std::string& name, const std::string& text)
{
    const char* dir = std::getenv("DNURBS_GRAMMAR_OUT");
    if (!dir || !*dir) return;
    std::ofstream f(std::string(dir) + "/" + name);
    f << text;
}

gr::State startOrDie(const std::string& id, std::map<std::string, std::string> params = {}, long long seed = 1)
{
    const gr::Grammar* g = gr::findGrammar(id);
    CHECK(g != nullptr);
    std::string why;
    auto s = gr::begin(*g, params, seed, &why);
    if (!s) std::printf("  begin %s: %s\n", id.c_str(), why.c_str());
    CHECK(s.has_value());
    return s ? *s : gr::State{};
}

double lineAngle(Vec2 a, Vec2 b)
{
    const double c = std::fabs(a.x * b.x + a.y * b.y) / (std::hypot(a.x, a.y) * std::hypot(b.x, b.y));
    return std::acos(std::min(1.0, c)) * 180 / kPi;
}

double ringArea(const std::vector<Vec2>& r)
{
    double a = 0;
    for (size_t i = 0; i < r.size(); ++i) a += r[i].x * r[(i + 1) % r.size()].y - r[(i + 1) % r.size()].x * r[i].y;
    return a / 2;
}

double ringWidth(const std::vector<Vec2>& r)
{
    double w = 1e300;
    for (size_t i = 0; i < r.size(); ++i) {
        const Vec2 a = r[i], b = r[(i + 1) % r.size()];
        const double L = std::hypot(b.x - a.x, b.y - a.y);
        double far = 0;
        for (const Vec2& p : r) far = std::max(far, std::fabs((b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x)) / L);
        w = std::min(w, far);
    }
    return w;
}

json::Value parseOrDie(const std::string& text)
{
    auto v = json::parse(text);
    CHECK(v.has_value());
    return v ? *v : json::Value::object();
}

}  // namespace

// The library reads and passes its check; bad grammars are told what is wrong.
TEST(grammar_48c_schema)
{
    for (const auto& [file, problems] : gr::libraryProblems())
        for (const std::string& p : problems) std::printf("  data/grammars/%s.json: %s\n", file.c_str(), p.c_str());
    CHECK(gr::libraryProblems().empty());
    CHECK(gr::library().size() >= 4);
    CHECK(gr::findGrammar("ice-ray") && gr::findGrammar("冰裂纹") == gr::findGrammar("ice-ray"));
    CHECK(gr::findGrammar("tangent-fill") && gr::findGrammar("lot-split") && gr::findGrammar("tripartite"));
    CHECK(gr::findGrammar("nothing-like-it") == nullptr);

    const std::string good = R"({"id": "t", "name": "T", "params": [{"name": "W", "value": 10}],
        "axiom": [{"kind": "rectangle", "label": "a", "x0": 0, "y0": 0, "x1": "W", "y1": 5}],
        "rules": [{"name": "r", "label": "a", "op": "divide", "params": {"ratios": [1, 1], "axis": "x"}, "out": ["b"]}]})";
    CHECK(gr::validateGrammar(parseOrDie(good)).empty());
    auto bad = [&](const std::string& from, const std::string& to, const std::string& said) {
        std::string t = good;
        const size_t at = t.find(from);
        CHECK(at != std::string::npos);
        if (at == std::string::npos) return;
        t.replace(at, from.size(), to);
        const auto p = gr::validateGrammar(parseOrDie(t));
        bool found = false;
        for (const std::string& x : p) found = found || x.find(said) != std::string::npos;
        if (!found) {
            std::printf("  expected \"%s\" for %s -> %s; got:", said.c_str(), from.c_str(), to.c_str());
            for (const std::string& x : p) std::printf(" [%s]", x.c_str());
            std::printf("\n");
        }
        CHECK(found);
        std::string why;
        CHECK(!gr::grammarFromJson(parseOrDie(t), &why) && !why.empty());
    };
    bad("\"id\": \"t\"", "\"id\": \"T x\"", "id:");
    bad("\"id\": \"t\", ", "", "id: missing");
    bad("\"op\": \"divide\"", "\"op\": \"explode\"", "is not one of");
    bad("\"out\": [\"b\"]", "\"out\": []", "at least one label");
    bad("\"name\": \"r\", \"label\": \"a\", \"op\": \"divide\"", "\"name\": \"r\", \"label\": \"a\", \"op\": \"crack\"", "crack makes 2");
    bad("\"label\": \"a\", \"op\"", "\"label\": \"a\", \"when\": [\"area big\"], \"op\"", "not a comparison");
    bad("\"label\": \"a\", \"op\"", "\"label\": \"a\", \"when\": [\"area > H*2\"], \"op\"", "'H' is not a parameter");
    bad("\"axis\": \"x\"", "\"axis\": \"x\", \"tries\": 3", "divide takes");
    bad("\"params\": [{", "\"colour\": 1, \"params\": [{", "colour: no such key");
    bad("\"kind\": \"rectangle\"", "\"kind\": \"blob\"", "is not rectangle");
    bad("\"x1\": \"W\"", "\"x1\": \"Q\"", "'Q' is not a parameter");
    bad("\"rules\": [{", "\"order\": \"random\", \"rules\": [{", "order:");
    bad("\"rules\": [{\"name\": \"r\"", "\"rules\": [{\"name\": \"r\", \"weight\": -1", "weight");
    bad("\"axiom\": [{", "\"axiom\": [{\"kind\": \"gap\", \"label\": \"g\", \"sides\": [\"x\", \"y\", \"z\"]}, {", "not an earlier circle");
    {  // a rule named twice
        std::string t = good;
        t.replace(t.find("\"out\": [\"b\"]}]"), std::string("\"out\": [\"b\"]}]").size(),
                  "\"out\": [\"b\"]}, {\"name\": \"r\", \"label\": \"b\", \"op\": \"relabel\", \"out\": [\"c\"]}]");
        const auto p = gr::validateGrammar(parseOrDie(t));
        CHECK(!p.empty() && p.front().find("given twice") != std::string::npos);
    }
    CHECK(!gr::validateGrammar(parseOrDie("[1, 2]")).empty());
    // a parameter that does not work out, a parameter that is not there
    std::string why;
    CHECK(!gr::begin(*gr::findGrammar("ice-ray"), {{"size", "1/0"}}, 1, &why) && why.find("size") != std::string::npos);
    CHECK(!gr::begin(*gr::findGrammar("ice-ray"), {{"colour", "1"}}, 1, &why) && why.find("colour") != std::string::npos);
    // every operation is described
    for (const gr::OpInfo& o : gr::ops()) CHECK(gr::opInfo(o.name) == &o && std::string(o.summary).size() > 20);
}

// The same grammar, seed and parameters: the same derivation; another seed: another.
TEST(grammar_48c_determinism)
{
    gr::State a = startOrDie("ice-ray", {}, 7), b = startOrDie("ice-ray", {}, 7), c = startOrDie("ice-ray", {}, 8);
    gr::run(a, 0), gr::run(b, 0), gr::run(c, 0);
    std::string why;
    CHECK(gr::sameShapes(a, b, 0, &why));
    CHECK(a.derivation.size() == b.derivation.size());
    CHECK(json::write(gr::stateJson(a, false)) == json::write(gr::stateJson(b, false)));
    CHECK(!gr::sameShapes(a, c, 1e-6));
    CHECK(a.derivation.size() > 20);
    // stepping one at a time is running
    gr::State d = startOrDie("ice-ray", {}, 7);
    int n = 0;
    while (gr::step(d).applied) ++n;
    CHECK(n == int(a.derivation.size()));
    CHECK(gr::sameShapes(a, d, 0));
    // a rule's random number per shape (u) and the rule's draw are the same across runs too
    gr::State f1 = startOrDie("tangent-fill", {{"n", "5"}, {"levels", "3"}}, 3), f2 = startOrDie("tangent-fill", {{"n", "5"}, {"levels", "3"}}, 3);
    gr::run(f1, 0), gr::run(f2, 0);
    CHECK(gr::sameShapes(f1, f2, 0));
}

// The ice-ray rules hold: no slivers, every piece at least the least area and width; every cut lands at no sharper
// than `angle` and no squarer than 90 - `square`; not near parallel to the other sides of what it cut; joints apart;
// the areas add up; the pieces end about the size asked for. A cut made with the soft rules eased (chosen.relaxed = k)
// keeps to them eased: k fifths off the gap, parallel, square and balance, 6% per pass off the angle; nearly all are strict.
TEST(grammar_48c_ice_ray_rules)
{
    int pieces = 0, cuts = 0, runs = 0, stuck = 0, relaxed = 0, outside = 0;
    double worstAspect = 0;
    double minAreaSeen = 1e300, minWidthSeen = 1e300, minAngleSeen = 90, maxAngleSeen = 0, minSideAngle = 90, minJoint = 1e300;
    std::set<int> sides;
    for (long long seed = 1; seed <= 24; ++seed)
        for (const auto& [W, H, size] : std::vector<std::tuple<double, double, double>>{{600, 900, 120}, {800, 500, 90}, {400, 400, 150}}) {
            gr::State s = startOrDie("ice-ray", {{"W", std::to_string(W)}, {"H", std::to_string(H)}, {"size", std::to_string(size)}}, seed);
            gr::run(s, 0);
            ++runs;
            double total = 0;
            for (const gr::Shape* x : gr::leaves(s)) {
                const double a = std::fabs(ringArea(x->pts));
                total += a;
                ++pieces;
                sides.insert(int(x->pts.size()));
                if (x->depth > 0) {
                    minAreaSeen = std::min(minAreaSeen, a / (size * size));
                    minWidthSeen = std::min(minWidthSeen, ringWidth(x->pts) / size);
                    std::vector<urban::Pt> r;
                    for (const Vec2& q : x->pts) r.emplace_back(q.x, q.y);
                    worstAspect = std::max(worstAspect, 2 * urban::orientedBox(r).hu / ringWidth(x->pts));
                }
                // stopped by size, or (rarely) no cut kept to the rules
                if (a >= size * size * 2.0 + 1e-9) ++stuck;
                CHECK(ringArea(x->pts) > 0);  // counter-clockwise
            }
            CHECK(std::fabs(total - W * H) < 1e-6 * W * H);
            // each cut against the shape it cut
            for (const gr::Application& ap : s.derivation) {
                const gr::Shape& p = s.shapes[size_t(ap.shape)];
                CHECK(ap.lines.size() == 1 && !ap.lines[0].isArc);
                const Vec2 a = ap.lines[0].p0, b = ap.lines[0].p1, d{b.x - a.x, b.y - a.y};
                ++cuts;
                const auto* e = ap.chosen.get("edges");
                CHECK(e && e->items.size() == 2);
                if (!e || e->items.size() != 2) continue;
                const int i = int(e->items[0].n), j = int(e->items[1].n), n = int(p.pts.size());
                const int pass = int(ap.chosen.num("relaxed", 0));
                const double ease = 1 - 0.2 * pass;
                relaxed += pass > 0 ? 1 : 0;
                bool keeps = true;
                for (int k = 0; k < n; ++k) {
                    const Vec2 ek{p.pts[size_t((k + 1) % n)].x - p.pts[size_t(k)].x, p.pts[size_t((k + 1) % n)].y - p.pts[size_t(k)].y};
                    const double t = lineAngle(ek, d);
                    if (k == i || k == j) {
                        keeps = keeps && t >= 36 * (1 - 0.06 * pass) - 1e-6 && t <= 90 - 10 * ease + 1e-6;
                        if (pass == 0) minAngleSeen = std::min(minAngleSeen, t), maxAngleSeen = std::max(maxAngleSeen, t);
                    } else {
                        keeps = keeps && t >= 14 * ease - 1e-6;
                        if (pass == 0) minSideAngle = std::min(minSideAngle, t);
                    }
                }
                // the pieces it made keep the area
                double sum = 0;
                for (int m : ap.made) sum += std::fabs(ringArea(s.shapes[size_t(m)].pts));
                CHECK(std::fabs(sum - std::fabs(ringArea(p.pts))) < 1e-7 * sum);
                const double f = std::min(std::fabs(ringArea(s.shapes[size_t(ap.made[0])].pts)), std::fabs(ringArea(s.shapes[size_t(ap.made[1])].pts))) / sum;
                keeps = keeps && f >= 0.3 * ease - 1e-9 && f <= 0.5 + 1e-9;
                outside += keeps ? 0 : 1;
            }
            // joints (distinct corner points of the pieces) apart: no X joints, no stubs
            std::vector<Vec2> j;
            for (const gr::Shape* x : gr::leaves(s))
                for (const Vec2& p : x->pts) {
                    bool same = false;
                    for (const Vec2& q : j) same = same || std::hypot(p.x - q.x, p.y - q.y) < 1e-7 * size;
                    if (!same) j.push_back(p);
                }
            for (size_t a = 0; a < j.size(); ++a)
                for (size_t b = a + 1; b < j.size(); ++b) minJoint = std::min(minJoint, std::hypot(j[a].x - j[b].x, j[a].y - j[b].y) / size);
            if (seed == 1) {
                const auto br = gr::bars(s, *s.value("bar"), *s.value("frame"));
                writeOut("ice_" + std::to_string(int(W)) + "x" + std::to_string(int(H)) + ".svg", gr::drawingSvg(s, &br, 600));
                writeOut("ice_" + std::to_string(int(W)) + "x" + std::to_string(int(H)) + "_lines.svg", gr::drawingSvg(s, nullptr, 600, true));
            }
        }
    std::printf("  ice-ray: %d runs, %d pieces, %d cuts; least piece %.2f size^2, least width %.2f size; landing angles %.1f..%.1f deg, "
                "other sides >= %.1f deg (strict cuts); joints >= %.2f size; longest piece %.2f its width; %d cuts with the soft rules eased; "
                "%d pieces stuck above 2 size^2; sides seen:",
                runs, pieces, cuts, minAreaSeen, minWidthSeen, minAngleSeen, maxAngleSeen, minSideAngle, minJoint, worstAspect, relaxed, stuck);
    for (int k : sides) std::printf(" %d", k);
    std::printf("\n");
    CHECK(minAreaSeen >= 0.36 - 1e-9);
    CHECK(minWidthSeen >= 0.42 - 1e-9);
    CHECK(minAngleSeen >= 36 - 1e-6);
    CHECK(maxAngleSeen <= 80 + 1e-6);
    CHECK(minSideAngle >= 14 - 1e-6);
    CHECK(minJoint >= 0.2 * 0.6 - 1e-6);
    CHECK(outside == 0);
    CHECK(relaxed <= cuts / 8);
    CHECK(worstAspect <= 2.4 * 1.4 + 1e-6);
    CHECK(stuck <= pieces / 40);  // nearly every piece stops by size, not because no cut fits
    CHECK(*sides.begin() >= 3 && *sides.rbegin() <= 8);
}

// The skeleton works with card 47C/47D's trimmed bars: with the Frame cut one piece, one opening per ice piece, every
// loop closed and not crossing itself, openings inside the frame and apart from one another.
TEST(grammar_48c_ice_ray_bars)
{
    for (long long seed : {1, 2, 3, 5, 8, 13}) {
        gr::State s = startOrDie("ice-ray", {}, seed);
        gr::run(s, 0);
        const auto lv = gr::leaves(s);
        for (const auto& [bar, frame] : std::vector<std::pair<double, double>>{{8, 22}, {6, 0}, {12, 30}}) {
            const tracery::CutResult r = gr::bars(s, bar, frame, 1);
            CHECK(r.ok());
            if (!r.ok()) {
                std::printf("  seed %lld bar %g: %s\n", seed, bar, r.why.c_str());
                continue;
            }
            CHECK(r.pieces() == 1);
            const auto outer = r.outerLoops();
            const auto open = r.openingLoops();
            CHECK(outer.size() == 1 && !open.empty());
            if (open.empty()) continue;
            CHECK(open[0].size() == lv.size());
            for (const tracery::BarLoop& l : outer) CHECK(!tracery::loopSelfCrosses(l));
            double openArea = 0;
            for (const tracery::BarLoop& l : open[0]) {
                CHECK(!tracery::loopSelfCrosses(l));
                CHECK(l.area > 0);
                openArea += std::fabs(l.area);
                // closed: each edge ends where the next starts
                for (size_t k = 0; k < l.edges.size(); ++k) {
                    auto endOf = [](const tracery::ProductCurve& c, bool start) {
                        if (!c.isArc) return start ? c.p0 : c.p1;
                        const double t = c.a0 + (start ? 0 : c.sweep);
                        return Vec2{c.c.x + c.r * std::cos(t), c.c.y + c.r * std::sin(t)};
                    };
                    const Vec2 a = endOf(l.edges[k], false), b = endOf(l.edges[(k + 1) % l.edges.size()], true);
                    CHECK(std::hypot(a.x - b.x, a.y - b.y) < 1e-6);
                }
            }
            // every piece holds exactly one opening (its centre inside it), no opening in two pieces: they do not overlap
            for (const gr::Shape* x : lv) {
                double cx = 0, cy = 0, A = 0;
                for (size_t i = 0; i < x->pts.size(); ++i) {
                    const Vec2 p = x->pts[i], q = x->pts[(i + 1) % x->pts.size()];
                    const double k = p.x * q.y - q.x * p.y;
                    A += k, cx += (p.x + q.x) * k, cy += (p.y + q.y) * k;
                }
                const Vec2 c{cx / (3 * A), cy / (3 * A)};
                int in = 0;
                for (const tracery::BarLoop& l : open[0]) in += tracery::pointInLoop(l, c) ? 1 : 0;
                CHECK(in == 1);
            }
            const double frameArea = std::fabs(outer[0].area);
            CHECK(openArea < frameArea);
            CHECK(openArea > 0.5 * frameArea);
            // a solid from it (flat and extruded)
            std::string why;
            tracery::Graph g;
            auto flat = tracery::barsBrep(g, r.regions, 0, 1e-6, why);
            auto solid = tracery::barsBrep(g, r.regions, 20, 1e-6, why);
            CHECK(flat && flat->IsValid());
            CHECK(solid && solid->IsValid() && solid->IsSolid());
        }
    }
}

// Step, undo, replay: undoing two steps is the state two steps back; stepping again comes back the same; the
// derivation written as JSON and read back replays to the same shapes; a rule and a shape can be named.
TEST(grammar_48c_step_undo_replay)
{
    gr::State s = startOrDie("ice-ray", {{"size", "150"}}, 4);
    std::vector<gr::State> after;
    for (int i = 0; i < 6; ++i) {
        const gr::StepResult r = gr::step(s);
        CHECK(r.applied && r.index == i);
        after.push_back(s);
    }
    std::string why;
    CHECK(gr::undo(s, 2, &why));
    CHECK(gr::sameShapes(s, after[3], 0, &why));
    CHECK(s.derivation.size() == 4);
    gr::step(s);
    CHECK(gr::sameShapes(s, after[4], 0, &why));
    CHECK(gr::undo(s, 100, &why) && s.derivation.empty() && s.liveCount() == 1);
    CHECK(!gr::undo(s, 1, &why));
    // a whole derivation to JSON and back
    gr::State full = startOrDie("ice-ray", {{"W", "700"}, {"H", "500"}}, 11);
    gr::run(full, 0);
    const std::string text = json::write(gr::stateJson(full, false));
    auto back = gr::stateFromJson(parseOrDie(text), &why);
    CHECK(back.has_value());
    if (back) {
        CHECK(gr::sameShapes(full, *back, 1e-12, &why));
        CHECK(back->overrides.at("W") == "700");
    }
    // replaying it with another grammar fails and says where
    std::vector<gr::Application> d = full.derivation;
    d[0].rule = "nothing";
    CHECK(!gr::replay(full.g, full.overrides, full.seed, d, &why) && why.find("entry 0") != std::string::npos);
    // naming the rule and the shape
    gr::State t = startOrDie("tripartite");
    CHECK(gr::step(t, "rooms").why.find("applies to no shape") != std::string::npos);
    CHECK(gr::step(t, "bands", 0).applied);
    CHECK(gr::step(t, "hall", 2).applied);  // shape 2: the hall
    CHECK(!gr::step(t, "hall", 2).applied);  // rewritten already
    CHECK(!gr::step(t, "rooms", 99).applied);
    gr::run(t, 0);
    int rooms = 0, stairs = 0, live = 0;
    for (const gr::Shape* x : gr::leaves(t)) rooms += x->label == "room", stairs += x->label == "stair", ++live;
    CHECK(live == 9 && rooms == 4 && stairs == 2);
    for (const gr::Shape* x : gr::leaves(t))
        if (x->label == "salone") CHECK(std::fabs(std::fabs(ringArea(x->pts)) - 16 * 20 * 2.5 / 4.7) < 1e-9);
    writeOut("tripartite.svg", gr::drawingSvg(t, nullptr, 500, true));
    CHECK(gr::derivationText(t).find("bands on plan #0") != std::string::npos);
}

// Card 47C's recursive fill as a grammar: the same circles as the motif "fill" in a circle frame.
TEST(grammar_48c_fill_as_grammar)
{
    int compared = 0;
    for (int n = 3; n <= 7; ++n)
        for (int levels = 1; levels <= 3; ++levels)
            for (double bar : {1.0, 2.5, 5.0}) {
                tracery::MotifSpec m;
                m.motif = "fill", m.count = n, m.levels = levels, m.bar = bar, m.size = 100;
                auto g = tracery::motifGraph(m, "F");
                CHECK(g.has_value());
                if (!g) continue;
                const tracery::Evaluation e = tracery::evaluate(*g);
                std::vector<tracery::ProductCurve> want;
                for (const auto& p : e.products)
                    for (const auto& c : p.curves)
                        if (c.isArc && c.full && !tracery::isConstruction(p.name)) want.push_back(c);
                gr::State s = startOrDie("tangent-fill", {{"n", std::to_string(n)}, {"levels", std::to_string(levels)}, {"bar", std::to_string(bar)}, {"R", "100"}});
                gr::run(s, 0);
                std::vector<tracery::ProductCurve> got;
                for (const auto& c : gr::skeleton(s))
                    if (c.isArc && c.full) got.push_back(c);
                bool ok = got.size() == want.size();
                for (const auto& w : want) {
                    bool f = false;
                    for (const auto& c : got) f = f || (std::hypot(c.c.x - w.c.x, c.c.y - w.c.y) < 1e-7 && std::fabs(c.r - w.r) < 1e-7);
                    ok = ok && f;
                }
                if (!ok) std::printf("  fill n %d levels %d bar %g: grammar %zu circles, motif %zu\n", n, levels, bar, got.size(), want.size());
                CHECK(ok);
                ++compared;
                if (n == 3 && levels == 2 && bar == 2.5) {
                    const auto br = gr::bars(s, bar, 0);
                    CHECK(br.ok());
                    writeOut("fill.svg", gr::drawingSvg(s, &br, 500));
                }
            }
    std::printf("  fill: %d motifs compared circle for circle\n", compared);
}

// Card 45B's recursive lot split as a grammar: the same lots as subdivideBlock (Split).
TEST(grammar_48c_lots_as_grammar)
{
    const gr::Grammar* base = gr::findGrammar("lot-split");
    CHECK(base != nullptr);
    if (!base) return;
    const std::vector<std::vector<urban::Pt>> blocks = {
        {urban::Pt(0, 0), urban::Pt(160, 0), urban::Pt(160, 100), urban::Pt(0, 100)},
        {urban::Pt(0, 0), urban::Pt(120, 0), urban::Pt(120, 80), urban::Pt(0, 80)},
        {urban::Pt(10, 5), urban::Pt(150, 30), urban::Pt(130, 130), urban::Pt(-5, 95)},
        {urban::Pt(0, 0), urban::Pt(220, 0), urban::Pt(180, 70), urban::Pt(30, 70)},
        {urban::Pt(0, 0), urban::Pt(300, 0), urban::Pt(300, 28), urban::Pt(0, 28)},
    };
    int compared = 0, lotsSeen = 0;
    for (size_t bi = 0; bi < blocks.size(); ++bi)
        for (long long seed : {0LL, 1LL, 2LL, 3LL, 7LL})
            for (double target : {600.0, 900.0, 1500.0}) {
                urban::Block b;
                b.shape.outer = blocks[bi];
                b.front.assign(b.shape.outer.size(), 1);
                urban::LotParams p;
                p.method = urban::LotMethod::Split;
                p.seed = seed;
                p.targetArea = target;
                const auto lots = urban::subdivideBlock(b, p);
                gr::Grammar g = *base;
                json::Value pts = json::Value::array();
                for (const auto& q : blocks[bi]) pts.push(json::Value::array({json::Value::number(q.x), json::Value::number(q.y)}));
                json::Value ax = json::Value::object();
                ax.set("kind", json::Value::string("polygon"));
                ax.set("label", json::Value::string("block"));
                ax.set("points", pts);
                ax.set("street", json::Value::boolean(true));
                g.axiom = json::Value::array({ax});
                std::string why;
                auto s = gr::begin(g, {{"target_area", std::to_string(target)}}, seed, &why);
                CHECK(s.has_value());
                if (!s) continue;
                gr::run(*s, 0);
                const auto lv = gr::leaves(*s);
                bool ok = lv.size() == lots.size();
                for (const urban::Lot& l : lots) {
                    const urban::Pt c = urban::centroid(l.shape.outer);
                    bool f = false;
                    for (const gr::Shape* x : lv) {
                        std::vector<urban::Pt> r;
                        for (const Vec2& q : x->pts) r.emplace_back(q.x, q.y);
                        const urban::Pt d = urban::centroid(r);
                        f = f || (std::fabs(std::fabs(urban::signedArea(r)) - l.area) < 1e-6 * l.area && std::hypot(c.x - d.x, c.y - d.y) < 1e-6);
                    }
                    ok = ok && f;
                }
                if (!ok) std::printf("  lots block %zu seed %lld target %g: grammar %zu, 45B %zu\n", bi, seed, target, lv.size(), lots.size());
                CHECK(ok);
                ++compared;
                lotsSeen += int(lots.size());
                if (bi == 2 && seed == 1 && target == 900) writeOut("lots.svg", gr::drawingSvg(*s, nullptr, 500, true));
            }
    std::printf("  lots: %d blocks compared, %d lots, all the same\n", compared, lotsSeen);
}

// In a document: the commands make the lines and the bars, each run one undo step; stepping and Undo= change the
// objects in place; the derivation survives a 3dm round trip and replays; IceRay in a rectangle and in a polyline.
TEST(grammar_48c_document_and_commands)
{
    Document doc;
    CommandRunner run(doc);
    std::vector<std::string> said;
    run.onMessage([&](const std::string& m) { said.push_back(m); });
    // the guide's example: a tripartite plan, run to its end
    run.holdOptions({{"Load", "tripartite"}, {"Run", "All"}});
    CHECK(run.start("Grammar"));
    CHECK(!run.active());
    CHECK(gr::derivationNames(doc) == std::vector<std::string>{"Grammar1"});
    CHECK(doc.objects().size() == 12);  // 4 sides and 8 cuts; no bars
    // a step at a time: Load, then Step, Undo
    run.holdOptions({{"Load", "ice-ray"}, {"Seed", "5"}, {"Params", "size:150,W:450,H:600"}, {"Step", "3"}, {"Depth", "12"}});
    CHECK(run.start("Grammar"));
    CHECK(!run.active());
    auto d = gr::loadDerivation(doc, "IceRay1");
    CHECK(d && d->state.derivation.size() == 3);
    const size_t withThree = doc.objects().size();  // 4 + 3 lines and the bars
    CHECK(withThree == 12 + 4 + 3 + 1);
    std::uint64_t barsId = 0;
    for (const auto& [id, key] : gr::derivationObjects(doc, "IceRay1"))
        if (key == "bars") barsId = id;
    CHECK(barsId != 0);
    const Object* bo = doc.find(barsId);
    const ON_Brep* brep = bo ? ON_Brep::Cast(bo->geometry.get()) : nullptr;
    CHECK(brep && brep->IsSolid());
    run.holdOptions({{"Name", "IceRay1"}, {"Step", "2"}});
    CHECK(run.start("Grammar"));
    d = gr::loadDerivation(doc, "IceRay1");
    CHECK(d && d->state.derivation.size() == 5);
    CHECK(doc.find(barsId) != nullptr);  // replaced in place
    run.holdOptions({{"Undo", "1"}});  // the last derivation
    CHECK(run.start("Grammar"));
    d = gr::loadDerivation(doc, "IceRay1");
    CHECK(d && d->state.derivation.size() == 4);
    CHECK(doc.objects().size() == withThree + 1);
    // the document's undo takes a whole command back
    CHECK(doc.undo());
    d = gr::loadDerivation(doc, "IceRay1");
    CHECK(d && d->state.derivation.size() == 5);
    CHECK(doc.redo());
    // run to the end, then a new seed derives it afresh to its end
    run.holdOptions({{"Run", "All"}});
    CHECK(run.start("Grammar"));
    d = gr::loadDerivation(doc, "IceRay1");
    const size_t n5 = d ? d->state.derivation.size() : 0;
    CHECK(n5 > 6);
    run.holdOptions({{"Seed", "6"}});
    CHECK(run.start("Grammar"));
    d = gr::loadDerivation(doc, "IceRay1");
    CHECK(d && d->state.seed == 6 && !gr::step(d->state).applied);
    // a rule that applies to no shape says why and changes nothing
    said.clear();
    const size_t before = doc.objects().size();
    run.holdOptions({{"Name", "Grammar1"}, {"Apply", "bands"}});
    run.start("Grammar");
    if (run.active()) run.input(Input::escape());
    CHECK(doc.objects().size() == before);
    // Show
    said.clear();
    run.holdOptions({{"Name", "IceRay1"}, {"Show", ""}});
    CHECK(run.start("Grammar"));
    bool shown = false;
    for (const auto& s : said) shown = shown || s.find("crack on ice") != std::string::npos;
    CHECK(shown);
    // 3dm round trip: the derivation reads back and replays to the same shapes
    const char* tmp = std::getenv("TMPDIR");
    const std::string path = std::string(tmp ? tmp : "/tmp") + "/grammar_48c_roundtrip.3dm";
    std::string err;
    CHECK(write3dm(doc, path, &err));
    Document back;
    CHECK(read3dm(back, path, &err));
    auto d2 = gr::loadDerivation(back, "IceRay1");
    CHECK(d2.has_value());
    if (d && d2) CHECK(gr::sameShapes(d->state, d2->state, 1e-9));
    std::remove(path.c_str());
    // IceRay: one panel, one go
    said.clear();
    run.holdOptions({{"Width", "300"}, {"Height", "450"}, {"Size", "100"}, {"Seed", "2"}, {"Depth", "10"}});
    CHECK(run.start("IceRay"));
    CHECK(!run.active());
    CHECK(gr::derivationNames(doc).size() == 3);
    if (auto ir = gr::loadDerivation(doc, "IceRay2"))
        std::printf("  IceRay Width=300 Height=450 Size=100 Seed=2 Depth=10: %zu objects (%zu cracks)\n", gr::derivationObjects(doc, "IceRay2").size(),
                    ir->state.derivation.size());
    bool told = false;
    for (const auto& s : said) told = told || s.find("Ice-ray lattice") != std::string::npos;
    CHECK(told);
    // a closed polyline selected: cracked inside it
    ON_Polyline pl;
    for (const ON_3dPoint& p : {ON_3dPoint(1000, 0, 0), ON_3dPoint(1300, 0, 0), ON_3dPoint(1450, 260, 0), ON_3dPoint(1300, 520, 0),
                                ON_3dPoint(1000, 520, 0), ON_3dPoint(850, 260, 0), ON_3dPoint(1000, 0, 0)})
        pl.Append(p);
    const ON_PolylineCurve hc(pl);
    const ObjectId hid = doc.add(hc);
    doc.select(hid);
    run.holdOptions({{"Size", "110"}, {"Depth", "0"}});
    CHECK(run.start("IceRay"));
    doc.select(hid, false);
    const auto names = gr::derivationNames(doc);
    CHECK(names.size() == 4);
    if (names.size() == 4) {
        auto h = gr::loadDerivation(doc, names.back());
        CHECK(h && h->state.liveCount() > 6);
        if (h) {
            double area = 0;
            for (const gr::Shape* x : gr::leaves(h->state)) area += std::fabs(ringArea(x->pts));
            CHECK(std::fabs(area - (300 * 520 + 150 * 520)) < 1e-6 * area);  // the hexagon's area
        }
    }
}

// run_code's calls (core): derive with no document, start, step, rule, undo, replay, get, svg, check, set.
TEST(grammar_48c_script_calls)
{
    Document doc;
    auto call = [&](const std::string& op, const std::string& args) { return gr::scriptCall(doc, op, parseOrDie(args)); };
    const json::Value list = call("grammars", "{}");
    CHECK(list.isArray() && list.items.size() >= 4);
    const json::Value d = call("derive", R"({"grammar": "ice-ray", "params": {"W": 400, "H": 600}, "seed": 3, "svg": true})");
    CHECK(d.flag("ok") && d.get("shapes") && d.get("shapes")->items.size() > 5 && d.str("svg").find("<svg") == 0);
    CHECK(doc.objects().empty());
    // a grammar an AI writes: a square split in three, the middle relabelled
    const std::string mine = R"({"grammar": {"id": "mine", "name": "Mine",
        "axiom": [{"kind": "regular", "label": "sq", "n": 4, "r": 100, "angle": 45}],
        "rules": [{"name": "thirds", "label": "sq", "op": "divide", "params": {"ratios": [1, 1, 1], "axis": "x"}, "out": ["side", "mid", "side"]}]},
        "name": "Mine", "steps": "all"})";
    const json::Value s = call("start", mine);
    CHECK(s.flag("ok"));
    CHECK(s.get("objects") && s.get("objects")->items.size() == 6);  // 4 sides, 2 cuts
    const json::Value r = call("rule", R"({"name": "Mine", "rule": {"name": "mark", "label": "mid", "op": "relabel", "out": ["hall"]}})");
    CHECK(r.flag("ok"));
    const json::Value st = call("step", R"({"name": "Mine", "rule": "mark"})");
    CHECK(st.flag("ok") && st.num("applied") == 1);
    const json::Value g = call("get", R"({"name": "Mine"})");
    bool hall = false;
    if (const json::Value* sh = g.get("shapes"))
        for (const json::Value& x : sh->items) hall = hall || x.str("label") == "hall";
    CHECK(hall);
    CHECK(call("replay", R"({"name": "Mine"})").flag("ok"));
    CHECK(call("undo", R"({"name": "Mine"})").flag("ok"));
    const json::Value g2 = call("get", R"({"name": "Mine"})");
    CHECK(g2.get("derivation") && g2.get("derivation")->items.size() == 1);
    // a bad rule is refused and the derivation stays
    const json::Value bad = call("rule", R"({"name": "Mine", "rule": {"name": "x", "label": "mid", "op": "melt", "out": ["y"]}})");
    CHECK(bad.get("error") != nullptr);
    CHECK(call("check", R"({"grammar": {"id": "x"}})").flag("ok") == false);
    CHECK(call("svg", R"({"name": "Mine"})").str("svg").find("<svg") == 0);
    // set: parameters derive it afresh
    const json::Value ice = call("start", R"({"grammar": "ice-ray", "params": {"W": 300, "H": 300, "size": 100}, "steps": "all"})");
    CHECK(ice.flag("ok"));
    const json::Value set = call("set", R"({"params": {"size": 80}})");
    CHECK(set.flag("ok") && set.get("derivation") && ice.get("derivation") && set.get("derivation")->items.size() > ice.get("derivation")->items.size());
    CHECK(call("list", "{}").items.size() == 2);
    CHECK(call("delete", R"({"name": "Mine"})").flag("ok"));
    CHECK(call("list", "{}").items.size() == 1);
    CHECK(call("nothing", "{}").get("error") != nullptr);
}

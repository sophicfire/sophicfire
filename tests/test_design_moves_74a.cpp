// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74A (docs/commands/batch74_design_moves_library.md "74A"): the design-moves library. Every file loads and passes
// its checks (the format and the executor); every executor op has an entry; every ready entry runs on the test masses it
// applies to (a slab 24 x 12 m of five storeys, a point block 22 x 22 m of eight, a two-storey house 12 x 9 m) through
// the existing executor and its checks pass; a seed draws the same values twice; broken entries are reported with why.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>

#include "core/arch/ArchStyle.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/DesignMoves.h"
#include "core/arch/StyleMoves.h"
#include "core/nodes/Json.h"
#include "opennurbs.h"
#include "testing.h"

namespace bld = dn::arch::building;
namespace dm = dn::arch::design_moves;
namespace mv = dn::arch::moves;
namespace st = dn::arch::style;
using Json = dn::json::Value;

namespace {

struct Mass {
    const char* name;
    double w, d, h;
};
const Mass kSlab{"slab", 24, 12, 16.8};   // 5 storeys (3.6 + 4 x 3.3)
const Mass kPoint{"point", 22, 22, 26.7};  // 8 storeys
const Mass kHouse{"house", 12, 9, 6.9};    // 2 storeys
const Mass kBridge{"bridge", 40, 4, 1.5};  // card 74C9: a footbridge's mass (the span, the deck width)

bld::Input inputOf(const Mass& m)
{
    bld::Input in;
    in.footprint.outer = {bld::Pt(0, 0), bld::Pt(m.w, 0), bld::Pt(m.w, m.d), bld::Pt(0, m.d)};
    in.height = m.h;
    return in;
}

std::shared_ptr<const ON_Geometry> boxOf(const Mass& m)
{
    ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0),   ON_3dPoint(m.w, 0, 0),   ON_3dPoint(m.w, m.d, 0),   ON_3dPoint(0, m.d, 0),
                       ON_3dPoint(0, 0, m.h), ON_3dPoint(m.w, 0, m.h), ON_3dPoint(m.w, m.d, m.h), ON_3dPoint(0, m.d, m.h)};
    return std::shared_ptr<const ON_Geometry>(ON_BrepBox(c));
}

// The masses an entry applies to (its typology words: slab and long the slab, point and tower the point block, house,
// low and pavilion the house; any the slab).
std::vector<Mass> massesFor(const Json& e)
{
    std::vector<Mass> out;
    std::set<std::string> t;
    if (const Json* a = e.get("applies"))
        if (const Json* l = a->get("typology"))
            for (const Json& x : l->items) t.insert(x.s);
    if (t.count("slab") || t.count("long") || t.count("any") || t.count("public")) out.push_back(kSlab);
    if (t.count("point") || t.count("tower")) out.push_back(kPoint);
    if (t.count("house") || t.count("low") || t.count("pavilion")) out.push_back(kHouse);
    if (t.count("bridge")) out.push_back(kBridge);
    return out;
}

struct Made {
    bool ok = false;
    std::string why;
    bld::Building B;
    dm::Resolved r;
};

Made build(const std::string& id, const Mass& m, int seed)
{
    Made out;
    out.r = dm::resolve(id, seed, Json(), dm::MassSize{std::max(m.w, m.d), std::min(m.w, m.d), m.h});  // card 74D: sized to the mass, as apply_move
    if (!out.r.ok) {
        out.why = out.r.why;
        return out;
    }
    Json neutral, style;
    if (!st::resolve("neutral", neutral, out.why)) return out;
    if (!dm::applyTo(neutral, out.r, style, out.why)) return out;
    bld::Rules r;
    r.unit = 1;
    r.detail = "simple";
    r.units = "off";
    st::toRules(style, r, [](const std::string&) { return false; });
    out.B = bld::build(inputOf(m), r, 0.001);
    if (!out.B.ok) {
        out.why = out.B.why;
        return out;
    }
    out.ok = true;
    return out;
}

bool said(const std::vector<std::string>& lines, const std::string& part)
{
    return std::any_of(lines.begin(), lines.end(), [&](const std::string& l) { return l.find(part) != std::string::npos; });
}

bool reports(const std::vector<std::string>& errs, const std::string& part)
{
    const bool hit = said(errs, part);
    if (!hit) {
        std::printf("  expected a report with \"%s\"; got:\n", part.c_str());
        for (const auto& e : errs) std::printf("    %s\n", e.c_str());
    }
    return hit;
}

// A small valid entry to break in the tests.
Json goodEntry()
{
    auto j = dn::json::parse(R"({
      "id": "test-ledges", "name": "Test ledges", "name_zh": "测试挑檐",
      "found_by": {"effect": ["一层层水平带", "horizontal bands"], "situation": ["板式住宅"], "problem": ["立面没有秩序"]},
      "applies": {"typology": ["slab"], "storeys": [3, 20]},
      "steps": [{"op": "floor_ledges", "on": "long", "depth": [1.2, 1.5]}],
      "pairs_with": ["resident-awnings"], "conflicts_with": [],
      "check": [{"measure": "reach_out", "kind": "ledge", "min": 1}],
      "status": "ready",
      "cases": [{"name": "A test case", "architects": "nobody", "year": 2020, "url": "https://example.org/x", "learned": "bands give order"}]
    })");
    return j ? *j : Json();
}

}  // namespace

TEST(design74a_library_loads_and_validates)
{
    const auto problems = dm::problems();
    for (const auto& p : problems) std::printf("  problem: %s\n", p.c_str());
    CHECK(problems.empty());
    const auto ids = dm::ids();
    CHECK(ids.size() >= 50);
    std::map<std::string, int> byStatus;
    for (const std::string& id : ids) {
        CHECK(dm::usable(id));
        const Json* e = dm::entry(id);
        CHECK(e && e->str("id") == id);
        if (!e) continue;
        ++byStatus[e->str("status")];
        CHECK(e->get("cases") && !e->get("cases")->items.empty());
        CHECK(!dm::entryText(id).empty());
    }
    std::printf("  %zu entries: %d ready, %d partial, %d needs_op\n", ids.size(), byStatus["ready"], byStatus["partial"], byStatus["needs_op"]);
    CHECK(byStatus["ready"] + byStatus["partial"] + byStatus["needs_op"] == int(ids.size()));
    CHECK(byStatus["needs_op"] >= 3 && byStatus["partial"] >= 1);
    // every executor op has an entry whose steps use it
    std::set<std::string> used;
    for (const std::string& id : ids)
        if (const Json* s = dm::entry(id)->get("steps"))
            for (const Json& x : s->items) used.insert(x.str("op"));
    // card 74C4: name_wall and arc_enclosure (one case each) have no entry yet; card 74C5: clerestory waits for its
    // entry (roof_lantern's is in); card 74C6: roof_plane and wavy_roof wait for theirs (tilted-roof-plane, wavy-roof): take them
    // off this list when their entries are in
    // ground_plane: made by the site ops, no entry of its own; card 74C9: bridge waits for its entries
    static const std::set<std::string> awaiting = {"name_wall", "arc_enclosure", "clerestory", "ground_plane"};
    for (const mv::Info& i : mv::library()) {
        if (awaiting.count(i.op) && !used.count(i.op)) {
            CHECK(dm::paramsOf(i.op) != nullptr);
            continue;
        }
        CHECK(used.count(i.op));
        if (!used.count(i.op)) std::printf("  no entry runs %s\n", i.op.c_str());
        CHECK(dm::paramsOf(i.op) != nullptr);
    }
    // the 13 moves of the index are there, by their number
    std::set<int> index;
    for (const std::string& id : ids)
        if (const Json* n = dm::entry(id)->get("index")) index.insert(int(n->n));
    // (card 74H: round 2's entries carry their numbers in the merged index, 1-64)
    for (int i = 1; i <= 13; ++i) CHECK(index.count(i));
    CHECK(*index.begin() == 1 && *index.rbegin() <= 105);
    // the format in words names the fields and the measures
    const std::string f = dm::formatText();
    CHECK(f.find("found_by") != std::string::npos && f.find("awning_variety") != std::string::npos && f.find("lattice_share") != std::string::npos);
    CHECK(dm::schema().get("top") != nullptr);
    // needs_op entries say what is missing and how many cases need it
    for (const std::string& id : dm::withStatus("needs_op")) {
        const Json* m = dm::entry(id)->get("missing");
        CHECK(m && !m->items.empty());
        if (m)
            for (const Json& x : m->items) CHECK(x.num("cases") >= 1 && !mv::info(x.str("op")));
    }
}

TEST(design74a_ready_entries_run_and_pass_their_checks)
{
    int runs = 0, fails = 0;
    for (const std::string& id : dm::withStatus("ready")) {
        const Json& e = *dm::entry(id);
        const auto masses = massesFor(e);
        CHECK(!masses.empty());
        if (masses.empty()) std::printf("  %s applies to none of the test masses\n", id.c_str());
        for (const Mass& m : masses) {
            ++runs;
            Made made = build(id, m, 1);
            CHECK(made.ok);
            if (!made.ok) {
                ++fails;
                std::printf("  %s on the %s: %s\n", id.c_str(), m.name, made.why.c_str());
                continue;
            }
            bool bad = !made.B.moveGaps.empty();
            for (const Json& op : made.r.ops.items) {
                const std::string o = op.str("op");
                const bool done = said(made.B.moves, ". " + o + ": done") || said(made.B.moves, ". " + o + " (");
                if (!done && !op.flag("optional")) bad = true;
            }
            const auto cs = dm::checks(e, made.B, {boxOf(m)}, 1);
            for (const auto& c : cs) bad = bad || !c.pass;
            CHECK(!bad);
            if (bad) {
                ++fails;
                std::printf("  %s on the %s:\n", id.c_str(), m.name);
                for (const auto& l : made.B.moves) std::printf("    move: %s\n", l.c_str());
                for (const auto& l : made.B.moveGaps) std::printf("    gap: %s\n", l.c_str());
                for (const auto& c : cs) std::printf("    check %s: %g %s\n", c.measure.c_str(), c.value, c.pass ? "pass" : c.miss.c_str());
            }
            for (const auto& p : made.B.pieces) CHECK(p.brep != nullptr && p.brep->IsValid());
            // the pictures' styles (tools write them with write_style in a test instance): DNURBS_DM74A_DUMP=<folder>
            if (const char* dump = std::getenv("DNURBS_DM74A_DUMP"); dump && *dump && std::string(m.name) == masses.front().name) {
                const Json s = dm::asStyle(made.r);
                CHECK(st::validate(s).empty());
                if (FILE* f = std::fopen((std::string(dump) + "/" + id + ".json").c_str(), "w")) {
                    const std::string t = dn::json::write(s);
                    std::fwrite(t.data(), 1, t.size(), f);
                    std::fclose(f);
                }
            }
        }
    }
    std::printf("  %d runs of ready entries, %d failing\n", runs, fails);
}

TEST(design74a_partial_entries_run_what_they_have)
{
    // a partial entry's steps run too (what is missing is said, not attempted)
    for (const std::string& id : dm::withStatus("partial")) {
        const Json& e = *dm::entry(id);
        const auto masses = massesFor(e);
        const Mass m = masses.empty() ? kHouse : masses.front();
        Made made = build(id, m, 1);
        CHECK(made.ok);
        if (!made.ok) std::printf("  %s: %s\n", id.c_str(), made.why.c_str());
        CHECK(!made.r.missing.empty());
    }
}

TEST(design74a_a_seed_draws_the_same_values)
{
    for (const std::string& id : dm::ids()) {
        const dm::Resolved a = dm::resolve(id, 7), b = dm::resolve(id, 7);
        CHECK(a.ok && b.ok);
        CHECK(dn::json::write(a.ops) == dn::json::write(b.ops) && dn::json::write(a.fields) == dn::json::write(b.fields));
        CHECK(a.picks.size() == b.picks.size());
    }
    // another seed draws other values for an entry with ranges, each within its range
    const dm::Resolved s1 = dm::resolve("resident-awnings", 1), s2 = dm::resolve("resident-awnings", 2);
    CHECK(dn::json::write(s1.ops) != dn::json::write(s2.ops));
    for (const dm::Resolved* r : {&s1, &s2}) {
        const Json& ledges = r->ops.items[0];
        CHECK(ledges.num("depth") >= 1.3 && ledges.num("depth") <= 1.5);
        const Json& aw = r->ops.items[1];
        CHECK(aw.str("drop") == "up=0.05:0.3 mid=0.4-0.6:0.5 down=0.8:0.2");
        CHECK(aw.num("pair_sync") == 0.8 && aw.num("seed") >= 1);
        bool picked = false;
        for (const auto& p : r->picks) picked = picked || (p.step == 0 && p.key == "depth" && p.from == "[1.3, 1.5]");
        CHECK(picked);
    }
    // the same seed builds the same awnings: the same variety twice
    Made a = build("resident-awnings", kSlab, 3), b = build("resident-awnings", kSlab, 3);
    CHECK(a.ok && b.ok);
    if (a.ok && b.ok) {
        const auto ca = dm::checks(*dm::entry("resident-awnings"), a.B, {boxOf(kSlab)}, 1);
        const auto cb = dm::checks(*dm::entry("resident-awnings"), b.B, {boxOf(kSlab)}, 1);
        CHECK(ca.size() == cb.size() && !ca.empty() && ca[0].value == cb[0].value && ca[0].value > 0.3);
        CHECK(a.B.moves == b.B.moves);
    }
    // overrides: a step's key set before drawing
    Json ov = Json::object();
    ov.set("0.depth", Json::number(1.45));
    const dm::Resolved o = dm::resolve("resident-awnings", 1, ov);
    CHECK(o.ok && o.ops.items[0].num("depth") == 1.45);
    // the shutters' state goes to the executor's shutters.states
    const dm::Resolved sh = dm::resolve("swing-shutter-screen", 1);
    CHECK(sh.ok && sh.ops.items[0].get("shutters") && sh.ops.items[0].get("shutters")->str("states") == "shut=0:0.7 open=60-90:0.3");
}

TEST(design74a_broken_entries_are_reported_with_why)
{
    Json g = goodEntry();
    CHECK(dm::validate(g).empty());
    for (const auto& x : dm::validate(g)) std::printf("  good entry: %s\n", x.c_str());
    auto with = [&](auto change) {
        Json e = g;
        change(e);
        return dm::validate(e);
    };
    auto step0 = [](Json& e) -> Json& {
        for (auto& [k, v] : e.fields)
            if (k == "steps") return v.items[0];
        return e;
    };
    // an op the executor lacks
    CHECK(reports(with([&](Json& e) { step0(e).set("op", Json::string("teleport")); }), "\"teleport\" is no op of the executor"));
    // a misspelt op is named with the nearest
    CHECK(reports(with([&](Json& e) { step0(e).set("op", Json::string("floor_ledge")); }), "did you mean floor_ledges?"));
    // a key the op does not read
    CHECK(reports(with([&](Json& e) { step0(e).set("dpeth", Json::number(1)); }), "floor_ledges reads no dpeth (did you mean depth?)"));
    // a value outside what the executor takes, a range backwards
    CHECK(reports(with([&](Json& e) { step0(e).set("depth", Json::number(9)); }), "outside what the executor takes (0.3 to 4)"));
    CHECK(reports(with([&](Json& e) {
                      Json r = Json::array();
                      r.push(Json::number(1.5)), r.push(Json::number(1.2));
                      step0(e).set("depth", r);
                  }),
                  "with lo first"));
    // a word the op does not know
    CHECK(reports(with([&](Json& e) { step0(e).set("ends", Json::string("flsh")); }), "\"flsh\" is not one of run, flush (did you mean flush?)"));
    // a dangling pair
    CHECK(reports(with([&](Json& e) {
                      Json p = Json::array();
                      p.push(Json::string("resident-awning"));
                      e.set("pairs_with", p);
                  }),
                  "\"resident-awning\" is no entry (did you mean resident-awnings?)"));
    // an unknown field of the entry
    CHECK(reports(with([&](Json& e) { e.set("chek", Json::array()); }), "chek: no such field (did you mean check?)"));
    // ready yet missing something; needs_op with nothing missing
    CHECK(reports(with([&](Json& e) {
                      Json m = Json::array(), one = Json::object();
                      one.set("op", Json::string("step_down")), one.set("what", Json::string("x")), one.set("cases", Json::number(1));
                      m.push(one);
                      e.set("missing", m);
                  }),
                  "status: ready, yet missing"));
    CHECK(reports(with([&](Json& e) { e.set("status", Json::string("needs_op")); }), "missing: a needs_op entry says what it lacks"));
    // a missing op that the executor has
    CHECK(reports(with([&](Json& e) {
                      e.set("status", Json::string("partial"));
                      Json m = Json::array(), one = Json::object();
                      one.set("op", Json::string("awnings")), one.set("what", Json::string("x")), one.set("cases", Json::number(1));
                      m.push(one);
                      e.set("missing", m);
                  }),
                  "\"awnings\" is in the executor already"));
    // a state block on an op that takes none; shares not adding up
    CHECK(reports(with([&](Json& e) {
                      auto s = dn::json::parse(R"({"unit": "panel", "states": [{"drop": 0.1, "share": 1}]})");
                      step0(e).set("state", *s);
                  }),
                  "floor_ledges takes no state block"));
    {
        auto bad = dn::json::parse(R"({"op": "awnings", "state": {"unit": "panel", "states": [{"drop": 0.1, "share": 0.5}, {"drop": [0.4, 1.4], "share": 0.2}]}})");
        CHECK(reports(with([&](Json& e) { step0(e) = *bad; }), "add up to 0.7"));
        CHECK(reports(with([&](Json& e) { step0(e) = *bad; }), "1.4 is outside"));
    }
    // a check on no measure; English phrases only
    CHECK(reports(with([&](Json& e) {
                      Json c = Json::array(), one = Json::object();
                      one.set("measure", Json::string("lattice_shar")), one.set("min", Json::number(1));
                      c.push(one);
                      e.set("check", c);
                  }),
                  "did you mean lattice_share?"));
    CHECK(reports(with([&](Json& e) {
                      auto fb = dn::json::parse(R"({"effect": ["horizontal bands"], "situation": ["slab blocks"], "problem": ["no order"]})");
                      e.set("found_by", *fb);
                  }),
                  "phrases in both Chinese and English"));
    // a style field that is none
    CHECK(reports(with([&](Json& e) {
                      auto s = dn::json::parse(R"({"set": {"roof.cvoer": "W=2"}})");
                      Json steps = Json::array();
                      steps.push(*s);
                      e.set("steps", steps);
                  }),
                  "roof has no cvoer (did you mean cover?)"));
    // a value a style field refuses (the whole laid over a style)
    CHECK(reports(with([&](Json& e) {
                      auto s = dn::json::parse(R"({"set": {"roof.type": "dome"}})");
                      Json steps = Json::array();
                      steps.push(*s);
                      e.set("steps", steps);
                  }),
                  "roof.type"));
    // conflicts are either way round
    CHECK(dm::conflict("resident-awnings", "swing-shutter-screen") && dm::conflict("swing-shutter-screen", "resident-awnings"));
    CHECK(!dm::conflict("resident-awnings", "continuous-balcony-bands"));
}

TEST(design74a_found_by_the_clients_words)
{
    CHECK(dm::phraseIndex().size() > 300);
    auto top = [](const std::string& q, int n) {
        std::vector<std::string> out;
        for (const auto& h : dm::match(q, n)) out.push_back(h.id);
        return out;
    };
    auto has = [](const std::vector<std::string>& v, const std::string& id) { return std::find(v.begin(), v.end(), id) != v.end(); };
    CHECK(top("立面太单调，想要彩色的遮阳篷", 1) == std::vector<std::string>{"resident-awnings"});
    CHECK(has(top("thick walls with deep windows for a hot dry place", 3), "thick-walls-deep-windows"));
    CHECK(has(top("河边会涨水，房子要架空一点", 3), "low-stilts"));
    CHECK(has(top("a long airport building that feels monotonous", 3), "long-building-segments"));
    CHECK(has(top("临街要私密遮阳，木百叶", 3), "swing-shutter-screen"));
    for (const auto& h : dm::match("屋顶比墙宽一大圈", 1)) CHECK(h.id == "umbrella-roof" && !h.matched.empty());
    CHECK(dm::match("", 5).empty());
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74D (docs/commands/batch74_design_moves_library.md "74D"): the AI design flow. Every ready entry passes its own
// checks for every seed 1-10 on the test masses it applies to (74B's leftover: seed 3 broke low-stilts and
// slits-of-light); moves sized to the mass they go on (a canopy to a small pavilion's programme, a cantilever to a
// slab's length); intent op=design's reading of a brief; the guide's design_moves topic.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>

#include "core/ModelingGuide.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/DesignMoves.h"
#include "core/arch/DesignFlow.h"
#include "core/arch/StyleMoves.h"
#include "core/nodes/Json.h"
#include "opennurbs.h"
#include "testing.h"

namespace bld = dn::arch::building;
namespace dm = dn::arch::design_moves;
namespace df = dn::arch::design_flow;
namespace st = dn::arch::style;
using Json = dn::json::Value;

namespace {

struct Mass {
    const char* name;
    double w, d, h;
};
const Mass kSlab{"slab", 24, 12, 16.8};   // 5 storeys (3.6 + 4 x 3.3), as 74A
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

Made build(const std::string& id, const Mass& m, int seed, const Json& overrides = Json())
{
    Made out;
    out.r = dm::resolve(id, seed, overrides, dm::MassSize{std::max(m.w, m.d), std::min(m.w, m.d), m.h});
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

// Built, every op done, no gap, every check passed; why not in `why`.
bool passes(const std::string& id, const Mass& m, int seed, std::string& why)
{
    const Json& e = *dm::entry(id);
    Made made = build(id, m, seed);
    if (!made.ok) {
        why = made.why;
        return false;
    }
    bool bad = !made.B.moveGaps.empty();
    for (const auto& g : made.B.moveGaps) why += " gap: " + g + ";";
    for (const Json& op : made.r.ops.items) {
        const std::string o = op.str("op");
        const bool done = said(made.B.moves, ". " + o + ": done") || said(made.B.moves, ". " + o + " (");
        if (!done && !op.flag("optional")) bad = true, why += " " + o + " not done;";
    }
    for (const auto& c : dm::checks(e, made.B, {boxOf(m)}, 1))
        if (!c.pass) {
            bad = true;
            char b[256];
            std::snprintf(b, sizeof b, " check %s = %g (%s);", c.measure.c_str(), c.value, c.miss.c_str());
            why += b;
        }
    if (bad) {
        for (const auto& p : made.r.picks)
            if (!p.from.empty()) why += " " + std::to_string(p.step) + "." + p.key + "=" + p.value;
    }
    return !bad;
}

}  // namespace

// Card 74D-3 (74B's leftover): every ready entry, every seed 1..10, on every test mass it applies to.
TEST(design74d_every_seed_passes_its_checks)
{
    // a look at one run: DNURBS_DM74D_ONE=id,slab|point|house,seed prints what the executor did and every piece
    if (const char* one = std::getenv("DNURBS_DM74D_ONE"); one && *one) {
        std::string s = one;
        const std::string id = s.substr(0, s.find(','));
        s = s.substr(s.find(',') + 1);
        const std::string mass = s.substr(0, s.find(','));
        const int seed = std::atoi(s.substr(s.find(',') + 1).c_str());
        const Mass m = mass == "point" ? kPoint : mass == "house" ? kHouse : kSlab;
        Made made = build(id, m, seed);
        std::printf("built %d %s\n", made.ok, made.why.c_str());
        for (const auto& p : made.r.picks) std::printf("  pick %d.%s = %s (%s)\n", p.step, p.key.c_str(), p.value.c_str(), p.from.c_str());
        for (const auto& l : made.B.moves) std::printf("  move: %s\n", l.c_str());
        for (const auto& l : made.B.moveGaps) std::printf("  gap: %s\n", l.c_str());
        for (const auto& l : made.B.warnings) std::printf("  warn: %s\n", l.c_str());
        for (const auto& p : made.B.pieces)
            if (p.brep) {
                const ON_BoundingBox bb = p.brep->BoundingBox();
                std::printf("  piece %s/%s s%d  x %.2f..%.2f y %.2f..%.2f z %.2f..%.2f\n", bld::partName(p.part), p.kind.c_str(), p.storey, bb.m_min.x, bb.m_max.x,
                            bb.m_min.y, bb.m_max.y, bb.m_min.z, bb.m_max.z);
            }
        for (const auto& c : dm::checks(*dm::entry(id), made.B, {boxOf(m)}, 1)) std::printf("  check %s = %g %s\n", c.measure.c_str(), c.value, c.miss.c_str());
        return;
    }
    int runs = 0, fails = 0;
    const int seeds = std::getenv("DNURBS_DM74D_SEEDS") ? std::atoi(std::getenv("DNURBS_DM74D_SEEDS")) : 10;
    for (const std::string& id : dm::withStatus("ready")) {
        const Json& e = *dm::entry(id);
        for (const Mass& m : massesFor(e))
            for (int seed = 1; seed <= seeds; ++seed) {
                ++runs;
                std::string why;
                const bool ok = passes(id, m, seed, why);
                CHECK(ok);
                if (!ok) ++fails, std::printf("  %s on the %s, seed %d:%s\n", id.c_str(), m.name, seed, why.c_str());
            }
    }
    std::printf("  %d runs of ready entries (seeds 1-%d), %d failing\n", runs, seeds, fails);
}

namespace {
bool hasWord(const std::vector<std::string>& v, const std::string& x) { return std::find(v.begin(), v.end(), x) != v.end(); }
bool textHas(const std::string& t, const std::string& w)
{
    const bool h = t.find(w) != std::string::npos;
    if (!h) std::printf("  no '%s' in:\n%s\n", w.c_str(), t.c_str());
    return h;
}
}  // namespace

// Card 74D-1: the brief read: type, scale, site, climate, and what was assumed said.
TEST(design74d_brief_read)
{
    df::Given g;
    g.say = "河边的小民宿";
    df::Brief b = df::read(g);
    CHECK(hasWord(b.typology, "house") && hasWord(b.site, "riverside") && b.storeys == 2 && b.width == 12 && b.depth == 9);
    CHECK(std::fabs(b.height - 6.9) < 1e-9 && !b.renovation);
    CHECK(textHas(b.what, "guesthouse"));
    std::string assumed;
    for (const auto& a : b.assumed) assumed += a + "; ";
    CHECK(textHas(assumed, "footprint 12 x 9 m") && textHas(assumed, "climate: not said"));

    g.say = "70 年代板楼改造";
    b = df::read(g);
    CHECK(hasWord(b.typology, "slab") && b.renovation && b.storeys == 6 && b.width == 30 && b.depth == 12);  // "70 年代" is no storey count

    g.say = "a bus stop in a small town";
    b = df::read(g);
    CHECK(hasWord(b.typology, "pavilion") && hasWord(b.site, "village") && b.storeys == 1 && b.width == 7 && b.depth == 2.4 && b.height == 2.8);
    CHECK(textHas(b.what, "bus shelter"));

    // sizes and storeys in the words win over the programme's; given by name win over the words
    g.say = "an office slab 40 x 15 m, 8 storeys, by the river";
    b = df::read(g);
    CHECK(b.width == 40 && b.depth == 15 && b.storeys == 8 && hasWord(b.site, "riverside"));
    CHECK(std::fabs(b.height - (3.6 + 7 * 3.0)) < 1e-9);
    g.say = "一栋 20米×10米 的民宿，高 9 米";
    b = df::read(g);
    CHECK(b.width == 20 && b.depth == 10 && b.height == 9 && b.storeys == 3);
    g.width = 16, g.depth = 11, g.storeys = 3;
    b = df::read(g);
    CHECK(b.width == 16 && b.depth == 11 && b.storeys == 3);
    // nothing about the type: said as assumed
    df::Given n;
    n.say = "something nice";
    b = df::read(n);
    CHECK(!b.assumed.empty() && textHas(b.assumed.front(), "type: nothing in the words"));
    // the style: given, named by the words, else the quiet base
    df::Given s;
    s.say = "河边的小民宿";
    // card 74I: none named: a style written for the type (a guesthouse), said why; neutral only when none is
    const df::StyleChoice sc = df::chooseStyle(s, df::read(s));
    CHECK(sc.id != "neutral" && textHas(sc.why, "written for"));
    s.say = "a bus stop in a small town";
    CHECK(df::chooseStyle(s, df::read(s)).id == "neutral");
    s.say = "河边的小民宿";
    s.style = "kengo-kuma";
    CHECK(df::chooseStyle(s, df::read(s)).id == "kengo-kuma");
    s.style.clear();
    s.say = "a house like Kengo Kuma by the river";
    CHECK(df::chooseStyle(s, df::read(s)).id == "kengo-kuma");
}

// Card 74D-2/4: moves chosen for the three vague briefs: never two in conflict or in one slot, each one's signature
// showing on the brief's own mass (tried), the bus stop's canopy sized to the shelter, options offered.
TEST(design74d_briefs_read_and_moves_chosen)
{
    struct Want {
        const char* say;
        const char* first;
    };
    for (const Want& w : {Want{"河边的小民宿", "low-stilts"}, Want{"70 年代板楼改造", "resident-awnings"}, Want{"a bus stop in a small town", "coffered-landmark-canopy"}}) {
        df::Given g;
        g.say = w.say;
        const df::Brief b = df::read(g);
        const df::StyleChoice s = df::chooseStyle(g, b);
        const df::Choice c = df::chooseMoves(g, b, s.id, 1);
        const std::string text = df::readingText(b, s, c);
        if (std::getenv("DNURBS_DM74D_PRINT")) std::printf("---- %s\n%s", w.say, text.c_str());
        CHECK(c.why.empty() && c.moves.size() == 2);
        if (c.moves.size() != 2) continue;
        CHECK(c.moves[0].id == w.first);
        CHECK(c.moves[0].slot != c.moves[1].slot && !dm::conflict(c.moves[0].id, c.moves[1].id));
        std::vector<std::string> ids;
        for (const auto& p : c.moves) {
            ids.push_back(p.id);
            CHECK(!p.why.empty() && p.status != "needs_op");
        }
        const df::Trial t = df::trial(ids, b, s.id, 1);
        CHECK(t.why.empty() && t.failing.empty());
        CHECK(!c.options.empty() && c.options.size() <= 2);
        for (const auto& o : c.options) CHECK(o != ids && o.size() == 2);
        CHECK(textHas(text, "why: ") && textHas(text, "assumed (say it to change it)"));
    }
    // the bus stop: the canopy is its roof, so no second roof move (said), and tile patches that find no wall between
    // the shelter's windows are passed over (said)
    {
        df::Given g;
        g.say = "a bus stop in a small town";
        const df::Brief b = df::read(g);
        const df::Choice c = df::chooseMoves(g, b, "neutral", 1);
        std::string passed;
        for (const auto& p : c.passed) passed += p + "\n";
        // 74C4 (2026-12-03): open-sides came into the library, so the shelter is the canopy plus open sides (no wall
        // round the waiting space); no second roof move among the picks
        std::vector<std::string> ids;
        for (const auto& p : c.moves) ids.push_back(p.id);
        CHECK(std::find(ids.begin(), ids.end(), "coffered-landmark-canopy") != ids.end());
        CHECK(std::find(ids.begin(), ids.end(), "deep-floating-eaves") == ids.end());
        CHECK(std::find(ids.begin(), ids.end(), "open-sides") != ids.end() || textHas(passed, "deep-floating-eaves: a second roof move"));
        CHECK(!c.moves.empty() && !c.moves[0].missing.empty() && !c.moves[0].workaround.empty());  // partial: what is missing and the workaround
    }
    // moves given by id: used as they are; a needs_op one or a conflict refused with why
    {
        df::Given g;
        g.say = "a guesthouse";
        g.moves = {"umbrella-roof", "low-stilts"};
        df::Choice c = df::chooseMoves(g, df::read(g));
        CHECK(c.why.empty() && c.moves.size() == 2 && c.moves[0].id == "umbrella-roof");
        g.moves = {"rooms-stepping-down-slope"};
        c = df::chooseMoves(g, df::read(g));
        CHECK(textHas(c.why, "needs_op"));
        g.moves = {"low-stilts", "lifted-on-columns"};
        c = df::chooseMoves(g, df::read(g));
        CHECK(textHas(c.why, "conflicts"));
        g.moves = {"low-stilt"};
        c = df::chooseMoves(g, df::read(g));
        CHECK(textHas(c.why, "low-stilts"));
    }
}

// Card 74D-4: values sized to the mass (fit): a canopy to a 7 x 2.4 m shelter, the stacked blocks' slide to a 30 m
// slab; without a size the written ranges, as before; a params value wins; the checks' mins follow the mass.
TEST(design74d_fit_sizes_moves_to_the_mass)
{
    const dm::MassSize shelter{7, 2.4, 2.8}, slab{30, 12, 18.6};
    auto value = [](const dm::Resolved& r, const std::string& key) {
        for (const auto& p : r.picks)
            if (p.key == key) return std::atof(p.value.c_str());
        return -1.0;
    };
    const dm::Resolved free = dm::resolve("coffered-landmark-canopy", 1);
    CHECK(value(free, "overhang") >= 6 && value(free, "overhang") <= 8);
    for (int seed = 1; seed <= 10; ++seed) {
        const dm::Resolved r = dm::resolve("coffered-landmark-canopy", seed, Json(), shelter);
        CHECK(value(r, "overhang") >= 1.2 && value(r, "overhang") <= 0.65 * 2.4 + 1e-9);
        CHECK(value(r, "lift") <= 0.25 * 2.8 + 1e-9 && value(r, "column") <= 0.2);
        const dm::Resolved s = dm::resolve("stacked-cantilevered-blocks", seed, Json(), slab);
        CHECK(value(s, "shift") >= 0.12 * 30 - 1e-9 && value(s, "shift") <= 0.18 * 30 + 1e-9);
    }
    // the pick says where it came from
    bool said = false;
    for (const auto& p : dm::resolve("coffered-landmark-canopy", 1, Json(), shelter).picks) said = said || p.from.find("fit: 0.45-0.65 x short 2.4 m") != std::string::npos;
    CHECK(said);
    // params win over the fit
    auto ov = dn::json::parse(R"({"0.overhang": 3})");
    const dm::Resolved given = dm::resolve("coffered-landmark-canopy", 1, *ov, shelter);
    CHECK(given.ok && given.ops.items.size() == 1 && given.ops.items[0].num("overhang") == 3);
    // built on the shelter: the box shows under a canopy of its own size, the columns stand (a facade move beside them
    // keeps them), and the check's min follows the mass (0.4 x 2.4 m)
    df::Brief b;
    b.width = 7, b.depth = 2.4, b.height = 2.8, b.storeys = 1, b.groundStorey = b.storeyHeight = 2.8;
    const df::Trial t = df::trial({"coffered-landmark-canopy", "single-long-window"}, b, "neutral", 1);
    CHECK(t.why.empty() && t.failing.empty());
    {
        const dm::Resolved r1 = dm::resolve("coffered-landmark-canopy", 1, Json(), shelter), r2 = dm::resolve("single-long-window", 1, Json(), shelter);
        Json style, a, c2;
        std::string why;
        CHECK(st::resolve("neutral", style, why) && dm::applyTo(style, r1, a, why) && dm::applyTo(a, r2, c2, why));
        bld::Rules rules;
        rules.unit = 1, rules.detail = "simple", rules.units = "off";
        st::toRules(c2, rules, [](const std::string&) { return false; });
        bld::Input in;
        in.footprint.outer = {bld::Pt(0, 0), bld::Pt(7, 0), bld::Pt(7, 2.4), bld::Pt(0, 2.4)};
        in.height = 2.8;
        const bld::Building B = bld::build(in, rules, 0.001);
        int columns = 0, canopies = 0;
        double slabW = 0;
        for (const auto& p : B.pieces) {
            if (!p.brep) continue;
            if (p.kind == "column") ++columns;
            if (p.kind == "canopy") ++canopies;
            if (p.kind == "roof slab") slabW = p.brep->BoundingBox().m_max.x - p.brep->BoundingBox().m_min.x;
        }
        CHECK(columns >= 1 && canopies == 0);  // no entrance canopy under the slab (it is the canopy)
        CHECK(slabW > 7 && slabW < 7 + 2 * 1.6);
    }
    // a bad fit block is reported with why
    auto e = dn::json::parse(R"({
      "id": "test-fit", "name": "Test fit", "name_zh": "测试", "found_by": {"effect": ["宽出檐", "wide eaves"]},
      "applies": {"typology": ["house"]},
      "steps": [{"op": "deep_eaves", "depth": [1, 2], "fit": {"depth": {"of": "wide", "share": [0.1, 0.2]}, "at": {"of": "long", "share": 0.1}, "thickness": {"of": "short", "share": 9}}}],
      "check": [{"measure": "reach_out", "kind": "eave", "min": 1, "fit": {"of": "sideways", "share": 0.1}}],
      "status": "ready",
      "cases": [{"name": "A test case", "architects": "nobody", "year": 2020, "url": "https://example.org/x", "learned": "eaves give shade"}]
    })");
    CHECK(e.has_value());
    if (e) {
        const auto errs = dm::validate(*e);
        std::string all;
        for (const auto& x : errs) all += x + "\n";
        CHECK(textHas(all, "steps[0].fit.depth.of: long, short or height"));
        CHECK(textHas(all, "steps[0].fit.at: only a length the op reads"));
        CHECK(textHas(all, "steps[0].fit.thickness.share"));
        CHECK(textHas(all, "check[0].fit.of"));
    }
}

// Card 74D-1: get_guide topic=design_moves: the six steps, with their tools, needs_op, the options.
TEST(design74d_guide_topic)
{
    const auto* t = dn::findGuideTopic("design_moves");
    CHECK(t != nullptr);
    if (!t) return;
    const std::string text = dn::guideTopicText(*t);
    for (const char* w : {"1) Read the brief", "2) A base style", "3) Choose 2-3 signature moves", "4) Draw the values", "5) Check the signature first",
                          "6) Offer 2-3 options", "find_styles", "find_moves", "apply_move", "design_options", "intent op=design", "needs_op",
                          "workaround", "from=\"SW\"", "设计感", "signature move", "fit"})
        CHECK(textHas(text, w));
    int mcp = 0;
    for (const auto* e : dn::guideTopicExamples(*t)) mcp += e->needs == "MCP" ? 1 : 0;
    CHECK(mcp >= 3);
}

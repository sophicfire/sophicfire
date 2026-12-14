// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74K (docs/commands/batch74_design_moves_library.md "74K"): 74J's regressions fixed. A public programme that is not
// a hall of glass gets solid walls with upright punched windows (a terminal, a station and a shelter keep their glass);
// the programme's storeys and heights reach Building Rules (a chapel, a market: one tall storey); a reflecting pool only
// for a memorial or where the brief names water, and then on the approach, off the building, with a forecourt and a
// causeway; the style find_styles chose is kept for homes, guesthouses, hotels and kindergartens, and elsewhere traded only
// when the building as built hides the signature; the museum, the community centre, the park pavilion and the hotel pick
// as in 74I; mosque synonyms.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/ToolsFiles.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/ArchStyleLookup.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/DesignFlow.h"
#include "core/arch/DesignMoves.h"
#include "core/arch/DesignMovesApply.h"
#include "core/arch/MassRoles.h"
#include "opennurbs.h"
#include "testing.h"

namespace dm = dn::arch::design_moves;
namespace df = dn::arch::design_flow;
namespace bld = dn::arch::building;
namespace rl = dn::arch::roles;

namespace {

bool textHas(const std::string& t, const std::string& part) { return t.find(part) != std::string::npos; }

df::Given given(const char* say, double w = 0, double d = 0, double h = 0, int storeys = 0)
{
    df::Given g;
    g.say = say;
    g.width = w, g.depth = d, g.height = h, g.storeys = storeys;
    return g;
}

struct Flow {
    df::Brief b;
    df::StyleChoice s;
    df::Choice c;
    std::vector<std::string> ids() const
    {
        std::vector<std::string> o;
        for (const auto& p : c.moves) o.push_back(p.id);
        return o;
    }
    bool has(const std::string& id) const
    {
        const auto v = ids();
        return std::find(v.begin(), v.end(), id) != v.end();
    }
};

Flow flow(const df::Given& g)
{
    Flow f;
    f.b = df::read(g);
    f.s = df::chooseStyle(g, f.b);
    f.c = df::chooseMoves(g, f.b, f.s.id, 1);
    if (f.c.why.empty()) df::styleForMoves(g, f.b, f.s, f.c, 1);
    std::string ids;
    for (const auto& id : f.ids()) ids += id + " ";
    std::printf("    %-46s style %-26s moves %s\n", g.say.c_str(), f.s.id.c_str(), ids.c_str());
    return f;
}

bool tagged(const df::Brief& b, const std::string& tag)
{
    const auto t = df::massTags(b);
    return std::find(t.begin(), t.end(), tag) != t.end();
}

// Building Rules on a box of the brief's size in a style, the mass tagged as intent op=design tags it (or with its use
// alone: 74J's tag).
bld::Building built(const df::Brief& b, const std::string& style, bool allTags)
{
    dn::json::Value st;
    std::string why;
    CHECK(dn::arch::style::resolve(style, st, why));
    bld::Rules rules;
    rules.unit = 1;
    rules.detail = "simple";
    rules.units = "off";
    dn::arch::style::toRules(st, rules, [](const std::string&) { return false; });
    std::vector<std::string> tags = allTags ? df::massTags(b) : std::vector<std::string>{"function:" + b.function};
    const dn::nodes::MassUse u = rl::useOf(tags, {});
    bld::Input in;
    in.function = u.function, in.window = u.window, in.storeys = u.storeys;
    in.groundHeight = u.groundHeight, in.storeyHeight = u.storeyHeight, in.windowRatio = u.windowRatio;
    in.footprint.outer = {bld::Pt(0, 0), bld::Pt(b.width, 0), bld::Pt(b.width, b.depth), bld::Pt(0, b.depth)};
    in.height = b.height;
    return bld::build(in, rules, 0.001);
}

}  // namespace

// Card 74K-1: the quiet default. A kindergarten, a museum, a chapel are tagged with punched windows and a modest window
// ratio and built with windows, not 59F's curtain wall; a terminal, a station hall, a bus stop and an office keep glass.
TEST(design74k_quiet_public_default)
{
    for (const char* say : {"a kindergarten in a quiet neighbourhood", "a small art museum by the sea", "树林里的小教堂", "寒冷北方村子里的社区中心", "小镇上的图书馆"}) {
        const df::Brief b = df::read(given(say));
        CHECK(b.function == "public" && b.quiet);
        CHECK(tagged(b, "window:punched") && tagged(b, "window_ratio:0.3"));
        CHECK(textHas(df::readingText(b, {"neutral", "x"}, {}), "quiet walls"));
    }
    for (const char* say : {"一百米长的航站楼", "a large metro station hall", "a bus stop in a small town", "地铁站出入口", "a pavilion in a city park"}) {
        const df::Brief b = df::read(given(say));
        CHECK(!b.quiet);
        CHECK(!tagged(b, "window:punched"));
    }
    CHECK(!df::read(given("a 24-storey office tower in the city centre")).quiet);
    CHECK(df::massTags(df::read(given("河边的小民宿"))) == std::vector<std::string>{"function:residential"});
    // the tags read back on a mass
    const dn::nodes::MassUse u = rl::useOf({"function:public", "storeys:1", "ground_height:8", "storey_height:8", "window:punched", "window_ratio:0.3"}, {});
    CHECK(u.function == "public" && u.storeys == 1 && u.groundHeight == 8 && u.storeyHeight == 8 && u.window == "punched" && u.windowRatio == 0.3);
    CHECK(rl::useOf({"window:bogus", "storeys:x", "ground_height:0.5"}, {}).empty());
    CHECK(rl::useOf({}, {{"Arch.Storeys", "2"}, {"Arch.Window", "ribbon"}}).storeys == 2);
    // built: neutral, the kindergarten's 30 x 16 x 7 m box
    const df::Brief kg = df::read(given("a kindergarten in a quiet neighbourhood", 30, 16, 7, 2));
    const bld::Building glass = built(kg, "neutral", false), quiet = built(kg, "neutral", true);
    std::printf("    kindergarten in neutral: %s (%s) with its use alone, %s with the quiet tags\n", glass.facade.c_str(), glass.facadeWhy.c_str(), quiet.facade.c_str());
    CHECK(glass.ok && glass.facade == "curtainwall");
    CHECK(quiet.ok && quiet.facade == "windows");
    CHECK(quiet.storeys.size() == 2);
}

// Card 74K-4: the programme's storey heights reach Building Rules: an 8 m chapel and a market are one tall storey (74J:
// two storeys of a public building's 5.4 and 4.5 m); a 9 m library two of 4.5 m.
TEST(design74k_programme_storeys)
{
    const df::Brief chapel = df::read(given("树林里的小教堂", 16, 9, 8, 1));
    CHECK(tagged(chapel, "storeys:1") && tagged(chapel, "ground_height:8"));
    const bld::Building c0 = built(chapel, "gunnar-asplund-classical", false), c1 = built(chapel, "gunnar-asplund-classical", true);
    std::printf("    chapel 8 m in Asplund: %zu storeys with its use alone, %zu with the programme's heights (%.1f m)\n", c0.storeys.size(), c1.storeys.size(),
                c1.storeys.empty() ? 0.0 : c1.storeys[0].height);
    CHECK(c0.ok && c0.storeys.size() >= 2);
    CHECK(c1.ok && c1.storeys.size() == 1 && std::fabs(c1.storeys[0].height - 8) < 0.01);
    const df::Brief market = df::read(given("a covered market on a town square", 40, 24, 8, 1));
    const bld::Building m1 = built(market, "neutral", true);
    CHECK(m1.ok && m1.storeys.size() == 1);
    const df::Brief library = df::read(given("小镇上的图书馆", 30, 20, 9, 2));
    CHECK(tagged(library, "ground_height:4.5") && tagged(library, "storey_height:4.5"));
    const bld::Building l1 = built(library, "neutral", true);
    CHECK(l1.ok && l1.storeys.size() == 2);
    // the brief's own size: storeys scaled to the height asked (a 14 m terminal in two storeys of 7 m)
    const df::Brief terminal = df::read(given("一百米长的航站楼", 100, 36, 14, 2));
    CHECK(tagged(terminal, "ground_height:7") && tagged(terminal, "storey_height:7"));
    // homes keep Building Rules' own
    CHECK(!tagged(df::read(given("a resort hotel by the beach", 60, 16, 17, 5)), "storeys:5"));
}

// Card 74K-2: a reflecting pool only for a memorial or where the brief names water; for the memorial it stands on the
// approach, off the building, a forecourt before it and a causeway across it.
TEST(design74k_pool_only_for_memorials)
{
    const Flow kg = flow(given("a kindergarten in a quiet neighbourhood", 30, 16, 7, 2));
    CHECK(!kg.has("reflecting-pool"));
    const Flow chapel = flow(given("树林里的小教堂", 16, 9, 8, 1));
    CHECK(!chapel.has("reflecting-pool"));
    CHECK(chapel.has("roof-lantern"));
    CHECK(df::read(given("a chapel by a reflecting pool")).water);
    CHECK(!df::read(given("河边的小民宿")).water);  // a river is the site, not a pool
    const Flow memorial = flow(given("a quiet memorial hall for a flood", 30, 30, 6, 1));
    CHECK(memorial.b.memorial);
    CHECK(memorial.has("reflecting-pool"));
    // the pool as the memorial builds it
    dn::Document doc;
    dn::CommandRunner runner{doc};
    dn::CommandFilePlayer player{runner};
    doc.setUnits(ON::LengthUnitSystem::Meters);
    doc.setAbsoluteTolerance(0.001);
    runner.onFinished([&](const std::string&) { player.commandEnded(true); });
    runner.onCancelled([&](const std::string&) { player.commandEnded(false); });
    player.play(dn::commandFileLines("Box 0,0,0 30,30,0 6"), "test");
    const dn::ObjectId mass = doc.objects().back().id;
    doc.setObjectTags(mass, df::massTags(memorial.b));
    dm::ApplyArgs a;
    a.id = "reflecting-pool", a.target = mass, a.seed = 1;
    doc.beginUndo("[AI] apply_move");
    const dm::Applied r = dm::apply(doc, a);
    doc.endUndo();
    if (!r.ok) {
        std::printf("    apply_move reflecting-pool: %s\n", r.why.c_str());
        for (const auto& p : dm::problems()) std::printf("      %s\n", p.c_str());
    }
    CHECK(r.ok);
    std::string lines;
    for (const auto& l : r.moveLines) lines += l + "\n";
    std::printf("    %s", lines.c_str());
    CHECK(textHas(lines, "edge flush") && textHas(lines, "forecourt") && textHas(lines, "causeway"));
    // off the building by 8 m or more
    double gap = 0;
    if (const size_t at = lines.find(" deep, edge flush, "); at != std::string::npos) gap = std::atof(lines.c_str() + at + 19);
    CHECK(gap >= 8);
    for (const auto& k : r.checks) CHECK(k.pass);
}

// Card 74K-3: the style find_styles chose is kept for homes, guesthouses, hotels and kindergartens; elsewhere it gives way
// only when the building as built hides the signature (measured on a trial build), said.
TEST(design74k_style_kept_where_it_fits)
{
    for (const char* say : {"a resort hotel by the beach", "a kindergarten in a quiet neighbourhood", "河边的小民宿"}) {
        const df::Given g = given(say);
        const df::Brief b = df::read(g);
        CHECK(b.keepStyle);
        df::StyleChoice s = df::chooseStyle(g, b);
        const std::string first = s.id;
        df::Choice c = df::chooseMoves(g, b, s.id, 1);
        CHECK(!df::styleForMoves(g, b, s, c, 1));
        CHECK(s.id == first);
    }
    // a hotel and a kindergarten as in 74I
    const Flow hotel = flow(given("a resort hotel by the beach", 60, 16, 17, 5));
    CHECK(hotel.s.id == "dong-gong");
    CHECK(!hotel.has("open-courtyard"));
    const Flow kg = flow(given("a kindergarten in a quiet neighbourhood", 30, 16, 7, 2));
    CHECK(kg.s.id == "atelier-deshaus");
    // the terminal still trades a style that walls in its columns, measured on the building
    const df::Given g = given("一百米长的航站楼", 100, 36, 14, 2);
    const df::Brief b = df::read(g);
    df::StyleChoice s{"zhang-ke", "find_styles \"x\": written for a long hall"};
    df::Choice c = df::chooseMoves(g, b, s.id, 1);
    const std::string hides = df::builtHides("zhang-ke", c.moves, b, 1);
    {
        std::vector<std::string> ids;
        for (const auto& p : c.moves) ids.push_back(p.id);
        const df::Trial t = df::trial(ids, b, "zhang-ke", 1, false, true);
        std::printf("    zhang-ke as built (window ratio %.2f, courts %.2f, terraces %.0f, walls out %.1f m) with %zu moves: %s\n", t.windowRatio, t.courtShare, t.terraces,
                    t.wallBeyond, c.moves.size(), hides.c_str());
    }
    if (!hides.empty()) {
        CHECK(textHas(hides, "as built"));
        CHECK(df::styleForMoves(g, b, s, c, 1));
        CHECK(s.id != "zhang-ke" && textHas(s.why, "zhang-ke passed over"));
    }
    CHECK(flow(g).has("flared-columns"));
}

// Card 74K-3: the museum, the community centre and the park pavilion pick by the words as in 74I (74J's own-moves-first
// gave a flat box, a suburban roof, a house); the programmes whose own moves won keep them.
TEST(design74k_own_moves_only_where_they_won)
{
    for (const char* say : {"a small art museum by the sea", "寒冷北方村子里的社区中心", "a pavilion in a city park", "a resort hotel by the beach", "a kindergarten in a quiet neighbourhood"})
        CHECK(!df::read(given(say)).ownMoves);
    for (const char* say : {"一百米长的航站楼", "a covered market on a town square", "地铁站出入口", "社区里的小学", "小镇上的图书馆", "树林里的小教堂", "a quiet memorial hall for a flood",
                            "a bus stop in a small town", "a mosque in the old town"})
        CHECK(df::read(given(say)).ownMoves);
    const Flow museum = flow(given("a small art museum by the sea", 40, 24, 10, 2));
    CHECK(museum.has("coffered-landmark-canopy"));
    const Flow park = flow(given("a pavilion in a city park", 14, 9, 4.5, 1));
    CHECK(park.has("wall-plates-run-past"));  // 74I's walls running past the roof
    CHECK(!park.has("open-sides"));
    const Flow centre = flow(given("寒冷北方村子里的社区中心", 24, 14, 8, 2));
    CHECK(centre.s.id == "dong-gong" && centre.has("glass-roofed-atrium"));
    CHECK(flow(given("a covered market on a town square", 40, 24, 8, 1)).has("open-sides"));
}

// Card 74K-4: mosque synonyms (a masjid, 礼拜寺) read as a mosque, and find_styles' words group them.
TEST(design74k_mosque_synonyms)
{
    for (const char* say : {"a masjid in the old town", "老城里的礼拜寺", "一座清真寺", "a mosque with a courtyard"}) {
        const df::Brief b = df::read(given(say));
        std::printf("    %-30s %s (%s)\n", say, b.what.c_str(), b.typeWords.c_str());
        CHECK(textHas(b.typeWords, "mosque"));
        CHECK(b.function == "public");
    }
    bool grouped = false;
    for (const auto& term : dn::arch::lookup::queryTerms("masjid"))
        grouped = grouped || std::find(term.begin(), term.end(), "mosque") != term.end();
    CHECK(grouped);
}

// DNURBS_74K_PROBE="<brief>|<w>,<d>,<h>,<storeys>|<style>|<id>,<id>": the measures of those moves as built in that style.
TEST(design74k_probe)
{
    const char* p = std::getenv("DNURBS_74K_PROBE");
    if (!p) return;
    const std::string s = p;
    const size_t a = s.find('|'), b = s.find('|', a + 1), c = s.find('|', b + 1);
    double w = 0, d = 0, h = 0;
    int n = 0;
    std::sscanf(s.substr(a + 1, b - a - 1).c_str(), "%lf,%lf,%lf,%d", &w, &d, &h, &n);
    const df::Brief br = df::read(given(s.substr(0, a).c_str(), w, d, h, n));
    std::vector<std::string> ids;
    std::vector<df::Pick> picks;
    for (size_t at = c + 1, e; at < s.size(); at = e + 1) {
        e = s.find(',', at);
        if (e == std::string::npos) e = s.size();
        ids.push_back(s.substr(at, e - at));
        picks.push_back(df::Pick{ids.back(), "ready", df::slotOf(ids.back()), "", {}, ""});
    }
    const std::string style = s.substr(b + 1, c - b - 1);
    const df::Trial t = df::trial(ids, br, style, 1, false, true);
    std::printf("    %s in %s: why %s, window ratio %.2f, courts %.2f, terraces %.0f, walls out %.1f, open sides %.0f; hides: %s\n", br.what.c_str(), style.c_str(), t.why.c_str(), t.windowRatio,
                t.courtShare, t.terraces, t.wallBeyond, t.openSides, df::builtHides(style, picks, br, 1).c_str());
    for (const auto& [id, bad] : t.failing)
        for (const auto& x : bad) std::printf("      %s: %s\n", id.c_str(), x.c_str());
}

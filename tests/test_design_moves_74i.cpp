// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74I (docs/commands/batch74_design_moves_library.md "74I"): the design flow fixed from 74F's scoring and blind
// judging. A ready entry may lack variants (variants_missing) and stay ready; find_styles reads words, not letters (no
// "a", "in", "the", bare numbers; a decade as a period; rare words weigh more), and the 20 briefs' first styles are
// plausible; intent op=design takes a style written for the brief's type (neutral, said why, when none is); a public
// programme's signature is a typology move, not a facade alone; a metro entrance gets a shelter's moves and a footbridge
// none (said); trials run on a shorter box when the checks allow it and agree with the whole one.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/ToolsFiles.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/ArchStyleLookup.h"
#include "core/arch/DesignFlow.h"
#include "core/arch/DesignMoves.h"
#include "core/arch/DesignMovesApply.h"
#include "core/nodes/Json.h"
#include "opennurbs.h"
#include "testing.h"

namespace dm = dn::arch::design_moves;
namespace df = dn::arch::design_flow;
namespace st = dn::arch::style;
namespace lk = dn::arch::lookup;
using Json = dn::json::Value;

namespace {

bool textHas(const std::string& t, const std::string& part) { return t.find(part) != std::string::npos; }

// The 20 briefs of tools/eval/design_briefs_74f.json with their sizes.
struct Brief74 {
    const char* id;
    const char* say;
    double w, d, h;
    int storeys;
};
const Brief74 kBriefs[] = {
    {"b01", "河边的小民宿", 12, 9, 6.4, 2},
    {"b02", "70 年代板楼改造", 30, 12, 18.6, 6},
    {"b03", "a bus stop in a small town", 7, 2.4, 2.8, 1},
    {"b04", "沙漠里的客房", 18, 8, 3.6, 1},
    {"b05", "a tropical villa on a busy street", 16, 12, 7, 2},
    {"b06", "一百米长的航站楼", 100, 36, 14, 2},
    {"b07", "a 24-storey office tower in the city centre", 28, 28, 96, 24},
    {"b08", "社区里的小学", 48, 18, 12, 3},
    {"b09", "a kindergarten in a quiet neighbourhood", 30, 16, 7, 2},
    {"b10", "小镇上的图书馆", 30, 20, 9, 2},
    {"b11", "a small art museum by the sea", 40, 24, 10, 2},
    {"b12", "创意园区里的小办公楼", 36, 16, 15, 4},
    {"b13", "a covered market on a town square", 40, 24, 8, 1},
    {"b14", "地铁站出入口", 12, 6, 4, 1},
    {"b15", "a pavilion in a city park", 14, 9, 4.5, 1},
    {"b16", "跨河的步行桥", 40, 4, 3, 1},
    {"b17", "a resort hotel by the beach", 60, 16, 17, 5},
    {"b18", "树林里的小教堂", 16, 9, 8, 1},
    {"b19", "a quiet memorial hall for a flood", 30, 30, 6, 1},
    {"b20", "寒冷北方村子里的社区中心", 24, 14, 8, 2},
};

df::Given givenOf(const Brief74& b)
{
    df::Given g;
    g.say = b.say;
    g.width = b.w, g.depth = b.d, g.height = b.h, g.storeys = b.storeys;
    return g;
}

std::string firstStyle(const std::string& words)
{
    for (const auto& f : st::find(words, {}, {}, {}, 5))
        if (f.id != "neutral") return f.id;
    return "";
}

}  // namespace

// Card 74I-1: an entry whose signature runs and only a variant is missing stays ready (variants_missing); the 7 74H
// had made partial are ready again (the 74D seed test covers them), and the format checks the field.
TEST(design74i_ready_with_missing_variants)
{
    CHECK(dm::problems().empty());
    for (const std::string& p : dm::problems()) std::printf("    %s\n", p.c_str());
    const std::vector<std::string> back = {"raised-gable-walls", "open-courtyard",    "scattered-windows", "undulating-facade",
                                           "lifted-on-columns",  "fine-stick-screen", "folded-plate-roof"};
    const auto ready = dm::withStatus("ready");
    for (const std::string& id : back) {
        const Json* e = dm::entry(id);
        CHECK(e && e->str("status") == "ready" && !e->get("missing"));
        CHECK(e && e->get("variants_missing") && !e->get("variants_missing")->items.empty());
        CHECK(std::find(ready.begin(), ready.end(), id) != ready.end());
        // said where a client reads it: describe_move and the resolved entry
        std::string why;
        CHECK(textHas(dm::describeText(id, 1, why), "Variants it cannot make yet"));
        CHECK(!dm::resolve(id, 1).variantsMissing.empty());
    }
    // the format: allowed on ready, refused on needs_op, items checked like missing's
    Json e = *dm::entry("folded-plate-roof");
    CHECK(dm::validate(e).empty());
    Json bad = e;
    bad.set("status", Json::string("needs_op"));
    Json m = Json::array();
    Json x = Json::object();
    x.set("op", Json::string("folded_roof.stagger")), x.set("what", Json::string("staggered folds")), x.set("cases", Json::number(1));
    m.push(x);
    bad.set("missing", m);
    bool refused = false;
    for (const std::string& p : dm::validate(bad)) refused = refused || textHas(p, "variants_missing: a needs_op entry");
    CHECK(refused);
    Json noCases = e;
    Json m2 = Json::array();
    Json y = Json::object();
    y.set("op", Json::string("folded_roof.stagger")), y.set("what", Json::string("staggered folds"));
    m2.push(y);
    noCases.set("variants_missing", m2);
    bool caught = false;
    for (const std::string& p : dm::validate(noCases)) caught = caught || textHas(p, "variants_missing[0]");
    CHECK(caught);
    // and ranked as ready (not the partial's 0.85)
    dm::Query q;
    q.words = "folded plate roof";
    const auto rows = dm::find(q).rows;
    CHECK(!rows.empty() && rows[0].id == "folded-plate-roof" && rows[0].status == "ready");
}

// Card 74I-2: find_styles reads words: filler, bare numbers and letters inside other words are not matches; a decade is
// a period; the 20 briefs' first styles are plausible for them (the expectations written by hand).
TEST(design74i_find_styles_reads_words)
{
    auto flat = [](const std::string& s) {
        std::set<std::string> out;
        for (const auto& t : lk::queryTerms(s))
            for (const auto& w : t) out.insert(w);
        return out;
    };
    const auto bus = flat("a bus stop in a small town");
    for (const char* w : {"a", "in", "small", "town", "stop"}) CHECK(!bus.count(w));
    CHECK(bus.count("bus stop"));
    const auto slab = flat("70 年代板楼改造");
    CHECK(slab.count("@decade:1970") && !slab.count("70") && slab.count("板楼") && slab.count("renovation"));
    CHECK(flat("the 1970s").count("@decade:1970") && flat("60s housing").count("@decade:1960"));
    const auto tower = flat("a 24-storey office tower in the city centre");
    CHECK(!tower.count("24") && !tower.count("storey") && tower.count("office") && tower.count("tower"));
    CHECK(flat("河边的小民宿").count("guesthouse") && !flat("河边的小民宿").count("的"));
    // the four the blind judge saw go wrong, and a name and a work still found
    CHECK(firstStyle("70 年代板楼改造") != "adolf-loos");
    CHECK(firstStyle("a 24-storey office tower in the city centre") != "qing-official");
    CHECK(firstStyle("a tropical villa on a busy street") == "tropical-modernism");
    CHECK(firstStyle("a bus stop in a small town") != "le-corbusier");
    CHECK(firstStyle("le corbusier") == "le-corbusier" || textHas(firstStyle("le corbusier"), "le-corbusier"));
    CHECK(firstStyle("Villa Savoye").rfind("le-corbusier", 0) == 0);
    CHECK(firstStyle("brick") != "");
    // the 20 briefs: the first style is one written for the type or the place ("" = none: neutral)
    const std::map<std::string, std::set<std::string>> plausible = {
        {"b01", {"diaojiaolou", "paul-rudolph", "feng-jizhong", "wang-shu"}},                  // stilt houses by water, guesthouses
        {"b02", {"loft-warehouse", "zhu-pei", "charles-correa", "international-style", "brutalism"}},  // conversions, 1970s housing
        {"b03", {""}},                                                                          // nothing written for a bus stop
        {"b04", {"richard-neutra", "a-quincy-jones", "mid-century-modern", "organic", "pueblo"}},  // desert houses
        {"b05", {"tropical-modernism"}},
        {"b06", {"zhang-ke", "kisho-kurokawa", "eero-saarinen", "richard-rogers"}},             // terminals, airports
        {"b07", {"chicago-school", "rem-koolhaas", "mies-van-der-rohe-american", "norman-foster", "art-deco"}},  // office towers
        {"b08", {"francis-kere", "li-xiaodong", "open-architecture", "alvaro-siza"}},           // schools
        {"b09", {"atelier-deshaus"}},                                                           // a kindergarten among its works
        {"b10", {"dong-gong", "gunnar-asplund", "li-xiaodong", "ma-qingyun", "zhang-lei"}},     // libraries
        {"b11", {"louis-kahn", "open-architecture", "alvaro-siza", "tadao-ando"}},              // museums, by the sea
        {"b12", {"loft-warehouse", "peter-behrens", "rem-koolhaas", "hua-li", "neri-hu"}},     // a creative park's old factories, offices
        {"b13", {"mvrdv", "loft-warehouse"}},                                                   // a market hall
        {"b14", {"art-nouveau", "rem-koolhaas", "kunio-maekawa"}},                              // metro entrances
        {"b15", {"ma-yansong", "urbanus", "bernard-tschumi", "feng-jizhong", "sou-fujimoto"}},  // park pavilions
        {"b16", {"li-xiaodong", "yung-ho-chang", "zaha-hadid-late", "santiago-calatrava"}},     // bridges
        {"b17", {"edward-killingsworth", "arne-jacobsen", "dong-gong", "streamline-moderne"}},  // resort hotels by the sea
        {"b18", {"gunnar-asplund-classical", "sigurd-lewerentz", "gunnar-asplund", "peter-zumthor"}},  // woodland chapels
        {"b19", {"etienne-louis-boullee", "kenzo-tange", "peter-eisenman", "liu-jiakun"}},      // memorials
        {"b20", {"hua-li", "dong-gong", "scandinavian", "ma-yansong"}},                         // northern villages, community
    };
    int ok = 0;
    for (const Brief74& b : kBriefs) {
        const std::string top = firstStyle(b.say);
        const bool good = plausible.at(b.id).count(top) > 0;
        ok += good;
        std::printf("    %s %-44s -> %s%s\n", b.id, b.say, top.empty() ? "(none)" : top.c_str(), good ? "" : "   NOT EXPECTED");
        CHECK(good);
    }
    std::printf("    %d of 20 plausible\n", ok);
}

// Card 74I-3: with no style named, the flow takes one written for the brief's type, else neutral, and says which and why.
TEST(design74i_flow_takes_a_style_for_the_type)
{
    std::map<std::string, std::string> got;
    for (const Brief74& b : kBriefs) {
        const df::Given g = givenOf(b);
        const df::StyleChoice s = df::chooseStyle(g, df::read(g));
        got[b.id] = s.id;
        std::printf("    %s %-44s -> %s\n", b.id, b.say, s.id.c_str());
        CHECK(!s.why.empty());
        if (s.id == "neutral") CHECK(textHas(s.why, "no style in the library is written for") || textHas(s.why, "no style named"));
        else if (b.id != std::string("b05")) CHECK(textHas(s.why, "find_styles") && textHas(s.why, "written for"));
    }
    CHECK(got["b09"] == "atelier-deshaus");   // its works list a kindergarten
    CHECK(got["b18"].rfind("gunnar-asplund", 0) == 0 || got["b18"] == "sigurd-lewerentz");  // the woodland chapel
    CHECK(got["b05"] == "tropical-modernism");  // named in the words: as before
    CHECK(got["b03"] == "neutral");             // nothing written for a bus stop
    CHECK(got["b14"] == "neutral");             // art nouveau's metro entrances are a historic style
    CHECK(got["b08"] != "prairie");             // "Prairie School" is a movement, not a school
    int fitting = 0;
    for (const auto& [id, s] : got) fitting += s != "neutral";
    std::printf("    %d of 20 take a style written for their type\n", fitting);
    CHECK(fitting >= 14);
}

// Card 74I-4 and 6: a public programme's signature is a typology move, never a facade move alone; a move for another
// type is not used (a metro entrance: no pediment, a shelter's moves); with nothing that fits (a footbridge), none, said.
TEST(design74i_moves_fit_the_type)
{
    std::map<std::string, df::Choice> got;
    for (const Brief74& b : kBriefs) {
        const df::Given g = givenOf(b);
        const df::Brief br = df::read(g);
        const df::Choice c = df::chooseMoves(g, br, df::chooseStyle(g, br).id, 1);
        CHECK(c.why.empty());
        std::string ids;
        for (const auto& p : c.moves) ids += p.id + "[" + p.slot + "] ";
        std::printf("    %s %-44s %s%s\n", b.id, b.say, ids.c_str(), c.note.empty() ? "" : "(note)");
        // never a move for another type, never a monument's move on a non-monument, never old-and-new on a new building
        for (const auto& p : c.moves) {
            // its typology fits the type read
            const Json* ap = dm::entry(p.id)->get("applies");
            bool fits = false;
            for (const Json& t : ap->get("typology")->items)
                fits = fits || t.s == "any" || std::find(br.typology.begin(), br.typology.end(), t.s) != br.typology.end();
            CHECK(fits || br.typology.empty());
            CHECK(!(p.id == "old-and-new-parts" && !br.renovation));
            if (!br.monument) CHECK(p.id != "central-dome" && p.id != "front-pediment" && p.id != "freestanding-dome");
        }
        if (br.typologyLed)
            CHECK(c.moves.empty() || std::any_of(c.moves.begin(), c.moves.end(), [](const df::Pick& p) {
                      return p.slot != "skin" && p.slot != "wall" && p.slot != "materials" && p.slot != "elements";
                  }) || textHas(c.note, "no signature"));
        got[b.id] = c;
    }
    // school, kindergarten, hotel, chapel: board-formed-concrete-grid is never the only signature
    for (const char* id : {"b08", "b09", "b17", "b18"}) {
        const auto& m = got[id].moves;
        CHECK(!(m.size() == 1 && m[0].id == "board-formed-concrete-grid"));
        CHECK(!m.empty());
    }
    // the metro entrance: a shelter's moves, no pediment
    for (const auto& p : got["b14"].moves) {
        CHECK(p.id != "front-pediment");
        const Json* ap = dm::entry(p.id)->get("applies");
        bool pav = false;
        for (const Json& t : ap->get("typology")->items) pav = pav || t.s == "pavilion";
        CHECK(pav);
    }
    // the footbridge: nothing fits, said with the reading that would fill it
    // the footbridge (74C9): bridge moves now (side girders as parapets, fins, rings), none of a building's
    CHECK(!got["b16"].moves.empty());
    for (const auto& p : got["b16"].moves) {
        bool bridge = false;
        for (const Json& t : dm::entry(p.id)->get("applies")->get("typology")->items) bridge = bridge || t.s == "bridge";
        CHECK(bridge);
    }
    // the tower and the community centre: no dome (74F)
    for (const char* id : {"b07", "b20"})
        for (const auto& p : got[id].moves) CHECK(p.id != "central-dome");
}

// Card 74I-5: apply_move under=[...] builds the moves once: the moves laid under are on the building (in the stack, their
// values drawn and answered, their checks measured) as when applied one by one.
TEST(design74i_moves_built_once)
{
    auto run = [](const std::vector<std::string>& under, const std::string& id) {
        dn::Document doc;
        doc.setUnits(ON::LengthUnitSystem::Meters);
        doc.setAbsoluteTolerance(0.001);
        dn::CommandRunner runner(doc);
        dn::CommandFilePlayer player(runner);
        runner.onFinished([&](const std::string&) { player.commandEnded(true); });
        runner.onCancelled([&](const std::string&) { player.commandEnded(false); });
        player.play(dn::commandFileLines("Box 0,0,0 12,9,0 6.4"), "test");
        dm::ApplyArgs a;
        a.id = id, a.target = doc.objects().back().id, a.seed = 1, a.under = under;
        doc.beginUndo("[AI] apply_move " + id);
        dm::Applied r = dm::apply(doc, a);
        doc.endUndo();
        return r;
    };
    const auto t0 = std::chrono::steady_clock::now();
    const dm::Applied once = run({"low-stilts"}, "fine-stick-screen");
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    CHECK(once.ok);
    CHECK(once.stack.size() == 2 && once.stack[0].str("move") == "low-stilts" && once.stack[1].str("move") == "fine-stick-screen");
    CHECK(once.underPicks.size() == 1 && !once.underPicks[0].second.empty());
    CHECK(textHas(once.text, "Values drawn for low-stilts (laid under"));
    CHECK(once.others.size() == 1 && once.others[0].first == "low-stilts");
    for (const auto& c : once.checks) CHECK(c.pass);
    for (const auto& [mid, cs] : once.others)
        for (const auto& c : cs) CHECK(c.pass);
    std::printf("    two moves in one build: %.2f s, %zu objects\n", s, once.made.size());
    // a needs_op move is refused under as on its own; an unknown one too
    CHECK(!run({"raked-piers"}, "fine-stick-screen").ok);  // a needs_op move (wavy-roof is ready since 74C6)
    CHECK(!run({"no-such-move"}, "fine-stick-screen").ok);
}

// Card 74I-5: a trial on the shorter box says what the whole-height one says, for every candidate the briefs over 3
// storeys rank (each alone, in the style the flow takes), and the short one is faster.
TEST(design74i_short_trials_agree)
{
    int compared = 0, disagree = 0;
    double shortS = 0, fullS = 0;
    for (const Brief74& b : kBriefs) {
        if (b.storeys <= 3) continue;
        const df::Given g = givenOf(b);
        const df::Brief br = df::read(g);
        const df::StyleChoice sc = df::chooseStyle(g, br);
        dm::Query q;
        q.words = b.say, q.typology = br.typology, q.site = br.site, q.climate = br.climate, q.storeys = br.storeys, q.limit = 12;
        for (const dm::Found& f : dm::find(q).rows) {
            if (f.status == "needs_op" || df::fullHeightTrial({f.id})) continue;
            const auto t0 = std::chrono::steady_clock::now();
            const df::Trial s = df::trial({f.id}, br, sc.id, 7);
            const auto t1 = std::chrono::steady_clock::now();
            const df::Trial w = df::trial({f.id}, br, sc.id, 7, true);
            const auto t2 = std::chrono::steady_clock::now();
            shortS += std::chrono::duration<double>(t1 - t0).count(), fullS += std::chrono::duration<double>(t2 - t1).count();
            const bool okS = s.why.empty() && s.failing.empty(), okW = w.why.empty() && w.failing.empty();
            ++compared;
            if (okS != okW) {
                ++disagree;
                std::printf("    %s %s: short (%.1f m) %s, whole (%.1f m) %s\n", b.id, f.id.c_str(), s.height, okS ? "passes" : "fails", w.height, okW ? "passes" : "fails");
            }
        }
    }
    std::printf("    %d candidates compared, %d disagree; short %.1f s, whole %.1f s\n", compared, disagree, shortS, fullS);
    CHECK(compared >= 20);
    CHECK(disagree == 0);
    CHECK(shortS < fullS);
}

// DNURBS_74I_PROBE=1: what find_styles, the style choice and the moves give for each brief (no checks).
TEST(design74i_probe)
{
    if (!std::getenv("DNURBS_74I_PROBE")) return;
    for (const Brief74& b : kBriefs) {
        std::printf("== %s %s\n", b.id, b.say);
        std::string terms;
        for (const auto& t : lk::queryTerms(b.say)) terms += "[" + t.front() + (t.size() > 1 ? "+" + std::to_string(t.size() - 1) : "") + "] ";
        std::printf("   terms: %s\n", terms.c_str());
        int n = 0;
        for (const auto& f : st::find(b.say, {}, {}, {}, 5)) std::printf("   %d. %s %.2f %s\n", ++n, f.id.c_str(), f.score, f.why.c_str());
        const df::Given g = givenOf(b);
        const df::Brief br = df::read(g);
        const df::StyleChoice sc = df::chooseStyle(g, br);
        const auto t0 = std::chrono::steady_clock::now();
        const df::Choice c = df::chooseMoves(g, br, sc.id, 1);
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::printf("   %.2f s\n%s", s, df::readingText(br, sc, c).c_str());
        if (const char* one = std::getenv("DNURBS_74I_PROBE_TRIALS"); one && std::string(one) == b.id)
            for (const auto& ids : std::vector<std::vector<std::string>>{{"twisting-tower"}, {"vertical-fins"}, {"twisting-tower", "vertical-fins"}, {"served-and-servant-towers"}})
                for (bool full : {false, true}) {
                    const auto t1 = std::chrono::steady_clock::now();
                    const df::Trial t = df::trial(ids, br, sc.id, std::atoi(std::getenv("DNURBS_74I_SEED") ? std::getenv("DNURBS_74I_SEED") : "1"), full);
                    std::printf("   trial %s%s %s: %.2f s, %.1f m, %d pieces, %zu failing %s\n", ids[0].c_str(), ids.size() > 1 ? "+" : "", full ? "whole" : "short",
                                std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count(), t.height, t.pieces, t.failing.size(), t.why.c_str());
                }
        if (std::getenv("DNURBS_74I_PROBE_FULL")) {  // the chosen moves built whole, in the style and in neutral
            std::vector<std::string> ids;
            for (const auto& p : c.moves) ids.push_back(p.id);
            for (const std::string& style : {sc.id, std::string("neutral")}) {
                const auto t1 = std::chrono::steady_clock::now();
                const df::Trial t = df::trial(ids, br, style, 2, true);
                std::printf("   whole %s: %.2f s %d pieces %s\n", style.c_str(), std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count(), t.pieces, t.why.c_str());
            }
        }
    }
}

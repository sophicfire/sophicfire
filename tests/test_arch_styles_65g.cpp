// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 65G (docs/commands/batch65_arch_style_quality.md "65G"): architectural styles for AI clients. find_styles by a
// move (by its id, its words, its Chinese name, or a query that only asks it), by plan type and by material; the profile
// describe_style starts with (moves with their parameters, criteria with what moves them, type, materials, differs);
// the remedy table check style_fit names for a missed criterion, each row checked on a neutral slab; ArchMove's KeepAs=
// and Replace=; and the loop the guide teaches (get_guide topic=style_loop) driven end to end on one style through the
// calls the MCP tools make: find, describe, ArchStyle, check style_fit, ArchMove a move at a time, check again.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/ModelCheck.h"
#include "core/ModelingGuide.h"
#include "core/ToolsFiles.h"
#include "core/arch/ArchFit.h"
#include "core/arch/ArchPreviews.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/ArchStyleLookup.h"
#include "core/arch/ArchStyleOwn.h"
#include "core/arch/StyleMoves.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace af = dn::arch::fit;
namespace lk = dn::arch::lookup;
namespace mv = dn::arch::moves;
namespace pv = dn::arch::previews;
namespace st = dn::arch::style;
using Json = dn::json::Value;

namespace {

bool has(const std::string& text, const std::string& part)
{
    const bool ok = text.find(part) != std::string::npos;
    if (!ok) std::printf("  no \"%s\" in:\n%s\n", part.c_str(), text.substr(0, 1500).c_str());
    return ok;
}

bool listed(const std::vector<lk::Use>& v, const std::string& id)
{
    return std::any_of(v.begin(), v.end(), [&](const lk::Use& u) { return u.id == id; });
}

double measureOf(const af::Building& b, const std::string& name)
{
    for (const auto& [n, v] : af::measureAll(b))
        if (n == name) return v;
    return -1;
}

// The neutral style with one move, as JSON text the sheet reads.
std::string neutralWith(const std::string& op, const std::string& params)
{
    Json style, out;
    std::string why;
    st::resolve("neutral", style, why);
    Json move = Json::object();
    if (!params.empty())
        if (const auto p = dn::json::parse(params); p && p->isObject()) move = *p;
    move.set("op", Json::string(op));
    mv::withMove(style, move, out, why);
    return dn::json::write(out);
}

struct Run {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    Run()
    {
        doc.setUnits(ON::LengthUnitSystem::Meters);
        doc.setAbsoluteTolerance(0.001);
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

// check style_fit as the MCP tool asks it (core/ModelCheck: runChecks), on every object of the document.
struct Fit {
    int buildings = 0, passed = 0, of = 0;
    std::string summary;
    std::vector<std::pair<std::string, std::string>> tries;  // measure, what moves it
};
Fit styleFit(const dn::Document& doc, const std::string& style)
{
    dn::CheckRequest q;
    q.checks = {"style_fit"};
    q.style = style;
    q.styleKind = "arch";
    const dn::Info a = dn::runChecks(doc, q);
    Fit f;
    const dn::Info* rows = a.get("results");
    if (!rows) return f;
    f.buildings = int(rows->list.size());
    if (rows->list.empty()) return f;
    const dn::Info& r = rows->list[0];
    if (r.get("passed")) f.passed = int(r.get("passed")->number);
    if (r.get("of")) f.of = int(r.get("of")->number);
    if (r.get("summary")) f.summary = r.get("summary")->text;
    if (const dn::Info* cs = r.get("criteria"))
        for (const dn::Info& c : cs->list)
            if (c.get("try")) f.tries.push_back({c.get("measure")->text, c.get("try")->text});
    return f;
}

}  // namespace

TEST(arch65g_find_by_move_type_material)
{
    // A move by its id, its words in any order, its Chinese name, another word for it; what is left of the query.
    std::string rest;
    CHECK(lk::moveIn("which styles use a fine-stick lattice", &rest) == "stick_lattice");
    CHECK(lk::onlyAsks(rest));
    CHECK(lk::moveIn("stick_lattice") == "stick_lattice");
    CHECK(lk::moveIn("哪些风格用光缝", &rest) == "light_slits");
    CHECK(lk::onlyAsks(rest));
    CHECK(lk::moveIn("styles with brise-soleil") == "louvres");
    CHECK(lk::moveIn("a folded roof") == "folded_roof");
    CHECK(lk::moveIn("马头墙") == "gable_walls");
    CHECK(lk::moveIn("flat roof white", &rest).empty());
    CHECK(lk::moveIn("pilotis white walls", &rest) == "pilotis" && !lk::onlyAsks(rest));  // a query that is more than the move
    CHECK(lk::planIn("courtyard") == "courtyard" && lk::planIn("四合院") == "siheyuan" && lk::planIn("court") == "court");

    std::vector<lk::Use> v;
    std::string why;
    lk::Query q;
    q.move = "stick_lattice";
    q.limit = 0;
    CHECK(lk::find(q, v, why));
    CHECK(listed(v, "li-xiaodong") && listed(v, "kengo-kuma"));
    for (const lk::Use& u : v) CHECK(u.why.find("moves: stick_lattice") != std::string::npos);
    const size_t lattice = v.size();
    q.move = "fine-stick lattice";  // the words find the same
    CHECK(lk::find(q, v, why) && v.size() == lattice);
    std::printf("  stick_lattice: %zu styles\n", lattice);
    // Light slits: Tadao Ando's own.
    q.move = "light_slits";
    CHECK(lk::find(q, v, why) && listed(v, "tadao-ando"));
    for (const lk::Use& u : v)
        if (u.id == "tadao-ando") CHECK(u.from.empty() && u.why.find("width") != std::string::npos);
    const std::string text = lk::findText(q, v);
    CHECK(has(text, "Styles using the move light_slits (光缝"));
    CHECK(has(text, "- tadao-ando: "));
    // An unknown move: refused with the list.
    q.move = "teleport";
    CHECK(!lk::find(q, v, why) && has(why, "stick_lattice"));
    // By plan type: every one's typology plan is it.
    lk::Query t;
    t.typology = "courtyard";
    t.limit = 0;
    CHECK(lk::find(t, v, why) && v.size() >= 5);
    for (const lk::Use& u : v) {
        Json s;
        CHECK(st::resolve(u.id, s, why));
        const Json* ty = dn::style::layerOf(s, "typology");
        CHECK(ty && ty->str("plan") == "courtyard");
    }
    t.typology = "court";  // any court: by its type, or a courtyard / atrium / cloister move (Ando's)
    CHECK(lk::find(t, v, why) && listed(v, "tadao-ando") && listed(v, "beijing-siheyuan"));
    t.typology = "spiral";
    CHECK(!lk::find(t, v, why) && has(why, "siheyuan"));
    // By material, in English or Chinese; and two filters at once.
    lk::Query m;
    m.material = "brick";
    m.limit = 0;
    CHECK(lk::find(m, v, why) && v.size() >= 10);
    const size_t bricks = v.size();
    m.material = "砖";
    CHECK(lk::find(m, v, why) && v.size() == bricks);
    m.material = "rammed earth";
    CHECK(lk::find(m, v, why) && listed(v, "hakka-tulou"));
    lk::Query both;
    both.move = "courtyard";
    both.material = "concrete";
    both.limit = 0;
    CHECK(lk::find(both, v, why) && listed(v, "tadao-ando"));
    for (const lk::Use& u : v) CHECK(u.why.find("moves: courtyard") != std::string::npos && u.why.find("materials: ") != std::string::npos);
}

TEST(arch65g_profile_for_modelling)
{
    Json s;
    std::string why;
    CHECK(st::resolve("tadao-ando", s, why));
    const std::string p = lk::profile(s);
    CHECK(has(p, "Signature moves, in the order they run:"));
    CHECK(has(p, ". light_slits (光缝, wall) \"slits of light\": mode vertical, width 0.25"));
    CHECK(has(p, "- wall_beyond_mass at least 1: bare concrete wall plates run on past the box (清水混凝土墙片伸出体块) [moved by wall_plates]"));
    CHECK(has(p, "- window_ratio at most 0.2"));
    CHECK(has(p, "Type and scale: single"));
    CHECK(has(p, "Materials: wall silky fair-faced concrete"));
    CHECK(has(p, "Differs from its close relatives: "));
    CHECK(has(p, "和近亲的区别："));
    // A style that inherits its moves says from where.
    int inherited = 0;
    for (const std::string& id : st::libraryIds()) {
        Json c;
        if (!st::resolve(id, c, why)) continue;
        const std::string pc = lk::profile(c);
        if (pc.find("Signature moves, in the order they run (inherited from ") != std::string::npos) ++inherited;
    }
    std::printf("  styles whose moves are inherited: %d\n", inherited);
    CHECK(inherited >= 1);
    // The type, where a style has one.
    CHECK(st::resolve("beijing-siheyuan", s, why));
    CHECK(has(lk::profile(s), "Type and scale: siheyuan (四合院)"));
}

TEST(arch65g_remedies_move_their_measures)
{
    // Every move the table names moves its measure the way named on a neutral slab (the measure as check style_fit
    // reads it). DNURBS_65G_PROBE=1 prints every move against every measure (how the table was made).
    const pv::Tile plain = pv::makeTile("neutral", "slab");
    CHECK(plain.ok);
    if (!plain.ok) return;
    std::map<std::string, double> base;
    for (const auto& [n, v] : af::measureAll(plain.building)) base[n] = v;
    std::map<std::string, std::map<std::string, double>> with;  // "op params" -> measures
    auto measured = [&](const std::string& op, const std::string& params) -> const std::map<std::string, double>& {
        const std::string key = op + " " + params;
        if (auto it = with.find(key); it != with.end()) return it->second;
        const pv::Tile t = pv::makeTile(neutralWith(op, params), "slab");
        std::map<std::string, double>& m = with[key];
        if (!t.ok) std::printf("  %s: %s\n", key.c_str(), t.why.c_str());
        for (const auto& [n, v] : af::measureAll(t.building)) m[n] = v;
        return m;
    };
    if (std::getenv("DNURBS_65G_PROBE")) {
        for (const mv::Info& i : mv::library()) {
            const auto& m = measured(i.op, "");
            std::string line;
            for (const auto& [n, v] : m) {
                const double b = base.count(n) ? base[n] : 0;
                if (std::abs(v - b) > 1e-3 * std::max(1.0, std::abs(b))) {
                    char buf[96];
                    std::snprintf(buf, sizeof buf, " %s %.3g->%.3g", n.c_str(), b, v);
                    line += buf;
                }
            }
            std::printf("  probe %-20s%s\n", i.op.c_str(), line.c_str());
        }
    }
    int rows = 0;
    for (const auto& [measure, raise] : lk::remedyMeasures())
        for (const lk::Remedy& r : lk::remedies(measure, raise)) {
            if (r.move.empty()) {
                CHECK(!r.field.empty());
                continue;
            }
            CHECK(mv::info(r.move) != nullptr);
            const auto& m = measured(r.move, r.params);
            const double b = base.count(measure) ? base[measure] : 0, a = m.count(measure) ? m.at(measure) : 0;
            const bool ok = raise ? a > b + 1e-6 : a < b - 1e-6;
            if (!ok) std::printf("  %s %s: %s %g -> %g\n", r.move.c_str(), r.params.c_str(), measure.c_str(), b, a);
            CHECK(ok);
            ++rows;
        }
    std::printf("  %d remedies checked on the slab\n", rows);
    CHECK(rows >= 25);
    // Every recognition measure a style uses has a remedy one way or the other.
    std::set<std::string> covered;
    for (const auto& [measure, raise] : lk::remedyMeasures()) covered.insert(measure);
    for (const std::string& n : af::measureNames()) {
        if (!covered.count(n)) std::printf("  no remedy for %s\n", n.c_str());
        CHECK(covered.count(n) == 1);
    }
}

TEST(arch65g_loop_end_to_end)
{
    // The loop of get_guide topic=style_loop, on one style, through the calls the MCP tools make:
    //   find_styles (lookup::find), describe_style (profile), run_command ArchStyle, check style_fit (runChecks),
    //   run_command ArchMove ... KeepAs= Replace=Yes for each missing measure, check again.
    // 1. Pick: High-tech, found by its material and checked to be a style the library has.
    std::vector<lk::Use> v;
    std::string why;
    lk::Query q;
    q.material = "steel";
    q.limit = 0;
    CHECK(lk::find(q, v, why) && listed(v, "high-tech"));
    Json s;
    CHECK(st::resolve("high-tech", s, why));
    const std::string prof = lk::profile(s);
    CHECK(has(prof, "Recognition criteria"));
    // 2. Build it on a 30 x 18 x 12 m mass.
    Run R;
    R.line("Box 0,0,0 30,18,0 12");
    CHECK(R.doc.objects().size() == 1);
    const dn::ObjectId mass = R.doc.objects().front().id;
    R.doc.setSelection({mass});
    R.line("ArchStyle Style=high-tech");
    CHECK(R.doc.objects().size() > 5);
    // 3. Check: which criteria miss, and what moves them.
    Fit f = styleFit(R.doc, "high-tech");
    std::printf("  built: %s\n", f.summary.c_str());
    CHECK(f.buildings == 1 && f.of >= 3 && f.passed < f.of);
    CHECK(!f.tries.empty());
    // 4. Add the moves it names, one at a time (the first move each try names), keeping the style as my-high-tech;
    //    5. check again after each. Nothing is selected: Replace finds the hidden mass under the building.
    std::string style = "high-tech";
    int steps = 0, last = f.passed;
    std::set<std::string> tried;
    while (f.passed < f.of && steps < 4) {
        std::string move;
        for (const auto& [measure, t] : f.tries) {
            // "try ArchMove Move=louvres, or ArchMove Move=deep_eaves Params={...}, or set ... in the style": the first move.
            const size_t at = t.find("ArchMove ");
            if (at == std::string::npos) continue;
            std::string cmd = t.substr(at + 9);
            cmd = cmd.substr(0, cmd.find(", or "));
            if (tried.insert(cmd).second) {
                move = cmd;
                break;
            }
        }
        if (move.empty()) break;
        R.said.clear();
        R.doc.setSelection({});
        R.line("ArchMove " + move + " Style=" + style + " KeepAs=my-high-tech Replace=Yes");
        const std::string out = R.all();
        CHECK(has(out, "Kept as the document's style my-high-tech (parent high-tech)"));
        CHECK(has(out, "Replaced 1 building(s)"));
        style = "my-high-tech";
        ++steps;
        f = styleFit(R.doc, style);
        std::printf("  step %d (%s): %s\n", steps, move.c_str(), f.summary.c_str());
        CHECK(f.buildings == 1);  // the old building went: one building, measured once
        CHECK(f.passed >= last);
        last = f.passed;
    }
    CHECK(steps >= 1);
    CHECK(f.passed == f.of);
    // The kept style is the document's own: its parent High-tech, its moves High-tech's and the added ones in order.
    Json kept;
    CHECK(st::resolve("my-high-tech", kept, why));
    Json ops;
    CHECK(mv::movesOf(kept, ops, why) && ops.items.size() >= size_t(steps));
    CHECK(st::text(kept, "about", "name").find("+ moves") != std::string::npos);
    CHECK(st::documentStyleTexts(R.doc).size() == 1);
    // One undo takes the last step away whole: the building before it and the style as it was.
    CHECK(R.doc.undo());
    const Fit back = styleFit(R.doc, "high-tech");
    CHECK(back.buildings == 1);
}

TEST(arch65g_archmove_keepas_replace)
{
    Run R;
    R.line("Box 0,0,0 30,18,0 12");
    const dn::ObjectId mass = R.doc.objects().front().id;
    R.doc.setSelection({mass});
    R.line("ArchMove Move=deep_eaves Style=minimalism KeepAs=Eaves_Test Params={\"depth\":2}");
    CHECK(has(R.all(), "Kept as the document's style eaves-test (parent minimalism)"));
    const size_t first = R.doc.objects().size();
    // Replace with nothing selected: the hidden mass under the building is found.
    R.said.clear();
    R.doc.setSelection({});
    R.line("ArchMove Move=light_slits Style=eaves-test KeepAs=eaves-test Replace=Yes");
    CHECK(has(R.all(), "Replaced 1 building(s)"));
    CHECK(has(R.all(), "Moves in order: 1 long_window, 2 deep_eaves, 3 light_slits"));
    Json kept;
    std::string why;
    CHECK(st::resolve("eaves-test", kept, why) && kept.str("parent") == "minimalism");
    CHECK(R.doc.objects().size() > 5 && R.doc.objects().size() < first * 2);
    // A library id cannot be taken (the hidden mass found by Replace).
    R.said.clear();
    R.doc.setSelection({mass});
    R.line("ArchMove Move=deep_eaves Style=minimalism KeepAs=classical Replace=Yes");
    CHECK(has(R.all(), "is a library style"));
    R.line("Escape");
}

TEST(arch65g_guide_topic)
{
    const dn::GuideTopic* t = dn::findGuideTopic("style_loop");
    CHECK(t != nullptr);
    if (!t) return;
    const std::string text = dn::guideTopicText(*t);
    for (const char* w : {"relations", "masses", "details", "commands", "find_styles move=", "typology=", "describe_style name=",
                          "check checks=[\"style_fit\"]", "ArchMove Move=", "KeepAs=", "Replace=Yes", "write_style", "compare_styles"}) {
        const bool ok = text.find(w) != std::string::npos;
        if (!ok) std::printf("  style_loop: no '%s'\n", w);
        CHECK(ok);
    }
}

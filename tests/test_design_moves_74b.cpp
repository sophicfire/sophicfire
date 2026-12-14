// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74B (docs/commands/batch74_design_moves_library.md "74B"): finding design moves by a client's words (a dozen
// phrases in both languages: the move meant among the first three), the project's facts read from the words, the moves
// already chosen (conflicts down, pairs up); describe_move's text; apply_move on a test mass (one undo step, every unit's
// drawn state answered, the checks measured), on the building it made (the moves stacked) and a needs_op entry refused;
// a style's moves layer naming a design move (resolved into its steps, a bad id with did-you-mean); 74A's leftovers: a
// written style over `neutral` read as architecture, and ArchStyle building a style kept in the document.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/FormStyle.h"
#include "core/ToolsFiles.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/ArchStyleOwn.h"
#include "core/arch/DesignMoves.h"
#include "core/arch/DesignMovesApply.h"
#include "core/arch/StyleMoves.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace dm = dn::arch::design_moves;
namespace st = dn::arch::style;
namespace mv = dn::arch::moves;
using Json = dn::json::Value;

namespace {

bool has(const std::string& text, const std::string& part)
{
    const bool ok = text.find(part) != std::string::npos;
    if (!ok) std::printf("  no \"%s\" in:\n%s\n", part.c_str(), text.substr(0, 2500).c_str());
    return ok;
}

std::vector<std::string> top(const dm::Query& q, int n)
{
    dm::Query x = q;
    x.limit = n;
    std::vector<std::string> out;
    for (const auto& f : dm::find(x).rows) out.push_back(f.id);
    return out;
}

bool inTop(const std::string& words, const std::string& id, int n = 3)
{
    dm::Query q;
    q.words = words;
    const auto t = top(q, n);
    const bool ok = std::find(t.begin(), t.end(), id) != t.end();
    std::string got;
    for (const auto& x : t) got += " " + x;
    std::printf("  %s \"%s\" -> %s (want %s)\n", ok ? "ok  " : "MISS", words.c_str(), got.c_str(), id.c_str());
    return ok;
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
    dn::ObjectId last() const { return doc.objects().empty() ? 0 : doc.objects().back().id; }
    int pieces() const
    {
        int n = 0;
        for (const auto& o : doc.objects())
            for (const auto& [k, v] : o.userStrings) n += k == "Arch.Style" ? 1 : 0;
        return n;
    }
    dm::Applied apply(const std::string& id, dn::ObjectId target, int seed, const Json& params = Json::object())
    {
        dm::ApplyArgs a;
        a.id = id, a.target = target, a.seed = seed, a.params = params;
        doc.beginUndo("[AI] apply_move " + id);
        dm::Applied r = dm::apply(doc, a);
        doc.endUndo();
        return r;
    }
};

}  // namespace

TEST(design74b_ranking_finds_by_client_words)
{
    // a dozen client phrases, both languages: the move meant is among the first three
    int hits = 0, n = 0;
    auto want = [&](const char* words, const char* id) {
        ++n;
        hits += inTop(words, id) ? 1 : 0;
    };
    want("河边的小民宿，会涨水", "low-stilts");
    want("河边的小民宿", "low-stilts");
    want("70 年代板楼改造", "resident-awnings");
    want("a bus stop in a small town", "coffered-landmark-canopy");
    want("老板楼改造，立面太单调", "resident-awnings");
    want("a bus stop in a small town, people wait in the rain", "coffered-landmark-canopy");
    want("a light pavilion, its thin roof floating on slender columns", "thin-roof-on-slim-columns");
    want("西晒太厉害，想遮阳", "sun-louvres");
    want("the long facade is monotonous and flat", "undulating-facade");
    want("热带的小房子，屋顶像一把大伞", "umbrella-roof");
    want("沙漠里的客房，墙要厚，窗要深", "thick-walls-deep-windows");
    want("a quiet house that needs privacy from the street, timber screen", "swing-shutter-screen");
    want("屋顶上想要一个花园", "planted-roof-terrace");
    want("the tower should twist as it rises", "twisting-tower");
    want("factory with north light from the roof", "sawtooth-north-lights");
    want("骑楼，下雨天沿街能走", "street-arcade");
    want("lift the building off the ground on columns", "lifted-on-columns");
    std::printf("  %d of %d phrases find the move meant in the first three\n", hits, n);
    if (std::getenv("DNURBS_DM74B_SHOW"))
        for (const char* w : {"70 年代板楼改造", "a bus stop in a small town"}) {
            dm::Query q;
            q.words = w;
            q.limit = 4;
            std::printf("%s\n", dm::findText(dm::find(q)).c_str());
        }
    CHECK(hits == n);
}

TEST(design74b_project_facts_read_from_the_words)
{
    const dm::Reading a = dm::readContext("河边的小民宿");
    CHECK(std::find(a.typology.begin(), a.typology.end(), "house") != a.typology.end());
    CHECK(std::find(a.site.begin(), a.site.end(), "riverside") != a.site.end());
    const dm::Reading b = dm::readContext("a bus stop in a small town");
    CHECK(std::find(b.typology.begin(), b.typology.end(), "pavilion") != b.typology.end());
    CHECK(std::find(b.site.begin(), b.site.end(), "village") != b.site.end());
    const dm::Reading c = dm::readContext("70 年代板楼改造");
    CHECK(c.typology == std::vector<std::string>{"slab"} && c.storeys == 0);  // "70 年代" is a decade, not storeys
    CHECK(dm::readContext("a 12-storey tower").storeys == 12 && dm::readContext("六层？不，6 层的住宅楼").storeys == 6);
    CHECK(dm::storeysOfScale("tower") == 30 && dm::storeysOfScale("5") == 5 && dm::storeysOfScale("small") == 1 && dm::storeysOfScale("") == 0);
    // a fact given outranks the words' reading; a typology that does not fit pushes an entry down
    dm::Query q;
    q.words = "make the facade less monotonous";
    q.typology = {"house"};
    const dm::FindResult r = dm::find(q);
    CHECK(!r.rows.empty());
    for (const auto& f : r.rows)
        if (f.id == "resident-awnings") CHECK(!f.misfits.empty());  // awnings are for slabs and point blocks
    // the answer says what was read and why each matched
    dm::Query q2;
    q2.words = "河边的小民宿";
    const std::string t = dm::findText(dm::find(q2));
    CHECK(has(t, "Read from the words: ") && has(t, "河边 -> site riverside") && has(t, "民宿 -> typology house + low"));
    CHECK(has(t, "matched: ") && has(t, "fits: ") && has(t, "apply_move id=<id>"));
}

TEST(design74b_chosen_moves_conflicts_down_pairs_up)
{
    dm::Query q;
    q.words = "临街要私密遮阳，木百叶";
    q.limit = 40;
    const dm::FindResult before = dm::find(q);
    q.with = {"resident-awnings"};
    const dm::FindResult after = dm::find(q);
    auto rank = [](const dm::FindResult& r, const std::string& id) {
        for (size_t i = 0; i < r.rows.size(); ++i)
            if (r.rows[i].id == id) return int(i);
        return 999;
    };
    CHECK(rank(after, "swing-shutter-screen") > rank(before, "swing-shutter-screen"));
    for (const auto& f : after.rows)
        if (f.id == "swing-shutter-screen") CHECK(f.conflictsWith == std::vector<std::string>{"resident-awnings"});
    CHECK(rank(after, "resident-awnings") == 999);  // chosen already: not offered again
    CHECK(has(dm::findText(after), "CONFLICTS with the chosen resident-awnings"));
    // a pair is pulled up and said
    dm::Query p;
    p.words = "balcony bands on the facade";
    p.with = {"resident-awnings"};
    p.limit = 40;
    bool paired = false;
    for (const auto& f : dm::find(p).rows) paired = paired || !f.pairsWith.empty();
    CHECK(paired);
    // only facts, no words: what fits, ready first
    dm::Query facts;
    facts.typology = {"pavilion"};
    facts.limit = 5;
    const auto rows = dm::find(facts).rows;
    CHECK(rows.size() == 5 && rows[0].status == "ready" && rows[0].misfits.empty());
}

TEST(design74b_describe_move)
{
    std::string why;
    const std::string t = dm::describeText("resident-awnings", 3, why);
    CHECK(has(t, "\"found_by\"") && has(t, "Its steps for seed 3") && has(t, "(from [1.3, 1.5])") && has(t, "apply_move {\"id\": \"resident-awnings\"") &&
          has(t, "0.depth") && has(t, "{\"move\": \"resident-awnings\""));
    CHECK(dm::describeText("resident-awning", 1, why).empty() && has(why, "did you mean resident-awnings"));
    const std::string n = dm::describeText("long-building-segments", 1, why);
    CHECK(has(n, "apply_move refuses it") && has(n, "Workaround:"));
}

TEST(design74b_apply_on_a_mass_one_undo_step)
{
    Run R;
    R.line("Box 0,0,0 24,12,0 16.8");
    const dn::ObjectId mass = R.last();
    CHECK(mass != 0);
    const size_t undoBefore = R.doc.objects().size();
    dm::Applied a = R.apply("resident-awnings", mass, 3);
    CHECK(a.ok);
    if (!a.ok) std::printf("  %s\n", a.why.c_str());
    if (!a.ok) return;
    std::printf("%s\n", a.text.substr(0, 3000).c_str());
    CHECK(!a.made.empty() && R.pieces() == int(a.made.size()));
    CHECK(R.doc.find(mass)->hidden);
    // the values drawn, every unit's state (each home's panels, their tiers and drops), the steps' report, the checks
    CHECK(!a.r.picks.empty());
    CHECK(a.units.size() >= 10);
    for (const auto& u : a.units) {
        CHECK(u.op == "awnings" && u.parts.size() == 2 && u.storey >= 2);
        for (const auto& [tier, v] : u.parts) CHECK((tier == "up" || tier == "mid" || tier == "down") && v >= 0 && v <= 1);
    }
    CHECK(has(a.text, "Per unit, awnings") && has(a.text, "Values drawn (seed 3)") && has(a.text, "What each step did") && has(a.text, "awning_variety = "));
    CHECK(!a.checks.empty());
    for (const auto& c : a.checks) {
        CHECK(c.measured && c.pass);
        if (!c.pass) std::printf("  check %s: %g %s\n", c.measure.c_str(), c.value, c.miss.c_str());
    }
    // the same seed draws the same units again; another seed others
    dm::Applied again = R.apply("resident-awnings", mass, 3);
    CHECK(again.ok && again.units.size() == a.units.size() && again.replaced == int(a.made.size()));
    bool same = again.ok;
    for (size_t i = 0; same && i < a.units.size(); ++i) same = a.units[i].parts == again.units[i].parts;
    CHECK(same);
    CHECK(R.doc.undo());  // the second apply undone: the first building back
    CHECK(R.pieces() == int(a.made.size()));
    // one undo step takes the first away whole: no building, the mass shown again
    CHECK(R.doc.undo());
    CHECK(R.pieces() == 0 && !R.doc.find(mass)->hidden && R.doc.objects().size() == undoBefore);
}

TEST(design74b_apply_on_a_building_stacks_the_moves)
{
    Run R;
    R.line("Box 0,0,0 24,12,0 16.8");
    const dn::ObjectId mass = R.last();
    dm::Applied a = R.apply("continuous-balcony-bands", mass, 1);
    CHECK(a.ok);
    if (!a.ok) return std::printf("  %s\n", a.why.c_str()), void();
    // a second move given one of the building's objects: built again on its mass with both
    dm::Applied b = R.apply("resident-awnings", a.made.front(), 2);
    CHECK(b.ok);
    if (!b.ok) return std::printf("  %s\n", b.why.c_str()), void();
    CHECK(b.masses == std::vector<dn::ObjectId>{mass} && b.replaced == int(a.made.size()) && b.stack.size() == 2);
    CHECK(has(b.text, "Design moves on this building, in order: continuous-balcony-bands (seed 1), resident-awnings (seed 2)"));
    CHECK(R.pieces() == int(b.made.size()));
    // params set a value before drawing
    Json p = Json::object();
    p.set("0.depth", Json::number(1.45));
    dm::Applied c = R.apply("resident-awnings", b.made.front(), 2, p);
    CHECK(c.ok && c.stack.size() == 2);  // the same move again replaces its place in the stack
    bool depth = false;
    for (const auto& pk : c.r.picks) depth = depth || (pk.key == "depth" && pk.value == "1.45");
    CHECK(c.ok && c.r.ops.items[0].num("depth") == 1.45);
    (void)depth;
}

TEST(design74b_apply_refuses_what_it_cannot)
{
    Run R;
    R.line("Box 0,0,0 60,12,0 8");
    const dn::ObjectId mass = R.last();
    const size_t n = R.doc.objects().size();
    dm::Applied a = R.apply("long-building-segments", mass, 1);
    CHECK(!a.ok && has(a.why, "cannot be made yet: the executor lacks") && has(a.why, "Workaround:") && has(a.why, "Nothing was done"));
    CHECK(R.doc.objects().size() == n && !R.doc.find(mass)->hidden);
    dm::Applied b = R.apply("resident-awning", mass, 1);
    CHECK(!b.ok && has(b.why, "did you mean resident-awnings"));
    Json far = Json::object();
    far.set("0.depth", Json::number(9));
    dm::Applied p1 = R.apply("resident-awnings", mass, 1, far);
    CHECK(!p1.ok && has(p1.why, "floor_ledges depth = 9 is outside what the executor takes"));
    Json typo = Json::object();
    typo.set("0.dpeth", Json::number(1.4));
    dm::Applied p2 = R.apply("resident-awnings", mass, 1, typo);
    CHECK(!p2.ok && has(p2.why, "step 0 reads no dpeth (did you mean depth?)"));
    CHECK(R.doc.objects().size() == n);
    dm::Applied c = R.apply("resident-awnings", 99999, 1);
    CHECK(!c.ok && has(c.why, "no object 99999"));
    R.line("Line 0,0,0 10,0,0");
    dm::Applied d = R.apply("resident-awnings", R.last(), 1);
    CHECK(!d.ok && has(d.why, "neither a mass"));
}

TEST(design74b_style_moves_layer_names_a_design_move)
{
    auto style = [](const char* text) { return *dn::json::parse(text); };
    // a reference resolves into the entry's steps (and its style fields)
    const Json s = style(R"({"id": "my-awnings", "parent": "neutral", "about": {"name": "Mine", "name_zh": "我的"},
                            "moves": {"ops": [{"move": "resident-awnings", "seed": 2, "params": {"0.depth": 1.4}}]}})");
    CHECK(st::validate(s).empty());
    Json whole;
    std::string why;
    CHECK(st::resolve(dn::json::write(s), whole, why));
    Json ops;
    CHECK(mv::movesOf(whole, ops, why));
    std::vector<std::string> names;
    for (const Json& o : ops.items) names.push_back(o.str("op"));
    CHECK(names == (std::vector<std::string>{"floor_ledges", "awnings"}));
    CHECK(ops.items.size() == 2 && ops.items[0].num("depth") == 1.4);
    // movesOf reads one unresolved too
    Json raw;
    CHECK(mv::movesOf(s, raw, why) && raw.items.size() == 2);
    // style fields the entry sets (umbrella-roof's roof.cover) are set by the reference
    Json u;
    CHECK(st::resolve(dn::json::write(style(R"({"id": "my-umbrella", "parent": "neutral", "moves": {"ops": [{"move": "umbrella-roof"}]}})")), u, why));
    CHECK(u.get("roof") && u.get("roof")->get("cover"));
    // a bad id: did-you-mean; needs_op refused; both op and move refused
    const auto bad = st::validate(style(R"({"id": "x-bad", "parent": "neutral", "moves": {"ops": [{"move": "resident-awning"}]}})"));
    CHECK(!bad.empty() && has(bad.front(), "no design move \"resident-awning\" (did you mean resident-awnings"));
    const auto nop = st::validate(style(R"({"id": "x-nop", "parent": "neutral", "moves": {"ops": [{"move": "nubian-vaults-and-frieze"}]}})"));
    CHECK(!nop.empty() && has(nop.front(), "cannot be made yet (needs_op"));
    const auto both = st::validate(style(R"({"id": "x-both", "parent": "neutral", "moves": {"ops": [{"move": "umbrella-roof", "op": "awnings"}]}})"));
    CHECK(!both.empty() && has(both.front(), "either op"));
    // kept in a document and built with ArchStyle: the awnings are there
    Run R;
    CHECK(st::putInDocument(R.doc, s, why));
    CHECK(!st::putInDocument(R.doc, style(R"({"id": "x-bad", "parent": "neutral", "moves": {"ops": [{"move": "resident-awning"}]}})"), why) && has(why, "did you mean"));
    R.line("Box 0,0,0 24,12,0 16.8");
    R.doc.setSelection({R.last()});
    R.line("ArchStyle Style=my-awnings");
    CHECK(has(R.all(), "ArchStyle: 1 building"));
    int awnings = 0;
    for (const auto& o : R.doc.objects())
        if (o.name.find("canopy") != std::string::npos || o.name.find("frame") != std::string::npos) ++awnings;
    CHECK(awnings > 0);
}

TEST(design74b_every_ready_move_applied_passes_its_checks)
{
    // apply_move builds through the arch.building node on a solid mass (74A's test built from footprints): every ready
    // entry on the first test mass it applies to, its checks measured on what was baked
    int runs = 0, fails = 0;
    for (const std::string& id : dm::withStatus("ready")) {
        const Json& e = *dm::entry(id);
        std::vector<std::string> ty;
        if (const Json* a = e.get("applies"); a && a->get("typology"))
            for (const Json& x : a->get("typology")->items) ty.push_back(x.s);
        auto any = [&](std::initializer_list<const char*> l) { return std::any_of(l.begin(), l.end(), [&](const char* w) { return std::find(ty.begin(), ty.end(), w) != ty.end(); }); };
        const char* box = any({"bridge"}) ? "Box 0,0,0 40,4,0 1.5" : any({"slab", "long", "any", "public"}) ? "Box 0,0,0 24,12,0 16.8" : any({"point", "tower"}) ? "Box 0,0,0 22,22,0 26.7" : "Box 0,0,0 12,9,0 6.9";  // card 74C9: a bridge on a 40 x 4 m mass
        Run R;
        R.line(box);
        dm::Applied a = R.apply(id, R.last(), 1);
        ++runs;
        bool bad = !a.ok;
        for (const auto& c : a.checks) bad = bad || !c.pass;
        CHECK(!bad);
        if (!bad) continue;
        ++fails;
        std::printf("  %s (%s): %s\n", id.c_str(), box, a.ok ? "" : a.why.c_str());
        for (const auto& c : a.checks) std::printf("    check %s = %g %s\n", c.measure.c_str(), c.value, c.pass ? "pass" : c.miss.c_str());
        for (auto oid : a.made)
            if (const auto* o = R.doc.find(oid)) {
                ON_BoundingBox b;
                if (o->geometry && o->geometry->GetBoundingBox(b, false) && b.m_min.z < 0.5) std::printf("    low piece: %s z %.2f-%.2f\n", o->name.c_str(), b.m_min.z, b.m_max.z);
            }
    }
    std::printf("  %d ready entries applied, %d failing\n", runs, fails);
}

TEST(design74b_leftovers_neutral_kind_and_written_style_found)
{
    // 74A: a style written over `neutral` (an id both kinds have) was read as a form language unless kind=arch
    const dm::Resolved r = dm::resolve("resident-awnings", 1);
    const Json s = dm::asStyle(r);
    CHECK(dn::style::kindOf(dn::json::write(s)) == "arch");
    CHECK(dn::style::kindOf(R"({"id": "f", "parent": "neutral", "edges": {}})") == "form");
    CHECK(dn::style::kindOf(R"({"id": "a", "parent": "neutral", "roof": {"type": "gable"}})") == "arch");
    // 74A: a style asStyle wrote, kept in the document, is found by ArchStyle (List and Style=)
    Run R;
    std::string why;
    CHECK(st::putInDocument(R.doc, s, why));
    R.line("ArchStyle List");
    CHECK(has(R.all(), "move-resident-awnings"));
    R.said.clear();
    R.line("Box 0,0,0 24,12,0 16.8");
    R.doc.setSelection({R.last()});
    R.line("ArchStyle Style=move-resident-awnings");
    CHECK(has(R.all(), "ArchStyle: 1 building"));
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74H (docs/commands/batch74_design_moves_library.md "74H"): the library entries from ArchDaily round 2
// (docs/案例笔记/第二轮汇总.md section 4): the 13 new entries load and validate with an honest status, the op they wait
// for named; the existing entries' ranges widened as far as the executor takes them (the rest in missing); every ready
// and partial entry the card touched passes its checks for seeds 1-10 on the test masses it applies to (a one-storey
// pavilion added); find_moves finds them by round 2's types (a shrine, a memorial garden, a station hall ...) and answers
// a needs_op entry with its workaround.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "core/arch/ArchStyle.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/DesignMoves.h"
#include "core/arch/StyleMoves.h"
#include "core/nodes/Json.h"
#include "opennurbs.h"
#include "testing.h"

namespace bld = dn::arch::building;
namespace dm = dn::arch::design_moves;
namespace st = dn::arch::style;
using Json = dn::json::Value;

namespace {

// The entries this card wrote (new) and changed (cases, ranges, missing).
const std::vector<std::string> kNew = {"old-and-new-parts", "pivoting-facade-units", "raked-piers",     "wavy-roof",        "one-skin",
                                       "external-stairs",   "ribbon-path",           "funnel-void",     "light-funnels",    "freestanding-dome",
                                       "scattered-cabins",  "alternating-bays",      "scattered-pods"};
const std::vector<std::string> kChanged = {"long-building-segments", "low-stilts",          "umbrella-roof",       "street-wall-screen-top",
                                           "continuous-balcony-bands", "raised-gable-walls", "open-courtyard",      "scattered-windows",
                                           "undulating-facade",      "lifted-on-columns",   "fine-stick-screen",   "folded-plate-roof",
                                           "thin-roof-on-slim-columns", "coffered-landmark-canopy", "rooms-stepping-down-slope"};

struct Mass {
    const char* name;
    double w, d, h;
};
const Mass kSlab{"slab", 24, 12, 16.8};     // 5 storeys, as 74A
const Mass kPoint{"point", 22, 22, 26.7};    // 8 storeys
const Mass kHouse{"house", 12, 9, 6.9};      // 2 storeys
const Mass kPavilion{"pavilion", 10, 8, 3.6};  // one storey (card 74H: a dome that is the building, a small pavilion)
const Mass kBridge{"bridge", 40, 4, 1.5};      // card 74C9: a footbridge's mass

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

int storeysOf(const Mass& m) { return m.h < 4 ? 1 : m.h < 8 ? 2 : m.h < 20 ? 5 : 8; }

// The test masses an entry applies to: by its typology and its storeys.
std::vector<Mass> massesFor(const Json& e)
{
    std::set<std::string> t;
    int lo = 1, hi = 200;
    if (const Json* a = e.get("applies")) {
        if (const Json* l = a->get("typology"))
            for (const Json& x : l->items) t.insert(x.s);
        if (const Json* s = a->get("storeys"); s && s->items.size() == 2) lo = int(s->items[0].n), hi = int(s->items[1].n);
    }
    std::vector<Mass> cand;
    if (t.count("slab") || t.count("long") || t.count("any") || t.count("public")) cand.push_back(kSlab);
    if (t.count("point") || t.count("tower")) cand.push_back(kPoint);
    if (t.count("house") || t.count("low")) cand.push_back(kHouse);
    if (t.count("pavilion")) cand.push_back(kPavilion);
    if (t.count("bridge")) cand.push_back(kBridge);
    std::vector<Mass> out;
    for (const Mass& m : cand)
        if (storeysOf(m) >= lo && storeysOf(m) <= hi) out.push_back(m);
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
    out.r = dm::resolve(id, seed, Json(), dm::MassSize{std::max(m.w, m.d), std::min(m.w, m.d), m.h});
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
    for (const auto& p : made.B.pieces)
        if (!p.brep || !p.brep->IsValid()) bad = true, why += " an invalid piece;";
    if (bad)
        for (const auto& p : made.r.picks)
            if (!p.from.empty()) why += " " + std::to_string(p.step) + "." + p.key + "=" + p.value;
    return !bad;
}

const Json* missingOp(const Json& e, const std::string& op)
{
    // card 74I: a ready entry's variants the executor lacks are in variants_missing
    for (const char* k : {"missing", "variants_missing"})
        if (const Json* m = e.get(k))
            for (const Json& x : m->items)
                if (x.str("op") == op) return &x;
    return nullptr;
}

std::string pick(const dm::Resolved& r, const std::string& key)
{
    for (const auto& p : r.picks)
        if (p.key == key) return p.value;
    return {};
}

std::vector<std::string> top(const std::string& words, int n)
{
    dm::Query q;
    q.words = words;
    q.limit = n;
    std::vector<std::string> out;
    for (const auto& f : dm::find(q).rows) out.push_back(f.id);
    return out;
}

bool inTop(const std::string& words, const std::string& id, int n = 3)
{
    const auto t = top(words, n);
    const bool ok = std::find(t.begin(), t.end(), id) != t.end();
    std::string got;
    for (const auto& x : t) got += " " + x;
    std::printf("  %s \"%s\" -> %s (want %s)\n", ok ? "ok  " : "MISS", words.c_str(), got.c_str(), id.c_str());
    return ok;
}

}  // namespace

// Card 74H-1: every entry loads and validates; the 13 new ones with their status and the op they wait for.
TEST(design74h_library_loads_with_round_2)
{
    for (const auto& p : dm::problems()) std::printf("  problem: %s\n", p.c_str());
    CHECK(dm::problems().empty());
    CHECK(dm::ids().size() >= 70);
    const std::map<std::string, std::string> status = {
        {"old-and-new-parts", "partial"}, {"pivoting-facade-units", "partial"}, {"raked-piers", "needs_op"},     {"wavy-roof", "ready"},  // 74C6 built wavy_roof
        {"one-skin", "partial"},          {"external-stairs", "needs_op"},      {"ribbon-path", "partial"} /* 74C9: the bridge makes its path */, {"funnel-void", "partial"},
        {"light-funnels", "needs_op"},    {"freestanding-dome", "partial"},     {"scattered-cabins", "needs_op"}, {"alternating-bays", "partial"},
        {"scattered-pods", "needs_op"},   {"long-building-segments", "needs_op"}};
    // the op section 5 proposes, so a 74C card flips the entry when it lands
    const std::map<std::string, std::string> waits = {
        {"old-and-new-parts", "roles.existing_new"}, {"pivoting-facade-units", "pivot_units"}, {"raked-piers", "raked_piers"},
        {"one-skin", "wrap_skin"},                {"external-stairs", "external_stairs"},
        {"ribbon-path", "ribbon_path"},               {"funnel-void", "funnel"},                {"light-funnels", "funnel"},
        {"freestanding-dome", "dome.as_building"},    {"scattered-cabins", "repeat_unit"},      {"alternating-bays", "region"},
        {"scattered-pods", "scattered_pods"},         {"long-building-segments", "segments"},   {"rooms-stepping-down-slope", "repeat_unit"},
        {"fine-stick-screen", "region"}};
    for (const auto& [id, s] : status) {
        const Json* e = dm::entry(id);
        CHECK(e != nullptr);
        if (!e) {
            std::printf("  no entry %s\n", id.c_str());
            continue;
        }
        CHECK(e->str("status") == s);
        if (s != "ready") CHECK(!e->str("workaround").empty() && !e->str("workaround_zh").empty());  // a ready entry needs none
        CHECK(e->get("cases") && e->get("cases")->items.size() >= 2);
        for (const Json& c : e->get("cases")->items) CHECK(c.str("url").rfind("https://www.archdaily.com/", 0) == 0 && !c.str("learned").empty());
    }
    for (const auto& [id, op] : waits) {
        const Json* e = dm::entry(id);
        const bool has = e && missingOp(*e, op);
        CHECK(has);
        if (!has) std::printf("  %s does not wait for %s\n", id.c_str(), op.c_str());
    }
    // the case counts section 3 and 5 give the ops
    CHECK(missingOp(*dm::entry("long-building-segments"), "segments")->num("cases") == 4);
    CHECK(!missingOp(*dm::entry("long-building-segments"), "wrap_skin"));
    CHECK(dm::entry("long-building-segments")->get("cases")->items.size() == 4);
    CHECK(missingOp(*dm::entry("old-and-new-parts"), "roles.existing_new")->num("cases") == 9);
    CHECK(missingOp(*dm::entry("rooms-stepping-down-slope"), "repeat_unit")->num("cases") == 5);
    CHECK(missingOp(*dm::entry("coffered-landmark-canopy"), "thin_roof_slab.supports")->num("cases") == 3);
    // a needs_op entry is refused when run (said what is missing)
    const dm::Resolved r = dm::resolve("raked-piers", 1);  // still needs_op (wavy-roof is ready since 74C6)
    CHECK(!r.missing.empty());
    std::map<std::string, int> counts;
    for (const auto& id : dm::ids()) ++counts[dm::entry(id)->str("status")];
    std::printf("  %zu entries: ready %d, partial %d, needs_op %d\n", dm::ids().size(), counts["ready"], counts["partial"], counts["needs_op"]);
}

// Card 74H-2: the ranges round 2 widened, drawn within what the executor takes.
TEST(design74h_ranges_widened)
{
    // low-stilts: posts down to half a metre (Mountain Shelters)
    double lowest = 9;
    for (int s = 1; s <= 20; ++s) lowest = std::min(lowest, std::atof(pick(dm::resolve("low-stilts", s), "site.post_height").c_str()));
    std::printf("  low-stilts: lowest post %.2f m over seeds 1-20\n", lowest);
    CHECK(lowest >= 0.5 && lowest < 1.0);
    // umbrella-roof: as shallow as 10 degrees, hipped, the same reach all round (Shangri-La)
    std::set<std::string> types, covers;
    double flattest = 99;
    for (int s = 1; s <= 30; ++s) {
        const dm::Resolved r = dm::resolve("umbrella-roof", s);
        types.insert(pick(r, "roof.type"));
        covers.insert(pick(r, "roof.cover"));
        flattest = std::min(flattest, std::atof(pick(r, "roof.pitch").c_str()));
    }
    CHECK(types.count("\"hip\"") || types.count("hip"));
    CHECK(flattest >= 10 && flattest < 12);
    CHECK(covers.size() == 3);
    // ranges the executor does not take are in missing, not in the steps
    CHECK(missingOp(*dm::entry("raised-gable-walls"), "gable_walls.shape"));
    CHECK(missingOp(*dm::entry("open-courtyard"), "courtyard.position"));
    CHECK(missingOp(*dm::entry("scattered-windows"), "scattered_openings.gradient"));
    CHECK(missingOp(*dm::entry("undulating-facade"), "undulating_wall.on_roof") && missingOp(*dm::entry("undulating-facade"), "undulating_wall.profile"));
    CHECK(missingOp(*dm::entry("lifted-on-columns"), "pilotis.kind"));
    CHECK(missingOp(*dm::entry("folded-plate-roof"), "folded_roof.stagger"));
    CHECK(missingOp(*dm::entry("street-wall-screen-top"), "group_enclosure.cover"));
    // the cases round 2 added
    for (const auto& [id, n] : std::map<std::string, size_t>{{"continuous-balcony-bands", 5}, {"thin-roof-on-slim-columns", 3}, {"umbrella-roof", 2}, {"low-stilts", 2}})
        CHECK(dm::entry(id)->get("cases")->items.size() == n);
}

// Card 74H-4: every ready or partial entry this card wrote or changed, seeds 1-10, on every test mass it applies to.
TEST(design74h_touched_entries_pass_their_checks_every_seed)
{
    if (const char* one = std::getenv("DNURBS_DM74H_ONE"); one && *one) {  // id,slab|point|house|pavilion,seed
        std::string s = one;
        const std::string id = s.substr(0, s.find(','));
        s = s.substr(s.find(',') + 1);
        const std::string mass = s.substr(0, s.find(','));
        const int seed = std::atoi(s.substr(s.find(',') + 1).c_str());
        const Mass m = mass == "point" ? kPoint : mass == "house" ? kHouse : mass == "pavilion" ? kPavilion : kSlab;
        Made made = build(id, m, seed);
        std::printf("built %d %s\n", made.ok, made.why.c_str());
        for (const auto& p : made.r.picks) std::printf("  pick %d.%s = %s (%s)\n", p.step, p.key.c_str(), p.value.c_str(), p.from.c_str());
        for (const auto& l : made.B.moves) std::printf("  move: %s\n", l.c_str());
        for (const auto& l : made.B.moveGaps) std::printf("  gap: %s\n", l.c_str());
        std::map<std::string, int> kinds;
        for (const auto& p : made.B.pieces) ++kinds[std::string(bld::partName(p.part)) + "/" + p.kind];
        for (const auto& [k, n] : kinds) std::printf("  %d x %s\n", n, k.c_str());
        for (const auto& c : dm::checks(*dm::entry(id), made.B, {boxOf(m)}, 1)) std::printf("  check %s = %g %s\n", c.measure.c_str(), c.value, c.miss.c_str());
        return;
    }
    int runs = 0, fails = 0;
    std::vector<std::string> ids = kNew;
    ids.insert(ids.end(), kChanged.begin(), kChanged.end());
    for (const std::string& id : ids) {
        const Json& e = *dm::entry(id);
        const std::string s = e.str("status");
        if (s == "needs_op") continue;
        if (id == "street-wall-screen-top") continue;  // a group's enclosure: no single test mass has one (74A)
        const auto masses = massesFor(e);
        CHECK(!masses.empty());
        for (const Mass& m : masses)
            for (int seed = 1; seed <= 10; ++seed) {
                ++runs;
                std::string why;
                const bool ok = passes(id, m, seed, why);
                CHECK(ok);
                if (!ok) ++fails, std::printf("  %s (%s) on the %s, seed %d:%s\n", id.c_str(), s.c_str(), m.name, seed, why.c_str());
            }
    }
    std::printf("  %d runs (seeds 1-10), %d failing\n", runs, fails);
}

// Card 74H-3: find_moves finds them: 74B's phrases still right, round 2's types find the new entries, and a needs_op
// entry is answered with its workaround.
TEST(design74h_round_2_phrases_rank_right)
{
    int hits = 0, n = 0;
    auto want = [&](const char* words, const char* id) {
        ++n;
        hits += inTop(words, id) ? 1 : 0;
    };
    // 74B's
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
    // round 2's types
    want("林子里一个小神社，只要顶光", "light-funnels");
    want("a small chapel in the woods lit only from above", "light-funnels");
    want("纪念园里的接待小亭", "freestanding-dome");
    want("a station hall where people lose their way between levels", "funnel-void");
    want("山顶的观景平台，落地点要少", "raked-piers");
    want("a viewing platform over a valley on a few raked legs", "raked-piers");
    want("热带的菜市场，屋顶上立着波浪墙", "undulating-facade");
    want("旧厂房改成博物馆，老的要留着", "old-and-new-parts");
    want("an old factory turned into a museum, keep the old building", "old-and-new-parts");
    want("a footbridge over the river like a ribbon", "ribbon-path");
    want("窄地块的小酒店，楼梯挂在外面", "external-stairs");
    want("cabins scattered on a hillside, each with its own view", "scattered-cabins");
    want("酒店客房楼，玻璃和木格栅一格一格交替", "alternating-bays");
    want("alpine hut with shingles on the walls and roof alike", "one-skin");
    want("村里的小学，屋顶像连绵的山", "wavy-roof");
    want("热带度假客房，整面木门可以转开", "pivoting-facade-units");
    want("城市里往上盖的学校，立面上随机挑出小盒子", "scattered-pods");
    want("a long kindergarten that should read as a row of small houses", "long-building-segments");
    std::printf("  %d of %d phrases find the move meant in the first three\n", hits, n);
    CHECK(hits == n);

    // a needs_op entry found is answered with what it lacks and what to do meanwhile
    for (const auto& [words, id] : std::vector<std::pair<std::string, std::string>>{{"山顶的观景平台，落地点要少", "raked-piers"},
                                                                                   {"a footbridge over the river like a ribbon", "ribbon-path"},
                                                                                   {"林子里一个小神社，只要顶光", "light-funnels"}}) {
        dm::Query q;
        q.words = words;
        q.limit = 3;
        const std::string t = dm::findText(dm::find(q));
        const Json& e = *dm::entry(id);
        const std::string w = e.str("workaround").substr(0, 40), wz = e.str("workaround_zh").substr(0, 24);
        const bool ok = t.find(id) != std::string::npos && t.find(e.get("missing")->items[0].str("op")) != std::string::npos &&
                        (t.find(w) != std::string::npos || t.find(wz) != std::string::npos);
        CHECK(ok);
        if (!ok) std::printf("  %s: no missing op or workaround in:\n%s\n", id.c_str(), t.c_str());
    }
    if (std::getenv("DNURBS_DM74H_SHOW")) {
        dm::Query q;
        q.words = std::getenv("DNURBS_DM74H_SHOW");
        q.limit = 5;
        std::printf("%s\n", dm::findText(dm::find(q)).c_str());
    }
}

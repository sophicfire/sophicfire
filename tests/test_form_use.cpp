// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card FORMUSE (docs/commands/batch61_form_styles.md "FORMUSE"): form languages on real bases. The two test bases are
// made the base-surface way with SectionCage (stations at the outline's turns, a structure line at each turn) and keep
// their named loops; a language on a SubD base runs every step (done, or skipped saying why: never a gap or a failure),
// its grooves follow the base's soft loops, its proportion and body steps leave the base's form alone, the result says
// its likeness to the base and which named loops it kept; the ready-made pictures are a set on four bases; a vehicle
// language is paused for AI clients; the guide says the base comes first.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/FormBase.h"
#include "core/FormMoves.h"
#include "core/FormPreviews.h"
#include "core/FormSheet.h"
#include "core/FormStyle.h"
#include "core/PausedDomains.h"
#include "core/ToolsFiles.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace fm = dn::form;
using Json = dn::json::Value;

namespace {

const fm::BaseLoop* loopNamed(const std::vector<fm::BaseLoop>& ls, const std::string& n)
{
    for (const auto& l : ls)
        if (l.name == n) return &l;
    return nullptr;
}

// The run's steps not accounted for: a gap or a failure (a skip says why and is fine).
int unaccounted(const fm::MovesRun& r, std::string& what)
{
    int n = 0;
    for (const auto& s : r.steps)
        if (s.status == "gap" || s.status == "failed") ++n, what += std::to_string(s.index) + " " + s.op + " " + s.status + ": " + s.why + "\n";
    return n;
}

}  // namespace

TEST(formuse_test_bases_made_the_base_surface_way)
{
    const auto shell = fm::testShape("shell"), vessel = fm::testShape("vessel");
    CHECK(shell && ON_SubD::Cast(shell.get()));
    CHECK(vessel && ON_SubD::Cast(vessel.get()));
    CHECK(fm::testBaseLine("shell").find("Crease=shoulder@p2:tight=2.5,belt@p4:soft,base_edge@p5:tight=1.5") != std::string::npos);
    const auto sl = fm::testShapeLoops("shell");
    const fm::BaseLoop* belt = loopNamed(sl, "belt");
    const fm::BaseLoop* shoulder = loopNamed(sl, "shoulder");
    CHECK(belt && shoulder && loopNamed(sl, "base_edge"));
    if (belt && shoulder) {
        CHECK(belt->soft && !belt->ring && belt->tight == 0);
        CHECK(!shoulder->soft && shoulder->tight > 2);
        // A lengthwise line of a mirrored cage: one chain each side, joined across the ends into one closed path.
        CHECK(belt->chains.size() == 2);
        bool closed = false;
        const auto path = fm::loopPath(*belt, nullptr, closed);
        CHECK(closed && path.size() > belt->chains[0].size() * 2);
    }
    const auto vl = fm::testShapeLoops("vessel");
    for (const char* n : {"foot", "shoulder", "neck", "lip"}) {
        const fm::BaseLoop* l = loopNamed(vl, n);
        CHECK(l && l->ring && l->chains.size() == 1 && l->closed.front());
    }
    // The loops lie on the base's surface (within 1 % of its diagonal, as a run measures loops kept).
    if (shell && belt) {
        // Measured on its NURBS form (what the moves get; the nearest point is found on polysurfaces and meshes).
        std::string why;
        const auto nurbs = fm::baseAsNurbs(*ON_SubD::Cast(shell.get()), 0.01, why);
        const double kept = nurbs ? fm::loopKept(*nurbs, *belt, 0.01 * shell->BoundingBox().Diagonal().Length()) : 0;
        if (kept <= 0.95) std::printf("  formuse: the belt's points on the shell: %.0f %%\n", 100 * kept);
        CHECK(kept > 0.95);
    }
}

TEST(formuse_language_on_a_subd_base_runs_every_step)
{
    const auto shell = fm::testShape("shell");
    CHECK(shell != nullptr);
    if (!shell) return;
    const auto loops = fm::testShapeLoops("shell");
    for (const char* id : {"restrained-industrial", "consumer-unibody"}) {
        Json style, ops;
        std::string why;
        CHECK(dn::style::forms().resolve(id, style, why));
        CHECK(fm::opsOf(style, Json::object(), ops, why));
        fm::RunOptions o;
        o.loops = loops;
        o.stepSeconds = 60, o.totalSeconds = 240;  // a loaded machine: the counts, not the time, are tested here
        const fm::MovesRun r = fm::runMoves(*shell, ops, style, o);
        CHECK(r.error.empty() && r.onBase);
        std::string what;
        const int bad = unaccounted(r, what);
        std::printf("  formuse: %s on the shell base: %d of %zu steps done, %d not accounted for\n%s", id, r.done(), r.steps.size(), bad, what.c_str());
        CHECK(bad == 0);
        CHECK(r.done() >= 2);
        // The SubD was made NURBS first, said; the proportions are the base's.
        CHECK(!r.notes.empty() && r.notes.front().find("made NURBS first") != std::string::npos);
        for (const auto& s : r.steps)
            if (s.op == "proportion") CHECK(s.status == "skipped" && s.why.find("base") != std::string::npos);
        CHECK(r.result && ON_Brep::Cast(r.result.get()));
    }
    // Before the card: the SubD given as it is (base=0): the moves could not work on it.
    {
        Json style, ops;
        std::string why;
        CHECK(dn::style::forms().resolve("restrained-industrial", style, why) && fm::opsOf(style, Json::object(), ops, why));
        fm::RunOptions o;
        o.base = 0;
        const fm::MovesRun r = fm::runMoves(*shell, ops, style, o);
        std::string what;
        CHECK(unaccounted(r, what) > 0);
    }
}

TEST(formuse_grooves_follow_the_base_loops)
{
    const auto shell = fm::testShape("shell");
    CHECK(shell != nullptr);
    if (!shell) return;
    Json style = Json::object();
    style.set("id", Json::string("groove-only"));
    Json ops = Json::array();
    Json g = Json::object();
    g.set("op", Json::string("groove"));
    g.set("count", Json::number(1));
    g.set("width", Json::number(0.04));
    g.set("depth", Json::number(0.04));
    ops.push(g);
    fm::RunOptions o;
    o.loops = fm::testShapeLoops("shell");
    o.stepSeconds = 60, o.totalSeconds = 120;
    const fm::MovesRun r = fm::runMoves(*shell, ops, style, o);
    CHECK(r.steps.size() == 1);
    if (r.steps.size() == 1) {
        std::printf("  formuse: groove on the shell: %s - %s %s\n", r.steps[0].status.c_str(), r.steps[0].summary.c_str(), r.steps[0].why.c_str());
        CHECK(r.steps[0].status == "done");
        CHECK(r.steps[0].summary.find("along the base's loop belt") != std::string::npos);
    }
    // follow=no: across the long side as before.
    ops.items[0].set("follow", Json::string("no"));
    const fm::MovesRun r2 = fm::runMoves(*shell, ops, style, o);
    CHECK(r2.steps.size() == 1 && r2.steps[0].summary.find("across") != std::string::npos);
}

TEST(formuse_applied_to_a_base_keeps_its_loops_and_says_its_likeness)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    dn::CommandFilePlayer player(run);
    run.onFinished([&](const std::string&) { player.commandEnded(true); });
    run.onCancelled([&](const std::string&) { player.commandEnded(false); });
    player.play(dn::commandFileLines(fm::testBaseLine("vessel")), "test");
    dn::ObjectId base = 0;
    for (const auto& o : doc.objects())
        if (ON_SubD::Cast(o.geometry.get())) base = o.id;
    CHECK(base != 0);
    if (!base) return;
    CHECK(fm::baseLoopsOf(doc, base).size() >= 4);
    Json style;
    std::string why;
    CHECK(dn::style::forms().resolve("restrained-industrial", style, why));
    fm::ApplyOptions ao;
    ao.styleText = "restrained-industrial";
    ao.run.stepSeconds = 60, ao.run.totalSeconds = 240;
    const fm::ApplyResult a = fm::applyToDocument(doc, base, style, ao);
    CHECK(a.why.empty() && a.result != 0);
    std::printf("  formuse: restrained-industrial on the vessel base:\n%s", a.baseText.c_str());
    CHECK(a.baseText.find("likeness to the base:") != std::string::npos);
    CHECK(a.baseText.find("named loops") != std::string::npos);
    CHECK(a.likeness.lowest > 0.85);  // a restrained language keeps the base's form
    std::string rec;
    if (const dn::Object* o = doc.find(a.result))
        for (const auto& [k, v] : o->userStrings)
            if (k == "form.loops") rec = v;
    CHECK(rec.find("foot:") != std::string::npos && rec.find("lip:") != std::string::npos);
    // The base itself stays as it was (hidden), its loops on it.
    const dn::Object* b = doc.find(base);
    CHECK(b && ON_SubD::Cast(b->geometry.get()) && fm::baseLoopsOf(doc, base).size() >= 4);
    // A language that remakes the big form is said: a large twist on the base drops its likeness.
    Json twist = Json::object();
    twist.set("id", Json::string("twisted"));
    Json ops = Json::array();
    Json t = Json::object();
    t.set("op", Json::string("bend"));
    t.set("angle", Json::number(80));
    ops.push(t);
    twist.set("ops", ops);
    fm::ApplyOptions ao2;
    ao2.styleText = "twisted";
    ao2.keepSource = true;
    ao2.run.stepSeconds = 60, ao2.run.totalSeconds = 120;
    const fm::ApplyResult a2 = fm::applyToDocument(doc, base, twist, ao2);
    std::printf("  formuse: a strong bend on the vessel base:\n%s", a2.baseText.c_str());
    if (a2.run.done() > 0) CHECK(a2.baseText.find("WARNING: likeness to the base dropped") != std::string::npos);
}

TEST(formuse_preview_set_present)
{
    namespace pv = dn::form::previews;
    const std::filesystem::path dir = std::filesystem::path(DNURBS_SOURCE_DIR) / "data" / "form_styles" / "previews";
    int missing = 0, stale = 0;
    std::uintmax_t bytes = 0;
    for (const std::string& id : pv::previewIds())
        for (const char* shape : pv::kSetShapes) {
            const auto png = dir / (id + "@" + shape + ".png"), meta = dir / (id + "@" + shape + ".json");
            if (!std::filesystem::exists(png) || !std::filesystem::exists(meta)) {
                ++missing;
                std::printf("  formuse: %s on the %s has no picture: python3 tools/form_styles/make_previews.py --set\n", id.c_str(), shape);
                continue;
            }
            bytes += std::filesystem::file_size(png);
            std::ifstream f(meta);
            std::stringstream ss;
            ss << f.rdbuf();
            pv::Meta m;
            std::string why;
            if (!pv::readMeta(ss.str(), m, why) || m.hash != pv::languageHash(id)) {
                ++stale;
                std::printf("  formuse: %s on the %s is out of date: python3 tools/form_styles/make_previews.py --set\n", id.c_str(), shape);
            }
        }
    CHECK(missing == 0 && stale == 0);
    // Small: a palette picture each.
    std::printf("  formuse: the preview set is %.2f MB\n", bytes / 1e6);
    CHECK(bytes < 4'000'000);
}

TEST(formuse_vehicle_language_paused_for_ai)
{
    namespace pz = dn::paused;
    CHECK(pz::formStyleDomain("automotive-surface") != nullptr);
    CHECK(pz::formStyleDomain("Automotive-Surface") != nullptr);
    CHECK(pz::formStyleDomain("streamline") == nullptr);
    std::string named;
    CHECK(pz::formStyleNamedIn("{\"command\":\"FormStyle Style=automotive-surface\"}", &named) && named == "automotive-surface");
    CHECK(pz::formStyleNamedIn("{\"style\":\"汽车的面\"}") != nullptr);
    CHECK(pz::formStyleNamedIn("{\"op\":\"form_style\",\"style\":\"restrained-industrial\",\"mix\":\"automotive surface 0.3\"}") != nullptr);
    CHECK(pz::formStyleNamedIn("{\"style\":\"syd-mead\"}") != nullptr);  // 12-11: vehicles dropped, the child language is hidden too
    CHECK(pz::formStyleNamedIn("{\"style\":\"streamline\"}") == nullptr);
    // The user's own use is untouched: the library still has it.
    Json s;
    std::string why;
    CHECK(dn::style::forms().resolve("automotive-surface", s, why));
}

TEST(formuse_guide_says_the_base_comes_first)
{
    std::ifstream f(std::filesystem::path(DNURBS_SOURCE_DIR) / "data" / "mcp" / "modeling_guide.json");
    std::stringstream ss;
    ss << f.rdbuf();
    const auto j = dn::json::parse(ss.str());
    CHECK(j && j->isObject());
    if (!j) return;
    const Json* topics = j->get("topics");
    std::string steps;
    if (topics)
        for (const Json& t : topics->items)
            if (t.str("name") == "form_styles")
                if (const Json* st = t.get("steps"))
                    for (const Json& s : st->items) steps += s.s + "\n";
    const size_t base = steps.find("The base first, then the language");
    const size_t apply = steps.find("intent op=form_style id=");
    CHECK(base != std::string::npos && apply != std::string::npos && base < apply);
    CHECK(steps.find("get_guide topic=base_surface") != std::string::npos);
    CHECK(steps.find("checks=[\"likeness\"] against=[BASE]") != std::string::npos);
    CHECK(steps.find("15 %") != std::string::npos);
}

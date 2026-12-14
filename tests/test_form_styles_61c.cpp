// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 61C (docs/commands/batch61_form_styles.md "61C"): the contemporary abstract sculpture library. Every language
// loads and checks; the modern parents (Moore, Hepworth, Brancusi, Noguchi) are inherited by the contemporary ones;
// differs_from names real relatives; the sculpture moves (stand, lean, carve, grow, bridge, strings, dent, terrace,
// segment, stack, net, slice_stack, band, fold_plate, voxelize, lattice, plates, crumple) each do what they say on a
// generic shape; the new measures read them; and each language passes its own style_fit on the shapes it is meant for.
// FORM_TRACE=1 prints every language on every comparison shape (the steps and style_fit), for the card's table.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>

#include "core/BoundingBox.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/FormMoves.h"
#include "core/FormStyle.h"
#include "core/StyleFit.h"
#include "core/ToolsFiles.h"
#include "core/nodes/Json.h"
#include "testing.h"
#include "timing.h"

namespace fs = dn::style;
namespace fm = dn::form;
using Json = dn::json::Value;

namespace {

Json J(const std::string& t) { return *dn::json::parse(t); }

struct Run {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    Run()
    {
        run.onMessage([this](const std::string& m) { said.push_back(m); });
        player.onMessage([this](const std::string& m) { said.push_back(m); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    void line(const std::string& text) { player.play(dn::commandFileLines(text), "test"); }
    dn::ObjectId last() const { return doc.objects().empty() ? 0 : doc.objects().back().id; }
};

// Card 61A's comparison shapes: a long box, a flat cylinder, a blob, a thick curve.
dn::ObjectId makeShape(Run& R, const std::string& which)
{
    if (which == "box") R.line("Box 0,0,0 120,40,0 24");
    else if (which == "cylinder") R.line("Cylinder 0,0,0 32 12");
    else if (which == "blob") R.line("Ellipsoid 0,0,0 40,0,0 0,28,0 22");
    else {
        R.line("InterpCrv 0,0,0 35,22,0 75,-12,0 110,10,0 Enter");
        const dn::ObjectId c = R.last();
        R.doc.setSelection({c});
        R.line("Pipe Flat 9 9 Enter");
        const dn::ObjectId p = R.last();
        if (p != c) R.doc.remove(c);
        return p;
    }
    return R.last();
}

const char* const kLanguages[] = {"henry-moore",  "barbara-hepworth", "constantin-brancusi", "isamu-noguchi", "slice-stack",
                                  "steel-band",   "mirror-void",      "body-blocks",         "open-lattice",  "serial-stack",
                                  "line-net",     "steel-rock",       "welded-plates",       "carved-landscape", "crumpled-sheet"};
const char* const kParents[] = {"henry-moore", "barbara-hepworth", "constantin-brancusi", "isamu-noguchi"};

Json style(const std::string& id)
{
    Json s;
    std::string why;
    if (!fs::forms().resolve(id, s, why)) std::printf("  cannot resolve %s: %s\n", id.c_str(), why.c_str());
    return s;
}

// One language (or a written list of ops) on a shape: the run.
fm::MovesRun runOn(Run& R, dn::ObjectId id, const Json& st)
{
    Json ops;
    std::string why;
    fm::opsOf(st, Json(), ops, why);
    fm::RunOptions opt;
    // Card 75D: the step and run time limits are wall time: stretched by the machine's load.
    opt.stepSeconds = testing::loadScaled(opt.stepSeconds), opt.totalSeconds = testing::loadScaled(opt.totalSeconds);
    opt.tol = R.doc.absoluteTolerance();
    return fm::runMoves(*R.doc.find(id)->geometry, ops, st, opt);
}

fm::MovesRun runOps(Run& R, dn::ObjectId id, const std::string& opsJson)
{
    const Json st = J(R"({"id": "t", "edges": {"first": 0.2, "ratio": 0.5}, "sequence": {"ops": )" + opsJson + "}}");
    return runOn(R, id, st);
}

double measure(const ON_Geometry& g, const char* name)
{
    const fm::MeasureKind* k = fm::measureKind(name);
    if (!k) return -1e9;
    fm::FitShape s(g, 0.001);
    double v = 0;
    std::string why;
    if (!k->fn(s, v, why)) return -1e9;
    return v;
}

ON_BoundingBox boxOf(const ON_Geometry& g) { return dn::tightBoxIn({&g}, ON_Plane::World_xy); }

}  // namespace

TEST(form61c_every_language_loads_and_checks)
{
    const auto ids = fs::forms().libraryIds();
    for (const char* id : kLanguages) {
        CHECK(std::find(ids.begin(), ids.end(), id) != ids.end());
        const Json s = style(id);
        CHECK(s.str("id") == id);
        CHECK(fs::text(s, "about", "family") == "sculpture");
        const Json* about = fs::layerOf(s, "about");
        CHECK(about != nullptr);
        if (!about) continue;
        // References, sources (the kind of source), principles, differs_from, a picture prompt, grounding.
        for (const char* list : {"references", "sources", "principles", "differs_from", "keywords"}) {
            const Json* l = about->get(list);
            CHECK(l && l->isArray() && !l->items.empty());
        }
        CHECK(about->get("principles")->items.size() >= 4);
        CHECK(about->get("differs_from")->items.size() >= 2);
        CHECK(!fs::text(s, "about", "summary").empty() && !fs::text(s, "about", "summary_zh").empty());
        CHECK(!fs::text(s, "surface", "prompt").empty() && fs::isColour(fs::text(s, "surface", "colour")));
        CHECK(!fs::text(s, "grounding", "ground").empty() && !fs::text(s, "grounding", "scale").empty());
        // 3-5 criteria, each a known measure; every op a made move.
        const Json* rec = s.get("recognition");
        const Json* crit = rec ? rec->get("criteria") : nullptr;
        CHECK(crit && crit->items.size() >= 3 && crit->items.size() <= 5);
        if (crit)
            for (const Json& c : crit->items) {
                CHECK(fm::measureKind(c.str("measure")) != nullptr);
                CHECK(!c.str("what").empty() && !c.str("what_zh").empty());
            }
        Json ops;
        std::string why;
        CHECK(fm::opsOf(s, Json(), ops, why) && !ops.items.empty());
        for (const Json& op : ops.items) {
            const fm::MoveKind* k = fm::moveKind(op.str("op"));
            CHECK(k && k->made);
        }
        // The file as written checks against the schema (no unknown field, values in range).
        Json raw = J(R"({"id": "x"})");
        CHECK(fs::forms().resolve(id, raw, why));
    }
    // The format lists the new ops and measures, so a written language may use them.
    auto p = fs::forms().validate(J(R"({"id": "x", "sequence": {"ops": [{"op": "slice_stack", "count": 20, "rhythm": "golden", "smooth": true}]},
        "recognition": {"criteria": [{"measure": "twist", "min": 20}, {"measure": "developable_share", "min": 0.9}, {"measure": "pieces", "min": 2}]}})"));
    CHECK(p.empty());
    for (const auto& x : p) std::printf("  %s\n", x.c_str());
    p = fs::forms().validate(J(R"({"id": "x", "sequence": {"ops": [{"op": "band", "folds": 99}]}})"));
    CHECK(!p.empty());
}

TEST(form61c_parents_and_inheritance)
{
    // The four modern parents sit on neutral; every contemporary language reaches one of them.
    for (const char* p : kParents) {
        const Json s = style(p);
        CHECK(s.str("parent", "") == "neutral" || (s.get("_chain") && s.get("_chain")->items.size() == 2));
    }
    for (const char* id : kLanguages) {
        if (std::find(std::begin(kParents), std::end(kParents), std::string(id)) != std::end(kParents)) continue;
        const Json s = style(id);
        const Json* chain = s.get("_chain");
        CHECK(chain && chain->items.size() >= 3);
        bool modern = false;
        if (chain)
            for (const Json& c : chain->items)
                for (const char* p : kParents) modern = modern || c.s == p;
        CHECK(modern);
        if (!modern) std::printf("  %s has no modern parent\n", id);
    }
    // Inherited layers: crumpled-sheet takes steel-band's edges (sharp, no tiers) and Noguchi's... through steel-band.
    const Json cs = style("crumpled-sheet");
    CHECK(fs::text(cs, "edges", "kind") == "sharp");
    CHECK(fs::number(cs, "massing", "strength", -1) == 0);
    const Json* chain = cs.get("_chain");
    CHECK(chain && chain->items.size() == 4);  // crumpled-sheet, steel-band, isamu-noguchi, neutral
    // A child's own ops replace the parent's; its unset layers come from the parent.
    const Json mv = style("mirror-void");
    CHECK(fs::text(mv, "about", "family") == "sculpture" && fs::text(mv, "seams", "density") == "none");  // seams from Hepworth
    Json ops;
    std::string why;
    CHECK(fm::opsOf(mv, Json(), ops, why) && ops.items.front().str("op") == "proportion" && ops.items[1].str("op") == "body" && ops.items.size() == 4 &&
          ops.items[3].str("op") == "carve");  // 61F: a disc stood on its edge, then the dish
    // Found by a reference and by words.
    auto f = fs::forms().find("", "", "", "Richard Serra");
    CHECK(!f.empty() && f.front().id == "steel-band");
    f = fs::forms().find("瘦漏透皱");
    CHECK(!f.empty() && f.front().id == "steel-rock");
    f = fs::forms().find("crumpled metal");
    CHECK(!f.empty() && f.front().id == "crumpled-sheet");
}

TEST(form61c_differs_from_names_relatives)
{
    const auto ids = fs::forms().libraryIds();
    std::set<std::string> known(ids.begin(), ids.end());
    for (const char* id : kLanguages) {
        const Json s = style(id);
        const Json* d = fs::layerOf(s, "about")->get("differs_from");
        for (const Json& line : d->items) {
            // "against X: ..." or "against X (61A seed): ..."
            CHECK(line.s.rfind("against ", 0) == 0);
            std::string rel = line.s.substr(8);
            rel = rel.substr(0, rel.find_first_of(": ("));
            CHECK(known.count(rel) == 1);
            CHECK(rel != id);
            if (!known.count(rel)) std::printf("  %s: differs_from names %s\n", id, rel.c_str());
        }
        // related names known languages too.
        if (const Json* r = fs::layerOf(s, "about")->get("related"))
            for (const Json& x : r->items) CHECK(known.count(x.s) == 1);
    }
    // The pairs the card names tell each other apart: Moore and Hepworth, Serra and Caro name each other.
    auto names = [&](const char* a, const char* b) {
        const Json s = style(a);
        for (const Json& line : fs::layerOf(s, "about")->get("differs_from")->items)
            if (line.s.rfind(std::string("against ") + b, 0) == 0) return true;
        return false;
    };
    CHECK(names("henry-moore", "barbara-hepworth") && names("barbara-hepworth", "henry-moore"));
    CHECK(names("steel-band", "welded-plates") && names("welded-plates", "steel-band"));
    CHECK(names("slice-stack", "serial-stack") && names("serial-stack", "slice-stack"));
    CHECK(names("body-blocks", "open-lattice") && names("open-lattice", "body-blocks"));
}

TEST(form61c_moves_by_commands)
{
    // stand: the long side upright, the foot on the same ground.
    {
        Run R;
        const auto id = makeShape(R, "box");
        const auto r = runOps(R, id, R"([{"op": "stand"}])");
        CHECK(r.steps.size() == 1 && r.steps[0].status == "done");
        const auto bb = boxOf(*r.result);
        CHECK(std::fabs(bb.Diagonal().z - 120) < 0.5 && std::fabs(bb.m_min.z) < 0.5);
        CHECK(measure(*r.result, "upright") > 2.9);
        const auto again = runOps(R, id, R"([{"op": "stand"}, {"op": "stand"}])");
        CHECK(again.steps[1].status == "skipped");
    }
    // lean: tipped over the foot.
    {
        Run R;
        const auto id = makeShape(R, "box");
        const auto r = runOps(R, id, R"([{"op": "lean", "angle": 10}])");
        CHECK(r.steps[0].status == "done");
        CHECK(measure(*r.result, "axis_aligned_share") < 0.5);
    }
    // carve: a blind hollow; deep and wide on the front it is a void.
    {
        Run R;
        const auto id = makeShape(R, "box");
        const auto r = runOps(R, id, R"([{"op": "carve", "on": "top", "size": 0.5, "depth": 0.4}])");
        CHECK(r.steps[0].status == "done");
        CHECK(measure(*r.result, "concave_share") > 0.03);
        CHECK(measure(*r.result, "through_holes") == 0);
        const auto blob = makeShape(R, "blob");
        const auto v = runOps(R, blob, R"([{"op": "carve", "on": "front", "size": 0.7, "depth": 0.6}])");
        CHECK(v.steps[0].status == "done" && measure(*v.result, "concave_share") > 0.05);
    }
    // grow and bridge: a lobe; a bent bar closed into a loop (one hole more).
    {
        Run R;
        const auto id = makeShape(R, "box");
        const auto g = runOps(R, id, R"([{"op": "grow", "on": "end", "size": 0.8, "angle": 30}])");
        CHECK(g.steps[0].status == "done");
        CHECK(boxOf(*g.result).m_max.x > 121);
        const auto b = runOps(R, id, R"([{"op": "bend", "angle": 150}, {"op": "bridge", "size": 0.6}])");
        CHECK(b.steps[0].status == "done");
        CHECK(b.steps[1].status == "done");
        if (b.steps[1].status != "done") std::printf("  bridge: %s\n", b.report().c_str());
        CHECK(measure(*b.result, "through_holes") == 1);
    }
    // strings across a hole: several pieces (the body and its strings).
    {
        Run R;
        const auto id = makeShape(R, "blob");
        const auto r = runOps(R, id, R"([{"op": "hole", "axis": "short", "size": 0.5}, {"op": "strings", "count": 5}])");
        CHECK(r.steps[1].status == "done");
        if (r.steps[1].status != "done") std::printf("  strings: %s\n", r.report().c_str());
        CHECK(measure(*r.result, "pieces") == 6);
        // No opening: nothing to string (said).
        const auto none = runOps(R, id, R"([{"op": "strings"}])");
        CHECK(none.steps[0].status == "skipped" && none.steps[0].why.find("no opening") != std::string::npos);
    }
    // dent and terrace: scallops; steps down into the top.
    {
        Run R;
        const auto id = makeShape(R, "blob");
        const auto d = runOps(R, id, R"([{"op": "dent", "count": 6, "size": 0.35}])");
        CHECK(d.steps[0].status == "done");
        if (d.steps[0].status != "done") std::printf("  dent: %s\n", d.report().c_str());
        CHECK(measure(*d.result, "concave_share") > 0.03);
        // Pressed in from outside: one skin (a cutter left inside would leave a hollow, a second piece of faces), and the
        // box no smaller (the dents do not take the extremes away everywhere).
        CHECK(measure(*d.result, "pieces") == 1);
        if (measure(*d.result, "pieces") != 1) std::printf("  dent pieces %g\n", measure(*d.result, "pieces"));
        const auto box = makeShape(R, "box");
        const auto t = runOps(R, box, R"([{"op": "terrace", "count": 3, "depth": 0.2}])");
        CHECK(t.steps[0].status == "done");
        CHECK(measure(*t.result, "slab_levels") >= 5);
    }
    // segment: a thick curve cut into pieces along its length (a move that fits the tube); a 48D rhythm.
    {
        Run R;
        const auto tube = makeShape(R, "tube");
        const auto s = runOps(R, tube, R"([{"op": "segment", "count": 5, "gap": 0.3}])");
        CHECK(s.steps[0].status == "done");
        CHECK(measure(*s.result, "pieces") >= 5);
        const auto box = makeShape(R, "box");
        const auto g = runOps(R, box, R"([{"op": "segment", "count": 3, "gap": 0.2, "rhythm": "golden"}])");
        CHECK(g.steps[0].status == "done" && g.steps[0].summary.find("golden") != std::string::npos);
        CHECK(measure(*g.result, "pieces") == 3);
    }
    // stack: identical units with equal gaps.
    {
        Run R;
        const auto id = makeShape(R, "blob");
        const auto s = runOps(R, id, R"([{"op": "stack", "count": 4, "scale": 0.5, "gap": 1}])");
        CHECK(s.steps[0].status == "done");
        CHECK(measure(*s.result, "pieces") == 4 && measure(*s.result, "repeat") == 4);
        // 4 units of 22 high with 22 gaps: 7 x 22 tall.
        CHECK(std::fabs(boxOf(*s.result).Diagonal().z - 7 * 22) < 2);
    }
    // net: lines only.
    {
        Run R;
        const auto id = makeShape(R, "blob");
        const auto n = runOps(R, id, R"([{"op": "net", "count": 6, "loops": 3}])");
        CHECK(n.steps[0].status == "done");
        if (n.steps[0].status != "done") std::printf("  net: %s\n", n.report().c_str());
        CHECK(measure(*n.result, "pieces") >= 8);
        CHECK(measure(*n.result, "thickness_share") < 0.03);
    }
}

TEST(form61c_moves_made_in_core)
{
    // slice_stack: slabs, turned; the measures read them; smooth: one lofted face.
    {
        Run R;
        const auto id = makeShape(R, "box");
        const auto r = runOps(R, id, R"([{"op": "stand"}, {"op": "slice_stack", "count": 12, "angle": 60, "swell": 0.2}])");
        CHECK(r.steps[1].status == "done");
        CHECK(r.steps[1].calls.size() == 1 && r.steps[1].calls[0].rfind("core slice_stack", 0) == 0);
        CHECK(measure(*r.result, "pieces") == 12);
        CHECK(measure(*r.result, "slab_levels") >= 12);
        const double tw = measure(*r.result, "twist");
        CHECK(tw > 40 && tw < 80);
        const auto sm = runOps(R, id, R"([{"op": "stand"}, {"op": "slice_stack", "count": 8, "angle": 45, "smooth": true}])");
        CHECK(sm.steps[1].status == "done");
        if (sm.steps[1].status != "done") std::printf("  smooth: %s\n", sm.report().c_str());
        CHECK(measure(*sm.result, "pieces") == 1);
        // 48D rhythm: thicknesses shrink by φ over the stack (the first slab φ times the last).
        const auto g = runOps(R, id, R"([{"op": "stand"}, {"op": "slice_stack", "count": 6, "angle": 0, "swell": 0, "rhythm": "golden"}])");
        CHECK(g.steps[1].status == "done" && g.steps[1].summary.find("golden") != std::string::npos);
    }
    // band and fold_plate: developable, thin; fold_plate flat facets.
    {
        Run R;
        const auto id = makeShape(R, "box");
        const auto b = runOps(R, id, R"([{"op": "band", "count": 2, "height": 0.35, "angle": 5}])");
        CHECK(b.steps[0].status == "done");
        CHECK(measure(*b.result, "pieces") == 2);
        CHECK(measure(*b.result, "developable_share") > 0.95);
        CHECK(measure(*b.result, "thickness_share") < 0.05);
        CHECK(std::fabs(boxOf(*b.result).Diagonal().z - 42) < 3);
        if (std::fabs(boxOf(*b.result).Diagonal().z - 42) >= 3) std::printf("  band height %g\n%s", boxOf(*b.result).Diagonal().z, b.report().c_str());
        const auto f = runOps(R, id, R"([{"op": "fold_plate", "folds": 3}])");
        CHECK(f.steps[0].status == "done");
        CHECK(measure(*f.result, "planar_share") > 0.99);
        CHECK(measure(*f.result, "creases") >= 6);
    }
    // voxelize: orthogonal blocks of several sizes; lattice: an open grid, welded.
    {
        Run R;
        const auto id = makeShape(R, "blob");
        const auto v = runOps(R, id, R"([{"op": "voxelize", "size": 0.3, "count": 3}])");
        CHECK(v.steps[0].status == "done");
        CHECK(measure(*v.result, "axis_aligned_share") > 0.99);
        CHECK(measure(*v.result, "pieces") >= 8);
        CHECK(v.steps[0].summary.find("block sizes") != std::string::npos);
        const auto box = makeShape(R, "box");
        const auto l = runOps(R, box, R"([{"op": "lattice", "size": 0.5, "width": 0.12, "weld": false}])");
        CHECK(l.steps[0].status == "done");
        if (l.steps[0].status != "done") std::printf("  lattice: %s\n", l.report().c_str());
        CHECK(measure(*l.result, "axis_aligned_share") > 0.99);
        CHECK(measure(*l.result, "repeat") >= 6);
        CHECK(measure(*l.result, "pieces") > 20);
        CHECK(measure(*l.result, "thickness_share") < 0.08);
    }
    // plates: flat, thin, some at angles, welded into one; crumple: folded sheets.
    {
        Run R;
        const auto id = makeShape(R, "box");
        const auto p = runOps(R, id, R"([{"op": "plates", "count": 5}])");
        CHECK(p.steps[0].status == "done");
        CHECK(measure(*p.result, "planar_share") > 0.99);
        CHECK(measure(*p.result, "axis_aligned_share") < 0.9);
        CHECK(measure(*p.result, "thickness_share") < 0.1);
        const auto blob = makeShape(R, "blob");
        const auto c = runOps(R, blob, R"([{"op": "crumple", "size": 0.4}])");
        CHECK(c.steps[0].status == "done");
        if (c.steps[0].status != "done") std::printf("  crumple: %s\n", c.report().c_str());
        CHECK(measure(*c.result, "creases") >= 4);
        CHECK(measure(*c.result, "thickness_share") == 0);
    }
}

TEST(form61c_style_fit_on_intended_shapes)
{
    // Each language passes all its own criteria on the shapes it is meant for (the box is a fair start for all; the
    // others listed where the language is meant for them too).
    const std::map<std::string, std::vector<std::string>> meant = {
        {"henry-moore", {"box", "cylinder"}},       {"barbara-hepworth", {"box", "cylinder"}}, {"constantin-brancusi", {"box", "blob"}},
        {"isamu-noguchi", {"box", "blob"}},     {"slice-stack", {"box", "blob"}},      {"steel-band", {"box", "cylinder", "blob"}},
        {"mirror-void", {"box", "blob"}},       {"body-blocks", {"box", "blob"}},      {"open-lattice", {"box"}},
        {"serial-stack", {"box", "blob"}},      {"line-net", {"box", "blob"}},         {"steel-rock", {"box", "blob"}},
        {"welded-plates", {"box", "cylinder"}}, {"carved-landscape", {"box"}},         {"crumpled-sheet", {"box", "blob"}}};
    int all = 0, pass = 0;
    for (const auto& [lang, shapes] : meant)
        for (const auto& shape : shapes) {
            Run R;
            const auto id = makeShape(R, shape);
            const Json st = style(lang);
            const auto r = runOn(R, id, st);
            const auto fit = fm::styleFit(*r.result, st, 0.001);
            ++all;
            pass += fit.passed == fit.total();
            CHECK(fit.passed == fit.total());
            if (fit.passed != fit.total()) std::printf("  %s on %s:\n%s%s", lang.c_str(), shape.c_str(), r.report(false).c_str(), fit.text().c_str());
        }
    std::printf("  form61c style_fit on intended shapes: %d of %d pass all\n", pass, all);
}

TEST(form61c_all_on_the_shapes)
{
    // Every language on every comparison shape: each step done, skipped, a gap or failed, never silent. With FORM_TRACE
    // the table the card's doc reads (steps, style_fit, faces and control points, time).
    for (const char* lang : kLanguages) {
        const Json st = style(lang);
        for (const char* shape : {"box", "cylinder", "blob", "tube"}) {
            if (getenv("FORM_ONLY") && std::string(getenv("FORM_ONLY")) != lang) continue;
            Run R;
            const auto id = makeShape(R, shape);
            const auto t0 = std::chrono::steady_clock::now();
            const auto r = runOn(R, id, st);
            const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            CHECK(r.error.empty());
            int gaps = 0;
            for (const auto& s : r.steps) {
                CHECK(s.status == "done" || !s.why.empty());
                gaps += s.status == "gap" || s.status == "failed";
            }
            CHECK(int(r.gaps.items.size()) == gaps);
            if (getenv("FORM_TRACE")) {
                const auto fit = fm::styleFit(*r.result, st, 0.001);
                int faces = 0, cvs = 0;
                if (const ON_Brep* b = ON_Brep::Cast(r.result.get())) {
                    faces = b->m_F.Count();
                    for (int i = 0; i < b->m_S.Count(); ++i)
                        if (const ON_NurbsSurface* ns = ON_NurbsSurface::Cast(b->m_S[i])) cvs += ns->CVCount(0) * ns->CVCount(1);
                        else if (b->m_S[i]) {
                            ON_NurbsSurface tmp;
                            if (b->m_S[i]->GetNurbForm(tmp)) cvs += tmp.CVCount(0) * tmp.CVCount(1);
                        }
                }
                std::printf("== %s on %s: %d/%d done, fit %d/%d, %d faces, %d CVs, %.1f s\n%s%s", lang, shape, r.done(), int(r.steps.size()), fit.passed,
                            fit.total(), faces, cvs, secs, r.report(getenv("FORM_CALLS") != nullptr).c_str(), fit.text().c_str());
                std::fflush(stdout);
            }
        }
    }
}

TEST(form61c_bench_file)
{
    // With FORM_BENCH=path.3dm: every language on its own box, side by side, written to one file for --bench-orbit (the
    // card's weight). Without it, only the first language, to keep the apply path covered.
    const char* path = getenv("FORM_BENCH");
    Run R;
    int k = 0;
    for (const char* lang : kLanguages) {
        if (!path && k > 0) break;
        R.line("Box " + std::to_string(300 * k) + ",0,0 " + std::to_string(300 * k + 120) + ",40,0 24");
        const dn::ObjectId id = R.last();
        fm::ApplyOptions opt;
        opt.styleText = lang;
        opt.run.tol = R.doc.absoluteTolerance();
        const fm::ApplyResult a = fm::applyToDocument(R.doc, id, style(lang), opt);
        CHECK(a.result != 0 && a.why.empty());
        ++k;
    }
    if (path) {
        std::string err;
        CHECK(dn::write3dm(R.doc, path, &err));
        std::printf("  form61c bench file %s %s\n", path, err.c_str());
    }
}

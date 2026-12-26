// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 61A (docs/commands/batch61_form_styles.md): form languages. The shared style library (both kinds load, inherit,
// check with field-level messages, mix, find); the move executor (each operation one undo step, gaps reported, a re-run
// with changed parameters); check style_fit; the form.style and form.apply nodes; the FormStyle command; the four
// comparison shapes (a long box, a flat cylinder, a blob, a thick curve) with each seed language.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "core/BoundingBox.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/FormMoves.h"
#include "core/FormStyle.h"
#include "core/ModelCheck.h"
#include "core/ObjectInfo.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeGraph.h"
#include "core/StyleFit.h"
#include "core/ToolsFiles.h"
#include "core/arch/ArchStyle.h"
#include "core/nodes/Json.h"
#include "testing.h"
#include "timing.h"

namespace fs = dn::style;
namespace fm = dn::form;
using Json = dn::json::Value;

namespace {

Json J(const std::string& t) { return *dn::json::parse(t); }

bool contains(const std::vector<std::string>& v, const std::string& part)
{
    for (const auto& s : v)
        if (s.find(part) != std::string::npos) return true;
    return false;
}

// A document with a command runner and the line player.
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
    std::string lastSaid(size_t n = 3) const
    {
        std::string s;
        for (size_t i = said.size() > n ? said.size() - n : 0; i < said.size(); ++i) s += " | " + said[i];
        return s;
    }
};

// The comparison shapes, each made by its command: a long box, a flat cylinder, a blob, a thick curve.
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

const ON_Brep* brepOf(const ON_Geometry* g) { return ON_Brep::Cast(g); }

}  // namespace

TEST(form61a_library_loads_both_kinds)
{
    // Architectural styles still load through the shared library, and the form languages through the same.
    CHECK(!dn::arch::style::libraryIds().empty());
    CHECK(fs::libraryOf("arch") == &dn::arch::style::library());
    CHECK(fs::libraryOf("form") == &fs::forms());
    const auto ids = fs::forms().libraryIds();
    CHECK(std::find(ids.begin(), ids.end(), "neutral") != ids.end());
    CHECK(std::find(ids.begin(), ids.end(), "restrained-industrial") != ids.end());
    CHECK(std::find(ids.begin(), ids.end(), "pierced-mass") != ids.end());
    // Every seed checks against its schema.
    for (const std::string& id : ids) {
        Json s;
        std::string why;
        CHECK(fs::forms().resolve(id, s, why));
        if (!why.empty()) std::printf("  %s: %s\n", id.c_str(), why.c_str());
    }
    // Inheriting: the seed's own edges laid over neutral's.
    Json s;
    std::string why;
    CHECK(fs::forms().resolve("工业产品的克制派", s, why));
    CHECK(s.str("id") == "restrained-industrial" && s.get("_chain") && s.get("_chain")->items.size() == 2);
    CHECK(fs::number(s, "edges", "first", 0) == 0.5 && fs::number(s, "edges", "ratio", 0) == 0.3);  // 61F: generous corners, tiers a third
    // Field-level messages, both kinds.
    auto p = fs::forms().validate(J(R"({"id": "x", "edges": {"frist": 0.2}})"));
    CHECK(contains(p, "edges.frist: no such field (did you mean first?)"));
    p = fs::forms().validate(J(R"({"id": "x", "sequence": {"ops": [{"op": "melt"}]}})"));
    CHECK(contains(p, "sequence.ops[0].op: \"melt\" is not one of proportion"));
    p = fs::forms().validate(J(R"({"id": "x", "recognition": {"criteria": [{"measure": "fillet_tiers", "min": "two"}]}})"));
    CHECK(contains(p, "recognition.criteria[0].min: a number"));
    p = fs::forms().validate(J(R"({"id": "x", "surface": {"colour": "grey"}})"));
    CHECK(contains(p, "surface.colour: a colour \"#rrggbb\" (not \"grey\")"));
    p = fs::forms().validate(J(R"({"id": "x", "plan": {}})"));
    CHECK(contains(p, "plan: no such field") && contains(p, "a form language has"));
    p = dn::arch::style::validate(J(R"({"id": "x", "roof": {"tpye": "gable"}})"));
    CHECK(contains(p, "roof.tpye: no such field (did you mean type?)"));
    p = dn::arch::style::validate(J(R"({"id": "x", "materials": {"wall": {"colour": "red"}}})"));
    CHECK(contains(p, "materials.wall.colour: a colour"));
    CHECK(!fs::forms().resolve("no-such-language", s, why) && why.find("no form language \"no-such-language\"") != std::string::npos &&
          why.find("describe_style kind=form name=schema") != std::string::npos);
    CHECK(!dn::arch::style::resolve("no-such-style", s, why) && why.find("no style \"no-such-style\"") != std::string::npos);
    // A written one with a parent.
    CHECK(fs::forms().resolve(R"({"id": "mine", "parent": "pierced-mass", "edges": {"first": 0.2}})", s, why));
    CHECK(fs::number(s, "edges", "first", 0) == 0.2 && fs::text(s, "about", "family") == "sculpture");
    // Mixing: numbers by weight; a layer whole from one.
    fs::Mix m;
    CHECK(fs::forms().readMix("pierced-mass 0.5; sequence=restrained-industrial", m, why));
    Json base, mixed;
    CHECK(fs::forms().resolve("restrained-industrial", base, why) && fs::forms().mix(base, m, mixed, why));
    CHECK(std::fabs(fs::number(mixed, "edges", "first", 0) - 0.41) < 1e-9);
    CHECK(mixed.get("sequence") && mixed.get("sequence")->get("ops")->items.size() == 6);  // 61F: the golden block first
    CHECK(!fs::forms().readMix("pierced-mass 0.5; roof=x", m, why) && why.find("no layer \"roof\"") != std::string::npos);
    // Finding: by words, by a reference; the kind told.
    auto f = fs::forms().find("hard surface split line");
    CHECK(!f.empty() && f.front().id == "restrained-industrial" && f.front().kind == "form");
    f = fs::forms().find("", "", "", "Hepworth");
    // Card 61C: the sculptor's own language first, then the languages that list her.
    CHECK(!f.empty() && f.front().id == "barbara-hepworth");
    CHECK(std::any_of(f.begin(), f.end(), [](const auto& x) { return x.id == "pierced-mass"; }));
    CHECK(fs::kindOf("pierced-mass") == "form" && fs::kindOf("classical") == "arch" && fs::kindOf("neutral", "form") == "form");
    CHECK(fs::kindOf(R"({"id": "x", "sequence": {"ops": []}})") == "form");
    CHECK(fs::describeForm(base).find("sequence (操作序列):") != std::string::npos);
}

TEST(form61a_executor_on_the_shapes)
{
    // Every seed language on every comparison shape: each step done, skipped (said why), a gap (said what is
    // missing) or failed (said why); none silently left out.
    for (const char* lang : {"neutral", "restrained-industrial", "pierced-mass"}) {
        Json style;
        std::string why;
        CHECK(fs::forms().resolve(lang, style, why));
        Json ops;
        CHECK(fm::opsOf(style, Json(), ops, why));
        for (const char* shape : {"box", "cylinder", "blob", "tube"}) {
            Run R;
            const dn::ObjectId id = makeShape(R, shape);
            const dn::Object* o = R.doc.find(id);
            CHECK(o && o->geometry);
            if (!o) continue;
            if (getenv("FORM_ONLY") && std::string(getenv("FORM_ONLY")) != shape) continue;
            fm::RunOptions opt;
            // Card 75D: the step and run time limits are wall time: stretched by the machine's load.
            opt.stepSeconds = testing::loadScaled(opt.stepSeconds), opt.totalSeconds = testing::loadScaled(opt.totalSeconds);
            opt.tol = R.doc.absoluteTolerance();
            const auto t0 = std::chrono::steady_clock::now();
            const fm::MovesRun run = fm::runMoves(*o->geometry, ops, style, opt);
            const auto t1 = std::chrono::steady_clock::now();
            CHECK(run.error.empty());
            CHECK(run.steps.size() == ops.items.size());
            int gaps = 0;
            for (const auto& st : run.steps) {
                CHECK(st.status == "done" || st.status == "skipped" || st.status == "gap" || st.status == "failed");
                CHECK(st.status == "done" || !st.why.empty());
                gaps += st.status == "gap" || st.status == "failed";
            }
            CHECK(int(run.gaps.items.size()) == gaps);
            if (getenv("FORM_TRACE")) std::printf("== %s on %s (%.1f s)\n%s", lang, shape, std::chrono::duration<double>(t1 - t0).count(), run.report(true).c_str()), std::fflush(stdout);
            const fm::FitResult fit = fm::styleFit(*run.result, style, opt.tol);
            const auto t2 = std::chrono::steady_clock::now();
            if (getenv("FORM_TRACE")) std::printf("%s(fit %.1f s)\n", fit.text().c_str(), std::chrono::duration<double>(t2 - t1).count()), std::fflush(stdout);
        }
    }
}

TEST(form61a_apply_each_step_undoable_and_rerun)
{
    Run R;
    const dn::ObjectId box = makeShape(R, "box");
    Json style;
    std::string why;
    CHECK(fs::forms().resolve("restrained-industrial", style, why));
    fm::ApplyOptions opt;
    opt.styleText = "restrained-industrial";
    opt.run.tol = R.doc.absoluteTolerance();
    const size_t undoBefore = R.doc.undoNames().size();
    const fm::ApplyResult r = fm::applyToDocument(R.doc, box, style, opt);
    CHECK(r.why.empty() && r.result != 0 && r.result != box);
    CHECK(r.run.done() == 6);  // 61F: the golden block, then 61A's five
    // One undo step to add the result, then one an operation that changed the shape.
    CHECK(r.undoSteps == 1 + r.run.done());
    CHECK(R.doc.undoNames().size() == undoBefore + size_t(r.undoSteps));
    CHECK(R.doc.undoName().find("FormStyle 6/6: recess") == 0);
    CHECK(R.doc.find(box) && R.doc.find(box)->hidden);
    fm::RunRecord rec;
    CHECK(fm::runRecordOf(R.doc, r.result, rec) && rec.style == "restrained-industrial" && rec.source == R.doc.find(box)->uuid);
    // Undo takes the operations back one by one: the result's faces step back through each step's shape.
    std::vector<int> faces;
    for (const auto& st : r.run.steps) faces.push_back(brepOf(st.geometry.get())->m_F.Count());
    for (int k = r.undoSteps - 1; k >= 1; --k) {
        CHECK(R.doc.undo());
        const dn::Object* o = R.doc.find(r.result);
        CHECK(o && brepOf(o->geometry.get()));
        if (o && brepOf(o->geometry.get())) CHECK(brepOf(o->geometry.get())->m_F.Count() == (k >= 2 ? faces[size_t(k - 2)] : 6));
    }
    CHECK(R.doc.undo());  // the result's own step: gone, the box shown again
    CHECK(!R.doc.find(r.result) && !R.doc.find(box)->hidden);
    for (int k = 0; k < r.undoSteps; ++k) CHECK(R.doc.redo());
    CHECK(R.doc.find(r.result) && brepOf(R.doc.find(r.result)->geometry.get())->m_F.Count() == faces.back());
    // Made again with changed parameters: on the result, from its hidden shape, in place (same id).
    fm::ApplyOptions again = opt;
    again.run.params = J(R"({"plan corners": {"size": 0.1}, "5": {"count": 2}})");
    const fm::ApplyResult r2 = fm::applyToDocument(R.doc, r.result, style, again);
    CHECK(r2.why.empty() && r2.result == r.result);
    CHECK(r2.run.steps.size() == 6 && r2.run.steps[1].summary.find("R4.58") != std::string::npos);
    CHECK(r2.run.steps[4].summary.find("2 split lines") == 0);
    CHECK(fm::runRecordOf(R.doc, r.result, rec) && rec.params.get("plan corners") != nullptr);
    // Only the first steps.
    fm::ApplyOptions two = opt;
    two.run.upTo = 2;
    const fm::ApplyResult r3 = fm::applyToDocument(R.doc, r.result, style, two);
    CHECK(r3.why.empty() && r3.run.steps.size() == 2 && r3.run.done() == 2);
    // A param naming no step is refused, naming the steps.
    Json ops;
    CHECK(!fm::opsOf(style, J(R"({"handle": {"size": 1}})"), ops, why) && why.find("no step \"handle\"") != std::string::npos &&
          why.find("6 recess \"panel\"") != std::string::npos);
}

TEST(form61a_gaps_are_reported)
{
    Run R;
    const dn::ObjectId blob = makeShape(R, "blob");
    Json style;
    std::string why;
    CHECK(fs::forms().resolve(R"({"id": "gappy", "parent": "neutral", "sequence": {"ops": [
        {"op": "soften"}, {"op": "recess"}, {"op": "recess", "optional": true}, {"op": "fillet", "on": "vertical"}]}})",
                              style, why));
    Json ops;
    CHECK(fm::opsOf(style, Json(), ops, why));
    ops.push(J(R"({"op": "melt"})"));
    fm::RunOptions o;
    // Card 75D: the step and run time limits are wall time: stretched by the machine's load.
    o.stepSeconds = testing::loadScaled(o.stepSeconds), o.totalSeconds = testing::loadScaled(o.totalSeconds);
    o.tol = R.doc.absoluteTolerance();
    const fm::MovesRun run = fm::runMoves(*R.doc.find(blob)->geometry, ops, style, o);
    CHECK(run.steps.size() == 5);
    if (run.steps.size() == 5) {
        CHECK(run.steps[0].status == "gap" && run.steps[0].why.find("SubD skin") != std::string::npos);  // card 61C made slice_stack: a move still not made
        CHECK(run.steps[1].status == "gap" && run.steps[1].why.find("needs a flat face") != std::string::npos);      // not optional: a gap
        CHECK(run.steps[2].status == "skipped" && run.steps[2].why.find("needs a flat face") != std::string::npos);  // optional: a note
        CHECK(run.steps[3].status == "skipped" && run.steps[3].why.find("no sharp edges are vertical") != std::string::npos);
        CHECK(run.steps[4].status == "gap" && run.steps[4].why.find("no move \"melt\"") != std::string::npos);
    }
    CHECK(run.gaps.items.size() == 3 && run.gaps.items[0].num("step") == 1 && run.gaps.items[0].str("op") == "soften");
    const std::string rep = run.report(true);
    CHECK(rep.find("_gaps (3):") != std::string::npos && rep.find("step 5 melt") != std::string::npos);
    // A move that cuts a thick curve in two fails, said so (no piece kept quietly); an end cap is no panel's face. (Until
    // 2026-12-23 the case was a hole 0.42 of the box's width: a hole is now no wider than most of the bar where it goes
    // through, tests/test_form_styles_opt.cpp; a hollow wider and deeper than the bar still cuts it.)
    {
        Run T;
        const dn::ObjectId tube = makeShape(T, "tube");
        const fm::MovesRun rh = fm::runMoves(*T.doc.find(tube)->geometry, J(R"([{"op": "hole", "size": 0.42}])"), style, o);
        CHECK(rh.steps.size() == 1 && rh.steps[0].status == "done" && rh.result && fm::pieceCount(*rh.result) == 1);
        const fm::MovesRun rt =
            fm::runMoves(*T.doc.find(tube)->geometry, J(R"([{"op": "carve", "on": "top", "size": 1.4, "depth": 1.3}, {"op": "recess", "optional": true}])"), style, o);
        CHECK(rt.steps.size() == 2 && rt.steps[0].status == "failed" && rt.steps[0].why.find("into 2 pieces") != std::string::npos);
        CHECK(rt.steps.size() == 2 && rt.steps[1].status == "skipped" && rt.steps[1].why.find("under 15 %") != std::string::npos);
        CHECK(rt.gaps.items.size() == 1 && rt.gaps.items[0].str("missing").find("failed: it cut the shape") == 0);
    }
    // Every move not made yet is listed as such.
    CHECK(fm::movesText().find("slice_stack (切片堆叠)") != std::string::npos && fm::movesText().find("NOT MADE YET") != std::string::npos);
    // A move kind registered later (65B's way) runs through the same executor.
    fm::MoveKind nudge;
    nudge.op = "test_nudge";
    nudge.what = "Moves the shape up by its smallest side (a test).";
    nudge.whatZh = "测试";
    nudge.translate = [](const fm::MoveContext& c) {
        fm::MoveExpansion e;
        Json sel = Json::object();
        Json ids = Json::array();
        ids.push(Json::string("$target"));
        sel.set("ids", ids);
        e.calls.push_back({"select", sel});
        Json line = Json::object();
        char buf[64];
        std::snprintf(buf, sizeof buf, "Move 0,0,0 0,0,%g", c.shape.minDim());
        line.set("command", Json::string(buf));
        e.calls.push_back({"run_command", line});
        e.summary = "nudged up";
        return e;
    };
    fm::registerMove(nudge);
    const fm::MovesRun run2 = fm::runMoves(*R.doc.find(blob)->geometry, J(R"([{"op": "test_nudge"}])"), style, o);
    CHECK(run2.steps.size() == 1 && run2.steps[0].status == "done");
    CHECK(run2.result && std::fabs(run2.result->BoundingBox().Center().z - R.doc.find(blob)->geometry->BoundingBox().Center().z - 44) < 0.5);
}

TEST(form61a_the_other_moves)
{
    // The moves the seeds do not use, each on its own on the long box: done, and the shape changed the way it says.
    Run R;
    const dn::ObjectId box = makeShape(R, "box");
    const ON_Geometry& g = *R.doc.find(box)->geometry;
    Json style;
    std::string why;
    CHECK(fs::forms().resolve("neutral", style, why));
    fm::RunOptions o;
    // Card 75D: the step and run time limits are wall time: stretched by the machine's load.
    o.stepSeconds = testing::loadScaled(o.stepSeconds), o.totalSeconds = testing::loadScaled(o.totalSeconds);
    o.tol = R.doc.absoluteTolerance();
    auto one = [&](const char* move) {
        const fm::MovesRun r = fm::runMoves(g, J(std::string("[") + move + "]"), style, o);
        if (r.steps.size() != 1 || r.steps[0].status != "done")
            std::printf("  %s: %s\n", move, r.steps.empty() ? r.error.c_str() : (r.steps[0].status + " " + r.steps[0].why).c_str());
        return r;
    };
    auto box3 = [](const fm::MovesRun& r) { return dn::tightBoxIn({r.result.get()}, ON_Plane::World_xy); };
    fm::MovesRun r = one(R"({"op": "chamfer", "on": "long", "size": 0.1})");
    CHECK(r.steps[0].status == "done" && brepOf(r.result.get())->m_F.Count() == 10);
    r = one(R"({"op": "bevel_cut", "angle": 45, "size": 0.3})");
    CHECK(r.steps[0].status == "done" && brepOf(r.result.get())->m_F.Count() == 7 && brepOf(r.result.get())->IsSolid());
    r = one(R"({"op": "cut", "at": 0.8, "angle": 20})");
    CHECK(r.steps[0].status == "done" && box3(r).m_max.x < 120 && box3(r).m_max.x > 90);
    r = one(R"({"op": "twist", "angle": 40})");
    CHECK(r.steps[0].status == "done" && box3(r).m_max.z > 24.5);
    r = one(R"({"op": "taper", "scale": 0.5})");
    CHECK(r.steps[0].status == "done" && brepOf(r.result.get()));
    r = one(R"({"op": "bend", "angle": 40})");
    CHECK(r.steps[0].status == "done" && box3(r).Diagonal().z > 26);  // it bends toward the short side (z)
    r = one(R"({"op": "shell", "size": 0.1})");
    CHECK(r.steps[0].status == "done" && brepOf(r.result.get()) && brepOf(r.result.get())->m_F.Count() > 6);
    r = one(R"({"op": "hole", "count": 3, "size": 0.3})");
    CHECK(r.steps[0].status == "done" && fm::styleFit(*r.result, J(R"({"id": "h", "recognition": {"criteria": [{"measure": "through_holes", "min": 3, "max": 3}]}})"), o.tol).passed == 1);
    r = one(R"({"op": "groove", "count": 3, "axis": "long"})");
    CHECK(r.steps[0].status == "done");
    if (r.result) {
        const fm::FitResult gf = fm::styleFit(*r.result, J(R"({"id": "g", "recognition": {"criteria": [{"measure": "seam_lines", "min": 3, "max": 3}]}})"), o.tol);
        CHECK(gf.passed == 1);
        if (gf.passed != 1) std::printf("  %s %s", r.steps[0].summary.c_str(), gf.text().c_str());
    }
}

TEST(form61a_style_fit)
{
    Run R;
    const dn::ObjectId box = makeShape(R, "box");
    const ON_Geometry& g = *R.doc.find(box)->geometry;
    Json style = J(R"({"id": "t", "recognition": {"criteria": [
        {"measure": "elongation", "min": 4.9, "max": 5.1}, {"measure": "through_holes", "min": 1, "what": "opened through"},
        {"measure": "planar_share", "min": 0.99}, {"measure": "hard_edge_share", "max": 0.2}, {"measure": "fillet_tiers", "max": 0},
        {"measure": "symmetry_planes", "min": 3}, {"measure": "fill", "min": 0.99}, {"measure": "face_count", "min": 6, "max": 6},
        {"measure": "seam_lines", "max": 0}, {"measure": "bogus"}]}})");
    const fm::FitResult f = fm::styleFit(g, style, R.doc.absoluteTolerance());
    CHECK(f.error.empty() && f.total() == 10);
    auto row = [&](const char* m) -> const fm::CriterionResult* {
        for (const auto& r : f.rows)
            if (r.measure == m) return &r;
        static const fm::CriterionResult none;
        return &none;
    };
    CHECK(row("elongation")->pass && std::fabs(row("elongation")->value - 5) < 1e-6);
    CHECK(!row("through_holes")->pass && row("through_holes")->miss == "0, needs at least 1 (1 short)");
    CHECK(row("planar_share")->pass && row("fill")->pass && row("face_count")->pass && row("symmetry_planes")->pass && row("seam_lines")->pass);
    CHECK(!row("hard_edge_share")->pass && row("hard_edge_share")->value == 1 && row("hard_edge_share")->miss.find("(0.8 over)") != std::string::npos);
    CHECK(row("fillet_tiers")->pass && row("fillet_tiers")->value == 0);
    CHECK(!row("bogus")->pass && !row("bogus")->measured && row("bogus")->miss.find("no measure \"bogus\"") != std::string::npos);
    CHECK(f.passed == 7);
    CHECK(f.text().find("style_fit t: 7 of 10 pass") == 0 && f.text().find("FAIL through_holes 0 (at least 1) - opened through") != std::string::npos);
    if (f.passed != 7) std::printf("%s", f.text().c_str());
    // After the industrial language: tiered radii, few hard edges, one split line.
    Json ind;
    std::string why;
    CHECK(fs::forms().resolve("restrained-industrial", ind, why));
    Json ops;
    CHECK(fm::opsOf(ind, Json(), ops, why));
    fm::RunOptions o;
    // Card 75D: the step and run time limits are wall time: stretched by the machine's load.
    o.stepSeconds = testing::loadScaled(o.stepSeconds), o.totalSeconds = testing::loadScaled(o.totalSeconds);
    o.tol = R.doc.absoluteTolerance();
    const fm::MovesRun run = fm::runMoves(g, ops, ind, o);
    const fm::FitResult fi = fm::styleFit(*run.result, ind, o.tol);
    CHECK(fi.passed == fi.total() && fi.total() == 5);  // 61B added the panel criterion
    // The panel is pressed into the top (the face one looks at), not the bottom: the top is no longer one flat face at 24.
    {
        const fm::FitResult rf = fm::styleFit(*run.result, J(R"({"id": "p", "recognition": {"criteria": [{"measure": "recesses", "min": 1}]}})"), o.tol);
        const ON_Brep* b = brepOf(run.result.get());
        // 61F: the golden block first, so the top and the panel's depth are read off the result (the depth a tenth of its height).
        const ON_BoundingBox rb = dn::tightBoxIn({run.result.get()}, ON_xy_plane);  // the control points' box overshoots on the fillets
        const double topZ = rb.m_max.z, h = rb.m_max.z - rb.m_min.z;
        int flatAtTop = 0;
        for (int fi2 = 0; b && fi2 < b->m_F.Count(); ++fi2) {
            ON_Plane pl;
            if (b->m_F[fi2].IsPlanar(&pl, 1e-6) && std::fabs(pl.origin.z - topZ) < 1e-3 && std::fabs(std::fabs(pl.zaxis.z) - 1) < 1e-6) ++flatAtTop;
        }
        int floorFaces = 0;
        for (int fi2 = 0; b && fi2 < b->m_F.Count(); ++fi2) {
            ON_Plane pl;
            if (b->m_F[fi2].IsPlanar(&pl, 1e-6) && std::fabs(std::fabs(pl.zaxis.z) - 1) < 1e-6 && pl.origin.z < topZ - 0.05 * h && pl.origin.z > topZ - 0.15 * h) ++floorFaces;
        }
        CHECK(run.steps.back().summary.find("recessed panel") != std::string::npos && rf.passed == 1);  // 61B: cut as a layer on the top
        CHECK(flatAtTop == 1 && floorFaces == 1);  // the top a ring round the panel, the panel's floor a tenth of the height under it
    }
    if (fi.passed != fi.total()) std::printf("%s", fi.text().c_str());
    // The same through check: checks=["style_fit"] with a style (any kind; arch styles have no criteria yet).
    const dn::ObjectId res = R.doc.add(*run.result);
    dn::CheckRequest q;
    q.ids = {res};
    q.checks = {"style_fit"};
    q.style = "restrained-industrial";
    dn::Info a = dn::runChecks(R.doc, q);
    CHECK(a.get("pass") && a.get("pass")->flag && a.get("results") && a.get("results")->list.size() == 1);
    if (a.get("results") && !a.get("results")->list.empty()) {
        CHECK(a.get("results")->list[0].get("kind")->text == "form");
        CHECK(a.get("results")->list[0].get("summary")->text == "5 of 5 criteria of restrained-industrial pass");
    }
    q.style = "pierced-mass";
    a = dn::runChecks(R.doc, q);
    CHECK(a.get("pass") && !a.get("pass")->flag && a.get("failed") && a.get("failed")->list[0].text.find("through_holes 0, needs at least 1") != std::string::npos);
    q.style = "classical";
    a = dn::runChecks(R.doc, q);
    // Card 65A: architectural styles have criteria now, measured on a building's pieces (this solid is none).
    CHECK(a.get("results") && a.get("results")->list[0].get("kind")->text == "arch" &&
          a.get("results")->list[0].get("summary")->text.find("not a building") != std::string::npos);
    q.style = "no-such";
    CHECK(dn::runChecks(R.doc, q).get("error") != nullptr);
    CHECK(fm::criteriaText().find("through_holes (count)") != std::string::npos);
}

TEST(form61a_nodes)
{
    Run R;
    const dn::ObjectId box = makeShape(R, "box");
    dn::nodes::Graph g;
    const auto fsId = g.add("form.style");
    const auto apId = g.add("form.apply");
    CHECK(fsId && apId);
    const dn::nodes::NodeKind* kfs = g.kindOf(fsId);
    const dn::nodes::NodeKind* kap = g.kindOf(apId);
    CHECK(kfs && kap && kfs->category == "Form" && kap->mainThread);
    if (!kfs || !kap) return;
    // The Style inputs pick from the languages.
    bool listed = false;
    for (const auto& [id, label] : kfs->inputs[0].choices()) listed = listed || id == "pierced-mass";
    CHECK(listed);
    listed = false;
    for (const auto& [id, label] : kap->inputs[1].choices()) listed = listed || id == "restrained-industrial";
    CHECK(listed);
    g.setValue(fsId, "Style", {dn::nodes::Value::text("restrained-industrial")});
    g.setValue(fsId, "Mix", {dn::nodes::Value::text("pierced-mass 0.25")});
    dn::nodes::EvalContext ec;
    ec.model = &R.doc;
    {
        dn::nodes::Evaluator ev(g);
        ev.runAll(ec);
    }
    const auto* s = g.state(fsId);
    CHECK(s && s->error.empty());
    if (!s || !s->error.empty()) return;
    const std::string json = *s->outputs[0][0].asText();
    CHECK(json.find("\"_mixed\"") != std::string::npos);
    // 61B: the panel criterion added; 61D: a mix adds the lighter language's own moves (pierced-mass's hole) after the
    // heaviest's five.
    CHECK(s->outputs[3].size() >= 6 && s->outputs[4].size() == 5);
    if (!(s->outputs[3].size() >= 6)) std::printf("  mixed steps: %zu\n", s->outputs[3].size());
    // Apply: the language JSON from Form Style, steps 1-3 only.
    g.setValue(apId, "Shape", {dn::nodes::Value::geometry(R.doc.find(box)->geometry)});
    g.setValue(apId, "Style", {dn::nodes::Value::text(json)});
    g.setValue(apId, "Steps", {dn::nodes::Value::integer(3)});
    {
        dn::nodes::Evaluator ev(g);
        ev.runAll(ec);
    }
    const auto* a = g.state(apId);
    CHECK(a && a->error.empty());
    if (!a || !a->error.empty()) {
        if (a) std::printf("  form.apply: %s\n", a->error.c_str());
        return;
    }
    CHECK(a->outputs[0].size() == 1 && a->outputs[0][0].asGeometry());
    CHECK(a->outputs[1].size() == 3 && a->outputs[2].size() == 3);
    CHECK(a->outputs[2][0].asText()->find("1. proportion: done") == 0);  // 61F: the golden block first
    CHECK(a->outputs[4].size() == 1 && a->outputs[4][0].asText()->find("style_fit mix-") == 0);
    // Params change a step; a param naming no step is the node's error.
    g.setValue(apId, "Params", {dn::nodes::Value::text(R"({"plan corners": {"size": 0.1}})")});
    {
        dn::nodes::Evaluator ev(g);
        ev.runAll(ec);
    }
    a = g.state(apId);
    // 61F: the plan corners (among the first three steps: the golden block, the mixed-in hole, the corners) now take the
    // given size: a tenth of the golden block's height (120 / phi^2 = 45.8).
    CHECK(a && a->error.empty() && a->outputs[2].size() == 3);
    bool corners = false;
    for (const auto& v : a ? a->outputs[2] : std::vector<dn::nodes::Value>{})
        if (const std::string* t = v.asText()) corners = corners || (t->find(". fillet") != std::string::npos && t->find("R4.58") != std::string::npos);
    CHECK(corners);
    if (!corners && a)
        for (const auto& v : a->outputs[2]) std::printf("  step: %s\n", v.asText() ? v.asText()->c_str() : "-");
    g.setValue(apId, "Params", {dn::nodes::Value::text(R"({"handle": {"size": 0.1}})")});
    {
        dn::nodes::Evaluator ev(g);
        ev.runAll(ec);
    }
    a = g.state(apId);
    CHECK(a && a->error.find("no step \"handle\"") != std::string::npos);
}

TEST(form61a_command)
{
    Run R;
    R.line("FormStyle List");
    CHECK(R.lastSaid(2).find("pierced-mass: Pierced mass / 挖洞贯通的团块") != std::string::npos);
    R.line("FormStyle Describe=moves");
    CHECK(R.lastSaid(2).find("slice_stack") != std::string::npos);
    R.line("FormStyle Describe=pierced-mass");
    CHECK(R.lastSaid(2).find("recognition (判据):") != std::string::npos && R.lastSaid(2).find("FormStyle Style=pierced-mass") != std::string::npos);
    const dn::ObjectId box = makeShape(R, "box");
    R.doc.setSelection({box});
    R.line("FormStyle Style=restrained-industrial Steps=2");
    CHECK(R.lastSaid(2).find("FormStyle Restrained industrial: 2 of 2 steps done, 3 undo steps") != std::string::npos);
    const dn::ObjectId res = R.last();
    CHECK(res != box && R.doc.find(box)->hidden && !R.run.active());
    CHECK(R.doc.undoName().find("FormStyle 2/2: fillet") == 0);
    if (R.doc.undoName().find("FormStyle 2/2: fillet") != 0) std::printf("  undo: %s |%s\n", R.doc.undoName().c_str(), R.lastSaid(3).c_str());
    // Again on the result, all the steps and a changed one: made again in place.
    R.doc.setSelection({res});
    R.line("FormStyle Steps=All Params={\"panel\":{\"margin\":0.3}}");
    CHECK(R.lastSaid(2).find("(made again from its shape): 6 of 6 steps done") != std::string::npos);
    CHECK(R.last() == res);
    R.doc.setSelection({res});
    R.line("FormStyle Fit");
    CHECK(R.lastSaid(2).find("style_fit restrained-industrial: 5 of 5 pass") != std::string::npos);
    R.line("FormStyle Style=no-such");
    CHECK(R.lastSaid(6).find("no form language \"no-such\"") != std::string::npos);
    if (R.lastSaid(6).find("no form language") == std::string::npos) std::printf("  said:%s\n", R.lastSaid(6).c_str());
    if (R.run.active()) R.run.input(dn::Input::escape());
}

// Card 58E: FormStyle Mix on a box (the tutorial's mix): the corner fillet the kernel cannot make asked for its edges
// again and the report said "left waiting"; now it is cancelled, the step fails with what the command said, nothing is
// left waiting anywhere, and the report gives slow steps' times.
TEST(form58e_mix_leaves_nothing_waiting)
{
    Run R;
    R.line("Box 0,0,0 100,60,0 40");
    const dn::ObjectId box = R.last();
    R.doc.setSelection({box});
    const auto t0 = std::chrono::steady_clock::now();
    R.line("FormStyle Style=restrained-industrial Mix=scifi-panelling:0.4 Steps=5");
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::string all;
    for (const auto& s : R.said) all += s + "\n";
    CHECK(!R.run.active());
    CHECK(all.find("left waiting:") == std::string::npos);
    CHECK(all.find("of 5 steps done") != std::string::npos);
    if (all.find("left waiting:") != std::string::npos || all.find("of 5 steps done") == std::string::npos) std::printf("%s\n", all.c_str());
    std::printf("  58E: FormStyle Mix, 5 steps, %.1f s\n", secs);
}

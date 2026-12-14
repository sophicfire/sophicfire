// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// DrawCut follow-up 2 (docs/commands/model_tools.md, "Many copies"): a cutter with Array, Radial and Mirror (48 copies) on
// a box and an ellipsoid, with OCCT as the app has it: every copy taken in one Boolean, the result kept for a cutter that
// did not change, the cut worked out off the command's thread while a "UI loop" keeps going, Escape stops it, too many
// copies are refused. Built only with OCCT.
#include <atomic>
#include <chrono>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <memory>
#include <thread>

#include "core/CommandRunner.h"
#include "core/DirectEdit.h"
#include "core/Document.h"
#include "core/DrawCut.h"
#include "core/Measure.h"
#include "core/ToolsFiles.h"
#include "occt/OcctStretch.h"
#include "testing.h"

namespace {

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        player.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    void line(const std::string& text) { player.play(dn::commandFileLines(text), "test"); }
    dn::ObjectId last() const { return doc.objects().back().id; }
};

double volume(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    if (!o) return 0;
    if (auto* b = ON_Brep::Cast(o->geometry.get())) return std::abs(dn::brepVolume(*b).value);
    if (auto* e = ON_Extrusion::Cast(o->geometry.get())) {
        std::unique_ptr<ON_Brep> b(e->BrepForm());
        return b ? std::abs(dn::brepVolume(*b).value) : 0;
    }
    return 0;
}

double msSince(std::chrono::steady_clock::time_point t0)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

struct Case {
    const char* name;
    const char* make;
    const char* cut;
};
// Hexagons in a row of 4, turned round 6 times and mirrored: 48 copies, many of them overlapping near the middle.
const Case kCases[] = {
    {"box", "Box 0,0 100,100 40", "DrawCut Mode=Cut Shape=Polygon Sides=6 Radius=3 Face=top Center=20,50 Depth=5 Array=4,9,X Radial=6 Mirror=X"},
    {"ellipsoid", "Ellipsoid 0,0,0 40,0,0 0,28,0 22",
     "DrawCut Mode=Cut Shape=Polygon Sides=6 Radius=2 Center=8,4,21.5 Depth=4 Array=4,5,X Radial=6 Mirror=X"},
};

}  // namespace

// The timings: DrawCut on each, with every copy in one Boolean (OCCT, as the app does) and as before (united, then one by
// one); the same cutter changed a little (the live layer again) and changed back (kept).
TEST(occt_dcut_copies_timing)
{
    dn::occt::installDirectEdit();
    for (const Case& c : kCases)
        for (bool atOnce : {false, true}) {
            if (!atOnce && std::getenv("DCUT_SKIP_BEFORE")) continue;  // the slow old way left out (profiling)
            if (!atOnce) dn::setSolidsCutting(nullptr);
            else dn::occt::installDirectEdit();
            dn::clearCutMemo();
            Session s;
            s.line(c.make);
            const dn::ObjectId b = s.last();
            const double v0 = volume(s.doc, b);
            s.doc.setSelection({b});
            s.said.clear();
            const auto t0 = std::chrono::steady_clock::now();
            s.line(c.cut);
            const double cutMs = msSince(t0);
            const auto cs = dn::cuttersOf(s.doc, b);
            const double v1 = volume(s.doc, b);
            std::printf("  %s, %s: DrawCut %.0f ms, volume %.1f -> %.1f, %s\n", c.name, atOnce ? "all copies at once" : "as before", cutMs, v0, v1,
                        cs.empty() ? "failed" : "cut");
            if (atOnce) {
                CHECK(cs.size() == 1 && v1 < v0 - 1);
                CHECK(cutMs < 60000);  // machine-dependent: the times are printed
            }
            if (cs.empty()) {
                std::printf("%s", s.said.c_str());
                continue;
            }
            auto spec = dn::cutSpecOf(*s.doc.find(cs.back()));
            if (!spec) continue;
            CHECK(dn::cutCopyCount(*spec) == 48);
            const dn::CutSpec was = *spec;
            if (atOnce) {  // the steps, from the start again (nothing kept)
                s.doc.undo();
                dn::clearCutMemo();
                const dn::DrawCutResult r = dn::drawCut(s.doc, b, was);
                std::string steps;
                for (const auto& [what, ms] : r.steps) steps += " " + what + " " + std::to_string(int(ms));
                std::printf("  %s steps (ms):%s\n", c.name, steps.c_str());
                CHECK(r.ok);
                spec = dn::cutSpecOf(*s.doc.find(dn::cuttersOf(s.doc, b).back()));
                if (!spec) continue;
            }
            const auto cs2 = dn::cuttersOf(s.doc, b);
            spec->plane.origin = spec->plane.origin + spec->plane.xaxis * 0.5;
            std::string why;
            auto t1 = std::chrono::steady_clock::now();
            s.doc.beginUndo("EditCutters");
            CHECK(dn::rebuildCutter(s.doc, cs2.back(), *spec, &why));
            s.doc.endUndo();
            const double movedMs = msSince(t1);
            const int hits = dn::cutMemoHits();
            t1 = std::chrono::steady_clock::now();
            s.doc.beginUndo("EditCutters");
            CHECK(dn::rebuildCutter(s.doc, cs2.back(), was, &why));
            s.doc.endUndo();
            const double backMs = msSince(t1);
            std::printf("  %s, %s: the cutter moved 0.5: %.0f ms; moved back: %.0f ms (kept: %s)\n", c.name, atOnce ? "at once" : "before", movedMs, backMs,
                        dn::cutMemoHits() > hits ? "yes" : "no");
            if (atOnce) CHECK(dn::cutMemoHits() > hits && std::abs(volume(s.doc, b) - v1) < 1e-6 * v0);
        }
}

// More than kMaxCutCopies copies: refused with the count and what to do.
TEST(occt_dcut_copies_cap)
{
    dn::occt::installDirectEdit();
    Session s;
    s.line("Box 0,0 100,100 40");
    const dn::ObjectId b = s.last();
    s.doc.setSelection({b});
    s.said.clear();
    s.line("DrawCut Mode=Cut Shape=Circle Radius=1 Face=top Center=20,50 Depth=5 Array=10,3,X,4,3 Radial=4 Mirror=X");
    std::printf("  %s", s.said.c_str());
    CHECK(dn::cuttersOf(s.doc, b).empty());
    CHECK(s.said.find("320 copies") != std::string::npos && s.said.find("at most 128") != std::string::npos);
}

namespace {

// The window's loop, as the app runs it: a timer every 10 ms asking the command for its background work
// (CommandRunner::poll). How long the loop was held up at most, and how many times the timer fired, up to `limitMs`.
struct LoopRun {
    double longestMs = 0;
    int ticks = 0;
    bool finished = false;
};
LoopRun loopUntilDone(Session& s, double limitMs)
{
    LoopRun r;
    const auto t0 = std::chrono::steady_clock::now();
    while (msSince(t0) < limitMs) {
        const auto a = std::chrono::steady_clock::now();
        s.run.poll();
        r.longestMs = std::max(r.longestMs, msSince(a));
        ++r.ticks;
        if (!s.run.active()) {
            r.finished = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return r;
}

bool asksFirst(const Session& s) { return s.run.promptLine().find("may take about") != std::string::npos; }

}  // namespace

// The window's way: with a progress hook (as the app has) and no script running, the 48-copy cut works in the background
// while the loop keeps going, and is applied when ready; a long one is asked about first; Escape stops it at once.
TEST(occt_dcut_copies_background)
{
    dn::occt::installDirectEdit();
    for (const Case& c : kCases) {
        dn::clearCutMemo();
        Session s;
        s.run.setProgress([](const std::string&, double) { return true; });
        s.line(c.make);
        const dn::ObjectId b = s.last();
        const double v0 = volume(s.doc, b);
        s.doc.setSelection({b});
        const std::string cut = c.cut;
        const auto t0 = std::chrono::steady_clock::now();
        s.run.start("DrawCut", cut.substr(std::string("DrawCut ").size()));
        const bool asked = asksFirst(s);
        if (asked) s.run.input(dn::Input{});  // Enter: cut
        const double startMs = msSince(t0);
        CHECK(s.run.active() && s.run.promptLine().find("in the background") != std::string::npos);
        const LoopRun lr = loopUntilDone(s, 120000);
        std::printf("  %s: started in %.0f ms, done after %.0f ms; the loop ran %d times, held up at most %.0f ms (asked first: %s)\n", c.name, startMs,
                    msSince(t0), lr.ticks, lr.longestMs, asked ? "yes" : "no");
        CHECK(lr.finished);
        CHECK(startMs < 1000);
        CHECK(lr.ticks > 20);
        CHECK(dn::cuttersOf(s.doc, b).size() == 1 && volume(s.doc, b) < v0 - 1);
        CHECK(dn::cutMemoHits() > 0);  // the Booleans done in the background were used, not done again
    }
    // Escape while it cuts: stopped at once, nothing changed.
    dn::clearCutMemo();
    Session s;
    s.run.setProgress([](const std::string&, double) { return true; });
    s.line(kCases[1].make);
    const dn::ObjectId b = s.last();
    s.doc.setSelection({b});
    const std::string cut = kCases[1].cut;
    s.run.start("DrawCut", cut.substr(std::string("DrawCut ").size()));
    if (asksFirst(s)) s.run.input(dn::Input{});
    CHECK(s.run.active());
    const auto t0 = std::chrono::steady_clock::now();
    s.run.escapeKey();
    CHECK(msSince(t0) < 200);
    CHECK(!s.run.active());
    CHECK(dn::cuttersOf(s.doc, b).empty());
}

// The same ellipsoid as a SubD: a polygon cutter with copies is refused there (ToNURBS or ToMesh first); its plane cut
// and its panel gap are timed.
TEST(occt_dcut_subd_timing)
{
    dn::occt::installDirectEdit();
    const char* cuts[] = {"DrawCut Mode=Cut Shape=Plane Center=0,0,22 Points=-30,5;30,5 Tilt=20",
                          "DrawCut Mode=Gap Center=0,0,22 Points=-30,0.3;30,0.3 Gap=1"};
    for (const char* cut : cuts) {
        Session s;
        s.line("SubDEllipsoid 0,0,0 40,0,0 0,28,0 22");
        const dn::ObjectId e = s.last();
        CHECK(ON_SubD::Cast(s.doc.find(e)->geometry.get()) != nullptr);
        s.doc.setSelection({e});
        s.said.clear();
        const auto t0 = std::chrono::steady_clock::now();
        s.line(cut);
        std::printf("  SubD ellipsoid, %s: %.0f ms (%zu objects now): %s", cut + 8, msSince(t0), s.doc.objects().size(), s.said.c_str());
        CHECK(s.said.find("nothing was changed") == std::string::npos);
        if (testing::failed) std::printf("%s", s.said.c_str());
    }
}

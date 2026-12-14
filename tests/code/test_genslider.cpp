// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card GENSLIDER (docs/commands/code_generators.md §10): a code generator's parameter driven by a slider
// (core/GeneratorDrag.h), with the real script engine. A slider's value kept in range and on its steps; a drag of a quick
// generator runs as it moves, the ids kept, and leaves one undo step and one RunGenerator line; a slow one runs once when
// let go; a run that turns out slow switches the drag to on release; a count that changes takes the previews back
// cleanly; Escape leaves the model as it was; a script not trusted here is never run by a slider (nobody asked); and
// get_object's made_by lists each parameter's value, control and slider range for an AI client.
#include <QCoreApplication>

#include <cmath>
#include <cstdio>
#include <string>

#include "core/ActionLog.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/GeneratorDrag.h"
#include "core/Generators.h"
#include "core/History.h"
#include "core/ObjectDesign.h"
#include "core/ObjectInfo.h"
#include "core/ToolsFiles.h"
#include "../testing.h"

namespace {

namespace gen = dn::gen;

// A row of n boxes w wide; `wait` milliseconds of busy work first (a slow generator on demand).
const char* const kBoxes = R"JS(// @generator Boxes
// @param w number 100 min=10 max=500 step=5 each box's width
// @param n integer 2 min=1 max=6 how many
// @param wait number 0 min=0 max=2000 milliseconds of work first
const t0 = Date.now();
while (Date.now() - t0 < params.wait) {}
for (let i = 0; i < params.n; i++) dn.box([i * (params.w + 20), 0, 0], [i * (params.w + 20) + params.w, 40, 30]);
)JS";

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    dn::ActionRecorder rec{doc};
    std::string said;
    int lines = 0;  // RunGenerator lines played
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        player.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
        run.setActionTap({[this](const std::string& n, const std::string& a, const std::vector<std::pair<std::string, std::string>>& h) {
                              rec.commandStarted(n, a, h);
                          },
                          [this](const dn::Input& in, const dn::Prompt& p) { rec.commandInput(in, p); },
                          [this](const std::string& n, bool f) { rec.commandEnded(n, f); }});
    }
    bool line(const std::string& text)
    {
        said.clear();
        if (text.rfind("RunGenerator", 0) == 0) ++lines;
        player.play(dn::commandFileLines(text), "test");
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
    int actionLinesWith(const std::string& part, const std::string& also = {}) const
    {
        int n = 0;
        for (const auto& l : rec.lines()) {
            const std::string m = l.macroLine();
            n += m.find(part) != std::string::npos && (also.empty() || m.find(also) != std::string::npos);
        }
        return n;
    }
    double width(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        if (!o || !o->geometry) return -1;
        const ON_BoundingBox b = o->geometry->BoundingBox();
        return b.Max().x - b.Min().x;
    }
    gen::Drag drag()
    {
        gen::Drag d(doc, [this](const std::string& l) { return line(l); });
        d.setActions(&rec);
        return d;
    }
};

void installTrust(bool knownYes, int* asked = nullptr)
{
    gen::forgetTrust();
    gen::Trust t;
    t.known = [knownYes](const std::string&) { return knownYes; };
    t.ask = [asked](const gen::Generator&, const std::string&) {
        if (asked) ++*asked;
        return false;
    };
    gen::setTrust(t);
}

dn::ObjectId saveAndRun(Session& s, const std::string& extra = {})
{
    gen::Generator g;
    g.name = "Boxes";
    g.code = kBoxes;
    std::string why;
    g.params = gen::paramsFromComments(g.code, &why);
    CHECK(why.empty());
    CHECK(gen::saveGenerator(s.doc, g, &why));
    CHECK(s.line("RunGenerator Name=Boxes" + extra));
    return s.doc.objects().empty() ? 0 : s.doc.objects().front().id;
}

}  // namespace

TEST(genslider_scale_and_snap)
{
    gen::Param len;
    len.name = "length";
    len.type = "number";
    len.min = 3000, len.max = 6000, len.step = 10;
    CHECK(gen::snapValue(len, 4503.7) == 4500);
    CHECK(gen::snapValue(len, 4506) == 4510);
    CHECK(gen::snapValue(len, 7000) == 6000);
    CHECK(gen::snapValue(len, 100) == 3000);
    const gen::SliderScale sl = gen::sliderScale(len, 4500);
    CHECK(sl.min == 3000 && sl.max == 6000 && sl.step == 10 && sl.boundedBelow && sl.boundedAbove && !sl.integer);
    gen::Param n;
    n.name = "n";
    n.type = "integer";
    n.min = 1, n.max = 20;
    CHECK(gen::snapValue(n, 3.6) == 4 && gen::snapValue(n, 3.4) == 3 && gen::snapValue(n, 25) == 20 && gen::snapValue(n, -2) == 1);
    const gen::SliderScale si = gen::sliderScale(n, 3);
    CHECK(si.integer && si.step == 1 && si.min == 1 && si.max == 20);
    // Steps counted from the min: min 2, step 5 gives 2, 7, 12 ...
    gen::Param off = n;
    off.min = 2, off.step = 5;
    CHECK(gen::snapValue(off, 8) == 7 && gen::snapValue(off, 10) == 12);
    // No range: around the value (a positive one from 0), the box goes past.
    gen::Param free;
    free.name = "gap";
    free.type = "number";
    const gen::SliderScale sf = gen::sliderScale(free, 30);
    CHECK(sf.min == 0 && sf.max == 60 && !sf.boundedBelow && !sf.boundedAbove && std::abs(sf.step - 0.06) < 1e-12);
    CHECK(gen::snapValue(free, 1234.5) == 1234.5);
    const gen::SliderScale sneg = gen::sliderScale(free, -5);
    CHECK(sneg.min == -10 && sneg.max == 0);
    // A step of 0.1: no floating dust.
    gen::Param tenth = free;
    tenth.step = 0.1;
    CHECK(gen::snapValue(tenth, 0.30000000004) == 0.3 && gen::snapValue(tenth, 0.26) == 0.3);
    gen::Param b;
    b.type = "boolean";
    gen::Param pt;
    pt.type = "point";
    gen::Param li;
    li.type = "list";
    gen::Param ob;
    ob.type = "object";
    CHECK(gen::controlOf(len) == "slider" && gen::controlOf(n) == "slider" && gen::controlOf(b) == "switch" && gen::controlOf(pt) == "point" &&
          gen::controlOf(li) == "field" && gen::controlOf(ob) == "field");
}

// A quick generator dragged: each value runs as it comes, the ids kept, only one preview in the model at a time; let go:
// one undo step, one RunGenerator line with the value let go at; one undo takes the whole drag back.
TEST(genslider_live_drag_one_step)
{
    installTrust(false);
    Session s;
    const dn::ObjectId id = saveAndRun(s);
    CHECK(id && s.doc.objects().size() == 2 && s.width(id) == 100);
    CHECK(gen::lastRunSeconds("Boxes") >= 0 && gen::lastRunSeconds("boxes", "r1") >= 0);
    const size_t steps = s.doc.undoCount();
    const int lines = s.actionLinesWith("RunGenerator");
    gen::Drag d = s.drag();
    std::string why;
    CHECK(d.begin(id, "w", &why));
    CHECK(d.live());  // a box row runs in well under 0.2 s
    CHECK(d.move(151) == 150);  // on its steps of 5
    CHECK(d.pending());
    CHECK(d.pump());
    CHECK(!d.pending() && !d.pump());  // nothing new: no run
    CHECK(s.width(id) == 150 && s.doc.objects().size() == 2);
    CHECK(s.doc.undoCount() == steps + 1);
    CHECK(d.move(203) == 205);
    CHECK(d.move(248) == 250);  // two moves before the run: only the newest runs
    const int before = s.lines;
    CHECK(d.pump());
    CHECK(s.lines == before + 1);
    CHECK(s.width(id) == 250);
    CHECK(s.doc.undoCount() == steps + 1);                              // the earlier preview taken back first
    CHECK(s.actionLinesWith("RunGenerator") == lines + 1);              // and its line
    CHECK(d.move(9999) == 500);                                         // its max
    CHECK(d.pump() && s.width(id) == 500);
    const gen::Drag::Result r = d.end();
    CHECK(r.ran && r.ok && r.value == 500 && r.previews == 3);
    CHECK(!d.active());
    CHECK(s.doc.undoCount() == steps + 1);
    CHECK(s.actionLinesWith("RunGenerator") == lines + 1);
    CHECK(s.actionLinesWith("RunGenerator Id=" + std::to_string(id) + " w=500") == 1);
    CHECK(s.doc.find(id) && s.width(id) == 500);  // the id kept
    const gen::Store st = gen::readStore(s.doc);
    CHECK(st.runs.size() == 1 && st.runs[0].values.num("w") == 500);
    s.doc.undo();
    CHECK(s.width(id) == 100 && gen::readStore(s.doc).runs[0].values.num("w") == 100);
}

// A slow generator (or the threshold at 0): the value only shows while dragging; let go: one run, one step, one line.
TEST(genslider_slow_drag_runs_on_release)
{
    installTrust(false);
    Session s;
    const dn::ObjectId id = saveAndRun(s);
    const size_t steps = s.doc.undoCount();
    gen::Drag d = s.drag();
    d.setLiveBelow(0);  // every run counts as slow
    std::string why;
    CHECK(d.begin(id, "w", &why));
    CHECK(!d.live());
    const int before = s.lines;
    d.move(130);
    CHECK(!d.pending() && !d.pump());
    d.move(170);
    d.move(180);
    CHECK(!d.pump());
    CHECK(s.lines == before && s.width(id) == 100 && s.doc.undoCount() == steps);  // nothing ran while dragging
    const gen::Drag::Result r = d.end();
    CHECK(r.ran && r.ok && r.value == 180 && r.previews == 0);
    CHECK(s.lines == before + 1 && s.width(id) == 180 && s.doc.undoCount() == steps + 1);
    CHECK(s.actionLinesWith("RunGenerator Id=" + std::to_string(id) + " w=180") == 1);
    // Let go where it started: nothing runs, nothing kept.
    CHECK(d.begin(id, "w", &why));
    d.move(300);
    const gen::Drag::Result back = (d.move(180), d.end());
    CHECK(!back.ran && back.ok && s.doc.undoCount() == steps + 1 && s.lines == before + 1);
}

// The first run of a drag takes longer than 0.2 s: the rest of the drag runs when let go.
TEST(genslider_slow_run_switches_to_release)
{
    installTrust(false);
    Session s;
    const dn::ObjectId id = saveAndRun(s);
    const size_t steps = s.doc.undoCount();
    gen::Drag d = s.drag();
    std::string why;
    CHECK(d.begin(id, "wait", &why));
    CHECK(d.live());
    d.move(260);  // 260 ms a run from now on
    CHECK(d.pump());
    CHECK(!d.live() && d.lastSeconds() >= 0.2);
    const int before = s.lines;
    d.move(300);
    CHECK(!d.pump() && s.lines == before);
    const gen::Drag::Result r = d.end();
    CHECK(r.ran && r.ok && r.value == 300 && s.lines == before + 1);
    CHECK(s.doc.undoCount() == steps + 1);
    CHECK(gen::readStore(s.doc).runs[0].values.num("wait") == 300);
    CHECK(gen::lastRunSeconds("Boxes", "r1") >= 0.2);
    CHECK(s.actionLinesWith("RunGenerator Id=" + std::to_string(id), " wait=300") == 1);
    // A new drag of the same run starts on release (its last run was slow).
    gen::Drag d2 = s.drag();
    CHECK(d2.begin(id, "w", &why) && !d2.live());
    d2.cancel();
}

// A count that changes while dragging: new ids in the preview, the original back before each next run; one step; undo
// gives the original objects with their ids.
TEST(genslider_count_changes_while_dragging)
{
    installTrust(false);
    Session s;
    const dn::ObjectId id = saveAndRun(s);
    const dn::ObjectId second = s.doc.objects().back().id;
    const size_t steps = s.doc.undoCount();
    gen::Drag d = s.drag();
    std::string why;
    CHECK(d.begin(id, "n", &why));
    CHECK(d.move(3.6) == 4);  // an integer: whole numbers
    CHECK(d.pump());
    CHECK(s.doc.objects().size() == 4 && !s.doc.find(id));
    CHECK(d.move(3) == 3);
    CHECK(d.pump());
    CHECK(s.doc.objects().size() == 3 && s.doc.undoCount() == steps + 1);
    const gen::Drag::Result r = d.end();
    CHECK(r.ran && r.value == 3);
    CHECK(s.actionLinesWith("RunGenerator Id=", " n=3") == 1 && s.actionLinesWith("n=4") == 0);
    s.doc.undo();
    CHECK(s.doc.objects().size() == 2 && s.doc.find(id) && s.doc.find(second));
}

// Escape: the preview taken back, the model, the undo history and the actions page as before the drag.
TEST(genslider_cancel_leaves_model)
{
    installTrust(false);
    Session s;
    const dn::ObjectId id = saveAndRun(s);
    const size_t steps = s.doc.undoCount();
    const size_t actions = s.rec.lines().size();
    gen::Drag d = s.drag();
    std::string why;
    CHECK(d.begin(id, "w", &why));
    d.move(400);
    CHECK(d.pump() && s.width(id) == 400);
    d.cancel();
    CHECK(!d.active() && s.width(id) == 100 && s.doc.undoCount() == steps && s.rec.lines().size() == actions);
    CHECK(!s.doc.canRedo());  // nothing left to redo either
    // Not a number: no slider. Not a generator's object: said.
    CHECK(!d.begin(id, "nope", &why) && why.find("no parameter nope") != std::string::npos);
    CHECK(s.line("Point 0,0,500"));
    CHECK(!d.begin(s.doc.objects().back().id, "w", &why) && why.find("not made by a code generator") != std::string::npos);
}

// A script not trusted here (a model from elsewhere): a drag never starts, nothing runs and nobody is asked from the
// slider; valueLine says so too. RunGenerator Id= (the panel's Run once...) is what asks.
TEST(genslider_untrusted_never_runs)
{
    installTrust(false);
    Session s;
    const dn::ObjectId id = saveAndRun(s);
    int asked = 0;
    installTrust(false, &asked);  // as if the model came from elsewhere: its hash not known here
    const gen::Store st = gen::readStore(s.doc);
    CHECK(!st.generators.empty() && !gen::trusted(st.generators[0]));
    const size_t steps = s.doc.undoCount();
    const int before = s.lines;
    gen::Drag d = s.drag();
    std::string why;
    CHECK(!d.begin(id, "w", &why));
    CHECK(why.find("never runs a script this Sophicfire does not trust") != std::string::npos && why.find("not saved in this Sophicfire") != std::string::npos);
    CHECK(!d.active() && !d.pump());
    d.move(300);
    const gen::Drag::Result r = d.end();
    CHECK(!r.ran);
    bool untrusted = false;
    CHECK(gen::valueLine(s.doc, id, "w", "300", &why, &untrusted).empty() && untrusted);
    CHECK(s.lines == before && asked == 0 && s.doc.undoCount() == steps && s.width(id) == 100);
    // The ask, through the line: no means not run.
    CHECK(!s.line("RunGenerator Id=" + std::to_string(id) + " w=300"));
    CHECK(asked == 1 && s.width(id) == 100);
    // Trusted again: the line is made (typed values read as their type, kept in range).
    installTrust(true);
    CHECK(gen::valueLine(s.doc, id, "w", "1000", &why) == "RunGenerator Id=" + std::to_string(id) + " w=500");
    CHECK(gen::valueLine(s.doc, id, "n", "2.6", &why) == "RunGenerator Id=" + std::to_string(id) + " n=3");
    CHECK(gen::valueLine(s.doc, id, "w", "wide", &why).empty() && why.find("not a number") != std::string::npos);
}

// get_object's made_by.generator: each parameter's value now, its control, a slider's range; the last run's time and how
// the slider panel runs it.
TEST(genslider_made_by_for_ai)
{
    installTrust(false);
    Session s;
    const dn::ObjectId id = saveAndRun(s, " w=120");
    const dn::Object* o = s.doc.find(id);
    CHECK(o);
    if (!o) return;
    const std::string mb = dn::madeByInfo(s.doc, *o).json();
    std::printf("    %s\n", mb.substr(0, 900).c_str());
    CHECK(mb.find("\"control\":\"slider\"") != std::string::npos);
    CHECK(mb.find("\"value\":120") != std::string::npos && mb.find("\"value\":2") != std::string::npos);
    CHECK(mb.find("\"slider\":{\"min\":10,\"max\":500,\"step\":5}") != std::string::npos);
    CHECK(mb.find("\"slider\":{\"min\":1,\"max\":6,\"step\":1}") != std::string::npos);
    CHECK(mb.find("\"last_run_seconds\"") != std::string::npos);
    CHECK(mb.find("\"slider_runs\":\"while dragging") != std::string::npos);
    CHECK(mb.find("set_history_value") != std::string::npos);
}

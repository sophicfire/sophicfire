// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card GENSLIDER (docs/commands/code_generators.md §10): the Generator Sliders widget (GeneratorSliders.h), as the panel
// and as the Properties panel's generator rows, with a stand-in script engine (C++ makes the lines a script would). A
// slider and a number box for numbers and integers (range and steps from the parameter), a switch, point boxes and
// lines; a drag runs as it moves and leaves one undo step and one action line with the ids kept; with slow runs it runs
// once on release; a switch, a typed value; a script not trusted here: controls off, said why, never run by a slider,
// Run once... asks. Called from the panel tests' main (tests/test_layers_panel.cpp); DNURBS_PANEL_GENSLIDER=1 runs it
// alone, DNURBS_GENSLIDER_SHOT=<folder> saves pictures of the panel before and after a drag.
#include <QAbstractButton>
#include <QApplication>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSlider>
#include <QVBoxLayout>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "GeneratorSliders.h"
#include "PropertiesPanel.h"
#include "core/ActionLog.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Generators.h"
#include "core/ToolsFiles.h"

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_genslider_panel.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

namespace gen = dn::gen;

int g_scriptRuns = 0;

// The stand-in engine: n lines of length w along x from `at`, one more point when `marked`, their name the label.
gen::ScriptOut fakeScript(dn::Document& scratch, const gen::Generator&, const dn::json::Value& v, const gen::Guard&, const std::vector<dn::ObjectId>&)
{
    ++g_scriptRuns;
    gen::ScriptOut out;
    const double w = v.num("w");
    const int n = int(v.num("n"));
    ON_3dPoint at(0, 0, 0);
    if (const dn::json::Value* p = v.get("at"); p && p->isArray() && p->items.size() == 3) at = ON_3dPoint(p->items[0].n, p->items[1].n, p->items[2].n);
    for (int i = 0; i < n; ++i) {
        const ON_3dPoint a = at + ON_3dVector(0, 30.0 * i, 0);
        scratch.add(ON_LineCurve(ON_Line(a, a + ON_3dVector(w, 0, 0))));
    }
    if (const dn::json::Value* m = v.get("marked"); m && m->isBool() && m->b) scratch.add(ON_Point(at + ON_3dVector(0, 0, 50)));
    out.ok = true;
    return out;
}

const char* const kCode = R"JS(// @generator Lines
// @param w number 100 min=10 max=500 step=5 each line's length
// @param n integer 2 min=1 max=6 how many
// @param marked boolean false a point above
// @param at point 0,0,0 where
// @param label text first a name
// @param stations list 0;800;1600 kept as typed
)JS";

struct Rig {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    dn::ActionRecorder rec{doc};
    int lines = 0;
    Rig()
    {
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
        run.setActionTap({[this](const std::string& n, const std::string& a, const std::vector<std::pair<std::string, std::string>>& h) {
                              rec.commandStarted(n, a, h);
                          },
                          [this](const dn::Input& in, const dn::Prompt& p) { rec.commandInput(in, p); },
                          [this](const std::string& n, bool f) { rec.commandEnded(n, f); }});
    }
    bool line(const QString& text)
    {
        ++lines;
        player.play(dn::commandFileLines(text.toStdString()), "test");
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
    GeneratorSliders::Hooks hooks()
    {
        GeneratorSliders::Hooks h;
        h.run = [this](const QString& l) { return line(l); };
        h.actions = [this] { return &rec; };
        return h;
    }
    int actionLinesWith(const std::string& part) const
    {
        int n = 0;
        for (const auto& l : rec.lines()) n += l.macroLine().find(part) != std::string::npos;
        return n;
    }
    double length(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o && o->geometry ? o->geometry->BoundingBox().Diagonal().Length() : -1;
    }
};

void trustAll(bool known, int* asked = nullptr, bool answer = false)
{
    gen::forgetTrust();
    gen::Trust t;
    t.known = [known](const std::string&) { return known; };
    t.remember = [](const std::string&) {};
    t.ask = [asked, answer](const gen::Generator&, const std::string&) {
        if (asked) ++*asked;
        return answer;
    };
    gen::setTrust(t);
}

void shot(QWidget* w, const char* name)
{
    const char* dir = std::getenv("DNURBS_GENSLIDER_SHOT");
    if (!dir || !*dir) return;
    w->grab().save(QString::fromUtf8(dir) + QLatin1Char('/') + QLatin1String(name));
}

}  // namespace

void genSliderPanelChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    gen::setScriptRunner(fakeScript);
    trustAll(false);
    Rig rig;
    gen::Generator g;
    g.name = "Lines";
    g.code = kCode;
    std::string why;
    g.params = gen::paramsFromComments(g.code, &why);
    CHECK(why.empty() && g.params.size() == 6);
    CHECK(gen::saveGenerator(rig.doc, g, &why));
    CHECK(rig.line(QStringLiteral("RunGenerator Name=Lines")));
    CHECK(rig.doc.objects().size() == 2);
    const dn::ObjectId id = rig.doc.objects().front().id;

    QWidget host;
    auto* lay = new QVBoxLayout(&host);
    auto* panel = new GeneratorSliders(rig.doc, rig.hooks(), &host);
    lay->addWidget(panel);
    host.resize(320, 420);
    host.show();
    // ---- the controls by type
    CHECK(!panel->hasRun());
    rig.doc.setSelection({id});
    panel->followSelection();
    CHECK(panel->hasRun() && panel->generatorName() == u"Lines" && panel->runId() == u"r1" && panel->objectId() == id);
    CHECK(panel->titleText().contains(QStringLiteral("Lines")));
    QSlider* sw = panel->slider(QStringLiteral("w"));
    QDoubleSpinBox* bw = panel->numberBox(QStringLiteral("w"));
    CHECK(sw && bw);
    if (!sw || !bw) return;
    CHECK(sw->minimum() == 0 && sw->maximum() == 98);  // (500 - 10) / 5 positions
    CHECK(bw->minimum() == 10 && bw->maximum() == 500 && bw->singleStep() == 5 && bw->decimals() == 0 && bw->value() == 100);
    CHECK(sw->value() == 18);  // (100 - 10) / 5
    QDoubleSpinBox* bn = panel->numberBox(QStringLiteral("n"));
    CHECK(bn && bn->decimals() == 0 && panel->slider(QStringLiteral("n")) && panel->slider(QStringLiteral("n"))->maximum() == 5);
    CHECK(dynamic_cast<GenSwitch*>(panel->control(QStringLiteral("marked"))) != nullptr);
    CHECK(panel->control(QStringLiteral("at")) && panel->control(QStringLiteral("at"))->objectName() == u"genPoint.at.x");
    auto* label = qobject_cast<QLineEdit*>(panel->control(QStringLiteral("label")));
    auto* stations = qobject_cast<QLineEdit*>(panel->control(QStringLiteral("stations")));
    CHECK(label && label->text() == u"first" && stations && stations->text() == u"0;800;1600");
    CHECK(panel->control(QStringLiteral("w"))->isEnabled() && panel->trustedHere() && !panel->allowButton()->isVisibleTo(&host));
    shot(&host, "genslider_panel_before.png");

    // ---- a live drag: runs as it moves, one step and one line in the end, the ids kept
    const size_t steps = rig.doc.undoCount();
    const int linesBefore = rig.actionLinesWith("RunGenerator Id=");
    CHECK(panel->live());
    CHECK(panel->beginDrag(QStringLiteral("w")));
    CHECK(panel->dragTo(QStringLiteral("w"), 203) == 205);
    CHECK(bw->value() == 205);
    panel->pumpNow();
    CHECK(std::abs(rig.length(id) - 205) < 1e-9);
    panel->dragTo(QStringLiteral("w"), 311);
    panel->dragTo(QStringLiteral("w"), 352);  // two moves, then the run: the newest wins
    const int runsBefore = g_scriptRuns;
    panel->pumpNow();
    CHECK(g_scriptRuns == runsBefore + 1);
    CHECK(std::abs(rig.length(id) - 350) < 1e-9 && rig.doc.undoCount() == steps + 1);
    const gen::Drag::Result r = panel->endDrag();
    CHECK(r.ran && r.ok && r.value == 350 && r.previews == 2);
    CHECK(rig.doc.undoCount() == steps + 1);
    CHECK(rig.actionLinesWith("RunGenerator Id=") == linesBefore + 1 && rig.actionLinesWith("RunGenerator Id=" + std::to_string(id) + " w=350") == 1);
    CHECK(rig.doc.find(id) && bw->value() == 350 && sw->value() == 68);
    CHECK(panel->statusText().contains(QStringLiteral("one undo step")));
    shot(&host, "genslider_panel_after.png");
    // The real slider's signals do the same (pressed, moved, released).
    sw->setSliderDown(true);
    emit sw->sliderPressed();
    CHECK(panel->dragging());
    sw->setValue(78);  // 400
    QApplication::processEvents();  // the zero timer: the run
    CHECK(std::abs(rig.length(id) - 400) < 1e-9);
    sw->setSliderDown(false);
    emit sw->sliderReleased();
    CHECK(!panel->dragging() && rig.doc.undoCount() == steps + 2 && rig.actionLinesWith(" w=400") == 1);

    // ---- slow runs: shown while dragging, run once on release
    panel->setLiveBelow(0);
    CHECK(!panel->live());
    const int slowRuns = g_scriptRuns;
    CHECK(panel->beginDrag(QStringLiteral("w")));
    panel->dragTo(QStringLiteral("w"), 120);
    panel->dragTo(QStringLiteral("w"), 150);
    QApplication::processEvents();
    panel->pumpNow();
    CHECK(g_scriptRuns == slowRuns && std::abs(rig.length(id) - 400) < 1e-9 && bw->value() == 150);
    CHECK(panel->statusText().contains(QStringLiteral("when you let go")));
    const gen::Drag::Result rs = panel->endDrag();
    CHECK(rs.ran && rs.previews == 0 && g_scriptRuns == slowRuns + 1 && std::abs(rig.length(id) - 150) < 1e-9);
    CHECK(rig.doc.undoCount() == steps + 3);
    panel->setLiveBelow(gen::kLiveBelowSeconds);

    // ---- the other controls: one run each
    auto* marked = dynamic_cast<GenSwitch*>(panel->control(QStringLiteral("marked")));
    marked->click();
    CHECK(rig.doc.objects().size() == 3 && rig.doc.undoCount() == steps + 4 && rig.actionLinesWith("marked=Yes") == 1);
    CHECK(dynamic_cast<GenSwitch*>(panel->control(QStringLiteral("marked")))->isChecked());
    CHECK(panel->commitValue(QStringLiteral("n"), QStringLiteral("3.6")));  // an integer: rounded
    CHECK(gen::readStore(rig.doc).runs[0].values.num("n") == 4 && rig.doc.objects().size() == 5);
    CHECK(panel->numberBox(QStringLiteral("n"))->value() == 4);
    auto* ax = panel->findChild<QDoubleSpinBox*>(QStringLiteral("genPoint.at.x"));
    CHECK(ax);
    if (ax) {
        ax->setValue(25);
        emit ax->editingFinished();
        const gen::Store st = gen::readStore(rig.doc);
        const dn::json::Value* at = st.runs[0].values.get("at");
        CHECK(at && at->isArray() && at->items.size() == 3 && at->items[0].n == 25);
    }
    label = qobject_cast<QLineEdit*>(panel->control(QStringLiteral("label")));
    label->setText(QStringLiteral("two words"));
    emit label->returnPressed();
    const gen::Store st = gen::readStore(rig.doc);
    const dn::json::Value* lv = st.runs[0].values.get("label");
    CHECK(lv && lv->isString() && lv->s == "two words");
    CHECK(rig.actionLinesWith("label=\"two words\"") == 1);
    // A value that does not read: said, nothing run.
    const int beforeBad = g_scriptRuns;
    CHECK(!panel->commitValue(QStringLiteral("w"), QStringLiteral("wide")));
    CHECK(g_scriptRuns == beforeBad && panel->statusText().contains(QStringLiteral("not a number")));

    // ---- the Properties panel: the same controls for the selected object
    const dn::ObjectId now = panel->objectId();  // the counts changed above: new ids
    CHECK(now && rig.doc.find(now));
    {
        PropertiesPanel props(rig.doc, [](const QString&) {});
        props.setGeneratorHooks(rig.hooks());
        rig.doc.setSelection({now});
        props.refresh();
        CHECK(props.generatorBox() && !props.generatorBox()->isHidden());
        GeneratorSliders* ps = props.generatorSliders();
        CHECK(ps && ps->hasRun() && ps->slider(QStringLiteral("w")) && ps->numberBox(QStringLiteral("w"))->value() == 150);
        CHECK(props.setGeneratorValue(QStringLiteral("w"), QStringLiteral("175")));
        CHECK(std::abs(rig.length(now) - 175) < 1e-9);
    }

    // ---- a script not trusted here: controls off, why said, a slider never runs it; Run once... asks
    int asked = 0;
    trustAll(false, &asked, false);
    panel->refresh();
    CHECK(!panel->trustedHere() && panel->allowButton()->isVisibleTo(&host));
    CHECK(!panel->control(QStringLiteral("w"))->isEnabled());
    const int untrustedRuns = g_scriptRuns;
    const size_t untrustedSteps = rig.doc.undoCount();
    CHECK(!panel->beginDrag(QStringLiteral("w")));
    panel->dragTo(QStringLiteral("w"), 300);
    panel->pumpNow();
    CHECK(!panel->commitValue(QStringLiteral("w"), QStringLiteral("300")));
    CHECK(panel->statusText().contains(QStringLiteral("does not trust")));
    CHECK(g_scriptRuns == untrustedRuns && asked == 0 && rig.doc.undoCount() == untrustedSteps);
    shot(&host, "genslider_panel_untrusted.png");
    panel->allowButton()->click();  // the ask: no
    CHECK(asked == 1 && g_scriptRuns == untrustedRuns && !panel->trustedHere());
    trustAll(false, &asked, true);
    panel->allowButton()->click();  // the ask: yes, kept for this code
    CHECK(asked == 2 && g_scriptRuns == untrustedRuns + 1 && panel->trustedHere() && panel->control(QStringLiteral("w"))->isEnabled());

    // ---- nothing selected: the run shown stays; another object selected: nothing to show
    rig.doc.setSelection({});
    panel->followSelection();
    CHECK(panel->hasRun());
    CHECK(rig.line(QStringLiteral("Point 0,0,900")));
    rig.doc.setSelection({rig.doc.objects().back().id});
    panel->followSelection();
    CHECK(!panel->hasRun());
    gen::setScriptRunner({});
    trustAll(false);
    std::printf("  genslider panel: %d checks so far, %d failed\n", checks, failed);
}

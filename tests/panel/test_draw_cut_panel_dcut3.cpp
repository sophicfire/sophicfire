// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card DCUT-3 (docs/commands/draw_cut.md, "DCUT-3"): the DrawCut panel (src/CommandOptionsPanel.h) kept in step with the
// command line both ways, the next cut's defaults, a selected cutter changed from it. Called from the panel tests' main
// (tests/test_layers_panel.cpp).
#include <QApplication>
#include <QLineEdit>
#include <chrono>
#include <cmath>
#include <cstdio>

#include "CommandOptionsPanel.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/DrawCut.h"
#include "core/Measure.h"

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_draw_cut_panel_dcut3.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

std::string optionValue(const dn::Prompt& p, const char* name)
{
    for (const dn::OptionState& o : p.options)
        if (o.name == name) return o.value;
    return "<none>";
}

double volumeOf(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    if (!o) return -1;
    std::unique_ptr<ON_Brep> b;
    if (auto* br = ON_Brep::Cast(o->geometry.get())) b = std::make_unique<ON_Brep>(*br);
    else if (auto* e = ON_Extrusion::Cast(o->geometry.get())) b.reset(e->BrepForm());
    return b ? std::abs(dn::brepVolume(*b).value) : -1;
}
}  // namespace

void drawCutPanelChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    dn::resetDrawCutDefaults();
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    for (const char* t : {"Box", "0,0,0", "100,60,0", "30"}) run.typed(t);
    const dn::ObjectId box = doc.objects().back().id;

    // The window's side, as MainWindowDrawCutPanel.cpp does it: typed while DrawCut runs, else the next cut's defaults
    // (or EditCutters on selected cutters).
    CommandOptionsPanel* panelPtr = nullptr;
    std::vector<dn::ObjectId> editing;
    auto refresh = [&] {
        if (run.active()) panelPtr->showOptions(run.prompt().options, QString::fromStdString(run.prompt().text), {QStringLiteral("Apply"), QStringLiteral("Cancel")});
        else if (!editing.empty()) panelPtr->showOptions(dn::drawCutPanelOptions(doc, editing.front()), QStringLiteral("cutter"), {});
        else panelPtr->showOptions(dn::drawCutPanelOptions(doc, 0), QStringLiteral("defaults"), {QStringLiteral("Apply")});
    };
    CommandOptionsPanel::Hooks h;
    h.set = [&](const QString& option, const QString& value) {
        const std::string word = (value.isEmpty() ? option : option + u'=' + value).toStdString();
        if (run.active()) run.typed(word);
        else if (!editing.empty()) {
            doc.setSelection(editing);
            run.start("EditCutters", word);
        } else
            dn::setDrawCutDefault(doc, option.toStdString(), value.toStdString());
        refresh();
    };
    h.action = [&](const QString& a) {
        if (a == u"Apply") {
            if (run.active()) run.input(dn::Input::enter());
            else run.start("DrawCut", "");
        }
        if (a == u"Cancel" && run.active()) run.input(dn::Input::escape());
        refresh();
    };
    const auto t0 = std::chrono::steady_clock::now();
    const QJsonObject layout = CommandOptionsPanel::layoutFor(QStringLiteral("DrawCut"));
    CommandOptionsPanel panel(layout, h);
    panelPtr = &panel;
    const double buildMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("  dcut3: the DrawCut panel built in %.1f ms (%zu buttons)\n", buildMs, panel.buttons().size());
    CHECK(!layout.isEmpty());
    CHECK(panel.command() == QStringLiteral("DrawCut"));
    // Every button has its own icon drawn (not a placeholder) and a tooltip.
    int noArt = 0;
    for (const auto& b : panel.buttons()) {
        if (!b.hasArt || b.tip.isEmpty()) {
            ++noArt;
            std::printf("  no icon or tip: %s %s (%s)\n", qPrintable(b.option), qPrintable(b.value), qPrintable(b.icon));
        }
    }
    CHECK(noArt == 0);
    CHECK(panel.buttons().size() >= 40);

    // ---- while DrawCut runs: a click is typed, a typed option shows in the panel.
    doc.setSelection({box});
    run.start("DrawCut", "");
    refresh();
    CHECK(panel.isOn(QStringLiteral("Mode"), QStringLiteral("Cut")));
    CHECK(panel.isOn(QStringLiteral("Shape"), QStringLiteral("Rect")));
    CHECK(panel.isEnabled(QStringLiteral("Apply")));
    CHECK(panel.click(QStringLiteral("Mode"), QStringLiteral("Join")));
    CHECK(optionValue(run.prompt(), "Mode") == "Join");
    CHECK(panel.isOn(QStringLiteral("Mode"), QStringLiteral("Join")) && !panel.isOn(QStringLiteral("Mode"), QStringLiteral("Cut")));
    run.typed("Shape=Polygon");  // typed on the command line: the panel follows
    refresh();
    CHECK(panel.isOn(QStringLiteral("Shape"), QStringLiteral("Polygon")));
    CHECK(panel.isEnabled(QStringLiteral("Sides")));
    CHECK(panel.edit(QStringLiteral("Sides"), {}, QStringLiteral("8")));
    CHECK(optionValue(run.prompt(), "Sides") == "8");
    CHECK(panel.click(QStringLiteral("Shape"), QStringLiteral("Circle")));
    CHECK(!panel.isEnabled(QStringLiteral("Sides")));  // not a polygon: greyed
    // A modifier switched on with its fields, a field changed, switched off.
    CHECK(panel.click(QStringLiteral("Array")));
    CHECK(optionValue(run.prompt(), "Array") == "4,Auto,X");  // card DCUT-4: the spacing worked out from the shape
    CHECK(panel.isOn(QStringLiteral("Array")));
    CHECK(panel.edit(QStringLiteral("Array"), QStringLiteral("count"), QStringLiteral("6")));
    CHECK(panel.edit(QStringLiteral("Array"), QStringLiteral("axis"), QStringLiteral("Y")));
    CHECK(optionValue(run.prompt(), "Array") == "6,Auto,Y");
    CHECK(panel.fieldText(QStringLiteral("Array"), QStringLiteral("count")) == QStringLiteral("6"));
    CHECK(panel.click(QStringLiteral("Array")));
    CHECK(optionValue(run.prompt(), "Array") == "No" && !panel.isOn(QStringLiteral("Array")));
    run.typed("Array=3,12,X");  // typed: the switch and its fields follow
    refresh();
    CHECK(panel.isOn(QStringLiteral("Array")) && panel.fieldText(QStringLiteral("Array"), QStringLiteral("spacing")) == QStringLiteral("12"));
    // Mirror's flags.
    CHECK(panel.click(QStringLiteral("Mirror"), QStringLiteral("X")));
    CHECK(panel.click(QStringLiteral("Mirror"), QStringLiteral("Z")));
    CHECK(optionValue(run.prompt(), "Mirror") == "X,Z");
    CHECK(panel.click(QStringLiteral("Mirror"), QStringLiteral("X")));
    CHECK(optionValue(run.prompt(), "Mirror") == "Z");
    CHECK(panel.isOn(QStringLiteral("Mirror"), QStringLiteral("Z")) && !panel.isOn(QStringLiteral("Mirror"), QStringLiteral("X")));
    // Depth: a word button and the number field.
    CHECK(panel.click(QStringLiteral("Depth"), QStringLiteral("ToFace")));
    CHECK(optionValue(run.prompt(), "Depth") == "ToFace");
    CHECK(panel.edit(QStringLiteral("Depth"), {}, QStringLiteral("7")));
    CHECK(optionValue(run.prompt(), "Depth") == "7" && !panel.isOn(QStringLiteral("Depth"), QStringLiteral("ToFace")));
    // Fillet with a Side; Side clicked again goes back to None.
    CHECK(panel.click(QStringLiteral("Fillet")));
    CHECK(optionValue(run.prompt(), "Fillet") == "1");
    CHECK(panel.click(QStringLiteral("Side"), QStringLiteral("Both")));
    CHECK(optionValue(run.prompt(), "Side") == "Both");
    CHECK(panel.click(QStringLiteral("Side"), QStringLiteral("Both")));
    CHECK(optionValue(run.prompt(), "Side") == "None");
    // A toggle.
    CHECK(panel.click(QStringLiteral("Preview")));
    CHECK(optionValue(run.prompt(), "Preview") == "No");
    CHECK(panel.click(QStringLiteral("Preview")));
    CHECK(optionValue(run.prompt(), "Preview") == "Yes");
    // Cancel ends it.
    CHECK(panel.click(QStringLiteral("Cancel")));
    while (run.active()) run.input(dn::Input::escape());

    // ---- no DrawCut running, nothing selected: the next cut's defaults.
    doc.setSelection({});
    refresh();
    CHECK(panel.isOn(QStringLiteral("Mode"), QStringLiteral("Cut")));
    CHECK(panel.click(QStringLiteral("Mode"), QStringLiteral("Join")));
    CHECK(panel.click(QStringLiteral("Fillet")));
    CHECK(panel.isOn(QStringLiteral("Mode"), QStringLiteral("Join")) && panel.isOn(QStringLiteral("Fillet")));
    doc.setSelection({box});
    run.start("DrawCut", "");
    CHECK(optionValue(run.prompt(), "Mode") == "Join");
    CHECK(optionValue(run.prompt(), "Fillet") == "1");
    while (run.active()) run.input(dn::Input::escape());
    dn::resetDrawCutDefaults();

    // ---- a cutter selected: a change remakes its cut at once (one undo step).
    doc.setSelection({box});
    run.start("DrawCut", "Face=top Center=0,0 Size=20,10 Depth=5");
    CHECK(!run.active());
    const double v1 = volumeOf(doc, box);
    CHECK(std::abs((100.0 * 60 * 30 - v1) - 1000) < 1);
    const auto cutters = dn::cuttersOf(doc, box);
    CHECK(cutters.size() == 1);
    if (!cutters.empty()) {
        editing = {cutters.front()};
        refresh();
        CHECK(panel.fieldText(QStringLiteral("Depth")) == QStringLiteral("5"));
        CHECK(panel.isOn(QStringLiteral("Shape"), QStringLiteral("Rect")));
        const size_t steps = doc.undoCount();
        CHECK(panel.edit(QStringLiteral("Depth"), {}, QStringLiteral("8")));
        CHECK(!run.active());
        CHECK(std::abs((100.0 * 60 * 30 - volumeOf(doc, box)) - 1600) < 1);
        CHECK(doc.undoCount() == steps + 1);
        CHECK(panel.fieldText(QStringLiteral("Depth")) == QStringLiteral("8"));
    }
    editing.clear();
    dn::resetDrawCutDefaults();

    // ---- card DCUT-4: the common cuts row. Each preset button sets several options in one click (then you draw).
    QStringList presetWords;
    CommandOptionsPanel::Hooks h4 = h;
    h4.preset = [&](const QString& words) {
        presetWords << words;
        if (run.active()) {
            for (const QString& w : words.split(u' ', Qt::SkipEmptyParts)) run.typed(w.toStdString());
        } else {
            run.start("DrawCut", words.toStdString());
        }
    };
    CommandOptionsPanel panel4(layout, h4);
    panelPtr = &panel4;
    int presets = 0;
    for (const auto& b : panel4.buttons())
        if (!b.set.isEmpty()) {
            ++presets;
            CHECK(b.hasArt && !b.tip.isEmpty());
        }
    CHECK(presets == 9);  // card MTOOLS: + PlaneCut and PanelGap
    const char* names[] = {"BoxChamfer", "PolylineCorners", "ArrayCut", "RadialCut", "CurveCut", "RingCut", "LoopCut"};
    const char* expect[][2] = {{"Shape", "Rect"}, {"Shape", "Polyline"}, {"Array", "3,Auto,X,2,Auto"}, {"Radial", "6,360,Yes"},
                               {"Shape", "Curve"}, {"Shape", "Ring"}, {"Mode", "Loop"}};
    for (int i = 0; i < 7; ++i) {
        doc.setSelection({box});
        refresh();
        CHECK(panel4.click(QString::fromLatin1(names[i])));
        CHECK(run.active());
        CHECK(optionValue(run.prompt(), expect[i][0]) == expect[i][1]);
        refresh();
        CHECK(panel4.isOn(QString::fromLatin1(names[i])));  // the preset shows as chosen while its options hold
        for (int j = 0; j < 7; ++j)
            if (j != i && j != 0 && i != 0 && panel4.isOn(QString::fromLatin1(names[j]))) {
                CHECK(!"two presets on at once");
                std::printf("  presets %s and %s both on\n", names[i], names[j]);
            }
        if (failed) std::printf("  preset %s: %s=%s\n", names[i], expect[i][0], optionValue(run.prompt(), expect[i][0]).c_str());
        while (run.active()) run.input(dn::Input::escape());
    }
    CHECK(presetWords.size() == 7);
    // A preset clicked while DrawCut runs changes the running cut (Corner shows for the rectangle, CornerSize once chosen).
    doc.setSelection({box});
    run.start("DrawCut", "");
    refresh();
    CHECK(panel4.click(QStringLiteral("BoxChamfer")));
    CHECK(optionValue(run.prompt(), "Corner") == "Chamfer");
    CHECK(optionValue(run.prompt(), "CornerSize") == "Auto");
    refresh();
    CHECK(panel4.isOn(QStringLiteral("Corner"), QStringLiteral("Chamfer")));
    CHECK(panel4.click(QStringLiteral("Corner"), QStringLiteral("Round")));
    CHECK(optionValue(run.prompt(), "Corner") == "Round");
    // The radial switch's fields: count, angle and the Yes/No turn.
    CHECK(panel4.click(QStringLiteral("Radial")));
    CHECK(optionValue(run.prompt(), "Radial") == "6,360,Yes");
    CHECK(panel4.edit(QStringLiteral("Radial"), QStringLiteral("turn"), QStringLiteral("No")));
    CHECK(panel4.edit(QStringLiteral("Radial"), QStringLiteral("angle"), QStringLiteral("180")));
    CHECK(optionValue(run.prompt(), "Radial") == "6,180,No");
    refresh();
    CHECK(panel4.fieldText(QStringLiteral("Radial"), QStringLiteral("turn")) == QStringLiteral("No"));
    // The array's rows make a grid.
    CHECK(panel4.click(QStringLiteral("Array")));
    CHECK(panel4.edit(QStringLiteral("Array"), QStringLiteral("count"), QStringLiteral("4")));
    CHECK(panel4.edit(QStringLiteral("Array"), QStringLiteral("rows"), QStringLiteral("3")));
    CHECK(optionValue(run.prompt(), "Array") == "4,Auto,X,3,Auto");
    // The loop's own options show only for Mode=Loop.
    CHECK(!panel4.isEnabled(QStringLiteral("Profile"), QStringLiteral("V")));
    CHECK(panel4.click(QStringLiteral("Mode"), QStringLiteral("Loop")));
    CHECK(panel4.isEnabled(QStringLiteral("Profile"), QStringLiteral("V")));
    CHECK(panel4.click(QStringLiteral("Profile"), QStringLiteral("V")));
    CHECK(optionValue(run.prompt(), "Profile") == "V");
    while (run.active()) run.input(dn::Input::escape());
    panelPtr = &panel;

    if (failed) std::printf("%s", said.c_str());
    dn::resetDrawCutDefaults();
}

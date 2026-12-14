// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 18, folded_shell card (docs/commands/folded_shell.md, 修正 2026-11-17): FoldedShell's panel. It shows the running
// command's values, types what is changed in it as the command's options, pauses and goes on, and Done makes the shell.
// Called from the panel tests' main (tests/test_layers_panel.cpp).
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <cstdio>
#include <string>

#include "FoldedShellPanel.h"
#include "core/CommandRunner.h"
#include "core/Document.h"

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_folded_shell_panel.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

std::string option(const dn::CommandRunner& run, const char* name)
{
    for (const auto& o : run.prompt().options)
        if (o.name == name) return o.value;
    return "-";
}
}  // namespace

void foldedShellPanelChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    dn::Document doc;
    dn::CommandRunner run(doc);
    int after = 0;
    FoldedShellPanel panel(run, [&] { ++after; });
    // No FoldedShell running: the panel types nothing.
    panel.spin(QStringLiteral("Width"))->setValue(70);
    CHECK(!run.active() && after == 0);

    const dn::ObjectId a = doc.add(ON_LineCurve(ON_3dPoint(-150, 0, 0), ON_3dPoint(150, 0, 0)));
    doc.setSelection({a});
    run.typed("FoldedShell");
    for (const char* o : {"Width=40", "Folds=8", "Segments=16", "Force=300", "RidgeStiffness=2", "ValleyStiffness=5",
                          "Supports=Ends", "Iterations=Live", "Output=SubD"})
        run.typed(o);
    CHECK(run.active() && run.prompt().foldedShell);
    panel.refresh();
    // The command's values.
    CHECK(panel.spin(QStringLiteral("Width"))->value() == 40 && panel.slider(QStringLiteral("Width"))->value() == 40);
    CHECK(panel.spin(QStringLiteral("Folds"))->value() == 8);
    CHECK(panel.spin(QStringLiteral("RidgeStiffness"))->value() == 2 && panel.slider(QStringLiteral("RidgeStiffness"))->value() == 20);
    CHECK(panel.supports()->currentData().toString() == QLatin1String("Ends"));
    CHECK(panel.output()->currentData().toString() == QLatin1String("SubD"));
    CHECK(panel.live()->isChecked() && panel.runPause()->isEnabled());
    CHECK(panel.status()->text().contains(QLatin1String("steps")));

    // A slider dragged: its value waits a moment, then is typed, and the shell starts again from flat.
    for (int i = 0; i < 3; ++i) run.poll();
    CHECK(run.preview(ON_3dPoint::UnsetPoint).readout.rfind("0 steps", 0) != 0);
    panel.slider(QStringLiteral("Width"))->setValue(55);
    CHECK(panel.spin(QStringLiteral("Width"))->value() == 55);
    CHECK(option(run, "Width") == "40");
    panel.flush();
    CHECK(option(run, "Width") == "55");
    CHECK(run.preview(ON_3dPoint::UnsetPoint).readout.rfind("0 steps", 0) == 0);
    CHECK(after > 0);
    // A stiffness slider is in tenths.
    panel.slider(QStringLiteral("ValleyStiffness"))->setValue(35);
    panel.flush();
    CHECK(option(run, "ValleyStiffness") == "3.5");
    // A box: typed at once.
    panel.spin(QStringLiteral("Folds"))->setValue(6);
    CHECK(option(run, "Folds") == "6");
    CHECK(panel.slider(QStringLiteral("Folds"))->value() == 6);
    // Past the slider's end: the box keeps the value.
    panel.spin(QStringLiteral("Force"))->setValue(5000);
    CHECK(option(run, "Force") == "5000" && panel.spin(QStringLiteral("Force"))->value() == 5000);

    // Run/Pause.
    CHECK(panel.runPause()->text() == QLatin1String("Pause"));
    panel.runPause()->click();
    CHECK(option(run, "Pause") == "Yes" && panel.runPause()->text() == QLatin1String("Run"));
    CHECK(!run.poll());  // paused: no steps
    panel.runPause()->click();
    CHECK(option(run, "Pause") == "No" && run.poll());

    // Supports and Output.
    panel.supports()->setCurrentIndex(1);
    emit panel.supports()->activated(1);
    CHECK(option(run, "Supports") == "Pick");
    panel.supports()->setCurrentIndex(0);
    emit panel.supports()->activated(0);
    CHECK(option(run, "Supports") == "Ends");
    panel.output()->setCurrentIndex(2);
    emit panel.output()->activated(2);
    CHECK(option(run, "Output") == "Surfaces");

    // The command line asking for one value: the panel's change still goes to its own option.
    run.typed("Segments");
    CHECK(run.prompt().foldedShell && option(run, "Width") == "-");
    panel.refresh();  // the asked value's prompt: the panel keeps its values
    CHECK(panel.spin(QStringLiteral("Width"))->value() == 55);
    panel.spin(QStringLiteral("Segments"))->setValue(10);
    CHECK(option(run, "Segments") == "10" && option(run, "Width") == "55");

    // Live off: a number of steps.
    panel.live()->click();
    CHECK(option(run, "Iterations") != "Live" && !panel.runPause()->isEnabled());
    panel.live()->click();
    CHECK(option(run, "Iterations") == "Live");

    // Done makes it.
    const size_t before = doc.objects().size();
    panel.done()->click();
    CHECK(!run.active());
    CHECK(doc.objects().size() > before + 1);  // Output=Surfaces: one surface a panel
    // Nothing running: the buttons type nothing.
    const int n = after;
    panel.runPause()->click();
    CHECK(after == n && !run.active());
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The Generative commands' shared panel (docs/commands/equal_distance.md) with a real EqualDistance behind it: it shows
// the command's values, types what is changed in it, and Done makes the result. Called from the panel tests' main.
#include <QApplication>
#include <QToolButton>
#include <QWheelEvent>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QPushButton>
#include <QSlider>
#include <cstdio>
#include <memory>
#include <string>

#include "GenerativePanel.h"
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
        std::printf("  FAIL test_generative_panel.cpp line %d: %s\n", line, what);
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

void generativePanelChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    dn::Document doc;
    dn::CommandRunner run(doc);
    int after = 0;
    GenerativePanel panel(run, [&] { ++after; });
    panel.refresh();  // nothing running: nothing to show
    CHECK(panel.slider(QStringLiteral("Spacing")) == nullptr);

    const std::unique_ptr<ON_Brep> ball(ON_BrepSphere(ON_Sphere(ON_3dPoint::Origin, 50)));
    doc.setSelection({doc.add(*ball)});
    run.typed("EqualDistance");
    for (const char* w : {"Output=Strips", "Colors=2", "BandWidth=100", "Thickness=0", "Smooth=0", "Edges=No", "KeepObject=No", "0,0,50", "Spacing=10"}) run.typed(w);
    CHECK(run.active() && run.prompt().panel);
    panel.refresh();
    const QString spacing = QStringLiteral("Spacing"), output = QStringLiteral("Output");
    CHECK(panel.spin(spacing) && panel.spin(spacing)->value() == 10);
    CHECK(panel.spin(QStringLiteral("Count")) && panel.spin(QStringLiteral("Count"))->value() == 16);  // pi * 50 / 10
    CHECK(panel.choice(output) && panel.choice(output)->currentData().toString() == QLatin1String("Strips"));
    CHECK(panel.rowShown(QStringLiteral("Colors")) && !panel.rowShown(QStringLiteral("Height")));

    // A number, then the slider: typed as the option.
    panel.spin(spacing)->setValue(20);
    panel.flush();
    CHECK(option(run, "Spacing") == "20" && after > 0);
    panel.refresh();
    CHECK(panel.spin(QStringLiteral("Count"))->value() == 8);
    panel.slider(QStringLiteral("Colors"))->setValue(5);
    panel.flush();
    CHECK(option(run, "Colors") == "5");

    // Relief: the rows that go with it.
    panel.choice(output)->setCurrentIndex(panel.choice(output)->findData(QStringLiteral("Relief")));
    emit panel.choice(output)->activated(panel.choice(output)->currentIndex());  // as a click on it does
    panel.flush();
    panel.refresh();
    CHECK(option(run, "Output") == "Relief" && panel.rowShown(QStringLiteral("Height")) && !panel.rowShown(QStringLiteral("Colors")));
    panel.toggle(QStringLiteral("KeepObject"))->click();
    CHECK(option(run, "KeepObject") == "Yes");
    panel.done()->click();
    CHECK(!run.active());
    int reliefs = 0;
    for (const auto& o : doc.objects()) reliefs += o.name == "Relief";
    CHECK(reliefs == 1);

    // The same panel for Membrane (docs/commands/membrane.md): its rows follow what it does.
    run.input(dn::Input::escape());
    ON_Mesh sheet;
    for (int j = 0; j < 4; ++j)
        for (int k = 0; k < 4; ++k) sheet.SetVertex(j * 4 + k, ON_3dPoint(500 + k * 20, j * 20, 0));
    for (int j = 0; j < 3; ++j)
        for (int k = 0; k < 3; ++k) sheet.SetQuad(j * 3 + k, j * 4 + k, j * 4 + k + 1, j * 4 + k + 5, j * 4 + k + 4);
    doc.setSelection({doc.add(sheet)});
    run.typed("Membrane");
    for (const char* w : {"Density=4", "Elasticity=40", "Output=Mesh", "Thickness=0"}) run.typed(w);
    CHECK(run.active() && run.prompt().panel);
    panel.refresh();
    const QString elastic = QStringLiteral("Elasticity"), tool = QStringLiteral("Tool");
    CHECK(panel.slider(elastic) && panel.spin(elastic) && panel.spin(elastic)->value() == 40);
    CHECK(!panel.rowShown(QStringLiteral("TransitionWidth")) && panel.choice(tool));
    panel.spin(elastic)->setValue(65);
    panel.flush();
    CHECK(option(run, "Elasticity") == "65");
    panel.choice(tool)->setCurrentIndex(panel.choice(tool)->findData(QStringLiteral("Hole")));
    emit panel.choice(tool)->activated(panel.choice(tool)->currentIndex());
    panel.flush();
    CHECK(option(run, "Tool") == "Hole");
    run.typed("");
    CHECK(!run.active());

    // Tracery: pictures to choose from, a slider whose left end is a word, choices with names of their own.
    run.input(dn::Input::escape());
    dn::Document other;
    dn::CommandRunner tracery(other);
    GenerativePanel pictures(tracery, [] {});
    tracery.typed("Tracery");
    pictures.refresh();
    const QString motif = QStringLiteral("Motif"), frame = QStringLiteral("Frame"), height = QStringLiteral("Height");
    CHECK(pictures.picture(motif, QStringLiteral("Petals")) && !pictures.picture(motif, QStringLiteral("Petals"))->icon().isNull());
    if (auto* b = pictures.picture(motif, QStringLiteral("Petals"))) b->click();
    pictures.flush();
    pictures.refresh();
    CHECK(option(tracery, "Motif") == "Petals" && pictures.picture(motif, QStringLiteral("Petals"))->isChecked() && !pictures.picture(motif, QStringLiteral("Foils"))->isChecked());
    if (auto* b = pictures.picture(frame, QStringLiteral("Rectangle"))) b->click();
    pictures.flush();
    pictures.refresh();
    CHECK(pictures.rowShown(height) && option(tracery, "Height") == "Square" && pictures.spin(height)->isEnabled() && pictures.slider(height)->value() == pictures.slider(height)->minimum());
    pictures.spin(height)->setValue(150);
    pictures.flush();
    CHECK(option(tracery, "Height") == "150");
    pictures.refresh();
    pictures.spin(height)->setValue(0);
    pictures.flush();
    CHECK(option(tracery, "Height") == "Square");
    tracery.input(dn::Input::escape());


    // However many rows it has, it can be low: the rest scrolls, and the window stays within the screen. The wheel over a
    // slider scrolls and changes nothing.
    for (int i = 0; i < 5 && run.active(); ++i) run.input(dn::Input::escape());
    CHECK(!run.active());
    {
        const auto plane = std::make_unique<ON_PlaneSurface>(ON_Plane::World_xy);
        plane->SetExtents(0, ON_Interval(0, 100), true), plane->SetExtents(1, ON_Interval(0, 80), true);
        const std::unique_ptr<ON_Brep> face(plane->BrepForm());
        doc.setSelection({doc.add(*face)});
    }
    run.typed("FlatPanels");
    CHECK(run.active() && run.prompt().panel && run.prompt().panel->command == "FlatPanels");
    for (const char* w : {"Frame=Yes", "CoverStrips=Yes", "Fixings=Yes", "Recommend"}) run.typed(w);
    panel.refresh();
    CHECK(panel.slider(QStringLiteral("StripWidth")) && panel.rowShown(QStringLiteral("StripWidth")));
    CHECK(panel.minimumSizeHint().height() < 200);
    if (auto* s = panel.slider(QStringLiteral("Types"))) {
        const int was = s->value();
        QWheelEvent wheel(QPointF(5, 5), QPointF(5, 5), QPoint(0, 0), QPoint(0, 240), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(s, &wheel);
        CHECK(s->value() == was);
    }
    run.input(dn::Input::escape());
}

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
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <cstdio>
#include <cstdlib>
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

// The user, 2026-12-26: "generative 里除了differential growth 一点就有面板，其他都没有，是不是也加上。" Each Generative
// command shows its panel from its first prompt, with nothing selected: what the tool makes, what to do now, and a button
// that says what it does at this step and does not end the command while nothing is picked.
static void firstPromptChecks()
{
    const QString step1 = QStringLiteral("Step 1 of 2");
    // Membrane, EqualDistance, FlatPanels, FoldedShell: asked to pick an object first.
    for (const char* name : {"Membrane", "EqualDistance", "FlatPanels", "FoldedShell"}) {
        dn::Document doc;
        dn::CommandRunner run(doc);
        GenerativePanel panel(run, [] {});
        run.typed(name);
        CHECK(run.active() && run.prompt().panel && run.prompt().panel->command == name);
        if (!run.active() || !run.prompt().panel) continue;
        CHECK(run.prompt().selectObjects);
        panel.refresh();
        CHECK(!panel.about()->isHidden() && panel.about()->text().size() > 30);
        CHECK(!panel.step()->isHidden() && panel.step()->text().startsWith(step1));
        CHECK(panel.done()->text() == QLatin1String("Continue") && panel.done()->isEnabled());
        // Continue with nothing picked: the command stays and the step says why.
        panel.done()->click();
        CHECK(run.active() && run.prompt().selectObjects);
        CHECK(panel.step()->text().contains(QLatin1String("Nothing is selected yet")));
        if (const char* shot = std::getenv("DNURBS_PANEL_GEN_SHOT"); shot && *shot) {  // a look at it
            panel.resize(300, 640);
            panel.grab().save(QString::fromLocal8Bit(shot) + QLatin1Char('/') + QLatin1String(name) + QStringLiteral("_step1.png"));
        }
        // Something picked: the note goes, and Continue goes on to the tool's own values.
        dn::ObjectId id = 0;
        if (std::string(name) == "FoldedShell") {
            id = doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(100, 0, 0)));
        } else {
            const auto plane = std::make_unique<ON_PlaneSurface>(ON_Plane::World_xy);
            plane->SetExtents(0, ON_Interval(0, 100), true), plane->SetExtents(1, ON_Interval(0, 80), true);
            const std::unique_ptr<ON_Brep> face(plane->BrepForm());
            id = doc.add(*face);
        }
        doc.setSelection({id});
        panel.refresh();
        CHECK(!panel.step()->text().contains(QLatin1String("Nothing is selected yet")));
        panel.done()->click();
        CHECK(run.active() && !run.prompt().selectObjects);
        if (std::string(name) == "FoldedShell") {
            CHECK(run.prompt().foldedShell && !run.prompt().panel);  // its own panel from here (FoldedShellPanel)
        } else {
            CHECK(run.prompt().panel != nullptr);
            panel.refresh();
            CHECK(panel.done()->text() == QLatin1String("Done"));
            CHECK(!panel.about()->isHidden());
            if (std::string(name) != "EqualDistance") CHECK(panel.step()->isHidden());  // the panel's own values now
        }
        for (int i = 0; i < 4 && run.active(); ++i) run.input(dn::Input::escape());
        CHECK(!run.active());
    }
    // Membrane before the object is picked: what a surface is divided into can be set, the click tools are not shown yet.
    {
        dn::Document doc;
        dn::CommandRunner run(doc);
        GenerativePanel panel(run, [] {});
        run.typed("Membrane");
        panel.refresh();
        const QString cells = QStringLiteral("Cells");
        CHECK(panel.rowShown(cells) && !panel.rowShown(QStringLiteral("Tool")) && panel.rowShown(QStringLiteral("Density")));
        if (panel.spin(cells)) {
            panel.spin(cells)->setValue(6);
            panel.flush();
            CHECK(option(run, "Cells") == "6");
            panel.spin(cells)->setValue(4);
            panel.flush();
        }
        run.input(dn::Input::escape());
    }
    // Membrane's Bridge (the user, 2026-12-26: how are the segments chosen, and which way round the two edges go?): a
    // slider for the rows with the tool, a button for the other way round once sections are picked on both edges.
    {
        dn::Document doc;
        dn::CommandRunner run(doc);
        GenerativePanel panel(run, [] {});
        ON_Mesh sheets[2];
        for (int s = 0; s < 2; ++s) {
            for (int j = 0; j <= 4; ++j)
                for (int i = 0; i <= 4; ++i) sheets[s].SetVertex(j * 5 + i, ON_3dPoint(150 * s + 25 * i, 25 * j, 0));
            for (int j = 0; j < 4; ++j)
                for (int i = 0; i < 4; ++i) sheets[s].SetQuad(sheets[s].FaceCount(), j * 5 + i, j * 5 + i + 1, (j + 1) * 5 + i + 1, (j + 1) * 5 + i);
        }
        doc.setSelection({doc.add(sheets[0]), doc.add(sheets[1])});
        run.typed("Membrane");
        for (const char* w : {"Density=4", "Tool=Anchor", "WholeEdge=No"}) run.typed(w);
        panel.refresh();
        const QString rows = QStringLiteral("BridgeSegments"), flip = QStringLiteral("FlipBridge");
        CHECK(!panel.rowShown(rows) && !panel.rowShown(flip));
        run.typed("Tool=Bridge");
        panel.refresh();
        CHECK(panel.rowShown(rows) && !panel.rowShown(flip) && panel.spin(rows));
        for (const char* w : {"100,40,0", "100,60,0", "150,40,0", "150,60,0"}) run.typed(w);
        panel.refresh();
        CHECK(panel.rowShown(flip) && panel.rowShown(QStringLiteral("MakeBridge")));
        run.typed("MakeBridge");
        panel.refresh();
        CHECK(option(run, "BridgeSegments") == "2" && panel.rowShown(flip));
        if (panel.spin(rows)) {
            CHECK(std::abs(panel.spin(rows)->value() - 2) < 1e-9);  // what was made, shown
            panel.spin(rows)->setValue(5);
            panel.flush();
            CHECK(option(run, "BridgeSegments") == "5");
        }
        if (const char* shot = std::getenv("DNURBS_PANEL_GEN_SHOT"); shot && *shot) {
            panel.resize(300, 760);
            panel.grab().save(QString::fromLocal8Bit(shot) + QStringLiteral("/Membrane_bridge.png"));
        }
        for (const char* w : {"BridgeSegments=0", "Tool=Anchor"}) run.typed(w);
        for (int i = 0; i < 4 && run.active(); ++i) run.input(dn::Input::escape());
    }
    // GrowthRibbon: a panel of its own all along; nothing to make until a curve is picked.
    {
        dn::Document doc;
        dn::CommandRunner run(doc);
        GenerativePanel panel(run, [] {});
        run.typed("GrowthRibbon");
        CHECK(run.active() && run.prompt().panel && run.prompt().panel->command == "GrowthRibbon");
        panel.refresh();
        CHECK(!panel.step()->isHidden() && panel.step()->text().startsWith(step1));
        CHECK(!panel.done()->isEnabled() && !panel.about()->isHidden());
        CHECK(panel.rowShown(QStringLiteral("Height")) && panel.rowShown(QStringLiteral("EdgeCurves")));
        if (const char* shot = std::getenv("DNURBS_PANEL_GEN_SHOT"); shot && *shot) {
            panel.resize(300, 640);
            panel.grab().save(QString::fromLocal8Bit(shot) + QStringLiteral("/GrowthRibbon_step1.png"));
        }
        run.input(dn::Input::escape());

        ON_Circle circle(ON_Plane::World_xy, 50);
        const dn::ObjectId id = doc.add(ON_ArcCurve(circle));
        doc.setSelection({id});
        run.typed("GrowthRibbon");
        CHECK(run.active() && run.prompt().panel);
        panel.refresh();
        CHECK(panel.step()->isHidden() && panel.done()->isEnabled() && panel.done()->text() == QLatin1String("Done"));
        const QString height = QStringLiteral("Height");
        CHECK(panel.spin(height) != nullptr);
        if (panel.spin(height)) {
            panel.spin(height)->setValue(12);
            panel.flush();
            CHECK(option(run, "Height") == "12");
            panel.refresh();
            CHECK(panel.slider(height)->maximum() > panel.slider(height)->minimum());
        }
        if (panel.toggle(QStringLiteral("EdgeCurves"))) {
            const bool was = option(run, "EdgeCurves") == "Yes";
            panel.toggle(QStringLiteral("EdgeCurves"))->click();
            CHECK((option(run, "EdgeCurves") == "Yes") != was);
            panel.toggle(QStringLiteral("EdgeCurves"))->click();
        }
        const size_t before = doc.objects().size();
        panel.done()->click();
        CHECK(!run.active() && doc.objects().size() > before);
    }
}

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
    firstPromptChecks();
}

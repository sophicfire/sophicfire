// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 18, differential_growth card (docs/commands/differential_growth.md, 修正 2026-11-17): the DiffGrowth panel, with a
// real DiffGrowth running behind it. What the panel changes reaches the command as its options; what the command says
// shows on the panel. Called from the panel tests' main (tests/test_layers_panel.cpp).
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <cmath>
#include <cstdio>
#include <string>

#include "GrowthPanel.h"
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
        std::printf("  FAIL test_growth_panel.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

std::string option(const dn::CommandRunner& run, const char* name)
{
    for (const auto& o : run.prompt().options)
        if (o.name == name) return o.value;
    return "?";
}

size_t points(const dn::CommandRunner& run)
{
    const auto pv = run.preview(ON_3dPoint::UnsetPoint);
    return pv.shapes.empty() ? 0 : pv.shapes[0].size() - 1;
}
}  // namespace

void growthPanelChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    dn::Document doc;
    const dn::ObjectId seed = doc.add(ON_ArcCurve(ON_Circle(ON_3dPoint(0, 0, 0), 25)));
    ON_Polyline square;
    for (const auto& q : {ON_3dPoint(-80, -80, 0), ON_3dPoint(80, -80, 0), ON_3dPoint(80, 80, 0), ON_3dPoint(-80, 80, 0), ON_3dPoint(-80, -80, 0)})
        square.Append(q);
    const dn::ObjectId frame = doc.add(ON_PolylineCurve(square));
    dn::CommandRunner run(doc);
    GrowthPanel* panel = nullptr;
    std::vector<QString> typed;
    panel = new GrowthPanel(
        [&](const QString& t) {
            typed.push_back(t);
            run.typed(t.toStdString());
            panel->refresh(run.prompt());
        },
        [&] { run.input(dn::Input::enter()); });
    auto pause = panel->findChild<QPushButton*>(QStringLiteral("growthPause"));
    auto reset = panel->findChild<QPushButton*>(QStringLiteral("growthReset"));
    auto done = panel->findChild<QPushButton*>(QStringLiteral("growthDone"));
    auto disturb = panel->findChild<QComboBox*>(QStringLiteral("growthDisturb"));
    auto output = panel->findChild<QComboBox*>(QStringLiteral("growthOutput"));
    auto fixEnds = panel->findChild<QCheckBox*>(QStringLiteral("growthFixEnds"));
    auto boundary = panel->findChild<QPushButton*>(QStringLiteral("growthBoundary"));
    auto boundaryClear = panel->findChild<QPushButton*>(QStringLiteral("growthBoundaryClear"));
    auto obstacles = panel->findChild<QPushButton*>(QStringLiteral("growthObstacles"));
    CHECK(pause && reset && done && disturb && output && fixEnds && boundary && boundaryClear && obstacles);
    if (!(pause && reset && done && disturb && output && fixEnds && boundary && boundaryClear && obstacles)) return;
    // Every setting of the user's sidebar has its slider.
    for (const char* o : {"InsertDistance", "RepulsionRadius", "Repulsion", "Attraction", "Alignment", "Damping", "MaxVelocity",
                          "StepsPerFrame", "GrowEvery", "MaxPoints", "DisturbRadius", "DisturbStrength"})
        CHECK(panel->slider(QString::fromLatin1(o)) != nullptr);

    // Before a seed is picked: the settings show, but there is nothing to pause, reset or keep.
    run.typed("DiffGrowth");
    run.typed("MaxPoints=1500");
    panel->refresh(run.prompt());
    CHECK(!pause->isEnabled() && !reset->isEnabled() && !done->isEnabled());
    CHECK(std::abs(panel->sliderValue(QStringLiteral("InsertDistance")) - 5) < 1e-9);
    CHECK(std::abs(panel->sliderValue(QStringLiteral("Repulsion")) - 1.8) < 1e-9);
    CHECK(std::abs(panel->sliderValue(QStringLiteral("MaxPoints")) - 1500) < 1e-9);
    // The boundary picked from the panel: the command asks for a curve, the click is taken.
    boundary->click();
    CHECK(run.prompt().pickCurve && run.prompt().text.find("closed curve") != std::string::npos);
    run.input(dn::Input::pickedCurve(frame, ON_3dPoint(80, 0, 0)));
    panel->refresh(run.prompt());
    CHECK(option(run, "Boundary") == "Curve" && boundaryClear->isEnabled());
    run.input(dn::Input::pickedCurve(seed, ON_3dPoint(25, 0, 0)));
    panel->refresh(run.prompt());
    CHECK(pause->isEnabled() && reset->isEnabled() && done->isEnabled());
    CHECK(pause->text() == QStringLiteral("Pause"));

    // A slider moved (a page step: sent at once) changes the command's value.
    QSlider* rep = panel->slider(QStringLiteral("Repulsion"));
    rep->setValue(24);  // 0.1 + 24 * 0.1 = 2.5
    emit rep->sliderReleased();
    CHECK(option(run, "Repulsion") == "2.5");
    CHECK(!typed.empty() && typed.back() == QStringLiteral("Repulsion=2.5"));
    QSlider* steps = panel->slider(QStringLiteral("StepsPerFrame"));
    steps->setValue(7);  // 1 + 7 = 8
    emit steps->sliderReleased();
    CHECK(option(run, "StepsPerFrame") == "8");
    // A value typed on the command line shows on the panel.
    run.typed("Attraction=1.2");
    panel->refresh(run.prompt());
    CHECK(std::abs(panel->sliderValue(QStringLiteral("Attraction")) - 1.2) < 1e-9);
    CHECK(panel->findChild<QLabel*>(QStringLiteral("growthValueAttraction"))->text() == QStringLiteral("1.2"));

    // Grow a while; Pause stops it (the button says Resume), Resume goes on.
    for (int i = 0; i < 25; ++i) run.poll();
    const size_t grown = points(run);
    CHECK(grown > 100);
    pause->click();
    CHECK(option(run, "Pause") == "Yes" && pause->text() == QStringLiteral("Resume"));
    CHECK(!run.poll() && points(run) == grown);
    pause->click();
    CHECK(option(run, "Pause") == "No" && run.poll());
    // Reset: back to the seed (about 2 pi 25 / 5 points), growing again.
    reset->click();
    CHECK(points(run) < 40 && run.active());

    // The brush's mode and size, Fix ends and Output.
    disturb->setCurrentIndex(2);
    emit disturb->activated(2);
    CHECK(option(run, "Disturb") == "Pinch");
    QSlider* radius = panel->slider(QStringLiteral("DisturbRadius"));
    radius->setValue(8);  // 10 + 8 * 5 = 50
    emit radius->sliderReleased();
    CHECK(option(run, "DisturbRadius") == "50");
    fixEnds->click();
    CHECK(option(run, "FixEnds") == (fixEnds->isChecked() ? "Yes" : "No"));
    output->setCurrentIndex(1);
    emit output->activated(1);
    CHECK(option(run, "Output") == "Curve");
    // Obstacles from the panel: picking, then Enter, back to growing.
    obstacles->click();
    CHECK(run.prompt().pickCurve && run.prompt().text.find("grow around") != std::string::npos);
    run.input(dn::Input::enter());
    panel->refresh(run.prompt());
    CHECK(run.prompt().brushDrag);

    // Done keeps the line: a curve inside the boundary, one more object.
    for (int i = 0; i < 20; ++i) run.poll();
    const size_t before = doc.objects().size();
    done->click();
    CHECK(!run.active() && doc.objects().size() == before + 1);
    const auto* c = ON_NurbsCurve::Cast(doc.objects().back().geometry.get());
    CHECK(c && c->IsClosed());
    if (c) {
        // The curve itself (its control points may stand a little further out): within a tenth of InsertDistance of
        // the boundary's inside.
        double far = 0;
        const ON_Interval d = c->Domain();
        for (int k = 0; k < 20000; ++k) {
            const ON_3dPoint q = c->PointAt(d.ParameterAt(k / 20000.0));
            far = std::max(far, std::max(std::abs(q.x), std::abs(q.y)) - 80);
        }
        std::printf("    growth panel: kept curve %d control points, reaches %.2f past the boundary at most\n", c->CVCount(), far);
        CHECK(far < 0.5);
    }
    // The options are remembered for the next run; put back what the core tests expect.
    run.typed("DiffGrowth");
    run.typed("Repulsion=1.8 Attraction=0.8 StepsPerFrame=5 Disturb=Push DisturbRadius=60 FixEnds=Yes Output=Polyline MaxPoints=5000 "
              "Boundary=None");
    run.input(dn::Input::escape());
    delete panel;
}

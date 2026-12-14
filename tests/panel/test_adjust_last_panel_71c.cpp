// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 71C (docs/commands/batch71_blender_unreal.md, "71C 调整上一步"): the panel beside the command line that adjusts the
// step just done. Called from the panel tests' main (tests/test_layers_panel.cpp).
#include <QCoreApplication>
#include <QLabel>
#include <QLineEdit>
#include <cmath>
#include <cstdio>

#include "AdjustLastPanel.h"
#include "core/AdjustLast.h"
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
        std::printf("  FAIL test_adjust_last_panel_71c.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

double heightOfLast(const dn::Document& doc)
{
    if (doc.objects().empty()) return -1;
    const ON_BoundingBox bb = doc.objects().back().geometry->BoundingBox();
    return bb.m_max.z - bb.m_min.z;
}
}  // namespace

void adjustLastPanelChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::AdjustLast adjust{doc, run};
    QString said;
    AdjustLastPanel panel(adjust, [&](const QString& s) { said = s; });
    panel.refresh();
    CHECK(panel.isHidden());  // no step yet

    // A box: the panel shows its height, typed at the prompt.
    for (const char* t : {"Box", "0,0,0", "10,10,0", "5"}) run.typed(t);
    panel.refresh();
    CHECK(!panel.isHidden());
    CHECK(panel.findChild<QLabel*>()->text().contains(QStringLiteral("Box")));
    CHECK(panel.shownValue(QStringLiteral("Height")) == QStringLiteral("5"));
    // Edited: the box is run again 7 high, still one undo step, and the panel shows the new value.
    const size_t steps = doc.undoCount();
    CHECK(panel.editValue(QStringLiteral("Height"), QStringLiteral("7")));
    QCoreApplication::processEvents();
    panel.refresh();
    CHECK(doc.objects().size() == 1 && std::abs(heightOfLast(doc) - 7) < 1e-9);
    CHECK(doc.undoCount() == steps);
    CHECK(said.contains(QStringLiteral("Height")) && said.contains(QStringLiteral("7")));
    CHECK(!panel.isHidden() && panel.shownValue(QStringLiteral("Height")) == QStringLiteral("7"));
    // A wrong value is refused and said; the box stays.
    CHECK(panel.editValue(QStringLiteral("Height"), QStringLiteral("tall")));
    QCoreApplication::processEvents();
    CHECK(said.contains(QStringLiteral("number")) && std::abs(heightOfLast(doc) - 7) < 1e-9);
    // Undone: the step is gone, the panel closes.
    run.typed("Undo");
    panel.refresh();
    CHECK(panel.isHidden() && doc.objects().empty());

    // A command that cannot run again yet (Line, not checked): no panel.
    for (const char* t : {"Line", "0,0,0", "10,0,0"}) run.typed(t);
    panel.refresh();
    CHECK(panel.isHidden() && !adjust.why().empty());

    // Superseded: a sphere, then another change to the model (not a command): the panel closes and says why.
    for (const char* t : {"Sphere", "0,0,0", "5"}) run.typed(t);
    panel.refresh();
    CHECK(!panel.isHidden() && panel.shownValue(QStringLiteral("Radius")) == QStringLiteral("5"));
    doc.beginUndo("Point");
    doc.add(ON_Point(ON_3dPoint(20, 0, 0)));
    doc.endUndo();
    panel.refresh();
    CHECK(panel.isHidden() && QString::fromStdString(adjust.why()).contains(QStringLiteral("superseded")));
}

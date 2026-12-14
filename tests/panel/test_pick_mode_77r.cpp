// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 77R (docs/commands/direct_pick_drag.md): the status bar's switch for what a click picks (src/PickModeSwitch.h):
// always there, one button on, what the filter says whoever set it, names while there is room and icons alone in a narrow
// window, never wider than the Face/Edge button it replaced made the bar. Called from the panel tests' main
// (tests/test_layers_panel.cpp); DNURBS_PANEL_77R=1 runs it alone, DNURBS_77R_SHOT=<file.png> saves pictures of it.
#include <QApplication>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QStatusBar>
#include <QToolButton>
#include <cstdio>
#include <cstdlib>

#include "PickModeSwitch.h"
#include "PlaceholderIcon.h"
#include "core/Command.h"
#include "core/SelectionFilter.h"

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_pick_mode_77r.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)
}  // namespace

void pickModeChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    using M = dn::SubDMode;
    unsigned filter = dn::kFilterAll;
    bool box = false;
    int menus = 0;
    QStatusBar bar;
    bar.setSizeGripEnabled(false);
    PickModeSwitch* sw = nullptr;
    PickModeSwitch::Hooks h;
    h.choose = [&](M m) {
        filter = dn::subdModeFilter(m, filter);
        sw->showState(filter, box);
    };
    h.boxOff = [&] {
        box = false;
        sw->showState(filter, box);
    };
    h.faceMenu = [&](const QPoint&) { ++menus; };
    sw = new PickModeSwitch(h, &bar);
    bar.insertWidget(0, sw);
    auto* rest = new QLabel(QStringLiteral("CPlane x 0.00 y 0.00 z 0.00"), &bar);
    bar.addWidget(rest);
    auto* readout = new QLabel(&bar);
    bar.addWidget(readout, 1);
    bar.resize(1000, 26);
    bar.show();
    QApplication::processEvents();
    auto on = [&] {
        QString s;
        for (M m : {M::Object, M::Vertex, M::Edge, M::Face})
            if (sw->button(m)->isChecked()) s += QString::number(int(m));
        return s;
    };

    // All four shown with names, Object on, icons of their own, the keys in the tooltips.
    CHECK(sw->isVisible() && sw->names() == PickModeSwitch::Names::All && on() == u"0");
    for (int i = 0; i < 4; ++i) {
        QToolButton* b = sw->button(M(i));
        CHECK(b->isVisible() && b->toolButtonStyle() == Qt::ToolButtonTextBesideIcon && !b->text().isEmpty());
        CHECK(b->toolTip().contains(QStringLiteral("key %1").arg(i)));
        CHECK(b->geometry().right() <= sw->width() && b->geometry().bottom() <= sw->height());
    }
    for (const char* id : {"edit.pick_object", "edit.pick_point", "edit.pick_edge", "edit.pick_face", "edit.box_select_mode"})
        CHECK(PlaceholderIcon::hasArtwork(QLatin1String(id)));
    CHECK(sw->button(M::Face)->toolTip().contains(u"Boolean") && sw->button(M::Vertex)->toolTip().contains(u"SolidPtOn"));

    // Clicks choose; a click on the one that is on leaves it on.
    sw->button(M::Face)->click();
    CHECK(filter == dn::SelectSubDFaces && on() == u"3");
    sw->button(M::Face)->click();
    CHECK(filter == dn::SelectSubDFaces && on() == u"3");
    sw->button(M::Edge)->click();
    CHECK(filter == dn::SelectSubDEdges && on() == u"2");
    sw->button(M::Object)->click();
    CHECK(filter == dn::kFilterAll && on() == u"0");
    // Set elsewhere (a key, a command, the Selection Filter panel): shown.
    sw->showState(dn::SelectSubDVertices, false);
    CHECK(on() == u"1");
    sw->showState(dn::SelectSubDEdges | dn::SelectSubDFaces, false);
    CHECK(on() == u"23");
    sw->showState(dn::SelectCurves | dn::SelectSubDFaces, false);
    CHECK(on() == u"0");
    sw->showState(0, false);
    CHECK(on().isEmpty());

    // Boolean=Auto | None: a right click on Face.
    emit sw->button(M::Face)->customContextMenuRequested(QPoint(3, 3));
    CHECK(menus == 1);

    // Box select mode: its mark only while on, a click turns it off.
    CHECK(sw->boxMark()->isHidden());
    box = true;
    sw->showState(filter = dn::SelectSubDFaces, box);
    QApplication::processEvents();
    CHECK(!sw->boxMark()->isHidden() && sw->boxMark()->geometry().right() <= sw->width());
    sw->boxMark()->click();
    CHECK(!box && sw->boxMark()->isHidden() && on() == u"3");
    QApplication::processEvents();

    // Narrow: the active name alone, then icons alone; the buttons inside the switch at every width.
    const int full = sw->sizeHint().width(), least = sw->minimumSizeHint().width();
    CHECK(least < full && least <= 80);
    bool sawActive = false;
    for (int w = bar.width(); w > bar.minimumSizeHint().width(); w -= 10) {
        bar.resize(w, 26);
        QApplication::processEvents();
        CHECK(bar.width() == w);
        for (QToolButton* b : sw->shownButtons()) CHECK(b->geometry().right() < sw->width() + 1);
        CHECK(sw->geometry().right() < rest->geometry().left() + 1);
        if (sw->names() == PickModeSwitch::Names::Active) {
            sawActive = true;
            CHECK(sw->button(M::Face)->toolButtonStyle() == Qt::ToolButtonTextBesideIcon);
            CHECK(sw->button(M::Edge)->toolButtonStyle() == Qt::ToolButtonIconOnly);
        }
    }
    CHECK(sawActive && sw->names() == PickModeSwitch::Names::None);
    for (QToolButton* b : sw->shownButtons()) CHECK(b->toolButtonStyle() == Qt::ToolButtonIconOnly);
    // The mode changing moves nothing: the names' width does not hang on which one is on.
    bar.resize(1000, 26);
    QApplication::processEvents();
    const QRect was = sw->geometry();
    sw->showState(dn::kFilterAll, false);
    QApplication::processEvents();
    CHECK(sw->geometry() == was);

    if (const char* file = std::getenv("DNURBS_77R_SHOT"); file && *file) {
        QPixmap out(520, 8 * 34);
        out.fill(Qt::white);
        QPainter p(&out);
        int y = 4;
        for (int w : {500, 330})
            for (unsigned f : {dn::kFilterAll, unsigned(dn::SelectSubDVertices), unsigned(dn::SelectSubDEdges), unsigned(dn::SelectSubDFaces)}) {
                bar.resize(w, 26);
                sw->showState(f, f == dn::SelectSubDFaces);
                QApplication::processEvents();
                p.drawPixmap(4, y, bar.grab());
                y += 34;
            }
        p.end();
        out.save(QString::fromLocal8Bit(file));
    }
}

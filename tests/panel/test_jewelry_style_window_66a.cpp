// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66A (docs/commands/batch66_jewelry_language.md "66A"): the Jewelry window builds nothing to browse. Eight ticked
// types and styles show their ready-made pictures at once (the time is printed; well under a second), each fresh for its
// entry; the at-most-8 rule and the remembered ticks; search in either language; the picked one's weight, carats,
// criteria and the production checks' slot; the piece list follows a type; Preview on the selected ring makes the picked
// one on a thread with progress and Cancel, the window answering all the while, its picture replacing the ready-made
// one; Build hands over the picked entry and piece. Called from the panel tests' main (tests/test_layers_panel.cpp);
// DNURBS_PANEL_66A=1 runs only these; DNURBS_PANEL_66A_SHOT=path keeps a picture of the window.
#include <QApplication>
#include <QComboBox>
#include <QElapsedTimer>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QTreeWidget>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>

#include "JewelryStyleWindow.h"
#include "panel_wait.h"  // card 56A
#include "../timing.h"

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_jewelry_style_window_66a.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

bool pump(const std::function<bool()>& done, int ms, qint64* longest = nullptr)
{
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < ms) {
        QElapsedTimer one;
        one.start();
        QApplication::processEvents(QEventLoop::AllEvents, 10);
        if (longest) *longest = std::max(*longest, one.elapsed());
    }
    QApplication::processEvents();
    return done();
}
}  // namespace

void jewelryStyleWindowChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    QSettings().remove(QStringLiteral("jewelryStyles"));
    int builds = 0, ringCalls = 0;
    std::string built, builtPiece;
    bool haveRing = true;
    JewelryStyleWindow::Hooks h;
    h.ring = [&] {
        ++ringCalls;
        JewelryStyleWindow::Ring r;
        if (haveRing) {
            r.circle = ON_Circle(ON_Plane(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::YAxis), 0.5 * 18.95);  // US 9
            r.what = QStringLiteral("a US 9 ring circle");
        } else {
            r.error = QStringLiteral("no ring circle selected");
        }
        return r;
    };
    h.build = [&](const std::string& id, const std::string& piece) {
        ++builds;
        built = id;
        builtPiece = piece;
        return QStringLiteral("built %1 %2").arg(QString::fromStdString(id), QString::fromStdString(piece));
    };
    const std::vector<std::string> eight = {"art-deco", "edwardian", "retro", "art-nouveau", "victorian", "filigree", "halo", "drop"};
    {
        QElapsedTimer open;
        open.start();
        JewelryStyleWindow w(nullptr, h);
        w.resize(1240, 820);
        w.show();
        w.showEntries(eight);
        QApplication::processEvents();
        const qint64 openMs = open.elapsed();
        std::printf("  66A: the Jewelry window opened with 8 entries in %lld ms (ready-made pictures)\n", (long long)openMs);
        CHECK(openMs < testing::loadScaled(1000));
        CHECK(w.ticked().size() == 8);
        CHECK(w.picturesShown() == 8);
        for (const std::string& id : eight) CHECK(w.shownAs(id) == u"ready");
        CHECK(ringCalls == 0);  // nothing made to browse
        pump([] { return false; }, 200);
        if (QScrollArea* sc = w.findChild<QScrollArea*>(QStringLiteral("jewelryBoardScroll"))) CHECK(w.board().width() / w.board().devicePixelRatio() <= sc->viewport()->width());
        if (const char* shot = std::getenv("DNURBS_PANEL_66A_SHOT"); shot && *shot) w.grab().save(QString::fromLocal8Bit(shot));
        CHECK(!w.board().isNull() && w.board().width() > 600);
        CHECK(w.status().contains(QStringLiteral("8 side by side")));
        CHECK(w.entryCount() >= 20);
        // At most 8.
        QTreeWidget* tree = w.findChild<QTreeWidget*>(QStringLiteral("jewelryTree"));
        QTreeWidgetItem* more = nullptr;
        for (QTreeWidgetItemIterator it(tree); *it; ++it)
            if ((*it)->data(0, Qt::UserRole).toString() == u"granulation") more = *it;
        CHECK(more != nullptr);
        if (more) {
            more->setCheckState(0, Qt::Checked);
            CHECK(w.ticked().size() == 8 && more->checkState(0) == Qt::Unchecked && w.status().contains(QStringLiteral("At most 8")));
        }
        CHECK(QSettings().value(QStringLiteral("jewelryStyles/ticked")).toStringList().size() == 8);
        // Search in Chinese and by an alias.
        for (const char* word : {"花丝", "deco", "群镶"}) {
            w.setFilter(QString::fromUtf8(word));
            int shown = 0;
            for (QTreeWidgetItemIterator it(tree); *it; ++it)
                if (!(*it)->isHidden() && !(*it)->data(0, Qt::UserRole).toString().isEmpty()) ++shown;
            CHECK(shown >= 1);
        }
        w.setFilter(QString());
        // The picked one: how it differs, its weight and carats, the production checks' place.
        CHECK(w.pick("art-deco"));
        CHECK(w.infoText().contains(QStringLiteral("against edwardian")));
        CHECK(w.infoText().contains(QStringLiteral(" ct")) && w.infoText().contains(QStringLiteral(" g")));
        CHECK(w.infoText().contains(QStringLiteral("66E")));
        // A type: the piece follows it.
        CHECK(w.pick("drop"));
        CHECK(w.piece() == "earrings");
        QPushButton* pv = w.findChild<QPushButton*>(QStringLiteral("jewelryPreview"));
        CHECK(pv && !pv->isEnabled());  // not a ring
        // Build: the picked entry and piece handed over.
        w.buildCurrent();
        CHECK(builds == 1 && built == "drop" && builtPiece == "earrings");
        CHECK(w.pick("filigree"));
        w.setPiece("pendant");
        w.buildCurrent();
        CHECK(builds == 2 && built == "filigree" && builtPiece == "pendant");
        // A smaller window: drawn again to fit.
        w.resize(900, 560);
        QApplication::processEvents();
        CHECK(w.picturesShown() == 8 && !w.board().isNull());
        w.resize(1240, 820);
        QApplication::processEvents();
        // No ring selected: said, nothing started.
        haveRing = false;
        CHECK(w.pick("art-deco"));
        w.previewCurrent();
        CHECK(!w.previewRunning() && w.status().contains(QStringLiteral("no ring circle")));
        haveRing = true;
        // Preview on the selected ring: off the UI thread, Cancel at once.
        CHECK(panelwait::cpuMsOf([&] { w.previewCurrent(); }) < 300);  // card 56A: the window's own work, not the wall
        CHECK(w.previewRunning());
        w.cancelPreview();
        CHECK(!w.previewRunning() && w.status().contains(QStringLiteral("Cancelled")));
        CHECK(w.shownAs("art-deco") == u"ready");
        w.previewCurrent();
        const panelwait::Result run = panelwait::until([&] { return !w.previewRunning(); });
        CHECK(run.done);
        std::printf("  66A: a preview on the ring ran with the window answering (longest pause %lld ms, %.0f ms of its own work)\n",
                    (long long)run.longestWallMs, run.longestCpuMs);
        CHECK(run.longestCpuMs < 500);
        CHECK(w.shownAs("art-deco") == u"live" && w.picturesShown() == 8);
        CHECK(w.status().contains(QStringLiteral("nothing was added")));
        CHECK(builds == 2);
        // A preview under way when the window closes: the window waits for its thread.
        CHECK(w.pick("retro"));
        w.previewCurrent();
        CHECK(w.previewRunning());
    }
    CHECK(builds == 2);
    {
        JewelryStyleWindow w(nullptr, h);
        w.showEntries({});  // the ones ticked last
        CHECK(w.ticked().size() == 8);
        CHECK(w.shownAs("no-such-entry") == u"none");
    }
}

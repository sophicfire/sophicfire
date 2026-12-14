// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 65A (docs/commands/batch65_arch_style_quality.md "65A"): the Architectural style window builds nothing to browse.
// Eight ticked styles show their ready-made pictures at once (the time is printed; well under a second), each fresh for
// its style; the at-most-8 rule and the remembered ticks; Preview on my masses builds the picked style on a thread with
// progress and Cancel, the window answering all the while, its picture replacing the ready-made one; Build hands over the
// picked style. DNURBS_PANEL_65A_BEFORE=1 also times what the window did before (the 8 styles built on the UI thread).
// Called from the panel tests' main (tests/test_layers_panel.cpp); DNURBS_PANEL_65A=1 runs only these.
#include <QApplication>
#include <QElapsedTimer>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QTreeWidget>

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "ArchStyleWindow.h"
#include "panel_wait.h"  // card 56A
#include "DiagramPaint.h"
#include "core/Document.h"
#include "core/arch/ArchPreviews.h"
#include "core/arch/StyleSheet.h"
#include "../timing.h"

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_arch_style_window_65a.cpp line %d: %s\n", line, what);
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

void archStyleWindowChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    QSettings().remove(QStringLiteral("archStyles"));
    int builds = 0;
    std::string built;
    int massCalls = 0;
    ArchStyleWindow::Hooks h;
    h.masses = [&] {
        ++massCalls;
        ArchStyleWindow::Masses m;
        m.list = {dn::arch::previews::testMass("house", 1000)};
        m.unitsPerMetre = 1000;
        m.what = QStringLiteral("the test house");
        return m;
    };
    h.build = [&](const std::string& id) {
        ++builds;
        built = id;
        return QStringLiteral("built %1").arg(QString::fromStdString(id));
    };
    h.selectionKey = [] { return QString(); };
    const std::vector<std::string> eight = {"wang-shu", "li-xiaodong", "dong-gong", "tadao-ando", "kengo-kuma", "peter-zumthor", "le-corbusier", "zaha-hadid"};

    if (const char* before = std::getenv("DNURBS_PANEL_65A_BEFORE"); before && *before) {
        // What the window did before: the eight styles built on the slab and drawn, on the UI thread.
        QElapsedTimer t;
        t.start();
        std::vector<std::shared_ptr<const ON_Geometry>> masses = {dn::arch::previews::testMass("slab", 1000)};
        dn::arch::style::SheetResult sr;
        std::string why;
        dn::Document doc;  // a millimetre model, as the window's
        dn::arch::style::styleSheet(masses, eight, &doc, sr, why, "simple");
        dn::DiagramRequest rq;
        rq.steps = sr.steps;
        rq.metersPerUnit = 0.001;
        rq.style = &dn::arch::style::sheetDiagramStyle();
        const QImage img = diagramImage(dn::buildDiagram(rq), 1.0);
        std::printf("  65A: before, 8 styles built and drawn on the UI thread: %lld ms (simple detail, %d tiles)\n", (long long)t.elapsed(), int(sr.steps.size()));
        CHECK(!img.isNull());
    }
    {
        QElapsedTimer open;
        open.start();
        ArchStyleWindow w(nullptr, h);
        w.resize(1240, 820);
        w.show();
        w.showStyles(eight);
        QApplication::processEvents();
        const qint64 openMs = open.elapsed();
        std::printf("  65A: the Architectural style window opened with 8 styles in %lld ms (ready-made pictures)\n", (long long)openMs);
        CHECK(openMs < testing::loadScaled(1000));
        CHECK(w.ticked().size() == 8);
        CHECK(w.picturesShown() == 8);
        for (const std::string& id : eight) CHECK(w.shownAs(id) == u"ready");
        // nothing built to browse; card 65E-1: a picked style with a typology only looks at the masses' boxes for the
        // Keep warning (65C), once at most
        CHECK(massCalls <= 1);
        pump([] { return false; }, 200);  // the layout settled
        // The board fits the area: no sideways scrolling.
        if (QScrollArea* sc = w.findChild<QScrollArea*>()) CHECK(w.board().width() / w.board().devicePixelRatio() <= sc->viewport()->width());
        if (const char* shot = std::getenv("DNURBS_PANEL_65A_SHOT"); shot && *shot) w.grab().save(QString::fromLocal8Bit(shot));  // a look at it
        CHECK(!w.board().isNull() && w.board().width() > 600);
        CHECK(w.status().contains(QStringLiteral("8 styles")));
        CHECK(w.styleCount() >= 220);  // the library less neutral
        // At most 8: the ninth tick is taken back and said.
        QTreeWidget* tree = w.findChild<QTreeWidget*>(QStringLiteral("archStyleTree"));
        QTreeWidgetItem* more = nullptr;
        for (QTreeWidgetItemIterator it(tree); *it; ++it)
            if ((*it)->data(0, Qt::UserRole).toString() == u"louis-kahn") more = *it;
        CHECK(more != nullptr);
        if (more) {
            more->setCheckState(0, Qt::Checked);
            CHECK(w.ticked().size() == 8 && more->checkState(0) == Qt::Unchecked && w.status().contains(QStringLiteral("At most 8")));
        }
        CHECK(QSettings().value(QStringLiteral("archStyles/ticked")).toStringList().size() == 8);
        // Search still finds by architect and in Chinese.
        w.setFilter(QStringLiteral("安藤"));
        int shown = 0;
        for (QTreeWidgetItemIterator it(tree); *it; ++it)
            if (!(*it)->isHidden() && !(*it)->data(0, Qt::UserRole).toString().isEmpty()) ++shown;
        CHECK(shown >= 1);
        w.setFilter(QString());
        // A smaller window: the board drawn again to fit.
        w.resize(900, 560);
        QApplication::processEvents();
        CHECK(w.picturesShown() == 8 && !w.board().isNull());
        w.resize(1240, 820);
        QApplication::processEvents();

        // Preview on my masses: off the UI thread, said, Cancel at once.
        CHECK(w.pick("tadao-ando"));
        const int callsBefore = massCalls;  // the pick's type warning may have looked at the masses (card 65E-1)
        CHECK(panelwait::cpuMsOf([&] { w.previewCurrent(); }) < 300);  // card 56A: the window's own work, not the wall
        CHECK(w.previewRunning() && massCalls > callsBefore);  // the preview took the masses
        w.cancelPreview();
        CHECK(!w.previewRunning() && w.status().contains(QStringLiteral("Cancelled")));
        CHECK(w.shownAs("tadao-ando") == u"ready");
        // To the end: the window answering all the while; its picture replaces the ready-made one.
        w.previewCurrent();
        const panelwait::Result run = panelwait::until([&] { return !w.previewRunning(); });
        CHECK(run.done);
        std::printf("  65A: a preview on the masses ran with the window answering (longest pause %lld ms, %.0f ms of its own work)\n",
                    (long long)run.longestWallMs, run.longestCpuMs);
        CHECK(run.longestCpuMs < 500);
        CHECK(w.shownAs("tadao-ando") == u"live" && w.picturesShown() == 8);
        CHECK(w.status().contains(QStringLiteral("nothing was added")));
        CHECK(builds == 0);
        // Build: the picked style handed over.
        w.buildCurrent();
        CHECK(builds == 1 && built == "tadao-ando" && w.status() == QStringLiteral("built tadao-ando"));
        QPushButton* b = w.findChild<QPushButton*>(QStringLiteral("archStyleBuild"));
        CHECK(b && b->isEnabled() && b->text().contains(QStringLiteral("Tadao")));
        // A preview under way when the window closes: the window waits for its thread (no crash, nothing built).
        CHECK(w.pick("le-corbusier"));
        w.previewCurrent();
        CHECK(w.previewRunning());
    }
    CHECK(builds == 1);
    // An own style (no ready-made picture) says so.
    {
        ArchStyleWindow w(nullptr, h);
        w.showStyles({"classical"});
        CHECK(w.shownAs("classical") == u"ready");
        CHECK(w.shownAs("no-such-style") == u"none");
    }
}

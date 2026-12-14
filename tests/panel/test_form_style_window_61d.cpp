// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 61D (docs/commands/batch61_form_styles.md "61D" item 7): the Form language window. Its groups (hard surface,
// organic hard surface, sculpture, designers, sculptors, and my own when there are some), the search in either language
// and by person, at most 8 ticked and the ticks remembered (QSettings), the test shape chosen, Build handing over the
// picked language.
// Card 61E: browsing runs nothing. The ticked languages show at once from their ready-made pictures (8 in well under a
// second; the time is printed), a click shows one big with its description, the pictures always fit the area with their
// labels (not cut off at the bottom); Preview on my object and Build run on a thread of their own with progress and
// Cancel, the window answering all the while, and Build hands the finished run to the model. DNURBS_PANEL_61E_BEFORE=1
// also times what the window did before (every ticked language made and drawn in turn on the UI thread).
// Called from the panel tests' main (tests/test_layers_panel.cpp); DNURBS_PANEL_61D=1 runs only these.
#include <QApplication>
#include <QElapsedTimer>
#include <QPushButton>
#include <QSettings>
#include <QTreeWidget>

#include <algorithm>
#include <atomic>
#include <cstdio>

#include "DiagramPaint.h"
#include "panel_wait.h"  // card 56A
#include "FormStyleWindow.h"
#include "core/PausedDomains.h"
#include "core/Document.h"
#include "core/FormPreviews.h"
#include "core/FormSheet.h"
#include "core/FormStyle.h"
#include "core/FormStyleOwn.h"
#include "core/nodes/Json.h"
#include "../timing.h"

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_form_style_window_61d.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

// Events handled until `done` or `ms` pass; the longest any one round of events took (the window answering).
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

bool inside(const QRect& r, const QRect& area) { return area.contains(r.topLeft()) && area.contains(r.bottomRight()); }
}  // namespace

void formStyleWindowChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    QSettings().remove(QStringLiteral("formStyles"));

    int applied = 0;
    std::string appliedId;
    int appliedSteps = -1;
    FormStyleWindow::Hooks h;
    h.target = [](int shape) {
        static const char* names[] = {"box", "box", "cylinder", "blob", "tube"};
        FormStyleWindow::Target t;
        t.shape = dn::form::testShape(names[std::clamp(shape, 0, 4)]);
        t.what = QStringLiteral("the test %1").arg(QString::fromLatin1(names[std::clamp(shape, 0, 4)]));
        return t;
    };
    h.apply = [&](const std::string& id, int, const FormStyleWindow::Target&, const dn::form::LanguageRun& run) {
        ++applied;
        appliedId = id;
        appliedSteps = run.done;
        return QStringLiteral("built %1").arg(QString::fromStdString(id));
    };
    const std::vector<std::string> eight = {"restrained-industrial", "consumer-unibody", "military-heavy", "scifi-panelling",
                                            "brutalist-hard-surface", "biomechanical", "dieter-rams", "streamline"};  // card 58E: automotive-surface hidden
    {
        // Opening with 8 ticked: the pictures only.
        QElapsedTimer open;
        open.start();
        FormStyleWindow w(nullptr, h);
        w.resize(1240, 820);
        w.show();
        w.showLanguages(eight);
        QApplication::processEvents();
        const qint64 openMs = open.elapsed();
        std::printf("  61E: the Form language window opened with 8 languages in %lld ms (pictures only)\n", (long long)openMs);
        CHECK(openMs < testing::loadScaled(1500));
        CHECK(w.ticked().size() == 8 && w.comparing());
        const auto rs = w.rows();
        CHECK(rs.size() == 8);
        int pictures = 0;
        for (const auto& r : rs) pictures += !r.picture.isNull() && r.made && !r.live && !r.stale;
        CHECK(pictures == 8);
        for (const auto& r : rs) CHECK(r.total >= 3 && r.steps >= 1);
        CHECK(!w.running());
        // Each picture inside the area, whole (its title and caption are in its band: nothing cut off).
        const auto rects = w.pictureRects();
        CHECK(rects.size() == 8);
        for (const QRect& r : rects) CHECK(inside(r, w.board()->rect()) && std::abs(double(r.width()) / r.height() - 310.0 / 300.0) < 0.02);

        // The groups, in order; every library language but neutral listed once.
        const QStringList groups = w.groupTitles();
        CHECK(groups.size() == 5);
        CHECK(groups.size() == 5 && groups[0].startsWith(QStringLiteral("Hard surface")) && groups[3].startsWith(QStringLiteral("Designers")) &&
              groups[4].startsWith(QStringLiteral("Sculptors")));
        // Card 58E: the dropped domains' languages (automotive-surface, syd-mead, ergonomic-sport) are not listed.
        int hidden = 0;
        for (const std::string& id : dn::style::forms().libraryIds()) hidden += dn::paused::formStyleHiddenInUi(id) != nullptr;
        CHECK(hidden == 3);
        CHECK(w.languageCount() == int(dn::style::forms().libraryIds().size()) - 1 - hidden);
        const auto designers = w.idsInGroup(QStringLiteral("designer")), sculptors = w.idsInGroup(QStringLiteral("sculptor"));
        CHECK(designers.size() == 6 && sculptors.size() == 4);
        CHECK(std::find(designers.begin(), designers.end(), "syd-mead") == designers.end());
        for (const char* gone : {"automotive-surface", "syd-mead", "ergonomic-sport"}) {
            w.setFilter(QString::fromLatin1(gone));
            CHECK(w.visibleCount() == 0);
        }
        w.setFilter(QString());
        CHECK(std::find(designers.begin(), designers.end(), "dieter-rams") != designers.end());
        CHECK(std::find(sculptors.begin(), sculptors.end(), "henry-moore") != sculptors.end());
        // Search: by a person, in Chinese, then all again.
        w.setFilter(QStringLiteral("serra"));
        CHECK(w.visibleCount() == 1);
        w.setFilter(QStringLiteral("流线"));
        CHECK(w.visibleCount() >= 1);
        w.setFilter(QString());
        CHECK(w.visibleCount() == w.languageCount());
        // At most 8: the ninth tick is taken back and said.
        QTreeWidget* tree = w.findChild<QTreeWidget*>(QStringLiteral("formStyleTree"));
        QTreeWidgetItem* more = nullptr;
        for (QTreeWidgetItemIterator it(tree); *it; ++it)
            if ((*it)->data(0, Qt::UserRole).toString() == u"henry-moore") more = *it;
        CHECK(more != nullptr);
        if (more) {
            more->setCheckState(0, Qt::Checked);
            CHECK(w.ticked().size() == 8 && more->checkState(0) == Qt::Unchecked && w.status().contains(QStringLiteral("At most 8")));
        }
        const QStringList remembered = QSettings().value(QStringLiteral("formStyles/ticked")).toStringList();
        CHECK(remembered.size() == 8 && remembered.contains(QStringLiteral("streamline")));

        // A click shows one big, with its description; the picture fits the area whole, also in a small window (the
        // user's report: with one shown, its name label was cut off at the bottom).
        CHECK(w.pick("brutalist-hard-surface"));
        CHECK(!w.comparing() && w.shownBig() == "brutalist-hard-surface");
        for (const QSize& sz : {QSize(1240, 820), QSize(900, 560), QSize(1400, 600)}) {
            w.resize(sz);
            QApplication::processEvents();
            const auto big = w.pictureRects();
            CHECK(big.size() == 1);
            if (big.size() == 1) {
                CHECK(inside(big[0], w.board()->rect()));
                CHECK(std::abs(double(big[0].width()) / big[0].height() - 310.0 / 300.0) < 0.02);
                CHECK(big[0].height() > 150);
            }
            QWidget* desc = w.board()->findChild<QWidget*>(QStringLiteral("formStyleDescription"));
            CHECK(desc && desc->isVisible() && inside(desc->geometry(), w.board()->rect()));
        }
        // One ticked alone: the same.
        w.showLanguages({"biomechanical"});
        QApplication::processEvents();
        CHECK(w.comparing() && w.rows().size() == 1 && w.pictureRects().size() == 1 && inside(w.pictureRects()[0], w.board()->rect()));
        w.resize(1240, 820);
        QApplication::processEvents();

        // Preview on my object: off the UI thread, its progress said, Cancel at once; nothing applied.
        w.setShape(1);
        CHECK(w.pick("biomechanical"));
        // Card 56A: the window's own thread is timed (its CPU time), not the wall: a loaded machine does not count.
        CHECK(panelwait::cpuMsOf([&] { w.previewCurrent(); }) < 300);
        CHECK(w.running());
        const panelwait::Result firstStep = panelwait::until([&] { return w.progressText().contains(QStringLiteral("step")); }, [&] { return w.running(); });
        CHECK(firstStep.done);
        CHECK(firstStep.longestCpuMs < 500);
        w.cancelRun();
        CHECK(!w.running() && w.status().contains(QStringLiteral("Cancelled")));
        pump([] { return false; }, 300);
        CHECK(applied == 0);
        CHECK(w.rows().size() == 1 && !w.rows()[0].live);
        // A preview made to the end: shown big, marked as made just now; still nothing applied.
        w.previewCurrent();
        const panelwait::Result run = panelwait::until([&] { return !w.running(); });
        CHECK(run.done);
        std::printf("  61E: a preview on the object ran with the window answering (longest pause %lld ms, %.0f ms of its own work)\n",
                    (long long)run.longestWallMs, run.longestCpuMs);
        CHECK(run.longestCpuMs < 500);
        CHECK(w.rows().size() == 1 && w.rows()[0].live && !w.rows()[0].picture.isNull());
        CHECK(applied == 0 && w.status().contains(QStringLiteral("nothing was added")));
        // Build: the same, then the finished run handed to the model.
        CHECK(w.pick("pierced-mass"));
        w.setShape(3);
        w.buildCurrent();
        CHECK(w.running());
        CHECK(panelwait::until([&] { return !w.running(); }).done);  // card 56A: to its end
        CHECK(applied == 1 && appliedId == "pierced-mass" && appliedSteps >= 1 && w.status() == QStringLiteral("built pierced-mass"));
        CHECK(QSettings().value(QStringLiteral("formStyles/shape")).toInt() == 3);
        QPushButton* b = w.findChild<QPushButton*>(QStringLiteral("formStyleBuild"));
        CHECK(b && b->isEnabled() && b->text().contains(QStringLiteral("Pierced")));
        // A run under way when the window closes: stopped, nothing applied.
        w.buildCurrent();
        CHECK(w.running());
    }
    CHECK(applied == 1);
    // A new window takes the remembered ticks.
    {
        FormStyleWindow w(nullptr, h);
        w.showLanguages({});
        CHECK(w.ticked().size() == 1);
        // An own language shows under My form languages, without a ready-made picture (said so).
        dn::Document doc;
        std::string why;
        CHECK(dn::form::own::putInDocument(doc, *dn::json::parse(R"({"id": "panel-own", "parent": "streamline", "about": {"name": "Panel own", "name_zh": "面板测试"}})"), why));
        FormStyleWindow w2(nullptr, h);
        CHECK(w2.groupTitles().size() == 6 && w2.groupTitles().last().startsWith(QStringLiteral("My form languages")));
        CHECK(w2.idsInGroup(QStringLiteral("own")) == std::vector<std::string>{"panel-own"});
        w2.showLanguages({"panel-own"});
        CHECK(w2.rows().size() == 1 && w2.rows()[0].picture.isNull() && w2.rows()[0].why.contains(QStringLiteral("Preview on my object")));
        doc.undo();
        dn::form::own::syncDocument(doc);
    }
    // Card FORMUSE: the preview set: each language on four bases (box, tube, blob, a SectionCage shell). The switch shows
    // the set chosen for the ticked ones; one shown big has the whole set as a strip under it, a click on the strip
    // switching the set. Pictures only: nothing is run.
    {
        QSettings().remove(QStringLiteral("formStyles"));
        FormStyleWindow w(nullptr, h);
        w.resize(1240, 820);
        w.show();
        const std::vector<std::string> four = {"restrained-industrial", "biomechanical", "scifi-panelling", "organic-essentialism"};
        w.showLanguages(four);
        QApplication::processEvents();
        CHECK(FormStyleWindow::previewSetCount() == 4 && w.previewSet() == 0);
        QElapsedTimer t;
        t.start();
        for (int set = 1; set < FormStyleWindow::previewSetCount(); ++set) {
            w.setPreviewSet(set);
            QApplication::processEvents();
            const auto rs = w.rows();
            int pics = 0;
            for (const auto& r : rs) pics += !r.picture.isNull() && r.made;
            CHECK(rs.size() == 4 && pics == 4);
            // Not the box's pictures: the set's own.
            CHECK(!rs.empty() && rs[0].picture.size() != QSize(620, 600));
        }
        std::printf("  FORMUSE: switching the preview set three times (4 languages) took %lld ms\n", (long long)t.elapsed());
        CHECK(t.elapsed() < testing::loadScaled(1500));
        CHECK(w.findChild<QPushButton*>(QStringLiteral("formStyleSet3")) != nullptr);
        CHECK(w.stripRows().empty());  // comparing: no strip
        CHECK(w.pick("biomechanical"));
        QApplication::processEvents();
        const auto strip = w.stripRows();
        CHECK(strip.size() == 4);
        int stripPics = 0;
        for (const auto& r : strip) stripPics += !r.picture.isNull();
        CHECK(stripPics == 4);
        w.setPreviewSet(0);
        QApplication::processEvents();
        CHECK(w.rows().size() == 1 && w.rows()[0].picture.size() == QSize(620, 600));
        CHECK(!w.running());
        QSettings().remove(QStringLiteral("formStyles"));
    }
    // Before 61E (timed on request): every ticked language made on the test box and the sheet drawn again after each,
    // one after another on the UI thread, as the window did (without OCCT here; the app's own fillets are slower).
    if (qEnvironmentVariableIsSet("DNURBS_PANEL_61E_BEFORE")) {
        QElapsedTimer t;
        t.start();
        const auto box = dn::form::testShape("box");
        std::vector<dn::DiagramStep> tiles;
        for (const std::string& id : eight) {
            const dn::form::LanguageRun r = dn::form::runLanguage(*box, id, 0.001, 10, 25);
            if (r.ok && r.result) tiles.push_back(dn::form::tileOf(r));
            dn::DiagramRequest rq;
            rq.steps = tiles;
            rq.style = &dn::form::formSheetStyle();
            rq.metersPerUnit = 0.001;
            const QImage img = diagramImage(dn::buildDiagram(rq), 2);
            (void)img;
        }
        std::printf("  61E: before, making and drawing the 8 languages in turn took %lld ms on the UI thread\n", (long long)t.elapsed());
    }
    QSettings().remove(QStringLiteral("formStyles"));
}

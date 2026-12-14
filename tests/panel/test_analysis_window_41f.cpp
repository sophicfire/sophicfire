// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 41F (docs/commands/diagram.md, section 11): the Analysis window with the real hidden graph behind it (the
// Environment pack loaded from the build), the model given through its hooks. Called from the panel tests' main
// (tests/test_layers_panel.cpp); DNURBS_PANEL_41F=1 runs only these.
#include <unistd.h>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QTableWidget>
#include <QThread>
#include <cstdio>
#include <filesystem>
#include <functional>

#include "AnalysisWindow.h"
#include "panel_wait.h"  // card 56A
#include "core/nodes/NativePacks.h"
#include "core/nodes/ScriptNode.h"

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_analysis_window_41f.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

std::shared_ptr<const ON_Geometry> box(double x0, double y0, double x1, double y1, double h)
{
    using P = ON_3dPoint;
    ON_3dPoint c[8] = {P(x0, y0, 0), P(x1, y0, 0), P(x1, y1, 0), P(x0, y1, 0), P(x0, y0, h), P(x1, y0, h), P(x1, y1, h), P(x0, y1, h)};
    return std::shared_ptr<const ON_Geometry>(ON_BrepBox(c));
}

// Until the window's run is over (at most `seconds`).
bool settle(AnalysisWindow& w, double seconds)
{
    QElapsedTimer t;
    t.start();
    while (w.running() && t.elapsed() < qint64(seconds * 1000)) {
        QApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(10);
    }
    return !w.running();
}

}  // namespace

void analysisWindowChecks(int& checks, int& failed)
{
    g_checks = &checks, g_failed = &failed;
    namespace fs = std::filesystem;
    const fs::path user = fs::temp_directory_path() / ("sf41f_panel_" + std::to_string(::getpid()));
    fs::create_directories(user);
    dn::nodes::setBuiltInNativePackFolders({DNURBS_ENV_PACK_DIR});
    dn::nodes::loadNodePacks(user.string(), {});

    // The model: buildings 1 and 2, surroundings 3; ids 1..3.
    std::vector<dn::ObjectId> selection{1, 2};
    int contextAsked = -1;
    dn::AnalysisSetup opened;
    int openedCount = 0;
    QStringList said;
    AnalysisWindow::Hooks h;
    h.setupFor = [&](const std::vector<dn::ObjectId>& b, int context, std::vector<dn::DiagramObject>* masses) {
        contextAsked = context;
        dn::AnalysisSetup s;
        s.quality = 1;
        for (const dn::ObjectId id : b) s.buildings.push_back(id == 1 ? box(10, 30, 62, 46, 24) : box(70, 12, 88, 30, 54));
        if (context == 1) s.context = {box(-38, 4, -14, 40, 15)};
        if (masses) {
            masses->clear();
            for (const auto& g : s.buildings) masses->push_back(dn::DiagramObject{g, {}, {}, {}, 0});
            for (const auto& g : s.context) masses->push_back(dn::DiagramObject{g, "context", {}, {}, 0});
        }
        return s;
    };
    h.selection = [&] { return selection; };
    h.countBuildings = [](const std::vector<dn::ObjectId>& ids) { return int(ids.size()); };
    h.selectedPoints = [] { return std::vector<ON_3dPoint>{ON_3dPoint(5, 5, 1.6)}; };
    h.openInNodeEditor = [&](const dn::AnalysisSetup& s) { opened = s, ++openedCount; };
    h.say = [&](const QString& t) { said << t; };
    // Card 44G: points picked in the model's views (the main window's pick mode, stood in for here).
    QStringList pickAsked;
    std::function<void(const std::vector<ON_3dPoint>&, bool)> pickDone;
    h.pickPoints = [&](const QString& what, std::function<void(const std::vector<ON_3dPoint>&, bool)> done) {
        pickAsked << what;
        pickDone = std::move(done);
    };
    dn::AnalysisSetup init;
    init.latitude = 39.9, init.longitude = 116.4, init.hour = 15;
    auto* w = new AnalysisWindow(nullptr, {QStringLiteral("Default"), QStringLiteral("Site::Blocks")}, init, {}, h);
    w->setAttribute(Qt::WA_DeleteOnClose, false);
    w->show();
    auto* buildings = w->findChild<QLabel*>(QStringLiteral("analysisBuildings"));
    CHECK(buildings && buildings->text().startsWith(QStringLiteral("none")));
    // Run with no buildings: it says to pick them, nothing runs.
    w->findChild<QPushButton*>(QStringLiteral("analysisRun"))->click();
    CHECK(!w->running() && w->status().contains(QStringLiteral("Select the buildings")));
    // Use Selected: two buildings.
    w->findChild<QPushButton*>(QStringLiteral("analysisUseSelected"))->click();
    CHECK(buildings && buildings->text() == QStringLiteral("2 buildings"));
    // The fields reach the setup.
    CHECK(std::abs(w->findChild<QDoubleSpinBox*>(QStringLiteral("analysisLatitude"))->value() - 39.9) < 1e-9);
    w->findChild<QDoubleSpinBox*>(QStringLiteral("analysisHour"))->setValue(10.5);
    w->findChild<QComboBox*>(QStringLiteral("analysisFieldKind"))->setCurrentIndex(1);
    auto* context = w->findChild<QComboBox*>(QStringLiteral("analysisContext"));
    CHECK(context && context->count() == 4 && context->currentIndex() == 1);
    dn::AnalysisSetup s = w->setupNow(nullptr);
    CHECK(std::abs(s.hour - 10.5) < 1e-9 && s.radiation && s.buildings.size() == 2 && s.context.size() == 1 && contextAsked == 1);
    w->findChild<QComboBox*>(QStringLiteral("analysisFieldKind"))->setCurrentIndex(0);
    w->findChild<QPushButton*>(QStringLiteral("analysisEyes"))->click();
    s = w->setupNow(nullptr);
    CHECK(s.eyes.size() == 1 && s.targets.empty());
    CHECK(w->findChild<QLabel*>(QStringLiteral("analysisSightPoints"))->text().startsWith(QStringLiteral("1 viewpoints")));
    // Run: four sheets, export on.
    w->findChild<QPushButton*>(QStringLiteral("analysisRun"))->click();
    CHECK(w->running());
    CHECK(!w->findChild<QPushButton*>(QStringLiteral("analysisRun"))->isEnabled() && w->findChild<QPushButton*>(QStringLiteral("analysisStop"))->isEnabled());
    CHECK(settle(*w, 90));
    std::printf("analysis window: %s\n", qPrintable(w->status()));
    CHECK(w->sheet().tiles.size() == 4);
    CHECK(w->status().startsWith(QStringLiteral("4 sheets in")) && w->status().contains(QStringLiteral("all good")));
    CHECK(w->findChild<QPushButton*>(QStringLiteral("analysisExportPNG"))->isEnabled());
    CHECK(w->findChild<QProgressBar*>(QStringLiteral("analysisProgress"))->value() == 1000);
    CHECK(!w->findChild<QLabel*>(QStringLiteral("analysisPicture"))->pixmap().isNull());
    CHECK(!said.isEmpty() && said.last().startsWith(QStringLiteral("Analysis: 4 sheets")));
    // The user, 2026-11-26: the plain heat maps too. "Drawn as" redraws the last results without computing again.
    {
        auto* look = w->findChild<QComboBox*>(QStringLiteral("analysisLook"));
        CHECK(look && look->count() == 2 && look->currentIndex() == 0);
        const size_t diagramItems = w->sheet().tiles.empty() ? 0 : w->sheet().tiles.front().items.size();
        look->setCurrentIndex(1);
        CHECK(!w->running() && w->sheet().tiles.size() == 4 && w->status().startsWith(QStringLiteral("4 heat maps in")));
        CHECK(!w->sheet().tiles.empty() && w->sheet().tiles.front().items.size() != diagramItems);
        CHECK(w->setupNow(nullptr).heatMap);
        look->setCurrentIndex(0);
        CHECK(w->status().startsWith(QStringLiteral("4 sheets in")) && w->status().contains(QStringLiteral("all good")));
        CHECK(!w->sheet().tiles.empty() && w->sheet().tiles.front().items.size() == diagramItems);
    }
    // Only wind on Fine, stopped soon after it starts.
    w->findChild<QCheckBox*>(QStringLiteral("analysisSun"))->setChecked(false);
    w->findChild<QCheckBox*>(QStringLiteral("analysisField"))->setChecked(false);
    w->findChild<QCheckBox*>(QStringLiteral("analysisSight"))->setChecked(false);
    w->findChild<QComboBox*>(QStringLiteral("analysisQuality"))->setCurrentIndex(2);
    w->run();
    QElapsedTimer t;
    t.start();
    while (w->running() && t.elapsed() < 400) QApplication::processEvents(QEventLoop::AllEvents, 20);
    w->findChild<QPushButton*>(QStringLiteral("analysisStop"))->click();
    CHECK(settle(*w, 30));
    CHECK(w->status() == QStringLiteral("Stopped."));
    CHECK(w->sheet().tiles.size() == 4);  // the last result stays
    // Nothing ticked: said plainly.
    w->findChild<QCheckBox*>(QStringLiteral("analysisWind"))->setChecked(false);
    w->run();
    CHECK(!w->running() && w->status().startsWith(QStringLiteral("Nothing to analyse")));
    // Open in Node Editor: the hook gets the setup.
    w->findChild<QPushButton*>(QStringLiteral("analysisOpenNodes"))->click();
    CHECK(openedCount == 1 && opened.buildings.size() == 2 && opened.quality == 3);
    // Card 42A: sunlight to the code alone: its two sheets and the table; a sheet's title set in the window.
    {
        w->findChild<QComboBox*>(QStringLiteral("analysisQuality"))->setCurrentIndex(0);
        w->findChild<QCheckBox*>(QStringLiteral("analysisSunlightCode"))->setChecked(true);
        w->run();
        CHECK(settle(*w, 60));
        std::printf("analysis window, sunlight to the code: %s\n", qPrintable(w->status()));
        CHECK(w->sheet().tiles.size() == 2 && w->status().contains(QStringLiteral("all good")));
        auto* table = w->findChild<QTableWidget*>(QStringLiteral("analysisSunlightTable"));
        CHECK(table && !table->isHidden() && table->rowCount() == 8 + 18);  // 24 m: 8 floors; 54 m: 18
        w->setSheetText("sunlight_code", "SUN CODE  试", "");
        CHECK(!w->sheet().tiles.empty() && w->sheet().tiles.front().title == "SUN CODE  试");
        const dn::AnalysisSetup t = w->setupNow(nullptr);
        CHECK(t.sunlightCode && t.titles.count("sunlight_code") && t.titles.at("sunlight_code") == "SUN CODE  试");
        w->findChild<QCheckBox*>(QStringLiteral("analysisSunlightCode"))->setChecked(false);
    }
    // Card 44G: Pick targets... hands over to the pick mode; the points picked come back; cancelled keeps the ones there.
    {
        auto* pick = w->findChild<QPushButton*>(QStringLiteral("analysisTargetsPick"));
        CHECK(pick && pick->isEnabled());
        if (pick) pick->click();
        CHECK(pickAsked.size() == 1 && bool(pickDone));
        if (pickDone) pickDone({ON_3dPoint(1, 2, 3), ON_3dPoint(4, 5, 6)}, true);
        CHECK(w->setupNow(nullptr).targets.size() == 2);
        CHECK(w->findChild<QLabel*>(QStringLiteral("analysisSightPoints"))->text().contains(QStringLiteral("2 targets")));
        if (pick) pick->click();
        if (pickDone) pickDone({ON_3dPoint(9, 9, 9)}, false);  // Esc: the two stay
        CHECK(w->setupNow(nullptr).targets.size() == 2);
        CHECK(w->findChild<QPushButton*>(QStringLiteral("analysisEyesPick")) != nullptr);
    }
    // Closing during a run stops it (the worker is waited for).
    w->findChild<QCheckBox*>(QStringLiteral("analysisWind"))->setChecked(true);
    w->run();
    CHECK(w->running());
    QElapsedTimer c;
    c.start();
    delete w;
    std::printf("analysis window: closed during a run in %lld ms\n", (long long)c.elapsed());
    CHECK(c.elapsed() < testing::loadScaled(10) * 1000);  // card 56A: a guard against a worker that is not stopped
    fs::remove_all(user);
}

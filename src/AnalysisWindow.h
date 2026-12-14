// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 41F (docs/commands/diagram.md, section 11): the Analysis window. Left: the buildings (Use Selected), the
// surroundings, which analyses, where / when / wind, sight points, Run / Stop and progress. Right: the sheets in the
// diagram grammar, Export SVG / PDF / PNG, Open in Node Editor. The model is reached only through hooks (MainWindow fills
// them; the panel tests give their own), so the window can be tried without the main window.

#include <QDialog>
#include <QImage>
#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core/AnalysisSetup.h"

class QCheckBox;
class QLineEdit;
class QTableWidget;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QTimer;

// The computation: the hidden graph run on a worker thread; the window (or MCP) reads its progress and result. Letting
// go of it stops the run and waits for its thread.
struct AnalysisJob {
    dn::AnalysisSetup setup;
    std::vector<dn::DiagramObject> masses;
    dn::nodes::Graph graph;
    dn::AnalysisGraph ag;
    std::atomic<bool> cancel{false}, done{false};
    std::atomic<double> progress{0};
    std::mutex m;
    std::string what, why;
    bool ok = false;
    double seconds = 0;
    std::thread thread;
    ~AnalysisJob();
    void start();
    std::string doing();  // what it is computing now (thread-safe)
};

class AnalysisWindow : public QDialog {
public:
    struct Hooks {
        // The setup for these buildings and surroundings (0 nothing, 1 every other mass shown, 2 + k layer k), with the
        // masses as the diagram draws them.
        std::function<dn::AnalysisSetup(const std::vector<dn::ObjectId>& buildings, int context, std::vector<dn::DiagramObject>* masses)> setupFor;
        std::function<std::vector<dn::ObjectId>()> selection;
        std::function<int(const std::vector<dn::ObjectId>&)> countBuildings;  // how many of them are masses
        std::function<std::vector<ON_3dPoint>()> selectedPoints;              // point objects (else objects' top middles)
        // Card 44G: points picked in the model's views (what: "viewpoints" / "targets"); done(points, false) when cancelled.
        std::function<void(const QString& what, std::function<void(const std::vector<ON_3dPoint>&, bool)> done)> pickPoints;
        std::function<void(const dn::AnalysisSetup&)> keep;                  // remember the settings for next time
        std::function<void(const dn::AnalysisSetup&)> openInNodeEditor;
        std::function<void(const QString&)> say;
    };
    // `layers`: the model's layer paths (the surroundings' choices after Nothing and Every other mass shown).
    AnalysisWindow(QWidget* parent, const QStringList& layers, const dn::AnalysisSetup& init, std::vector<dn::ObjectId> buildings, Hooks hooks);
    ~AnalysisWindow() override;

    // The setup the window's fields say now (masses: the drawing's, may be null).
    dn::AnalysisSetup setupNow(std::vector<dn::DiagramObject>* masses) const;
    void run();
    void stop();
    bool running() const { return bool(m_job); }
    const dn::DiagramSheet& sheet() const { return m_sheet; }
    QString status() const;

private:
    void finish();
    void tick();
    int countBuildings();
    void showSight();

    Hooks m_hooks;
    std::vector<dn::ObjectId> m_buildings;
    std::vector<ON_3dPoint> m_eyes, m_targets;
    std::shared_ptr<AnalysisJob> m_job;
    dn::DiagramSheet m_sheet;
    QLabel *m_buildingsLabel = nullptr, *m_sightLabel = nullptr, *m_status = nullptr, *m_picture = nullptr;
    QComboBox *m_context = nullptr, *m_fieldKind = nullptr, *m_quality = nullptr, *m_look = nullptr;
    // The last run's request: switching between the diagram and the heat maps redraws it without computing again.
    std::shared_ptr<dn::AnalysisRequest> m_request;
    double m_seconds = 0;
    std::string m_why;
    void draw();
    QCheckBox *m_sun = nullptr, *m_field = nullptr, *m_wind = nullptr, *m_sight = nullptr;
    QDoubleSpinBox *m_lat = nullptr, *m_lon = nullptr, *m_tz = nullptr, *m_hour = nullptr, *m_windDir = nullptr, *m_windSpeed = nullptr;
    QSpinBox *m_month = nullptr, *m_day = nullptr;
    QPushButton *m_runBtn = nullptr, *m_stopBtn = nullptr;
    std::vector<QPushButton*> m_exports;
    QProgressBar* m_bar = nullptr;
    QTimer* m_timer = nullptr;
    class QScrollArea* m_scroll = nullptr;
    QImage m_image;  // the sheets at 2x, shown fitted to the picture's width
    void fitPicture();
    // Card 42A: sunlight to the code, radiation on the buildings, the year's wind; the sheets' words; the sunlight table.
    QCheckBox *m_code = nullptr, *m_facade = nullptr, *m_annual = nullptr;
    QComboBox *m_codeDay = nullptr, *m_windDirs = nullptr, *m_sheetPick = nullptr;
    QDoubleSpinBox *m_codeHours = nullptr, *m_sill = nullptr, *m_floorH = nullptr, *m_spacing = nullptr;
    QLineEdit *m_windFreq = nullptr, *m_titleEdit = nullptr, *m_captionEdit = nullptr;
    QSpinBox* m_seed = nullptr;
    QTableWidget* m_table = nullptr;
    std::map<std::string, std::string> m_titles, m_captions;
    std::shared_ptr<dn::AnalysisExtras> m_extras;
    void fillTable();
    void pickSheet();

public:
    QTableWidget* sunlightTableWidget() const { return m_table; }
    // The sheet `kind`'s title and caption (empty: the default), redrawn at once when there are results.
    void setSheetText(const std::string& kind, const std::string& title, const std::string& caption);

protected:
    void resizeEvent(QResizeEvent* e) override;
};

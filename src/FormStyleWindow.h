// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 61D (docs/commands/batch61_form_styles.md "61D" item 7): the Form language window, the same design as the
// Architectural style window (ArchStyleWindow.h). Everything in one place, no command line:
//   - left, every form language (the library's and the user's and the document's own), grouped as hard surface, organic
//     hard surface, sculpture, designers, sculptors and my own, searched in either language by name, person or keyword;
//     ticked ones (at most 8, remembered) are compared side by side;
//   - one Build button: the language the row picked on the left, on the selected solid (the test shape added first when
//     none is selected), then the views zoomed to it.
// Card 61E (the user, 2026-12-01: "very slow loading"): browsing builds nothing. Each library language has a ready-made
// picture on the long test box (data/form_styles/previews, core/FormPreviews.h) with what its run gave (style_fit, steps,
// gaps); the window shows those at once: the ticked ones side by side, the one clicked big with its description. Only
// the language chosen is made, on Build or "Preview on my object", on a thread of its own with its progress and a Cancel
// button, so the window never stops answering; Build then puts that run into the model (the main window's hook).

#include <QImage>
#include <QWidget>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "core/FormSheet.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QTimer;
class QTreeWidget;
class QTreeWidgetItem;

class FormStyleWindow : public QWidget {
    Q_OBJECT
public:
    // One language's picture and what its run gave (a ready-made preview, or a run made just now).
    struct Row {
        std::string id;
        bool made = false;
        QString why;              // not made / no picture
        int passed = 0, total = 0;
        QString fit;              // style_fit's lines
        QStringList gaps;         // "step 3 groove: ..."
        int done = 0, steps = 0;
        QImage picture;           // the tile (title and caption in its band)
        bool live = false;        // made just now on the shape chosen (not the ready-made picture)
        bool stale = false;       // the ready-made picture is older than the language's JSON
        QString on;               // live: what it was made on
    };
    // The shapes offered for a run: 0 the selected solid, 1 box, 2 cylinder, 3 blob, 4 tube; card FORMUSE: 5 the
    // hand-held shell and 6 the vessel (SectionCage SubD bases, core/FormBase.h).
    struct Target {
        std::shared_ptr<const ON_Geometry> shape;  // null: nothing to run on (why)
        std::vector<dn::form::BaseLoop> loops;     // card FORMUSE: a base's named loops (the run follows them)
        std::string cageSpec;                      // and its SectionCage spec (tiers made on the SubD)
        double tol = 0.001;
        QString what;   // "object 12 (120 x 40 x 24)"
        QString why;
        quint64 source = 0;  // the model's object it is (0: a test shape, added on Build)
    };
    struct Hooks {
        // On the UI thread: what a run of the chosen language works on (a copy is not needed: geometry is shared, not
        // changed).
        std::function<Target(int shape)> target;
        // On the UI thread, after a Build run finished on `target`: the run put into the model; the message.
        std::function<QString(const std::string& id, int shape, const Target& target, const dn::form::LanguageRun& run)> apply;
        // The folder of the ready-made pictures (empty: the ones built in, ":/form_styles/previews").
        QString previews;
    };
    FormStyleWindow(QWidget* parent, Hooks hooks);
    ~FormStyleWindow() override;
    // Ticks these (ids or names; empty: what was ticked last, else four that read apart) and shows them side by side.
    void showLanguages(const std::vector<std::string>& ids);
    std::vector<std::string> ticked() const;
    int languageCount() const { return m_count; }
    // The rows shown now: the ticked ones side by side, or the one shown big.
    std::vector<Row> rows() const;
    bool comparing() const { return m_compare; }
    // Card FORMUSE (the user: "each language looks like one example"): the ready-made pictures are a set, each language
    // on several bases: 0 the long box (<id>.png), 1 a tube, 2 a blob, 3 a SectionCage hand-held shell (<id>@tube.png
    // ...). The switch above the pictures picks the set shown; one language shown big has the whole set as a strip
    // under its picture (click one to see it big).
    static int previewSetCount() { return 4; }
    static QString previewSetSuffix(int set);   // "", "@tube", "@blob", "@shell"
    void setPreviewSet(int set);
    int previewSet() const { return m_set; }
    std::vector<Row> stripRows() const;          // the set's pictures of the language shown big (empty: comparing)
    std::string shownBig() const { return m_compare ? std::string() : m_big; }
    // For tests: the filter typed, a row made current (shown big), the shape chosen, the build pressed, the preview on
    // the object asked for, a run cancelled; whether a run is under way.
    void setFilter(const QString& text);
    bool pick(const std::string& id);
    void showCompare();
    void setShape(int shape);
    int shape() const;
    void buildCurrent();
    void previewCurrent();
    void cancelRun();
    bool running() const { return m_running; }
    QString progressText() const;
    QString status() const;
    // The group headings shown (in order) and the ids under one ("hard-surface", "organic-hard-surface", "sculpture",
    // "designer", "sculptor", "own").
    QStringList groupTitles() const;
    std::vector<std::string> idsInGroup(const QString& group) const;
    int visibleCount() const;  // rows shown under the filter
    // For tests: the picture area and the rectangles the pictures are drawn in (in its coordinates).
    QWidget* board() const { return m_board; }
    std::vector<QRect> pictureRects() const;

protected:
    void changeEvent(QEvent* e) override;

private:
    void fillTree();
    void applyFilter();
    void ticksChanged(QTreeWidgetItem* item);
    void currentChanged();
    void refreshBoard();
    void showResults();
    void exportPng();
    void startRun(bool build);
    void runFinished(int generation, bool build, int shape, const Target& target, std::shared_ptr<dn::form::LanguageRun> run,
                     std::shared_ptr<dn::DiagramSheet> sheet, double seconds);
    Row rowFor(const std::string& id) const;
    Row previewRow(const std::string& id) const;
    Row previewRow(const std::string& id, int set) const;
    QTreeWidgetItem* itemOf(const std::string& id) const;
    QString nameOf(const std::string& id) const;
    Hooks m_hooks;
    QLineEdit* m_search = nullptr;
    QTreeWidget* m_tree = nullptr;
    QLabel* m_info = nullptr;
    QLabel* m_tickedLabel = nullptr;
    QComboBox* m_shape = nullptr;
    QLabel* m_shapeText = nullptr;
    QWidget* m_board = nullptr;
    QPushButton* m_compareButton = nullptr;
    QPushButton* m_previewButton = nullptr;
    QWidget* m_progressRow = nullptr;
    QProgressBar* m_progress = nullptr;
    QLabel* m_progressLabel = nullptr;
    QTreeWidget* m_results = nullptr;
    QLabel* m_status = nullptr;
    QPushButton* m_build = nullptr;
    int m_count = 0;
    bool m_filling = false;
    bool m_compare = true;
    std::string m_big;
    // Runs made in this window (keyed by language and shape index): shown big instead of the ready-made picture.
    std::map<std::string, Row> m_live;
    mutable std::map<std::string, Row> m_previewCache;
    int m_set = 0;                           // card FORMUSE: the preview set shown
    std::vector<QPushButton*> m_setButtons;
    // The run under way.
    std::thread m_thread;
    std::shared_ptr<std::atomic<bool>> m_cancel;
    bool m_running = false;
    int m_runGeneration = 0;
    std::string m_runId;
};

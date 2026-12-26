// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The Tracery panel (docs/commands/tracery.md section 19, TraceryPanel; the user, 2026-12-24: "Tracery needs a panel,
// now there is only the command line"): a page of the right-hand panel column that stays, whatever command runs.
//   - the tracery there is in the model (designs, step graphs, patterns, solids): a click selects it;
//   - the chosen one's construction as a table: its free values (a slider and a box for a number, a list for a root whose
//     note names its choices, two boxes for a point), dragged live (the curves and bars follow at every move, the release
//     is one undo step), its steps each with its state (worked out, failed with the reason, waiting for a failed step,
//     more than one solution left) and what it is worth, its products;
//   - a replay slider: the construction shown in the views one step at a time, the step just made drawn strong and named;
//   - buttons to the commands that go on from it (Field, Cut, Map, Solid, Drawing, each with its own panel or window);
//   - the making check (TraceryCheck's numbers) as a table, each problem a row: a click shows where it is.
// It changes the model only through core/Tracery (setRoot, applyGraph: the same calls TraceryGraph makes), so undo, the
// script calls and MCP see nothing new.
// Batch 2 (section 19.2): the table and the views are linked both ways (a row chosen: its circle, line or point strong
// in the views with what it is built on; the construction shown in the views: a click on a circle there chooses its
// row; a product's curve selected in the model: its row), and steps are added, changed and removed here: a form to fill
// in for each way a step is written (the items it refers to typed or clicked in a view), tried as it is filled in and
// drawn in the views before it is kept; a removal says first what is built on the step and goes with it. Each is one
// putLine or removeNamed and one applyGraph, as TraceryGraph does it: one undo step.
// Batch 3 (section 19.3; the user, 2026-12-25: the panel was confusing: values that changed nothing, a count that did not
// follow the drag, nothing to delete with, no saying what the page is for, and the Tracery command's panel with its small
// pictures is the one that reads clearly): a design shows the Tracery command's own rows here (frame and motif as
// pictures, sliders by their plain names, only the ones that apply to it), every one live; an empty page starts with the
// examples as pictures, a click makes one; the list has a small picture of each tracery and a Delete; the construction
// steps are folded away for a design; a pattern or solid says what it is made from and leads there.

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <QWidget>

#include "core/Picking.h"
#include "core/Tracery.h"
#include "core/TraceryMotifs.h"
#include "core/TraceryPlate.h"
#include "core/TraceryTable.h"

namespace dn {
class Document;
}
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFrame;
class QGridLayout;
class QLabel;
class QLineEdit;
class QPainter;
class QPushButton;
class QScrollArea;
class QSlider;
class QTimer;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;
class QVBoxLayout;

class TraceryPanel : public QWidget {
    Q_OBJECT
public:
    struct Hooks {
        std::function<void(const QString& command, const QString& args)> run;  // a command by name
        std::function<void(const QString& line)> say;                          // a line in the command history
        std::function<void()> redraw;                                          // the views painted again
        std::function<bool()> busy;                                            // a command runs: values wait
        std::function<void()> frameAll;                                        // the views zoomed to show all of the model
        std::function<QString(const QString& title, const QString& filter)> askSaveFile;
    };
    TraceryPanel(dn::Document& doc, Hooks hooks, QWidget* parent = nullptr);
    ~TraceryPanel() override;

    // Reads the model again (the list, the chosen tracery's table). Not while a value is being dragged.
    void refresh();
    // The same, once, a moment later: for a burst of changes (a command adding many objects).
    void refreshSoon();
    // What the views draw over the model: the replay's construction, the step clicked, a check's problem.
    void paintOverlay(QPainter& p, const dn::Projector& project) const;
    bool overlayShown() const;
    // The least width its contents take (the panel column is narrow: nothing may be cut off at its right).
    int fitWidth() const;

    // For tests and the control channel: what is shown and the controls by what they do.
    QString current() const { return QString::fromStdString(m_current); }
    bool choose(const QString& name);
    const dn::tracery::Table& table() const { return m_table; }
    QTreeWidget* list() const { return m_list; }
    QTreeWidget* steps() const { return m_steps; }
    QTreeWidget* checkTable() const { return m_checkTable; }
    QSlider* replay() const { return m_replay; }
    QLabel* caption() const { return m_caption; }
    QLabel* summary() const { return m_summary; }
    QSlider* rootSlider(const QString& name) const;
    QDoubleSpinBox* rootBox(const QString& name, int which = 0) const;
    QComboBox* rootChoice(const QString& name) const;
    QPushButton* button(const QString& name) const;  // by object name: Field, Cut, Map, Solid, Drawing, Check, Edit, Play
    int stageCount() const { return int(m_stages.size()); }
    // A root's value set as the controls set it: live (as a slider moves it: nothing recorded) or kept (one undo step).
    bool setRootLive(const QString& name, double v);
    void endLive(bool keep);
    bool setRoot(const QString& name, const QString& text);
    void runCheck();
    // The last live move's time, milliseconds (the graph worked out, the curves and the bars swapped).
    double lastLiveMs() const { return m_liveMs; }

    // ---- batch 2: the table and the views linked
    // The step or product chosen: its row in the table, itself strong in the views with what it is built on.
    QString focus() const { return QString::fromStdString(m_focus); }
    bool setFocus(const QString& name);  // empty: none
    // Every construction circle, line and point drawn in the views (fine, dashed), where a click chooses a row.
    bool constructionShown() const { return m_construction; }
    void showConstruction(bool on);
    // A left click and a move of the mouse in a view, in the view's pixels. viewPress: true when the panel took the click
    // (a construction item was under it: its row chosen, or its name put into the editor's waiting field).
    bool takesClicks() const;
    bool viewPress(const dn::Projector& project, const QPointF& at);
    void viewHover(const dn::Projector& project, const QPointF& at);
    QString hover() const { return QString::fromStdString(m_hover); }
    // ---- batch 2: a step added (no name) or changed, as a form to fill in
    bool openEditor(const QString& name = QString());
    bool editorOpen() const { return m_edOpen; }
    void closeEditor();
    bool setEditorForm(const QString& form);  // "circle C RADIUS" ...; "text": the whole line typed
    // field: name, extra (rules or a product's options), note, text, or a slot by its number ("0", "1" ...).
    bool setEditorField(const QString& field, const QString& text);
    void armEditorSlot(int slot);  // the slot the next click in a view fills; -1: none
    int armedSlot() const { return m_armed; }
    QString editorForm() const;
    QString editorLine() const;    // the line as it stands
    QString editorStatus() const;  // what trying it said
    bool editorReads() const { return m_draftOk; }
    bool commitEditor();
    // ---- batch 2: a step removed. askRemove shows the question and answers what goes with it; answerRemove ends it.
    QStringList askRemove(const QString& name);
    QString removing() const { return QString::fromStdString(m_removing); }
    bool answerRemove(bool yes);

    // ---- batch 3: a design's options as the Tracery command has them (Frame, Motif, Count, Size, BarWidth ...)
    QStringList optionsShown() const;  // the rows that apply to the chosen design (none when it is not one)
    QString optionValue(const QString& option) const;
    bool setOption(const QString& option, const QString& value);  // kept: one undo step
    bool setOptionLive(const QString& option, double value);      // as a slider drags it; endLive ends it
    QSlider* optionSlider(const QString& option) const;
    QToolButton* optionPicture(const QString& option, const QString& choice) const;
    // A new design from one of the examples (circles6, rosette, window ...), put beside what is there: one undo step.
    bool newDesign(const QString& example);
    bool startShown() const;
    QToolButton* startPicture(const QString& example) const;
    // The entry deleted with what is made from it: askDelete shows the question and answers what goes with it.
    QStringList askDelete(const QString& name);
    QString deleting() const { return QString::fromStdString(m_deleting); }
    bool answerDelete(bool yes);
    // What the page says at its top when something was not taken or has to wait (empty: nothing).
    QString notice() const;
    // The construction steps' part, folded or open (a design: folded until asked for).
    bool stepsOpen() const;
    void openSteps(bool open);
    // What the model holds for the chosen graph while a value is dragged: its curves by key (for the tests).
    int liveCurves() const { return int(m_ids.size()); }

protected:
    // Escape in a field of the form gives the form up (and is kept from the window's own Escape, which cancels commands).
    bool eventFilter(QObject* o, QEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;

private:
    struct RootControls {
        dn::tracery::RootRow row;
        QSlider* slider = nullptr;
        QDoubleSpinBox* box = nullptr;
        QDoubleSpinBox* box2 = nullptr;  // a point's y
        QComboBox* choice = nullptr;
    };
    void buildRoots();
    void fillRoots();
    void fillSteps();
    void fillCheck();
    void setStage(int stage);
    void updateCaption();
    void beginLive();
    void swapIn(const dn::tracery::Graph& g, const dn::tracery::Evaluation& e);
    // batch 3
    struct OptionRow {
        QLabel* label = nullptr;
        QSlider* slider = nullptr;
        QDoubleSpinBox* spin = nullptr;
        QComboBox* choice = nullptr;
        QCheckBox* toggle = nullptr;
        QWidget* gallery = nullptr;
        std::map<QString, QToolButton*> pictures;
        double lo = 0, hi = 1;
        bool whole = false;
    };
    void buildStart(QVBoxLayout* into);
    void buildDesign();
    void fillDesign();
    void collectLive();
    void restoreLive();
    bool sameKeys(const dn::tracery::Evaluation& e) const;
    // One move of a drag: the graph as it goes swapped in, or (when it draws other curves than the model holds, or
    // `commit` is given: a design written anew) kept for real, the steps merged into one at the release.
    bool liveStep(dn::tracery::Graph g, const std::function<bool(std::string&)>& commit);
    bool valuesShown() const;
    ON_3dPoint placeBeside(double halfWidth) const;
    void showNotice(const QString& text);
    void updateBusy();
    void showParts();
    QIcon thumb(const dn::tracery::Entry& e);
    const dn::tracery::Entry* entry() const;
    QString rootsSignature() const;
    // batch 2
    struct SlotControls {
        QLabel* label = nullptr;
        QLineEdit* edit = nullptr;
        QToolButton* pick = nullptr;
    };
    void buildStepTools(QVBoxLayout* into);
    void rebuildSlots(const std::vector<std::string>& values);
    void editorChanged();
    void updateStepTools();
    void focusRow();
    void bringIntoView(QWidget* w);
    void dropEdits();
    void afterRefresh();
    std::string hitAt(const dn::Projector& project, const QPointF& at) const;
    bool named(const std::string& name) const;  // a step or product of the graph shown

    dn::Document& m_doc;
    Hooks m_hooks;
    bool m_filling = false;
    std::vector<dn::tracery::Entry> m_entries;
    std::string m_current;  // the entry shown (its name)
    std::vector<std::uint64_t> m_seenSelection;  // the model's selection at the last refresh
    std::optional<dn::tracery::Graph> m_graph;
    dn::tracery::Evaluation m_eval;
    dn::tracery::Table m_table;
    std::vector<dn::tracery::PlateStage> m_stages;
    int m_stage = -1;  // -1: the whole, nothing drawn over the model
    QString m_rootsSig;
    std::map<std::string, RootControls> m_roots;
    // A value being dragged: the graph as it goes, and the geometry to put back.
    std::optional<dn::tracery::Graph> m_live;
    std::map<std::uint64_t, std::shared_ptr<const ON_Geometry>> m_saved;
    std::map<std::string, std::uint64_t> m_ids;  // curve key -> object
    std::uint64_t m_bars = 0;
    double m_liveMs = 0;
    // The check: its problems' places, and the one shown.
    std::vector<ON_3dPoint> m_marks;
    std::vector<double> m_markSizes;
    int m_mark = -1;

    // batch 2: what is chosen, shown and being written
    std::string m_focus, m_hover;
    bool m_construction = false;
    bool m_edOpen = false;
    std::string m_edChange;                // the step or product being changed; empty: a new one
    std::string m_edAutoName;              // the name suggested for a new step (replaced with the form unless typed over)
    int m_armed = -1;
    dn::tracery::Evaluation m_pickEval;    // what a step being written may refer to (everything before it)
    std::optional<dn::tracery::Graph> m_draft;  // the graph with the line as it stands, when it reads
    dn::tracery::Evaluation m_draftEval;
    std::string m_draftName;
    bool m_draftOk = false;
    std::string m_removing;
    std::vector<std::string> m_removingWith;
    std::vector<SlotControls> m_slots;
    std::vector<QPushButton*> m_stepButtons;
    QPushButton* m_showConstruction = nullptr;
    QFrame* m_editor = nullptr;
    QLabel* m_edTitle = nullptr;
    QComboBox* m_edForm = nullptr;
    QLabel* m_edHelp = nullptr;
    QLabel* m_edNameLabel = nullptr;
    QLineEdit* m_edName = nullptr;
    QWidget* m_edSlotsBox = nullptr;
    QGridLayout* m_edSlots = nullptr;
    QLabel* m_edExtraLabel = nullptr;
    QLineEdit* m_edExtra = nullptr;
    QLabel* m_edNoteLabel = nullptr;
    QLineEdit* m_edNote = nullptr;
    QLineEdit* m_edText = nullptr;
    QLabel* m_edStatus = nullptr;
    QLabel* m_edHint = nullptr;
    QPushButton* m_edOk = nullptr;
    QFrame* m_removeBox = nullptr;
    QLabel* m_removeText = nullptr;

    // batch 3
    std::string m_shownFor;                 // the entry the parts were last laid out for
    std::optional<dn::tracery::MotifSpec> m_spec;  // the chosen design's options
    std::string m_designFor;                // the design the option rows were built for
    std::map<std::string, OptionRow> m_options;
    std::map<QString, QToolButton*> m_startPictures;
    std::map<std::string, std::pair<std::string, QIcon>> m_thumbs;  // by entry: what it was drawn from, and the picture
    std::string m_deleting;
    size_t m_liveMark = 0;                  // the undo steps there were when the drag began
    bool m_wasBusy = false;
    QString m_noticeText;                   // something not taken (until the next change that is)
    QLabel* m_notice = nullptr;
    QFrame* m_startBox = nullptr;
    QFrame* m_deleteBox = nullptr;
    QLabel* m_deleteText = nullptr;
    QPushButton* m_delete = nullptr;
    QPushButton* m_goto = nullptr;
    QWidget* m_designBox = nullptr;
    QWidget* m_designBody = nullptr;
    QWidget* m_valuesPart = nullptr;
    QWidget* m_stepsPart = nullptr;
    QWidget* m_stepsBox = nullptr;
    QWidget* m_makePart = nullptr;
    QToolButton* m_foldSteps = nullptr;
    QPushButton* m_whole = nullptr;
    QTimer* m_busyTimer = nullptr;

    QScrollArea* m_scroll = nullptr;
    QWidget* m_page = nullptr;
    QTreeWidget* m_list = nullptr;
    QToolButton* m_new = nullptr;
    QPushButton* m_edit = nullptr;
    QLabel* m_summary = nullptr;
    QWidget* m_rootsBox = nullptr;
    QVBoxLayout* m_rootsLayout = nullptr;
    QTreeWidget* m_steps = nullptr;
    QSlider* m_replay = nullptr;
    QPushButton* m_play = nullptr;
    QLabel* m_caption = nullptr;
    QTimer* m_timer = nullptr;
    QTimer* m_soon = nullptr;
    QComboBox* m_use = nullptr;
    QComboBox* m_metal = nullptr;
    QTreeWidget* m_checkTable = nullptr;
    QLabel* m_checkNote = nullptr;
    std::vector<QPushButton*> m_buttons;
};

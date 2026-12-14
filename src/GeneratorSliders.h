// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card GENSLIDER (docs/commands/code_generators.md §10): a code generator's parameters as controls, for the run a selected
// object belongs to. One widget, used twice: the Generator Sliders panel in the panel column (GeneratorSliders command,
// Tools > Live Modeling, the Generators window's Sliders button; it follows the selection) and the Properties panel's
// generator rows.
//   - number and integer: a slider and a number box (the @param line's min, max and step; integers whole numbers). A run
//     quicker than 0.2 s is made again while the slider moves (at most one run at a time, the newest value winning);
//     a slower one shows the value and runs when the slider is let go. One drag is one undo step and one RunGenerator
//     line (core/GeneratorDrag.h);
//   - boolean a switch, point three number boxes, text a line; list and object(s) a line typed as on the RunGenerator line.
// A script this Sophicfire does not trust is never run from here: the controls are off, a line says why, and Run once...
// runs RunGenerator Id= (which asks the person, as before).

#include <QAbstractButton>
#include <QHash>
#include <QString>
#include <QWidget>

#include <functional>
#include <memory>
#include <vector>

#include "core/GeneratorDrag.h"

class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QSlider;
class QTimer;

namespace dn {
class ActionRecorder;
class Document;
}  // namespace dn

// An on/off switch (a pill with a knob).
class GenSwitch : public QAbstractButton {
public:
    explicit GenSwitch(QWidget* parent = nullptr);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent*) override;
};

class GeneratorSliders : public QWidget {
public:
    struct Hooks {
        std::function<bool(const QString& line)> run;     // a RunGenerator line run as a command (one undo step, its action line)
        std::function<dn::ActionRecorder*()> actions;     // the "All actions" page's recorder (null: none)
        std::function<void()> began;                      // a drag began (the window notes its command history's length)
        std::function<void()> takenBack;                  // a preview taken back (the window drops the lines it said since)
        std::function<void()> changed;                    // a change kept (the window refreshes the rest)
    };
    GeneratorSliders(dn::Document& doc, Hooks hooks, QWidget* parent = nullptr);
    ~GeneratorSliders() override;
    void setHooks(Hooks hooks);
    void setRunner(std::function<bool(const QString&)> run) { m_hooks.run = std::move(run); }

    // The run object `id` belongs to (0, or none: the widget shows nothing and says so).
    void showObject(dn::ObjectId id);
    // The panel's way: the first selected object a generator made; with nothing selected the run shown stays.
    void followSelection();
    // Values read again (the controls made again only when the generator, the run or its trust changed). Nothing while a
    // slider is dragged.
    void refresh();
    bool hasRun() const { return !m_runId.isEmpty(); }
    QString runId() const { return m_runId; }
    QString generatorName() const { return m_generator; }
    dn::ObjectId objectId() const;

    // ---- tests and pictures (the controls call the same)
    QSlider* slider(const QString& param) const;
    QDoubleSpinBox* numberBox(const QString& param) const;
    QWidget* control(const QString& param) const;  // the switch, the line, the point's first box ...
    bool beginDrag(const QString& param);
    double dragTo(const QString& param, double value);  // the value kept (snapped); live: run soon (a zero timer)
    void pumpNow();                                     // the zero timer's work, at once
    dn::gen::Drag::Result endDrag();
    bool dragging() const { return m_drag.active(); }
    bool live() const { return m_drag.active() ? m_drag.live() : m_liveGuess; }
    dn::gen::Drag& drag() { return m_drag; }
    // A value as typed in its control (Return): one run. False when it did not run (said in the status line).
    bool commitValue(const QString& param, const QString& typed);
    QString statusText() const;
    QString titleText() const;
    bool trustedHere() const { return m_trusted; }
    QPushButton* allowButton() const { return m_allow; }
    void setLiveBelow(double seconds);
    // The Properties panel says the generator's name itself.
    void setTitleShown(bool on) { m_titleShown = on; }

private:
    struct Row;
    void rebuild();
    void updateValues();
    void updateTitle();
    void setStatus(const QString& s);
    void schedulePump();
    double positionValue(const Row& r, int pos) const;
    int positionOf(const Row& r, double v) const;
    Row* row(const QString& param) const;

    dn::Document& m_doc;
    Hooks m_hooks;
    dn::gen::Drag m_drag;
    QString m_runId, m_generator, m_key;
    bool m_titleShown = true, m_trusted = true, m_pumpQueued = false, m_liveGuess = true, m_updating = false;
    double m_liveBelow = dn::gen::kLiveBelowSeconds;
    QLabel* m_title = nullptr;
    QLabel* m_trust = nullptr;
    QPushButton* m_allow = nullptr;
    QWidget* m_rowsBox = nullptr;
    QFormLayout* m_form = nullptr;
    QLabel* m_status = nullptr;
    QLabel* m_empty = nullptr;
    std::vector<std::unique_ptr<Row>> m_rows;
};

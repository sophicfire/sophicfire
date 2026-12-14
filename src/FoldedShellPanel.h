// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// FoldedShell's panel (batch 18, docs/commands/folded_shell.md, 修正 2026-11-17): while FoldedShell runs (Prompt::foldedShell),
// sliders for Width, Folds, Segments, Force, RidgeStiffness and ValleyStiffness, Supports, Output, Live, Run/Pause and Done.
// Everything is typed to the command as its options ("Width=55", "Pause=Yes", Enter), so the command line, the panel and
// a command file all do the same; a slider being dragged types its value a few times a second and the live preview runs
// again from it.

#include <QWidget>

#include <functional>
#include <map>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QSlider;
class QTimer;

namespace dn {
class CommandRunner;
}

class FoldedShellPanel : public QWidget {
public:
    // `after`: called after each thing typed (the window draws the preview again).
    FoldedShellPanel(dn::CommandRunner& runner, std::function<void()> after, QWidget* parent = nullptr);

    // The values as the running command has them (its prompt's options) and its step count.
    void refresh();
    // Types the slider values waiting to be typed now (they go after a short pause while a slider is dragged).
    void flush();

    // The sliders and spin boxes by option name ("Width" ... "ValleyStiffness"), for the tests.
    QSlider* slider(const QString& option) const;
    QDoubleSpinBox* spin(const QString& option) const;
    QComboBox* supports() const { return m_supports; }
    QComboBox* output() const { return m_output; }
    QCheckBox* live() const { return m_live; }
    QPushButton* runPause() const { return m_run; }
    QPushButton* done() const { return m_done; }
    QLabel* status() const { return m_status; }

private:
    struct Row {
        QSlider* slider = nullptr;
        QDoubleSpinBox* spin = nullptr;
        double scale = 1;  // slider units per option unit
    };
    bool running() const;
    void type(const QString& text);

    dn::CommandRunner& m_runner;
    std::function<void()> m_after;
    std::map<QString, Row> m_rows;
    std::map<QString, double> m_pending;  // slider values not typed yet
    QTimer* m_typeTimer = nullptr;
    QTimer* m_statusTimer = nullptr;
    QComboBox* m_supports = nullptr;
    QComboBox* m_output = nullptr;
    QCheckBox* m_live = nullptr;
    QDoubleSpinBox* m_steps = nullptr;
    QPushButton* m_run = nullptr;
    QPushButton* m_done = nullptr;
    QLabel* m_status = nullptr;
};

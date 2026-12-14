// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The DiffGrowth panel (batch 18, docs/commands/differential_growth.md, section 6 修正): while DiffGrowth runs, the right-hand
// panel stack shows its settings as sliders (the ranges of the user's differential-growth-v7 sidebar), Pause / Resume and
// Reset, the drag brush (mode, radius, strength), Boundary and Obstacles, Fix ends, Output and Done. Every change is typed
// to the command as its option (so the command line, macros and the panel say the same thing); the panel reads the
// values back from the command's prompt.

#include <QWidget>

#include <functional>
#include <map>

#include "core/Command.h"

class QComboBox;
class QCheckBox;
class QLabel;
class QPushButton;
class QSlider;

class GrowthPanel : public QWidget {
public:
    // type: an option typed to the running command ("Repulsion=2", "Pause", "Boundary" ...); done: Enter (keep the line).
    GrowthPanel(std::function<void(const QString&)> type, std::function<void()> done, QWidget* parent = nullptr);
    // The values as the command's prompt has them now (a prompt without them, e.g. picking a boundary, leaves them).
    void refresh(const dn::Prompt& prompt);
    // "1234 points, generation 12 (paused)".
    void setReadout(const QString& text);

    // For the tests: a slider by its option's name, and the value it stands for.
    QSlider* slider(const QString& option) const;
    double sliderValue(const QString& option) const;

private:
    struct Range {
        double lo, hi, step;
    };
    void addSlider(class QGridLayout* grid, int row, const QString& option, const QString& label, const QString& tip, Range r);
    void sendSlider(const QString& option);

    std::function<void(const QString&)> m_type;
    std::function<void()> m_done;
    std::map<QString, QSlider*> m_sliders;
    std::map<QString, QLabel*> m_values;
    std::map<QString, Range> m_ranges;
    QPushButton *m_pause = nullptr, *m_reset = nullptr, *m_doneButton = nullptr;
    QPushButton *m_boundary = nullptr, *m_boundaryClear = nullptr, *m_obstacles = nullptr, *m_obstaclesClear = nullptr;
    QComboBox *m_disturb = nullptr, *m_output = nullptr;
    QCheckBox* m_fixEnds = nullptr;
    QLabel *m_readout = nullptr, *m_state = nullptr, *m_walls = nullptr;
    bool m_refreshing = false;
};

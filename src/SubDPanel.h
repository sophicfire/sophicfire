// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The SubD panel (docs/commands/subd_panel_display.md, SubDPanel): in the right-hand panel column, the SubD modelling
// settings in groups — modes, transform, symmetry, operations, relax, subdivision, display — and counts of the selected
// SubDs. Its values are the commands' remembered options (dn::rememberOption) and the SubD display (dn::subdView); its
// buttons run commands by name through the hooks.

#include <functional>

#include <QWidget>

#include "core/SubDView.h"

class QAbstractButton;
class QButtonGroup;
class QCheckBox;
class QLabel;
class QSlider;
class QSpinBox;

class SubDPanel : public QWidget {
    Q_OBJECT
public:
    struct Hooks {
        std::function<void(const QString& command, const QString& args)> run;  // a command by name
        std::function<int()> mode;                 // 0 object, 1 vertex, 2 edge, 3 face
        std::function<unsigned()> handles;         // gumball handles shown (dn::GumballHandle bits)
        std::function<void(unsigned)> setHandles;
        std::function<bool()> worldAxes;           // the gumball's axes: world (else its own, local)
        std::function<void(bool)> setWorldAxes;
        std::function<double()> rotateSnap;        // degrees, 0 free
        std::function<void(double)> setRotateSnap;
        std::function<bool()> boxMode;
        std::function<void(bool)> setBoxMode;
        std::function<void(bool world)> toOrigin;
        std::function<void()> zoomSelected;
        std::function<void(const dn::SubDView&)> setView;  // the display changed
        std::function<QString()> stats;            // counts of the selected SubDs (none selected: all)
    };
    SubDPanel(Hooks hooks, QWidget* parent = nullptr);
    // Shows the values as they are now (the mode, the gumball, the display, the counts).
    void refresh();

    // For tests: the controls by what they do.
    QAbstractButton* modeButton(int mode) const;
    QSlider* levelSlider() const { return m_level; }
    QCheckBox* autoLevel() const { return m_auto; }
    QCheckBox* showNet() const { return m_net; }
    QCheckBox* showSmooth() const { return m_smooth; }
    QSlider* opacity() const { return m_opacity; }
    QAbstractButton* gridButton(int which) const;  // 0 white, 1 black, 2 hidden
    QAbstractButton* button(const QString& name) const;  // a button by its object name ("ApplyLevel", "Split" ...)
    QLabel* statsLabel() const { return m_stats; }

private:
    Hooks m_hooks;
    bool m_refreshing = false;
    QButtonGroup* m_modes = nullptr;
    QButtonGroup* m_handles = nullptr;
    QButtonGroup* m_axes = nullptr;
    QButtonGroup* m_snap = nullptr;
    QButtonGroup* m_symmetry = nullptr;
    QButtonGroup* m_frame = nullptr;
    QButtonGroup* m_extrude = nullptr;
    QButtonGroup* m_direction = nullptr;
    QButtonGroup* m_grid = nullptr;
    QAbstractButton* m_box = nullptr;
    QSpinBox* m_strength = nullptr;
    QSpinBox* m_iterations = nullptr;
    QSpinBox* m_rings = nullptr;
    QCheckBox* m_preserve = nullptr;
    QCheckBox* m_tangential = nullptr;
    QSlider* m_level = nullptr;
    QCheckBox* m_auto = nullptr;
    QLabel* m_levelText = nullptr;
    QCheckBox* m_net = nullptr;
    QCheckBox* m_smooth = nullptr;
    QSlider* m_opacity = nullptr;
    QLabel* m_opacityText = nullptr;
    QLabel* m_stats = nullptr;
    void viewChanged();
    void run(const QString& command, const QString& args = {});
};

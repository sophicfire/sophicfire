// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The Display panel (docs/commands/display_modes_more.md: Toggledisplaypanel, DisplayOptions, DisplayProperties): the
// active viewport's display settings at the right of the window: its display mode (or every viewport's), flat shading,
// and the display meshes made again. Knows nothing of the viewports: it works through its hooks.

#include <QWidget>
#include <functional>

class QComboBox;
class QCheckBox;
class QLabel;

class DisplayPanel : public QWidget {
    Q_OBJECT
public:
    struct Hooks {
        std::function<QStringList()> modes;                 // every mode's name, in menu order
        std::function<QString()> viewport;                  // the active viewport's title
        std::function<QString()> mode;                      // its mode
        std::function<void(const QString&, bool)> setMode;  // (mode, every viewport)
        std::function<bool()> flat;
        std::function<void(bool)> setFlat;
        std::function<void()> refreshShade;
    };
    explicit DisplayPanel(Hooks hooks, QWidget* parent = nullptr);
    // Shows the active viewport's settings again (a viewport clicked, a mode changed elsewhere).
    void refresh();

private:
    Hooks m_hooks;
    QLabel* m_viewport = nullptr;
    QComboBox* m_mode = nullptr;
    QCheckBox* m_flat = nullptr;
    bool m_filling = false;
};

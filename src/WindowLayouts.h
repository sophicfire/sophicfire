// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// SaveWindowLayout and WindowLayout (docs/commands/panels_named.md): the window's arrangement (its place and size, the
// widths of the side bar, viewports and panels, the viewports' rows, the panel shown, the toolbar tab) kept by name in
// DNURBS's settings, not in the file (section 4, item 4).

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

class QSettings;
class QSplitter;
class QWidget;

struct WindowLayoutState {
    QByteArray geometry;           // the window's place and size
    QList<QList<int>> splitters;   // each splitter's sizes, in the order given
    int panel = -1;                // the right-hand panel shown
    int toolTab = -1;              // the toolbar tab shown
    bool operator==(const WindowLayoutState&) const = default;
};

namespace WindowLayouts {

QStringList names(QSettings& s);  // in the order saved
void save(QSettings& s, const QString& name, const WindowLayoutState& state);  // replacing one of that name (any case)
bool load(QSettings& s, const QString& name, WindowLayoutState& state);  // any case
bool remove(QSettings& s, const QString& name);

// The state of a window now, and put back (the panel and tab are the window's to show).
WindowLayoutState capture(const QWidget* window, const QList<QSplitter*>& splitters, int panel, int toolTab);
void apply(const WindowLayoutState& state, QWidget* window, const QList<QSplitter*>& splitters);

}  // namespace WindowLayouts

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Tool windows that work beside the model (node editor, its script and UI windows, form and architecture styles,
// diagrams, analysis, the script editor) float above Sophicfire's main window (2026-12-01, the user: the node editor
// went behind Sophicfire, which then had to be moved to get at it). They are tool windows of their parent: always in
// front of it, still movable and resizable, and they stay shown while another app is in front (as the UVN dialog does).

#include <QApplication>
#include <QWidget>

inline constexpr Qt::WindowFlags kFloatAboveMain = Qt::Tool | Qt::WindowTitleHint | Qt::WindowCloseButtonHint |
                                                   Qt::WindowMinMaxButtonsHint | Qt::CustomizeWindowHint;

inline void floatAboveMain(QWidget* w)
{
    w->setAttribute(Qt::WA_MacAlwaysShowToolWindow);
}

// Whether a tool window is the one the user works in now: shown and the key window. QWidget::isActiveWindow() will not
// do on the Mac: there a tool window counts as active whenever its parent is, even hidden, so Cmd+Z went to the closed
// node editor's graph instead of the model (the user, 2026-12-07).
inline bool toolWindowInFront(const QWidget* w)
{
    return w && w->isVisible() && QApplication::activeWindow() == w->window();
}

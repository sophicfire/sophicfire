// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 77R (docs/commands/direct_pick_drag.md): the switch at the left of the status bar for what a click picks, always
// shown: Object, Point, Edge, Face (keys 0 1 2 3), the one that is on yellow. It shows the selection filter's state and
// keeps none of its own, so keys, commands, the SubD panel and the Selection Filter panel move it too.
//
// It takes the room it is given: names on all four, then on the active one only, then the icons alone; it never asks for
// more than the icons, so the status bar does not push the window wider.

#include <QList>
#include <QWidget>
#include <functional>

#include "core/SubDModes.h"

class QToolButton;

class PickModeSwitch : public QWidget {
public:
    struct Hooks {
        std::function<void(dn::SubDMode)> choose;       // a button clicked
        std::function<void()> boxOff;                   // the Box select mark clicked
        std::function<void(const QPoint& global)> faceMenu;  // a right click on Face: Boolean=Auto | None
    };
    enum class Names { All, Active, None };

    explicit PickModeSwitch(Hooks hooks, QWidget* parent = nullptr);

    // The selection filter's state, and whether box select mode (B) is on: its mark is shown only then.
    void showState(unsigned selectionFilter, bool boxSelect);

    QToolButton* button(dn::SubDMode mode) const { return m_buttons[int(mode)]; }
    QToolButton* boxMark() const { return m_box; }
    QList<QToolButton*> shownButtons() const;  // left to right
    Names names() const { return m_names; }

    // Card 77S (StatusBarFit.h): the most names it asks room for, and that room whichever button is on (so a change of
    // mode does not move the rest of the bar from one arrangement to another).
    void setMostNames(Names most);
    int roomFor(Names names) const;

    QSize sizeHint() const override { return {roomFor(m_most), rowHeight()}; }
    QSize minimumSizeHint() const override { return {widthWith(Names::None), rowHeight()}; }

protected:
    void resizeEvent(QResizeEvent* e) override;
    void changeEvent(QEvent* e) override;

private:
    bool named(const QToolButton* b, Names names) const;
    int buttonWidth(const QToolButton* b, bool withName) const;
    int widthWith(Names names) const;
    int rowHeight() const;
    void arrange();

    Hooks m_hooks;
    QList<QToolButton*> m_buttons;  // by dn::SubDMode
    QToolButton* m_box = nullptr;
    Names m_names = Names::All;
    Names m_most = Names::All;
};

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 77S (docs/commands/ui_placement.md, "The status bar in a narrower window"): the status bar never sets the window's
// least width and nothing in it overlaps. With room for everything it is as it was; when room runs out, the least used
// things give way first, in a fixed order (dropOrder), and a "»" button at the end lists the switches left out, with the
// same checked states. Never left out: the pick mode switch, the coordinates, the units, the layer, Grid Snap, Ortho,
// Osnap, Gumball, whatever shows only at times (Repeat, Redraw off, BlockEdit's bar), and the AI mark.
//
// The AI mark is placed by hand: under the WhereIs button when that place is free, else at the nearest free spot.

#include <QLabel>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <functional>

class PickModeSwitch;
class QMenu;
class QStatusBar;
class QTimer;
class QToolButton;

// A label that ends in "…" when its text is wider than it is (the running command's readout), never cut mid-word.
class ElidedLabel : public QLabel {
public:
    using QLabel::QLabel;
    QString shownText() const;

protected:
    void paintEvent(QPaintEvent* e) override;
};

class StatusBarFit : public QObject {
public:
    // `readout` takes the room left over, and keeps at least kReadout of it.
    StatusBarFit(QStatusBar* bar, PickModeSwitch* pickMode, QToolButton* layer, ElidedLabel* readout);

    static constexpr int kReadout = 100;  // a length with its unit, so the bar does not move when a command starts

    // The AI mark, and the empty slot that keeps its room in the bar's layout. `under` is the place wanted, in the bar's
    // coordinates (under WhereIs): only its left and width are read.
    void setBadge(QWidget* badge, QWidget* slot, std::function<QRect()> under);
    void showBadge(bool on);
    // More for a switch's entry in the » menu (what its right click offers).
    void setExtras(const QWidget* w, std::function<void(QMenu*)> add) { m_extras.insert(w, std::move(add)); }

    void refit();
    QToolButton* moreButton() const { return m_more; }
    QList<QToolButton*> leftOut() const;  // the switches in the » menu, in the bar's order
    void fillMenu(QMenu* menu) const;

    static const QStringList& dropOrder();  // object names, the first to go first

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct Step;
    QList<Step> steps() const;
    QList<QWidget*> items() const;  // the widgets of the bar's layout, left to right
    void apply(int count, const QList<Step>& steps);
    void placeBadge(int contentEnd, int rightOfSlot);

    QStatusBar* m_bar;
    PickModeSwitch* m_pickMode;
    QToolButton* m_layer;
    ElidedLabel* m_readout;
    QToolButton* m_more = nullptr;
    QTimer* m_release = nullptr;  // the readout's extra room given back a moment after its text goes
    int m_held = 0;               // the widest readout since the command began
    QPointer<QWidget> m_badge, m_slot;
    std::function<QRect()> m_under;
    bool m_badgeOn = false, m_busy = false;
    QHash<const QWidget*, std::function<void(QMenu*)>> m_extras;
};

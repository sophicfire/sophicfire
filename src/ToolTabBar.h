// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <algorithm>

#include <QStyle>
#include <QTabBar>

// The toolbar tabs' names, always whole: when they do not all fit, the room beside the names shrinks first (evenly, down to
// kLeastRoom a tab); only then the bar scrolls, with two arrows at its end. Give it all the width there is in its row: it
// spreads by its own width.
class ToolTabBar : public QTabBar {
public:
    static constexpr int kLeastRoom = 10;

    explicit ToolTabBar(QWidget* parent = nullptr) : QTabBar(parent)
    {
        setUsesScrollButtons(true);  // off by default on macOS: the names side by side then set the window's least width
        setElideMode(Qt::ElideNone);
        setExpanding(false);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }
    // The least room beside a name: kLeastRoom, or more where the style would cut the name.
    int leastRoom() const
    {
#ifdef Q_OS_MACOS
        return kLeastRoom;
#else
        return std::max(kLeastRoom, style()->pixelMetric(QStyle::PM_TabBarTabHSpace, nullptr, this) + 4);  // the styles of Windows and Linux keep this much of a tab from its name, and cut the name
#endif
    }
    QSize minimumSizeHint() const override { return {200, QTabBar::minimumSizeHint().height()}; }

protected:
    QSize tabSizeHint(int index) const override
    {
        const QSize own = QTabBar::tabSizeHint(index);
        int all = 0, names = 0;
        for (int i = 0; i < count(); ++i) {
            all += QTabBar::tabSizeHint(i).width();
            names += nameWidth(i);
        }
        if (all <= width() || count() == 0) return own;
        const int room = std::max(leastRoom(), (width() - names) / count());
        return {std::min(own.width(), nameWidth(index) + room), own.height()};
    }
    QSize minimumTabSizeHint(int index) const override { return tabSizeHint(index); }

private:
    int nameWidth(int i) const { return fontMetrics().horizontalAdvance(tabText(i)); }
};

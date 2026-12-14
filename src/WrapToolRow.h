// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The toolbar tabs' rows (2026-12-01, the user: the right end of some tabs, Mesh Tools and SubD Tools, was cut off behind
// a ">>" button). A row now wraps: buttons that don't fit go on to a second line, so every button is always in sight.
// WrapRow takes widgets and separators in order, like a QToolBar; CurrentPageStack is a QStackedWidget whose height is
// the shown page's, so one tab that needs two lines doesn't make every tab two lines tall.

#include <QLayout>
#include <QStackedWidget>
#include <QWidget>

#include <vector>

class WrapLayout : public QLayout {
public:
    explicit WrapLayout(QWidget* parent, int spacing = 2);
    ~WrapLayout() override;

    void addItem(QLayoutItem* item) override;
    int count() const override { return int(m_items.size()); }
    QLayoutItem* itemAt(int i) const override;
    QLayoutItem* takeAt(int i) override;
    Qt::Orientations expandingDirections() const override { return {}; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override { return arrange(QRect(0, 0, width, 0), true); }
    QSize sizeHint() const override { return minimumSize(); }
    QSize minimumSize() const override;
    void setGeometry(const QRect& r) override;

private:
    int arrange(const QRect& r, bool measureOnly) const;
    std::vector<QLayoutItem*> m_items;
    int m_spacing;
};

class WrapRow : public QWidget {
public:
    explicit WrapRow(const QString& name, QWidget* parent = nullptr);
    void addWidget(QWidget* w);
    void addSeparator();
    bool isEmpty() const { return m_layout->count() == 0; }

private:
    WrapLayout* m_layout;
};

class CurrentPageStack : public QStackedWidget {
public:
    explicit CurrentPageStack(QWidget* parent = nullptr);
    // Sets the height the shown page needs at the present width (one line or two). Called when the page changes and
    // when the width does; a fixed height, since the layouts above it don't follow a height-for-width page reliably.
    void fitToCurrent();

protected:
    void resizeEvent(QResizeEvent* e) override;
};

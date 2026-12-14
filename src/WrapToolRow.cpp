// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "WrapToolRow.h"

#include <QFrame>
#include <QResizeEvent>
#include <QWidgetItem>

#include <algorithm>

WrapLayout::WrapLayout(QWidget* parent, int spacing) : QLayout(parent), m_spacing(spacing)
{
    setContentsMargins(0, 0, 0, 0);
}

WrapLayout::~WrapLayout()
{
    for (QLayoutItem* item : m_items) delete item;
}

void WrapLayout::addItem(QLayoutItem* item) { m_items.push_back(item); }

QLayoutItem* WrapLayout::itemAt(int i) const { return i >= 0 && i < count() ? m_items[size_t(i)] : nullptr; }

QLayoutItem* WrapLayout::takeAt(int i)
{
    if (i < 0 || i >= count()) return nullptr;
    QLayoutItem* item = m_items[size_t(i)];
    m_items.erase(m_items.begin() + i);
    return item;
}

QSize WrapLayout::minimumSize() const
{
    // As narrow as the widest single item (everything else wraps); as tall as one line.
    QSize s;
    for (QLayoutItem* item : m_items) s = s.expandedTo(item->sizeHint());
    const QMargins m = contentsMargins();
    return s + QSize(m.left() + m.right(), m.top() + m.bottom());
}

void WrapLayout::setGeometry(const QRect& r)
{
    QLayout::setGeometry(r);
    arrange(r, false);
}

int WrapLayout::arrange(const QRect& r, bool measureOnly) const
{
    // Left to right; an item that would cross the right edge starts the next line. Items in a line are centred on the
    // line's height, so a separator or a label sits level with the buttons.
    const QMargins m = contentsMargins();
    const QRect area = r.adjusted(m.left(), m.top(), -m.right(), -m.bottom());
    int y = area.y();
    size_t first = 0;
    while (first < m_items.size()) {
        int x = area.x(), lineH = 0;
        size_t last = first;
        for (; last < m_items.size(); ++last) {
            const QSize hint = m_items[last]->sizeHint();
            const int right = x + hint.width();
            if (last > first && right > area.right() + 1) break;
            x = right + m_spacing;
            lineH = std::max(lineH, hint.height());
        }
        if (!measureOnly) {
            int xi = area.x();
            for (size_t i = first; i < last; ++i) {
                const QSize hint = m_items[i]->sizeHint();
                m_items[i]->setGeometry(QRect(QPoint(xi, y + (lineH - hint.height()) / 2), hint));
                xi += hint.width() + m_spacing;
            }
        }
        y += lineH + m_spacing;
        first = last;
    }
    if (y > area.y()) y -= m_spacing;
    return y - r.y() + m.bottom();
}

WrapRow::WrapRow(const QString& name, QWidget* parent) : QWidget(parent), m_layout(new WrapLayout(this))
{
    setObjectName(name);
    setAccessibleName(name);
    QSizePolicy p(QSizePolicy::Preferred, QSizePolicy::Preferred);
    p.setHeightForWidth(true);
    setSizePolicy(p);
}

void WrapRow::addWidget(QWidget* w)
{
    w->setParent(this);
    m_layout->addWidget(w);
}

void WrapRow::addSeparator()
{
    auto* line = new QFrame(this);
    line->setFrameShape(QFrame::VLine);
    line->setFrameShadow(QFrame::Sunken);
    line->setFixedSize(6, 24);
    m_layout->addWidget(line);
}

CurrentPageStack::CurrentPageStack(QWidget* parent) : QStackedWidget(parent)
{
    connect(this, &QStackedWidget::currentChanged, this, [this] { fitToCurrent(); });
}

void CurrentPageStack::fitToCurrent()
{
    const QWidget* w = currentWidget();
    if (!w) return;
    const int width = this->width() > 0 ? this->width() : w->sizeHint().width();
    const int h = w->hasHeightForWidth() ? w->heightForWidth(width) : w->sizeHint().height();
    if (h > 0 && h != height()) setFixedHeight(h);
}

void CurrentPageStack::resizeEvent(QResizeEvent* e)
{
    QStackedWidget::resizeEvent(e);
    fitToCurrent();  // a narrower window may need a second line, a wider one may not
}

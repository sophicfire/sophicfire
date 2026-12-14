// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "LinetypeLook.h"

#include <QCursor>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QWidgetAction>
#include <algorithm>
#include <functional>

#include "core/Linetypes.h"

namespace LinetypeLook {

QPixmap pixmap(const ON_Linetype* lt, int width, double scale)
{
    const qreal r = 2;
    QPixmap pm(int(width * r), int(12 * r));
    pm.setDevicePixelRatio(r);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setPen(QPen(QColor(50, 52, 58), 1.4));
    const dn::ScreenPattern pat = lt ? dn::screenPattern(*lt) : dn::ScreenPattern{};
    const double end = width - 1;
    if (dn::isSolid(pat)) {
        p.drawLine(QPointF(1, 6), QPointF(end, 6));
        return pm;
    }
    double x = 1;
    size_t k = 0;
    while (x < end) {
        const double len = pat[k] * scale;
        if (k % 2 == 0 && pat[k] > 0) p.drawLine(QPointF(x, 6), QPointF(std::min(end, x + std::max(len, 1.0)), 6));
        x += k % 2 == 0 && pat[k] > 0 ? std::max(len, 1.0) : len;
        k = (k + 1) % 6;
    }
    return pm;
}

QString name(const ON_Linetype* lt)
{
    if (!lt) return QStringLiteral("Continuous");
    const ON_String n(lt->Name());
    return QString::fromUtf8(n.Array() ? n.Array() : "");
}

namespace {

// A row of a menu made of widgets: a click on it chooses it; it is shaded while the pointer is over it.
class RowClick : public QObject {
public:
    RowClick(QWidget* row, std::function<void()> chosen) : QObject(row), m_row(row), m_chosen(std::move(chosen)) {}
    bool eventFilter(QObject*, QEvent* e) override
    {
        if (e->type() == QEvent::Enter || e->type() == QEvent::Leave) {
            QPalette pal = m_row->palette();
            pal.setColor(QPalette::Window,
                         e->type() == QEvent::Enter ? QColor(212, 226, 250) : m_row->parentWidget()->palette().color(QPalette::Window));
            m_row->setPalette(pal);
        } else if (e->type() == QEvent::MouseButtonRelease) {
            m_chosen();
            return true;
        }
        return false;
    }

private:
    QWidget* m_row;
    std::function<void()> m_chosen;
};

}  // namespace

std::optional<int> choose(QWidget* parent, const std::vector<Choice>& choices, std::optional<int> current)
{
    // Each row its look at full size (a menu's own icons are squeezed to 16 pixels, too small to tell the dashes
    // apart) and its name.
    QMenu menu(parent);
    std::optional<int> chosen;
    for (const Choice& c : choices) {
        auto* row = new QWidget(&menu);
        row->setAttribute(Qt::WA_Hover);
        row->setAutoFillBackground(true);
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(10, 4, 16, 4);
        h->setSpacing(10);
        auto* tick = new QLabel(current && *current == c.value ? QStringLiteral("✓") : QString(), row);
        tick->setFixedWidth(12);
        auto* look = new QLabel(row);
        look->setPixmap(pixmap(c.look, 64, 1.0));
        auto* label = new QLabel(c.label, row);
        h->addWidget(tick);
        h->addWidget(look);
        h->addWidget(label, 1);
        auto* a = new QWidgetAction(&menu);
        a->setDefaultWidget(row);
        menu.addAction(a);
        const int v = c.value;
        row->installEventFilter(new RowClick(row, [&menu, &chosen, v] {
            chosen = v;
            menu.close();
        }));
    }
    menu.exec(QCursor::pos());
    return chosen;
}

}  // namespace LinetypeLook

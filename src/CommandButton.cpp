// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CommandButton.h"

#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QStyle>
#include <QToolTip>

#include "PlaceholderIcon.h"
#include "Language.h"
#include "core/OcctOnly.h"

namespace {

QString describe(const Registry& reg, const QString& actionId, const QString& label)
{
    const Command* c = reg.commandForAction(actionId);
    const QString state = c ? Registry::statusText(reg.actionStatus(actionId)) : qtr("not registered");
    return qtr("%1 (%2)", label.isEmpty() ? actionId : qtr(label), state);
}

}  // namespace

CommandButton::CommandButton(const Registry& registry, const ToolButtonDef& def, QWidget* parent)
    : QToolButton(parent), m_def(def)
{
    const Command* c = registry.commandForAction(def.left);
    // A way of running a command (e.g. Circle, 3Point) is lit only once that way works, with its own icon.
    const CommandStatus st = registry.actionStatus(def.left);
    m_muted = !c || st == CommandStatus::Planned || st == CommandStatus::Skip;
    // Batch 25 (docs/commands/direct_modeling.md 第 4 节第 5 条): a command that needs OCCT, in a build without it.
    const QString occtWhy = c ? QString::fromStdString(dn::occtMissing(c->name.toStdString())) : QString();
    if (!occtWhy.isEmpty()) m_muted = true;
    if (c) m_names << c->name;
    if (const Command* r = def.right.isEmpty() ? nullptr : registry.commandForAction(def.right))
        if (!m_names.contains(r->name)) m_names << r->name;
    setIcon(PlaceholderIcon::forCommand(registry.iconId(def.left), c ? c->name : def.left, !m_muted));
    setLook();
    if (!def.caption.isEmpty()) {
        // A tab's main way in (Jewelry Styles; the user, 2026-12-14): its name beside the icon, on a light blue ground.
        setText(qtr(def.caption) + QLatin1Char(' '));
        setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        setStyleSheet(styleSheet() + QStringLiteral("QToolButton { background: #E6F0FF; border-color: #8FB4F0; color: #14489E; font-weight: 600; padding: 0 4px; }"));
        ensurePolished();
        setFixedSize(sizeHint().width() + 6, 30);
    }

    QString tip = qtr("Left click: %1", describe(registry, def.left, def.label));
    if (!def.right.isEmpty())
        tip += QLatin1Char('\n') + qtr("Right click: %1", describe(registry, def.right, def.rightLabel));
    if (!def.flyout.isEmpty()) {
        tip += QLatin1Char('\n') + qtr("Triangle at the lower right: opens a sub-toolbar");
        const Toolbar* fly = registry.toolbar(def.flyout);
        m_flyoutTip = qtr("Sub-toolbar: %1", fly ? qtr(fly->label) : def.flyout);
        setMouseTracking(true);
    }
    if (!occtWhy.isEmpty()) tip += QLatin1Char('\n') + qtr("%1 needs OCCT (Open CASCADE), which this build of Sophicfire does not have.", c->name);
    setToolTip(tip);
}

CommandButton::CommandButton(const QString& name, const QString& iconId, const QString& tip, QWidget* parent) : QToolButton(parent)
{
    m_def.left = name;
    m_def.label = name;
    m_muted = false;
    m_names << name;
    setIcon(PlaceholderIcon::forCommand(iconId, name, true));
    setLook();
    setToolTip(tip);
}

void CommandButton::setLook()
{
    setIconSize(QSize(24, 24));
    setAutoRaise(true);
    setFixedSize(30, 30);
    // Hover, held-down and "this command is running" states, so a click is visibly taken.
    setStyleSheet(QStringLiteral(
        "QToolButton { border: 1px solid transparent; border-radius: 4px; padding: 0; }"
        "QToolButton:hover { background: rgba(31,111,235,0.10); border-color: rgba(31,111,235,0.35); }"
        "QToolButton[running=\"true\"] { background: rgba(31,111,235,0.20); border-color: #1F6FEB; }"
        "QToolButton:pressed { background: rgba(31,111,235,0.32); border-color: #1F6FEB; }"
        // On the flyout corner only the corner lights up (the click opens the flyout, not the command).
        "QToolButton[corner=\"true\"]:hover { background: transparent; border-color: transparent; }"));
}

void CommandButton::setRunning(bool on)
{
    if (on == m_running) return;
    m_running = on;
    setProperty("running", on);
    style()->unpolish(this);  // re-read the style sheet for the new property value
    style()->polish(this);
    update();
}

// Left and right clicks act like a normal button: it looks pressed while held, and the action
// runs on release over the button (sliding off cancels). The flyout corner opens on press.
void CommandButton::mousePressEvent(QMouseEvent* e)
{
    // The lower-right corner opens the flyout, as the triangle suggests.
    if (e->button() == Qt::LeftButton && inCorner(e->position()) && !m_def.flyout.isEmpty()) {
        emit flyoutRequested(m_def.flyout);
        return;
    }
    if (e->button() == Qt::LeftButton || e->button() == Qt::RightButton) {
        m_pressed = e->button();
        setDown(true);
        return;
    }
    QToolButton::mousePressEvent(e);
}

void CommandButton::mouseReleaseEvent(QMouseEvent* e)
{
    if (e->button() != m_pressed) {
        QToolButton::mouseReleaseEvent(e);
        return;
    }
    const Qt::MouseButton which = m_pressed;
    m_pressed = Qt::NoButton;
    setDown(false);
    if (!rect().contains(e->position().toPoint())) return;
    if (which == Qt::RightButton)
        emit actionRequested(m_def.right.isEmpty() ? m_def.left : m_def.right);
    else
        emit actionRequested(m_def.left);
}

namespace {
const double kCorner = 13;  // side of the corner that opens the flyout, in pixels
}  // namespace

bool CommandButton::inCorner(const QPointF& p) const
{
    // Below the diagonal through the corner square: the triangle the cursor sees when it grows.
    return !m_def.flyout.isEmpty() && (width() - p.x()) + (height() - p.y()) <= kCorner + 1;
}

void CommandButton::setOverCorner(bool on)
{
    m_overCorner = on;
    setProperty("corner", on);
    style()->unpolish(this);  // re-read the style sheet for the new property value
    style()->polish(this);
    update();
}

void CommandButton::mouseMoveEvent(QMouseEvent* e)
{
    const bool over = inCorner(e->position());
    if (over != m_overCorner) setOverCorner(over);
    QToolButton::mouseMoveEvent(e);
}

void CommandButton::leaveEvent(QEvent* e)
{
    if (m_overCorner) setOverCorner(false);
    QToolButton::leaveEvent(e);
}

bool CommandButton::event(QEvent* e)
{
    // Over the corner, the tooltip names the flyout it opens.
    if (e->type() == QEvent::ToolTip && m_overCorner) {
        QToolTip::showText(static_cast<QHelpEvent*>(e)->globalPos(), m_flyoutTip, this);
        return true;
    }
    return QToolButton::event(e);
}

void CommandButton::paintEvent(QPaintEvent* e)
{
    QToolButton::paintEvent(e);
    if (m_def.flyout.isEmpty()) return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const double w = width(), h = height();
    if (m_overCorner) {
        // Grown: the whole corner, light blue with a blue edge.
        const QPointF tri[3] = {{w - 0.5, h - kCorner}, {w - 0.5, h - 0.5}, {w - kCorner, h - 0.5}};
        p.setPen(QPen(QColor(31, 111, 235), 1.25));
        p.setBrush(QColor(31, 111, 235, 60));
        p.drawPolygon(tri, 3);
        return;
    }
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(110, 110, 110));
    const QPointF tri[3] = {{w - 1.0, h - 7.0}, {w - 1.0, h - 1.0}, {w - 7.0, h - 1.0}};
    p.drawPolygon(tri, 3);
}

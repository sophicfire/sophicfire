// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 44D (docs/commands/nodes_handles.md): node handles in the viewports. See NodeHandlesUi.h.
#include "NodeHandlesUi.h"

#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QTimer>
#include <cmath>

#include "Language.h"
#include "NodeEditor.h"
#include "core/nodes/NodeKinds.h"

namespace hd = dn::nodes::handles;

namespace {

// Our own handle colours: a warm yellow with a dark rim (reads on light and dark backgrounds), white while held, grey
// when the value cannot be dragged here.
const QColor kFill(245, 194, 17), kRim(43, 47, 54), kHeld(255, 255, 255), kLocked(150, 156, 164);

bool finite(const ON_2dPoint& p) { return std::isfinite(p.x) && std::isfinite(p.y); }
QPointF q(const ON_2dPoint& p) { return {p.x, p.y}; }

}  // namespace

NodeHandleController::NodeHandleController(NodeEditorWindow* editor) : QObject(editor), m_editor(editor)
{
    setObjectName(QStringLiteral("nodeHandles"));
    m_timer = new QTimer(this);
    m_timer->setInterval(16);
    connect(m_timer, &QTimer::timeout, this, &NodeHandleController::tick);
    if (editor)
        connect(editor, &NodeEditorWindow::passDone, this, [this] {
            if (m_drag) ++m_stats.passes;
            if (m_drag && m_pending) tick();
        });
}

bool NodeHandleController::shown() const { return m_editor && m_editor->previewShown() && !m_handles.empty(); }

void NodeHandleController::refresh()
{
    if (m_drag || m_pressed >= 0) {
        m_refreshWanted = true;
        return;
    }
    m_refreshWanted = false;
    std::vector<hd::Handle> hs;
    if (m_editor && m_editor->previewShown()) hs = hd::shownHandles(m_editor->graph(), m_editor->selectedNodes());
    const bool same = hs.size() == m_handles.size() && std::equal(hs.begin(), hs.end(), m_handles.begin(), [](const hd::Handle& a, const hd::Handle& b) {
                          return a.node == b.node && a.id == b.id && a.value.number == b.value.number && a.value.point == b.value.point &&
                                 a.frame.origin == b.frame.origin && a.frame.zaxis == b.frame.zaxis && a.editable == b.editable;
                      });
    m_handles = std::move(hs);
    if (m_hover >= int(m_handles.size())) m_hover = -1;
    if (!same) emit changed();
}

hd::HandleValue NodeHandleController::shownValue(int index) const
{
    if (m_drag && index == m_pressed) return m_drag->value();
    return index >= 0 && index < int(m_handles.size()) ? m_handles[size_t(index)].value : hd::HandleValue{};
}

bool NodeHandleController::hover(const View& v, const QPointF& at)
{
    if (m_drag || !shown()) return false;
    const int h = hd::pick(m_handles, v.project, ON_2dPoint(at.x(), at.y()));
    if (h == m_hover) return false;
    m_hover = h;
    emit changed();
    return true;
}

bool NodeHandleController::press(const View& v, const QPointF& at, Qt::KeyboardModifiers)
{
    if (!shown() || m_drag) return false;
    const int h = hd::pick(m_handles, v.project, ON_2dPoint(at.x(), at.y()));
    if (h < 0) return false;
    m_pressed = h;
    m_hover = h;
    m_pressAt = at;
    m_recorded = false;
    m_pending.reset();
    m_stats = {};
    m_dragClock.start();
    emit changed();
    return true;  // a locked handle takes the press too (says why when let go)
}

bool NodeHandleController::move(const View& v, const QPointF& at, Qt::KeyboardModifiers mods)
{
    if (m_pressed < 0) return false;
    const hd::Handle& h = m_handles[size_t(m_pressed)];
    if (!m_drag) {
        if (std::hypot(at.x() - m_pressAt.x(), at.y() - m_pressAt.y()) < 3 || !h.editable) return true;
        m_drag.emplace(h, v.ray(m_pressAt));
        m_sinceWrite.start();
        m_timer->start();
    }
    ++m_stats.moves;
    hd::DragOptions o;
    o.cplane = v.cplane;
    // Shift: no snapping (a free drag); Alt: points move up and down (along the construction plane's normal).
    if (!(mods & Qt::ShiftModifier)) {
        if (v.snap && h.shape != hd::Shape::Angle) o.snap = v.snap(at);
        o.gridStep = v.gridStep;
        o.angleStep = v.gridStep > 0 ? 5 : 0;
    }
    o.vertical = mods & Qt::AltModifier;
    if (auto val = m_drag->update(v.ray(at), o)) {
        m_pending = *val;
        if (m_editor && !m_editor->computing() && m_sinceWrite.elapsed() >= 15) writePending(false);
    }
    emit changed();
    return true;
}

void NodeHandleController::tick()
{
    if (!m_drag) {
        m_timer->stop();
        return;
    }
    if (m_pending && m_editor && !m_editor->computing() && m_sinceWrite.elapsed() >= 15) writePending(false);
}

void NodeHandleController::writePending(bool final)
{
    if (!m_editor || !m_drag) return;
    const hd::HandleValue value = m_pending ? *m_pending : m_drag->value();
    m_pending.reset();
    const hd::Handle& h = m_drag->handle();
    auto change = [&] { hd::apply(m_editor->graph(), h, value); };
    const bool ok = m_recorded ? m_editor->edit(QString(), change) : m_editor->edit(qtr("Drag %1", QString::fromStdString(h.input)), change);
    if (ok) {
        m_recorded = true;
        ++m_stats.writes;
    }
    m_sinceWrite.restart();
    (void)final;
}

bool NodeHandleController::release(const View&, const QPointF&, Qt::KeyboardModifiers)
{
    if (m_pressed < 0) return false;
    const int index = m_pressed;
    if (m_drag) {
        if (m_pending || (m_drag->moved() && !m_recorded)) writePending(true);
        if (m_editor && m_recorded) m_editor->liveEditDone();  // card NODEDRAG: the document's text, the final value now
        m_stats.dragMs = double(m_dragClock.elapsed());
        m_timer->stop();
        if (m_editor)
            m_editor->say(qtr("%1: %2", QString::fromStdString(m_drag->handle().input),
                              QString::fromStdString(hd::valueText(m_drag->handle(), m_drag->value()))));
        m_drag.reset();
        m_pressed = -1;
        refresh();
        emit changed();
        return true;
    }
    m_pressed = -1;
    // A click without dragging: type the value (or hear why it cannot change here).
    const hd::Handle h = m_handles[size_t(index)];
    if (!h.editable) {
        if (m_editor) m_editor->say(qtr("%1 cannot be dragged here: %2.", QString::fromStdString(h.input), QString::fromStdString(h.why)));
    } else if (ask) {
        if (const auto text = ask(h, QString::fromStdString(hd::valueText(h, h.value))))
            if (!typeValue(index, *text) && m_editor) m_editor->say(qtr("Not a value for %1: %2", QString::fromStdString(h.input), *text));
    }
    if (m_refreshWanted) refresh();
    emit changed();
    return true;
}

void NodeHandleController::cancel()
{
    if (m_pressed < 0) return;
    m_timer->stop();
    const bool undoIt = m_recorded;
    m_drag.reset();
    m_pending.reset();
    m_pressed = -1;
    m_recorded = false;
    if (undoIt && m_editor) m_editor->undo();
    refresh();
    emit changed();
}

bool NodeHandleController::typeValue(int index, const QString& text)
{
    if (!m_editor || index < 0 || index >= int(m_handles.size())) return false;
    const hd::Handle h = m_handles[size_t(index)];
    const auto v = hd::readTyped(h, text.toStdString());
    if (!h.editable || !v) return false;
    if (!m_editor->edit(qtr("Set %1", QString::fromStdString(h.input)), [&] { hd::apply(m_editor->graph(), h, *v); })) return false;
    refresh();
    return true;
}

void NodeHandleController::paint(QPainter& p, const dn::Projector& project, const void* view) const
{
    if (!shown()) return;
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    auto pen = [](const QColor& c, double w, bool dashed = false) {
        QPen pn(c, w);
        pn.setCapStyle(Qt::RoundCap);
        pn.setJoinStyle(Qt::RoundJoin);
        if (dashed) pn.setStyle(Qt::DashLine);
        return pn;
    };
    QFont f = p.font();
    if (f.pointSizeF() > 0) f.setPointSizeF(std::max(8.0, f.pointSizeF() * 0.95));
    p.setFont(f);
    for (int i = 0; i < int(m_handles.size()); ++i) {
        const hd::Handle& h = m_handles[size_t(i)];
        const hd::HandleValue v = shownValue(i);
        const bool held = m_drag && i == m_pressed, hot = held || i == m_hover;
        const QColor fill = !h.editable ? kLocked : held ? kHeld : kFill;
        const double w = hot ? 3.0 : 2.0;
        // The line part: the arrow's shaft, the ring, the arc (with its two spokes), the vector.
        std::vector<ON_3dPoint> pts = hd::outline(h, v, 72);
        QPolygonF line;
        bool ok = true;
        for (const ON_3dPoint& w3 : pts) {
            const ON_2dPoint s = project(w3);
            if (!finite(s)) {
                ok = false;
                break;
            }
            line << q(s);
        }
        if (!ok) continue;
        if (h.shape == hd::Shape::Angle && line.size() >= 2) {
            const QPointF c = q(project(h.frame.origin));
            p.setPen(pen(kRim, 1.0, true));
            p.drawLine(c, line.front());
            p.drawLine(c, line.back());
        }
        if (line.size() >= 2) {
            p.setPen(pen(kRim, w + 2.0, !h.editable));
            p.drawPolyline(line);
            p.setPen(pen(fill, w, !h.editable));
            p.drawPolyline(line);
        }
        // The grip: an arrowhead (Arrow), a round knob (Ring, Angle), a square (Point, Vector), a diamond (Plane).
        const ON_2dPoint g2 = project([&] {
            hd::Handle at = h;
            at.value = v;
            return at.grip();
        }());
        if (!finite(g2)) continue;
        const QPointF g = q(g2);
        const double r = hot ? 7.0 : 5.5;
        QPainterPath knob;
        if (h.shape == hd::Shape::Arrow && line.size() == 2 && QLineF(line[0], line[1]).length() > 1) {
            const QPointF dir = (line[1] - line[0]) / QLineF(line[0], line[1]).length();
            const QPointF side(-dir.y(), dir.x());
            knob.moveTo(g + dir * r * 1.6);
            knob.lineTo(g - dir * r * 0.6 + side * r);
            knob.lineTo(g - dir * r * 0.6 - side * r);
            knob.closeSubpath();
        } else if (h.shape == hd::Shape::Ring || h.shape == hd::Shape::Angle || h.shape == hd::Shape::Arrow) {
            knob.addEllipse(g, r, r);
        } else if (h.shape == hd::Shape::Plane) {
            knob.moveTo(g + QPointF(0, -r * 1.2));
            knob.lineTo(g + QPointF(r * 1.2, 0));
            knob.lineTo(g + QPointF(0, r * 1.2));
            knob.lineTo(g + QPointF(-r * 1.2, 0));
            knob.closeSubpath();
        } else {
            knob.addRect(QRectF(g - QPointF(r, r), QSizeF(2 * r, 2 * r)));
        }
        p.setPen(pen(kRim, 1.5));
        p.setBrush(fill);
        p.drawPath(knob);
        p.setBrush(Qt::NoBrush);
        // The value beside the grip while it is pointed at or held.
        if (hot && (!m_mouseView || !view || view == m_mouseView)) {
            const QString text = QString::fromStdString(hd::label(h, v)) + (h.editable ? QString() : QStringLiteral(" (") + qtr("locked") + QStringLiteral(")"));
            const QFontMetricsF fm(p.font());
            QRectF box(g + QPointF(12, -fm.height() - 6), QSizeF(fm.horizontalAdvance(text) + 10, fm.height() + 4));
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(43, 47, 54, 220));
            p.drawRoundedRect(box, 4, 4);
            p.setPen(Qt::white);
            p.drawText(box, Qt::AlignCenter, text);
            p.setBrush(Qt::NoBrush);
        }
    }
    p.restore();
}

void addNodeHandleActions(QMenu& menu, NodeEditorWindow* editor, dn::nodes::NodeId id)
{
    using namespace dn::nodes;
    const Graph& g = editor->graph();
    const Node* n = g.node(id);
    const NodeKind* k = n ? findKind(n->kind) : nullptr;
    if (!k) return;
    QMenu* sub = menu.addMenu(qtr("Viewport Handles"));
    sub->setObjectName(QStringLiteral("nodeHandlesMenu"));
    QAction* pin = sub->addAction(qtr("Always Show"), editor, [editor, id] {
        const Node* m = editor->graph().node(id);
        const bool on = m && m->prop(hd::kPinProp) == "1";
        editor->edit(on ? qtr("Hide Handles") : qtr("Show Handles"),
                     [&] { editor->graph().setProp(id, hd::kPinProp, on ? std::string() : std::string("1"), false); });
    });
    pin->setObjectName(QStringLiteral("nodeHandlesPin"));
    pin->setCheckable(true);
    pin->setChecked(n->prop(hd::kPinProp) == "1");
    pin->setToolTip(qtr("Show this node's handles in the viewports even when it is not selected"));
    // An arrow for a number input, along an axis.
    const std::vector<hd::ExtraArrow> arrows = hd::readExtraArrows(n->prop(hd::kArrowsProp));
    bool any = false;
    for (const Port& p : k->inputs) {
        if (p.type != Type::Number && p.type != Type::Integer) continue;
        bool declared = false;
        for (const hd::Decl& d : hd::handleDecls(n->kind)) declared = declared || d.input == p.name;
        if (declared) continue;
        if (!any) sub->addSeparator();
        any = true;
        QMenu* axes = sub->addMenu(qtr("Arrow for %1", NodeEditorWindow::nodeWord(p.name)));
        axes->setObjectName(QStringLiteral("nodeHandlesArrow.") + QString::fromStdString(p.name));
        std::string now;
        for (const auto& a : arrows)
            if (a.input == p.name) now = hd::writeExtraArrows({a}).substr(p.name.size() + 1);
        for (const char* ax : {"", "x", "y", "z", "-x", "-y", "-z"}) {
            const QString text = *ax ? QString::fromLatin1(ax).toUpper() : qtr("None");
            QAction* a = axes->addAction(text, editor, [editor, id, name = p.name, axis = std::string(ax)] {
                const Node* m = editor->graph().node(id);
                if (!m) return;
                std::vector<hd::ExtraArrow> list;
                for (const auto& e : hd::readExtraArrows(m->prop(hd::kArrowsProp)))
                    if (e.input != name) list.push_back(e);
                if (!axis.empty()) list.push_back({name, *hd::readAxis(axis)});
                editor->edit(qtr("Handle Arrow"), [&] { editor->graph().setProp(id, hd::kArrowsProp, hd::writeExtraArrows(list), false); });
            });
            a->setObjectName(QStringLiteral("axis.") + QString::fromLatin1(*ax ? ax : "none"));
            a->setCheckable(true);
            a->setChecked(now == ax);
        }
    }
}

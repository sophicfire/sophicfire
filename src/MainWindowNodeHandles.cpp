// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 44D (docs/commands/nodes_handles.md): node handles in the viewports. The controller (NodeHandlesUi.h) is hooked to
// every viewport by an event filter on the application (presses on a handle are taken, the rest goes on as before) and
// one painter drawn over every viewport; the control channel's nodes op=handles lists them, op=handledrag drags one
// with synthetic mouse events and times the frames. Nothing else in the viewport changes.
#include <QApplication>
#include <QElapsedTimer>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonObject>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QThread>
#include <algorithm>
#include <cmath>
#include <numeric>

#include "Language.h"
#include "MainWindow.h"
#include "NodeEditor.h"
#include "NodeHandlesUi.h"
#include "ViewportWidget.h"
#include "core/Snap.h"
#include "core/nodes/NodeKinds.h"

namespace hd = dn::nodes::handles;
using dn::nodes::NodeId;

namespace {

dn::Projector projectorOf(const ViewportWidget* vp)
{
    return [vp](const ON_3dPoint& p) {
        if (!vp->inFrontOfCamera(p) || vp->clippedAway(p)) return ON_2dPoint(ON_DBL_QNAN, ON_DBL_QNAN);
        const QPointF s = vp->worldToScreen(p);
        return ON_2dPoint(s.x(), s.y());
    };
}

class HandleFilter : public QObject {
public:
    HandleFilter(NodeHandleController* c, std::function<NodeHandleController::View(ViewportWidget*)> view, std::function<bool()> allowed)
        : QObject(c), m_c(c), m_view(std::move(view)), m_allowed(std::move(allowed))
    {
        setObjectName(QStringLiteral("nodeHandlesFilter"));
    }

protected:
    bool eventFilter(QObject* o, QEvent* e) override
    {
        const QEvent::Type t = e->type();
        if (t == QEvent::KeyPress && m_c && m_c->dragging() && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Escape) {
            m_c->cancel();
            return true;
        }
        if (t != QEvent::MouseButtonPress && t != QEvent::MouseMove && t != QEvent::MouseButtonRelease) return false;
        auto* vp = qobject_cast<ViewportWidget*>(o);
        if (!vp || !m_c) return false;
        auto* me = static_cast<QMouseEvent*>(e);
        const QPointF at = me->position();
        if (t == QEvent::MouseButtonPress) {
            if (me->button() != Qt::LeftButton || (me->modifiers() & (Qt::ControlModifier | Qt::MetaModifier)) || !m_allowed()) return false;
            if (!m_c->shown()) return false;
            m_c->setMouseView(vp);
            if (!m_c->press(m_view(vp), at, me->modifiers())) return false;
            m_vp = vp;
            return true;
        }
        if (t == QEvent::MouseMove) {
            if (m_vp && vp == m_vp && (me->buttons() & Qt::LeftButton)) return m_c->move(m_view(vp), at, me->modifiers());
            if (!me->buttons() && m_c->shown()) {
                m_c->setMouseView(vp);
                m_c->hover(m_view(vp), at);
            }
            return false;
        }
        if (me->button() == Qt::LeftButton && m_vp && vp == m_vp) {
            m_vp = nullptr;
            return m_c->release(m_view(vp), at, me->modifiers());
        }
        return false;
    }

private:
    QPointer<NodeHandleController> m_c;
    std::function<NodeHandleController::View(ViewportWidget*)> m_view;
    std::function<bool()> m_allowed;
    QPointer<ViewportWidget> m_vp;
};

QJsonArray xyz(const ON_3dPoint& p) { return {p.x, p.y, p.z}; }

}  // namespace

void MainWindow::installNodeHandles()
{
    if (m_nodeHandles || !m_nodeEditor) return;
    auto* c = new NodeHandleController(m_nodeEditor);
    m_nodeHandles = c;
    c->ask = [this](const hd::Handle& h, const QString& current) -> std::optional<QString> {
        bool ok = false;
        const QString label = h.shape == hd::Shape::Point || h.shape == hd::Shape::Plane || h.shape == hd::Shape::Vector
                                  ? qtr("%1 (x,y,z):", QString::fromStdString(h.input))
                                  : qtr("%1:", QString::fromStdString(h.input));
        QString shown = current;
        shown.remove(QChar(0x00B0));
        const QString text = QInputDialog::getText(this, qtr("Handle"), label, QLineEdit::Normal, shown, &ok);
        if (!ok) return std::nullopt;
        return text;
    };
    auto view = [this](ViewportWidget* vp) {
        NodeHandleController::View v;
        v.project = projectorOf(vp);
        v.ray = [vp](const QPointF& s) { return vp->viewRay(s); };
        v.cplane = vp->cplane();
        v.gridStep = gridSnapStep(vp);
        v.snap = [this, vp](const QPointF& s) -> std::optional<ON_3dPoint> {
            const dn::SnapResult r = dn::findSnap(m_doc, projectorOf(vp), ON_2dPoint(s.x(), s.y()), snapSettings(vp));
            if (!r) return std::nullopt;
            return r.point;
        };
        return v;
    };
    qApp->installEventFilter(new HandleFilter(c, view, [this] { return !m_runner.active(); }));
    connect(c, &NodeHandleController::changed, this, [this] {
        for (ViewportWidget* v : m_viewports) v->update();
    });
    QPointer<NodeHandleController> guard(c);
    ViewportWidget::setHandlePainter([guard](const ViewportWidget* vp, QPainter& p) {
        if (guard) guard->paint(p, projectorOf(vp), vp);
    });
    c->refresh();
}

QJsonObject MainWindow::nodeHandlesControl(const QJsonObject& req)
{
    const QString op = req.value(QStringLiteral("op")).toString();
    NodeEditorWindow* ed = nodeEditor(true);
    installNodeHandles();
    NodeHandleController* c = m_nodeHandles;
    auto fail = [](const QString& why) { return QJsonObject{{"ok", false}, {"error", why}}; };
    if (!c) return fail(QStringLiteral("The node handles are not ready."));
    const dn::nodes::Graph& g = ed->graph();
    auto row = [&](const hd::Handle& h, const hd::HandleValue& v) {
        QJsonObject o{{"node", qint64(h.node)},
                      {"handle", QString::fromStdString(h.id)},
                      {"shape", QString::fromLatin1(hd::shapeName(h.shape))},
                      {"input", QString::fromStdString(h.input)},
                      {"editable", h.editable}};
        if (h.shape == hd::Shape::Arrow || h.shape == hd::Shape::Ring || h.shape == hd::Shape::Angle) o["value"] = v.number;
        else o["value"] = xyz(v.point);
        hd::Handle at = h;
        at.value = v;
        o["grip"] = xyz(at.grip());
        if (h.shape == hd::Shape::Arrow) {
            o["base"] = xyz(h.frame.origin);
            o["direction"] = xyz(ON_3dPoint(h.frame.zaxis));
            if (h.scale != 1) o["unit_length"] = h.scale;
        } else if (h.shape == hd::Shape::Ring || h.shape == hd::Shape::Angle) {
            o["center"] = xyz(h.frame.origin);
            o["normal"] = xyz(ON_3dPoint(h.frame.zaxis));
        } else if (h.shape == hd::Shape::Vector) {
            o["base"] = xyz(h.frame.origin);
        }
        if (!h.editable) o["why"] = QString::fromStdString(h.why);
        else {
            // How to set it without dragging: the existing ops (set on the node that holds the value).
            QJsonArray inputs;
            for (const auto& i : h.target.inputs) inputs.append(QString::fromStdString(i));
            QJsonObject set{{"op", "set"}, {"id", qint64(h.target.node)}};
            if (h.target.inputs.size() == 1) set["port"] = QString::fromStdString(h.target.inputs[0]);
            else set["ports"] = inputs;
            if (h.target.min) set["min"] = *h.target.min;
            if (h.target.max) set["max"] = *h.target.max;
            if (h.target.integer) set["whole"] = true;
            o["set"] = set;
        }
        return o;
    };
    if (op == u"handles") {
        std::vector<hd::Handle> hs;
        const bool one = req.contains(QStringLiteral("id"));
        if (one) {
            const NodeId id = NodeId(req.value(QStringLiteral("id")).toVariant().toULongLong());
            if (!g.node(id)) return fail(QStringLiteral("No such node %1 (op=state lists them).").arg(qulonglong(id)));
            hs = hd::handlesOf(g, id);
        } else {
            c->refresh();
            hs = c->handles();
        }
        QJsonArray rows;
        for (const auto& h : hs) rows.append(row(h, h.value));
        QJsonObject out{{"ok", true}, {"handles", rows}};
        if (!one) {
            QJsonArray sel;
            for (NodeId n : ed->selectedNodes()) sel.append(qint64(n));
            out["selected"] = sel;
            out["shown"] = c->shown();
        }
        if (hs.empty())
            out["note"] = one ? QStringLiteral("This node has no handles. Point and plane inputs get a dot; prop id key=handles.arrows value=\"Input:z\" "
                                               "gives a number input an arrow.")
                              : QStringLiteral("No handles shown: select a node with handles (op=select ids=[...]) or pin one (prop key=handles.pin value=1).");
        return out;
    }
    // op=handledrag (the control channel only): drags a handle with synthetic mouse events in a viewport and times the
    // frames. id= node, handle= its id, viewport= (Perspective), to=[x,y,z] (where the cursor goes, in the world) or
    // dx= dy= (pixels), steps= (20), shift= (no snapping), alt=, release=true.
    if (op == u"handledrag") {
        const NodeId id = NodeId(req.value(QStringLiteral("id")).toVariant().toULongLong());
        const std::string hid = req.value(QStringLiteral("handle")).toString().toStdString();
        if (!g.node(id)) return fail(QStringLiteral("No such node."));
        const QString title = req.value(QStringLiteral("viewport")).toString(QStringLiteral("Perspective"));
        ViewportWidget* vp = nullptr;
        for (ViewportWidget* v : m_viewports)
            if (v->title().compare(title, Qt::CaseInsensitive) == 0) vp = v;
        if (!vp) return fail(QStringLiteral("No viewport %1.").arg(title));
        if (!c->dragging()) {
            const auto sel = ed->selectedNodes();
            if (std::find(sel.begin(), sel.end(), id) == sel.end()) ed->selectNodes({id});
            c->refresh();
        }
        int index = -1;
        for (size_t i = 0; i < c->handles().size(); ++i)
            if (c->handles()[i].node == id && c->handles()[i].id == hid) index = int(i);
        if (index < 0) {
            QStringList have;
            for (const auto& h : hd::handlesOf(g, id)) have << QString::fromStdString(h.id);
            return fail(QStringLiteral("Node %1 shows no handle %2 (it has: %3).").arg(qulonglong(id)).arg(QString::fromStdString(hid), have.join(QStringLiteral(", "))));
        }
        const hd::Handle before = c->handles()[size_t(index)];
        const QPointF start = vp->worldToScreen(before.grip());
        QPointF end = start;
        if (req.value(QStringLiteral("to")).isArray()) {
            const QJsonArray a = req.value(QStringLiteral("to")).toArray();
            end = vp->worldToScreen(ON_3dPoint(a.at(0).toDouble(), a.at(1).toDouble(), a.at(2).toDouble()));
        } else {
            end += QPointF(req.value(QStringLiteral("dx")).toDouble(), req.value(QStringLiteral("dy")).toDouble());
        }
        const int steps = std::clamp(req.value(QStringLiteral("steps")).toInt(20), 1, 2000);
        Qt::KeyboardModifiers mods = Qt::NoModifier;
        if (req.value(QStringLiteral("shift")).toBool()) mods |= Qt::ShiftModifier;
        if (req.value(QStringLiteral("alt")).toBool()) mods |= Qt::AltModifier;
        auto send = [vp, mods](QEvent::Type type, const QPointF& pos, Qt::MouseButton button, Qt::MouseButtons buttons) {
            QMouseEvent e(type, pos, vp->mapToGlobal(pos), button, buttons, mods);
            QApplication::sendEvent(vp, &e);
        };
        send(QEvent::MouseButtonPress, start, Qt::LeftButton, Qt::LeftButton);
        if (!c->dragging() && c->hovered() != index) {
            send(QEvent::MouseButtonRelease, start, Qt::LeftButton, Qt::NoButton);
            return fail(QStringLiteral("The press at the handle's grip (%1, %2 px) did not take it (another handle or nothing there).").arg(start.x()).arg(start.y()));
        }
        // Each step: a mouse move, the viewport drawn at once, the events of the turn handled; timed.
        std::vector<double> ms;
        ms.reserve(size_t(steps));
        QElapsedTimer all;
        all.start();
        for (int i = 1; i <= steps; ++i) {
            QElapsedTimer t;
            t.start();
            send(QEvent::MouseMove, start + (end - start) * (double(i) / steps), Qt::NoButton, Qt::LeftButton);
            vp->repaint();
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
            ms.push_back(t.nsecsElapsed() / 1e6);
        }
        const double dragWall = all.nsecsElapsed() / 1e6;
        const hd::HandleValue live = c->shownValue(index);
        const bool release = req.value(QStringLiteral("release")).toBool(true);
        if (release) send(QEvent::MouseButtonRelease, end, Qt::LeftButton, Qt::NoButton);
        // Wait for the graph (at most 60 s).
        QElapsedTimer w;
        w.start();
        while (ed->computing() && w.elapsed() < 60000) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
            QThread::msleep(2);
        }
        const double settleMs = double(w.elapsed());
        c->refresh();
        for (ViewportWidget* v : m_viewports) v->repaint();
        std::vector<double> sorted = ms;
        std::sort(sorted.begin(), sorted.end());
        const double mean = std::accumulate(ms.begin(), ms.end(), 0.0) / double(ms.size());
        QJsonObject frames{{"steps", steps},
                           {"mean_ms", mean},
                           {"median_ms", sorted[sorted.size() / 2]},
                           {"p90_ms", sorted[std::min(sorted.size() - 1, size_t(sorted.size() * 0.9))]},
                           {"max_ms", sorted.back()},
                           {"drag_ms", dragWall},
                           {"settle_ms", settleMs}};
        const auto& st = c->stats();
        QJsonObject out{{"ok", true},
                        {"before", row(before, before.value)},
                        {"dragged", row(before, live)},
                        {"frames", frames},
                        {"moves", st.moves},
                        {"writes", st.writes},
                        {"passes", st.passes},
                        {"released", release}};
        for (const auto& h : c->handles())
            if (h.node == before.node && h.id == before.id) out["after"] = row(h, h.value);
        return out;
    }
    return fail(QStringLiteral("Unknown handles op."));
}

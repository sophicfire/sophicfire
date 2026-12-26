// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 47B (docs/commands/tracery.md §13): a tracery arc's grips in the viewports. The controller (TraceryHandlesUi.h)
// is hooked to every viewport by an event filter on the application (presses on a grip are taken, the rest goes on as
// before) and one painter over every viewport; the control channel's tracery_ui lists the grips and drags one with
// synthetic mouse events (the live test and its pictures). Nothing else in the viewport changes.
#include <QApplication>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonObject>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <algorithm>
#include <cmath>

#include "MainWindow.h"
#include "TraceryHandlesUi.h"
#include "TraceryPanel.h"
#include "ViewportWidget.h"
#include "core/TraceryDoc.h"

namespace tr = dn::tracery;

namespace {

dn::Projector traceryProjector(const ViewportWidget* vp)
{
    return [vp](const ON_3dPoint& p) {
        if (!vp->inFrontOfCamera(p) || vp->clippedAway(p)) return ON_2dPoint(ON_DBL_QNAN, ON_DBL_QNAN);
        const QPointF s = vp->worldToScreen(p);
        return ON_2dPoint(s.x(), s.y());
    };
}

TraceryHandleController::View traceryView(ViewportWidget* vp)
{
    TraceryHandleController::View v;
    v.project = traceryProjector(vp);
    v.ray = [vp](const QPointF& s) { return vp->viewRay(s); };
    return v;
}

class TraceryFilter : public QObject {
public:
    TraceryFilter(TraceryHandleController* c, std::function<bool()> allowed) : QObject(c), m_c(c), m_allowed(std::move(allowed))
    {
        setObjectName(QStringLiteral("traceryHandlesFilter"));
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
            if ((me->button() != Qt::LeftButton && me->button() != Qt::RightButton) || (me->modifiers() & (Qt::ControlModifier | Qt::MetaModifier)) ||
                !m_allowed() || !m_c->shown())
                return false;
            if (!m_c->press(traceryView(vp), at, me->button(), me->modifiers())) return false;
            m_vp = vp;
            m_button = me->button();
            return true;
        }
        if (t == QEvent::MouseMove) {
            if (m_vp && vp == m_vp && m_c->dragging()) return m_c->move(traceryView(vp), at, me->modifiers());
            if (!me->buttons() && m_c->shown()) m_c->hover(traceryView(vp), at);
            return false;
        }
        if (m_vp && vp == m_vp && me->button() == m_button) {
            m_vp = nullptr;
            return m_c->release(traceryView(vp), at, me->modifiers());
        }
        return false;
    }

private:
    QPointer<TraceryHandleController> m_c;
    std::function<bool()> m_allowed;
    QPointer<ViewportWidget> m_vp;
    Qt::MouseButton m_button = Qt::NoButton;
};

QJsonArray xy(tr::Vec2 p) { return {p.x, p.y}; }

}  // namespace

void MainWindow::installTraceryHandles()
{
    if (m_traceryHandles) return;
    auto* c = new TraceryHandleController(m_doc, this);
    m_traceryHandles = c;
    qApp->installEventFilter(new TraceryFilter(c, [this] { return !m_runner.active(); }));
    connect(c, &TraceryHandleController::changed, this, [this] {
        for (ViewportWidget* v : m_viewports) v->update();
    });
    connect(c, &TraceryHandleController::message, this, [this](const QString& s) { say(s); });
    QPointer<TraceryHandleController> guard(c);
    QPointer<MainWindow> self(this);
    ViewportWidget::setTraceryPainter([guard, self](const ViewportWidget* vp, QPainter& p) {
        // The Tracery panel's construction (its replay, the step clicked, a check's place) under the grips.
        if (self && self->m_traceryPanel && self->m_traceryPanel->overlayShown()) self->m_traceryPanel->paintOverlay(p, traceryProjector(vp));
        if (guard) guard->paint(p, traceryProjector(vp));
    });
}

// tracery_ui (the control channel only; tests and pictures): op=handles (the selected tracery curve's grips, with where
// they are in a viewport), op=drag (graph=, key=, handle=, to=[x,y] in the graph's plane, viewport=, steps=, alt=,
// shift=, release=true: a grip dragged with synthetic mouse events, timed), op=release (ends a drag left open),
// op=hold (key=, handle=: a right-click on a grip), op=cancel.
QJsonObject MainWindow::traceryUiRequest(const QJsonObject& req)
{
    auto fail = [](const QString& why) { return QJsonObject{{"ok", false}, {"error", why}}; };
    installTraceryHandles();
    TraceryHandleController* c = m_traceryHandles;
    const QString op = req.value(QStringLiteral("op")).toString();
    const QString title = req.value(QStringLiteral("viewport")).toString(QStringLiteral("Top"));
    ViewportWidget* vp = nullptr;
    for (ViewportWidget* v : m_viewports)
        if (!vp && v->isVisible() && v->title().compare(title, Qt::CaseInsensitive) == 0) vp = v;  // the shown one
    if (!vp) return fail(QStringLiteral("No viewport %1.").arg(title));
    auto send = [vp](QEvent::Type type, const QPointF& pos, Qt::MouseButton button, Qt::MouseButtons buttons, Qt::KeyboardModifiers mods) {
        QMouseEvent e(type, pos, vp->mapToGlobal(pos), button, buttons, mods);
        QApplication::sendEvent(vp, &e);
    };
    auto rows = [&]() {
        QJsonArray a;
        for (const tr::Handle& h : c->handles()) {
            const QPointF s = vp->worldToScreen(c->graphName().empty() ? ON_3dPoint(h.at.x, h.at.y, 0) : [&] {
                auto g = tr::loadGraph(m_doc, c->graphName());
                return g ? g->plane.PointAt(h.at.x, h.at.y) : ON_3dPoint(h.at.x, h.at.y, 0);
            }());
            QJsonObject o{{"id", QString::fromStdString(h.id)}, {"role", QString::fromStdString(h.role)}, {"item", QString::fromStdString(h.item)},
                          {"at", xy(h.at)}, {"screen", QJsonArray{s.x(), s.y()}}, {"editable", h.editable}};
            if (!h.why.empty()) o["why"] = QString::fromStdString(h.why);
            if (h.dof >= 0) o["dof"] = h.dof;
            a.append(o);
        }
        return a;
    };
    auto markers = [&]() {
        QJsonArray a;
        for (const tr::Marker& m : c->markers()) {
            QJsonObject o{{"kind", QString::fromStdString(m.kind)}, {"at", xy(m.at)}, {"text", QString::fromStdString(m.text)}};
            if (!m.paths.empty()) {
                int n = 0;
                for (const auto& p : m.paths) n += int(p.size());
                o["points"] = n;
            }
            a.append(o);
        }
        return a;
    };
    // the curve asked for selected, so its grips show
    if (req.contains(QStringLiteral("graph")) && !c->dragging()) {
        const std::string g = req.value(QStringLiteral("graph")).toString().toStdString();
        const std::string key = req.value(QStringLiteral("key")).toString().toStdString();
        dn::ObjectId id = 0;
        for (const auto& [oid, k] : tr::productObjects(m_doc, g))
            if (k == key) id = oid;
        if (!id) return fail(QStringLiteral("Graph %1 has no curve %2.").arg(QString::fromStdString(g), QString::fromStdString(key)));
        m_doc.clearSelection();
        m_doc.select(id);
        c->refresh();
    }
    if (op == u"handles") {
        c->refresh();
        return {{"ok", true}, {"graph", QString::fromStdString(c->graphName())}, {"key", QString::fromStdString(c->curveKey())}, {"handles", rows()}};
    }
    auto gripOf = [&](const QString& id) -> std::optional<QPointF> {
        for (const QJsonValue& v : rows()) {
            const QJsonObject o = v.toObject();
            if (o.value(QStringLiteral("id")).toString() == id) {
                const QJsonArray s = o.value(QStringLiteral("screen")).toArray();
                return QPointF(s.at(0).toDouble(), s.at(1).toDouble());
            }
        }
        return std::nullopt;
    };
    const QString hid = req.value(QStringLiteral("handle")).toString();
    if (op == u"hold") {
        auto at = gripOf(hid);
        if (!at) return fail(QStringLiteral("No grip %1 shown.").arg(hid));
        send(QEvent::MouseButtonPress, *at, Qt::RightButton, Qt::RightButton, Qt::NoModifier);
        send(QEvent::MouseButtonRelease, *at, Qt::RightButton, Qt::NoButton, Qt::NoModifier);
        auto g = tr::loadGraph(m_doc, c->graphName());
        const std::string product = c->curveKey().substr(0, c->curveKey().find_first_of("#/~"));
        return {{"ok", true}, {"hold", g ? QString::fromStdString(tr::holdOf(*g, product).hold) : QString()}, {"handles", rows()}};
    }
    if (op == u"cancel") {
        c->cancel();
        return {{"ok", true}};
    }
    if (op == u"release") {
        if (!c->dragging()) return fail(QStringLiteral("No drag under way."));
        send(QEvent::MouseButtonRelease, vp->mapFromGlobal(QCursor::pos()), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        return {{"ok", true}, {"note", QString::fromStdString(c->lastNote())}};
    }
    if (op == u"hover") {
        auto at = gripOf(hid);
        if (!at) return fail(QStringLiteral("No grip %1 shown.").arg(hid));
        send(QEvent::MouseMove, *at, Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        for (ViewportWidget* v : m_viewports) v->repaint();
        return {{"ok", true}, {"hovered", c->hovered()}};
    }
    if (op != u"drag") return fail(QStringLiteral("tracery_ui op is handles, drag, release, hold, hover or cancel."));
    auto start = gripOf(hid);
    if (!start) return fail(QStringLiteral("No grip %1 shown (op=handles lists them).").arg(hid));
    const QJsonArray to = req.value(QStringLiteral("to")).toArray();
    auto g = tr::loadGraph(m_doc, c->graphName());
    if (!g || to.size() < 2) return fail(QStringLiteral("to=[x, y] in the graph's plane."));
    const QPointF end = vp->worldToScreen(g->plane.PointAt(to.at(0).toDouble(), to.at(1).toDouble()));
    Qt::KeyboardModifiers mods = Qt::NoModifier;
    if (req.value(QStringLiteral("alt")).toBool()) mods |= Qt::AltModifier;
    if (req.value(QStringLiteral("shift")).toBool()) mods |= Qt::ShiftModifier;
    const int steps = std::clamp(req.value(QStringLiteral("steps")).toInt(24), 1, 1000);
    const size_t undoBefore = m_doc.undoNames().size();
    send(QEvent::MouseButtonPress, *start, Qt::LeftButton, Qt::LeftButton, mods);
    if (!c->dragging()) {
        send(QEvent::MouseButtonRelease, *start, Qt::LeftButton, Qt::NoButton, mods);
        return fail(QStringLiteral("The grip did not start a drag."));
    }
    QElapsedTimer all;
    all.start();
    for (int i = 1; i <= steps; ++i) {
        send(QEvent::MouseMove, *start + (end - *start) * (double(i) / steps), Qt::NoButton, Qt::LeftButton, mods);
        vp->repaint();
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    }
    const double wall = all.nsecsElapsed() / 1e6;
    QJsonObject out{{"ok", true}, {"markers", markers()}, {"frames", QJsonObject{{"steps", steps},
                                                                                 {"mean_ms", c->stats().meanMs},
                                                                                 {"max_ms", c->stats().maxMs},
                                                                                 {"graph_us", c->stats().graphUs},
                                                                                 {"wall_ms", wall}}}};
    if (req.value(QStringLiteral("release")).toBool(true)) {
        send(QEvent::MouseButtonRelease, end, Qt::LeftButton, Qt::NoButton, mods);
        out["note"] = QString::fromStdString(c->lastNote());
        out["undo_steps"] = int(m_doc.undoNames().size() - undoBefore);
        if (auto after = tr::loadGraph(m_doc, c->graphName())) out["text"] = QString::fromStdString(tr::toText(*after));
    }
    out["handles"] = rows();
    return out;
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// One-shot object snaps in the window (docs/commands/osnap_oneshot.md, card osnap_oneshot): typed, from the toolbar's
// snap buttons, from the Osnap row's right-click menu or the Shift + right-click menu in a viewport; the cursor and
// clicks go through dn::OneShotSnaps while one is active.
#include <QCheckBox>
#include <QContextMenuEvent>
#include <QCursor>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>

#include "MainWindow.h"
#include "Language.h"
#include "PlaceholderIcon.h"
#include "ViewportWidget.h"

namespace {

QString menuText(dn::OneShot k)
{
    switch (k) {
    case dn::OneShot::End: return qtr("End (endpoint)");
    case dn::OneShot::Near: return qtr("Near (nearest point)");
    case dn::OneShot::Point: return qtr("Point (point object)");
    case dn::OneShot::Mid: return qtr("Mid (midpoint)");
    case dn::OneShot::Cen: return qtr("Cen (center)");
    case dn::OneShot::Int: return qtr("Int (intersection)");
    case dn::OneShot::Perp: return qtr("Perp (perpendicular to)");
    case dn::OneShot::Tan: return qtr("Tan (tangent to)");
    case dn::OneShot::Quad: return qtr("Quad (quadrant)");
    case dn::OneShot::Knot: return qtr("Knot (knot)");
    case dn::OneShot::Vertex: return qtr("Vertex (vertex)");
    case dn::OneShot::PerpFrom: return qtr("PerpFrom (perpendicular from a curve)");
    case dn::OneShot::TanFrom: return qtr("TanFrom (tangent from a curve)");
    case dn::OneShot::OnCrv: return qtr("OnCrv (on a curve)");
    case dn::OneShot::OnSrf: return qtr("OnSrf (on a surface)");
    case dn::OneShot::OnPolysrf: return qtr("OnPolysrf (on a polysurface)");
    case dn::OneShot::Between: return qtr("Between (between two points)");
    case dn::OneShot::From: return qtr("From (from a base point)");
    case dn::OneShot::AlongLine: return qtr("AlongLine (along a temporary line)");
    case dn::OneShot::AlongParallel: return qtr("AlongParallel (along a parallel line)");
    case dn::OneShot::Multiple: return qtr("MultipleOsnaps (keep using)");
    case dn::OneShot::NoSnap: return qtr("NoSnap (no snap)");
    case dn::OneShot::Percentage: return qtr("Percentage (a percentage along a curve)");  // batch 19
    default: return {};
    }
}

// As the window's own picking projector: points behind the camera or cut away by a clipping plane have no place.
dn::Projector viewProjector(const ViewportWidget* vp)
{
    return [vp](const ON_3dPoint& p) {
        if (!vp->inFrontOfCamera(p) || vp->clippedAway(p)) return ON_2dPoint(ON_DBL_QNAN, ON_DBL_QNAN);
        const QPointF s = vp->worldToScreen(p);
        return ON_2dPoint(s.x(), s.y());
    };
}

}  // namespace

bool MainWindow::oneShotLive() const
{
    return m_runner.active() && dn::promptWantsPoint(m_runner.prompt()) && m_oneShot.active();
}

dn::OneShotQuery MainWindow::oneShotQuery(const ViewportWidget* v, const QPointF& screen, const ON_3dPoint& plain) const
{
    dn::OneShotQuery q;
    q.doc = &m_doc;
    if (v) {
        q.project = viewProjector(v);
        q.cursor = ON_2dPoint(screen.x(), screen.y());
        q.plain = plain;
        if (v->facesHide()) q.distance = [v](const ON_3dPoint& p) { return v->distanceFromViewer(p); };
    }
    q.settings = snapSettings(v);
    q.last = m_runner.orthoBase();  // this command's own last point (none before its first): another command's is no base
    q.extra = m_runner.snapTargets();
    return q;
}

std::optional<dn::OneShotPoint> MainWindow::oneShotAt(const ViewportWidget* v, const QPointF& screen, const ON_3dPoint& onPlane)
{
    if (!oneShotLive()) return std::nullopt;
    auto* vp = const_cast<ViewportWidget*>(v);
    const auto curves = m_runner.snapCurves();  // kept alive for the call
    dn::OneShotQuery q = oneShotQuery(v, screen, orthoed(vp, screen, dragged(vp, screen, onPlane)));
    for (const auto& c : curves) q.extraCurves.push_back(c.get());
    return m_oneShot.at(q);
}

bool MainWindow::oneShotClick(ViewportWidget* v, const QPointF& screen, const ON_3dPoint& onPlane)
{
    if (!oneShotLive()) return false;
    const auto curves = m_runner.snapCurves();
    dn::OneShotQuery q = oneShotQuery(v, screen, orthoed(v, screen, dragged(v, screen, onPlane)));
    for (const auto& c : curves) q.extraCurves.push_back(c.get());
    const dn::OneShotPoint r = m_oneShot.at(q);
    if (!r.point.IsValid()) return true;
    std::string message;
    const auto points = m_oneShot.take(r.point, q, message);
    m_runner.setCPlane(v->cplane());
    ON_3dPoint exact = r.point;
    cursorView(v, screen, true, exact);  // docs/commands/dim_linear.md, section 7
    oneShotGive(points, message);
    return true;
}

void MainWindow::oneShotGive(const std::vector<ON_3dPoint>& points, const std::string& message)
{
    if (!message.empty()) say(QString::fromStdString(message));
    for (const ON_3dPoint& p : points)
        if (m_runner.active()) m_runner.input(dn::Input::picked(p));
    updatePrompt();
    // The cursor's cue again, without moving the mouse (the frames changed).
    for (auto* v : m_viewports)
        if (v->underMouse()) {
            const QPointF at = v->mapFromGlobal(QCursor::pos());
            emit v->cursorMoved(v, at, v->screenToCPlane(at));
        }
}

// Tan and Perp at a command's first point (nothing to be tangent or perpendicular from yet): as TanFrom and PerpFrom,
// the curve picked now and the touching point found once the next point is given (2026-11-17, user's test of batch 14).
dn::OneShot MainWindow::firstPointKind(dn::OneShot k) const
{
    if (m_runner.orthoBase()) return k;
    if (k == dn::OneShot::Tan) return dn::OneShot::TanFrom;
    if (k == dn::OneShot::Perp) return dn::OneShot::PerpFrom;
    return k;
}

bool MainWindow::oneShotTyped(const QString& text)
{
    const QString word = text.trimmed();
    if (word.contains(u' ')) return false;
    const dn::OneShot k = dn::oneShotFor(word.toStdString());
    if (k == dn::OneShot::None) return false;
    if (m_runner.active()) {
        // A command option of that name is the command's (none so far; kept for safety).
        for (const dn::OptionState& o : m_runner.prompt().options)
            if (QString::fromStdString(o.name).compare(word, Qt::CaseInsensitive) == 0) return false;
    } else if (dn::createCommand(word.toStdString()) || m_reg.commandByName(word)) {
        return false;  // with no command running, a command of that name (Point, a registry command) runs as typed
    }
    std::string message;
    if (!m_runner.active()) message = qtr("%1: only while picking a point", QString::fromLatin1(dn::oneShotName(k))).toStdString();
    else m_oneShot.type(firstPointKind(k), m_runner.prompt(), message);
    say(QString::fromStdString(message));
    oneShotGive({}, {});
    return true;
}

bool MainWindow::oneShotTypedPoint(const QString& text)
{
    if (!oneShotLive()) return false;
    const auto p = m_oneShot.typedPoint(text.toStdString(), m_runner.cplane(), m_runner.lastPoint(), &m_doc);
    if (!p) return false;
    std::string message;
    const auto points = m_oneShot.take(*p, oneShotQuery(nullptr, {}, ON_3dPoint::UnsetPoint), message);
    oneShotGive(points, message);
    return true;
}

bool MainWindow::oneShotAction(const QString& actionId, const QString& name)
{
    const dn::OneShot k = dn::oneShotFor(name.toStdString());
    if (k == dn::OneShot::None) return false;
    // Only the snaps' own entries (Pointobjectsnap ...): a command that shares a short name (Point) runs as itself.
    // Percentage (batch 19, docs/commands/analysis_annotation.md): the menu's entry is the short name itself.
    if (!name.contains(QStringLiteral("objectsnap"), Qt::CaseInsensitive) && k != dn::OneShot::Percentage) return false;
    const Action* a = m_reg.action(actionId);
    if (a && a->args.compare(QStringLiteral("Persistent"), Qt::CaseInsensitive) == 0) {
        // The button's right click: the persistent snap of that kind ticked or unticked in the Osnap row.
        // OnCrv, OnSrf, OnPolysrf (card B-A): persistent kinds of their own, not in the Osnap row.
        const dn::SnapKind kind = k == dn::OneShot::OnCrv      ? dn::SnapKind::OnCrv
                                  : k == dn::OneShot::OnSrf    ? dn::SnapKind::OnSrf
                                  : k == dn::OneShot::OnPolysrf ? dn::SnapKind::OnPolysrf
                                                               : dn::oneShotKind(k);
        const bool onObject = kind == dn::SnapKind::OnCrv || kind == dn::SnapKind::OnSrf || kind == dn::SnapKind::OnPolysrf;
        if (kind == dn::SnapKind::None || (!onObject && !dn::snapImplemented(kind))) {
            say(qtr("%1: there is no persistent snap of this kind, only the one-shot one", QString::fromLatin1(dn::oneShotName(k))));
            return true;
        }
        const bool on = m_snap.on.count(kind) == 0;
        if (on) m_snap.on.insert(kind);
        else m_snap.on.erase(kind);
        saveSnapSettings();
        if (m_osnapBar)
            for (auto* box : m_osnapBar->findChildren<QCheckBox*>())
                if (box->text() == QString::fromLatin1(dn::snapName(kind))) {
                    const QSignalBlocker block(box);
                    box->setChecked(on);
                }
        say(on ? qtr("Persistent snap %1 on", QString::fromLatin1(dn::snapName(kind))) : qtr("Persistent snap %1 off", QString::fromLatin1(dn::snapName(kind))));
        return true;
    }
    std::string message;
    if (!m_runner.active()) message = qtr("%1: only while picking a point", QString::fromLatin1(dn::oneShotName(k))).toStdString();
    else m_oneShot.type(firstPointKind(k), m_runner.prompt(), message);
    say(QString::fromStdString(message));
    oneShotGive({}, {});
    m_prompt->setFocus();
    return true;
}

bool MainWindow::oneShotEscape()
{
    if (!m_runner.active() || !m_oneShot.active()) return false;
    m_oneShot.clear();
    say(qtr("One-shot snap cancelled"));
    oneShotGive({}, {});
    return true;
}

void MainWindow::oneShotPromptChanged()
{
    if (!m_runner.active() || !dn::promptWantsPoint(m_runner.prompt())) m_oneShot.clear();
}

QString MainWindow::oneShotSuffix() const
{
    if (!m_runner.active() || !m_oneShot.active()) return {};
    return QStringLiteral(" ") + QString::fromStdString(m_oneShot.label()).toHtmlEscaped();
}

void MainWindow::showOneShotMenu(const QPoint& global)
{
    // Shown without waiting for it (popup, not exec), so the window, and an AI client's request, go on meanwhile.
    auto* menu = new QMenu(this);
    menu->setObjectName(QStringLiteral("oneShotSnapMenu"));
    menu->setAttribute(Qt::WA_DeleteOnClose);
    for (dn::OneShot k : dn::oneShotMenu()) {
        if (k == dn::OneShot::PerpFrom || k == dn::OneShot::OnCrv || k == dn::OneShot::Between || k == dn::OneShot::Multiple)
            menu->addSeparator();
        const QString name = QString::fromLatin1(dn::oneShotName(k));
        const Command* c = m_reg.commandByName(QString::fromLatin1(dn::oneShotCommandName(k)));
        if (!c) c = m_reg.commandByName(name);  // Percentage's entry is its short name (batch 19)
        QAction* act = menu->addAction(menuText(k));
        if (c && PlaceholderIcon::hasArtwork(c->id)) act->setIcon(PlaceholderIcon::forCommand(c->id, c->name, true));
        if (k == dn::OneShot::Multiple) {
            act->setCheckable(true);
            act->setChecked(m_oneShot.multiple());
        }
        connect(act, &QAction::triggered, this, [this, name] { oneShotTyped(name); });
    }
    menu->popup(global);
}

bool MainWindow::oneShotMouse(QObject* watched, QEvent* event)
{
    // Shift + right click in a viewport: the one-shot snap menu (section 4.3); the release is eaten too, so it is not Enter.
    auto* v = qobject_cast<ViewportWidget*>(watched);
    if (!v || (event->type() != QEvent::MouseButtonPress && event->type() != QEvent::MouseButtonRelease)) return false;
    auto* me = static_cast<QMouseEvent*>(event);
    if (me->button() != Qt::RightButton) return false;
    if (event->type() == QEvent::MouseButtonRelease) {
        if (!m_oneShotMenuRelease) return false;
        m_oneShotMenuRelease = false;
        return true;
    }
    if (!(me->modifiers() & Qt::ShiftModifier) || (me->modifiers() & Qt::MetaModifier)) return false;
    m_oneShotMenuRelease = true;
    const QPoint at = me->globalPosition().toPoint();
    showOneShotMenu(at);
    return true;
}

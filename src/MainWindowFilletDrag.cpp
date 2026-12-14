// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The window's side of FilletEdge and ChamferEdge's drag (batch 16, docs/commands/fillet_drag.md):
// - a left press on the command's arrow (Prompt::dragHandle) and the drag go to the command as Input::Kind::Drag with the
//   mouse ray (and an object snap's point on another object, when one applies), instead of picking an edge; batch 25D:
//   the same for each of Prompt::moreHandles, with `text` "arrow N";
// - Tab with an empty command line types Prompt::tabTyped (fillet <-> chamfer);
// - the second click of a double click on an edge asks for its tangent chain (Prompt::edgeChains, in MainWindow.cpp);
// - Ctrl+Shift (or Cmd+Shift) click on a polysurface edge with no command running picks the edge on its own
//   (Document::edgeParts), for FilletEdge to start with;
// - the command's background work is asked after a few times a second (CommandRunner::poll), the preview redrawn when
//   it has something new.
#include "MainWindow.h"

#include <QApplication>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QLineF>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QCursor>
#include <QTimer>

#include <cmath>

#include "Language.h"
#include "StatusBarFit.h"
#include "ViewportWidget.h"
#include "core/FilletDrag.h"
#include "core/Picking.h"

namespace {

double segmentDistance(const QPointF& p, const QPointF& a, const QPointF& b)
{
    const QPointF ab = b - a;
    const double len2 = ab.x() * ab.x() + ab.y() * ab.y();
    double t = len2 > 0 ? ((p - a).x() * ab.x() + (p - a).y() * ab.y()) / len2 : 0;
    t = std::clamp(t, 0.0, 1.0);
    const QPointF q = a + t * ab - p;
    return std::hypot(q.x(), q.y());
}

// As MainWindow.cpp's: a point behind the camera or cut away has no place on screen.
dn::Projector handleProjector(const ViewportWidget* vp)
{
    return [vp](const ON_3dPoint& p) {
        if (!vp->inFrontOfCamera(p) || vp->clippedAway(p)) return ON_2dPoint(ON_DBL_QNAN, ON_DBL_QNAN);
        const QPointF s = vp->worldToScreen(p);
        return ON_2dPoint(s.x(), s.y());
    };
}

}  // namespace

// MTOOLS follow-up: a gizmo's handle (Prompt::DragHandle::style): along an arc or a gumball arrow, inside a square or an
// area.
static bool onGizmoHandle(const ViewportWidget* vp, const dn::Prompt::DragHandle& h, const QPointF& screen)
{
    QPolygonF poly;
    for (const ON_3dPoint& w : h.path) {
        if (!vp->inFrontOfCamera(w)) return false;
        const QPointF s = vp->worldToScreen(w);
        if (!std::isfinite(s.x()) || !std::isfinite(s.y())) return false;
        poly << s;
    }
    if (h.style == 1) {
        for (int i = 0; i + 1 < poly.size(); ++i)
            if (segmentDistance(screen, poly[i], poly[i + 1]) <= 7) return true;
        return false;
    }
    if (h.style == 2 || h.style == 4) {
        if (poly.size() >= 3 && poly.containsPoint(screen, Qt::OddEvenFill)) return true;
        if (h.style == 4) return false;
        for (int i = 0; i < poly.size(); ++i)
            if (segmentDistance(screen, poly[i], poly[(i + 1) % poly.size()]) <= 5) return true;
        return false;
    }
    if (h.style == 5) {  // a round grip (Membrane's anchors)
        if (!vp->inFrontOfCamera(h.tip)) return false;
        const QPointF t = vp->worldToScreen(h.tip);
        return std::isfinite(t.x()) && QLineF(screen, t).length() <= 9;
    }
    if (h.style == 3) {
        if (!vp->inFrontOfCamera(h.base) || !vp->inFrontOfCamera(h.tip)) return false;
        const QPointF b = vp->worldToScreen(h.base), t = vp->worldToScreen(h.tip);
        if (!std::isfinite(b.x()) || !std::isfinite(t.x())) return false;
        return segmentDistance(screen, b, t) <= 7;
    }
    return false;
}

// Whether `screen` is on the arrow of handle `h`.
static bool onHandle(const ViewportWidget* vp, const dn::Prompt::DragHandle& h, const QPointF& screen)
{
    if (h.style != 0) return onGizmoHandle(vp, h, screen);
    const QPointF tip = vp->worldToScreen(h.tip), base = vp->worldToScreen(h.base);
    if (!std::isfinite(tip.x()) || !std::isfinite(tip.y())) return false;
    // Nearer the edge's middle than the tip: a click on the edge (the arrow can sit close to it on screen).
    if (std::isfinite(base.x()) && std::isfinite(base.y()) && QLineF(screen, base).length() < QLineF(screen, tip).length())
        return false;
    // The arrowhead drawn from the tip along the arrow's direction on screen (ViewportWidget::drawArrows).
    ON_3dVector d = h.dir;
    d.Unitize();
    const double eps = 1e-3 * std::max(1.0, ON_3dVector(h.tip).Length());
    QPointF e = vp->worldToScreen(h.tip + eps * d) - tip;
    const double len = std::hypot(e.x(), e.y());
    e = len > 1e-12 ? e / len : QPointF(0, 0);
    return segmentDistance(screen, tip - e * 6, tip + e * 16) <= 9;
}

bool MainWindow::onDragHandle(const ViewportWidget* vp, const QPointF& screen) const
{
    if (!m_runner.active() || !m_runner.prompt().dragHandle) return false;
    return onHandle(vp, *m_runner.prompt().dragHandle, screen);
}

int MainWindow::onMoreHandle(const ViewportWidget* vp, const QPointF& screen) const
{
    if (!m_runner.active()) return -1;
    const auto& more = m_runner.prompt().moreHandles;
    // The nearest tip of those under the cursor (arrows at a shared corner can overlap).
    int best = -1;
    double bestDist = 1e300;
    for (size_t i = 0; i < more.size(); ++i)
        if (more[i].style != 4 && onHandle(vp, more[i], screen)) {
            // A gizmo's handles: a square first (it sits where the others meet), else the nearest along its own shape.
            const double d = more[i].style == 2 || more[i].style == 5 ? -1 : more[i].style != 0 ? 0 : QLineF(screen, vp->worldToScreen(more[i].tip)).length();
            if (d < bestDist) bestDist = d, best = int(i);
        }
    if (best < 0)  // MTOOLS follow-up: an area (under everything else)
        for (size_t i = 0; i < more.size(); ++i)
            if (more[i].style == 4 && onHandle(vp, more[i], screen)) return int(i);
    return best;
}

void MainWindow::handleDrag(ViewportWidget* vp, const QPointF& screen, int phase)
{
    m_runner.setCPlane(vp->cplane());
    m_runner.setCursorRay(vp->viewRay(screen), {});
    dn::Input in;
    in.kind = dn::Input::Kind::Drag;
    in.part = phase;
    const auto& more = m_runner.prompt().moreHandles;
    const dn::Prompt::DragHandle* held = m_handleArrow >= 0 && size_t(m_handleArrow) < more.size() ? &more[size_t(m_handleArrow)]
                                         : m_runner.prompt().dragHandle ? &*m_runner.prompt().dragHandle
                                                                        : nullptr;
    if (m_handleArrow >= 0) in.text = "arrow " + std::to_string(m_handleArrow);
    if (phase > 0 && held && (held->style == 0 || held->style == 5)) {  // MTOOLS follow-up: a gizmo's handles follow the ray, unsnapped
        // An object snap on another object: its distance from the edge is the size (docs/commands/fillet_drag.md).
        dn::SnapSettings settings = snapSettings(vp);
        std::vector<dn::ObjectId> skip;
        for (auto id : held->skipSnaps) skip.push_back(dn::ObjectId(id));
        const dn::SnapResult r =
            dn::findSnap(m_doc, handleProjector(vp), ON_2dPoint(screen.x(), screen.y()), settings, std::nullopt, {}, {}, skip);
        if (r && r.kind != dn::SnapKind::Track) {
            in.point = r.point;
            vp->setSnapMarker(r.point, QString());
        } else {
            vp->setSnapMarker(ON_3dPoint::UnsetPoint, QString());
        }
    }
    m_runner.input(in);
    m_readout->setText(QString::fromStdString(m_runner.preview(ON_3dPoint::UnsetPoint).readout));
    // The hover redone for the new preview, as a move with no button held: replayHover's move carries the buttons held
    // (the left one, dragging), came back here as another drag step and so on until the stack ran out (the user,
    // 2026-11-17: FilletEdge crashed on dragging the arrow; the control channel's drags hold no real button).
    static bool replaying = false;
    if (replaying) return;
    replaying = true;
    QMouseEvent move(QEvent::MouseMove, screen, vp->mapToGlobal(screen), Qt::NoButton, Qt::NoButton,
                     QGuiApplication::keyboardModifiers());
    QApplication::sendEvent(vp, &move);
    replaying = false;
}

bool MainWindow::filletDragEvent(QObject* watched, QEvent* event)
{
    const QEvent::Type type = event->type();
    const bool active = m_runner.active();
    if (type == QEvent::KeyPress && active && !m_runner.prompt().tabTyped.empty()) {
        auto* e = static_cast<QKeyEvent*>(event);
        if (e->key() == Qt::Key_Tab && e->modifiers() == Qt::NoModifier && m_prompt->text().isEmpty() &&
            (watched == m_prompt || qobject_cast<ViewportWidget*>(watched))) {
            m_runner.typed(m_runner.prompt().tabTyped);
            replayHover();
            return true;
        }
        return false;
    }
    auto* vp = qobject_cast<ViewportWidget*>(watched);
    if (vp && (type == QEvent::MouseButtonPress || type == QEvent::MouseButtonDblClick) &&
        vp->onTitle(static_cast<QMouseEvent*>(event)->position()))
        return false;  // the view's title: its menu, a double click maximizes (ViewportWidget::onTitle)
    if (!vp) return false;
    if (type != QEvent::MouseButtonPress && type != QEvent::MouseButtonDblClick && type != QEvent::MouseMove &&
        type != QEvent::MouseButtonRelease)
        return false;
    auto* e = static_cast<QMouseEvent*>(event);
    if (!active || (!m_runner.prompt().dragHandle && m_runner.prompt().moreHandles.empty())) {
        m_handleDragging = false;
        return false;
    }
    // A double click's second press is never the arrow's: it asks for an edge's tangent chain.
    if (type == QEvent::MouseButtonPress && e->button() == Qt::LeftButton) {
        int arrow = -2;
        if (onDragHandle(vp, e->position())) arrow = -1;
        else if (const int k = onMoreHandle(vp, e->position()); k >= 0) arrow = k;
        if (arrow > -2) {
            m_handleArrow = arrow;
            m_handleDragging = true;
            handleDrag(vp, e->position(), 0);
            return true;
        }
    }
    if (type == QEvent::MouseMove && m_handleDragging && (e->buttons() & Qt::LeftButton)) {
        handleDrag(vp, e->position(), 1);
        return true;
    }
    if (type == QEvent::MouseButtonRelease && e->button() == Qt::LeftButton && m_handleDragging) {
        m_handleDragging = false;
        handleDrag(vp, e->position(), 2);
        vp->setSnapMarker(ON_3dPoint::UnsetPoint, QString());
        return true;
    }
    return false;
}

bool MainWindow::edgePartClick(ViewportWidget* vp, const QPointF& screen, Qt::KeyboardModifiers mods)
{
    if (m_runner.active()) return false;
    if (!(mods & Qt::ShiftModifier) || !(mods & (Qt::ControlModifier | Qt::MetaModifier))) return false;
    const auto project = handleProjector(vp);
    auto distance = [vp](const ON_3dPoint& q) { return vp->distanceFromViewer(q); };
    const dn::SubRef e = dn::pickEdge(m_doc, project, ON_2dPoint(screen.x(), screen.y()), 6.0,
                                      vp->facesHide() ? std::function<double(const ON_3dPoint&)>(distance)
                                                      : std::function<double(const ON_3dPoint&)>());
    if (!e) return false;
    auto parts = m_doc.edgeParts();
    const auto key = std::make_pair(e.id, e.index);
    if (auto it = std::find(parts.begin(), parts.end(), key); it != parts.end()) parts.erase(it);
    else parts.push_back(key);
    m_doc.setEdgeParts(parts);
    say(qtr("Edges picked: %1. FilletEdge and ChamferEdge start with them.", int(parts.size())));
    return true;
}

void MainWindow::pollCommand()
{
    if (!m_runner.active() || !m_runner.poll()) return;
    m_readout->setText(QString::fromStdString(m_runner.preview(ON_3dPoint::UnsetPoint).readout));
    // Drawn again: through a mouse move where the cursor is over a viewport (so its hover cues stay), else directly (the
    // cursor on the command line, a panel, or another window).
    const QPoint global = QCursor::pos();
    // While the arrow is dragged a replayed move would be one more drag step (the button is held): set it directly.
    if (!m_handleDragging)
        for (auto* vp : m_viewports)
            if (vp->rect().contains(vp->mapFromGlobal(global))) {
                replayHover();
                return;
            }
    const dn::Preview pv = m_runner.preview(ON_3dPoint::UnsetPoint);
    for (auto* vp : m_viewports) vp->setPreview(pv);
}

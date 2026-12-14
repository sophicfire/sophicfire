// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The window's side of TerrainSculpt and TerrainPaint (docs/commands/terrain.md, batch 15): while the prompt asks for a
// brush (Prompt::brushDrag), a left press, drag and release in a viewport go to the command as Input::Kind::Drag (with
// the mouse ray), instead of picking or drawing a box; moves still reach the viewport, so the brush's circle (the
// command's preview) follows the cursor. [ and ] with an empty command line make the brush smaller or larger.
#include "MainWindow.h"

#include <algorithm>
#include <cmath>

#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>

#include "ViewportWidget.h"
#include "core/Snap.h"

bool MainWindow::terrainEvent(QObject* watched, QEvent* event)
{
    const bool asking = m_runner.active() && m_runner.prompt().brushDrag;
    if (!asking) {
        m_terrainDragging = false;
        return false;
    }
    const QEvent::Type type = event->type();
    auto* vp = qobject_cast<ViewportWidget*>(watched);
    if (vp && (type == QEvent::MouseButtonPress || type == QEvent::MouseButtonDblClick) &&
        vp->onTitle(static_cast<QMouseEvent*>(event)->position()))
        return false;  // the view's title: its menu, a double click maximizes (ViewportWidget::onTitle)
    if (type == QEvent::KeyPress) {
        auto* e = static_cast<QKeyEvent*>(event);
        if ((watched == m_prompt || vp) && m_prompt->text().isEmpty() &&
            (e->key() == Qt::Key_BracketLeft || e->key() == Qt::Key_BracketRight)) {
            m_runner.typed(e->key() == Qt::Key_BracketLeft ? "BrushSmaller" : "BrushLarger");
            replayHover();
            return true;
        }
        return false;
    }
    if (!vp) return false;
    auto* e = static_cast<QMouseEvent*>(event);
    if ((type == QEvent::MouseButtonPress || type == QEvent::MouseButtonDblClick) && e->button() == Qt::LeftButton &&
        !(e->modifiers() & Qt::AltModifier)) {
        m_terrainDragging = true;
        terrainDrag(vp, e->position(), 0);
        return true;
    }
    if (type == QEvent::MouseMove && m_terrainDragging && (e->buttons() & Qt::LeftButton)) {
        terrainDrag(vp, e->position(), 1);
        return false;  // the viewport still moves its cursor, so the preview (the brush's circle) follows
    }
    if (type == QEvent::MouseButtonRelease && e->button() == Qt::LeftButton && m_terrainDragging) {
        m_terrainDragging = false;
        terrainDrag(vp, e->position(), 2);
        return true;
    }
    return false;
}

namespace {

// The size of a screen pixel at a point, for a ray through the viewport (Sketch's fit tolerance, an arrow's length).
std::function<double(const ON_3dPoint&)> rayPixelSize(ViewportWidget* vp, const ON_Line& ray)
{
    return [vp, ray](const ON_3dPoint& p) {
        ON_3dVector u;
        if (!u.PerpendicularTo(ray.Direction()) || !u.Unitize()) return 0.0;
        const double eps = std::max(1e-6, 1e-3 * std::max(1.0, (p - ray.from).Length()));
        const QPointF a = vp->worldToScreen(p), b = vp->worldToScreen(p + eps * u);
        const double px = std::hypot(b.x() - a.x(), b.y() - a.y());
        return std::isfinite(px) && px > 1e-12 ? eps / px : 0.0;
    };
}

}  // namespace

void MainWindow::terrainDrag(ViewportWidget* vp, const QPointF& screen, int phase)
{
    m_runner.setCPlane(vp->cplane());
    // Batch 19, sketch_curve card (docs/commands/sketch_curve.md): the size of a screen pixel goes with the ray, so
    // Sketch's fit tolerance and closing distance follow the zoom.
    const ON_Line ray = vp->viewRay(screen);
    m_runner.setCursorRay(ray, rayPixelSize(vp, ray));
    dn::Input in;
    in.kind = dn::Input::Kind::Drag;
    in.part = phase;
    in.point = vp->screenToCPlane(screen);
    // Card SDF-PP (docs/commands/sdf.md): a brush drag that moves along an axis (SDFPushPull's face, Prompt::dragHandle set
    // while it is dragged) snaps as FilletEdge's arrow does: `point` an object snap's point with `text` "snap".
    if (phase > 0 && m_runner.prompt().dragHandle) {
        dn::SnapSettings settings = snapSettings(vp);
        std::vector<dn::ObjectId> skip;
        for (auto id : m_runner.prompt().dragHandle->skipSnaps) skip.push_back(dn::ObjectId(id));
        const dn::Projector project = [vp](const ON_3dPoint& p) {
            if (!vp->inFrontOfCamera(p) || vp->clippedAway(p)) return ON_2dPoint(ON_DBL_QNAN, ON_DBL_QNAN);
            const QPointF s = vp->worldToScreen(p);
            return ON_2dPoint(s.x(), s.y());
        };
        const dn::SnapResult r = dn::findSnap(m_doc, project, ON_2dPoint(screen.x(), screen.y()), settings, std::nullopt, {}, {}, skip);
        if (r && r.kind != dn::SnapKind::Track) in.point = r.point, in.text = "snap";
    }
    m_runner.input(in);
}

void MainWindow::terrainCursor(ViewportWidget* vp, const QPointF& screen)
{
    if (!m_runner.active() || !m_runner.prompt().brushDrag) return;
    // Card SDF-PP: with the pixel size, so a command's hover cues (SDFPushPull's arrow) keep their size on screen.
    const ON_Line ray = vp->viewRay(screen);
    m_runner.setCursorRay(ray, rayPixelSize(vp, ray));
}

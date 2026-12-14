// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The window's side of the soft transform (docs/commands/soft_transform.md) and of lasso and brush selection
// (docs/commands/select_lasso_brush.md): the status bar's "Soft" switch, Ctrl+wheel sizing the soft reach, the reach and
// the points following drawn in the viewports; strokes dragged in a viewport (Option+drag, Lasso, SelBrush,
// SelBrushPoints) picking objects, control points or SubD parts as a box would.
#include "MainWindow.h"

#include <cmath>

#include <QGuiApplication>
#include <QLabel>
#include <QSettings>
#include <QStatusBar>
#include <QToolButton>

#include "Language.h"
#include "StatusBarFit.h"
#include "ViewportWidget.h"
#include "core/SoftTransform.h"
#include "core/StrokeSelect.h"
#include "core/SubDPicking.h"

namespace {

dn::Projector strokeProjector(const ViewportWidget* vp)
{
    return [vp](const ON_3dPoint& p) {
        if (!vp->inFrontOfCamera(p) || vp->clippedAway(p)) return ON_2dPoint(ON_DBL_QNAN, ON_DBL_QNAN);
        const QPointF s = vp->worldToScreen(p);
        return ON_2dPoint(s.x(), s.y());
    };
}

}  // namespace

void MainWindow::installSoftLassoHooks()
{
    // The soft transform's settings and DragStrength as last left (this program's settings).
    {
        QSettings st;
        dn::SoftTransformState s;
        s.on = st.value(QStringLiteral("soft/on"), false).toBool();
        s.radius = st.value(QStringLiteral("soft/radius"), 0.0).toDouble();
        s.falloff = dn::SoftFalloff(std::clamp(st.value(QStringLiteral("soft/falloff"), 0).toInt(), 0, 2));
        s.surface = st.value(QStringLiteral("soft/surface"), false).toBool();
        dn::setSoftTransform(s);
        dn::setDragStrength(st.value(QStringLiteral("drag/strength"), 1.0).toDouble());
    }
    m_softButton = new QToolButton(statusBar());
    m_softButton->setText(qtr("Soft"));
    m_softButton->setObjectName(QStringLiteral("softButton"));
    m_softButton->setCheckable(true);
    m_softButton->setAutoRaise(true);
    m_softButton->setStyleSheet(QStringLiteral("QToolButton:checked { font-weight: bold; background: #dcdcdc; }"));
    auto show = [this] {
        const dn::SoftTransformState& s = dn::softTransform();
        const QSignalBlocker block(m_softButton);
        m_softButton->setChecked(s.on);
        const QString radius = s.radius > 0 ? QString::fromStdString(dn::lengthText(m_doc, s.radius)) : qtr("auto");
        m_softButton->setToolTip(qtr("Soft: soft transform switch. When on, Move, Rotate, Scale and Gumball drags of control points take the "
                                     "points around along, less the further away (radius %1, %2, %3; Ctrl+wheel sets the radius)")
                                     .arg(radius, QString::fromLatin1(dn::softFalloffName(s.falloff)),
                                          s.surface ? QStringLiteral("Surface") : QStringLiteral("Spatial")));
        QSettings st;
        st.setValue(QStringLiteral("soft/on"), s.on);
        st.setValue(QStringLiteral("soft/radius"), s.radius);
        st.setValue(QStringLiteral("soft/falloff"), int(s.falloff));
        st.setValue(QStringLiteral("soft/surface"), s.surface);
        refreshSoftMarks();
        updateGumball();
    };
    dn::softTransformChanged() = show;
    dn::dragStrengthChanged() = [] { QSettings().setValue(QStringLiteral("drag/strength"), dn::dragStrength()); };
    connect(m_softButton, &QToolButton::toggled, this, [](bool on) {
        dn::SoftTransformState s = dn::softTransform();
        s.on = on;
        dn::setSoftTransform(s);
    });
    show();
    // With the other switches (after the symmetry button); the readout, which takes the room left over, stays last.
    QStatusBar* sb = statusBar();
    if (m_readout) sb->removeWidget(m_readout);
    sb->addWidget(m_softButton);
    if (m_readout) {
        sb->addWidget(m_readout, 1);
        m_readout->show();
    }

    for (ViewportWidget* vp : m_viewports) {
        // Ctrl+wheel: the soft reach grows or shrinks by a tenth a notch while Soft is on and points are picked.
        vp->setModifiedWheelHook([this](ViewportWidget*, double steps, Qt::KeyboardModifiers) {
            const dn::SoftTransformState& s = dn::softTransform();
            if (!s.on || !m_doc.hasSelectedPoints()) return false;
            const double r = dn::softRadius(m_doc, s);
            if (!(r > 0)) return false;
            dn::SoftTransformState t = s;
            t.radius = r * std::pow(1.1, steps);
            dn::setSoftTransform(t);
            m_readout->setText(qtr("Soft radius %1").arg(QString::fromStdString(dn::lengthText(m_doc, t.radius))));
            return true;
        });
        connect(vp, &ViewportWidget::strokeDragged, this, &MainWindow::selectByStroke);
        connect(vp, &ViewportWidget::strokeMoved, this, [this](ViewportWidget* v, const QPolygonF& path) { sketchStroke(v, path, false); });
    }
}

void MainWindow::refreshSoftMarks()
{
    const dn::SoftInfluence inf = dn::softInfluence(m_doc);
    ViewportWidget::SoftMarks marks;
    marks.radius = inf.radius;
    marks.centres = inf.centres;
    marks.weighted = inf.weighted;
    for (ViewportWidget* v : m_viewports) v->setSoftMarks(marks);
}

void MainWindow::updateStrokeTool()
{
    const bool asking = m_runner.active() && m_runner.prompt().stroke;
    const int tool = asking ? m_runner.prompt().stroke : 0;
    const double radius = asking ? m_runner.prompt().brushSize : 20;
    for (ViewportWidget* v : m_viewports) v->setStrokeTool(tool, radius);
}

void MainWindow::selectByStroke(ViewportWidget* vp, const QPolygonF& path, int tool, Qt::KeyboardModifiers mods)
{
    const bool asked = m_runner.active() && m_runner.prompt().stroke;
    if (asked && sketchStroke(vp, path, true)) return;  // SketchEraser's sweep (docs/commands/sketch_edit_tools.md)
    // An Option drag while a command waits for something other than objects does nothing (as a box would).
    if (m_runner.active() && !asked && !m_runner.prompt().selectObjects) return;
    mods &= ~Qt::AltModifier;
    dn::StrokeRequest r;
    r.shape = tool == 2 ? dn::StrokeShape::Brush : dn::StrokeShape::Lasso;
    for (const QPointF& q : path) r.path.push_back(ON_2dPoint(q.x(), q.y()));
    r.radius = asked ? m_runner.prompt().brushSize : 20;
    if (vp->facesHide()) r.distance = [vp](const ON_3dPoint& q) { return vp->distanceFromViewer(q); };
    r.objectKinds = pickKinds();
    const bool pointsOnly = asked && m_runner.prompt().strokePoints;
    if (!pointsOnly) r.subdKinds = subdPartKinds(mods);
    if (!r.subdKinds)
        r.points = pointsOnly || (m_doc.anyPointsOn() && controlPointsTaken() &&
                                  (!m_runner.active() || asked || m_runner.prompt().pickPoints));
    const dn::StrokePick pick = dn::strokePick(m_doc, strokeProjector(vp), r);
    if (r.subdKinds) {
        // SubD parts in a part mode: as a box takes them (Shift adds).
        if (!pick.parts.empty() || !(mods & (Qt::ShiftModifier | Qt::ControlModifier | Qt::MetaModifier))) {
            m_doc.clearSelection();
            if (!(mods & Qt::ShiftModifier)) m_doc.clearPointSelection();
            for (const dn::SubDPart& p : pick.parts) m_doc.selectSubDPart(p, true);
        }
    } else if (r.points) {
        applyPointSelection(pick.points, mods);
    } else {
        applySelection(pick.objects, mods);
    }
    const size_t n = pick.size();
    const QString what = r.subdKinds ? (n == 1 ? qtr("%1 SubD part", n) : qtr("%1 SubD parts", n))
                         : r.points ? (n == 1 ? qtr("%1 control point", n) : qtr("%1 control points", n))
                                    : (n == 1 ? qtr("%1 object", n) : qtr("%1 objects", n));
    if (asked) {
        dn::Input in;
        in.kind = dn::Input::Kind::Stroke;
        in.part = int(n);
        m_runner.setCPlane(vp->cplane());
        m_runner.input(in);
    } else {
        say(tool == 2 ? qtr("Brush: %1 picked.", what) : qtr("Lasso: %1 picked.", what));
    }
}

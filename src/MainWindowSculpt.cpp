// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The window's side of Sculpt (docs/commands/sculpt.md, batch 18). While the prompt asks for sculpting (Prompt::sculpt,
// with brushDrag), a left drag is a stroke (Input::Kind::Drag, as for the terrain brushes, but with a parallel view's ray
// started far behind it); Option + left drag is a stroke the other way round (Input::Kind::Drag with text "invert"); the
// right button always turns the view, as everywhere else (the user, 2026-11-17: a right drag on the object painted);
// 1-9 and 0 with an empty command line pick a brush, Shift+F shows or hides the polygon frame, Shift + scroll changes the
// radius. The Sculpt panel has a button of its own in the panel column (2026-12-22; before, it was there only while Sculpt
// ran): the settings are typed as the running command's options, or remembered for the next Sculpt; a brush clicked with
// nothing running starts Sculpt with it.
#include "MainWindow.h"

#include "core/Interrupt.h"

#include <cmath>
#include <cstdio>

#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFile>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <tuple>

#include "Language.h"
#include "PlaceholderIcon.h"
#include "ViewportWidget.h"
#include "core/Sculpt.h"

namespace {

// The brushes in the order of the number keys (1 .. 9, then 0) and the panel.
const dn::SculptBrush kBrushOrder[] = {dn::SculptBrush::Clay,    dn::SculptBrush::Standard, dn::SculptBrush::Inflate,
                                       dn::SculptBrush::Crease,  dn::SculptBrush::Flatten,  dn::SculptBrush::Move,
                                       dn::SculptBrush::Smooth,  dn::SculptBrush::Pinch,    dn::SculptBrush::SnakeHook,
                                       dn::SculptBrush::Twist,   dn::SculptBrush::Mask,     dn::SculptBrush::Trim,
                                       dn::SculptBrush::Polish,  dn::SculptBrush::Line,     dn::SculptBrush::Planar};

QString brushIconPath(dn::SculptBrush b)
{
    QString n = QString::fromLatin1(dn::sculptBrushName(b)).toLower();
    return QStringLiteral(":/assets/icons/sculpt.brush_%1.svg").arg(n);
}

QString brushLabel(dn::SculptBrush b)
{
    switch (b) {
    case dn::SculptBrush::Clay: return qtrAs("sculpt brush", "Clay");
    case dn::SculptBrush::Standard: return qtrAs("sculpt brush", "Standard");
    case dn::SculptBrush::Inflate: return qtrAs("sculpt brush", "Inflate");
    case dn::SculptBrush::Crease: return qtrAs("sculpt brush", "Crease");
    case dn::SculptBrush::Flatten: return qtrAs("sculpt brush", "Flatten");
    case dn::SculptBrush::Move: return qtrAs("sculpt brush", "Move");
    case dn::SculptBrush::Smooth: return qtrAs("sculpt brush", "Smooth");
    case dn::SculptBrush::Pinch: return qtrAs("sculpt brush", "Pinch");
    case dn::SculptBrush::SnakeHook: return qtrAs("sculpt brush", "SnakeHook");
    case dn::SculptBrush::Twist: return qtrAs("sculpt brush", "Twist");
    case dn::SculptBrush::Mask: return qtrAs("sculpt brush", "Mask");
    case dn::SculptBrush::Trim: return qtrAs("sculpt brush", "Trim");
    case dn::SculptBrush::Polish: return qtrAs("sculpt brush", "Polish");
    case dn::SculptBrush::Line: return qtrAs("sculpt brush", "Line");
    case dn::SculptBrush::Planar: return qtrAs("sculpt brush", "Planar");
    }
    return {};
}

QString falloffLabel(dn::SculptFalloff f)
{
    switch (f) {
    case dn::SculptFalloff::Brush: return qtrAs("sculpt falloff", "Brush");
    case dn::SculptFalloff::Smooth: return qtrAs("sculpt falloff", "Smooth");
    case dn::SculptFalloff::Linear: return qtrAs("sculpt falloff", "Linear");
    case dn::SculptFalloff::Sharp: return qtrAs("sculpt falloff", "Sharp");
    case dn::SculptFalloff::Flat: return qtrAs("sculpt falloff", "Flat");
    }
    return {};
}

QString brushTip(dn::SculptBrush b)
{
    switch (b) {
    case dn::SculptBrush::Clay: return qtr("Clay: builds up along the patch's normal, pressing a little flat (1)");
    case dn::SculptBrush::Standard: return qtr("Standard: pushes out along the patch's normal (2)");
    case dn::SculptBrush::Inflate: return qtr("Inflate: each point out along its own normal (3)");
    case dn::SculptBrush::Crease: return qtr("Crease: cuts a narrow groove (4)");
    case dn::SculptBrush::Flatten: return qtr("Flatten: presses to a plane (5)");
    case dn::SculptBrush::Move: return qtr("Move: grabs a piece and drags it, also off the outline (6)");
    case dn::SculptBrush::Smooth: return qtr("Smooth: evens out bumps; Shift with any brush (7)");
    case dn::SculptBrush::Pinch: return qtr("Pinch: pulls towards the middle of the brush (8)");
    case dn::SculptBrush::SnakeHook: return qtr("SnakeHook: pulls out horns and tentacles (9)");
    case dn::SculptBrush::Twist: return qtr("Twist: turns round the normal (0)");
    case dn::SculptBrush::Mask: return qtr("Mask: paints the mask; masked points stay where they are");
    case dn::SculptBrush::Trim: return qtr("Trim: cuts off what stands above the plane of the place the stroke began at, and leaves what lies below (inverted: fills up to it)");
    case dn::SculptBrush::Polish: return qtr("Polish: presses a face flat onto the plane that fits it and cuts what else stands above; two polished faces meet in a hard edge");
    case dn::SculptBrush::Line: return qtr("Line: cuts a narrow groove with a sharp bottom and sharp rims; the radius is half its width, the strength its depth (50: as deep as the radius)");
    case dn::SculptBrush::Planar: return qtr("Planar: presses everything under the brush onto the plane of the place the stroke began at");
    }
    return {};
}

// A titled part of the panel that folds away; which are folded is kept (sculptPanel/folded, by `key`).
QVBoxLayout* addSection(QVBoxLayout* into, QWidget* parent, const QString& key, const QString& title)
{
    const QString kFolded = QStringLiteral("sculptPanel/folded");
    auto* head = new QToolButton(parent);
    head->setObjectName(QStringLiteral("sculptSection%1").arg(key));
    head->setText(title);
    head->setCheckable(true);
    head->setAutoRaise(true);
    head->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    head->setIconSize(QSize(10, 10));
    head->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    head->setMinimumWidth(1);
    head->setStyleSheet(QStringLiteral("QToolButton, QToolButton:checked { border: none; background: transparent; font-weight: bold; text-align: left; padding: 2px 0; }"));
    auto* body = new QWidget(parent);
    auto* box = new QVBoxLayout(body);
    box->setContentsMargins(4, 0, 0, 4);
    box->setSpacing(6);
    const bool open = !QSettings().value(kFolded).toStringList().contains(key);
    head->setChecked(open);
    head->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
    body->setVisible(open);
    QObject::connect(head, &QToolButton::toggled, body, [head, body, key, kFolded](bool on) {
        head->setArrowType(on ? Qt::DownArrow : Qt::RightArrow);
        body->setVisible(on);
        QSettings s;
        QStringList folded = s.value(kFolded).toStringList();
        folded.removeAll(key);
        if (!on) folded << key;
        s.setValue(kFolded, folded);
    });
    into->addWidget(head);
    into->addWidget(body);
    return box;
}

}  // namespace

bool MainWindow::sculptEvent(QObject* watched, QEvent* event)
{
    const bool asking = m_runner.active() && m_runner.prompt().sculpt;
    if (!asking) {
        m_sculptDragging = 0;
        return false;
    }
    const QEvent::Type type = event->type();
    auto* vp = qobject_cast<ViewportWidget*>(watched);
    if (vp && (type == QEvent::MouseButtonPress || type == QEvent::MouseButtonDblClick) &&
        vp->onTitle(static_cast<QMouseEvent*>(event)->position()))
        return false;  // the view's title: its menu, a double click maximizes (ViewportWidget::onTitle)
    if (type == QEvent::KeyPress) {
        auto* e = static_cast<QKeyEvent*>(event);
        if ((watched == m_prompt || vp) && m_prompt->text().isEmpty() && e->key() >= Qt::Key_0 && e->key() <= Qt::Key_9 &&
            !(e->modifiers() & (Qt::ControlModifier | Qt::MetaModifier | Qt::AltModifier))) {
            const int index = e->key() == Qt::Key_0 ? 9 : e->key() - Qt::Key_1;  // (the brushes after the tenth have no key)
            m_runner.typed(std::string("Brush=") + dn::sculptBrushName(kBrushOrder[index]));
            replayHover();
            return true;
        }
        // Shift+F: the polygon frame on or off (ZBrush's PolyFrame key, with Shift).
        if ((watched == m_prompt || vp) && m_prompt->text().isEmpty() && e->key() == Qt::Key_F &&
            (e->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier | Qt::MetaModifier | Qt::AltModifier)) == Qt::ShiftModifier) {
            m_runner.typed("Frame");
            replayHover();
            if (m_sculptRefresh) m_sculptRefresh(dn::rememberedSculpt());
            return true;
        }
        return false;
    }
    if (!vp) return false;
    if (type == QEvent::Wheel) {
        auto* e = static_cast<QWheelEvent*>(event);
        if (!(e->modifiers() & Qt::ShiftModifier)) return false;
        // Shift turns a vertical scroll into a horizontal one on some systems: either will do.
        const int d = e->angleDelta().y() != 0 ? e->angleDelta().y() : e->angleDelta().x();
        if (d == 0) return true;
        m_runner.typed(d > 0 ? "BrushLarger" : "BrushSmaller");
        replayHover();
        return true;
    }
    if (type != QEvent::MouseButtonPress && type != QEvent::MouseButtonDblClick && type != QEvent::MouseMove &&
        type != QEvent::MouseButtonRelease)
        return false;
    auto* e = static_cast<QMouseEvent*>(event);
    auto send = [&](int phase) {
        m_runner.setCPlane(vp->cplane());
        m_runner.setCursorRay(sculptRay(vp, e->position()), {});
        dn::Input in;
        in.kind = dn::Input::Kind::Drag;
        in.part = phase;
        in.point = vp->screenToCPlane(e->position());
        if (m_sculptDragging == 1) in.text = "invert";
        m_runner.input(in);
    };
    if (type == QEvent::MouseButtonPress || type == QEvent::MouseButtonDblClick) {
        if (e->button() == Qt::LeftButton) {
            // 3: a plain stroke (the terrain brushes' drag, with the ray this needs); 1: Option held, the other way.
            m_sculptDragging = (e->modifiers() & Qt::AltModifier) ? 1 : 3;
            m_sculptView = vp;  // card SCULPT-AI-P: the only view painted until the button comes up (paintHeld)
            send(0);
            return true;
        }
        return false;  // the right button (and the middle one) the viewport's: the view turns or pans
    }
    if (type == QEvent::MouseMove && m_sculptDragging && (e->buttons() & Qt::LeftButton)) {
        send(1);
        return false;
    }
    if (type == QEvent::MouseButtonRelease && m_sculptDragging && e->button() == Qt::LeftButton) {
        m_sculptDragging = 0;
        send(2);
        m_sculptView = nullptr;
        for (auto* v : m_viewports) v->update();  // the views held back while the stroke went on
        return true;
    }
    return false;
}

void MainWindow::updateSculptView()
{
    const bool sculpting = m_runner.active() && m_runner.runningName() == "Sculpt";
    if (!sculpting) {
        m_sculptViewDone = false;
        m_sculptView = nullptr;
        return;
    }
    if (m_sculptViewDone || !m_runner.prompt().sculpt) return;
    m_sculptViewDone = true;  // once, as the sculpting begins: four views asked for again meanwhile stay
    int shown = 0;
    for (int i = 0; i < m_viewports.size(); ++i) shown += m_viewports[i]->isVisibleTo(this) && m_layout.visible(i);
    if (shown < 2 || m_layout.maximized >= 0) return;
    ViewportWidget* vp = activeViewport();
    if (!vp || !vp->facesShown() || m_viewports.indexOf(vp) >= 4)
        for (auto* v : m_viewports)
            if (v->view() == ViewportWidget::View::Perspective && m_layout.visible(int(m_viewports.indexOf(v)))) {
                vp = v;
                break;
            }
    if (!vp || m_viewports.indexOf(vp) >= 4 || !m_layout.visible(int(m_viewports.indexOf(vp)))) return;
    toggleMaximize(vp);
}

void MainWindow::benchSculpt(int faces)
{
    auto ask = [this](QJsonObject req) { return handleControlRequest(req); };
    auto run = [&](const QString& text) { return ask({{"cmd", "run"}, {"text", text}}); };
    // As many faces up as around (MeshSphere takes at most 1000 of each: two million triangles).
    const int v = std::clamp(int(std::lround(std::sqrt(std::max(64, faces) / 2.0))), 8, 1000);
    QElapsedTimer clock;
    clock.start();
    if (faces <= 2000000) {
        run(QStringLiteral("MeshSphere VerticalFaces=%1 AroundFaces=%2 0,0,0 10").arg(v).arg(v));
        run(QStringLiteral("SelAll"));
        run(QStringLiteral("TriangulateMesh"));
    } else {
        // Roadmap 15, item 4: more than the command makes: a ball of rings and segments made here, its triangles two a
        // cell, the seam and the poles welded (nothing in the undo list but the ball itself).
        const int rings = std::max(8, int(std::lround(std::sqrt(faces / 4.0)))), segs = 2 * rings;
        ON_Mesh ball;
        ball.m_V.Reserve((rings - 1) * segs + 2);
        ball.m_F.Reserve(2 * segs * (rings - 1));
        ball.m_V.Append(ON_3fPoint(0, 0, 10));
        for (int i = 1; i < rings; ++i) {
            const double a = ON_PI * i / rings, z = 10 * std::cos(a), r = 10 * std::sin(a);
            for (int j = 0; j < segs; ++j) {
                const double b = 2 * ON_PI * j / segs;
                ball.m_V.Append(ON_3fPoint(float(r * std::cos(b)), float(r * std::sin(b)), float(z)));
            }
        }
        ball.m_V.Append(ON_3fPoint(0, 0, -10));
        const int south = ball.m_V.Count() - 1;
        auto at = [&](int i, int j) { return 1 + (i - 1) * segs + (j % segs); };
        auto tri = [&](int a, int b, int c) {
            ON_MeshFace& f = ball.m_F.AppendNew();
            f.vi[0] = a, f.vi[1] = b, f.vi[2] = f.vi[3] = c;
        };
        for (int j = 0; j < segs; ++j) tri(0, at(1, j), at(1, j + 1));
        for (int i = 1; i + 1 < rings; ++i)
            for (int j = 0; j < segs; ++j) {
                tri(at(i, j), at(i + 1, j), at(i + 1, j + 1));
                tri(at(i, j), at(i + 1, j + 1), at(i, j + 1));
            }
        for (int j = 0; j < segs; ++j) tri(south, at(rings - 1, j + 1), at(rings - 1, j));
        ball.ComputeVertexNormals();
        m_doc.add(ball);
        ball.Destroy();
    }
    run(QStringLiteral("SelAll"));
    run(QStringLiteral("ZoomAllSelected"));
    const double made = clock.nsecsElapsed() * 1e-9;
    int count = 0;
    for (const dn::Object& o : m_doc.objects())
        if (const auto* m = ON_Mesh::Cast(o.geometry.get())) count += m->FaceCount();
    for (auto* vp : m_viewports) vp->grabFramebuffer();  // every view painted once before anything is timed
    QCoreApplication::processEvents();
    clock.restart();
    run(QStringLiteral("Sculpt Brush=Clay Radius=1 Strength=50 Symmetry=Off DynamicTopology=Off"));
    QCoreApplication::processEvents();
    const double entered = clock.nsecsElapsed() * 1e-9;
    QString shownIn;
    for (auto* vp : m_viewports)
        if (vp->isVisible()) shownIn += (shownIn.isEmpty() ? QString() : QStringLiteral(", ")) + vp->title();
    std::printf("[%d faces] made in %.2f s, Sculpt entered in %.2f s; views shown: %s; memory %.0f MB\n", count, made, entered,
                qPrintable(shownIn), dn::processMemoryMB());
    // Three strokes across the top of the ball, in the view Sculpt left filling the area (else the Perspective view).
    ViewportWidget* in = m_maximized ? m_maximized : activeViewport();
    for (int k = 0; k < 3 && in; ++k) {
        const double w = in->width(), h0 = in->height(), y = (0.42 + 0.06 * k) * h0;
        const QJsonObject r = ask({{"cmd", "view"}, {"name", in->title()}, {"action", "drag"}, {"timed", true},
                                   {"at", QJsonObject{{"screen", QJsonArray{0.38 * w, y}}}},
                                   {"to", QJsonObject{{"screen", QJsonArray{0.62 * w, y + 0.03 * h0}}}}});
        const QJsonArray h = r.value(QStringLiteral("handled_ms")).toArray(), p = r.value(QStringLiteral("painted_ms")).toArray();
        if (h.size() < 3 || p.size() != h.size()) {
            std::printf("stroke %d: not made: %s\n", k + 1, qPrintable(r.value(QStringLiteral("error")).toString()));
            continue;
        }
        double hs = 0, hm = 0, ps = 0, pm = 0;
        for (int i = 1; i + 1 < h.size(); ++i) {  // the first is the press, the last the release
            hs += h[i].toDouble(), hm = std::max(hm, h[i].toDouble());
            ps += p[i].toDouble(), pm = std::max(pm, p[i].toDouble());
        }
        const int n = int(h.size()) - 2;
        std::printf("stroke %d: %d moves, a move %.1f ms (handled %.1f, painted %.1f; slowest %.1f and %.1f); press %.1f ms, release %.1f ms\n",
                    k + 1, n, (hs + ps) / n, hs / n, ps / n, hm, pm, h[0].toDouble() + p[0].toDouble(),
                    h[h.size() - 1].toDouble() + p[p.size() - 1].toDouble());
        const QJsonObject stages = r.value(QStringLiteral("stages_ms")).toObject();
        for (auto it = stages.begin(); it != stages.end(); ++it) {
            const QJsonObject s = it.value().toObject();
            const double paints = std::max(1, s.value(QStringLiteral("paints")).toInt());
            std::printf("  %s: %d paints, a paint: grid %.1f, mesh build %.1f, mesh draw %.1f, lines build %.1f, lines draw %.1f, rest %.1f ms\n",
                        qPrintable(it.key()), int(paints), s.value(QStringLiteral("grid")).toDouble() / paints,
                        s.value(QStringLiteral("mesh_build")).toDouble() / paints, s.value(QStringLiteral("mesh_draw")).toDouble() / paints,
                        s.value(QStringLiteral("lines_build")).toDouble() / paints, s.value(QStringLiteral("lines_draw")).toDouble() / paints,
                        s.value(QStringLiteral("rest")).toDouble() / paints);
        }
    }
    std::printf("memory after the strokes %.0f MB\n", dn::processMemoryMB());
    clock.restart();
    ask({{"cmd", "key"}, {"key", "Enter"}});
    QCoreApplication::processEvents();
    std::printf("Sculpt left in %.2f s; memory %.0f MB\n", clock.nsecsElapsed() * 1e-9, dn::processMemoryMB());
    std::printf("%s\n", qPrintable(benchOrbitText(20, true)));
    std::fflush(stdout);
}

ON_Line MainWindow::sculptRay(ViewportWidget* vp, const QPointF& screen) const
{
    ON_Line ray = vp->viewRay(screen);
    if (vp->view() == ViewportWidget::View::Perspective) return ray;
    // A parallel view's ray is a short piece ending on its view plane: started far behind it, so the brush finds the
    // side of the object facing the view (and not only what lies beyond the plane).
    ON_3dVector back = ray.from - ray.to;
    if (!back.Unitize()) return ray;
    ray.from = ray.to + back * 1e7;
    return ray;
}

void MainWindow::sculptCursor(ViewportWidget* vp, const QPointF& screen)
{
    if (!m_runner.active() || !m_runner.prompt().sculpt) return;
    m_runner.setCursorRay(sculptRay(vp, screen), {});
}

void MainWindow::updateSculptPanel()
{
    if (!m_panels || !m_sculptPanel) return;
    const bool running = m_runner.active() && m_runner.runningName() == "Sculpt";
    if (!running) {
        const bool back = m_sculptPanelAuto && m_panels->currentWidget() == m_sculptPanel;
        m_sculptPanelAuto = m_sculptPanelShown = false;
        if (back) showPanel(m_sculptPanelBefore);  // it came by itself: the panel that was there again
    } else if (m_runner.prompt().sculpt && !m_sculptPanelShown) {
        // Once, as the sculpting begins: another panel opened meanwhile stays (the user, 2026-12-22: it jumped back).
        m_sculptPanelShown = true;
        if (m_panels->currentWidget() != m_sculptPanel) {
            m_sculptPanelBefore = std::max(0, m_panels->currentIndex());
            showPanel(m_panels->indexOf(m_sculptPanel));
            if (m_sculptPanelAction) m_sculptPanelAction->setChecked(true);
            m_sculptPanelAuto = true;
        }
    }
    if (m_sculptRefresh) m_sculptRefresh(dn::rememberedSculpt());
}

void MainWindow::addSculptPanel()
{
    if (!m_panels || !m_panelActions) return;
    auto* strip = qobject_cast<QToolBar*>(m_panelActions->parent());
    if (!strip) return;
    buildSculptPanel();
    const QString art = QStringLiteral("sculpt.sculpt");
    auto* a = new QAction(PlaceholderIcon::hasArtwork(art) ? PlaceholderIcon::forCommand(art, QStringLiteral("Sculpt"), true)
                                                           : PlaceholderIcon::make(QStringLiteral("Sculpt"), false),
                          QStringLiteral("Sculpt"), strip);
    a->setToolTip(qtr("Sculpt: brushes, symmetry, mask and topology; click a brush to start"));
    a->setCheckable(true);
    // Beside the SubD panel's button; last in the stack and the group, so the numbers window layouts keep stay right.
    strip->insertAction(m_displayPanelAction, a);
    m_panelActions->addAction(a);
    m_sculptPanelAction = a;
    connect(a, &QAction::triggered, this, [this] {
        m_sculptPanelAuto = false;  // opened by hand: stays after Sculpt ends
        showPanel(m_panels->indexOf(m_sculptPanel));
        m_sculptPanelAction->setChecked(true);
        updateSculptPanel();
    });
    updateSculptPanel();
}

void MainWindow::buildSculptPanel()
{
    // What is used all the time (Start / Done, the brushes, radius, strength) stays at the top; the rest scrolls below it.
    // The page asks for no width of its own (the user, 2026-11-17: the panel got wider with Sculpt and could not be dragged
    // narrow again): a page of the panel stack sets the stack's least width while it is there at all, so this one must
    // never need more than the other panels; its buttons shrink instead.
    auto* page = new QWidget(m_panels);
    page->setObjectName(QStringLiteral("sculptPanel"));
    page->setMinimumWidth(0);
    page->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    auto* pageBox = new QVBoxLayout(page);
    pageBox->setContentsMargins(0, 0, 0, 0);
    pageBox->setSpacing(0);
    auto* panel = new QWidget(page);
    panel->setObjectName(QStringLiteral("sculptPanelTop"));
    panel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto* box = new QVBoxLayout(panel);
    box->setContentsMargins(8, 8, 8, 4);
    box->setSpacing(6);
    auto* scroll = new QScrollArea(page);
    scroll->setObjectName(QStringLiteral("sculptPanelScroll"));
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setMinimumSize(0, 0);
    scroll->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    auto* lower = new QWidget(scroll);
    lower->setObjectName(QStringLiteral("sculptPanelContents"));
    lower->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto* sections = new QVBoxLayout(lower);
    sections->setContentsMargins(8, 2, 8, 8);
    sections->setSpacing(2);
    pageBox->addWidget(panel);
    pageBox->addWidget(scroll, 1);

    auto sculpting = [this] { return m_runner.active() && m_runner.prompt().sculpt; };
    auto choosing = [this] { return m_runner.active() && m_runner.runningName() == "Sculpt" && m_runner.prompt().selectObjects; };
    auto* titleRow = new QHBoxLayout;
    auto* title = new QLabel(qtr("Sculpt"), panel);
    QFont f = title->font();
    f.setBold(true);
    title->setFont(f);
    auto* go = new QPushButton(panel);
    go->setObjectName(QStringLiteral("sculptGo"));
    go->setAutoDefault(false);
    connect(go, &QPushButton::clicked, this, [this, sculpting, choosing] {
        if (sculpting() || choosing()) {
            m_runner.input(dn::Input::enter());
            replayHover();
        } else {
            runAction(QStringLiteral("sculpt.sculpt"));
        }
    });
    titleRow->addWidget(title, 1);
    titleRow->addWidget(go);
    box->addLayout(titleRow);
    auto* state = new QLabel(panel);
    state->setObjectName(QStringLiteral("sculptState"));
    state->setWordWrap(true);
    state->setStyleSheet(QStringLiteral("color: #6B7078;"));
    box->addWidget(state);
    // A setting: typed as the command's option while Sculpt runs, else remembered for the next one.
    auto set = [this](const QString& text, const std::function<void(dn::SculptSettings&)>& idle) {
        if (m_runner.active() && m_runner.runningName() == "Sculpt") {
            m_runner.typed(text.toStdString());
            replayHover();
        } else {
            idle(dn::rememberedSculpt());
        }
        updateSculptPanel();
    };
    // Brushes: one button each, with its icon.
    auto* grid = new QGridLayout;
    grid->setSpacing(3);
    std::vector<QToolButton*> brushes;
    for (int k = 0; k < int(std::size(kBrushOrder)); ++k) {
        const dn::SculptBrush b = kBrushOrder[k];
        auto* t = new QToolButton(panel);
        t->setObjectName(QStringLiteral("sculptBrush%1").arg(QString::fromLatin1(dn::sculptBrushName(b))));
        t->setCheckable(true);
        t->setAutoRaise(true);
        t->setIcon(QIcon(brushIconPath(b)));
        t->setIconSize(QSize(28, 28));
        t->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        t->setText(brushLabel(b));
        t->setToolTip(brushTip(b));
        // The brush in use stands out, also while the window is not in front (the system style draws it flat then).
        t->setStyleSheet(QStringLiteral("QToolButton:checked { background: #CFE0F7; border: 1px solid #2F6FC4; border-radius: 4px; }"));
        t->setMinimumWidth(1);  // an explicit least width: below its text's if the panel is narrow
        t->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        connect(t, &QToolButton::clicked, this, [this, set, b] {
            set(QStringLiteral("Brush=%1").arg(QString::fromLatin1(dn::sculptBrushName(b))), [b](dn::SculptSettings& s) { s.brush = b; });
            if (!m_runner.active() || m_runner.runningName() != "Sculpt") runAction(QStringLiteral("sculpt.sculpt"));
        });
        grid->addWidget(t, k / 4, k % 4);
        brushes.push_back(t);
    }
    box->addLayout(grid);
    // Radius, strength, and the two switches used most.
    auto* form = new QGridLayout;
    auto* radius = new QDoubleSpinBox(panel);
    radius->setObjectName(QStringLiteral("sculptRadius"));
    radius->setDecimals(3);
    radius->setRange(0, 1e6);
    radius->setSpecialValueText(qtr("Auto"));  // 0, before the first Sculpt: a tenth of the object
    radius->setToolTip(qtr("The brush's radius ([ and ], or Shift + scroll)"));
    connect(radius, &QDoubleSpinBox::editingFinished, this, [this, set, radius] {
        const double v = radius->value();
        if (v <= 0 && m_runner.active()) return updateSculptPanel();
        set(QStringLiteral("Radius=%1").arg(v), [v](dn::SculptSettings& s) { s.radius = v; });
    });
    auto* strength = new QSlider(Qt::Horizontal, panel);
    strength->setObjectName(QStringLiteral("sculptStrength"));
    strength->setRange(1, int(dn::kSculptMaxStrength));
    auto* strengthText = new QLabel(panel);
    auto setStrength = [set, strength] {
        const int v = strength->value();
        set(QStringLiteral("Strength=%1").arg(v), [v](dn::SculptSettings& s) { s.strength = v; });
    };
    connect(strength, &QSlider::valueChanged, strengthText, [strengthText](int v) { strengthText->setText(QString::number(v)); });
    connect(strength, &QSlider::sliderReleased, this, setStrength);
    connect(strength, &QSlider::actionTriggered, this, [strength, setStrength](int action) {
        if (action != QAbstractSlider::SliderMove) QTimer::singleShot(0, strength, setStrength);
    });
    form->addWidget(new QLabel(qtr("Radius"), panel), 0, 0);
    form->addWidget(radius, 0, 1, 1, 2);
    form->addWidget(new QLabel(qtr("Strength"), panel), 1, 0);
    form->addWidget(strength, 1, 1);
    form->addWidget(strengthText, 1, 2);
    form->setColumnStretch(1, 1);
    box->addLayout(form);
    // Named "Reverse Brush", not "Invert" (the user, 2026-11-18: taken for Invert Mask).
    auto* invert = new QCheckBox(qtr("Reverse Brush"), panel);
    invert->setObjectName(QStringLiteral("sculptInvert"));
    invert->setToolTip(qtr("Reverse the brush: it presses in instead of building up, and the Mask brush erases the mask (Option for one stroke). To swap the masked and unmasked parts, use Invert Mask."));
    connect(invert, &QCheckBox::clicked, this, [set](bool on) {
        set(on ? QStringLiteral("Invert=Yes") : QStringLiteral("Invert=No"), [on](dn::SculptSettings& s) { s.invert = on; });
    });
    // The polygon frame (the user, 2026-11-17): the meshes' face edges over them, as they are sculpted.
    auto* frameButton = new QToolButton(panel);
    frameButton->setObjectName(QStringLiteral("sculptFrame"));
    frameButton->setCheckable(true);
    frameButton->setIcon(QIcon(QStringLiteral(":/assets/icons/sculpt.frame.svg")));
    frameButton->setText(qtrAs("sculpt display", "Frame"));
    frameButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    frameButton->setMinimumWidth(1);
    frameButton->setToolTip(qtr("Polygon frame: show the mesh's edges over its faces while sculpting (Shift+F)"));
    connect(frameButton, &QToolButton::clicked, this, [set](bool on) {
        set(on ? QStringLiteral("Frame=On") : QStringLiteral("Frame=Off"), [on](dn::SculptSettings& s) { s.frame = on; });
    });
    auto* switches = new QHBoxLayout;
    switches->addWidget(invert, 1);
    switches->addWidget(frameButton);
    box->addLayout(switches);

    // Stroke: falloff, LazyMouse, spacing.
    auto* strokeBox = addSection(sections, lower, QStringLiteral("Stroke"), qtr("Stroke"));
    auto* strokeForm = new QGridLayout;
    auto* falloff = new QComboBox(lower);
    falloff->setObjectName(QStringLiteral("sculptFalloff"));
    for (const auto f2 : {dn::SculptFalloff::Brush, dn::SculptFalloff::Smooth, dn::SculptFalloff::Linear, dn::SculptFalloff::Sharp,
                          dn::SculptFalloff::Flat})
        falloff->addItem(falloffLabel(f2), QString::fromLatin1(dn::sculptFalloffName(f2)));
    falloff->setToolTip(qtr("How the brush fades towards its rim (Brush: each brush's own curve)"));
    connect(falloff, &QComboBox::activated, this, [set, falloff](int i) {
        set(QStringLiteral("Falloff=%1").arg(falloff->currentData().toString()), [i](dn::SculptSettings& s) { s.falloff = dn::SculptFalloff(i); });
    });
    auto* spacing = new QDoubleSpinBox(lower);
    spacing->setObjectName(QStringLiteral("sculptSpacing"));
    spacing->setRange(0.01, 2);
    spacing->setSingleStep(0.05);
    spacing->setDecimals(2);
    spacing->setToolTip(qtr("Stroke spacing: a dab every this much of the radius"));
    connect(spacing, &QDoubleSpinBox::editingFinished, this, [set, spacing] {
        const double v = spacing->value();
        set(QStringLiteral("Spacing=%1").arg(v), [v](dn::SculptSettings& s) { s.spacing = v; });
    });
    auto* lazy = new QCheckBox(qtr("LazyMouse"), lower);
    lazy->setObjectName(QStringLiteral("sculptLazy"));
    lazy->setToolTip(qtr("The brush's tip trails the cursor, for smooth lines"));
    connect(lazy, &QCheckBox::clicked, this, [set](bool on) {
        set(on ? QStringLiteral("LazyMouse=On") : QStringLiteral("LazyMouse=Off"), [on](dn::SculptSettings& s) { s.lazy = on; });
    });
    strokeForm->addWidget(new QLabel(qtr("Falloff"), lower), 0, 0);
    strokeForm->addWidget(falloff, 0, 1);
    strokeForm->addWidget(new QLabel(qtr("Spacing"), lower), 1, 0);
    strokeForm->addWidget(spacing, 1, 1);
    strokeForm->setColumnStretch(1, 1);
    strokeBox->addLayout(strokeForm);
    strokeBox->addWidget(lazy);

    // Symmetry.
    auto* symBox = addSection(sections, lower, QStringLiteral("Symmetry"), qtr("Symmetry"));
    auto* symRow = new QHBoxLayout;
    symRow->setSpacing(8);
    QCheckBox* axes[3];
    const char* names[3] = {"X", "Y", "Z"};
    for (int a = 0; a < 3; ++a) {
        axes[a] = new QCheckBox(QString::fromLatin1(names[a]), lower);
        axes[a]->setObjectName(QStringLiteral("sculptSym%1").arg(QString::fromLatin1(names[a])));
        symRow->addWidget(axes[a]);
    }
    auto* frame = new QComboBox(lower);
    frame->setObjectName(QStringLiteral("sculptSymFrame"));
    frame->addItem(qtr("World"), QStringLiteral("World"));
    frame->addItem(qtr("CPlane"), QStringLiteral("CPlane"));
    frame->addItem(qtrAs("sculpt symmetry", "Object"), QStringLiteral("Object"));
    frame->setToolTip(qtr("Symmetry planes: the world's, the construction plane's, or the object's own (through its centre, along its own axes)"));
    symRow->addWidget(frame, 1);
    symBox->addLayout(symRow);
    for (int a = 0; a < 3; ++a)
        connect(axes[a], &QCheckBox::clicked, this, [set, axes] {
            const bool x = axes[0]->isChecked(), y = axes[1]->isChecked(), z = axes[2]->isChecked();
            QString v;
            if (x) v += QLatin1Char('X');
            if (y) v += QLatin1Char('Y');
            if (z) v += QLatin1Char('Z');
            set(QStringLiteral("Symmetry=%1").arg(v.isEmpty() ? QStringLiteral("Off") : v),
                [x, y, z](dn::SculptSettings& s) { s.symX = x, s.symY = y, s.symZ = z; });
        });
    connect(frame, &QComboBox::activated, this, [set, frame](int i) {
        set(QStringLiteral("SymmetryFrame=%1").arg(frame->currentData().toString()),
            [i](dn::SculptSettings& s) { s.symFrame = dn::SculptSettings::SymmetryFrame(i); });
    });

    // Buttons that run an action: in Sculpt the mask's and Subdivide Patch act inside it (runAction), else on the selection.
    auto addButton = [this, lower](QGridLayout* into, int k, const QString& name, const QString& action, const QString& label) {
        auto* b = new QPushButton(label, lower);
        b->setObjectName(name);
        b->setAutoDefault(false);
        b->setIcon(QIcon(QStringLiteral(":/assets/icons/%1.svg").arg(action)));
        into->addWidget(b, k / 2, k % 2);
        return b;
    };
    auto* maskBox = addSection(sections, lower, QStringLiteral("Mask"), qtrAs("sculpt panel", "Mask"));
    auto* maskGrid = new QGridLayout;
    maskGrid->setSpacing(3);
    int k = 0;
    for (const auto& [name, action, label] : {std::tuple(QStringLiteral("sculptMaskClear"), QStringLiteral("sculpt.mask_clear"), qtr("Clear Mask")),
                                              std::tuple(QStringLiteral("sculptMaskInvert"), QStringLiteral("sculpt.mask_invert"), qtr("Invert Mask")),
                                              std::tuple(QStringLiteral("sculptMaskByCavity"), QStringLiteral("sculpt.mask_by_cavity"), qtr("Mask by Cavity"))}) {
        const QString id = action;
        connect(addButton(maskGrid, k++, name, id, label), &QPushButton::clicked, this, [this, id] { runAction(id); });
    }
    maskBox->addLayout(maskGrid);

    // Topology. Dynamic topology (the user, 2026-11-18: SnakeHook adding faces while it pulls) and its detail size (0:
    // Auto, each object's own mean edge length); Subdivide Patch; Remesh (the user, 2026-11-17): voxel-remeshes the
    // objects without leaving Sculpt (one undo step, the mask kept).
    auto* topoBox = addSection(sections, lower, QStringLiteral("Topology"), qtr("Topology"));
    auto* dynTopo = new QCheckBox(qtr("Dynamic Topology"), lower);
    dynTopo->setObjectName(QStringLiteral("sculptDynTopo"));
    dynTopo->setToolTip(qtr("SnakeHook adds faces where it stretches the mesh and merges faces it squeezes, so what it pulls out keeps about the same face size (meshes only)"));
    connect(dynTopo, &QCheckBox::clicked, this, [set](bool on) {
        set(on ? QStringLiteral("DynamicTopology=On") : QStringLiteral("DynamicTopology=Off"), [on](dn::SculptSettings& s) { s.dynTopo = on, s.dynTopoAll = false; });
    });
    // Card SCULPT-AI-H: dynamic topology for the brushes that build up or cut as well.
    auto* dynTopoAll = new QCheckBox(qtr("Also Clay, Standard, Inflate, Crease, Trim, Line"), lower);
    dynTopoAll->setObjectName(QStringLiteral("sculptDynTopoAll"));
    dynTopoAll->setToolTip(qtr("These brushes add faces under the brush too, down to the detail size, so a coarse mesh takes a small brush (meshes only; it changes the mesh's faces)"));
    connect(dynTopoAll, &QCheckBox::clicked, this, [set](bool on) {
        set(on ? QStringLiteral("DynamicTopology=All") : QStringLiteral("DynamicTopology=On"), [on](dn::SculptSettings& s) { s.dynTopo = true, s.dynTopoAll = on; });
    });
    auto* detail = new QDoubleSpinBox(lower);
    detail->setObjectName(QStringLiteral("sculptDetail"));
    detail->setDecimals(3);
    detail->setRange(0, 1e6);
    detail->setSpecialValueText(qtr("Auto"));
    detail->setToolTip(qtr("Detail: the edge length dynamic topology keeps to (Auto: the object's own mean edge length, at most half the radius)"));
    connect(detail, &QDoubleSpinBox::editingFinished, this, [set, detail] {
        const double v = detail->value();
        set(QStringLiteral("Detail=%1").arg(v), [v](dn::SculptSettings& s) { s.detail = v; });
    });
    auto* resolution = new QSpinBox(lower);
    resolution->setObjectName(QStringLiteral("sculptRemeshResolution"));
    resolution->setRange(16, 1024);
    resolution->setSingleStep(16);
    resolution->setToolTip(qtr("Voxels along the longest side of the sculpted objects (more: finer detail, more triangles)"));
    auto setResolution = [set, resolution] {
        const int v = resolution->value();
        set(QStringLiteral("RemeshResolution=%1").arg(v), [v](dn::SculptSettings& s) { s.remeshResolution = v; });
    };
    connect(resolution, &QSpinBox::editingFinished, this, setResolution);
    auto* topoForm = new QGridLayout;
    topoForm->addWidget(new QLabel(qtr("Detail"), lower), 0, 0);
    topoForm->addWidget(detail, 0, 1);
    topoForm->addWidget(new QLabel(qtr("Resolution"), lower), 1, 0);
    topoForm->addWidget(resolution, 1, 1);
    topoForm->setColumnStretch(1, 1);
    auto* topoGrid = new QGridLayout;
    topoGrid->setSpacing(3);
    auto* remesh = addButton(topoGrid, 0, QStringLiteral("sculptRemesh"), QStringLiteral("mesh.voxel_remesh"), qtr("Remesh"));
    remesh->setToolTip(qtr("Voxel remesh the sculpted objects into even triangles and go on sculpting (the mask is kept; one undo step)"));
    connect(remesh, &QPushButton::clicked, this, [this, sculpting, setResolution] {
        if (!sculpting()) return;
        setResolution();
        m_runner.typed("Remesh");
        replayHover();
    });
    connect(addButton(topoGrid, 1, QStringLiteral("sculptSubdivide"), QStringLiteral("sculpt.subdivide_patch"), qtr("Subdivide Patch")),
            &QPushButton::clicked, this, [this] { runAction(QStringLiteral("sculpt.subdivide_patch")); });
    topoBox->addWidget(dynTopo);
    topoBox->addWidget(dynTopoAll);
    topoBox->addLayout(topoForm);
    topoBox->addLayout(topoGrid);

    // The tools that end Sculpt and start on the sculpted objects.
    auto* toolsBox = addSection(sections, lower, QStringLiteral("Tools"), qtr("Tools that end Sculpt"));
    auto* tools = new QGridLayout;
    tools->setSpacing(3);
    const std::pair<const char*, QString> toolDefs[] = {{"subd.quad_remesh", qtr("Quad Remesh")},
                                                        {"subd.retopo", qtr("Retopology")},
                                                        {"subd.project_to_target", qtr("Project to Target")},
                                                        {"subd.polygroups", qtr("Polygroups")},
                                                        {"subd.groups_to_creases", qtr("Groups to Creases")},
                                                        {"mesh.voxel_remesh", qtr("Voxel Remesh…")}};
    k = 0;
    for (const auto& [id, label] : toolDefs) {
        const QString action = QString::fromLatin1(id);
        auto* b = addButton(tools, k++, QStringLiteral("sculptTool_%1").arg(action), action, label);
        b->setToolTip(qtr("Ends Sculpt, then starts %1 on the sculpted objects").arg(label));
        connect(b, &QPushButton::clicked, this, [this, action] {
            if (m_runner.active() && m_runner.prompt().sculpt) m_runner.input(dn::Input::escape());  // ends Sculpt as Enter does
            runAction(action);
        });
    }
    toolsBox->addLayout(tools);
    auto* hint = new QLabel(qtr("Keys: 1-9 and 0 pick a brush, [ ] radius, Shift smooths, Option inverts, Shift+F frame, right drag turns the view, Enter ends."), lower);
    hint->setWordWrap(true);
    hint->setStyleSheet(QStringLiteral("color: #6B7078;"));
    sections->addSpacing(4);
    sections->addWidget(hint);
    sections->addStretch(1);
    m_sculptRefresh = [=](const dn::SculptSettings& s) {
        const bool on1 = sculpting(), choose = choosing();
        go->setText(on1 ? qtr("Done") : qtrAs("sculpt panel", "Start"));
        go->setToolTip(on1 ? qtr("End Sculpt (Enter)") : qtr("Start sculpting the selected meshes, SubDs or surfaces"));
        state->setText(on1      ? qtr("Drag on the object to sculpt.")
                       : choose ? qtr("Select what to sculpt, then click Start.")
                                : qtr("Select an object, then click a brush."));
        remesh->setEnabled(on1);
        for (size_t i = 0; i < brushes.size(); ++i) brushes[i]->setChecked(kBrushOrder[i] == s.brush);
        {
            const QSignalBlocker b1(radius), b2(strength), b3(falloff), b4(invert), b5(frame), b6(lazy), b7(spacing), b8(resolution), b9(frameButton), b10(dynTopo), b11(detail);
            dynTopo->setChecked(s.dynTopo);
            {
                const QSignalBlocker b12(dynTopoAll);
                dynTopoAll->setChecked(s.dynTopo && s.dynTopoAll);
            }
            if (!detail->hasFocus()) detail->setValue(s.detail);
            frameButton->setChecked(s.frame);
            if (!resolution->hasFocus()) resolution->setValue(s.remeshResolution);
            if (!radius->hasFocus()) radius->setValue(s.radius);
            if (!strength->isSliderDown()) strength->setValue(int(std::lround(s.strength)));
            strengthText->setText(QString::number(int(std::lround(s.strength))));
            falloff->setCurrentIndex(int(s.falloff));
            invert->setChecked(s.invert);
            frame->setCurrentIndex(int(s.symFrame));
            lazy->setChecked(s.lazy);
            if (!spacing->hasFocus()) spacing->setValue(s.spacing);
        }
        const bool on[3] = {s.symX, s.symY, s.symZ};
        for (int a = 0; a < 3; ++a) {
            const QSignalBlocker b(axes[a]);
            axes[a]->setChecked(on[a]);
        }
    };
    // Nothing in it may hold the width up: combo boxes, spin boxes, buttons, the slider and the check boxes keep their
    // own width while there is room and give way below it (an explicit least width of 1 replaces their text's).
    for (QWidget* w : page->findChildren<QWidget*>()) {
        if (qobject_cast<QComboBox*>(w) || qobject_cast<QAbstractSpinBox*>(w) || qobject_cast<QPushButton*>(w) ||
            qobject_cast<QSlider*>(w) || qobject_cast<QCheckBox*>(w) || qobject_cast<QLabel*>(w))
            w->setMinimumWidth(1);
        if (auto* c = qobject_cast<QComboBox*>(w)) {
            c->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            c->setMinimumContentsLength(4);
        }
    }
    scroll->setWidget(lower);
    m_sculptPanel = page;
    m_panels->addWidget(page);
}

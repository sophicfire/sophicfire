// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The window's side of Sculpt (docs/commands/sculpt.md, batch 18). While the prompt asks for sculpting (Prompt::sculpt,
// with brushDrag), a left drag is a stroke (Input::Kind::Drag, as for the terrain brushes, but with a parallel view's ray
// started far behind it); Option + left drag is a stroke the other way round (Input::Kind::Drag with text "invert"); the
// right button always turns the view, as everywhere else (the user, 2026-11-17: a right drag on the object painted);
// 1-9 and 0 with an empty command line pick a brush, Shift+F shows or hides the polygon frame, Shift + scroll changes the
// radius. The brush panel (in the right-hand panel stack while Sculpt runs) shows the settings and types
// them as the command's options.
#include "MainWindow.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include "Language.h"
#include "ViewportWidget.h"
#include "core/Sculpt.h"

namespace {

// The brushes in the order of the number keys (1 .. 9, then 0) and the panel.
const dn::SculptBrush kBrushOrder[] = {dn::SculptBrush::Clay,    dn::SculptBrush::Standard, dn::SculptBrush::Inflate,
                                       dn::SculptBrush::Crease,  dn::SculptBrush::Flatten,  dn::SculptBrush::Move,
                                       dn::SculptBrush::Smooth,  dn::SculptBrush::Pinch,    dn::SculptBrush::SnakeHook,
                                       dn::SculptBrush::Twist,   dn::SculptBrush::Mask};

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
    }
    return {};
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
            const int index = e->key() == Qt::Key_0 ? 9 : e->key() - Qt::Key_1;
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
        return true;
    }
    return false;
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
    const bool on = m_runner.active() && m_runner.prompt().sculpt;
    if (!on) {
        if (m_sculptPanel && m_panels && m_panels->currentWidget() == m_sculptPanel) showPanel(m_sculptPanelBefore);
        return;
    }
    if (!m_panels) return;
    if (!m_sculptPanel) buildSculptPanel();
    if (m_panels->currentWidget() != m_sculptPanel) {
        m_sculptPanelBefore = std::max(0, m_panels->currentIndex());
        m_panels->setCurrentWidget(m_sculptPanel);
    }
    // The settings as they are now.
    const dn::SculptSettings& s = dn::rememberedSculpt();
    if (m_sculptRefresh) m_sculptRefresh(s);
}

void MainWindow::buildSculptPanel()
{
    // In a scroll area that asks for no width of its own (the user, 2026-11-17: the panel got wider with Sculpt and could
    // not be dragged narrow again): a page of the panel stack sets the stack's least width while it is there at all, so
    // the brush panel must never need more than the other panels; its buttons shrink instead.
    auto* scroll = new QScrollArea(m_panels);
    scroll->setObjectName(QStringLiteral("sculptPanel"));
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setMinimumWidth(0);
    scroll->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto* panel = new QWidget(scroll);
    panel->setObjectName(QStringLiteral("sculptPanelContents"));
    panel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto* box = new QVBoxLayout(panel);
    box->setContentsMargins(8, 8, 8, 8);
    box->setSpacing(6);
    auto* title = new QLabel(qtr("Sculpt"), panel);
    QFont f = title->font();
    f.setBold(true);
    title->setFont(f);
    box->addWidget(title);
    auto type = [this](const QString& text) {
        if (!m_runner.active() || !m_runner.prompt().sculpt) return;
        m_runner.typed(text.toStdString());
        replayHover();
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
        t->setMinimumWidth(1);  // an explicit least width: below its text's if the panel is narrow
        t->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        connect(t, &QToolButton::clicked, this, [type, b] { type(QStringLiteral("Brush=%1").arg(QString::fromLatin1(dn::sculptBrushName(b)))); });
        grid->addWidget(t, k / 4, k % 4);
        brushes.push_back(t);
    }
    box->addLayout(grid);
    // Radius, strength, falloff.
    auto* form = new QGridLayout;
    auto* radius = new QDoubleSpinBox(panel);
    radius->setObjectName(QStringLiteral("sculptRadius"));
    radius->setDecimals(3);
    radius->setRange(0.001, 1e6);
    radius->setToolTip(qtr("The brush's radius ([ and ], or Shift + scroll)"));
    connect(radius, &QDoubleSpinBox::editingFinished, this, [type, radius] { type(QStringLiteral("Radius=%1").arg(radius->value())); });
    auto* strength = new QSlider(Qt::Horizontal, panel);
    strength->setObjectName(QStringLiteral("sculptStrength"));
    strength->setRange(1, int(dn::kSculptMaxStrength));
    auto* strengthText = new QLabel(panel);
    connect(strength, &QSlider::valueChanged, strengthText, [strengthText](int v) { strengthText->setText(QString::number(v)); });
    connect(strength, &QSlider::sliderReleased, this, [type, strength] { type(QStringLiteral("Strength=%1").arg(strength->value())); });
    connect(strength, &QSlider::actionTriggered, this, [type, strength](int action) {
        if (action != QAbstractSlider::SliderMove)
            QTimer::singleShot(0, strength, [type, strength] { type(QStringLiteral("Strength=%1").arg(strength->value())); });
    });
    auto* falloff = new QComboBox(panel);
    falloff->setObjectName(QStringLiteral("sculptFalloff"));
    for (const auto f2 : {dn::SculptFalloff::Brush, dn::SculptFalloff::Smooth, dn::SculptFalloff::Linear, dn::SculptFalloff::Sharp,
                          dn::SculptFalloff::Flat})
        falloff->addItem(falloffLabel(f2), QString::fromLatin1(dn::sculptFalloffName(f2)));
    falloff->setToolTip(qtr("How the brush fades towards its rim (Brush: each brush's own curve)"));
    connect(falloff, &QComboBox::activated, this, [type, falloff](int) { type(QStringLiteral("Falloff=%1").arg(falloff->currentData().toString())); });
    form->addWidget(new QLabel(qtr("Radius"), panel), 0, 0);
    form->addWidget(radius, 0, 1, 1, 2);
    form->addWidget(new QLabel(qtr("Strength"), panel), 1, 0);
    form->addWidget(strength, 1, 1);
    form->addWidget(strengthText, 1, 2);
    form->addWidget(new QLabel(qtr("Falloff"), panel), 2, 0);
    form->addWidget(falloff, 2, 1, 1, 2);
    box->addLayout(form);
    // Invert, symmetry, LazyMouse.
    // Named "Reverse Brush", not "Invert" (the user, 2026-11-18: taken for Invert Mask, the button below).
    auto* invert = new QCheckBox(qtr("Reverse Brush"), panel);
    invert->setObjectName(QStringLiteral("sculptInvert"));
    invert->setToolTip(qtr("Reverse the brush: it presses in instead of building up, and the Mask brush erases the mask (Option for one stroke). To swap the masked and unmasked parts, use Invert Mask."));
    connect(invert, &QCheckBox::clicked, this, [type](bool on) { type(on ? QStringLiteral("Invert=Yes") : QStringLiteral("Invert=No")); });
    box->addWidget(invert);
    auto* symRow = new QHBoxLayout;
    symRow->addWidget(new QLabel(qtr("Symmetry"), panel));
    QCheckBox* axes[3];
    const char* names[3] = {"X", "Y", "Z"};
    for (int a = 0; a < 3; ++a) {
        axes[a] = new QCheckBox(QString::fromLatin1(names[a]), panel);
        axes[a]->setObjectName(QStringLiteral("sculptSym%1").arg(QString::fromLatin1(names[a])));
        symRow->addWidget(axes[a]);
    }
    auto* frame = new QComboBox(panel);
    frame->setObjectName(QStringLiteral("sculptSymFrame"));
    frame->addItem(qtr("World"), QStringLiteral("World"));
    frame->addItem(qtr("CPlane"), QStringLiteral("CPlane"));
    frame->addItem(qtrAs("sculpt symmetry", "Object"), QStringLiteral("Object"));
    frame->setToolTip(qtr("Symmetry planes: the world's, the construction plane's, or the object's own (through its centre, along its own axes)"));
    symRow->addWidget(frame);
    box->addLayout(symRow);
    for (int a = 0; a < 3; ++a)
        connect(axes[a], &QCheckBox::clicked, this, [type, axes] {
            QString v;
            if (axes[0]->isChecked()) v += QLatin1Char('X');
            if (axes[1]->isChecked()) v += QLatin1Char('Y');
            if (axes[2]->isChecked()) v += QLatin1Char('Z');
            type(QStringLiteral("Symmetry=%1").arg(v.isEmpty() ? QStringLiteral("Off") : v));
        });
    connect(frame, &QComboBox::activated, this, [type, frame](int) { type(QStringLiteral("SymmetryFrame=%1").arg(frame->currentData().toString())); });
    auto* lazyRow = new QHBoxLayout;
    auto* lazy = new QCheckBox(qtr("LazyMouse"), panel);
    lazy->setObjectName(QStringLiteral("sculptLazy"));
    lazy->setToolTip(qtr("The brush's tip trails the cursor, for smooth lines"));
    connect(lazy, &QCheckBox::clicked, this, [type](bool on) { type(on ? QStringLiteral("LazyMouse=On") : QStringLiteral("LazyMouse=Off")); });
    auto* spacing = new QDoubleSpinBox(panel);
    spacing->setObjectName(QStringLiteral("sculptSpacing"));
    spacing->setRange(0.01, 2);
    spacing->setSingleStep(0.05);
    spacing->setDecimals(2);
    spacing->setToolTip(qtr("Stroke spacing: a dab every this much of the radius"));
    connect(spacing, &QDoubleSpinBox::editingFinished, this, [type, spacing] { type(QStringLiteral("Spacing=%1").arg(spacing->value())); });
    lazyRow->addWidget(lazy);
    // The polygon frame (the user, 2026-11-17): the meshes' face edges over them, as they are sculpted.
    auto* frameButton = new QToolButton(panel);
    frameButton->setObjectName(QStringLiteral("sculptFrame"));
    frameButton->setCheckable(true);
    frameButton->setIcon(QIcon(QStringLiteral(":/assets/icons/sculpt.frame.svg")));
    frameButton->setText(qtrAs("sculpt display", "Frame"));
    frameButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    frameButton->setMinimumWidth(1);
    frameButton->setToolTip(qtr("Polygon frame: show the mesh's edges over its faces while sculpting (Shift+F)"));
    connect(frameButton, &QToolButton::clicked, this, [type](bool on) { type(on ? QStringLiteral("Frame=On") : QStringLiteral("Frame=Off")); });
    lazyRow->addWidget(frameButton);
    lazyRow->addStretch(1);
    lazyRow->addWidget(new QLabel(qtr("Spacing"), panel));
    lazyRow->addWidget(spacing);
    box->addLayout(lazyRow);
    // Dynamic topology (the user, 2026-11-18: SnakeHook adding faces while it pulls) and its detail size (0: Auto, each
    // object's own mean edge length).
    auto* topoRow = new QHBoxLayout;
    auto* dynTopo = new QCheckBox(qtr("Dynamic Topology"), panel);
    dynTopo->setObjectName(QStringLiteral("sculptDynTopo"));
    dynTopo->setToolTip(qtr("SnakeHook adds faces where it stretches the mesh and merges faces it squeezes, so what it pulls out keeps about the same face size (meshes only)"));
    connect(dynTopo, &QCheckBox::clicked, this, [type](bool on) { type(on ? QStringLiteral("DynamicTopology=On") : QStringLiteral("DynamicTopology=Off")); });
    auto* detail = new QDoubleSpinBox(panel);
    detail->setObjectName(QStringLiteral("sculptDetail"));
    detail->setDecimals(3);
    detail->setRange(0, 1e6);
    detail->setSpecialValueText(qtr("Auto"));
    detail->setToolTip(qtr("Detail: the edge length dynamic topology keeps to (Auto: the object's own mean edge length, at most half the radius)"));
    connect(detail, &QDoubleSpinBox::editingFinished, this, [type, detail] { type(QStringLiteral("Detail=%1").arg(detail->value())); });
    topoRow->addWidget(dynTopo);
    box->addLayout(topoRow);
    auto* detailRow = new QHBoxLayout;
    detailRow->addSpacing(22);
    detailRow->addWidget(new QLabel(qtr("Detail"), panel));
    detailRow->addWidget(detail, 1);
    box->addLayout(detailRow);
    // The mask and more points.
    auto* actions = new QGridLayout;
    const std::pair<const char*, QString> buttons[] = {{"MaskClear", qtr("Clear Mask")},
                                                       {"MaskInvert", qtr("Invert Mask")},
                                                       {"MaskByCavity", qtr("Mask by Cavity")},
                                                       {"Subdivide", qtr("Subdivide Patch")}};
    int k = 0;
    for (const auto& [option, label] : buttons) {
        auto* b = new QPushButton(label, panel);
        b->setObjectName(QStringLiteral("sculpt%1").arg(QString::fromLatin1(option)));
        const QString id = QStringLiteral("sculpt.%1").arg(k == 0 ? QStringLiteral("mask_clear") : k == 1 ? QStringLiteral("mask_invert")
                                                                                       : k == 2 ? QStringLiteral("mask_by_cavity")
                                                                                                : QStringLiteral("subdivide_patch"));
        b->setIcon(QIcon(QStringLiteral(":/assets/icons/%1.svg").arg(id)));
        const QString opt = QString::fromLatin1(option);
        connect(b, &QPushButton::clicked, this, [type, opt] { type(opt); });
        actions->addWidget(b, k / 2, k % 2);
        ++k;
    }
    box->addLayout(actions);
    // Remesh (the user, 2026-11-17: the remesh tools in Sculpt): Remesh voxel-remeshes the objects without leaving Sculpt
    // (one undo step, the mask kept); the other tools end Sculpt and start on the sculpted objects.
    auto* remeshTitle = new QLabel(qtr("Remesh"), panel);
    remeshTitle->setFont(f);
    box->addWidget(remeshTitle);
    auto* remeshRow = new QHBoxLayout;
    auto* resolution = new QSpinBox(panel);
    resolution->setObjectName(QStringLiteral("sculptRemeshResolution"));
    resolution->setRange(16, 1024);
    resolution->setSingleStep(16);
    resolution->setToolTip(qtr("Voxels along the longest side of the sculpted objects (more: finer detail, more triangles)"));
    connect(resolution, &QSpinBox::editingFinished, this, [type, resolution] {
        type(QStringLiteral("RemeshResolution=%1").arg(resolution->value()));
    });
    auto* remesh = new QPushButton(qtr("Remesh"), panel);
    remesh->setObjectName(QStringLiteral("sculptRemesh"));
    remesh->setIcon(QIcon(QStringLiteral(":/assets/icons/mesh.voxel_remesh.svg")));
    remesh->setToolTip(qtr("Voxel remesh the sculpted objects into even triangles and go on sculpting (the mask is kept; one undo step)"));
    connect(remesh, &QPushButton::clicked, this, [type, resolution] {
        type(QStringLiteral("RemeshResolution=%1").arg(resolution->value()));
        type(QStringLiteral("Remesh"));
    });
    remeshRow->addWidget(new QLabel(qtr("Resolution"), panel));
    remeshRow->addWidget(resolution);
    remeshRow->addWidget(remesh, 1);
    box->addLayout(remeshRow);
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
        auto* b = new QPushButton(label, panel);
        const QString action = QString::fromLatin1(id);
        b->setObjectName(QStringLiteral("sculptTool_%1").arg(action));
        b->setIcon(QIcon(QStringLiteral(":/assets/icons/%1.svg").arg(action)));
        b->setToolTip(qtr("Ends Sculpt, then starts %1 on the sculpted objects").arg(label));
        connect(b, &QPushButton::clicked, this, [this, action] {
            if (m_runner.active() && m_runner.prompt().sculpt) m_runner.input(dn::Input::escape());  // ends Sculpt as Enter does
            runAction(action);
        });
        tools->addWidget(b, k / 2, k % 2);
        ++k;
    }
    box->addLayout(tools);
    auto* hint = new QLabel(qtr("Keys: 1-9 and 0 pick a brush, [ ] radius, Shift smooths, Option inverts, Shift+F frame, right drag turns the view, Enter ends."), panel);
    hint->setWordWrap(true);
    hint->setStyleSheet(QStringLiteral("color: #6B7078;"));
    box->addWidget(hint);
    box->addStretch(1);
    m_sculptRefresh = [=](const dn::SculptSettings& s) {
        for (size_t i = 0; i < brushes.size(); ++i) brushes[i]->setChecked(kBrushOrder[i] == s.brush);
        {
            const QSignalBlocker b1(radius), b2(strength), b3(falloff), b4(invert), b5(frame), b6(lazy), b7(spacing), b8(resolution), b9(frameButton), b10(dynTopo), b11(detail);
            dynTopo->setChecked(s.dynTopo);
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
    for (QWidget* w : panel->findChildren<QWidget*>()) {
        if (qobject_cast<QComboBox*>(w) || qobject_cast<QAbstractSpinBox*>(w) || qobject_cast<QPushButton*>(w) ||
            qobject_cast<QSlider*>(w) || qobject_cast<QCheckBox*>(w) || qobject_cast<QLabel*>(w))
            w->setMinimumWidth(1);
        if (auto* c = qobject_cast<QComboBox*>(w)) {
            c->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            c->setMinimumContentsLength(4);
        }
    }
    scroll->setWidget(panel);
    m_sculptPanel = scroll;
    m_panels->addWidget(scroll);
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The Balloon panel (docs/commands/balloon.md, 修正 2026-11-17): the balloon tools in one place, after the user's DONG
// BALLOON LAB's panel. It shows in the right-hand panel stack while a balloon command runs (and goes back when it ends),
// and stays when opened with BalloonPanel (the Balloon tab) or when one of its buttons is used.
//
// - Tools: Draw tube, Break, Join, Tween, Array (linear, polar), Mirror (X, Y, Z), Inflate, the Balloon display mode.
// - The tube's settings (Radius, Curve, Plane and Offset, SnapToBalloons and SnapOffset, Closed, Output, Rebuild's
//   point count) are BalloonTube's options: changed here they are the remembered settings (core/Balloon.h
//   balloonSettings()), and a tube being drawn takes them at once (typed as its options, so its prompt follows).
// - Colour swatches set the next tube's colour, and colour the balloons selected (BalloonColor, so it undoes).
// - Inflate's Pressure, Stretch, Steps (0: Live) and Thickness: remembered, and typed into a running Inflate.
#include "MainWindow.h"

#include <cmath>

#include <QCheckBox>
#include <QCursor>
#include <QFileDialog>
#include <QHash>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QColorDialog>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QAbstractSpinBox>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStackedWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include "DisplayPanel.h"
#include "Language.h"
#include "ViewportWidget.h"
#include "core/Balloon.h"
#include "core/BalloonLab.h"
#include "core/Inflate.h"

namespace {

bool isBalloonCommand(const std::string& n)
{
    return n == "BalloonTube" || n == "BalloonBreak" || n == "BalloonJoin" || n == "BalloonTween" || n == "BalloonArray" ||
           n == "BalloonMirror" || n == "BalloonColor" || n == "Inflate" || n == "BalloonLab";
}

QIcon swatchIcon(const QColor& c, bool byLayer = false)
{
    QPixmap pm(22, 22);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(0, 0, 0, 90), 1));
    if (byLayer) {
        p.setBrush(Qt::white);
        p.drawEllipse(QRectF(2.5, 2.5, 17, 17));
        p.setPen(QPen(QColor(200, 40, 40), 1.6));
        p.drawLine(QPointF(6, 16), QPointF(16, 6));
    } else {
        p.setBrush(c);
        p.drawEllipse(QRectF(2.5, 2.5, 17, 17));
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, 120));  // a highlight, as on a balloon
        p.drawEllipse(QRectF(6, 5.5, 5, 3.5));
    }
    return QIcon(pm);
}

QString colorText(const ON_Color& c) { return QString::fromStdString(dn::balloonColorText(c)); }

}  // namespace

bool MainWindow::runBalloonPanelCommand(const QString& name)
{
    if (name.compare(QStringLiteral("BalloonPanel"), Qt::CaseInsensitive) != 0) return false;
    if (!m_panels) return true;
    if (!m_balloonPanel) buildBalloonPanel();
    if (m_panels->currentWidget() == m_balloonPanel) {
        m_balloonPanelPinned = false;
        showPanel(0);
        return true;
    }
    m_balloonPanelBefore = std::max(0, m_panels->currentIndex());
    m_balloonPanelPinned = true;
    m_panels->setCurrentWidget(m_balloonPanel);
    if (m_balloonRefresh) m_balloonRefresh();
    return true;
}

void MainWindow::updateBalloonPanel()
{
    if (!m_panels) return;
    const bool on = m_runner.active() && isBalloonCommand(m_runner.runningName());
    if (on) {
        if (!m_balloonPanel) buildBalloonPanel();
        if (m_panels->currentWidget() != m_balloonPanel) {
            m_balloonPanelBefore = std::max(0, m_panels->currentIndex());
            m_panels->setCurrentWidget(m_balloonPanel);
        }
    } else if (m_balloonPanel && !m_balloonPanelPinned && m_panels->currentWidget() == m_balloonPanel) {
        showPanel(m_balloonPanelBefore);
    }
    if (m_balloonRefresh && m_balloonPanel && m_panels->currentWidget() == m_balloonPanel) m_balloonRefresh();
}

void MainWindow::buildBalloonPanel()
{
    auto* scroll = new QScrollArea(m_panels);
    scroll->setObjectName(QStringLiteral("balloonPanel"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);  // fits the dock's width; scrolls only down
    auto* panel = new QWidget(scroll);
    scroll->setWidget(panel);
    auto* box = new QVBoxLayout(panel);
    box->setContentsMargins(8, 8, 8, 8);
    box->setSpacing(6);
    auto* title = new QLabel(qtr("Balloon"), panel);
    QFont f = title->font();
    f.setBold(true);
    title->setFont(f);
    box->addWidget(title);

    // A command run from the panel (the one running first cancelled); the panel stays after it.
    auto run = [this](const QString& command, const QString& args = QString()) {
        m_balloonPanelPinned = true;
        if (m_runner.active()) m_runner.input(dn::Input::escape());
        if (!m_runner.start(command.toStdString(), args.toStdString())) return;
        m_prompt->setFocus();
        replayHover();
    };
    // An option typed into the running command when it has that option (its prompt lists it).
    auto type = [this](const QString& option, const QString& value) {
        m_balloonPanelPinned = true;  // used: it stays when the command ends
        if (!m_runner.active()) return;
        const std::string o = option.toStdString();
        for (const auto& st : m_runner.prompt().options)
            if (st.name == o) {
                m_runner.typed(o + "=" + value.toStdString());
                replayHover();
                return;
            }
    };
    auto group = [panel, box](const QString& text) {
        auto* g = new QGroupBox(text, panel);
        auto* l = new QGridLayout(g);
        l->setContentsMargins(6, 6, 6, 6);
        l->setSpacing(4);
        box->addWidget(g);
        return l;
    };

    // ---- the lab (BalloonLab): the tool's way of working; Convert makes the DNURBS objects at the end.
    auto labOn = [this] { return m_runner.active() && m_runner.prompt().balloonLab; };
    // A word for the lab (it starts first when it is not running).
    auto lab = [this, run, labOn](const QString& word) {
        m_balloonPanelPinned = true;
        // Started with balloons selected it takes them in to edit; Draw is for a new one, so they are left alone.
        if (!labOn() && word == u"Draw") m_doc.clearSelection();
        if (!labOn()) run(QStringLiteral("BalloonLab"));
        if (!labOn() || word.isEmpty()) return;
        m_runner.typed(word.toStdString());
        replayHover();
    };
    auto* startLab = new QPushButton(QIcon(QStringLiteral(":/assets/icons/subd.balloon_lab.svg")), qtr("Start balloon lab"), panel);
    startLab->setObjectName(QStringLiteral("balloonStartLab"));
    startLab->setToolTip(qtr("Work as in DONG BALLOON LAB: draw, edit, move and copy light balloons; Convert makes them Sophicfire objects at the end"));
    connect(startLab, &QPushButton::clicked, this, [lab] { lab(QString()); });
    box->addWidget(startLab);
    auto* labState = new QLabel(panel);
    labState->setObjectName(QStringLiteral("balloonLabState"));
    labState->setWordWrap(true);
    box->addWidget(labState);
    struct Tool {
        const char* word;
        QString label, tip;
        bool mode;
    };
    const Tool tools[] = {
        {"Draw", qtr("Draw D"), qtr("Draw: click points of a tube, Enter finishes it"), true},
        {"Edit", qtr("Edit E"), qtr("Edit: drag the selected tube's points"), true},
        {"Move", qtr("Move M"), qtr("Move: drag the selected balloons"), true},
        {"Select", qtr("Select V"), qtr("Select: click balloons, Shift adds or takes away"), true},
        {"Break", qtr("Break B"), qtr("Break: click on a tube where to cut it (round ends both sides)"), false},
        {"Join", qtr("Join J"), qtr("Join two selected tubes, or close one into a loop"), false},
        {"Rebuild", qtr("Rebuild R"), qtr("The selected tubes' points remade (Rebuild points, below)"), false},
        {"Sphere", qtr("Sphere"), qtr("A sphere (an eye) at the selection, or at the drawing plane's origin"), false},
        {"Duplicate", qtr("Copy"), qtr("A copy of the selected balloons, a little aside"), false},
        {"Hide", qtr("Hide H"), qtr("Hide the selected (Shift+H shows all)"), false},
        {"ShowAll", qtr("Show all"), qtr("Show the hidden balloons"), false},
        {"Delete", qtr("Delete"), qtr("Delete the selected balloons"), false},
        {"Undo", qtr("Undo ⌘Z"), qtr("The lab's undo (a point being drawn first)"), false},
        {"Redo", qtr("Redo ⌘Y"), qtr("The lab's redo"), false},
        {"ApplyStyle", qtr("Style"), qtr("The radius and colour set here on the selected balloons"), false},
        {"Import", qtr("Open…"), qtr("Read a DONG BALLOON LAB scene (.json) into the lab"), false},
    };
    auto* toolGrid = new QGridLayout;
    toolGrid->setSpacing(3);
    std::vector<std::pair<QToolButton*, QString>> toolButtons;
    for (int k = 0; k < int(std::size(tools)); ++k) {
        const Tool& t = tools[k];
        auto* b = new QToolButton(panel);
        const QString word = QString::fromLatin1(t.word);
        b->setObjectName(QStringLiteral("balloonLab%1").arg(word));
        b->setCheckable(t.mode);
        b->setText(t.label);
        b->setToolTip(t.tip);
        b->setToolButtonStyle(Qt::ToolButtonTextOnly);
        b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        b->setMinimumWidth(36);
        if (word == u"Import") {
            connect(b, &QToolButton::clicked, this, [this, lab] {
                const QString path = QFileDialog::getOpenFileName(this, qtr("Open a DONG BALLOON LAB scene"), QString(),
                                                                  qtr("DONG BALLOON LAB (*.json)"));
                if (!path.isEmpty()) lab(QStringLiteral("Import=%1").arg(path));
            });
        } else {
            connect(b, &QToolButton::clicked, this, [lab, word] { lab(word); });
        }
        toolGrid->addWidget(b, k / 4, k % 4);
        if (t.mode) toolButtons.push_back({b, word});
    }
    box->addLayout(toolGrid);
    // Symmetry: both sides drawn and changed together, across planes through the centre (below, with Mirror's).
    auto* symRow = new QHBoxLayout;
    symRow->setSpacing(3);
    symRow->addWidget(new QLabel(qtr("Symmetry"), panel));
    std::vector<QToolButton*> symButtons;
    for (int a = 0; a < 3; ++a) {
        auto* b = new QToolButton(panel);
        const QString axis(QChar(u'X' + a));
        b->setObjectName(QStringLiteral("balloonSymmetry%1").arg(axis));
        b->setCheckable(true);
        b->setText(axis);
        b->setToolTip(qtr("Draw and edit both sides at once, mirrored across the plane through the centre square to %1. Key X: on and off", axis));
        b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        connect(b, &QToolButton::clicked, this, [this, labOn, type, a] {
            dn::BalloonSettings& st = dn::balloonSettings();
            const int axes = st.symmetry ^ (1 << a);
            const QString name = QString::fromStdString(dn::balloonSymmetryName(axes));
            m_balloonPanelPinned = true;
            if (labOn()) {
                m_runner.typed("Symmetry=" + name.toStdString());
                replayHover();
            } else {
                st.symmetry = axes;  // for the next lab or tube
                if (axes) st.symmetryLast = axes;
                type(QStringLiteral("Symmetry"), name);
            }
            if (m_balloonRefresh) m_balloonRefresh();
        });
        symRow->addWidget(b, 1);
        symButtons.push_back(b);
    }
    auto* symAt = new QToolButton(panel);
    symAt->setObjectName(QStringLiteral("balloonSymmetryAt"));
    symAt->setText(qtr("Through selected"));
    symAt->setToolTip(qtr("Put the symmetry plane through the middle of the selected balloons (a body, a head)"));
    symAt->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    connect(symAt, &QToolButton::clicked, this, [lab] { lab(QStringLiteral("SymmetryAt")); });
    symRow->addWidget(symAt, 4);
    box->addLayout(symRow);
    // Nudges (Move): the selected a step along an axis.
    auto* nudgeRow = new QGridLayout;
    nudgeRow->setSpacing(3);
    int col = 0;
    for (const char* n : {"X-", "Y-", "Z-", "X+", "Y+", "Z+"}) {
        auto* b = new QToolButton(panel);
        const QString w = QString::fromLatin1(n);
        b->setObjectName(QStringLiteral("balloonNudge%1").arg(w));
        b->setText(QString(w).replace(u'-', QChar(0x2212)));
        b->setToolTip(qtr("Move the selected one step along %1", w));
        b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        connect(b, &QToolButton::clicked, this, [lab, w] { lab(QStringLiteral("Nudge=%1").arg(w)); });
        nudgeRow->addWidget(b, col / 3, col % 3);
        ++col;
    }
    box->addLayout(nudgeRow);
    auto* convertRow = new QHBoxLayout;
    auto* finish = new QPushButton(qtr("Convert (Enter)"), panel);
    finish->setObjectName(QStringLiteral("balloonConvert"));
    finish->setToolTip(qtr("Make every balloon of the lab Sophicfire objects: centerlines with their SubD (or NURBS) tubes, with History, colours kept. Balloons converted before are changed in place"));
    finish->setDefault(true);
    auto* cancel = new QPushButton(qtr("Leave (Esc)"), panel);
    cancel->setObjectName(QStringLiteral("balloonLeave"));
    cancel->setToolTip(qtr("Leave the lab; its balloons are kept (with the file too) and BalloonLab goes on with them"));
    auto* discard = new QPushButton(qtr("Discard…"), panel);
    discard->setObjectName(QStringLiteral("balloonDiscard"));
    discard->setToolTip(qtr("Throw the lab's balloons away (it asks first)"));
    connect(discard, &QPushButton::clicked, this, [this, lab] { lab(QStringLiteral("Discard")); });
    connect(finish, &QPushButton::clicked, this, [this, labOn] {
        m_balloonPanelPinned = true;
        if (labOn()) m_runner.typed("Convert");
        else if (m_runner.active()) m_runner.input(dn::Input::enter());
    });
    connect(cancel, &QPushButton::clicked, this, [this, labOn] {
        m_balloonPanelPinned = true;
        if (labOn()) m_runner.typed("Leave");
        else if (m_runner.active()) m_runner.input(dn::Input::escape());
    });
    box->addWidget(finish);  // a row of its own: with the other two beside it its text was cut off
    convertRow->addWidget(cancel);
    convertRow->addWidget(discard);
    box->addLayout(convertRow);
    auto* display = new QPushButton(QIcon(QStringLiteral(":/assets/icons/view.balloon.svg")), qtr("Balloon display"), panel);
    display->setObjectName(QStringLiteral("balloonDisplay"));
    display->setToolTip(qtr("The Balloon display mode in the active view (again: Shaded)"));
    connect(display, &QPushButton::clicked, this, [this] {
        m_balloonPanelPinned = true;
        ViewportWidget* vp = activeViewport();
        if (!vp) return;
        const bool on = vp->displayMode() == ViewportWidget::DisplayMode::Balloon;
        vp->setDisplayMode(on ? ViewportWidget::DisplayMode::Shaded : ViewportWidget::DisplayMode::Balloon);
        if (m_displayPanel) m_displayPanel->refresh();
        say(on ? qtr("%1: Shaded", vp->title()) : qtr("%1: Balloon display mode", vp->title()));
    });
    box->addWidget(display);

    dn::BalloonSettings& s = dn::balloonSettings();

    // ---- the tube
    auto* tube = group(qtr("Tube"));
    auto* radius = new QDoubleSpinBox(panel);
    radius->setObjectName(QStringLiteral("balloonRadius"));
    radius->setDecimals(3);
    radius->setRange(0.001, 1e5);
    radius->setSingleStep(0.02);
    // With converted balloons selected and no command running: the lab takes them in and changes them (as its buttons do).
    auto onPicked = [this] { return !m_runner.active() && !dn::balloonsAmong(m_doc, m_doc.selected()).empty(); };
    connect(radius, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [type, lab, onPicked, radius, &s] {
        const QString value = QString::number(radius->value(), 'g', 12);
        if (onPicked()) {
            lab(QStringLiteral("Radius=%1").arg(value));
            return;
        }
        s.radius = radius->value();
        type(QStringLiteral("Radius"), value);
    });
    auto* curve = new QComboBox(panel);
    curve->setObjectName(QStringLiteral("balloonCurve"));
    curve->addItem(qtr("Smooth"), QStringLiteral("CatmullRom"));
    curve->addItem(qtr("Steady"), QStringLiteral("Centripetal"));
    curve->addItem(qtr("Taut"), QStringLiteral("Chordal"));
    curve->setToolTip(qtr("Smooth: Catmull-Rom; Steady: centripetal; Taut: chordal"));
    connect(curve, &QComboBox::activated, this, [type, lab, onPicked, curve, &s](int i) {
        if (onPicked()) {
            lab(QStringLiteral("Curve=%1").arg(curve->currentData().toString()));
            return;
        }
        s.kind = dn::BalloonCurve(i);
        type(QStringLiteral("Curve"), curve->currentData().toString());
    });
    auto* plane = new QComboBox(panel);
    plane->setObjectName(QStringLiteral("balloonPlane"));
    plane->addItem(qtr("CPlane"), QStringLiteral("CPlane"));
    plane->addItem(QStringLiteral("XY"), QStringLiteral("XY"));
    plane->addItem(QStringLiteral("XZ"), QStringLiteral("XZ"));
    plane->addItem(QStringLiteral("YZ"), QStringLiteral("YZ"));
    plane->setToolTip(qtr("The drawing plane: the CPlane, XY (ground), XZ (front) or YZ (side)"));
    connect(plane, &QComboBox::activated, this, [type, plane, &s](int i) {
        s.plane = i;
        type(QStringLiteral("Plane"), plane->currentData().toString());
    });
    auto* offset = new QDoubleSpinBox(panel);
    offset->setObjectName(QStringLiteral("balloonOffset"));
    offset->setDecimals(3);
    offset->setRange(-1e5, 1e5);
    offset->setSingleStep(0.05);
    offset->setToolTip(qtr("The drawing plane moved this far along its normal"));
    connect(offset, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [type, offset, &s] {
        s.offset = offset->value();
        type(QStringLiteral("Offset"), QString::number(s.offset));
    });
    auto* snap = new QCheckBox(qtr("Snap to balloons"), panel);
    snap->setObjectName(QStringLiteral("balloonSnap"));
    snap->setToolTip(qtr("Points clicked on a balloon go onto its surface (SnapOffset 0: half sunk in, so it looks joined)"));
    connect(snap, &QCheckBox::clicked, this, [type, &s](bool on) {
        s.snap = on;
        type(QStringLiteral("SnapToBalloons"), on ? QStringLiteral("Yes") : QStringLiteral("No"));
    });
    auto* snapOffset = new QDoubleSpinBox(panel);
    snapOffset->setObjectName(QStringLiteral("balloonSnapOffset"));
    snapOffset->setDecimals(3);
    snapOffset->setRange(-1e4, 1e4);
    snapOffset->setSingleStep(0.01);
    snapOffset->setToolTip(qtr("How far out from a balloon's surface a snapped point goes"));
    connect(snapOffset, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [type, snapOffset, &s] {
        s.snapOffset = snapOffset->value();
        type(QStringLiteral("SnapOffset"), QString::number(s.snapOffset));
    });
    auto* closed = new QCheckBox(qtr("Closed loop"), panel);
    closed->setObjectName(QStringLiteral("balloonClosed"));
    closed->setToolTip(qtr("A loop: petals, wing rings, coils"));
    connect(closed, &QCheckBox::clicked, this, [type, &s](bool on) {
        s.closed = on;
        type(QStringLiteral("Closed"), on ? QStringLiteral("Yes") : QStringLiteral("No"));
    });
    auto* output = new QComboBox(panel);
    output->setObjectName(QStringLiteral("balloonOutput"));
    output->addItem(qtr("SubD"), QStringLiteral("SubD"));
    output->addItem(qtr("NURBS"), QStringLiteral("NURBS"));
    connect(output, &QComboBox::activated, this, [type, output, &s](int i) {
        s.nurbs = i == 1;
        type(QStringLiteral("Output"), output->currentData().toString());
    });
    auto* rebuildCount = new QSpinBox(panel);
    rebuildCount->setObjectName(QStringLiteral("balloonRebuildCount"));
    rebuildCount->setRange(2, 128);
    connect(rebuildCount, qOverload<int>(&QSpinBox::valueChanged), this, [type, rebuildCount, &s] {
        s.rebuild = rebuildCount->value();
        type(QStringLiteral("PointCount"), QString::number(s.rebuild));
    });
    auto* rebuild = new QPushButton(qtr("Rebuild"), panel);
    rebuild->setObjectName(QStringLiteral("balloonRebuild"));
    rebuild->setToolTip(qtr("The selected tubes' centerlines remade with this many points (the shape kept)"));
    connect(rebuild, &QPushButton::clicked, this, [this, run, rebuildCount, &s] {
        s.rebuild = rebuildCount->value();
        if (m_runner.active() && m_runner.prompt().balloonLab) {
            m_runner.typed("Rebuild=" + std::to_string(s.rebuild));
            return;
        }
        run(QStringLiteral("BalloonTube"));
        if (m_runner.active()) m_runner.typed("Rebuild");
    });
    int r = 0;
    auto* radiusOf = new QLabel(panel);  // whose radius and curve: the selected balloons' or the next tube's
    radiusOf->setObjectName(QStringLiteral("balloonRadiusOf"));
    radiusOf->setWordWrap(true);
    radiusOf->setStyleSheet(QStringLiteral("color: #6B7078;"));
    tube->addWidget(radiusOf, r++, 0, 1, 3);
    radius->setToolTip(qtr("From the centerline to the surface: half the diameter. With balloons selected they change at once"));
    tube->addWidget(new QLabel(qtr("Radius"), panel), r, 0);
    tube->addWidget(radius, r++, 1, 1, 2);
    tube->addWidget(new QLabel(qtr("Curve"), panel), r, 0);
    tube->addWidget(curve, r++, 1, 1, 2);
    tube->addWidget(new QLabel(qtr("Plane"), panel), r, 0);
    tube->addWidget(plane, r, 1);
    tube->addWidget(offset, r++, 2);
    tube->addWidget(snap, r, 0, 1, 2);
    tube->addWidget(snapOffset, r++, 2);
    tube->addWidget(closed, r, 0, 1, 2);
    tube->addWidget(output, r++, 2);
    tube->addWidget(new QLabel(qtr("Rebuild points"), panel), r, 0);
    tube->addWidget(rebuildCount, r, 1);
    tube->addWidget(rebuild, r++, 2);

    // ---- colour
    auto* colour = group(qtr("Colour"));
    const auto& swatches = dn::balloonSwatches();
    std::vector<QToolButton*> swatchButtons;
    auto pick = [this, run](const ON_Color& c) {
        m_balloonPanelPinned = true;
        if (m_runner.active() && m_runner.prompt().balloonLab) {  // the lab: the next tube's, and the selected balloons'
            m_runner.typed("Color=" + dn::balloonColorText(c));
            if (m_balloonRefresh) m_balloonRefresh();
            return;
        }
        dn::balloonSettings().color = c;
        // The balloons selected (none running, or one waiting for objects) are coloured too: BalloonColor, so it undoes.
        const bool drawing = m_runner.active() && m_runner.runningName() == "BalloonTube";
        if (!drawing && !dn::balloonsAmong(m_doc, m_doc.selected()).empty())
            run(QStringLiteral("BalloonColor"), QStringLiteral("Color=%1").arg(colorText(c)));
        if (m_balloonRefresh) m_balloonRefresh();
    };
    for (size_t k = 0; k < swatches.size(); ++k) {
        const ON_Color c = swatches[k];
        auto* b = new QToolButton(panel);
        b->setObjectName(QStringLiteral("balloonSwatch%1").arg(k + 1));
        b->setCheckable(true);
        b->setAutoRaise(true);
        b->setIcon(swatchIcon(QColor(c.Red(), c.Green(), c.Blue())));
        b->setIconSize(QSize(22, 22));
        b->setToolTip(qtr("%1: the next tube's colour, and the selected balloons'", colorText(c)));
        connect(b, &QToolButton::clicked, this, [pick, c] { pick(c); });
        colour->addWidget(b, int(k) / 6, int(k) % 6);
        swatchButtons.push_back(b);
    }
    auto* byLayer = new QToolButton(panel);
    byLayer->setObjectName(QStringLiteral("balloonSwatchByLayer"));
    byLayer->setCheckable(true);
    byLayer->setAutoRaise(true);
    byLayer->setIcon(swatchIcon(Qt::white, true));
    byLayer->setIconSize(QSize(22, 22));
    byLayer->setToolTip(qtr("By layer: the layer's colour"));
    connect(byLayer, &QToolButton::clicked, this, [pick] { pick(ON_Color::UnsetColor); });
    colour->addWidget(byLayer, int(swatches.size()) / 6, int(swatches.size()) % 6);
    auto* more = new QToolButton(panel);
    more->setObjectName(QStringLiteral("balloonColorMore"));
    more->setText(QStringLiteral("…"));
    more->setToolTip(qtr("Another colour"));
    connect(more, &QToolButton::clicked, this, [this, pick] {
        const ON_Color now = dn::balloonSettings().color;
        const QColor start = now == ON_Color::UnsetColor ? QColor(33, 143, 134) : QColor(now.Red(), now.Green(), now.Blue());
        const QColor c = QColorDialog::getColor(start, this, qtr("Balloon colour"));
        if (c.isValid()) pick(ON_Color(c.red(), c.green(), c.blue()));
    });
    colour->addWidget(more, int(swatches.size() + 1) / 6, int(swatches.size() + 1) % 6);
    auto* colourNow = new QLabel(panel);
    colourNow->setObjectName(QStringLiteral("balloonColorNow"));
    colour->addWidget(colourNow, int(swatches.size() + 2) / 6 + 1, 0, 1, 6);

    // ---- copies: Tween, Array, Mirror
    auto* copies = group(qtr("Copies"));
    auto spin = [panel](const char* name, int lo, int hi) {
        auto* b = new QSpinBox(panel);
        b->setObjectName(QString::fromLatin1(name));
        b->setRange(lo, hi);
        return b;
    };
    auto axisBox = [panel](const char* name) {
        auto* b = new QComboBox(panel);
        b->setObjectName(QString::fromLatin1(name));
        for (const char* a : {"X", "Y", "Z"}) b->addItem(QString::fromLatin1(a));
        return b;
    };
    auto* tweenCount = spin("balloonTweenCount", 1, 32);
    connect(tweenCount, qOverload<int>(&QSpinBox::valueChanged), this, [tweenCount, &s] { s.tweenCount = tweenCount->value(); });
    auto* tween = new QPushButton(QIcon(QStringLiteral(":/assets/icons/subd.balloon_tween.svg")), qtr("Tween"), panel);
    tween->setObjectName(QStringLiteral("balloonTween"));
    tween->setToolTip(qtr("Select two tubes (or two spheres): this many in-between balloons"));
    connect(tween, &QPushButton::clicked, this, [this, run, tweenCount, &s] {
        s.tweenCount = tweenCount->value();
        if (m_runner.active() && m_runner.prompt().balloonLab) return void(m_runner.typed("Tween"));
        run(QStringLiteral("BalloonTween"));
    });
    auto* arrayCount = spin("balloonArrayCount", 2, 64);
    auto* arrayAxis = axisBox("balloonArrayAxis");
    auto* arraySpacing = new QDoubleSpinBox(panel);
    arraySpacing->setObjectName(QStringLiteral("balloonArraySpacing"));
    arraySpacing->setDecimals(3);
    arraySpacing->setRange(-1e5, 1e5);
    arraySpacing->setSingleStep(0.05);
    auto* linear = new QPushButton(QIcon(QStringLiteral(":/assets/icons/subd.balloon_array.svg")), qtr("Array"), panel);
    linear->setObjectName(QStringLiteral("balloonArrayLinear"));
    linear->setToolTip(qtr("Copies of the selected balloons in a row: wings, stripes, rows of tubes"));
    connect(linear, &QPushButton::clicked, this, [this, run, arrayCount, arrayAxis, arraySpacing, &s] {
        s.arrayCount = arrayCount->value();
        s.arrayAxis = arrayAxis->currentIndex();
        s.arraySpacing = arraySpacing->value();
        if (m_runner.active() && m_runner.prompt().balloonLab) return void(m_runner.typed("ArrayLinear"));
        run(QStringLiteral("BalloonArray"), QStringLiteral("Mode=Linear"));
    });
    auto* polarCount = spin("balloonPolarCount", 2, 64);
    auto* polarAxis = axisBox("balloonPolarAxis");
    connect(arrayCount, qOverload<int>(&QSpinBox::valueChanged), this, [&s](int v) { s.arrayCount = v; });
    connect(arrayAxis, &QComboBox::activated, this, [&s](int i) { s.arrayAxis = i; });
    connect(arraySpacing, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [&s](double v) { s.arraySpacing = v; });
    connect(polarCount, qOverload<int>(&QSpinBox::valueChanged), this, [&s](int v) { s.polarCount = v; });
    connect(polarAxis, &QComboBox::activated, this, [&s](int i) { s.polarAxis = i; });
    auto* polar = new QPushButton(QIcon(QStringLiteral(":/assets/icons/subd.balloon_array.svg")), qtr("Polar"), panel);
    polar->setObjectName(QStringLiteral("balloonArrayPolar"));
    polar->setToolTip(qtr("Copies of the selected balloons round the centre: petals, dials, bubbles round an eye"));
    QDoubleSpinBox* centre[3];
    for (int a = 0; a < 3; ++a) {
        centre[a] = new QDoubleSpinBox(panel);
        centre[a]->setObjectName(QStringLiteral("balloonCenter%1").arg(QChar(u'X' + a)));
        centre[a]->setDecimals(3);
        centre[a]->setRange(-1e6, 1e6);
        centre[a]->setSingleStep(0.05);
        centre[a]->setDecimals(2);
        centre[a]->setButtonSymbols(QAbstractSpinBox::NoButtons);
        centre[a]->setToolTip(qtr("The centre's %1 (polar array, mirror and symmetry)", QString(QChar(u'X' + a))));
        connect(centre[a], qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, centre, labOn, &s] {
            s.center = ON_3dPoint(centre[0]->value(), centre[1]->value(), centre[2]->value());
            if (!s.symmetry || !labOn()) return;
            m_runner.typed("Symmetry=" + dn::balloonSymmetryName(s.symmetry));  // its planes are there now
            replayHover();
        });
    }
    auto readCentre = [centre, &s] { s.center = ON_3dPoint(centre[0]->value(), centre[1]->value(), centre[2]->value()); };
    connect(polar, &QPushButton::clicked, this, [this, run, polarCount, polarAxis, readCentre, &s] {
        s.polarCount = polarCount->value();
        s.polarAxis = polarAxis->currentIndex();
        readCentre();
        if (m_runner.active() && m_runner.prompt().balloonLab) return void(m_runner.typed("ArrayPolar"));
        run(QStringLiteral("BalloonArray"), QStringLiteral("Mode=Polar"));
    });
    std::vector<QPushButton*> mirrors;
    for (int a = 0; a < 3; ++a) {
        auto* m = new QPushButton(QString(QChar(u'X' + a)), panel);
        m->setObjectName(QStringLiteral("balloonMirror%1").arg(QChar(u'X' + a)));
        m->setToolTip(qtr("Mirrored copies of the selected balloons, across the plane through the centre square to %1", QString(QChar(u'X' + a))));
        connect(m, &QPushButton::clicked, this, [this, run, readCentre, a, &s] {
            s.mirrorAxis = a;
            readCentre();
            if (m_runner.active() && m_runner.prompt().balloonLab)
                return void(m_runner.typed(std::string("Mirror=") + char('X' + a)));
            run(QStringLiteral("BalloonMirror"));
        });
        mirrors.push_back(m);
    }
    auto* mirrorLine = new QPushButton(qtr("Across a line"), panel);
    mirrorLine->setObjectName(QStringLiteral("balloonMirrorLine"));
    mirrorLine->setToolTip(qtr("Mirrored copies of the selected balloons across a line: click its start and its end in a view"));
    connect(mirrorLine, &QPushButton::clicked, this, [this, run] {
        if (!balloonLabAction(QStringLiteral("Mirror"))) return run(QStringLiteral("Mirror"));
        m_prompt->setFocus();
    });
    r = 0;
    copies->addWidget(new QLabel(qtr("In-betweens"), panel), r, 0);
    copies->addWidget(tweenCount, r, 1);
    copies->addWidget(tween, r++, 2);
    copies->addWidget(new QLabel(qtr("Count, axis"), panel), r, 0);
    copies->addWidget(arrayCount, r, 1);
    copies->addWidget(arrayAxis, r++, 2);
    copies->addWidget(new QLabel(qtr("Spacing"), panel), r, 0);
    copies->addWidget(arraySpacing, r, 1);
    copies->addWidget(linear, r++, 2);
    copies->addWidget(new QLabel(qtr("Centre"), panel), r, 0);
    auto* centreRow = new QHBoxLayout;
    for (auto* c : centre) centreRow->addWidget(c);
    copies->addLayout(centreRow, r++, 1, 1, 2);
    copies->addWidget(new QLabel(qtr("Count, axis"), panel), r, 0);
    copies->addWidget(polarCount, r, 1);
    copies->addWidget(polarAxis, r++, 2);
    copies->addWidget(polar, r++, 2);
    auto* mirrorRow = new QHBoxLayout;
    for (auto* m : mirrors) mirrorRow->addWidget(m);
    auto* mirrorLabel = new QLabel(panel);
    mirrorLabel->setPixmap(QIcon(QStringLiteral(":/assets/icons/subd.balloon_mirror.svg")).pixmap(18, 18));
    auto* mirrorBox = new QHBoxLayout;
    mirrorBox->addWidget(mirrorLabel);
    mirrorBox->addWidget(new QLabel(qtr("Mirror"), panel));
    copies->addLayout(mirrorBox, r, 0);
    copies->addLayout(mirrorRow, r++, 1, 1, 2);
    copies->addWidget(mirrorLine, r++, 1, 1, 2);

    // ---- Inflate
    auto* inflate = group(qtr("Inflate"));
    dn::InflateOptions& io = dn::rememberedInflateOptions();
    auto dspin = [panel](const char* name, double lo, double hi, double step, const QString& tip) {
        auto* b = new QDoubleSpinBox(panel);
        b->setObjectName(QString::fromLatin1(name));
        b->setDecimals(3);
        b->setRange(lo, hi);
        b->setSingleStep(step);
        b->setToolTip(tip);
        return b;
    };
    auto* pressure = dspin("balloonPressure", 0.01, 100, 0.1, qtr("How hard it is blown up"));
    auto* stretch = dspin("balloonStretch", 0.001, 10, 0.05, qtr("How much the cloth gives (about the stretch at Pressure 1)"));
    auto* steps = spin("balloonSteps", 0, 100000);
    steps->setSpecialValueText(qtr("Live"));
    steps->setSingleStep(50);
    steps->setToolTip(qtr("Steps to run (Live: until it settles)"));
    auto* thickness = dspin("balloonThickness", 0, 1e4, 0.05, qtr("0: one closed surface; more: a skin this thick"));
    connect(pressure, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [type, pressure, &io] {
        io.pressure = pressure->value();
        type(QStringLiteral("Pressure"), QString::number(io.pressure));
    });
    connect(stretch, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [type, stretch, &io] {
        io.stretch = stretch->value();
        type(QStringLiteral("Stretch"), QString::number(io.stretch));
    });
    connect(steps, qOverload<int>(&QSpinBox::valueChanged), this, [type, steps, &io] {
        io.iterations = steps->value();
        type(QStringLiteral("Iterations"), io.iterations > 0 ? QString::number(io.iterations) : QStringLiteral("Live"));
    });
    connect(thickness, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [type, thickness, &io] {
        io.thickness = thickness->value();
        type(QStringLiteral("Thickness"), QString::number(io.thickness));
    });
    auto* inflateGo = new QPushButton(QIcon(QStringLiteral(":/assets/icons/subd.inflate.svg")), qtr("Inflate"), panel);
    inflateGo->setObjectName(QStringLiteral("balloonInflate"));
    inflateGo->setToolTip(qtr("Inflate the selected closed planar curve or face (or pick one)"));
    connect(inflateGo, &QPushButton::clicked, this, [run] { run(QStringLiteral("Inflate")); });
    r = 0;
    inflate->addWidget(new QLabel(qtr("Pressure"), panel), r, 0);
    inflate->addWidget(pressure, r++, 1);
    inflate->addWidget(new QLabel(qtr("Stretch"), panel), r, 0);
    inflate->addWidget(stretch, r++, 1);
    inflate->addWidget(new QLabel(qtr("Steps"), panel), r, 0);
    inflate->addWidget(steps, r++, 1);
    inflate->addWidget(new QLabel(qtr("Thickness"), panel), r, 0);
    inflate->addWidget(thickness, r++, 1);
    inflate->addWidget(inflateGo, r++, 0, 1, 2);

    auto* hint = new QLabel(qtr("Select balloons in the view (a tube or its centerline), then use a button. To edit converted balloons again, select them and press Edit, or click them in the lab; Convert then changes the same objects."), panel);
    hint->setWordWrap(true);
    hint->setStyleSheet(QStringLiteral("color: #6B7078;"));
    box->addWidget(hint);
    box->addStretch(1);

    m_balloonRefresh = [=, this] {
        const dn::BalloonSettings& st = dn::balloonSettings();
        const dn::InflateOptions& in = dn::rememberedInflateOptions();
        const std::string running = m_runner.active() ? m_runner.runningName() : std::string();
        const bool inLab = m_runner.active() && m_runner.prompt().balloonLab;
        std::string mode;
        if (inLab)
            for (const auto& o : m_runner.prompt().options)
                if (o.name == "Mode") mode = o.value;
        for (auto& [b, word] : toolButtons) b->setChecked(inLab && mode == word.toStdString());
        for (int a = 0; a < 3; ++a) symButtons[size_t(a)]->setChecked(st.symmetry & (1 << a));
        startLab->setVisible(!inLab);
        // Balloons kept from the lab (not converted): the button goes on with them.
        const std::string& kept = m_doc.balloonLab();
        int keptCount = 0;
        for (size_t at = kept.find("\"type\""); at != std::string::npos; at = kept.find("\"type\"", at + 1)) ++keptCount;
        const size_t picked = inLab ? 0 : dn::balloonsAmong(m_doc, m_doc.selected()).size();
        symAt->setEnabled(inLab ? st.labSelected > 0 : picked > 0);
        startLab->setText(picked == 1  ? qtr("Edit the selected balloon in the lab")
                          : picked     ? qtr("Edit the %1 selected balloons in the lab", QString::number(qulonglong(picked)))
                          : keptCount  ? qtr("Go on in the balloon lab (%1 balloons kept)", QString::number(keptCount))
                                       : qtr("Start balloon lab"));
        finish->setEnabled(inLab || !running.empty());
        cancel->setEnabled(inLab || !running.empty());
        // Mirror asks (its prompts have no Mode): what to do now. Another question of the lab's leaves the line as it is.
        if (inLab && mode.empty() && m_runner.prompt().text.find("mirror") != std::string::npos)
            labState->setText(qtr("Mirror: click the start and the end of the mirror line in a view. ⌘Z goes back a point, Esc ends it."));
        else if (!inLab || !mode.empty())
            labState->setText(inLab ? qtr("In the balloon lab (%1). Keys over a view: D E M V, B J R H, X symmetry, Delete, ⌘Z ⌘Y; Enter: Convert.",
                                          QString::fromStdString(mode))
                                    : qtr("The buttons below start the lab. Copies and colours act on selected Sophicfire balloons when it is not running."));
        {
            const QSignalBlocker b1(radius), b2(curve), b3(plane), b4(offset), b5(snap), b6(snapOffset), b7(closed), b8(output),
                b9(rebuildCount), b10(tweenCount), b11(arrayCount), b12(arrayAxis), b13(arraySpacing), b14(polarCount), b15(polarAxis),
                b16(pressure), b17(stretch), b18(steps), b19(thickness);
            auto setD = [](QDoubleSpinBox* w, double v) {
                const auto* line = w->findChild<QLineEdit*>();
                if (!w->hasFocus() || !line || !line->isModified()) w->setValue(v);  // not while a value is being typed
            };
            auto setI = [](QSpinBox* w, int v) {
                if (!w->hasFocus()) w->setValue(v);
            };
            // One converted balloon selected: its own radius and curve, to be changed from there.
            double shownRadius = st.radius;
            int shownCurve = int(st.kind);
            if (picked == 1 && !m_runner.active())
                if (const auto i = dn::balloonCurrentInfo(m_doc, dn::balloonsAmong(m_doc, m_doc.selected()).front())) {
                    shownRadius = i->radius;
                    if (!i->sphere) shownCurve = int(i->kind);
                }
            const size_t n = inLab ? size_t(st.labSelected) : m_runner.active() ? 0 : picked;
            radiusOf->setText(n == 1 ? qtr("The selected balloon:")
                              : n    ? qtr("The %1 selected balloons:", QString::number(qulonglong(n)))
                                     : qtr("The next tube:"));
            setD(radius, shownRadius);
            curve->setCurrentIndex(shownCurve);
            plane->setCurrentIndex(st.plane);
            setD(offset, st.offset);
            snap->setChecked(st.snap);
            setD(snapOffset, st.snapOffset);
            closed->setChecked(st.closed);
            output->setCurrentIndex(st.nurbs ? 1 : 0);
            setI(rebuildCount, st.rebuild);
            setI(tweenCount, st.tweenCount);
            setI(arrayCount, st.arrayCount);
            arrayAxis->setCurrentIndex(st.arrayAxis);
            setD(arraySpacing, st.arraySpacing);
            setI(polarCount, st.polarCount);
            polarAxis->setCurrentIndex(st.polarAxis);
            const double xyz[3] = {st.center.x, st.center.y, st.center.z};
            for (int a = 0; a < 3; ++a) {
                const QSignalBlocker bc(centre[a]);
                setD(centre[a], xyz[a]);
            }
            setD(pressure, in.pressure);
            setD(stretch, in.stretch);
            setI(steps, in.iterations);
            setD(thickness, in.thickness);
        }
        const auto& sw = dn::balloonSwatches();
        for (size_t k = 0; k < swatchButtons.size(); ++k) swatchButtons[k]->setChecked(sw[k] == st.color);
        byLayer->setChecked(st.color == ON_Color::UnsetColor);
        colourNow->setText(qtr("Next tube: %1", st.color == ON_Color::UnsetColor ? qtr("by layer") : colorText(st.color)));
    };
    // Fields and buttons share the dock's width rather than set a width of their own.
    for (QWidget* w : panel->findChildren<QWidget*>())
        if (auto* sb = qobject_cast<QAbstractSpinBox*>(w)) sb->setKeyboardTracking(false);  // a value on Enter, arrows at once
    for (QWidget* w : panel->findChildren<QWidget*>())
        if (qobject_cast<QAbstractSpinBox*>(w) || qobject_cast<QComboBox*>(w) || qobject_cast<QPushButton*>(w)) {
            w->setMinimumWidth(36);
            w->setSizePolicy(QSizePolicy::Ignored, w->sizePolicy().verticalPolicy());
        }
    m_balloonPanel = scroll;
    m_panels->addWidget(scroll);
}

// ---------------------------------------------------------------- BalloonLab's mouse and keys

void MainWindow::balloonLabRay(ViewportWidget* vp, const QPointF& screen)
{
    m_runner.setCPlane(vp->cplane());
    const ON_Line ray = vp->viewRay(screen);
    m_runner.setCursorRay(ray, [vp, ray](const ON_3dPoint& p) {
        ON_3dVector u;
        if (!u.PerpendicularTo(ray.Direction()) || !u.Unitize()) return 0.0;
        const double eps = std::max(1e-6, 1e-3 * std::max(1.0, (p - ray.from).Length()));
        const QPointF a = vp->worldToScreen(p), b = vp->worldToScreen(p + eps * u);
        const double px = std::hypot(b.x() - a.x(), b.y() - a.y());
        return std::isfinite(px) && px > 1e-12 ? eps / px : 0.0;
    });
}

// The selection changed with no command running: the start button says whether it edits the selected balloons.
void MainWindow::balloonPanelDocChanged()
{
    if (m_balloonRefresh && m_balloonPanel && m_panels->currentWidget() == m_balloonPanel && !m_runner.active()) m_balloonRefresh();
}

bool MainWindow::balloonLabAction(const QString& name)
{
    // Undo right after the lab was left takes back its last change, in the lab again: the model's step before it is older.
    if (!m_runner.active() && name == u"Undo" && dn::balloonLabUndoNext(m_doc)) {
        m_doc.clearSelection();  // balloons selected would be taken in as well
        m_runner.start("BalloonLab");
        if (m_runner.active() && m_runner.prompt().balloonLab) m_runner.typed("Undo");
        replayHover();
        return true;
    }
    if (!m_runner.active() || !m_runner.prompt().balloonLab) return false;
    // Redo past the lab's own last change: Convert, when it was Convert that was undone.
    if (name == u"Redo" && !dn::balloonSettings().labCanRedo && m_doc.redoConvertsBalloonLab()) {
        m_runner.end();
        return false;
    }
    // The lab's words for commands started meanwhile: Mirror and the Balloon tab's own act on its selected balloons (they
    // ended the lab, and its balloons were no longer to be seen; the user, 2026-12-29).
    static const QHash<QString, const char*> words = {{QStringLiteral("Undo"), "Undo"},
                                                      {QStringLiteral("Redo"), "Redo"},
                                                      {QStringLiteral("Delete"), "Delete"},
                                                      {QStringLiteral("SelAll"), "SelectAll"},
                                                      {QStringLiteral("SelNone"), "SelectNone"},
                                                      {QStringLiteral("Mirror"), "Mirror"},
                                                      {QStringLiteral("BalloonMirror"), "Mirror"},
                                                      {QStringLiteral("BalloonTube"), "Draw"},
                                                      {QStringLiteral("BalloonBreak"), "Break"},
                                                      {QStringLiteral("BalloonJoin"), "Join"},
                                                      {QStringLiteral("BalloonTween"), "Tween"},
                                                      {QStringLiteral("BalloonArray"), "ArrayLinear"},
                                                      {QStringLiteral("BalloonLab"), ""}};
    const auto it = words.find(name);
    if (it == words.end()) return false;
    if (*it.value()) m_runner.typed(it.value());
    replayHover();
    return true;
}

// Undo of Convert put the balloons back into the lab: it is opened again, or they would not be seen.
void MainWindow::balloonLabReturned()
{
    if (!m_doc.takeBalloonLabReturned()) return;
    if (headless() || aiOrigin()) return say(qtr("The balloons are back in the balloon lab: BalloonLab goes on with them."));
    QTimer::singleShot(0, this, [this] {
        if (m_runner.active() || m_doc.balloonLab().empty()) return;
        m_doc.clearSelection();
        m_runner.start("BalloonLab");
        replayHover();
    });
}

// A number field of a panel holds the keys after its arrows or Enter were used: Undo and Redo are the model's (or the
// lab's) then, not the field's text (it took them, and nothing was undone; the user, 2026-12-29, in the Balloon panel).
// Text being typed keeps them.
bool MainWindow::panelFieldUndoKey(QObject* watched, QEvent* event)
{
    if (event->type() != QEvent::ShortcutOverride) return false;
    auto* w = qobject_cast<QWidget*>(watched);
    if (!w || w->window() != this) return false;  // other windows have an undo of their own
    auto* box = qobject_cast<QAbstractSpinBox*>(w);
    if (!box) box = qobject_cast<QAbstractSpinBox*>(w->parentWidget());
    auto* ke = static_cast<QKeyEvent*>(event);
    const bool redoY = ke->key() == Qt::Key_Y && ke->modifiers() == Qt::ControlModifier;
    if (!box || !(ke->matches(QKeySequence::Undo) || ke->matches(QKeySequence::Redo) || redoY)) return false;
    auto* line = box->findChild<QLineEdit*>();
    if (line && line->isModified()) {  // typed: done with once Enter made it the value
        bool same = false;
        if (auto* d = qobject_cast<QDoubleSpinBox*>(box)) same = std::abs(d->valueFromText(line->text()) - d->value()) < 1e-9;
        else if (auto* i = qobject_cast<QSpinBox*>(box)) same = i->locale().toInt(i->cleanText()) == i->value();
        if (!same) return false;
        line->setModified(false);
    }
    event->ignore();  // the window's shortcut takes it
    return true;
}

bool MainWindow::balloonLabEvent(QObject* watched, QEvent* event)
{
    if (!m_runner.active() || !m_runner.prompt().balloonLab) {
        m_labDragging = false;
        return false;
    }
    const QEvent::Type type = event->type();
    auto* vp = qobject_cast<ViewportWidget*>(watched);
    if (vp && (type == QEvent::MouseButtonPress || type == QEvent::MouseButtonDblClick) &&
        vp->onTitle(static_cast<QMouseEvent*>(event)->position()))
        return false;  // the view's title: its menu, a double click maximizes (ViewportWidget::onTitle)
    if (type == QEvent::KeyPress) {
        if (watched != m_prompt && !vp) return false;
        if (!m_prompt->text().isEmpty()) return false;
        // The lab's single keys while the mouse is over a viewport (the command line takes them otherwise).
        bool over = false;
        for (auto* v : m_viewports)
            if (v->isVisible() && v->rect().contains(v->mapFromGlobal(QCursor::pos()))) over = true;
        if (!over) return false;
        auto* e = static_cast<QKeyEvent*>(event);
        const Qt::KeyboardModifiers mods = e->modifiers() & ~Qt::KeypadModifier;
        const char* w = nullptr;
        if (mods == Qt::NoModifier) {
            switch (e->key()) {
            case Qt::Key_D: w = "Draw"; break;
            case Qt::Key_E: w = "Edit"; break;
            case Qt::Key_M: w = "Move"; break;
            case Qt::Key_V: w = "Select"; break;
            case Qt::Key_B: w = "Break"; break;
            case Qt::Key_J: w = "Join"; break;
            case Qt::Key_R: w = "Rebuild"; break;
            case Qt::Key_H: w = "Hide"; break;
            case Qt::Key_X: if (m_runner.prompt().wantsRay) w = dn::balloonSettings().symmetry ? "Symmetry=Off" : "Symmetry=On"; break;  // else Mirror's X
            default: break;
            }
        } else if (mods == Qt::ShiftModifier && e->key() == Qt::Key_H) {
            w = "ShowAll";
        }
        if (!w) return false;
        if (e->isAutoRepeat()) return true;  // held down: once, as in the tool
        m_runner.typed(w);
        replayHover();
        return true;
    }
    if (!vp) return false;
    if (!m_runner.prompt().wantsRay) {  // Mirror's line: points picked as in any command
        m_labDragging = false;
        return false;
    }
    if (type != QEvent::MouseButtonPress && type != QEvent::MouseButtonDblClick && type != QEvent::MouseMove &&
        type != QEvent::MouseButtonRelease)
        return false;
    auto* e = static_cast<QMouseEvent*>(event);
    const bool shift = e->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier | Qt::MetaModifier);
    auto send = [&](int part, bool click) {
        balloonLabRay(vp, e->position());
        dn::Input in;
        in.kind = dn::Input::Kind::Drag;
        in.part = part;
        in.point = vp->screenToCPlane(e->position());
        in.text = std::string(shift ? "shift " : "") + (click ? "click" : "");
        m_runner.input(in);
    };
    if ((type == QEvent::MouseButtonPress || type == QEvent::MouseButtonDblClick) && e->button() == Qt::LeftButton &&
        !(e->modifiers() & Qt::AltModifier)) {
        m_labDragging = true;
        m_labPress = e->position();
        send(0, false);
        return true;
    }
    if (type == QEvent::MouseMove && m_labDragging && (e->buttons() & Qt::LeftButton)) {
        send(1, false);
        return false;  // the viewport still follows the cursor (the preview)
    }
    if (type == QEvent::MouseButtonRelease && e->button() == Qt::LeftButton && m_labDragging) {
        m_labDragging = false;
        const QPointF d = e->position() - m_labPress;
        send(2, std::abs(d.x()) + std::abs(d.y()) < 6);
        return true;
    }
    return false;
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The window's side of SubD parts (docs/commands/subd_select.md): Cmd+Shift click and box pick a SubD's vertices,
// edges and faces (the kinds the selection filter leaves on), the one under the cursor is highlighted light blue,
// a double click on an edge picks its loop, and a command asking for parts gets them by click.
#include "WrapToolRow.h"
#include "MainWindow.h"

#include "CommandButton.h"
#include "Language.h"
#include "MarkupPanel.h"
#include "PickModeSwitch.h"
#include "PlaceholderIcon.h"
#include "SubDPanel.h"
#include "ViewportWidget.h"
#include "core/ControlPoints.h"
#include "core/Framing.h"
#include "core/PickMode.h"
#include "core/SubD.h"
#include "core/SubDModes.h"
#include "core/SubDPicking.h"
#include "core/SubDView.h"

#include <QAbstractItemView>
#include <QAbstractSpinBox>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCompleter>
#include <QDialog>
#include <QGuiApplication>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QPlainTextEdit>
#include <QSettings>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTableWidget>
#include <QTextEdit>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

namespace {

dn::Projector subdProjector(const ViewportWidget* vp)
{
    return [vp](const ON_3dPoint& p) {
        if (!vp->inFrontOfCamera(p) || vp->clippedAway(p)) return ON_2dPoint(ON_DBL_QNAN, ON_DBL_QNAN);
        const QPointF s = vp->worldToScreen(p);
        return ON_2dPoint(s.x(), s.y());
    };
}

bool cmdShift(Qt::KeyboardModifiers mods)
{
    if (mods & Qt::MetaModifier) mods |= Qt::ControlModifier;  // Control works like Cmd
    return (mods & Qt::ShiftModifier) && (mods & Qt::ControlModifier);
}

// No Shift, Cmd or Control held: a click that replaces what is picked.
bool plainClick(Qt::KeyboardModifiers mods) { return !(mods & (Qt::ShiftModifier | Qt::ControlModifier | Qt::MetaModifier)); }

}  // namespace

unsigned MainWindow::subdPartKinds(Qt::KeyboardModifiers mods) const
{
    unsigned allowed = 0;
    if (m_selFilter & dn::SelectSubDVertices) allowed |= dn::SubDPickVertices;
    if (m_selFilter & dn::SelectSubDEdges) allowed |= dn::SubDPickEdges;
    if (m_selFilter & dn::SelectSubDFaces) allowed |= dn::SubDPickFaces;
    if (m_runner.active() && m_runner.prompt().subdParts) return m_runner.prompt().subdParts & allowed;
    // Part mode (SelectionFilterVertices / Edges / Faces, the user 2026-11-14): no kind of object left in the filter, so a
    // plain click or box takes parts, as in a polygon modeler's vertex / edge / face modes.
    const bool partMode = allowed && (m_selFilter & dn::kObjectKinds) == 0;
    if ((cmdShift(mods) || partMode) && (!m_runner.active() || m_runner.prompt().selectObjects)) return allowed;
    return 0;
}

dn::SubDPartPick MainWindow::subdPartUnder(ViewportWidget* vp, const QPointF& screen, unsigned kinds) const
{
    // The nearest face to the viewer in every view (a wireframe Top view takes the top face, not the bottom one); what
    // lies behind faces is passed over only where faces hide it.
    const std::function<double(const ON_3dPoint&)> distance = [vp](const ON_3dPoint& q) { return vp->distanceFromViewer(q); };
    const dn::SubDPartPick pick =
        dn::pickSubDPart(m_doc, subdProjector(vp), distance, ON_2dPoint(screen.x(), screen.y()), kinds, 7.0, 18.0, vp->facesHide());
    // Card 77R: a solid or a mesh in front takes the click, not the SubD behind it (no command running; a command that
    // asks for SubD parts looks at those alone). In a wireframe view only faces hide each other.
    if (pick && !m_runner.active() && (vp->facesHide() || pick.part.kind == dn::SubDPartFace) && partHidden(vp, screen, pick.part.id, pick.at))
        return {};
    return pick;
}

dn::SubDKeyAction MainWindow::subdKeyActionNow(char key, bool shift) const
{
    const dn::SubDKeyAction a = dn::subdKeyAction(key, shift, dn::subdModeOf(m_selFilter));
    // Card 77R: the letters work on the SubD picked. With nothing picked, or only solids, they are typed as in Object mode
    // (E would start ExtrudeSubD, which has nothing to take, and "Extrude..." could not be typed).
    if (key >= 'A' && key <= 'Z' && a.kind != dn::SubDKeyAction::Kind::None && !dn::subdLettersApply(m_doc)) return {};
    return a;
}

bool MainWindow::subdPartClick(ViewportWidget* vp, const QPointF& screen, Qt::KeyboardModifiers mods)
{
    // The part each of the last two clicks took (a double click makes a loop only when both took the same edge).
    m_subdClicks[0] = m_subdClicks[1];
    m_subdClicks[1] = {};
    const unsigned kinds = subdPartKinds(mods);
    if (!kinds) return false;
    const dn::SubDPartPick pick = subdPartUnder(vp, screen, kinds);
    if (pick) m_subdClicks[1] = pick.part;
    if (m_runner.active() && m_runner.prompt().subdParts && !m_runner.prompt().selectObjects) {
        // The command takes the part itself (InsertEdge, SelEdgeLoop ...).
        if (!pick) return !m_runner.prompt().pickFaces;  // Inset takes a polysurface's faces as well (card 77P)
        m_runner.setCPlane(vp->cplane());
        const dn::SubDPart& p = pick.part;
        if (p.kind == dn::SubDPartEdge) m_runner.input(dn::Input::pickedEdge(p.id, int(p.comp), pick.at));
        else if (p.kind == dn::SubDPartFace) m_runner.input(dn::Input::pickedFace(p.id, int(p.comp), pick.at));
        else {
            dn::Input in = dn::Input::picked(pick.at);
            in.object = p.id;
            in.part = int(p.comp);
            m_runner.input(in);
        }
        return true;
    }
    if (!pick) return false;  // nothing of a SubD there: a click as usual
    // Picked on its own: the objects' selection gives way; Cmd+Shift on a picked part takes it out again (not while a
    // command collects them).
    m_doc.clearSelection();
    const bool collecting = m_runner.active() && m_runner.prompt().selectObjects;
    if (!collecting && plainClick(mods)) {
        // A plain click in a part mode takes that one part (the user, 2026-11-14: "一下选一条边"); Shift adds.
        m_doc.clearPointSelection();
        m_doc.selectSubDPart(pick.part, true);
        return true;
    }
    m_doc.selectSubDPart(pick.part, collecting || !m_doc.isSubDPartSelected(pick.part));
    return true;
}

bool MainWindow::subdPartBox(ViewportWidget* vp, const QRectF& r, bool crossing, Qt::KeyboardModifiers mods)
{
    const unsigned kinds = subdPartKinds(mods);
    if (!kinds) return false;
    if (m_runner.active() && m_runner.prompt().subdParts && !m_runner.prompt().selectObjects) return !m_runner.prompt().pickFaces;
    const auto parts = dn::subdPartsInRect(m_doc, subdProjector(vp), ON_2dPoint(r.left(), r.top()), ON_2dPoint(r.right(), r.bottom()),
                                           crossing, kinds);
    if (parts.empty()) return !cmdShift(mods) ? false : true;
    m_doc.clearSelection();
    if (plainClick(mods) && !(m_runner.active() && m_runner.prompt().selectObjects)) m_doc.clearPointSelection();  // Shift adds
    for (const dn::SubDPart& p : parts) m_doc.selectSubDPart(p, true);
    say(parts.size() == 1 ? qtr("%1 SubD part picked.", parts.size()) : qtr("%1 SubD parts picked.", parts.size()));
    return true;
}

void MainWindow::addSubDPartHover(ViewportWidget* vp, const QPointF& screen, dn::Preview& preview) const
{
    const unsigned kinds = subdPartKinds(QGuiApplication::keyboardModifiers());
    if (!kinds) return;
    const dn::SubDPartPick pick = subdPartUnder(vp, screen, kinds);
    if (!pick) return;
    dn::PreviewMarks m = dn::subdHoverMarks(m_doc, pick.part);
    if (!m.curves.empty() || !m.dots.empty()) preview.marks.push_back(std::move(m));
}

bool MainWindow::subdPartDoubleClick(ViewportWidget* vp, const QPointF& screen)
{
    // A double click on a SubD edge: its whole loop (no command running), only where edges are picked now (edge mode,
    // or Cmd+Shift) and only when both clicks took that same edge. Two quick clicks on two edges are two clicks: the
    // second has already picked its edge (the user, 2026-11-14: "一下选一条边").
    if (m_runner.active()) return false;
    const unsigned kinds = subdPartKinds(QGuiApplication::keyboardModifiers());
    if (!(kinds & dn::SubDPickEdges)) return false;
    const dn::SubDPartPick pick = subdPartUnder(vp, screen, kinds);
    const bool same = pick && pick.part.kind == dn::SubDPartEdge && m_subdClicks[0] == pick.part && m_subdClicks[1] == pick.part;
    if (!same) return pick ? true : false;  // a part was there: the click did its work
    const dn::Object* o = m_doc.find(pick.part.id);
    const auto* s = o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
    if (!s) return false;
    const auto loop = dn::subdEdgeLoop(*s, pick.part.comp);
    m_doc.clearSelection();
    if (!cmdShift(QGuiApplication::keyboardModifiers()) && !(QGuiApplication::keyboardModifiers() & Qt::ShiftModifier))
        m_doc.clearPointSelection();
    for (unsigned e : loop) m_doc.selectSubDPart({pick.part.id, dn::SubDPartEdge, e}, true);
    say(loop.size() == 1 ? qtr("Edge loop: %1 edge picked.", loop.size()) : qtr("Edge loop: %1 edges picked.", loop.size()));
    return true;
}

// ---------------------------------------------------------------- SubD modelling: keys, modes, panel
// (docs/commands/subd_keys_modes.md, docs/commands/subd_panel_display.md)

bool MainWindow::subdKeyPressed(QObject* watched, QKeyEvent* e)
{
    if (e->type() != QEvent::KeyPress) return false;
    const Qt::KeyboardModifiers mods = e->modifiers() & ~Qt::KeypadModifier;
    if (mods != Qt::NoModifier && mods != Qt::ShiftModifier) return false;
    const int k = e->key();
    char key = 0;
    if (k >= Qt::Key_0 && k <= Qt::Key_9) key = char('0' + (k - Qt::Key_0));
    else if (k >= Qt::Key_A && k <= Qt::Key_Z) key = char('A' + (k - Qt::Key_A));
    if (!key) return false;
    // Only with the command line empty, no command running and no other text being typed (a key on the command line
    // with something on it is a letter of what is being typed).
    if (m_runner.active() || m_markup || m_where.active) return false;
    if (watched == m_prompt) {
        if (!m_prompt->text().isEmpty()) return false;
    } else if (!qobject_cast<ViewportWidget*>(watched)) {
        return false;
    }
    QWidget* focus = QApplication::focusWidget();
    if (focus && focus != m_prompt &&
        (qobject_cast<QLineEdit*>(focus) || qobject_cast<QAbstractSpinBox*>(focus) || qobject_cast<QTextEdit*>(focus) ||
         qobject_cast<QPlainTextEdit*>(focus)))
        return false;
    if (m_matcher && m_matcher->popup()->isVisible()) return false;
    const dn::SubDKeyAction a = subdKeyActionNow(key, mods & Qt::ShiftModifier);
    switch (a.kind) {
    case dn::SubDKeyAction::Kind::None: return false;
    case dn::SubDKeyAction::Kind::Command: runSubDCommand(QString::fromStdString(a.command), QString::fromStdString(a.args)); break;
    case dn::SubDKeyAction::Kind::Handles: {
        setGumballHandles(m_gumballHandles == a.handles ? unsigned(dn::GumballAllHandles) : a.handles);
        const QString what = m_gumballHandles == dn::GumballMoveHandles     ? qtr("Gumball: move handles.")
                             : m_gumballHandles == dn::GumballRotateHandles ? qtr("Gumball: rotate handles.")
                             : m_gumballHandles == dn::GumballScaleHandles  ? qtr("Gumball: scale handles.")
                                                                            : qtr("Gumball: all handles.");
        say(what);
        break;
    }
    case dn::SubDKeyAction::Kind::BoxMode:
        m_subdBoxMode = !m_subdBoxMode;
        say(m_subdBoxMode ? qtr("Box select mode on: a drag always draws a box (B again turns it off).")
                          : qtr("Box select mode off."));
        subdModeChanged();
        break;
    case dn::SubDKeyAction::Kind::ToOrigin: subdToOrigin(a.world); break;
    case dn::SubDKeyAction::Kind::ZoomSelected: subdZoomSelected(); break;
    }
    return true;
}

void MainWindow::runSubDCommand(const QString& name, const QString& args)
{
    if (m_runner.active()) m_runner.input(dn::Input::escape());
    if (runPanelCommand(name)) return;
    if (!dn::createCommand(name.toStdString())) {
        // SubDSplit, SubDLoopCut, SubDCap, SubDRelax, Symmetry, SubDMirrorCopy come with other cards of this batch.
        say(qtr("Unknown command: \"%1\"", name));
        return;
    }
    m_runner.start(name.toStdString(), args.toStdString());
    m_prompt->setFocus();
    replayHover();  // its preview shows at once where the mouse is (Inset's width, Knife's marker), before it moves
}

void MainWindow::subdModeChanged()
{
    const dn::SubDMode mode = dn::subdModeOf(m_selFilter);
    for (auto* v : m_viewports) v->setSubDVertexMarks(mode == dn::SubDMode::Vertex);
    if (m_pickMode) m_pickMode->showState(m_selFilter, m_subdBoxMode);  // card 77R
    if (m_subdPanel) m_subdPanel->refresh();
}

void MainWindow::setGumballHandles(unsigned handles)
{
    m_gumballHandles = handles;
    for (auto* v : m_viewports) v->setGumballHandles(handles);
    if (m_subdPanel) m_subdPanel->refresh();
}

void MainWindow::setRotateSnap(double degrees, bool save)
{
    m_rotateSnap = degrees;
    if (save) QSettings().setValue(QStringLiteral("gumball/rotateSnap"), degrees);
    if (m_rotateSnapButton)
        m_rotateSnapButton->setText(degrees <= 0 ? qtr("Rotate free") : qtr("Rotate %1°", int(std::lround(degrees))));
    if (m_subdPanel) m_subdPanel->refresh();
}

void MainWindow::subdZoomSelected()
{
    // The selection (objects, and the control points of picked SubD parts); nothing selected: everything.
    ON_BoundingBox box = dn::zoomBox(m_doc, true);
    for (const auto& [id, idx] : m_doc.selectedPoints())
        if (const dn::Object* o = m_doc.find(id)) {
            const auto pts = dn::controlPoints(*o->geometry);
            for (int i : idx)
                if (i >= 0 && size_t(i) < pts.size()) box.Set(pts[size_t(i)], true);
        }
    if (!box.IsValid()) box = dn::zoomBox(m_doc, false);
    if (!box.IsValid()) return;
    if (box.Diagonal().Length() < 1e-9) box.Expand(ON_3dVector(1, 1, 1));  // one point: a little room round it
    if (auto* vp = activeViewport()) vp->zoomTo(box);
}

void MainWindow::subdToOrigin(bool world)
{
    const size_t moved = dn::moveSelectionToOrigin(m_doc);
    if (world) setGumballAlign(dn::GumballAlign::World);
    say(moved == 1 ? qtr("%1 object moved to the origin.", moved)
        : moved    ? qtr("%1 objects moved to the origin.", moved)
                   : qtr("Nothing to move (select objects or SubD parts first)."));
    updateGumball();
}

QString MainWindow::subdStats() const
{
    std::vector<const dn::Object*> subds;
    for (const dn::Object& o : m_doc.objects())
        if (ON_SubD::Cast(o.geometry.get()) && (m_doc.isSelected(o.id) || m_doc.selectedPoints().count(o.id))) subds.push_back(&o);
    const bool all = subds.empty();
    if (all)
        for (const dn::Object& o : m_doc.objects())
            if (ON_SubD::Cast(o.geometry.get()) && m_doc.isVisible(o)) subds.push_back(&o);
    if (subds.empty()) return qtr("No SubD objects");
    long points = 0, edges = 0, faces = 0, smooth = 0;
    for (const dn::Object* o : subds) {
        const auto* s = ON_SubD::Cast(o->geometry.get());
        points += long(s->VertexCount());
        edges += long(s->EdgeCount());
        faces += long(s->FaceCount());
        if (const auto shown = dn::cachedSubDShown(o->geometry)) smooth += long(shown->mesh.FaceCount());
    }
    return (all ? qtr("All: %1 SubD\nControl points %2 · edges %3 · faces %4\nFaces shown %5")
                : qtr("Selected: %1 SubD\nControl points %2 · edges %3 · faces %4\nFaces shown %5"))
        .arg(subds.size())
        .arg(points)
        .arg(edges)
        .arg(faces)
        .arg(smooth) +
           // 2026-12-23: said when the total budget lowered the levels (core/SubDView.h).
           (dn::subdBudget().limited ? QStringLiteral("\n") + qtr("Levels lowered: all SubDs shown are kept within %1 faces").arg(long(dn::kSubDTotalQuads)) : QString());
}

void MainWindow::loadSubDView()
{
    QSettings st;
    dn::SubDView v;
    v.level = st.value(QStringLiteral("subd/level"), -1).toInt();
    v.showNet = st.value(QStringLiteral("subd/showNet"), false).toBool();
    v.showSmooth = st.value(QStringLiteral("subd/showSmooth"), true).toBool();
    v.opacity = st.value(QStringLiteral("subd/opacity"), 1.0).toDouble();
    v.gridLines = st.value(QStringLiteral("subd/gridLines"), 1).toInt();
    dn::setSubDView(v);
    // The panel's remembered options (docs/commands/subd_panel_display.md: the commands' own).
    st.beginGroup(QStringLiteral("subd/options"));
    for (const QString& key : st.childKeys()) {
        const QString command = key.section(u'.', 0, 0), option = key.section(u'.', 1);
        if (!command.isEmpty() && !option.isEmpty())
            dn::rememberOption(command.toStdString(), option.toStdString(), st.value(key).toString().toStdString());
    }
    st.endGroup();
    m_rotateSnap = st.value(QStringLiteral("gumball/rotateSnap"), 0.0).toDouble();
}

void MainWindow::subdViewChanged()
{
    const dn::SubDView& v = dn::subdView();
    QSettings st;
    st.setValue(QStringLiteral("subd/level"), v.level);
    st.setValue(QStringLiteral("subd/showNet"), v.showNet);
    st.setValue(QStringLiteral("subd/showSmooth"), v.showSmooth);
    st.setValue(QStringLiteral("subd/opacity"), v.opacity);
    st.setValue(QStringLiteral("subd/gridLines"), v.gridLines);
    for (const auto& [command, options] : dn::rememberedOptions())
        for (const auto& [option, value] : options)
            st.setValue(QStringLiteral("subd/options/%1.%2").arg(QString::fromStdString(command), QString::fromStdString(option)),
                        QString::fromStdString(value));
    for (auto* vp : m_viewports) vp->update();
    updateGumball();
    if (m_subdPanel) m_subdPanel->refresh();
}

bool MainWindow::runSubDPanelCommand(const QString& name)
{
    if (name.compare(QStringLiteral("SubDPanel"), Qt::CaseInsensitive) != 0) return false;
    if (!m_subdPanel || !m_panels) return true;
    // Shown, or back to Layers when it already is.
    const int index = m_panels->indexOf(m_subdPanel);
    showPanel(m_panels->currentWidget() == m_subdPanel ? 0 : index);
    if (m_panels->currentWidget() == m_subdPanel) m_subdPanel->refresh();
    return true;
}

void MainWindow::addSubDPanel(QStackedWidget* stack, QToolBar* strip, QActionGroup* group)
{
    SubDPanel::Hooks h;
    h.run = [this](const QString& command, const QString& args) { runSubDCommand(command, args); };
    h.mode = [this] { return int(dn::subdModeOf(m_selFilter)); };
    h.handles = [this] { return m_gumballHandles; };
    h.setHandles = [this](unsigned bits) { setGumballHandles(bits); };
    h.worldAxes = [this] { return m_gumballAlign == dn::GumballAlign::World; };
    h.setWorldAxes = [this](bool world) { setGumballAlign(world ? dn::GumballAlign::World : dn::GumballAlign::Object); };
    h.rotateSnap = [this] { return m_rotateSnap; };
    h.setRotateSnap = [this](double deg) { setRotateSnap(deg); };
    h.boxMode = [this] { return m_subdBoxMode; };
    h.setBoxMode = [this](bool on) {
        m_subdBoxMode = on;
        subdModeChanged();
    };
    h.toOrigin = [this](bool world) { subdToOrigin(world); };
    h.zoomSelected = [this] { subdZoomSelected(); };
    h.setView = [this](const dn::SubDView&) { subdViewChanged(); };
    h.stats = [this] { return subdStats(); };
    m_subdPanel = new SubDPanel(h, stack);
    m_subdPanel->setObjectName(QStringLiteral("subdPanel"));
    const int index = stack->addWidget(m_subdPanel);
    const QString art = QStringLiteral("subd.sub_dpanel");
    QAction* a = strip->addAction(PlaceholderIcon::hasArtwork(art) ? PlaceholderIcon::forCommand(art, QStringLiteral("SubD"), true)
                                                                   : PlaceholderIcon::make(QStringLiteral("SubD"), false),
                                  QStringLiteral("SubD"));
    a->setToolTip(qtr("SubD (SubDPanel): modes, transform, symmetry, operations, relax, subdivision and display"));
    a->setCheckable(true);
    group->addAction(a);
    connect(a, &QAction::triggered, this, [this, index] {
        showPanel(index);
        m_subdPanel->refresh();
    });
}

void MainWindow::addSubDStatus(QStatusBar* sb)
{
    // The gumball's rotation snap, beside the toggles.
    m_rotateSnapButton = new QToolButton(sb);
    m_rotateSnapButton->setObjectName(QStringLiteral("rotateSnap"));
    m_rotateSnapButton->setAutoRaise(true);
    m_rotateSnapButton->setToolTip(qtr("Gumball rotation: free / in steps of 15° / in steps of 90° (click to switch)"));
    connect(m_rotateSnapButton, &QToolButton::clicked, this, [this] {
        setRotateSnap(m_rotateSnap <= 0 ? 15.0 : m_rotateSnap < 90 ? 90.0 : 0.0);
    });
    sb->addWidget(m_rotateSnapButton);
    setRotateSnap(m_rotateSnap, false);
}

void MainWindow::addPickModeSwitch(QStatusBar* sb)
{
    // At the left of the status bar, always shown (the user, 2026-12-12: the SubD modes seemed to have keys only, and the
    // Face/Edge button beside their mark worked on solids only).
    PickModeSwitch::Hooks h;
    h.choose = [this](dn::SubDMode mode) { runSubDCommand(QString::fromLatin1(dn::subdModeCommand(mode))); };
    h.boxOff = [this] {
        m_subdBoxMode = false;
        say(qtr("Box select mode off."));
        subdModeChanged();
    };
    h.faceMenu = [this](const QPoint& global) { directBooleanMenu(global); };
    m_pickMode = new PickModeSwitch(h, sb);
    sb->insertWidget(0, m_pickMode);
    loadDirectBoolean();
    subdModeChanged();
}

void MainWindow::addDongSubDRow(WrapRow* bar)
{
    // The DONG SubD toolbar (DNURBS's own, in the registry as tb.dong_subd) at the end of the SubD Tools tab.
    const Toolbar* tb = m_reg.toolbar(QStringLiteral("tb.dong_subd"));
    if (!tb) return;
    bar->addSeparator();
    auto* tag = new QLabel(QStringLiteral(" %1 ").arg(qtr(tb->label)));
    tag->setStyleSheet(QStringLiteral("QLabel { color: #777; font-size: 11px; }"));
    bar->addWidget(tag);
    for (const ToolButtonDef& def : tb->buttons) {
        auto* b = new CommandButton(m_reg, def, bar);
        connect(b, &CommandButton::actionRequested, this, &MainWindow::runAction);
        connect(b, &CommandButton::flyoutRequested, this, &MainWindow::showFlyout);
        bar->addWidget(b);
        m_rootButtons[tb->id].push_back(b);
    }
}

void MainWindow::addSubDHelp()
{
    for (QAction* top : menuBar()->actions()) {
        QMenu* m = top->menu();
        if (!m || m->title() != qtr(QStringLiteral("Help"))) continue;  // the menu's title is in the interface's language
        m->addSeparator();
        QAction* a = m->addAction(qtr("SubD Shortcuts"), this, &MainWindow::showSubDShortcuts);
        a->setObjectName(QStringLiteral("subdShortcuts"));
        return;
    }
}

void MainWindow::showSubDShortcuts()
{
    auto* d = new QDialog(this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setObjectName(QStringLiteral("subdShortcutsDialog"));
    d->setWindowTitle(qtr("SubD Shortcuts"));
    auto* v = new QVBoxLayout(d);
    const auto& rows = dn::subdShortcuts();
    auto* t = new QTableWidget(int(rows.size()), 2, d);
    t->setHorizontalHeaderLabels({qtr("Key"), qtr("What it does")});
    t->verticalHeader()->hide();
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setWordWrap(true);
    for (int i = 0; i < int(rows.size()); ++i) {
        t->setItem(i, 0, new QTableWidgetItem(QString::fromStdString(rows[size_t(i)].keys)));
        t->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(rows[size_t(i)].what)));
    }
    t->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    t->horizontalHeader()->setStretchLastSection(true);
    t->resizeRowsToContents();
    v->addWidget(t);
    d->resize(620, 460);
    d->show();
}

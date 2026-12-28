// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Sketch modelling in the window (docs/commands/sketch_menu_mode.md, sketch_draw_infer.md): the status bar's Sketch
// switch and its single keys, the active view switched to the Sketch display while it is on, I between axonometric and
// perspective, the arrow keys and Shift while drawing, and the mouse ray and pixel size the drawing tools infer with.
//
// Also the window's side of Sketch objects (docs/commands/sketch_groups_paint.md, sketch_edit_tools.md): a single click picks
// a Sketch face or edge, a double click the face with its edges (an edge with its faces), a triple click everything
// joined to it (the whole object, when that is all of it, is selected as an object); Shift adds, Cmd takes away. A
// double click on a Sketch group or component opens it; Esc (or a click outside it) closes an open group; Delete deletes
// the picked faces and edges. SketchEraser's drag shows the edges it sweeps; SketchPaint gets a column of colours.

#include "MarkupPanel.h"
#include "MainWindow.h"

#include <cmath>

#include <QAbstractSpinBox>
#include <QApplication>
#include <QDateTime>
#include <QFrame>
#include <QSplitter>
#include <QTimer>
#include <QCompleter>
#include <QDialog>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QPlainTextEdit>
#include <QStatusBar>
#include <QTableWidget>
#include <QTextEdit>
#include <QToolButton>
#include <QVBoxLayout>

#include "Language.h"
#include "ViewportWidget.h"
#include "core/Blocks.h"
#include "core/SketchModel.h"
#include "core/SketchPalette.h"
#include "core/SketchPicking.h"
#include "core/SketchMode.h"
#include "core/SubDModes.h"

void MainWindow::installSketchHooks()
{
    m_sketchButton = new QToolButton(statusBar());
    m_sketchButton->setText(qtr("Sketch"));
    m_sketchButton->setObjectName(QStringLiteral("sketchButton"));
    m_sketchButton->setCheckable(true);
    m_sketchButton->setAutoRaise(true);
    m_sketchButton->setFocusPolicy(Qt::NoFocus);
    m_sketchButton->setStyleSheet(QStringLiteral("QToolButton:checked { font-weight: bold; background: #ffe7a8; }"));
    QString tip = qtr("Sketch mode: when on, single keys switch the sketch tools and the current view shows in Sketch display (back when off).\n");
    for (const auto& r : dn::sketchShortcuts())
        tip += QStringLiteral("\n%1  %2").arg(QString::fromStdString(r.keys), QString::fromStdString(r.what));
    m_sketchButton->setToolTip(tip);
    connect(m_sketchButton, &QToolButton::toggled, this, [this](bool on) { setSketchMode(on); });
    statusBar()->addWidget(m_sketchButton);
    // Shift held keeps the inference shown (sketch_draw_infer.md).
    m_runner.setLockHeld([] { return bool(QGuiApplication::keyboardModifiers() & Qt::ShiftModifier); });
    // The Sketch menu: Sketch Mode is a switch; tools of cards not merged yet are greyed (they light up once they are).
    const Menu* def = m_reg.menu(QStringLiteral("menu.sketch"));
    if (QMenu* m = m_menus.value(QStringLiteral("menu.sketch")); m && def) {
        for (QAction* a : m->actions()) {
            if (a->isSeparator() || a->menu()) continue;
            const Command* c = nullptr;
            for (const MenuItem& item : def->items)
                if (item.kind == MenuItem::CommandItem && qtr(item.label) == a->text()) c = m_reg.commandForAction(item.target);
            if (c && c->name == u"SketchMode") {
                m_sketchAction = a;
                a->setCheckable(true);
                continue;
            }
            // Commands the window itself runs (display modes) are always there.
            if (c && c->status != CommandStatus::Done && c->status != CommandStatus::Partial && !dn::createCommand(c->name.toStdString())) {
                a->setEnabled(false);
                a->setToolTip(qtr("Not implemented yet"));
            }
        }
        m->addSeparator();
        m->addAction(qtr("Sketch Shortcuts"), this, &MainWindow::showSketchShortcuts)->setObjectName(QStringLiteral("sketchShortcuts"));
    }
    // A click on the command line takes it for typing while the mode is on (the keys are letters until it is run).
    connect(m_prompt, &QLineEdit::returnPressed, this, [this] { m_sketchTyping = false; });
}

void MainWindow::setSketchMode(bool on)
{
    if (m_sketchMode != on) {
        m_sketchMode = on;
        m_sketchTyping = false;
        const auto sketch = int(ViewportWidget::DisplayMode::Sketch);
        if (on) {
            if (ViewportWidget* vp = activeViewport()) {
                const int i = int(m_viewports.indexOf(vp));
                vp->setDisplayMode(ViewportWidget::DisplayMode(m_sketchViews.turnOn(i, int(vp->displayMode()), sketch)));
            }
            say(qtr("Sketch mode on: L line, R rectangle, C circle, G polygon, A arc, P push/pull, E eraser, I axonometric/perspective, "
                    "Space select; while drawing → ← ↑ lock X / Y / Z, hold Shift to lock the inference; Tab, then type."));
        } else {
            for (int i = 0; i < int(m_viewports.size()); ++i)
                if (m_sketchViews.switched(i))
                    m_viewports[i]->setDisplayMode(
                        ViewportWidget::DisplayMode(m_sketchViews.turnOff(i, int(m_viewports[i]->displayMode()))));
            say(qtr("Sketch mode off."));
        }
    }
    if (m_sketchButton && m_sketchButton->isChecked() != on) {
        const QSignalBlocker block(m_sketchButton);
        m_sketchButton->setChecked(on);
    }
    if (m_sketchAction && m_sketchAction->isChecked() != on) {
        const QSignalBlocker block(m_sketchAction);
        m_sketchAction->setChecked(on);
    }
}

std::optional<bool> MainWindow::sketchViewAction(const QString& op, double value)
{
    if (op == u"sketchmode") {
        setSketchMode(value < 0 ? !m_sketchMode : value > 0);
        return true;
    }
    if (op == u"sketchprojection") {
        ViewportWidget* vp = activeViewport();
        if (!vp) return false;
        const bool ok = vp->toggleSketchProjection();
        if (ok) say(vp->view() == ViewportWidget::View::Perspective ? qtr("Perspective.") : qtr("Axonometric."));
        m_runner.setCPlane(vp->cplane());
        return ok;
    }
    return std::nullopt;
}

bool MainWindow::sketchEvent(QObject* watched, QEvent* event)
{
    if (watched == m_prompt && event->type() == QEvent::MouseButtonPress && m_sketchMode) {
        m_sketchTyping = true;  // clicked into the command line: letters are typed there
        return false;
    }
    if (event->type() != QEvent::KeyPress) return false;
    auto* e = static_cast<QKeyEvent*>(event);
    const Qt::KeyboardModifiers mods = e->modifiers() & ~Qt::KeypadModifier;
    const int k = e->key();
    if (k == Qt::Key_Escape) m_sketchTyping = false;
    // Only from the command line or a viewport, and not while typing in another field or choosing from the match list.
    if (m_markup || m_where.active) return false;
    if (watched != m_prompt && !qobject_cast<ViewportWidget*>(watched)) return false;
    QWidget* focus = QApplication::focusWidget();
    if (focus && focus != m_prompt &&
        (qobject_cast<QLineEdit*>(focus) || qobject_cast<QAbstractSpinBox*>(focus) || qobject_cast<QTextEdit*>(focus) ||
         qobject_cast<QPlainTextEdit*>(focus)))
        return false;
    if (m_matcher && m_matcher->popup()->isVisible()) return false;
    const bool lineEmpty = m_prompt->text().isEmpty();
    // Arrow keys while drawing (with the mode on or off): lock an axis; down unlocks.
    if (mods == Qt::NoModifier && lineEmpty && m_runner.active() && m_runner.prompt().sketchInfer &&
        (k == Qt::Key_Right || k == Qt::Key_Left || k == Qt::Key_Up || k == Qt::Key_Down)) {
        m_runner.typed(k == Qt::Key_Right  ? "LockX"
                       : k == Qt::Key_Left ? "LockY"
                       : k == Qt::Key_Up   ? "LockZ"
                                           : "LockOff");
        replayHover();
        return true;
    }
    if (!m_sketchMode || mods != Qt::NoModifier) return false;
    if (k == Qt::Key_Tab && lineEmpty) {
        m_sketchTyping = true;  // the next keys are typed on the command line
        m_prompt->setFocus();
        say(qtr("Type on the command line (Enter runs it; the Sketch keys work again after)."));
        return true;
    }
    char key = 0;
    if (k >= Qt::Key_A && k <= Qt::Key_Z) key = char('A' + (k - Qt::Key_A));
    else if (k == Qt::Key_Space) key = ' ';
    if (!key || !dn::sketchKeyIsTool(m_sketchMode, lineEmpty, m_sketchTyping)) return false;
    const std::string command = dn::sketchKeyCommand(key);
    if (command.empty()) return false;
    // A SubD part mode keeps its own letters (docs/commands/subd_keys_modes.md).
    if (subdKeyActionNow(key, false).kind != dn::SubDKeyAction::Kind::None) return false;
    if (command == "Select") {
        if (m_runner.active()) m_runner.input(dn::Input::escape());
        return true;
    }
    if (command == "SketchProjection") {  // the running tool goes on
        viewAction(QStringLiteral("sketchprojection"), 0);
        replayHover();
        return true;
    }
    if (!dn::createCommand(command)) {
        say(qtr("%1: not implemented yet (available once the Sketch edit tools card is done)", QString::fromStdString(command)));
        return true;
    }
    if (m_runner.active()) m_runner.input(dn::Input::escape());
    m_runner.start(command, "");
    m_prompt->setFocus();
    replayHover();
    return true;
}

void MainWindow::sketchCursor(ViewportWidget* vp, const QPointF& screen)
{
    // The balloon card's prompts (Prompt::wantsRay, docs/commands/balloon.md) get the ray too.
    if (!m_runner.active() || !(m_runner.prompt().sketchInfer || m_runner.prompt().wantsRay)) {
        m_runner.setCursorRay(std::nullopt, {});
        return;
    }
    const ON_Line ray = vp->viewRay(screen);
    m_runner.setCursorRay(ray, [vp, ray](const ON_3dPoint& p) {
        // A small step across the line of sight, measured on screen.
        ON_3dVector u;
        if (!u.PerpendicularTo(ray.Direction()) || !u.Unitize()) return 0.0;
        const double eps = std::max(1e-6, 1e-3 * std::max(1.0, (p - ray.from).Length()));
        const QPointF a = vp->worldToScreen(p), b = vp->worldToScreen(p + eps * u);
        const double px = std::hypot(b.x() - a.x(), b.y() - a.y());
        return std::isfinite(px) && px > 1e-12 ? eps / px : 0.0;
    });
}

void MainWindow::cursorView(ViewportWidget* vp, const QPointF& screen, bool snapped, ON_3dPoint& p, bool loose)
{
    if (!m_runner.active() || !m_runner.prompt().wantsRay) return;
    ON_3dVector look = vp->viewRay(QPointF(vp->width() * 0.5, vp->height() * 0.5)).Direction();
    if (!look.Unitize()) return;
    m_runner.setCursorView(look, snapped, vp->view() != ViewportWidget::View::Perspective, loose);
    if (p.IsValid() || !m_runner.prompt().rayEnough) return;
    const ON_Line ray = vp->viewRay(screen);
    ON_3dVector d = ray.Direction();
    if (d.Unitize()) p = ray.from + std::max(1.0, vp->targetPoint().DistanceTo(ray.from)) * d;
}

void MainWindow::showSketchShortcuts()
{
    auto* d = new QDialog(this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setObjectName(QStringLiteral("sketchShortcutsDialog"));
    d->setWindowTitle(qtr("Sketch Shortcuts"));
    auto* v = new QVBoxLayout(d);
    const auto& rows = dn::sketchShortcuts();
    auto* t = new QTableWidget(int(rows.size()), 2, d);
    t->setHorizontalHeaderLabels({qtr("Key"), qtr("What it does (with Sketch mode on)")});
    t->verticalHeader()->hide();
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    for (int i = 0; i < int(rows.size()); ++i) {
        t->setItem(i, 0, new QTableWidgetItem(QString::fromStdString(rows[size_t(i)].keys)));
        t->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(rows[size_t(i)].what)));
    }
    t->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    t->horizontalHeader()->setStretchLastSection(true);
    v->addWidget(t);
    d->resize(520, 520);
    d->show();
}

namespace {

dn::Projector sketchProjector(const ViewportWidget* vp)
{
    return [vp](const ON_3dPoint& p) {
        if (!vp->inFrontOfCamera(p) || vp->clippedAway(p)) return ON_2dPoint(ON_DBL_QNAN, ON_DBL_QNAN);
        const QPointF s = vp->worldToScreen(p);
        return ON_2dPoint(s.x(), s.y());
    };
}

std::function<double(const ON_3dPoint&)> sketchDepth(const ViewportWidget* vp)
{
    if (!vp->facesHide()) return {};
    return [vp](const ON_3dPoint& q) { return vp->distanceFromViewer(q); };
}

// Whether a block (at any depth) holds a Sketch object.
bool blockHasSketch(const dn::Document& doc, const ON_UUID& block, int depth = 0)
{
    const dn::BlockDefinition* def = doc.block(block);
    if (!def || depth > 8) return false;
    for (const dn::BlockMember& m : def->members) {
        if (dn::isSketchObject(m.object)) return true;
        if (const auto* r = ON_InstanceRef::Cast(m.object.geometry.get()); r && blockHasSketch(doc, r->m_instance_definition_uuid, depth + 1))
            return true;
    }
    return false;
}

}  // namespace

bool MainWindow::sketchPartClick(ViewportWidget* vp, const QPointF& screen, Qt::KeyboardModifiers mods)
{
    if (m_runner.active() && (!m_runner.prompt().selectObjects || m_runner.prompt().pickPoints)) return false;
    if (mods & Qt::MetaModifier) mods |= Qt::ControlModifier;  // Control works like Cmd
    // Clicks counted here: Qt reports a double click, not a third.
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const bool again = m_sketchClicks > 0 && now - m_sketchClickAt <= QApplication::doubleClickInterval() &&
                       QLineF(m_sketchClickPos, screen).length() < 6;
    m_sketchClicks = again ? std::min(m_sketchClicks + 1, 3) : 1;
    m_sketchClickAt = now;
    m_sketchClickPos = screen;
    const ON_2dPoint at(screen.x(), screen.y());
    const dn::SketchPartPick pick = dn::sketchPartAt(m_doc, sketchProjector(vp), sketchDepth(vp), at, 6.0);
    if (!pick) {
        // A click outside the open group closes it.
        if (const auto g = m_doc.sketchGroupEdit(); g && !m_runner.active()) {
            const dn::ObjectId hit = vp->facesHide() ? dn::pickShaded(m_doc, sketchProjector(vp), sketchDepth(vp), at, 6.0)
                                                     : dn::pickNearest(m_doc, sketchProjector(vp), at, 6.0);
            if (hit != g) {
                m_doc.setSketchGroupEdit(0);
                say(qtr("Group closed."));
                return true;
            }
        }
        return false;
    }
    auto m = dn::sketchModelOf(m_doc, pick.id);
    if (!m) return false;
    const auto parts = dn::sketchClickParts(*m, pick, m_sketchClicks);
    int all = m->faceCount();
    for (const auto& e : m->edges()) all += e.alive && !e.hidden;
    const bool whole = m_sketchClicks >= 3 && int(parts.size()) >= all;
    const bool add = mods & Qt::ShiftModifier, take = mods & Qt::ControlModifier;
    std::vector<dn::Document::SketchPart> now_;
    if (add || take) now_ = m_doc.sketchParts();
    else m_doc.clearSelection();  // objects and parts
    std::erase_if(now_, [&](const dn::Document::SketchPart& p) {
        if (whole && p.id == pick.id) return true;
        return take && std::find(parts.begin(), parts.end(), p) != parts.end();
    });
    if (whole) {
        m_doc.select(pick.id, !take);  // all of it: the object itself (Move, Copy and the rest take it)
    } else {
        m_doc.select(pick.id, false);
        if (!take)
            for (const auto& p : parts)
                if (std::find(now_.begin(), now_.end(), p) == now_.end()) now_.push_back(p);
    }
    m_doc.setSketchParts(now_);
    return true;
}

bool MainWindow::sketchDoubleClick(ViewportWidget* vp, const QPointF& screen)
{
    const ON_2dPoint at(screen.x(), screen.y());
    const dn::ObjectId id = vp->facesHide() ? dn::pickShaded(m_doc, sketchProjector(vp), sketchDepth(vp), at, 6.0)
                                            : dn::pickNearest(m_doc, sketchProjector(vp), at, 6.0);
    const dn::Object* o = id ? m_doc.find(id) : nullptr;
    if (!o) return false;
    const bool group = dn::isSketchGroup(*o) && m_doc.sketchGroupEdit() != id;
    const ON_InstanceRef* ref = dn::instanceRef(*o);
    if (!group && !(ref && !m_doc.blockEdit() && blockHasSketch(m_doc, ref->m_instance_definition_uuid))) return false;
    QTimer::singleShot(0, this, [this, id] { m_runner.start("SketchEditGroup", std::to_string(id)); });
    return true;
}

bool MainWindow::sketchEscape()
{
    if (!m_doc.selected().empty() || !m_doc.sketchParts().empty() || !m_doc.sketchGroupEdit()) return false;
    m_doc.setSketchGroupEdit(0);
    say(qtr("Group closed."));
    return true;
}

bool MainWindow::sketchDelete()
{
    const dn::SketchSelection sel = dn::sketchSelection(m_doc);
    if (sel.parts.empty()) return false;
    m_doc.beginUndo("Delete");
    int n = 0;
    for (const auto& [id, p] : sel.parts) {
        auto m = dn::sketchModelOf(m_doc, id);
        if (!m) continue;
        std::vector<std::pair<ON_3dPoint, ON_3dPoint>> ends;
        for (int e : p.second)
            if (e < int(m->edges().size())) ends.emplace_back(m->point(m->edges()[size_t(e)].v[0]), m->point(m->edges()[size_t(e)].v[1]));
        for (int f : p.first) n += m->deleteFace(f) ? 1 : 0;  // faces only: their edges stay unless picked too
        for (const auto& [a, b] : ends) n += m->deleteEdge(m->findEdge(m->findVertex(a), m->findVertex(b))) ? 1 : 0;
        dn::storeSketch(m_doc, id, *m);
    }
    for (dn::ObjectId id : sel.whole) m_doc.remove(id), ++n;
    m_doc.endUndo();
    m_doc.setSketchParts({});
    m_doc.clearSelection();
    say(qtr("%1 deleted.", n));
    return true;
}

bool MainWindow::sketchStroke(ViewportWidget* vp, const QPolygonF& path, bool done)
{
    if (!m_runner.active() || !m_runner.prompt().pickEdges || !m_runner.prompt().stroke) return false;
    std::vector<ON_2dPoint> pts;
    for (const QPointF& q : path) pts.push_back(ON_2dPoint(q.x(), q.y()));
    const auto swept = dn::sketchEdgesAlong(m_doc, sketchProjector(vp), pts, m_runner.prompt().brushSize);
    if (done) {
        dn::Input in;
        in.kind = dn::Input::Kind::Stroke;
        in.samples = swept;
        in.part = int(swept.size());
        m_runner.setCPlane(vp->cplane());
        m_runner.input(in);
        return true;
    }
    // While dragging, the edges swept so far stand out in red.
    dn::Preview pv = m_runner.preview(ON_3dPoint::UnsetPoint);
    dn::PreviewMarks marks;
    marks.color = ON_Color(220, 40, 40);
    std::map<dn::ObjectId, std::vector<ON_3dPoint>> byObject;
    for (const auto& s : swept) byObject[s.object].push_back(s.point);
    for (const auto& [id, points] : byObject) {
        auto m = dn::sketchModelOf(m_doc, id);
        if (!m) continue;
        for (const auto& p : points)
            if (const int e = m->edgeNear(p, 10 * m_doc.absoluteTolerance()); e >= 0)
                marks.curves.push_back(std::make_shared<ON_LineCurve>(m->point(m->edges()[size_t(e)].v[0]), m->point(m->edges()[size_t(e)].v[1])));
    }
    pv.marks.push_back(std::move(marks));
    for (auto* v : m_viewports) v->setPreview(pv);
    return true;
}

void MainWindow::updateSketchPalette()
{
    const bool show = m_runner.active() && m_runner.runningName() == "SketchPaint";
    if (!show) {
        if (m_sketchPalette) m_sketchPalette->hide();
        return;
    }
    QWidget* area = m_rows ? m_rows->parentWidget() : nullptr;
    if (!area) return;
    if (!m_sketchPalette) {
        m_sketchPalette = new QFrame(area);
        m_sketchPalette->setObjectName(QStringLiteral("SketchPalette"));
        m_sketchPalette->setStyleSheet(QStringLiteral("#SketchPalette { background: rgba(250,250,250,235); border: 1px solid #b8b8b8; border-radius: 6px; }"));
        auto* v = new QVBoxLayout(m_sketchPalette);
        v->setContentsMargins(5, 5, 5, 5);
        v->setSpacing(4);
    }
    // The colour chosen now (the command's Color option).
    std::string current;
    for (const auto& o : m_runner.prompt().options)
        if (o.name == "Color") current = o.value;
    auto* v = static_cast<QVBoxLayout*>(m_sketchPalette->layout());
    while (QLayoutItem* item = v->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    for (const dn::PaletteColor& c : dn::sketchPalette()) {
        auto* b = new QToolButton(m_sketchPalette);
        b->setFixedSize(26, 26);
        b->setFocusPolicy(Qt::NoFocus);
        b->setToolTip(QString::fromStdString(c.name));
        const bool on = c.name == current;
        const QString fill = c.color == ON_Color::UnsetColor
                                 ? QStringLiteral("qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 #ffffff, stop:0.47 #ffffff, stop:0.5 #d04040, stop:0.53 #ffffff, stop:1 #ffffff)")
                                 : QColor(c.color.Red(), c.color.Green(), c.color.Blue()).name();
        b->setStyleSheet(QStringLiteral("QToolButton { background: %1; border: %2; border-radius: 4px; }")
                             .arg(fill, on ? QStringLiteral("3px solid #1e78d2") : QStringLiteral("1px solid #8a8a8a")));
        const std::string name = c.name;
        connect(b, &QToolButton::clicked, this, [this, name] {
            if (m_runner.active() && m_runner.runningName() == "SketchPaint") m_runner.typed(name);
        });
        v->addWidget(b);
    }
    m_sketchPalette->adjustSize();
    m_sketchPalette->move(area->width() - m_sketchPalette->width() - 10, 36);
    m_sketchPalette->raise();
    m_sketchPalette->show();
}

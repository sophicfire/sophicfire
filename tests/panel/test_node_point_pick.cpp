// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card NPICK (docs/commands/node_point_pick.md): the Pick Points pick mode driven like a viewport would drive it, without
// one (a view looking down at 10 pixels a unit). Points feeding a Pick Points node: a click adds one, Shift adds
// another, a click on empty space adds nothing, a box adds the ones in it, Ctrl takes one off; Esc goes back to the old
// picks; Enter keeps them in one undo step; the node computes them; the panel's Pick in View button; the Anchor
// shortcut puts a Pick Points node in front of the Anchor's Point and starts picking; the picks drawn.
#include <QApplication>
#include <QElapsedTimer>
#include <QImage>
#include <QPainter>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPushButton>
#include <QWindow>
#include <qpa/qwindowsysteminterface.h>

#include <cstdio>

#include "NodeCanvas.h"
#include "NodeEditor.h"
#include "NodePointPickUi.h"
#include "core/Document.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/PointPick.h"

using namespace dn::nodes;
namespace pk = dn::nodes::pick;

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_node_point_pick.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

void settle(NodeEditorWindow& ed)
{
    QElapsedTimer t;
    t.start();
    while ((ed.computing() || t.elapsed() < 30) && t.elapsed() < 600000) QApplication::processEvents(QEventLoop::AllEvents, 10);  // card 56A: to the end of the computing (10 min: stuck)
    QApplication::processEvents();
}

NodePointPickController::View topView()
{
    NodePointPickController::View v;
    v.project = [](const ON_3dPoint& p) { return ON_2dPoint(200 + 10 * p.x, 200 - 10 * p.y); };
    v.ray = [](const QPointF& s) {
        const double x = (s.x() - 200) / 10, y = (200 - s.y()) / 10;
        return ON_Line(ON_3dPoint(x, y, 100), ON_3dPoint(x, y, -100));
    };
    return v;
}

QPointF at(double x, double y) { return {200 + 10 * x, 200 - 10 * y}; }

void click(NodePointPickController& c, const QPointF& p, Qt::KeyboardModifiers mods = Qt::NoModifier)
{
    const auto v = topView();
    c.press(v, p, mods);
    c.release(v, p, mods);
}

size_t pickedOn(const Graph& g, NodeId id)
{
    const NodeState* s = g.state(id);
    return s && !s->outputs.empty() ? s->outputs[0].size() : 0;
}

}  // namespace

void nodePointPickChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    dn::Document doc;
    NodeEditorWindow::Hooks h;
    h.model = [&]() -> const dn::Document& { return doc; };
    h.modelSelection = [&] { return doc.selected(); };
    h.graphChanged = [](const std::string&) {};
    h.previewChanged = [] {};
    QStringList said;
    h.say = [&](const QString& s) { said << s; };
    auto ed = std::make_unique<NodeEditorWindow>(h);
    ed->resize(1100, 700);
    ed->show();
    QApplication::processEvents();
    auto* ctl = new NodePointPickController(ed.get());
    ed->pointPickStarter = [ctl](NodeId id) { ctl->start(id); };
    int redraws = 0;
    QObject::connect(ctl, &NodePointPickController::changed, [&] { ++redraws; });
    Graph& g = ed->graph();

    const QPointF a0(0, 0), a1(300, 0);
    const NodeId src = ed->addNode("geometry", &a0);
    const NodeId pick = ed->addNode(pk::kPickKind, &a1);
    ed->edit(QStringLiteral("Setup"), [&] {
        Data pts;
        for (int i = 0; i < 5; ++i) pts.push_back(Value::point(ON_3dPoint(2 * i, 0, 0)));
        g.setValue(src, "Geometry", pts);
        g.connect(src, "Geometry", pick, pk::kInput);
    });
    settle(*ed);
    CHECK(pickedOn(g, pick) == 0 && g.state(pick)->outputs[1].size() == 5);

    // ---- the mode: not on another kind of node; on the Pick Points node its five candidates.
    CHECK(!ctl->start(src) && !ctl->active());
    CHECK(ctl->start(pick) && ctl->active() && ctl->candidates().size() == 5);
    click(*ctl, at(2, 0.2));                         // near (2, 0)
    click(*ctl, at(6.3, 0), Qt::ShiftModifier);      // near (6, 0)
    click(*ctl, at(3, 5));                           // nothing there
    CHECK(ctl->picks().size() == 2);
    click(*ctl, at(2, 0));                           // the same again: not twice
    CHECK(ctl->picks().size() == 2);
    // A box round (8, 0) and (0, 0)? Only (8, 0): from (7, 1) to (9, -1).
    {
        const auto v = topView();
        ctl->press(v, at(7, 1), Qt::NoModifier);
        ctl->move(v, at(8, 0), Qt::NoModifier);
        CHECK(ctl->box().has_value());
        ctl->move(v, at(9, -1), Qt::NoModifier);
        ctl->release(v, at(9, -1), Qt::NoModifier);
    }
    CHECK(ctl->picks().size() == 3 && !ctl->box());
    // Ctrl takes (6, 0) off.
    click(*ctl, at(6, 0), Qt::ControlModifier);
    CHECK(ctl->picks().size() == 2);
    const auto pts = ctl->pickedPoints();
    CHECK(pts.size() == 2 && pts[0].DistanceTo(ON_3dPoint(2, 0, 0)) < 1e-9 && pts[1].DistanceTo(ON_3dPoint(8, 0, 0)) < 1e-9);
    // Card NPICK-2: written to the node as they are made (no undo step), so the node's results follow; drawn over a view.
    settle(*ed);
    CHECK(pk::readPicks(g.node(pick)->prop(pk::kPicksProp)).size() == 2 && pickedOn(g, pick) == 2);
    {
        QImage img(400, 400, QImage::Format_ARGB32);
        img.fill(Qt::white);
        QPainter p(&img);
        ctl->paint(p, topView().project);
        p.end();
        const QColor c = img.pixelColor(int(at(8, 0).x()), int(at(8, 0).y()));
        CHECK(c.red() > 200 && c.green() < 160);  // an orange square on the pick
    }
    // ---- Esc: the old picks (none) stay.
    ctl->cancel();
    settle(*ed);
    CHECK(!ctl->active() && g.node(pick)->prop(pk::kPicksProp).empty() && pickedOn(g, pick) == 0);

    // ---- again, kept with Enter: one undo step, the node computes them.
    startNodePointPick(ed.get(), pick);
    CHECK(ctl->active() && ctl->node() == pick);
    click(*ctl, at(4, 0));
    click(*ctl, at(0, 0), Qt::ShiftModifier);
    ctl->finish();
    settle(*ed);
    CHECK(!ctl->active() && pk::readPicks(g.node(pick)->prop(pk::kPicksProp)).size() == 2);
    CHECK(pickedOn(g, pick) == 2 && g.state(pick)->outputs[1].size() == 3);
    CHECK(ed->undo());
    settle(*ed);
    CHECK(g.node(pick)->prop(pk::kPicksProp).empty() && pickedOn(g, pick) == 0);
    CHECK(ed->redo());
    settle(*ed);
    CHECK(pickedOn(g, pick) == 2);
    // Starting again shows the picks it has; Enter with nothing changed makes no undo step.
    CHECK(ctl->start(pick) && ctl->picks().size() == 2);
    ctl->finish();
    CHECK(ed->undo());
    settle(*ed);
    CHECK(pickedOn(g, pick) == 0);  // that undo took the picks back: Enter added no step of its own
    CHECK(ed->redo());
    settle(*ed);

    // ---- the panel: Pick in View starts the mode.
    ed->selectNodes({pick});
    QApplication::processEvents();
    QPushButton* go = nullptr;
    for (auto* b : ed->findChildren<QPushButton*>(QStringLiteral("pickInView")))
        if (b->isVisible()) go = b;
    CHECK(go != nullptr);
    if (go) {
        go->click();
        QApplication::processEvents();
        CHECK(ctl->active() && ctl->node() == pick);
        ctl->cancel();
    }

    // ---- the Anchor shortcut: linked: a Pick Points node goes in front of its Point, the mode starts on it.
    const QPointF a2(600, 0);
    const NodeId anchor = ed->addNode("phys.anchor", &a2);
    ed->edit(QStringLiteral("Link"), [&] { g.connect(src, "Geometry", anchor, "Point"); });
    settle(*ed);
    CHECK(hasPickButton("phys.anchor", "Point") && !hasPickButton("phys.anchor", "Strength"));
    const NodeId made = insertPointPick(ed.get(), anchor, "Point", 0, {});
    settle(*ed);
    CHECK(made && g.node(made) && g.node(made)->kind == pk::kPickKind);
    const auto in = g.linkInto(made, pk::kInput), out = g.linkInto(anchor, "Point");
    CHECK(in && in->from == src && out && out->from == made && out->out == "Points");
    CHECK(ctl->active() && ctl->node() == made);
    click(*ctl, at(8, 0));
    ctl->finish();
    settle(*ed);
    CHECK(pickedOn(g, made) == 1 && g.state(anchor)->error.empty() && g.state(anchor)->outputs[0].size() == 1);
    // One undo takes the inserted node away again (the picks first).
    CHECK(ed->undo() && ed->undo());
    settle(*ed);
    CHECK(!g.node(made) && g.linkInto(anchor, "Point") && g.linkInto(anchor, "Point")->from == src);
    // Unlinked: the sources offered are the nodes with points or geometry, nearest first.
    ed->edit(QStringLiteral("Unlink"), [&] { g.disconnect(anchor, "Point"); });
    settle(*ed);
    const auto sources = pointPickSources(ed.get(), anchor);
    bool hasSrc = false, hasPick = false;
    for (const auto& s : sources) {
        hasSrc = hasSrc || (s.node == src && s.out == "Geometry");
        hasPick = hasPick || s.node == pick;
    }
    CHECK(hasSrc && !hasPick);  // not another Pick Points node
    CHECK(redraws > 0);

    // ---- card NPICK-2: the ways to finish, as the window system gives the keys (the shortcut map first, then the key to
    // the focus widget). A main window of its own: a command line whose Enter / Space with nothing typed would repeat the
    // last command, and a view; the node editor is the other window.
    {
        QWidget main;
        main.resize(500, 400);
        auto* line = new QLineEdit(&main);
        line->setObjectName(QStringLiteral("commandLine"));
        line->setGeometry(0, 370, 500, 30);
        auto* view = new QWidget(&main);
        view->setGeometry(0, 0, 400, 360);
        view->setFocusPolicy(Qt::ClickFocus);
        int repeats = 0;
        QObject::connect(line, &QLineEdit::returnPressed, [&] {
            if (line->text().trimmed().isEmpty()) ++repeats;
        });
        QObject::connect(line, &QLineEdit::textChanged, [&](const QString& t) {
            if (t == u" ") ++repeats, line->clear();  // a Space typed with nothing else: as the app's Space, a repeat
        });
        auto* filter = new NodePointPickFilter(
            ctl, [view](QObject* o) { return o == view; }, [](QObject*) { return topView(); });
        qApp->installEventFilter(filter);
        main.show();
        QApplication::processEvents();
        auto key = [&](QWidget* top, int k) {
            QWindow* w = top->windowHandle();
            QWindowSystemInterface::handleFocusWindowChanged<QWindowSystemInterface::SynchronousDelivery>(w, Qt::ActiveWindowFocusReason);
            QApplication::processEvents();
            const QString text = k == Qt::Key_Space ? QStringLiteral(" ") : k == Qt::Key_Return ? QStringLiteral("\r") : QString();
            if (!QWindowSystemInterface::handleShortcutEvent(w, 0, k, Qt::NoModifier, 0, 0, 0, text)) {
                QWindowSystemInterface::handleKeyEvent<QWindowSystemInterface::SynchronousDelivery>(w, QEvent::KeyPress, k, Qt::NoModifier, text);
                QWindowSystemInterface::handleKeyEvent<QWindowSystemInterface::SynchronousDelivery>(w, QEvent::KeyRelease, k, Qt::NoModifier, text);
            }
            QApplication::processEvents();
        };
        auto pickTwo = [&] {
            ed->edit(QStringLiteral("Clear"), [&] { g.setProp(pick, pk::kPicksProp, {}); });
            settle(*ed);
            CHECK(ctl->start(pick));
            click(*ctl, at(2, 0));
            click(*ctl, at(4, 0));
        };
        auto keptTwo = [&](const char* how) {
            settle(*ed);
            const bool ok = !ctl->active() && pk::readPicks(g.node(pick)->prop(pk::kPicksProp)).size() == 2 && pickedOn(g, pick) == 2 && repeats == 0;
            if (!ok) std::printf("  NPICK-2 finishing by %s: active %d, picks %zu, repeats %d\n", how, int(ctl->active()), pk::readPicks(g.node(pick)->prop(pk::kPicksProp)).size(), repeats);
            check(ok, how, __LINE__);
        };
        // Enter with the command line, the view, the node editor's canvas holding the keys.
        pickTwo();
        line->setFocus();
        key(&main, Qt::Key_Return);
        keptTwo("Enter in the command line");
        pickTwo();
        view->setFocus();
        key(&main, Qt::Key_Return);
        keptTwo("Enter in the view");
        pickTwo();
        ed->canvas()->setFocus();
        key(ed.get(), Qt::Key_Enter);
        keptTwo("keypad Enter in the node editor");
        // Space in the command line (empty) and in the node editor.
        pickTwo();
        line->setFocus();
        key(&main, Qt::Key_Space);
        keptTwo("Space in the command line");
        CHECK(line->text().isEmpty());
        pickTwo();
        ed->canvas()->setFocus();
        key(ed.get(), Qt::Key_Space);
        keptTwo("Space in the node editor");
        // A right click in the view without moving: finished, and the view's own Enter for that click is known.
        pickTwo();
        {
            QMouseEvent press(QEvent::MouseButtonPress, QPointF(100, 100), view->mapToGlobal(QPointF(100, 100)), Qt::RightButton, Qt::RightButton, Qt::NoModifier);
            QApplication::sendEvent(view, &press);
            QMouseEvent release(QEvent::MouseButtonRelease, QPointF(101, 100), view->mapToGlobal(QPointF(101, 100)), Qt::RightButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(view, &release);
        }
        keptTwo("a right click in the view");
        CHECK(ctl->takeRightClickEnd() && !ctl->takeRightClickEnd());
        // A right drag turns the view: picking goes on.
        pickTwo();
        {
            QMouseEvent press(QEvent::MouseButtonPress, QPointF(100, 100), view->mapToGlobal(QPointF(100, 100)), Qt::RightButton, Qt::RightButton, Qt::NoModifier);
            QApplication::sendEvent(view, &press);
            QMouseEvent move(QEvent::MouseMove, QPointF(140, 120), view->mapToGlobal(QPointF(140, 120)), Qt::NoButton, Qt::RightButton, Qt::NoModifier);
            QApplication::sendEvent(view, &move);
            QMouseEvent release(QEvent::MouseButtonRelease, QPointF(140, 120), view->mapToGlobal(QPointF(140, 120)), Qt::RightButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(view, &release);
        }
        CHECK(ctl->active());
        // The panel's Done (N) and Cancel while picking.
        ed->selectNodes({pick});
        QApplication::processEvents();
        QPushButton* done = nullptr;
        QPushButton* cancel = nullptr;
        for (auto* b : ed->findChildren<QPushButton*>(QStringLiteral("pickInView")))
            if (b->isVisible()) done = b;
        for (auto* b : ed->findChildren<QPushButton*>(QStringLiteral("pickCancel")))
            if (b->isVisible()) cancel = b;
        CHECK(done && cancel && done->text().contains(QStringLiteral("2")));
        if (done) done->click();
        keptTwo("the panel's Done");
        // Esc: the old picks kept (two), the ones added since gone.
        CHECK(ctl->start(pick));
        click(*ctl, at(8, 0));
        settle(*ed);
        CHECK(pickedOn(g, pick) == 3);
        line->setFocus();
        key(&main, Qt::Key_Escape);
        settle(*ed);
        CHECK(!ctl->active() && pk::readPicks(g.node(pick)->prop(pk::kPicksProp)).size() == 2 && pickedOn(g, pick) == 2);
        // Typed text keeps its spaces while picking; Enter still finishes.
        CHECK(ctl->start(pick));
        line->setText(QStringLiteral("ab"));
        line->setFocus();
        key(&main, Qt::Key_Space);
        if (!(ctl->active() && line->text() == QStringLiteral("ab ")))
            std::printf("  NPICK-2 Space in typed text: active %d, text '%s'\n", int(ctl->active()), qPrintable(line->text()));
        CHECK(ctl->active() && line->text() == QStringLiteral("ab "));
        key(&main, Qt::Key_Return);
        CHECK(!ctl->active());
        line->clear();
        qApp->removeEventFilter(filter);
        delete filter;
    }
    // Card NPICK-2: an empty input names the node that gave nothing.
    {
        const QPointF b0(0, 300), b1(300, 300);
        const NodeId empty = ed->addNode("geometry", &b0);
        const NodeId p2 = ed->addNode(pk::kPickKind, &b1);
        ed->edit(QStringLiteral("Link"), [&] { g.connect(empty, "Geometry", p2, pk::kInput); });
        settle(*ed);
        said.clear();
        CHECK(ctl->start(p2));
        CHECK(!said.isEmpty() && said.last().contains(QStringLiteral("gave 0 items")));
        ctl->cancel();
    }

    delete ctl;
    ed.reset();
}

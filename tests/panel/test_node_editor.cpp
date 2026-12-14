// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 21, nodes card (docs/commands/nodes.md): the NodeEditor window driven with the mouse and keys: a link drawn
// from an output to an input, a link pulled off its input, a loop refused, box selection, Delete and the graph's undo,
// the slider dragged on its node, a computed graph's preview, and the node library (filter, double-click, drop). Called from the panel tests' main
// (tests/test_layers_panel.cpp).
#include <QApplication>
#include <QGraphicsPathItem>
#include <QClipboard>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QDropEvent>
#include <cmath>
#include <cstdio>

#include "NodeCanvas.h"
#include "panel_wait.h"  // card 56A
#include "NodeEditor.h"
#include "NodeLibrary.h"
#include "NodeExtras.h"
#include "CodeEditor.h"
#include "core/nodes/ScriptNode.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/Subnet.h"  // batch 23
#include "core/nodes/Evaluator.h"     // card 37A
#include "core/nodes/GraphBuild.h"    // card 37A
#include "core/nodes/GraphMeasure.h"  // card 37A
#include "core/nodes/ModelRefs.h"     // card 37A

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QDir>
#include <QLineEdit>
#include <QTemporaryDir>
#include <QFile>
#include <QTimer>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextDocument>
#include <QToolButton>
#include <atomic>
#include <thread>

using namespace dn::nodes;

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_node_editor.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

void mouse(QWidget* w, QEvent::Type type, const QPointF& at, Qt::MouseButton button, Qt::MouseButtons held,
           Qt::KeyboardModifiers mods = Qt::NoModifier)
{
    QMouseEvent e(type, at, w->mapToGlobal(at), button, held, mods);
    QApplication::sendEvent(w, &e);
}

// A press at `from`, moves, and a release at `to`, in the canvas's viewport.
void drag(NodeCanvas* c, const QPointF& from, const QPointF& to)
{
    QWidget* vp = c->viewport();
    mouse(vp, QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
    for (int i = 1; i <= 6; ++i) mouse(vp, QEvent::MouseMove, from + (to - from) * (i / 6.0), Qt::NoButton, Qt::LeftButton);
    mouse(vp, QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton);
    QApplication::processEvents();
}

void settle(NodeEditorWindow& ed)
{
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < 30) QApplication::processEvents(QEventLoop::AllEvents, 10);
    panelwait::until([&] { return !ed.computing(); });  // card 56A: to the end of the computing, not 5 s of wall time
}

void key(QWidget* w, int k, Qt::KeyboardModifiers mods = Qt::NoModifier)
{
    QKeyEvent press(QEvent::KeyPress, k, mods);
    QApplication::sendEvent(w, &press);
    QKeyEvent release(QEvent::KeyRelease, k, mods);
    QApplication::sendEvent(w, &release);
    QApplication::processEvents();
}

// 2026-11-22 (the user: the script node's code box is too bare to write code in): a script node's own code window.
void codeWindowChecks(NodeEditorWindow& ed)
{
    const QPointF at(0, 2600);
    const NodeId js = ed.addNode("script.js", &at);
    ScriptSpec spec = scriptSpecOf(*ed.graph().node(js));
    spec.outputs = {{"a", Type::Number, false}};
    spec.code = "a = 1;";
    ed.edit(QString(), [&] { setScriptSpec(ed.graph(), js, spec); });
    settle(ed);
    openScriptWindow(&ed, js);
    QApplication::processEvents();
    QWidget* win = nullptr;
    for (QWidget* w : QApplication::topLevelWidgets())
        if (w->objectName() == QStringLiteral("scriptWindow") && w->isVisible()) win = w;
    CHECK(win != nullptr);
    if (!win) return;
    auto* code = win->findChild<CodeEditor*>(QStringLiteral("scriptWindowCode"));
    CHECK(code && code->toPlainText() == QStringLiteral("a = 1;"));
    if (!code) return;
    code->setFocus();
    // Return keeps the indent and adds one after '{'; Tab is four spaces; Shift+Tab takes them off.
    code->selectAll();
    code->insertPlainText(QStringLiteral("if (true) {"));
    key(code, Qt::Key_Return);
    CHECK(code->textCursor().block().text() == QStringLiteral("    "));
    code->insertPlainText(QStringLiteral("a = 2;"));
    key(code, Qt::Key_Return);
    CHECK(code->textCursor().block().text() == QStringLiteral("    "));
    {  // a closing brace typed on a line of its own goes back a step
        QKeyEvent press(QEvent::KeyPress, Qt::Key_BraceRight, Qt::NoModifier, QStringLiteral("}"));
        QApplication::sendEvent(code, &press);
    }
    CHECK(code->toPlainText() == QStringLiteral("if (true) {\n    a = 2;\n}"));
    // Cmd+/ comments the line out and back in.
    QTextCursor c(code->document()->findBlockByNumber(1));
    code->setTextCursor(c);
    key(code, Qt::Key_Slash, Qt::ControlModifier);
    CHECK(code->document()->findBlockByNumber(1).text() == QStringLiteral("    // a = 2;"));
    key(code, Qt::Key_Slash, Qt::ControlModifier);
    CHECK(code->document()->findBlockByNumber(1).text() == QStringLiteral("    a = 2;"));
    // Cmd+Return runs it: the node's code is the window's.
    key(code, Qt::Key_Return, Qt::ControlModifier);
    settle(ed);
    CHECK(scriptSpecOf(*ed.graph().node(js)).code == "if (true) {\n    a = 2;\n}");
    // A mistake: what the node says shows under the code (here the panel tests have no JavaScript engine, so that), and
    // an error naming a line marks it.
    code->setPlainText(QStringLiteral("a = 1;\nb = ;"));
    key(code, Qt::Key_Return, Qt::ControlModifier);
    settle(ed);
    auto* messages = win->findChild<QTextBrowser*>(QStringLiteral("scriptWindowMessages"));
    const NodeState* st = ed.graph().state(js);
    QElapsedTimer t;
    t.start();
    while (messages && st && !messages->toPlainText().contains(QString::fromStdString(st->error).left(20)) && t.elapsed() < 60000)  // card 56A: ends when it shows
        QApplication::processEvents(QEventLoop::AllEvents, 20);
    CHECK(st && !st->error.empty() && messages && messages->toPlainText().contains(QString::fromStdString(st->error).left(20)));
    CHECK(CodeEditor::lineOfError(QStringLiteral("line 7: NameError: name 'q' is not defined")) == 7);
    CHECK(CodeEditor::lineOfError(QStringLiteral("no line here")) == 0);
    code->setErrorLine(2, QStringLiteral("line 2: SyntaxError"));
    CHECK(code->errorLine() == 2);
    win->close();
    ed.edit(QString(), [&] { ed.graph().remove(js); });
    settle(ed);
}

// Batch 22 (card B): the canvas's own tools, each with the mouse or keys where a person would use them.
void canvasChecks(NodeEditorWindow& ed, NodeCanvas* canvas)
{
    Graph& g = ed.graph();
    // A clean slate.
    ed.edit(QStringLiteral("Clear"), [&] { g.clear(); });
    canvas->setSnap(false);
    canvas->setMinimapShown(true);
    canvas->resetTransform();
    canvas->centerOn(300, 200);
    QApplication::processEvents();
    auto view = [&](const QPointF& scene) { return QPointF(canvas->mapFromScene(scene)); };
    NodeQuickAdd* quick = canvas->quickAdd();
    CHECK(quick != nullptr);
    if (!quick) return;

    // 1. Tab opens the floating search at the mouse; typing and Enter adds the node there.
    mouse(canvas->viewport(), QEvent::MouseMove, view(QPointF(100, 100)), Qt::NoButton, Qt::NoButton);
    canvas->setFocus();
    key(canvas, Qt::Key_Tab);
    CHECK(quick->isVisible());
    quick->setText(QStringLiteral("slider"));
    CHECK(!quick->rows().isEmpty() && quick->rows().value(0) == u"slider");
    CHECK(!quick->rows().contains(QStringLiteral("reroute")));
    CHECK(quick->accept());
    CHECK(g.nodes().size() == 1 && g.nodes()[0].kind == "slider" && !quick->isVisible());
    const NodeId slider = g.nodes().empty() ? 0 : g.nodes()[0].id;
    // A Space tap opens it too; Escape closes it.
    canvas->setFocus();
    key(canvas, Qt::Key_Space);
    CHECK(quick->isVisible());
    quick->dismiss();
    CHECK(!quick->isVisible());

    // 2. A wire from the slider's output let go on empty canvas: the search lists only kinds that take a number, and the
    // one chosen comes linked.
    ed.edit({}, [&] { g.move(slider, 0, 0); });
    settle(ed);
    NodeItem* si = canvas->item(slider);
    CHECK(si != nullptr);
    if (!si) return;
    drag(canvas, view(si->portPos(false, 0)), view(QPointF(400, 60)));
    CHECK(quick->isVisible());
    const QStringList fit = quick->rows();
    CHECK(fit.contains(QStringLiteral("expression")) && fit.contains(QStringLiteral("point")));
    CHECK(!fit.contains(QStringLiteral("model.pick")));  // takes nothing
    quick->setText(QStringLiteral("Expression"));
    CHECK(quick->accept());
    settle(ed);
    NodeId expr = 0;
    for (const Node& n : g.nodes())
        if (n.kind == "expression") expr = n.id;
    CHECK(expr && g.links().size() == 1 && g.links()[0].from == slider && g.links()[0].to == expr && g.links()[0].in == "x");
    CHECK(ed.undo() && g.nodes().size() == 1 && g.links().empty());  // one undo step: node and link
    CHECK(ed.redo() && g.links().size() == 1);
    // Type-aware: from a Point input, only kinds giving something that fits a point.
    const QPointF pp(0, 300);
    const NodeId plane = ed.addNode("plane", &pp);
    settle(ed);
    if (NodeItem* pi = canvas->item(plane)) {
        drag(canvas, view(pi->portPos(true, 0)), view(QPointF(-300, 320)));
        const QStringList give = quick->rows();
        CHECK(give.contains(QStringLiteral("point")) && !give.contains(QStringLiteral("list.length")));
        quick->dismiss();
    }
    CHECK(NodeCanvas::typesFit(Type::Number, Type::Text) && NodeCanvas::typesFit(Type::Point, Type::Vector) &&
          !NodeCanvas::typesFit(Type::Integer, Type::Point) && NodeCanvas::typesFit(Type::Text, Type::Point));

    // 3. Copy and paste (Cmd+C / Cmd+V) carry the links and values among the copied nodes; Cut and Duplicate are one step.
    ed.edit({}, [&] { g.setValue(slider, "Value", {Value::number(7)}); });
    settle(ed);
    ed.selectNodes({slider, expr});
    key(canvas, Qt::Key_C, Qt::ControlModifier);
    const QString clip = QApplication::clipboard()->text();
    CHECK(clip.contains(u"dnurbs-nodes") && clip.contains(u"\"links\""));
    const size_t n0 = g.nodes().size(), l0 = g.links().size();
    const QPointF pasteAt(600, 400);
    const std::vector<NodeId> pasted = canvas->paste(clip, &pasteAt);
    CHECK(pasted.size() == 2 && g.nodes().size() == n0 + 2 && g.links().size() == l0 + 1);
    if (pasted.size() == 2) {
        const Node* a = g.node(pasted[0]);
        CHECK(a && a->x == 600 && a->y == 400 && ed.selectedNodes().size() == 2);
        const Data v = g.inputData(pasted[0], "Value");
        CHECK(!v.empty() && v[0].asNumber() && *v[0].asNumber() == 7);
    }
    CHECK(ed.undo() && g.nodes().size() == n0);
    key(canvas, Qt::Key_V, Qt::ControlModifier);  // at the mouse, or beside the copied ones
    CHECK(g.nodes().size() == n0 + 2 && g.links().size() == l0 + 1);
    key(canvas, Qt::Key_D, Qt::ControlModifier);
    CHECK(g.nodes().size() == n0 + 4 && g.links().size() == l0 + 2);
    key(canvas, Qt::Key_X, Qt::ControlModifier);
    CHECK(g.nodes().size() == n0 + 2 && QApplication::clipboard()->text().contains(u"expression"));
    CHECK(ed.undo() && g.nodes().size() == n0 + 4);
    CHECK(ed.undo() && ed.undo() && g.nodes().size() == n0);

    // 4. Reroute: a double click on a wire puts a dot on it; data passes through.
    settle(ed);
    canvas->sync();
    QApplication::processEvents();
    {
        const Link l = g.links()[0];
        const QPointF a = canvas->item(l.from)->portPos(false, 0), b = canvas->item(l.to)->portPos(true, 1);
        const QPointF mid = (a + b) / 2;
        const QPointF v = view(mid);
        mouse(canvas->viewport(), QEvent::MouseButtonPress, v, Qt::LeftButton, Qt::LeftButton);
        mouse(canvas->viewport(), QEvent::MouseButtonRelease, v, Qt::LeftButton, Qt::NoButton);
        mouse(canvas->viewport(), QEvent::MouseButtonDblClick, v, Qt::LeftButton, Qt::LeftButton);
        mouse(canvas->viewport(), QEvent::MouseButtonRelease, v, Qt::LeftButton, Qt::NoButton);
        QApplication::processEvents();
    }
    NodeId rr = 0;
    for (const Node& n : g.nodes())
        if (n.kind == "reroute") rr = n.id;
    CHECK(rr && g.linkInto(rr, "In") && g.linkInto(expr, "x") && g.linkInto(expr, "x")->from == rr);
    settle(ed);
    const NodeState* es = g.state(expr);
    CHECK(es && !es->outputs.empty() && es->outputs[0].size() == 1 && *es->outputs[0][0].asNumber() == 7);
    CHECK(canvas->outputType(rr, "Out") == Type::Number);
    // An Alt-click on a wire adds one too.
    if (const auto l = g.linkInto(expr, "x")) {
        const QPointF a = canvas->item(l->from)->portPos(false, 0), b = canvas->item(l->to)->portPos(true, 1);
        mouse(canvas->viewport(), QEvent::MouseButtonPress, view((a + b) / 2), Qt::LeftButton, Qt::LeftButton, Qt::AltModifier);
        mouse(canvas->viewport(), QEvent::MouseButtonRelease, view((a + b) / 2), Qt::LeftButton, Qt::NoButton, Qt::AltModifier);
        QApplication::processEvents();
        int reroutes = 0;
        for (const Node& n : g.nodes()) reroutes += n.kind == "reroute";
        CHECK(reroutes == 2);
        CHECK(ed.undo());
    }

    // 11. Hover tips: a wire tells its data, a port its type and value.
    if (const auto l = g.linkInto(expr, "x")) {
        const QString tip = canvas->linkTip(*l);
        CHECK(tip.contains(NodeEditorWindow::nodeWord("Number")) && tip.contains(u'7'));
    }
    CHECK(canvas->portTip(slider, true, 0).contains(NodeEditorWindow::nodeWord("Min")));
    CHECK(canvas->portTip(expr, false, 0).contains(u'7'));
    // 12. Wires coloured by type; the legend lists every colour.
    CHECK(NodeCanvas::typeColour(Type::Number) != NodeCanvas::typeColour(Type::Geometry));
    CHECK(NodeCanvas::legendHtml().contains(NodeCanvas::typeColour(Type::Point).name()));

    // 10. Bypass (B): the node is not run; its first matching input passes through.
    ed.selectNodes({expr});
    canvas->setFocus();
    key(canvas, Qt::Key_B);
    CHECK(g.node(expr)->bypass);
    settle(ed);
    es = g.state(expr);
    // Expression's first Number-matching input is x (its Expression input is text): 7 passes.
    CHECK(es && es->error.empty() && es->outputs.size() == 1 && es->outputs[0].size() == 1 && *es->outputs[0][0].asNumber() == 7);
    ed.edit({}, [&] { g.setValue(expr, "Expression", {Value::text("x*3")}); });
    settle(ed);
    CHECK(*g.state(expr)->outputs[0][0].asNumber() == 7);  // still passing through
    key(canvas, Qt::Key_B);
    settle(ed);
    CHECK(!g.node(expr)->bypass && *g.state(expr)->outputs[0][0].asNumber() == 21);

    // 9. Collapse: a double click on the title bar folds the node to it; its links end on the bar's ends.
    canvas->sync();
    QApplication::processEvents();
    if (NodeItem* ei = canvas->item(expr)) {
        const double tall = ei->size().height();
        const QPointF title = view(ei->pos() + QPointF(60, 12));
        mouse(canvas->viewport(), QEvent::MouseButtonPress, title, Qt::LeftButton, Qt::LeftButton);
        mouse(canvas->viewport(), QEvent::MouseButtonRelease, title, Qt::LeftButton, Qt::NoButton);
        mouse(canvas->viewport(), QEvent::MouseButtonDblClick, title, Qt::LeftButton, Qt::LeftButton);
        mouse(canvas->viewport(), QEvent::MouseButtonRelease, title, Qt::LeftButton, Qt::NoButton);
        QApplication::processEvents();
        CHECK(g.node(expr)->collapsed && ei->size().height() < tall && ei->size().height() == NodeItem::kHead);
        CHECK(ei->portPos(true, 3) == ei->portPos(true, 0));  // stacked
        canvas->setCollapsed({expr}, false);
        CHECK(!g.node(expr)->collapsed && ei->size().height() == tall);
    }

    // 5. Comment frames: colour, title, note; saved and read back; dragging the frame moves its nodes.
    const int frame = canvas->frameNodes({slider, expr}, QStringLiteral("Radius"), QStringLiteral("Drives the circle"), 0xd8b13a, 16);
    CHECK(frame > 0 && g.groups().size() == 1);
    if (!g.groups().empty()) {
        const Group& gr = g.groups()[0];
        CHECK(gr.colour == 0xd8b13a && gr.note == "Drives the circle" && gr.titleSize == 16);
        Graph back;
        CHECK(readGraph(writeGraph(g), back) && back.groups().size() == 1 && back.groups()[0].colour == 0xd8b13a &&
              back.groups()[0].note == "Drives the circle" && back.groups()[0].titleSize == 16);
    }
    canvas->sync();
    QApplication::processEvents();
    {
        const double sx = g.node(slider)->x, ex = g.node(expr)->x;
        // The frame's header lies above its top node.
        const QPointF header = view(QPointF(g.node(slider)->x + 20, std::min(g.node(slider)->y, g.node(expr)->y) - 20));
        drag(canvas, header, header + QPointF(48, 0));
        QApplication::processEvents();
        CHECK(g.node(slider)->x == sx + 48 && g.node(expr)->x == ex + 48);
    }

    // 7. Arranging: align left, spread, tidy by data flow; one undo step each.
    ed.edit({}, [&] {
        g.move(slider, 37, 0);
        g.move(expr, 5, 300);
    });
    ed.selectNodes({slider, expr});
    key(canvas, Qt::Key_Left, Qt::ControlModifier | Qt::AltModifier);
    CHECK(g.node(slider)->x == 5 && g.node(expr)->x == 5);
    CHECK(ed.undo() && g.node(slider)->x == 37);
    key(canvas, Qt::Key_L);
    CHECK(g.node(expr)->x > g.node(slider)->x + NodeItem::kWidth - 1);  // the slider feeds the expression: left of it
    CHECK(canvas->arrange(NodeCanvas::Arrange::Top, {slider, expr}) && g.node(slider)->y == g.node(expr)->y);

    // 8. Snap to grid: a node dragged by hand lands on the dot grid.
    canvas->setSnap(true);
    canvas->sync();
    QApplication::processEvents();
    if (NodeItem* si2 = canvas->item(slider)) {
        const QPointF t = view(si2->pos() + QPointF(60, 12));
        drag(canvas, t, t + QPointF(37, 29));
        const Node* n = g.node(slider);
        CHECK(std::fmod(n->x, NodeCanvas::kGrid) == 0 && std::fmod(n->y, NodeCanvas::kGrid) == 0);
    }
    canvas->setSnap(false);

    // 6. The minimap: a click in it brings that part of the graph into view.
    canvas->setMinimapShown(true);
    canvas->resetTransform();
    canvas->centerOn(3000, 3000);
    QApplication::processEvents();
    const QRectF mini = canvas->minimapRect();
    CHECK(mini.width() > 60);
    mouse(canvas->viewport(), QEvent::MouseButtonPress, mini.center(), Qt::LeftButton, Qt::LeftButton);
    mouse(canvas->viewport(), QEvent::MouseButtonRelease, mini.center(), Qt::LeftButton, Qt::NoButton);
    {
        const QPointF c = canvas->viewCentre();
        CHECK(std::abs(c.x() - 3000) > 1000);  // went to the graph
    }
    key(canvas, Qt::Key_M);
    CHECK(!canvas->minimapShown());
    key(canvas, Qt::Key_M);
    CHECK(canvas->minimapShown());

    // 13. F frames the selection, Shift+F all, Home zoom 1.
    canvas->scale(0.3, 0.3);
    ed.selectNodes({slider});
    key(canvas, Qt::Key_F);
    CHECK(canvas->mapToScene(canvas->viewport()->rect()).boundingRect().contains(canvas->item(slider)->sceneBoundingRect()));
    key(canvas, Qt::Key_Home);
    CHECK(std::abs(canvas->transform().m11() - 1) < 1e-9);
    key(canvas, Qt::Key_F, Qt::ShiftModifier);
    for (const Node& n : g.nodes())
        if (NodeItem* it = canvas->item(n.id))
            CHECK(canvas->mapToScene(canvas->viewport()->rect()).boundingRect().contains(it->sceneBoundingRect()));

    // 14. A node being dragged takes its links with it at once, not only when let go (the user, 2026-11-19).
    key(canvas, Qt::Key_Home);
    std::optional<Link> into;  // a link into an ordinary node (not a reroute dot), grabbed by its title band
    for (const Link& k : g.links())
        if (!into && g.node(k.to) && g.node(k.to)->kind != "reroute") into = k;
    if (into) {
        const Link l = *into;
        NodeItem* to = canvas->item(l.to);
        const NodeKind* kt = g.kindOf(l.to);
        CHECK(to && kt);
        if (to && kt) {
            canvas->centerOn(to->sceneBoundingRect().center());
            QApplication::processEvents();
            const QPointF grab = to->mapToScene(QPointF(30, 8));  // its title band
            mouse(canvas->viewport(), QEvent::MouseButtonPress, view(grab), Qt::LeftButton, Qt::LeftButton);
            for (int i = 1; i <= 4; ++i)
                mouse(canvas->viewport(), QEvent::MouseMove, view(grab + QPointF(10 * i, 15 * i)), Qt::NoButton, Qt::LeftButton);
            const QPointF port = to->portPos(true, kt->inputIndex(l.in));
            bool follows = false;
            for (QGraphicsItem* it : canvas->scene()->items())
                if (auto* path = dynamic_cast<QGraphicsPathItem*>(it); path && path->zValue() == -1 && !path->path().isEmpty())
                    follows = follows || QLineF(path->path().currentPosition(), port).length() < 1e-6;
            CHECK(follows);  // still held: the link already ends at the moved port
            mouse(canvas->viewport(), QEvent::MouseButtonRelease, view(grab + QPointF(40, 60)), Qt::LeftButton, Qt::NoButton);
            QApplication::processEvents();
        }
        // Cmd+Z on the canvas undoes the graph (the move just made), Shift+Cmd+Z makes it again.
        settle(ed);
        const QPointF moved = to ? to->pos() : QPointF();
        key(canvas, Qt::Key_Z, Qt::ControlModifier);
        settle(ed);
        canvas->sync();
        CHECK(to && canvas->item(l.to) && canvas->item(l.to)->pos() != moved);
        key(canvas, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
        CHECK(canvas->item(l.to) && canvas->item(l.to)->pos() == moved);
    }
}

// Batch 23 (card G): subnets with the keys and the mouse, the value fields on nodes, background computing and Stop,
// saving a subnet as a node of My Nodes (in a folder of the test's own).
double numberOut(const Graph& g, NodeId id, size_t o = 0, size_t i = 0)
{
    const NodeState* s = g.state(id);
    if (!s || o >= s->outputs.size() || i >= s->outputs[o].size()) return NAN;
    const auto c = convert(s->outputs[o][i], Type::Number);
    return c ? *c->asNumber() : NAN;
}

double numberIn(const Graph& g, NodeId id, const char* port)
{
    const Data d = g.inputData(id, port);
    const auto c = d.empty() ? std::nullopt : convert(d[0], Type::Number);
    return c ? *c->asNumber() : NAN;
}

void editorGChecks(NodeEditorWindow& ed, NodeCanvas* canvas)
{
    ed.exitSubnet(100);
    ed.edit(QStringLiteral("Clear"), [&] { ed.graph().clear(); });
    canvas->setMinimapShown(false);
    canvas->resetTransform();
    canvas->centerOn(300, 200);
    QApplication::processEvents();
    auto view = [&](const QPointF& scene) { return QPointF(canvas->mapFromScene(scene)); };

    // ---- the value fields: click a Number's field, type, Enter; the side panel shows the same.
    const QPointF pa(0, 0), pb(260, 0), pc(520, 0);
    const NodeId num = ed.addNode("number", &pa);
    settle(ed);
    NodeItem* ni = canvas->item(num);
    CHECK(ni && ni->hasInlineField(0));
    if (!ni) return;
    const QPointF field = view(ni->mapToScene(ni->inlineField(0)->center()));
    QWidget* vp = canvas->viewport();
    mouse(vp, QEvent::MouseButtonPress, field, Qt::LeftButton, Qt::LeftButton);
    mouse(vp, QEvent::MouseButtonRelease, field, Qt::LeftButton, Qt::NoButton);
    QApplication::processEvents();
    QApplication::processEvents();
    CHECK(canvas->inlineEditor() != nullptr);
    if (QLineEdit* e = canvas->inlineEditor()) {
        e->setText(QStringLiteral("7"));
        emit e->returnPressed();
        QApplication::processEvents();
    }
    CHECK(!canvas->inlineEditor());
    CHECK(numberIn(ed.graph(), num, "Value") == 7);
    settle(ed);
    ed.selectNodes({num});
    QApplication::processEvents();
    QLineEdit* panelValue = nullptr;  // the side panel's field (an old panel may wait to be deleted, hidden)
    for (QLineEdit* e : ed.findChildren<QLineEdit*>(QStringLiteral("Value")))
        if (e->isVisible()) panelValue = e;
    CHECK(panelValue && panelValue->text() == u"7");
    // Dragged 30 pixels right: 0.1 a pixel for 1-9 (7 -> 10); with Shift 0.01 a pixel; one undo step for a drag.
    auto scrub = [&](NodeId id, int input, int dx, bool fine) {
        NodeItem* it = canvas->item(id);
        const QPointF at = view(it->mapToScene(it->inlineField(input)->center()));
        const Qt::KeyboardModifiers m = fine ? Qt::ShiftModifier : Qt::NoModifier;
        mouse(vp, QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::LeftButton, m);
        for (int i = 1; i <= 6; ++i) mouse(vp, QEvent::MouseMove, at + QPointF(dx * i / 6.0, 0), Qt::NoButton, Qt::LeftButton, m);
        mouse(vp, QEvent::MouseButtonRelease, at + QPointF(dx, 0), Qt::LeftButton, Qt::NoButton, m);
        QApplication::processEvents();
    };
    scrub(num, 0, 30, false);
    CHECK(std::abs(numberIn(ed.graph(), num, "Value") - 10) < 1e-9);
    CHECK(panelValue && panelValue->text() == u"10");  // the panel kept up, in place
    scrub(num, 0, 30, true);
    CHECK(std::abs(numberIn(ed.graph(), num, "Value") - 13) < 1e-9);  // 10-99: 1 a pixel, Shift 0.1 -> +3
    CHECK(!canvas->inlineEditor());  // a drag does not open the field
    ed.undo();
    CHECK(std::abs(numberIn(ed.graph(), num, "Value") - 10) < 1e-9);
    // An integer: 6 pixels a step.
    const NodeId integer = ed.addNode("integer", &pb);
    settle(ed);
    scrub(integer, 0, 31, false);
    CHECK(numberIn(ed.graph(), integer, "Value") == 5);
    // A yes/no is ticked with a click.
    const NodeId yes = ed.addNode("boolean", &pc);
    settle(ed);
    if (NodeItem* yi = canvas->item(yes)) {
        const QPointF at = view(yi->mapToScene(yi->inlineField(0)->center()));
        mouse(vp, QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::LeftButton);
        mouse(vp, QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton);
        QApplication::processEvents();
        const Data d = ed.graph().inputData(yes, "Value");
        CHECK(!d.empty() && d[0].asBoolean() && *d[0].asBoolean());
    }
    // A linked input has no field.
    const QPointF pd(260, 200);
    const NodeId x2 = ed.addNode("expression", &pd);
    ed.edit(QStringLiteral("Connect"), [&] { ed.graph().connect(num, "Value", x2, "x"); });
    settle(ed);
    CHECK(canvas->item(x2) && !canvas->item(x2)->hasInlineField(1) && canvas->item(x2)->hasInlineField(0));
    // A slider dragged with Shift moves a tenth as far.
    const QPointF pe(0, 300);
    const NodeId sl = ed.addNode("slider", &pe);
    settle(ed);
    if (NodeItem* si = canvas->item(sl)) {
        const double barY = NodeItem::kHead + 3 * NodeItem::kRow + 13;  // the bar under the three rows
        const QPointF knob = view(si->mapToScene(QPointF(12 + (NodeItem::kWidth - 24) * 0.5, barY)));
        const QPointF to = knob + QPointF(canvas->transform().m11() * (NodeItem::kWidth - 24) * 0.5, 0);
        mouse(vp, QEvent::MouseButtonPress, knob, Qt::LeftButton, Qt::LeftButton, Qt::ShiftModifier);
        for (int i = 1; i <= 4; ++i) mouse(vp, QEvent::MouseMove, knob + (to - knob) * (i / 4.0), Qt::NoButton, Qt::LeftButton, Qt::ShiftModifier);
        mouse(vp, QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton, Qt::ShiftModifier);
        QApplication::processEvents();
        const double v = numberIn(ed.graph(), sl, "Value");
        CHECK(v > 5.2 && v < 5.8);  // half the bar with Shift: 5 + 0.5
    }

    // ---- subnets: three nodes, Cmd+Shift+G, in with a double click, out with U, explode, undo.
    ed.edit(QStringLiteral("Clear"), [&] { ed.graph().clear(); });
    const QPointF q0(0, 0), q1(260, 0), q2(520, 0), q3(780, 0);
    const NodeId src = ed.addNode("number", &q0);
    const NodeId a = ed.addNode("expression", &q1);
    const NodeId b = ed.addNode("expression", &q2);
    const NodeId c = ed.addNode("expression", &q3);
    ed.edit(QStringLiteral("Wire"), [&] {
        Graph& g = ed.graph();
        g.setValue(src, "Value", {Value::number(3)});
        g.setValue(a, "Expression", {Value::text("x*2")});
        g.setValue(b, "Expression", {Value::text("x+1")});
        g.connect(src, "Value", a, "x");
        g.connect(a, "Result", b, "x");
        g.connect(b, "Result", c, "x");
    });
    settle(ed);
    CHECK(numberOut(ed.graph(), c) == 7);
    ed.selectNodes({a, b});
    canvas->setFocus();
    key(canvas, Qt::Key_G, Qt::ControlModifier | Qt::ShiftModifier);
    settle(ed);
    NodeId sub = 0;
    for (const Node& n : ed.graph().nodes())
        if (isSubnetNode(n)) sub = n.id;
    CHECK(sub && ed.graph().nodes().size() == 3);
    CHECK(numberOut(ed.graph(), c) == 7);
    CHECK(ed.graph().groups().empty());  // Cmd+Shift+G is not Cmd+G's comment frame
    if (NodeItem* si = canvas->item(sub)) {
        const QPointF body = view(si->mapToScene(QPointF(NodeItem::kWidth / 2, si->boundingRect().bottom() - 14)));
        mouse(vp, QEvent::MouseButtonPress, body, Qt::LeftButton, Qt::LeftButton);
        mouse(vp, QEvent::MouseButtonRelease, body, Qt::LeftButton, Qt::NoButton);
        mouse(vp, QEvent::MouseButtonDblClick, body, Qt::LeftButton, Qt::LeftButton);
        mouse(vp, QEvent::MouseButtonRelease, body, Qt::LeftButton, Qt::NoButton);
        QApplication::processEvents();
        QApplication::processEvents();
    }
    CHECK(ed.subnetDepth() == 1);
    CHECK(ed.subnetPath().size() == 2);
    CHECK(ed.graph().nodes().size() == 4);  // a, b, a Subnet Input, a Subnet Output
    settle(ed);
    QApplication::processEvents();
    CHECK(numberOut(ed.graph(), b) == 7);  // the results inside are shown
    // Change inside: a becomes x*3; outside follows.
    ed.edit(QStringLiteral("Set Value"), [&] { ed.graph().setValue(a, "Expression", {Value::text("x*3")}); });
    settle(ed);
    key(canvas, Qt::Key_U);
    CHECK(ed.subnetDepth() == 0);
    settle(ed);
    CHECK(numberOut(ed.graph(), c) == 10);
    // Undo inside-change, then explode with Cmd+Shift+E.
    ed.undo();
    settle(ed);
    CHECK(numberOut(ed.graph(), c) == 7);
    ed.selectNodes({sub});
    key(canvas, Qt::Key_E, Qt::ControlModifier | Qt::ShiftModifier);
    settle(ed);
    CHECK(ed.graph().nodes().size() == 4 && !ed.graph().node(sub));
    CHECK(numberOut(ed.graph(), c) == 7);
    ed.undo();
    CHECK(ed.graph().node(sub) != nullptr);
    // The bar's top button comes back from two levels down.
    const NodeId inner = ed.makeSubnet({sub}, QStringLiteral("Outer"));
    CHECK(inner && ed.enterSubnet(inner) && ed.enterSubnet(sub) && ed.subnetDepth() == 2);
    if (auto* top = ed.findChild<QToolButton*>(QStringLiteral("crumb0"))) top->click();
    CHECK(ed.subnetDepth() == 0);
    settle(ed);
    CHECK(numberOut(ed.graph(), c) == 7);

    // ---- My Nodes: saved into a folder of this test's own; two uses follow a change.
    QTemporaryDir settings;
    const QByteArray before = qgetenv("DNURBS_SETTINGS_DIR");
    qputenv("DNURBS_SETTINGS_DIR", settings.path().toUtf8());
    NodeEditorWindow::AssetInfo info;
    info.name = QStringLiteral("Panel Test Node");
    info.category = QStringLiteral("Tests");
    info.description = QStringLiteral("made by the panel tests");
    info.colour = 0x8a5cc4;
    QString error;
    const std::vector<NodeId> back = ed.explodeSubnet(inner);  // the subnet comes back with an id of its own
    CHECK(back.size() == 1);
    sub = back.empty() ? 0 : back[0];
    settle(ed);
    const QString assetKey = ed.saveAsAsset(sub, info, true, &error);
    CHECK(assetKey == u"user:My Nodes/Panel_Test_Node");
    CHECK(QFile::exists(QDir(settings.path()).filePath(QStringLiteral("nodes/Panel_Test_Node.dnnode"))));
    CHECK(ed.graph().node(sub) && ed.graph().node(sub)->kind == assetKey.toStdString());
    const QPointF q4(780, 240);
    const NodeId second = ed.placeNode(assetKey.toStdString(), &q4);
    const NodeId c2 = ed.addNode("expression", nullptr);
    ed.edit(QStringLiteral("Wire"), [&] {
        ed.graph().connect(src, "Value", second, "x");
        ed.graph().connect(second, "Result", c2, "x");
    });
    settle(ed);
    CHECK(numberOut(ed.graph(), c) == 7 && numberOut(ed.graph(), c2) == 7);
    CHECK(ed.library()->visibleRows().join(u'|').contains(u"My Nodes"));
    // Unlock the first, change it, save again under the same name: both follow (version 2).
    CHECK(ed.unlockAsset(sub));
    CHECK(ed.enterSubnet(sub));
    ed.edit(QStringLiteral("Set Value"), [&] { ed.graph().setValue(a, "Expression", {Value::text("x*10")}); });
    ed.exitSubnet(1);
    info.version = 0;
    CHECK(ed.saveAsAsset(sub, info, true, &error) == assetKey);
    settle(ed);
    CHECK(numberOut(ed.graph(), c) == 31 && numberOut(ed.graph(), c2) == 31);
    CHECK(assetOf(assetKey.toStdString()) && assetOf(assetKey.toStdString())->version == 2);
    // A saved node's inside is looked at, not changed.
    CHECK(ed.enterSubnet(second) && ed.viewReadOnly());
    CHECK(!ed.edit(QStringLiteral("Set Value"), [&] { ed.graph().setValue(a, "Expression", {Value::text("x")}); }));
    ed.exitSubnet(1);
    if (before.isEmpty()) qunsetenv("DNURBS_SETTINGS_DIR");
    else qputenv("DNURBS_SETTINGS_DIR", before);

    // ---- background computing: a slow node (a test kind) leaves the window free; Stop stops it.
    static std::atomic<int> slowRuns{0};
    static std::thread::id mainSeen;
    NodeKind slow;
    slow.key = "test.slow";
    slow.name = "Slow";
    slow.category = "Math";
    Port in;
    in.name = "x";
    in.type = Type::Number;
    in.defaults = {Value::number(1)};
    slow.inputs = {in};
    Port out;
    out.name = "y";
    out.type = Type::Number;
    slow.outputs = {out};
    slow.run = [](RunArgs& r, std::string& error) {
        ++slowRuns;
        for (int i = 0; i < 300; ++i) {  // three seconds unless stopped
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            if (r.ctx.progress && !r.ctx.progress("slow", i / 300.0)) return error = "Stopped.", false;
        }
        r.out[0].push_back(r.in[0][0]);
        return true;
    };
    registerKind(slow);
    NodeKind main = slow;
    main.key = "test.main";
    main.mainThread = true;
    main.run = [](RunArgs& r, std::string&) {
        mainSeen = std::this_thread::get_id();
        r.out[0].push_back(r.in[0][0]);
        return true;
    };
    registerKind(main);
    ed.edit(QStringLiteral("Clear"), [&] { ed.graph().clear(); });
    const NodeId m = ed.addNode("test.main", &q0);
    settle(ed);
    CHECK(mainSeen == std::this_thread::get_id());
    CHECK(numberOut(ed.graph(), m) == 1);
    const NodeId sn = ed.addNode("test.slow", &q1);
    int ticks = 0;
    QTimer beat;
    QObject::connect(&beat, &QTimer::timeout, [&] { ++ticks; });
    beat.start(20);
    // Card 56A: waits for the beats themselves (eight of them), not for 400 ms of wall time: on a loaded machine a
    // timer of 20 ms beats less often, but the slow node (3 s of sleeps) is still running when the eighth comes.
    const panelwait::Result beats = panelwait::until([&] { return ticks >= 8; }, [&] { return ed.computing(); });
    CHECK(beats.done && ed.computing());
    CHECK(ticks >= 8);  // the window's own timer kept beating while the node ran
    QApplication::processEvents(QEventLoop::AllEvents, 50);  // the node's progress reported at least once
    CHECK(ed.computeProgress() > 0 && ed.computeProgress() < 1);
    // Moving a node while it computes does not start it again.
    const int runsBefore = slowRuns;
    ed.edit(QStringLiteral("Move"), [&] { ed.graph().move(m, 40, 40); });
    QApplication::processEvents();
    CHECK(slowRuns == runsBefore);
    ed.stopComputing();
    // Card 56A: Stop is checked by what it does (the node marked stopped, not run to its end), not by 500 ms.
    const panelwait::Result stopped = panelwait::until([&] { return !ed.computing(); });
    CHECK(stopped.done && !ed.computing());
    const NodeState* st = ed.graph().state(sn);
    CHECK(st && st->dirty && st->stopped);
    // Changing it goes on; a change while it computes starts it again with the new value.
    ed.edit(QStringLiteral("Set Value"), [&] { ed.graph().setValue(sn, "x", {Value::number(2)}); });
    QApplication::processEvents(QEventLoop::AllEvents, 50);
    ed.edit(QStringLiteral("Set Value"), [&] { ed.graph().setValue(sn, "x", {Value::number(5)}); });
    CHECK(panelwait::until([&] { return !ed.computing(); }).done);  // card 56A: the 3 s node's end, however long the machine takes
    CHECK(numberOut(ed.graph(), sn) == 5);
    ed.edit(QStringLiteral("Clear"), [&] { ed.graph().clear(); });
    settle(ed);
}
}  // namespace

// Batch 28 card D (docs/commands/mcp_ai_followups.md, rows 12, 13, 13b): a number field's arrows step it (held, they
// repeat); a Number node set to Integer; branches shown in the results; Use Selected first in Pick from Model's panel.
void batch28Checks(NodeEditorWindow& ed, NodeCanvas* canvas)
{
    ed.exitSubnet(100);
    ed.edit(QStringLiteral("Clear"), [&] { ed.graph().clear(); });
    canvas->setMinimapShown(false);
    canvas->resetTransform();
    canvas->centerOn(300, 200);
    QApplication::processEvents();
    QWidget* vp = canvas->viewport();
    auto view = [&](const QPointF& scene) { return QPointF(canvas->mapFromScene(scene)); };
    // The arrow at one end of an input's field (item coordinates to the viewport).
    auto arrow = [&](NodeId id, int input, int dir) {
        NodeItem* it = canvas->item(id);
        const QRectF f = *it->inlineField(input);
        return view(it->mapToScene(QPointF(dir < 0 ? f.left() + 4 : f.right() - 4, f.center().y())));
    };
    auto click = [&](const QPointF& at, Qt::KeyboardModifiers m = Qt::NoModifier) {
        mouse(vp, QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::LeftButton, m);
        mouse(vp, QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton, m);
        QApplication::processEvents();
    };

    // ---- row 12: the arrows. 7 + 0.1 (1-9), Shift + 0.01; 10 - 1 = 9 (going down from 10 the step is 1, then 0.1).
    const QPointF pa(0, 0), pb(260, 0), pc(0, 200), pd(260, 200);
    const NodeId num = ed.addNode("number", &pa);
    ed.edit(QStringLiteral("Set"), [&] { ed.graph().setValue(num, "Value", {Value::number(7)}); });
    settle(ed);
    CHECK(canvas->item(num) && canvas->item(num)->hasInlineField(0));
    if (!canvas->item(num)) return;
    click(arrow(num, 0, 1));
    CHECK(std::abs(numberIn(ed.graph(), num, "Value") - 7.1) < 1e-9);
    CHECK(!canvas->inlineEditor());  // an arrow does not open the field to type in
    click(arrow(num, 0, -1));
    click(arrow(num, 0, -1));
    CHECK(std::abs(numberIn(ed.graph(), num, "Value") - 6.9) < 1e-9);
    click(arrow(num, 0, 1), Qt::ShiftModifier);
    CHECK(std::abs(numberIn(ed.graph(), num, "Value") - 6.91) < 1e-9);
    ed.undo();  // one undo step per click
    CHECK(std::abs(numberIn(ed.graph(), num, "Value") - 6.9) < 1e-9);
    ed.edit(QStringLiteral("Set"), [&] { ed.graph().setValue(num, "Value", {Value::number(10)}); });
    click(arrow(num, 0, -1));
    CHECK(std::abs(numberIn(ed.graph(), num, "Value") - 9) < 1e-9);
    click(arrow(num, 0, -1));
    CHECK(std::abs(numberIn(ed.graph(), num, "Value") - 8.9) < 1e-9);
    ed.edit(QStringLiteral("Set"), [&] { ed.graph().setValue(num, "Value", {Value::number(25)}); });
    click(arrow(num, 0, 1));
    CHECK(std::abs(numberIn(ed.graph(), num, "Value") - 26) < 1e-9);  // 10-99: steps of 1
    // Held: it goes on stepping (after a short wait), and the hold is one undo step.
    {
        const QPointF at = arrow(num, 0, 1);
        mouse(vp, QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::LeftButton);
        QElapsedTimer t;
        t.start();
        // Card 56A: held until it has stepped four more times (a loaded machine's timer beats less often), not 900 ms.
        while (numberIn(ed.graph(), num, "Value") < 30 && t.elapsed() < 60000) QApplication::processEvents(QEventLoop::AllEvents, 10);
        mouse(vp, QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton);
        QApplication::processEvents();
        const double held = numberIn(ed.graph(), num, "Value");
        CHECK(held >= 30);  // 26 + 1 at the press, then more every 70 ms after 400 ms
        // It stopped when let go.
        t.restart();
        while (t.elapsed() < 300) QApplication::processEvents(QEventLoop::AllEvents, 10);
        CHECK(numberIn(ed.graph(), num, "Value") == held);
        ed.undo();
        CHECK(std::abs(numberIn(ed.graph(), num, "Value") - 26) < 1e-9);
    }
    // The middle still opens the field to type in.
    {
        NodeItem* it = canvas->item(num);
        click(view(it->mapToScene(it->inlineField(0)->center())));
        QApplication::processEvents();
        CHECK(canvas->inlineEditor() != nullptr);
        canvas->closeInlineEditor();
    }
    // An Integer node's arrows: 1 a click, Shift too.
    const NodeId integer = ed.addNode("integer", &pb);
    settle(ed);
    click(arrow(integer, 0, 1));
    click(arrow(integer, 0, 1), Qt::ShiftModifier);
    click(arrow(integer, 0, -1));
    CHECK(numberIn(ed.graph(), integer, "Value") == 1);
    // The static rule itself.
    CHECK(std::abs(*NodeItem::stepped(Value::number(0), Type::Number, 1, false).asNumber() - 0.1) < 1e-12);
    CHECK(std::abs(*NodeItem::stepped(Value::number(150), Type::Number, 1, false).asNumber() - 160) < 1e-9);
    CHECK(std::abs(*NodeItem::stepped(Value::number(-3), Type::Number, 1, false).asNumber() + 2.9) < 1e-12);

    // ---- row 13: the Number node set to Integer in the side panel: its output is whole numbers, its field steps by 1.
    ed.edit(QStringLiteral("Set"), [&] { ed.graph().setValue(num, "Value", {Value::number(2.6)}); });
    ed.selectNodes({num});
    settle(ed);
    QComboBox* type = nullptr;
    for (QComboBox* c : ed.findChildren<QComboBox*>(QStringLiteral("numberType")))
        if (c->isVisible()) type = c;
    CHECK(type != nullptr);
    if (type) {
        type->setCurrentIndex(1);
        emit type->activated(1);
        settle(ed);
    }
    CHECK(ed.graph().node(num)->prop("number.type") == "integer");
    CHECK(numberIn(ed.graph(), num, "Value") == 3);  // the typed value became a whole number
    {
        const NodeState* s = ed.graph().state(num);
        CHECK(s && !s->outputs.empty() && s->outputs[0].size() == 1 && s->outputs[0][0].asInteger() && *s->outputs[0][0].asInteger() == 3);
    }
    click(arrow(num, 0, 1), Qt::ShiftModifier);
    CHECK(numberIn(ed.graph(), num, "Value") == 4);
    {
        QSpinBox* places = nullptr;
        for (QSpinBox* b : ed.findChildren<QSpinBox*>(QStringLiteral("decimals")))
            if (b->isVisible()) places = b;
        CHECK(places && !places->isEnabled());  // no decimals for an integer
    }
    // Saved with the graph, and read back.
    {
        const std::string json = writeGraph(ed.graph(), 0);
        Graph back;
        std::string err;
        CHECK(readGraph(json, back, &err));
        bool found = false;
        for (const Node& n : back.nodes()) found = found || n.prop("number.type") == "integer";
        CHECK(found);
    }
    // Decimal again, with 1 decimal place: 2.66 gives 2.7.
    if (type) {
        for (QComboBox* c : ed.findChildren<QComboBox*>(QStringLiteral("numberType")))
            if (c->isVisible()) type = c;
        type->setCurrentIndex(0);
        emit type->activated(0);
        settle(ed);
    }
    CHECK(ed.graph().node(num)->prop("number.type").empty());
    ed.edit(QStringLiteral("Set"), [&] { ed.graph().setValue(num, "Value", {Value::number(2.66)}); });
    settle(ed);
    for (QSpinBox* b : ed.findChildren<QSpinBox*>(QStringLiteral("decimals")))
        if (b->isVisible()) b->setValue(1);
    settle(ed);
    CHECK(ed.graph().node(num)->prop("number.decimals") == "1");
    {
        const NodeState* s = ed.graph().state(num);
        CHECK(s && !s->outputs.empty() && s->outputs[0].size() == 1 && s->outputs[0][0].asNumber() && std::abs(*s->outputs[0][0].asNumber() - 2.7) < 1e-12);
    }
    // 修正 2026-11-23 (the user: Decimal places 4, the field still showed 1.5): the value is shown with that many
    // decimals in the side panel's field and its results, not only rounded.
    ed.edit(QStringLiteral("Set"), [&] { ed.graph().setValue(num, "Value", {Value::number(1.5)}); });
    settle(ed);
    for (QSpinBox* b : ed.findChildren<QSpinBox*>(QStringLiteral("decimals")))
        if (b->isVisible()) b->setValue(4);
    settle(ed);
    CHECK(ed.graph().node(num)->prop("number.decimals") == "4");
    {
        QString field, results;
        for (QLineEdit* e : ed.findChildren<QLineEdit*>(QStringLiteral("Value")))
            if (e->isVisible()) field = e->text();
        for (QLabel* l : ed.findChildren<QLabel*>())
            if (l->isVisible() && l->text().contains(QStringLiteral("Value (1)"))) results = l->text();
        if (field != QStringLiteral("1.5000")) std::printf("  field '%s' results '%s'\n", qPrintable(field), qPrintable(results));
        CHECK(field == QStringLiteral("1.5000"));
        CHECK(results.contains(QStringLiteral("1.5000")));
    }

    // ---- row 13b: Entwine with two lists of 11: the panel says 2 branches, 11 each, a line each; the node says so too.
    const NodeId ent = ed.addNode("tree.entwine", &pc);
    Data eleven;
    for (int i = 0; i < 11; ++i) eleven.push_back(Value::number(i));
    ed.edit(QStringLiteral("Set"), [&] {
        ed.graph().setValue(ent, "A", eleven);
        ed.graph().setValue(ent, "B", eleven);
    });
    ed.selectNodes({ent});
    settle(ed);
    QLabel* results = nullptr;
    for (QLabel* l : ed.findChildren<QLabel*>(QStringLiteral("results")))
        if (l->isVisible()) results = l;
    CHECK(results != nullptr);
    if (results) {
        const QString t = results->text();
        CHECK(t.contains(u"2 branches, 22 in all") || t.contains(QString::fromUtf8("2 个分支，共 22 个")));
        CHECK(t.contains(u"{0}</span> (11)") && t.contains(u"{1}</span> (11)"));
    }
    const NodeState* es = ed.graph().state(ent);
    CHECK(es && !es->trees.empty() && es->trees[0].branches.size() == 2);
    // The output port's tip says the same.
    CHECK(canvas->portTip(ent, false, 0).contains(u"{1}"));
    // Merge of the same two lists: one branch of 22 (as List), so the panel shows a plain line.
    const NodeId merge = ed.addNode("tree.merge", &pd);
    ed.edit(QStringLiteral("Set"), [&] {
        ed.graph().setValue(merge, "A", eleven);
        ed.graph().setValue(merge, "B", eleven);
    });
    ed.selectNodes({merge});
    settle(ed);
    for (QLabel* l : ed.findChildren<QLabel*>(QStringLiteral("results")))
        if (l->isVisible()) results = l;
    CHECK(results && results->text().contains(u"(22)") && !results->text().contains(u"branches"));

    // ---- Pick from Model: Use Selected is first in its panel (before Preview), and stands out while nothing is picked.
    const QPointF pe(0, 400);
    const NodeId pick = ed.addNode("model.pick", &pe);
    ed.selectNodes({pick});
    settle(ed);
    QPushButton* use = nullptr;
    for (QPushButton* p : ed.findChildren<QPushButton*>(QStringLiteral("useSelected")))
        if (p->isVisible()) use = p;
    CHECK(use != nullptr);
    if (use) {
        CHECK(!use->styleSheet().isEmpty());
        QCheckBox* preview = nullptr;
        for (QCheckBox* c : use->parentWidget()->findChildren<QCheckBox*>())
            if (c->isVisible()) {  // the first one is Preview
                preview = c;
                break;
            }
        CHECK(preview && use->mapTo(use->window(), QPoint()).y() < preview->mapTo(preview->window(), QPoint()).y());
    }
}

void nodeInputsChecks(NodeEditorWindow& ed, NodeCanvas* canvas, int& checks, int& failed);  // batch 24 card N

// Card 37A (docs/commands/batch37_plan.md): model objects into the graph in one action (R, Reference Selected), added to,
// taken from, shown in the model, followed when they change, deleted ones said and dropped; by layer from the panel; the
// Templates button builds what MCP's op=template builds; a graph made by hand in the editor computes as the same graph
// made by op=build.
void card37AChecks(NodeEditorWindow& ed, NodeCanvas* canvas, dn::Document& doc)
{
    Graph& g = ed.graph();
    for (const Node& n : std::vector<Node>(g.nodes())) ed.edit({}, [&] { g.remove(n.id); });
    settle(ed);
    // Nothing selected: nothing made, and said.
    doc.setSelection({});
    CHECK(ed.referenceSelected() == 0 && g.nodes().empty());
    const dn::ObjectId a = doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)));
    const dn::ObjectId b = doc.add(ON_LineCurve(ON_3dPoint(0, 5, 0), ON_3dPoint(10, 5, 0)));
    ON_Mesh mesh;
    mesh.m_V.Append(ON_3fPoint(0, 0, 0));
    mesh.m_V.Append(ON_3fPoint(1, 0, 0));
    mesh.m_V.Append(ON_3fPoint(1, 1, 0));
    ON_MeshFace f;
    f.vi[0] = 0, f.vi[1] = 1, f.vi[2] = f.vi[3] = 2;
    mesh.m_F.Append(f);
    const dn::ObjectId m = doc.add(mesh);
    // Two curves selected in the model, then R on the canvas: one node holding them, one undo step.
    doc.setSelection({a, b});
    canvas->setFocus();
    key(canvas, Qt::Key_R);
    settle(ed);
    CHECK(g.nodes().size() == 1 && g.nodes()[0].kind == kPickKind && g.nodes()[0].refs.size() == 2);
    if (g.nodes().size() != 1) return;
    const NodeId pick = g.nodes()[0].id;
    CHECK(ed.selectedNodes() == std::vector<NodeId>{pick});
    CHECK(ed.referenceSummary(pick).contains(u'2'));
    const NodeState* s = g.state(pick);
    CHECK(s && !s->outputs.empty() && s->outputs[0].size() == 2 && s->warnings.empty());
    CHECK(ed.undo() && g.nodes().empty());
    CHECK(ed.redo() && g.nodes().size() == 1);
    // The toolbar's Reference Selected does the same (the middle of the view).
    QAction* refAct = ed.findChild<QAction*>(QStringLiteral("nodeReferenceSelected"));
    CHECK(refAct != nullptr);
    if (refAct) {
        refAct->trigger();
        CHECK(g.nodes().size() == 2);
        ed.undo();
    }
    // Add the mesh; take curve a off; show what it holds in the model.
    doc.setSelection({m});
    ed.addModelSelection(pick);
    CHECK(g.node(pick)->refs.size() == 3);
    doc.setSelection({a});
    ed.removeModelSelection(pick);
    CHECK(g.node(pick)->refs.size() == 2);
    doc.setSelection({});
    CHECK(ed.selectReferencedInModel(pick) == 2);
    std::vector<dn::ObjectId> sel = doc.selected();
    std::sort(sel.begin(), sel.end());
    CHECK((sel == std::vector<dn::ObjectId>{b, m}));
    settle(ed);
    // Moved in the model: the node follows (the window calls modelChanged after each change of the document).
    const ON_Xform up = ON_Xform::TranslationTransformation(ON_3dVector(0, 0, 30));
    std::unique_ptr<ON_Geometry> moved(doc.find(b)->geometry->Duplicate());
    moved->Transform(up);
    CHECK(doc.replace(b, *moved, &up));
    ed.modelChanged();
    settle(ed);
    s = g.state(pick);
    CHECK(s && !s->dirty && s->outputs[0].size() == 2 && std::abs((*s->outputs[0][0].asGeometry())->BoundingBox().m_min.z - 30) < 1e-9);
    // Deleted: said on the node; Remove Deleted drops it (one undo step).
    doc.remove(m);
    ed.modelChanged();
    settle(ed);
    s = g.state(pick);
    CHECK(s && !s->warnings.empty() && QString::fromStdString(s->warnings[0]).contains(QStringLiteral("deleted")));
    CHECK(ed.referenceSummary(pick).contains(u'1'));
    CHECK(ed.removeDeletedRefs(pick) == 1 && g.node(pick)->refs.size() == 1);
    // The panel: Add / Remove / Show and the by name / layer / type fields; a layer typed there takes every match.
    ed.selectNodes({pick});
    settle(ed);
    QLineEdit* layer = nullptr;
    for (QLineEdit* e : ed.findChildren<QLineEdit*>(QStringLiteral("refLayer")))
        if (e->isVisible()) layer = e;
    bool buttons = false;
    for (QPushButton* p : ed.findChildren<QPushButton*>(QStringLiteral("refAdd"))) buttons = buttons || p->isVisible();
    CHECK(layer != nullptr && buttons);
    if (layer) {
        layer->setText(QString::fromStdString(doc.layers()[size_t(doc.currentLayer())].name));
        emit layer->editingFinished();
        settle(ed);
        CHECK(refsByQuery(*g.node(pick)) && g.node(pick)->refs.empty());
        s = g.state(pick);
        CHECK(s && s->outputs[0].size() == doc.objects().size());
        // A curve added on that layer joins.
        doc.add(ON_LineCurve(ON_3dPoint(0, 9, 0), ON_3dPoint(10, 9, 0)));
        ed.modelChanged();
        settle(ed);
        s = g.state(pick);
        CHECK(s && s->outputs[0].size() == doc.objects().size());
    }
    // Picking again goes back to by pick.
    doc.setSelection({a});
    ed.useModelSelection(pick);
    CHECK(!refsByQuery(*g.node(pick)) && g.node(pick)->refs.size() == 1);

    // Templates: the toolbar's button builds what MCP's op=template builds; both compute to the same results.
    CHECK(ed.findChild<QToolButton*>(QStringLiteral("nodeTemplates")) != nullptr);
    for (const char* name : {"twisting_tower", "surface_components"}) {
        const size_t before = g.nodes().size();
        QString error;
        CHECK(ed.loadTemplate(QString::fromLatin1(name), &error));
        settle(ed);
        CHECK(g.nodes().size() > before);
        const auto edMeasure = measureWatched(g);
        Graph viaMcp;
        std::string why;
        CHECK(buildGraph(viaMcp, *templateRequest(*findGraphTemplate(name), nullptr, &why)).ok);
        Evaluator ev(viaMcp);
        EvalContext ctx;
        ctx.model = &doc;
        ev.runAll(ctx);
        const auto mcpMeasure = measureWatched(viaMcp);
        CHECK(!edMeasure.empty() && edMeasure.size() == mcpMeasure.size());
        for (size_t i = 0; i < edMeasure.size() && i < mcpMeasure.size(); ++i) {
            std::printf("  %s: editor %s | MCP %s\n", name, measureText(edMeasure[i]).c_str(), measureText(mcpMeasure[i]).c_str());
            CHECK(measureText(edMeasure[i]) == measureText(mcpMeasure[i]));
        }
        CHECK(ed.undo());
        settle(ed);
    }
    // A graph made by hand in the editor (add, set, connect, as the mouse does) and the same by op=build: same results.
    const QPointF p1(0, 600), p2(300, 600), p3(600, 600);
    const NodeId sx = ed.addNode("list.series", &p1), pt = ed.addNode("point", &p2), box = ed.addNode("sf.center_box", &p3);
    ed.edit(QStringLiteral("set"), [&] {
        g.setValue(sx, "Step", {Value::number(1500)});
        g.setValue(sx, "Count", {Value::number(7)});
        g.setValue(box, "X", {Value::number(400)});
        g.connect(sx, "Series", pt, "X");
        g.connect(pt, "Point", box, "Base");
        g.setProp(box, "watch", "Box", false);
    });
    settle(ed);
    Graph byBuild;
    std::string why;
    const auto req = dn::json::parse(R"({"nodes": [{"name": "sx", "kind": "list.series", "set": {"Step": 1500, "Count": 7}},
        {"name": "pt", "kind": "point"}, {"name": "box", "kind": "sf.center_box", "set": {"X": 400}, "watch": "Box"}],
        "links": ["sx.Series -> pt.X", "pt.Point -> box.Base"]})", &why);
    CHECK(req && buildGraph(byBuild, *req).ok);
    Evaluator ev(byBuild);
    EvalContext ctx;
    ctx.model = &doc;
    ev.runAll(ctx);
    std::vector<OutputMeasure> mine;
    for (const auto& x : measureWatched(g))
        if (x.node == box) mine.push_back(x);
    const auto theirs = measureWatched(byBuild);
    CHECK(mine.size() == 1 && theirs.size() == 1 && mine[0].count == 7 && mine[0].count == theirs[0].count && std::abs(mine[0].total - theirs[0].total) < 1e-6 && mine[0].box.m_max.DistanceTo(theirs[0].box.m_max) < 1e-6);
    if (mine.size() == 1 && theirs.size() == 1) std::printf("  by hand: %s | by build: %s\n", measureText(mine[0]).c_str(), measureText(theirs[0]).c_str());
}

void nodeEditorChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    dn::Document doc;
    std::string kept;
    int previews = 0;
    NodeEditorWindow::Hooks h;
    h.model = [&]() -> const dn::Document& { return doc; };
    h.modelSelection = [&] { return doc.selected(); };
    h.selectInModel = [&](const std::vector<dn::ObjectId>& ids) { doc.setSelection(ids); };  // card 37A
    h.graphChanged = [&](const std::string& json) { kept = json; };
    h.previewChanged = [&] { ++previews; };
    NodeEditorWindow ed(h);
    ed.resize(1000, 700);
    ed.show();
    QApplication::processEvents();
    auto* canvas = ed.findChild<NodeCanvas*>();
    CHECK(canvas != nullptr);
    if (!canvas) return;
    canvas->setMinimapShown(false);  // its corner takes clicks: on for the canvas checks only

    const QPointF a(0, 0), b(320, 0);
    const NodeId num = ed.addNode("number", &a), expr = ed.addNode("expression", &b);
    CHECK(num && expr && ed.graph().nodes().size() == 2);
    ed.graph().setValue(num, "Value", {Value::number(4)});
    ed.edit({}, [] {});
    settle(ed);
    canvas->resetTransform();
    canvas->centerOn(250, 100);
    QApplication::processEvents();
    auto view = [&](const QPointF& scene) { return QPointF(canvas->mapFromScene(scene)); };
    NodeItem* ni = canvas->item(num);
    NodeItem* ei = canvas->item(expr);
    CHECK(ni && ei);
    if (!ni || !ei) return;

    // A link drawn from Number's Value (output 0) to Expression's x (input 1).
    drag(canvas, view(ni->portPos(false, 0)), view(ei->portPos(true, 1)));
    CHECK(ed.graph().links().size() == 1 && ed.graph().linkInto(expr, "x"));
    settle(ed);
    const NodeState* s = ed.graph().state(expr);
    CHECK(s && !s->outputs.empty() && s->outputs[0].size() == 1 && s->outputs[0][0].asNumber() && *s->outputs[0][0].asNumber() == 4);
    CHECK(kept.find("\"links\"") != std::string::npos && kept.find("\"to\":2") != std::string::npos);  // kept for the document

    // A loop (Expression's Result into Number's Value) is refused.
    drag(canvas, view(ei->portPos(false, 0)), view(ni->portPos(true, 0)));
    CHECK(ed.graph().links().size() == 1);

    // Pulling the link off its input and letting go on empty canvas removes it; undo brings it back.
    drag(canvas, view(ei->portPos(true, 1)), view(QPointF(200, 400)));
    CHECK(ed.graph().links().empty());

    CHECK(ed.undo() && ed.graph().links().size() == 1);

    // Card 38A: a second Number dragged into x with Shift held is added (x takes both, in wiring order); without Shift it
    // replaces. The link's menu moves it in the wiring order.
    {
        const QPointF c2(0, 160);
        const NodeId num2 = ed.addNode("number", &c2);
        ed.graph().setValue(num2, "Value", {Value::number(7)});
        ed.edit({}, [] {});
        settle(ed);
        NodeItem* n2 = canvas->item(num2);
        NodeItem* e2 = canvas->item(expr);  // the items are made again after an undo
        CHECK(n2 != nullptr && e2 != nullptr);
        if (n2 && e2) {
            QWidget* vp = canvas->viewport();
            const QPointF from = view(n2->portPos(false, 0)), to = view(e2->portPos(true, 1));
            mouse(vp, QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
            for (int i = 1; i <= 6; ++i) mouse(vp, QEvent::MouseMove, from + (to - from) * (i / 6.0), Qt::NoButton, Qt::LeftButton, Qt::ShiftModifier);
            mouse(vp, QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton, Qt::ShiftModifier);
            QApplication::processEvents();
            const auto wires = ed.graph().linksInto(expr, "x");
            CHECK(wires.size() == 2 && wires[0].from == num && wires[1].from == num2);
            settle(ed);
            const NodeState* st = ed.graph().state(expr);
            CHECK(st && !st->outputs.empty() && st->outputs[0].size() == 2);  // 4 and 7, one run each
            CHECK(canvas->portTip(expr, true, 1).contains(QStringLiteral("2. ")));
            // Reordered (as the link's menu does), then undone.
            std::vector<Link> order = wires;
            std::swap(order[0], order[1]);
            CHECK(ed.edit(QStringLiteral("Wiring Order"), [&] { ed.graph().reorderLinks(expr, "x", order); }));
            CHECK(ed.graph().linksInto(expr, "x")[0].from == num2);
            CHECK(ed.undo() && ed.graph().linksInto(expr, "x")[0].from == num);
            CHECK(ed.undo() && ed.graph().linksInto(expr, "x").size() == 1);  // the Shift link undone
            ed.graph().remove(num2);
            ed.edit({}, [] {});
            settle(ed);
        }
    }

    // Moving a node: its place goes to the graph (one undo step).
    const QPointF title = view(QPointF(b.x() + 60, b.y() + 10));
    drag(canvas, title, title + QPointF(40, 30));
    CHECK(ed.graph().node(expr)->x == b.x() + 40 && ed.graph().node(expr)->y == b.y() + 30);
    CHECK(ed.undo() && ed.graph().node(expr)->x == b.x());
    QApplication::processEvents();

    // Box selection over both nodes, then Delete; undo brings both and their link back.
    drag(canvas, view(QPointF(-60, -60)), view(QPointF(560, 260)));
    CHECK(ed.selectedNodes().size() == 2);
    QKeyEvent del(QEvent::KeyPress, Qt::Key_Delete, Qt::NoModifier);
    QApplication::sendEvent(canvas, &del);
    CHECK(ed.graph().nodes().empty());
    CHECK(ed.undo() && ed.graph().nodes().size() == 2 && ed.graph().links().size() == 1);

    // A slider dragged on its node sets its value as it goes.
    const QPointF c(0, 300);
    const NodeId sl = ed.addNode("slider", &c);
    settle(ed);
    NodeItem* si = canvas->item(sl);
    CHECK(si != nullptr);
    if (si) {
        const QRectF r = si->sceneBoundingRect();
        // The bar lies under the three rows: drag along it to its right end.
        const double barY = r.top() + 2 + NodeItem::kHead + 3 * NodeItem::kRow + 13;
        drag(canvas, view(QPointF(r.left() + 6 + 12 + 2, barY)), view(QPointF(r.right() - 10, barY)));
        const Data v = ed.graph().inputData(sl, "Value");
        CHECK(!v.empty() && v[0].asNumber() && *v[0].asNumber() > 9.5);
    }
    // Zoom with the wheel.
    const double before = canvas->transform().m11();
    QWheelEvent wheel(QPointF(300, 300), canvas->viewport()->mapToGlobal(QPointF(300, 300)), QPoint(), QPoint(0, 240), Qt::NoButton,
                      Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(canvas->viewport(), &wheel);
    CHECK(canvas->transform().m11() > before * 1.2);
    CHECK(previews > 0);

    // The node library (修正 2026-11-18): a filter finds Range; double-clicking a row adds the node; a row
    // dropped on the canvas puts the node where it is let go.
    NodeLibrary* lib = ed.library();
    CHECK(lib != nullptr);
    if (lib) {
        lib->setFilter(QStringLiteral("list.range"));
        const QStringList rows = lib->visibleRows();
        CHECK(rows.size() == 2 && rows.value(1).startsWith(u"Range"));
        auto* list = lib->findChild<NodeLibraryList*>();
        QListWidgetItem* row = nullptr;
        for (int i = 0; list && i < list->count(); ++i)
            if (!list->item(i)->isHidden() && list->item(i)->data(Qt::UserRole).toString() == u"list.range") row = list->item(i);
        CHECK(row != nullptr);
        const size_t n = ed.graph().nodes().size();
        if (row) {
            // A double click the way the system sends it: press, release, double click, release.
            list->scrollToItem(row);
            const QPointF at = list->visualItemRect(row).center();
            QWidget* vp = list->viewport();
            mouse(vp, QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::LeftButton);
            mouse(vp, QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton);
            mouse(vp, QEvent::MouseButtonDblClick, at, Qt::LeftButton, Qt::LeftButton);
            mouse(vp, QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton);
        }
        CHECK(ed.graph().nodes().size() == n + 1 && ed.selectedNodes().size() == 1 && ed.graph().node(ed.selectedNodes()[0])->kind == "list.range");
        QApplication::processEvents();
        lib->setFilter({});
        CHECK(lib->visibleRows().value(1).contains(u"Range"));  // Frequent: the kind just added first (row 0 is its header)

        QMimeData mime;
        mime.setData(NodeLibraryList::mimeType(), "point");
        const QPointF at(400, 300);
        QDragEnterEvent enter(at.toPoint(), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(canvas->viewport(), &enter);
        CHECK(enter.isAccepted());
        QDropEvent drop(at, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(canvas->viewport(), &drop);
        const std::vector<NodeId> sel = ed.selectedNodes();
        CHECK(sel.size() == 1 && ed.graph().node(sel[0])->kind == "point");
        if (sel.size() == 1) {
            const QPointF placed = canvas->mapFromScene(QPointF(ed.graph().node(sel[0])->x + NodeItem::kWidth / 2, ed.graph().node(sel[0])->y + 12));
            CHECK(std::abs(placed.x() - at.x()) < 30 && std::abs(placed.y() - at.y()) < 30);
        }
    }

    // ---------------------------------------------------------------- batch 22, card B: the canvas
    canvasChecks(ed, canvas);
    // ---------------------------------------------------------------- batch 23, card G
    editorGChecks(ed, canvas);
    // ---------------------------------------------------------------- batch 28, card D
    batch28Checks(ed, canvas);

    // ---------------------------------------------------------------- batch 24, card N (tests/panel/test_node_inputs.cpp)
    nodeInputsChecks(ed, canvas, *g_checks, *g_failed);
    g_checks = &checks;
    g_failed = &failed;
    // ---------------------------------------------------------------- card 37A
    card37AChecks(ed, canvas, doc);
    codeWindowChecks(ed);
    ed.close();
}


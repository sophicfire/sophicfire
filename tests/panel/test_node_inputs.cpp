// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 24 card N (docs/commands/model_inputs_nodes.md): the special input nodes' widgets on the canvas, driven with the
// mouse (a value list's check list, a graph mapper's handle, the gene pool's bars, the button held down, the data dam's
// Release), the live requests, and the evolutionary solver's window run from the control channel's request and restored.
// Called from test_node_editor.cpp.
#include <QApplication>
#include <QElapsedTimer>
#include <QGraphicsItem>
#include <QJsonArray>
#include <QJsonObject>
#include <QMouseEvent>
#include <QPushButton>
#include <cmath>
#include <cstdio>

#include "NodeCanvas.h"
#include "NodeEditor.h"
#include "NodeInputsUi.h"
#include "core/nodes/Evolve.h"
#include "core/nodes/NodeKinds.h"

using namespace dn::nodes;

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_node_inputs.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

void settle(NodeEditorWindow& ed)
{
    QElapsedTimer t;
    t.start();
    while ((ed.computing() || t.elapsed() < 30) && t.elapsed() < 600000) QApplication::processEvents(QEventLoop::AllEvents, 10);  // card 56A: to the end of the computing (10 min: stuck)
}
void mouse(QWidget* w, QEvent::Type type, const QPointF& at, Qt::MouseButton button, Qt::MouseButtons held)
{
    QMouseEvent e(type, at, w->mapToGlobal(at), button, held, Qt::NoModifier);
    QApplication::sendEvent(w, &e);
}
QGraphicsItem* widgetOf(NodeCanvas* c, NodeId id)
{
    NodeItem* it = c->item(id);
    if (!it) return nullptr;
    for (QGraphicsItem* ch : it->childItems())
        if (ch->data(0).toString() == QLatin1String("dn-input-widget")) return ch;
    return nullptr;
}
// A point of a node's widget (its own coordinates) in the canvas's viewport.
QPointF at(NodeCanvas* c, QGraphicsItem* w, const QPointF& local) { return QPointF(c->mapFromScene(w->mapToScene(local))); }
double num(const Graph& g, NodeId id, size_t o = 0)
{
    const NodeState* s = g.state(id);
    if (!s || o >= s->outputs.size() || s->outputs[o].empty()) return NAN;
    const auto v = convert(s->outputs[o][0], Type::Number);
    return v ? *v->asNumber() : NAN;
}
}  // namespace

void nodeInputsChecks(NodeEditorWindow& ed, NodeCanvas* canvas, int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    ed.exitSubnet(100);
    ed.edit(QStringLiteral("Clear"), [&] { ed.graph().clear(); });
    canvas->resetTransform();
    canvas->centerOn(300, 300);
    QApplication::processEvents();
    Graph& g = ed.graph();
    QWidget* vp = canvas->viewport();

    // ---- a File input has a button that opens a file dialog, in the panel and on the node (Read Music; the user,
    // 2026-12-12), and only Pick from Model offers Use Selected.
    {
        const QPointF pm(600, 0);
        const NodeId music = ed.addNode("music.read", &pm);
        const NodeId pick = ed.addNode("model.pick", &pm);
        settle(ed);
        auto visible = [&](const char* name) {
            for (QPushButton* b : ed.findChildren<QPushButton*>(QLatin1String(name)))
                if (!b->isHidden() && b->parentWidget() && b->isVisibleTo(&ed)) return true;
            return false;
        };
        ed.selectNodes({music});
        settle(ed);
        CHECK(visible("chooseFile"));
        CHECK(!visible("useSelected"));
        ed.edit(QStringLiteral("file"), [&] { g.setValue(music, "File", {Value::text("/some/folder/motif.musicxml")}); });
        settle(ed);
        CHECK(visible("chooseFile"));
        ed.selectNodes({pick});
        settle(ed);
        CHECK(!visible("chooseFile"));
        CHECK(visible("useSelected"));
        CHECK(!NodeEditorWindow::portWord(*g.kindOf(music), "Bars").contains(QStringLiteral("窗")));
        CHECK(isFileInput(*g.kindOf(music), "File") && !isFileInput(*g.kindOf(music), "Name"));
        CHECK(nodeFileFilter("music.read").contains(QLatin1String("*.mid")) && nodeFileFilter("music.read").contains(QLatin1String("*.mxl")));
        ed.edit(QStringLiteral("Clear"), [&] { ed.graph().clear(); });
        settle(ed);
    }

    // ---- a value list shown as a check list: clicking the third row adds it to the choice.
    const QPointF p0(0, 0);
    const NodeId vl = ed.addNode("input.valuelist", &p0);
    ed.edit(QStringLiteral("mode"), [&] { g.setProp(vl, "valuelist.mode", "check"); });
    settle(ed);
    QGraphicsItem* w = widgetOf(canvas, vl);
    CHECK(w != nullptr);
    if (w) {
        const QPointF row3 = at(canvas, w, QPointF(40, 4 + 20 * 2 + 10));
        mouse(vp, QEvent::MouseButtonPress, row3, Qt::LeftButton, Qt::LeftButton);
        mouse(vp, QEvent::MouseButtonRelease, row3, Qt::LeftButton, Qt::NoButton);
        settle(ed);
        CHECK(g.node(vl)->prop("valuelist.selected") == "0,2");
        CHECK(g.state(vl) && g.state(vl)->outputs[0].size() == 2);
        CHECK(ed.undo());
        CHECK(g.node(vl)->prop("valuelist.selected").empty());
    }

    // ---- a graph mapper (linear): the right handle dragged down to the middle; one undo step.
    const QPointF p1(260, 0);
    const NodeId gm = ed.addNode("input.graphmapper", &p1);
    ed.edit(QStringLiteral("type"), [&] {
        g.setProp(gm, "graph.type", "linear");
        g.setProp(gm, "graph.params", "0,1");
    });
    g.setValue(gm, "Values", {Value::number(1)});
    g.markDirty(gm);
    settle(ed);
    w = widgetOf(canvas, gm);
    CHECK(w != nullptr);
    if (w) {
        // The graph square is x 20..170, y 12..162 (0..1 both ways at first).
        const QPointF from = at(canvas, w, QPointF(170, 12)), to = at(canvas, w, QPointF(170, 87));
        mouse(vp, QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
        for (int i = 1; i <= 5; ++i) mouse(vp, QEvent::MouseMove, from + (to - from) * (i / 5.0), Qt::NoButton, Qt::LeftButton);
        mouse(vp, QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton);
        settle(ed);
        CHECK(std::abs(num(g, gm) - 0.5) < 0.03);
        CHECK(ed.undo());
        settle(ed);
        CHECK(g.node(gm)->prop("graph.params") == "0,1");
    }

    // ---- a gene pool's second bar dragged to its right end.
    const QPointF p2(0, 300);
    const NodeId gp = ed.addNode("input.genepool", &p2);
    settle(ed);
    w = widgetOf(canvas, gp);
    if (w) {
        const double rh = std::clamp(240.0 / 5, 3.0, 16.0);
        const QPointF from = at(canvas, w, QPointF(60, 5 + rh * 1.5)), to = at(canvas, w, QPointF(NodeItem::kWidth - 8, 5 + rh * 1.5));
        mouse(vp, QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
        mouse(vp, QEvent::MouseMove, to, Qt::NoButton, Qt::LeftButton);
        mouse(vp, QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton);
        settle(ed);
        const NodeState* s = g.state(gp);
        CHECK(s && s->outputs[0].size() == 5 && std::abs(*s->outputs[0][1].asNumber() - 1) < 1e-9);
    }

    // ---- the button: Yes while held down.
    const QPointF p3(260, 300);
    const NodeId bt = ed.addNode("input.button", &p3);
    settle(ed);
    w = widgetOf(canvas, bt);
    if (w) {
        const QPointF b = at(canvas, w, QPointF(60, 15));
        mouse(vp, QEvent::MouseButtonPress, b, Qt::LeftButton, Qt::LeftButton);
        settle(ed);
        CHECK(g.state(bt) && toText(g.state(bt)->outputs[0][0]) == "Yes");
        mouse(vp, QEvent::MouseButtonRelease, b, Qt::LeftButton, Qt::NoButton);
        settle(ed);
        CHECK(g.state(bt) && toText(g.state(bt)->outputs[0][0]) == "No");
    }

    // ---- the data dam holds a new value until Release is clicked; the timer ticks by request.
    const QPointF p4(520, 0), p5(780, 0), p6(1040, 0);
    const NodeId n = ed.addNode("number", &p4);
    const NodeId dam = ed.addNode("input.dam", &p5);
    const NodeId ex = ed.addNode("expression", &p6);
    ed.edit(QStringLiteral("link"), [&] {
        g.setValue(n, "Value", {Value::number(2)});
        g.connect(n, "Value", dam, "Data");
        g.connect(dam, "Data", ex, "x");
    });
    settle(ed);
    CHECK(num(g, ex) == 2);
    ed.edit(QStringLiteral("value"), [&] { g.setValue(n, "Value", {Value::number(5)}); });
    settle(ed);
    CHECK(num(g, ex) == 2);
    w = widgetOf(canvas, dam);
    if (w) {
        const QPointF r = at(canvas, w, QPointF(40, 15));
        mouse(vp, QEvent::MouseButtonPress, r, Qt::LeftButton, Qt::LeftButton);
        mouse(vp, QEvent::MouseButtonRelease, r, Qt::LeftButton, Qt::NoButton);
        settle(ed);
        CHECK(num(g, ex) == 5);
    }
    const QPointF p7(520, 300);
    const NodeId tm = ed.addNode("input.timer", &p7);
    settle(ed);
    CHECK(nodeInputsRequest(&ed, QStringLiteral("live"), QJsonObject{{"id", qint64(tm)}, {"action", "tick"}}).value("ok").toBool());
    settle(ed);
    CHECK(num(g, tm) == 1);
    const QJsonObject played = nodeInputsRequest(&ed, QStringLiteral("live"), QJsonObject{{"id", qint64(tm)}, {"action", "play"}});
    CHECK(played.value("playing").toBool());
    nodeInputsRequest(&ed, QStringLiteral("live"), QJsonObject{{"id", qint64(tm)}, {"action", "pause"}});

    // ---- the solver: two sliders, a distance to (2, -3); solved through the request, then restored from the list.
    ed.edit(QStringLiteral("Clear"), [&] { g.clear(); });
    NodeId sx = 0, sy = 0, solver = 0, dist = 0;
    ed.edit(QStringLiteral("build"), [&] {
        sx = g.add("slider", 0, 0);
        sy = g.add("slider", 0, 120);
        for (NodeId id : {sx, sy}) {
            g.setValue(id, "Min", {Value::number(-5)});
            g.setValue(id, "Max", {Value::number(5)});
            g.setValue(id, "Value", {Value::number(5)});
        }
        const NodeId pt = g.add("point", 260, 0);
        g.connect(sx, "Value", pt, "X");
        g.connect(sy, "Value", pt, "Y");
        const NodeId target = g.add("point", 260, 200);
        g.setValue(target, "X", {Value::number(2)});
        g.setValue(target, "Y", {Value::number(-3)});
        dist = g.add("vec.distance", 520, 0);
        g.connect(pt, "Point", dist, "A");
        g.connect(target, "Point", dist, "B");
        const NodeId list = g.add("list", 260, 300);
        g.connect(sx, "Value", list, "A");
        g.connect(sy, "Value", list, "B");
        solver = g.add("solver.evolve", 780, 0);
        g.connect(list, "List", solver, "Genome");
        g.connect(dist, "Distance", solver, "Fitness");
    });
    settle(ed);
    const QJsonObject r = nodeInputsRequest(&ed, QStringLiteral("evolve"),
                                            QJsonObject{{"id", qint64(solver)}, {"population", 30}, {"generations", 50}, {"seed", 3}});
    settle(ed);
    CHECK(r.value("ok").toBool());
    const QJsonArray top = r.value("top").toArray();
    CHECK(!top.isEmpty() && top[0].toObject().value("fitness").toDouble() < 0.1);
    CHECK(num(g, dist) < 0.1);
    CHECK(!g.node(solver)->prop("evolve.top").empty());
    // Undo takes the solve back as one step; restoring the best genome is one step again.
    CHECK(ed.undo());
    settle(ed);
    CHECK(num(g, dist) > 1);
    CHECK(nodeInputsRequest(&ed, QStringLiteral("evolve"), QJsonObject{{"id", qint64(solver)}, {"restore", 0}}).value("ok").toBool());
    settle(ed);
    CHECK(num(g, dist) < 0.1);
    ed.edit(QStringLiteral("Clear"), [&] { g.clear(); });
    settle(ed);
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 44D (docs/commands/nodes_handles.md): node handles driven like a viewport would drive them, without one: a view
// looking down at 10 pixels a unit. A slider feeding a circle's radius: the ring shown when the circle (or the slider) is
// selected, dragged with presses and moves, the slider following, the circle computed again, one undo step; a click
// typing a value; Esc going back; a locked handle; a slow node downstream (fewer writes than moves, the last value
// written on release); the handles drawn.
#include <QApplication>
#include <QElapsedTimer>
#include <QImage>
#include <QPainter>
#include <QThread>

#include <chrono>
#include <cstdio>
#include <thread>

#include "NodeEditor.h"
#include "NodeHandlesUi.h"
#include "core/Document.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/NodeKinds.h"

using namespace dn::nodes;
namespace hd = dn::nodes::handles;

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_node_handles_44d.cpp line %d: %s\n", line, what);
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

// Looking down at the XY plane: world (x, y) is at pixel (200 + 10x, 200 - 10y).
NodeHandleController::View topView()
{
    NodeHandleController::View v;
    v.project = [](const ON_3dPoint& p) { return ON_2dPoint(200 + 10 * p.x, 200 - 10 * p.y); };
    v.ray = [](const QPointF& s) {
        const double x = (s.x() - 200) / 10, y = (200 - s.y()) / 10;
        return ON_Line(ON_3dPoint(x, y, 100), ON_3dPoint(x, y, 0));
    };
    return v;
}

QPointF screen(const NodeHandleController::View& v, const ON_3dPoint& p)
{
    const ON_2dPoint s = v.project(p);
    return {s.x, s.y};
}

double sliderValue(const Graph& g, NodeId s)
{
    const Data d = g.inputData(s, "Value");
    return d.empty() || !d[0].asNumber() ? -1 : *d[0].asNumber();
}

double circleWidth(const Graph& g, NodeId c)
{
    const NodeState* st = g.state(c);
    if (!st || st->outputs.empty() || st->outputs[0].empty() || !st->outputs[0][0].asGeometry()) return -1;
    ON_BoundingBox b;
    (*st->outputs[0][0].asGeometry())->GetBoundingBox(b);
    return b.Diagonal().x;
}

int handleIndex(const NodeHandleController& c, NodeId node, const std::string& id)
{
    for (size_t i = 0; i < c.handles().size(); ++i)
        if (c.handles()[i].node == node && c.handles()[i].id == id) return int(i);
    return -1;
}

void registerSlowKind()
{
    static const bool done = [] {
        NodeKind k;
        k.key = "test44d.slow";
        k.name = "Slow Handles Test";
        k.category = "Test";
        k.inputs = {Port{"In", Type::Any, {}}};
        k.outputs = {Port{"Out", Type::Any}};
        k.run = [](RunArgs& a, std::string&) {
            std::this_thread::sleep_for(std::chrono::milliseconds(60));
            a.out[0] = a.in[0];
            return true;
        };
        registerKind(k);
        return true;
    }();
    (void)done;
}
}  // namespace

void nodeHandlesChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    registerSlowKind();
    dn::Document doc;
    NodeEditorWindow::Hooks h;
    h.model = [&]() -> const dn::Document& { return doc; };
    h.modelSelection = [&] { return doc.selected(); };
    h.graphChanged = [](const std::string&) {};
    NodeHandleController* ctl = nullptr;
    h.previewChanged = [&] {
        if (ctl) ctl->refresh();
    };
    QStringList said;
    h.say = [&](const QString& s) { said << s; };
    auto ed = std::make_unique<NodeEditorWindow>(h);
    ed->resize(1000, 700);
    ed->show();
    QApplication::processEvents();
    ctl = new NodeHandleController(ed.get());
    int redraws = 0;
    QObject::connect(ctl, &NodeHandleController::changed, [&] { ++redraws; });
    Graph& g = ed->graph();

    const QPointF a0(0, 0), a1(250, 0);
    const NodeId slider = ed->addNode("slider", &a0);
    const NodeId circle = ed->addNode("crv.circle", &a1);
    ed->edit(QStringLiteral("Setup"), [&] {
        g.setValue(slider, "Max", {Value::number(50)});
        g.setValue(slider, "Value", {Value::number(6)});
        g.connect(slider, "Value", circle, "Radius");
    });
    settle(*ed);
    CHECK(circleWidth(g, circle) > 11.99 && circleWidth(g, circle) < 12.01);

    // ---- nothing selected: no handles; the circle selected: its ring (and its plane's dot).
    ed->selectNodes({});
    ctl->refresh();
    CHECK(ctl->handles().empty() && !ctl->shown());
    ed->selectNodes({circle});
    ctl->refresh();
    const int ring = handleIndex(*ctl, circle, "Radius");
    CHECK(ring >= 0 && ctl->shown());
    CHECK(handleIndex(*ctl, circle, "Plane") >= 0);
    // The slider selected: the same ring (it drives it).
    ed->selectNodes({slider});
    ctl->refresh();
    CHECK(ctl->handles().size() == 1 && handleIndex(*ctl, circle, "Radius") == 0);
    ed->selectNodes({circle});
    ctl->refresh();

    // ---- a drag: pressed on the ring's grip (6, 0), moved to (9, 0) in ten steps, let go.
    const NodeHandleController::View v = topView();
    const QPointF grip = screen(v, ON_3dPoint(6, 0, 0));
    CHECK(ctl->press(v, grip, Qt::NoModifier));
    CHECK(!ctl->dragging());  // not until it moves
    for (int i = 1; i <= 10; ++i) {
        CHECK(ctl->move(v, grip + QPointF(3 * i, 0), Qt::NoModifier));
        QApplication::processEvents();
    }
    CHECK(ctl->dragging());
    CHECK(std::abs(ctl->shownValue(handleIndex(*ctl, circle, "Radius")).number - 9) < 1e-9);  // drawn where the cursor is
    CHECK(ctl->release(v, grip + QPointF(30, 0), Qt::NoModifier));
    settle(*ed);
    CHECK(!ctl->dragging());
    CHECK(std::abs(sliderValue(g, slider) - 9) < 1e-9);
    CHECK(circleWidth(g, circle) > 17.99 && circleWidth(g, circle) < 18.01);
    CHECK(ctl->stats().moves == 10 && ctl->stats().writes >= 1 && ctl->stats().writes <= 10);
    CHECK(said.join(QStringLiteral("|")).contains(QStringLiteral("Radius: 9")));
    // The handle read again from the graph after the drag.
    CHECK(ring >= 0 && std::abs(ctl->handles()[size_t(handleIndex(*ctl, circle, "Radius"))].value.number - 9) < 1e-9);
    // One undo step takes the whole drag back.
    CHECK(ed->undo());
    settle(*ed);
    CHECK(std::abs(sliderValue(g, slider) - 6) < 1e-9);
    CHECK(ed->redo());
    settle(*ed);
    CHECK(std::abs(sliderValue(g, slider) - 9) < 1e-9);

    // ---- grid snap: steps of 1 (the drag starts from 9).
    {
        NodeHandleController::View vg = v;
        vg.gridStep = 1;
        ed->selectNodes({circle});  // undo and redo read the graph again (the selection goes)
        ctl->refresh();
        const QPointF at = screen(v, ON_3dPoint(9, 0, 0));
        CHECK(ctl->press(vg, at, Qt::NoModifier));
        ctl->move(vg, at + QPointF(14, 0), Qt::NoModifier);  // +1.4 -> 10.4 -> 10
        ctl->release(vg, at + QPointF(14, 0), Qt::NoModifier);
        settle(*ed);
        CHECK(std::abs(sliderValue(g, slider) - 10) < 1e-9);
        // Shift: no grid.
        const QPointF at2 = screen(v, ON_3dPoint(10, 0, 0));
        CHECK(ctl->press(vg, at2, Qt::ShiftModifier));
        ctl->move(vg, at2 + QPointF(14, 0), Qt::ShiftModifier);
        ctl->release(vg, at2 + QPointF(14, 0), Qt::ShiftModifier);
        settle(*ed);
        CHECK(std::abs(sliderValue(g, slider) - 11.4) < 1e-9);
        // The slider's range: dragged far out, kept at its Max.
        const QPointF at3 = screen(v, ON_3dPoint(11.4, 0, 0));
        CHECK(ctl->press(v, at3, Qt::NoModifier));
        ctl->move(v, at3 + QPointF(600, 0), Qt::NoModifier);
        ctl->release(v, at3 + QPointF(600, 0), Qt::NoModifier);
        settle(*ed);
        CHECK(std::abs(sliderValue(g, slider) - 50) < 1e-9);
    }

    // ---- a click without moving: the value typed.
    {
        ctl->ask = [](const hd::Handle& hh, const QString& current) -> std::optional<QString> {
            return hh.id == "Radius" && current == QStringLiteral("50") ? std::optional<QString>(QStringLiteral("4.5")) : std::nullopt;
        };
        const QPointF at = screen(v, ON_3dPoint(50, 0, 0));
        CHECK(ctl->press(v, at, Qt::NoModifier));
        CHECK(ctl->release(v, at, Qt::NoModifier));
        settle(*ed);
        CHECK(std::abs(sliderValue(g, slider) - 4.5) < 1e-9);
        CHECK(ed->undo());
        settle(*ed);
        CHECK(std::abs(sliderValue(g, slider) - 50) < 1e-9);
        CHECK(ed->redo());
        settle(*ed);
        ctl->ask = nullptr;
        ed->selectNodes({circle});
        ctl->refresh();
    }

    // ---- Esc in the middle of a drag: back to where it was, nothing to undo for it.
    {
        const QPointF at = screen(v, ON_3dPoint(4.5, 0, 0));
        CHECK(ctl->press(v, at, Qt::NoModifier));
        for (int i = 1; i <= 5; ++i) {
            ctl->move(v, at + QPointF(10 * i, 0), Qt::NoModifier);
            settle(*ed);
        }
        CHECK(sliderValue(g, slider) > 5);
        ctl->cancel();
        settle(*ed);
        CHECK(!ctl->dragging());
        CHECK(std::abs(sliderValue(g, slider) - 4.5) < 1e-9);
        ed->selectNodes({circle});
        ctl->refresh();
    }

    // ---- the typed-value path straight (what a dialog would give).
    CHECK(ctl->typeValue(handleIndex(*ctl, circle, "Radius"), QStringLiteral("7")));
    settle(*ed);
    CHECK(std::abs(sliderValue(g, slider) - 7) < 1e-9);
    CHECK(!ctl->typeValue(handleIndex(*ctl, circle, "Radius"), QStringLiteral("seven")));

    // ---- the plane's dot: the circle's own Plane value moves (its axes kept).
    {
        ctl->refresh();
        const int dot = handleIndex(*ctl, circle, "Plane");
        CHECK(dot >= 0);
        const QPointF at = screen(v, ON_3dPoint(0, 0, 0));
        CHECK(ctl->press(v, at, Qt::NoModifier));
        ctl->move(v, at + QPointF(20, -30), Qt::NoModifier);
        ctl->release(v, at + QPointF(20, -30), Qt::NoModifier);
        settle(*ed);
        const Data pl = g.inputData(circle, "Plane");
        CHECK(!pl.empty() && pl[0].asPlane() && pl[0].asPlane()->origin.DistanceTo(ON_3dPoint(2, 3, 0)) < 1e-9);
    }

    // ---- a locked handle (fed by an expression): it takes the press and says why, nothing changes.
    {
        const QPointF a2(250, 250), a3(0, 250);
        const NodeId expr = ed->addNode("expression", &a3);
        const NodeId c2 = ed->addNode("crv.circle", &a2);
        const NodeKind* ek = g.kindOf(expr);
        ed->edit(QStringLiteral("Link"), [&] {
            g.setValue(expr, "x", {Value::number(3)});  // a radius of 3: its grip apart from the plane's dot
            g.connect(expr, ek->outputs[0].name, c2, "Radius");
        });
        settle(*ed);
        ed->selectNodes({c2});
        ctl->refresh();
        const int locked = handleIndex(*ctl, c2, "Radius");
        CHECK(locked >= 0 && !ctl->handles()[size_t(locked)].editable);
        const std::string before = writeGraph(g);
        said.clear();
        const QPointF at = screen(v, ctl->handles()[size_t(locked)].grip());
        CHECK(ctl->press(v, at, Qt::NoModifier));
        ctl->move(v, at + QPointF(30, 0), Qt::NoModifier);
        CHECK(!ctl->dragging());
        ctl->release(v, at + QPointF(30, 0), Qt::NoModifier);
        CHECK(writeGraph(g) == before);
        ed->edit(QStringLiteral("Remove"), [&] {
            g.remove(expr);
            g.remove(c2);
        });
        settle(*ed);
    }

    // ---- a slow node downstream (60 ms a run): moves come faster than the graph computes, so fewer values are written
    // than moves, a pass is never thrown away for a move, and the value at release is the one computed in the end.
    {
        const QPointF a4(500, 0);
        const NodeId slow = ed->addNode("test44d.slow", &a4);
        ed->edit(QStringLiteral("Link"), [&] { g.connect(circle, "Circle", slow, "In"); });
        settle(*ed);
        ed->selectNodes({circle});
        ctl->refresh();
        const double r0 = sliderValue(g, slider);
        const QPointF at = screen(v, ON_3dPoint(2 + r0, 3, 0));  // the plane was moved to (2, 3)
        CHECK(ctl->press(v, at, Qt::NoModifier));
        QElapsedTimer t;
        t.start();
        for (int i = 1; i <= 40; ++i) {
            ctl->move(v, at + QPointF(i, 0), Qt::NoModifier);
            QApplication::processEvents(QEventLoop::AllEvents, 5);
            QThread::msleep(8);
        }
        ctl->release(v, at + QPointF(40, 0), Qt::NoModifier);
        settle(*ed);
        std::printf("  44D slow drag: %d moves, %d writes, %d passes, %.0f ms\n", ctl->stats().moves, ctl->stats().writes, ctl->stats().passes,
                    double(t.elapsed()));
        CHECK(ctl->stats().moves == 38);  // the first two (1 and 2 pixels) are under the 3-pixel start of a drag
        CHECK(ctl->stats().writes < 38 && ctl->stats().writes >= 2);
        CHECK(std::abs(sliderValue(g, slider) - (r0 + 4)) < 1e-9);
        const NodeState* st = g.state(slow);
        CHECK(st && !st->outputs.empty() && !st->outputs[0].empty());
        CHECK(circleWidth(g, circle) > 2 * (r0 + 4) - 0.01 && circleWidth(g, circle) < 2 * (r0 + 4) + 0.01);
    }

    // ---- drawn: the ring's grip in the handle colour, the label while held.
    {
        ctl->refresh();
        QImage img(400, 400, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::white);
        {
            QPainter p(&img);
            ctl->paint(p, v.project);
        }
        const double r = sliderValue(g, slider);
        const QPointF at = screen(v, ON_3dPoint(2 + r, 3, 0));
        const QColor c = img.pixelColor(int(at.x()), int(at.y()));
        CHECK(c.red() > 200 && c.green() > 150 && c.blue() < 120);  // the yellow grip
        const QPointF ringBottom = screen(v, ON_3dPoint(2, 3 - r, 0));
        CHECK(img.pixelColor(int(ringBottom.x()), int(ringBottom.y())) != QColor(Qt::white));
        // Preview off: nothing shown, nothing taken.
        QAction* preview = nullptr;
        for (QAction* a : ed->findChildren<QAction*>())
            if (a->isCheckable() && a->isChecked() && a->text().contains(QStringLiteral("Preview")) && !a->text().contains(QStringLiteral("Selected")))
                preview = a;
        if (preview) {
            preview->trigger();
            QApplication::processEvents();
            ctl->refresh();
            CHECK(!ctl->shown());
            CHECK(!ctl->press(v, at, Qt::NoModifier));
            preview->trigger();
            ctl->refresh();
        }
    }
    CHECK(redraws > 0);
    ed->close();
}

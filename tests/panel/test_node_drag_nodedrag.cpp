// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card NODEDRAG (docs/commands/node_benchmark.md, NODEDRAG 完成): the node editor while a value is dragged. A slow test
// node (it sleeps 40 ms a run) after a Number: the drag's ticks do not stop the pass under way, passes finish while
// dragging, and letting go ends with the final value computed; a node the drag does not reach is not computed again; the
// drag is one undo step; the document's text waits while dragging, is current whenever it is read (saving mid-drag) and
// after letting go; a tick lays out only the node it changed. Called from the panel tests' main (tests/test_layers_panel.cpp).
#include <QApplication>
#include <QElapsedTimer>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

#include "NodeCanvas.h"
#include "NodeEditor.h"
#include "core/Document.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/NodeKinds.h"
#include "panel_wait.h"

using namespace dn::nodes;

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_node_drag_nodedrag.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

std::atomic<int> g_slowRuns{0}, g_countRuns{0};

void registerTestKinds()
{
    static bool done = false;
    if (done) return;
    done = true;
    Port in;
    in.name = "x";
    in.type = Type::Number;
    in.defaults = {Value::number(0)};
    Port out;
    out.name = "y";
    out.type = Type::Number;
    NodeKind slow;
    slow.key = "test.nodedrag.slow";
    slow.name = "Slow Double";
    slow.category = "Math";
    slow.inputs = {in};
    slow.outputs = {out};
    slow.run = [](RunArgs& r, std::string& error) {
        ++g_slowRuns;
        for (int i = 0; i < 4; ++i) {  // 40 ms, stopping when asked
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            if (r.ctx.progress && !r.ctx.progress("slow", i / 4.0)) return error = "Stopped.", false;
        }
        r.out[0].push_back(Value::number(2 * *r.in[0][0].asNumber()));
        return true;
    };
    registerKind(slow);
    NodeKind count = slow;
    count.key = "test.nodedrag.count";
    count.name = "Counted";
    count.run = [](RunArgs& r, std::string&) {
        ++g_countRuns;
        r.out[0].push_back(r.in[0][0]);
        return true;
    };
    registerKind(count);
}

double numberOut(const Graph& g, NodeId id)
{
    const NodeState* s = g.state(id);
    return s && !s->outputs.empty() && s->outputs[0].size() == 1 && s->outputs[0][0].asNumber() ? *s->outputs[0][0].asNumber() : -1;
}

double valueOf(const Graph& g, NodeId id)
{
    const Data d = g.inputData(id, "Value");
    return d.size() == 1 && d[0].asNumber() ? *d[0].asNumber() : -1;
}

void settle(NodeEditorWindow& ed)
{
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < 30) QApplication::processEvents(QEventLoop::AllEvents, 10);
    panelwait::until([&] { return !ed.computing(); });
}

// The window's event loop turned for `ms` (as between two mouse moves).
void pump(int ms)
{
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) QApplication::processEvents(QEventLoop::AllEvents, 2);
}
}  // namespace

void nodeDragChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;
    registerTestKinds();
    dn::Document doc;
    std::string kept;
    int textWrites = 0;
    NodeEditorWindow::Hooks h;
    h.model = [&]() -> const dn::Document& { return doc; };
    h.modelSelection = [&] { return doc.selected(); };
    h.graphChanged = [&](const std::string& json) {
        kept = json;
        doc.setNodeGraph(json);
        ++textWrites;
    };
    h.graphTextPending = [&](std::function<void()> flush) { doc.setNodeGraphPending(std::move(flush)); };
    h.previewChanged = [] {};
    NodeEditorWindow ed(h);
    ed.resize(1000, 700);
    ed.show();
    QApplication::processEvents();
    auto* canvas = ed.findChild<NodeCanvas*>();
    CHECK(canvas != nullptr);
    if (!canvas) return;

    // Number -> Slow Double; a second Number -> Counted, apart from it.
    const QPointF p0(0, 0), p1(300, 0), p2(0, 300), p3(300, 300);
    const NodeId num = ed.addNode("number", &p0), slow = ed.addNode("test.nodedrag.slow", &p1);
    const NodeId other = ed.addNode("number", &p2), counted = ed.addNode("test.nodedrag.count", &p3);
    ed.edit(QStringLiteral("Wire"), [&] {
        ed.graph().setValue(num, "Value", {Value::number(1)});
        ed.graph().setValue(other, "Value", {Value::number(7)});
        ed.graph().connect(num, "Value", slow, "x");
        ed.graph().connect(other, "Value", counted, "x");
    });
    settle(ed);
    CHECK(numberOut(ed.graph(), slow) == 2 && numberOut(ed.graph(), counted) == 7);
    const unsigned countedRevision = ed.graph().state(counted) ? ed.graph().state(counted)->revision : 0;
    const int countRunsBefore = g_countRuns;

    // ---- a drag: the first change named (its undo step, as the canvas makes it), then ticks 16 ms apart.
    int finished = 0;
    const QMetaObject::Connection fc = QObject::connect(&ed, &NodeEditorWindow::passFinished, [&] { ++finished; });
    const int slowBefore = g_slowRuns;
    const int writesBefore = textWrites;
    ed.edit(QStringLiteral("Drag Value"), [&] { ed.graph().setValue(num, "Value", {Value::number(2)}); });
    CHECK(textWrites == writesBefore + 1);  // a named change writes the text at once
    constexpr int kTicks = 30;
    NodeItem* item = canvas->item(num);
    NodeItem* otherItem = canvas->item(other);
    bool sameItems = true, midSaveRight = false;
    for (int i = 1; i <= kTicks; ++i) {
        ed.edit(QString(), [&] { ed.graph().setValue(num, "Value", {Value::number(2 + i)}); });
        // A tick lays out only the node it changed: the canvas's items stay the same ones.
        sameItems = sameItems && canvas->item(num) == item && canvas->item(other) == otherItem;
        if (i == kTicks / 2) {
            // Saving mid-drag: the document's text, when read, is the graph as it is now (it waited until then).
            CHECK(textWrites == writesBefore + 1);
            const std::string text = doc.nodeGraph();
            Graph read;
            midSaveRight = readGraph(text, read) && valueOf(read, num) == 2 + i;
        }
        pump(16);
    }
    CHECK(sameItems);
    CHECK(midSaveRight);
    // The passes ran to their ends while dragging (each tick cancelling the pass under way left none), and far fewer
    // runs of the slow node than ticks: the ticks were taken together.
    CHECK(finished >= 2);
    CHECK(g_slowRuns - slowBefore <= kTicks / 2);
    // While dragging the result keeps up: it is the doubled value of a tick of this drag, not the one before it.
    const double shown = numberOut(ed.graph(), slow);
    CHECK(shown >= 2 * 3 && shown <= 2 * (2 + kTicks));
    // Letting go: the final value computes, and the document's text is the graph's.
    ed.liveEditDone();
    settle(ed);
    QObject::disconnect(fc);
    CHECK(numberOut(ed.graph(), slow) == 2 * (2 + kTicks));
    CHECK(ed.graph().state(slow) && !ed.graph().state(slow)->dirty);
    CHECK(kept == ed.graphText(0));
    CHECK(doc.nodeGraph() == ed.graphText(0));
    // The node the drag did not reach was not computed again (its result kept, its state the same).
    CHECK(g_countRuns == countRunsBefore);
    CHECK(ed.graph().state(counted) && ed.graph().state(counted)->revision == countedRevision);
    CHECK(numberOut(ed.graph(), counted) == 7);
    // One undo step for the whole drag: back to the value before it.
    CHECK(ed.undo());
    settle(ed);
    CHECK(valueOf(ed.graph(), num) == 1);
    CHECK(numberOut(ed.graph(), slow) == 2);
    CHECK(ed.redo());
    settle(ed);
    CHECK(valueOf(ed.graph(), num) == 2 + kTicks && numberOut(ed.graph(), slow) == 2 * (2 + kTicks));

    // ---- left alone after the ticks (no let-go): the text is written a moment later all the same.
    const int writes2 = textWrites;
    ed.edit(QString(), [&] { ed.graph().setValue(num, "Value", {Value::number(5)}); });
    CHECK(textWrites == writes2);
    panelwait::until([&] { return textWrites > writes2; });
    CHECK(textWrites == writes2 + 1 && kept == ed.graphText(0));
    settle(ed);
    CHECK(numberOut(ed.graph(), slow) == 10);

    // ---- a result computed before an undo is not taken after it: the slow node is mid-run when the graph is replaced.
    ed.edit(QStringLiteral("Set Value"), [&] { ed.graph().setValue(num, "Value", {Value::number(50)}); });
    pump(10);
    CHECK(ed.undo());  // back to 5 while the 50 is computing
    settle(ed);
    CHECK(valueOf(ed.graph(), num) == 5 && numberOut(ed.graph(), slow) == 10);

    ed.edit(QStringLiteral("Clear"), [&] { ed.graph().clear(); });
    settle(ed);
}

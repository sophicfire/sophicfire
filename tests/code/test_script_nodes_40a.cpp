// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 40A (docs/commands/batch40_plan.md): the script nodes made fast, and Python making geometry. The Python workers
// that stay (a node's items in one request; reused; each item in fresh variables; an item that runs too long, a child
// that dies, Stop; two nodes at once; nothing left running), Python's dn making and changing geometry through run_code's
// dn (the same answers as the JavaScript node's), from another thread with the model's thread doing the dn work, and the
// JavaScript node's items sharing one model.
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QThread>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <signal.h>
#include <string>
#include <thread>
#include <unistd.h>

#include "core/Document.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/ScriptNode.h"
#include "../testing.h"

namespace {

using namespace dn::nodes;

bool python() { return !pythonExecutable().empty(); }

Data numbers(int n)
{
    Data d;
    for (int i = 0; i < n; ++i) d.push_back(Value::integer(i));
    return d;
}

// A script node with these ports and code, its values set, computed (on this thread, or on another one whose runOnMain
// comes back to this one, as the editor does).
struct Node40 {
    Graph g;
    NodeId n = 0;
    dn::Document model;
    Node40(bool js, const std::vector<ScriptPort>& ins, const std::vector<ScriptPort>& outs, const std::string& code,
           const std::vector<std::pair<std::string, Data>>& values)
    {
        n = g.add(js ? kJsScriptKind : kScriptKind, 0, 0);
        ScriptSpec spec = scriptSpecOf(*g.node(n));
        spec.inputs = ins;
        spec.outputs = outs;
        spec.code = code;
        std::string why;
        CHECK(setScriptSpec(g, n, spec, &why));
        for (const auto& [name, d] : values) g.setValue(n, name, d);
    }
    void compute(bool otherThread = false, std::atomic<int>* mainCalls = nullptr)
    {
        clearScriptCache();
        EvalContext ctx;
        ctx.model = &model;
        if (!otherThread) {
            Evaluator ev(g);
            ev.runAll(ctx);
            return;
        }
        QThread* mainThread = QThread::currentThread();
        ctx.runOnMain = [mainThread, mainCalls](const NodeKind& k, RunArgs& a, std::string& error) {
            bool ok = false;
            if (mainCalls) ++*mainCalls;
            QMetaObject::invokeMethod(
                QCoreApplication::instance(),
                [&] {
                    CHECK(QThread::currentThread() == mainThread);
                    ok = k.run(a, error);
                },
                Qt::BlockingQueuedConnection);
            return ok;
        };
        std::atomic<bool> done{false};
        std::thread t([&] {
            Evaluator ev(g);
            ev.runAll(ctx);
            done = true;
        });
        QElapsedTimer clock;
        clock.start();
        while (!done && clock.elapsed() < 60000) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        t.join();
    }
    const NodeState& st() const { return *g.state(n); }
    const Data& out(size_t i) const
    {
        static const Data none;
        return i < st().outputs.size() ? st().outputs[i] : none;
    }
};

bool alive(int pid) { return pid > 0 && kill(pid_t(pid), 0) == 0; }

const ON_BoundingBox boxOf(const Value& v)
{
    const auto* g = v.asGeometry();
    return g && *g ? (*g)->BoundingBox() : ON_BoundingBox();
}

}  // namespace

// Item 1: a node run item by item hands its whole list to one worker; the worker stays for the next run; each item
// starts in fresh variables; what an item prints is its own.
TEST(py40_workers_stay_and_items_go_together)
{
    if (!python()) {
        std::printf("    (no python3: skipped)\n");
        return;
    }
    shutdownPythonWorkers();
    const int before = pythonWorkerCounts().started;
    Node40 a(false, {{"x", Type::Integer, false}}, {{"y", Type::Integer, false}, {"seen", Type::Integer, false}},
             "seen = globals().get('mine', 0)\nmine = 1\ny = x * x\nprint('item', x)\n", {{"x", numbers(300)}});
    QElapsedTimer t;
    t.start();
    a.compute();
    std::printf("    300 items: %lld ms\n", (long long)t.elapsed());
    CHECK(a.st().error.empty());
    CHECK(a.out(0).size() == 300 && a.out(1).size() == 300 && a.out(2).size() == 300);
    bool squares = a.out(0).size() == 300, fresh = true, logs = a.out(2).size() == 300;
    for (size_t i = 0; i < a.out(0).size(); ++i) squares = squares && *a.out(0)[i].asInteger() == (long long)(i * i);
    for (const Value& v : a.out(1)) fresh = fresh && *v.asInteger() == 0;
    for (size_t i = 0; i < a.out(2).size(); ++i) logs = logs && toText(a.out(2)[i]) == "item " + std::to_string(i);
    CHECK(squares && fresh && logs);
    const PythonWorkerCounts c1 = pythonWorkerCounts();
    CHECK(c1.started == before + 1 && c1.idle == 1);  // one worker for all 300 items
    // Again with other values: the same worker.
    a.g.setValue(a.n, "x", numbers(5));
    a.compute();
    CHECK(a.out(0).size() == 5 && pythonWorkerCounts().started == before + 1);
    // One item failing does not sink the rest; its line is named.
    Node40 b(false, {{"x", Type::Integer, false}}, {{"y", Type::Number, false}}, "y = 10 / (x - 3)\n", {{"x", numbers(6)}});
    b.compute();
    size_t values = 0;
    for (const Value& v : b.out(0)) values += !v.empty();
    CHECK(b.st().error.empty() && b.out(0).size() == 6 && values == 5);  // the failed item stays an empty item
    bool named = false;
    for (const std::string& w : b.st().warnings) named = named || (w.find("line 1") != std::string::npos && w.find("ZeroDivisionError") != std::string::npos);
    CHECK(named);
    const PythonWorkerCounts c2 = pythonWorkerCounts();
    shutdownPythonWorkers();
    usleep(100000);
    for (int pid : c2.pids) CHECK(!alive(pid));
    CHECK(pythonWorkerCounts().idle == 0);
}

// Item 1: an item that runs too long fails alone (the worker is replaced and the rest go on); Stop ends the run; a
// child that dies (a signal, os._exit) fails its item; nothing is left running.
TEST(py40_timeout_stop_crash)
{
    if (!python()) {
        std::printf("    (no python3: skipped)\n");
        return;
    }
    shutdownPythonWorkers();
    const char* tmp = std::getenv("TMPDIR");
    const std::string pidFile = std::string(tmp && *tmp ? tmp : "/tmp") + "/dnurbs-40a-pids-" + std::to_string(getpid());
    std::remove(pidFile.c_str());
    auto items = [](int n) {
        std::vector<std::vector<std::pair<ScriptPort, Data>>> list;
        for (int i = 0; i < n; ++i) list.push_back({{{"x", Type::Integer, false}, {Value::integer(i)}}});
        return list;
    };
    const std::string note = "import os\nopen('" + pidFile + "', 'a').write('%d %d\\n' % (os.getpid(), os.getppid()))\n";
    QElapsedTimer t;
    t.start();
    std::vector<ScriptResult> r = runPythonBatch(note + "if x == 1:\n    while True:\n        pass\ny = x + 100\n", items(4), {{"y", Type::Any, false}},
                                                 {}, {}, 1);
    std::printf("    one endless item of 4: %lld ms; %s\n", (long long)t.elapsed(), r[1].error.c_str());
    CHECK(r.size() == 4 && r[0].ok && !r[1].ok && r[2].ok && r[3].ok);
    CHECK(r[1].error.find("longer than 1 seconds") != std::string::npos && t.elapsed() < 5000);
    CHECK(!r[3].outputs["y"].empty() && *r[3].outputs["y"][0].asInteger() == 103);
    // Stopped after 0.4 s: the item running and the ones after it say so.
    t.restart();
    r = runPythonBatch(note + "import time\ntime.sleep(0.25)\ny = x\n", items(10), {{"y", Type::Any, false}},
                       [&](const std::string&, double) { return t.elapsed() < 400; }, {}, 20);
    int stopped = 0, okCount = 0;
    for (const ScriptResult& x : r) {
        stopped += x.error == "Stopped.";
        okCount += x.ok;
    }
    std::printf("    stopped: %d done, %d stopped (%lld ms)\n", okCount, stopped, (long long)t.elapsed());
    CHECK(stopped >= 7 && okCount >= 1 && okCount + stopped == 10 && t.elapsed() < 3000);
    // A child killed by a signal, and one that ends itself: their items fail, the others are computed.
    r = runPythonBatch(note + "import signal\nif x == 2:\n    os.kill(os.getpid(), signal.SIGKILL)\nif x == 4:\n    os._exit(5)\ny = x\n", items(6),
                       {{"y", Type::Any, false}}, {}, {}, 20);
    CHECK(r[0].ok && r[1].ok && !r[2].ok && r[3].ok && !r[4].ok && r[5].ok);
    std::printf("    %s / %s\n", r[2].error.c_str(), r[4].error.c_str());
    CHECK(r[2].error.find("signal 9") != std::string::npos && r[4].error.find("exit code 5") != std::string::npos);
    // The pool still works afterwards.
    r = runPythonBatch("y = x * 2\n", items(3), {{"y", Type::Any, false}}, {}, {}, 20);
    CHECK(r[2].ok && *r[2].outputs["y"][0].asInteger() == 4);
    shutdownPythonWorkers();
    usleep(200000);
    // Every python3 that ran an item (and its worker) is gone.
    std::ifstream f(pidFile);
    long pid = 0, parent = 0;
    int count = 0, left = 0;
    while (f >> pid >> parent) {
        ++count;
        left += alive(int(pid)) + alive(int(parent));
    }
    std::printf("    %d runs noted, %d processes left\n", count, left);
    CHECK(count >= 10 && left == 0);
    std::remove(pidFile.c_str());
}

// Item 1: two nodes computed at the same time each get a worker; the answers do not mix.
TEST(py40_two_nodes_at_once)
{
    if (!python()) {
        std::printf("    (no python3: skipped)\n");
        return;
    }
    shutdownPythonWorkers();
    const int before = pythonWorkerCounts().started;
    std::vector<std::vector<std::pair<ScriptPort, Data>>> items;
    for (int i = 0; i < 40; ++i) items.push_back({{{"x", Type::Integer, false}, {Value::integer(i)}}});
    std::vector<ScriptResult> a, b;
    std::thread ta([&] { a = runPythonBatch("import time\ntime.sleep(0.01)\ny = x + 1000\n", items, {{"y", Type::Any, false}}); });
    std::thread tb([&] { b = runPythonBatch("import time\ntime.sleep(0.01)\ny = x + 2000\n", items, {{"y", Type::Any, false}}); });
    ta.join();
    tb.join();
    bool right = a.size() == 40 && b.size() == 40;
    for (int i = 0; right && i < 40; ++i)
        right = a[size_t(i)].ok && b[size_t(i)].ok && *a[size_t(i)].outputs["y"][0].asInteger() == 1000 + i &&
                *b[size_t(i)].outputs["y"][0].asInteger() == 2000 + i;
    CHECK(right);
    CHECK(pythonWorkerCounts().started == before + 2);
    shutdownPythonWorkers();
}

// Item 2: Python's dn makes and changes geometry through run_code's dn: the same objects as the JavaScript node's.
TEST(py40_python_makes_geometry)
{
    if (!python()) {
        std::printf("    (no python3: skipped)\n");
        return;
    }
    const std::vector<ScriptPort> outs = {{"c", Type::Geometry, false}, {"l", Type::Geometry, false}, {"b", Type::Geometry, false},
                                          {"m", Type::Geometry, false}, {"e", Type::Geometry, false}, {"n", Type::Number, false}};
    ON_LineCurve* line = new ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0));
    const std::vector<std::pair<std::string, Data>> vals = {{"k", {Value::geometry(std::shared_ptr<const ON_Geometry>(line))}}};
    Node40 py(false, {{"k", Type::Geometry, false}}, outs,
              "c = dn.map('circle', [((i * 10.0, 0, 0), 1 + i) for i in range(5)])\n"
              "c1 = dn.circle((0, 0, 0), 2)\nc2 = dn.circle((0, 0, 8), 3)\n"
              "l = dn.loft([c1, c2])\n"
              "b = dn.box((0, 0, 0), (4, 5, 6))\n"
              "m = dn.move(dn.sphere((0, 0, 0), 2), (20, 0, 0))\n"
              "e = dn.extrude(k, 5)\n"
              "n = dn.volume(b)\n",
              vals);
    py.compute();
    CHECK(py.st().error.empty());
    if (!py.st().error.empty()) std::printf("    python: %s\n", py.st().error.c_str());
    Node40 js(true, {{"k", Type::Geometry, false}}, outs,
              "c = [0, 1, 2, 3, 4].map(function (i) { return dn.circle([i * 10, 0, 0], 1 + i); });\n"
              "const c1 = dn.circle([0, 0, 0], 2), c2 = dn.circle([0, 0, 8], 3);\n"
              "l = dn.loft([c1, c2]);\n"
              "b = dn.box([0, 0, 0], [4, 5, 6]);\n"
              "m = dn.move(dn.sphere([0, 0, 0], 2), [20, 0, 0]);\n"
              "e = dn.extrude(k, 5);\n"
              "n = dn.volume(b);\n",
              vals);
    js.compute();
    CHECK(js.st().error.empty());
    if (!js.st().error.empty()) std::printf("    js: %s\n", js.st().error.c_str());
    for (size_t o = 0; o < 5; ++o) {
        CHECK(py.out(o).size() == js.out(o).size() && !py.out(o).empty());
        for (size_t i = 0; i < py.out(o).size() && i < js.out(o).size(); ++i) {
            const ON_BoundingBox p = boxOf(py.out(o)[i]), q = boxOf(js.out(o)[i]);
            CHECK(p.IsValid() && p.m_min.DistanceTo(q.m_min) < 1e-9 && p.m_max.DistanceTo(q.m_max) < 1e-9);
        }
    }
    const ON_BoundingBox moved = py.out(3).empty() ? ON_BoundingBox() : boxOf(py.out(3)[0]);
    CHECK(std::abs(moved.Center().x - 20) < 1e-9);  // changed in place: the moved sphere comes out
    CHECK(!py.out(5).empty() && !js.out(5).empty() && toText(py.out(5)[0]) == toText(js.out(5)[0]));
    std::printf("    volume: python %s, javascript %s\n", py.out(5).empty() ? "-" : toText(py.out(5)[0]).c_str(),
                js.out(5).empty() ? "-" : toText(js.out(5)[0]).c_str());
    // A wrong argument is the user's line, with dn's words.
    Node40 bad(false, {}, {{"c", Type::Geometry, false}}, "x = 1\nc = dn.circle((0, 0, 0), 'big')\n", {});
    bad.compute();
    std::printf("    %s\n", bad.st().error.c_str());
    CHECK(bad.st().error.find("line 2:") == 0 && bad.st().error.find("ValueError") != std::string::npos &&
          bad.st().error.find("radius") != std::string::npos);
    Node40 none(false, {}, {{"c", Type::Geometry, false}}, "c = dn.no_such_thing(1)\n", {});
    none.compute();
    CHECK(none.st().error.find("dn has no function noSuchThing") != std::string::npos);
    shutdownPythonWorkers();
}

// Item 2: computed on another thread, as the editor does: dn's model work happens on the model's thread (runOnMain),
// and the result is the same.
TEST(py40_python_geometry_from_another_thread)
{
    if (!python()) {
        std::printf("    (no python3: skipped)\n");
        return;
    }
    std::atomic<int> mainCalls{0};
    Node40 py(false, {{"x", Type::Integer, false}}, {{"c", Type::Geometry, false}, {"r", Type::Number, false}},
              "c = dn.circle((x * 5.0, 0, 0), 1 + x)\nr = dn.bbox(c)['max'][0]\n", {{"x", numbers(20)}});
    py.compute(true, &mainCalls);
    CHECK(py.st().error.empty() && py.out(0).size() == 20 && py.out(1).size() == 20);
    bool right = py.out(1).size() == 20;
    for (size_t i = 0; right && i < 20; ++i) right = std::abs(*py.out(1)[i].asNumber() - (i * 5.0 + 1 + i)) < 1e-9;
    CHECK(right);
    std::printf("    %d calls on the model's thread\n", mainCalls.load());
    CHECK(mainCalls >= 3);  // the session made, the calls, the session ended
    shutdownPythonWorkers();
}

// Item 3: a JavaScript node's items share one model, emptied between items: each sees only its own objects.
TEST(js40_items_share_one_model)
{
    ON_LineCurve* line = new ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0));
    Node40 js(true, {{"x", Type::Integer, false}, {"k", Type::Geometry, false}}, {{"c", Type::Geometry, false}, {"n", Type::Integer, false}},
              "c = dn.circle([x * 5, 0, 0], 1 + x);\nn = dn.objects().length;\n",
              {{"x", numbers(50)}, {"k", {Value::geometry(std::shared_ptr<const ON_Geometry>(line))}}});
    QElapsedTimer t;
    t.start();
    js.compute(true);
    std::printf("    50 items: %lld ms\n", (long long)t.elapsed());
    CHECK(js.st().error.empty() && js.out(0).size() == 50 && js.out(1).size() == 50);
    bool own = js.out(1).size() == 50;
    for (const Value& v : js.out(1)) own = own && *v.asInteger() == 2;  // its input and its circle
    CHECK(own);
    bool placed = js.out(0).size() == 50;
    for (size_t i = 0; placed && i < 50; ++i) placed = std::abs(boxOf(js.out(0)[i]).Center().x - 5.0 * double(i)) < 1e-9;
    CHECK(placed);
    // Globals do not carry over either: one the code adds, one it sets without declaring, one of the library's it
    // replaces, and the drawing state (a translate left in place, a stroke colour, the canvas).
    Node40 g(true, {{"x", Type::Integer, false}}, {{"a", Type::Integer, false}, {"c", Type::Geometry, false}, {"w", Type::Number, false}},
             "var G = (function () { return this; })();\n"
             "a = (typeof G.mine === 'undefined' ? 0 : 1) + (typeof count === 'undefined' ? 0 : 10) + (G.print.mine ? 100 : 0);\n"
             "G.mine = 1;\ncount = 1;\nG.print = function () {}; G.print.mine = 1;\n"
             "w = width;\ncreateCanvas(300, 200);\ntranslate(10, 0);\nstroke(255, 0, 0);\nc = circle(0, 0, 2);\n",
             {{"x", numbers(4)}});
    g.compute();
    if (!g.st().error.empty()) std::printf("    globals: %s\n", g.st().error.c_str());
    for (const std::string& w : g.st().warnings) std::printf("    globals: %s\n", w.c_str());
    bool fresh = g.out(0).size() == 4 && g.out(1).size() == 4 && g.out(2).size() == 4;
    for (const Value& v : g.out(0)) fresh = fresh && *v.asInteger() == 0;
    for (const Value& v : g.out(2)) fresh = fresh && *v.asNumber() == 100;  // the canvas is the starting one again
    const double x0 = g.out(1).empty() ? -1 : boxOf(g.out(1)[0]).Center().x;
    for (const Value& v : g.out(1)) fresh = fresh && std::abs(boxOf(v).Center().x - x0) < 1e-9;  // translate did not add up
    std::printf("    first circle at x %g\n", x0);
    CHECK(fresh && std::abs(x0 - 10) < 1e-9);
}

// Card THREE-JS, item 1: the JavaScript node takes newer syntax too (rewritten once for all its items), and an item's
// error names the line as written.
TEST(js40_newer_syntax_in_a_node)
{
    Node40 js(true, {{"x", Type::Integer, false}}, {{"y", Type::Integer, false}},
              "class Step { size = 3; grow(n) { return {...{v: n}, s: this.size}; } }\n"
              "const r = new Step().grow(x);\n"
              "y = r.v * r.s;\n",
              {{"x", numbers(20)}});
    js.compute();
    if (!js.st().error.empty()) std::printf("    node: %s\n", js.st().error.c_str());
    CHECK(js.st().error.empty() && js.out(0).size() == 20);
    bool right = js.out(0).size() == 20;
    for (size_t i = 0; right && i < 20; ++i) right = *js.out(0)[i].asInteger() == (long long)(i * 3);
    CHECK(right);
    Node40 bad(true, {{"x", Type::Integer, false}}, {{"y", Type::Integer, false}},
               "const o = {...{v: x}};\n\nif (o.v === 2) nothingHere();\ny = o.v;\n", {{"x", numbers(4)}});
    bad.compute();
    bool named = false;
    for (const std::string& w : bad.st().warnings) {
        std::printf("    node: %s\n", w.c_str());
        named = named || (w.find("line 3") != std::string::npos && w.find("nothingHere") != std::string::npos);
    }
    CHECK(named && bad.out(0).size() == 4);
}

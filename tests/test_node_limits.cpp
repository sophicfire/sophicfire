// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card N-A (docs/commands/node_editor_gh.md, "不会再卡死：上限、取消、内存"): a node that would make too much stops before it
// does, says what it would have made and how such graphs are usually fixed; long geometry work gives up at the node's time
// limit or at Stop; a physics solve that flies off says so. Within the limits everything computes as before.
#include <atomic>
#include <chrono>
#include <string>
#include <thread>

#include "core/Document.h"
#include "core/Interrupt.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/Limits.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/Physics.h"
#include "testing.h"
#include "timing.h"

using namespace dn::nodes;
namespace ph = dn::nodes::physics;

namespace {

struct Session {
    dn::Document model;
    Graph g;
    Evaluator ev{g};
    EvalContext ctx;
    Session() { ctx.model = &model; }
    void run() { ev.runAll(ctx); }
    const NodeState& st(NodeId id) const { return *g.state(id); }
    size_t count(NodeId id, size_t o = 0) const
    {
        const NodeState* s = g.state(id);
        return s && o < s->outputs.size() ? s->outputs[o].size() : 0;
    }
};

// The limits as they were, put back when a test is done.
struct KeepLimits {
    RunLimits was = runLimits();
    ~KeepLimits()
    {
        RunLimits def;
        setRunLimits(def);
        setRunLimits(was);
    }
};

// Test kinds: a point object for each run (from A and B, item by item); `perRun` numbers for each run; and one that works
// until it is interrupted (a long piece of geometry work).
void addTestKinds()
{
    static const bool done = [] {
        NodeKind dot;
        dot.key = "test.limits.dot";
        dot.name = "Dot";
        dot.category = "Test";
        dot.inputs = {Port{"A", Type::Number, {Value::number(0)}}, Port{"B", Type::Number, {Value::number(0)}}};
        dot.outputs = {Port{"Dot", Type::Geometry}};
        dot.run = [](RunArgs& a, std::string&) {
            const double x = a.in[0].empty() ? 0 : *a.in[0][0].asNumber(), y = a.in[1].empty() ? 0 : *a.in[1][0].asNumber();
            a.out[0].push_back(Value::geometry(std::make_shared<ON_Point>(ON_3dPoint(x, y, 0))));
            return true;
        };
        registerKind(dot);
        NodeKind many;
        many.key = "test.limits.many";
        many.name = "Many";
        many.category = "Test";
        many.inputs = {Port{"Each", Type::Integer, {Value::integer(10)}}};
        many.outputs = {Port{"Numbers", Type::Number}};
        many.run = [](RunArgs& a, std::string&) {
            const long long n = *a.in[0][0].asInteger();
            for (long long i = 0; i < n; ++i) a.out[0].push_back(Value::number(double(i)));
            return true;
        };
        registerKind(many);
        NodeKind slow;
        slow.key = "test.limits.slow";
        slow.name = "Slow";
        slow.category = "Test";
        slow.inputs = {Port{"X", Type::Number, {Value::number(1)}}};
        slow.outputs = {Port{"Y", Type::Number}};
        slow.run = [](RunArgs& a, std::string& error) {
            const auto t0 = std::chrono::steady_clock::now();
            while (!dn::interrupted())  // geometry work that asks now and then whether to give up
                if (std::chrono::steady_clock::now() - t0 > std::chrono::seconds(20)) {
                    error = "never interrupted";
                    return false;
                }
            a.out[0].push_back(Value::number(1));
            return true;
        };
        registerKind(slow);
        return true;
    }();
    (void)done;
}

Data numbers(int n)
{
    Data d;
    for (int i = 0; i < n; ++i) d.push_back(Value::number(i));
    return d;
}

// A: `branches` branches of one number (as a grafted list), B: one plain list of `items` numbers: every branch takes the
// whole of B (branches × items runs).
NodeId crossed(Session& s, int branches, int items)
{
    addTestKinds();
    const NodeId a = s.g.add("number"), b = s.g.add("number"), d = s.g.add("test.limits.dot");
    s.g.setValue(a, "Value", numbers(branches));
    s.g.setValue(b, "Value", numbers(items));
    s.g.connect(a, "Value", d, "A");
    s.g.connect(b, "Value", d, "B");
    s.g.setModifiers(d, false, "A", ModGraft);
    return d;
}

}  // namespace

TEST(node_limits_1_within_the_limits_computes_as_before)
{
    KeepLimits keep;
    Session s;
    const NodeId d = crossed(s, 37, 38);  // 1,406 runs
    s.run();
    CHECK(s.st(d).error.empty());
    CHECK(s.count(d) == 37 * 38);
}

TEST(node_limits_2_too_many_results_stop_before_running)
{
    KeepLimits keep;
    RunLimits l;
    l.runs = 1000;
    l.objects = 1000000;
    setRunLimits(l);
    Session s;
    const NodeId d = crossed(s, 37, 38);  // 1,406 runs > 1,000
    const double before = dn::processMemoryMB();
    s.run();
    const std::string& e = s.st(d).error;
    CHECK(e.find("Would make 1406 results") != std::string::npos);
    CHECK(e.find("limit of 1000") != std::string::npos);
    CHECK(e.find("Graft") != std::string::npos && e.find("Flatten") != std::string::npos);
    CHECK(e.find("A: 37 branches") != std::string::npos && e.find("B: 1 branches, 38 items") != std::string::npos);
    CHECK(s.count(d) == 0 && s.st(d).runs == 0);  // stopped before its first run
    CHECK(dn::processMemoryMB() < before + 50);
}

TEST(node_limits_3_too_many_objects_for_the_recompute)
{
    KeepLimits keep;
    RunLimits l;
    l.objects = 1000;
    setRunLimits(l);
    Session s;
    const NodeId first = crossed(s, 20, 30);  // 600 objects: fine
    s.run();
    CHECK(s.st(first).error.empty() && s.count(first) == 600);
    // A second node of 600 more: the graph would hold 1,200.
    const NodeId second = crossed(s, 30, 20);
    s.run();
    CHECK(s.count(first) == 600);
    CHECK(s.st(second).error.find("Would make about 600 objects; with the 600 the graph holds already") != std::string::npos);
    CHECK(s.count(second) == 0);
    // Raised, it computes.
    l.objects = 5000;
    setRunLimits(l);
    s.g.markDirty(second);
    s.run();
    CHECK(s.st(second).error.empty() && s.count(second) == 600);
}

TEST(node_limits_4_too_many_values_stop_part_way)
{
    KeepLimits keep;
    RunLimits l;
    l.runs = 1000;  // values: 10,000
    setRunLimits(l);
    addTestKinds();
    Session s;
    const NodeId n = s.g.add("number"), m = s.g.add("test.limits.many");
    s.g.setValue(n, "Value", {Value::integer(500)});
    s.g.connect(n, "Value", m, "Each");
    s.run();
    CHECK(s.st(m).error.empty() && s.count(m) == 500);
    // 100 runs of 500 values each: stopped after 21 runs (10,500 values), nothing kept.
    const NodeId many = s.g.add("number");
    s.g.setValue(many, "Value", Data(100, Value::integer(500)));
    s.g.connect(many, "Value", m, "Each");
    s.run();
    CHECK(s.st(m).error.find("Stopped after 21 of 100 runs") != std::string::npos);
    CHECK(s.count(m) == 0);
}

TEST(node_limits_5_time_limit_interrupts_long_work)
{
    KeepLimits keep;
    RunLimits l;
    l.seconds = 1;
    setRunLimits(l);
    addTestKinds();
    Session s;
    const NodeId slow = s.g.add("test.limits.slow");
    const testing::Stopwatch clock;
    s.run();
    const double took = clock.wall();
    // Card 75D: the limit is wall time, so the stop comes after 1 s; how soon after stretches with the load.
    CHECK(took > 0.9 && took < 1 + clock.limit(4));
    CHECK(s.st(slow).error.find("Stopped after 1 s, the time limit for one node") != std::string::npos);
    CHECK(s.count(slow) == 0 && !s.st(slow).dirty);
}

TEST(node_limits_6_stop_interrupts_long_work)
{
    KeepLimits keep;
    addTestKinds();
    Session s;
    std::atomic<bool> cancel{false};
    s.ctx.cancel = &cancel;
    s.ctx.progress = [&](const std::string&, double) { return !cancel.load(); };
    const NodeId slow = s.g.add("test.limits.slow");
    std::thread stopper([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        cancel = true;
    });
    const testing::Stopwatch clock;
    s.run();
    stopper.join();
    CHECK(clock.wall() < 0.2 + clock.limit(2.8));  // card 75D: stopped 0.2 s in; how soon it notices stretches with the load
    CHECK(s.st(slow).error == "Stopped.");
    CHECK(!dn::interrupted());  // no scope left open on this thread
}

TEST(node_limits_7_interrupt_scope_rules)
{
    CHECK(!dn::interrupted());  // no scope: never
    {
        dn::InterruptScope scope(std::chrono::steady_clock::now() - std::chrono::seconds(1), nullptr);
        CHECK(dn::interrupted() && scope.reason() == dn::InterruptReason::Time);
        {
            dn::InterruptScope inner(std::chrono::steady_clock::time_point::max(), nullptr);
            CHECK(!dn::interrupted());  // the innermost scope decides
        }
        CHECK(dn::interrupted());
    }
    CHECK(!dn::interrupted());
    // Memory: a limit below what this process uses already gives up.
    {
        dn::InterruptScope scope(std::chrono::steady_clock::time_point::max(), nullptr, 1);
        CHECK(dn::interrupted() && scope.reason() == dn::InterruptReason::Memory);
    }
    CHECK(dn::processMemoryMB() > 1);
    // Limits: values at or below zero keep the one in use.
    KeepLimits keep;
    RunLimits l{0, 0, 0, 0};
    l.seconds = 5;
    const RunLimits used = setRunLimits(l);
    CHECK(used.seconds == 5 && used.runs == keep.was.runs && used.objects == keep.was.objects);
}

TEST(node_limits_8_physics_divergence_is_an_error)
{
    // A load far too strong for anything to hold: the points fly off.
    std::vector<ON_3dPoint> pts{ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0)};
    ph::Solver wild;
    wild.setup({ph::load(pts, ON_3dVector(0, 0, 1e12), 1)}, {});
    wild.run(100);
    CHECK(wild.diverged());
    // A calm one does not.
    ph::Solver calm;
    calm.setup({ph::length(ON_Line(pts[0], pts[1]), 2, -1, -1, 1)}, {});
    calm.run(200);
    CHECK(!calm.diverged());
}

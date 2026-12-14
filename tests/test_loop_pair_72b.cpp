// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72B (docs/commands/batch72_node_ecosystem.md, "72B 循环和状态"): the Loop Start / Loop End pair. N rounds of a
// known iteration give the analytic result (a number doubled, a curve subdivided); Until stops at the right round; Rounds
// and Max Seconds stop it and say the round; Stop works; kept rounds are scrubbed with Loop Round and made into storyboard
// frames; loops nest whole and overlapping pairs are refused; the file keeps them; they work in a subnet, through op=build
// and in a 71F node tool.
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <unistd.h>
#include <chrono>
#include <filesystem>

#include "core/Document.h"
#include "core/LoopStoryboard.h"
#include "core/NodeTools.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/Json.h"
#include "core/nodes/Limits.h"
#include "core/nodes/LoopPair.h"
#include "core/nodes/ModelRefs.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/Subnet.h"
#include "testing.h"
#include "timing.h"

using namespace dn::nodes;

namespace {

struct Run {
    dn::Document model;
    Graph g;
    EvalContext ctx;
    Run() { ctx.model = &model; }
    void run()
    {
        Evaluator ev(g);
        ev.runAll(ctx);
    }
    std::vector<double> numbers(NodeId id, const char* port) const
    {
        std::vector<double> v;
        const NodeKind* k = g.kindOf(id);
        const int o = k ? k->outputIndex(port) : -1;
        CHECK(o >= 0);
        const NodeState* s = g.state(id);
        if (!s || o < 0 || size_t(o) >= s->outputs.size()) return v;
        for (const Value& x : s->outputs[size_t(o)])
            if (const auto c = convert(x, Type::Number)) v.push_back(*c->asNumber());
        return v;
    }
    std::string text(NodeId id, const char* port) const
    {
        const NodeKind* k = g.kindOf(id);
        const int o = k ? k->outputIndex(port) : -1;
        const NodeState* s = g.state(id);
        if (!s || o < 0 || size_t(o) >= s->outputs.size() || s->outputs[size_t(o)].empty()) return {};
        return toText(s->outputs[size_t(o)].front());
    }
    std::string error(NodeId id) const
    {
        const NodeState* s = g.state(id);
        return s ? s->error : "no state";
    }
    std::string warnings(NodeId id) const
    {
        const NodeState* s = g.state(id);
        std::string w;
        if (s)
            for (const std::string& x : s->warnings) w += x + "\n";
        return w;
    }
};

bool same(const std::vector<double>& a, std::initializer_list<double> b)
{
    if (a.size() != b.size()) return false;
    size_t i = 0;
    for (double x : b)
        if (std::abs(a[i++] - x) > 1e-9) return false;
    return true;
}

NodeId number(Graph& g, double v, double y = 0)
{
    const NodeId n = g.add("number", 0, y);
    g.setValue(n, "Value", {Value::number(v)});
    return n;
}

NodeId expr(Graph& g, const char* text, double y = 0)
{
    const NodeId e = g.add("expression", 400, y);
    g.setValue(e, "Expression", {Value::text(text)});
    return e;
}

// number -> Loop Start -> x * 2 -> Loop End (Rounds), the pair's ids.
struct Doubling {
    NodeId x0 = 0, start = 0, twice = 0, end = 0;
};
Doubling doubling(Graph& g, double from, long long rounds, bool keep = false)
{
    Doubling d;
    d.x0 = number(g, from);
    d.start = g.add(kLoopStartKind, 200, 0);
    d.twice = expr(g, "x * 2");
    d.end = g.add(kLoopEndKind, 600, 0);
    CHECK(g.connect(d.x0, "Value", d.start, "A"));
    CHECK(g.connect(d.start, "A", d.twice, "x"));
    CHECK(g.connect(d.start, "Loop", d.end, "Loop"));
    CHECK(g.connect(d.twice, "Result", d.end, "A"));
    g.setValue(d.end, "Rounds", {Value::integer(rounds)});
    if (keep) g.setValue(d.end, "Keep", {Value::boolean(true)});
    return d;
}

std::string scratchFolder()
{
    char tmpl[] = "/tmp/dn72b-test-XXXXXX";
    const char* d = mkdtemp(tmpl);
    return d ? std::string(d) : std::string("/tmp/dn72b-test");
}

}  // namespace

// N rounds of doubling give 2^N; Rounds 0 gives what came in; Round counts 0, 1, 2 ...; the inside is the node between.
TEST(loop_72b_1_rounds_analytic)
{
    Run r;
    const Doubling d = doubling(r.g, 1, 5);
    r.run();
    CHECK(r.error(d.end).empty());
    CHECK(same(r.numbers(d.end, "A"), {32}));
    CHECK(same(r.numbers(d.end, "Rounds"), {5}));
    CHECK(r.text(d.end, "Stopped By") == "rounds");
    const LoopRegion reg = loopRegion(r.g, d.end);
    CHECK(reg.error.empty() && reg.start == d.start && reg.inside == std::vector<NodeId>{d.twice});
    // The inside in the graph shows round 0 (what came in, doubled once).
    CHECK(same(r.numbers(d.twice, "Result"), {2}));
    for (long long n : {0LL, 1LL, 2LL, 10LL}) {
        r.g.setValue(d.end, "Rounds", {Value::integer(n)});
        r.run();
        CHECK(same(r.numbers(d.end, "A"), {std::pow(2.0, double(n))}));
        CHECK(same(r.numbers(d.end, "Rounds"), {double(n)}));
    }
    // Round: x + round, from 0, four rounds: 0 + 0 + 1 + 2 + 3.
    Run c;
    const NodeId x0 = number(c.g, 0);
    const NodeId s = c.g.add(kLoopStartKind, 200, 0);
    const NodeId add = expr(c.g, "x + a");
    const NodeId e = c.g.add(kLoopEndKind, 600, 0);
    CHECK(c.g.connect(x0, "Value", s, "A"));
    CHECK(c.g.connect(s, "A", add, "x"));
    CHECK(c.g.connect(s, "Round Index", add, "a"));
    CHECK(c.g.connect(s, "Loop", e, "Loop"));
    CHECK(c.g.connect(add, "Result", e, "A"));
    c.g.setValue(e, "Rounds", {Value::integer(4)});
    c.run();
    CHECK(same(c.numbers(e, "A"), {6}));
    // MCP's line for it.
    const auto lines = loopLines(c.g);
    CHECK(lines.size() == 1 && lines[0].find("4 rounds, stopped by rounds") != std::string::npos && lines[0].find("1 nodes inside") != std::string::npos);
}

// Two streams: a curve subdivided N times (each segment halved) and its segment count: 2^N segments, 2^N + 1 points.
TEST(loop_72b_2_subdivide_curve_streams)
{
    Run r;
    const NodeId line = r.g.add("crv.line", 0, 0);
    const NodeId n0 = number(r.g, 1, 100);
    const NodeId s = r.g.add(kLoopStartKind, 200, 0);
    r.g.setValue(s, "Streams", {Value::integer(2)});  // the kind follows its Streams
    CHECK(r.g.node(s)->kind == "loop.start:2" && r.g.kindOf(s)->inputs.size() == 3);
    const NodeId dbl = expr(r.g, "x * 2", 100);
    const NodeId div = r.g.add("crv.divide", 400, 0);
    const NodeId pl = r.g.add("crv.polyline", 600, 0);
    const NodeId e = r.g.add(kLoopEndKind, 800, 0);
    r.g.setValue(e, "Streams", {Value::integer(2)});
    CHECK(r.g.node(e)->kind == "loop.end:2" && r.g.kindOf(e)->outputs.size() == 6);
    CHECK(r.g.connect(line, "Line", s, "A"));
    CHECK(r.g.connect(n0, "Value", s, "B"));
    CHECK(r.g.connect(s, "B", dbl, "x"));
    CHECK(r.g.connect(s, "A", div, "Curve"));
    CHECK(r.g.connect(dbl, "Result", div, "Count"));
    CHECK(r.g.connect(div, "Points", pl, "Points"));
    CHECK(r.g.connect(s, "Loop", e, "Loop"));
    CHECK(r.g.connect(pl, "Polyline", e, "A"));
    CHECK(r.g.connect(dbl, "Result", e, "B"));
    for (int n : {1, 3, 6}) {
        r.g.setValue(e, "Rounds", {Value::integer(n)});
        r.run();
        CHECK(r.error(e).empty());
        const auto geo = r.g.geometryOf(e);
        CHECK(geo.size() == 1);
        const auto* c = geo.empty() ? nullptr : ON_PolylineCurve::Cast(geo.front().get());
        CHECK(c && c->PointCount() == (1 << n) + 1);
        if (c) CHECK(std::abs(c->PointAt(c->Domain().Max()).x - 10) < 1e-9);
        CHECK(same(r.numbers(e, "B"), {double(1 << n)}));
    }
    // The file keeps both kinds and their streams: read back, the same result.
    Run back;
    CHECK(readGraph(writeGraph(r.g), back.g));
    back.run();
    CHECK(back.g.node(e)->kind == "loop.end:2");
    const auto geo = back.g.geometryOf(e);
    const auto* c = geo.empty() ? nullptr : ON_PolylineCurve::Cast(geo.front().get());
    CHECK(c && c->PointCount() == 65);
    // Streams that do not agree are refused on the Loop End.
    r.g.setValue(e, "Streams", {Value::integer(3)});
    r.run();
    CHECK(r.error(e).find("set Streams the same on both") != std::string::npos);
}

// Until: halved until under 1 stops after round 7 (100 / 2^7 = 0.78125); Rounds caps it ("max rounds"); Max Seconds
// stops it between rounds and says after which round.
TEST(loop_72b_3_until_and_limits)
{
    Run r;
    const NodeId x0 = number(r.g, 100);
    const NodeId s = r.g.add(kLoopStartKind, 200, 0);
    const NodeId half = expr(r.g, "x / 2");
    const NodeId small = r.g.add("maths.smaller", 500, 100);
    const NodeId e = r.g.add(kLoopEndKind, 800, 0);
    CHECK(r.g.connect(x0, "Value", s, "A"));
    CHECK(r.g.connect(s, "A", half, "x"));
    CHECK(r.g.connect(half, "Result", small, "A"));
    r.g.setValue(small, "B", {Value::number(1)});
    CHECK(r.g.connect(s, "Loop", e, "Loop"));
    CHECK(r.g.connect(half, "Result", e, "A"));
    CHECK(r.g.connect(small, "Smaller", e, "Until"));
    r.g.setValue(e, "Rounds", {Value::integer(100)});
    r.run();
    CHECK(same(r.numbers(e, "A"), {0.78125}));
    CHECK(same(r.numbers(e, "Rounds"), {7}));
    CHECK(r.text(e, "Stopped By") == "until: after round 7");
    CHECK(loopLines(r.g)[0].find("7 rounds, stopped by until: after round 7") != std::string::npos);
    // Rounds 5 comes first: it says so.
    r.g.setValue(e, "Rounds", {Value::integer(5)});
    r.run();
    CHECK(same(r.numbers(e, "Rounds"), {5}));
    CHECK(r.text(e, "Stopped By") == "max rounds: after round 5");
    CHECK(r.warnings(e).find("Until never held within Rounds (5)") != std::string::npos);
    // Max Seconds: a million rounds of x + 1 stop after 0.2 s, between rounds, with the round in the answer.
    Run t;
    const NodeId y0 = number(t.g, 0);
    const NodeId ts = t.g.add(kLoopStartKind, 200, 0);
    const NodeId inc = expr(t.g, "x + 1");
    const NodeId te = t.g.add(kLoopEndKind, 600, 0);
    CHECK(t.g.connect(y0, "Value", ts, "A"));
    CHECK(t.g.connect(ts, "A", inc, "x"));
    CHECK(t.g.connect(ts, "Loop", te, "Loop"));
    CHECK(t.g.connect(inc, "Result", te, "A"));
    t.g.setValue(te, "Rounds", {Value::integer(1000000)});
    t.g.setValue(te, "Max Seconds", {Value::number(0.2)});
    const auto t0 = std::chrono::steady_clock::now();
    t.run();
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    CHECK(t.error(te).empty());
    const auto rounds = t.numbers(te, "Rounds");
    const auto value = t.numbers(te, "A");
    CHECK(rounds.size() == 1 && rounds[0] > 10 && rounds[0] < 1000000);
    CHECK(value.size() == 1 && !rounds.empty() && value[0] == rounds[0]);  // x + 1 each round: the value is the round count
    CHECK(t.text(te, "Stopped By").rfind("time: after round ", 0) == 0);
    CHECK(t.warnings(te).find("Max Seconds (0.2 s) passed") != std::string::npos);
    CHECK(took < testing::loadScaled(1.5));
    std::printf("    max seconds 0.2: %.0f rounds in %.3f s\n", rounds.empty() ? 0.0 : rounds[0], took);
    // The node time limit above it all (0.3 s here, Max Seconds off): it fails with the node limit's reason.
    t.g.setValue(te, "Max Seconds", {Value::number(0)});
    const RunLimits was = runLimits();
    RunLimits quick = was;
    quick.seconds = 0.3;
    setRunLimits(quick);
    t.run();
    setRunLimits(was);
    CHECK(t.error(te).find("longer than one node may") != std::string::npos);
}

// Stop: the progress callback (the editor's Stop) and the cancel flag (another thread's) stop it with the round.
TEST(loop_72b_4_stop)
{
    Run r;
    const Doubling d = doubling(r.g, 1, 1000000);
    r.g.setValue(d.end, "Max Seconds", {Value::number(0)});
    r.g.setValue(d.twice, "Expression", {Value::text("x + 1")});
    int calls = 0;
    r.ctx.progress = [&](const std::string&, double) { return ++calls < 50; };
    r.run();
    // Card 77J: Stop keeps the rounds done (it used to fail the node and drop them).
    CHECK(r.error(d.end).empty());
    CHECK(r.text(d.end, "Stopped By").rfind("stopped: after round ", 0) == 0);
    CHECK(!r.numbers(d.end, "Rounds").empty() && r.numbers(d.end, "Rounds")[0] >= 1);
    CHECK(r.warnings(d.end).find("rounds done are kept") != std::string::npos);
    CHECK(calls == 50);
    std::atomic<bool> cancel{false};
    calls = 0;
    r.ctx.progress = [&](const std::string&, double) {
        if (++calls > 300) cancel = true;
        return true;
    };
    r.ctx.cancel = &cancel;
    r.g.markDirty(d.end);
    const auto t0 = std::chrono::steady_clock::now();
    r.run();
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    CHECK(r.text(d.end, "Stopped By").rfind("stopped: after round ", 0) == 0 || r.g.state(d.end)->stopped);  // card 77J
    CHECK(took < testing::loadScaled(5));
    r.ctx.cancel = nullptr;
    r.ctx.progress = nullptr;
}

// Keep: every round on Kept A ({r;...}); Loop Round picks one (a slider's value) without computing the loop again; the
// rounds become storyboard frames.
TEST(loop_72b_5_keep_scrub_storyboard)
{
    Run r;
    const Doubling d = doubling(r.g, 1, 5, true);
    const NodeId slider = r.g.add("number", 600, 200);
    r.g.setValue(slider, "Value", {Value::number(2)});
    const NodeId pick = r.g.add(kLoopRoundKind, 900, 0);
    CHECK(r.g.connect(d.end, "Kept A", pick, "Kept"));
    CHECK(r.g.connect(slider, "Value", pick, "Round Index"));
    r.run();
    CHECK(same(r.numbers(d.end, "Kept A"), {1, 2, 4, 8, 16, 32}));
    CHECK(r.g.state(d.end)->trees[1].branches.size() == 6 && r.g.state(d.end)->trees[1].branches[3].path == Path({3, 0}));
    CHECK(same(r.numbers(pick, "Data"), {4}));
    CHECK(same(r.numbers(pick, "Rounds"), {6}));
    const unsigned loopRev = r.g.state(d.end)->revision;
    for (auto [at, want] : {std::pair{0.0, 1.0}, {5.0, 32.0}, {-1.0, 32.0}, {-2.0, 16.0}, {3.0, 8.0}}) {
        r.g.setValue(slider, "Value", {Value::number(at)});
        r.run();
        CHECK(same(r.numbers(pick, "Data"), {want}));
    }
    CHECK(r.g.state(d.end)->revision == loopRev);  // scrubbing did not compute the loop again
    r.g.setValue(slider, "Value", {Value::number(9)});
    r.run();
    CHECK(same(r.numbers(pick, "Data"), {32}) && r.warnings(pick).find("was not kept") != std::string::npos);
    // Keep off: nothing kept.
    r.g.setValue(d.end, "Keep", {Value::boolean(false)});
    r.run();
    CHECK(r.numbers(d.end, "Kept A").empty());
    std::string why;
    CHECK(keptRounds(r.g, d.end, 0, &why).empty() && why.find("Keep") != std::string::npos);
    r.g.setValue(d.end, "Keep", {Value::boolean(true)});
    r.run();
    const auto rounds = keptRounds(r.g, d.end, 0);
    CHECK(rounds.size() == 6 && rounds[5].size() == 1);
    // Frames: every round when few, else spread with the first and last.
    CHECK(dn::board::loopFrameRounds(6, 8) == std::vector<int>({0, 1, 2, 3, 4, 5}));
    const auto spread = dn::board::loopFrameRounds(100, 5);
    CHECK(spread.size() == 5 && spread.front() == 0 && spread.back() == 99);
    std::vector<dn::board::RoundShot> shots;
    for (int k : {0, 2, 5}) shots.push_back({k, std::string("\x89PNG fake ") + std::to_string(k), "1 number"});
    const dn::board::Board b = dn::board::loopBoard("Loop End 4", shots, dn::json::Value());
    std::string bad;
    const auto back = dn::board::readBoard(dn::board::boardJson(b), &bad);
    CHECK(back.has_value());
    if (back) {
        CHECK(back->frames.size() == 3 && back->state == "done");
        CHECK(back->frames[1].title == "Round 2" && back->frames[1].built && !back->frames[1].result.empty());
        CHECK(back->frames[0].does.find("comes into the loop") != std::string::npos && back->frames[2].method == "Loop");
        CHECK(back->frames[2].source == "user" && back->frames[2].targets == "Loop End 4");
    }
}

// A loop inside a loop's inside runs whole in each round of the outer one (1 doubled twice, three times over: 64);
// pairs that overlap are refused on both ends; a start feeding two ends is refused.
TEST(loop_72b_6_nesting_and_overlap)
{
    Run r;
    const NodeId x0 = number(r.g, 1);
    const NodeId s1 = r.g.add(kLoopStartKind, 200, 0);
    const NodeId s2 = r.g.add(kLoopStartKind, 400, 0);
    const NodeId twice = expr(r.g, "x * 2");
    const NodeId e2 = r.g.add(kLoopEndKind, 800, 0);
    const NodeId e1 = r.g.add(kLoopEndKind, 1000, 0);
    CHECK(r.g.connect(x0, "Value", s1, "A"));
    CHECK(r.g.connect(s1, "A", s2, "A"));
    CHECK(r.g.connect(s2, "A", twice, "x"));
    CHECK(r.g.connect(s2, "Loop", e2, "Loop"));
    CHECK(r.g.connect(twice, "Result", e2, "A"));
    CHECK(r.g.connect(e2, "A", e1, "A"));
    CHECK(r.g.connect(s1, "Loop", e1, "Loop"));
    r.g.setValue(e2, "Rounds", {Value::integer(2)});
    r.g.setValue(e1, "Rounds", {Value::integer(3)});
    r.run();
    CHECK(r.error(e1).empty() && r.error(e2).empty());
    CHECK(same(r.numbers(e1, "A"), {64}));
    CHECK(same(r.numbers(e2, "A"), {4}));  // in the graph: the inner loop on the outer's round 0
    const LoopRegion outer = loopRegion(r.g, e1);
    CHECK(outer.error.empty() && outer.inside == std::vector<NodeId>({s2, twice, e2}));

    // Overlap: s1 ... s2 ... e1 ... e2 (the first loop's inside holds s2, whose end is outside it).
    Run o;
    const NodeId a0 = number(o.g, 1);
    const NodeId os1 = o.g.add(kLoopStartKind, 200, 0);
    const NodeId mid = expr(o.g, "x + 1");
    const NodeId os2 = o.g.add(kLoopStartKind, 400, 0);
    const NodeId tail = expr(o.g, "x * 3", 100);
    const NodeId oe1 = o.g.add(kLoopEndKind, 800, 0);
    const NodeId oe2 = o.g.add(kLoopEndKind, 1000, 0);
    CHECK(o.g.connect(a0, "Value", os1, "A"));
    CHECK(o.g.connect(os1, "A", mid, "x"));
    CHECK(o.g.connect(mid, "Result", os2, "A"));
    CHECK(o.g.connect(os2, "A", tail, "x"));
    CHECK(o.g.connect(tail, "Result", oe1, "A"));
    CHECK(o.g.connect(os1, "Loop", oe1, "Loop"));
    CHECK(o.g.connect(oe1, "A", oe2, "A"));
    CHECK(o.g.connect(os2, "Loop", oe2, "Loop"));
    o.run();
    CHECK(o.error(oe1).find("The loops overlap") != std::string::npos);
    CHECK(o.error(oe2).find("The loops overlap") != std::string::npos);
    // One start, two ends.
    Run t;
    const Doubling d = doubling(t.g, 1, 3);
    const NodeId other = t.g.add(kLoopEndKind, 600, 200);
    CHECK(t.g.connect(d.start, "Loop", other, "Loop"));
    CHECK(t.g.connect(d.twice, "Result", other, "A"));
    t.run();
    CHECK(t.error(d.end).find("one Loop Start goes with one Loop End") != std::string::npos);
    // No start wired.
    Run u;
    const NodeId lone = u.g.add(kLoopEndKind, 0, 0);
    u.run();
    CHECK(u.error(lone).find("Wire a Loop Start") != std::string::npos);
}

// A node inside that fails stops the loop, saying the round and the node.
TEST(loop_72b_7_error_inside)
{
    Run r;
    const Doubling d = doubling(r.g, 4, 10);
    // sqrt(x - 1): 4 -> 1.73 -> 0.856 -> fails (negative) in round 2.
    r.g.setValue(d.twice, "Expression", {Value::text("sqrt(x - 1)")});
    r.run();
    CHECK(r.error(d.end).empty());
    CHECK(r.text(d.end, "Stopped By").rfind("error: after round 2", 0) == 0);
    CHECK(r.warnings(d.end).find("Round 2: inside, Expression") != std::string::npos);
    CHECK(same(r.numbers(d.end, "Rounds"), {2}));
}

// A loop pair inside a subnet's inside; op=build makes one (Streams set before the links name B).
TEST(loop_72b_8_subnet_and_build)
{
    Run r;
    Graph inner;
    auto io = [&](bool input, const std::string& name, double y) {
        Node n;
        n.kind = input ? kSubnetInput : kSubnetOutput;
        n.x = input ? 0 : 900;
        n.y = y;
        n.props["name"] = name;
        n.props["type"] = "Number";
        return inner.insert(std::move(n));
    };
    const NodeId xIn = io(true, "X", 0);
    const NodeId yOut = io(false, "Y", 0);
    const NodeId s = inner.add(kLoopStartKind, 200, 0);
    const NodeId tw = inner.add("expression", 400, 0);
    inner.setValue(tw, "Expression", {Value::text("x * 2")});
    const NodeId e = inner.add(kLoopEndKind, 600, 0);
    CHECK(inner.connect(xIn, "Value", s, "A"));
    CHECK(inner.connect(s, "A", tw, "x"));
    CHECK(inner.connect(s, "Loop", e, "Loop"));
    CHECK(inner.connect(tw, "Result", e, "A"));
    CHECK(inner.connect(e, "A", yOut, "Value"));
    inner.setValue(e, "Rounds", {Value::integer(5)});
    const NodeId sub = r.g.add(kSubnetKind, 300, 0);
    CHECK(setInnerGraph(r.g, sub, inner));
    const NodeId three = number(r.g, 3);
    CHECK(r.g.connect(three, "Value", sub, "X"));
    r.run();
    CHECK(r.error(sub).empty());
    CHECK(same(r.numbers(sub, "Y"), {96}));

    Graph g;
    const BuildResult b = buildGraph(g, *dn::json::parse(R"({"nodes": [
        {"name": "w", "kind": "number", "set": {"Value": 4}},
        {"name": "n", "kind": "number", "set": {"Value": 0}},
        {"name": "s", "kind": "loop.start", "set": {"Streams": 2}},
        {"name": "grow", "kind": "expression", "set": {"Expression": "x * 1.5"}},
        {"name": "count", "kind": "expression", "set": {"Expression": "x + 1"}},
        {"name": "e", "kind": "loop.end", "set": {"Streams": 2, "Rounds": 4, "Keep": true}}],
        "links": ["w.Value -> s.A", "n.Value -> s.B", "s.A -> grow.x", "s.B -> count.x", "s.Loop -> e.Loop",
                  "grow.Result -> e.A", "count.Result -> e.B"]})"));
    CHECK(b.ok);
    if (!b.ok) std::printf("    build: %s\n", b.error.c_str());
    Run br;
    br.g = g;
    br.run();
    const NodeId be = findNamedNode(br.g, "e");
    CHECK(be && br.g.node(be)->kind == "loop.end:2");
    CHECK(same(br.numbers(be, "A"), {4 * 1.5 * 1.5 * 1.5 * 1.5}));
    CHECK(same(br.numbers(be, "B"), {4}));
    CHECK(same(br.numbers(be, "Kept B"), {0, 1, 2, 3, 4}));
}

// Card 71F: a graph with a loop saved as a node tool and run as a command: the box scaled twice three times (x8).
TEST(loop_72b_9_node_tool)
{
    namespace nt = dn::nodetools;
    Graph g;
    const NodeId pick = g.add("model.pick", 0, 0);
    g.setProp(pick, "name", "Shape");
    const NodeId times = number(g, 3, 100);
    g.setProp(times, "name", "Times");
    const NodeId s = g.add(kLoopStartKind, 200, 0);
    const NodeId sc = g.add("xf.scale", 400, 0);
    const NodeId e = g.add(kLoopEndKind, 600, 0);
    CHECK(g.connect(pick, "Geometry", s, "A"));
    CHECK(g.connect(s, "A", sc, "Geometry"));
    CHECK(g.connect(s, "Loop", e, "Loop"));
    CHECK(g.connect(sc, "Geometry", e, "A"));
    CHECK(g.connect(times, "Value", e, "Rounds"));
    for (NodeId n : {pick, times, s, sc}) g.setPreview(n, false);
    const std::string folder = scratchFolder();
    for (const nt::NodeTool& t : nt::tools()) nt::unregisterTool(t.command);
    nt::setFolder(folder);
    nt::MakeRequest req;
    req.graph = writeGraph(g);
    req.command = "LoopScaleTest";
    std::string why;
    const auto tool = nt::makeTool(req, &why);
    CHECK(tool.has_value());
    if (!tool) {
        std::printf("    makeTool: %s\n", why.c_str());
        return;
    }
    CHECK(tool->option("Times") != nullptr);
    dn::Document doc;
    ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(1, 1, 0), ON_3dPoint(0, 1, 0), ON_3dPoint(0, 0, 1), ON_3dPoint(1, 0, 1), ON_3dPoint(1, 1, 1), ON_3dPoint(0, 1, 1)};
    const dn::ObjectId box = doc.add(*std::unique_ptr<ON_Brep>(ON_BrepBox(c)));
    for (auto [n, size] : {std::pair{"3", 8.0}, {"1", 2.0}, {"0", 1.0}}) {
        const nt::RunResult res = nt::compute(*tool, doc, {{objectUuidText(*doc.find(box))}}, {{"Times", n}});
        CHECK(res.ok && res.geometry.size() == 1);
        if (res.geometry.size() == 1) {
            const ON_BoundingBox bb = res.geometry[0]->BoundingBox();
            CHECK(std::abs(bb.m_max.x - size) < 1e-9 && std::abs(bb.m_max.z - size) < 1e-9);
        }
    }
    std::error_code ec;
    std::filesystem::remove_all(folder, ec);
}

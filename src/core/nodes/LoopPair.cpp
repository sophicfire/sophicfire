// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72B (docs/commands/batch72_node_ecosystem.md, "72B 循环和状态"): Loop Start, Loop End and Loop Round.
#include "core/nodes/LoopPair.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <deque>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <unordered_set>

#include "core/Tr.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/LoopBlocks.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes {

using namespace kindlib;

namespace {

// The words these kinds show, for translation.
[[maybe_unused]] const char* const kLoopPairWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Loop Start"), QT_TRANSLATE_NOOP("DNURBS", "Loop End"),    QT_TRANSLATE_NOOP("DNURBS", "Loop Round"),
    QT_TRANSLATE_NOOP("DNURBS", "Streams"),    QT_TRANSLATE_NOOP("DNURBS", "Rounds"),      QT_TRANSLATE_NOOP("DNURBS", "Until"),
    QT_TRANSLATE_NOOP("DNURBS", "Max Seconds"), QT_TRANSLATE_NOOP("DNURBS", "Stopped By"), QT_TRANSLATE_NOOP("DNURBS", "Kept"), QT_TRANSLATE_NOOP("DNURBS", "Round Index"),
    QT_TRANSLATE_NOOP("DNURBS", "Kept A"),     QT_TRANSLATE_NOOP("DNURBS", "Kept B"),      QT_TRANSLATE_NOOP("DNURBS", "Kept C"),
    QT_TRANSLATE_NOOP("DNURBS", "Kept D"),     QT_TRANSLATE_NOOP("DNURBS", "Kept E"),      QT_TRANSLATE_NOOP("DNURBS", "Kept F"),
    QT_TRANSLATE_NOOP("DNURBS", "Kept G"),     QT_TRANSLATE_NOOP("DNURBS", "Kept H"),      QT_TRANSLATE_NOOP("DNURBS", "Tolerance")};

int streamsIn(const std::string& kind, const char* base)
{
    const std::string b = base;
    if (kind == b) return 1;
    if (kind.rfind(b + ":", 0) != 0) return 0;
    const std::string rest = kind.substr(b.size() + 1);
    if (rest.empty() || rest.size() > 2 || !std::all_of(rest.begin(), rest.end(), [](char c) { return c >= '0' && c <= '9'; })) return 0;
    const int n = std::stoi(rest);
    return n >= 1 && n <= kLoopMaxStreams ? n : 0;
}

int clampStreams(long long n) { return int(std::clamp<long long>(n, 1, kLoopMaxStreams)); }

// The kind a node should be after its Streams value changed (Graph::setValue asks).
std::string reshapeTo(const Node& n, bool start)
{
    const auto it = n.values.find("Streams");
    if (it == n.values.end() || it->second.empty()) return {};
    const auto v = convert(it->second.front(), Type::Integer);
    if (!v || !v->asInteger()) return {};
    return loopKindKey(start, clampStreams(*v->asInteger()));
}

std::string nodeName(const Graph& g, NodeId id)
{
    const Node* n = g.node(id);
    if (!n) return std::to_string(id);
    const std::string own = n->prop("name");
    if (!own.empty()) return own + " (" + std::to_string(id) + ")";
    const NodeKind* k = g.kindOf(id);
    return (k ? k->name : n->kind) + " " + std::to_string(id);
}

// Every node `id` takes input from, directly or not (not `id` itself).
std::set<NodeId> upstreamOf(const Graph& g, NodeId id)
{
    std::set<NodeId> seen;
    std::deque<NodeId> todo{id};
    while (!todo.empty()) {
        const NodeId n = todo.front();
        todo.pop_front();
        for (const Link& l : g.linksIntoNode(n))
            if (seen.insert(l.from).second) todo.push_back(l.from);
    }
    return seen;
}

// The links out of node `id`, in wiring order.
std::vector<Link> linksOut(const Graph& g, NodeId id)
{
    std::vector<Link> out;
    for (const Link& l : g.links())
        if (l.from == id) out.push_back(l);
    return out;
}

bool anyTrue(const Tree& t)
{
    for (const Branch& b : t.branches)
        for (const Value& v : b.items)
            if (const auto c = convert(v, Type::Boolean); c && c->asBoolean() && *c->asBoolean()) return true;
    return false;
}

std::string secondsText(double s)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", s);
    return buf;
}

// Card 77J: how far one round's data moved from the round before (the largest difference of any value), or infinity
// when they cannot be compared (another structure, another count, another kind of value, text or switches that differ).
double valueChange(const Value& a, const Value& b)
{
    constexpr double kFar = std::numeric_limits<double>::infinity();
    if (a.v.index() != b.v.index()) {
        const auto x = convert(a, Type::Number), y = convert(b, Type::Number);
        if (x && y && x->asNumber() && y->asNumber()) return std::fabs(*x->asNumber() - *y->asNumber());
        return kFar;
    }
    if (const double* x = a.asNumber()) return std::fabs(*x - *b.asNumber());
    if (const long long* x = a.asInteger()) return std::fabs(double(*x - *b.asInteger()));
    if (const bool* x = a.asBoolean()) return *x == *b.asBoolean() ? 0 : kFar;
    if (const std::string* x = a.asText()) return *x == *b.asText() ? 0 : kFar;
    if (const ON_3dPoint* x = a.asPoint()) return x->DistanceTo(*b.asPoint());
    if (const ON_3dVector* x = a.asVector()) return (*x - *b.asVector()).Length();
    if (const ON_Plane* x = a.asPlane()) {
        const ON_Plane& y = *b.asPlane();
        return std::max({x->origin.DistanceTo(y.origin), (x->xaxis - y.xaxis).Length(), (x->zaxis - y.zaxis).Length()});
    }
    if (const ON_Color* x = a.asColour()) return *x == *b.asColour() ? 0 : kFar;
    if (const auto* gx = a.asGeometry()) {
        const ON_Geometry* x = gx->get();
        const ON_Geometry* y = b.asGeometry()->get();
        if (x == y) return 0;
        if (!x || !y) return kFar;
        // Meshes by their vertices, curves and surfaces by their control points, anything else by its bounding box.
        if (const auto* mx = ON_Mesh::Cast(x)) {
            const auto* my = ON_Mesh::Cast(y);
            if (!my || mx->VertexCount() != my->VertexCount()) return kFar;
            double d = 0;
            for (int i = 0; i < mx->VertexCount(); ++i) d = std::max(d, mx->Vertex(i).DistanceTo(my->Vertex(i)));
            return d;
        }
        if (const auto* cx = ON_Curve::Cast(x)) {
            const auto* cy = ON_Curve::Cast(y);
            ON_NurbsCurve nx, ny;
            if (!cy || !cx->GetNurbForm(nx) || !cy->GetNurbForm(ny) || nx.CVCount() != ny.CVCount()) return kFar;
            double d = 0;
            for (int i = 0; i < nx.CVCount(); ++i) {
                ON_3dPoint p, q;
                nx.GetCV(i, p), ny.GetCV(i, q);
                d = std::max(d, p.DistanceTo(q));
            }
            return d;
        }
        if (const auto* px = ON_Point::Cast(x)) {
            const auto* py = ON_Point::Cast(y);
            return py ? px->point.DistanceTo(py->point) : kFar;
        }
        if (x->ObjectType() != y->ObjectType()) return kFar;
        const ON_BoundingBox bx = x->BoundingBox(), by = y->BoundingBox();
        if (!bx.IsValid() || !by.IsValid()) return kFar;
        return std::max(bx.m_min.DistanceTo(by.m_min), bx.m_max.DistanceTo(by.m_max));
    }
    return a.empty() && b.empty() ? 0 : kFar;
}

double treeChange(const Tree& a, const Tree& b)
{
    constexpr double kFar = std::numeric_limits<double>::infinity();
    if (a.branches.size() != b.branches.size()) return kFar;
    double d = 0;
    for (size_t i = 0; i < a.branches.size(); ++i) {
        const Branch &x = a.branches[i], &y = b.branches[i];
        if (x.path != y.path || x.items.size() != y.items.size()) return kFar;
        for (size_t k = 0; k < x.items.size(); ++k) {
            d = std::max(d, valueChange(x.items[k], y.items[k]));
            if (!std::isfinite(d)) return kFar;
        }
    }
    return d;
}

long long showRoundOf(const Node& n)
{
    const std::string t = n.prop(kLoopShowProp);
    if (t.empty()) return -1;
    char* end = nullptr;
    const long long v = std::strtoll(t.c_str(), &end, 10);
    return end && end != t.c_str() ? v : -1;
}

// ---- the kinds

NodeKind startKind(int streams)
{
    NodeKind k = kind(kLoopStartKind, "Loop Start", "Subnet");
    k.key = loopKindKey(true, streams);
    k.wholeTree = true;
    k.inputs = {in("Streams", Type::Integer, integer(streams))};
    for (int i = 0; i < streams; ++i) {
        Port p = maybe(in("A", Type::Any));
        p.name = loopStreamName(i);
        k.inputs.push_back(std::move(p));
    }
    k.outputs = {out("Loop", Type::Integer), out("Round Index", Type::Integer)};
    for (int i = 0; i < streams; ++i) {
        Port p = out("A", Type::Any);
        p.name = loopStreamName(i);
        k.outputs.push_back(std::move(p));
    }
    k.run = [streams](RunArgs& a, std::string&) {
        // Round 0 (the graph's usual pass): what comes in goes on. Later rounds are set by the Loop End on its copy.
        if (!a.outTrees) return true;
        (*a.outTrees)[kStartLoop] = Tree::list({Value::integer((long long)a.node.id)});
        (*a.outTrees)[kStartRound] = Tree::list({Value::integer(0)});
        for (int i = 0; i < streams; ++i) {
            Tree t = a.inTrees && size_t(i + 1) < a.inTrees->size() ? (*a.inTrees)[size_t(i + 1)] : Tree{};
            if (t.branches.empty()) t = Tree::list({});
            (*a.outTrees)[size_t(kStartFirstStream + i)] = std::move(t);
        }
        if (a.graph && !loopEndOf(*a.graph, a.node.id))
            a.warnings.push_back(tr("No Loop End takes this Loop Start's Loop output: what comes in goes straight on, once."));
        return true;
    };
    k.reshape = [](const Node& n) { return reshapeTo(n, true); };
    return k;
}

bool runEnd(RunArgs& a, std::string& error, int streams);

NodeKind endKind(int streams)
{
    NodeKind k = kind(kLoopEndKind, "Loop End", "Subnet");
    k.key = loopKindKey(false, streams);
    k.wholeTree = true;
    k.inputs = {maybe(in("Loop", Type::Integer)), in("Rounds", Type::Integer, integer(10)), maybe(in("Until", Type::Boolean, boolean(false))),
                in("Max Seconds", Type::Number, num(20)), in("Keep", Type::Boolean, boolean(false)), in("Tolerance", Type::Number, num(0)),
                in("Streams", Type::Integer, integer(streams))};
    for (int i = 0; i < streams; ++i) {
        Port p = maybe(in("A", Type::Any));
        p.name = loopStreamName(i);
        k.inputs.push_back(std::move(p));
    }
    for (int i = 0; i < streams; ++i) {
        Port p = out("A", Type::Any);
        p.name = loopStreamName(i);
        k.outputs.push_back(std::move(p));
    }
    for (int i = 0; i < streams; ++i) {
        Port p = out("Kept", Type::Any);
        p.name = "Kept " + loopStreamName(i);
        k.outputs.push_back(std::move(p));
    }
    k.outputs.push_back(out("Rounds", Type::Integer));
    k.outputs.push_back(out("Stopped By", Type::Text));
    k.run = [streams](RunArgs& a, std::string& error) { return runEnd(a, error, streams); };
    k.reshape = [](const Node& n) { return reshapeTo(n, false); };
    return k;
}

NodeKind roundKind()
{
    NodeKind k = kind(kLoopRoundKind, "Loop Round", "Subnet");
    k.wholeTree = true;
    k.inputs = {maybe(in("Kept", Type::Any)), in("Round Index", Type::Integer, integer(-1))};
    k.outputs = {out("Data", Type::Any), out("Rounds", Type::Integer), out("Round Index", Type::Integer)};
    k.run = [](RunArgs& a, std::string&) {
        const Tree none;
        const Tree& kept = a.inTrees && !a.inTrees->empty() ? (*a.inTrees)[0] : none;
        long long want = -1;
        if (a.inTrees && a.inTrees->size() > 1)
            if (const Data d = (*a.inTrees)[1].flatten(); !d.empty()) want = integerOf({d.front()});
        // The rounds are the first index of each branch's path ({r;...}), in order.
        std::vector<int> rounds;
        for (const Branch& b : kept.branches)
            if (!b.path.empty() && (rounds.empty() || rounds.back() != b.path.front())) rounds.push_back(b.path.front());
        std::sort(rounds.begin(), rounds.end());
        rounds.erase(std::unique(rounds.begin(), rounds.end()), rounds.end());
        (*a.outTrees)[1] = Tree::list({Value::integer((long long)rounds.size())});
        if (rounds.empty()) {
            a.warnings.push_back(tr("Kept holds no rounds: wire a Loop End's Kept output in (with its Keep on)."));
            (*a.outTrees)[0] = Tree::list({});
            (*a.outTrees)[2] = Tree::list({});
            return true;
        }
        const long long n = (long long)rounds.size();
        long long at = want < 0 ? n + want : want;
        if (at < 0 || at >= n) {
            a.warnings.push_back(tr("Round %1 was not kept (rounds 0 to %2): the nearest is shown.", std::to_string(want), std::to_string(n - 1)));
            at = std::clamp<long long>(at, 0, n - 1);
        }
        const int r = rounds[size_t(at)];
        Tree t;
        for (const Branch& b : kept.branches)
            if (!b.path.empty() && b.path.front() == r) t.branches.push_back({Path(b.path.begin() + 1, b.path.end()), b.items});
        for (Branch& b : t.branches)
            if (b.path.empty()) b.path = {0};
        if (t.branches.empty()) t = Tree::list({});
        (*a.outTrees)[0] = std::move(t);
        (*a.outTrees)[2] = Tree::list({Value::integer(r)});
        return true;
    };
    return k;
}

// ---- the Loop End's run

bool runEnd(RunArgs& a, std::string& error, int streams)
{
    if (!a.graph || !a.inTrees || !a.outTrees) {
        error = tr("A Loop End computes only inside a node graph.");
        return false;
    }
    if (a.ctx.depth >= 16) {
        error = tr("Loops inside loops go deeper than %1.", 16);
        return false;
    }
    const Graph& g = *a.graph;
    const NodeId endId = a.node.id;
    const LoopRegion reg = loopRegion(g, endId);
    if (!reg.error.empty()) {
        error = reg.error;
        return false;
    }
    const std::vector<Tree>& in = *a.inTrees;
    auto first = [&](size_t i) -> Data {
        if (i >= in.size()) return {};
        const Data d = in[i].flatten();
        return d.empty() ? Data{} : Data{d.front()};
    };
    long long rounds = integerOf(first(kEndRounds));
    if (rounds < 0) rounds = 0;
    if (rounds > kLoopMaxRounds) {
        a.warnings.push_back(tr("Rounds is at most %1: taken as that.", std::to_string(kLoopMaxRounds)));
        rounds = kLoopMaxRounds;
    }
    const bool untilWired = !g.linksInto(endId, "Until").empty();
    const bool untilMode = untilWired || yes(first(kEndUntil));
    const double maxSeconds = std::max(0.0, number(first(kEndSeconds)));
    const bool keep = yes(first(kEndKeep));
    const double tolerance = std::max(0.0, number(first(kEndTolerance)));  // card 77J: 0 = never settles by itself
    // Card 77J: a round to show (prop loop.show >= 1): its inside is kept (NodeState::inner) and shown on the inside
    // nodes after this node (copyShownRound). Then round 0 is computed on the copy too, so the result never depends on
    // what the inside nodes show now.
    const long long show = showRoundOf(a.node);
    const bool showMode = show >= 1 && a.inner;

    // Round 0's input is what the Loop Start gave in the usual pass; its result is what comes into this node now.
    std::vector<Tree> data(static_cast<size_t>(streams), Tree{});
    const NodeState* startState = g.state(reg.start);
    for (int i = 0; i < streams; ++i)
        if (startState && size_t(kStartFirstStream + i) < startState->trees.size()) data[size_t(i)] = startState->trees[size_t(kStartFirstStream + i)];
    std::vector<std::vector<Tree>> kept;  // kept[r][stream]
    if (keep) kept.push_back(data);
    long long done = 0;
    std::string why;         // Stopped By
    std::string stopReason;  // card 77J: why Stop or a limit ended it (the rounds done are kept)
    double lastChange = 0;
    const auto t0 = std::chrono::steady_clock::now();
    auto elapsed = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); };
    auto timeUp = [&] { return maxSeconds > 0 && elapsed() >= maxSeconds; };
    // The inside's errors in graph `in` (the first few, said with the round).
    auto insideFailed = [&](const Graph& at, long long round) {
        bool failed = false;
        int said = 0;
        for (NodeId id : reg.inside)
            if (const NodeState* s = at.state(id); s && !s->error.empty()) {
                failed = true;
                if (said++ < 5) a.warnings.push_back(tr("Round %1: inside, %2: %3", std::to_string(round), nodeName(at, id), s->error));
            }
        return failed;
    };
    std::vector<Tree> next(static_cast<size_t>(streams), Tree{});
    auto take = [&](const std::vector<Tree>& nx) {
        lastChange = 0;
        for (int i = 0; i < streams; ++i) lastChange = std::max(lastChange, treeChange(data[size_t(i)], nx[size_t(i)]));
        data = nx;
        ++done;
        if (keep) kept.push_back(data);
    };
    auto settled = [&] { return tolerance > 0 && done >= 2 && lastChange <= tolerance; };
    std::optional<Graph> work;
    bool failedHard = false;  // the node time limit passed: the node fails (Stop only keeps the rounds)
    auto overLimit = [&] { return std::chrono::steady_clock::now() > a.ctx.deadline; };
    EvalContext c = a.ctx;
    c.depth = a.ctx.depth + 1;
    // One round r on the copy: false when it did not finish (stopped, out of time, a node inside failed: `why` set).
    auto computeRound = [&](long long r) -> bool {
        if (!work) {
            work.emplace(g);
            std::set<NodeId> need = upstreamOf(g, endId);
            need.insert(endId);
            std::vector<NodeId> drop;
            for (const Node& n : work->nodes())
                if (!need.count(n.id)) drop.push_back(n.id);
            for (NodeId id : drop) work->remove(id);
        }
        // This round's data goes out of the Loop Start; what follows it inside is computed again.
        if (NodeState* s = work->state(reg.start)) {
            std::vector<Tree> trees = s->trees.toVector();
            trees.resize(size_t(kStartFirstStream + streams));
            trees[kStartRound] = Tree::list({Value::integer(r)});
            for (int i = 0; i < streams; ++i) trees[size_t(kStartFirstStream + i)] = data[size_t(i)];
            s->setTrees(std::move(trees));  // card NODEDRAG: the flat lists are read from the trees
            ++s->revision;
        }
        for (const Link& l : linksOut(*work, reg.start)) work->markDirty(l.to);
        if (NodeState* s = work->state(endId)) s->dirty = false;  // never computed on the copy: it is this run
        {
            Evaluator ev(*work);
            while (ev.step(c)) {
                std::string e;
                if (blocks::mustStop(a, "Loop End", (double(r) + ev.progress()) / double(std::max<long long>(rounds, 1)), e)) {
                    // Card 77J: Stop keeps the rounds done (this one is dropped); the node time limit still fails it.
                    if (overLimit()) {
                        error = tr("Stopped in round %1 of %2 (the result of round %3 was the last whole one): %4", std::to_string(r),
                                   std::to_string(rounds), std::to_string(r - 1), e);
                        failedHard = true;
                    } else {
                        why = "stopped";
                        stopReason = e;
                    }
                    return false;
                }
                if (timeUp()) {
                    why = "time";
                    a.warnings.push_back(tr("Round %1 was not finished when Max Seconds (%2 s) passed: it is dropped.", std::to_string(r), secondsText(maxSeconds)));
                    return false;
                }
            }
        }
        if (insideFailed(*work, r)) {
            why = "error";
            return false;
        }
        for (int i = 0; i < streams; ++i) {
            const std::string port = loopStreamName(i);
            Tree t = work->inputTree(endId, port);
            if (const auto m = a.node.inputMods.find(port); m != a.node.inputMods.end()) t = applyModifiers(t, m->second);
            next[size_t(i)] = std::move(t);
        }
        return true;
    };
    auto keepShown = [&](long long r) {
        if (showMode && r == show && work) *a.inner = std::make_shared<const Graph>(*work);
    };

    if (rounds == 0) why = "rounds";
    else if (!showMode && insideFailed(g, 0)) {
        why = "error";
        a.warnings.push_back(tr("Stopped before round 0 finished: a node inside failed (above). The result is what came into the Loop Start."));
    } else {
        // Round 0: done by the usual pass (or, showing a round, on the copy as every later one).
        bool round0 = true;
        if (showMode) {
            round0 = computeRound(0);
            if (failedHard) return false;
        }
        else
            for (int i = 0; i < streams; ++i) next[size_t(i)] = in.size() > size_t(kEndFirstStream + i) ? in[size_t(kEndFirstStream + i)] : Tree{};
        if (round0) {
            take(next);
            const Tree& until0 = showMode ? Tree{} : (in.size() > size_t(kEndUntil) ? in[kEndUntil] : Tree{});
            if (untilMode && (showMode ? anyTrue(work->inputTree(endId, "Until")) : anyTrue(until0))) why = "until";
        }
        // Rounds 1 ...: on a copy holding only what the Loop End needs; the inside computed again each round.
        for (long long r = 1; round0 && why.empty() && r < rounds; ++r) {
            if (timeUp()) {
                why = "time";
                break;
            }
            {
                std::string e;
                if (blocks::mustStop(a, "Loop End", double(r) / double(rounds), e)) {
                    if (overLimit()) {
                        error = tr("Stopped after round %1 of %2: %3", std::to_string(r - 1), std::to_string(rounds), e);
                        return false;
                    }
                    why = "stopped";
                    stopReason = e;
                    break;
                }
            }
            if (!computeRound(r)) {
                if (failedHard) return false;
                break;
            }
            take(next);
            keepShown(r);
            if (untilMode && anyTrue(work->inputTree(endId, "Until"))) why = "until";
            else if (settled()) why = "settled";
        }
        if (why.empty()) why = timeUp() && done < rounds ? "time" : untilMode ? "max rounds" : "rounds";
    }
    // The inside of the round asked for, when it was reached (else none: the inside nodes show round 0).
    if (showMode && !*a.inner && show < done)
        a.warnings.push_back(tr("Round %1 to show was not kept.", std::to_string(show)));
    else if (showMode && show >= done)
        a.warnings.push_back(tr("Round %1 to show is past the last round run (%2): the inside shows round 0.", std::to_string(show), std::to_string(done > 0 ? done - 1 : 0)));
    // What it says.
    const std::string after = std::to_string(done);
    if (why == "time")
        a.warnings.push_back(tr("Stopped after round %1 (of at most %2): Max Seconds (%3 s) passed.", after, std::to_string(rounds), secondsText(maxSeconds)));
    else if (why == "max rounds")
        a.warnings.push_back(tr("Stopped after round %1: Until never held within Rounds (%1).", after));
    else if (why == "error")
        a.warnings.push_back(tr("Stopped after round %1: a node inside failed.", after));
    else if (why == "stopped")  // card 77J
        a.warnings.push_back(tr("Stopped after round %1 of %2 (%3): the rounds done are kept.", after, std::to_string(rounds), stopReason));
    else if (why == "settled")
        a.warnings.push_back(tr("Settled after round %1: nothing moved more than Tolerance (%2).", after, secondsText(tolerance)));
    // Outputs.
    std::vector<Tree>& out = *a.outTrees;
    for (int i = 0; i < streams; ++i) {
        Tree t = data[size_t(i)];
        if (t.branches.empty()) t = Tree::list({});
        out[size_t(i)] = std::move(t);
        Tree k;
        for (size_t r = 0; r < kept.size(); ++r)
            for (const Branch& b : kept[r][size_t(i)].branches) {
                Path p{int(r)};
                p.insert(p.end(), b.path.begin(), b.path.end());
                k.branches.push_back({std::move(p), b.items});
            }
        if (k.branches.empty()) k = Tree::list({});
        out[size_t(streams + i)] = std::move(k);
    }
    out[size_t(2 * streams)] = Tree::list({Value::integer(done)});
    out[size_t(2 * streams + 1)] = Tree::list({Value::text(why + (why == "rounds" ? "" : ": after round " + after))});
    return true;
}

[[maybe_unused]] const bool kLoopPairAdded = [] {
    addKindSource([] { return std::vector<NodeKind>{startKind(1), endKind(1), roundKind()}; });
    registerKindMaker(std::string(kLoopStartKind) + ":", [](const Node& n) -> std::optional<NodeKind> {
        const int s = loopStreams(n.kind);
        if (!s) return std::nullopt;
        return startKind(s);
    });
    registerKindMaker(std::string(kLoopEndKind) + ":", [](const Node& n) -> std::optional<NodeKind> {
        const int s = loopStreams(n.kind);
        if (!s) return std::nullopt;
        return endKind(s);
    });
    addKindDescription(kLoopStartKind, QT_TRANSLATE_NOOP("DNURBS", "Where a loop starts: wire its Loop output into a Loop End's Loop. The nodes between them (after this node and before the Loop End) are computed again round after round; each stream A, B ... gives what came in for the first round, then what reached the Loop End the round before. Round Index says which round it is (0 first). Streams sets how many streams it carries."));
    addKindDescription(kLoopEndKind, QT_TRANSLATE_NOOP("DNURBS", "Where a loop ends: what reaches its streams A, B ... goes back to the Loop Start for the next round. It runs Rounds rounds, or until Until is true (Rounds then caps it), and stops when Max Seconds pass (0: no limit); Stopped By says why and after which round. Keep gives every round's data on Kept A ... (a branch per round) for Loop Round or a storyboard. Streams must match the Loop Start's."));
    addKindDescription(kLoopRoundKind, QT_TRANSLATE_NOOP("DNURBS", "One round from a Loop End's Kept output: wire a Slider into Round Index to scrub back and forth through the rounds (-1 is the last, -2 the one before) without computing the loop again."));
    return true;
}();

}  // namespace

bool isLoopStartKey(const std::string& kind) { return streamsIn(kind, kLoopStartKind) > 0; }
bool isLoopEndKey(const std::string& kind) { return streamsIn(kind, kLoopEndKind) > 0; }
int loopStreams(const std::string& kind)
{
    if (const int s = streamsIn(kind, kLoopStartKind)) return s;
    return streamsIn(kind, kLoopEndKind);
}
std::string loopKindKey(bool start, int streams)
{
    const std::string base = start ? kLoopStartKind : kLoopEndKind;
    streams = clampStreams(streams);
    return streams == 1 ? base : base + ":" + std::to_string(streams);
}
std::string loopStreamName(int i) { return std::string(1, char('A' + std::clamp(i, 0, 25))); }

NodeId loopEndOf(const Graph& g, NodeId start)
{
    for (const Link& l : linksOut(g, start))
        if (l.out == "Loop")
            if (const Node* n = g.node(l.to); n && isLoopEndKey(n->kind) && l.in == "Loop") return l.to;
    return 0;
}

LoopRegion loopRegion(const Graph& g, NodeId end)
{
    LoopRegion reg;
    reg.end = end;
    const Node* e = g.node(end);
    if (!e || !isLoopEndKey(e->kind)) {
        reg.error = tr("Node %1 is not a Loop End.", std::to_string(end));
        return reg;
    }
    const auto wires = g.linksInto(end, "Loop");
    const Node* s = wires.empty() ? nullptr : g.node(wires.front().from);
    if (!s || !isLoopStartKey(s->kind) || wires.front().out != "Loop") {
        reg.error = tr("Wire a Loop Start's Loop output into this Loop End's Loop input: that pair is the loop.");
        return reg;
    }
    reg.start = s->id;
    int ends = 0;
    for (const Link& l : linksOut(g, reg.start))
        if (const Node* n = g.node(l.to); l.out == "Loop" && n && isLoopEndKey(n->kind)) ++ends;
    if (ends > 1) {
        reg.error = tr("Loop Start %1 feeds %2 Loop Ends: one Loop Start goes with one Loop End.", nodeName(g, reg.start), std::to_string(ends));
        return reg;
    }
    if (loopStreams(s->kind) != loopStreams(e->kind)) {
        reg.error = tr("The Loop Start carries %1 streams and this Loop End %2: set Streams the same on both.", std::to_string(loopStreams(s->kind)),
                       std::to_string(loopStreams(e->kind)));
        return reg;
    }
    const std::set<NodeId> after = g.downstream(reg.start);
    const std::set<NodeId> before = upstreamOf(g, end);
    std::unordered_set<NodeId> inside;
    for (NodeId id : before)
        if (id != reg.start && after.count(id)) inside.insert(id);
    for (NodeId id : g.order())
        if (inside.count(id)) reg.inside.push_back(id);
    // Loops inside must be whole: a pair half in, half out would carry this loop's rounds into the other's.
    for (NodeId id : reg.inside) {
        const Node* n = g.node(id);
        if (isLoopStartKey(n->kind)) {
            const NodeId other = loopEndOf(g, id);
            if (other && !inside.count(other)) {
                reg.error = tr("The loops overlap: %1 starts inside this loop but its Loop End %2 is outside it. Put a loop wholly inside another, or keep them apart.",
                               nodeName(g, id), nodeName(g, other));
                return reg;
            }
        } else if (isLoopEndKey(n->kind)) {
            const auto w = g.linksInto(id, "Loop");
            const NodeId other = w.empty() ? 0 : w.front().from;
            if (other && !inside.count(other)) {
                reg.error = tr("The loops overlap: %1 ends inside this loop but its Loop Start %2 is outside it. Put a loop wholly inside another, or keep them apart.",
                               nodeName(g, id), nodeName(g, other));
                return reg;
            }
        }
    }
    return reg;
}

std::vector<std::string> loopLines(const Graph& g)
{
    std::vector<std::string> lines;
    for (const Node& n : g.nodes()) {
        if (!isLoopEndKey(n.kind)) continue;
        const LoopRegion reg = loopRegion(g, n.id);
        std::string line = nodeName(g, n.id);
        if (reg.start) line += " (Loop Start " + std::to_string(reg.start) + ", " + std::to_string(reg.inside.size()) + " nodes inside)";
        const NodeState* s = g.state(n.id);
        const int streams = loopStreams(n.kind);
        if (s && s->stopped) line += ": stopped (Stop) before it finished";
        else if (!s || s->dirty) line += ": not computed yet";
        else if (!s->error.empty()) line += ": failed: " + s->error;
        else {
            long long rounds = 0;
            std::string by;
            if (size_t(2 * streams) < s->outputs.size() && !s->outputs[size_t(2 * streams)].empty()) rounds = integerOf({s->outputs[size_t(2 * streams)].front()});
            if (size_t(2 * streams + 1) < s->outputs.size() && !s->outputs[size_t(2 * streams + 1)].empty())
                by = toText(s->outputs[size_t(2 * streams + 1)].front());
            line += ": " + std::to_string(rounds) + (rounds == 1 ? " round" : " rounds") + ", stopped by " + by;
            if (size_t(streams) < s->outputs.size() && !s->outputs[size_t(streams)].empty()) line += "; rounds kept (Keep on)";
        }
        lines.push_back(line);
    }
    return lines;
}

std::vector<Data> keptRounds(const Graph& g, NodeId end, int stream, std::string* why)
{
    std::vector<Data> rounds;
    const Node* n = g.node(end);
    if (!n || !isLoopEndKey(n->kind)) {
        if (why) *why = tr("Node %1 is not a Loop End.", std::to_string(end));
        return rounds;
    }
    const int streams = loopStreams(n->kind);
    if (stream < 0 || stream >= streams) {
        if (why) *why = tr("This Loop End carries streams A to %1.", loopStreamName(streams - 1));
        return rounds;
    }
    const NodeState* s = g.state(end);
    if (!s || s->dirty || size_t(streams + stream) >= s->trees.size()) {
        if (why) *why = tr("The Loop End has not computed yet.");
        return rounds;
    }
    std::map<int, Data> by;
    for (const Branch& b : s->trees[size_t(streams + stream)].branches)
        if (!b.path.empty()) {
            Data& d = by[b.path.front()];
            d.insert(d.end(), b.items.begin(), b.items.end());
        }
    bool any = false;
    for (auto& [r, d] : by) any = any || !d.empty();
    if (any)
        for (auto& [r, d] : by) rounds.push_back(std::move(d));
    if (rounds.empty() && why) *why = tr("The Loop End kept no rounds: set its Keep to true.");
    return rounds;
}

long long loopShow(const Graph& g, NodeId end)
{
    const Node* n = g.node(end);
    if (!n || !isLoopEndKey(n->kind)) return 0;
    return std::max(0LL, showRoundOf(*n));
}

bool setLoopShow(Graph& g, NodeId end, long long round)
{
    const Node* n = g.node(end);
    if (!n || !isLoopEndKey(n->kind)) return false;
    const LoopRegion reg = loopRegion(g, end);
    g.setProp(end, kLoopShowProp, round >= 1 ? std::to_string(round) : std::string(), false);
    for (NodeId id : reg.inside) g.markDirty(id);
    g.markDirty(end);
    return true;
}

std::vector<NodeId> copyShownRound(Graph& g, NodeId end)
{
    std::vector<NodeId> out;
    const Node* n = g.node(end);
    const NodeState* es = g.state(end);
    if (!n || !es || !es->inner || !es->error.empty() || !isLoopEndKey(n->kind)) return out;
    const long long r = showRoundOf(*n);
    if (r < 1) return out;
    const LoopRegion reg = loopRegion(g, end);
    if (!reg.error.empty()) return out;
    const std::shared_ptr<const Graph> inner = es->inner;
    for (NodeId id : reg.inside) {
        const NodeState* from = inner->state(id);
        NodeState* to = g.state(id);
        if (!from || !to || from->dirty) continue;
        const std::uint64_t dirtiedAt = to->dirtiedAt, createdAt = to->createdAt;
        const unsigned revision = to->revision;
        *to = *from;
        to->dirty = false;
        to->dirtiedAt = dirtiedAt;
        to->createdAt = createdAt;
        to->revision = revision + 1;
        to->notes.push_back(tr("Shows round %1 of the loop (Loop End %2); round 0 when that is cleared.", std::to_string(r), std::to_string(end)));
        out.push_back(id);
    }
    return out;
}

}  // namespace dn::nodes

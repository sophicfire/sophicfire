// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 23, node editor card G (docs/commands/nodes.md, 子网): subnets and saved subnet nodes.
#include "core/nodes/Subnet.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>

#include "core/Tr.h"
#include "core/nodes/LoopBlocks.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/Json.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/ScriptNode.h"
#include "core/Provenance.h"  // card PROV

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace fs = std::filesystem;

namespace dn::nodes {

namespace {

constexpr int kDeepest = 16;  // subnets inside subnets: more than this is a saved node that holds itself

std::uint64_t fnv(const std::string& s)
{
    std::uint64_t h = 1469598103934665603ull;
    for (unsigned char c : s) h = (h ^ c) * 1099511628211ull;
    return h;
}

json::Value portsJson(const std::vector<SubnetPort>& ports)
{
    json::Value a = json::Value::array();
    for (const SubnetPort& p : ports) {
        json::Value o = json::Value::object();
        o.set("name", json::Value::string(p.name));
        o.set("type", json::Value::string(typeName(p.type)));
        o.set("node", json::Value::number(double(p.node)));
        a.push(o);
    }
    return a;
}

std::vector<SubnetPort> portsFrom(const json::Value* a)
{
    std::vector<SubnetPort> out;
    if (!a || !a->isArray()) return out;
    for (const json::Value& o : a->items) out.push_back({o.str("name"), typeFromName(o.str("type")), NodeId(o.num("node"))});
    return out;
}

Port portFor(const SubnetPort& s)
{
    Port p;
    p.name = s.name;
    p.type = s.type;
    p.optional = true;
    p.wholeList = true;
    return p;
}

std::mutex& assetsMutex()
{
    static std::mutex m;
    return m;
}
std::map<std::string, SubnetAsset>& assets()
{
    static std::map<std::string, SubnetAsset> a;
    return a;
}

std::string kindTitleOf(const Graph& g, const Node& n)
{
    const std::string own = subnetTitle(n);
    if (!own.empty()) return own;
    const NodeKind* k = g.kindOf(n.id);
    return k ? k->name : n.kind;
}

}  // namespace

// What a Subnet Output node inside gives out: its tree, its modifiers, converted to its type.
Tree blocks::outputTree(const Graph& inner, const SubnetPort& p)
{
    Tree t = inner.inputTree(p.node, "Value");
    if (const unsigned mods = inner.modifiers(p.node, false, "Value")) t = applyModifiers(t, mods);
    if (p.type != Type::Any)
        for (Branch& b : t.branches) {
            Data conv;
            for (const Value& v : b.items)
                if (const auto x = convert(v, p.type)) conv.push_back(*x);
            b.items = std::move(conv);
        }
    if (t.branches.empty()) t = Tree::list({});
    return t;
}

std::string blocks::nodeTitle(const Graph& g, const Node& n) { return kindTitleOf(g, n); }

namespace {
using blocks::outputTree;

// Computes `inner` with the subnet's input trees and gives back the output trees (the run of a subnet or saved node).
bool runInner(RunArgs& a, std::string& error, const NodeKind& self, Graph inner, const SubnetPorts& ports)
{
    if (a.ctx.depth >= kDeepest) {
        error = tr("Subnets inside subnets go deeper than %1: does a saved node hold itself?", kDeepest);
        return false;
    }
    std::map<NodeId, Tree> ins;
    for (size_t i = 0; i < ports.inputs.size(); ++i)
        ins[ports.inputs[i].node] = a.inTrees && i < a.inTrees->size() ? (*a.inTrees)[i] : Tree{};
    EvalContext c = a.ctx;
    c.subnetInputs = &ins;
    c.depth = a.ctx.depth + 1;
    const auto outer = a.ctx.progress;
    inner.markAllDirty();
    // Card 41A: the inside is read again from the subnet's text on each run; its frozen nodes take the results they had
    // the last time (marked dirty, a frozen node with a result is not run again: Evaluator::begin).
    if (a.previousInner) inner.adoptFrozen(*a.previousInner);
    Evaluator ev(inner);
    while (ev.step(c))
        if (outer && !outer(self.name, ev.progress())) {
            error = tr("Stopped.");
            return false;
        }
    for (size_t o = 0; o < ports.outputs.size() && a.outTrees && o < a.outTrees->size(); ++o)
        if (inner.node(ports.outputs[o].node)) (*a.outTrees)[o] = outputTree(inner, ports.outputs[o]);
    for (const Node& n : inner.nodes())
        if (const NodeState* s = inner.state(n.id); s && !s->error.empty())
            a.warnings.push_back(tr("Inside, %1: %2", kindTitleOf(inner, n), s->error));
    if (a.inner) *a.inner = std::make_shared<const Graph>(std::move(inner));
    return true;
}

NodeKind ioKind(bool input)
{
    NodeKind k;
    k.key = input ? kSubnetInput : kSubnetOutput;
    k.name = input ? "Subnet Input" : "Subnet Output";
    k.category = "Subnet";
    k.wholeTree = true;
    Port p;
    p.name = "Value";
    p.type = Type::Any;
    if (input) {
        k.outputs = {p};
        k.run = [](RunArgs& a, std::string&) {
            if (!a.ctx.subnetInputs) {
                a.warnings.push_back(tr("A Subnet Input gives what comes into its subnet: use it inside a subnet."));
                return true;
            }
            const auto it = a.ctx.subnetInputs->find(a.node.id);
            if (it != a.ctx.subnetInputs->end() && a.outTrees && !a.outTrees->empty()) (*a.outTrees)[0] = it->second.branches.empty() ? Tree::list({}) : it->second;
            return true;
        };
    } else {
        p.optional = true;
        p.wholeList = true;
        k.inputs = {p};
        k.run = [](RunArgs&, std::string&) { return true; };  // the subnet reads what comes into it
    }
    return k;
}

// ---- card 38A: loops

// The words the loop kinds (and the JavaScript script node) show, for translation.
[[maybe_unused]] const char* const kLoopWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Loop"),           QT_TRANSLATE_NOOP("DNURBS", "Loop Index"), QT_TRANSLATE_NOOP("DNURBS", "Loop Stop"),
    QT_TRANSLATE_NOOP("DNURBS", "Max Iterations"), QT_TRANSLATE_NOOP("DNURBS", "Iterations"), QT_TRANSLATE_NOOP("DNURBS", "Index"),
    QT_TRANSLATE_NOOP("DNURBS", "First"),          QT_TRANSLATE_NOOP("DNURBS", "Stop"),       QT_TRANSLATE_NOOP("DNURBS", "Keep"),
    QT_TRANSLATE_NOOP("DNURBS", "JavaScript Script")};

constexpr long long kLoopHardMax = 1000000;  // Max Iterations above this is taken as this

// The run of a Loop: the inside computed once per iteration, states carried from one to the next.
bool runLoop(RunArgs& a, std::string& error, const NodeKind& self, Graph inner, const SubnetPorts& ports)
{
    if (a.ctx.depth >= kDeepest) {
        error = tr("Subnets inside subnets go deeper than %1: does a saved node hold itself?", kDeepest);
        return false;
    }
    // The Loop's inputs: Max Iterations, then the subnet's inputs; its outputs: the subnet's, then Iterations.
    long long maxIter = 100;
    if (a.inTrees && !a.inTrees->empty()) {
        const Data first = (*a.inTrees)[0].flatten();
        if (!first.empty())
            if (const auto v = convert(first.front(), Type::Integer); v && v->asInteger()) maxIter = *v->asInteger();
    }
    maxIter = std::clamp(maxIter, 0LL, kLoopHardMax);
    const std::vector<std::string> states = loopStates(ports);
    auto isState = [&](const std::string& n) { return std::find(states.begin(), states.end(), n) != states.end(); };
    std::map<NodeId, Tree> ins;
    std::map<std::string, NodeId> inNode;
    for (size_t i = 0; i < ports.inputs.size(); ++i) {
        ins[ports.inputs[i].node] = a.inTrees && i + 1 < a.inTrees->size() ? (*a.inTrees)[i + 1] : Tree{};
        inNode[ports.inputs[i].name] = ports.inputs[i].node;
    }
    // Where an iteration starts: the states' Subnet Inputs and the Loop Index nodes (what follows them computes again;
    // the rest keeps what the first iteration computed). Loop Stop nodes are read after each iteration.
    std::vector<NodeId> starts, stops;
    for (const Node& n : inner.nodes()) {
        if ((n.kind == kSubnetInput && isState(n.prop("name"))) || n.kind == kLoopIndex) starts.push_back(n.id);
        if (n.kind == kLoopStop) stops.push_back(n.id);
    }
    std::vector<Tree> collected(ports.outputs.size());
    std::vector<Tree> last(ports.outputs.size());  // the states' trees after the last kept iteration
    for (size_t o = 0; o < ports.outputs.size(); ++o)
        if (isState(ports.outputs[o].name)) last[o] = ins[inNode[ports.outputs[o].name]];
    EvalContext c = a.ctx;
    c.subnetInputs = &ins;
    c.depth = a.ctx.depth + 1;
    // Card 43C: the time each node inside took over all iterations, the iteration asked to be kept (subnet.show) or the
    // first that failed (the problems list then goes to the node, its error saying the iteration), Stop and the time limit.
    blocks::IterationWatch watch(a, "Iteration");
    long long kept = 0;
    bool stoppedByNode = false;
    for (long long it = 0; it < maxIter; ++it) {
        c.loopIndex = int(std::min<long long>(it, 2147483647LL));
        if (it == 0) {
            inner.markAllDirty();
            if (a.previousInner) inner.adoptFrozen(*a.previousInner);
        } else
            for (NodeId s : starts) inner.markDirty(s);
        Evaluator ev(inner);
        while (ev.step(c))
            if (blocks::mustStop(a, self.name, (double(it) + ev.progress()) / double(std::max(1LL, maxIter)), error)) return false;
        if (blocks::mustStop(a, self.name, double(it + 1) / double(std::max(1LL, maxIter)), error)) return false;
        watch.after(it, inner);
        bool stop = false, keep = false;
        for (NodeId s : stops) {
            for (const Value& v : inner.inputTree(s, "Stop").flatten())
                if (const auto b = convert(v, Type::Boolean); b && b->asBoolean() && *b->asBoolean()) stop = true;
            for (const Value& v : inner.inputData(s, "Keep"))
                if (const auto b = convert(v, Type::Boolean); b && b->asBoolean() && *b->asBoolean()) keep = true;
        }
        if (stop && !keep) {
            stoppedByNode = true;
            break;
        }
        for (size_t o = 0; o < ports.outputs.size(); ++o) {
            const SubnetPort& p = ports.outputs[o];
            Tree t = inner.node(p.node) ? outputTree(inner, p) : Tree::list({});
            if (isState(p.name)) {
                ins[inNode[p.name]] = t;  // the next iteration's input of that name
                last[o] = std::move(t);
            } else {
                for (Branch& b : t.branches) {
                    Path path{int(std::min<long long>(it, 2147483647LL))};
                    path.insert(path.end(), b.path.begin(), b.path.end());
                    collected[o].branches.push_back({std::move(path), std::move(b.items)});
                }
            }
        }
        ++kept;
        if (stop) {
            stoppedByNode = true;
            break;
        }
    }
    if (!stoppedByNode && maxIter > 0 && !stops.empty())
        a.warnings.push_back(tr("It ran all %1 iterations (Max Iterations) without Loop Stop saying stop.", int(maxIter)));
    for (size_t o = 0; o < ports.outputs.size() && a.outTrees && o < a.outTrees->size(); ++o) {
        Tree t = isState(ports.outputs[o].name) ? std::move(last[o]) : std::move(collected[o]);
        if (t.branches.empty()) t = Tree::list({});
        (*a.outTrees)[o] = std::move(t);
    }
    if (a.outTrees && a.outTrees->size() > ports.outputs.size()) (*a.outTrees)[ports.outputs.size()] = Tree::list({Value::integer(kept)});
    watch.keep(std::move(inner));
    return true;
}

NodeKind loopIndexKind()
{
    NodeKind k;
    k.key = kLoopIndex;
    k.name = "Loop Index";
    k.category = "Subnet";
    Port i;
    i.name = "Index";
    i.type = Type::Integer;
    Port f;
    f.name = "First";
    f.type = Type::Boolean;
    k.outputs = {i, f};
    k.run = [](RunArgs& a, std::string&) {
        if (a.ctx.loopIndex < 0) a.warnings.push_back(tr("Loop Index gives the iteration's number inside a Loop: outside one it is 0."));
        const int i = std::max(0, a.ctx.loopIndex);
        a.out[0].push_back(Value::integer(i));
        a.out[1].push_back(Value::boolean(i == 0));
        return true;
    };
    return k;
}

NodeKind loopStopKind()
{
    NodeKind k;
    k.key = kLoopStop;
    k.name = "Loop Stop";
    k.category = "Subnet";
    Port stop;
    stop.name = "Stop";
    stop.type = Type::Boolean;
    stop.wholeList = true;
    stop.optional = true;
    stop.defaults = {Value::boolean(false)};
    Port keep;
    keep.name = "Keep";
    keep.type = Type::Boolean;
    keep.wholeList = true;
    keep.optional = true;
    keep.defaults = {Value::boolean(false)};
    k.inputs = {stop, keep};
    k.run = [](RunArgs& a, std::string&) {
        if (a.ctx.loopIndex < 0) a.warnings.push_back(tr("Loop Stop ends a Loop: use it inside one."));
        return true;  // the Loop reads its inputs after each iteration
    };
    return k;
}

[[maybe_unused]] const bool kSubnetKindsAdded = [] {
    addKindSource([] {
        return std::vector<NodeKind>{subnetKind(kSubnetKind, {}), ioKind(true), ioKind(false), loopKind(kLoopKind, {}), loopIndexKind(), loopStopKind()};
    });
    registerKindMaker("subnet:", [](const Node& n) -> std::optional<NodeKind> {
        return subnetKind(n.kind, readSubnetPorts(n.prop(kSubnetPortsProp)));
    });
    registerKindMaker("loop:", [](const Node& n) -> std::optional<NodeKind> { return loopKind(n.kind, readSubnetPorts(n.prop(kSubnetPortsProp))); });
    addKindDescription(kLoopKind, QT_TRANSLATE_NOOP("DNURBS", "Computes the graph inside again and again, each iteration seeing what the one before gave: an input and an output of the same name inside carry a state from one iteration to the next; an output of its own collects every iteration's result (a branch each). Loop Index gives the iteration, Loop Stop ends it; Max Iterations caps it."));
    addKindDescription(kLoopIndex, QT_TRANSLATE_NOOP("DNURBS", "Inside a Loop: the iteration being computed (0, 1, 2 ...) and whether it is the first."));
    addKindDescription(kLoopStop, QT_TRANSLATE_NOOP("DNURBS", "Inside a Loop: Stop true ends the loop after this iteration; Keep says whether this last iteration's results count."));
    return true;
}();


std::string uniqueName(std::string want, std::set<std::string>& taken)
{
    if (want.empty()) want = "Port";
    std::string name = want;
    for (int i = 2; taken.count(name); ++i) name = want + " " + std::to_string(i);
    taken.insert(name);
    return name;
}

}  // namespace

bool isLoopKey(const std::string& kind) { return kind == kLoopKind || kind.rfind("loop:", 0) == 0; }
bool isLoopNode(const Node& n) { return isLoopKey(n.kind); }
bool isSubnetKey(const std::string& kind)
{
    return kind == kSubnetKind || kind.rfind("subnet:", 0) == 0 || isLoopKey(kind) || blockOf(kind) != Block::Subnet;  // card 43C
}
bool isSubnetNode(const Node& n) { return isSubnetKey(n.kind); }
bool isSubnetIo(const Node& n) { return n.kind == kSubnetInput || n.kind == kSubnetOutput; }

std::string subnetTitle(const Node& n)
{
    if (isLoopNode(n)) return n.prop("name", "Loop");
    if (isForEachNode(n)) return n.prop("name", "For Each");  // card 43C
    if (isBranchNode(n)) return n.prop("name", "Branch");
    if (blockOf(n) == Block::Cache) return n.prop("name", "Cache to Disk");  // card 44B
    if (isSubnetNode(n)) return n.prop("name", "Subnet");
    if (n.kind == kSubnetInput) return tr("Input: %1", n.prop("name", "?"));
    if (n.kind == kSubnetOutput) return tr("Output: %1", n.prop("name", "?"));
    return {};
}

std::string nodeOwnTitle(const Node& n, const NodeKind* kind)
{
    if (const std::string t = n.prop("title"); !t.empty()) return t;
    if (std::string t = subnetTitle(n); !t.empty()) return t;
    if (kind && (kind->key == "slider" || kind->category == "Input" || kind->category == "Params")) return n.prop("name");
    return {};
}

SubnetPorts subnetPortsOf(const Graph& inner)
{
    std::vector<const Node*> io;
    for (const Node& n : inner.nodes())
        if (isSubnetIo(n)) io.push_back(&n);
    std::stable_sort(io.begin(), io.end(), [](const Node* a, const Node* b) { return a->y != b->y ? a->y < b->y : a->x < b->x; });
    SubnetPorts p;
    for (const Node* n : io)
        (n->kind == kSubnetInput ? p.inputs : p.outputs).push_back({n->prop("name"), typeFromName(n->prop("type", "Any")), n->id});
    return p;
}

SubnetPorts normaliseSubnetPorts(Graph& inner)
{
    SubnetPorts p = subnetPortsOf(inner);
    for (auto* side : {&p.inputs, &p.outputs}) {
        std::set<std::string> taken;
        for (SubnetPort& s : *side) {
            std::string want = s.name;
            while (!want.empty() && want.back() == ' ') want.pop_back();
            while (!want.empty() && want.front() == ' ') want.erase(want.begin());
            if (want.empty()) want = side == &p.inputs ? "Input" : "Output";
            const std::string name = uniqueName(want, taken);
            if (name != s.name) inner.setProp(s.node, "name", name, false);
            s.name = name;
        }
    }
    return p;
}

std::string writeSubnetPorts(const SubnetPorts& p)
{
    json::Value o = json::Value::object();
    o.set("in", portsJson(p.inputs));
    o.set("out", portsJson(p.outputs));
    return json::write(o, 0);
}

SubnetPorts readSubnetPorts(const std::string& text)
{
    SubnetPorts p;
    const auto o = json::parse(text);
    if (!o || !o->isObject()) return p;
    p.inputs = portsFrom(o->get("in"));
    p.outputs = portsFrom(o->get("out"));
    return p;
}

std::string subnetKindKey(const SubnetPorts& p, bool loop) { return blockKindKey(p, loop ? Block::Loop : Block::Subnet); }

std::string blockKindKey(const SubnetPorts& p, Block b)
{
    const std::string word = b == Block::Subnet ? kSubnetKind : blockWord(b);
    if (p.inputs.empty() && p.outputs.empty()) return word;
    std::string sig;
    for (const auto* side : {&p.inputs, &p.outputs}) {
        for (const SubnetPort& s : *side) sig += s.name + '\x1f' + typeName(s.type) + '\x1e';
        sig += '\x1d';
    }
    char hex[24];
    std::snprintf(hex, sizeof hex, "%016llx", static_cast<unsigned long long>(fnv(sig)));
    return word + ":" + hex;
}

std::vector<std::string> loopStates(const SubnetPorts& p)
{
    std::vector<std::string> out;
    for (const SubnetPort& i : p.inputs)
        for (const SubnetPort& o : p.outputs)
            if (i.name == o.name) out.push_back(i.name);
    return out;
}

NodeKind loopKind(const std::string& key, const SubnetPorts& p)
{
    NodeKind k = subnetKind(key, p);
    k.name = "Loop";
    Port max;
    max.name = kLoopMax;
    max.type = Type::Integer;
    max.wholeList = true;
    max.optional = true;
    max.defaults = {Value::integer(100)};
    k.inputs.insert(k.inputs.begin(), max);
    Port count;
    count.name = kLoopCount;
    count.type = Type::Integer;
    k.outputs.push_back(count);
    k.run = [](RunArgs& a, std::string& error) {
        Graph inner;
        const std::string text = a.node.prop(kSubnetGraphProp);
        std::string why;
        if (!text.empty() && !readGraph(text, inner, &why)) {
            error = tr("The loop's inside cannot be read: %1", why);
            return false;
        }
        const NodeKind* self = findKind(a.node.kind);
        static const NodeKind none;
        return runLoop(a, error, self ? *self : none, std::move(inner), readSubnetPorts(a.node.prop(kSubnetPortsProp)));
    };
    return k;
}

NodeKind subnetKind(const std::string& key, const SubnetPorts& p)
{
    NodeKind k;
    k.key = key;
    k.name = "Subnet";
    k.category = "Subnet";
    k.wholeTree = true;
    for (const SubnetPort& s : p.inputs) k.inputs.push_back(portFor(s));
    for (const SubnetPort& s : p.outputs) {
        Port o;
        o.name = s.name;
        o.type = s.type;
        k.outputs.push_back(o);
    }
    k.run = [](RunArgs& a, std::string& error) {
        Graph inner;
        const std::string text = a.node.prop(kSubnetGraphProp);
        std::string why;
        if (!text.empty() && !readGraph(text, inner, &why)) {
            error = tr("The subnet's inside cannot be read: %1", why);
            return false;
        }
        const NodeKind* self = findKind(a.node.kind);
        static const NodeKind none;
        return runInner(a, error, self ? *self : none, std::move(inner), readSubnetPorts(a.node.prop(kSubnetPortsProp)));
    };
    return k;
}

bool setLoop(Graph& g, NodeId id, bool loop)
{
    const Node* n = g.node(id);
    if (!n || !isSubnetNode(*n)) return false;
    if (isLoopNode(*n) == loop) return true;
    return setBlock(g, id, loop ? Block::Loop : Block::Subnet);
}

bool setBlock(Graph& g, NodeId id, Block b)
{
    const Node* n = g.node(id);
    if (!n || !isSubnetNode(*n)) return false;
    const Block was = blockOf(*n);
    if (was == b) return true;
    const SubnetPorts ports = readSubnetPorts(n->prop(kSubnetPortsProp));
    const std::string key = blockKindKey(ports, b);
    if (!findKind(key)) registerKind(blockKind(key, ports, b));
    static const char* const titles[] = {"Subnet", "Loop", "For Each", "Branch", "Cache to Disk"};
    const std::string name = n->prop("name");
    if (name.empty() || name == titles[int(was)]) g.setProp(id, "name", titles[int(b)], false);
    return g.changeKind(id, key);
}

bool innerGraphOf(const Graph& g, NodeId id, Graph& inner, std::string* why)
{
    const Node* n = g.node(id);
    if (!n) {
        if (why) *why = tr("There is no such node.");
        return false;
    }
    std::string text;
    if (isSubnetNode(*n)) text = n->prop(kSubnetGraphProp);
    else if (const auto a = assetOf(n->kind)) text = a->graph;
    else {
        if (why) *why = tr("This node is not a subnet.");
        return false;
    }
    Graph fresh;
    if (!text.empty() && !readGraph(text, fresh, why)) return false;
    inner = std::move(fresh);
    return true;
}

bool setInnerGraph(Graph& g, NodeId id, Graph& inner, bool recompute)
{
    const Node* n = g.node(id);
    if (!n || !isSubnetNode(*n)) return false;
    const Block b = blockOf(*n);  // card 43C: a Loop, For Each or Branch stays one
    const SubnetPorts ports = normaliseSubnetPorts(inner);
    const std::string key = blockKindKey(ports, b);
    if (!findKind(key)) registerKind(blockKind(key, ports, b));
    g.setProp(id, kSubnetGraphProp, writeGraph(inner, 0), recompute);
    g.setProp(id, kSubnetPortsProp, writeSubnetPorts(ports), recompute);
    if (g.node(id)->kind != key) g.changeKind(id, key);
    return true;
}

bool renameSubnetPort(Graph& g, NodeId id, bool output, const std::string& from, const std::string& to, std::string* why)
{
    const Node* n = g.node(id);
    if (!n || !isSubnetNode(*n)) {
        if (why) *why = tr("This node is not a subnet (a saved node is unlocked first).");
        return false;
    }
    Graph inner;
    if (!innerGraphOf(g, id, inner, why)) return false;
    std::string name = to;
    while (!name.empty() && name.back() == ' ') name.pop_back();
    while (!name.empty() && name.front() == ' ') name.erase(name.begin());
    if (name.empty()) {
        if (why) *why = tr("A port needs a name.");
        return false;
    }
    const SubnetPorts ports = subnetPortsOf(inner);
    const auto& side = output ? ports.outputs : ports.inputs;
    NodeId io = 0;
    for (const SubnetPort& p : side) {
        if (p.name == from) io = p.node;
        else if (p.name == name) {
            if (why) *why = tr("There is already a port called \"%1\".", name);
            return false;
        }
    }
    if (!io) {
        if (why) *why = tr("The subnet has no port \"%1\".", from);
        return false;
    }
    if (name == from) return true;
    inner.setProp(io, "name", name, false);
    g.renamePort(id, output, from, name);
    return setInnerGraph(g, id, inner, true);
}

NodeId makeSubnet(Graph& g, const std::vector<NodeId>& ids, const std::string& name, std::string* why)
{
    std::set<NodeId> sel;
    for (NodeId id : ids)
        if (g.node(id)) sel.insert(id);
    if (sel.empty()) {
        if (why) *why = tr("Select the nodes to put in a subnet.");
        return 0;
    }
    Graph inner;
    double minX = 1e300, minY = 1e300, maxX = -1e300;
    for (const Node& n : g.nodes()) {
        if (!sel.count(n.id)) continue;
        inner.insert(n);  // the same id (free in the new graph)
        if (const NodeState* s = g.state(n.id))
            if (NodeState* t = inner.state(n.id)) *t = *s;
        minX = std::min(minX, n.x);
        minY = std::min(minY, n.y);
        maxX = std::max(maxX, n.x);
    }
    std::vector<Link> inside, in, out;
    for (const Link& l : g.links()) {
        const bool f = sel.count(l.from) > 0, t = sel.count(l.to) > 0;
        if (f && t) inside.push_back(l);
        else if (t) in.push_back(l);
        else if (f) out.push_back(l);
    }
    for (const Link& l : inside) inner.addLink(l.from, l.out, l.to, l.in);
    for (const Group& gr : g.groups()) {
        bool all = !gr.members.empty();
        for (NodeId m : gr.members) all = all && sel.count(m);
        if (!all) continue;
        if (const int gid = inner.addGroup(gr.name, gr.members)) inner.setGroupLook(gid, gr.name, gr.note, gr.colour, gr.titleSize);
    }
    // One port per source: links from the same output share an input; an output feeding several places is one output.
    struct Crossing {
        NodeId node;  // outside (inputs) or inside (outputs)
        std::string port;
        std::vector<Link> links;
        std::string name;
        Type type = Type::Any;
        NodeId io = 0;
    };
    auto groupBy = [](const std::vector<Link>& links) {
        std::vector<Crossing> cs;
        for (const Link& l : links) {
            auto it = std::find_if(cs.begin(), cs.end(), [&](const Crossing& c) { return c.node == l.from && c.port == l.out; });
            if (it == cs.end()) {
                cs.push_back({l.from, l.out, {}, {}, Type::Any, 0});
                it = cs.end() - 1;
            }
            it->links.push_back(l);
        }
        return cs;
    };
    std::vector<Crossing> ins = groupBy(in), outs = groupBy(out);
    std::set<std::string> takenIn, takenOut;
    int row = 0;
    for (Crossing& c : ins) {
        const Link& first = c.links.front();
        const NodeKind* tk = g.kindOf(first.to);
        const Port* tp = tk ? tk->input(first.in) : nullptr;
        c.type = tp ? tp->type : Type::Any;
        if (c.type == Type::Any)
            if (const NodeKind* fk = g.kindOf(c.node))
                if (const Port* fp = fk->output(c.port)) c.type = fp->type;
        c.name = uniqueName(first.in, takenIn);
        Node io;
        io.kind = kSubnetInput;
        io.x = minX - 260;
        io.y = minY + 90 * row++;
        io.props["name"] = c.name;
        io.props["type"] = typeName(c.type);
        c.io = inner.insert(std::move(io));
        for (const Link& l : c.links) inner.addLink(c.io, "Value", l.to, l.in);
    }
    row = 0;
    for (Crossing& c : outs) {
        const NodeKind* fk = g.kindOf(c.node);
        const Port* fp = fk ? fk->output(c.port) : nullptr;
        c.type = fp ? fp->type : Type::Any;
        c.name = uniqueName(c.port, takenOut);
        Node io;
        io.kind = kSubnetOutput;
        io.x = maxX + kSubnetNodeWidth + 70;
        io.y = minY + 90 * row++;
        io.props["name"] = c.name;
        io.props["type"] = typeName(c.type);
        c.io = inner.insert(std::move(io));
        inner.connect(c.node, c.port, c.io, "Value");
    }
    const SubnetPorts ports = normaliseSubnetPorts(inner);
    const std::string key = subnetKindKey(ports);
    if (!findKind(key)) registerKind(subnetKind(key, ports));
    for (NodeId id : sel) g.remove(id);
    Node sn;
    sn.kind = key;
    sn.x = std::round((minX + maxX) / 2);
    sn.y = std::round(minY);
    sn.props["name"] = name.empty() ? std::string("Subnet") : name;
    sn.props[kSubnetGraphProp] = writeGraph(inner, 0);
    sn.props[kSubnetPortsProp] = writeSubnetPorts(ports);
    const NodeId sid = g.insert(std::move(sn));
    for (const Crossing& c : ins) g.connect(c.node, c.port, sid, c.name);
    for (const Crossing& c : outs)
        for (const Link& l : c.links) g.addLink(sid, c.name, l.to, l.in);
    return sid;
}

std::vector<NodeId> explodeSubnet(Graph& g, NodeId id, std::string* why)
{
    const Node* sn = g.node(id);
    if (!sn || !isSubnetNode(*sn)) {
        if (why) *why = sn && isAssetKey(sn->kind) ? tr("This is a saved node: unlock it first, then explode it.") : tr("This node is not a subnet.");
        return {};
    }
    Graph inner;
    if (!innerGraphOf(g, id, inner, why)) return {};
    const double sx = sn->x, sy = sn->y;
    const std::map<std::string, Data> ownValues = sn->values;
    double minX = 1e300, minY = 1e300;
    for (const Node& n : inner.nodes())
        if (!isSubnetIo(n)) minX = std::min(minX, n.x), minY = std::min(minY, n.y);
    if (minX > 1e299) minX = sx, minY = sy;
    const SubnetPorts ports = subnetPortsOf(inner);
    // What comes into each input outside, and where each output goes, before the subnet node goes.
    std::map<NodeId, std::vector<Link>> source;  // by Subnet Input node (card 38A: every link into it, in order)
    for (const SubnetPort& p : ports.inputs) source[p.node] = g.linksInto(id, p.name);
    std::map<NodeId, std::vector<Link>> targets;  // by Subnet Output node
    for (const SubnetPort& p : ports.outputs)
        for (const Link& l : g.links())
            if (l.from == id && l.out == p.name) targets[p.node].push_back(l);
    std::map<NodeId, std::string> portOfIo;
    for (const SubnetPort& p : ports.inputs) portOfIo[p.node] = p.name;
    std::map<NodeId, NodeId> ids;
    std::vector<NodeId> added;
    for (const Node& n : inner.nodes()) {
        if (isSubnetIo(n)) continue;
        Node c = n;
        c.id = 0;
        c.x = std::round(n.x - minX + sx);
        c.y = std::round(n.y - minY + sy);
        ids[n.id] = g.insert(std::move(c));
        added.push_back(ids[n.id]);
    }
    for (const Link& l : inner.links()) {
        const Node* from = inner.node(l.from);
        const Node* to = inner.node(l.to);
        if (!from || !to) continue;
        if (!isSubnetIo(*from) && !isSubnetIo(*to)) {
            g.addLink(ids[l.from], l.out, ids[l.to], l.in);
            continue;
        }
        if (from->kind == kSubnetInput && !isSubnetIo(*to)) {
            const auto& src = source[l.from];
            for (const Link& s : src) g.addLink(s.from, s.out, ids[l.to], l.in);
            if (src.empty())
                if (const auto v = ownValues.find(portOfIo[l.from]); v != ownValues.end()) g.setValue(ids[l.to], l.in, v->second);
        }
    }
    for (const SubnetPort& p : ports.outputs) {
        for (const Link& src : inner.linksInto(p.node, "Value")) {
            const Node* from = inner.node(src.from);
            for (const Link& t : targets[p.node]) {
                if (from && from->kind == kSubnetInput) {  // straight through: outside to outside
                    for (const Link& s : source[src.from]) g.addLink(s.from, s.out, t.to, t.in);
                } else if (ids.count(src.from)) g.addLink(ids[src.from], src.out, t.to, t.in);
            }
        }
    }
    for (const Group& gr : inner.groups()) {
        std::vector<NodeId> m;
        for (NodeId x : gr.members)
            if (ids.count(x)) m.push_back(ids[x]);
        if (const int gid = g.addGroup(gr.name, m)) g.setGroupLook(gid, gr.name, gr.note, gr.colour, gr.titleSize);
    }
    g.remove(id);
    return added;
}

void prepareInnerKinds(const Graph& g)
{
    for (const Node& n : g.nodes()) {
        if (!isSubnetNode(n)) continue;
        Graph inner;
        if (readGraph(n.prop(kSubnetGraphProp), inner)) prepareInnerKinds(inner);
    }
}

// ---------------------------------------------------------------- saved subnet nodes

bool isAssetFile(const std::string& text)
{
    const auto o = json::parse(text);
    return o && o->isObject() && o->str("format") == kKindFileFormat && o->str("kind") == "subnet";
}

namespace {

// Card 44F: parameters in the kind file.
json::Value paramsJson(const std::vector<AssetParam>& params)
{
    json::Value arr = json::Value::array();
    for (const AssetParam& p : params) {
        json::Value o = json::Value::object();
        o.set("name", json::Value::string(p.name));
        if (!p.label.empty()) o.set("label", json::Value::string(p.label));
        if (!p.group.empty()) o.set("group", json::Value::string(p.group));
        if (!p.description.empty()) o.set("description", json::Value::string(p.description));
        o.set("node", json::Value::number(double(p.node)));
        o.set("port", json::Value::string(p.port));
        o.set("type", json::Value::string(typeName(p.type)));
        json::Value d = json::Value::array();
        for (const Value& v : p.defaults) d.push(json::Value::string(toText(v)));
        o.set("default", d);
        if (p.ranged) {
            o.set("min", json::Value::number(p.min));
            o.set("max", json::Value::number(p.max));
        }
        if (p.decimals >= 0) o.set("decimals", json::Value::number(p.decimals));
        arr.push(o);
    }
    return arr;
}

Data typedValues(const std::vector<std::string>& texts, Type t)
{
    Data d;
    for (const std::string& x : texts) {
        const Value v = readInput(x);
        if (const auto c = convert(v, t)) d.push_back(*c);
    }
    return d;
}

std::vector<AssetParam> paramsFrom(const json::Value* a)
{
    std::vector<AssetParam> out;
    if (!a || !a->isArray()) return out;
    for (const json::Value& o : a->items) {
        if (!o.isObject()) continue;
        AssetParam p;
        p.name = o.str("name");
        p.label = o.str("label");
        p.group = o.str("group");
        p.description = o.str("description");
        p.node = NodeId(o.num("node"));
        p.port = o.str("port");
        p.type = typeFromName(o.str("type", "Number"));
        std::vector<std::string> texts;
        if (const json::Value* d = o.get("default"); d && d->isArray())
            for (const json::Value& x : d->items)
                if (x.isString()) texts.push_back(x.s);
        p.defaults = typedValues(texts, p.type);
        p.ranged = o.get("min") && o.get("max");
        p.min = o.num("min");
        p.max = o.num("max");
        p.decimals = int(o.num("decimals", -1));
        if (!p.name.empty() && p.node && !p.port.empty()) out.push_back(std::move(p));
    }
    return out;
}

// One version's contents (the file's top, or an entry of its "history").
void writeAssetBody(json::Value& o, const SubnetAsset& a)
{
    o.set("name", json::Value::string(a.name));
    o.set("description", json::Value::string(a.description));
    o.set("assetVersion", json::Value::number(a.version));
    o.set("inputs", portsJson(a.ports.inputs));
    o.set("outputs", portsJson(a.ports.outputs));
    if (!a.params.empty()) o.set("params", paramsJson(a.params));
    if (const auto g = json::parse(a.graph)) o.set("graph", *g);
}

bool readAssetBody(const json::Value& o, SubnetAsset& s, std::string* why)
{
    s.name = o.str("name");
    s.description = o.str("description");
    s.version = std::max(1, int(o.num("assetVersion", 1)));
    s.ports.inputs = portsFrom(o.get("inputs"));
    s.ports.outputs = portsFrom(o.get("outputs"));
    s.params = paramsFrom(o.get("params"));
    const json::Value* g = o.get("graph");
    if (!g || !g->isObject()) {
        if (why) *why = tr("The saved node has no graph.");
        return false;
    }
    s.graph = json::write(*g, 0);
    Graph probe;
    return readGraph(s.graph, probe, why);
}

}  // namespace

bool AssetParam::operator==(const AssetParam& o) const
{
    auto text = [](const Data& d) {
        std::string t;
        for (const Value& v : d) t += toText(v) + ";";
        return t;
    };
    return name == o.name && label == o.label && group == o.group && description == o.description && node == o.node && port == o.port &&
           type == o.type && text(defaults) == text(o.defaults) && ranged == o.ranged && min == o.min && max == o.max && decimals == o.decimals;
}

std::string writeAssetFile(const SubnetAsset& a)
{
    json::Value o = json::Value::object();
    o.set("format", json::Value::string(kKindFileFormat));
    o.set("version", json::Value::number(1));
    o.set("kind", json::Value::string("subnet"));
    o.set("name", json::Value::string(a.name));
    o.set("category", json::Value::string(a.category));
    o.set("description", json::Value::string(a.description));
    if (a.colour) {
        char hex[8];
        std::snprintf(hex, sizeof hex, "#%06x", a.colour & 0xffffffu);
        o.set("colour", json::Value::string(hex));
    }
    o.set("assetVersion", json::Value::number(a.version));
    o.set("inputs", portsJson(a.ports.inputs));
    o.set("outputs", portsJson(a.ports.outputs));
    if (!a.params.empty()) o.set("params", paramsJson(a.params));  // card 44F
    if (const auto g = json::parse(a.graph)) o.set("graph", *g);
    if (!a.history.empty()) {  // card 44F: earlier versions, so graphs saved with them open as they were
        json::Value h = json::Value::array();
        for (const SubnetAsset& old : a.history) {
            json::Value e = json::Value::object();
            writeAssetBody(e, old);
            h.push(e);
        }
        o.set("history", h);
    }
    return json::write(o, 1);
}

bool readAssetFile(const std::string& text, SubnetAsset& a, std::string* why)
{
    std::string err;
    const auto o = json::parse(text, &err);
    if (!o || !o->isObject() || o->str("format") != kKindFileFormat || o->str("kind") != "subnet") {
        if (why) *why = tr("Not a saved subnet node.");
        return false;
    }
    if (o->num("version") > 1) {
        if (why) *why = tr("This node kind file is of version %1; a newer Sophicfire is needed.", int(o->num("version")));
        return false;
    }
    SubnetAsset s;
    s.name = o->str("name");
    s.category = o->str("category");
    s.description = o->str("description");
    const std::string hex = o->str("colour");
    s.colour = hex.size() == 7 && hex[0] == '#' ? unsigned(std::strtoul(hex.c_str() + 1, nullptr, 16)) : 0u;
    s.version = std::max(1, int(o->num("assetVersion", 1)));
    s.ports.inputs = portsFrom(o->get("inputs"));
    s.ports.outputs = portsFrom(o->get("outputs"));
    s.params = paramsFrom(o->get("params"));  // card 44F
    if (const json::Value* h = o->get("history"); h && h->isArray())
        for (const json::Value& e : h->items) {
            SubnetAsset old;
            old.category = s.category;
            old.colour = s.colour;
            if (e.isObject() && readAssetBody(e, old, nullptr) && old.version < s.version) s.history.push_back(std::move(old));
        }
    const json::Value* g = o->get("graph");
    if (!g || !g->isObject()) {
        if (why) *why = tr("The saved node has no graph.");
        return false;
    }
    s.graph = json::write(*g, 0);
    Graph probe;
    if (!readGraph(s.graph, probe, why)) return false;
    if (s.name.empty()) {
        if (why) *why = tr("The node kind has no name.");
        return false;
    }
    a = std::move(s);
    return true;
}

bool isAssetKey(const std::string& key)
{
    std::lock_guard<std::mutex> l(assetsMutex());
    return assets().count(key) > 0;
}

std::optional<SubnetAsset> assetOf(const std::string& key)
{
    std::lock_guard<std::mutex> l(assetsMutex());
    const auto it = assets().find(key);
    if (it == assets().end()) return std::nullopt;
    return it->second;
}

namespace {
NodeKind assetKindOne(const std::string& key, const std::string& baseKey, const SubnetAsset& a)
{
    {
        std::lock_guard<std::mutex> l(assetsMutex());
        assets()[key] = a;
    }
    {
        Graph probe;  // the kinds its inside needs, made here (on the model's thread)
        if (readGraph(a.graph, probe)) prepareInnerKinds(probe);
    }
    NodeKind k;
    k.key = key;
    k.name = key == baseKey ? a.name : a.name + " v" + std::to_string(a.version);
    k.category = "User";
    const size_t slash = key.find('/');
    k.group = slash == std::string::npos || key.size() < 5 ? std::string(kMyNodesPack) : key.substr(5, slash - 5);
    k.colour = a.colour;
    k.wholeTree = true;
    for (const SubnetPort& s : a.ports.inputs) k.inputs.push_back(portFor(s));
    // Card 44F: the parameters, after the Subnet Inputs: each an input with its default.
    for (const AssetParam& p : a.params) {
        Port in;
        in.name = p.name;
        in.type = p.type;
        in.defaults = p.defaults;
        in.optional = true;
        in.wholeList = true;
        k.inputs.push_back(in);
    }
    for (const SubnetPort& s : a.ports.outputs) {
        Port o;
        o.name = s.name;
        o.type = s.type;
        k.outputs.push_back(o);
    }
    const std::string graph = a.graph;
    const SubnetPorts ports = a.ports;
    const std::vector<AssetParam> params = a.params;
    const std::string name = a.name;
    k.run = [baseKey, graph, ports, params, name](RunArgs& r, std::string& error) {
        if (kindHidden(baseKey)) {
            error = tr("Its node pack is turned off (NodePluginList).");
            return false;
        }
        Graph inner;
        std::string why;
        if (!readGraph(graph, inner, &why)) {
            error = tr("The saved node's inside cannot be read: %1", why);
            return false;
        }
        // Card 44F: each parameter's value (what comes in, else its default) set on its input inside.
        for (size_t j = 0; j < params.size(); ++j) {
            const size_t i = ports.inputs.size() + j;
            Data d;
            if (r.inTrees && i < r.inTrees->size())
                for (const Branch& b : (*r.inTrees)[i].branches) d.insert(d.end(), b.items.begin(), b.items.end());
            if (d.empty()) d = params[j].defaults;
            if (d.empty() || !inner.node(params[j].node)) continue;
            inner.setValue(params[j].node, params[j].port, clampParam(params[j], std::move(d)));
        }
        NodeKind self;
        self.name = name;
        return runInner(r, error, self, std::move(inner), ports);
    };
    return k;
}
}  // namespace

NodeKind makeAssetKind(const std::string& key, const SubnetAsset& a)
{
    // Card 44F: the earlier versions kept in the file are kinds of their own ("...@v2", not listed), for graphs saved with them.
    for (const SubnetAsset& old : a.history) registerKind(assetKindOne(assetVersionKey(key, old.version), key, old));
    return assetKindOne(key, key, a);
}

std::optional<SubnetAsset> assetFromSubnet(const Graph& g, NodeId id, std::string* why)
{
    const Node* n = g.node(id);
    if (!n) {
        if (why) *why = tr("There is no such node.");
        return std::nullopt;
    }
    if (const auto a = assetOf(n->kind)) return a;
    if (!isSubnetNode(*n)) {
        if (why) *why = tr("This node is not a subnet.");
        return std::nullopt;
    }
    SubnetAsset a;
    a.name = n->prop("name", "Subnet");
    a.graph = n->prop(kSubnetGraphProp);
    if (a.graph.empty()) a.graph = writeGraph(Graph{}, 0);
    a.ports = readSubnetPorts(n->prop(kSubnetPortsProp));
    return a;
}

std::string saveAsset(const std::string& folder, SubnetAsset a, std::string* why)
{
    if (a.name.empty()) {
        if (why) *why = tr("The node kind has no name.");
        return {};
    }
    const std::string file = kindFileName(a.name);
    const std::string stem = file.substr(0, file.size() - std::string(kKindFileExtension).size());
    const std::string key = std::string("user:") + kMyNodesPack + "/" + stem;
    if (const auto old = assetOf(key)) {
        a.version = std::max(a.version, old->version + 1);
        // Card 44F: the version it replaces is kept (when it differs), the oldest dropped past kAssetHistory.
        a.history = old->history;
        SubnetAsset prev = *old;
        prev.history.clear();
        if (prev.graph != a.graph || !(prev.ports == a.ports) || !(prev.params == a.params)) a.history.push_back(std::move(prev));
        if (a.history.size() > size_t(kAssetHistory)) a.history.erase(a.history.begin(), a.history.end() - kAssetHistory);
    }
    std::error_code ec;
    fs::create_directories(folder, ec);
    const fs::path p = fs::path(folder) / file;
    {
        std::ofstream f(p, std::ios::binary);
        if (!f) {
            if (why) *why = tr("Could not write %1.", p.string());
            return {};
        }
        f << provenance::stampJson(writeAssetFile(a));  // card PROV: the writer stamp
        if (!f) {
            if (why) *why = tr("Could not write %1.", p.string());
            return {};
        }
    }
    registerKind(makeAssetKind(key, a));
    return key;
}

bool useAsset(Graph& g, NodeId id, const std::string& key)
{
    if (!g.node(id) || !findKind(key)) return false;
    for (const char* p : {kSubnetGraphProp, kSubnetPortsProp, "name", "asset.from"}) g.setProp(id, p, {}, false);
    if (const int v = assetVersion(key)) g.setProp(id, kAssetVersionProp, std::to_string(v), false);  // card 44F
    return g.changeKind(id, key);
}

bool unlockAsset(Graph& g, NodeId id, std::string* why)
{
    const Node* n = g.node(id);
    const auto a = n ? assetOf(n->kind) : std::nullopt;
    if (!a) {
        if (why) *why = tr("This node is not a saved node from My Nodes.");
        return false;
    }
    const std::string from = n->kind;
    const std::string key = subnetKindKey(a->ports);
    if (!findKind(key)) registerKind(subnetKind(key, a->ports));
    g.setProp(id, kSubnetGraphProp, a->graph, false);
    g.setProp(id, kSubnetPortsProp, writeSubnetPorts(a->ports), false);
    g.setProp(id, "name", a->name, false);
    g.setProp(id, "asset.from", from + " v" + std::to_string(a->version), false);
    return g.changeKind(id, key);
}

void refreshKindUsers(Graph& g, const std::string& key)
{
    const std::string quoted = "\"" + key + "\"";
    std::vector<NodeId> same, holders;
    for (const Node& n : g.nodes()) {
        if (n.kind == key) same.push_back(n.id);
        else if (isSubnetNode(n) && n.prop(kSubnetGraphProp).find(quoted) != std::string::npos) holders.push_back(n.id);
        else if (const auto a = n.kind.rfind("user:", 0) == 0 ? assetOf(n.kind) : std::nullopt; a && a->graph.find(quoted) != std::string::npos)
            holders.push_back(n.id);
    }
    const int v = assetVersion(key);  // card 44F: the nodes following the new version say so
    for (NodeId id : same) {
        if (v) g.setProp(id, kAssetVersionProp, std::to_string(v), false);
        g.kindChanged(id);
    }
    for (NodeId id : holders) g.markDirty(id);
}

// ---------------------------------------------------------------- card 44F: parameters and versions

namespace {
bool paramType(Type t) { return t == Type::Number || t == Type::Integer || t == Type::Boolean || t == Type::Text || t == Type::Point || t == Type::Vector; }
bool valueNode(const std::string& kind) { return kind == "slider" || kind == "number" || kind == "integer" || kind == "boolean"; }
double numIn(const Graph& g, NodeId id, const char* port, double fallback)
{
    const Data d = g.inputData(id, port);
    const auto v = d.empty() ? std::nullopt : convert(d[0], Type::Number);
    return v && v->asNumber() ? *v->asNumber() : fallback;
}
std::string paramNameFor(const Graph& inner, const Node& n, const std::string& port)
{
    const std::string own = n.prop("name");
    if (valueNode(n.kind)) return own.empty() ? kindTitleOf(inner, n) : own;
    return (own.empty() ? kindTitleOf(inner, n) : own) + " " + port;
}
}  // namespace

std::vector<AssetParam> assetParamCandidates(const Graph& inner)
{
    std::vector<AssetParam> out;
    for (const Node& n : inner.nodes()) {
        if (isSubnetIo(n)) continue;
        const NodeKind* k = inner.kindOf(n.id);
        if (!k) continue;
        for (const Port& p : k->inputs) {
            if (valueNode(n.kind) && p.name != "Value") continue;
            if (!paramType(p.type) || p.multiline || !inner.linksInto(n.id, p.name).empty()) continue;
            const Data d = inner.inputData(n.id, p.name);
            if (d.empty()) continue;
            AssetParam a;
            a.node = n.id;
            a.port = p.name;
            a.type = p.type;
            a.name = paramNameFor(inner, n, p.name);
            a.defaults = d;
            if (n.kind == "slider") {
                a.ranged = true;
                a.min = numIn(inner, n.id, "Min", 0);
                a.max = numIn(inner, n.id, "Max", 10);
                if (a.min > a.max) std::swap(a.min, a.max);
                const std::string dec = n.prop("slider.decimals");
                a.decimals = dec.empty() ? -1 : std::atoi(dec.c_str());
            }
            out.push_back(std::move(a));
        }
    }
    // Value nodes (sliders ...) first: they are what a person set up to be changed.
    std::stable_sort(out.begin(), out.end(), [&](const AssetParam& x, const AssetParam& y) {
        return valueNode(inner.node(x.node)->kind) > valueNode(inner.node(y.node)->kind);
    });
    std::set<std::string> taken;
    for (AssetParam& a : out) a.name = uniqueName(a.name, taken);
    return out;
}

bool resolveAssetParams(const Graph& inner, const SubnetPorts& ports, std::vector<AssetParam>& params, std::string* why)
{
    std::set<std::string> taken;
    for (const SubnetPort& p : ports.inputs) taken.insert(p.name);
    for (const SubnetPort& p : ports.outputs) taken.insert(p.name);  // an input and an output of one name read badly
    for (AssetParam& a : params) {
        const Node* n = inner.node(a.node);
        if (!n) {
            if (why) *why = tr("There is no node %1 inside.", std::to_string(a.node));
            return false;
        }
        const NodeKind* k = inner.kindOf(a.node);
        if (a.port.empty()) a.port = valueNode(n->kind) ? "Value" : std::string();
        const Port* p = k ? k->input(a.port) : nullptr;
        if (!p) {
            if (why) *why = tr("The node %1 inside (%2) has no input \"%3\".", std::to_string(a.node), kindTitleOf(inner, *n), a.port);
            return false;
        }
        if (!inner.linksInto(a.node, a.port).empty()) {
            if (why) *why = tr("%1 of %2 inside is linked: only an input not linked can be a parameter.", a.port, kindTitleOf(inner, *n));
            return false;
        }
        a.type = p->type == Type::Any ? Type::Number : p->type;
        if (a.name.empty()) a.name = a.label.empty() ? paramNameFor(inner, *n, a.port) : a.label;
        if (taken.count(a.name)) {
            if (why) *why = tr("Two inputs would be called \"%1\": give the parameter another name.", a.name);
            return false;
        }
        taken.insert(a.name);
        if (a.defaults.empty()) a.defaults = inner.inputData(a.node, a.port);
        Data typed;
        for (const Value& v : a.defaults)
            if (const auto c = convert(v, a.type)) typed.push_back(*c);
        a.defaults = std::move(typed);
        if (!a.ranged && n->kind == "slider") {
            a.ranged = true;
            a.min = numIn(inner, a.node, "Min", 0);
            a.max = numIn(inner, a.node, "Max", 10);
        }
        if (a.ranged && a.min > a.max) std::swap(a.min, a.max);
        if (a.decimals < 0 && n->kind == "slider")
            if (const std::string d = n->prop("slider.decimals"); !d.empty()) a.decimals = std::atoi(d.c_str());
        a.defaults = clampParam(a, a.defaults);
    }
    return true;
}

Data clampParam(const AssetParam& p, Data d)
{
    for (Value& v : d) {
        if (const auto c = convert(v, p.type)) v = *c;
        if (!p.ranged) continue;
        if (const double* x = v.asNumber()) v = Value::number(std::clamp(*x, p.min, p.max));
        else if (const auto* i = v.asInteger())
            v = Value::integer((long long)std::clamp(double(*i), std::ceil(p.min), std::floor(p.max)));
    }
    return d;
}

int assetVersion(const std::string& key)
{
    std::lock_guard<std::mutex> l(assetsMutex());
    const auto it = assets().find(key);
    return it == assets().end() ? 0 : it->second.version;
}

std::string assetVersionKey(const std::string& key, int version) { return key + "@v" + std::to_string(version); }

std::string assetBaseKey(const std::string& key, int* version)
{
    const size_t at = key.rfind("@v");
    if (key.rfind("user:", 0) != 0 || at == std::string::npos || at + 2 >= key.size() ||
        !std::all_of(key.begin() + long(at) + 2, key.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); })) {
        if (version) *version = 0;
        return key;
    }
    if (version) *version = std::atoi(key.c_str() + at + 2);
    return key.substr(0, at);
}

std::string pinnedAssetKind(const std::string& kind, const std::string& stamp)
{
    if (stamp.empty() || kind.rfind("user:", 0) != 0 || kind.find("@v") != std::string::npos) return kind;
    const int v = std::atoi(stamp.c_str());
    const int latest = assetVersion(kind);
    if (v <= 0 || latest == 0 || v >= latest) return kind;
    const std::string k = assetVersionKey(kind, v);
    return findKind(k) ? k : kind;
}

std::vector<StaleAsset> staleAssetNodes(const Graph& g)
{
    std::vector<StaleAsset> out;
    for (const Node& n : g.nodes()) {
        if (n.kind.rfind("user:", 0) != 0) continue;
        int v = 0;
        const std::string base = assetBaseKey(n.kind, &v);
        if (!v) continue;
        if (const int latest = assetVersion(base); latest > v) out.push_back({n.id, base, v, latest});
    }
    return out;
}

bool updateAssetNode(Graph& g, NodeId id)
{
    const Node* n = g.node(id);
    if (!n) return false;
    int v = 0;
    const std::string base = assetBaseKey(n->kind, &v);
    const int latest = assetVersion(base);
    if (!v || !latest || !findKind(base)) return false;
    g.setProp(id, kAssetVersionProp, std::to_string(latest), false);
    return g.changeKind(id, base);
}

std::string assetDescriptionJson(const std::string& key)
{
    const auto a = assetOf(key);
    const NodeKind* k = findKind(key);
    if (!a || !k) return {};
    json::Value o = json::Value::object();
    o.set("kind", json::Value::string(key));
    o.set("name", json::Value::string(a->name));
    o.set("category", json::Value::string(a->category.empty() ? std::string(kMyNodesPack) : a->category));
    o.set("what", json::Value::string(a->description));
    o.set("version", json::Value::number(a->version));
    int v = 0;
    const std::string base = assetBaseKey(key, &v);
    if (v) o.set("latest_version", json::Value::number(assetVersion(base)));
    if (!a->history.empty()) {
        json::Value h = json::Value::array();
        for (const SubnetAsset& old : a->history) h.push(json::Value::number(old.version));
        o.set("earlier_versions", h);
    }
    json::Value ins = json::Value::array();
    for (const SubnetPort& p : a->ports.inputs) {
        json::Value e = json::Value::object();
        e.set("name", json::Value::string(p.name));
        e.set("type", json::Value::string(typeName(p.type)));
        ins.push(e);
    }
    o.set("inputs", ins);
    // The parameters in the panel's order, under their groups (a group where its first parameter is).
    json::Value groups = json::Value::array();
    std::vector<std::string> order;
    for (const AssetParam& p : a->params)
        if (std::find(order.begin(), order.end(), p.group) == order.end()) order.push_back(p.group);
    for (const std::string& gname : order) {
        json::Value gr = json::Value::object();
        gr.set("group", json::Value::string(gname.empty() ? std::string("General") : gname));
        json::Value list = json::Value::array();
        for (const AssetParam& p : a->params) {
            if (p.group != gname) continue;
            json::Value e = json::Value::object();
            e.set("name", json::Value::string(p.name));
            if (!p.label.empty() && p.label != p.name) e.set("label", json::Value::string(p.label));
            e.set("type", json::Value::string(typeName(p.type)));
            std::string d;
            for (const Value& x : p.defaults) d += (d.empty() ? "" : "; ") + toText(x);
            if (!d.empty()) e.set("default", json::Value::string(d));
            if (p.ranged) {
                e.set("min", json::Value::number(p.min));
                e.set("max", json::Value::number(p.max));
            }
            if (!p.description.empty()) e.set("what", json::Value::string(p.description));
            list.push(e);
        }
        gr.set("params", list);
        groups.push(gr);
    }
    if (!a->params.empty()) o.set("parameters", groups);
    json::Value outs = json::Value::array();
    for (const SubnetPort& p : a->ports.outputs) {
        json::Value e = json::Value::object();
        e.set("name", json::Value::string(p.name));
        e.set("type", json::Value::string(typeName(p.type)));
        outs.push(e);
    }
    o.set("outputs", outs);
    o.set("use", json::Value::string("nodes op=add kind=" + key + "; set a parameter with op=set id=<node> port=<parameter name> value=...; "
                                     "an input not given takes its default."));
    return json::write(o, 1);
}

}  // namespace dn::nodes

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 40B (docs/commands/batch40_plan.md, docs/commands/node_benchmark.md): the node benchmark's driver. Only measures;
// changes nothing in the node core. Driven by tools/eval/node_bench.py, one mode per process:
//
//   DNURBS_NODE_BENCH=kinds   DNB_OUT=<file>      every node kind with its ports, as JSON (the fuzzer builds from it)
//   DNURBS_NODE_BENCH=prepare DNB_IN=<gen.json> DNB_OUT=<file.dnnodes> [DNB_ASSETS=<folder>]
//            a generated graph with "subnets" ([[ids...], ...]) and "saved" ([[ids...], ...]) turned into subnets and
//            saved subnet nodes (two uses of each saved kind), written as a .dnnodes file
//   DNURBS_NODE_BENCH=bench   DNB_IN=<file.dnnodes> [DNB_MODEL=<3dm>] [DNB_SLIDER=<id>:<input>:<value>] [DNB_ASSETS=..]
//            open, first compute, one value changed and computed again, save, undo one step: time and memory of each
//   DNURBS_NODE_BENCH=long    DNB_IN=.. DNB_SLIDER=<id>:<input>:<value> DNB_N=1000
//            the same value changed and the graph computed again N times; memory every 25 runs
//   DNURBS_NODE_BENCH=pieces  DNB_IN=.. DNB_SLIDER=<id>:<input>:<value> DNB_N=50
//            card NODEOPT (2026-12-23): what a pass in the editor is made of, each the mean of N: the value changed and
//            the graph computed in place; the same on a copy of the graph with each result copied back (as the editor's
//            computing thread does); the copy alone; the order; the fingerprints an MCP edit takes; the graph's text
//   DNURBS_NODE_BENCH=digest  DNB_IN=<file.dnnodes> DNB_OUT=<file.txt> [DNB_MODEL=..] [DNB_SLIDER=..] [DNB_ASSETS=..]
//            card 40F: every node's error, warnings and output trees (paths, numbers and points in full precision,
//            geometry by its bounding box) after the first compute and again after the slider change, as text to compare
//            before and after a change to the evaluator
//   DNURBS_NODE_BENCH=fuzz    DNB_IN=<cases.jsonl> [DNB_FROM=<first case>] [DNB_SECONDS=<node limit>]
//            each line {"graph": <dnnodes object>, "special": [{"node", "input", "v": "nan"|"inf"|"-inf"|"empty"|"emptyitem"|
//            "nans"|"big"|"far"|"emptymix"}]} built
//            and computed; "CASE i" before and "DONE i ..." after each (a crash or hang shows as a CASE without DONE)
//
// Lines the script reads start with NODEBENCH (one JSON object) or CASE / DONE. Without DNURBS_NODE_BENCH: skipped.
#include <QElapsedTimer>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <mach/mach.h>
#include <sstream>
#include <string>
#include <sys/resource.h>

#include "core/Document.h"
#include "core/File3dm.h"
#include "core/nodes/CommandNodes.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/Json.h"
#include "core/nodes/Lengths.h"
#include "core/nodes/Limits.h"
#include "core/nodes/NodeAi.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/ScriptNode.h"
#include "core/nodes/Subnet.h"
#include "../testing.h"

namespace {

using namespace dn::nodes;
namespace js = dn::json;

double peakMb()
{
    rusage u{};
    getrusage(RUSAGE_SELF, &u);
#ifdef __linux__
    return double(u.ru_maxrss) / 1024.0;  // kilobytes there
#else
    return double(u.ru_maxrss) / (1024.0 * 1024.0);  // bytes on macOS
#endif
}

// What the process holds now (the footprint Activity Monitor shows) and its resident size, in MB.
double footprintMb()
{
    task_vm_info_data_t info{};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&info, &count) != KERN_SUCCESS) return 0;
    return double(info.phys_footprint) / (1024.0 * 1024.0);
}
double residentMb()
{
    task_vm_info_data_t info{};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&info, &count) != KERN_SUCCESS) return 0;
    return double(info.resident_size) / (1024.0 * 1024.0);
}

std::string env(const char* name, const std::string& fallback = {})
{
    const char* v = std::getenv(name);
    return v && *v ? std::string(v) : fallback;
}

std::string readFile(const std::string& path)
{
    std::ifstream f(path, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

void ensureCommands()
{
    static const bool done = [] {
        const std::string text = readFile(std::string(DNURBS_SOURCE_DIR) + "/registry/commands.json");
        return registerCommandNodes(readRegistry(text)) > 100;
    }();
    (void)done;
}

void loadAssets()
{
    const std::string folder = env("DNB_ASSETS");
    if (!folder.empty() && std::filesystem::exists(folder)) loadNodePacks(folder, {});
}

js::Value num(double v) { return js::Value::number(std::isfinite(v) ? v : 0); }

struct Counts {
    int nodes = 0, errors = 0, warned = 0, computed = 0;
    long long values = 0;
};

// How many nodes were computed since `before` (their revision moved), errors, warnings and values held.
Counts counts(const Graph& g, const std::map<NodeId, unsigned>* before = nullptr)
{
    Counts c;
    for (const Node& n : g.nodes()) {
        ++c.nodes;
        const NodeState* s = g.state(n.id);
        if (!s) continue;
        if (!s->error.empty()) ++c.errors;
        if (!s->warnings.empty()) ++c.warned;
        for (const Data& d : s->outputs) c.values += (long long)d.size();
        if (before) {
            const auto it = before->find(n.id);
            if (it == before->end() || it->second != s->revision) ++c.computed;
        }
    }
    return c;
}

std::map<NodeId, unsigned> revisions(const Graph& g)
{
    std::map<NodeId, unsigned> r;
    for (const Node& n : g.nodes())
        if (const NodeState* s = g.state(n.id)) r[n.id] = s->revision;
    return r;
}

js::Value phase(double ms, const Counts* c = nullptr);
// Each phase also said as soon as it is done ("NODEPHASE name {...}"), so a run stopped by its time cap keeps them.
void sayPhase(const char* name, const js::Value& v) { std::printf("NODEPHASE %s %s\n", name, js::write(v).c_str()); std::fflush(stdout); }

js::Value phase(double ms, const Counts* c)
{
    js::Value o = js::Value::object();
    o.set("ms", num(ms));
    o.set("footprint_mb", num(footprintMb()));
    o.set("resident_mb", num(residentMb()));
    o.set("peak_mb", num(peakMb()));
    if (c) {
        o.set("nodes", num(c->nodes));
        o.set("errors", num(c->errors));
        o.set("warned", num(c->warned));
        o.set("values", num(double(c->values)));
        o.set("computed", num(c->computed));
    }
    return o;
}

struct SliderSpec {
    NodeId id = 0;
    std::string input;
    double value = 0;
};
SliderSpec sliderSpec()
{
    SliderSpec s;
    const std::string t = env("DNB_SLIDER");
    const size_t a = t.find(':'), b = t.rfind(':');
    if (a == std::string::npos || b == a) return s;
    s.id = std::stoull(t.substr(0, a));
    s.input = t.substr(a + 1, b - a - 1);
    s.value = std::stod(t.substr(b + 1));
    return s;
}

void say(const js::Value& v) { std::printf("NODEBENCH %s\n", js::write(v).c_str()); }

std::string typeKey(Type t) { return typeName(t); }

void modeKinds()
{
    ensureCommands();
    js::Value all = js::Value::array();
    for (const NodeKind& k : nodeKinds()) {
        js::Value o = js::Value::object();
        o.set("key", js::Value::string(k.key));
        o.set("category", js::Value::string(k.category));
        o.set("wholeTree", js::Value::boolean(k.wholeTree));
        o.set("mainThread", js::Value::boolean(needsMainThread(k)));
        o.set("readsModel", js::Value::boolean(k.readsModel));
        js::Value ins = js::Value::array(), outs = js::Value::array();
        for (const Port& p : k.inputs) {
            js::Value q = js::Value::object();
            q.set("name", js::Value::string(p.name));
            q.set("type", js::Value::string(typeKey(p.type)));
            q.set("wholeList", js::Value::boolean(p.wholeList));
            q.set("optional", js::Value::boolean(p.optional));
            ins.push(q);
        }
        for (const Port& p : k.outputs) {
            js::Value q = js::Value::object();
            q.set("name", js::Value::string(p.name));
            q.set("type", js::Value::string(typeKey(p.type)));
            outs.push(q);
        }
        o.set("inputs", ins);
        o.set("outputs", outs);
        all.push(o);
    }
    std::ofstream(env("DNB_OUT")) << js::write(all, 1);
    std::printf("NODEBENCH {\"kinds\": %zu}\n", nodeKinds().size());
}

void modePrepare()
{
    ensureCommands();
    const auto spec = js::parse(readFile(env("DNB_IN")));
    CHECK(spec.has_value());
    if (!spec) return;
    Graph g;
    std::string why;
    // The graph part is a dnnodes object as it is.
    const js::Value* graph = spec->get("graph");
    CHECK(graph && readGraph(js::write(*graph), g, &why));
    int subnets = 0, saved = 0;
    if (const js::Value* subs = spec->get("subnets"))
        for (const js::Value& ids : subs->items) {
            std::vector<NodeId> v;
            for (const js::Value& x : ids.items) v.push_back(NodeId(x.n));
            if (makeSubnet(g, v, "Bench Subnet " + std::to_string(subnets + 1), &why)) ++subnets;
            else std::printf("    subnet refused: %s\n", why.c_str());
        }
    const std::string folder = env("DNB_ASSETS");
    if (const js::Value* svd = spec->get("saved"); svd && !folder.empty())
        for (const js::Value& ids : svd->items) {
            std::vector<NodeId> v;
            for (const js::Value& x : ids.items) v.push_back(NodeId(x.n));
            const NodeId sub = makeSubnet(g, v, "Bench Saved " + std::to_string(saved + 1), &why);
            if (!sub) {
                std::printf("    saved subnet refused: %s\n", why.c_str());
                continue;
            }
            auto asset = assetFromSubnet(g, sub, &why);
            if (!asset) continue;
            asset->category = "Math";
            const std::string key = saveAsset(folder, *asset, &why);
            if (!key.empty() && useAsset(g, sub, key)) ++saved;
        }
    std::ofstream(env("DNB_OUT")) << writeGraph(g);
    std::printf("NODEBENCH {\"nodes\": %zu, \"links\": %zu, \"subnets\": %d, \"saved\": %d}\n", g.nodes().size(), g.links().size(),
                subnets, saved);
}

void setLimitsFromEnv()
{
    RunLimits lim = runLimits();
    lim.seconds = std::stod(env("DNB_SECONDS", "120"));
    lim.memoryMB = 1800;
    setRunLimits(lim);
}

void modeBench()
{
    ensureCommands();
    loadAssets();
    setLimitsFromEnv();
    js::Value out = js::Value::object();
    out.set("idle", phase(0));
    dn::Document model;
    std::string why;
    if (const std::string m = env("DNB_MODEL"); !m.empty()) CHECK(dn::read3dm(model, m, &why));
    EvalContext ctx;
    ctx.model = &model;
    QElapsedTimer t;

    // Open: the file read and the graph made from it.
    t.start();
    const std::string text = readFile(env("DNB_IN"));
    Graph g;
    const bool read = readGraph(text, g, &why);
    CHECK(read);
    if (!read) {
        std::printf("    %s\n", why.c_str());
        return;
    }
    prepareInnerKinds(g);
    out.set("open", phase(double(t.nsecsElapsed()) / 1e6));
    sayPhase("open", *out.get("open"));
    out.set("file_bytes", num(double(text.size())));

    // First compute.
    clearScriptCache();
    t.restart();
    {
        Evaluator ev(g);
        ev.runAll(ctx);
    }
    Counts c = counts(g);
    out.set("first", phase(double(t.nsecsElapsed()) / 1e6, &c));
    sayPhase("first", *out.get("first"));
    // The slowest nodes of the first compute (where its time went).
    {
        std::vector<std::pair<double, NodeId>> ms;
        for (const Node& n : g.nodes())
            if (const NodeState* s = g.state(n.id)) ms.push_back({s->ms, n.id});
        std::sort(ms.rbegin(), ms.rend());
        js::Value top = js::Value::array();
        double sum = 0;
        for (const auto& [m, id] : ms) sum += m;
        for (size_t i = 0; i < ms.size() && i < 8; ++i) {
            js::Value o = js::Value::object();
            o.set("id", num(double(ms[i].second)));
            o.set("kind", js::Value::string(g.node(ms[i].second)->kind));
            o.set("ms", num(ms[i].first));
            top.push(o);
        }
        out.set("slowest", top);
        out.set("node_ms_sum", num(sum));
        js::Value errs = js::Value::array();
        for (const Node& n : g.nodes())
            if (const NodeState* s = g.state(n.id); s && !s->error.empty() && errs.items.size() < 5)
                errs.push(js::Value::string(n.kind + ": " + s->error.substr(0, 160)));
        out.set("first_errors", errs);
    }

    // One value changed: only what is downstream of it is computed again.
    const SliderSpec sl = sliderSpec();
    if (sl.id && g.node(sl.id)) {
        auto before = revisions(g);
        t.restart();
        g.setValue(sl.id, sl.input, {Value::number(sl.value)});
        {
            Evaluator ev(g);
            ev.runAll(ctx);
        }
        c = counts(g, &before);
        out.set("slider", phase(double(t.nsecsElapsed()) / 1e6, &c));
        sayPhase("slider", *out.get("slider"));
        out.set("downstream", num(double(g.downstream(sl.id).size())));
        // 2026-12-25: where the changed value's time went, and what the nodes then warned of (a graph quick the first
        // time and slow after a change says so here).
        std::vector<std::pair<double, NodeId>> ms;
        for (const Node& n : g.nodes())
            if (const NodeState* s = g.state(n.id)) ms.push_back({s->ms, n.id});
        std::sort(ms.rbegin(), ms.rend());
        js::Value top = js::Value::array();
        for (size_t i = 0; i < ms.size() && i < 5; ++i) {
            js::Value o = js::Value::object();
            o.set("id", num(double(ms[i].second)));
            o.set("kind", js::Value::string(g.node(ms[i].second)->kind));
            o.set("ms", num(ms[i].first));
            top.push(o);
        }
        out.set("slider_slowest", top);
        js::Value said = js::Value::array();
        for (const Node& n : g.nodes())
            if (const NodeState* s = g.state(n.id); s && said.items.size() < 5) {
                if (!s->error.empty()) said.push(js::Value::string(n.kind + ": " + s->error.substr(0, 200)));
                for (const std::string& w : s->warnings)
                    if (said.items.size() < 5) said.push(js::Value::string(n.kind + " (warning): " + w.substr(0, 200)));
            }
        out.set("slider_said", said);
        std::printf("NODEPHASE slider_slowest %s\n", js::write(*out.get("slider_slowest")).c_str());
        std::printf("NODEPHASE slider_said %s\n", js::write(*out.get("slider_said")).c_str());
        std::fflush(stdout);
    }

    // Save.
    t.restart();
    const std::string saved = writeGraph(g);
    out.set("save", phase(double(t.nsecsElapsed()) / 1e6));
    sayPhase("save", *out.get("save"));
    out.set("save_bytes", num(double(saved.size())));

    // Undo one step: a snapshot before an edit (what the editor does on every edit), the edit computed, then undone and
    // what changed computed again.
    if (sl.id && g.node(sl.id)) {
        GraphUndo undo;
        t.restart();
        undo.record(g, "Bench edit");
        out.set("undo_record", phase(double(t.nsecsElapsed()) / 1e6));
        g.setValue(sl.id, sl.input, {Value::number(sl.value + 1)});
        {
            Evaluator ev(g);
            ev.runAll(ctx);
        }
        auto before = revisions(g);
        t.restart();
        CHECK(undo.undo(g));
        const double undoMs = double(t.nsecsElapsed()) / 1e6;
        prepareInnerKinds(g);
        {
            Evaluator ev(g);
            ev.runAll(ctx);
        }
        c = counts(g, &before);
        js::Value u = phase(double(t.nsecsElapsed()) / 1e6, &c);
        u.set("read_ms", num(undoMs));
        out.set("undo", u);
        sayPhase("undo", u);
    }
#ifdef DNURBS_PYTHON_WORKERS
    shutdownPythonWorkers();
#endif
    out.set("end", phase(0));
    say(out);
}

void modeLong()
{
    ensureCommands();
    loadAssets();
    setLimitsFromEnv();
    dn::Document model;
    std::string why;
    if (const std::string m = env("DNB_MODEL"); !m.empty()) CHECK(dn::read3dm(model, m, &why));
    EvalContext ctx;
    ctx.model = &model;
    Graph g;
    CHECK(readGraph(readFile(env("DNB_IN")), g, &why));
    prepareInnerKinds(g);
    const SliderSpec sl = sliderSpec();
    const int n = std::stoi(env("DNB_N", "1000"));
    const bool withUndo = env("DNB_UNDO") == "1";  // also a snapshot per edit, kept (as the editor's undo keeps 100)
    GraphUndo undo;
    QElapsedTimer t;
    t.start();
    {
        Evaluator ev(g);
        ev.runAll(ctx);
    }
    js::Value series = js::Value::array();
    auto mark = [&](int i, double ms) {
        js::Value o = js::Value::object();
        o.set("i", num(i));
        o.set("footprint_mb", num(footprintMb()));
        o.set("resident_mb", num(residentMb()));
        o.set("ms", num(ms));
        series.push(o);
    };
    mark(0, double(t.nsecsElapsed()) / 1e6);
    double total = 0;
    for (int i = 1; i <= n; ++i) {
        t.restart();
        if (withUndo) undo.record(g, "edit");
        g.setValue(sl.id, sl.input, {Value::number(sl.value + (i % 7) * 0.5)});
        Evaluator ev(g);
        ev.runAll(ctx);
        const double ms = double(t.nsecsElapsed()) / 1e6;
        total += ms;
        if (i % 25 == 0) mark(i, ms);
    }
    js::Value out = js::Value::object();
    out.set("runs", num(n));
    out.set("mean_ms", num(total / std::max(1, n)));
    out.set("series", series);
    out.set("peak_mb", num(peakMb()));
    Counts c = counts(g);
    out.set("errors", num(c.errors));
    say(out);
}

// Card NODEOPT (docs/commands/node_benchmark.md, 2026-12-23): where a pass's time goes in the editor.
void modePieces()
{
    ensureCommands();
    loadAssets();
    setLimitsFromEnv();
    dn::Document model;
    std::string why;
    if (const std::string m = env("DNB_MODEL"); !m.empty()) CHECK(dn::read3dm(model, m, &why));
    EvalContext ctx;
    ctx.model = &model;
    Graph g;
    CHECK(readGraph(readFile(env("DNB_IN")), g, &why));
    prepareInnerKinds(g);
    const SliderSpec sl = sliderSpec();
    const int n = std::max(1, std::stoi(env("DNB_N", "50")));
    {
        Evaluator ev(g);
        ev.runAll(ctx);
    }
    QElapsedTimer t;
    auto mean = [&](auto&& work) {
        t.restart();
        for (int i = 0; i < n; ++i) work(i);
        return double(t.nsecsElapsed()) / 1e6 / n;
    };
    js::Value out = js::Value::object();
    out.set("nodes", num(double(g.nodes().size())));
    out.set("links", num(double(g.links().size())));
    out.set("runs", num(n));
    // The value changed and what is after it computed, in the graph itself.
    out.set("pass_ms", num(mean([&](int i) {
        g.setValue(sl.id, sl.input, {Value::number(sl.value + (i % 7) * 0.5)});
        Evaluator ev(g);
        ev.runAll(ctx);
    })));
    // As the editor does it: a copy of the graph computed, each node's result copied back as it is done.
    out.set("pass_on_copy_ms", num(mean([&](int i) {
        g.setValue(sl.id, sl.input, {Value::number(sl.value + 3.5 + (i % 7) * 0.5)});
        auto work = std::make_shared<Graph>(g);
        Evaluator ev(*work);
        ev.finished = [&](NodeId id, const NodeState& s) {
            if (NodeState* mine = g.state(id)) *mine = s;
        };
        ev.runAll(ctx);
    })));
    // The copy alone (made and dropped).
    out.set("copy_ms", num(mean([&](int) {
        auto work = std::make_shared<Graph>(g);
        CHECK(work->nodes().size() == g.nodes().size());
    })));
    out.set("order_ms", num(mean([&](int) { CHECK(g.order().size() == g.nodes().size()); })));
    out.set("text_ms", num(mean([&](int) { CHECK(!writeGraph(g).empty()); })));
    out.set("fingerprints_ms", num(mean([&](int) { CHECK(graphFingerprints(g).size() == g.nodes().size()); })));
    // Changing the value alone (no compute): marking what is after it.
    out.set("set_value_ms", num(mean([&](int i) { g.setValue(sl.id, sl.input, {Value::number(sl.value + 9 + (i % 7) * 0.5)}); })));
    {
        Evaluator ev(g);
        ev.runAll(ctx);
    }
    out.set("peak_mb", num(peakMb()));
    Counts c = counts(g);
    out.set("errors", num(c.errors));
    say(out);
}

void modeFuzz()
{
    ensureCommands();
    setLimitsFromEnv();
    std::ifstream f(env("DNB_IN"));
    const int from = std::stoi(env("DNB_FROM", "0"));
    dn::Document model;
    std::string line;
    int i = -1;
    QElapsedTimer t;
    while (std::getline(f, line)) {
        ++i;
        if (i < from || line.empty()) continue;
        std::printf("CASE %d\n", i);
        std::fflush(stdout);
        const auto spec = js::parse(line);
        if (!spec || !spec->get("graph")) {
            std::printf("DONE %d bad\n", i);
            continue;
        }
        t.restart();
        Graph g;
        std::string why;
        if (!readGraph(js::write(*spec->get("graph")), g, &why)) {
            std::printf("DONE %d unread %s\n", i, why.c_str());
            continue;
        }
        if (const js::Value* sp = spec->get("special"))
            for (const js::Value& s : sp->items) {
                const NodeId id = NodeId(s.num("node"));
                const std::string v = s.str("v");
                Data d;
                if (v == "nan") d = {Value::number(std::numeric_limits<double>::quiet_NaN())};
                else if (v == "inf") d = {Value::number(std::numeric_limits<double>::infinity())};
                else if (v == "-inf") d = {Value::number(-std::numeric_limits<double>::infinity())};
                else if (v == "nans") d = {Value::number(NAN), Value::number(1), Value::number(NAN)};
                else if (v == "empty") d = {};
                else if (v == "emptyitem") d = {Value{}};
                // Card 40G (the sweep): 2^40, a point at 1e300, an empty item among good ones.
                else if (v == "big") d = {Value::integer(1LL << 40)};
                else if (v == "far") d = {Value::point(ON_3dPoint(1e300, -1e300, 0))};
                else if (v == "emptymix") d = {Value::integer(1), Value{}, Value::integer(2)};
                g.setValue(id, s.str("input"), d);
            }
        EvalContext ctx;
        ctx.model = &model;
        {
            Evaluator ev(g);
            ev.runAll(ctx);
        }
        // Save and read back too (what the file does with these values).
        Graph back;
        const bool again = readGraph(writeGraph(g), back, &why);
        const Counts c = counts(g);
        if (env("DNB_VERBOSE") == "1")
            for (const Node& n : g.nodes())
                if (const NodeState* s = g.state(n.id); s && !s->error.empty()) std::printf("ERR %s | %s\n", n.kind.c_str(), s->error.substr(0, 90).c_str());
        std::printf("DONE %d %.1f ms errors %d reread %d fp %.1f\n", i, double(t.nsecsElapsed()) / 1e6, c.errors, again ? 1 : 0,
                    footprintMb());
        std::fflush(stdout);
    }
    std::printf("NODEBENCH {\"cases\": %d, \"footprint_mb\": %.1f, \"peak_mb\": %.1f}\n", i + 1, footprintMb(), peakMb());
}

// Card 40F: what every node computed, as text (compared byte for byte before and after an evaluator change).
void digestGraph(const Graph& g, std::ostream& out)
{
    auto num = [](double v) {
        char b[64];
        std::snprintf(b, sizeof b, "%.17g", v);
        return std::string(b);
    };
    for (const Node& n : g.nodes()) {
        const NodeState* st = g.state(n.id);
        out << "node " << n.id << " " << n.kind;
        if (!st) {
            out << " (no state)\n";
            continue;
        }
        out << " dirty=" << st->dirty << " runs=" << st->runs;
        if (!env("DNB_TIMES").empty()) out << " ms=" << num(std::round(st->ms));  // card NODEGAP: times only when asked (they vary)
        out << " error=" << st->error << "\n";
        for (const std::string& w : st->warnings) out << "  warn " << w << "\n";
        for (const std::string& w : st->notes) out << "  note " << w << "\n";
        for (size_t k = 0; k < st->trees.size(); ++k) {
            out << "  out " << k << ": " << st->trees[k].branches.size() << " branches, " << (k < st->outputs.size() ? st->outputs[k].size() : 0)
                << " flat\n";
            for (const Branch& b : st->trees[k].branches) {
                out << "   " << pathText(b.path) << " " << b.items.size() << ":";
                for (const Value& v : b.items) {
                    if (const auto* gp = v.asGeometry(); gp && *gp) {
                        const ON_BoundingBox bb = (*gp)->BoundingBox();
                        out << " G" << int((*gp)->ObjectType()) << "[" << num(bb.m_min.x) << "," << num(bb.m_min.y) << "," << num(bb.m_min.z)
                            << ";" << num(bb.m_max.x) << "," << num(bb.m_max.y) << "," << num(bb.m_max.z) << "]";
                    } else if (const double* d = v.asNumber()) out << " " << num(*d);
                    else if (const ON_3dPoint* p = v.asPoint()) out << " P(" << num(p->x) << "," << num(p->y) << "," << num(p->z) << ")";
                    else out << " " << int(v.type()) << ":" << toText(v);
                }
                out << "\n";
            }
        }
    }
}

void modeDigest()
{
    ensureCommands();
    loadAssets();
    setLimitsFromEnv();
    dn::Document model;
    std::string why;
    if (const std::string m = env("DNB_MODEL"); !m.empty()) CHECK(dn::read3dm(model, m, &why));
    EvalContext ctx;
    ctx.model = &model;
    Graph g;
    CHECK(readGraph(readFile(env("DNB_IN")), g, &why));
    // DNB_SCALE=1000: a metre example's lengths as a millimetre model has them (what opening it in mm does).
    if (const std::string s = env("DNB_SCALE"); !s.empty()) convertMetreValues(g, std::stod(s));
    prepareInnerKinds(g);
    clearScriptCache();
    std::ofstream out(env("DNB_OUT"));
    QElapsedTimer t;
    t.start();
    {
        Evaluator ev(g);
        ev.runAll(ctx);
    }
    const double first = double(t.nsecsElapsed()) / 1e6;
    out << "== first\n";
    digestGraph(g, out);
    double slider = 0;
    const SliderSpec sl = sliderSpec();
    if (sl.id && g.node(sl.id)) {
        t.restart();
        g.setValue(sl.id, sl.input, {Value::number(sl.value)});
        Evaluator ev(g);
        ev.runAll(ctx);
        slider = double(t.nsecsElapsed()) / 1e6;
        out << "== slider\n";
        digestGraph(g, out);
    }
    std::printf("NODEBENCH {\"first_ms\": %.1f, \"slider_ms\": %.1f, \"nodes\": %zu}\n", first, slider, g.nodes().size());
}

}  // namespace

TEST(node_bench_40b)
{
    const std::string mode = env("DNURBS_NODE_BENCH");
    if (mode.empty()) {
        std::printf("    (DNURBS_NODE_BENCH not set: skipped)\n");
        return;
    }
    if (mode == "kinds") modeKinds();
    else if (mode == "prepare") modePrepare();
    else if (mode == "bench") modeBench();
    else if (mode == "long") modeLong();
    else if (mode == "pieces") modePieces();  // card NODEOPT
    else if (mode == "fuzz") modeFuzz();
    else if (mode == "digest") modeDigest();  // card 40F
    else std::printf("    unknown DNURBS_NODE_BENCH=%s\n", mode.c_str());
}

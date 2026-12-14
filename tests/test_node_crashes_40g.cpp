// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 40G (docs/commands/batch40_plan.md, "40G 节点崩溃和卡死"): every minimal repro graph the 40B random graphs left in
// data/mcp/eval/results/node_bench/repros/ (and the ones 40G's own runs added) computes without crashing, stops in time,
// stays within memory, and the node that failed before says why (an error or a warning). The specials ("v": nan, inf,
// empty, emptyitem ...) are put in as tools/eval/node_bench.py's driver does (tests/code/test_node_bench_40b.cpp).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <set>
#include <sstream>
#include <string>

#include "core/Document.h"
#include "core/Interrupt.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/Json.h"
#include "core/nodes/Limits.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/NodeKinds.h"
#include "testing.h"
#include "timing.h"

using namespace dn::nodes;
namespace js = dn::json;
namespace fs = std::filesystem;

namespace {

std::string readAll(const fs::path& p)
{
    std::ifstream f(p, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

// The special values the fuzz driver puts in (tests/code/test_node_bench_40b.cpp, modeFuzz).
Data special(const std::string& v)
{
    if (v == "nan") return {Value::number(std::numeric_limits<double>::quiet_NaN())};
    if (v == "inf") return {Value::number(std::numeric_limits<double>::infinity())};
    if (v == "-inf") return {Value::number(-std::numeric_limits<double>::infinity())};
    if (v == "nans") return {Value::number(NAN), Value::number(1), Value::number(NAN)};
    if (v == "emptyitem") return {Value{}};
    if (v == "big") return {Value::integer(1LL << 40)};
    if (v == "far") return {Value::point(ON_3dPoint(1e300, -1e300, 0))};
    if (v == "emptymix") return {Value::integer(1), Value{}, Value::integer(2)};
    return {};  // "empty"
}

struct Outcome {
    bool read = false;
    double seconds = 0;
    double limit = 20;  // card 75D: 20 s on an idle machine, stretched by the load during the run
    double grewMB = 0;
    bool said = false;  // a node of the repro's kinds has an error or a warning
    std::string what;
};

Outcome runRepro(const fs::path& file)
{
    Outcome o;
    const auto rec = js::parse(readAll(file));
    if (!rec) return o;
    const js::Value* spec = rec->get("spec") ? rec->get("spec") : &*rec;
    if (!spec->get("graph")) return o;
    Graph g;
    std::string why;
    if (!readGraph(js::write(*spec->get("graph")), g, &why)) return o;
    o.read = true;
    if (const js::Value* sp = spec->get("special"))
        for (const js::Value& s : sp->items) g.setValue(NodeId(s.num("node")), s.str("input"), special(s.str("v")));
    std::set<std::string> kinds;
    if (const js::Value* ks = rec->get("kinds"))
        for (const js::Value& k : ks->items) kinds.insert(k.s);
    dn::Document model;
    EvalContext ctx;
    ctx.model = &model;
    const double before = dn::processMemoryMB();
    const testing::Stopwatch clock;
    {
        Evaluator ev(g);
        ev.runAll(ctx);
    }
    o.seconds = clock.work();
    o.limit = clock.limit(20);
    o.grewMB = dn::processMemoryMB() - before;
    for (const Node& n : g.nodes()) {
        const NodeState* s = g.state(n.id);
        if (!s) continue;
        if (!kinds.empty() && !kinds.count(n.kind)) continue;
        if (!s->error.empty() || !s->warnings.empty()) {
            o.said = true;
            o.what = n.kind + ": " + (s->error.empty() ? s->warnings.front() : s->error);
        }
    }
    // A repro that only hung (STALL) may now simply compute: a cone of radius 1e9 as Voronoi 3D's box is a fair input,
    // and its one cell is the answer. Then every node of its kinds must have given something, without an error.
    if (!o.said && rec->str("why") == "STALL") {
        bool all = true;
        for (const Node& n : g.nodes()) {
            const NodeState* s = g.state(n.id);
            if (!kinds.empty() && !kinds.count(n.kind)) continue;
            if (!s || !s->error.empty() || s->outputs.empty() || s->outputs[0].empty()) all = false;
        }
        o.said = all;
    }
    return o;
}

}  // namespace

TEST(node_crashes_40g_repros)
{
    // A node may run 10 s here (the 40B driver gave 5 s and Voronoi did not stop); the whole repro must end well inside
    // twice that, and add less than 1 GB.
    const RunLimits was = runLimits();
    RunLimits l = was;
    l.seconds = 10;
    setRunLimits(l);
    const fs::path dir = fs::path(DNURBS_SOURCE_DIR) / "data/mcp/eval/results/node_bench/repros";
    std::vector<fs::path> files;
    for (const auto& e : fs::directory_iterator(dir))
        if (e.path().extension() == ".json") files.push_back(e.path());
    std::sort(files.begin(), files.end());
    CHECK(files.size() >= 38);
    int bad = 0;
    for (const fs::path& f : files) {
        const Outcome o = runRepro(f);
        const bool ok = o.read && o.seconds < o.limit && o.grewMB < 1024 && o.said;
        if (!ok) {
            ++bad;
            std::printf("    %s: read %d, %.1f s, +%.0f MB, said %d\n", f.filename().string().c_str(), o.read ? 1 : 0, o.seconds, o.grewMB,
                        o.said ? 1 : 0);
        }
        CHECK(o.read);
        CHECK(o.seconds < o.limit);
        CHECK(o.grewMB < 1024);
        CHECK(o.said);
    }
    std::printf("    %zu repros, %d not right\n", files.size(), bad);
    RunLimits def;
    setRunLimits(def);
    setRunLimits(was);
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 40A (docs/commands/batch40_plan.md): the script nodes' numbers. Run one case at a time (each in its own process,
// so the peak memory is that case's): DNURBS_BENCH=<case> dnurbs_code_tests bench_script_nodes. Without DNURBS_BENCH it
// is skipped. Cases: py_items, js_items (1000 items through a node that runs item by item), py_curves, js_curves (one
// run making 1000 curves), py_points, py_points_list, js_points (one run reading 1000 points on a surface), idle.
#include <QElapsedTimer>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <sys/resource.h>

#include "core/Document.h"
#include "core/File3dm.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/Limits.h"
#include "core/nodes/ScriptNode.h"
#include "../testing.h"

namespace {

using namespace dn::nodes;

double peakMb(int who)
{
    rusage u{};
    getrusage(who, &u);
#ifdef __linux__
    return double(u.ru_maxrss) / 1024.0;  // kilobytes there
#else
    return double(u.ru_maxrss) / (1024.0 * 1024.0);  // bytes on macOS
#endif
}

std::shared_ptr<const ON_Geometry> benchSurface()
{
    ON_NurbsSurface* s = ON_NurbsSurface::New(3, false, 4, 4, 4, 4);
    s->MakeClampedUniformKnotVector(0, 1.0);
    s->MakeClampedUniformKnotVector(1, 1.0);
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) s->SetCV(i, j, ON_3dPoint(10.0 * i, 20.0 * j / 3.0, std::sin(i * 1.3 + j * 0.7) * 4.0));
    return std::shared_ptr<const ON_Geometry>(s);
}

struct Case {
    bool js;
    std::vector<ScriptPort> ins, outs;
    std::string code;
    std::vector<std::pair<std::string, Data>> values;
    size_t expect;  // values on the first output
};

}  // namespace

TEST(bench_script_nodes)
{
    const char* which = std::getenv("DNURBS_BENCH");
    if (!which || !*which) {
        std::printf("    (DNURBS_BENCH not set: skipped)\n");
        return;
    }
    const std::string name = which;
    Data thousand;
    for (int i = 0; i < 1000; ++i) thousand.push_back(Value::number(i));
    const Data srf = {Value::geometry(benchSurface())};
    Case c{};
    if (name == "idle") {
        std::printf("BENCH idle: 0 ms, self peak %.1f MB, children peak %.1f MB\n", peakMb(RUSAGE_SELF), peakMb(RUSAGE_CHILDREN));
        return;
    } else if (name == "py_items") c = {false, {{"x", Type::Number, false}}, {{"a", Type::Number, false}}, "a = x * 2 + 1\n", {{"x", thousand}}, 1000};
    else if (name == "js_items") c = {true, {{"x", Type::Number, false}}, {{"a", Type::Number, false}}, "a = x * 2 + 1;\n", {{"x", thousand}}, 1000};
    else if (name == "py_curves")
        c = {false, {}, {{"c", Type::Geometry, false}}, "c = [dn.circle((i * 3.0, 0, 0), 1 + i % 5) for i in range(1000)]\n", {}, 1000};
    else if (name == "py_curves_list")
        c = {false, {}, {{"c", Type::Geometry, false}}, "c = dn.map('circle', [((i * 3.0, 0, 0), 1 + i % 5) for i in range(1000)])\n", {}, 1000};
    else if (name == "js_curves")
        c = {true, {}, {{"c", Type::Geometry, false}}, "c = [];\nfor (let i = 0; i < 1000; i++) c.push(dn.circle([i * 3, 0, 0], 1 + i % 5));\n", {}, 1000};
    else if (name == "py_curves_items")
        c = {false, {{"x", Type::Number, false}}, {{"c", Type::Geometry, false}}, "c = dn.circle((x * 3.0, 0, 0), 1 + x % 5)\n", {{"x", thousand}}, 1000};
    else if (name == "js_curves_items")
        c = {true, {{"x", Type::Number, false}}, {{"c", Type::Geometry, false}}, "c = dn.circle([x * 3, 0, 0], 1 + x % 5);\n", {{"x", thousand}}, 1000};
    else if (name == "py_points")
        c = {false, {{"s", Type::Geometry, false}}, {{"p", Type::Point, false}},
             "p = [dn.surface_at(s, (k % 40) / 39, (k // 40) / 24, normalized=True).point for k in range(1000)]\n", {{"s", srf}}, 1000};
    else if (name == "py_points_list")
        c = {false, {{"s", Type::Geometry, false}}, {{"p", Type::Point, false}},
             "p = [e.point for e in dn.surface_at(s, [((k % 40) / 39, (k // 40) / 24) for k in range(1000)], normalized=True)]\n", {{"s", srf}}, 1000};
    else if (name == "js_points")
        c = {true, {{"s", Type::Geometry, false}}, {{"p", Type::Point, false}},
             "p = [];\nfor (let k = 0; k < 1000; k++) p.push(dn.surfaceAt(s, (k % 40) / 39, Math.floor(k / 40) / 24, {normalized: true}).point);\n",
             {{"s", srf}}, 1000};
    else {
        std::printf("    unknown case %s\n", name.c_str());
        CHECK(false);
        return;
    }
    if (!c.js && pythonExecutable().empty()) {
        std::printf("    (no python3: skipped)\n");
        return;
    }
    RunLimits lim = runLimits();
    lim.seconds = 600;  // the slow way (before card 40A) takes longer than a node's usual minute
    setRunLimits(lim);
    Graph g;
    const NodeId n = g.add(c.js ? kJsScriptKind : kScriptKind, 0, 0);
    ScriptSpec spec = scriptSpecOf(*g.node(n));
    spec.inputs = c.ins;
    spec.outputs = c.outs;
    spec.code = c.code;
    std::string why;
    CHECK(setScriptSpec(g, n, spec, &why));
    for (const auto& [port, d] : c.values) g.setValue(n, port, d);
    clearScriptCache();
    dn::Document model;
    EvalContext ctx;
    ctx.model = &model;
    QElapsedTimer t;
    t.start();
    Evaluator ev(g);
    ev.runAll(ctx);
    const qint64 ms = t.elapsed();
    const NodeState* st = g.state(n);
    const size_t got = st && !st->outputs.empty() ? st->outputs[0].size() : 0;
    if (st && !st->error.empty()) std::printf("    error: %s\n", st->error.c_str());
    CHECK(st && st->error.empty() && got == c.expect);
#ifdef DNURBS_PYTHON_WORKERS
    shutdownPythonWorkers();  // card 40A: the workers end (and are waited for) so their peak counts
#endif
    std::printf("BENCH %s: %lld ms, %zu values, self peak %.1f MB, children peak %.1f MB\n", name.c_str(), (long long)ms, got,
                peakMb(RUSAGE_SELF), peakMb(RUSAGE_CHILDREN));
}

// Card 40A acceptance: the user's Grasshopper definitions rebuilt in batch 38 give what they gave before. With
// DNURBS_GH38=<folder> each graph is computed on its model and every node's outputs written to <folder>/<graph>.txt
// (counts, numbers, points, geometry boxes rounded), to compare the files of two builds; without it, skipped.
// DNURBS_GH38_ONLY=<part of a file name> computes only those.
TEST(gh38_digest)
{
    const char* outDir = std::getenv("DNURBS_GH38");
    if (!outDir || !*outDir) {
        std::printf("    (DNURBS_GH38 not set: skipped)\n");
        return;
    }
    const std::string root = std::string(DNURBS_SOURCE_DIR) + "/testfiles/gh_rebuild/";
    struct One {
        const char* model;
        const char* graph;
    };
    const One all[] = {{"brick/brick_wall.3dm", "brick/brick_wall_script.dnnodes"},
                       {"brick/brick_wall.3dm", "brick/brick_wall_python_dn.dnnodes"},
                       {"brick/brick_wall.3dm", "brick/brick_wall_loop.dnnodes"},
                       {"brick/brick_wall.3dm", "brick/brick_wall_nodes.dnnodes"},
                       {"mesh_catenary/mesh_catenary.3dm", "mesh_catenary/mesh_catenary.dnnodes"}};
    const char* only = std::getenv("DNURBS_GH38_ONLY");
    RunLimits lim = runLimits();
    lim.seconds = 900;
    setRunLimits(lim);
    auto r4 = [](double v) {
        char b[64];
        std::snprintf(b, sizeof b, "%.4f", std::abs(v) < 5e-5 ? 0.0 : v);
        return std::string(b);
    };
    for (const One& o : all) {
        if (only && *only && std::string(o.graph).find(only) == std::string::npos) continue;
        std::ifstream f(root + o.graph);
        if (!f) {
            std::printf("    (no %s: skipped)\n", o.graph);
            continue;
        }
        std::stringstream text;
        text << f.rdbuf();
        dn::Document model;
        std::string why;
        CHECK(dn::read3dm(model, root + o.model, &why));
        Graph g;
        CHECK(readGraph(text.str(), g, &why));
        clearScriptCache();
        EvalContext ctx;
        ctx.model = &model;
        QElapsedTimer t;
        t.start();
        Evaluator ev(g);
        ev.runAll(ctx);
        const qint64 ms = t.elapsed();
        std::string name = o.graph;
        name = name.substr(name.find('/') + 1);
        std::ofstream out(std::string(outDir) + "/" + name + ".txt");
        int errors = 0;
        for (const Node& n : g.nodes()) {
            const NodeState* st = g.state(n.id);
            if (!st) continue;
            if (!st->error.empty()) {
                ++errors;
                std::printf("    %s node %llu (%s): %s\n", name.c_str(), (unsigned long long)n.id, n.kind.c_str(), st->error.c_str());
            }
            out << "node " << n.id << " " << n.kind << " error=" << st->error << "\n";
            for (size_t k = 0; k < st->outputs.size(); ++k) {
                out << "  out " << k << ": " << st->outputs[k].size() << " values:";
                for (const Value& v : st->outputs[k]) {
                    if (const auto* gp = v.asGeometry(); gp && *gp) {
                        const ON_BoundingBox b = (*gp)->BoundingBox();
                        out << " G[" << r4(b.m_min.x) << "," << r4(b.m_min.y) << "," << r4(b.m_min.z) << ";" << r4(b.m_max.x) << ","
                            << r4(b.m_max.y) << "," << r4(b.m_max.z) << "]";
                    } else if (const double* d = v.asNumber()) out << " " << r4(*d);
                    else if (const ON_3dPoint* p = v.asPoint()) out << " P(" << r4(p->x) << "," << r4(p->y) << "," << r4(p->z) << ")";
                    else out << " " << toText(v);
                }
                out << "\n";
            }
        }
        std::printf("GH38 %s: %lld ms, %d node errors\n", name.c_str(), (long long)ms, errors);
        CHECK(errors == 0);
    }
#ifdef DNURBS_PYTHON_WORKERS
    shutdownPythonWorkers();
#endif
}

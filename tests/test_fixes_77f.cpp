// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 77F (docs/commands/batch77_plan.md "写指南时发现"): the import nodes bring a file in other units in at its real
// size; a drag command that got nothing says how to type the drag; SelAll's and Delete's answers go through tr().
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/ToolsFiles.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeKinds.h"
#include "testing.h"

using namespace dn::nodes;

namespace {
// The longest side of the first geometry a one-node graph gives, in a model of `units`.
double sizeOf(const std::string& request, const std::string& node, const std::string& output, ON::LengthUnitSystem units)
{
    dn::Document model;
    model.setUnits(units);
    Graph graph;
    std::string why;
    const auto req = dn::json::parse(request, &why);
    if (!req) return -1;
    const BuildResult r = buildGraph(graph, *req);
    if (!r.ok) return std::printf("  %s\n", r.error.c_str()), -1;
    Evaluator ev(graph);
    EvalContext ctx;
    ctx.model = &model;
    ev.runAll(ctx);
    for (const auto& [name, id] : r.names) {
        if (name != node) continue;
        const NodeState* s = graph.state(id);
        const NodeKind* k = graph.kindOf(id);
        const int o = k ? k->outputIndex(output) : -1;
        if (!s || o < 0 || size_t(o) >= s->outputs.size() || s->outputs[size_t(o)].size() == 0) return -2;
        const Data& d = s->outputs[size_t(o)];
        const auto g = d[0].asGeometry();
        if (!g || !*g) return -3;
        const ON_3dVector v = (*g)->BoundingBox().Diagonal();
        return std::max({v.x, v.y, v.z});
    }
    return -4;
}
}  // namespace

// A 3 m long box saved from a metre model is 3000 in a millimetre model, through every import node that reads a 3dm.
TEST(fixes_77f_import_nodes_keep_real_size)
{
    dn::Document metres;
    metres.setUnits(ON::LengthUnitSystem::Meters);
    ON_3dPoint c[8];
    ON_BoundingBox(ON_3dPoint(0, 0, 0), ON_3dPoint(3, 1, 1)).GetCorners(c);
    const std::unique_ptr<ON_Brep> box(ON_BrepBox(c));
    metres.add(*box);
    const std::string path = "/tmp/dnurbs_77f_metres.3dm";
    std::string why;
    CHECK(dn::write3dm(metres, path, &why));
    const auto mm = ON::LengthUnitSystem::Millimeters, m = ON::LengthUnitSystem::Meters;
    const std::string a = R"({"nodes": [{"name": "f", "kind": ")", b = R"(", "set": {"File": ")" + path + R"("}}], "links": []})";
    CHECK(std::abs(sizeOf(a + "import.3dm" + b, "f", "Geometry", mm) - 3000) < 1e-6);
    CHECK(std::abs(sizeOf(a + "import.3dm" + b, "f", "Geometry", m) - 3) < 1e-9);
    CHECK(std::abs(sizeOf(a + "import.content" + b, "f", "Objects", mm) - 3000) < 1e-6);
    CHECK(std::abs(sizeOf(a + "model.block.import" + b, "f", "Objects", mm) - 3000) < 1e-6);
    CHECK(std::abs(sizeOf(a + "model.block.import" + b, "f", "Objects", m) - 3) < 1e-9);
    std::remove(path.c_str());
}

// Sketch ended with nothing drawn says how a drag is typed (it said MCP cannot give one; card 77G made Stroke=).
TEST(fixes_77f_nothing_drawn_says_stroke)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    dn::CommandFilePlayer player(run);
    std::string said;
    run.onFinished([&](const std::string&) { player.commandEnded(true); });
    run.onCancelled([&](const std::string&) { player.commandEnded(false); });
    run.onMessage([&](const std::string& t) { said += t + "\n"; });
    player.onMessage([&](const std::string& t) { said += t + "\n"; });
    player.play(dn::commandFileLines("Sketch Enter"), "t.txt");
    CHECK(!run.active());
    CHECK(said.find("Stroke=x,y,z;x,y,z") != std::string::npos);
    CHECK(said.find("cannot give") == std::string::npos);
}

// MeshSections and MeshSkeleton with Create=Yes make one undo step (they made none: Undo took the mesh away instead).
TEST(fixes_77f_mesh_readers_create_one_undo_step)
{
    for (const char* line : {"MeshSections Z=0,2 Create=Yes", "MeshSkeleton Cells=60 Create=Yes"}) {
        dn::Document doc;
        dn::CommandRunner run(doc);
        dn::CommandFilePlayer player(run);
        run.onFinished([&](const std::string&) { player.commandEnded(true); });
        run.onCancelled([&](const std::string&) { player.commandEnded(false); });
        std::string said;
        run.onMessage([&](const std::string& t) { said += t + "\n"; });
        player.playTyped("MeshCylinder 0,0,0 2 30");
        player.playTyped("SelAll");
        CHECK(doc.objects().size() == 1);
        const size_t steps = doc.undoCount();
        player.playTyped(line);
        CHECK(!run.active());
        if (doc.objects().size() < 2) std::printf("  %s: %s\n", line, said.c_str());
        CHECK(doc.objects().size() > 1);
        CHECK(doc.undoCount() == steps + 1);
        doc.undo();
        CHECK(doc.objects().size() == 1);
    }
}

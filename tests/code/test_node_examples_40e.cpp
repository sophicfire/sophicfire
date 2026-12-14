// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 40E (docs/commands/batch40_plan.md): the node example library, data/node_examples. Each example is written in
// index.json as a build request (the same shape as MCP's nodes op=build) with its comment frames; the .dnnodes files are
// made from it:
//
//   DNURBS_NODE_EXAMPLES_WRITE=1 build/dnurbs_code_tests node_examples_40e     (writes data/node_examples/*.dnnodes)
//
// The test itself opens every .dnnodes file listed, computes it (JavaScript nodes, command nodes, the Environment pack
// from the build's nodepacks folder) and checks: it opens, no node fails or warns, every node computed and is in a
// comment frame with a note, and the file is what index.json makes (so the two never drift apart).

#include <QCoreApplication>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>

#include "core/Document.h"
#include "core/NodeGuides.h"
#include "core/nodes/Lengths.h"
#include "core/nodes/CommandNodes.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/Json.h"
#include "core/nodes/NativePacks.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/ScriptNode.h"
#include "core/nodes/Subnet.h"
#include "../testing.h"

namespace {

using namespace dn::nodes;
namespace js = dn::json;
namespace fs = std::filesystem;

std::string readText(const fs::path& p)
{
    std::ifstream f(p, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

const fs::path kDir = fs::path(DNURBS_SOURCE_DIR) / "data" / "node_examples";

void prepareKinds()
{
    static const bool done = [] {
        registerCommandNodes(readRegistry(readText(fs::path(DNURBS_SOURCE_DIR) / "registry" / "commands.json")));
        // The built-in packs (the Environment pack) from the build tree, as the app reads them from its bundle.
        setBuiltInNativePackFolders({(fs::path(DNURBS_BINARY_DIR) / "nodepacks").string()});
        const fs::path none = fs::temp_directory_path() / "dn40e_no_user_nodes";
        fs::create_directories(none);
        loadNodePacks(none.string(), {});
        return true;
    }();
    (void)done;
}

// The graph an example's entry makes: its build request, then its frames (members by the request's names).
bool makeExample(const js::Value& e, Graph& g, std::string* why)
{
    const js::Value* graph = e.get("graph");
    if (!graph) return *why = "no graph", false;
    const BuildResult b = buildGraph(g, *graph);
    if (!b.ok) return *why = b.error, false;
    // Card NODEGAP2: steps packed into subnets (as MCP's build subnets=), before the frames, which name a subnet by its name.
    if (const js::Value* subnets = e.get("subnets"); subnets && subnets->isArray())
        for (const js::Value& sn : subnets->items) {
            std::vector<NodeId> ids;
            if (const js::Value* ns = sn.get("nodes"))
                for (const js::Value& n : ns->items) {
                    const NodeId id = findNamedNode(g, n.s);
                    if (!id) return *why = "subnet " + sn.str("name") + ": no node " + n.s, false;
                    ids.push_back(id);
                }
            if (!makeSubnet(g, ids, sn.str("name"), why)) return false;
        }
    if (const js::Value* frames = e.get("frames"); frames && frames->isArray())
        for (const js::Value& f : frames->items) {
            std::vector<NodeId> ids;
            if (const js::Value* ns = f.get("nodes"))
                for (const js::Value& n : ns->items) {
                    const NodeId id = findNamedNode(g, n.s);
                    if (!id) return *why = "frame " + f.str("title") + ": no node " + n.s, false;
                    ids.push_back(id);
                }
            const int gid = g.addGroup(f.str("title"), ids);
            unsigned colour = 0;
            if (const std::string c = f.str("colour"); c.size() == 7 && c[0] == '#') colour = unsigned(std::stoul(c.substr(1), nullptr, 16));
            g.setGroupLook(gid, f.str("title"), f.str("text"), colour, 0);
        }
    return true;
}

}  // namespace

TEST(node_examples_40e)
{
    prepareKinds();
    std::string why;
    const auto index = js::parse(readText(kDir / "index.json"), &why);
    CHECK(index && index->get("examples"));
    if (!index || !index->get("examples")) {
        std::printf("    index.json: %s\n", why.c_str());
        return;
    }
    const bool write = std::getenv("DNURBS_NODE_EXAMPLES_WRITE") != nullptr;
    std::set<std::string> categories, keys;
    int examples = 0;
    for (const js::Value& e : index->get("examples")->items) {
        const std::string key = e.str("key");
        CHECK(!key.empty() && keys.insert(key).second);
        CHECK(!e.str("title").empty() && !e.str("title_zh").empty() && !e.str("what").empty() && !e.str("what_zh").empty());
        categories.insert(e.str("category"));
        const fs::path file = kDir / (key + ".dnnodes");
        Graph made;
        const bool ok = makeExample(e, made, &why);
        CHECK(ok);
        if (!ok) {
            std::printf("    %s: %s\n", key.c_str(), why.c_str());
            continue;
        }
        const std::string text = writeGraph(made);
        if (write) {
            std::ofstream(file, std::ios::binary) << text;
            std::printf("    wrote %s\n", file.filename().string().c_str());
        }
        CHECK(fs::exists(file));
        const bool same = readText(file) == text;
        CHECK(same);  // the file is what index.json makes
        if (!same) std::printf("    %s differs from index.json (DNURBS_NODE_EXAMPLES_WRITE=1 writes it again)\n", key.c_str());
        // Opened and computed as the editor does; card 46A: in a millimetre and in a metre model (the example's lengths
        // in metres converted to the model's units as the editor does when it opens one).
        for (const ON::LengthUnitSystem units : {ON::LengthUnitSystem::Millimeters, ON::LengthUnitSystem::Meters}) {
        Graph g;
        const bool read = readGraph(readText(file), g, &why);
        CHECK(read);
        if (!read) continue;
        prepareInnerKinds(g);
        dn::Document model;
        model.setUnits(units);
        convertMetreValues(g, ON::UnitScale(ON::LengthUnitSystem::Meters, units));
        EvalContext ctx;
        ctx.model = &model;
        {
            Evaluator ev(g);
            ev.runAll(ctx);
        }
        const char* unitName = units == ON::LengthUnitSystem::Meters ? "m" : "mm";
        int bad = 0, notComputed = 0;
        std::set<NodeId> framed;
        bool notes = !g.groups().empty();
        for (const Group& gr : g.groups()) {
            framed.insert(gr.members.begin(), gr.members.end());
            notes = notes && !gr.note.empty();
        }
        for (const Node& n : g.nodes()) {
            const NodeState* s = g.state(n.id);
            if (!s || s->dirty) ++notComputed;
            if (s && (!s->error.empty() || !s->warnings.empty())) {
                ++bad;
                std::printf("    %s (%s): node %llu (%s): %s\n", key.c_str(), unitName, (unsigned long long)n.id, n.kind.c_str(),
                            (!s->error.empty() ? s->error : s->warnings.front()).c_str());
            }
            if (!framed.count(n.id)) std::printf("    %s: node %llu (%s) is in no frame\n", key.c_str(), (unsigned long long)n.id, n.kind.c_str());
        }
        CHECK(bad == 0);
        CHECK(notComputed == 0);
        CHECK(notes);
        CHECK(framed.size() == g.nodes().size());
        if (units == ON::LengthUnitSystem::Meters) continue;
        std::printf("    %-24s %-12s %2zu nodes, %zu frames\n", key.c_str(), e.str("category").c_str(), g.nodes().size(), g.groups().size());
        ++examples;
        }
    }
    std::printf("    %d examples in %zu categories\n", examples, categories.size());
    CHECK(examples >= 10);
}

// Card 77F: the JavaScript node's guide example (test_node_guides.cpp runs the others; only this program has the engine).
TEST(node_guide_script_js)
{
    prepareKinds();
    const dn::NodeGuide* g = dn::findNodeGuide("script.js");
    CHECK(g && g->check.values.size() == 1);
    if (!g || g->check.values.empty()) return;
    Graph graph;
    std::vector<std::pair<std::string, unsigned long long>> ids;
    std::string why;
    const bool built = dn::buildNodeGuideExample(*g, graph, &ids, &why);
    if (!built) std::printf("    %s\n", why.c_str());
    CHECK(built && ids.size() == 1);
    if (!built || ids.empty()) return;
    dn::Document model;
    EvalContext ctx;
    ctx.model = &model;
    Evaluator ev(graph);
    ev.runAll(ctx);
    const NodeState* s = graph.state(ids[0].second);
    if (s && !s->error.empty()) std::printf("    %s\n", s->error.c_str());
    const NodeKind* k = graph.kindOf(ids[0].second);
    const int o = k ? k->outputIndex(g->check.output) : -1;
    CHECK(s && s->error.empty() && o >= 0);
    if (!s || o < 0) return;
    CHECK(s->outputs[size_t(o)].size() == 1 && toText(s->outputs[size_t(o)][0]) == g->check.values[0]);
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 27D (docs/commands/mcp_ai_modeling.md): the node guides AI clients read (data/mcp/node_guides.json). Every guide
// names a kind that exists and only ports it has; every example graph is built headless, computes without an error on
// any node, and gives the output its check states.
#include <cmath>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

#include "core/CommandRunner.h"
#include "core/CommandSearch.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/nodes/Lengths.h"
#include "core/IntentPlace.h"
#include "core/NodeGuides.h"
#include "core/nodes/CommandNodes.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NativePacks.h"
#include "core/nodes/ScriptNode.h"
#include "core/nodes/NodeKinds.h"
#include "core/ToolsFiles.h"
#include "testing.h"

using namespace dn::nodes;

namespace {

std::vector<std::string> pieces(const std::string& s)
{
    std::vector<std::string> out;
    std::stringstream in(s);
    for (std::string p; std::getline(in, p, ',');) {
        size_t a = p.find_first_not_of(' '), b = p.find_last_not_of(' ');
        out.push_back(a == std::string::npos ? std::string() : p.substr(a, b - a + 1));
    }
    return out;
}

// "2.5" against 2.500000001, "0,0,0" against a point piece by piece, words as they are (case does not matter).
bool same(const std::string& want, const std::string& got)
{
    const auto w = pieces(want), g = pieces(got);
    if (w.size() != g.size()) return false;
    for (size_t i = 0; i < w.size(); ++i) {
        const auto a = readNumber(w[i]), b = readNumber(g[i]);
        if (a && b) {
            if (std::abs(*a - *b) > 1e-6 * std::max(1.0, std::abs(*a))) return false;
            continue;
        }
        std::string x = w[i], y = g[i];
        for (auto& c : x) c = char(std::tolower(static_cast<unsigned char>(c)));
        for (auto& c : y) c = char(std::tolower(static_cast<unsigned char>(c)));
        if (x != y) return false;
    }
    return true;
}

// Card N-G3: the command nodes ("cmd:..."), registered from the registry as the program does, so the general guide for
// them (kCommandNodeGuide) names a kind that exists.
void ensureCommandNodes()
{
    static const bool done = [] {
        std::ifstream f(std::string(DNURBS_SOURCE_DIR) + "/registry/commands.json");
        std::stringstream s;
        s << f.rdbuf();
        return registerCommandNodes(readRegistry(s.str())) > 100;
    }();
    CHECK(done);
}

// Card 43D: the guides of the Environment attribute kinds (env.*) build graphs with the Environment pack's kinds; the
// pack is loaded from the build as a built-in one for the examples test, and unloaded after it.
std::string emptyPackFolder()
{
    const auto dir = std::filesystem::temp_directory_path() / "dnurbs_node_guides_packs";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    return dir.string();
}

void loadEnvironmentPack()
{
    setBuiltInNativePackFolders({DNURBS_ENV_PACK_DIR});
    loadNodePacks(emptyPackFolder(), {});
}

void unloadEnvironmentPack()
{
    unloadNativePacks();
    setBuiltInNativePackFolders({});
    loadNodePacks(emptyPackFolder(), {});
}

// Card 77F: what an example needs before its graph: objects made by its setup lines, and the small files it reads (a text,
// bytes, or the model itself saved), written where the guide says (/tmp/dnurbs_guide_...).
std::string fromBase64(const std::string& t)
{
    std::string out;
    unsigned acc = 0;
    int bits = 0;
    for (char c : t) {
        const int v = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
        if (v < 0) continue;
        acc = (acc << 6) | unsigned(v), bits += 6;
        if (bits >= 8) bits -= 8, out += char((acc >> bits) & 255);
    }
    return out;
}

void prepareExample(const dn::NodeGuide& g, dn::Document& model)
{
    if (!g.setup.empty()) {
        dn::CommandRunner run(model);
        dn::CommandFilePlayer player(run);
        run.onFinished([&](const std::string&) { player.commandEnded(true); });
        run.onCancelled([&](const std::string&) { player.commandEnded(false); });
        for (const std::string& line : g.setup) {
            player.playTyped(line);
            if (run.active()) std::printf("  %s: setup left waiting: %s\n", g.kind.c_str(), line.c_str());
            CHECK(!run.active());
        }
    }
    for (const auto& f : g.files) {
        std::string why;
        bool ok = false;
        if (f.model) ok = dn::write3dm(model, f.path, &why);
        else {
            std::ofstream o(f.path, std::ios::binary);
            o << (f.base64.empty() ? f.text : fromBase64(f.base64));
            ok = bool(o);
        }
        if (!ok) std::printf("  %s: could not write %s %s\n", g.kind.c_str(), f.path.c_str(), why.c_str());
        CHECK(ok);
    }
}

}  // namespace

TEST(node_guides_read)
{
    ensureCommandNodes();
    loadEnvironmentPack();  // card 77H: the env.* and native:Environment/* guides name the pack's kinds
    std::string why;
    const auto guides = dn::parseNodeGuides(dn::nodeGuidesText(), &why);
    if (!why.empty()) std::printf("  node_guides.json: %s\n", why.c_str());
    CHECK(why.empty());
    CHECK(guides.size() >= 60);
    std::set<std::string> seen;
    for (const auto& g : guides) {
        const NodeKind* k = findKind(g.kind);
        if (!k) std::printf("  no kind %s\n", g.kind.c_str());
        CHECK(k);
        if (!seen.insert(g.kind).second) std::printf("  %s twice\n", g.kind.c_str());
        CHECK(!g.what.empty());
        CHECK(!g.nodes.empty());
        CHECK(!g.check.node.empty() && !g.check.output.empty());
        CHECK(g.check.count >= 0 || !g.check.values.empty() || !g.check.geometry.empty());
        if (!k) continue;
        // Every port described is one the kind has, and every port is described.
        for (const auto& [name, text] : g.inputs) {
            if (!k->input(name)) std::printf("  %s has no input %s\n", g.kind.c_str(), name.c_str());
            CHECK(k->input(name));
        }
        for (const auto& [name, text] : g.outputs) {
            if (!k->output(name)) std::printf("  %s has no output %s\n", g.kind.c_str(), name.c_str());
            CHECK(k->output(name));
        }
        if (g.inputs.size() != k->inputs.size() || g.outputs.size() != k->outputs.size())
            std::printf("  %s: describes %zu of %zu inputs, %zu of %zu outputs\n", g.kind.c_str(), g.inputs.size(), k->inputs.size(),
                        g.outputs.size(), k->outputs.size());
        CHECK(g.inputs.size() == k->inputs.size() && g.outputs.size() == k->outputs.size());
        // The example uses the kind itself.
        bool uses = false;
        for (const auto& n : g.nodes) uses = uses || n.kind == g.kind;
        uses = uses || g.build.find("\"" + g.kind + "\"") != std::string::npos;  // card 77F: in the inside of a subnet or a loop
        if (!uses) std::printf("  %s: its example does not use it\n", g.kind.c_str());
        CHECK(uses);
        // describe_node's text is valid and names the kind.
        const std::string json = dn::nodeGuideJson(g, *k);
        CHECK(json.find("\"kind\": \"" + g.kind + "\"") != std::string::npos);
        CHECK(dn::findNodeGuide(g.kind) != nullptr);
        CHECK(dn::findNodeGuide(k->name) != nullptr);
    }
    unloadEnvironmentPack();
}

TEST(node_guides_examples)
{
    ensureCommandNodes();
    loadEnvironmentPack();
    int ran = 0;
    for (const auto& g : dn::nodeGuides()) {
        if (g.kind == "script.js") continue;  // card 77F: needs the app's JavaScript engine: dnurbs_code_tests runs it
        dn::Document model;
        // Card 46A: the examples' numbers are written in metres (the architecture ones mark them, props "metres"); their
        // checks are too: computed in a metre model.
        for (const char* fam : {"arch.", "urban.", "terrain.", "recipe.", "tile.", "env."})
            if (g.kind.rfind(fam, 0) == 0) model.setUnits(ON::LengthUnitSystem::Meters);
        Graph graph;
        std::vector<std::pair<std::string, unsigned long long>> ids;
        std::string why;
        prepareExample(g, model);  // card 77F: the objects and files it reads
        const bool built = dn::buildNodeGuideExample(g, graph, &ids, &why);
        if (!built) std::printf("  %s: example not built: %s\n", g.kind.c_str(), why.c_str());
        CHECK(built);
        if (!built) continue;
        convertMetreValues(graph, ON::UnitScale(ON::LengthUnitSystem::Meters, model.units()));  // card 46A: as MCP's build
        Evaluator ev(graph);
        EvalContext ctx;
        ctx.model = &model;
        ev.runAll(ctx);
        bool clean = true;
        for (const Node& n : graph.nodes())
            if (const NodeState* s = graph.state(n.id); s && !s->error.empty()) {
                std::printf("  %s: node %s: %s\n", g.kind.c_str(), n.kind.c_str(), s->error.c_str());
                clean = false;
            }
        CHECK(clean);
        NodeId id = 0;
        for (const auto& [name, i] : ids)
            if (name == g.check.node) id = i;
        const NodeKind* k = graph.kindOf(id);
        const int o = k ? k->outputIndex(g.check.output) : -1;
        if (o < 0) std::printf("  %s: check names %s.%s, not in the example\n", g.kind.c_str(), g.check.node.c_str(), g.check.output.c_str());
        CHECK(o >= 0);
        if (o < 0) continue;
        const NodeState* s = graph.state(id);
        const Data none;
        const Data& d = s && size_t(o) < s->outputs.size() ? s->outputs[size_t(o)] : none;
        auto show = [&] {
            std::string t;
            for (size_t i = 0; i < d.size() && i < 8; ++i) t += (i ? "; " : "") + toText(d[i]);
            return t;
        };
        if (g.check.count >= 0 && int(d.size()) != g.check.count)
            std::printf("  %s: %zu items, the guide says %d (%s)\n", g.kind.c_str(), d.size(), g.check.count, show().c_str());
        CHECK(g.check.count < 0 || int(d.size()) == g.check.count);
        for (size_t i = 0; i < g.check.values.size(); ++i) {
            std::string want = g.check.values[i];
            if (g.check.metres && model.units() != ON::LengthUnitSystem::Meters)  // card 77F: a length in metres, in the model's units
                want = toText(Value(std::atof(want.c_str()) * ON::UnitScale(ON::LengthUnitSystem::Meters, model.units())));
            const bool ok = i < d.size() && same(want, toText(d[i]));
            if (!ok) std::printf("  %s: item %zu is not %s (%s)\n", g.kind.c_str(), i, g.check.values[i].c_str(), show().c_str());
            CHECK(ok);
        }
        if (!g.check.geometry.empty()) {
            const Value::Geometry* gp = d.empty() ? nullptr : d[0].asGeometry();
            const ON_Geometry* geo = gp ? gp->get() : nullptr;
            const std::string kind = geo ? geometryKind(*geo) : "nothing";
            if (kind != g.check.geometry) std::printf("  %s: first item is %s, the guide says %s\n", g.kind.c_str(), kind.c_str(), g.check.geometry.c_str());
            CHECK(kind == g.check.geometry);
        }
        ++ran;
    }
    std::printf("  %d node guide examples run\n", ran);
    CHECK(ran >= 60);
    unloadEnvironmentPack();
}

// Card N-G3 (docs/commands/node_editor_gh.md): every command node without a guide of its own gets the general one; a
// command node's Options and Steps take one entry a line, and the error says so when a line holds several.
TEST(node_guides_command_nodes)
{
    ensureCommandNodes();
    const dn::NodeGuide* g = dn::findNodeGuide("cmd:mesh.mesh_box");
    CHECK(g && g->kind == dn::kCommandNodeGuide && dn::nodeGuideCovers(*g, "cmd:mesh.mesh_box"));
    CHECK(g && !dn::nodeGuideCovers(*g, "mesh.box"));
    CHECK(dn::findNodeGuide("cmd:no.such") != nullptr);  // the general one: describe_node only asks for kinds that exist
    // Options written on one line: the command fails, and the error says how to write them.
    dn::Document model;
    Graph graph;
    const NodeId c = graph.add(dn::kCommandNodeGuide, 0, 0);
    CHECK(c != 0);
    graph.setValue(c, "Options", Data{Value::text("VerticalFaces=4 AroundFaces=12")});
    graph.setValue(c, "Steps", Data{Value::text("0,0,0 5 10")});
    Evaluator ev(graph);
    EvalContext ctx;
    ctx.model = &model;
    ev.runAll(ctx);
    const NodeState* s = graph.state(c);
    CHECK(s && !s->error.empty() && s->error.find("one entry a line") != std::string::npos);
    if (s) std::printf("  crowded options: %s\n", s->error.c_str());
    // One a line: it makes the cylinder.
    graph.setValue(c, "Options", Data{Value::text("VerticalFaces=4\nAroundFaces=12")});
    graph.setValue(c, "Steps", Data{Value::text("0,0,0\n5\n10")});
    Evaluator ev2(graph);
    ev2.runAll(ctx);
    s = graph.state(c);
    if (s && !s->error.empty()) std::printf("  one a line: %s\n", s->error.c_str());
    CHECK(s && s->error.empty() && !s->outputs.empty() && s->outputs[0].size() == 1);
}

// Card N-G3: nodes_kinds' search (dn::searchNodeKinds) and find_commands' pointers to the placement intents.
TEST(node_guides_search)
{
    ensureCommandNodes();
    CHECK(dn::searchWords("series") == std::vector<std::string>{"series"});
    auto first = [](const std::string& q, int within) {
        const auto hits = dn::searchNodeKinds(q);
        for (int i = 0; i < within && i < int(hits.size()); ++i)
            if (hits[size_t(i)].kind) {
                if (i == 0) std::printf("  '%s' first: %s (%zu found)\n", q.c_str(), hits[0].kind->key.c_str(), hits.size());
            }
        return hits;
    };
    auto has = [](const std::vector<dn::NodeKindHit>& hits, const std::string& key, int within) {
        for (int i = 0; i < within && i < int(hits.size()); ++i)
            if (hits[size_t(i)].kind->key == key) return true;
        return false;
    };
    CHECK(has(first("series", 5), "list.series", 3));
    CHECK(has(first("laplacian", 5), "mesh.smooth", 3));
    const auto section = first("section brep plane", 5);
    CHECK(has(section, "x.brep_plane", 3));
    CHECK(section.size() < 40);
    CHECK(has(first("range of numbers between two values", 5), "list.range", 5));
    CHECK(has(first("hexagon grid", 5), "grid.hex", 3));
    CHECK(dn::searchNodeKinds("").size() > 200);
    // find_commands: "drop to the ground" and "put on top of" name intent op=drop and op=place first.
    auto ops = dn::intent::placeOpsForQuery("drop it to the ground");
    CHECK(!ops.empty() && ops[0] == "drop");
    ops = dn::intent::placeOpsForQuery("put the lamp on top of the table");
    CHECK(!ops.empty() && ops[0] == "place");
    CHECK(dn::intent::placeOpsForQuery("make a sphere").empty());
    CHECK(dn::intent::placeOpsForQuery("line between two points").empty());
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 38C (docs/commands/batch38_nodes_from_gh.md): the `nodes` ops take a node by its build name (core/nodes/NodeRefs.h)
// and the names survive a rebuild and a file; a script node's ports given through MCP are checked; a graph about to be
// opened says which script and file-command nodes it has (the MCP gate asks only then).
#include <string>

#include "core/nodes/GraphBuild.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/NodeRefs.h"
#include "core/nodes/ScriptNode.h"
#include "core/nodes/Subnet.h"
#include "testing.h"

using namespace dn::nodes;
namespace json = dn::json;

namespace {

json::Value parsed(const std::string& text)
{
    std::string why;
    const auto v = json::parse(text, &why);
    if (!v) std::printf("  bad JSON in the test: %s\n", why.c_str());
    return v ? *v : json::Value();
}

const char* kWall = R"({"clear": true,
    "nodes": [{"name": "Courses", "kind": "slider", "set": {"Min": 1, "Max": 40, "Value": 12}},
              {"name": "Bricks", "kind": "script"},
              {"name": "Height", "kind": "number"}],
    "links": ["Courses.Value -> Bricks.x"]})";

}  // namespace

TEST(node_refs_38c_1_names_resolve_and_survive_a_rebuild)
{
    Graph g;
    BuildResult r = buildGraph(g, parsed(kWall));
    if (!r.ok) std::printf("  %s\n", r.error.c_str());
    CHECK(r.ok);
    std::string why;
    const NodeId bricks = resolveNodeRef(g, "Bricks", &why);
    CHECK(bricks != 0 && isScriptNode(*g.node(bricks)));
    CHECK(resolveNodeRef(g, " bricks ", &why) == bricks);  // any case, spaces trimmed
    CHECK(resolveNodeRef(g, std::to_string(bricks), &why) == bricks);  // an id as text stays that id
    CHECK(resolveNodeRef(g, "999", &why) == 999);  // a number is passed on (the op says there is no such node)
    why.clear();
    CHECK(resolveNodeRef(g, "Mortar", &why) == 0);
    CHECK(why.find("no node named \"Mortar\"") != std::string::npos);
    CHECK(why.find("Courses = ") != std::string::npos && why.find("Bricks = ") != std::string::npos && why.find("Height = ") != std::string::npos);
    why.clear();
    CHECK(resolveNodeRef(g, "", &why) == 0 && !why.empty());

    // Built again (clear=true): new ids, the same names.
    BuildResult again = buildGraph(g, parsed(kWall));
    CHECK(again.ok);
    const NodeId bricks2 = resolveNodeRef(g, "Bricks", &why);
    CHECK(bricks2 != 0 && bricks2 != bricks);
    CHECK(g.node(bricks) == nullptr);

    // Saved and read back: the names are there.
    Graph back;
    CHECK(readGraph(writeGraph(g), back, &why));
    CHECK(resolveNodeRef(back, "courses", &why) != 0 && resolveNodeRef(back, "Bricks", &why) == bricks2);

    // Two nodes of one name: refused, with their ids.
    const NodeId extra = back.add("number");
    back.setProp(extra, "name", "Height", false);
    why.clear();
    CHECK(resolveNodeRef(back, "Height", &why) == 0);
    CHECK(why.find("names 2 nodes") != std::string::npos);

    Graph none;
    CHECK(namedNodesText(none) == "(no node has a name)");
}

TEST(node_refs_38c_2_script_ports_checked)
{
    std::string why;
    auto p = readPortsChecked("P:Point:list; L:number ;Mode:Text:item", &why);
    CHECK(p && p->size() == 3);
    if (p && p->size() == 3) {
        CHECK((*p)[0].name == "P" && (*p)[0].type == Type::Point && (*p)[0].list);
        CHECK((*p)[1].name == "L" && (*p)[1].type == Type::Number && !(*p)[1].list);  // any case
        CHECK((*p)[2].type == Type::Text && !(*p)[2].list);
    }
    p = readPortsChecked("a", &why);
    CHECK(p && p->size() == 1 && (*p)[0].type == Type::Any);
    p = readPortsChecked("", &why);
    CHECK(p && p->empty());
    why.clear();
    CHECK(!readPortsChecked("P:Pointt", &why) && why.find("no port type \"Pointt\"") != std::string::npos && why.find("Geometry") != std::string::npos);
    CHECK(!readPortsChecked("P:Point:lots", &why) && why.find("list") != std::string::npos);
    CHECK(!readPortsChecked(":Number", &why) && why.find("without a name") != std::string::npos);
    CHECK(!readPortsChecked("a:Number:list:x", &why));

    // The checked ports set on a script node, as op=script does: the links into ports still there are kept.
    Graph g;
    BuildResult r = buildGraph(g, parsed(kWall));
    CHECK(r.ok);
    const NodeId bricks = resolveNodeRef(g, "Bricks", &why);
    ScriptSpec s = scriptSpecOf(*g.node(bricks));
    s.inputs = *readPortsChecked("x:Number;Curve:Geometry:list", &why);
    s.outputs = *readPortsChecked("Count:Integer;Ends:Point", &why);
    CHECK(setScriptSpec(g, bricks, s, &why));
    const NodeKind* k = g.kindOf(bricks);
    CHECK(k && k->input("Curve") && k->input("x"));
    CHECK(k && k->outputIndex("Count") >= 0 && k->outputIndex("Ends") >= 0);
    CHECK(g.linkInto(bricks, "x").has_value());
}

TEST(node_refs_38c_3_graph_risks_before_opening)
{
    Graph plain;
    CHECK(buildGraph(plain, parsed(R"({"nodes": [{"name": "n", "kind": "number"}, {"name": "s", "kind": "slider"}]})")).ok);
    auto never = [](const std::string&) { return false; };
    GraphRisks r = graphRisks(plain, never);
    CHECK(r.nodes == 2 && !r.any());

    Graph wall;
    CHECK(buildGraph(wall, parsed(kWall)).ok);
    std::string why;
    const NodeId bricks = resolveNodeRef(wall, "Bricks", &why);
    ScriptSpec s = scriptSpecOf(*wall.node(bricks));
    s.code = "import math\na = x * 2\n";
    CHECK(setScriptSpec(wall, bricks, s, &why));
    r = graphRisks(wall, never);
    CHECK(r.any() && r.scripts.size() == 1 && r.fileCommands.empty());
    if (!r.scripts.empty()) {
        CHECK(r.scripts[0].find("Bricks (node ") == 0);
        CHECK(r.scripts[0].find("Python, 2 lines: import math") != std::string::npos);
    }

    // Inside a subnet too.
    Graph outer = wall;
    const NodeId sub = makeSubnet(outer, {bricks}, "Layer", &why);
    CHECK(sub != 0);
    r = graphRisks(outer, never);
    CHECK(r.scripts.size() == 1);
    if (!r.scripts.empty()) CHECK(r.scripts[0].find(" in Layer)") != std::string::npos);

    // A command node whose command works with files (the window's rule; here any command counts).
    if (findKind("cmd:curve.circle")) {
        Graph cmds;
        cmds.add("cmd:curve.circle");
        r = graphRisks(cmds, [](const std::string& c) { return c == "Circle"; });
        CHECK(r.fileCommands.size() == 1 && r.scripts.empty());
    }
}

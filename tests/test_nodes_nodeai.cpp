// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card NODEAI (docs/commands/nodes_for_ai.md): what the `nodes` tool needs to answer an AI client well (core/nodes/NodeAi.h,
// NodeRefs.h): near names ("did you mean"), ports in any case and a node's only port, link types that do not convert,
// a node taken by its kind's name, and after a change only the nodes it touched. The window's side (the answers, the slim
// tools/list entry, describe_tool nodes op=) is checked live by tests/mcp/test_nodes_ai_live.py.
#include <algorithm>
#include <string>

#include "core/Document.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/NodeAi.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/NodeRefs.h"
#include "testing.h"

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
};

bool has(const std::vector<NodeId>& v, NodeId x) { return std::find(v.begin(), v.end(), x) != v.end(); }
bool contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

}  // namespace

TEST(nodes_nodeai_1_near_names)
{
    CHECK(nameKey("Point Count") == "pointcount");
    CHECK(nameKey("point_count") == "pointcount");
    const std::vector<std::string> ports{"Points", "Tangents", "Parameters"};
    auto near = nearestNames("Point", ports);
    CHECK(!near.empty() && near.front() == "Points");  // starts it
    near = nearestNames("Tangnets", ports);
    CHECK(!near.empty() && near.front() == "Tangents");  // two letters swapped
    CHECK(nearestNames("Elephant", ports).empty());      // nothing near
    CHECK(nearestNames("", ports).empty());
    CHECK(didYouMean("conect", {"connect", "disconnect", "set"}) == " (did you mean connect?)");
    CHECK(didYouMean("dost", {"dots", "rings"}) == " (did you mean dots?)");  // two letters swapped: one edit
    CHECK(didYouMean("lin", {"line", "linear"}) == " (did you mean line or linear?)");
    CHECK(didYouMean("zzz", {"connect"}).empty());
    // At most three, each once.
    near = nearestNames("a", {"ab", "ab", "ac", "ad", "ae"});
    CHECK(near.size() == 3 && near[0] == "ab" && near[1] == "ac");
}

TEST(nodes_nodeai_2_ports_in_any_case)
{
    const NodeKind* divide = findKind("crv.divide");
    CHECK(divide != nullptr);
    if (!divide) return;
    std::string why;
    CHECK(resolvePort(*divide, false, "Curve", &why) == "Curve");
    CHECK(resolvePort(*divide, false, "curve", &why) == "Curve");
    CHECK(resolvePort(*divide, true, "points", &why) == "Points");
    CHECK(resolvePort(*divide, true, "POINTS", &why) == "Points");
    why.clear();
    CHECK(resolvePort(*divide, true, "Point", &why).empty());
    CHECK(contains(why, "has no output \"Point\"") && contains(why, "its outputs: Points, Tangents, Parameters") && contains(why, "did you mean Points"));
    why.clear();
    CHECK(resolvePort(*divide, true, "Curve", &why).empty());  // an input named where an output is asked
    CHECK(contains(why, "Curve is an input of it"));
    // Left out: the only port on that side; several: refused, naming them.
    const NodeKind* circle = findKind("crv.circle");
    CHECK(circle && resolvePort(*circle, true, "", &why) == "Circle");
    why.clear();
    CHECK(circle && resolvePort(*circle, false, "", &why).empty() && contains(why, "name one (Plane, Radius)"));
}

TEST(nodes_nodeai_3_link_types)
{
    CHECK(typeFit(Type::Number, Type::Number) == TypeFit::All);
    CHECK(typeFit(Type::Any, Type::Point) == TypeFit::All);
    CHECK(typeFit(Type::Number, Type::Integer) == TypeFit::All);
    CHECK(typeFit(Type::Point, Type::Plane) == TypeFit::All);
    CHECK(typeFit(Type::Geometry, Type::Point) == TypeFit::Some);  // a point object converts, a curve does not
    CHECK(typeFit(Type::Geometry, Type::Number) == TypeFit::None);
    CHECK(typeFit(Type::Plane, Type::Colour) == TypeFit::None);
    CHECK(linkTypeWarning(Type::Number, Type::Integer, "1.Value", "2.Count").empty());
    const std::string none = linkTypeWarning(Type::Geometry, Type::Number, "1.Circle", "2.Radius");
    CHECK(contains(none, "1.Circle (Geometry) -> 2.Radius (Number)") && contains(none, "do not convert"));
    const std::string some = linkTypeWarning(Type::Geometry, Type::Plane, "1.Circle", "3.Plane");
    CHECK(contains(some, "only point objects convert"));
}

TEST(nodes_nodeai_4_node_by_its_kind_name)
{
    Graph g;
    const NodeId ring = g.add("crv.circle");
    const NodeId div = g.add("crv.divide");
    const NodeId dots = g.add("crv.circle");
    g.setProp(dots, "name", "dots", false);
    std::string why;
    CHECK(resolveNodeRef(g, "Divide Curve", &why) == div);   // the one node of that kind, by its name
    CHECK(resolveNodeRef(g, "divide curve", &why) == div);   // any case
    CHECK(resolveNodeRef(g, "crv.divide", &why) == div);     // or its key
    CHECK(resolveNodeRef(g, "dots", &why) == dots);          // a name first
    why.clear();
    CHECK(resolveNodeRef(g, "Circle on Plane", &why) == 0);  // two of them
    CHECK(contains(why, "is the kind of 2 nodes") && contains(why, std::to_string(ring)) && contains(why, std::to_string(dots)));
    why.clear();
    CHECK(resolveNodeRef(g, "dost", &why) == 0);
    CHECK(contains(why, "no node named \"dost\"") && contains(why, "did you mean dots"));
    why.clear();
    CHECK(resolveNodeRef(g, "Divde Curve", &why) == 0);
    CHECK(contains(why, "did you mean Divide Curve"));
}

TEST(nodes_nodeai_5_only_the_touched_nodes)
{
    // Two separate chains: a circle divided into points (and a polyline through them), and a line divided by length.
    Run r;
    Graph& g = r.g;
    const NodeId ring = g.add("crv.circle");
    const NodeId div = g.add("crv.divide");
    const NodeId poly = g.add("crv.polyline");
    const NodeId line = g.add("crv.line");
    const NodeId div2 = g.add("crv.divide.length");
    CHECK(g.connect(ring, "Circle", div, "Curve"));
    CHECK(g.connect(div, "Points", poly, "Points"));
    CHECK(g.connect(line, "Line", div2, "Curve"));
    r.run();
    auto before = graphFingerprints(g);
    CHECK(before.size() == 5);

    // Nothing changed: nothing listed.
    GraphChanges c = graphChanges(before, g);
    CHECK(c.changed.empty() && c.removed.empty() && c.unchanged == 5);

    // The circle's radius: it and the nodes after it, not the line's chain.
    g.setValue(ring, "Radius", {Value::number(4)});
    r.run();
    c = graphChanges(before, g);
    CHECK(c.changed.size() == 3 && has(c.changed, ring) && has(c.changed, div) && has(c.changed, poly));
    CHECK(!has(c.changed, line) && !has(c.changed, div2) && c.unchanged == 2);

    // A setting that computes nothing (preview off) still shows as changed for that node only.
    before = graphFingerprints(g);
    g.setPreview(line, false);
    c = graphChanges(before, g);
    CHECK(c.changed.size() == 1 && c.changed[0] == line);

    // Removed nodes are said apart; a new node is listed.
    before = graphFingerprints(g);
    g.remove(poly);
    const NodeId extra = g.add("number");
    r.run();
    c = graphChanges(before, g);
    CHECK(c.removed.size() == 1 && c.removed[0] == poly);
    CHECK(has(c.changed, extra) && !has(c.changed, ring));

    // A link replaced: the node it goes into is listed (it is computed again with the new input).
    before = graphFingerprints(g);
    CHECK(g.connect(line, "Line", div, "Curve"));
    r.run();
    c = graphChanges(before, g);
    CHECK(has(c.changed, div) && !has(c.changed, ring) && !has(c.changed, div2));
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 77H (docs/commands/batch77_plan.md "写指南时发现" 77C/77D, batch58_plan.md 58J/58K/58L): the node bugs found while
// writing the node guides and the node book: links into one input in guide examples, values with spaces, hatch line
// angles, the Section Cage table, boxes on a turned plane, meshes moved after their box was asked for, gem counts,
// mesh corners on triangles, the graft note, text without the window, the viewports without the window, node titles.
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/NodeGuides.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/Lengths.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/Subnet.h"
#include "testing.h"

using namespace dn::nodes;

namespace {

bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

// One guide-style example (the node_guides.json form) built and computed.
struct Example {
    Graph graph;
    std::vector<std::pair<std::string, unsigned long long>> ids;
    dn::Document model;
    std::string why;
    bool built = false;
    explicit Example(const std::string& example, bool metres = false)
    {
        if (metres) model.setUnits(ON::LengthUnitSystem::Meters);
        const auto guides = dn::parseNodeGuides(R"({"guides": [{"kind": "x", "what": "x", "example": )" + example + "}]}", &why);
        if (guides.size() != 1) return;
        built = dn::buildNodeGuideExample(guides[0], graph, &ids, &why);
        if (!built) std::printf("    not built: %s\n", why.c_str());
        run();
    }
    void run()
    {
        Evaluator ev(graph);
        EvalContext ctx;
        ctx.model = &model;
        ev.runAll(ctx);
    }
    NodeId id(const std::string& name) const
    {
        for (const auto& [n, i] : ids)
            if (n == name) return i;
        return 0;
    }
    const NodeState* state(const std::string& name) const { return graph.state(id(name)); }
    Data out(const std::string& name, const std::string& port) const
    {
        const NodeState* s = state(name);
        const NodeKind* k = graph.kindOf(id(name));
        const int o = k ? k->outputIndex(port) : -1;
        if (!s || o < 0 || size_t(o) >= s->outputs.size()) return {};
        return s->outputs[size_t(o)];
    }
    std::string error(const std::string& name) const
    {
        const NodeState* s = state(name);
        return s ? s->error : "no state";
    }
};

double num(const Value& v)
{
    if (const double* d = v.asNumber()) return *d;
    if (const long long* i = v.asInteger()) return double(*i);
    return NAN;
}

}  // namespace

// Several links into one input in a guide example are all kept (Graph::addLink after the first), and the steps given to
// the AI say add=true for the second.
TEST(fixes_77h_guide_links_join)
{
    Example e(R"({"nodes": [{"name": "a", "kind": "point", "set": {"X": "1"}}, {"name": "b", "kind": "point", "set": {"X": "2"}},
                  {"name": "n", "kind": "list.length"}], "links": ["a.Point -> n.List", "b.Point -> n.List"],
                  "check": {"node": "n", "output": "Length", "values": ["2"]}})");
    CHECK(e.built);
    const Data d = e.out("n", "Length");
    CHECK(d.size() == 1 && num(d[0]) == 2);
    const auto guides = dn::parseNodeGuides(R"({"guides": [{"kind": "list.length", "what": "x", "example": {"nodes": [{"name": "a", "kind": "point"},
        {"name": "b", "kind": "point"}, {"name": "n", "kind": "list.length"}], "links": ["a.Point -> n.List", "b.Point -> n.List"],
        "check": {"node": "n", "output": "Length", "count": 1}}}]})");
    const std::string json = dn::nodeGuideJson(guides[0], *findKind("list.length"));
    CHECK(has(json, "connect from=b out=Point to=n in=List add=true") && !has(json, "from=a out=Point to=n in=List add=true"));
}

// A text value of a single space stays a space (it was trimmed to nothing).
TEST(fixes_77h_text_value_keeps_spaces)
{
    CHECK(splitTextValues(" ") == std::vector<std::string>{" "});
    CHECK(splitTextValues("a; b") == (std::vector<std::string>{"a", "b"}));
    Example e(R"({"nodes": [{"name": "r", "kind": "text.replace", "set": {"Text": "a_b_c", "Find": "_", "Replace With": " "}}], "links": [],
                  "check": {"node": "r", "output": "Result", "count": 1}})");
    const Data d = e.out("r", "Result");
    CHECK(d.size() == 1 && d[0].asText() && *d[0].asText() == "a b c");
}

// Hatch Line writes the angle in degrees for any angle (-45 gave -0.785398..., 400 gave 6.98...).
TEST(fixes_77h_hatchline_degrees)
{
    for (const auto& [angle, want] : std::vector<std::pair<std::string, std::string>>{{"-45", "315;"}, {"400", "40;"}, {"45", "45;"}}) {
        Example e(R"({"nodes": [{"name": "h", "kind": "draft.hatchline", "set": {"Angle": ")" + angle + R"("}}], "links": [],
                      "check": {"node": "h", "output": "Line", "count": 1}})");
        const Data d = e.out("h", "Line");
        const std::string t = d.empty() || !d[0].asText() ? std::string() : *d[0].asText();
        std::printf("    Angle %s: %s\n", angle.c_str(), t.c_str());
        CHECK(t.rfind(want, 0) == 0);
    }
}

// Section Cage's Table as text with ';' set the way nodes set and the guides set it (it was split into list items).
TEST(fixes_77h_section_cage_table_text)
{
    Example e(R"({"nodes": [{"name": "c", "kind": "subd.section_cage", "set": {"Table": "0:0,4;6,5;8,2/20:0,6;9,7;11,3"}}], "links": [],
                  "check": {"node": "c", "output": "Faces", "count": 1}})");
    CHECK(e.error("c").empty());
    if (!e.error("c").empty()) std::printf("    %s\n", e.error("c").c_str());
    const Data f = e.out("c", "Faces");
    CHECK(f.size() == 1 && num(f[0]) > 0);
}

// Bounding Box on Plane measures curved content by the curve, not its control points: a circle of radius 3 on a plane
// turned 45 degrees has a 6 x 6 box (area 36, not 72).
TEST(fixes_77h_bbox_plane_tight)
{
    Example e(R"({"nodes": [{"name": "c", "kind": "crv.circle", "set": {"Radius": "3"}}, {"name": "p", "kind": "pl.rotate", "set": {"Angle": "45"}},
                  {"name": "b", "kind": "sf.bbox_plane"}, {"name": "a", "kind": "crv.area"}],
                  "links": ["c.Circle -> b.Content", "p.Plane -> b.Plane", "b.Box -> a.Curve"], "check": {"node": "a", "output": "Area", "count": 1}})");
    const Data d = e.out("a", "Area");
    std::printf("    area %g\n", d.empty() ? -1.0 : num(d[0]));
    CHECK(d.size() == 1 && std::abs(num(d[0]) - 36) < 1e-3);
}

// Tween Meshes and Point Deform give meshes whose box is their own, even when the input's box had been asked for (the
// window's preview asks: in the app every in-between mesh read the input's box).
TEST(fixes_77h_moved_meshes_fresh_box)
{
    Example e(R"({"nodes": [{"name": "a", "kind": "mesh.plane", "set": {"Width": "10", "Height": "10"}}, {"name": "mv", "kind": "xf.move", "set": {"Motion": "0,0,4"}},
                  {"name": "t", "kind": "tween.meshes", "set": {"Count": "3"}}, {"name": "b", "kind": "srf.bbox"},
                  {"name": "d", "kind": "morph.pointdeform", "set": {"Points": "5,5,0", "Motion": "0,0,3"}}, {"name": "db", "kind": "srf.bbox"}],
                  "links": ["a.Mesh -> t.Mesh A", "a.Mesh -> mv.Geometry", "mv.Geometry -> t.Mesh B", "t.Meshes -> b.Geometry",
                            "a.Mesh -> d.Geometry", "d.Geometry -> db.Geometry"], "check": {"node": "b", "output": "Max", "count": 3}})");
    // As the window does: the inputs' boxes asked for, then the tween and the deform computed again.
    for (const char* n : {"a", "mv"})
        for (const Value& v : e.out(n, n[0] == 'a' ? "Mesh" : "Geometry"))
            if (const auto* g = v.asGeometry(); g && *g) (*g)->BoundingBox();
    e.graph.setValue(e.id("t"), "Count", {Value::integer(3)});
    e.graph.setValue(e.id("d"), "Motion", {Value::vector(ON_3dVector(0, 0, 3))});
    e.run();
    const Data mx = e.out("b", "Max");
    CHECK(mx.size() == 3);
    if (mx.size() == 3) {
        std::printf("    tween tops: %g %g %g\n", mx[0].asPoint()->z, mx[1].asPoint()->z, mx[2].asPoint()->z);
        CHECK(std::abs(mx[0].asPoint()->z) < 1e-9 && std::abs(mx[1].asPoint()->z - 2) < 1e-6 && std::abs(mx[2].asPoint()->z - 4) < 1e-6);
    }
    const Data dm = e.out("db", "Max");
    CHECK(dm.size() == 1 && dm[0].asPoint() && std::abs(dm[0].asPoint()->z - 3) < 1e-6);
}

// Gems On Curve refuses a count past Pave's limit before making anything (2 mm gems round a 10 m circle in a metre model
// closed the MCP connection), with a word on the units.
TEST(fixes_77h_gems_on_curve_count_limit)
{
    Example e(R"({"nodes": [{"name": "c", "kind": "crv.circle", "set": {"Radius": "10"}}, {"name": "g", "kind": "jewelry.gems_on_curve", "set": {"Size": "2", "Gap": "0.5"}}],
                  "links": ["c.Circle -> g.Curve"], "check": {"node": "g", "output": "Gems", "count": 0}})", true);
    std::printf("    %s\n", e.error("g").substr(0, 90).c_str());
    CHECK(has(e.error("g"), "more than 20000") && e.out("g", "Gems").empty());
}

// Mesh Springs' Corners on a triangulated grid: its four corners (only the two without a diagonal were found).
TEST(fixes_77h_mesh_springs_corners_on_triangles)
{
    Example e(R"({"nodes": [{"name": "m", "kind": "mesh.plane", "set": {"Width Count": "4", "Height Count": "4"}}, {"name": "t", "kind": "mesh.triangulate"},
                  {"name": "s", "kind": "phys.meshsprings"}, {"name": "q", "kind": "phys.meshsprings"}],
                  "links": ["m.Mesh -> t.Mesh", "t.Mesh -> s.Mesh", "m.Mesh -> q.Mesh"], "check": {"node": "s", "output": "Corners", "count": 4}})");
    std::printf("    corners: triangles %zu, quads %zu\n", e.out("s", "Corners").size(), e.out("q", "Corners").size());
    CHECK(e.out("s", "Corners").size() == 4);
    CHECK(e.out("q", "Corners").size() == 4);
}

// A grafted list against a plain one is a crossing that was asked for: a note, not a warning, also when the graft was
// made upstream (Graft Tree).
TEST(fixes_77h_graft_upstream_is_a_note)
{
    Example e(R"({"nodes": [{"name": "a", "kind": "list.series", "set": {"Count": "3"}}, {"name": "b", "kind": "list.series", "set": {"Count": "4"}},
                  {"name": "g", "kind": "tree.graft"}, {"name": "add", "kind": "math.add"}],
                  "links": ["b.Series -> g.Tree", "a.Series -> add.A", "g.Tree -> add.B"], "check": {"node": "add", "output": "Result", "count": 12}})");
    const NodeState* s = e.state("add");
    CHECK(s && s->warnings.empty() && !s->notes.empty());
    if (s)
        for (const auto& w : s->warnings) std::printf("    warning: %s\n", w.c_str());
}

// Text Curves without the window: our own letters, outlined (it said it needed the window's fonts).
TEST(fixes_77h_text_curves_headless)
{
    Example e(R"({"nodes": [{"name": "t", "kind": "sets.text.curves", "set": {"Text": "Hi", "Height": "10"}}], "links": [],
                  "check": {"node": "t", "output": "Curves", "count": 2}})");
    const Data d = e.out("t", "Curves");
    std::printf("    %zu curves, error \"%s\"\n", d.size(), e.error("t").c_str());
    CHECK(e.error("t").empty() && !d.empty());
    bool closed = true;
    for (const Value& v : d)
        if (const auto* g = v.asGeometry(); g && *g)
            if (const ON_Curve* c = ON_Curve::Cast(g->get())) closed = closed && c->IsClosed();
    CHECK(closed);
}

// Query Viewports without the window: the four standard views (none here, four in the app).
TEST(fixes_77h_viewports_headless)
{
    Example e(R"({"nodes": [{"name": "v", "kind": "view.viewports"}], "links": [], "check": {"node": "v", "output": "Names", "count": 4}})");
    const Data d = e.out("v", "Names");
    CHECK(d.size() == 4);
}

// A node's own title: the "title" prop on any node, an input's name; other nodes keep their kind's title.
TEST(fixes_77h_node_titles)
{
    Graph g;
    const NodeId s = g.add("slider"), c = g.add("crv.circle");
    g.setProp(s, "name", "count_a", false);
    g.setProp(c, "name", "ring", false);
    CHECK(nodeOwnTitle(*g.node(s), g.kindOf(s)) == "count_a");
    CHECK(nodeOwnTitle(*g.node(c), g.kindOf(c)).empty());
    g.setProp(c, "title", "Rim", false);
    g.setProp(s, "title", "Rib count", false);
    CHECK(nodeOwnTitle(*g.node(c), g.kindOf(c)) == "Rim" && nodeOwnTitle(*g.node(s), g.kindOf(s)) == "Rib count");
}

namespace {
// A course example read from data/node_examples, sliders set, computed.
struct Course {
    dn::Document model;
    Graph g;
    bool read = false;
    explicit Course(const std::string& key)
    {
        std::ifstream f(std::string(DNURBS_SOURCE_DIR) + "/data/node_examples/" + key + ".dnnodes", std::ios::binary);
        std::stringstream text;
        text << f.rdbuf();
        std::string why;
        read = readGraph(text.str(), g, &why);
    }
    void run()
    {
        Evaluator ev(g);
        EvalContext ctx;
        ctx.model = &model;
        ev.runAll(ctx);
    }
    size_t count(NodeId id, size_t o = 0) const
    {
        const NodeState* s = g.state(id);
        return s && o < s->outputs.size() ? s->outputs[o].size() : 0;
    }
    std::string warnings(NodeId id) const
    {
        std::string w;
        if (const NodeState* s = g.state(id))
            for (const auto& x : s->warnings) w += x + " | ";
        return w;
    }
};
}  // namespace

// 58L: Region Slits on the 8-7 egg crate with 6 and 4 ribs left a region unslit ("A region could not be slit").
TEST(fixes_77h_region_slits_rib_counts)
{
    for (const auto& [na, nb] : std::vector<std::pair<int, int>>{{6, 4}, {8, 6}, {5, 3}, {7, 5}}) {
        Course c("course_8_07_egg_crate_notches");
        CHECK(c.read);
        c.g.setValue(11, "Value", {Value::number(na)});
        c.g.setValue(12, "Value", {Value::number(nb)});
        c.run();
        const std::string w = c.warnings(17);
        std::printf("    %d/%d ribs: %zu + %zu slotted%s%s\n", na, nb, c.count(17, 0), c.count(17, 1), w.empty() ? "" : ", warnings: ", w.c_str());
        CHECK(w.find("could not be slit") == std::string::npos);
        CHECK(c.count(17, 0) == c.count(15) && c.count(17, 1) == c.count(16));
    }
}

// 58L: Boundary Surfaces on the 8-1 egg crate's sections with 24 and 10 guides left one section open (no rib there).
TEST(fixes_77h_boundary_sections_closed)
{
    for (const auto& [na, nb] : std::vector<std::pair<int, int>>{{24, 10}, {14, 6}, {20, 8}}) {
        Course c("course_8_01_egg_crate_guides");
        CHECK(c.read);
        c.g.setValue(11, "Value", {Value::number(na)});
        c.g.setValue(12, "Value", {Value::number(nb)});
        c.run();
        std::printf("    %d/%d guides: sections %zu -> faces %zu, %zu -> %zu %s%s\n", na, nb, c.count(15), c.count(16), c.count(19), c.count(20),
                    c.warnings(16).c_str(), c.warnings(20).c_str());
        CHECK(c.warnings(16).empty() && c.warnings(20).empty());
        CHECK(c.count(16) == c.count(15) && c.count(20) == c.count(19));
        int open = 0;  // sections that come out of the cut open (mended by Boundary Surfaces)
        for (NodeId cut : {NodeId(15), NodeId(19)})
            if (const NodeState* s = c.g.state(cut))
                for (const Value& v : s->outputs[0])
                    if (const auto* g = v.asGeometry(); g && *g)
                        if (const ON_Curve* k = ON_Curve::Cast(g->get()); k && !k->IsClosed()) ++open;
        std::printf("    open sections from the cut: %d\n", open);
    }
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 46A (docs/commands/batch46_plan.md, docs/commands/procedural_architecture.md "单位"): one unit rule for the
// architecture, site, terrain, recipe and environment nodes. Each family gives the same physical result in a millimetre
// and in a metre model; Metre=1 types metres; graphs saved before 46A compute as they did; errors say the unit; Units
// takes "Units Meters", "Units=Meters", "Units m" and "Units ModelUnits=Meters".
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/ToolsFiles.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/Json.h"
#include "core/nodes/Lengths.h"
#include "core/nodes/NodeFile.h"
#include "testing.h"

using namespace dn::nodes;

namespace {

struct Run {
    dn::Document model;
    Graph g;
    EvalContext ctx;
    bool ok = false;
    std::string why;
    // The request's lengths in metres where a node lists them in props "metres", converted as the editor does.
    Run(const std::string& request, ON::LengthUnitSystem units)
    {
        model.setUnits(units);
        ctx.model = &model;
        const auto req = dn::json::parse(request, &why);
        if (!req) return;
        const BuildResult b = buildGraph(g, *req);
        if (!b.ok) {
            why = b.error;
            return;
        }
        convertMetreValues(g, ON::UnitScale(ON::LengthUnitSystem::Meters, units));
        compute();
    }
    // A graph file's text.
    Run(const std::string& file, ON::LengthUnitSystem units, bool)
    {
        model.setUnits(units);
        ctx.model = &model;
        if (!readGraph(file, g, &why)) return;
        compute();
    }
    void compute()
    {
        Evaluator ev(g);
        ev.runAll(ctx);
        ok = true;
    }
    const Data& out(const char* name, const char* port) const
    {
        static const Data none;
        const NodeId n = findNamedNode(g, name);
        const NodeState* s = g.state(n);
        const NodeKind* k = g.kindOf(n);
        const int o = k ? k->outputIndex(port) : -1;
        return s && o >= 0 && size_t(o) < s->outputs.size() ? s->outputs[size_t(o)] : none;
    }
    std::string error(const char* name) const
    {
        const NodeState* s = g.state(findNamedNode(g, name));
        return s ? s->error : "no state";
    }
    ON_BoundingBox box(const char* name, const char* port) const
    {
        ON_BoundingBox b;
        for (const Value& v : out(name, port))
            if (v.asGeometry() && *v.asGeometry()) b.Union((*v.asGeometry())->BoundingBox());
        return b;
    }
    double number(const char* name, const char* port, size_t i = 0) const
    {
        const Data& d = out(name, port);
        if (i >= d.size()) return NAN;
        if (const double* x = d[i].asNumber()) return *x;
        if (const long long* k = d[i].asInteger()) return double(*k);
        return NAN;
    }
};

bool near(double a, double b, double rel = 1e-6) { return std::fabs(a - b) <= rel * std::max(1.0, std::max(std::fabs(a), std::fabs(b))); }

// The millimetre box is the metre box times 1000.
bool sameSize(const ON_BoundingBox& mm, const ON_BoundingBox& m, double rel = 1e-6)
{
    if (!mm.IsValid() || !m.IsValid()) return false;
    for (int i = 0; i < 3; ++i)
        if (!near(mm.m_min[i], m.m_min[i] * 1000, rel) || !near(mm.m_max[i], m.m_max[i] * 1000, rel)) {
            std::printf("    mm (%g %g %g)-(%g %g %g) vs m*1000 (%g %g %g)-(%g %g %g)\n", mm.m_min.x, mm.m_min.y, mm.m_min.z, mm.m_max.x, mm.m_max.y,
                        mm.m_max.z, m.m_min.x * 1000, m.m_min.y * 1000, m.m_min.z * 1000, m.m_max.x * 1000, m.m_max.y * 1000, m.m_max.z * 1000);
            return false;
        }
    return true;
}

constexpr auto MM = ON::LengthUnitSystem::Millimeters;
constexpr auto M = ON::LengthUnitSystem::Meters;

void both(const char* what, const std::string& req, const std::vector<std::pair<const char*, const char*>>& outputs,
          const std::vector<std::pair<const char*, const char*>>& counts = {})
{
    Run mm(req, MM), m(req, M);
    CHECK(mm.ok && m.ok);
    for (const auto& [node, port] : outputs) {
        if (!mm.error(node).empty() || !m.error(node).empty())
            std::printf("    %s: %s: mm \"%s\", m \"%s\"\n", what, node, mm.error(node).c_str(), m.error(node).c_str());
        CHECK(mm.error(node).empty() && m.error(node).empty());
        const bool same = sameSize(mm.box(node, port), m.box(node, port), 1e-4);
        if (!same)
            std::printf("    %s: %s.%s differs (items mm %zu, m %zu; boxes valid %d %d)\n", what, node, port, mm.out(node, port).size(), m.out(node, port).size(),
                        int(mm.box(node, port).IsValid()), int(m.box(node, port).IsValid()));
        CHECK(same);
        CHECK(mm.out(node, port).size() == m.out(node, port).size());
    }
    for (const auto& [node, port] : counts) {
        const double a = mm.number(node, port), b = m.number(node, port);
        if (!near(a, b)) std::printf("    %s: %s.%s mm %g, m %g\n", what, node, port, a, b);
        CHECK(near(a, b));
    }
}

}  // namespace

// ---- 1. every family the same physical size in a millimetre and a metre model (lengths given in metres, converted)

TEST(lengths_46a_building_tower_mm_and_m)
{
    both("tower", R"({"nodes": [
        {"name": "plan", "kind": "curve.rect", "set": {"X Size": 27, "Y Size": 24}, "props": {"metres": "X Size,Y Size"}},
        {"name": "mass", "kind": "sf.box_rect", "set": {"Height": 56}, "props": {"metres": "Height"}},
        {"name": "tower", "kind": "arch.building", "set": {"Function": "residential", "Storeys": 18, "Setback Above": -3, "Setback Depth": 2.4}, "props": {"metres": "Setback Depth"}}],
      "links": ["plan.Rectangle -> mass.Rectangle", "mass.Box -> tower.Masses"]})",
         {{"tower", "Walls"}, {"tower", "Slabs"}, {"tower", "Glass"}, {"tower", "Roof"}}, {{"tower", "Storeys"}});
    // The default storey is 3 m: 3000 in the millimetre model.
    Run mm(R"({"nodes": [
        {"name": "plan", "kind": "curve.rect", "set": {"X Size": 27000, "Y Size": 24000}},
        {"name": "mass", "kind": "sf.box_rect", "set": {"Height": 30000}},
        {"name": "b", "kind": "arch.building", "set": {"Function": "residential"}}],
      "links": ["plan.Rectangle -> mass.Rectangle", "mass.Box -> b.Masses"]})",
           MM);
    CHECK(mm.error("b").empty());
    const double typical = mm.number("b", "Typical Height");
    std::printf("    typical storey in a mm model: %g\n", typical);
    CHECK(typical > 2500 && typical < 4000);
    CHECK(mm.number("b", "Storeys") >= 8);
}

TEST(lengths_46a_street_block_mm_and_m)
{
    both("block", R"({"nodes": [
        {"name": "ring", "kind": "curve.rect", "set": {"Plane": "100,80,0", "X Size": 200, "Y Size": 160}, "props": {"metres": "Plane,X Size,Y Size"}},
        {"name": "blocks", "kind": "urban.blocks", "set": {"Widths": "24"}, "props": {"metres": "Widths"}},
        {"name": "roads", "kind": "urban.roads", "set": {"Widths": "24"}, "props": {"metres": "Widths"}},
        {"name": "lots", "kind": "urban.lots", "set": {"Method": "perimeter"}},
        {"name": "fp", "kind": "urban.footprints", "set": {"FAR": 2.5}}],
      "links": ["ring.Rectangle -> blocks.Roads", "ring.Rectangle -> roads.Roads", "blocks.Blocks -> lots.Blocks", "lots.Lots -> fp.Lots"]})",
         {{"blocks", "Blocks"}, {"roads", "Carriageway"}, {"roads", "Kerbs"}, {"lots", "Lots"}, {"fp", "Masses"}, {"fp", "Footprints"}},
         {{"lots", "Count"}, {"fp", "Count"}});
    Run mm(R"({"nodes": [
        {"name": "ring", "kind": "curve.rect", "set": {"Plane": "100000,80000,0", "X Size": 200000, "Y Size": 160000}},
        {"name": "blocks", "kind": "urban.blocks", "set": {"Widths": "24000"}},
        {"name": "lots", "kind": "urban.lots"},
        {"name": "fp", "kind": "urban.footprints"}],
      "links": ["ring.Rectangle -> blocks.Roads", "blocks.Blocks -> lots.Blocks", "lots.Lots -> fp.Lots"]})",
           MM);
    Run m(R"({"nodes": [
        {"name": "ring", "kind": "curve.rect", "set": {"Plane": "100,80,0", "X Size": 200, "Y Size": 160}},
        {"name": "blocks", "kind": "urban.blocks", "set": {"Widths": "24"}},
        {"name": "lots", "kind": "urban.lots"},
        {"name": "fp", "kind": "urban.footprints"}],
      "links": ["ring.Rectangle -> blocks.Roads", "blocks.Blocks -> lots.Blocks", "lots.Lots -> fp.Lots"]})",
          M);
    // Areas in model units squared; lengths on the lots and masses in model units.
    CHECK(near(mm.number("fp", "GFA"), m.number("fp", "GFA") * 1e6, 1e-6));
    CHECK(near(mm.number("lots", "Mean Area"), m.number("lots", "Mean Area") * 1e6, 1e-6));
    if (!mm.out("fp", "Masses").empty() && !m.out("fp", "Masses").empty()) {
        const auto a = attr::attributesOf(mm.out("fp", "Masses")[0]), b = attr::attributesOf(m.out("fp", "Masses")[0]);
        CHECK(a && b && a->find("height") && b->find("height"));
        if (a && b && a->find("height") && b->find("height")) CHECK(near(a->find("height")->numberAt(0), b->find("height")->numberAt(0) * 1000));
    }
}

TEST(lengths_46a_terrain_mm_and_m)
{
    // Defaults only: a 100 m square, 1 m cells, 2 m hills 40 m apart, 1 m contours.
    both("terrain", R"({"nodes": [
        {"name": "ground", "kind": "terrain.plane", "set": {"Width": 60, "Length": 40}, "props": {"metres": "Width,Length"}},
        {"name": "noise", "kind": "terrain.noise"},
        {"name": "lines", "kind": "terrain.contours"},
        {"name": "mask", "kind": "terrain.mask"},
        {"name": "steps", "kind": "terrain.terrace"}],
      "links": ["ground.Terrain -> noise.Terrain", "noise.Terrain -> lines.Terrain", "noise.Terrain -> mask.Terrain", "noise.Terrain -> steps.Terrain"]})",
         {{"ground", "Terrain"}, {"noise", "Terrain"}, {"lines", "Minor"}, {"lines", "Major"}, {"steps", "Terrain"}});
    both("preset", R"({"nodes": [{"name": "hills", "kind": "terrain.preset", "set": {"Size": 80}, "props": {"metres": "Size"}}]})",
         {{"hills", "Terrain"}, {"hills", "Contours"}});
}

TEST(lengths_46a_recipes_and_roofs_mm_and_m)
{
    both("canopy", R"({"nodes": [{"name": "c", "kind": "recipe.canopy"}]})", {{"c", "Membrane"}, {"c", "Masts"}, {"c", "Stays"}});
    both("kinetic", R"({"nodes": [{"name": "k", "kind": "recipe.kinetic", "set": {"Panels": 6}}]})", {{"k", "Panels"}});
    both("facade tiles", R"({"nodes": [{"name": "t", "kind": "tile.wfc", "set": {"Rules": "facade", "Columns": 6, "Rows": 4}}]})", {{"t", "Geometry"}});
    both("roof", R"({"nodes": [
        {"name": "plan", "kind": "curve.rect", "set": {"X Size": 20, "Y Size": 12}, "props": {"metres": "X Size,Y Size"}},
        {"name": "r", "kind": "arch.roof", "set": {"Type": "hip"}}],
      "links": ["plan.Rectangle -> r.Outline"]})",
         {{"r", "Roof"}});
}

TEST(lengths_46a_environment_mm_and_m)
{
    // Code sunlight: windows every 3 m on 3 m floors, 0.9 m sills by default; the same hours in both models.
    const char* req = R"({"nodes": [
        {"name": "south", "kind": "sf.box_2pt", "set": {"A": "-20,-6,0", "B": "20,6,24"}, "props": {"metres": "A,B"}},
        {"name": "north", "kind": "sf.box_2pt", "set": {"A": "-20,22,0", "B": "20,34,45"}, "props": {"metres": "A,B"}},
        {"name": "sun", "kind": "env.sunlight_code", "set": {"Day": "dahan"}}],
      "links": ["south.Box -> sun.Buildings", "north.Box -> sun.Buildings"]})";
    Run mm(req, MM), m(req, M);
    CHECK(mm.error("sun").empty() && m.error("sun").empty());
    CHECK(mm.out("sun", "Hours").size() == m.out("sun", "Hours").size() && !m.out("sun", "Hours").empty());
    double diff = 0;
    for (size_t i = 0; i < m.out("sun", "Hours").size() && i < mm.out("sun", "Hours").size(); ++i) diff = std::max(diff, std::fabs(mm.number("sun", "Hours", i) - m.number("sun", "Hours", i)));
    std::printf("    sunlight: %zu windows, largest difference %g h\n", m.out("sun", "Hours").size(), diff);
    CHECK(diff < 1e-6);
    CHECK(sameSize(mm.box("sun", "Windows"), m.box("sun", "Windows"), 1e-4));
}

// ---- 2. Metre=1: the numbers typed into the node are metres, in any model

TEST(lengths_46a_metre_input_types_metres)
{
    auto req = [](const char* building) {
        return std::string(R"({"nodes": [
        {"name": "plan", "kind": "curve.rect", "set": {"X Size": 27000, "Y Size": 24000}},
        {"name": "mass", "kind": "sf.box_rect", "set": {"Height": 40000}},
        {"name": "b", "kind": "arch.building", "set": )") +
               building + R"(}], "links": ["plan.Rectangle -> mass.Rectangle", "mass.Box -> b.Masses"]})";
    };
    Run model(req(R"({"Typical Height": 3300, "Setback Above": -2, "Setback Depth": 2500})"), MM);
    Run metres(req(R"({"Typical Height": 3.3, "Setback Above": -2, "Setback Depth": 2.5, "Metre": 1})"), MM);
    CHECK(model.error("b").empty() && metres.error("b").empty());
    CHECK(near(model.number("b", "Typical Height"), 3300) && near(metres.number("b", "Typical Height"), 3300));
    CHECK(sameSize(model.box("b", "Walls"), metres.box("b", "Walls"), 1e-9) == false);  // not a 1000x pair: the same
    const ON_BoundingBox a = model.box("b", "Walls"), b = metres.box("b", "Walls");
    CHECK(a.IsValid() && b.IsValid() && a.m_min.DistanceTo(b.m_min) < 1e-6 && a.m_max.DistanceTo(b.m_max) < 1e-6);
    // A terrain cell typed in metres.
    Run cellM(R"({"nodes": [{"name": "t", "kind": "terrain.plane", "set": {"Width": 20, "Length": 10, "Cell": 2, "Metre": 1}}]})", MM);
    const ON_BoundingBox tb = cellM.box("t", "Terrain");
    CHECK(cellM.error("t").empty() && near(tb.m_max.x - tb.m_min.x, 20000));
}

// ---- 3. graphs saved before 46A compute what they did

TEST(lengths_46a_old_graphs_unchanged)
{
    // As written before 46A: no "lengths" mark. Metre numbers drawn in a millimetre model, as 45B / 45C's examples were.
    const std::string before = R"({"format": "dnurbs-nodes", "version": 3, "nodes": [
        {"id": 1, "kind": "terrain.plane", "values": {"Width": [{"n": 100}], "Length": [{"n": 50}]}, "props": {"name": "t"}},
        {"id": 2, "kind": "curve.rect", "values": {"X Size": [{"n": 200}], "Y Size": [{"n": 160}]}, "props": {"name": "ring"}},
        {"id": 3, "kind": "urban.blocks", "values": {"Widths": [{"n": 24}]}, "props": {"name": "blocks"}},
        {"id": 4, "kind": "urban.lots", "props": {"name": "lots"}},
        {"id": 5, "kind": "env.sun_hours_faces", "props": {"name": "hours"}},
        {"id": 6, "kind": "recipe.canopy", "props": {"name": "canopy"}}],
      "links": [{"from": 2, "out": "Rectangle", "to": 3, "in": "Roads"}, {"from": 3, "out": "Blocks", "to": 4, "in": "Blocks"}]})";
    Run r(before, MM, true);
    CHECK(r.ok);
    if (!r.ok) std::printf("    read: %s\n", r.why.c_str());
    for (const char* n : {"t", "blocks", "lots", "hours", "canopy"}) std::printf("    old %s: %s\n", n, r.error(n).c_str());
    // The terrain: 100 x 50 with cells of 1 (model units), as before.
    const ON_BoundingBox tb = r.box("t", "Terrain");
    CHECK(r.error("t").empty() && near(tb.m_max.x - tb.m_min.x, 100) && near(tb.m_max.y - tb.m_min.y, 50));
    // The blocks: metre numbers in a millimetre model, still read as metres (24 wide roads round a 200 x 160 ring).
    CHECK(r.error("blocks").empty() && r.error("lots").empty());
    CHECK(r.number("lots", "Count") > 4);
    // Each old node is marked, its unset inputs given their old defaults; saved again it stays so.
    for (const Node& n : r.g.nodes())
        if (n.kind != "curve.rect") CHECK(n.prop(kLegacyUnitsProp) == kLegacyUnitsValue);
    const Node* hours = r.g.node(findNamedNode(r.g, "hours"));
    CHECK(hours && hours->values.count("Offset") && hours->values.at("Offset").front().asNumber() && *hours->values.at("Offset").front().asNumber() == 0.01);
    const std::string again = writeGraph(r.g);
    CHECK(again.find("\"lengths\"") != std::string::npos && again.find(kLegacyUnitsValue) != std::string::npos);
    Run r2(again, MM, true);
    CHECK(near(r2.number("lots", "Count"), r.number("lots", "Count")));
    const ON_BoundingBox cb = r.box("canopy", "Membrane"), cb2 = r2.box("canopy", "Membrane");
    CHECK(cb.IsValid() && cb.m_min.DistanceTo(cb2.m_min) < 1e-9 && cb.m_max.DistanceTo(cb2.m_max) < 1e-9);
    CHECK(cb.m_max.x - cb.m_min.x < 100);  // the old canopy: Span 14 in model units
    // The same graph made new (with the mark): a 100 m terrain is 100000 mm.
    Run n(R"({"nodes": [{"name": "t", "kind": "terrain.plane", "set": {"Width": 100000, "Length": 50000}}]})", MM);
    CHECK(n.g.node(findNamedNode(n.g, "t"))->prop(kLegacyUnitsProp).empty());
}

// ---- 4. errors say the unit

TEST(lengths_46a_errors_say_the_unit)
{
    Run road(R"({"nodes": [
        {"name": "ring", "kind": "curve.rect", "set": {"X Size": 200000, "Y Size": 160000}},
        {"name": "blocks", "kind": "urban.blocks", "set": {"Widths": "12"}}],
      "links": ["ring.Rectangle -> blocks.Roads"]})",
             MM);
    const std::string e = road.error("blocks");
    std::printf("    %s\n", e.c_str());
    CHECK(e.find("millimetres") != std::string::npos && e.find("12 m = 12000") != std::string::npos && e.find("Metre=1") != std::string::npos);
    Run storey(R"({"nodes": [
        {"name": "plan", "kind": "curve.rect", "set": {"X Size": 27000, "Y Size": 24000}},
        {"name": "mass", "kind": "sf.box_rect", "set": {"Height": 40000}},
        {"name": "b", "kind": "arch.building", "set": {"Typical Height": 3}}],
      "links": ["plan.Rectangle -> mass.Rectangle", "mass.Box -> b.Masses"]})",
               MM);
    const std::string s = storey.error("b");
    std::printf("    %s\n", s.c_str());
    CHECK(s.find("Typical Height 3") != std::string::npos && s.find("3 m = 3000") != std::string::npos);
    // Too large in a metre model: a storey 3000 m high.
    Run big(R"({"nodes": [
        {"name": "plan", "kind": "curve.rect", "set": {"X Size": 27, "Y Size": 24}},
        {"name": "mass", "kind": "sf.box_rect", "set": {"Height": 40}},
        {"name": "b", "kind": "arch.building", "set": {"Typical Height": 3000}}],
      "links": ["plan.Rectangle -> mass.Rectangle", "mass.Box -> b.Masses"]})",
            M);
    const std::string bigWhy = big.error("b");
    std::printf("    %s\n", bigWhy.c_str());
    CHECK(bigWhy.find("metres") != std::string::npos && bigWhy.find("3000 mm = 3") != std::string::npos);
}

// ---- 5. Units: the forms an AI writes

namespace {
struct Player {
    dn::Document& doc;
    dn::CommandRunner& run;
    dn::CommandFilePlayer player{run};
    std::string said;
    Player(dn::Document& d, dn::CommandRunner& r) : doc(d), run(r)
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        player.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    void line(const std::string& text)
    {
        said.clear();
        player.play(dn::commandFileLines(text), "test");
    }
};
}  // namespace

TEST(lengths_46a_units_command_forms)
{
    for (const char* form : {"Units Meters", "Units=Meters", "Units m", "Units ModelUnits=Meters", "Units Units=m", "units=meters"}) {
        dn::Document doc;
        dn::CommandRunner run{doc};
        Player p{doc, run};
        p.line(form);
        const bool ok = !run.active() && doc.units() == ON::LengthUnitSystem::Meters;
        if (!ok) std::printf("    %s: %s\n", form, p.said.c_str());
        CHECK(ok);
    }
    dn::Document doc;
    dn::CommandRunner run{doc};
    Player p{doc, run};
    p.line("Units Metres");  // British spelling
    CHECK(doc.units() == ON::LengthUnitSystem::Meters);
    p.line("Units Parsecs");  // a wrong form: the answer shows the right ones
    std::printf("    %s", p.said.c_str());
    CHECK(p.said.find("Units=Meters") != std::string::npos && p.said.find("Scale=No") != std::string::npos);
}

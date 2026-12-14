// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 45G (docs/commands/batch45_plan.md, docs/commands/batch45_score.md): the fixes found while scoring batch 45
// through MCP and making the showcase projects. Street-block masses face outward (the sunlight analysis read 0 h on
// every window of inside-out masses); Building Rules reads a Boolean-cut courtyard ring; the tensile canopy's steel and
// the built-in facade / paving tiles keep their proportions in a millimetre model; the exploded axon and programme
// stack go by the storeys Building Rules names ("Building 1 / 7F / wall"), and a kind's sheet gets its own title.
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "core/Diagram.h"
#include "core/Document.h"
#include "core/SolidOrientation.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/Json.h"
#include "testing.h"

using namespace dn::nodes;

namespace {

struct Run {
    dn::Document model;
    Graph g;
    EvalContext ctx;
    bool ok = false;
    std::string why;
    std::string request;
    // Card 46A: lengths are the model's units; these graphs are drawn in metres, so a metre model unless said.
    explicit Run(const std::string& request, ON::LengthUnitSystem units = ON::LengthUnitSystem::Meters)
    {
        this->request = request;
        model.setUnits(units);
        ctx.model = &model;
        const auto req = dn::json::parse(request, &why);
        if (!req) return;
        const BuildResult b = buildGraph(g, *req);
        if (!b.ok) {
            why = b.error;
            return;
        }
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
};

}  // namespace

TEST(score_45g_1_street_block_masses_face_outward)
{
    Run r(R"({"nodes": [
        {"name": "ring", "kind": "curve.rect", "set": {"Plane": "100,80,0", "X Size": 200, "Y Size": 160}},
        {"name": "blocks", "kind": "urban.blocks", "set": {"Widths": "24"}},
        {"name": "lots", "kind": "urban.lots", "set": {"Method": "perimeter"}},
        {"name": "fp", "kind": "urban.footprints", "set": {"FAR": 2.5}}],
      "links": ["ring.Rectangle -> blocks.Roads", "blocks.Blocks -> lots.Blocks", "lots.Lots -> fp.Lots"]})");
    CHECK(r.ok);
    CHECK(r.error("fp").empty());
    const Data& masses = r.out("fp", "Masses");
    CHECK(masses.size() >= 10);
    int outward = 0;
    for (const Value& v : masses) {
        const ON_Brep* b = v.asGeometry() ? ON_Brep::Cast(v.asGeometry()->get()) : nullptr;
        CHECK(b && b->IsSolid());
        if (b && dn::signedSolidVolume(*b) > 0) ++outward;
    }
    std::printf("    %d of %zu masses face outward\n", outward, masses.size());
    CHECK(outward == int(masses.size()));
}

TEST(score_45g_2_building_from_a_boolean_ring)
{
    // A courtyard cut from a block by a taller box: the result's faces keep the cutter's surfaces (their loose box goes
    // below the foot); the building is read from its tight box.
    Run r(R"({"nodes": [
        {"name": "outer", "kind": "sf.box_2pt", "set": {"A": "0,0,0", "B": "80,60,20"}},
        {"name": "inner", "kind": "sf.box_2pt", "set": {"A": "14,14,-1", "B": "66,46,22"}},
        {"name": "ring", "kind": "x.solid_difference"},
        {"name": "b", "kind": "arch.building", "set": {"Function": "mixed", "Storeys": 6, "Metre": 1}}],
      "links": ["outer.Box -> ring.A", "inner.Box -> ring.B", "ring.Result -> b.Masses"]})");
    CHECK(r.ok);
    for (const Value& v : r.out("ring", "Result")) {
        const ON_Brep* rb = v.asGeometry() ? ON_Brep::Cast(v.asGeometry()->get()) : nullptr;
        CHECK(rb && rb->IsSolid());
        if (rb) CHECK(rb->BoundingBox().m_min.z < -0.5);  // the case: the surfaces' box reaches the cutter's foot
    }
    const std::string e = r.error("b");
    if (!e.empty()) std::printf("    %s\n", e.c_str());
    if (const NodeState* s = r.g.state(findNamedNode(r.g, "b")))
        for (const auto& w : s->warnings) std::printf("    warning: %s\n", w.c_str());
    CHECK(e.empty());
    CHECK(!r.out("b", "Buildings").empty() && *r.out("b", "Buildings")[0].asInteger() == 1);
    const ON_BoundingBox walls = r.box("b", "Walls");
    CHECK(walls.IsValid() && std::fabs(walls.m_min.z) < 0.5 && std::fabs(walls.m_max.x - 80) < 0.5);
}

TEST(score_45g_3_canopy_and_tiles_keep_proportions_in_millimetres)
{
    // The same canopy in metres and in millimetres: the millimetre one is the metre one a thousand times larger.
    Run r(R"({"nodes": [
        {"name": "m", "kind": "recipe.canopy", "set": {"Span": 14, "High": 6, "Low": 2.6}},
        {"name": "mm", "kind": "recipe.canopy", "set": {"Span": 14000, "High": 6000, "Low": 2600}},
        {"name": "f", "kind": "tile.wfc", "set": {"Rules": "facade", "Columns": 6, "Rows": 4, "Seed": 3}},
        {"name": "fmm", "kind": "tile.wfc", "set": {"Rules": "facade", "Columns": 6, "Rows": 4, "Seed": 3, "Width": 3000, "Height": 3200}},
        {"name": "p", "kind": "tile.wfc", "set": {"Rules": "paving", "Columns": 8, "Rows": 6, "Seed": 2}},
        {"name": "pmm", "kind": "tile.wfc", "set": {"Rules": "paving", "Columns": 8, "Rows": 6, "Seed": 2, "Width": 1200}}]})");
    CHECK(r.ok);
    // Card 46A: the metre-sized ones in a metre model, the millimetre-sized ones in a millimetre model.
    Run rmm(r.request, ON::LengthUnitSystem::Millimeters);
    auto ratio = [&](const char* a, const char* b, const char* port) {
        const ON_BoundingBox x = r.box(a, port), y = rmm.box(b, port);
        const ON_3dVector dx = x.Diagonal(), dy = y.Diagonal();
        std::printf("    %s %s: %.4g x %.4g x %.4g -> %.4g x %.4g x %.4g\n", a, port, dx.x, dx.y, dx.z, dy.x, dy.y, dy.z);
        for (int k = 0; k < 3; ++k)
            if (dx[k] > 1e-6) CHECK(std::fabs(dy[k] / dx[k] - 1000) < 1);
    };
    ratio("m", "mm", "Masts");
    ratio("m", "mm", "Membrane");
    ratio("f", "fmm", "Geometry");
    ratio("p", "pmm", "Geometry");
    // the facade's ground storey: 1 m taller at 3.2 m storeys, 1000 mm taller at 3200
    CHECK(std::fabs(rmm.box("fmm", "Cells").m_max.z - 1000 * r.box("f", "Cells").m_max.z) < 1);
}

TEST(score_45g_4_exploded_by_named_storeys_and_titles)
{
    CHECK(dn::diagramFloorFromName("Building 3 / 7F / wall") == "7F");
    CHECK(dn::diagramFloorFromName("Building 1 / RF / roof") == "RF");
    CHECK(dn::diagramFloorFromName("Building 1 / B2 / slab") == "B2");
    CHECK(dn::diagramFloorFromName("Building 12 / 12F / glass") == "12F");
    CHECK(dn::diagramFloorFromName("Bay F / 2 / x").empty());
    CHECK(dn::diagramFloorFromName("Tower").empty());
    CHECK(dn::diagramFloorFromName("0F").empty());

    // A building drawn in metres in a millimetre model, its shop floor 5 m and the homes 3 m: storeys by name.
    dn::Document doc;
    std::vector<dn::ObjectId> ids;
    auto add = [&](double z0, double z1, const std::string& name, double inset) {
        ON_3dPoint c[8] = {ON_3dPoint(inset, inset, z0), ON_3dPoint(20 - inset, inset, z0), ON_3dPoint(20 - inset, 12 - inset, z0),
                           ON_3dPoint(inset, 12 - inset, z0), ON_3dPoint(inset, inset, z1), ON_3dPoint(20 - inset, inset, z1),
                           ON_3dPoint(20 - inset, 12 - inset, z1), ON_3dPoint(inset, 12 - inset, z1)};
        std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
        const dn::ObjectId id = doc.add(*b);
        doc.setObjectName(id, name);
        ids.push_back(id);
    };
    add(0, 0.3, "Building 1 / 1F / slab", 0);
    add(0.3, 5, "Building 1 / 1F / wall", 0);
    for (int s = 0; s < 4; ++s) {
        const double z = 5 + 3 * s;
        add(z, z + 0.3, "Building 1 / " + std::to_string(s + 2) + "F / slab", 0);
        add(z + 0.3, z + 3, "Building 1 / " + std::to_string(s + 2) + "F / wall", s >= 2 ? 2 : 0);  // a setback above
    }
    add(17, 17.3, "Building 1 / RF / roof", 0);
    dn::DiagramRequest rq;
    rq.steps = {dn::diagramStepFromDocument(doc, ids, "", "")};
    rq.metersPerUnit = 0.001;  // a millimetre model: the 3.6 m storey guess would make it one floor
    rq.kind = dn::DiagramKind::Exploded;
    const dn::DiagramSheet sh = dn::buildDiagram(rq);
    CHECK(sh.partNames == std::vector<std::string>({"1F", "2F", "3F", "4F", "5F", "RF"}));
    CHECK(!sh.tiles.empty() && sh.tiles[0].title == "EXPLODED AXON  爆炸轴测");
    rq.steps[0].title = "LAYERS  逐层";
    CHECK(dn::buildDiagram(rq).tiles[0].title == "LAYERS  逐层");
    rq.steps[0].title = "DIAGRAM  图解";
    rq.kind = dn::DiagramKind::ProgramStack;
    CHECK(dn::buildDiagram(rq).tiles[0].title == "PROGRAMME  功能叠层");
    rq.kind = dn::DiagramKind::Steps;
    CHECK(dn::buildDiagram(rq).tiles[0].title == "DIAGRAM  图解");
    // programme areas: the 5 m shop floor is one storey, not two
    for (auto& o : rq.steps[0].objects) o.role = o.floor == "1F" ? "program:com" : "program:res";
    const auto areas = dn::diagramProgramAreas(rq.steps[0], dn::diagramStyle(), 1.0, 3.0);
    for (const auto& a : areas) std::printf("    %s: %.0f m2, %d floors\n", a.key.c_str(), a.area, a.floors);
    for (const auto& a : areas)
        if (a.key == "com") CHECK(a.floors == 1 && std::fabs(a.area - 2 * 240) < 1);  // its slab and its walls' block, one storey each
}

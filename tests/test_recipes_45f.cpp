// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 45F (docs/commands/procedural_architecture.md, "45F 一键配方"): one-click recipes. Tiling by rules solves the
// facade and paving sets with every pair of neighbours fitting, the same seed giving the same tiling, and reports a
// contradiction (with the same cell every time) where none exists; each recipe node computes a valid result in a graph
// (terrain presets, tensile canopy, inflatable pavilion, kinetic facade presets, curve and mesh to SDF blended);
// ScatterBrush's scattering keeps to the painted part; ExplodedAssembly splits an object of several pieces into parts.
#include <array>
#include <cmath>
#include <cstdio>
#include <set>

#include "core/Diagram.h"
#include "core/Document.h"
#include "core/ExplodedAssembly.h"
#include "core/ScatterBrush.h"
#include "core/Wfc.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/Json.h"
#include "testing.h"

using namespace dn::nodes;
namespace at = dn::nodes::attr;
namespace wfc = dn::wfc;

namespace {

struct Run {
    dn::Document model;
    Graph g;
    EvalContext ctx;
    bool ok = false;
    std::string why;
    explicit Run(const std::string& request)
    {
        model.setUnits(ON::LengthUnitSystem::Meters);  // card 46A: drawn in metres; lengths are the model's units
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
    const ON_Mesh* mesh(const char* name, const char* port) const
    {
        const Data& d = out(name, port);
        if (d.empty() || !d[0].asGeometry()) return nullptr;
        return ON_Mesh::Cast(d[0].asGeometry()->get());
    }
};

// Every pair of neighbours in a solved grid fits.
bool allFit(const wfc::Rules& r, const wfc::Result& res, int cols, int rows)
{
    for (int j = 0; j < rows; ++j)
        for (int i = 0; i < cols; ++i) {
            const int a = res.cells[size_t(j * cols + i)];
            if (a < 0) return false;
            if (i + 1 < cols) {
                const int b = res.cells[size_t(j * cols + i + 1)];
                if (!wfc::labelsFit(res.variants[size_t(a)].sides[wfc::East], res.variants[size_t(b)].sides[wfc::West], r.reverseMatch)) return false;
            }
            if (j + 1 < rows) {
                const int b = res.cells[size_t((j + 1) * cols + i)];
                if (!wfc::labelsFit(res.variants[size_t(a)].sides[wfc::North], res.variants[size_t(b)].sides[wfc::South], r.reverseMatch)) return false;
            }
        }
    return true;
}

std::string tileAt(const wfc::Rules& r, const wfc::Result& res, int cols, int i, int j)
{
    const int v = res.cells[size_t(j * cols + i)];
    return v < 0 ? std::string() : r.tiles[size_t(res.variants[size_t(v)].tile)].name;
}

}  // namespace

TEST(r45f_1_wfc_facade_solves_and_repeats)
{
    const wfc::Rules r = wfc::facadeRules();
    int solved = 0;
    for (unsigned seed = 1; seed <= 30; ++seed) {
        wfc::Settings s;
        s.columns = 10, s.rows = 6, s.seed = seed;
        const wfc::Result a = wfc::solve(r, s), b = wfc::solve(r, s);
        CHECK(a.solved);
        CHECK(a.cells == b.cells);  // the same seed, the same tiling
        if (!a.solved) {
            std::printf("    seed %u: %s\n", seed, a.report.c_str());
            continue;
        }
        ++solved;
        CHECK(allFit(r, a, 10, 6));
        for (int i = 0; i < 10; ++i) {
            const std::string g = tileAt(r, a, 10, i, 0);
            CHECK(g == "shopfront" || g == "entrance" || g == "base");  // the lowest row stands on the ground
        }
        for (int j = 0; j < 6; ++j)
            for (int i = 0; i < 10; ++i) {
                const std::string t = tileAt(r, a, 10, i, j);
                if (t == "balcony_left") CHECK(i + 1 < 10 && tileAt(r, a, 10, i + 1, j) == "balcony_right");
                if (t == "ribbon_right") CHECK(i > 0 && tileAt(r, a, 10, i - 1, j) == "ribbon_left");
            }
        // bays line up: a pier column stays a pier all the way up
        for (int i = 0; i < 10; ++i) {
            const bool pier = tileAt(r, a, 10, i, 1) == "pier";
            for (int j = 2; j < 6; ++j) CHECK((tileAt(r, a, 10, i, j) == "pier") == pier);
        }
    }
    // another seed, another tiling
    wfc::Settings s1, s2;
    s1.seed = 1, s2.seed = 2;
    CHECK(wfc::solve(r, s1).cells != wfc::solve(r, s2).cells);
    std::printf("    facade: %d of 30 seeds solved\n", solved);
}

TEST(r45f_2_wfc_paving_turns_and_reverse_labels)
{
    const wfc::Rules r = wfc::pavingRules();
    const auto vars = wfc::variantsOf(r);
    // paver, lawn, tree pit once; edge, corner and inner corner four turns each
    CHECK(vars.size() == 3 + 12);
    wfc::Settings s;
    s.columns = 24, s.rows = 16, s.seed = 7;
    const wfc::Result a = wfc::solve(r, s);
    CHECK(a.solved);
    CHECK(allFit(r, a, 24, 16));
    std::set<std::string> kinds;
    for (int j = 0; j < 16; ++j)
        for (int i = 0; i < 24; ++i) kinds.insert(tileAt(r, a, 24, i, j));
    CHECK(kinds.count("paver") && kinds.count("bed_edge") && kinds.count("bed_corner"));
    // labels read backwards: a bed edge's planting side meets planting
    CHECK(wfc::labelsFit("sg", "gs", true) && !wfc::labelsFit("sg", "sg", true) && wfc::labelsFit("w|p", "p", false));
    std::printf("    paving: %zu kinds of tile, %d choices, %d undone\n", kinds.size(), a.choices, a.backtracks);
}

TEST(r45f_3_wfc_contradictions_are_reported_the_same_way)
{
    // Only pairs fit across (a left half needs a right half beside it): an odd number of columns cannot be tiled.
    wfc::Rules r;
    r.tiles = {{"left", {"pair", "v", "edge", "v"}, 1, false}, {"right", {"edge", "v", "pair", "v"}, 1, false}};
    r.border = {"edge", "", "edge", ""};
    wfc::Settings s;
    s.columns = 7, s.rows = 2, s.seed = 3;
    const wfc::Result a = wfc::solve(r, s), b = wfc::solve(r, s);
    CHECK(!a.solved);
    CHECK(a.report.find("Contradiction") != std::string::npos);
    CHECK(a.badColumn == b.badColumn && a.badRow == b.badRow && a.report == b.report);
    std::printf("    7 columns: %s\n", a.report.c_str());
    s.columns = 8;
    const wfc::Result c = wfc::solve(r, s);
    CHECK(c.solved && allFit(r, c, 8, 2));
    // A fixed tile that the border rules out: reported at that cell before any choice.
    const wfc::Rules f = wfc::facadeRules();
    wfc::Settings sf;
    sf.columns = 6, sf.rows = 4;
    sf.fixed = {{5, 2, "balcony_left"}};
    const wfc::Result d = wfc::solve(f, sf);
    CHECK(!d.solved && d.badColumn == 5 && d.badRow == 2 && d.choices == 0);
    std::printf("    fixed: %s\n", d.report.c_str());
    // A fixed tile that fits is kept.
    sf.fixed = {{2, 3, "balcony_left"}};
    const wfc::Result e = wfc::solve(f, sf);
    CHECK(e.solved && tileAt(f, e, 6, 2, 3) == "balcony_left" && tileAt(f, e, 6, 3, 3) == "balcony_right");
    // Undoing choices: a set where most first guesses fail (rows must alternate, chosen without looking ahead).
    wfc::Rules z;
    z.tiles = {{"a", {"x", "ab", "x", "ba"}, 5, false}, {"b", {"x", "ba", "x", "ab"}, 1, false}, {"c", {"x", "ab", "x", "ab"}, 0.1, false}};
    z.border = {"", "ab", "", "ab"};
    wfc::Settings sz;
    sz.columns = 5, sz.rows = 9, sz.seed = 11;
    const wfc::Result g = wfc::solve(z, sz);
    CHECK(g.solved && allFit(z, g, 5, 9));
}

TEST(r45f_4_recipe_nodes_compute)
{
    const char* request = R"({"nodes": [
        {"name": "facade", "kind": "tile.wfc", "set": {"Rules": "facade", "Columns": 10, "Rows": 6, "Seed": 4}},
        {"name": "paving", "kind": "tile.wfc", "set": {"Rules": "paving", "Columns": 18, "Rows": 12, "Seed": 2}},
        {"name": "hills", "kind": "terrain.preset", "set": {"Preset": "hills", "Size": 120, "Cell": 2}},
        {"name": "valley", "kind": "terrain.preset", "set": {"Preset": "valley", "Size": 120, "Cell": 2}},
        {"name": "island", "kind": "terrain.preset", "set": {"Preset": "island", "Size": 120, "Cell": 2}},
        {"name": "river", "kind": "terrain.preset", "set": {"Preset": "river valley", "Size": 120, "Cell": 2}},
        {"name": "canopy", "kind": "recipe.canopy"},
        {"name": "pillow", "kind": "recipe.pillow"},
        {"name": "fold", "kind": "recipe.kinetic", "set": {"Preset": "fold", "Opening": 0.5}},
        {"name": "slide", "kind": "recipe.kinetic", "set": {"Preset": "slide", "Opening": 1}},
        {"name": "spring", "kind": "recipe.kinetic", "set": {"Preset": "spring", "Opening": 0.8}},
        {"name": "ring", "kind": "crv.circle", "set": {"Radius": 6}},
        {"name": "tube", "kind": "sdf.curve", "set": {"Radius": 1, "End Radius": 1, "Cells": 48}},
        {"name": "block", "kind": "mesh.box", "set": {"X": 6, "Y": 6, "Z": 6}},
        {"name": "solid", "kind": "sdf.from_mesh", "set": {"Cells": 40}},
        {"name": "melt", "kind": "sdf.union", "set": {"Blend": 1.5}},
        {"name": "out", "kind": "sdf.mesh", "set": {"Resolution": 48, "Keep SDF": false}}
      ],
      "links": ["ring.Circle -> tube.Curves", "block.Mesh -> solid.Mesh", "tube.SDF -> melt.A", "solid.SDF -> melt.B", "melt.SDF -> out.SDF"]})";
    Run r(request);
    CHECK(r.ok);
    if (!r.ok) return std::printf("    %s\n", r.why.c_str()), void();
    for (const char* n : {"facade", "paving", "hills", "valley", "island", "river", "canopy", "pillow", "fold", "slide", "spring", "tube", "solid", "melt", "out"}) {
        const std::string e = r.error(n);
        if (!e.empty()) std::printf("    %s: %s\n", n, e.c_str());
        CHECK(e.empty());
    }
    for (const char* n : {"facade", "paving"}) {
        const ON_Mesh* m = r.mesh(n, "Geometry");
        CHECK(m && m->IsValid() && m->m_F.Count() > 200 && m->m_C.Count() == m->m_V.Count());
        CHECK(!r.out(n, "Solved").empty() && *r.out(n, "Solved")[0].asBoolean());
    }
    CHECK(r.out("facade", "Tiles").size() == 60 && r.out("paving", "Tiles").size() == 216);
    // terrain presets: valid painted terrains; the island has sea round it, the river water along it
    for (const char* n : {"hills", "valley", "island", "river"}) {
        const Data& d = r.out(n, "Terrain");
        CHECK(d.size() == 1);
        if (d.empty()) continue;
        const ON_Mesh* m = ON_Mesh::Cast(d[0].asGeometry()->get());
        CHECK(m && m->IsValid());
        const at::AttrPtr a = at::attributesOf(*d[0].asGeometry());
        const at::Column* w = a ? a->find("water") : nullptr;
        CHECK(w != nullptr);
        double wet = 0;
        for (size_t i = 0; w && i < w->size(); ++i) wet += w->numberAt(i);
        wet /= std::max<size_t>(1, w ? w->size() : 1);
        const ON_BoundingBox bb = m->BoundingBox();
        std::printf("    %s: %.1f to %.1f m, %.0f%% water, %zu contours\n", n, bb.m_min.z, bb.m_max.z, wet * 100, r.out(n, "Contours").size());
        CHECK(bb.m_max.z - bb.m_min.z > 10);
        if (std::string(n) == "island" || std::string(n) == "river") {
            const ON_Mesh* ws = r.mesh(n, "Water Surface");
            CHECK(ws && ws->IsValid() && ws->m_C.Count() == ws->m_V.Count());
        }
        CHECK(m && m->m_C.Count() == m->m_V.Count());  // coloured for the node preview
        if (std::string(n) == "island") CHECK(wet > 0.25 && wet < 0.8 && !r.out(n, "Water").empty());
        else if (std::string(n) == "river") CHECK(wet > 0.01 && wet < 0.2 && !r.out(n, "Water").empty());
        else CHECK(wet == 0);
        CHECK(r.out(n, "Contours").size() > 5);
    }
    // canopy: corners alternately high and low, the edges drawn in between the corners
    if (const ON_Mesh* m = r.mesh("canopy", "Membrane")) {
        CHECK(m->IsValid());
        const ON_BoundingBox bb = m->BoundingBox();
        CHECK(std::fabs(bb.m_max.z - 6) < 0.05 && std::fabs(bb.m_min.z - 2.6) < 0.05);
        // the square is 14 across: the middle of each edge comes in from 7
        double inward = 0;
        for (int i = 0; i < m->m_V.Count(); ++i) {
            const ON_3dPoint p(m->m_V[i]);
            if (std::fabs(p.x) < 0.5 && p.y > 0) inward = std::max(inward, p.y);
        }
        std::printf("    canopy: %d iterations, edge middle at %.2f of 7 (sag %.0f%% of the span)\n",
                    r.out("canopy", "Iterations").empty() ? -1 : int(*r.out("canopy", "Iterations")[0].asInteger()), inward, (7 - inward) / 14 * 100);
        CHECK(inward < 6.6 && inward > 4.5);
        CHECK(r.out("canopy", "Cables").size() == 1 && r.out("canopy", "Stays").size() == 4 && !r.out("canopy", "Masts").empty());
    } else {
        CHECK(false);
    }
    // pillow: domed, held to the ground except at the entrances
    if (const ON_Mesh* m = r.mesh("pillow", "Membrane")) {
        CHECK(m->IsValid());
        const double h = *r.out("pillow", "Height")[0].asNumber();
        std::printf("    pillow: %.2f high over 18 across\n", h);
        CHECK(h > 18 * 0.2 && h < 18 * 0.6);
        CHECK(m->BoundingBox().m_min.z > -0.01);
    } else {
        CHECK(false);
    }
    // kinetic: the fold pulls the screen in, sliding open stacks the shutters at the start, the wind opens the flaps
    {
        const ON_Mesh* f = r.mesh("fold", "Panels");
        CHECK(f && f->IsValid());
        if (f) {
            const ON_BoundingBox bb = f->BoundingBox();
            std::printf("    fold: %.2f long, %.2f deep\n", bb.m_max.x - bb.m_min.x, bb.m_max.y - bb.m_min.y);
            CHECK(bb.m_max.x < 12 * 0.85 && bb.m_max.y - bb.m_min.y > 0.8);
        }
        const ON_Mesh* s = r.mesh("slide", "Panels");
        CHECK(s && s->IsValid());
        if (s) std::printf("    slide: %.2f long when open (12 wide)\n", s->BoundingBox().m_max.x);
        if (s) CHECK(s->BoundingBox().m_max.x < 12 * 0.45);
        const ON_Mesh* w = r.mesh("spring", "Panels");
        CHECK(w && w->IsValid());
        if (w) {
            std::printf("    spring: flaps out %.2f\n", -w->BoundingBox().m_min.y);
            CHECK(w->BoundingBox().m_min.y < -0.05);
        }
    }
    // SDF: the tube and the box melted into one closed mesh
    if (const ON_Mesh* m = r.mesh("out", "Mesh")) {
        CHECK(m->IsValid() && m->m_F.Count() > 500);
        const ON_BoundingBox bb = m->BoundingBox();
        std::printf("    sdf: %d faces, %.1f x %.1f x %.1f\n", m->m_F.Count(), bb.m_max.x - bb.m_min.x, bb.m_max.y - bb.m_min.y, bb.m_max.z - bb.m_min.z);
        CHECK(std::fabs(bb.m_max.x - 7) < 0.4 && std::fabs(bb.m_min.x + 7) < 0.4);  // the tube's outside
        CHECK(bb.m_max.z > 5.5);                                                     // the box (6 high, from 0)
    } else {
        CHECK(false);
    }
    // a bad preset name is refused with the choices
    Run bad(R"({"nodes": [{"name": "t", "kind": "terrain.preset", "set": {"Preset": "volcano"}}]})");
    CHECK(bad.ok && bad.error("t").find("island") != std::string::npos);
}

TEST(r45f_5_scatter_brush_density)
{
    // A 60 x 40 m site in 2 m faces, painted on its east half only.
    ON_Mesh m;
    const int nx = 30, ny = 20;
    for (int j = 0; j <= ny; ++j)
        for (int i = 0; i <= nx; ++i) m.m_V.Append(ON_3fPoint(float(i * 2), float(j * 2), 0));
    std::vector<double> d;
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) {
            const int a = j * (nx + 1) + i;
            m.SetQuad(m.m_F.Count(), a, a + 1, a + nx + 2, a + nx + 1);
            d.push_back(i >= nx / 2 ? 1.0 : 0.0);
        }
    const dn::ScatterResult s = dn::scatterByDensity(m, d, 1.0, 3);
    const dn::ScatterResult t = dn::scatterByDensity(m, d, 1.0, 3);
    std::printf("    %d trees, %d people\n", s.treeCount, s.peopleCount);
    CHECK(s.treeCount > 10 && s.peopleCount > 5);
    CHECK(s.treeCount == t.treeCount && s.peopleCount == t.peopleCount);
    CHECK(s.trees.IsValid() && s.people.IsValid());
    CHECK(s.trees.BoundingBox().m_min.x > 30 - 2.5);  // canopies reach a little past their trunks
    CHECK(s.people.BoundingBox().m_min.x > 30 - 0.5);
    // millimetres: the same places a thousand times as far apart
    const dn::ScatterResult none = dn::scatterByDensity(m, std::vector<double>(d.size(), 0.0), 1.0, 3);
    CHECK(none.treeCount == 0 && none.peopleCount == 0);
}

TEST(r45f_6_exploded_assembly_parts)
{
    dn::Document doc;
    // one object of two pieces (a polysurface with two lumps) and one plain box
    ON_3dPoint a[8], b[8];
    for (int k = 0; k < 8; ++k) {
        a[k] = ON_3dPoint(k & 1 ? 4 : 0, k & 2 ? 4 : 0, k & 4 ? 1 : 0);
        b[k] = ON_3dPoint(k & 1 ? 4 : 0, k & 2 ? 4 : 0, k & 4 ? 3 : 2);
    }
    auto order = [](ON_3dPoint* p) {
        // ON_BrepBox wants the bottom anticlockwise then the top
        return std::array<ON_3dPoint, 8>{p[0], p[1], p[3], p[2], p[4], p[5], p[7], p[6]};
    };
    auto ca = order(a), cb = order(b);
    ON_Brep* lower = ON_BrepBox(ca.data());
    ON_Brep* upper = ON_BrepBox(cb.data());
    lower->Append(*upper);
    const dn::ObjectId twoPieces = doc.add(*lower);
    delete lower, delete upper;
    ON_3dPoint c[8];
    for (int k = 0; k < 8; ++k) c[k] = ON_3dPoint(k & 1 ? 3 : 1, k & 2 ? 3 : 1, k & 4 ? 6 : 4);
    auto cc = order(c);
    ON_Brep* lid = ON_BrepBox(cc.data());
    const dn::ObjectId top = doc.add(*lid);
    delete lid;
    doc.setObjectName(top, "Lid");
    const dn::DiagramStep step = dn::explodedAssemblyStep(doc, {twoPieces, top}, "T");
    CHECK(step.objects.size() == 3);
    const dn::DiagramRequest rq = dn::explodedAssemblyRequest(doc, {twoPieces, top});
    const dn::DiagramSheet sh = dn::buildDiagram(rq);
    CHECK(sh.partNames.size() == 3);
    if (sh.partNames.size() == 3) {
        std::printf("    parts: %s, %s, %s\n", sh.partNames[0].c_str(), sh.partNames[1].c_str(), sh.partNames[2].c_str());
        CHECK(sh.partNames[2] == "Lid");
    }
}


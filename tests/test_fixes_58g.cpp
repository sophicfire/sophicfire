// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 58G (docs/commands/batch58_scores.md, the worst 30): millimetre sizes in a metre model are refused with a word on
// the units instead of running out of memory (Pave, Pack, Relief, GemsOnCurve, the rope and texture nodes, buildings
// and their analyses), and the fixes of items 8-30 that core code can check.
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "core/AnalysisSetup.h"
#include "core/CommandRunner.h"
#include "core/CountLimit.h"
#include "core/Document.h"
#include "core/FaceOps.h"
#include "core/ModelCheck.h"
#include "core/SurfaceQuality.h"
#include "core/ToolsFiles.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/Json.h"
#include "core/nodes/KindsCommon.h"
#include "testing.h"

namespace {
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

double secondsSince(std::chrono::steady_clock::time_point t0)
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

// A metre model with the command line's player, as the window has it.
struct Metres {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::string said;
    Metres()
    {
        doc.setUnits(ON::LengthUnitSystem::Meters);
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
        player.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    dn::ObjectId newest() const { return doc.objects().empty() ? 0 : doc.objects().back().id; }
    // Plays the line, then Enter until the command ends (at most `enters`); escapes one still waiting.
    void play(const std::string& line, int enters = 3)
    {
        player.playTyped(line);
        for (int i = 0; i < enters && run.active(); ++i) run.input(dn::Input::enter());
        if (run.active()) run.input(dn::Input::escape());
    }
};

// The graph built from `request` and run in `model`; the named node's error.
std::string nodeError(dn::Document& model, const char* request, const char* node, size_t* outputs = nullptr)
{
    dn::nodes::Graph g;
    dn::nodes::EvalContext ctx;
    ctx.model = &model;
    std::string why;
    const auto req = dn::json::parse(request, &why);
    if (!req) return "parse: " + why;
    const auto built = dn::nodes::buildGraph(g, *req);
    if (!built.ok) return "build failed";
    dn::nodes::Evaluator ev(g);
    ev.runAll(ctx);
    const auto* s = g.state(dn::nodes::findNamedNode(g, node));
    if (!s) return "no state";
    if (outputs) *outputs = s->outputs.empty() ? 0 : s->outputs[0].size();
    return s->error;
}
}  // namespace

// The limits' words.
TEST(fixes_58g_count_limit_words)
{
    CHECK(dn::tooMany(100, "gems").empty());
    CHECK(dn::tooMany(dn::kMostPieces, "gems").empty());
    const std::string w = dn::tooMany(3.2e8, "gems");
    CHECK(has(w, "about 320.0 million gems") && has(w, "nothing was made") && has(w, "get_state 'units'"));
    CHECK(has(dn::tooMany(NAN, "tiles"), "over a billion"));
    CHECK(dn::tooBigForBuildings(36, 39, "The mass is").empty());
    const std::string b = dn::tooBigForBuildings(36000, 39000, "The masses are");
    CHECK(has(b, "36.0 km across") && has(b, "a thousand times too large") && has(b, "nothing was made"));
}

// Items 1-4: Pave, Pack, Relief and GemsOnCurve with their millimetre (Jewelry) sizes on 20 m things: refused at once,
// nothing made, the units named; the same in millimetres still makes them.
TEST(fixes_58g_jewelry_in_metres_refused)
{
    {
        Metres m;
        m.play("Plane 0,0,0 20,20");
        const size_t before = m.doc.objects().size();
        m.doc.setSelection({m.newest()});
        const auto t0 = std::chrono::steady_clock::now();
        m.play("Pave", 1);
        CHECK(secondsSince(t0) < 5);
        CHECK(m.doc.objects().size() == before);
        CHECK(has(m.said, "million gems") && has(m.said, "units"));
    }
    {
        Metres m;
        m.play("Plane 0,0,0 20,20");
        const size_t before = m.doc.objects().size();
        m.doc.setSelection({m.newest()});
        const auto t0 = std::chrono::steady_clock::now();
        m.play("Pack Scale=Jewelry");
        CHECK(secondsSince(t0) < 5);
        CHECK(m.doc.objects().size() == before);
        CHECK(has(m.said, "million gems") && has(m.said, "units"));  // Pack packs gems: refused before the packing
    }
    {
        Metres m;
        m.play("Plane 0,0,0 24,16");
        const size_t before = m.doc.objects().size();
        m.doc.setSelection({m.newest()});
        const auto t0 = std::chrono::steady_clock::now();
        m.play("Relief Scale=Jewelry Image=Hammered");
        CHECK(secondsSince(t0) < 5);
        CHECK(m.doc.objects().size() == before);
        CHECK(has(m.said, "tiles of the picture") && has(m.said, "units"));
    }
    {
        Metres m;
        m.play("Line 0,0,0 20,0,0");
        const size_t before = m.doc.objects().size();
        m.doc.setSelection({m.newest()});
        const auto t0 = std::chrono::steady_clock::now();
        m.play("GemsOnCurve Size=1", 1);
        CHECK(secondsSince(t0) < 5);
        CHECK(m.doc.objects().size() == before);
        CHECK(has(m.said, "gems") && has(m.said, "units"));
    }
    // In millimetres the guide's examples still make their pieces.
    {
        Metres m;
        m.doc.setUnits(ON::LengthUnitSystem::Millimeters);
        m.play("Plane 0,0,0 20,20");
        const size_t before = m.doc.objects().size();
        m.doc.setSelection({m.newest()});
        m.play("Pave", 1);
        CHECK(m.doc.objects().size() > before + 50);
        m.play("Line 0,0,30 40,0,30");
        const size_t before2 = m.doc.objects().size();
        m.doc.setSelection({m.newest()});
        m.play("GemsOnCurve Size=2", 1);
        CHECK(m.doc.objects().size() > before2 + 5);
    }
}

// Items 5-6: the rope and the surface texture with the Jewelry scale on a 9 m circle and a 10 m box: an error, quickly.
TEST(fixes_58g_jewelry_nodes_in_metres)
{
    dn::Document model;
    model.setUnits(ON::LengthUnitSystem::Meters);
    auto t0 = std::chrono::steady_clock::now();
    std::string e = nodeError(model, R"({"nodes": [
        {"name": "c", "kind": "crv.circle", "set": {"Radius": "9"}},
        {"name": "r", "kind": "rope", "set": {"Type": "Plain", "Scale": "Jewelry"}}], "links": ["c.Circle -> r.Curve"]})", "r");
    CHECK(secondsSince(t0) < 5);
    CHECK(has(e, "turns of the rope") && has(e, "units"));
    t0 = std::chrono::steady_clock::now();
    e = nodeError(model, R"({"nodes": [
        {"name": "c", "kind": "crv.circle", "set": {"Radius": "9"}},
        {"name": "r", "kind": "beads.along", "set": {"Scale": "Jewelry"}}], "links": ["c.Circle -> r.Curve"]})", "r");
    CHECK(secondsSince(t0) < 5);
    CHECK(has(e, "beads") && has(e, "units"));
    t0 = std::chrono::steady_clock::now();
    e = nodeError(model, R"({"nodes": [
        {"name": "b", "kind": "sf.center_box", "set": {"X": "10", "Y": "10", "Z": "1"}},
        {"name": "t", "kind": "texture.surface", "set": {"Texture": "Hexagons", "Scale": "Jewelry"}}], "links": ["b.Box -> t.Surface"]})", "t");
    CHECK(secondsSince(t0) < 5);
    CHECK(has(e, "tiles of the picture") && has(e, "units"));
    // In millimetres both still run.
    dn::Document mm;
    size_t n = 0;
    e = nodeError(mm, R"({"nodes": [
        {"name": "c", "kind": "crv.circle", "set": {"Radius": "9"}},
        {"name": "r", "kind": "rope", "set": {"Type": "Plain", "Scale": "Jewelry"}}], "links": ["c.Circle -> r.Curve"]})", "r", &n);
    CHECK(e.empty() && n == 3);
    e = nodeError(mm, R"({"nodes": [
        {"name": "b", "kind": "sf.center_box", "set": {"X": "10", "Y": "10", "Z": "1"}},
        {"name": "t", "kind": "texture.surface", "set": {"Texture": "Hexagons", "Scale": "Jewelry"}}], "links": ["b.Box -> t.Surface"]})", "t", &n);
    CHECK(e.empty() && n == 6);
}

// Item 7: building_tasks' millimetre numbers in a metre model: the building, the code sunlight and the analysis
// refuse a mass kilometres across with the units named.
TEST(fixes_58g_buildings_in_metres)
{
    dn::Document model;
    model.setUnits(ON::LengthUnitSystem::Meters);
    auto t0 = std::chrono::steady_clock::now();
    std::string e = nodeError(model, R"({"nodes": [
        {"name": "m", "kind": "sf.center_box", "set": {"X": "36000", "Y": "14000", "Z": "39000"}},
        {"name": "b", "kind": "arch.building", "set": {"Function": "residential", "Storeys": 12, "Roof": "hip"}}], "links": ["m.Box -> b.Masses"]})", "b");
    CHECK(secondsSince(t0) < 5);
    CHECK(has(e, "km across") && has(e, "units"));
    t0 = std::chrono::steady_clock::now();
    e = nodeError(model, R"({"nodes": [
        {"name": "m", "kind": "sf.center_box", "set": {"X": "40000", "Y": "12000", "Z": "30000"}},
        {"name": "sun", "kind": "env.sunlight_code", "set": {"Day": "dahan", "Hours": 2}}], "links": ["m.Box -> sun.Buildings"]})", "sun");
    CHECK(secondsSince(t0) < 5);
    CHECK(has(e, "km across") && has(e, "units"));
    // The analysis sheets (diagram op=analysis): the graph is not built.
    dn::AnalysisSetup setup;
    setup.metersPerUnit = 1;
    setup.buildings.push_back(std::shared_ptr<const ON_Geometry>(ON_BrepBox(std::array<ON_3dPoint, 8>{ON_3dPoint(0, 0, 0), ON_3dPoint(30000, 0, 0),
        ON_3dPoint(30000, 20000, 0), ON_3dPoint(0, 20000, 0), ON_3dPoint(0, 0, 24000), ON_3dPoint(30000, 0, 24000), ON_3dPoint(30000, 20000, 24000),
        ON_3dPoint(0, 20000, 24000)}.data())));
    dn::nodes::Graph g;
    const auto ag = dn::buildAnalysisGraph(setup, g);
    CHECK(!ag.ok && has(ag.error, "km across"));
    // A real building in metres passes the check.
    dn::Document ok;
    ok.setUnits(ON::LengthUnitSystem::Meters);
    size_t n = 0;
    e = nodeError(ok, R"({"nodes": [
        {"name": "m", "kind": "sf.center_box", "set": {"X": "36", "Y": "14", "Z": "39"}},
        {"name": "b", "kind": "arch.building", "set": {"Function": "residential", "Storeys": 12, "Roof": "hip"}}], "links": ["m.Box -> b.Masses"]})", "b", &n);
    CHECK(!has(e, "km across"));
}

// Items 12, 13: an open cylinder (a vase's wall) with its normals pointing in reads its outside by where most of its
// normals face (convex, not concave), and Thicken's Out follows the shape's outside, not the normals.
TEST(fixes_58g_open_polysurface_outside)
{
    ON_Cylinder cyl(ON_Circle(ON_Plane::World_xy, 10), 30);
    std::unique_ptr<ON_Brep> out(ON_BrepCylinder(cyl, false, false));
    CHECK(out && !out->IsSolid());
    std::unique_ptr<ON_Brep> in(out->Duplicate());
    in->Flip();
    CHECK(dn::outwardSign(*out) == 1 && dn::outwardSign(*in) == -1);
    CHECK(dn::thicknessSideFlip(*out) == 1 && dn::thicknessSideFlip(*in) == -1);
    // Read from outside either way: the same curvature as the wall whose normals point out.
    const dn::FaceCurvature a = dn::faceCurvature(*out, 0, 8, 30, dn::outwardSign(*out));
    const dn::FaceCurvature c = dn::faceCurvature(*in, 0, 8, 30, dn::outwardSign(*in));
    CHECK(a.measured && c.measured && std::abs(a.meanMax - c.meanMax) < 1e-6 && std::abs(a.meanMin - c.meanMin) < 1e-6 && c.concave == a.concave);
    // A closed solid keeps its own orientation.
    dn::Document doc;
    CHECK(dn::thicknessSideFlip(*ON_BrepBox(std::array<ON_3dPoint, 8>{ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(1, 1, 0), ON_3dPoint(0, 1, 0),
        ON_3dPoint(0, 0, 1), ON_3dPoint(1, 0, 1), ON_3dPoint(1, 1, 1), ON_3dPoint(0, 1, 1)}.data())) == 1);
}

// Item 13: creased seams (a box's edges) are no reflection PASS.
TEST(fixes_58g_reflection_creases_not_pass)
{
    dn::Document doc;
    std::unique_ptr<ON_Brep> box(ON_BrepBox(std::array<ON_3dPoint, 8>{ON_3dPoint(0, 0, 0), ON_3dPoint(20, 0, 0), ON_3dPoint(20, 10, 0), ON_3dPoint(0, 10, 0),
        ON_3dPoint(0, 0, 8), ON_3dPoint(20, 0, 8), ON_3dPoint(20, 10, 8), ON_3dPoint(0, 10, 8)}.data()));
    const auto id = doc.add(*box);
    dn::CheckRequest q;
    q.ids = {id};
    q.checks = {"reflection"};
    const dn::Info r = dn::runChecks(doc, q);
    const dn::Info* pass = r.get("pass");
    CHECK(pass && !pass->flag);
    const std::string text = r.json();
    CHECK(has(text, "crease") && has(text, "warn"));
}

// Item 15: letters a few tolerances high say why (millimetres in a metre model).
TEST(fixes_58g_letters_too_small_words)
{
    CHECK(dn::tooSmallForTolerance(5, 0.01, "x").empty());
    const std::string w = dn::tooSmallForTolerance(0.005, 0.001, "The letters are");
    CHECK(has(w, "0.005") && has(w, "units") && has(w, "thousand"));
}

// Item 4 as the sweep ran it: GemsOnCurve's default 5 mm gems on a 10 m line in metres, a box nearby, the curve given
// by id and the preview drawn: no crash, and Enter refuses or makes a bounded row.
TEST(fixes_58g_gems_on_curve_default_in_metres)
{
    Metres m;
    m.play("Line 0,0,0 10,0,0");
    const dn::ObjectId line = m.newest();
    m.play("Box 20,20,0 30,30,0 10");
    const size_t before = m.doc.objects().size();
    m.player.playTyped("GemsOnCurve");
    CHECK(m.run.active());
    m.run.input(dn::Input::pickedCurve(line, ON_3dPoint(0, 0, 0)));
    const dn::Preview pv = m.run.preview(ON_3dPoint(0, 0, 0));
    CHECK(has(pv.readout, "too many to preview") && pv.shapes.empty());
    m.run.input(dn::Input::enter());
    if (m.run.active()) m.run.input(dn::Input::escape());
    CHECK(m.doc.objects().size() == before && has(m.said, "units"));
}

// Item 16: Ornament with the Jewelry scale along a 9 m circle in a metre model: refused at once (it ran for minutes).
TEST(fixes_58g_ornament_in_metres)
{
    Metres m;
    m.play("Circle 0,0,0 9");
    const size_t before = m.doc.objects().size();
    m.doc.setSelection({m.newest()});
    const auto t0 = std::chrono::steady_clock::now();
    m.play("Ornament Scale=Jewelry", 1);
    CHECK(secondsSince(t0) < 5);
    CHECK(m.doc.objects().size() == before);
    CHECK(has(m.said, "motifs") && has(m.said, "units"));
}

// Item 16: louvres and a roof frame with millimetre spacings on a building 4 km long (the guide's mm numbers in a
// metre model): refused at once.
TEST(fixes_58g_sketch_spacings_in_metres)
{
    for (const char* line : {"SketchLouvres", "SketchRoofFrame"}) {
        Metres m;
        m.play("SketchRectangle Pull=Yes 0,0,0 4000,3000 2500");
        const dn::ObjectId box = m.newest();
        const size_t before = m.doc.objects().size();
        const auto t0 = std::chrono::steady_clock::now();
        m.player.playTyped(std::string(line) + " Spacing=0.4");
        if (m.run.active()) m.run.input(dn::Input::pickedFace(box, std::string(line) == "SketchLouvres" ? 1 : 0, ON_3dPoint::UnsetPoint));
        if (m.run.active()) m.run.input(dn::Input::enter());
        if (m.run.active()) m.run.input(dn::Input::escape());
        CHECK(secondsSince(t0) < 10);
        CHECK(m.doc.objects().size() == before);
        CHECK(has(m.said, "units"));
    }
}

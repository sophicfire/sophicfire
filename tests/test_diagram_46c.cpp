// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 46C (docs/commands/batch46_plan.md, docs/commands/diagram.md section 16): diagram drawing. A pitched roof cut in
// a section perspective is a shell, not one black mass; the paving's plan for diagrams (faint joints, the beds, the
// trees); smoother 3D trees and standing people; a standing figure in the diagrams; the press arrow from above; an
// entrance cut drawn as an opening (dashes, no pale red over it, a red arrow in); a faint ground plate under masses that
// stand on nothing; a wedge sheet's titles in full words when they fit.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>

#include "core/Boolean.h"
#include "core/Diagram.h"
#include "core/DiagramStoryboard.h"
#include "core/Document.h"
#include "core/ScatterBrush.h"
#include "core/Storyboard.h"
#include "core/arch/Roof.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/Json.h"
#include "core/nodes/ModelContent.h"
#include "core/nodes/Wedge.h"
#include "testing.h"

namespace {

std::unique_ptr<ON_Brep> box46(double x, double y, double z, double w, double d, double h)
{
    ON_3dPoint c[8] = {ON_3dPoint(x, y, z), ON_3dPoint(x + w, y, z), ON_3dPoint(x + w, y + d, z), ON_3dPoint(x, y + d, z),
                       ON_3dPoint(x, y, z + h), ON_3dPoint(x + w, y, z + h), ON_3dPoint(x + w, y + d, z + h), ON_3dPoint(x, y + d, z + h)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
std::shared_ptr<const ON_Geometry> sbox46(double x, double y, double z, double w, double d, double h)
{
    return std::shared_ptr<const ON_Geometry>(box46(x, y, z, w, d, h).release());
}
dn::DiagramObject obj46(std::shared_ptr<const ON_Geometry> g, const std::string& role = {})
{
    dn::DiagramObject o;
    o.geometry = std::move(g);
    o.role = role;
    return o;
}
dn::DiagramStep step46(std::vector<dn::DiagramObject> objects)
{
    dn::DiagramStep s;
    s.title = "TEST  测试";
    s.caption = "一句说明";
    s.objects = std::move(objects);
    return s;
}
double area46(const std::vector<ON_2dPoint>& a)
{
    double A = 0;
    for (size_t i = 0; i < a.size(); ++i) A += a[i].x * a[(i + 1) % a.size()].y - a[(i + 1) % a.size()].x * a[i].y;
    return std::abs(A) / 2;
}
// The filled area of the section's cut (drawing units).
double cutArea(const dn::DiagramSheet& sh)
{
    double a = 0;
    for (const auto& it : sh.tiles[0].items)
        if (it.layer == "section" && it.kind == dn::DiagramItem::Kind::Polygon && it.fill)
            for (const auto& r : it.rings) a += area46(r);
    return a;
}

}  // namespace

// ① A hip roof over a box, cut through the middle looking north: the roof is drawn as a band along its slopes and ridge
// and a thin line under it; the box (and a roof with the shell turned off) stay filled.
TEST(diagram46c_roof_shell_in_section)
{
    dn::arch::roof::Params p;
    p.type = dn::arch::roof::Type::Hip;
    p.pitch = 30;
    p.wallTop = 6;
    const dn::arch::roof::Result roof = dn::arch::roof::build({{ON_2dPoint(0, 0), ON_2dPoint(30, 0), ON_2dPoint(30, 12), ON_2dPoint(0, 12)}}, p, 1e-6);
    CHECK(roof.ok && roof.closed && roof.solid);
    if (!roof.solid) return;
    auto roofG = std::shared_ptr<const ON_Geometry>(roof.solid->Duplicate());
    dn::DiagramRequest rq;
    rq.steps = {step46({obj46(sbox46(0, 0, 0, 30, 12, 6)), obj46(roofG)})};
    rq.kind = dn::DiagramKind::SectionPerspective;
    rq.view.kind = dn::DiagramViewKind::Section;
    rq.view.section = ON_Plane(ON_3dPoint(15, 6, 0), -ON_3dVector::YAxis);
    const dn::DiagramSheet shell = dn::buildDiagram(rq);
    dn::DiagramStyle filled = dn::diagramStyle();
    filled.sectionRoofShell = 0;
    rq.style = &filled;
    const dn::DiagramSheet solid = dn::buildDiagram(rq);
    const double a1 = cutArea(shell), a0 = cutArea(solid);
    std::printf("    cut area: shell %.1f, filled %.1f\n", a1, a0);
    CHECK(a0 > 0 && a1 < 0.85 * a0 && a1 > 0.5 * a0);  // the box is still filled; the roof's middle is not
    int ceiling = 0;
    for (const auto& it : shell.tiles[0].items) ceiling += it.layer == "section" && it.kind == dn::DiagramItem::Kind::Polyline;
    CHECK(ceiling >= 1);
    rq.style = nullptr;
    CHECK(dn::checkDiagram(shell, &rq).ok());
    // A box alone (a flat roof) is filled as before.
    rq.steps = {step46({obj46(sbox46(0, 0, 0, 30, 12, 6))})};
    const double b1 = cutArea(dn::buildDiagram(rq));
    rq.style = &filled;
    const double b0 = cutArea(dn::buildDiagram(rq));
    CHECK(std::abs(b1 - b0) < 1e-6 * b0);
}

// ② The paving's plan for diagrams: a few long joint lines, one mesh of beds, a tree at each tree pit; each with its
// diagram role in its user text. Drawn, its joints are faint (no black block).
TEST(diagram46c_paving_plan)
{
    using namespace dn::nodes;
    dn::Document model;
    Graph g;
    EvalContext ctx;
    ctx.model = &model;
    std::string why;
    const auto req = dn::json::parse(R"({"nodes": [{"name": "paving", "kind": "tile.wfc", "set": {"Rules": "paving", "Columns": 18, "Rows": 12, "Seed": 2}}]})", &why);
    CHECK(req.has_value());
    if (!req) return;
    CHECK(buildGraph(g, *req).ok);
    Evaluator ev(g);
    ev.runAll(ctx);
    const NodeId n = findNamedNode(g, "paving");
    const NodeKind* k = g.kindOf(n);
    const int o = k ? k->outputIndex("Plan") : -1;
    CHECK(o == 5 && k->outputs[5].aside);
    const NodeState* s = g.state(n);
    CHECK(s && size_t(o) < s->outputs.size());
    if (!s || o < 0 || size_t(o) >= s->outputs.size()) return;
    int joints = 0, beds = 0, trees = 0, other = 0;
    dn::DiagramStep st;
    st.title = "PAVING  铺地";
    for (const Value& v : s->outputs[size_t(o)]) {
        const auto* gp = v.asGeometry();
        if (!gp || !*gp) continue;
        const model::Attrs a = model::attrsOf(**gp);
        std::string role;
        if (a.userText)
            for (const auto& [key, val] : *a.userText)
                if (key == dn::kDiagramRoleKey) role = val;
        joints += role == "joint" && ON_Curve::Cast(gp->get());
        beds += role == "landscape" && ON_Mesh::Cast(gp->get());
        trees += role == "tree" && ON_Point::Cast(gp->get());
        other += role.empty();
        st.objects.push_back(obj46(*gp, role));
    }
    std::printf("    plan: %d joints, %d bed meshes, %d trees\n", joints, beds, trees);
    CHECK(joints > 10 && joints < 18 * 12);  // runs along the grid (broken by the beds), kerbs and pits: fewer than a square a cell
    CHECK(beds == 1 && other == 0);
    dn::DiagramRequest rq;
    rq.steps = {st};
    const dn::DiagramSheet sh = dn::buildDiagram(rq);
    int drawn = 0;
    for (const auto& it : sh.tiles[0].items)
        if (it.role == "joint") {
            ++drawn;
            const double seen = it.strokeColor.r + (255 - it.strokeColor.r) * (1 - it.strokeOpacity);  // over white paper
            if (drawn == 1) std::printf("    joint: %s opacity %.2f width %.2f\n", it.strokeColor.hex().c_str(), it.strokeOpacity, it.width);
            CHECK(seen > 0xa0 && it.width <= 0.5);  // a light grey (the outlines are ink)
        }
    CHECK(drawn > 0);
}

// ③ The 3D trees: smooth crowns (points shared between faces), trunks and crowns named; the people stand at true size.
TEST(diagram46c_trees_and_people_3d)
{
    ON_Mesh m;
    const int nx = 30, ny = 20;
    for (int j = 0; j <= ny; ++j)
        for (int i = 0; i <= nx; ++i) m.m_V.Append(ON_3fPoint(float(i * 2), float(j * 2), 0));
    std::vector<double> d;
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) {
            const int a = j * (nx + 1) + i;
            m.SetQuad(m.m_F.Count(), a, a + 1, a + nx + 2, a + nx + 1);
            d.push_back(1.0);
        }
    const dn::ScatterResult s = dn::scatterByDensity(m, d, 1.0, 3);
    CHECK(s.treeCount > 10 && s.peopleCount > 5);
    for (const ON_Mesh* mm : {&s.trees, &s.people}) {
        ON_wString w;
        ON_TextLog log(w);
        if (!mm->IsValid(&log)) std::printf("    not valid: %ls\n", static_cast<const wchar_t*>(w));
    }
    CHECK(s.trees.IsValid() && s.people.IsValid());
    // Shared points: fewer than three a face (the old ones had four a face, each face its own).
    CHECK(s.trees.m_V.Count() < 2 * s.trees.m_F.Count());
    const double treeTop = s.trees.BoundingBox().m_max.z, personTop = s.people.BoundingBox().m_max.z;
    std::printf("    trees up to %.2f m, people up to %.2f m\n", treeTop, personTop);
    CHECK(treeTop > 5 && treeTop < 11);
    CHECK(personTop > 1.6 && personTop < 1.9);
    CHECK(s.people.BoundingBox().m_min.z > -1e-3);
}

// ④ The figures: a person stands (feet close together), at least the style's minimum size.
TEST(diagram46c_person_stands)
{
    dn::DiagramRequest rq;
    rq.steps = {step46({obj46(sbox46(0, 0, 0, 60, 40, 18)), obj46(std::make_shared<ON_Point>(ON_3dPoint(70, -10, 0)), "person")})};
    const dn::DiagramSheet sh = dn::buildDiagram(rq);
    ON_BoundingBox b;
    double feet = -1, footY = -1e300;
    for (const auto& it : sh.tiles[0].items)
        if (it.role == "person") {
            b.Union(it.box());
            // the legs: the four-point stroke whose ends are lowest on the page (y grows downwards)
            if (it.kind == dn::DiagramItem::Kind::Polyline && it.rings.size() == 1 && it.rings[0].size() == 4 &&
                std::abs(it.rings[0][0].y - it.rings[0][3].y) < 1e-9 && it.rings[0][0].y > footY)
                footY = it.rings[0][0].y, feet = std::abs(it.rings[0][3].x - it.rings[0][0].x);
        }
    CHECK(b.IsValid());
    const double h = b.m_max.y - b.m_min.y;
    std::printf("    person %.1f tall, feet %.2f apart\n", h, feet);
    CHECK(h >= dn::diagramStyle().figureMinPx - 1e-6);
    CHECK(feet > 0 && feet < 0.2 * h);
}

// ⑤ A cut at the foot of a mass (an entrance): the part taken off is dashes only (no pale red over the opening), the
// laid-open faces are this step's, and a small red arrow points in. A courtyard dug to the ground is not one.
TEST(diagram46c_entrance_is_an_opening)
{
    dn::Document doc;
    const dn::ObjectId m = doc.add(*box46(0, 0, 0, 60, 40, 18));
    const dn::FrameCheckpoint a = dn::board::checkpointNow(doc);
    auto cutter = box46(24, -1, -1, 10, 9, 6);  // 10 m wide, 8 m deep, 5 m high at the south side's foot
    dn::BooleanResult r = dn::booleanSolids(*ON_Brep::Cast(doc.find(m)->geometry.get()), *cutter, dn::BooleanOp::Difference, 1e-6);
    CHECK(r.error.empty() && r.breps.size() == 1);
    doc.remove(m);
    if (!r.breps.empty()) doc.add(*r.breps.front());
    const dn::FrameCheckpoint b = dn::board::checkpointNow(doc);
    const auto steps = dn::diagramStepsFromFrames({{"CUT  切开入口", "", &a, &b}}, 1e-6);
    CHECK(steps.size() == 1);
    if (steps.size() != 1) return;
    int dashed = 0, arrows = 0, operated = 0;
    for (const auto& o : steps[0].objects) {
        std::printf(" [%s%s]", o.role.c_str(), o.outline.empty() ? "" : (" " + o.outline).c_str());
        dashed += o.role == "removed" && o.outline == "dashed";
        operated += o.role == "operated";
        if (o.role == "arrow_red")
            if (const auto* l = ON_LineCurve::Cast(o.geometry.get())) {
                ++arrows;
                CHECK(l->PointAtStart().y < 0 && l->PointAtEnd().y > 0);  // from outside, in (north)
                CHECK(l->PointAtStart().z > 0 && l->PointAtStart().z < 5);
            }
    }
    std::printf("\n");
    CHECK(dashed >= 1 && arrows == 1 && operated >= 1);
    dn::DiagramRequest rq;
    rq.steps = steps;
    const dn::DiagramSheet sh = dn::buildDiagram(rq);
    int paleRed = 0, redDashes = 0;
    for (const auto& it : sh.tiles[0].items) {
        paleRed += it.layer == "removed" && it.kind == dn::DiagramItem::Kind::Polygon && it.fill;
        redDashes += it.layer == "removed" && it.kind == dn::DiagramItem::Kind::Polyline && !it.dash.empty();
    }
    CHECK(paleRed == 0 && redDashes > 0);
    const dn::DiagramCheck c = dn::checkDiagram(sh, &rq);
    for (const auto& p : c.problems) std::printf("  problem: %s\n", p.c_str());
    CHECK(c.ok());
    // Off in the style: pale red over it as before, no arrow.
    dn::DiagramStyle st = dn::diagramStyle();
    st.entranceOpen = false;
    const auto off = dn::diagramStepsFromFrames({{"CUT  切开入口", "", &a, &b}}, 1e-6, nullptr, &st);
    CHECK(off.size() == 1 && std::none_of(off[0].objects.begin(), off[0].objects.end(), [](const dn::DiagramObject& o) {
              return o.role == "arrow_red" || o.outline == "dashed";
          }));
}

// ⑥ A mass standing on nothing gets a faint plate under it (drawn first); not with a lot, context or in plan.
TEST(diagram46c_ground_plate)
{
    auto plate = [](const dn::DiagramSheet& sh) {
        for (size_t i = 0; i < sh.tiles[0].items.size(); ++i)
            if (sh.tiles[0].items[i].role == "ground" && sh.tiles[0].items[i].layer == "ground") return int(i);
        return -1;
    };
    dn::DiagramRequest rq;
    rq.steps = {step46({obj46(sbox46(0, 0, 0, 20, 14, 10))})};
    dn::DiagramSheet sh = dn::buildDiagram(rq);
    CHECK(plate(sh) == 0);
    const auto& it = sh.tiles[0].items[0];
    CHECK(it.fill && it.fillColor.r > 0xe8 && it.fillColor.r < 0xff);  // faint
    CHECK(dn::checkDiagram(sh, &rq).ok());
    rq.steps = {step46({obj46(sbox46(0, 0, 0, 20, 14, 10)), obj46(sbox46(30, 0, 0, 10, 10, 8), "context")})};
    CHECK(plate(dn::buildDiagram(rq)) < 0);
    ON_Polyline pl;
    for (const auto& p : {ON_3dPoint(-5, -5, 0), ON_3dPoint(25, -5, 0), ON_3dPoint(25, 19, 0), ON_3dPoint(-5, 19, 0), ON_3dPoint(-5, -5, 0)}) pl.Append(p);
    rq.steps = {step46({obj46(sbox46(0, 0, 0, 20, 14, 10)), obj46(std::make_shared<ON_PolylineCurve>(pl), "lot")})};
    CHECK(plate(dn::buildDiagram(rq)) < 0);
    rq.steps = {step46({obj46(sbox46(0, 0, 0, 20, 14, 10))})};
    rq.view.kind = dn::DiagramViewKind::Plan;
    CHECK(plate(dn::buildDiagram(rq)) < 0);
}

// ⑦ A wedge sheet's titles: full words when they fit, else the first letters (as many as tell two apart), a degree sign
// on a turn; never "HEI ROT SET".
TEST(diagram46c_wedge_titles)
{
    namespace wg = dn::nodes::wedge;
    auto spec = [](std::vector<std::string> labels) {
        wg::Spec s;
        for (const auto& l : labels) {
            wg::Param p;
            p.kind = "slider";
            p.label = l;
            s.params.push_back(p);
        }
        return s;
    };
    wg::Variant v;
    v.values = {18, 30, 12};
    const std::string dot = " \xC2\xB7 ", deg = "\xC2\xB0";
    CHECK(wg::variantTitle(spec({"Height", "Rotation", "Setback"}), v) == "H 18" + dot + "R 30" + deg + dot + "S 12");
    CHECK(wg::variantTitle(spec({"高", "转", "退"}), v) == "高 18" + dot + "转 30" + deg + dot + "退 12");
    CHECK(wg::variantTitle(spec({"Height", "Turn"}), v) == "HEIGHT 18" + dot + "TURN 30" + deg);
    CHECK(wg::variantTitle(spec({"Height", "Heading", "Setback"}), v) == "HEI 18" + dot + "HEA 30" + dot + "S 12");
    CHECK(wg::variantTitle(spec({"Floor Height", "Floor Count"}), v) == "FH 18" + dot + "FC 30");  // first words alike
}

// ⑧ A point cloud given the role tree (Scatter on Surface's points, baked) draws a tree at each point.
TEST(diagram46c_point_cloud_trees)
{
    dn::Document doc;
    ON_PointCloud pc;
    for (int i = 0; i < 5; ++i) pc.AppendPoint(ON_3dPoint(i * 6.0, -8, 0));
    const dn::ObjectId id = doc.add(pc);
    doc.setObjectUserStrings(id, {{dn::kDiagramRoleKey, "tree"}});
    doc.add(*box46(0, 0, 0, 20, 10, 8));
    const dn::DiagramStep st = dn::diagramStepFromDocument(doc, {}, "TREES  种树", "");
    CHECK(std::count_if(st.objects.begin(), st.objects.end(), [&](const dn::DiagramObject& o) {
              return o.id == id && o.role == "tree" && ON_Point::Cast(o.geometry.get());
          }) == 5);
    dn::DiagramRequest rq;
    rq.steps = {st};
    const dn::DiagramSheet sh = dn::buildDiagram(rq);
    int crowns = 0;
    for (const auto& it : sh.tiles[0].items) crowns += it.role == "tree" && it.kind == dn::DiagramItem::Kind::Circle;
    CHECK(crowns == 5);
}

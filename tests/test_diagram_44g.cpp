// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 44G (docs/commands/batch44_plan.md, docs/commands/diagram.md section 15): the diagram's checks judge what is seen
// on the picture (a curve given a mass role draws nothing; a red arrow on red faces; a step's object covered), lighter
// surroundings, the press step (red dashes and pale red taken off, a black arrow down, the rest plain), the site step
// (lot pale red in red dashes, dimensioned, a north arrow), smooth tones on a dome's side, sun hours drawn in plan when
// the axonometric hides the ground, and a clipping plane turned round by Flip.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>

#include "core/Boolean.h"
#include "core/Diagram.h"
#include "core/DiagramAnalysis.h"
#include "core/DiagramStoryboard.h"
#include "core/Direction.h"
#include "core/Document.h"
#include "core/Storyboard.h"
#include "testing.h"

namespace {

std::unique_ptr<ON_Brep> box(double x, double y, double z, double w, double d, double h)
{
    ON_3dPoint c[8] = {ON_3dPoint(x, y, z), ON_3dPoint(x + w, y, z), ON_3dPoint(x + w, y + d, z), ON_3dPoint(x, y + d, z),
                       ON_3dPoint(x, y, z + h), ON_3dPoint(x + w, y, z + h), ON_3dPoint(x + w, y + d, z + h), ON_3dPoint(x, y + d, z + h)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
std::shared_ptr<const ON_Geometry> sbox(double x, double y, double z, double w, double d, double h)
{
    return std::shared_ptr<const ON_Geometry>(box(x, y, z, w, d, h).release());
}
dn::DiagramObject obj(std::shared_ptr<const ON_Geometry> g, const std::string& role = {}, dn::ObjectId id = 0)
{
    dn::DiagramObject o;
    o.geometry = std::move(g);
    o.role = role;
    o.id = id;
    return o;
}
dn::DiagramStep step(std::vector<dn::DiagramObject> objects)
{
    dn::DiagramStep s;
    s.title = "TEST  测试";
    s.caption = "一句说明";
    s.objects = std::move(objects);
    return s;
}
std::shared_ptr<const ON_Geometry> rect(double x0, double y0, double x1, double y1, double z = 0)
{
    ON_Polyline pl;
    for (const auto& p : {ON_3dPoint(x0, y0, z), ON_3dPoint(x1, y0, z), ON_3dPoint(x1, y1, z), ON_3dPoint(x0, y1, z), ON_3dPoint(x0, y0, z)}) pl.Append(p);
    return std::make_shared<ON_PolylineCurve>(pl);
}
std::shared_ptr<const ON_Geometry> line(ON_3dPoint a, ON_3dPoint b) { return std::make_shared<ON_LineCurve>(a, b); }
int roles(const dn::DiagramStep& s, const std::string& role)
{
    return int(std::count_if(s.objects.begin(), s.objects.end(), [&](const dn::DiagramObject& o) { return o.role == role; }));
}
bool says(const dn::DiagramCheck& c, const std::string& what)
{
    for (const auto& p : c.problems)
        if (p.find(what) != std::string::npos) return true;
    return false;
}
dn::DiagramCheck checked(dn::DiagramRequest& rq)
{
    const dn::DiagramSheet sh = dn::buildDiagram(rq);
    const dn::DiagramCheck c = dn::checkDiagram(sh, &rq);
    for (const auto& p : c.problems) std::printf("  problem: %s\n", p.c_str());
    for (const auto& n : c.notes) std::printf("  note: %s\n", n.c_str());
    return c;
}

}  // namespace

// ① A curve given a mass role draws nothing: the check says so, naming the object and the fix.
TEST(diagram44g_check_curve_with_mass_role)
{
    dn::DiagramRequest rq;
    rq.steps = {step({obj(sbox(0, 0, 0, 20, 16, 12)), obj(rect(-5, -5, 25, 21), "operated", 42)})};
    dn::DiagramCheck c = checked(rq);
    CHECK(!c.ok() && !c.allSeen);
    CHECK(says(c, "object 42 (a curve, role operated) draws nothing"));
    CHECK(says(c, "role lot"));
    // As a lot line it is drawn.
    rq.steps[0].objects[1].role = "lot";
    c = checked(rq);
    CHECK(c.allSeen && c.ok());
}

// ① A red arrow on this step's red faces cannot be seen; on the ground, or black, it can.
TEST(diagram44g_check_red_on_red)
{
    auto mass = sbox(0, 0, 0, 20, 16, 12);
    // Across the front (south) face, a little in front of it.
    auto onFace = line(ON_3dPoint(3, -0.2, 6), ON_3dPoint(17, -0.2, 6));
    dn::DiagramRequest rq;
    rq.steps = {step({obj(mass, "operated", 1), obj(onFace, "arrow_red", 7)})};
    dn::DiagramCheck c = checked(rq);
    CHECK(!c.allSeen && says(c, "object 7 (a curve, role arrow_red) can hardly be seen") && says(c, "Red on red"));
    rq.steps[0].objects[1].role = "arrow";  // the black arrow stands out on red
    CHECK(checked(rq).allSeen);
    rq.steps[0].objects[1].role = "arrow_red";
    rq.steps[0].objects[1].geometry = line(ON_3dPoint(-12, -14, 0), ON_3dPoint(-2, -4, 0));  // on the white ground
    CHECK(checked(rq).allSeen);
    rq.steps[0].objects[0].role = "";  // a red arrow over a plain (white and grey) mass is seen
    rq.steps[0].objects[1].geometry = onFace;
    CHECK(checked(rq).allSeen);
}

// ① This step's object hidden inside another mass: covered, said with what covers it.
TEST(diagram44g_check_covered)
{
    dn::DiagramRequest rq;
    rq.steps = {step({obj(sbox(0, 0, 0, 30, 30, 30), "", 3), obj(sbox(10, 10, 10, 5, 5, 5), "operated", 9)})};
    dn::DiagramCheck c = checked(rq);
    CHECK(!c.allSeen && says(c, "object 9 (a solid, role operated) is covered") && says(c, "object 3"));
    // A person behind the block is a note, not a fault (the grammar leaves it out).
    dn::DiagramRequest r2;
    r2.steps = {step({obj(sbox(0, 0, 0, 30, 30, 30)), obj(std::make_shared<ON_Point>(ON_3dPoint(15, 45, 0)), "person", 11)})};
    c = checked(r2);
    CHECK(c.ok() && !c.notes.empty());
}

// ② The surroundings a step lighter: thinner, fainter lines.
TEST(diagram44g_context_lighter)
{
    const dn::DiagramStyle& st = dn::diagramStyle();
    CHECK(st.contextOpacity <= 0.45 + 1e-9);
    CHECK(st.line("context").width <= 0.55 + 1e-9);
    dn::DiagramRequest rq;
    rq.steps = {step({obj(sbox(0, 0, 0, 10, 10, 10)), obj(sbox(20, 0, 0, 10, 10, 6), "context")})};
    const dn::DiagramSheet sh = dn::buildDiagram(rq);
    int n = 0;
    for (const auto& it : sh.tiles[0].items)
        if (it.layer == "context" && it.kind == dn::DiagramItem::Kind::Polyline) {
            ++n;
            CHECK(it.strokeColor.r > 0xb4);  // lighter than the 55 % grey of 42D (#a2a5aa)
        }
    CHECK(n > 0);
}

// ③ A courtyard dug to the ground is not a press: its laid-open walls are this step's, no arrow. (The press itself needs
// the solid boolean the app installs with OCCT to find what was taken off: tests/occt/test_occt_diagram_44g.cpp.)
TEST(diagram44g_carve_is_not_press)
{
    dn::Document d2;
    const dn::ObjectId m2 = d2.add(*box(0, 0, 0, 60, 40, 18));
    const dn::FrameCheckpoint a = dn::board::checkpointNow(d2);
    auto cutter = box(20, 12, -1, 20, 16, 21);
    dn::BooleanResult r = dn::booleanSolids(*ON_Brep::Cast(d2.find(m2)->geometry.get()), *cutter, dn::BooleanOp::Difference, 1e-6);
    d2.remove(m2);
    if (!r.breps.empty()) d2.add(*r.breps.front());
    const dn::FrameCheckpoint b = dn::board::checkpointNow(d2);
    const auto g = dn::diagramStepsFromFrames({{"CARVE  挖庭院", "", &a, &b}}, 1e-6);
    CHECK(g.size() == 1 && roles(g[0], "arrow") == 0 && roles(g[0], "operated") >= 1 && roles(g[0], "removed") >= 1);
}

// ④ The site step: the lot pale red inside red dashes, its front side dimensioned, a north arrow; the checks pass.
TEST(diagram44g_site_step)
{
    dn::DiagramRequest rq;
    rq.metersPerUnit = 0.001;  // a millimetre model
    rq.steps = {step({obj(rect(0, 0, 60000, 40000), "lot", 5), obj(sbox(-30000, -25000, 0, 20000, 15000, 12000), "context"),
                      obj(sbox(70000, 0, 0, 20000, 30000, 18000), "context")}),
                step({obj(rect(0, 0, 60000, 40000), "lot", 5), obj(sbox(0, 0, 0, 60000, 40000, 18000), "operated", 6),
                      obj(sbox(-30000, -25000, 0, 20000, 15000, 12000), "context")})};
    const dn::DiagramSheet sh = dn::buildDiagram(rq);
    const dn::DiagramCheck c = dn::checkDiagram(sh, &rq);
    for (const auto& p : c.problems) std::printf("  problem: %s\n", p.c_str());
    CHECK(c.ok());
    const dn::DiagramColor red = dn::diagramStyle().color("op");
    auto has = [&](const dn::DiagramTile& t, auto pred) { return std::any_of(t.items.begin(), t.items.end(), pred); };
    const auto& t0 = sh.tiles[0];
    CHECK(has(t0, [&](const dn::DiagramItem& i) { return i.role == "lot" && i.fill && i.fillColor == red && i.fillOpacity > 0.2; }));
    CHECK(has(t0, [&](const dn::DiagramItem& i) { return i.role == "lot" && i.stroke && i.strokeColor == red && !i.dash.empty(); }));
    CHECK(has(t0, [&](const dn::DiagramItem& i) { return i.role == "dim"; }));
    CHECK(has(t0, [&](const dn::DiagramItem& i) { return i.kind == dn::DiagramItem::Kind::Text && (i.text == "60 m" || i.text == "40 m"); }));
    CHECK(has(t0, [&](const dn::DiagramItem& i) { return i.role == "north"; }));
    // With the mass on it, the lot is the dotted line again: no red lot, no dimension.
    const auto& t1 = sh.tiles[1];
    CHECK(!has(t1, [&](const dn::DiagramItem& i) { return i.role == "lot" && i.fill; }));
    CHECK(!has(t1, [&](const dn::DiagramItem& i) { return i.role == "dim"; }));
}

// ⑥ Sun hours on the ground hidden behind tall blocks in the set's axonometric: drawn in plan, said in the notes; asked
// for in axon, it stays so and the notes suggest the plan.
TEST(diagram44g_hours_in_plan_when_hidden)
{
    dn::AnalysisRequest rq;
    rq.masses = {obj(sbox(10, 10, 0, 12, 12, 60)), obj(sbox(40, 10, 0, 12, 12, 60)), obj(sbox(10, 40, 0, 12, 12, 60)), obj(sbox(40, 40, 0, 12, 12, 60))};
    rq.site = ON_BoundingBox(ON_3dPoint(0, 0, 0), ON_3dPoint(64, 64, 0));
    dn::AnalysisLayer l;
    l.type = "field";
    l.quantity = "hours";
    l.unit = "h";
    for (int i = 0; i <= 32; ++i)
        for (int j = 0; j <= 32; ++j) l.points.push_back(ON_3dPoint(i * 2.0, j * 2.0, 0)), l.values.push_back((i + j) % 9);
    dn::AnalysisSheet s;
    s.kind = "hours";
    s.layers = {l};
    rq.sheets = {s};
    dn::DiagramSheet sh = dn::buildAnalysisDiagram(rq);
    for (const auto& n : sh.notes) std::printf("  note: %s\n", n.c_str());
    CHECK(sh.tiles.size() == 1 && sh.tiles[0].plan);
    CHECK(std::any_of(sh.notes.begin(), sh.notes.end(), [](const std::string& n) { return n.find("drawn in plan") != std::string::npos; }));
    CHECK(dn::checkAnalysisDiagram(sh, rq).ok());
    rq.sheets[0].viewGiven = true;
    sh = dn::buildAnalysisDiagram(rq);
    CHECK(sh.tiles.size() == 1 && !sh.tiles[0].plan);
    CHECK(std::any_of(sh.notes.begin(), sh.notes.end(), [](const std::string& n) { return n.find("view=plan shows") != std::string::npos; }));
    // Low blocks hide little: the axonometric stays, nothing said.
    for (auto& m : rq.masses) m.geometry = sbox(m.geometry->BoundingBox().m_min.x, m.geometry->BoundingBox().m_min.y, 0, 12, 12, 3);
    rq.sheets[0].viewGiven = false;
    sh = dn::buildAnalysisDiagram(rq);
    CHECK(sh.tiles.size() == 1 && !sh.tiles[0].plan && sh.notes.empty());
}

// ⑨ Flip turns a clipping plane round: its normal the other way, its rectangle where it was.
TEST(diagram44g_flip_clipping_plane)
{
    ON_ClippingPlaneSurface cp;
    cp.m_plane = ON_Plane(ON_3dPoint(5, 0, 3), ON_3dVector(0, 1, 0));
    cp.SetExtents(0, ON_Interval(-10, 10));
    cp.SetExtents(1, ON_Interval(0, 8));
    cp.m_clipping_plane.m_plane = cp.m_plane;
    std::string why;
    auto g = dn::flipped(cp, why);
    const auto* f = g ? ON_ClippingPlaneSurface::Cast(g.get()) : nullptr;
    CHECK(f != nullptr);
    if (!f) return;
    CHECK((f->m_clipping_plane.m_plane.zaxis + cp.m_clipping_plane.m_plane.zaxis).Length() < 1e-9);
    const ON_BoundingBox a = cp.BoundingBox(), b = f->BoundingBox();
    CHECK(a.m_min.DistanceTo(b.m_min) < 1e-9 && a.m_max.DistanceTo(b.m_max) < 1e-9);
}

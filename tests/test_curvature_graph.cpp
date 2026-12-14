// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// CurvatureGraph and CurvatureGraphOff (docs/commands/curvature_graph.md, section 5).
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/CurvatureGraph.h"
#include "core/Document.h"
#include "core/MatchSrf.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId last() const { return doc.objects().back().id; }
    const ON_Geometry& geometry(dn::ObjectId id) const { return *doc.find(id)->geometry; }
    bool saidText(const char* t) const { return said.find(t) != std::string::npos; }
};
std::unique_ptr<ON_Brep> wave(double x0, int nu, int nv, double amp, double phase)
{
    auto* s = new ON_NurbsSurface(3, false, 4, 4, nu, nv);
    s->MakeClampedUniformKnotVector(0, 1.0);
    s->MakeClampedUniformKnotVector(1, 1.0);
    for (int i = 0; i < nu; ++i)
        for (int j = 0; j < nv; ++j) s->SetCV(i, j, P(x0 + i * 2.0, 2.0 * j, amp * std::sin(0.8 * i + 0.9 * j + phase)));
    auto b = std::make_unique<ON_Brep>();
    ON_Surface* made = s;
    b->Create(made);
    return b;
}
int edgeAtX(const ON_Brep& b, double x)
{
    for (int i = 0; i < b.m_E.Count(); ++i)
        if (std::abs(b.m_E[i].PointAtStart().x - x) < 1e-6 && std::abs(b.m_E[i].PointAtEnd().x - x) < 1e-6) return i;
    return -1;
}
int teeth(const dn::CombSet& c)
{
    int n = 0;
    for (const auto& r : c.runs) n += int(r.at.size());
    return n;
}
}  // namespace

TEST(curvgraph_1_circle_has_even_teeth_pointing_out)
{
    Session s;
    s.type({"Circle", "0,0", "10"});
    const auto combs = dn::curvatureCombs(s.geometry(s.last()), {});
    CHECK(combs.runs.size() == 1 && teeth(combs) >= 16);
    bool even = true, out = true;
    for (size_t i = 0; i < combs.runs[0].at.size(); ++i) {
        even = even && std::abs(combs.runs[0].tooth[i].Length() - 0.1) < 1e-6;
        out = out && ON_3dVector(combs.runs[0].at[i]) * combs.runs[0].tooth[i] > 0;
    }
    CHECK(even && out);
    s.doc.setSelection({s.last()});
    s.type({"CurvatureGraph"});
    CHECK(s.doc.curvatureGraph(s.last()) && s.doc.curvatureGraphFactor() > 0 && s.doc.selected().empty());
    // The tall teeth are 10% of the object's size.
    const double diag = s.geometry(s.last()).BoundingBox().Diagonal().Length();
    CHECK(std::abs(s.doc.curvatureGraphFactor() * 0.1 - 0.10 * diag) < 1e-6);
}

TEST(curvgraph_2_straight_has_no_comb)
{
    CHECK(dn::curvatureCombs(ON_LineCurve(P(0, 0), P(10, 3)), {}).runs.empty());
    ON_3dPointArray pts;
    pts.Append(P(0, 0));
    pts.Append(P(5, 0));
    pts.Append(P(5, 5));
    CHECK(dn::curvatureCombs(ON_PolylineCurve(pts), {}).runs.empty());
}

TEST(curvgraph_3_inflection_changes_side)
{
    ON_NurbsCurve c(3, false, 4, 4);
    c.MakeClampedUniformKnotVector(1.0);
    c.SetCV(0, P(0, 0));
    c.SetCV(1, P(5, 10));
    c.SetCV(2, P(10, -10));
    c.SetCV(3, P(15, 0));
    const auto combs = dn::curvatureCombs(c, {});
    CHECK(combs.runs.size() == 1);
    bool up = false, down = false;
    double shortest = 1e9;
    for (const auto& t : combs.runs[0].tooth) {
        up = up || t.y > 1e-3;
        down = down || t.y < -1e-3;
        shortest = std::min(shortest, t.Length());
    }
    CHECK(up && down && shortest < 5e-3);
}

TEST(curvgraph_4_a_jump_in_curvature_stays_a_jump)
{
    ON_PolyCurve poly;
    poly.Append(new ON_LineCurve(P(-10, 0), P(0, 0)));
    poly.Append(new ON_ArcCurve(ON_Arc(ON_Circle(ON_Plane(P(0, 5), ON_3dVector(1, 0, 0), ON_3dVector(0, 1, 0)), 5.0), ON_Interval(-ON_PI / 2, 0))));
    const auto combs = dn::curvatureCombs(poly, {});
    CHECK(combs.runs.size() == 1);
    bool jump = false;
    const auto& r = combs.runs[0];
    for (size_t i = 0; i + 1 < r.at.size(); ++i)
        jump = jump || (r.at[i].DistanceTo(r.at[i + 1]) < 1e-9 && r.tooth[i].Length() < 1e-9 && std::abs(r.tooth[i + 1].Length() - 0.2) < 1e-6);
    CHECK(jump);
}

TEST(curvgraph_5_density_scales_the_teeth)
{
    ON_NurbsCurve c(3, false, 4, 7);
    c.MakeClampedUniformKnotVector(1.0);
    for (int i = 0; i < 7; ++i) c.SetCV(i, P(i * 3.0, i % 2 ? 4 : -2));
    dn::CombOptions a, b;
    a.density = 1;
    b.density = 4;
    CHECK(teeth(dn::curvatureCombs(c, a)) == 4 * 9);
    CHECK(teeth(dn::curvatureCombs(c, b)) == 4 * 33);
}

TEST(curvgraph_5b_the_tip_line_stays_smooth_with_few_teeth)
{
    // A tight bend: the curvature peaks over a small part of a span.
    ON_NurbsCurve c(3, false, 4, 7);
    c.MakeClampedUniformKnotVector(1.0);
    const ON_3dPoint pts[7] = {P(0, 0), P(20, 0), P(30, 0.5), P(31, 1), P(31.5, 11), P(32, 30), P(32, 50)};
    for (int i = 0; i < 7; ++i) c.SetCV(i, pts[i]);
    dn::CombOptions least;
    least.density = 1;
    const auto combs = dn::curvatureCombs(c, least);
    CHECK(combs.runs.size() == 1);
    const auto& r = combs.runs[0];
    CHECK(r.lineAt.size() > r.at.size());
    double tall = 0;
    for (const auto& t : r.tooth) tall = std::max(tall, t.Length());
    const double f = 0.1 * c.BoundingBox().Diagonal().Length() / tall;
    double worst = 0;
    for (size_t i = 1; i + 1 < r.lineAt.size(); ++i) {
        ON_3dVector a = (r.lineAt[i] + f * r.lineTooth[i]) - (r.lineAt[i - 1] + f * r.lineTooth[i - 1]);
        ON_3dVector b = (r.lineAt[i + 1] + f * r.lineTooth[i + 1]) - (r.lineAt[i] + f * r.lineTooth[i]);
        if (!a.Unitize() || !b.Unitize()) continue;
        worst = std::max(worst, std::acos(std::min(1.0, a * b)) * 180 / ON_PI);
    }
    CHECK(worst < 15);
}

TEST(curvgraph_6_one_factor_for_all_objects)
{
    Session s;
    s.type({"Circle", "0,0", "10"});
    const auto a = s.last();
    s.type({"Circle", "30,0", "5"});
    const auto b = s.last();
    s.doc.setSelection({a, b});
    s.type({"CurvatureGraph"});
    const double f = s.doc.curvatureGraphFactor();
    CHECK(f > 0);
    CHECK(std::abs(dn::curvatureCombs(s.geometry(b), {}).runs[0].tooth[0].Length() - 0.2) < 1e-6);
    // Another object later: the teeth already shown keep their height.
    s.type({"Circle", "60,0", "1"});
    s.doc.setSelection({s.last()});
    s.type({"CurvatureGraph"});
    CHECK(s.doc.curvatureGraphFactor() == f && s.doc.objectsWithCurvatureGraph().size() == 3);
    // After everything is off the next graph works out its own.
    s.type({"CurvatureGraphOff"});
    CHECK(s.doc.objectsWithCurvatureGraph().empty() && s.doc.curvatureGraphFactor() == 0);
}

TEST(curvgraph_7_options_update_and_stay)
{
    Session s;
    s.type({"Circle", "0,0", "10"});
    const auto a = s.last();
    s.doc.clearSelection();
    s.type({"CurvatureGraph"});
    CHECK(s.run.active() && s.run.prompt().selectObjects && s.run.prompt().options.size() == 4);
    s.type({"Scale", "abc"});
    CHECK(s.saidText("above 0") && s.doc.curvatureGraphStyle().scale == 100);
    s.type({"250", "Density", "11"});
    CHECK(s.saidText("1 to 10") && s.doc.curvatureGraphStyle().scale == 250);
    s.type({"5", "Hair", "Surface"});
    CHECK(s.doc.curvatureGraphStyle().density == 5 && !s.doc.curvatureGraphStyle().hair && s.doc.curvatureGraphStyle().surface == 1);
    CHECK(s.run.prompt().options[0].value == "250" && s.run.prompt().options[2].value == "No" && s.run.prompt().options[3].value == "U");
    s.doc.setSelection({a});
    s.type({""});
    CHECK(s.doc.curvatureGraph(a) && !s.run.active());
    // Only changing an option while a graph is on.
    s.doc.clearSelection();
    s.type({"CurvatureGraph", "Scale", "50", ""});
    CHECK(!s.run.active() && s.doc.curvatureGraphStyle().scale == 50 && s.doc.curvatureGraph(a));
}

TEST(curvgraph_8_sphere_and_cylinder)
{
    Session s;
    s.type({"Sphere", "0,0,0", "5"});
    const auto sphere = dn::curvatureCombs(s.geometry(s.last()), {});
    CHECK(!sphere.runs.empty());
    bool even = true;
    for (const auto& r : sphere.runs)
        for (const auto& t : r.tooth) even = even && std::abs(t.Length() - 0.2) < 1e-4;
    CHECK(even);
    s.type({"Cylinder", "0,0,0", "5", "10"});
    const auto cyl = dn::curvatureCombs(s.geometry(s.last()), {});
    CHECK(!cyl.runs.empty());
    bool around = true;
    for (const auto& r : cyl.runs) {
        // A planar cap's edges are arcs too; every comb here is a circle, none runs along the axis.
        const double z = r.at.front().z;
        for (size_t i = 0; i < r.at.size(); ++i) around = around && std::abs(r.at[i].z - z) < 1e-9 && std::abs(r.tooth[i].Length() - 0.2) < 1e-4;
    }
    CHECK(around);
}

TEST(curvgraph_9_lines_on_surfaces)
{
    const auto w = wave(0, 7, 6, 1.0, 0.3);
    dn::CombOptions both, u, v;
    u.surface = 1;
    v.surface = 2;
    const auto bothC = dn::curvatureCombs(*w, both), uC = dn::curvatureCombs(*w, u), vC = dn::curvatureCombs(*w, v);
    CHECK(int(bothC.runs.size()) == int(uC.runs.size() + vC.runs.size()));
    CHECK(uC.lines == 6 - 3 + 1 && vC.lines == 7 - 3 + 1);
    // U lines run across x: y stays on each.
    bool straight = true;
    for (const auto& r : uC.runs)
        for (const auto& p : r.at) straight = straight && std::abs(p.y - r.at.front().y) < 2.0;
    CHECK(straight);
    const auto dense = wave(0, 40, 40, 1.0, 0.3);
    const auto thin = dn::curvatureCombs(*dense, both);
    CHECK(thin.lines > dn::kMaxCombLinesPerObject && thin.linesShown == dn::kMaxCombLinesPerObject);
}

TEST(curvgraph_10_a_matched_seam_has_the_same_height)
{
    const auto target = wave(11, 7, 6, 0.8, 0.5);
    const auto srf = wave(0, 6, 6, 0.3, 2.0);
    int added = -1;
    std::string why;
    auto m = dn::matchSurface(*srf, edgeAtX(*srf, 10), *target, edgeAtX(*target, 11), dn::Continuity::Curvature, 0.001, added, why);
    CHECK(m != nullptr);
    if (!m) return;
    dn::CombOptions u;
    u.surface = 1;
    const auto a = dn::curvatureCombs(*m, u), b = dn::curvatureCombs(*target, u);
    int met = 0;
    bool same = true;
    for (const auto& ra : a.runs)
        for (const auto& rb : b.runs)
            if (ra.at.back().DistanceTo(rb.at.front()) < 1e-6) {
                ++met;
                same = same && std::abs(ra.tooth.back().Length() - rb.tooth.front().Length()) < 1e-6;
            }
    CHECK(met >= 3 && same);
}

TEST(curvgraph_11_trimmed_surfaces_stay_inside)
{
    Session s;
    s.type({"Sphere", "0,0,0", "5"});
    const auto ball = s.last();
    s.type({"Box", "0,-10", "10,10", "20"});
    const auto box = s.last();
    s.doc.clearSelection();
    s.type({"BooleanDifference"});
    s.doc.setSelection({ball});
    s.type({""});
    s.doc.setSelection({box});
    s.type({""});
    CHECK(!s.run.active());
    const auto combs = dn::curvatureCombs(*s.doc.objects().back().geometry, {});
    CHECK(!combs.runs.empty());
    bool outside = false;
    for (const auto& r : combs.runs)
        for (const auto& p : r.at) outside = outside || (p.x > 0.05 && p.z > 0.05);
    CHECK(!outside);
}

TEST(curvgraph_12_13_follows_changes_and_leaves_nothing)
{
    Session s;
    s.type({"Circle", "0,0", "10"});
    const auto a = s.last();
    s.doc.setSelection({a});
    s.type({"CurvatureGraph"});
    const auto before = dn::cachedCombs(s.doc.find(a)->geometry, {});
    s.doc.setSelection({a});
    s.type({"Move", "0,0", "5,0"});
    CHECK(s.doc.curvatureGraph(a));
    const auto after = dn::cachedCombs(s.doc.find(a)->geometry, {});
    CHECK(std::abs(after->runs[0].at[0].x - before->runs[0].at[0].x - 5) < 1e-9);
    s.doc.setSelection({a});
    s.type({"Delete"});
    CHECK(s.doc.objectsWithCurvatureGraph().empty());
}

TEST(curvgraph_14_16_skips_and_records_nothing)
{
    Session s;
    s.type({"Point", "1,1"});
    const auto pt = s.last();
    s.type({"Sphere", "0,0,0", "5"});
    const auto ball = s.last();
    s.doc.setSelection({pt, ball});
    s.type({"CurvatureGraph"});
    CHECK(s.doc.curvatureGraph(ball) && !s.doc.curvatureGraph(pt) && s.saidText("1 object skipped"));
    const size_t n = s.doc.objects().size();
    s.type({"CurvatureGraphOff", "Undo"});  // takes back the sphere: the graph left no step of its own
    CHECK(s.doc.objects().size() == n - 1);
}

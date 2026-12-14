// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ExtrudeCrv and surfaces (docs/commands/extrude_crv.md, section 7).
#include <cmath>
#include <filesystem>
#include <string>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/File3dm.h"
#include "core/Picking.h"
#include "core/Snap.h"
#include "core/SurfaceTools.h"
#include "core/ToolsFiles.h"
#include "testing.h"

namespace {
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;  // the last history line
    Session() { run.onMessage([this](const std::string& m) { said = m; }); }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId add(const ON_Geometry& g) { return doc.add(g); }
    const ON_Brep* brep() const
    {
        for (auto it = doc.objects().rbegin(); it != doc.objects().rend(); ++it)
            if (const auto* b = ON_Brep::Cast(it->geometry.get())) return b;
        return nullptr;
    }
    void extrude(dn::ObjectId curve, std::initializer_list<const char*> then)
    {
        doc.setSelection({curve});
        type({"ExtrudeCrv"});
        type(then);
    }
};
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double e = 1e-9) { return a.DistanceTo(b) <= e; }
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
int nakedEdges(const ON_Brep& b)
{
    int n = 0;
    for (int i = 0; i < b.m_E.Count(); ++i) n += b.m_E[i].m_ti.Count() == 1 ? 1 : 0;
    return n;
}
bool hasVertex(const ON_Brep& b, const ON_3dPoint& p)
{
    for (int i = 0; i < b.m_V.Count(); ++i)
        if (near(b.m_V[i].point, p)) return true;
    return false;
}
const dn::Projector front = [](const ON_3dPoint& p) { return ON_2dPoint(100 + 10 * p.x, 100 - 10 * p.z); };
}  // namespace

TEST(extrude_1_line_into_a_plane)
{
    Session s;
    const auto l = s.add(ON_LineCurve(P(0, 0), P(10, 0)));
    s.extrude(l, {"5"});
    CHECK(!s.run.active());
    const auto* b = s.brep();
    CHECK(b && b->IsValid() && b->m_F.Count() == 1 && !b->IsSolid());
    CHECK(b && hasVertex(*b, P(0, 0)) && hasVertex(*b, P(10, 0)) && hasVertex(*b, P(10, 0, 5)) && hasVertex(*b, P(0, 0, 5)));
    CHECK(s.doc.find(l) != nullptr);  // the curve stays
}

TEST(extrude_2_circle_into_a_cylinder)
{
    Session s;
    const auto c = s.add(ON_ArcCurve(ON_Circle(P(0, 0), 5)));
    s.extrude(c, {"10"});
    const auto* b = s.brep();
    CHECK(b && b->IsValid() && b->m_F.Count() == 1);
    const ON_Surface* srf = b ? b->m_F[0].SurfaceOf() : nullptr;
    // Sections at several heights are circles of radius 5 round the z axis.
    for (int i = 0; srf && i <= 20; ++i)
        for (int k = 0; k <= 4; ++k) {
            const ON_Interval du = srf->Domain(0), dv = srf->Domain(1);
            const ON_3dPoint p = srf->PointAt(du.ParameterAt(i / 20.0), dv.ParameterAt(k / 4.0));
            CHECK(std::abs(std::hypot(p.x, p.y) - 5) < 1e-9 && p.z > -1e-9 && p.z < 10 + 1e-9);
        }
}

TEST(extrude_3_rectangle_into_an_open_polysurface)
{
    Session s;
    s.type({"Rectangle", "0,0", "10,6"});
    s.extrude(s.doc.objects().back().id, {"3"});
    const auto* b = s.brep();
    CHECK(b && b->IsValid() && b->m_F.Count() == 4 && b->m_E.Count() == 12 && !b->IsSolid());
    CHECK(b && nakedEdges(*b) == 8);  // the four upright edges are shared; top and bottom are open
}

TEST(extrude_4_rectangle_into_a_solid)
{
    Session s;
    s.type({"Rectangle", "0,0", "10,6"});
    s.extrude(s.doc.objects().back().id, {"Solid", "3"});
    const auto* b = s.brep();
    CHECK(b && b->IsValid() && b->m_F.Count() == 6 && b->IsSolid() && nakedEdges(*b) == 0);
    CHECK(b && b->SolidOrientation() == 1);  // normals point out
    CHECK(b && hasVertex(*b, P(10, 6, 3)));
}

TEST(extrude_5_non_planar_closed_curve_stays_open)
{
    Session s;
    const auto c = s.add(*dn::curveFromControlPoints({P(0, 0), P(10, 0, 3), P(10, 10), P(0, 10, 3)}, 3, true));
    s.extrude(c, {"Solid", "5"});
    const auto* b = s.brep();
    CHECK(b && b->IsValid() && !b->IsSolid());
}

TEST(extrude_6_negative_and_both_sides)
{
    Session s;
    const auto l = s.add(ON_LineCurve(P(0, 0), P(10, 0)));
    s.extrude(l, {"-5"});
    const auto* b = s.brep();
    CHECK(b && hasVertex(*b, P(0, 0, -5)));
    const auto l2 = s.add(ON_LineCurve(P(0, 20), P(10, 20)));
    s.extrude(l2, {"BothSides", "5"});
    b = s.brep();
    CHECK(b && hasVertex(*b, P(0, 20, -5)) && hasVertex(*b, P(10, 20, 5)));
}

TEST(extrude_7_direction)
{
    Session s;
    const auto l = s.add(ON_LineCurve(P(0, 0), P(10, 0)));
    s.extrude(l, {"Direction", "0,0,0", "0,1,1", "2"});
    const double h = 2 / std::sqrt(2.0);
    CHECK(s.brep() && hasVertex(*s.brep(), P(0, h, h)));
}

TEST(extrude_8_free_form_section)
{
    Session s;
    const auto curve = dn::curveFromControlPoints({P(0, 0), P(4, 8), P(8, -6), P(12, 3)}, 3, false);
    const auto c = s.add(*curve);
    s.extrude(c, {"7"});
    const auto* b = s.brep();
    CHECK(b && b->m_F.Count() == 1);
    // Every edge at z = 0 lies on the curve.
    for (int i = 0; b && i < b->m_E.Count(); ++i) {
        const ON_BrepEdge& e = b->m_E[i];
        const ON_3dPoint m = e.PointAt(e.Domain().Mid());
        if (std::abs(m.z) < 1e-9) {
            const double t = dn::closestParameter(*curve, m);
            CHECK(curve->PointAt(t).DistanceTo(m) < 1e-9);
        }
    }
}

TEST(extrude_9_preview_follows_a_height)
{
    Session s;
    const auto l = s.add(ON_LineCurve(P(0, 0), P(10, 0)));
    s.doc.setSelection({l});
    s.type({"ExtrudeCrv"});
    CHECK(s.run.prompt().constrainTo.has_value());
    const auto pv = s.run.preview(P(0, 0, 4));
    CHECK(!pv.shapes.empty() && pv.readout == "4.00 mm");
    s.run.input(dn::Input::picked(P(0, 0, 4)));
    CHECK(s.brep() && hasVertex(*s.brep(), P(10, 0, 4)));
}

TEST(extrude_10_picking_and_box_selection)
{
    Session s;
    const auto l = s.add(ON_LineCurve(P(0, 0), P(10, 0)));
    s.extrude(l, {"5"});
    const dn::ObjectId sid = s.doc.objects().back().id;
    s.doc.remove(l);
    CHECK(dn::pickNearest(s.doc, front, front(P(10, 0, 2.5)) + ON_2dVector(3, 0), 6) == sid);  // on an edge
    CHECK(dn::pickInRect(s.doc, front, front(P(-1, 0, -1)), front(P(11, 0, 6)), false).size() == 1);
    CHECK(dn::pickInRect(s.doc, front, front(P(-1, 0, -1)), front(P(5, 0, 6)), false).empty());
    CHECK(dn::pickInRect(s.doc, front, front(P(-1, 0, -1)), front(P(5, 0, 6)), true).size() == 1);
}

TEST(extrude_11_snaps_on_edges)
{
    Session s;
    const auto l = s.add(ON_LineCurve(P(0, 0), P(10, 0)));
    s.extrude(l, {"5"});
    s.doc.remove(l);
    dn::SnapSettings st;
    st.on = {dn::SnapKind::End, dn::SnapKind::Mid};
    auto r = dn::findSnap(s.doc, front, front(P(10, 0, 5)) + ON_2dVector(2, 1), st);
    CHECK(r.kind == dn::SnapKind::End && near(r.point, P(10, 0, 5)));
    r = dn::findSnap(s.doc, front, front(P(5, 0, 5)) + ON_2dVector(1, 2), st);
    CHECK(r.kind == dn::SnapKind::Mid && near(r.point, P(5, 0, 5)));
}

TEST(extrude_12_move_copy_delete_undo)
{
    Session s;
    const auto l = s.add(ON_LineCurve(P(0, 0), P(10, 0)));
    s.extrude(l, {"5"});
    const dn::ObjectId sid = s.doc.objects().back().id;
    s.doc.setSelection({sid});
    s.type({"Move", "0,0", "0,3"});
    CHECK(hasVertex(*s.brep(), P(10, 3, 5)));
    s.type({"Rotate", "0,0", "90"});
    CHECK(s.brep()->IsValid());
    s.type({"Undo", "Undo"});
    CHECK(hasVertex(*s.brep(), P(10, 0, 5)));
    s.doc.setSelection({sid});
    s.type({"Delete"});
    CHECK(!s.brep());
    s.type({"Undo"});
    CHECK(s.brep());
}

TEST(extrude_13_saved_and_reopened)
{
    Session s;
    s.type({"Rectangle", "0,0", "10,6", "Circle", "20,0", "5"});
    const auto r = s.doc.objects()[0].id, c = s.doc.objects()[1].id;
    s.extrude(r, {"3"});
    s.extrude(c, {"Solid", "10"});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_extrude.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    int breps = 0, solids = 0;
    for (const auto& o : back.objects())
        if (const auto* b = ON_Brep::Cast(o.geometry.get())) {
            ++breps;
            solids += b->IsSolid() ? 1 : 0;
            CHECK(b->IsValid());
        }
    CHECK(breps == 2 && solids == 1);
    std::filesystem::remove(path);
}

#include "core/SurfaceTools.h"

TEST(extrude_solid_nested_curves_make_holes)
{
    // A 20 x 20 square with a circle (r 4) inside, and a separate 4 x 4 square beside it, Solid = Yes:
    // a block with a round hole through it, and a small block (user's suggestion).
    Session s;
    ON_Polyline big, small;
    for (const auto& p : {ON_3dPoint(-10, -10, 0), ON_3dPoint(10, -10, 0), ON_3dPoint(10, 10, 0), ON_3dPoint(-10, 10, 0),
                          ON_3dPoint(-10, -10, 0)})
        big.Append(p);
    for (const auto& p : {ON_3dPoint(20, 0, 0), ON_3dPoint(24, 0, 0), ON_3dPoint(24, 4, 0), ON_3dPoint(20, 4, 0), ON_3dPoint(20, 0, 0)})
        small.Append(p);
    const auto a = s.add(ON_PolylineCurve(big)), b = s.add(ON_ArcCurve(ON_Circle(ON_3dPoint(0, 0, 0), 4))),
               c = s.add(ON_PolylineCurve(small));
    s.doc.setSelection({a, b, c});
    s.type({"ExtrudeCrv", "Solid", "10"});
    std::vector<const ON_Brep*> made;
    for (const auto& o : s.doc.objects())
        if (const auto* br = ON_Brep::Cast(o.geometry.get())) made.push_back(br);
    CHECK(made.size() == 2);
    double holed = 0, block = 0;
    for (const ON_Brep* br : made) {
        CHECK(br->IsValid() && br->IsSolid());
        const double v = dn::meshVolume(*br);
        (v > 1000 ? holed : block) = v;
    }
    CHECK(std::abs(holed - (4000 - ON_PI * 16 * 10)) < 0.005 * holed && std::abs(block - 160) < 1e-6);

    // Both sides: the same block, centred on the curves.
    Session t;
    const auto ta = t.add(ON_PolylineCurve(big)), tb = t.add(ON_ArcCurve(ON_Circle(ON_3dPoint(0, 0, 0), 4)));
    t.doc.setSelection({ta, tb});
    t.type({"ExtrudeCrv", "Solid", "BothSides", "5"});
    const ON_Brep* br = nullptr;
    for (const auto& o : t.doc.objects())
        if (const auto* x = ON_Brep::Cast(o.geometry.get())) br = x;
    CHECK(br && br->IsSolid() && std::abs(br->BoundingBox().m_min.z + 5) < 1e-9 && std::abs(br->BoundingBox().m_max.z - 5) < 1e-9);
    CHECK(br && std::abs(dn::meshVolume(*br) - (4000 - ON_PI * 16 * 10)) < 0.005 * 3500);

    // Solid = No is unchanged: each curve makes its own open surface.
    Session u;
    const auto ua = u.add(ON_PolylineCurve(big)), ub = u.add(ON_ArcCurve(ON_Circle(ON_3dPoint(0, 0, 0), 4)));
    u.doc.setSelection({ua, ub});
    u.type({"ExtrudeCrv", "10"});
    int open = 0;
    for (const auto& o : u.doc.objects())
        if (const auto* x = ON_Brep::Cast(o.geometry.get()); x && !x->IsSolid()) ++open;
    CHECK(open == 2);
}

// Batch 28B (docs/commands/mcp_ai_followups.md, rows 9 and 10).
TEST(extrude_28b_says_what_was_made)
{
    Session s;
    s.type({"Rectangle", "0,0", "10,6"});
    s.extrude(s.doc.objects().back().id, {"Solid=Yes", "10"});
    CHECK(!s.run.active() && s.said.rfind("1 solid made.", 0) == 0);
    Session t;
    t.type({"Rectangle", "0,0", "10,6"});
    t.extrude(t.doc.objects().back().id, {"Solid=No", "3"});
    CHECK(t.said.rfind("1 polysurface made.", 0) == 0);
    Session u;
    u.extrude(u.add(ON_LineCurve(P(0, 0), P(10, 0))), {"5"});
    CHECK(u.said.rfind("1 surface made.", 0) == 0);
    // Several kinds at once.
    Session v;
    const auto a = v.add(ON_LineCurve(P(0, 0), P(10, 0)));
    v.type({"Rectangle", "20,0", "30,6"});
    const auto r = v.doc.objects().back().id;
    v.doc.setSelection({a, r});
    v.type({"ExtrudeCrv", "Solid=Yes", "4"});
    CHECK(v.said.rfind("1 solid and 1 surface made.", 0) == 0);
    std::vector<const ON_Brep*> none;
    CHECK(dn::brepsMadeText(none) == "Nothing made.");
}

TEST(extrude_28b_upright_profile_makes_nothing)
{
    // Card 39B2: a profile standing in the XZ plane, the construction plane Top's normal running along it: extruded
    // along its own plane's normal (0,1,0) by the typed distance, and the prompt said so. Before, nothing was made and
    // the command asked again (batch 28B's message), which AI clients took for the distance not being read.
    auto profile = [] {
        ON_Polyline pl;
        for (const auto& p : {P(0, 0, 0), P(10, 0, 0), P(10, 0, 4), P(0, 0, 4), P(0, 0, 0)}) pl.Append(p);
        return ON_PolylineCurve(pl);
    };
    for (const char* solid : {"Solid=No", "Solid=Yes"}) {
        Session s;
        const auto c = s.add(profile());
        s.doc.setSelection({c});
        s.type({"ExtrudeCrv"});
        CHECK(s.run.active() && s.said.find("extruded along its own plane's normal 0,1,0") != std::string::npos);
        s.type({solid, "10"});
        CHECK(!s.run.active() && s.brep() && s.brep()->IsValid() && hasVertex(*s.brep(), P(10, 10, 4)));
        CHECK(s.said.rfind(std::string(solid) == "Solid=Yes" ? "1 solid made." : "1 polysurface made.", 0) == 0);
        // A direction given in the profile's plane still makes nothing, and the message gives the Direction form.
        Session d;
        const auto e = d.add(profile());
        d.extrude(e, {solid, "Direction", "0,0,0", "0,0,1", "10"});
        CHECK(d.run.active() && d.brep() == nullptr && d.doc.objects().size() == 1);
        CHECK(d.said.find("lies in the curve's plane") != std::string::npos);
        const std::string hint = std::string(solid) == "Solid=Yes" ? "ExtrudeCrv Solid=Yes Direction 0,0,0 0,1,0 10"
                                                                  : "ExtrudeCrv Direction 0,0,0 0,1,0 10";
        CHECK(d.said.find(hint) != std::string::npos);
        d.type({"Direction", "0,0,0", "0,1,0", "6"});
        CHECK(!d.run.active() && d.brep() && d.brep()->IsValid() && hasVertex(*d.brep(), P(10, 6, 4)));
    }
    // A negative distance goes the other way.
    Session n;
    n.extrude(n.add(profile()), {"Solid=Yes", "-3"});
    CHECK(!n.run.active() && n.brep() && n.brep()->IsSolid() && hasVertex(*n.brep(), P(10, -3, 4)));
    // A straight line is not refused (any direction off the line makes a surface), nor a flat curve extruded off its plane.
    Session t;
    t.extrude(t.add(ON_LineCurve(P(0, 0, 0), P(10, 0, 0))), {"Direction", "0,0,0", "1,1,0", "5"});
    CHECK(!t.run.active() && t.brep());
    // With another curve that can be extruded: that one is made, the message says why the other was not.
    Session u;
    const auto c = u.add(profile());
    const auto circle = u.add(ON_ArcCurve(ON_Circle(P(30, 0), 3)));
    u.doc.setSelection({c, circle});
    u.type({"ExtrudeCrv", "Solid=No", "5"});
    CHECK(!u.run.active() && u.doc.objects().size() == 3);
    CHECK(u.said.rfind("1 surface made.", 0) == 0 && u.said.find("lies in the curve's plane") != std::string::npos);
}

TEST(extrude_28b_hint_runs_as_given)
{
    // The line the message gives, run as a new command on the still selected profile, makes the solid.
    Session s;
    ON_Polyline pl;
    for (const auto& p : {P(0, 0, 0), P(10, 0, 0), P(10, 0, 4), P(0, 0, 4), P(0, 0, 0)}) pl.Append(p);
    const auto c = s.add(ON_PolylineCurve(pl));
    s.extrude(c, {"Solid=Yes", "Direction", "0,0,0", "0,0,1", "10"});  // along its plane: nothing made, the hint given
    CHECK(s.run.active());
    s.run.input(dn::Input::escape());
    s.doc.setSelection({c});
    dn::CommandFilePlayer player{s.run};  // as run_command plays a line
    s.run.onFinished([&](const std::string&) { player.commandEnded(true); });
    player.play(dn::commandFileLines("ExtrudeCrv Solid=Yes Direction 0,0,0 0,1,0 10"), "test");
    CHECK(!s.run.active() && s.brep() && s.brep()->IsSolid() && s.said.rfind("1 solid made.", 0) == 0);
}

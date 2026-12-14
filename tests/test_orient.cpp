// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Orient, Orient3Pt and Scale1D (docs/commands/orient_scale1d.md, section 5).
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/ControlPoints.h"
#include "core/Document.h"
#include "core/Measure.h"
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
    const ON_Brep* brep(dn::ObjectId id) const { return ON_Brep::Cast(doc.find(id)->geometry.get()); }
    dn::ObjectId box()
    {
        type({"Box", "0,0", "10,4", "2"});
        return last();
    }
    bool saidText(const char* t) const { return said.find(t) != std::string::npos; }
};
bool near(double a, double b, double tol = 1e-6) { return std::abs(a - b) <= tol; }
double volumeOf(const ON_Brep& b) { return dn::brepVolume(b).value; }
// The nearest vertex of a brep to a point.
double toVertex(const ON_Brep& b, const ON_3dPoint& p)
{
    double best = 1e300;
    for (int i = 0; i < b.m_V.Count(); ++i) best = std::min(best, b.m_V[i].point.DistanceTo(p));
    return best;
}
}  // namespace

TEST(orient_1_two_points_to_two_points)
{
    Session s;
    const auto id = s.box();
    s.doc.setSelection({id});
    s.type({"Orient", "0,0,0", "10,0,0", "20,20,5", "20,30,5"});
    CHECK(!s.run.active());
    const auto* b = s.brep(id);
    CHECK(toVertex(*b, P(20, 20, 5)) < 1e-9 && toVertex(*b, P(20, 30, 5)) < 1e-9);
    CHECK(near(volumeOf(*b), 80) && b->IsValid());
}

TEST(orient_2_scale)
{
    Session s;
    const auto id = s.box();
    s.doc.setSelection({id});
    s.type({"Orient", "Scale", "0,0,0", "10,0,0", "20,20,5", "20,40,5"});
    const auto* b = s.brep(id);
    CHECK(toVertex(*b, P(20, 20, 5)) < 1e-9 && toVertex(*b, P(20, 40, 5)) < 1e-9);
    CHECK(near(volumeOf(*b), 80 * 8));
}

TEST(orient_3_opposite_direction)
{
    Session s;
    const auto id = s.box();
    s.doc.setSelection({id});
    s.type({"Orient", "0,0,0", "10,0,0", "0,0,0", "-10,0,0"});
    const auto* b = s.brep(id);
    CHECK(toVertex(*b, P(-10, 0, 0)) < 1e-9 && near(volumeOf(*b), 80) && b->IsValid());
}

TEST(orient_4_three_dimensional_direction)
{
    Session s;
    const auto id = s.doc.add(ON_LineCurve(P(1, 2, 3), P(4, 2, 7)));
    s.doc.setSelection({id});
    s.type({"Orient", "1,2,3", "4,2,7", "10,0,0", "13,4,12"});
    const auto* l = ON_LineCurve::Cast(s.doc.find(id)->geometry.get());
    CHECK(l && l->m_line.from.DistanceTo(P(10, 0, 0)) < 1e-9);
    ON_3dVector want(3, 4, 12);
    want.Unitize();
    CHECK(l && (l->m_line.to - l->m_line.from).Length() - 5 < 1e-9 && ((l->m_line.to - l->m_line.from) / 5 - want).Length() < 1e-9);
}

TEST(orient_5_three_points)
{
    Session s;
    const auto id = s.box();
    s.doc.setSelection({id});
    s.type({"Orient3Pt", "0,0,0", "10,0,0", "0,4,0", "5,5,5", "5,5,15", "5,9,5"});
    CHECK(!s.run.active());
    const auto* b = s.brep(id);
    CHECK(toVertex(*b, P(5, 5, 5)) < 1e-9 && toVertex(*b, P(5, 5, 15)) < 1e-9 && toVertex(*b, P(5, 9, 5)) < 1e-9);
    CHECK(near(volumeOf(*b), 80) && b->IsValid());
}

TEST(orient_6_bad_points_are_asked_again)
{
    Session s;
    const auto id = s.box();
    s.doc.setSelection({id});
    s.type({"Orient3Pt", "0,0,0", "0,0,0"});
    CHECK(s.saidText("different") && s.run.active());
    s.type({"10,0,0", "20,0,0"});
    CHECK(s.saidText("one line") && s.run.active());
    s.type({"0,4,0", "1,1,1"});
    s.type({"1,1,1"});
    CHECK(s.run.active());
    s.run.input(dn::Input::escape());
    CHECK(near(s.brep(id)->BoundingBox().m_max.x, 10));
}

TEST(scale1d_7_with_reference_points)
{
    Session s;
    const auto id = s.box();
    s.doc.setSelection({id});
    s.type({"Scale1D", "0,0,0", "10,0,0", "30,0,0"});
    CHECK(!s.run.active());
    const auto box = s.brep(id)->BoundingBox();
    CHECK(near(box.m_max.x, 30) && near(box.m_max.y, 4) && near(box.m_max.z, 2) && near(volumeOf(*s.brep(id)), 240));
}

TEST(scale1d_8_typed_factor_then_direction)
{
    Session s;
    const auto id = s.box();
    s.doc.setSelection({id});
    s.type({"Scale1D", "0,0,0", "2"});
    CHECK(s.run.active());
    s.type({"0,5,0"});
    const auto box = s.brep(id)->BoundingBox();
    CHECK(near(box.m_max.x, 10) && near(box.m_max.y, 8) && near(box.m_max.z, 2));
}

TEST(scale1d_9_slanted_negative_and_zero)
{
    Session s;
    const auto line = s.doc.add(ON_LineCurve(P(0, 0), P(10, 10)));
    s.doc.setSelection({line});
    s.type({"Scale1D", "0,0,0", "1,1,0", "3,3,0"});
    const auto* l = ON_LineCurve::Cast(s.doc.find(line)->geometry.get());
    CHECK(l && l->m_line.to.DistanceTo(P(30, 30)) < 1e-9);
    const auto id = s.box();
    s.doc.setSelection({id});
    s.type({"Scale1D", "0,0,0", "0"});
    CHECK(s.saidText("not be zero") && s.run.active());
    s.type({"-1", "1,0,0"});
    CHECK(!s.run.active());
    const auto* b = s.brep(id);
    CHECK(near(b->BoundingBox().m_min.x, -10) && near(b->BoundingBox().m_max.x, 0) && b->IsValid());
    CHECK(near(volumeOf(*b), 80) && b->SolidOrientation() == 1);  // normals still face out
}

TEST(mirror_keeps_a_solid_facing_out)
{
    Session s;
    const auto id = s.box();
    s.doc.setSelection({id});
    s.type({"Mirror", "Copy", "-5,0,0", "-5,1,0"});
    CHECK(s.brep(id)->BoundingBox().m_max.x < -9 && s.brep(id)->IsSolid() && s.brep(id)->SolidOrientation() == 1 && s.brep(id)->IsValid());
}

TEST(scale1d_10_circle_and_cylinder_become_nurbs)
{
    Session s;
    s.type({"Circle", "0,0", "5"});
    const auto c = s.last();
    s.doc.setSelection({c});
    s.type({"Scale1D", "0,0,0", "2", "1,0,0"});
    const auto* g = ON_Curve::Cast(s.doc.find(c)->geometry.get());
    CHECK(g && g->IsValid() && near(g->BoundingBox().m_max.x, 10, 1e-6) && near(g->BoundingBox().m_max.y, 5, 1e-6));
    s.type({"Cylinder", "20,0,0", "5", "10"});
    const auto cyl = s.last();
    const double before = volumeOf(*s.brep(cyl));
    s.doc.setSelection({cyl});
    s.type({"Scale1D", "20,0,0", "2", "21,0,0"});
    CHECK(s.brep(cyl)->IsValid() && near(volumeOf(*s.brep(cyl)), 2 * before, 0.01));
    CHECK(near(s.brep(cyl)->BoundingBox().m_max.x, 30, 1e-4));
    // A trimmed face on a circle-based surface: said, not silently skipped.
    s.type({"Cylinder", "60,0,0", "5", "10"});
    const auto holed = s.last();
    s.type({"Box", "60,-10", "70,10", "20"});
    const auto cut = s.last();
    s.doc.clearSelection();
    s.type({"BooleanDifference"});
    s.doc.setSelection({holed});
    s.type({""});
    s.doc.setSelection({cut});
    s.type({""});
    const auto result = s.last();
    const bool trimmedArc = [&] {
        const auto* b = s.brep(result);
        for (int f = 0; f < b->m_F.Count(); ++f)
            if (!ON_NurbsSurface::Cast(b->m_F[f].SurfaceOf()) && !ON_PlaneSurface::Cast(b->m_F[f].SurfaceOf()) && !b->FaceIsSurface(f)) return true;
        return false;
    }();
    const double width = s.brep(result)->BoundingBox().m_max.x - s.brep(result)->BoundingBox().m_min.x;
    s.doc.setSelection({result});
    s.said.clear();
    s.type({"Scale1D", "60,0,0", "2", "61,0,0"});
    if (trimmedArc) CHECK(s.saidText("Rebuild") && near(s.brep(result)->BoundingBox().m_max.x - s.brep(result)->BoundingBox().m_min.x, width, 1e-6));
    else CHECK(s.brep(result)->IsValid());
}

TEST(orient_11_copy)
{
    Session s;
    const auto id = s.box();
    s.doc.setSelection({id});
    s.type({"Orient", "Copy", "0,0,0", "10,0,0", "50,0,0", "50,10,0"});
    CHECK(s.doc.objects().size() == 2 && near(s.brep(id)->BoundingBox().m_max.x, 10));
    const auto copy = s.last();
    CHECK(toVertex(*s.brep(copy), P(50, 10, 0)) < 1e-9 && s.doc.selected() == std::vector<dn::ObjectId>{copy});
}

TEST(orient_12_control_points_only)
{
    Session s;
    ON_NurbsCurve c(3, false, 4, 5);
    c.MakeClampedUniformKnotVector(1.0);
    for (int i = 0; i < 5; ++i) c.SetCV(i, P(i * 2.0, 0));
    const auto id = s.doc.add(c);
    s.doc.setPointsOn(id, true);
    s.doc.selectPoint(id, 2);
    s.type({"Scale1D", "0,0,0", "1", "0,1,0"});
    // Factor 1: nothing moves; now a real one, along x.
    s.doc.selectPoint(id, 2);
    s.type({"Scale1D", "0,0,0", "2", "1,0,0"});
    const auto pts = dn::controlPoints(*s.doc.find(id)->geometry);
    CHECK(pts[2].DistanceTo(P(8, 0)) < 1e-9 && pts[1].DistanceTo(P(2, 0)) < 1e-9 && pts[3].DistanceTo(P(6, 0)) < 1e-9);
}

TEST(orient_13_preview_follows)
{
    Session s;
    const auto id = s.box();
    s.doc.setSelection({id});
    s.type({"Orient", "0,0,0", "10,0,0", "20,20,0"});
    const auto pv = s.run.preview(P(20, 30, 0));
    CHECK(!pv.shapes.empty() && pv.highlight && pv.quiet == std::vector<dn::ObjectId>{id});
    s.run.input(dn::Input::escape());
    s.doc.setSelection({id});
    s.type({"Scale1D", "0,0,0", "1,0,0"});
    CHECK(!s.run.preview(P(2, 0, 0)).shapes.empty());
    CHECK(s.run.preview(P(2, 0, 0)).readout == "×2.0000");
}

TEST(orient_14_undo_and_escape)
{
    Session s;
    const auto id = s.box();
    s.doc.setSelection({id});
    s.type({"Orient", "0,0,0", "10,0,0", "20,20,5", "20,30,5", "Undo"});
    CHECK(near(s.brep(id)->BoundingBox().m_max.x, 10));
    s.doc.setSelection({id});
    s.type({"Orient3Pt", "0,0,0", "10,0,0"});
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && near(s.brep(id)->BoundingBox().m_max.x, 10));
}

TEST(orient_15_many_objects)
{
    Session s;
    const auto a = s.box();
    s.type({"Sphere", "20,0,0", "2"});
    const auto b = s.last();
    const auto line = s.doc.add(ON_LineCurve(P(0, 10), P(5, 10)));
    s.doc.setSelection({a, b, line});
    s.type({"Orient", "0,0,0", "1,0,0", "100,0,0", "100,1,0"});
    CHECK(s.doc.find(b)->geometry->BoundingBox().Center().DistanceTo(P(100, 20, 0)) < 1e-6);
    CHECK(s.brep(a)->IsValid() && s.brep(b)->IsValid());
    const auto* l = ON_LineCurve::Cast(s.doc.find(line)->geometry.get());
    CHECK(l && l->m_line.from.DistanceTo(P(90, 0)) < 1e-9);
}

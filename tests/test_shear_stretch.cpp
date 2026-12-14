// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Shear, Stretch (docs/commands/shear_stretch.md, section 5).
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
    const ON_Curve* curve(dn::ObjectId id) const { return ON_Curve::Cast(doc.find(id)->geometry.get()); }
    bool saidText(const char* t) const { return said.find(t) != std::string::npos; }
    dn::ObjectId box(const char* a = "0,0", const char* b = "10,10", const char* h = "10")
    {
        type({"Box", a, b, h});
        return last();
    }
};
bool near(double a, double b, double tol = 1e-6) { return std::abs(a - b) <= tol; }
double volumeOf(const ON_Brep& b) { return dn::brepVolume(b).value; }
double toVertex(const ON_Brep& b, const ON_3dPoint& p)
{
    double best = 1e300;
    for (int i = 0; i < b.m_V.Count(); ++i) best = std::min(best, b.m_V[i].point.DistanceTo(p));
    return best;
}
double toCurve(const ON_Curve& c, const ON_3dPoint& p)
{
    double best = 1e300;
    for (int i = 0; i <= 20000; ++i) best = std::min(best, c.PointAt(c.Domain().ParameterAt(i / 20000.0)).DistanceTo(p));
    return best;
}
int controlPointCount(const ON_Brep& b)
{
    int n = 0;
    for (int i = 0; i < b.m_S.Count(); ++i)
        if (const auto* s = ON_NurbsSurface::Cast(b.m_S[i])) n += s->CVCount(0) * s->CVCount(1);
    return n;
}
const double k30 = std::tan(30 * ON_PI / 180);
}  // namespace

TEST(shear_1_box_leans_volume_kept)
{
    Session s;
    const auto id = s.box();
    s.doc.setSelection({id});
    s.type({"Shear", "0,0,0", "10,0,0", "30"});
    CHECK(!s.run.active());
    const auto* b = s.brep(id);
    CHECK(b->IsValid() && b->IsSolid() && near(volumeOf(*b), 1000, 1e-6));
    // The side on the base line stays; the far side (10 away) moves 10·tan30 along x.
    CHECK(toVertex(*b, P(0, 0, 0)) < 1e-9 && toVertex(*b, P(10, 0, 10)) < 1e-9);
    CHECK(toVertex(*b, P(10 * k30, 10, 0)) < 1e-9 && toVertex(*b, P(10 + 10 * k30, 10, 10)) < 1e-9);
}

TEST(shear_2_a_click_matches_the_typed_angle)
{
    Session s;
    const auto a = s.box(), b = s.box("20,0", "30,10", "10");
    s.doc.setSelection({a});
    s.type({"Shear", "0,0,0", "10,0,0", "30"});
    s.doc.setSelection({b});
    const std::string click = std::to_string(20 + 10 * std::cos(ON_PI / 6)) + "," + std::to_string(10 * std::sin(ON_PI / 6)) + ",0";
    s.type({"Shear", "20,0,0", "30,0,0", click.c_str()});
    ON_BoundingBox ba = s.brep(a)->BoundingBox(), bb = s.brep(b)->BoundingBox();
    CHECK(near(bb.m_min.x - 20, ba.m_min.x, 1e-5) && near(bb.m_max.x - 20, ba.m_max.x, 1e-5));
    // The preview shows the angle at the cursor.
    s.doc.setSelection({a});
    s.type({"Shear", "0,0,0", "10,0,0"});
    const auto pv = s.run.preview(P(10, 10, 0));
    CHECK(!pv.shapes.empty() && pv.highlight && pv.readout == "45.00°");
}

TEST(shear_3_cylinder)
{
    Session s;
    s.type({"Cylinder", "0,0,0", "5", "10"});
    const auto id = s.last();
    const double before = volumeOf(*s.brep(id));
    s.doc.setSelection({id});
    s.type({"Shear", "0,0,0", "1,0,0", "20"});
    const auto* b = s.brep(id);
    CHECK(b->IsValid() && b->IsSolid() && near(volumeOf(*b), before, before * 1e-5));
    CHECK(near(b->BoundingBox().m_max.y, 5, 1e-4) && b->BoundingBox().m_max.x > 5 + 1);
}

TEST(shear_4_too_steep_and_same_points_refused)
{
    Session s;
    const auto id = s.box();
    s.doc.setSelection({id});
    s.type({"Shear", "0,0,0", "0,0,0"});
    CHECK(s.run.active() && s.saidText("must differ"));
    s.type({"0,0,5"});  // straight up: no direction in the construction plane
    CHECK(s.run.active() && s.saidText("must differ"));
    s.type({"10,0,0", "89.5"});
    CHECK(s.run.active() && s.saidText("between -89 and 89"));
    s.type({"-89"});
    CHECK(!s.run.active() && s.brep(id)->IsValid() && near(volumeOf(*s.brep(id)), 1000, 1e-3));
}

TEST(stretch_5_rod)
{
    Session s;
    const auto id = s.doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    s.doc.setSelection({id});
    s.type({"Stretch", "2,0,0", "6,0,0", "10,0,0"});
    CHECK(!s.run.active());
    const auto* c = s.curve(id);
    const double tol = s.doc.absoluteTolerance();
    CHECK(c->PointAtStart().DistanceTo(P(0, 0)) < 1e-9 && c->PointAtEnd().DistanceTo(P(14, 0)) < 1e-9);
    CHECK(toCurve(*c, P(1, 0)) <= tol && toCurve(*c, P(12, 0)) <= tol);
    double off = 0;  // still straight
    for (int i = 0; i <= 1000; ++i) off = std::max(off, std::abs(c->PointAt(c->Domain().ParameterAt(i / 1000.0)).y));
    CHECK(off < 1e-9);
}

TEST(stretch_6_typed_length_matches_the_click)
{
    Session s;
    const auto a = s.box("0,0", "10,2", "2"), b = s.box("0,10", "10,12", "2");
    s.doc.setSelection({a});
    s.type({"Stretch", "3,1,1", "7,1,1", "8"});
    s.doc.setSelection({b});
    s.type({"Stretch", "3,11,1", "7,11,1", "11,15,1"});  // off the axis: only its place along it counts
    const auto* ba = s.brep(a);
    const auto* bb = s.brep(b);
    CHECK(near(ba->BoundingBox().m_max.x, 14, 1e-6) && near(bb->BoundingBox().m_max.x, 14, 1e-6));
    CHECK(near(volumeOf(*ba), volumeOf(*bb), 1e-6));
}

TEST(stretch_7_compression)
{
    Session s;
    const auto id = s.doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    s.doc.setSelection({id});
    s.type({"Stretch", "2,0,0", "6,0,0", "2"});
    CHECK(s.curve(id)->PointAtEnd().DistanceTo(P(8, 0)) < 1e-9);  // 2–6 became 2–4: the rest moved back 2
}

TEST(stretch_8_box_through_the_axis_and_9_junctions)
{
    Session s;
    const auto id = s.box("0,0", "10,2", "2");
    s.doc.setSelection({id});
    s.type({"Stretch", "3,1,1", "7,1,1", "8"});
    const auto* b = s.brep(id);
    CHECK(b->IsValid() && b->IsSolid() && near(volumeOf(*b), 56, 0.01));
    CHECK(toVertex(*b, P(0, 0, 0)) < 1e-9 && toVertex(*b, P(14, 2, 2)) < 1e-9);
    // Cut at 3 and 7, each piece moved exactly: no points added (14 flat faces of 2 x 2).
    CHECK(b->m_F.Count() == 14 && controlPointCount(*b) == 56);
    // A cylinder lying across both ends.
    s.type({"Cylinder", "0,20,0", "1", "10"});
    const auto cyl = s.last();
    s.doc.setSelection({cyl});
    s.type({"Rotate3D", "0,20,0", "0,21,0", "90"});
    CHECK(near(s.brep(cyl)->BoundingBox().m_max.x, 10, 1e-6));
    const double before = volumeOf(*s.brep(cyl));
    s.doc.setSelection({cyl});
    s.type({"Stretch", "3,20,0", "7,20,0", "6"});
    const auto* c = s.brep(cyl);
    CHECK(c->IsValid() && c->IsSolid() && near(volumeOf(*c), before * 12 / 10, before * 1e-6));
    CHECK(controlPointCount(*c) <= 80);
    // A sphere cut on a slant to its parameter lines: still exact and light.
    s.type({"Sphere", "30,40,0", "5"});
    const auto ball = s.last();
    s.doc.setSelection({ball});
    s.type({"Stretch", "28,40,0", "32,40,0", "7"});
    const auto* sb = s.brep(ball);
    const double expect = 4.0 / 3 * ON_PI * 125 + 0.75 * ON_PI * (100 - 16.0 / 3);  // the slab |x - 30| < 2 made 7/4 as long
    CHECK(sb->IsValid() && sb->IsSolid() && near(volumeOf(*sb), expect, expect * 1e-5));
    CHECK(sb->m_F.Count() >= 3 && controlPointCount(*sb) <= 200);  // three pieces (one may be split at the seam)
}

TEST(stretch_10_zero_and_reverse_refused)
{
    Session s;
    const auto id = s.doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    s.doc.setSelection({id});
    s.type({"Stretch", "2,0,0", "2,0,0"});
    CHECK(s.run.active() && s.saidText("different"));
    s.type({"6,0,0", "0"});
    CHECK(s.run.active() && s.saidText("above zero"));
    s.type({"-3"});
    CHECK(s.run.active());
    s.type({"1,0,0"});
    CHECK(s.run.active() && s.saidText("past the start"));
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && s.curve(id)->PointAtEnd().DistanceTo(P(10, 0)) < 1e-12);
}

TEST(shear_stretch_11_points_copy_undo)
{
    Session s;
    ON_NurbsCurve c(3, false, 4, 5);
    c.MakeClampedUniformKnotVector(1.0);
    for (int i = 0; i < 5; ++i) c.SetCV(i, P(i * 2.0, 0));
    const auto id = s.doc.add(c);
    s.doc.setPointsOn(id, true);
    s.doc.selectPoint(id, 4);
    s.type({"Stretch", "2,0,0", "6,0,0", "10"});
    auto pts = dn::controlPoints(*s.doc.find(id)->geometry);
    CHECK(pts[4].DistanceTo(P(14, 0)) < 1e-9 && pts[3].DistanceTo(P(6, 0)) < 1e-9);  // 8 is past the end: moved by 10 - 4
    s.doc.selectPoint(id, 3);
    s.type({"Shear", "0,-1,0", "1,-1,0", "45"});
    pts = dn::controlPoints(*s.doc.find(id)->geometry);
    CHECK(pts[3].DistanceTo(P(7, 0)) < 1e-9 && pts[2].DistanceTo(P(4, 0)) < 1e-9);
    s.doc.setPointsOn(id, false);

    const auto box = s.box("20,0", "30,10", "10");
    s.doc.setSelection({box});
    s.type({"Shear", "Copy", "20,0,0", "30,0,0", "30", ""});  // Copy keeps going, as Rotate does, until Enter
    CHECK(s.doc.objects().size() == 3 && near(s.brep(box)->BoundingBox().m_max.x, 30));
    const auto copy = s.last();
    CHECK(s.doc.selected() == std::vector<dn::ObjectId>{copy} && near(s.brep(copy)->BoundingBox().m_max.x, 30 + 10 * k30, 1e-6));
    s.doc.setSelection({box});
    s.type({"Stretch", "Copy", "20,0,0", "30,0,0", "20"});
    CHECK(s.doc.objects().size() == 4 && near(s.brep(s.last())->BoundingBox().m_max.x, 40, 1e-6));
    s.doc.setSelection({box});
    s.type({"Stretch", "20,0,0", "30,0,0", "20", "Undo"});
    CHECK(near(s.brep(box)->BoundingBox().m_max.x, 30));
    s.doc.setSelection({box});
    s.type({"Shear", "20,0,0", "30,0,0", "30", "Undo"});
    CHECK(near(s.brep(box)->BoundingBox().m_max.x, 30));
    s.doc.setSelection({box});
    s.type({"Shear", "20,0,0", "30,0,0"});
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && near(s.brep(box)->BoundingBox().m_max.x, 30));
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Length, Distance, Angle, Area, Volume (docs/commands/measure.md, section 5).
#include <cmath>
#include <cstdlib>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Measure.h"
#include "core/Meshing.h"
#include "testing.h"

namespace {
const double kPi = 3.14159265358979323846;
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
    void select(dn::ObjectId id) { doc.setSelection({id}); }
    // The number after "<word> = " in what was said (the last such line).
    double value(const std::string& word) const
    {
        const auto at = said.rfind(word + " = ");
        return at == std::string::npos ? -1 : std::strtod(said.c_str() + at + word.size() + 3, nullptr);
    }
    bool saidText(const char* t) const { return said.find(t) != std::string::npos; }
};
bool near(double a, double b, double tol = 1e-3) { return std::abs(a - b) <= tol; }
dn::ObjectId box(Session& s)
{
    s.type({"Box", "0,0", "10,20", "30"});
    return s.last();
}
}  // namespace

TEST(measure_1_length_of_curves)
{
    Session s;
    const auto l = s.doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    s.type({"Circle", "30,0", "5"});
    const auto c = s.last();
    s.select(l);
    s.type({"Length"});
    CHECK(!s.run.active() && near(s.value("Length"), 10));
    CHECK(s.saidText("10.000 mm"));
    s.select(c);
    s.type({"Length"});
    CHECK(near(s.value("Length"), 10 * kPi));
}

TEST(measure_2_length_of_edges_click_and_box)
{
    Session s;
    const auto b = box(s);
    const auto l = s.doc.add(ON_LineCurve(P(50, 0), P(53, 4)));
    s.doc.clearSelection();
    s.type({"Length"});
    CHECK(s.run.active() && s.run.prompt().pickEdges && s.run.prompt().pickCurve);
    const ON_Brep* br = s.brep(b);
    int e[2] = {-1, -1};
    for (int i = 0; i < br->m_E.Count(); ++i) {
        const double len = br->m_E[i].PointAtStart().DistanceTo(br->m_E[i].PointAtEnd());
        if (near(len, 10) && e[0] < 0) e[0] = i;
        if (near(len, 30) && e[1] < 0) e[1] = i;
    }
    s.run.input(dn::Input::pickedEdge(b, e[0], P(5, 0, 0)));
    s.run.input(dn::Input::pickedEdges({{b, e[1]}, {b, e[0]}}));  // a box: the one already in stays once
    s.run.input(dn::Input::pickedCurve(l, P(50, 0)));
    s.run.input(dn::Input::enter());
    CHECK(near(s.value("Length 1"), 5) && near(s.value("Total length"), 45));
    CHECK(s.doc.selected().empty());
    // Clicking again drops an edge; a window takes only what is wholly inside.
    s.said.clear();
    s.type({"Length"});
    s.run.input(dn::Input::pickedEdge(b, e[0], P(5, 0, 0)));
    s.run.input(dn::Input::pickedEdge(b, e[0], P(5, 0, 0)));
    s.run.input(dn::Input::box({{l, P(50, 0), true}, {l, P(53, 4), false}}, false));
    s.run.input(dn::Input::enter());
    CHECK(!s.saidText("Length ="));  // nothing chosen
    s.type({"Length"});
    s.run.input(dn::Input::box({{l, P(50, 0), true}, {l, P(53, 4), false}}, true));
    s.run.input(dn::Input::enter());
    CHECK(near(s.value("Length"), 5));
}

TEST(measure_3_distance)
{
    Session s;
    s.type({"Distance", "0,0,0", "3,4,12"});
    CHECK(!s.run.active() && near(s.value("Distance"), 13));
    CHECK(s.saidText("dX = 3.000") && s.saidText("dY = 4.000") && s.saidText("dZ = 12.000"));
    s.type({"Distance", "0,0,0"});
    const dn::Preview pv = s.run.preview(P(3, 4));
    CHECK(pv.readout.find("5.000") != std::string::npos && pv.guides.size() == 1);
    s.run.input(dn::Input::picked(P(0, 7)));
    CHECK(near(s.value("Distance"), 7));
}

TEST(measure_4_angle)
{
    Session s;
    s.type({"Angle", "0,0,0", "5,0,0", "0,0,0", "1,1,0"});
    CHECK(!s.run.active() && near(s.value("Angle"), 45));
    s.type({"Angle", "0,0,0", "5,0,0", "40,3,7", "41,4,7"});  // not meeting
    CHECK(near(s.value("Angle"), 45));
    s.type({"Angle", "0,0,0", "5,0,0", "0,0,0", "-1,0,0"});
    CHECK(near(s.value("Angle"), 180));
    s.type({"Angle", "1,1", "1,1"});
    CHECK(s.run.active() && s.saidText("must differ"));
    s.run.input(dn::Input::escape());
}

TEST(measure_5_areas)
{
    Session s;
    s.doc.add(ON_LineCurve(P(0, 0), P(1, 0)));
    s.type({"Box", "0,0", "10,20", "30"});
    s.doc.clearSelection();
    s.type({"Area"});  // nothing chosen yet
    CHECK(s.run.active() && s.run.prompt().selectObjects);
    s.run.input(dn::Input::escape());
    s.select(s.last());
    s.type({"Area"});
    CHECK(near(s.value("Area"), 2 * (200 + 300 + 600)) && s.saidText("mm\xC2\xB2") && s.saidText("(+/- "));
    s.type({"Sphere", "50,0,0", "5"});
    s.select(s.last());
    s.type({"Area"});
    CHECK(near(s.value("Area"), 100 * kPi));
    s.type({"Circle", "80,0", "5"});
    s.select(s.last());
    s.type({"Area"});
    CHECK(near(s.value("Area"), 25 * kPi));
    s.type({"Rectangle", "100,0", "110,10"});
    s.select(s.last());
    s.type({"Area"});
    CHECK(near(s.value("Area"), 100));
}

TEST(measure_5_mesh_and_trimmed_areas)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto b = s.last();
    s.select(b);
    s.type({"Mesh", ""});
    const auto m = s.doc.selected()[0];
    s.said.clear();
    s.select(m);
    s.type({"Area"});
    CHECK(near(s.value("Area"), 600) && !s.saidText("+/-"));
    // A plate with a round hole: its faces are trimmed.
    s.type({"Box", "50,0", "90,40", "10", "Cylinder", "70,20,-5", "8", "20"});
    const auto cyl = s.last();
    const auto plate = s.doc.objects()[s.doc.objects().size() - 2].id;
    s.doc.clearSelection();
    s.type({"BooleanDifference"});
    s.doc.setSelection({plate});
    s.type({""});
    s.doc.setSelection({cyl});
    s.type({""});
    CHECK(!s.doc.selected().empty());
    s.select(s.doc.selected().empty() ? s.last() : s.doc.selected()[0]);
    const double expect = 2 * (1600 - 64 * kPi) + 4 * 400 + 2 * kPi * 8 * 10;
    s.said.clear();
    s.type({"Area"});
    CHECK(near(s.value("Area"), expect, 0.02)  /* the hole's edge is fitted within tolerance */);
    s.said.clear();
    s.type({"Volume"});
    CHECK(near(s.value("Volume"), (1600 - 64 * kPi) * 10, 0.05));
}

TEST(measure_6_open_curve_skipped)
{
    Session s;
    const auto l = s.doc.add(ON_LineCurve(P(0, 0), P(1, 0)));
    s.select(l);
    s.type({"Area"});
    CHECK(!s.run.active() && s.saidText("1 object not a surface, mesh or closed planar curve"));
}

TEST(measure_7_volumes)
{
    Session s;
    const auto b = box(s);
    s.select(b);
    s.type({"Volume"});
    CHECK(near(s.value("Volume"), 6000) && s.saidText("mm\xC2\xB3"));
    s.type({"Sphere", "50,0,0", "5"});
    s.select(s.last());
    s.type({"Volume"});
    CHECK(near(s.value("Volume"), 500 * kPi / 3));
    s.type({"Cylinder", "80,0,0", "5", "10"});
    s.select(s.last());
    s.type({"Volume"});
    CHECK(near(s.value("Volume"), 250 * kPi));
    // Inward-facing faces give the same positive number.
    ON_Brep flipped(*s.brep(s.last()));
    flipped.Flip();
    CHECK(near(dn::brepVolume(flipped).value, 250 * kPi));
    // A closed mesh.
    s.select(b);
    s.type({"Mesh", ""});
    const auto m = s.doc.selected()[0];
    s.said.clear();
    s.select(m);
    s.type({"Volume"});
    CHECK(near(s.value("Volume"), 6000) && !s.saidText("+/-"));
}

TEST(measure_7_filleted_box_volume)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto b = s.last();
    const ON_Brep* br = s.brep(b);
    int vertical = -1;
    for (int i = 0; i < br->m_E.Count() && vertical < 0; ++i)
        if (near(std::abs(br->m_E[i].PointAtEnd().z - br->m_E[i].PointAtStart().z), 10)) vertical = i;
    CHECK(vertical >= 0);
    s.type({"FilletEdge", "Radius", "2"});
    s.run.input(dn::Input::pickedEdge(b, vertical, ON_3dPoint::UnsetPoint));
    s.type({"", ""});
    const ON_Brep* r = s.brep(b);
    CHECK(r && r->IsSolid());
    if (r) {
        const dn::Measured v = dn::brepVolume(*r);
        CHECK(near(v.value, 1000 - (4 - kPi) * 10, 1e-3)  /* the fillet is fitted within tolerance */);
        CHECK(v.error < 1e-4);
    }
}

TEST(measure_8_open_things_have_no_volume)
{
    Session s;
    ON_NurbsSurface plane;
    plane.Create(3, false, 2, 2, 2, 2);
    plane.MakeClampedUniformKnotVector(0, 1.0);
    plane.MakeClampedUniformKnotVector(1, 1.0);
    plane.SetCV(0, 0, P(0, 0));
    plane.SetCV(1, 0, P(10, 0));
    plane.SetCV(0, 1, P(0, 10));
    plane.SetCV(1, 1, P(10, 10));
    ON_Brep flat;
    ON_Surface* surface = plane.Duplicate();
    flat.Create(surface);
    const auto f = s.doc.add(flat);
    ON_Mesh tri(1, 3, false, false);
    tri.SetVertex(0, P(0, 0));
    tri.SetVertex(1, P(1, 0));
    tri.SetVertex(2, P(0, 1));
    tri.SetTriangle(0, 0, 1, 2);
    const auto m = s.doc.add(tri);
    s.doc.setSelection({f, m});
    s.said.clear();
    s.type({"Volume"});
    CHECK(!s.run.active() && s.saidText("2 objects not closed, no volume"));
    s.said.clear();
    s.type({"Area"});
    CHECK(near(s.value("Area 1"), 100) || near(s.value("Area 2"), 100));
    CHECK(near(s.value("Total area"), 100.5));
}

TEST(measure_9_several)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto a = s.last();
    s.type({"Box", "20,0", "30,20", "10"});
    const auto b = s.last();
    s.doc.setSelection({a, b});
    s.type({"Volume"});
    CHECK(s.saidText("Volume 1 = ") && s.saidText("Volume 2 = ") && near(s.value("Total volume"), 3000));
}

TEST(measure_10_nothing_changes)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const size_t objects = s.doc.objects().size();
    s.select(s.last());
    s.type({"Volume", "Area", "Distance", "0,0", "1,1", "Angle", "0,0", "1,0", "0,0", "0,1"});
    CHECK(s.doc.objects().size() == objects);
    s.type({"Undo"});  // the box itself: the measures left no step of their own
    CHECK(s.doc.objects().empty());
}

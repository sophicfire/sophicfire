// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Pyramid, TruncatedPyramid, Ellipsoid (docs/commands/pyramid_ellipsoid.md, section 5).
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/ControlPoints.h"
#include "core/Measure.h"
#include "core/Meshing.h"
#include "testing.h"

namespace {
const double kPi = 3.14159265358979323846;
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double tol = 1e-6) { return std::abs(a - b) <= tol; }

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
    void sides(const char* n) { type({"Polygon", "NumSides", n}); run.input(dn::Input::escape()); }
    dn::ObjectId last() const { return doc.objects().back().id; }
    const ON_Brep* brep() const { return doc.objects().empty() ? nullptr : ON_Brep::Cast(doc.objects().back().geometry.get()); }
    bool saidText(const char* t) const { return said.find(t) != std::string::npos; }
};
bool solid(const ON_Brep* b, int faces) { return b && b->IsValid() && b->IsSolid() && b->m_F.Count() == faces; }
bool allPlanar(const ON_Brep& b)
{
    for (int f = 0; f < b.m_F.Count(); ++f)
        if (!b.m_F[f].IsPlanar(nullptr, 1e-6)) return false;
    return true;
}
double polygonArea(int n, double R) { return 0.5 * n * R * R * std::sin(2 * kPi / n); }
bool normalsOut(const ON_Brep& b)
{
    dn::MeshSettings set;
    set.maxDeviation = 0.01;
    set.maxAngle = 10;
    const ON_Mesh m = dn::closedMesh(b, set);
    const ON_3dPoint o = b.BoundingBox().Center();
    double v = 0;
    for (int i = 0; i < m.FaceCount(); ++i) {
        const ON_MeshFace& f = m.m_F[i];
        auto tri = [&](int p, int q, int r) {
            v += ON_CrossProduct(ON_3dPoint(m.Vertex(p)) - o, ON_3dPoint(m.Vertex(q)) - o) * (ON_3dPoint(m.Vertex(r)) - o);
        };
        tri(f.vi[0], f.vi[1], f.vi[2]);
        if (f.IsQuad()) tri(f.vi[0], f.vi[2], f.vi[3]);
    }
    return v > 0;
}
bool meshesClosed(const ON_Brep& b)
{
    for (int q = 0; q < 3; ++q) {
        int lost = 0;
        const ON_Mesh m = dn::closedMesh(b, dn::meshQuality(b, q), &lost);
        if (m.FaceCount() == 0 || lost || !m.IsClosed() || !m.IsManifold() || !m.IsOriented()) return false;
    }
    return true;
}
}  // namespace

TEST(pyr_1_pyramid)
{
    Session s;
    s.sides("4");
    s.type({"Pyramid"});
    CHECK(s.run.prompt().text == "Center of base");
    s.type({"0,0,0", "5,0,0", "12"});
    const ON_Brep* b = s.brep();
    CHECK(!s.run.active() && solid(b, 5) && allPlanar(*b) && normalsOut(*b));
    CHECK(near(dn::brepVolume(*b).value, polygonArea(4, 5) * 12 / 3));
    CHECK(near(b->BoundingBox().m_max.z, 12) && s.doc.selected().size() == 1);
    bool tip = false;
    for (int v = 0; v < b->m_V.Count(); ++v) tip = tip || b->m_V[v].point.DistanceTo(P(0, 0, 12)) < 1e-9;
    CHECK(tip);
}

TEST(pyr_2_ways_of_drawing)
{
    Session s;
    s.sides("6");
    s.type({"Pyramid", "Circumscribed", "0,0,0", "5,0,0", "10"});
    CHECK(solid(s.brep(), 7) && near(dn::brepVolume(*s.brep()).value, polygonArea(6, 5 / std::cos(kPi / 6)) * 10 / 3));
    s.sides("4");
    s.type({"Pyramid", "Edge", "0,0,0", "4,0,0", "9"});
    CHECK(solid(s.brep(), 5) && near(dn::brepVolume(*s.brep()).value, 16 * 9 / 3.0));
    CHECK(near(s.brep()->BoundingBox().m_min.y, 0) && near(s.brep()->BoundingBox().m_max.y, 4));
    s.type({"Pyramid", "0,0,0", "5,0,0", "-12"});
    CHECK(solid(s.brep(), 5) && near(s.brep()->BoundingBox().m_min.z, -12) && normalsOut(*s.brep()));
    s.type({"Pyramid", "Vertical", "50,0,0", "55,0,0", "12"});
    const ON_Brep* b = s.brep();
    CHECK(solid(b, 5) && near(dn::brepVolume(*b).value, polygonArea(4, 5) * 4) && near(b->BoundingBox().m_max.z, 5, 1e-6));
    CHECK(near(std::abs(b->BoundingBox().Diagonal().y), 12));
    s.type({"Pyramid", "60,0,0"});
    bool star = false;
    for (const auto& o : s.run.prompt().options) star = star || o.name == "Star";
    CHECK(!star);
    s.run.input(dn::Input::escape());
}

TEST(pyr_3_truncated)
{
    Session s;
    s.sides("4");
    const double A = polygonArea(4, 5), B = polygonArea(4, 2);
    s.type({"TruncatedPyramid", "0,0,0", "5,0,0", "4", "2"});
    CHECK(!s.run.active() && solid(s.brep(), 6) && allPlanar(*s.brep()) && normalsOut(*s.brep()));
    CHECK(near(dn::brepVolume(*s.brep()).value, 4 * (A + B + std::sqrt(A * B)) / 3));
    s.type({"TruncatedPyramid", "20,0,0", "25,0,0", "4", "5"});  // a prism
    CHECK(solid(s.brep(), 6) && near(dn::brepVolume(*s.brep()).value, A * 4));
    s.type({"TruncatedPyramid", "40,0,0", "45,0,0", "BothSides", "4", "Diameter", "4"});
    CHECK(solid(s.brep(), 6) && near(s.brep()->BoundingBox().m_min.z, -4) && near(s.brep()->BoundingBox().m_max.z, 4));
    CHECK(near(dn::brepVolume(*s.brep()).value, 8 * (A + B + std::sqrt(A * B)) / 3));
    s.type({"TruncatedPyramid", "60,0,0", "65,0,0", "4"});
    s.run.input(dn::Input::picked(P(63, 0, 4)));  // 3 from the axis
    CHECK(solid(s.brep(), 6) && near(dn::brepVolume(*s.brep()).value, 4 * (A + polygonArea(4, 3) + std::sqrt(A * polygonArea(4, 3))) / 3));
}

TEST(pyr_4_num_sides_shared)
{
    Session s;
    s.sides("7");
    s.type({"Pyramid", "0,0,0", "5,0,0", "10"});
    CHECK(solid(s.brep(), 8));
    s.type({"Pyramid", "NumSides", "3", "20,0,0", "25,0,0", "10"});
    CHECK(solid(s.brep(), 4));
    s.type({"Polygon", "40,0,0", "45,0,0"});
    const auto* c = ON_PolylineCurve::Cast(s.doc.objects().back().geometry.get());
    CHECK(c && c->m_pline.Count() == 4);
}

TEST(pyr_5_ellipsoid)
{
    Session s;
    s.type({"Ellipsoid"});
    CHECK(s.run.prompt().text == "Center of ellipsoid");
    s.type({"1,2,3", "6,2,3", "1,5,3", "2"});
    const ON_Brep* b = s.brep();
    CHECK(!s.run.active() && solid(b, 1) && normalsOut(*b));
    CHECK(near(dn::brepVolume(*b).value, 40 * kPi, 1e-5));
    const ON_BrepFace& f = b->m_F[0];
    bool on = true;
    for (double u = 0.05; u < 1; u += 0.13)
        for (double v = 0.05; v < 1; v += 0.11) {
            const ON_3dPoint p = f.PointAt(f.Domain(0).ParameterAt(u), f.Domain(1).ParameterAt(v));
            const double e = std::pow((p.x - 1) / 5, 2) + std::pow((p.y - 2) / 3, 2) + std::pow((p.z - 3) / 2, 2);
            on = on && near(e, 1, 1e-9);
        }
    CHECK(on);
    CHECK(near(b->BoundingBox().m_max.x, 6, 1e-6) && near(b->BoundingBox().m_max.z, 5, 1e-6));
    // Equal axes: a sphere's shape.
    s.type({"Ellipsoid", "30,0,0", "35,0,0", "30,5,0", "5"});
    CHECK(solid(s.brep(), 1) && near(dn::brepVolume(*s.brep()).value, 500 * kPi / 3, 1e-5));
}

TEST(pyr_6_ellipsoid_ways)
{
    Session s;
    s.type({"Ellipsoid", "Diameter", "0,0,0", "10,0,0", "5,3,0", "2"});
    CHECK(solid(s.brep(), 1) && near(dn::brepVolume(*s.brep()).value, 40 * kPi, 1e-5));
    CHECK(near(s.brep()->BoundingBox().m_max.x, 10, 1e-6));
    s.type({"Ellipsoid", "Corner", "20,0", "30,6", "2"});
    CHECK(solid(s.brep(), 1) && near(dn::brepVolume(*s.brep()).value, 40 * kPi, 1e-5));
    CHECK(near(s.brep()->BoundingBox().m_max.y, 6, 1e-6));
    // Foci 8 apart, the point at the end of the minor axis: a = 5, b = 3; b again round the axis.
    s.type({"Ellipsoid", "FromFoci", "46,0,0", "54,0,0", "50,3,0"});
    CHECK(!s.run.active() && solid(s.brep(), 1) && near(dn::brepVolume(*s.brep()).value, 4 * kPi * 5 * 3 * 3 / 3, 1e-5));
    CHECK(near(s.brep()->BoundingBox().m_max.x, 55, 1e-6) && near(s.brep()->BoundingBox().m_max.z, 3, 1e-6));
    s.type({"Ellipsoid", "Vertical", "70,0,0", "75,0,0", "70,0,3", "2"});
    CHECK(solid(s.brep(), 1) && near(s.brep()->BoundingBox().m_max.z, 3, 1e-6) && near(s.brep()->BoundingBox().m_max.y, 2, 1e-6));
    // The toolbar's buttons.
    CHECK(s.run.start("Ellipsoid", "Corner"));
    CHECK(s.run.prompt().text == "First corner of the ellipse's rectangle");
    s.run.input(dn::Input::escape());
}

TEST(pyr_7_refusals)
{
    Session s;
    s.sides("4");
    s.type({"Pyramid", "0,0,0", "5,0,0", "0"});
    CHECK(s.run.active() && s.saidText("must not be zero") && s.doc.objects().empty());
    s.run.input(dn::Input::escape());
    s.said.clear();
    s.type({"TruncatedPyramid", "0,0,0", "5,0,0", "4", "0"});
    CHECK(s.run.active() && s.saidText("use Pyramid") && s.doc.objects().empty());
    s.run.input(dn::Input::escape());
    s.said.clear();
    s.type({"Ellipsoid", "0,0,0", "5,0,0", "0,3,0", "0"});
    CHECK(s.run.active() && s.saidText("longer than zero"));
    s.run.input(dn::Input::escape());
    CHECK(s.doc.objects().empty() && !s.run.active());
    s.type({"Pyramid", "0,0,0", "5,0,0", "5"});
    s.type({"Undo"});
    CHECK(s.doc.objects().empty());
}

TEST(pyr_8_used_afterwards)
{
    Session s;
    s.sides("4");
    s.type({"Pyramid", "0,0,0", "5,0,0", "12"});
    CHECK(meshesClosed(*s.brep()));
    s.type({"TruncatedPyramid", "20,0,0", "25,0,0", "4", "2"});
    CHECK(meshesClosed(*s.brep()));
    s.type({"Ellipsoid", "40,0,0", "45,0,0", "40,3,0", "2"});
    CHECK(meshesClosed(*s.brep()));
    // Control points of the ellipsoid: drag one; still a valid closed solid.
    const auto e = s.last();
    s.doc.setPointsOn(e, true);
    s.doc.clearSelection();
    const auto pts = dn::controlPoints(*s.brep());
    CHECK(pts.size() == 26);
    s.doc.selectPoint(e, 10);
    s.type({"Move", "0,0", "0.5,0,0.5"});
    CHECK(s.brep()->IsValid() && s.brep()->IsSolid());

    // Boolean.
    auto cut = [](std::initializer_list<const char*> make, double expected) {
        Session t;
        t.sides("4");
        t.type(make);
        const auto shape = t.last();
        t.type({"Box", "-50,-50,-50", "50,50", "50"});  // z from -50 to 0
        const auto half = t.last();
        t.doc.clearSelection();
        t.type({"BooleanDifference"});
        t.doc.setSelection({shape});
        t.type({""});
        t.doc.setSelection({half});
        t.type({""});
        if (t.doc.selected().empty()) return -1.0;
        const auto* b = ON_Brep::Cast(t.doc.find(t.doc.selected()[0])->geometry.get());
        return b && b->IsSolid() ? std::abs(dn::brepVolume(*b).value - expected) : -2.0;
    };
    const double a = cut({"Pyramid", "0,0,-6", "5,0,-6", "12"}, polygonArea(4, 2.5) * 6 / 3);
    CHECK(a >= 0 && a < 0.02);
    const double b = cut({"Ellipsoid", "0,0,0", "5,0,0", "0,3,0", "2"}, 20 * kPi);
    CHECK(b >= 0 && b < 0.05);

    // FilletEdge on the pyramid's base.
    Session f;
    f.sides("4");
    f.type({"Pyramid", "0,0,0", "5,0,0", "12"});
    const auto id = f.last();
    const ON_Brep* br = f.brep();
    const double before = dn::brepVolume(*br).value;
    int edge = -1;
    for (int i = 0; i < br->m_E.Count() && edge < 0; ++i)
        if (near(br->m_E[i].PointAtStart().z, 0) && near(br->m_E[i].PointAtEnd().z, 0)) edge = i;
    f.type({"FilletEdge", "Radius", "0.3"});
    f.run.input(dn::Input::pickedEdge(id, edge, ON_3dPoint::UnsetPoint));
    f.type({"", ""});
    const auto* now = ON_Brep::Cast(f.doc.find(id)->geometry.get());
    CHECK(now && now->IsSolid() && now->m_F.Count() == 6 && dn::brepVolume(*now).value < before);
}

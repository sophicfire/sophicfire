// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Sphere (docs/commands/sphere.md).
#include <cmath>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Meshing.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said = m; }); }
    void pick(const ON_3dPoint& p) { run.input(dn::Input::picked(p)); }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    const ON_Brep* last() const { return doc.objects().empty() ? nullptr : ON_Brep::Cast(doc.objects().back().geometry.get()); }
};

double volume(const ON_Brep& b)
{
    dn::MeshSettings s;
    s.maxDeviation = 0.0005;
    s.maxAngle = 3;
    const dn::DisplayMesh m = dn::meshBrep(b, s);
    double v = 0;
    for (const auto& f : m.faces) {
        auto tri = [&](int i, int j, int k) {
            v += ON_3dVector(m.vertices[size_t(i)]) * ON_CrossProduct(ON_3dVector(m.vertices[size_t(j)]), ON_3dVector(m.vertices[size_t(k)])) / 6;
        };
        tri(f[0], f[1], f[2]);
        if (f[2] != f[3]) tri(f[0], f[2], f[3]);
    }
    return v;
}

// A closed sphere: one face, every vertex (the poles) and edge point r from the centre, the poles along
// `axis`, volume 4/3 pi r^3 (normals out).
bool sphereIs(const ON_Brep* b, const ON_3dPoint& c, double r, ON_3dVector axis = ON_3dVector::ZAxis)
{
    if (!b || !b->IsValid() || !b->IsSolid() || b->m_F.Count() != 1) return false;
    axis.Unitize();
    bool poles = b->m_V.Count() == 2;
    for (int i = 0; i < b->m_V.Count(); ++i) {
        const ON_3dVector d = b->m_V[i].point - c;
        poles = poles && std::abs(std::abs(d * axis) - r) < 1e-9;
    }
    const ON_Surface* s = b->m_F[0].SurfaceOf();
    bool onSphere = true;
    for (int i = 0; i <= 6; ++i)
        for (int j = 0; j <= 6; ++j)
            onSphere = onSphere && std::abs(s->PointAt(s->Domain(0).ParameterAt(i / 6.0), s->Domain(1).ParameterAt(j / 6.0)).DistanceTo(c) - r) < 1e-9;
    const double expect = 4.0 / 3 * ON_PI * r * r * r;
    return poles && onSphere && std::abs(volume(*b) - expect) < 0.002 * expect;
}
// Whether the sphere's seam (its one edge besides the poles) passes through p.
bool seamThrough(const ON_Brep* b, const ON_3dPoint& p)
{
    for (int i = 0; b && i < b->m_E.Count(); ++i) {
        const ON_BrepEdge& e = b->m_E[i];
        if (e.PointAt(e.Domain().Mid()).DistanceTo(p) < 1e-9) return true;
    }
    return false;
}
}  // namespace

TEST(sphere_1_center_radius)
{
    Session s;
    s.type({"Sphere"});
    s.pick(P(1, 2, 3));
    s.pick(P(4, 6, 3));  // radius 5
    CHECK(!s.run.active() && sphereIs(s.last(), P(1, 2, 3), 5));
    CHECK(s.doc.selected().size() == 1);
    // The seam turned to the second point (user request); the poles stay up and down.
    CHECK(seamThrough(s.last(), P(4, 6, 3)));
}

TEST(sphere_2_typed_radius_and_diameter)
{
    Session s;
    s.type({"Sphere", "0,0,0", "4"});
    CHECK(sphereIs(s.last(), P(0, 0, 0), 4) && seamThrough(s.last(), P(4, 0, 0)));  // typed: seam on the x side
    s.type({"Sphere", "10,0,0", "Diameter", "6"});
    CHECK(sphereIs(s.last(), P(10, 0, 0), 3));
}

TEST(sphere_3_diameter_ends)
{
    Session s;
    s.type({"Sphere", "Diameter", "0,0,0", "10,0,0"});
    CHECK(sphereIs(s.last(), P(5, 0, 0), 5));
    s.type({"Sphere", "Diameter", "0,0,0", "0,-6,0"});
    CHECK(sphereIs(s.last(), P(0, -3, 0), 3) && seamThrough(s.last(), P(0, -6, 0)));  // seam at the second end
    // From the flyout button.
    Session t;
    t.run.start("Sphere", "Diameter");
    t.type({"0,0,0", "0,8,0"});
    CHECK(sphereIs(t.last(), P(0, 4, 0), 4));
}

TEST(sphere_4_three_points_on_the_equator)
{
    Session s;
    s.type({"Sphere", "3Point", "5,0,0", "0,-5,0", "-5,0,0"});  // clockwise: still poles up and down
    CHECK(sphereIs(s.last(), P(0, 0, 0), 5));
    // A tilted circle: the poles along its normal.
    Session t;
    t.run.start("Sphere", "3Point");
    t.type({"3,0,0", "0,3,3", "-3,0,0"});
    // The circle through these three: in the plane y = z, centre (0, 0.75, 0.75), radius sqrt(10.125).
    CHECK(sphereIs(t.last(), P(0, 0.75, 0.75), std::sqrt(10.125), ON_3dVector(0, -1, 1)));
}

TEST(sphere_5_other_construction_plane)
{
    Session s;
    s.run.setCPlane(ON_Plane(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::ZAxis));  // Front
    s.type({"Sphere", "0,0", "2"});
    CHECK(sphereIs(s.last(), P(0, 0, 0), 2, ON_3dVector(0, -1, 0)));
}

TEST(sphere_6_refused_and_escape)
{
    Session s;
    s.type({"Sphere", "0,0", "0"});
    CHECK(s.run.active());
    s.run.input(dn::Input::escape());
    s.type({"Sphere", "3Point", "0,0", "1,0", "2,0"});
    CHECK(s.run.active());
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && s.doc.objects().empty());
}

TEST(sphere_8_box_minus_sphere)
{
    Session s;
    s.type({"Box", "0,0,0", "10,10,0", "10"});
    s.type({"Sphere", "10,10,10", "4"});  // takes an eighth out of the corner
    const auto box = s.doc.objects()[0].id, sph = s.doc.objects()[1].id;
    s.doc.setSelection({box});
    s.type({"BooleanDifference"});
    s.doc.setSelection({sph});
    s.type({""});
    CHECK(s.doc.objects().size() == 1 && s.last() && s.last()->IsSolid());
    const double expect = 1000 - 4.0 / 3 * ON_PI * 64 / 8;
    CHECK(s.last() && std::abs(volume(*s.last()) - expect) < 0.002 * expect);
}

TEST(sphere_9_saved_and_reopened)
{
    Session s;
    s.type({"Sphere", "1,2,3", "2.5"});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_sphere.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const auto* b = back.objects().empty() ? nullptr : ON_Brep::Cast(back.objects()[0].geometry.get());
    CHECK(sphereIs(b, P(1, 2, 3), 2.5));
    std::filesystem::remove(path);
}

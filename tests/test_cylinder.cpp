// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Cylinder (docs/commands/cylinder.md).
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
    const ON_Brep* last() const { return doc.objects().empty() ? nullptr : ON_Brep::Cast(doc.objects().back().geometry.get()); }
};

// The circle the side face is built on: its axis from the centre of one cap to the other, and radius.
bool cylinderIs(const ON_Brep* b, const ON_3dPoint& bottom, const ON_3dPoint& top, double r)
{
    if (!b || !b->IsValid() || !b->IsSolid() || b->m_F.Count() != 3) return false;
    // Volume: a fine display mesh (positive: normals out).
    dn::MeshSettings s;
    s.maxDeviation = 0.0005;
    s.maxAngle = 3;
    const dn::DisplayMesh m = dn::meshBrep(*b, s);
    double v = 0;
    for (const auto& f : m.faces) {
        auto tri = [&](int i, int j, int k) {
            v += ON_3dVector(m.vertices[size_t(i)]) * ON_CrossProduct(ON_3dVector(m.vertices[size_t(j)]), ON_3dVector(m.vertices[size_t(k)])) / 6;
        };
        tri(f[0], f[1], f[2]);
        if (f[2] != f[3]) tri(f[0], f[2], f[3]);
    }
    const double expect = ON_PI * r * r * bottom.DistanceTo(top);
    // Every point of the side is r from the axis; the ends lie on the planes through bottom and top.
    ON_3dVector axis = top - bottom;
    axis.Unitize();
    const ON_BoundingBox bb = b->BoundingBox();
    bool onAxis = true;
    for (const ON_3dPoint& c : {bb.m_min, bb.m_max}) {
        const double along = (c - bottom) * axis;
        onAxis = onAxis && along > -1e-6 && along < bottom.DistanceTo(top) + 1e-6;
    }
    for (int i = 0; i < b->m_V.Count(); ++i) {
        const ON_3dVector d = b->m_V[i].point - bottom;
        const double radial = (d - (d * axis) * axis).Length();
        onAxis = onAxis && std::abs(radial - r) < 1e-6;
    }
    return onAxis && std::abs(v - expect) < 0.002 * expect;
}
}  // namespace

TEST(cylinder_1_center_radius_height)
{
    Session s;
    s.run.typed("Cylinder");
    s.pick(P(0, 0));
    s.pick(P(3, 4));  // radius 5
    s.pick(P(1, 1, 10));
    CHECK(!s.run.active() && cylinderIs(s.last(), P(0, 0, 0), P(0, 0, 10), 5));
    CHECK(s.doc.selected().size() == 1);
    // The seam on the construction plane's x side.
    const ON_Brep* b = s.last();
    bool seamOnX = false;
    for (int i = 0; b && i < b->m_V.Count(); ++i) seamOnX = seamOnX || b->m_V[i].point.DistanceTo(P(5, 0, 0)) < 1e-9;
    CHECK(seamOnX);
}

TEST(cylinder_2_diameter_and_numbers)
{
    Session s;
    s.run.typed("Cylinder");
    s.run.typed("2,3,1");
    s.run.typed("Diameter");
    s.run.typed("8");
    s.run.typed("6");
    CHECK(cylinderIs(s.last(), P(2, 3, 1), P(2, 3, 7), 4));
}

TEST(cylinder_3_downwards)
{
    Session s;
    s.run.typed("Cylinder");
    s.run.typed("0,0,0");
    s.run.typed("2");
    s.run.typed("-5");
    CHECK(cylinderIs(s.last(), P(0, 0, 0), P(0, 0, -5), 2));
    s.run.typed("Cylinder");
    s.pick(P(0, 0));
    s.pick(P(2, 0));
    s.run.preview(P(1, 1, -1));
    s.run.typed("5");  // toward the cursor, below
    CHECK(cylinderIs(s.last(), P(0, 0, 0), P(0, 0, -5), 2));
}

TEST(cylinder_4_both_sides)
{
    Session s;
    s.run.typed("Cylinder");
    s.pick(P(0, 0));
    s.run.typed("3");
    s.run.typed("BothSides");
    s.run.typed("4");
    CHECK(cylinderIs(s.last(), P(0, 0, -4), P(0, 0, 4), 3));
}

TEST(cylinder_5_2point_3point_vertical)
{
    Session s;
    s.run.typed("Cylinder");
    s.run.typed("2Point");
    s.pick(P(0, 0));
    s.pick(P(10, 0));
    s.run.typed("3");
    CHECK(cylinderIs(s.last(), P(5, 0, 0), P(5, 0, 3), 5));
    // 3Point, picked clockwise: still up by default.
    s.run.typed("Cylinder");
    s.run.typed("3Point");
    s.pick(P(0, 5));
    s.pick(P(5, 0));
    s.pick(P(0, -5));
    s.run.typed("2");
    CHECK(cylinderIs(s.last(), P(0, 0, 0), P(0, 0, 2), 5));
    // Vertical: an upright circle through (0,0,4) round (0,0,0); the axis lies along y here.
    s.run.typed("Cylinder");
    s.run.typed("Vertical");
    s.pick(P(0, 0));
    s.pick(P(0, 0, 4));  // radius 4, in the plane holding the cplane normal
    s.pick(P(0, 0, 0) + 7 * ON_3dVector(0, 1, 0));
    const ON_Brep* b = s.last();
    CHECK(b && b->IsSolid());
    const ON_BoundingBox bb = b ? b->BoundingBox() : ON_BoundingBox();
    CHECK(b && std::abs(bb.m_max.z - 4) < 1e-9 && std::abs(bb.m_min.z + 4) < 1e-9 && std::abs((bb.m_max.y - bb.m_min.y) - 7) < 1e-9);
}

TEST(cylinder_6_other_construction_plane)
{
    Session s;
    s.run.setCPlane(ON_Plane(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::ZAxis));  // Front: normal -y
    s.run.typed("Cylinder");
    s.pick(P(0, 0, 0));
    s.run.typed("2");
    s.run.typed("5");
    CHECK(cylinderIs(s.last(), P(0, 0, 0), P(0, -5, 0), 2));
}

TEST(cylinder_7_height_line_from_the_last_point)
{
    // In the view the base was drawn in, the cursor's distance from this line's start is the height.
    Session s;
    s.run.typed("Cylinder");
    s.pick(P(0, 0));
    s.pick(P(3, 4));
    const auto line = s.run.prompt().constrainTo;
    CHECK(line && line->from.DistanceTo(P(3, 4)) < 1e-9 && std::abs(line->Direction().x) < 1e-12 && std::abs(line->Direction().y) < 1e-12);
}

TEST(cylinder_8_zero_and_escape)
{
    Session s;
    s.run.typed("Cylinder");
    s.pick(P(0, 0));
    s.run.typed("0");
    CHECK(s.run.active());
    s.run.typed("2");
    s.run.typed("0");
    CHECK(s.run.active() && s.said.find("must not be zero") != std::string::npos);
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && s.doc.objects().empty());
}

TEST(cylinder_9_drilling_a_box)
{
    Session s;
    s.run.typed("Box");
    s.run.typed("0,0,0");
    s.run.typed("10,10,0");
    s.run.typed("10");
    s.run.typed("Cylinder");
    s.run.typed("5,5,-2");
    s.run.typed("3");
    s.run.typed("14");
    const auto box = s.doc.objects()[0].id, cyl = s.doc.objects()[1].id;
    s.doc.setSelection({box});
    s.run.typed("BooleanDifference");
    s.doc.setSelection({cyl});
    s.run.typed("");
    CHECK(s.doc.objects().size() == 1 && s.last() && s.last()->IsSolid());
    CHECK(s.last() && std::abs(dn::meshVolume(*s.last()) - (1000 - ON_PI * 90)) < 0.005 * 1000);
}

TEST(cylinder_10_saved_and_reopened)
{
    Session s;
    s.run.typed("Cylinder");
    s.run.typed("1,2,3");
    s.run.typed("2");
    s.run.typed("4");
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_cylinder.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const auto* b = back.objects().empty() ? nullptr : ON_Brep::Cast(back.objects()[0].geometry.get());
    CHECK(cylinderIs(b, P(1, 2, 3), P(1, 2, 7), 2));
    std::filesystem::remove(path);
}

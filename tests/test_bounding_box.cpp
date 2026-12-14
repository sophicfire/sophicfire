// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// BoundingBox (docs/commands/bounding_box.md, section 5).
#include <cmath>
#include <memory>

#include "core/BoundingBox.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double tol = 1e-6) { return std::abs(a - b) < tol; }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    // BoundingBox on `ids` (selected first), with typed options; the objects it made (selected after).
    std::vector<dn::ObjectId> box(std::vector<dn::ObjectId> ids, std::initializer_list<const char*> options = {},
                                  const char* args = "")
    {
        if (options.size() == 0) {
            doc.setSelection(ids);
            run.start("BoundingBox", args);
        } else {
            doc.clearSelection();
            run.start("BoundingBox", args);
            for (const char* o : options) run.typed(o);
            doc.setSelection(ids);
            run.typed("");
        }
        return doc.selected();
    }
    const ON_Geometry* geo(dn::ObjectId id) const { return doc.find(id)->geometry.get(); }
};

ON_BoundingBox worldBox(const ON_Geometry& g)
{
    ON_BoundingBox bb;
    g.GetBoundingBox(bb);
    return bb;
}
std::unique_ptr<ON_Brep> box(const ON_3dPoint& a, const ON_3dPoint& b)
{
    ON_3dPoint c[8] = {P(a.x, a.y, a.z), P(b.x, a.y, a.z), P(b.x, b.y, a.z), P(a.x, b.y, a.z),
                       P(a.x, a.y, b.z), P(b.x, a.y, b.z), P(b.x, b.y, b.z), P(a.x, b.y, b.z)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
}  // namespace

TEST(bounding_box_1_sphere)
{
    Session s;
    std::unique_ptr<ON_Brep> ball(ON_BrepSphere(ON_Sphere(P(0, 0), 5)));
    const auto id = s.doc.add(*ball);
    const auto made = s.box({id});
    CHECK(made.size() == 1 && made[0] != id && s.doc.objects().size() == 2);
    const auto* b = made.empty() ? nullptr : ON_Brep::Cast(s.geo(made[0]));
    CHECK(b && b->IsSolid());
    if (b) {
        const ON_BoundingBox bb = worldBox(*b);
        CHECK(near(bb.m_min.x, -5) && near(bb.m_max.x, 5) && near(bb.m_min.z, -5) && near(bb.m_max.z, 5));
    }
    CHECK(s.said.find("Bounding box: 10 x 10 x 10 mm (World).") != std::string::npos);
    // 8: one undo takes the box away; the ball stays.
    s.run.typed("Undo");
    CHECK(s.doc.objects().size() == 1 && s.doc.find(id));
}

TEST(bounding_box_2_3_together_or_each)
{
    Session s;
    std::unique_ptr<ON_Brep> ball(ON_BrepSphere(ON_Sphere(P(0, 0), 5)));
    const auto a = s.doc.add(*ball);
    const auto b = s.doc.add(*box(P(20, 0, 0), P(22, 3, 4)));
    auto made = s.box({a, b});
    CHECK(made.size() == 1);
    ON_BoundingBox bb = worldBox(*s.geo(made[0]));
    CHECK(near(bb.m_min.x, -5) && near(bb.m_max.x, 22) && near(bb.m_min.z, -5) && near(bb.m_max.z, 5));
    // 3: one each (the option remembered from here on, for this button).
    made = s.box({a, b}, {"EachObject"});
    CHECK(made.size() == 2 && s.said.find("2 bounding boxes made") != std::string::npos);
    made = s.box({a, b});
    CHECK(made.size() == 2);
}

TEST(bounding_box_4_5_flat_and_line)
{
    Session s;
    // 4: a circle in Top: a 6 x 6 square curve.
    const auto circle = s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 3)));
    auto made = s.box({circle});
    const auto* sq = made.size() == 1 ? ON_PolylineCurve::Cast(s.geo(made[0])) : nullptr;
    CHECK(sq && sq->IsClosed() && sq->PointCount() == 5);
    if (sq) {
        const ON_BoundingBox bb = worldBox(*sq);
        CHECK(near(bb.m_min.x, -3) && near(bb.m_max.x, 3) && near(bb.m_min.y, -3) && near(bb.m_max.y, 3) && near(bb.m_max.z, 0));
    }
    // 5: an upright line: a line as long.
    const auto upright = s.doc.add(ON_LineCurve(P(4, 4, 1), P(4, 4, 8)));
    made = s.box({upright});
    const auto* line = made.size() == 1 ? ON_LineCurve::Cast(s.geo(made[0])) : nullptr;
    CHECK(line && near(line->m_line.Length(), 7));
    // 7: a point alone: nothing, and the command says so.
    ON_Point pt(P(1, 2, 3));
    const auto p = s.doc.add(pt);
    const size_t before = s.doc.objects().size();
    s.box({p});
    CHECK(s.doc.objects().size() == before && s.said.find("A point has no size.") != std::string::npos);
    s.run.input(dn::Input::escape());
}

TEST(bounding_box_6_cplane)
{
    // 6: the construction plane turned 45 degrees about z: a 2 x 2 x 1 world box gets a turned box 2.828 square.
    Session s;
    ON_Plane turned = ON_xy_plane;
    turned.Rotate(ON_PI / 4, ON_3dVector::ZAxis);
    s.run.setCPlane(turned);
    const auto id = s.doc.add(*box(P(-1, -1, 0), P(1, 1, 1)));
    auto made = s.box({id}, {}, "CPlane orientation");
    const auto* b = made.size() == 1 ? ON_Brep::Cast(s.geo(made[0])) : nullptr;
    CHECK(b && b->IsSolid());
    CHECK(s.said.find("Bounding box: 2.828 x 2.828 x 1 mm (CPlane).") != std::string::npos);
    if (b) {
        const ON_BoundingBox bb = worldBox(*b);  // its corners lie on the axes, 2 from the middle
        CHECK(near(bb.m_max.x, 2) && near(bb.m_max.y, 2) && near(bb.m_min.z, 0) && near(bb.m_max.z, 1));
    }
    // The left button stays World.
    made = s.box({id});
    CHECK(s.said.find("Bounding box: 2 x 2 x 1 mm (World).") != std::string::npos);
}

TEST(bounding_box_tight_not_control_points)
{
    // A cubic arch whose control points reach y 3 but the curve only 2.25; a sphere turned so its control points
    // stick out: the boxes still fit the shapes.
    ON_3dPoint p[4] = {P(0, 0), P(1, 3), P(2, 3), P(3, 0)};
    ON_NurbsCurve arch;
    arch.CreateClampedUniformNurbs(3, 4, 4, p);
    ON_BoundingBox bb = dn::tightBoxIn({&arch}, ON_xy_plane);
    CHECK(near(bb.m_max.y, 2.25, 1e-9) && near(bb.m_min.y, 0) && near(bb.m_max.x, 3));
    std::unique_ptr<ON_Brep> ball(ON_BrepSphere(ON_Sphere(P(0, 0), 5)));
    ON_Xform r;
    r.Rotation(ON_PI / 4, ON_3dVector(1, 1, 0), ON_3dPoint::Origin);
    ball->Transform(r);
    bb = dn::tightBoxIn({ball.get()}, ON_xy_plane);
    CHECK(near(bb.m_min.x, -5, 1e-7) && near(bb.m_max.x, 5, 1e-7) && near(bb.m_min.z, -5, 1e-7) && near(bb.m_max.z, 5, 1e-7));
    // A trimmed face: a disc with a hole stays the disc's size (the hole's edge is inside it).
    std::unique_ptr<ON_Brep> cyl(ON_BrepCylinder(ON_Cylinder(ON_Circle(P(0, 0), 2), 6), true, true));
    bb = dn::tightBoxIn({cyl.get()}, ON_xy_plane);
    CHECK(near(bb.m_min.x, -2, 1e-7) && near(bb.m_max.y, 2, 1e-7) && near(bb.m_max.z, 6, 1e-7));
}

TEST(bounding_box_output_curves)
{
    // Output=Curves: the box as its frame (bottom and top rectangles, four upright edges), one group; one undo.
    Session s;
    std::unique_ptr<ON_Brep> ball(ON_BrepSphere(ON_Sphere(P(0, 0), 5)));
    const auto id = s.doc.add(*ball);
    const auto made = s.box({id}, {"Output"});
    CHECK(made.size() == 6 && s.doc.objects().size() == 7);
    ON_BoundingBox all;
    int rings = 0, uprights = 0;
    for (auto m : made) {
        const auto* c = ON_Curve::Cast(s.geo(m));
        CHECK(c != nullptr);
        if (!c) continue;
        rings += c->IsClosed() ? 1 : 0;
        uprights += ON_LineCurve::Cast(c) && std::abs(std::abs(c->TangentAt(0).z) - 1) < 1e-9 ? 1 : 0;
        all.Union(worldBox(*c));
        const auto& g = s.doc.find(m)->groups;
        CHECK(g.size() == 1 && g[0] == s.doc.find(made[0])->groups[0]);
    }
    CHECK(rings == 2 && uprights == 4);
    CHECK(near(all.m_min.x, -5) && near(all.m_max.y, 5) && near(all.m_min.z, -5) && near(all.m_max.z, 5));
    CHECK(s.said.find("Bounding box: 10 x 10 x 10 mm (World).") != std::string::npos);
    s.run.typed("Undo");
    CHECK(s.doc.objects().size() == 1);
    // Remembered for this button: the next box is curves too; Solid turns it back.
    CHECK(s.box({id}).size() == 6);
    CHECK(s.box({id}, {"Solid"}).size() == 1);
}

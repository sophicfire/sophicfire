// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Ellipse (docs/commands/ellipse.md).
#include <cmath>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Snap.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(100 + 10 * p.x, 100 - 10 * p.y); };

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    const ON_Curve* curve() const
    {
        for (const auto& o : doc.objects())
            if (const auto* c = ON_Curve::Cast(o.geometry.get())) return c;
        return nullptr;
    }
    std::vector<ON_3dPoint> points() const
    {
        std::vector<ON_3dPoint> v;
        for (const auto& o : doc.objects())
            if (const auto* p = ON_Point::Cast(o.geometry.get())) v.push_back(p->point);
        return v;
    }
};
bool near(double a, double b, double tol = 1e-6) { return std::abs(a - b) <= tol; }
bool same(const ON_3dPoint& a, const ON_3dPoint& b, double tol = 1e-6) { return a.DistanceTo(b) <= tol; }
// The curve is an exact ellipse with these half axes and centre (order of the axes free).
bool isEllipse(const ON_Curve* c, double a, double b, const ON_3dPoint& centre)
{
    const auto found = c ? dn::exactEllipse(*c, 1e-6) : std::nullopt;
    if (!found) return false;
    const ON_Ellipse& e = *found;
    const double r0 = std::max(e.radius[0], e.radius[1]), r1 = std::min(e.radius[0], e.radius[1]);
    return near(r0, std::max(a, b)) && near(r1, std::min(a, b)) && same(e.plane.origin, centre);
}
}  // namespace

TEST(ellipse_1_from_center)
{
    Session s;
    s.type({"Ellipse", "0,0", "5,0", "0,3"});
    CHECK(!s.run.active() && isEllipse(s.curve(), 5, 3, P(0, 0)));
    if (const ON_Curve* c = s.curve()) CHECK(near(dn::arcLength(*c, c->Domain().Min(), c->Domain().Max()), 25.5270, 1e-3));
}

TEST(ellipse_2_second_axis_by_distance)
{
    Session s;
    s.type({"Ellipse", "0,0", "5,0", "2,3"});
    CHECK(isEllipse(s.curve(), 5, 3, P(0, 0)));
}

TEST(ellipse_3_diameter)
{
    Session s;
    s.type({"Ellipse", "Diameter", "-5,0", "5,0", "0,3"});
    CHECK(isEllipse(s.curve(), 5, 3, P(0, 0)));
}

TEST(ellipse_4_corner)
{
    Session s;
    s.type({"Ellipse", "Corner", "0,0", "10,6"});
    const ON_Curve* c = s.curve();
    CHECK(isEllipse(c, 5, 3, P(5, 3)));
    if (c) {
        ON_BoundingBox bb;
        c->GetTightBoundingBox(bb);
        CHECK(same(bb.m_min, P(0, 0), 1e-6) && same(bb.m_max, P(10, 6), 1e-6));
    }
}

TEST(ellipse_5_from_foci)
{
    Session s;
    s.type({"Ellipse", "FromFoci", "-4,0", "4,0", "0,3"});
    CHECK(isEllipse(s.curve(), 5, 3, P(0, 0)));
}

TEST(ellipse_6_vertical)
{
    Session s;
    s.type({"Ellipse", "Vertical", "0,0", "5,0", "0,0,3"});
    const ON_Curve* c = s.curve();
    CHECK(isEllipse(c, 5, 3, P(0, 0)));
    if (c) {
        ON_BoundingBox bb;
        c->GetTightBoundingBox(bb);
        CHECK(near(bb.m_max.z, 3) && near(bb.m_min.z, -3) && near(bb.m_max.y, 0) && near(bb.m_min.y, 0));
    }
}

TEST(ellipse_7_deformable)
{
    Session s;
    s.type({"Ellipse", "Deformable", "0,0", "5,0", "0,3"});
    const auto* nc = ON_NurbsCurve::Cast(s.curve());
    CHECK(nc && nc->Degree() == 3 && !nc->IsRational() && nc->IsClosed() && nc->IsPeriodic());
    if (nc) {
        CHECK(nc->CVCount() - (nc->Order() - 1) == 12);  // 12 distinct control points
        // Close to the exact ellipse everywhere.
        double worst = 0;
        for (int i = 0; i < 200; ++i) {
            const ON_3dPoint q = nc->PointAt(nc->Domain().ParameterAt(i / 200.0));
            const double v = (q.x / 5) * (q.x / 5) + (q.y / 3) * (q.y / 3);
            worst = std::max(worst, std::abs(v - 1));
        }
        CHECK(worst < 0.03);
    }
    // PointCount: 16 next time.
    Session t;
    t.type({"Ellipse", "Deformable", "PointCount", "16", "0,0", "5,0", "0,3"});
    const auto* n2 = ON_NurbsCurve::Cast(t.curve());
    CHECK(n2 && n2->CVCount() - (n2->Order() - 1) == 16);
    Session u;
    u.type({"Ellipse", "Deformable", "PointCount", "12", ""});  // back to 12 for other tests
}

TEST(ellipse_8_mark_foci)
{
    Session s;
    s.type({"Ellipse", "MarkFoci", "0,0", "5,0", "0,3"});
    const auto pts = s.points();
    CHECK(pts.size() == 2);
    if (pts.size() == 2)
        CHECK((same(pts[0], P(-4, 0)) && same(pts[1], P(4, 0))) || (same(pts[0], P(4, 0)) && same(pts[1], P(-4, 0))));
}

TEST(ellipse_9_cen_and_quad_snaps)
{
    Session s;
    s.type({"Ellipse", "0,0", "5,0", "0,3"});
    dn::SnapSettings set;
    set.on = {dn::SnapKind::Cen, dn::SnapKind::Quad};
    auto r = dn::findSnap(s.doc, top, top(P(0.2, 0.3)), set);
    CHECK(r.kind == dn::SnapKind::Cen && same(r.point, P(0, 0)));
    r = dn::findSnap(s.doc, top, top(P(0.3, 3.1)), set);
    CHECK(r.kind == dn::SnapKind::Quad && same(r.point, P(0, 3)));
    r = dn::findSnap(s.doc, top, top(P(-5.1, 0.2)), set);
    CHECK(r.kind == dn::SnapKind::Quad && same(r.point, P(-5, 0)));
}

TEST(ellipse_10_rejects_cancel_undo)
{
    Session s;
    s.type({"Ellipse", "0,0", "0,0"});
    CHECK(s.run.active());  // a zero first axis is refused
    s.type({"5,0", "5,0"});  // second axis zero: refused
    CHECK(s.run.active() && !s.curve());
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && !s.curve());
    s.type({"Ellipse", "0,0", "5", "3"});  // typed half axes
    CHECK(isEllipse(s.curve(), 5, 3, P(0, 0)));
    s.type({"Undo"});
    CHECK(!s.curve());
}

TEST(ellipse_11_file)
{
    Session s;
    s.type({"Ellipse", "0,0", "5,0", "0,3"});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_ellipse.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const ON_Curve* c = nullptr;
    for (const auto& o : back.objects())
        if (const auto* x = ON_Curve::Cast(o.geometry.get())) c = x;
    CHECK(isEllipse(c, 5, 3, P(0, 0)));
    std::filesystem::remove(path);
}

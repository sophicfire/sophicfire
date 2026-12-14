// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Line, Angled / Bisector / FourPoint / Normal (docs/commands/line_options_1.md, section 5).
#include <cmath>
#include <memory>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double tol = 1e-9) { return a.DistanceTo(b) <= tol; }
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    void type(std::initializer_list<const char*> lines)
    {
        for (const char* l : lines) run.typed(l);
    }
    const ON_LineCurve* last() const
    {
        return doc.objects().empty() ? nullptr : ON_LineCurve::Cast(doc.objects().back().geometry.get());
    }
};
}  // namespace

TEST(line_options_1_2_angled)
{
    // 1: reference along x, 30 degrees, from the origin, 10 long.
    Session s;
    s.type({"Line", "Angled", "0,0", "10,0", "30", "0,0", "10"});
    CHECK(s.last() && near(s.last()->m_line.to, P(10 * std::cos(ON_PI / 6), 5), 1e-9));
    // 2: reference along y, 90 degrees: along -x (picked end: only its distance along that way counts).
    Session t;
    t.type({"Line", "Angled", "0,0", "0,10", "90", "0,0", "-7,3"});
    CHECK(t.last() && near(t.last()->m_line.to, P(-7, 0)));
    // 8: Angled, BothSides from the menu: 5 each way from the middle.
    Session u;
    u.run.start("Line", "Angled, BothSides");
    u.type({"0,0", "10,0", "30", "0,0", "5"});
    CHECK(u.last() && near(u.last()->m_line.PointAt(0.5), P(0, 0)) && std::abs(u.last()->m_line.Length() - 10) < 1e-9);
}

TEST(line_options_3_5_bisector_fourpoint)
{
    // 3: corner (0,0), sides towards (10,0) and (0,10), 5 * sqrt 2 long: to (5,5).
    Session s;
    s.type({"Line", "Bisector", "0,0", "10,0", "0,10", "7.0710678118654755"});
    CHECK(s.last() && near(s.last()->m_line.to, P(5, 5), 1e-9));
    // 4: a straight angle: across it (along y).
    Session t;
    t.type({"Line", "Bisector", "0,0", "10,0", "-10,0", "4"});
    CHECK(t.last() && std::abs(std::abs(t.last()->m_line.to.y) - 4) < 1e-9 && std::abs(t.last()->m_line.to.x) < 1e-9);
    // A zero angle: refused.
    Session z;
    z.type({"Line", "Bisector", "0,0", "10,0", "20,0"});
    CHECK(z.run.active() && z.doc.objects().empty());
    // 5: direction (0,0) -> (3,4), from (10,10), 5 long: to (13,14).
    Session f;
    f.run.start("Line", "From 4 Points");
    f.type({"0,0", "3,4", "10,10", "5"});
    CHECK(f.last() && near(f.last()->m_line.to, P(13, 14)));
}

TEST(line_options_6_7_normal_10_undo)
{
    // 6: a ball of radius 5, a point on it, 2 long: outwards, 7 from the middle; 7: -2 inwards.
    Session s;
    const auto ball = s.doc.add(*std::unique_ptr<ON_Brep>(ON_BrepSphere(ON_Sphere(P(0, 0, 0), 5))));
    ON_3dVector dir(1, 2, 2);
    dir.Unitize();
    const ON_3dPoint on(dir * 5);
    s.type({"Line", "Normal"});
    s.run.input(dn::Input::pickedFace(ball, 0, on));
    s.type({"2"});
    CHECK(s.last() && near(s.last()->m_line.from, on, 1e-6) && std::abs(ON_3dVector(s.last()->m_line.to).Length() - 7) < 1e-6);
    s.type({"Line", "Normal"});
    s.run.input(dn::Input::pickedFace(ball, 0, on));
    s.type({"-2"});
    CHECK(s.last() && std::abs(ON_3dVector(s.last()->m_line.to).Length() - 3) < 1e-6);
    // Flip: the other way again.
    s.type({"Line", "Normal", "Flip"});
    s.run.input(dn::Input::pickedFace(ball, 0, on));
    s.type({"2"});
    CHECK(s.last() && std::abs(ON_3dVector(s.last()->m_line.to).Length() - 3) < 1e-6);
    // 10: undone: gone.
    const size_t before = s.doc.objects().size();
    s.doc.undo();
    CHECK(s.doc.objects().size() == before - 1);
}

TEST(line_options_end_on_the_line)
{
    // The last point of a line whose direction is set lies on that line, so any view (Perspective too) gives a point on
    // it: the prompt says so.
    Session s;
    const auto ball = s.doc.add(*std::unique_ptr<ON_Brep>(ON_BrepSphere(ON_Sphere(P(0, 0, 0), 5))));
    const ON_3dPoint top(0, 0, 5);
    s.type({"Line", "Normal"});
    s.run.input(dn::Input::pickedFace(ball, 0, top));
    const auto line = s.run.prompt().constrainTo;
    CHECK(line && near(line->from, top, 1e-6) && std::abs(line->Direction().z) > 0.999 && std::abs(line->Direction().x) < 1e-6);
    // A point on that line 3 above the top: a line 3 long.
    const dn::Preview pv = s.run.preview(P(0, 0, 8));
    CHECK(pv.shapes.size() == 1 && std::abs(pv.shapes[0].front().DistanceTo(pv.shapes[0].back()) - 3) < 1e-6);
    s.run.input(dn::Input::escape());
    // Vertical too, along the construction plane's normal from the start.
    Session v;
    v.type({"Line", "Vertical", "2,3,0"});
    const auto up = v.run.prompt().constrainTo;
    CHECK(up && near(up->from, P(2, 3, 0)) && std::abs(up->Direction().z) > 0.999);
    // A plain line: free.
    Session f;
    f.type({"Line", "0,0,0"});
    CHECK(!f.run.prompt().constrainTo);
}

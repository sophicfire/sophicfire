// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Revolve (docs/commands/revolve.md, section 6).
#include <cmath>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/File3dm.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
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
    // Revolve `curve` round the z axis with the given angle inputs.
    void revolveZ(dn::ObjectId curve, std::initializer_list<const char*> angle)
    {
        doc.setSelection({curve});
        type({"Revolve", "0,0,0", "0,0,1"});
        type(angle);
    }
};
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
// Every sampled point of every face satisfies `f`.
template <class F> bool everywhere(const ON_Brep& b, F f)
{
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        const ON_Surface* s = b.m_F[fi].SurfaceOf();
        for (int i = 0; i <= 12; ++i)
            for (int j = 0; j <= 12; ++j)
                if (!f(s->PointAt(s->Domain(0).ParameterAt(i / 12.0), s->Domain(1).ParameterAt(j / 12.0)))) return false;
    }
    return true;
}
}  // namespace

TEST(revolve_1_cylinder)
{
    Session s;
    s.revolveZ(s.add(ON_LineCurve(P(5, 0, 0), P(5, 0, 10))), {""});
    const auto* b = s.brep();
    CHECK(b && b->IsValid() && b->m_F.Count() == 1 && !b->IsSolid());
    CHECK(b && everywhere(*b, [](const ON_3dPoint& p) { return std::abs(std::hypot(p.x, p.y) - 5) < 1e-9; }));
}

TEST(revolve_2_cone)
{
    Session s;
    s.revolveZ(s.add(ON_LineCurve(P(5, 0, 0), P(0, 0, 10))), {""});
    const auto* b = s.brep();
    CHECK(b && b->IsValid());
    // r = 5 (1 - z / 10)
    CHECK(b && everywhere(*b, [](const ON_3dPoint& p) { return std::abs(std::hypot(p.x, p.y) - 5 * (1 - p.z / 10)) < 1e-9; }));
}

TEST(revolve_3_sphere_is_a_solid)
{
    Session s;
    // Half circle in the xz plane, from the top of the z axis round to the bottom.
    ON_Arc half(ON_Circle(ON_Plane(P(0, 0, 0), ON_3dVector(0, 0, 1), ON_3dVector(1, 0, 0)), 5), ON_PI);
    s.revolveZ(s.add(ON_ArcCurve(half)), {""});
    const auto* b = s.brep();
    CHECK(b && b->IsValid() && b->IsSolid());
    CHECK(b && std::abs(dn::untrimmedVolume(*b) - 4.0 / 3 * ON_PI * 125) < 1e-6);
    CHECK(b && everywhere(*b, [](const ON_3dPoint& p) { return std::abs(ON_3dVector(p).Length() - 5) < 1e-9; }));
}

TEST(revolve_4_torus_is_a_solid)
{
    Session s;
    ON_Circle c(ON_Plane(P(10, 0, 0), ON_3dVector(1, 0, 0), ON_3dVector(0, 0, 1)), 3);
    s.revolveZ(s.add(ON_ArcCurve(c)), {"FullCircle"});
    const auto* b = s.brep();
    CHECK(b && b->IsValid() && b->IsSolid());
    CHECK(b && std::abs(dn::untrimmedVolume(*b) - 2 * ON_PI * ON_PI * 10 * 9) < 1e-6);
}

TEST(revolve_5_cup_profile_is_a_polysurface)
{
    Session s;
    s.type({"Polyline", "0,0,0", "4,0,0", "5,0,8", ""});  // bottom on the axis, then the wall
    s.revolveZ(s.doc.objects().back().id, {""});
    const auto* b = s.brep();
    CHECK(b && b->IsValid() && b->m_F.Count() == 2 && !b->IsSolid());
    int naked = 0;
    for (int i = 0; b && i < b->m_E.Count(); ++i) naked += b->m_E[i].m_ti.Count() == 1 ? 1 : 0;
    CHECK(naked == 1);  // only the rim is open: the bottom and wall share their circle
}

TEST(revolve_6_and_7_partial_turns)
{
    Session s;
    s.revolveZ(s.add(ON_LineCurve(P(5, 0, 0), P(5, 0, 10))), {"90"});
    const auto* b = s.brep();
    CHECK(b && b->IsValid() && !b->IsSolid());
    bool reachesY = false, staysOut = true;
    everywhere(*b, [&](const ON_3dPoint& p) {
        reachesY = reachesY || (std::abs(p.y - 5) < 1e-9 && std::abs(p.x) < 1e-9);
        staysOut = staysOut && p.x > -1e-9 && p.y > -1e-9;  // the first quarter: +x round to +y
        return true;
    });
    CHECK(reachesY && staysOut);
    Session t;
    t.revolveZ(t.add(ON_LineCurve(P(5, 0, 0), P(5, 0, 10))), {"-90"});
    bool negY = true;
    everywhere(*t.brep(), [&](const ON_3dPoint& p) {
        negY = negY && p.y < 1e-9;
        return true;
    });
    CHECK(negY);
}

TEST(revolve_8_refused)
{
    Session s;
    const auto l = s.add(ON_LineCurve(P(5, 0, 0), P(5, 0, 10)));
    s.revolveZ(l, {"0"});
    CHECK(s.run.active() && !s.brep());
    s.run.input(dn::Input::escape());
    s.doc.setSelection({l});
    s.type({"Revolve", "0,0,0", "0,0,0"});  // the same point twice
    CHECK(s.run.active() && s.run.prompt().text == "End of revolve axis");
    s.run.input(dn::Input::escape());
    const auto on = s.add(ON_LineCurve(P(0, 0, 0), P(0, 0, 10)));
    s.revolveZ(on, {""});  // on the axis: nothing
    CHECK(!s.brep());
}

TEST(revolve_9_crossing_the_axis_warns)
{
    std::string why;
    auto b = dn::revolveCurve(ON_LineCurve(P(-5, 0, 0), P(5, 0, 10)), ON_Line(P(0, 0, 0), P(0, 0, 1)), 2 * ON_PI, 0.001, why);
    CHECK(b && why.find("crosses the axis") != std::string::npos);
}

TEST(revolve_10_preview)
{
    Session s;
    s.doc.setSelection({s.add(ON_LineCurve(P(5, 0, 0), P(5, 0, 10)))});
    s.type({"Revolve", "0,0,0"});
    auto pv = s.run.preview(P(0, 0, 4));
    CHECK(pv.guides.size() == 1);
    s.type({"0,0,1"});
    pv = s.run.preview(P(0, 5, 0));
    CHECK(!pv.shapes.empty() && pv.readout == "90.00°");
    s.run.input(dn::Input::picked(P(0, 5, 0)));  // a picked point gives the angle too
    CHECK(!s.run.active() && s.brep());
}

TEST(revolve_11_escape_and_undo)
{
    Session s;
    const auto l = s.add(ON_LineCurve(P(5, 0, 0), P(5, 0, 10)));
    s.doc.setSelection({l});
    s.type({"Revolve", "0,0,0", "0,0,1"});
    s.run.input(dn::Input::escape());
    CHECK(!s.brep());
    s.revolveZ(l, {""});
    CHECK(s.brep());
    s.type({"Undo"});
    CHECK(!s.brep() && s.doc.find(l));
}

TEST(revolve_12_saved_and_reopened)
{
    Session s;
    ON_Arc half(ON_Circle(ON_Plane(P(0, 0, 0), ON_3dVector(0, 0, 1), ON_3dVector(1, 0, 0)), 5), ON_PI);
    s.revolveZ(s.add(ON_ArcCurve(half)), {""});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_revolve.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const ON_Brep* b = nullptr;
    for (const auto& o : back.objects())
        if (const auto* bb = ON_Brep::Cast(o.geometry.get())) b = bb;
    CHECK(b && b->IsValid() && b->IsSolid() && std::abs(dn::untrimmedVolume(*b) - 4.0 / 3 * ON_PI * 125) < 1e-6);
    std::filesystem::remove(path);
}

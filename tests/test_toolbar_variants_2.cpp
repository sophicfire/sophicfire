// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Toolbar variants (2): Conic Perpendicular / Tangent at start / Tangent at start and end; ExtrudeCrvAlongCrv and
// ExtrudeSrfAlongCrv SubCurve (docs/commands/toolbar_variants_2.md, section 5).
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId line(const ON_3dPoint& a, const ON_3dPoint& b) { return doc.add(ON_LineCurve(a, b)); }
    void pick(dn::ObjectId id, const ON_3dPoint& at) { run.input(dn::Input::pickedCurve(id, at)); }
    const ON_NurbsCurve* conic() const
    {
        for (const auto& o : doc.objects())
            if (const auto* n = ON_NurbsCurve::Cast(o.geometry.get())) return n;
        return nullptr;
    }
    size_t conics() const
    {
        size_t n = 0;
        for (const auto& o : doc.objects()) n += ON_NurbsCurve::Cast(o.geometry.get()) != nullptr;
        return n;
    }
};

ON_3dVector unit(ON_3dVector v)
{
    v.Unitize();
    return v;
}
bool parallel(const ON_3dVector& a, const ON_3dVector& b) { return ON_CrossProduct(unit(a), unit(b)).Length() < 1e-9; }
ON_3dVector startTangent(const ON_Curve& c) { return unit(c.TangentAt(c.Domain()[0])); }
ON_3dVector endTangent(const ON_Curve& c) { return unit(c.TangentAt(c.Domain()[1])); }

// A square face 10 x 10 in z = 0 with its corner at the origin.
ON_Brep square()
{
    auto* ps = new ON_PlaneSurface(ON_xy_plane);
    ps->SetExtents(0, ON_Interval(0, 10), true);
    ps->SetExtents(1, ON_Interval(0, 10), true);
    ON_Brep b;
    ON_Surface* s = ps;
    b.Create(s);
    return b;
}
}  // namespace

// 1: Tangent at start on a line: the conic leaves along the line (same direction, within 1e-9).
TEST(toolbar_variants_2_conic_tangent_at_start)
{
    Session s;
    const auto l = s.line(P(0, 0), P(10, 0));
    CHECK(s.run.start("Conic", "Tangent at start"));
    CHECK(s.run.prompt().pickCurve);
    s.pick(l, P(10, 0));
    CHECK(s.run.active() && has(s.run.promptLine(), "End of conic"));
    s.type({"20,10,0"});
    // The apex lies on the start's line: a point off it is taken onto it.
    CHECK(s.run.prompt().constrainTo.has_value());
    s.type({"15,3,0", "0.5"});
    CHECK(!s.run.active());
    const auto* c = s.conic();
    CHECK(c != nullptr);
    if (!c) return;
    CHECK(c->PointAtStart().DistanceTo(P(10, 0)) < 1e-9 && c->PointAtEnd().DistanceTo(P(20, 10)) < 1e-9);
    CHECK((startTangent(*c) - ON_3dVector(1, 0, 0)).Length() < 1e-9);
    CHECK(c->CV(1) && P(c->CV(1)[0] / c->Weight(1), c->CV(1)[1] / c->Weight(1)).DistanceTo(P(15, 0)) < 1e-9);
}

// 2: Perpendicular: the conic leaves square to the line, towards the end's side.
TEST(toolbar_variants_2_conic_perpendicular)
{
    Session s;
    const auto l = s.line(P(0, 0), P(10, 0));
    CHECK(s.run.start("Conic", "Perpendicular"));
    s.pick(l, P(5, 0));
    s.type({"15,10,0", "5,6,0", "0.4"});
    CHECK(!s.run.active());
    const auto* c = s.conic();
    CHECK(c != nullptr);
    if (!c) return;
    CHECK(c->PointAtStart().DistanceTo(P(5, 0)) < 1e-9);
    CHECK(std::abs(startTangent(*c) * ON_3dVector(1, 0, 0)) < 1e-9 && startTangent(*c).y > 0);
}

// 3: Tangent at start and end between two lines: tangent at both ends; rho 0.5 is a parabola (middle weight 1).
TEST(toolbar_variants_2_conic_tangent_both_ends)
{
    Session s;
    const auto a = s.line(P(0, 0), P(10, 0)), b = s.line(P(20, 10), P(20, 20));
    CHECK(s.run.start("Conic", "Tangent at start and end"));
    s.pick(a, P(10, 0));
    CHECK(s.run.prompt().pickCurve && has(s.run.promptLine(), "on a curve"));
    s.pick(b, P(20, 10));
    CHECK(s.run.active() && has(s.run.promptLine(), "Rho"));
    s.type({"0.5"});
    CHECK(!s.run.active());
    const auto* c = s.conic();
    CHECK(c != nullptr);
    if (!c) return;
    CHECK(c->PointAtStart().DistanceTo(P(10, 0)) < 1e-9 && c->PointAtEnd().DistanceTo(P(20, 10)) < 1e-9);
    CHECK(parallel(startTangent(*c), ON_3dVector::XAxis) && parallel(endTangent(*c), ON_3dVector::YAxis));
    CHECK(std::abs(c->Weight(1) - 1) < 1e-12);  // a parabola
    CHECK(has(s.said, "parabola"));
}

// The command-line options do the same: Tangent at the start, Tangent again at the end.
TEST(toolbar_variants_2_conic_options)
{
    Session s;
    const auto a = s.line(P(0, 0), P(10, 0)), b = s.line(P(20, 10), P(20, 20));
    s.type({"Conic"});
    CHECK(has(s.run.promptLine(), "Perpendicular") && has(s.run.promptLine(), "Tangent"));
    s.type({"Tangent"});
    s.pick(a, P(10, 0));
    CHECK(has(s.run.promptLine(), "Tangent"));
    s.type({"Tangent"});
    s.pick(b, P(20, 10));
    s.type({""});  // Enter: the rho shown
    CHECK(!s.run.active() && s.conics() == 1);
    // The plain Conic is unchanged: start, apex, end, rho.
    s.type({"Conic", "0,20,0", "5,25,0", "10,20,0", "0.5"});
    CHECK(!s.run.active() && s.conics() == 2);
}

// 4: Two parallel lines, tangent at both ends: said why, nothing made; tangents not in one plane likewise.
TEST(toolbar_variants_2_conic_parallel_and_skew)
{
    Session s;
    const auto a = s.line(P(0, 0), P(10, 0)), b = s.line(P(0, 5), P(10, 5));
    CHECK(s.run.start("Conic", "Tangent at start and end"));
    s.pick(a, P(10, 0));
    s.pick(b, P(5, 5));
    CHECK(s.run.active() && has(s.said, "parallel"));
    CHECK(s.conics() == 0);
    // Out of the plane of the start's tangent and the end.
    const auto up = s.line(P(20, 10, 5), P(20, 10, 15));
    s.pick(up, P(20, 10, 5));
    CHECK(s.run.active() && has(s.said, "one plane"));
    s.run.input(dn::Input::escape());
    CHECK(s.conics() == 0);
}

// 5: SubCurve, a curve along the middle part of a straight path: the extrusion is as long as that part.
TEST(toolbar_variants_2_extrude_crv_sub_curve)
{
    Session s;
    const auto profile = s.line(P(0, 0), P(5, 0));
    const auto path = s.line(P(20, 0, 0), P(20, 0, 10));
    s.doc.setSelection({profile});
    CHECK(s.run.start("ExtrudeCrvAlongCrv", "SubCurve"));
    CHECK(has(s.run.promptLine(), "SubCurve=Yes"));
    s.pick(path, P(20, 0, 1));
    s.type({"20,0,3", "21,0,7"});  // the second point is taken onto the path
    CHECK(!s.run.active());
    const ON_BoundingBox bb = s.doc.objects().back().geometry->BoundingBox();
    CHECK(ON_Brep::Cast(s.doc.objects().back().geometry.get()) != nullptr);
    CHECK(std::abs(bb.m_min.z) < 1e-9 && std::abs(bb.m_max.z - 4) < 1e-9);
    CHECK(std::abs(bb.m_max.x - 5) < 1e-9);
}

// SubCurve on a surface, picked from the far point back: along the part the other way (down).
TEST(toolbar_variants_2_extrude_srf_sub_curve)
{
    Session s;
    const auto f = s.doc.add(square());
    const auto path = s.line(P(20, 0, 0), P(20, 0, 10));
    s.doc.setSelection({f});
    CHECK(s.run.start("ExtrudeSrfAlongCrv", "SubCurve"));
    s.pick(path, P(20, 0, 9));
    s.type({"20,0,7", "20,0,3"});
    CHECK(!s.run.active());
    const auto* b = ON_Brep::Cast(s.doc.objects().back().geometry.get());
    CHECK(b && b->IsSolid());
    const ON_BoundingBox bb = s.doc.objects().back().geometry->BoundingBox();
    CHECK(std::abs(bb.m_min.z + 4) < 1e-9 && std::abs(bb.m_max.z) < 1e-9);
}

// A closed path: the shorter part between the two points (a quarter of the circle, not three quarters).
TEST(toolbar_variants_2_sub_curve_closed_path_shorter)
{
    Session s;
    const auto profile = s.line(P(0, 0, 0), P(0, 0, 1));
    const auto circle = s.doc.add(ON_ArcCurve(ON_Circle(ON_xy_plane, 10)));
    s.doc.setSelection({profile});
    CHECK(s.run.start("ExtrudeCrvAlongCrv", "SubCurve"));
    s.pick(circle, P(10, 0));
    s.type({"10,0,0", "0,10,0"});
    CHECK(!s.run.active());
    const auto* b = ON_Brep::Cast(s.doc.objects().back().geometry.get());
    CHECK(b != nullptr);
    if (!b) return;
    const ON_BoundingBox bb = b->BoundingBox();
    CHECK(std::abs(bb.m_min.x + 10) < 1e-6 && std::abs(bb.m_max.x) < 1e-6);
    CHECK(std::abs(bb.m_min.y) < 1e-6 && std::abs(bb.m_max.y - 10) < 1e-6);
    // Its edges along the path are as long as the quarter.
    double longest = 0;
    for (int e = 0; e < b->m_E.Count(); ++e)
        longest = std::max(longest, dn::arcLength(b->m_E[e], b->m_E[e].Domain()[0], b->m_E[e].Domain()[1]));
    CHECK(std::abs(longest - 5 * ON_PI) < 1e-6);
}

// Without SubCurve the whole path is used, as before; the option turns it on.
TEST(toolbar_variants_2_sub_curve_option)
{
    Session s;
    const auto profile = s.line(P(0, 0), P(5, 0));
    const auto path = s.line(P(20, 0, 0), P(20, 0, 10));
    s.doc.setSelection({profile});
    s.type({"ExtrudeCrvAlongCrv"});
    CHECK(has(s.run.promptLine(), "SubCurve=No"));
    s.type({"SubCurve"});
    CHECK(has(s.run.promptLine(), "SubCurve=Yes"));
    s.type({"SubCurve"});
    s.pick(path, P(20, 0, 1));
    CHECK(!s.run.active());
    CHECK(std::abs(s.doc.objects().back().geometry->BoundingBox().m_max.z - 10) < 1e-9);
}

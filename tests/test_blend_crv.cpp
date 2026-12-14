// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// BlendCrv (docs/commands/blend_crv.md, section 6).
#include <cmath>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/File3dm.h"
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
    void pick(dn::ObjectId id, const ON_3dPoint& at) { run.input(dn::Input::pickedCurve(id, at)); }
    dn::ObjectId arc(double cx, double cy, double r, double a0, double a1)
    {
        const double lo = std::min(a0, a1) * ON_PI / 180, hi = std::max(a0, a1) * ON_PI / 180;
        ON_ArcCurve c(ON_Arc(ON_Circle(ON_Plane(P(cx, cy), ON_3dVector::ZAxis), r), ON_Interval(lo, hi)));
        if (a0 > a1) c.Reverse();
        return doc.add(c);
    }
    const ON_NurbsCurve* newest() const { return ON_NurbsCurve::Cast(doc.objects().back().geometry.get()); }
    const ON_Curve* curve(dn::ObjectId id) const { return ON_Curve::Cast(doc.find(id)->geometry.get()); }
    // BlendCrv: options typed first, then the two picks, then Enter.
    void blend(std::initializer_list<const char*> opts, dn::ObjectId a, const ON_3dPoint& pa, dn::ObjectId b, const ON_3dPoint& pb)
    {
        type({"BlendCrv"});
        type(opts);
        pick(a, pa);
        pick(b, pb);
        type({""});
        if (run.active()) run.input(dn::Input::escape());
    }
};

// Unit tangent and curvature vector of `c` at t (from the side `side`: -1 below, +1 above).
void frame(const ON_Curve& c, double t, int side, ON_3dVector& T, ON_3dVector& K)
{
    ON_3dPoint p;
    ON_3dVector d1, d2;
    c.Ev2Der(t, p, d1, d2, side);
    ON_EvCurvature(d1, d2, T, K);
}

bool same(const ON_3dVector& a, const ON_3dVector& b, double e = 1e-9) { return (a - b).Length() <= e; }

// Continuity where `blend` starts at `c`'s end (atEnd) or start: point, tangent (as one smooth run), curvature.
struct Joint {
    bool point, tangent, curvature;
};
Joint joint(const ON_Curve& c, bool atEnd, const ON_Curve& blend, bool blendStart)
{
    const double tc = atEnd ? c.Domain().Max() : c.Domain().Min(), tb = blendStart ? blend.Domain().Min() : blend.Domain().Max();
    ON_3dVector Tc, Kc, Tb, Kb;
    frame(c, tc, atEnd ? -1 : 1, Tc, Kc);
    frame(blend, tb, blendStart ? 1 : -1, Tb, Kb);
    // Running on from the curve into the blend (or the blend into the curve).
    const ON_3dVector out = atEnd ? Tc : -Tc, into = blendStart ? Tb : -Tb;
    return {c.PointAt(tc).DistanceTo(blend.PointAt(tb)) < 1e-12, same(out, into), same(Kc, Kb, 1e-9)};
}

void defaults(Session& s)
{
    // Continuity and bulge are kept from the last blend made: make one with the defaults.
    Session t;
    const auto a = t.doc.add(ON_LineCurve(P(0, 0), P(1, 0))), b = t.doc.add(ON_LineCurve(P(3, 1), P(4, 1)));
    t.type({"BlendCrv"});
    const auto& o = t.run.prompt().options;
    for (int k = 0; k < 2; ++k)
        while (t.run.prompt().options[size_t(k)].value != "Curvature") t.type({k == 0 ? "Continuity1" : "Continuity2"});
    t.type({"Bulge1", "1", "Bulge2", "1"});
    (void)o;
    t.pick(a, P(1, 0));
    t.pick(b, P(3, 1));
    t.type({""});
    (void)s;
}
}  // namespace

TEST(blendcrv_1_two_lines_tangency)
{
    Session s;
    defaults(s);
    const auto a = s.doc.add(ON_LineCurve(P(0, 0), P(5, 0))), b = s.doc.add(ON_LineCurve(P(10, 5), P(10, 10)));
    s.blend({"Continuity1", "Continuity1", "Continuity2", "Continuity2"}, a, P(4, 0), b, P(10, 6));  // Curvature -> Position -> Tangency
    const ON_NurbsCurve* c = s.newest();
    CHECK(c && c->Degree() == 3 && c->CVCount() == 4);
    const Joint ja = joint(*s.curve(a), true, *c, true), jb = joint(*s.curve(b), false, *c, false);
    CHECK(ja.point && ja.tangent && jb.point && jb.tangent);
    defaults(s);
}

TEST(blendcrv_2_two_arcs_curvature)
{
    Session s;
    defaults(s);
    const auto a = s.arc(0, 0, 5, 0, 90);   // ends at (0, 5)
    const auto b = s.arc(12, 6, 3, 180, 90);  // starts at (9, 6)
    s.blend({}, a, P(0.5, 4.9), b, P(9.1, 6.5));
    const ON_NurbsCurve* c = s.newest();
    CHECK(c && c->Degree() == 5 && c->CVCount() == 6);
    const Joint ja = joint(*s.curve(a), true, *c, true), jb = joint(*s.curve(b), false, *c, false);
    CHECK(ja.point && ja.tangent && ja.curvature && jb.point && jb.tangent && jb.curvature);
    ON_3dVector T, K;
    frame(*c, c->Domain().Min(), 1, T, K);
    CHECK(std::abs(K.Length() - 0.2) < 1e-9);
    frame(*c, c->Domain().Max(), -1, T, K);
    CHECK(std::abs(K.Length() - 1.0 / 3) < 1e-9);
}

TEST(blendcrv_3_position_is_straight)
{
    Session s;
    defaults(s);
    const auto a = s.doc.add(ON_LineCurve(P(0, 0), P(5, 0))), b = s.doc.add(ON_LineCurve(P(10, 5), P(10, 10)));
    s.blend({"Continuity1", "Continuity2"}, a, P(4, 0), b, P(10, 6));  // Curvature -> Position
    const ON_NurbsCurve* c = s.newest();
    CHECK(c && c->Degree() == 1 && c->IsLinear(1e-9) && c->PointAtStart().DistanceTo(P(5, 0)) < 1e-12 &&
          c->PointAtEnd().DistanceTo(P(10, 5)) < 1e-12);
    defaults(s);
}

TEST(blendcrv_4_mixed_ends)
{
    Session s;
    defaults(s);
    const auto a = s.arc(0, 0, 5, 0, 90), b = s.arc(12, 6, 3, 180, 90);
    s.blend({"Continuity2", "Continuity2"}, a, P(0.5, 4.9), b, P(9.1, 6.5));  // second: Curvature -> Position -> Tangency
    const ON_NurbsCurve* c = s.newest();
    const Joint ja = joint(*s.curve(a), true, *c, true), jb = joint(*s.curve(b), false, *c, false);
    CHECK(c && c->Degree() == 5 && ja.curvature && ja.tangent && jb.tangent && jb.point);
    defaults(s);
}

TEST(blendcrv_5_bulge_keeps_continuity)
{
    Session s;
    defaults(s);
    const auto a = s.arc(0, 0, 5, 0, 90), b = s.arc(12, 6, 3, 180, 90);
    s.blend({}, a, P(0.5, 4.9), b, P(9.1, 6.5));
    const ON_3dPoint mid1 = s.newest()->PointAt(0.5);
    s.blend({"Bulge1", "2"}, a, P(0.5, 4.9), b, P(9.1, 6.5));
    const ON_NurbsCurve* c = s.newest();
    CHECK(c->PointAt(0.5).DistanceTo(mid1) > 0.1);
    const Joint ja = joint(*s.curve(a), true, *c, true), jb = joint(*s.curve(b), false, *c, false);
    CHECK(ja.curvature && ja.tangent && jb.curvature && jb.tangent);
    defaults(s);
}

TEST(blendcrv_6_picked_end)
{
    Session s;
    defaults(s);
    const auto a = s.doc.add(ON_LineCurve(P(0, 0), P(5, 0))), b = s.doc.add(ON_LineCurve(P(10, 5), P(10, 10)));
    s.blend({}, a, P(1, 0), b, P(10, 6));  // near a's start
    CHECK(s.newest()->PointAtStart().DistanceTo(P(0, 0)) < 1e-12);
}

TEST(blendcrv_7_both_ends_of_one_curve)
{
    Session s;
    defaults(s);
    const auto a = s.arc(0, 0, 5, 0, 270);  // from (5, 0) round to (0, -5)
    s.blend({"Join"}, a, P(4.9, 0.5), a, P(0.5, -4.9));
    CHECK(s.doc.objects().size() == 1);
    const ON_Curve* c = s.curve(s.doc.objects()[0].id);
    CHECK(c && c->IsClosed() && c->IsValid());
}

TEST(blendcrv_8_join)
{
    Session s;
    defaults(s);
    const auto a = s.arc(0, 0, 5, 0, 90), b = s.arc(12, 6, 3, 180, 90);
    s.blend({"Join"}, a, P(0.5, 4.9), b, P(9.1, 6.5));
    CHECK(s.doc.objects().size() == 1 && s.doc.find(a) == nullptr && s.doc.find(b) == nullptr);
    const ON_Curve* c = s.curve(s.doc.objects()[0].id);
    CHECK(c && c->IsValid() && !c->IsClosed() && c->PointAtStart().DistanceTo(P(5, 0)) < 1e-9);
}

TEST(blendcrv_9_refused)
{
    Session s;
    s.type({"Circle", "0,0", "5", "BlendCrv"});
    s.pick(s.doc.objects()[0].id, P(5, 0));
    CHECK(s.run.active() && s.said.find("closed") != std::string::npos);
    s.run.input(dn::Input::escape());
    const auto a = s.doc.add(ON_LineCurve(P(0, 0), P(5, 0))), b = s.doc.add(ON_LineCurve(P(10, 5), P(10, 10)));
    s.type({"BlendCrv"});
    s.pick(a, P(4, 0));
    s.pick(b, P(10, 6));
    s.run.input(dn::Input::escape());
    CHECK(s.doc.objects().size() == 3 && !s.run.active());
}

TEST(blendcrv_10_quick_blend)
{
    Session s;
    const auto a = s.arc(0, 0, 5, 0, 90), b = s.arc(12, 6, 3, 180, 90);
    s.type({"Blend"});
    CHECK(s.run.prompt().options.empty());
    s.pick(a, P(0.5, 4.9));
    s.pick(b, P(9.1, 6.5));
    CHECK(!s.run.active() && s.doc.objects().size() == 3);
    const ON_NurbsCurve* c = s.newest();
    const Joint ja = joint(*s.curve(a), true, *c, true), jb = joint(*s.curve(b), false, *c, false);
    CHECK(c && c->Degree() == 5 && ja.curvature && jb.curvature);
}

TEST(blendcrv_11_undo_and_file)
{
    Session s;
    defaults(s);
    const auto a = s.arc(0, 0, 5, 0, 90), b = s.arc(12, 6, 3, 180, 90);
    s.blend({}, a, P(0.5, 4.9), b, P(9.1, 6.5));
    s.type({"Undo"});
    CHECK(s.doc.objects().size() == 2);
    s.type({"Redo"});
    CHECK(s.doc.objects().size() == 3);
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_blendcrv.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    int valid = 0;
    for (const auto& o : back.objects()) valid += o.geometry->IsValid();
    CHECK(valid == 3);
    std::filesystem::remove(path);
    // Options are kept only when a blend is made.
    s.type({"BlendCrv", "Continuity1"});
    s.run.input(dn::Input::escape());
    s.type({"BlendCrv"});
    CHECK(s.run.prompt().options[0].value == "Curvature");
    s.run.input(dn::Input::escape());
}

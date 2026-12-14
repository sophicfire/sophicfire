// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// FilletSrf (docs/commands/fillet_srf.md, section 5).
#include <algorithm>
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
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId last() const { return doc.objects().back().id; }
    dn::ObjectId quad(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, const ON_3dPoint& d)
    {
        char s[4][64];
        const ON_3dPoint q[4] = {a, b, c, d};
        for (int i = 0; i < 4; ++i) std::snprintf(s[i], sizeof s[i], "%g,%g,%g", q[i].x, q[i].y, q[i].z);
        type({"SrfPt", s[0], s[1], s[2], s[3]});
        return last();
    }
    const ON_Brep* brep(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    }
    // FilletSrf with options typed first, picking the two surfaces at these points.
    void fillet(dn::ObjectId a, const ON_3dPoint& pa, dn::ObjectId b, const ON_3dPoint& pb, std::initializer_list<const char*> opts)
    {
        type({"FilletSrf"});
        type(opts);
        run.input(dn::Input::pickedFace(a, 0, pa));
        run.input(dn::Input::pickedFace(b, 0, pb));
    }
    // The options are remembered: put them back as they start.
    void defaults()
    {
        type({"FilletSrf"});
        const auto& o = run.prompt().options;
        if (o[1].value != "Yes") type({"Extend"});
        if (run.prompt().options[2].value != "Yes") type({"Trim"});
        type({"Radius", "1"});
        run.input(dn::Input::escape());
    }
};

ON_BoundingBox box(const ON_Brep& b)
{
    ON_BoundingBox bb;
    for (const auto& v : dn::meshBrep(b).vertices) bb.Set(v, bb.IsValid());
    return bb;
}

// The fillet (the last object): the largest distance of its mesh points from `dist(p)` = 0.
template <class F> double offBy(const ON_Brep& b, F dist)
{
    double worst = 0;
    for (const auto& v : dn::meshBrep(b).vertices) worst = std::max(worst, std::abs(dist(v)));
    return worst;
}

// An L: a 10 x 10 top at z = 10 and a 10 x 10 side at x = 10.
struct L {
    dn::ObjectId top, side;
    explicit L(Session& s, double sideX = 10)
    {
        top = s.quad(P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10));
        side = s.quad(P(sideX, 0, 0), P(sideX, 10, 0), P(sideX, 10, 10), P(sideX, 0, 10));
    }
};
}  // namespace

TEST(filletsrf_1_l_shape)
{
    Session s;
    s.defaults();
    L l(s);
    s.fillet(l.top, P(5, 5, 10), l.side, P(10, 5, 5), {"Radius", "2"});
    CHECK(!s.run.active() && s.doc.objects().size() == 3 && s.doc.selected().size() == 3);
    const ON_Brep* f = s.brep(s.last());
    CHECK(f && f->IsValid() && offBy(*f, [](const ON_3dPoint& p) { return std::hypot(p.x - 8, p.z - 8) - 2; }) < 1e-3);
    CHECK(f && std::abs(box(*f).m_min.y) < 1e-6 && std::abs(box(*f).m_max.y - 10) < 1e-6);
    CHECK(std::abs(box(*s.brep(l.top)).m_max.x - 8) < 1e-6 && std::abs(box(*s.brep(l.top)).m_min.x) < 1e-6);
    CHECK(std::abs(box(*s.brep(l.side)).m_max.z - 8) < 1e-6 && std::abs(box(*s.brep(l.side)).m_min.z) < 1e-6);
    // They join into one smooth piece.
    s.doc.setSelection({l.top, l.side, s.last()});
    s.type({"Join"});
    CHECK(s.said.find("3 surfaces joined into 1 polysurface") != std::string::npos);
    s.defaults();
}

TEST(filletsrf_2_crossing_planes_four_corners)
{
    for (int sx : {-1, 1})
        for (int sz : {-1, 1}) {
            Session s;
            const auto a = s.quad(P(-5, -5), P(5, -5), P(5, 5), P(-5, 5));                        // z = 0
            const auto b = s.quad(P(0, -5, -5), P(0, 5, -5), P(0, 5, 5), P(0, -5, 5));            // x = 0
            s.fillet(a, P(3 * sx, 0, 0), b, P(0, 0, 3 * sz), {"Radius", "1"});
            const ON_Brep* f = s.brep(s.last());
            CHECK(f && offBy(*f, [&](const ON_3dPoint& p) { return std::hypot(p.x - sx, p.z - sz) - 1; }) < 1e-3);
            // The kept halves are the picked ones.
            const ON_BoundingBox ba = box(*s.brep(a)), bb = box(*s.brep(b));
            CHECK(sx > 0 ? ba.m_min.x > 0.99 : ba.m_max.x < -0.99);
            CHECK(sz > 0 ? bb.m_min.z > 0.99 : bb.m_max.z < -0.99);
            s.defaults();
        }
}

TEST(filletsrf_3_gap_extended)
{
    Session s;
    L l(s, 13);  // the side stands 3 away from the top's edge
    s.fillet(l.top, P(5, 5, 10), l.side, P(13, 5, 5), {"Radius", "2"});
    CHECK(!s.run.active() && s.doc.objects().size() == 3);
    const ON_Brep* f = s.brep(s.last());
    CHECK(f && offBy(*f, [](const ON_3dPoint& p) { return std::hypot(p.x - 11, p.z - 8) - 2; }) < 1e-3);
    CHECK(std::abs(box(*s.brep(l.top)).m_max.x - 11) < 1e-6);  // widened to meet it
    s.defaults();
}

TEST(filletsrf_4_gap_not_extended)
{
    Session s;
    L l(s, 13);
    s.fillet(l.top, P(5, 5, 10), l.side, P(13, 5, 5), {"Radius", "2", "Extend"});
    CHECK(s.said.find("stop short") != std::string::npos && s.doc.objects().size() == 2);
    CHECK(std::abs(box(*s.brep(l.top)).m_max.x - 10) < 1e-6);
    s.defaults();
}

TEST(filletsrf_5_no_trim)
{
    Session s;
    L l(s);
    s.fillet(l.top, P(5, 5, 10), l.side, P(10, 5, 5), {"Radius", "2", "Trim"});
    CHECK(s.doc.objects().size() == 3);
    CHECK(std::abs(box(*s.brep(l.top)).m_max.x - 10) < 1e-6 && std::abs(box(*s.brep(l.side)).m_max.z - 10) < 1e-6);
    s.defaults();
}

TEST(filletsrf_6_cylinder_and_plane)
{
    // At the origin and away from it: where the cylinder's seam falls must not matter.
    for (double cx : {0.0, 60.0}) {
        Session s;
        char c[32];
        std::snprintf(c, sizeof c, "%g,0", cx);
        s.type({"Circle", c, "5"});
        s.doc.setSelection({s.last()});
        s.type({"ExtrudeCrv", "10"});
        const auto cyl = s.last();
        const auto pl = s.quad(P(cx - 10, -10, 5), P(cx + 10, -10, 5), P(cx + 10, 10, 5), P(cx - 10, 10, 5));
        s.fillet(cyl, P(cx + 5, 0, 8), pl, P(cx + 9, 0, 5), {"Radius", "1"});
        CHECK(!s.run.active() && s.doc.objects().size() == 4);  // the circle, the two surfaces and the fillet
        const ON_Brep* f = s.brep(s.last());
        // A ring: its points lie 1 from the circle of radius 6 at height 6.
        CHECK(f && f->IsValid() && offBy(*f, [&](const ON_3dPoint& p) { return std::hypot(std::hypot(p.x - cx, p.y) - 6, p.z - 6) - 1; }) < 2e-3);
        CHECK(s.brep(cyl) && s.brep(cyl)->IsValid() && std::abs(box(*s.brep(cyl)).m_min.z - 6) < 1e-3);
        CHECK(s.brep(pl) && s.brep(pl)->IsValid() && s.brep(pl)->m_L.Count() == 2);  // a hole of radius 6
        int cv = 0;
        if (f) {
            ON_NurbsSurface ns;
            f->m_F[0].SurfaceOf()->GetNurbForm(ns);
            cv = std::max(ns.CVCount(0), ns.CVCount(1));
        }
        CHECK(cv > 0 && cv <= 24);
        s.defaults();
    }
}

TEST(filletsrf_7_radius_too_large)
{
    Session s;
    L l(s);
    s.fillet(l.top, P(5, 5, 10), l.side, P(10, 5, 5), {"Radius", "12"});
    CHECK(!s.run.active() && s.doc.objects().size() == 2);
    CHECK(std::abs(box(*s.brep(l.top)).m_max.x - 10) < 1e-6);
    s.defaults();
}

TEST(filletsrf_8_polysurface_refused)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto bx = s.last();
    s.type({"FilletSrf"});
    s.run.input(dn::Input::pickedFace(bx, 0, P(5, 5, 10)));
    CHECK(s.said.find("FilletEdge") != std::string::npos && s.run.active());
    s.run.input(dn::Input::escape());
}

TEST(filletsrf_9_undo_and_file)
{
    Session s;
    L l(s);
    s.fillet(l.top, P(5, 5, 10), l.side, P(10, 5, 5), {"Radius", "2"});
    s.type({"Undo"});
    CHECK(s.doc.objects().size() == 2 && std::abs(box(*s.brep(l.top)).m_max.x - 10) < 1e-6);
    s.type({"Redo"});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_filletsrf.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    int valid = 0;
    for (const auto& o : back.objects())
        if (const auto* x = ON_Brep::Cast(o.geometry.get())) valid += x->IsValid();
    CHECK(valid == 3);
    std::filesystem::remove(path);
    s.defaults();
}

TEST(filletsrf_10_light)
{
    Session s;
    L l(s);
    s.fillet(l.top, P(5, 5, 10), l.side, P(10, 5, 5), {"Radius", "2"});
    int worst = 0;
    for (auto id : {l.top, l.side, s.last()}) {
        ON_NurbsSurface ns;
        s.brep(id)->m_F[0].SurfaceOf()->GetNurbForm(ns);
        worst = std::max({worst, ns.CVCount(0), ns.CVCount(1)});
    }
    CHECK(worst <= 12);
    s.defaults();
}

TEST(filletsrf_large_l_small_radius)
{
    // Found in use (Untitled13.3dm): a large L (265 x 176) refused small radii, as the picks' middle was
    // more than 3 radii from the fillet. Picked far from the corner, every radius must work.
    for (const char* r : {"1", "3", "8"}) {
        Session s;
        const auto top = s.quad(P(0, 0, 172), P(265, 0, 172), P(265, 176, 172), P(0, 176, 172));
        const auto side = s.quad(P(265, 0, 0), P(265, 176, 0), P(265, 176, 172), P(265, 0, 172));
        s.fillet(top, P(130, 90, 172), side, P(265, 90, 80), {"Radius", r});
        CHECK(!s.run.active() && s.doc.objects().size() == 3);
        const double R = std::atof(r);
        const ON_Brep* f = s.brep(s.last());
        CHECK(f && offBy(*f, [&](const ON_3dPoint& p) { return std::hypot(p.x - (265 - R), p.z - (172 - R)) - R; }) < 1e-3);
        s.defaults();
    }
}

TEST(filletsrf_twisting_freeform_pair)
{
    // Found in use (Untitled12.3dm): two free-form surfaces sharing a curved edge, the angle between them
    // changing along it. Growing them far for the ball's path made them fold; and the fit ran far past them.
    Session s;
    auto* a = new ON_NurbsSurface(3, false, 4, 4, 4, 6);
    auto* b = new ON_NurbsSurface(3, false, 4, 4, 4, 6);
    ON_MakeClampedUniformKnotVector(4, 4, a->m_knot[0], 1.0);
    ON_MakeClampedUniformKnotVector(4, 6, a->m_knot[1], 1.0);
    ON_MakeClampedUniformKnotVector(4, 4, b->m_knot[0], 1.0);
    ON_MakeClampedUniformKnotVector(4, 6, b->m_knot[1], 1.0);
    for (int j = 0; j < 6; ++j) {
        const double y = 30.0 * j, ze = 90 + 25 * std::sin(j * 1.1);  // the shared edge
        for (int i = 0; i < 4; ++i) {
            const double t = i / 3.0;
            a->SetCV(i, j, P(90 * t, y, ze * t + 20 * std::cos(j * 0.9) * t * (1 - t)));  // rising to the edge
            b->SetCV(i, j, P(90 + (20 + 30 * std::sin(j * 0.7)) * t, y, ze * (1 - t)));   // falling from it
        }
    }
    ON_Brep ba, bb;
    ON_Surface* ra = a;
    ON_Surface* rb = b;
    ba.Create(ra);
    bb.Create(rb);
    const auto ia = s.doc.add(ba), ib = s.doc.add(bb);
    const ON_3dPoint pa = s.brep(ia)->m_F[0].PointAt(0.5, 0.5), pb = s.brep(ib)->m_F[0].PointAt(0.5, 0.5);
    s.fillet(ia, pa, ib, pb, {"Radius", "3"});
    CHECK(!s.run.active() && s.doc.objects().size() == 3);
    const ON_Brep* f = s.brep(s.last());
    CHECK(f && f->IsValid() && s.brep(ia)->IsValid() && s.brep(ib)->IsValid());
    int cv = 0;
    if (f) {
        ON_NurbsSurface ns;
        f->m_F[0].SurfaceOf()->GetNurbForm(ns);
        cv = std::max(ns.CVCount(0), ns.CVCount(1));
    }
    CHECK(cv > 0 && cv <= 60);
    s.defaults();
}

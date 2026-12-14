// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// RebuildUV, MakeUniformUV, ConvertToSingleSpans, FitSrf (docs/commands/surface_rebuild_family.md, section 5).
#include <cmath>
#include <cstdlib>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/SplitIso.h"
#include "core/SurfaceRebuild.h"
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
    dn::ObjectId add(const ON_Geometry& g) { return doc.add(g); }
    const ON_Brep* brep(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    }
    const ON_NurbsSurface* surface(dn::ObjectId id) const
    {
        const ON_Brep* b = brep(id);
        return b && b->m_F.Count() == 1 ? ON_NurbsSurface::Cast(b->m_F[0].SurfaceOf()) : nullptr;
    }
    void command(const char* name, std::vector<dn::ObjectId> ids, std::initializer_list<const char*> in)
    {
        doc.setSelection(ids);
        type({name});
        type(in);
    }
};

// A wavy cubic surface with nu x nv control points over 10 x 6, clamped uniform knots.
ON_NurbsSurface wavy(int nu, int nv, int degree = 3)
{
    ON_NurbsSurface s(3, false, degree + 1, degree + 1, nu, nv);
    ON_MakeClampedUniformKnotVector(degree + 1, nu, s.m_knot[0], 1.0);
    ON_MakeClampedUniformKnotVector(degree + 1, nv, s.m_knot[1], 1.0);
    for (int i = 0; i < nu; ++i)
        for (int j = 0; j < nv; ++j) {
            const double x = 10.0 * i / (nu - 1), y = 6.0 * j / (nv - 1);
            s.SetCV(i, j, P(x, y, std::sin(x * 0.7) + 0.5 * std::cos(y * 0.9)));
        }
    return s;
}

ON_Brep* brepOf(const ON_NurbsSurface& s)
{
    ON_Brep* b = ON_Brep::New();
    ON_Surface* srf = new ON_NurbsSurface(s);
    b->Create(srf);
    return b;
}

std::vector<double> knots(const ON_NurbsSurface& s, int dir) { return std::vector<double>(s.Knot(dir), s.Knot(dir) + s.KnotCount(dir)); }

double reported(const std::string& said)
{
    const size_t at = said.rfind("Maximum deviation ");
    return at == std::string::npos ? -1 : std::atof(said.c_str() + at + 18);
}

// The largest distance from points of `a` (sampled n x n) to the faces of `b`.
double farthest(const ON_Surface& a, const ON_Brep& b, int n = 12)
{
    double worst = 0;
    for (int i = 0; i <= n; ++i)
        for (int j = 0; j <= n; ++j) {
            const ON_3dPoint p = a.PointAt(a.Domain(0).ParameterAt(double(i) / n), a.Domain(1).ParameterAt(double(j) / n));
            double best = 1e300;
            for (int f = 0; f < b.m_F.Count(); ++f) {
                double u = 0, v = 0;
                best = std::min(best, dn::nearestOnSurface(*b.m_F[f].SurfaceOf(), p, u, v));
            }
            worst = std::max(worst, best);
        }
    return worst;
}
}  // namespace

TEST(surface_rebuild_1_rebuilduv_u_4)
{
    Session s;
    const ON_NurbsSurface w = wavy(8, 5);
    std::unique_ptr<ON_Brep> b(brepOf(w));
    const auto id = s.add(*b);
    s.command("RebuildUV", {id}, {"U", "4"});
    CHECK(s.run.active() && s.run.prompt().options[0].value == "U" && s.run.prompt().options[1].value == "4");
    s.type({""});
    const auto* n = s.surface(id);
    CHECK(n && n->CVCount(0) == 4 && n->CVCount(1) == 5 && n->Degree(0) == 3 && n->Degree(1) == 3 && s.brep(id)->IsValid());
    // V: the same knots, the same count.
    CHECK(n && knots(*n, 1) == knots(w, 1));
    // The edges at v = ends keep their end points; the deviation is said.
    CHECK(n && n->PointAt(0, 0).DistanceTo(w.PointAt(0, 0)) < 1e-9 && n->PointAt(5, 2).DistanceTo(w.PointAt(5, 2)) < 1e-9);
    CHECK(s.said.find("4 x 5 points") != std::string::npos && reported(s.said) > 0);
}

TEST(surface_rebuild_2_rebuilduv_v_plus_2)
{
    Session s;
    const ON_NurbsSurface w = wavy(8, 5);
    std::unique_ptr<ON_Brep> b(brepOf(w));
    const auto id = s.add(*b);
    s.command("RebuildUV", {id}, {"V", "+2", ""});
    const auto* n = s.surface(id);
    CHECK(n && n->CVCount(1) == 7 && n->CVCount(0) == 8 && knots(*n, 0) == knots(w, 0));
    // And -3 from there.
    s.command("RebuildUV", {id}, {"V", "PointCount", "-3", ""});
    n = s.surface(id);
    CHECK(n && n->CVCount(1) == 4);
    // Both: each direction by the same amount.
    s.command("RebuildUV", {id}, {"Both", "+1", ""});
    n = s.surface(id);
    CHECK(n && n->CVCount(0) == 9 && n->CVCount(1) == 5);
}

TEST(surface_rebuild_2b_point_count_words)
{
    dn::PointCount c;
    CHECK(dn::parsePointCount("+2", c) && c.relative && c.value == 2 && c.forNow(5) == 7 && c.text() == "+2");
    CHECK(dn::parsePointCount("-3", c) && c.relative && c.forNow(8) == 5 && c.text() == "-3");
    CHECK(dn::parsePointCount("6", c) && !c.relative && c.forNow(8) == 6);
    CHECK(!dn::parsePointCount("0", c) && !dn::parsePointCount("x", c) && !dn::parsePointCount("+", c));
}

TEST(surface_rebuild_2c_too_few_points_refused)
{
    Session s;
    std::unique_ptr<ON_Brep> b(brepOf(wavy(8, 5)));
    const auto id = s.add(*b);
    s.command("RebuildUV", {id}, {"U", "3"});
    CHECK(s.said.find("at least degree + 1") != std::string::npos);
    s.type({""});
    CHECK(s.run.active() && s.surface(id)->CVCount(0) == 8);  // nothing done
    s.run.input(dn::Input::escape());
}

TEST(surface_rebuild_3_make_uniform_uv_both)
{
    Session s;
    ON_NurbsSurface w = wavy(7, 6);
    // Uneven knots both ways.
    w.m_knot[0][3] = 0.15, w.m_knot[0][4] = 0.7;
    w.m_knot[1][3] = 0.8;
    CHECK(w.IsValid());
    std::unique_ptr<ON_Brep> b(brepOf(w));
    const auto id = s.add(*b);
    s.command("MakeUniformUV", {id}, {""});
    const auto* n = s.surface(id);
    CHECK(n && n->CVCount(0) == 7 && n->CVCount(1) == 6);
    for (int dir = 0; dir < 2 && n; ++dir) {
        const int o = n->Order(dir);
        const double step = n->Knot(dir, o - 1) - n->Knot(dir, o - 2);
        bool even = step > 0;
        for (int k = o - 2; k < n->CVCount(dir) - 1; ++k) even = even && std::abs((n->Knot(dir, k + 1) - n->Knot(dir, k)) - step) < 1e-12;
        CHECK(even);
    }
    // The control points stay where they were.
    ON_3dPoint a, c;
    w.GetCV(3, 2, a);
    if (n) n->GetCV(3, 2, c);
    CHECK(a.DistanceTo(c) < 1e-12);
    // U only leaves V's knots as they were.
    const auto id2 = s.add(*b);
    s.command("MakeUniformUV", {id2}, {"U", ""});
    CHECK(s.surface(id2) && knots(*s.surface(id2), 1) == knots(w, 1) && knots(*s.surface(id2), 0) != knots(w, 0));
}

TEST(surface_rebuild_4_single_spans_3_by_2)
{
    Session s;
    const ON_NurbsSurface w = wavy(6, 5);  // cubic: 3 spans in U, 2 in V
    std::unique_ptr<ON_Brep> b(brepOf(w));
    const auto id = s.add(*b);
    s.command("ConvertToSingleSpans", {id}, {});
    CHECK(!s.run.active());
    const ON_Brep* r = s.brep(id);
    CHECK(s.doc.objects().size() == 1 && r && r->m_F.Count() == 6 && r->IsValid());
    // Each face is one span, and the shape is the same.
    bool single = true;
    for (int f = 0; r && f < r->m_F.Count(); ++f) {
        ON_NurbsSurface n;
        single = single && r->m_F[f].SurfaceOf()->GetNurbForm(n) && n.SpanCount(0) == 1 && n.SpanCount(1) == 1;
    }
    CHECK(single);
    CHECK(r && farthest(w, *r) < 1e-6);
    // Joined: the inside edges are shared (only the outer border is open).
    int naked = 0;
    for (int e = 0; r && e < r->m_E.Count(); ++e) naked += r->m_E[e].m_ti.Count() == 1;
    CHECK(naked == 10);  // 3 + 3 + 2 + 2 border pieces
}

TEST(surface_rebuild_5_fitsrf_within_tolerance)
{
    Session s;
    // A smooth surface with many points: a gentle wave sampled with 30 x 30 control points.
    ON_NurbsSurface w(3, false, 4, 4, 30, 30);
    ON_MakeClampedUniformKnotVector(4, 30, w.m_knot[0], 1.0);
    ON_MakeClampedUniformKnotVector(4, 30, w.m_knot[1], 1.0);
    for (int i = 0; i < 30; ++i)
        for (int j = 0; j < 30; ++j) {
            const double x = 20.0 * i / 29, y = 20.0 * j / 29;
            w.SetCV(i, j, P(x, y, 2 * std::sin(x * 0.2) * std::cos(y * 0.15)));
        }
    std::unique_ptr<ON_Brep> b(brepOf(w));
    const auto id = s.add(*b);
    s.command("FitSrf", {id}, {"Tolerance", "0.01"});
    CHECK(s.run.active() && s.run.prompt().options[0].value == "0.01" && s.run.prompt().options[1].value == "3");
    s.type({""});
    const auto* n = s.surface(id);
    CHECK(n && n->Degree(0) == 3 && n->Degree(1) == 3 && s.brep(id)->IsValid());
    CHECK(n && n->CVCount(0) * n->CVCount(1) < 30 * 30 && n->CVCount(0) < 30 && n->CVCount(1) < 30);
    const double dev = reported(s.said);
    CHECK(dev >= 0 && dev <= 0.01);
    CHECK(n && farthest(w, *s.brep(id), 20) <= 0.0101);
    CHECK(s.said.find(" points.") != std::string::npos);
}

TEST(surface_rebuild_5b_fitsrf_flat_needs_four)
{
    // A flat surface fits with degree + 1 points each way.
    ON_NurbsSurface w(3, false, 4, 4, 12, 12);
    ON_MakeClampedUniformKnotVector(4, 12, w.m_knot[0], 1.0);
    ON_MakeClampedUniformKnotVector(4, 12, w.m_knot[1], 1.0);
    for (int i = 0; i < 12; ++i)
        for (int j = 0; j < 12; ++j) w.SetCV(i, j, P(i, j, 0));
    double dev = 0;
    std::string why;
    auto r = dn::fitSurfaceWithin(w, 0.001, 3, 3, dev, why);
    CHECK(r && r->CVCount(0) == 4 && r->CVCount(1) == 4 && dev < 1e-9);
}

TEST(surface_rebuild_6_trimmed_keeps_trims)
{
    Session s;
    ON_3dPointArray pts;
    for (const auto& p : {P(0, 0), P(10, 0), P(10, 10), P(0, 10), P(0, 0)}) pts.Append(p);
    const ON_PolylineCurve outer(pts);
    const ON_ArcCurve hole(ON_Circle(P(5, 5), 2));
    auto faces = dn::planarSurfaces({&outer, &hole}, ON_3dVector::ZAxis, 0.001);
    const auto id = s.add(*faces.breps[0]);
    s.command("RebuildUV", {id}, {"U", "4", ""});
    const ON_Brep* b = s.brep(id);
    const auto* n = b ? ON_NurbsSurface::Cast(b->m_F[0].SurfaceOf()) : nullptr;
    CHECK(b && b->IsValid() && b->m_L.Count() == 2 && n && n->CVCount(0) == 4);
    // The hole is still where it was: its middle is outside the trims, a point beside it inside.
    auto inside = [&](const ON_3dPoint& p) {
        double u = 0, v = 0;
        dn::nearestOnSurface(*b->m_F[0].SurfaceOf(), p, u, v);
        return dn::insideTrims(b->m_F[0], u, v);
    };
    CHECK(b && !inside(P(5, 5)) && inside(P(1, 1)) && inside(P(5, 2.5)) && !inside(P(5, 3.5)));
}

TEST(surface_rebuild_7_polysurface_face_by_face)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto id = s.doc.objects().back().id;
    s.command("RebuildUV", {id}, {"Both", "4", ""});
    const ON_Brep* b = s.brep(id);
    CHECK(s.doc.objects().size() == 1 && b && b->m_F.Count() == 6 && b->IsValid() && b->IsSolid());
    bool all4 = true;
    for (int f = 0; b && f < b->m_F.Count(); ++f) {
        const auto* n = ON_NurbsSurface::Cast(b->m_F[f].SurfaceOf());
        all4 = all4 && n && n->CVCount(0) == 4 && n->CVCount(1) == 4;
    }
    CHECK(all4);
    // ConvertToSingleSpans of a polysurface: one polysurface again.
    s.command("ConvertToSingleSpans", {id}, {});
    b = s.brep(id);
    CHECK(s.doc.objects().size() == 1 && b && b->m_F.Count() == 6 * 9 && b->IsSolid());
}

TEST(surface_rebuild_8_one_undo_step)
{
    Session s;
    std::unique_ptr<ON_Brep> b(brepOf(wavy(8, 5)));
    const auto id = s.add(*b);
    s.command("RebuildUV", {id}, {"U", "5", ""});
    CHECK(s.surface(id)->CVCount(0) == 5);
    s.type({"Undo"});
    CHECK(s.surface(id) && s.surface(id)->CVCount(0) == 8);
    // DeleteInput No keeps the original and adds the new one.
    s.command("FitSrf", {id}, {"DeleteInput", "0.05", ""});
    CHECK(s.doc.objects().size() == 2 && s.surface(id)->CVCount(0) == 8);
}

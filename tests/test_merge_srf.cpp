// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// MergeSrf (docs/commands/merge_srf.md, section 5).
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/ControlPoints.h"
#include "core/Document.h"
#include "core/KnotEdit.h"
#include "core/MergeSrf.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
double height(double x, double y) { return 2.0 * std::sin(0.3 * x + 0.4 * y); }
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
    bool saidText(const char* t) const { return said.find(t) != std::string::npos; }
    const ON_Brep* brep(dn::ObjectId id) const { return ON_Brep::Cast(doc.find(id)->geometry.get()); }
};
// Control points at x0 + i dx, 2 j, on one height function, so neighbouring patches share their edge row.
ON_NurbsSurface sheet(double x0, double dx, int nu, int nv, int udeg = 3, int vdeg = 3)
{
    ON_NurbsSurface s(3, false, udeg + 1, vdeg + 1, nu, nv);
    s.MakeClampedUniformKnotVector(0, 1.0);
    s.MakeClampedUniformKnotVector(1, 1.0);
    for (int i = 0; i < nu; ++i)
        for (int j = 0; j < nv; ++j) s.SetCV(i, j, P(x0 + i * dx, 2.0 * j, height(x0 + i * dx, 2.0 * j)));
    return s;
}
std::unique_ptr<ON_Brep> brepOf(const ON_NurbsSurface& s)
{
    auto b = std::make_unique<ON_Brep>();
    ON_Surface* made = new ON_NurbsSurface(s);
    b->Create(made);
    return b;
}
int edgeAtX(const ON_Brep& b, double x)
{
    for (int i = 0; i < b.m_E.Count(); ++i)
        if (std::abs(b.m_E[i].PointAtStart().x - x) < 1e-6 && std::abs(b.m_E[i].PointAtEnd().x - x) < 1e-6) return i;
    return -1;
}
// How far the points of `s` lie from `on`.
double farFrom(const ON_Surface& s, const ON_Surface& on)
{
    double far = 0;
    for (int i = 0; i <= 12; ++i)
        for (int j = 0; j <= 12; ++j) {
            const ON_3dPoint p = s.PointAt(s.Domain(0).ParameterAt(i / 12.0), s.Domain(1).ParameterAt(j / 12.0));
            double u = 0, v = 0;
            dn::nearestOnSurface(on, p, u, v);
            far = std::max(far, p.DistanceTo(on.PointAt(u, v)));
        }
    return far;
}
const ON_Surface& surfaceOf(const ON_Brep& b) { return *b.m_F[0].SurfaceOf(); }
}  // namespace

TEST(mergesrf_1_exact)
{
    Session s;
    const auto A = sheet(0, 2, 6, 6), B = sheet(10, 2, 5, 6);
    const auto a = s.doc.add(*brepOf(A)), b = s.doc.add(*brepOf(B));
    s.type({"MergeSrf", "Smooth"});
    CHECK(s.run.prompt().options[0].value == "No");
    s.run.input(dn::Input::pickedEdge(a, edgeAtX(*s.brep(a), 10), P(10, 5)));
    s.run.input(dn::Input::pickedEdge(b, edgeAtX(*s.brep(b), 10), P(10, 5)));
    CHECK(!s.run.active() && s.doc.objects().size() == 1);
    const auto* m = ON_Brep::Cast(s.doc.objects()[0].geometry.get());
    ON_NurbsSurface n;
    CHECK(m && m->m_F.Count() == 1 && m->IsSurface() && dn::surfaceForm(*m, n));
    CHECK(n.CVCount(0) * n.CVCount(1) == 6 * (6 + 5 - 1));
    CHECK(farFrom(A, surfaceOf(*m)) < 1e-9 && farFrom(B, surfaceOf(*m)) < 1e-9);
    CHECK(s.doc.selected().size() == 1 && s.saidText("Merged"));
}

TEST(mergesrf_2_smooth)
{
    const auto A = sheet(0, 2, 6, 6), B = sheet(10, 2, 5, 6);
    const auto a = brepOf(A), b = brepOf(B);
    const auto r = dn::mergeSurfaces(*a, edgeAtX(*a, 10), *b, edgeAtX(*b, 10), true, 0.001);
    CHECK(r.brep != nullptr);
    if (!r.brep) return;
    ON_NurbsSurface n;
    dn::surfaceForm(*r.brep, n);
    // Tangent across the seam (x = 10): normals just either side agree.
    double worst = 0;
    for (int j = 1; j < 10; ++j) {
        double u = 0, v = 0;
        dn::nearestOnSurface(n, P(10, j, height(10, j)), u, v);
        double u2 = 0, v2 = 0;
        dn::nearestOnSurface(n, P(9.999, j, height(9.999, j)), u2, v2);
        double u3 = 0, v3 = 0;
        dn::nearestOnSurface(n, P(10.001, j, height(10.001, j)), u3, v3);
        worst = std::max(worst, std::acos(std::min(1.0, n.NormalAt(u2, v2) * n.NormalAt(u3, v3))) * 180 / ON_PI);
    }
    CHECK(worst < 0.5 && r.deviation > 0);
    // Far from the seam nothing moved: the first two rows across are A's (turned so the seam runs along u).
    bool still = true;
    for (int i = 0; i < n.CVCount(0); ++i)
        for (int j = 0; j < 2; ++j) {
            ON_3dPoint p, q;
            n.GetCV(i, j, p);
            A.GetCV(j, i, q);
            still = still && p.DistanceTo(q) < 1e-12;
        }
    CHECK(still);
}

TEST(mergesrf_3_4_degrees_and_knots_differ)
{
    // B is degree 2 across and has an extra knot along the edge: the shape stays.
    auto B = sheet(10, 2, 5, 6, 2, 3);
    bool raised = false;
    std::string why;
    CHECK(dn::insertKnot(B, 1, B.Domain(1).ParameterAt(0.37), raised, why));
    const auto A = sheet(0, 2, 6, 6);
    const auto a = brepOf(A), b = brepOf(B);
    const auto r = dn::mergeSurfaces(*a, edgeAtX(*a, 10), *b, edgeAtX(*b, 10), false, 0.001);
    CHECK(r.brep != nullptr);
    if (r.brep) CHECK(farFrom(A, surfaceOf(*r.brep)) < 1e-9 && farFrom(B, surfaceOf(*r.brep)) < 1e-9 && r.deviation < 1e-9);
}

TEST(mergesrf_5_reversed_edge_and_normal)
{
    auto B = sheet(10, 2, 5, 6);
    B.Reverse(1);  // the edge runs the other way
    const auto A = sheet(0, 2, 6, 6);
    const auto a = brepOf(A);
    auto b = brepOf(B);
    b->Flip();  // and its normal faces the other way
    const auto r = dn::mergeSurfaces(*a, edgeAtX(*a, 10), *b, edgeAtX(*b, 10), false, 0.001);
    CHECK(r.brep != nullptr);
    if (!r.brep) return;
    CHECK(farFrom(A, surfaceOf(*r.brep)) < 1e-9 && farFrom(B, surfaceOf(*r.brep)) < 1e-9);
    // The normal follows the first surface.
    double u = 0, v = 0;
    dn::nearestOnSurface(surfaceOf(*r.brep), A.PointAt(0.5, 0.5), u, v);
    ON_3dVector n = surfaceOf(*r.brep).NormalAt(u, v);
    if (r.brep->m_F[0].m_bRev) n = -n;
    CHECK(n * A.NormalAt(0.5, 0.5) > 0.99);
}

TEST(mergesrf_6_seam_speeds_match)
{
    const auto A = sheet(0, 4, 6, 6), B = sheet(20, 0.5, 5, 6);
    const auto a = brepOf(A), b = brepOf(B);
    const auto r = dn::mergeSurfaces(*a, edgeAtX(*a, 20), *b, edgeAtX(*b, 20), false, 0.001);
    CHECK(r.brep != nullptr);
    if (!r.brep) return;
    ON_NurbsSurface n;
    dn::surfaceForm(*r.brep, n);
    // The seam is the knot where x = 20: compare the speed across on both sides.
    double worst = 1;
    for (double kn : dn::interiorKnots(n, 1)) {
        const double u = n.Domain(0).Mid();
        if (std::abs(n.PointAt(u, kn).x - 20) > 1e-6) continue;
        ON_3dPoint p;
        ON_3dVector su, sl, sr;
        n.Ev1Der(u, kn, p, su, sl, 2);
        n.Ev1Der(u, kn, p, su, sr, 1);
        worst = sl.Length() / sr.Length();
    }
    CHECK(worst > 0.8 && worst < 1.25);
}

TEST(mergesrf_7_edges_apart)
{
    Session s;
    auto B = sheet(10, 2, 5, 6);
    B.Translate(ON_3dVector(0, 0, 1));
    const auto a = s.doc.add(*brepOf(sheet(0, 2, 6, 6))), b = s.doc.add(*brepOf(B));
    s.type({"MergeSrf"});
    s.run.input(dn::Input::pickedEdge(a, edgeAtX(*s.brep(a), 10), P(10, 5)));
    s.run.input(dn::Input::pickedEdge(b, edgeAtX(*s.brep(b), 10), P(10, 5)));
    CHECK(s.run.active() && s.saidText("apart") && s.saidText("MatchSrf") && s.doc.objects().size() == 2);
}

TEST(mergesrf_8_refusals)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto box = s.doc.objects().back().id;
    const auto a = s.doc.add(*brepOf(sheet(0, 2, 6, 6)));
    s.type({"MergeSrf"});
    s.run.input(dn::Input::pickedEdge(box, 0, P(0, 0)));
    CHECK(s.saidText("Explode") && s.run.active());
    s.run.input(dn::Input::pickedEdge(a, edgeAtX(*s.brep(a), 10), P(10, 5)));
    s.run.input(dn::Input::pickedEdge(a, edgeAtX(*s.brep(a), 0), P(0, 5)));
    CHECK(s.saidText("different surface") && s.saidText("no other surface") && s.run.active());
    s.run.input(dn::Input::escape());
    s.type({"Plane", "30,0", "50,20"});
    const auto plate = s.doc.objects().back().id;
    const auto cut = s.doc.add(ON_LineCurve(P(29, 21), P(51, -1)));
    s.doc.setSelection({plate});
    s.type({"Split"});
    s.doc.setSelection({cut});
    s.type({""});
    dn::ObjectId piece = 0;
    for (const auto& o : s.doc.objects())
        if (const auto* br = ON_Brep::Cast(o.geometry.get()); br && !br->IsSurface() && br->m_F.Count() == 1) piece = o.id;
    CHECK(piece != 0);
    CHECK(dn::mergeEdgeRefusal(*s.brep(piece), 0).find("trimmed") != std::string::npos);
    s.type({"Sphere", "0,0,40", "5"});
    const auto* ball = s.brep(s.doc.objects().back().id);
    int seam = -1;
    for (int i = 0; i < ball->m_E.Count(); ++i)
        if (ball->m_E[i].m_ti.Count() == 2) seam = i;
    CHECK(seam >= 0 && dn::mergeEdgeRefusal(*ball, seam).find("seam") != std::string::npos);
}

TEST(mergesrf_9_weights)
{
    // Two halves of a cylinder (circle across, straight along the axis).
    auto half = [](double from) {
        ON_ArcCurve arc(ON_Arc(ON_Circle(ON_xy_plane, 5.0), ON_Interval(from, from + ON_PI)));
        ON_NurbsCurve c;
        arc.GetNurbForm(c);
        ON_NurbsSurface s(3, true, c.Order(), 2, c.CVCount(), 2);
        for (int i = 0; i < c.KnotCount(); ++i) s.SetKnot(0, i, c.Knot(i));
        s.SetKnot(1, 0, 0);
        s.SetKnot(1, 1, 1);
        for (int i = 0; i < c.CVCount(); ++i) {
            ON_4dPoint h;
            c.GetCV(i, h);
            for (int j = 0; j < 2; ++j) s.SetCV(i, j, ON_4dPoint(h.x, h.y, 10.0 * j * h.w, h.w));
        }
        return s;
    };
    const auto A = half(0), B = half(ON_PI);
    const auto a = brepOf(A), b = brepOf(B);
    int ea = -1, eb = -1;
    for (int i = 0; i < a->m_E.Count(); ++i)
        if (a->m_E[i].PointAtStart().DistanceTo(P(-5, 0, 0)) < 1e-9 || a->m_E[i].PointAtEnd().DistanceTo(P(-5, 0, 0)) < 1e-9)
            if (std::abs(a->m_E[i].PointAtStart().x + 5) < 1e-9 && std::abs(a->m_E[i].PointAtEnd().x + 5) < 1e-9) ea = i;
    for (int i = 0; i < b->m_E.Count(); ++i)
        if (std::abs(b->m_E[i].PointAtStart().x + 5) < 1e-9 && std::abs(b->m_E[i].PointAtEnd().x + 5) < 1e-9) eb = i;
    CHECK(ea >= 0 && eb >= 0);
    for (bool smooth : {false, true}) {
        const auto r = dn::mergeSurfaces(*a, ea, *b, eb, smooth, 0.001);
        CHECK(r.brep != nullptr);
        if (!r.brep) continue;
        const ON_Surface& m = surfaceOf(*r.brep);
        bool round = true;
        for (int i = 0; i <= 40; ++i) {
            const ON_3dPoint p = m.PointAt(m.Domain(0).ParameterAt(i / 40.0), m.Domain(1).ParameterAt(i / 40.0));
            round = round && std::abs(std::hypot(p.x, p.y) - 5) < 1e-9;
        }
        CHECK(round);
        if (smooth) CHECK(r.note.find("crease") != std::string::npos);
    }
}

TEST(mergesrf_10_11_undo_and_after)
{
    Session s;
    const auto a = s.doc.add(*brepOf(sheet(0, 2, 6, 6))), b = s.doc.add(*brepOf(sheet(10, 2, 5, 6)));
    s.type({"MergeSrf"});
    s.run.input(dn::Input::pickedEdge(a, edgeAtX(*s.brep(a), 10), P(10, 5)));
    s.run.input(dn::Input::escape());
    CHECK(s.doc.objects().size() == 2);
    s.type({"MergeSrf"});
    s.run.input(dn::Input::pickedEdge(a, edgeAtX(*s.brep(a), 10), P(10, 5)));
    s.run.input(dn::Input::pickedEdge(b, edgeAtX(*s.brep(b), 10), P(10, 5)));
    CHECK(s.doc.objects().size() == 1);
    const auto merged = s.doc.objects()[0].id;
    s.doc.setPointsOn(merged, true);
    CHECK(dn::controlPoints(*s.doc.find(merged)->geometry).size() > 36);
    s.doc.setSelection({merged});
    s.type({"Rebuild", ""});
    CHECK(s.doc.find(merged) && s.brep(merged)->IsValid());
    s.type({"Undo", "Undo"});
    CHECK(s.doc.objects().size() == 2 && s.doc.find(a) && s.doc.find(b));
}

TEST(mergesrf_12_second_click_finds_the_other_surface)
{
    // The edges lie on each other: a click there may find the first surface again.
    Session s;
    const auto A = sheet(0, 2, 6, 6), B = sheet(10, 2, 5, 6);
    const auto a = s.doc.add(*brepOf(A)), b = s.doc.add(*brepOf(B));
    s.doc.add(*brepOf(sheet(40, 2, 5, 6)));  // another surface, not touching
    s.type({"MergeSrf", "Smooth"});
    const int ea = edgeAtX(*s.brep(a), 10);
    s.run.input(dn::Input::pickedEdge(a, ea, P(10, 5)));
    s.run.input(dn::Input::pickedEdge(a, ea, P(10, 5)));
    CHECK(!s.run.active() && s.doc.objects().size() == 2 && !s.doc.find(a) && !s.doc.find(b));
    const auto* m = s.brep(s.doc.selected().front());
    CHECK(m && farFrom(A, surfaceOf(*m)) < 1e-9 && farFrom(B, surfaceOf(*m)) < 1e-9);
}

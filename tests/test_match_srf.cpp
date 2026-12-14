// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// MatchSrf (docs/commands/match_srf.md, section 5).
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/ControlPoints.h"
#include "core/CurveMath.h"
#include "core/MatchSrf.h"
#include "core/Meshing.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
const double kPi = 3.14159265358979323846;
const double kTol = 0.001;
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double tol = 1e-6) { return std::abs(a - b) <= tol; }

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
    const ON_Brep* brep(dn::ObjectId id) const { return ON_Brep::Cast(doc.find(id)->geometry.get()); }
    bool saidText(const char* t) const { return said.find(t) != std::string::npos; }
    void pick(dn::ObjectId id, int e) { run.input(dn::Input::pickedEdge(id, e, ON_3dPoint::UnsetPoint)); }
};

std::unique_ptr<ON_Brep> wrap(ON_NurbsSurface* s)
{
    auto b = std::make_unique<ON_Brep>();
    ON_Surface* made = s;
    b->Create(made);
    return b;
}
// Points at x0 + i * dx, 2 j, height from a formula; x is the first parameter.
std::unique_ptr<ON_Brep> patch(double x0, double dx, int nu, int nv, double amp, double phase, int degree = 3)
{
    auto* s = new ON_NurbsSurface(3, false, degree + 1, degree + 1, nu, nv);
    s->MakeClampedUniformKnotVector(0, 1.0);
    s->MakeClampedUniformKnotVector(1, 1.0);
    for (int i = 0; i < nu; ++i)
        for (int j = 0; j < nv; ++j) s->SetCV(i, j, P(x0 + i * dx, 2.0 * j, amp * std::sin(0.8 * i + 0.9 * j + phase)));
    return wrap(s);
}
int edgeAtX(const ON_Brep& b, double x)
{
    for (int i = 0; i < b.m_E.Count(); ++i)
        if (near(b.m_E[i].PointAtStart().x, x, 1e-6) && near(b.m_E[i].PointAtEnd().x, x, 1e-6)) return i;
    return -1;
}
const ON_NurbsSurface* nurbs(const ON_Brep& b) { return ON_NurbsSurface::Cast(b.m_F[0].SurfaceOf()); }

// Along the changed edge (at x = surfaces' first-parameter end `u`), the gap to the target edge and the normal angle.
struct Report {
    double gap = 0, angle = 0, curvature = 0;
};
double crossCurvature(const ON_Surface& s, double u, double v, const ON_3dVector& dir)
{
    ON_3dPoint p;
    ON_3dVector Su, Sv, Suu, Suv, Svv;
    s.Ev2Der(u, v, p, Su, Sv, Suu, Suv, Svv);
    const double E = Su * Su, F = Su * Sv, G = Sv * Sv, det = E * G - F * F;
    const double r1 = dir * Su, r2 = dir * Sv;
    const double a = (G * r1 - F * r2) / det, b = (E * r2 - F * r1) / det;
    ON_3dVector n = ON_CrossProduct(Su, Sv);
    n.Unitize();
    return (a * a * Suu + 2 * a * b * Suv + b * b * Svv) * n;
}
Report measure(const ON_NurbsSurface& s, double u, const ON_BrepEdge& e, const ON_Surface& target)
{
    Report r;
    for (int i = 0; i <= 40; ++i) {
        const double v = s.Domain(1).ParameterAt((i + 0.5) / 41.0);
        const ON_3dPoint p = s.PointAt(u, v);
        r.gap = std::max(r.gap, p.DistanceTo(e.PointAt(dn::closestParameter(e, p))));
        double a = 0, c = 0;
        dn::nearestOnSurface(target, p, a, c);
        ON_3dVector n1 = s.NormalAt(u, v), n2 = target.NormalAt(a, c);
        r.angle = std::max(r.angle, std::acos(std::min(1.0, std::abs(n1 * n2))) * 180 / kPi);
        ON_3dPoint q;
        ON_3dVector du, dv;
        s.Ev1Der(u, v, q, du, dv);
        du.Unitize();
        const double k1 = crossCurvature(s, u, v, du), k2 = crossCurvature(target, a, c, du);
        r.curvature = std::max(r.curvature, std::abs(std::abs(k1) - std::abs(k2)) / (0.02 + std::abs(k2)));
    }
    return r;
}
// Rows counted from the x = u end; how many rows differ from the original.
int rowsMoved(const ON_NurbsSurface& before, const ON_NurbsSurface& after, bool atMin)
{
    int moved = 0;
    for (int r = 0; r < before.CVCount(0); ++r) {
        const int i = atMin ? r : before.CVCount(0) - 1 - r;
        bool same = true;
        for (int j = 0; j < before.CVCount(1); ++j) {
            ON_3dPoint a, b;
            before.GetCV(i, j, a);
            after.GetCV(i, j, b);
            same = same && a.DistanceTo(b) < 1e-9;
        }
        if (!same) moved = r + 1;
    }
    return moved;
}
}  // namespace

TEST(match_1_2_3_continuity)
{
    // The surface to change ends at x = 10, a little away from the target's edge at x = 11, in a different shape.
    const auto target = patch(11, 2, 7, 6, 0.8, 0.5);
    const auto srf = patch(0, 2, 6, 6, 0.3, 2.0);
    const int e = edgeAtX(*srf, 10), te = edgeAtX(*target, 11);
    CHECK(e >= 0 && te >= 0);
    const auto* before = nurbs(*srf);
    const double uEnd = before->Domain(0).Max();
    const auto check = [&](dn::Continuity c, int moved, double maxAngle) {
        int added = -1;
        std::string why;
        auto r = dn::matchSurface(*srf, e, *target, te, c, kTol, added, why);
        CHECK(r != nullptr);
        if (!r) return;
        CHECK(r->IsValid() && r->IsSurface());
        const auto* n = nurbs(*r);
        if (c != dn::Continuity::Curvature) CHECK(added == 0 && rowsMoved(*before, *n, false) == moved);
        const Report rep = measure(*n, uEnd, target->m_E[te], *target->m_F[0].SurfaceOf());
        CHECK(rep.gap < kTol);
        if (maxAngle > 0) CHECK(rep.angle < maxAngle);
        if (c == dn::Continuity::Curvature) CHECK(rep.curvature < 0.1);
    };
    // The move is spread over the surface: all rows but the opposite edge and the row next to it.
    check(dn::Continuity::Position, 4, 0);
    check(dn::Continuity::Tangency, 4, 0.5);
    check(dn::Continuity::Curvature, 4, 0.5);
}

TEST(match_10_far_moves_stay_smooth)
{
    // The edge has to travel 30 on a surface 10 long: the move is shared by the whole surface, with no bulge at the edge
    // and no extra control points.
    const auto target = patch(40, 2, 7, 6, 0.8, 0.5);
    const auto srf = patch(0, 2, 6, 6, 0.3, 2.0);
    for (auto c : {dn::Continuity::Tangency, dn::Continuity::Curvature}) {
        int added = -1;
        std::string why;
        auto r = dn::matchSurface(*srf, edgeAtX(*srf, 10), *target, edgeAtX(*target, 40), c, kTol, added, why);
        CHECK(r != nullptr);
        if (!r) continue;
        CHECK(added == 0);
        const auto* n = nurbs(*r);
        const Report rep = measure(*n, n->Domain(0).Max(), target->m_E[edgeAtX(*target, 40)], *target->m_F[0].SurfaceOf());
        CHECK(rep.gap < kTol && rep.angle < 0.5);
        double most = 0;
        for (int i = 0; i <= 10; ++i)
            for (int j = 0; j <= 200; ++j) {
                const double u = n->Domain(0).ParameterAt(j / 200.0), v = n->Domain(1).ParameterAt((i + 0.5) / 11.0);
                ON_3dPoint q;
                ON_3dVector du, dv;
                n->Ev1Der(u, v, q, du, dv);
                du.Unitize();
                most = std::max(most, std::abs(crossCurvature(*n, u, v, du)));
            }
        CHECK(most < 0.15);
        // The opposite edge and the row next to it did not move.
        const auto* before = nurbs(*srf);
        bool still = true;
        for (int i = 0; i < 2; ++i)
            for (int j = 0; j < 6; ++j) {
                ON_3dPoint a, b;
                before->GetCV(i, j, a);
                n->GetCV(i, j, b);
                still = still && a.DistanceTo(b) < 1e-9;
            }
        CHECK(still);
    }
}

TEST(match_11_default_continuity_is_curvature)
{
    Session s;
    s.type({"MatchSrf"});
    CHECK(s.run.prompt().options[0].value == "Curvature");
    s.run.input(dn::Input::escape());
}

TEST(match_12_rows_do_not_wander_or_fold)
{
    // A steep, wavy surface pulled a long way: the rows stay in order along the edge and the surface does not fold.
    auto* src = new ON_NurbsSurface(3, false, 4, 4, 8, 8);
    src->MakeClampedUniformKnotVector(0, 1.0);
    src->MakeClampedUniformKnotVector(1, 1.0);
    for (int i = 0; i < 8; ++i)
        for (int j = 0; j < 8; ++j) src->SetCV(i, j, P(i * 20.0, j * 18.0, 14 * std::sin(1.4 * i + 0.9 * j)));
    const auto srf = wrap(src);
    auto* tg = new ON_NurbsSurface(3, false, 4, 4, 8, 8);
    tg->MakeClampedUniformKnotVector(0, 1.0);
    tg->MakeClampedUniformKnotVector(1, 1.0);
    for (int i = 0; i < 8; ++i)
        for (int j = 0; j < 8; ++j) tg->SetCV(i, j, P(250 + i * 20.0, j * 20.0 - 6, 12 * std::cos(0.8 * i + 1.1 * j)));
    const auto target = wrap(tg);
    for (auto c : {dn::Continuity::Tangency, dn::Continuity::Curvature}) {
        int added = -1;
        std::string why;
        auto r = dn::matchSurface(*srf, edgeAtX(*srf, 140), *target, edgeAtX(*target, 250), c, kTol, added, why);
        CHECK(r != nullptr);
        if (!r) continue;
        const auto* n = nurbs(*r);
        double smallest = 1;
        for (int i = 0; i <= 200; ++i)
            for (int j = 0; j <= 200; ++j) {
                ON_3dPoint q;
                ON_3dVector du, dv;
                n->Ev1Der(n->Domain(0).ParameterAt(i / 200.0), n->Domain(1).ParameterAt(j / 200.0), q, du, dv);
                smallest = std::min(smallest, ON_CrossProduct(du, dv).Length() / (du.Length() * dv.Length()));
            }
        CHECK(smallest > 0.2);
        // Along the edge the rows move on steadily: y keeps increasing.
        const int rowsAcross = n->CVCount(0);
        bool ordered = true;
        for (int r0 = 1; r0 <= 2; ++r0)
            for (int j = 1; j < n->CVCount(1); ++j) {
                ON_3dPoint a, b;
                n->GetCV(rowsAcross - 1 - r0, j - 1, a);
                n->GetCV(rowsAcross - 1 - r0, j, b);
                ordered = ordered && b.y > a.y;
            }
        CHECK(ordered);
    }
}

TEST(match_13_same_point_count_is_exact_from_the_target_rows)
{
    // As many points along the edge as the target, but its spans spaced differently, and the other way round too: the
    // first rows come straight from the target's rows, so nothing is added and the seam is exact.
    for (bool reversed : {false, true}) {
        auto* skewed = new ON_NurbsSurface(*nurbs(*patch(11, 2, 7, 6, 0.8, 0.5)));
        skewed->SetKnot(1, 3, 0.4);
        skewed->SetKnot(1, 4, 2.2);
        if (reversed) skewed->Reverse(1);
        const auto target = wrap(skewed);
        const auto srf = patch(0, 2, 6, 6, 0.3, 2.0);
        for (auto c : {dn::Continuity::Tangency, dn::Continuity::Curvature}) {
            int added = -1;
            std::string why;
            auto r = dn::matchSurface(*srf, edgeAtX(*srf, 10), *target, edgeAtX(*target, 11), c, kTol, added, why);
            CHECK(r != nullptr);
            if (!r) continue;
            CHECK(added == 0);
            const auto* n = nurbs(*r);
            CHECK(n->CVCount(1) == 6);
            const Report rep = measure(*n, n->Domain(0).Max(), target->m_E[edgeAtX(*target, 11)], *target->m_F[0].SurfaceOf());
            CHECK(rep.gap < 1e-7 && rep.angle < 1e-3);
            if (c == dn::Continuity::Curvature) CHECK(rep.curvature < 1e-3);
        }
    }
}

TEST(match_4_target_with_other_knots)
{
    // A target with many more spans than the surface: points have to be added.
    const auto target = patch(11, 0.5, 40, 40, 1.2, 0.5);
    const auto srf = patch(0, 2, 6, 5, 0.3, 2.0);
    const int e = edgeAtX(*srf, 10), te = edgeAtX(*target, 11);
    int added = -1;
    std::string why;
    auto r = dn::matchSurface(*srf, e, *target, te, dn::Continuity::Tangency, kTol, added, why);
    CHECK(r != nullptr);
    if (!r) return;
    CHECK(added > 0);
    const auto* n = nurbs(*r);
    CHECK(n->CVCount(1) == 5 + added);
    const Report rep = measure(*n, n->Domain(0).Max(), target->m_E[te], *target->m_F[0].SurfaceOf());
    CHECK(rep.gap < kTol && rep.angle < 0.6);
}

TEST(match_5_reversed_edge)
{
    // The target's second parameter runs the other way.
    auto* s = new ON_NurbsSurface(3, false, 4, 4, 6, 6);
    s->MakeClampedUniformKnotVector(0, 1.0);
    s->MakeClampedUniformKnotVector(1, 1.0);
    for (int i = 0; i < 6; ++i)
        for (int j = 0; j < 6; ++j) s->SetCV(i, j, P(11 + 2.0 * i, 10 - 2.0 * j, 0.4 * std::sin(0.8 * i + 0.9 * j)));
    const auto target = wrap(s);
    const auto srf = patch(0, 2, 6, 6, 0.3, 2.0);
    int added = -1;
    std::string why;
    auto r = dn::matchSurface(*srf, edgeAtX(*srf, 10), *target, edgeAtX(*target, 11), dn::Continuity::Tangency, kTol, added, why);
    CHECK(r != nullptr);
    if (!r) return;
    const auto* n = nurbs(*r);
    // No twist: the point at y = 0 of the surface goes to y = 0 of the target.
    CHECK(near(n->PointAt(n->Domain(0).Max(), n->Domain(1).Min()).y, 0, 0.01) && near(n->PointAt(n->Domain(0).Max(), n->Domain(1).Max()).y, 10, 0.01));
    const Report rep = measure(*n, n->Domain(0).Max(), target->m_E[edgeAtX(*target, 11)], *target->m_F[0].SurfaceOf());
    CHECK(rep.gap < kTol && rep.angle < 0.6);
}

TEST(match_6_interior_and_trimmed_targets)
{
    Session s;
    // A box's edge as the target (an edge between two faces).
    s.type({"Box", "11,0", "21,10", "10"});
    const auto box = s.doc.objects().back().id;
    const ON_Brep* b = s.brep(box);
    int top = -1;
    for (int i = 0; i < b->m_E.Count(); ++i) {
        const ON_3dPoint p = b->m_E[i].PointAtStart(), q = b->m_E[i].PointAtEnd();
        if (near(p.x, 11) && near(q.x, 11) && near(p.z, 10) && near(q.z, 10)) top = i;
    }
    CHECK(top >= 0);
    const auto srf = patch(0, 2, 6, 6, 0.3, 2.0);
    int added = -1;
    std::string why;
    auto r = dn::matchSurface(*srf, edgeAtX(*srf, 10), *b, top, dn::Continuity::Position, kTol, added, why);
    CHECK(r != nullptr);
    if (r) CHECK(near(r->BoundingBox().m_max.z, 10, 0.5) && r->IsValid());

    // A trimmed edge (one side of a plate with a corner cut off along a diagonal).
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
    const ON_Brep* pb = s.brep(piece);
    int diag = -1;
    for (int i = 0; i < pb->m_E.Count(); ++i) {
        const ON_3dPoint p = pb->m_E[i].PointAtStart(), q = pb->m_E[i].PointAtEnd();
        if (std::abs(p.x - q.x) > 5 && std::abs(p.y - q.y) > 5) diag = i;
    }
    CHECK(diag >= 0);
    auto r2 = dn::matchSurface(*srf, edgeAtX(*srf, 10), *pb, diag, dn::Continuity::Tangency, kTol, added, why);
    CHECK(r2 != nullptr);
    if (r2) {
        const auto* n = nurbs(*r2);
        const double u = n->Domain(0).Max();
        const double v = n->Domain(1).Mid();
        CHECK(near(n->PointAt(u, v).z, 0, 1e-3) && r2->IsValid());
        ON_3dVector nrm = n->NormalAt(u, v);
        CHECK(std::abs(nrm.z) > 0.999);  // flat like the plate
    }
}

TEST(match_7_refusals)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto box = s.doc.objects().back().id;
    s.type({"MatchSrf"});
    s.pick(box, 0);
    CHECK(s.run.active() && s.saidText("Explode") && s.run.prompt().pickEdges);
    s.run.input(dn::Input::escape());

    s.said.clear();
    std::string why;
    auto side = dn::revolveCurve(ON_LineCurve(P(5, 0, 0), P(5, 0, 10)), ON_Line(P(0, 0, 0), P(0, 0, 1)), 2 * kPi, 0.001, why);
    const auto cyl = s.doc.add(*side);
    s.type({"MatchSrf"});
    int circle = -1;
    for (int i = 0; i < s.brep(cyl)->m_E.Count(); ++i)
        if (s.brep(cyl)->m_E[i].IsClosed()) circle = i;
    s.pick(cyl, circle);
    CHECK(s.saidText("Rebuild") && s.run.active());
    s.run.input(dn::Input::escape());

    // Too few rows for the continuity asked.
    int added = 0;
    const auto thin = patch(0, 2, 2, 6, 0.3, 2.0, 1);
    const auto target = patch(11, 2, 7, 6, 0, 0.5);
    auto r = dn::matchSurface(*thin, edgeAtX(*thin, 2), *target, edgeAtX(*target, 11), dn::Continuity::Tangency, kTol, added, why);
    CHECK(r == nullptr && why.find("Rebuild") != std::string::npos);
    auto r2 = dn::matchSurface(*thin, edgeAtX(*thin, 2), *target, edgeAtX(*target, 11), dn::Continuity::Position, kTol, added, why);
    CHECK(r2 != nullptr);
}

TEST(match_8_9_command_undo_join)
{
    Session s;
    const auto target = s.doc.add(*patch(11, 2, 7, 6, 0.8, 0.5));
    const auto srf = s.doc.add(*patch(0, 2, 6, 6, 0.3, 2.0));
    s.type({"MatchSrf"});
    CHECK(s.run.prompt().text.find("change") != std::string::npos);
    s.pick(srf, edgeAtX(*s.brep(srf), 10));
    s.pick(srf, edgeAtX(*s.brep(srf), 10));
    CHECK(s.saidText("different edge"));
    s.pick(target, edgeAtX(*s.brep(target), 11));
    CHECK(s.run.active() && !s.run.preview(P(0, 0)).shapes.empty());
    const ON_Brep before(*s.brep(srf));
    s.run.input(dn::Input::escape());
    CHECK(s.doc.objects().size() == 2 && near(s.brep(srf)->BoundingBox().m_max.x, before.BoundingBox().m_max.x));
    s.type({"MatchSrf"});
    s.pick(srf, edgeAtX(*s.brep(srf), 10));
    s.pick(target, edgeAtX(*s.brep(target), 11));
    s.type({""});
    CHECK(!s.run.active() && s.saidText("Matched") && s.doc.objects().size() == 2);
    CHECK(near(s.brep(srf)->BoundingBox().m_max.x, 11, 1e-3));
    s.type({"Undo"});
    CHECK(near(s.brep(srf)->BoundingBox().m_max.x, 10, 0.01));
    s.type({"Redo"});
    const ON_Mesh m = dn::closedMesh(*s.brep(srf), dn::meshQuality(*s.brep(srf), 1));
    CHECK(m.FaceCount() > 0 && dn::controlPoints(*s.brep(srf)).size() == 36);
    s.doc.setSelection({srf, target});
    s.type({"Join"});
    bool joined = false;
    for (const auto& o : s.doc.objects())
        if (const auto* br = ON_Brep::Cast(o.geometry.get()); br && br->m_F.Count() == 2) joined = br->IsValid();
    CHECK(joined);
}

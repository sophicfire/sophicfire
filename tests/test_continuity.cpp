// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// GCon and EdgeContinuity (docs/commands/continuity_check.md, section 5).
#include <cmath>
#include <memory>

#include "core/Blend.h"
#include "core/BlendSrf.h"
#include "core/CommandRunner.h"
#include "core/Continuity.h"
#include "core/Document.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }
std::unique_ptr<ON_Brep> square(double x0, double y0, double sx, double sy)
{
    auto* ps = new ON_PlaneSurface(ON_xy_plane);
    ps->SetExtents(0, ON_Interval(x0, x0 + sx), true);
    ps->SetExtents(1, ON_Interval(y0, y0 + sy), true);
    std::unique_ptr<ON_Brep> b(ON_Brep::New());
    ON_Surface* s = ps;
    b->Create(s);
    return b;
}
ON_3dPoint mid(const ON_BrepEdge& e) { return e.PointAt(e.Domain().Mid()); }
int edgeAt(const ON_Brep& b, const ON_3dPoint& p)
{
    int best = -1;
    double d = 1e300;
    for (int i = 0; i < b.m_E.Count(); ++i)
        if (mid(b.m_E[i]).DistanceTo(p) < d) d = mid(b.m_E[i]).DistanceTo(p), best = i;
    return best;
}
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    const ON_Brep* brep(dn::ObjectId id) const { return ON_Brep::Cast(doc.find(id)->geometry.get()); }
    void pickEdge(dn::ObjectId id, int e) { run.input(dn::Input::pickedEdge(id, e, mid(brep(id)->m_E[e]))); }
    // GCon on two curves, each clicked at a point.
    void gcon(dn::ObjectId a, const ON_3dPoint& pa, dn::ObjectId b, const ON_3dPoint& pb)
    {
        said.clear();
        run.typed("GCon");
        run.input(dn::Input::pickedCurve(a, pa));
        run.input(dn::Input::pickedCurve(b, pb));
    }
};
// The hairs drawn: (green, red).
std::pair<size_t, size_t> hairs(const dn::CommandRunner& run)
{
    size_t g = 0, r = 0;
    for (const auto& m : run.preview(ON_3dPoint::UnsetPoint).marks)
        if (m.color.Red() != m.color.Green()) (m.color.Red() > m.color.Green() ? r : g) += m.curves.size();  // not the grey tip line
    return {g, r};
}
}  // namespace

TEST(continuity_1_4_gcon)
{
    // 1: a line, then an arc leaving its end along it: G1, not G2.
    Session s;
    const auto line = s.doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    ON_Arc arc(ON_Circle(ON_Plane(P(10, 5), ON_3dVector::ZAxis), 5), ON_PI / 2);
    arc.Rotate(-ON_PI / 2, ON_3dVector::ZAxis, P(10, 5));  // from (10, 0), turning left
    const auto a = s.doc.add(ON_ArcCurve(arc));
    s.gcon(line, P(9, 0), a, arc.StartPoint());
    CHECK(has(s.said, "Curves are G1, not G2."));
    CHECK(has(s.said, "Radius difference = one straight"));
    CHECK(s.run.active());
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());

    // 2: a curvature blend from an arc to another: G2 at both ends.
    ON_ArcCurve c1(ON_Arc(ON_Circle(P(0, 20), 4), ON_PI / 2)), c2(ON_Arc(ON_Circle(P(20, 20), 6), ON_PI / 2));
    dn::BlendEnd e1{&c1, true}, e2{&c2, false};
    std::string why;
    auto blend = dn::blendCurves(e1, e2, why);
    CHECK(blend != nullptr);
    if (blend) {
        dn::ContinuityLimits lim;
        CHECK(dn::compareCurveEnds(c1, true, *blend, false, lim).level == 2);
        CHECK(dn::compareCurveEnds(*blend, true, c2, false, lim).level == 2);
        // The order does not matter.
        CHECK(dn::compareCurveEnds(c2, false, *blend, true, lim).level == 2);
    }

    // 3: two lines meeting at 30°: G0.
    const auto l1 = s.doc.add(ON_LineCurve(P(0, 40), P(10, 40)));
    const auto l2 = s.doc.add(ON_LineCurve(P(10, 40), P(10 + 10 * std::cos(ON_PI / 6), 40 + 10 * std::sin(ON_PI / 6))));
    s.gcon(l1, P(8, 40), l2, P(11, 40.5));
    CHECK(has(s.said, "Curves are G0, not G1.") && has(s.said, "Tangent difference = 30.00°"));
    CHECK(has(s.said, "Radius difference = both straight"));
    s.run.input(dn::Input::enter());

    // 4: ends 0.5 apart: not touching, the angle still told.
    const auto l3 = s.doc.add(ON_LineCurve(P(10.5, 40), P(20, 40)));
    s.gcon(l1, P(8, 40), l3, P(11, 40));
    CHECK(has(s.said, "Curves are not touching (0.5") && has(s.said, "Tangent difference = 0.00°"));
    s.run.input(dn::Input::escape());

    // Clicked near the start: the start is used.
    CHECK(!dn::nearerIsEnd(ON_LineCurve(P(0, 0), P(10, 0)), 2));
    CHECK(dn::nearerIsEnd(ON_LineCurve(P(0, 0), P(10, 0)), 8));
}

TEST(continuity_5_6_joined_edges)
{
    // 5: a box's edge: G0, 90° all along.
    Session s;
    ON_3dPoint c[8] = {P(0, 0, 0), P(10, 0, 0), P(10, 10, 0), P(0, 10, 0), P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10)};
    const auto box = s.doc.add(*std::unique_ptr<ON_Brep>(ON_BrepBox(c)));
    s.run.typed("EdgeContinuity");
    s.pickEdge(box, edgeAt(*s.brep(box), P(5, 0, 0)));  // joined: no second pick
    CHECK(has(s.said, "Edges are G0, not G1.") && has(s.said, "Tangency: max 90.00°") && has(s.said, "(40 samples)"));
    CHECK(s.run.active());
    s.run.input(dn::Input::enter());

    // 6: a cylinder's seam, the face against itself: G2.
    std::unique_ptr<ON_Brep> cyl(ON_BrepCylinder(ON_Cylinder(ON_Circle(P(0, 0, 0), 5), 10), false, false));
    int seam = -1;
    for (int e = 0; e < cyl->m_E.Count(); ++e)
        if (cyl->m_E[e].m_ti.Count() == 2) seam = e;
    CHECK(seam >= 0);
    if (seam >= 0) {
        const dn::EdgeComparison r = dn::compareEdges(*cyl, cyl->m_E[seam].m_ti[0], *cyl, cyl->m_E[seam].m_ti[1], 40, {});
        CHECK(r.ok && r.level == 2 && r.maxAngle < 1e-6 && r.maxCurvature < 1e-6);
    }
}

TEST(continuity_7_blend_srf)
{
    // 7: two squares at an angle, blended with Curvature, Tangency or Position: G2, G1, G0 where the blend meets them.
    const double tol = 0.001;
    auto a = square(0, 0, 10, 10);
    auto b = square(0, 0, 10, 10);
    ON_Xform x;
    x.Rotation(ON_PI / 3, ON_3dVector::YAxis, P(0, 0, 0));
    b->Transform(x);
    b->Translate(ON_3dVector(20, 0, 5));
    const int ea = edgeAt(*a, P(10, 5));
    int ebest = 0;
    double dmin = 1e300;
    for (int e = 0; e < b->m_E.Count(); ++e)
        if (mid(b->m_E[e]).DistanceTo(P(10, 5)) < dmin) dmin = mid(b->m_E[e]).DistanceTo(P(10, 5)), ebest = e;
    const dn::Continuity kinds[3] = {dn::Continuity::Position, dn::Continuity::Tangency, dn::Continuity::Curvature};
    for (int k = 0; k < 3; ++k) {
        std::string why;
        auto blend = dn::blendSurfaces({a.get(), ea, kinds[k]}, {b.get(), ebest, kinds[k]}, tol, why);
        CHECK(blend != nullptr);
        if (!blend) continue;
        int be = -1;
        for (int e = 0; e < blend->m_E.Count(); ++e)
            if (mid(blend->m_E[e]).DistanceTo(mid(a->m_E[ea])) < 0.01) be = e;
        CHECK(be >= 0);
        if (be < 0) continue;
        dn::ContinuityLimits lim;
        lim.distance = tol;
        const dn::EdgeComparison r = dn::compareEdges(*a, a->m_E[ea].m_ti[0], *blend, blend->m_E[be].m_ti[0], 40, lim);
        CHECK(r.ok);
        if (k == 0) CHECK(r.level == 0);
        if (k == 1) CHECK(r.level >= 1);
        if (k == 2) CHECK(r.level == 2);
    }
}

TEST(continuity_8_10_edges_apart)
{
    // 8: JoinEdge's squares 0.05 apart: not touching, the hairs red where they are off.
    Session s;
    const auto a = s.doc.add(*square(0, 0, 10, 10));
    const auto b = s.doc.add(*square(10.05, 0, 10, 10));
    const bool couldUndo = s.doc.canUndo();
    s.run.typed("EdgeContinuity");
    s.pickEdge(a, edgeAt(*s.brep(a), P(10, 5)));
    CHECK(s.run.active());
    s.pickEdge(b, edgeAt(*s.brep(b), P(10.05, 5)));
    CHECK(has(s.said, "Edges are not touching (up to 0.05") && has(s.said, "Position: max 0.05"));
    s.run.typed("Position");
    auto h = hairs(s.run);
    CHECK(h.second == 40 && h.first == 0);
    s.run.typed("Tangency");  // flat squares side by side: smooth, all green
    h = hairs(s.run);
    CHECK(h.first == 40 && h.second == 0);
    // 10: Enter: the hairs go, nothing changed.
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active() && s.run.preview(ON_3dPoint::UnsetPoint).marks.empty());
    CHECK(s.doc.objects().size() == 2 && s.doc.canUndo() == couldUndo);

    // 9: a shorter edge reaching past the end of the longer: only the overlap.
    Session t;
    const auto c = t.doc.add(*square(0, 0, 10, 10));
    const auto d = t.doc.add(*square(10, 5, 10, 6));  // its left edge from y 5 to 11: 5 of its 6 along the other
    t.run.typed("EdgeContinuity");
    t.pickEdge(c, edgeAt(*t.brep(c), P(10, 5)));
    t.pickEdge(d, edgeAt(*t.brep(d), P(10, 8)));
    CHECK(has(t.said, "Edges are G2.") && has(t.said, "Compared over 8"));
}

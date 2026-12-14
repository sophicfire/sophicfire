// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// FlattenSrf (docs/commands/flatten_srf.md, section 5).
#include <array>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/FlattenSrf.h"
#include "core/SoftEdit.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

// A surface turned round the z axis from a profile line in the xz plane.
std::unique_ptr<ON_Brep> turned(const ON_3dPoint& from, const ON_3dPoint& to)
{
    auto* s = new ON_RevSurface();
    s->m_curve = new ON_LineCurve(from, to);
    s->m_axis = ON_Line(P(0, 0), P(0, 0, 1));
    s->m_angle = ON_Interval(0, 2 * ON_PI);
    s->m_t = s->m_angle;
    auto b = std::make_unique<ON_Brep>();
    ON_Surface* srf = s;
    b->Create(srf);
    return b;
}

// The closed edges (the circles of a turned surface), in order.
std::vector<int> closedEdges(const ON_Brep& b)
{
    std::vector<int> e;
    for (int i = 0; i < b.m_E.Count(); ++i)
        if (b.m_E[i].IsClosed()) e.push_back(i);
    return e;
}

// The outline's pieces' lengths: [first edge, far end, second edge, near end] (an end of length 0 left out).
std::vector<double> pieces(const ON_Curve& c)
{
    std::vector<double> l;
    if (const auto* pc = ON_PolyCurve::Cast(&c))
        for (int i = 0; i < pc->Count(); ++i) l.push_back(dn::curveLength(*pc->SegmentCurve(i)));
    return l;
}

double total(const ON_Curve& c)
{
    double t = 0;
    for (double l : pieces(c)) t += l;
    return t;
}

bool flatClosed(const ON_Curve& c)
{
    const ON_BoundingBox bb = c.BoundingBox();
    return c.IsClosed() && std::abs(bb.m_min.z) < 1e-9 && std::abs(bb.m_max.z) < 1e-9;
}

int edgeBetween(const ON_Brep& b, const ON_3dPoint& p, const ON_3dPoint& q)
{
    for (int i = 0; i < b.m_E.Count(); ++i) {
        const ON_3dPoint s = b.m_E[i].PointAtStart(), e = b.m_E[i].PointAtEnd();
        if ((s.DistanceTo(p) < 1e-9 && e.DistanceTo(q) < 1e-9) || (s.DistanceTo(q) < 1e-9 && e.DistanceTo(p) < 1e-9)) return i;
    }
    return -1;
}

}  // namespace

TEST(flatten_srf_1_4_cylinder_cone_band_reversed)
{
    const double tol = 0.001;
    // 1: a cylinder's two circles: a 62.83 x 20 rectangle, nothing shorter across.
    std::unique_ptr<ON_Brep> cyl(ON_BrepCylinder(ON_Cylinder(ON_Circle(ON_Plane::World_xy, 10), 20), false, false));
    const auto ce = closedEdges(*cyl);
    CHECK(ce.size() == 2);
    if (ce.size() == 2) {
        dn::FlattenResult r = dn::flattenEdges(*cyl, ce[0], *cyl, ce[1], 1, tol);
        CHECK(r.outline && r.acrossFace && r.across < 1e-9);
        if (r.outline) {
            CHECK(flatClosed(*r.outline));
            const ON_BoundingBox bb = r.outline->BoundingBox();
            CHECK(std::abs((bb.m_max.x - bb.m_min.x) / (20 * ON_PI) - 1) < 0.001 && std::abs((bb.m_max.y - bb.m_min.y) / 20 - 1) < 0.001);
        }
    }
    // 2: a cone frustum (radii 10 and 5, slant 10): a ring sector, arcs 62.83 and 31.42, ends 10.
    auto cone = turned(P(10, 0, 0), P(5, 0, std::sqrt(75.0)));
    const auto ke = closedEdges(*cone);
    CHECK(ke.size() == 2);
    if (ke.size() == 2) {
        dn::FlattenResult r = dn::flattenEdges(*cone, ke[0], *cone, ke[1], 0.5, tol);
        CHECK(r.outline && r.acrossFace && r.across < 1e-9);
        const auto l = r.outline ? pieces(*r.outline) : std::vector<double>{};
        CHECK(l.size() == 4);
        if (l.size() == 4) {
            CHECK(std::abs(std::max(l[0], l[2]) / (20 * ON_PI) - 1) < 0.005 && std::abs(std::min(l[0], l[2]) / (10 * ON_PI) - 1) < 0.005);
            CHECK(std::abs(l[1] / 10 - 1) < 0.005 && std::abs(l[3] / 10 - 1) < 0.005);
        }
        // 7: a finer spacing is nearer.
        dn::FlattenResult coarse = dn::flattenEdges(*cone, ke[0], *cone, ke[1], 2, tol);
        const auto lc = coarse.outline ? pieces(*coarse.outline) : std::vector<double>{};
        if (l.size() == 4 && lc.size() == 4)
            CHECK(std::abs(std::max(lc[0], lc[2]) - 20 * ON_PI) >= std::abs(std::max(l[0], l[2]) - 20 * ON_PI) - 1e-9);
    }
    // 3: an S-shaped strip standing up (an S curve moved up 10): two parallel straight edges as long as the S.
    ON_NurbsCurve S;
    {
        const std::vector<ON_3dPoint> pts{P(0, 0), P(10, 8), P(20, -8), P(30, 0)};
        ON_NurbsCurve* k = ON_NurbsCurve::New(3, false, 4, 4);
        ON_MakeClampedUniformKnotVector(4, 4, k->m_knot, 1.0);
        for (int i = 0; i < 4; ++i) k->SetCV(i, pts[size_t(i)]);
        S = *k;
        delete k;
    }
    ON_NurbsSurface ns(3, false, 4, 2, 4, 2);
    for (int i = 0; i < ns.KnotCount(0); ++i) ns.m_knot[0][i] = S.m_knot[i];
    ns.m_knot[1][0] = 0, ns.m_knot[1][1] = 1;
    for (int i = 0; i < 4; ++i) {
        ON_3dPoint c;
        S.GetCV(i, c);
        ns.SetCV(i, 0, c), ns.SetCV(i, 1, c + ON_3dVector(0, 0, 10));
    }
    ON_Brep band;
    ON_Surface* bs = new ON_NurbsSurface(ns);
    band.Create(bs);
    const int bottom = edgeBetween(band, P(0, 0), P(30, 0)), top = edgeBetween(band, P(0, 0, 10), P(30, 0, 10));
    CHECK(bottom >= 0 && top >= 0);
    if (bottom >= 0 && top >= 0) {
        dn::FlattenResult r = dn::flattenEdges(band, bottom, band, top, 0.5, tol);
        CHECK(r.outline && r.acrossFace && r.across < 1e-9);
        if (r.outline) {
            const ON_BoundingBox bb = r.outline->BoundingBox();
            CHECK(std::abs((bb.m_max.x - bb.m_min.x) / dn::curveLength(S) - 1) < 0.001 && std::abs(bb.m_max.y - bb.m_min.y - 10) < 0.001);
        }
    }
    // 4 and 5: edges of two faces of a box (no face has both), the second either way round: paired by length, the
    // same rectangle 4 x |(0, 3, 2)|, the rungs not crossing.
    std::unique_ptr<ON_Brep> box(ON_BrepBox(std::array<ON_3dPoint, 8>{P(0, 0), P(4, 0), P(4, 3), P(0, 3), P(0, 0, 2), P(4, 0, 2), P(4, 3, 2), P(0, 3, 2)}.data()));
    const int front = edgeBetween(*box, P(0, 0), P(4, 0)), back = edgeBetween(*box, P(0, 3, 2), P(4, 3, 2));
    CHECK(front >= 0 && back >= 0);
    if (front >= 0 && back >= 0) {
        dn::FlattenResult r = dn::flattenEdges(*box, front, *box, back, 0.5, tol);
        CHECK(r.outline && !r.acrossFace);
        if (r.outline) {
            const ON_BoundingBox bb = r.outline->BoundingBox();
            CHECK(std::abs(bb.m_max.x - bb.m_min.x - 4) < 1e-6 && std::abs(bb.m_max.y - bb.m_min.y - std::sqrt(13.0)) < 1e-6);
            CHECK(std::abs(total(*r.outline) - 2 * (4 + std::sqrt(13.0))) < 1e-6);  // not crossed over
        }
        // The other way round (the box's two edges run opposite ways or not: oriented either way, the same).
        dn::FlattenResult rr = dn::flattenEdges(*box, back, *box, front, 0.5, tol);
        CHECK(rr.outline && std::abs(total(*rr.outline) - 2 * (4 + std::sqrt(13.0))) < 1e-6);
    }
}

TEST(flatten_srf_6_not_developable_spacing)
{
    const double tol = 0.001;
    // 6: a band of a sphere (the equator up to 60 degrees): made, much shorter across than the surface.
    const ON_Arc arc(ON_Circle(ON_Plane(P(0, 0), ON_3dVector::XAxis, ON_3dVector::ZAxis), 10), ON_Interval(0, ON_PI / 3));
    auto* s = new ON_RevSurface();
    s->m_curve = new ON_ArcCurve(arc);
    s->m_axis = ON_Line(P(0, 0), P(0, 0, 1));
    s->m_angle = ON_Interval(0, 2 * ON_PI);
    s->m_t = s->m_angle;
    ON_Brep sphereBand;
    ON_Surface* srf = s;
    sphereBand.Create(srf);
    const auto e = closedEdges(sphereBand);
    CHECK(e.size() == 2);
    if (e.size() == 2) {
        dn::FlattenResult r = dn::flattenEdges(sphereBand, e[0], sphereBand, e[1], 1, tol);
        CHECK(r.outline && r.acrossFace && r.across > 0.01);
    }
    // The spacing offered: a round number near a fiftieth of the longer edge.
    std::unique_ptr<ON_Brep> cyl(ON_BrepCylinder(ON_Cylinder(ON_Circle(ON_Plane::World_xy, 10), 20), false, false));
    const auto ce = closedEdges(*cyl);
    if (ce.size() == 2) CHECK(std::abs(dn::defaultFlattenSpacing(*cyl, ce[0], *cyl, ce[1]) - 1) < 1e-12);  // 62.8 / 50 = 1.26 -> 1
}

TEST(flatten_srf_7_10_command)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    const auto cyl = doc.add(*std::unique_ptr<ON_Brep>(ON_BrepCylinder(ON_Cylinder(ON_Circle(ON_Plane::World_xy, 10), 20), false, false)));
    const auto& b = *ON_Brep::Cast(doc.find(cyl)->geometry.get());
    const auto ce = closedEdges(b);
    CHECK(ce.size() == 2);
    if (ce.size() != 2) return;
    // 8: the same edge twice: said, still waiting for the second.
    run.typed("FlattenSrf");
    run.input(dn::Input::pickedEdge(cyl, ce[0], P(10, 0)));
    run.input(dn::Input::pickedEdge(cyl, ce[0], P(10, 0)));
    CHECK(said.find("Select two different edges.") != std::string::npos);
    run.input(dn::Input::pickedEdge(cyl, ce[1], P(10, 0, 20)));
    // 7: the spacing offered is a round number (1), typed 0.5.
    run.input(dn::Input::typed("0.5"));
    CHECK(said.find("Flattened 2 edges: 127 samples, outline 62.83") != std::string::npos);
    CHECK(said.find("shorter than the surface by at most 0.00 %") != std::string::npos);
    // 10: one closed flat curve on the construction plane, right of the cylinder, selected.
    CHECK(doc.objects().size() == 2 && doc.selected().size() == 1);
    if (doc.objects().size() == 2) {
        const auto* c = ON_Curve::Cast(doc.objects().back().geometry.get());
        CHECK(c && flatClosed(*c) && c->BoundingBox().m_min.x > 10);
    }
    // 9: one Undo takes it away; Escape makes nothing and does not keep a typed spacing.
    run.typed("Undo");
    CHECK(doc.objects().size() == 1);
    said.clear();
    run.typed("FlattenSrf");
    run.input(dn::Input::pickedEdge(cyl, ce[0], P(10, 0)));
    run.input(dn::Input::pickedEdge(cyl, ce[1], P(10, 0, 20)));
    run.input(dn::Input::enter());  // the remembered 0.5
    CHECK(said.find("127 samples") != std::string::npos);
    run.typed("Undo");
    // 5: edges of two faces: approximate, said.
    said.clear();
    const auto bx = doc.add(*std::unique_ptr<ON_Brep>(ON_BrepBox(std::array<ON_3dPoint, 8>{P(30, 0), P(34, 0), P(34, 3), P(30, 3), P(30, 0, 2), P(34, 0, 2), P(34, 3, 2), P(30, 3, 2)}.data())));
    const auto& bb = *ON_Brep::Cast(doc.find(bx)->geometry.get());
    run.typed("FlattenSrf");
    run.input(dn::Input::pickedEdge(bx, edgeBetween(bb, P(30, 0), P(34, 0)), P(32, 0)));
    run.input(dn::Input::pickedEdge(bx, edgeBetween(bb, P(30, 3, 2), P(34, 3, 2)), P(32, 3, 2)));
    run.input(dn::Input::enter());
    CHECK(said.find("approximate") != std::string::npos);
    // A surface with one edge only (a sphere's seam): said at once.
    said.clear();
    const auto ball = doc.add(*std::unique_ptr<ON_Brep>(ON_BrepSphere(ON_Sphere(P(0, 60), 5))));
    run.typed("FlattenSrf");
    run.input(dn::Input::pickedEdge(ball, 0, P(0, 60, 5)));
    CHECK(said.find("only one edge") != std::string::npos);
    run.input(dn::Input::escape());
    const size_t before = doc.objects().size();
    run.typed("FlattenSrf");
    run.input(dn::Input::pickedEdge(cyl, ce[0], P(10, 0)));
    run.input(dn::Input::escape());
    CHECK(doc.objects().size() == before);
}

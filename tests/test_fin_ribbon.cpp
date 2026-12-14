// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Fin and Ribbon (docs/commands/fin_ribbon.md, section 5).
#include <array>
#include <cmath>
#include <memory>
#include <string>

#include "core/CommandRunner.h"
#include "core/CurveTools.h"
#include "core/FinRibbon.h"
#include "core/Measure.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::unique_ptr<ON_Brep> flat()
{
    ON_PlaneSurface* p = new ON_PlaneSurface(ON_Plane::World_xy);
    p->SetExtents(0, ON_Interval(-20, 20), true);
    p->SetExtents(1, ON_Interval(-20, 20), true);
    auto b = std::make_unique<ON_Brep>();
    ON_Surface* s = p;
    b->Create(s);
    return b;
}

// The points of the brep's naked edges farthest from (and nearest to) a test: here, the strip's outer edge.
template <class F>
double worstOverEdges(const ON_Brep& b, F f)
{
    double worst = 0;
    for (int e = 0; e < b.m_E.Count(); ++e)
        for (int i = 0; i <= 20; ++i) worst = std::max(worst, f(b.m_E[e].PointAt(b.m_E[e].Domain().ParameterAt(i / 20.0))));
    return worst;
}

}  // namespace

TEST(fin_1_4)
{
    const double tol = 0.001;
    // 1: a curve on a flat surface, fin 5: an upright strip 5 high.
    const auto plane = flat();
    const auto c = dn::curveThroughPoints({P(-10, 0), P(-3, 4), P(3, -4), P(10, 0)}, 3, false);
    dn::StripResult r = dn::finSurface(*c, *plane, 0, 5, false, false, tol);
    CHECK(r.brep && r.brep->IsValid() && r.why.empty());
    if (r.brep) {
        const ON_BoundingBox bb = r.brep->BoundingBox();
        CHECK(std::abs(bb.m_min.z) < 1e-9 && std::abs(bb.m_max.z - 5) < tol);
        // Every edge point is at z = 0 or z = 5 or on an upright end.
        const ON_Surface& s = *r.brep->m_F[0].SurfaceOf();
        double worst = 0;
        for (int i = 0; i <= 20; ++i) {
            const ON_3dPoint top = s.PointAt(s.Domain(0).ParameterAt(i / 20.0), s.Domain(1).Max()),
                             bottom = s.PointAt(s.Domain(0).ParameterAt(i / 20.0), s.Domain(1).Min());
            const ON_3dPoint hi = top.z > bottom.z ? top : bottom, lo = top.z > bottom.z ? bottom : top;
            worst = std::max({worst, std::abs(hi.z - 5), std::abs(lo.z), ON_2dVector(hi.x - lo.x, hi.y - lo.y).Length()});
        }
        CHECK(worst < 10 * tol);  // upright: each ruling straight up
    }
    // 3: Flip goes down; BothSides both ways.
    dn::StripResult f = dn::finSurface(*c, *plane, 0, 5, false, true, tol);
    CHECK(f.brep && std::abs(f.brep->BoundingBox().m_min.z + 5) < tol && std::abs(f.brep->BoundingBox().m_max.z) < 1e-9);
    dn::StripResult b2 = dn::finSurface(*c, *plane, 0, 2, true, false, tol);
    CHECK(b2.brep && std::abs(b2.brep->BoundingBox().m_min.z + 2) < tol && std::abs(b2.brep->BoundingBox().m_max.z - 2) < tol);
    // 2: a helix on a cylinder of radius 10, fin 2: its outer edge 12 from the axis.
    ON_Cylinder cyl(ON_Circle(ON_Plane::World_xy, 10), 20);
    std::unique_ptr<ON_Brep> cb(ON_BrepCylinder(cyl, false, false));
    std::vector<ON_3dPoint> h;
    for (int i = 0; i <= 60; ++i) h.push_back(P(10 * std::cos(i * ON_PI / 20), 10 * std::sin(i * ON_PI / 20), 2 + i * 0.25));
    const auto helix = dn::curveThroughPoints(h, 3, false);
    dn::StripResult hf = dn::finSurface(*helix, *cb, -1, 2, false, false, tol);
    CHECK(hf.brep && hf.brep->IsValid());
    if (hf.brep) {
        const ON_Surface& s = *hf.brep->m_F[0].SurfaceOf();
        double worst = 0;
        for (int i = 0; i <= 40; ++i)
            for (double v : {s.Domain(1).Min(), s.Domain(1).Max()}) {
                const ON_3dPoint p = s.PointAt(s.Domain(0).ParameterAt(i / 40.0), v);
                const double r = std::hypot(p.x, p.y);
                worst = std::max(worst, std::min(std::abs(r - 10), std::abs(r - 12)));
            }
        CHECK(worst < 10 * tol);
    }
    // 4: a box's edge: grown on the face it bounds, square to it.
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto box = doc.add(*std::unique_ptr<ON_Brep>(ON_BrepBox(std::array<ON_3dPoint, 8>{P(0, 0), P(10, 0), P(10, 10), P(0, 10), P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10)}.data())));
    const ON_Brep* bb = ON_Brep::Cast(doc.find(box)->geometry.get());
    int edge = 0;
    for (int e = 0; e < bb->m_E.Count(); ++e)
        if (bb->m_E[e].PointAtStart().z < 1e-9 && bb->m_E[e].PointAtEnd().z < 1e-9) edge = e;
    run.typed("Fin");
    run.input(dn::Input::pickedEdge(box, edge, bb->m_E[edge].PointAt(bb->m_E[edge].Domain().Mid())));
    run.typed("3");
    CHECK(doc.objects().size() == 2 && !run.active());
    const ON_Brep* fin = ON_Brep::Cast(doc.objects().back().geometry.get());
    CHECK(fin && fin->IsValid());
    if (fin) {
        // The face the edge bounds is flat; the fin stands 3 off it, square: its far edge 3 from that face's plane.
        const ON_BrepFace& face = bb->m_F[bb->m_T[bb->m_E[edge].m_ti[0]].FaceIndexOf()];
        ON_Plane fp;
        face.SurfaceOf()->IsPlanar(&fp);
        const double far = worstOverEdges(*fin, [&](const ON_3dPoint& p) { return std::abs(fp.DistanceTo(p)); });
        CHECK(std::abs(far - 3) < 10 * 0.001);
    }
    run.typed("Undo");
    CHECK(doc.objects().size() == 1);
}

TEST(ribbon_5_10)
{
    const double tol = 0.001;
    // 5: a rectangle, ribbon 2 outward: four flat faces in a ring; the outer frame 2 out.
    ON_3dPointArray r;
    for (const auto& p : {P(0, 0), P(10, 0), P(10, 6), P(0, 6), P(0, 0)}) r.Append(p);
    const ON_PolylineCurve rect(r);
    dn::StripResult a = dn::ribbonSurface(rect, -2, dn::OffsetCorner::Sharp, ON_xy_plane, tol);  // right of a ccw loop: out
    CHECK(a.brep && a.brep->IsValid() && a.brep->m_F.Count() == 4);
    if (a.brep) {
        const ON_BoundingBox bb = a.brep->BoundingBox();
        CHECK(bb.m_min.DistanceTo(P(-2, -2)) < 1e-6 && bb.m_max.DistanceTo(P(12, 8)) < 1e-6);
        CHECK(std::abs(dn::brepAreaProperties(*a.brep).size - (14 * 10 - 60)) < 1e-6);
    }
    // 6: an open polyline: a face per piece, joined.
    ON_3dPointArray z;
    for (const auto& p : {P(0, 0), P(10, 0), P(10, 10), P(20, 10)}) z.Append(p);
    dn::StripResult b = dn::ribbonSurface(ON_PolylineCurve(z), 1, dn::OffsetCorner::Sharp, ON_xy_plane, tol);
    CHECK(b.brep && b.brep->IsValid() && b.brep->m_F.Count() == 3);
    // Round corners: a face per corner too.
    dn::StripResult rr = dn::ribbonSurface(rect, -2, dn::OffsetCorner::Round, ON_xy_plane, tol);
    CHECK(rr.brep && rr.brep->IsValid() && rr.brep->m_F.Count() == 8);
    if (rr.brep) CHECK(std::abs(dn::brepAreaProperties(*rr.brep).size - (2 * 2 * (10 + 6) + ON_PI * 4)) < 1e-3);
    // 7: a circle: one flat ring, 2 wide.
    dn::StripResult c = dn::ribbonSurface(ON_ArcCurve(ON_Circle(P(0, 0), 5)), 2, dn::OffsetCorner::Sharp, ON_xy_plane, tol);
    CHECK(c.brep && c.brep->m_F.Count() == 1);
    if (c.brep) CHECK(std::abs(dn::brepAreaProperties(*c.brep).size - ON_PI * (25 - 9)) < 1e-3 || std::abs(dn::brepAreaProperties(*c.brep).size - ON_PI * (49 - 25)) < 1e-3);
    // 8: not in a plane.
    std::vector<ON_3dPoint> h{P(0, 0, 0), P(5, 0, 2), P(5, 5, 4), P(0, 5, 6)};
    dn::StripResult n = dn::ribbonSurface(*dn::curveThroughPoints(h, 3, false), 1, dn::OffsetCorner::Sharp, ON_xy_plane, tol);
    CHECK(!n.brep && n.why.find("plane") != std::string::npos);
    // 9, 10: the command: width typed, side clicked, remembered; Undo; Esc.
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto id = doc.add(rect);
    run.typed("Ribbon");
    run.input(dn::Input::pickedCurve(id, P(5, 0)));
    run.typed("1.5");
    run.input(dn::Input::picked(P(5, -3)));
    CHECK(doc.objects().size() == 2 && !run.active());
    run.typed("Ribbon");
    run.input(dn::Input::pickedCurve(id, P(5, 0)));
    bool remembered = false;
    for (const auto& o : run.prompt().options) remembered = remembered || (o.name == "Distance" && o.value == "1.5");
    CHECK(remembered);
    run.input(dn::Input::escape());
    run.typed("Undo");
    CHECK(doc.objects().size() == 1);
}

TEST(fin_along_structure_line_is_light)
{
    // The markup of 2026-11-13: a fin along a structure line of a wavy 9 x 9 cubic surface came out with 384 spans (its
    // edge kept smooth across the curve's own knots, where the surface's normal bends less smoothly, so it never fitted).
    auto s = new ON_NurbsSurface(3, false, 4, 4, 9, 9);
    ON_MakeClampedUniformKnotVector(4, 9, s->m_knot[0], 1.0 / 6);
    ON_MakeClampedUniformKnotVector(4, 9, s->m_knot[1], 1.0 / 6);
    for (int i = 0; i < 9; ++i)
        for (int j = 0; j < 9; ++j) s->SetCV(i, j, P(20.0 * i, 20.0 * j, 25 * std::sin(i * 1.3) * std::cos(j * 0.9)));
    ON_Brep b;
    ON_Surface* srf = s;
    b.Create(srf);
    std::unique_ptr<ON_Curve> line(b.m_F[0].SurfaceOf()->IsoCurve(1, 1.0 / 3));  // along v, at a knot in u
    for (double d : {3.0, 11.78}) {
        dn::StripResult r = dn::finSurface(*line, b, 0, d, false, false, 0.001);
        CHECK(r.brep && r.brep->IsValid());
        if (r.brep) {
            ON_NurbsSurface n;
            r.brep->m_F[0].SurfaceOf()->GetNurbForm(n);
            CHECK(std::max(n.CVCount(0), n.CVCount(1)) < 120);
            CHECK(r.why.empty() || r.why.find("folds") != std::string::npos);
        }
    }
}

TEST(fin_command_highlights_and_takes_the_side)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto plane = doc.add(*flat());
    const auto c = doc.add(*dn::curveThroughPoints({P(-10, 0), P(0, 5), P(10, 0)}, 3, false));
    run.typed("Fin");
    run.input(dn::Input::pickedCurve(c, P(0, 5)));
    CHECK(doc.selected().size() == 1 && doc.selected()[0] == c);
    run.input(dn::Input::pickedFace(plane, 0, P(5, 5)));
    CHECK(doc.selected().size() == 2);
    run.input(dn::Input::picked(P(0, 5, -4)));  // below the surface: the fin grows down
    CHECK(!run.active() && doc.objects().size() == 3);
    const ON_Brep* fin = ON_Brep::Cast(doc.objects().back().geometry.get());
    CHECK(fin && std::abs(fin->BoundingBox().m_min.z + 4) < 0.01 && std::abs(fin->BoundingBox().m_max.z) < 1e-6);
}

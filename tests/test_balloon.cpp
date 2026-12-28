// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Balloon modelling (batch 18, docs/commands/balloon.md, section 5): BalloonTube, BalloonBreak, BalloonJoin, History on
// the centerline, Inflate, and the import of the user's DONG BALLOON LAB hummingbird.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <string>

#include "core/Balloon.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/History.h"
#include "core/Import.h"
#include "core/Inflate.h"
#include "core/SubD.h"
#include "core/SubDNet.h"
#include "testing.h"
#include "timing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        dn::historySettings() = dn::HistorySettings{};
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    void type(const std::string& t) { run.typed(t); }
    void point(const ON_3dPoint& p) { run.input(dn::Input::picked(p)); }
    void enter() { run.input(dn::Input::enter()); }
    std::vector<dn::ObjectId> tubes() const
    {
        std::vector<dn::ObjectId> out;
        for (const auto& o : doc.objects())
            if (auto i = dn::balloonInfo(*o.geometry); i && !i->sphere) out.push_back(o.id);
        return out;
    }
};

// BalloonTube started with every option given (they are remembered from one run to the next).
void startTube(Session& s, double radius, bool closed = false, const char* curve = "CatmullRom")
{
    s.run.start("BalloonTube");
    char b[64];
    std::snprintf(b, sizeof b, "Radius=%g", radius);
    s.type(b);
    s.type(closed ? "Closed=Yes" : "Closed=No");
    s.type(std::string("Curve=") + curve);
    s.type("Plane=CPlane");
    s.type("Offset=0");
    s.type("SnapToBalloons=Yes");
    s.type("SnapOffset=0");
    s.type("Output=SubD");
}

const ON_SubD* subdOf(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    return o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
}

// Distance from p to the polyline.
double toPolyline(const std::vector<ON_3dPoint>& pts, const ON_3dPoint& p)
{
    double best = 1e300;
    for (size_t i = 0; i + 1 < pts.size(); ++i) {
        ON_Line l(pts[i], pts[i + 1]);
        double t = 0;
        l.ClosestPointTo(p, &t);
        best = std::min(best, p.DistanceTo(l.PointAt(std::clamp(t, 0.0, 1.0))));
    }
    return best;
}

// The tube's smooth surface: how far its points are from the centerline (min, max).
std::pair<double, double> radiusRange(const ON_SubD& s, const std::vector<ON_3dPoint>& path, bool skipCaps, double capReach)
{
    const ON_Mesh m = dn::subdSurfaceMesh(s);
    double lo = 1e300, hi = 0;
    for (int i = 0; i < m.m_V.Count(); ++i) {
        const ON_3dPoint p(m.m_V[i]);
        if (skipCaps && (p.DistanceTo(path.front()) < capReach || p.DistanceTo(path.back()) < capReach)) continue;
        const double d = toPolyline(path, p);
        lo = std::min(lo, d), hi = std::max(hi, d);
    }
    return {lo, hi};
}

// Converted tubes keep the shape drawn (user, 2026-12-27: fine while drawing, out of shape after Convert): a short, fat
// one, its centerline down to nothing beside its radius, is a round-ended capsule like a long one.
struct BalloonShapeError {
    double lo = 1e300, hi = 0;  // the surface's distance from the centerline, over the radius
    double tilt = 0;            // degrees, the most a normal leans from pointing away from the centerline
    int points = 0;
};
BalloonShapeError balloonShapeError(const ON_Curve& c, double r)
{
    BalloonShapeError e;
    dn::BalloonTubeOptions o;
    o.radius = r;
    const auto made = dn::balloonTube(c, o, 0.001);
    const auto* s = ON_SubD::Cast(made.geometry.get());
    CHECK(s != nullptr);
    if (!s) return e;
    e.points = made.controlPoints;
    ON_Mesh m = dn::subdSurfaceMesh(*s);
    if (!m.HasVertexNormals()) m.ComputeVertexNormals();
    const dn::BalloonPath path = dn::balloonPath(c);
    for (int i = 0; i < m.m_V.Count(); ++i) {
        const ON_3dPoint p(m.m_V[i]);
        const ON_3dPoint q = path.pointAt(path.nearest(p));
        e.lo = std::min(e.lo, p.DistanceTo(q) / r), e.hi = std::max(e.hi, p.DistanceTo(q) / r);
        ON_3dVector d = p - q, n(m.m_N[i]);
        d.Unitize(), n.Unitize();
        e.tilt = std::max(e.tilt, std::acos(std::clamp(d * n, -1.0, 1.0)) * 180 / ON_PI);
    }
    return e;
}

TEST(balloon_short_tubes_keep_their_shape)
{
    // Straight ones, by length over radius: the user's six (0.003, 0.11, 0.45, 0.91, 0.99, 2.04) and those between.
    const double r = 20.16;
    for (double k : {0.003, 0.05, 0.11, 0.2, 0.3, 0.45, 0.6, 0.75, 0.89, 0.91, 0.99, 1.1, 1.3, 1.5, 1.7, 1.81, 2.04, 2.4, 2.72, 3.0, 3.61, 5.0, 10.0}) {
        const auto c = dn::balloonCenterline({P(3, 4, 5), P(3, 4, 5) + k * r * ON_3dVector(0.8, -0.6, 0)}, false, dn::BalloonCurve::Centripetal);
        const auto e = balloonShapeError(*c, r);
        std::printf("  length %.3f radius: surface at %.4f .. %.4f radius, normals within %.2f deg, %d points\n", k, e.lo, e.hi, e.tilt, e.points);
        CHECK(e.lo > 0.97 && e.hi < 1.03);
        CHECK(e.tilt < 6);
    }
}

// 1. BalloonTube with 4 points, Radius=1: a SubD tube, round caps, the centerline through the 4 points.
TEST(balloon_1_tube_four_points)
{
    Session s;
    startTube(s, 1);
    const std::vector<ON_3dPoint> pts{P(0, 0), P(5, 2), P(10, 0), P(15, 3)};
    for (const auto& p : pts) s.point(p);
    s.enter();
    CHECK(!s.run.active());
    const auto tubes = s.tubes();
    CHECK(tubes.size() == 1);
    if (tubes.empty()) return;
    const ON_SubD* sd = subdOf(s.doc, tubes[0]);
    CHECK(sd != nullptr);
    const dn::ObjectId c = dn::balloonCenterlineOf(s.doc, tubes[0]);
    CHECK(c != 0);
    const auto* curve = ON_Curve::Cast(s.doc.find(c)->geometry.get());
    CHECK(curve != nullptr);
    if (!sd || !curve) return;
    // Through the 4 points, starting and ending at the first and last.
    for (size_t i = 0; i < pts.size(); ++i) CHECK(curve->PointAt(double(i)).DistanceTo(pts[i]) < 1e-9);
    CHECK(curve->PointAtStart().DistanceTo(pts.front()) < 1e-12);
    CHECK(curve->PointAtEnd().DistanceTo(pts.back()) < 1e-12);
    // Round: along the middle the surface is about 1 from the centerline; the caps reach one radius past the ends.
    const auto info = dn::balloonInfo(*s.doc.find(tubes[0])->geometry);
    CHECK(info && std::abs(info->radius - 1) < 1e-12 && !info->closed);
    const auto [lo, hi] = radiusRange(*sd, info->path, true, 1.5);
    std::printf("  tube radius on the surface %.4f .. %.4f\n", lo, hi);
    CHECK(lo > 0.93 && hi < 1.07);
    const ON_Mesh m = dn::subdSurfaceMesh(*sd);
    ON_3dVector t0 = curve->TangentAt(curve->Domain().Min());
    double reach = 0;
    for (int i = 0; i < m.m_V.Count(); ++i) reach = std::max(reach, -(ON_3dPoint(m.m_V[i]) - pts[0]) * t0);
    std::printf("  start cap reaches %.4f past the end\n", reach);
    CHECK(std::abs(reach - 1) < 0.05);
    // Closed (a cap on each end): every edge has two faces.
    const dn::SubDNet net = dn::subdNet(*sd);
    bool closed = true;
    for (const auto& [e, n] : net.edges()) closed = closed && n == 2;
    CHECK(closed);
    std::printf("  %zu control points, %zu faces\n", net.pts.size(), net.faces.size());
    CHECK(net.pts.size() < 400);
    // The undo step is one.
    s.doc.undo();
    CHECK(s.tubes().empty());
}

// The kinds of centerline all go through their points; a closed one comes back to the first.
TEST(balloon_centerline_kinds)
{
    const std::vector<ON_3dPoint> pts{P(0, 0), P(1, 4), P(1.2, 4.1), P(6, 0), P(8, -3)};
    for (auto k : {dn::BalloonCurve::CatmullRom, dn::BalloonCurve::Centripetal, dn::BalloonCurve::Chordal})
        for (bool closed : {false, true}) {
            auto c = dn::balloonCenterline(pts, closed, k);
            CHECK(c != nullptr);
            if (!c) continue;
            CHECK(bool(c->IsClosed()) == closed);
            const auto back = dn::balloonThroughPoints(*c, 1);
            CHECK(back.size() == pts.size());
            for (size_t i = 0; i < back.size() && i < pts.size(); ++i) CHECK(back[i].DistanceTo(pts[i]) < 1e-12);
            CHECK(dn::balloonCurveOf(*c) == k);
            // C1 where the pieces meet (G1 at least).
            for (int i = 1; i + 1 < int(pts.size()) + (closed ? 1 : 0); ++i) {
                ON_3dVector a = c->TangentAt(i - 1e-9), b = c->TangentAt(i + 1e-9);
                CHECK(a * b > 1 - 1e-6);
            }
        }
}

// 2. Drawing a second tube from a point on the first: it starts on the first's surface (SnapOffset 0: centre on it).
TEST(balloon_2_snap_to_balloon)
{
    Session s;
    startTube(s, 1);
    s.point(P(0, 0));
    s.point(P(10, 0));
    s.enter();
    CHECK(s.tubes().size() == 1);
    // The mouse ray straight down at (5, 0): the top of the first tube, z = 1.
    startTube(s, 0.5);
    s.run.setCursorRay(ON_Line(P(5, 0, 50), P(5, 0, -50)), {});
    s.point(P(5, 0));
    s.run.setCursorRay(std::nullopt, {});
    s.point(P(5, 6));
    s.enter();
    const auto tubes = s.tubes();
    CHECK(tubes.size() == 2);
    if (tubes.size() != 2) return;
    const auto c = dn::balloonCenterlineOf(s.doc, tubes[1]);
    const auto* curve = c ? ON_Curve::Cast(s.doc.find(c)->geometry.get()) : nullptr;
    CHECK(curve != nullptr);
    if (!curve) return;
    std::printf("  second tube starts at %.4f %.4f %.4f\n", curve->PointAtStart().x, curve->PointAtStart().y, curve->PointAtStart().z);
    CHECK(curve->PointAtStart().DistanceTo(P(5, 0, 1)) < 1e-4);
    // A ray left over from an earlier mouse move (it does not pass the clicked point) is not used: the point stays put.
    startTube(s, 0.5);
    s.run.setCursorRay(ON_Line(P(5, 0, 50), P(5, 0, -50)), {});
    s.point(P(5, 6));
    s.point(P(8, 6));
    s.run.setCursorRay(std::nullopt, {});
    s.enter();
    const auto three = s.tubes();
    CHECK(three.size() == 3);
    if (three.size() == 3) {
        const auto* c3 = ON_Curve::Cast(s.doc.find(dn::balloonCenterlineOf(s.doc, three[2]))->geometry.get());
        CHECK(c3 && c3->PointAtStart().DistanceTo(P(5, 6)) < 1e-9);
    }
    // A ray from the side at a slant hits the surface too: one radius from the centerline.
    const auto hit = dn::balloonRayHit(s.doc, ON_Line(P(3, -20, 4), P(3, 20, -4)), 0);
    CHECK(hit && hit->id == tubes[0]);
    if (hit) CHECK(std::abs(std::hypot(hit->point.y, hit->point.z) - 1) < 1e-4);
    // SnapOffset moves it out along the surface's normal.
    const auto off = dn::balloonRayHit(s.doc, ON_Line(P(2, 0, 50), P(2, 0, -50)), 0.25);
    CHECK(off && off->point.DistanceTo(P(2, 0, 1.25)) < 1e-4);
}

// 3. BalloonBreak in the middle: two tubes with round ends, one radius cut off each side of the click.
TEST(balloon_3_break_middle)
{
    Session s;
    startTube(s, 1);
    s.point(P(0, 0));
    s.point(P(20, 0));
    s.enter();
    CHECK(s.tubes().size() == 1);
    s.run.start("BalloonBreak");
    s.point(P(10, 0, 1));  // on the top of the tube
    CHECK(!s.run.active());
    const auto tubes = s.tubes();
    CHECK(tubes.size() == 2);
    if (tubes.size() != 2) return;
    double ends[2][2];
    for (int k = 0; k < 2; ++k) {
        const dn::ObjectId c = dn::balloonCenterlineOf(s.doc, tubes[size_t(k)]);
        const auto* curve = c ? ON_Curve::Cast(s.doc.find(c)->geometry.get()) : nullptr;
        CHECK(curve != nullptr);
        if (!curve) return;
        ends[k][0] = std::min(curve->PointAtStart().x, curve->PointAtEnd().x);
        ends[k][1] = std::max(curve->PointAtStart().x, curve->PointAtEnd().x);
        const auto info = dn::balloonInfo(*s.doc.find(tubes[size_t(k)])->geometry);
        CHECK(info && info->capStart && info->capEnd && std::abs(info->radius - 1) < 1e-12);
        // Round ends: the surface reaches one radius past the centerline's end.
        const ON_Mesh m = dn::subdSurfaceMesh(*subdOf(s.doc, tubes[size_t(k)]));
        ON_BoundingBox b = m.BoundingBox();
        CHECK(std::abs(b.m_min.x - (ends[k][0] - 1)) < 0.05 && std::abs(b.m_max.x - (ends[k][1] + 1)) < 0.05);
    }
    const double gapLo = std::min(ends[0][1], ends[1][1]), gapHi = std::max(ends[0][0], ends[1][0]);
    std::printf("  centerlines end at %.4f and start again at %.4f\n", gapLo, gapHi);
    CHECK(std::abs(gapLo - 9) < 1e-6 && std::abs(gapHi - 11) < 1e-6);
    // Only the tubes and their centerlines are left (the old ones taken out).
    CHECK(s.doc.objects().size() == 4);
    // A loop broken: one open tube.
    Session l;
    startTube(l, 0.5, true);
    for (double a = 0; a < 360; a += 60) l.point(P(5 * std::cos(a * M_PI / 180), 5 * std::sin(a * M_PI / 180)));
    l.enter();
    CHECK(l.tubes().size() == 1);
    l.run.start("BalloonBreak");
    l.point(P(5, 0, 0.5));
    const auto lt = l.tubes();
    CHECK(lt.size() == 1);
    if (lt.size() == 1) {
        const auto info = dn::balloonInfo(*l.doc.find(lt[0])->geometry);
        CHECK(info && !info->closed && info->capStart && info->capEnd);
    }
}

// 4. BalloonJoin of two tubes with Tangent: one tube, its centerline G1 where they joined.
TEST(balloon_4_join_tangent)
{
    Session s;
    startTube(s, 1);
    for (auto p : {P(0, 0), P(4, 2), P(8, 0)}) s.point(p);
    s.enter();
    startTube(s, 1.01);  // within 2 %
    for (auto p : {P(12, 3), P(16, 5), P(20, 3)}) s.point(p);
    s.enter();
    const auto two = s.tubes();
    CHECK(two.size() == 2);
    s.doc.setSelection(two);
    s.run.start("BalloonJoin", "Bridge=Tangent");
    CHECK(!s.run.active());
    const auto one = s.tubes();
    CHECK(one.size() == 1);
    if (one.size() != 1) return;
    const dn::ObjectId c = dn::balloonCenterlineOf(s.doc, one[0]);
    const auto* curve = c ? ON_NurbsCurve::Cast(s.doc.find(c)->geometry.get()) : nullptr;
    CHECK(curve != nullptr);
    if (!curve) return;
    CHECK(curve->PointAtStart().DistanceTo(P(0, 0)) < 1e-9 && curve->PointAtEnd().DistanceTo(P(20, 3)) < 1e-9);
    // G1 everywhere along it: at every knot where pieces meet, and sampled finely.
    const auto pts = dn::balloonThroughPoints(*curve, 1);
    double worst = 0;
    for (int k = 1; k + 1 < int(pts.size()); ++k) {
        const ON_3dVector a = curve->TangentAt(k - 1e-9), b = curve->TangentAt(k + 1e-9);
        worst = std::max(worst, std::acos(std::clamp(a * b, -1.0, 1.0)));
    }
    std::printf("  joined: %zu points, worst kink %.2e rad\n", pts.size(), worst);
    CHECK(worst < 1e-6);
    // The bridge leaves the first tube's end going on the way it went (its last piece's direction).
    const auto info = dn::balloonInfo(*s.doc.find(one[0])->geometry);
    CHECK(info && std::abs(info->radius - 1.005) < 1e-9 && !info->closed);
    // Radii more than 2 % apart are refused.
    Session r;
    startTube(r, 1);
    r.point(P(0, 0));
    r.point(P(5, 0));
    r.enter();
    startTube(r, 1.1);
    r.point(P(7, 0));
    r.point(P(12, 0));
    r.enter();
    r.doc.setSelection(r.tubes());
    r.run.start("BalloonJoin");
    CHECK(r.tubes().size() == 2);
    CHECK(r.said.find("2 %") != std::string::npos);
    r.run.input(dn::Input::escape());
    // One tube alone closes into a loop.
    Session o;
    startTube(o, 0.5);
    for (auto p : {P(0, 0), P(5, 0), P(5, 5), P(0, 5)}) o.point(p);
    o.enter();
    o.doc.setSelection(o.tubes());
    o.run.start("BalloonJoin", "Bridge=Straight");
    CHECK(o.tubes().size() == 1);
    if (o.tubes().size() == 1) {
        const auto li = dn::balloonInfo(*o.doc.find(o.tubes()[0])->geometry);
        CHECK(li && li->closed);
        const dn::SubDNet net = dn::subdNet(*subdOf(o.doc, o.tubes()[0]));
        bool closed = true;
        for (const auto& [e, n] : net.edges()) closed = closed && n == 2;
        CHECK(closed);
    }
}

// 5. The centerline changed (History): the tube follows.
TEST(balloon_5_history_follows)
{
    Session s;
    startTube(s, 1);
    for (auto p : {P(0, 0), P(5, 0), P(10, 0)}) s.point(p);
    s.enter();
    const auto tubes = s.tubes();
    CHECK(tubes.size() == 1);
    if (tubes.empty()) return;
    const dn::ObjectId tube = tubes[0], c = dn::balloonCenterlineOf(s.doc, tube);
    CHECK(c != 0 && dn::hasHistory(*s.doc.find(tube)));
    auto surfaceBox = [&] { return dn::subdSurfaceMesh(*subdOf(s.doc, tube)).BoundingBox(); };
    const ON_BoundingBox before = surfaceBox();
    // The middle point lifted 4 up: the curve made again through the moved points, as a drag would leave it.
    s.doc.beginUndo("Drag");
    auto moved = dn::balloonCenterline({P(0, 0), P(5, 0, 4), P(10, 0)}, false, dn::BalloonCurve::CatmullRom);
    s.doc.replace(c, *moved);
    s.doc.endUndo();
    const ON_BoundingBox after = surfaceBox();
    std::printf("  tube top before %.3f, after %.3f\n", before.m_max.z, after.m_max.z);
    CHECK(std::abs(before.m_max.z - 1) < 0.1);
    CHECK(after.m_max.z > 4.5);
    const auto info = dn::balloonInfo(*s.doc.find(tube)->geometry);
    CHECK(info && info->through.size() == 3 && info->through[1].DistanceTo(P(5, 0, 4)) < 1e-9);
    // Moving the centerline moves the tube.
    s.doc.beginUndo("Move");
    std::unique_ptr<ON_Geometry> g(ON_Geometry::Cast(s.doc.find(c)->geometry->Duplicate()));
    const ON_Xform xf = ON_Xform::TranslationTransformation(0, 10, 0);
    g->Transform(xf);
    s.doc.replace(c, *g, &xf);
    s.doc.endUndo();
    CHECK(surfaceBox().m_min.y > 8.5);
    // Rebuild: 6 points along it (the tube follows).
    s.doc.setSelection({tube});
    s.run.start("BalloonTube");
    s.type("Rebuild=6");
    CHECK(!s.run.active());
    const auto* rc = ON_Curve::Cast(s.doc.find(c)->geometry.get());
    CHECK(rc && dn::balloonThroughPoints(*rc, 1).size() == 6);
    const auto ri = dn::balloonInfo(*s.doc.find(tube)->geometry);
    CHECK(ri && ri->through.size() == 6);
    // Output=NURBS: a polysurface tube, still a balloon.
    startTube(s, 1);
    s.type("Output=NURBS");
    s.point(P(0, -10));
    s.point(P(6, -10));
    s.enter();
    bool brep = false;
    for (auto id : s.tubes())
        if (ON_Brep::Cast(s.doc.find(id)->geometry.get())) brep = true;
    CHECK(brep);
}

// Tween (card: existing commands): TweenCurves between two centerlines, then BalloonTube FromCurves makes tubes on them.
TEST(balloon_tween_from_curves)
{
    Session s;
    startTube(s, 0.5);
    for (auto p : {P(0, 0), P(5, 2), P(10, 0)}) s.point(p);
    s.enter();
    startTube(s, 0.5);
    for (auto p : {P(0, 6), P(5, 9), P(10, 6)}) s.point(p);
    s.enter();
    const auto tubes = s.tubes();
    CHECK(tubes.size() == 2);
    if (tubes.size() != 2) return;
    const dn::ObjectId a = dn::balloonCenterlineOf(s.doc, tubes[0]), b = dn::balloonCenterlineOf(s.doc, tubes[1]);
    const auto* ca = ON_Curve::Cast(s.doc.find(a)->geometry.get());
    const auto* cb = ON_Curve::Cast(s.doc.find(b)->geometry.get());
    s.run.start("TweenCurves");
    s.run.input(dn::Input::pickedCurve(a, ca->PointAtStart()));
    s.run.input(dn::Input::pickedCurve(b, cb->PointAtStart()));
    s.enter();
    s.enter();
    CHECK(!s.run.active());
    std::vector<dn::ObjectId> plain;
    for (const auto& o : s.doc.objects())
        if (ON_Curve::Cast(o.geometry.get()) && !dn::balloonTubeOf(s.doc, o.id)) plain.push_back(o.id);
    std::printf("  %zu tween curves\n", plain.size());
    CHECK(!plain.empty());
    s.doc.setSelection(plain);
    startTube(s, 0.5);
    s.type("FromCurves");
    CHECK(!s.run.active());
    CHECK(s.tubes().size() == 2 + plain.size());
}

// 6. Inflate a circle: a flat ball, its rim a crease, symmetric.
TEST(balloon_6_inflate_circle)
{
    ON_NurbsCurve circle;
    ON_Circle(ON_xy_plane, 10).GetNurbForm(circle);
    std::vector<std::vector<ON_3dPoint>> loops;
    ON_Plane plane;
    std::string why;
    CHECK(dn::inflateOutline(circle, -1, loops, plane, 0.001, &why));
    dn::InflateSim sim;
    CHECK(sim.setup(loops, plane, dn::InflateOptions{}, &why));
    sim.run();
    std::printf("  circle: %zu points, %zu triangles, %d steps, settled %d, height %.3f\n", sim.points().size(), sim.triangles().size(),
                sim.steps(), int(sim.settled()), sim.height());
    CHECK(sim.settled());
    CHECK(!sim.folded());
    // A flat ball: some 2-6 high on a radius of 10 (the cloth stretched by about Stretch).
    CHECK(sim.height() > 2 && sim.height() < 6);
    // Symmetric: the top's height round the circle at half the radius the same in every direction (within the mesh's
    // unevenness), and the bottom the top mirrored.
    // (in the plane's frame: its origin need not be the centre, so measured from the seam's middle)
    ON_3dPoint mid = ON_3dPoint::Origin;
    int seamCount = 0;
    for (size_t i = 0; i < sim.points().size(); ++i)
        if (sim.seam()[i]) mid += sim.points()[i], ++seamCount;
    mid = mid / std::max(1, seamCount);
    // The mean height in eight sectors round the ring between 4 and 6 from the centre: the same in every direction.
    double sum[8] = {}, n[8] = {};
    for (const ON_3dPoint& p : sim.points()) {
        const double rr = std::hypot(p.x - mid.x, p.y - mid.y);
        if (rr < 4 || rr > 6) continue;
        const int k = int(std::floor((std::atan2(p.y - mid.y, p.x - mid.x) + M_PI) / (2 * M_PI) * 8)) % 8;
        sum[k] += p.z, n[k] += 1;
    }
    double lo = 1e300, hi = 0;
    for (int k = 0; k < 8; ++k)
        if (n[k] > 0) lo = std::min(lo, sum[k] / n[k]), hi = std::max(hi, sum[k] / n[k]);
    std::printf("  mean height round the ring at 4..6: %.3f .. %.3f\n", lo, hi);
    CHECK(hi - lo < 0.04 * sim.height());
    // Settled means settled: 3000 more steps change the height by under 0.5 %.
    const double h0 = sim.height();
    sim.step(3000);
    CHECK(std::abs(sim.height() - h0) < 0.005 * h0);
    dn::Document doc;
    doc.beginUndo("Inflate");
    doc.add(circle);
    doc.setSelection({doc.objects().back().id});
    doc.endUndo();
    dn::CommandRunner run(doc);
    run.start("Inflate");
    CHECK(run.active());
    run.input(dn::Input::enter());
    CHECK(!run.active());
    const ON_SubD* s = nullptr;
    for (const auto& o : doc.objects())
        if (ON_SubD::Cast(o.geometry.get())) s = ON_SubD::Cast(o.geometry.get());
    CHECK(s != nullptr);
    if (!s) return;
    const ON_BoundingBox b = dn::subdSurfaceMesh(*s).BoundingBox();
    std::printf("  SubD box %.3f %.3f %.3f .. %.3f %.3f %.3f\n", b.m_min.x, b.m_min.y, b.m_min.z, b.m_max.x, b.m_max.y, b.m_max.z);
    CHECK(std::abs(b.m_max.z + b.m_min.z) < 1e-6);                       // top and bottom mirrored
    CHECK(std::abs(b.m_max.x - 10) < 0.3 && std::abs(b.m_min.x + 10) < 0.3);  // the seam stays on the circle
    CHECK(std::abs(b.m_max.y - 10) < 0.3 && std::abs(b.m_min.y + 10) < 0.3);
    // The rim is a crease all round: every seam edge (the circle's points) tagged so.
    const dn::SubDNet net = dn::subdNet(*s);
    int rim = 0;
    for (const auto& [e, n] : net.edges())
        if (std::hypot(net.pts[size_t(e.first)].x, net.pts[size_t(e.first)].y) > 9.8 &&
            std::hypot(net.pts[size_t(e.second)].x, net.pts[size_t(e.second)].y) > 9.8 &&
            std::abs(net.pts[size_t(e.first)].z) < 1e-6 && std::abs(net.pts[size_t(e.second)].z) < 1e-6)
        {
            ++rim;
            CHECK(net.isCrease(e.first, e.second));
        }
    std::printf("  %d seam edges creased of %zu creases; %zu control points\n", rim, net.creases.size(), net.pts.size());
    CHECK(rim >= 24 && size_t(rim) == net.creases.size());
    bool closed = true;
    for (const auto& [e, n] : net.edges()) closed = closed && n == 2;
    CHECK(closed);
    // Thickness: a skin, two shells.
    auto skin = dn::inflateSkin(*s, 0.5, &why);
    CHECK(skin && dn::subdNet(*skin).pts.size() == 2 * net.pts.size());
}

// The outline of an "S": two half rings, a stroke 1.6 wide.
std::vector<ON_3dPoint> letterS()
{
    std::vector<ON_3dPoint> mid;
    // Upper bowl: centre (0, 3), from -30 degrees anticlockwise round to 270; lower: centre (0, -3), from 90 clockwise.
    for (int i = 0; i <= 40; ++i) {
        const double a = (-30 + 300.0 * i / 40) * M_PI / 180;
        mid.push_back(P(3 * std::cos(a), 3 + 3 * std::sin(a)));
    }
    for (int i = 1; i <= 40; ++i) {
        const double a = (90 - 300.0 * i / 40) * M_PI / 180;
        mid.push_back(P(3 * std::cos(a), -3 + 3 * std::sin(a)));
    }
    std::vector<ON_3dPoint> left, right;
    for (size_t i = 0; i < mid.size(); ++i) {
        ON_3dVector t = mid[std::min(i + 1, mid.size() - 1)] - mid[i > 0 ? i - 1 : 0];
        t.Unitize();
        const ON_3dVector n(-t.y, t.x, 0);
        left.push_back(mid[i] + 0.8 * n);
        right.push_back(mid[i] - 0.8 * n);
    }
    std::vector<ON_3dPoint> out = left;
    out.insert(out.end(), right.rbegin(), right.rend());
    out.push_back(out.front());
    return out;
}

// Whether two triangles (not sharing a point) cross.
bool trianglesCross(const ON_3dPoint a[3], const ON_3dPoint b[3])
{
    auto edgeThrough = [](const ON_3dPoint& p, const ON_3dPoint& q, const ON_3dPoint t[3]) {
        const ON_3dVector e1 = t[1] - t[0], e2 = t[2] - t[0], d = q - p;
        const ON_3dVector h = ON_CrossProduct(d, e2);
        const double det = e1 * h;
        if (std::abs(det) < 1e-14) return false;
        const ON_3dVector s = p - t[0];
        const double u = (s * h) / det;
        if (u < 0 || u > 1) return false;
        const ON_3dVector qv = ON_CrossProduct(s, e1);
        const double v = (d * qv) / det;
        if (v < 0 || u + v > 1) return false;
        const double t2 = (e2 * qv) / det;
        return t2 > 1e-9 && t2 < 1 - 1e-9;
    };
    for (int k = 0; k < 3; ++k)
        if (edgeThrough(a[k], a[(k + 1) % 3], b) || edgeThrough(b[k], b[(k + 1) % 3], a)) return true;
    return false;
}

// 7. Inflate the outline of a letter S: a puffed S that does not cross itself.
TEST(balloon_7_inflate_letter_s)
{
    ON_3dPointArray a;
    for (const auto& p : letterS()) a.Append(p);
    ON_PolylineCurve outline(a);
    std::vector<std::vector<ON_3dPoint>> loops;
    ON_Plane plane;
    std::string why;
    CHECK(dn::inflateOutline(outline, -1, loops, plane, 0.001, &why));
    const dn::InflateMade m = dn::inflate(loops, plane, dn::InflateOptions{});
    CHECK(m.subd != nullptr);
    std::printf("  S: %d steps, settled %d, height %.3f, %d control points, %d creases\n", m.steps, int(m.settled), m.height,
                m.controlPoints, m.creases);
    CHECK(m.settled && m.height > 0.15 * 1.6);  // a puff on a stroke 1.6 wide
    dn::InflateSim sim;
    CHECK(sim.setup(loops, plane, dn::InflateOptions{}, &why));
    sim.run();
    CHECK(!sim.folded());
    if (!m.subd) return;
    // The smooth surface's triangles: none crosses another (a grid of cells to find neighbours).
    const ON_Mesh mesh = dn::subdSurfaceMesh(*m.subd, 2);
    std::vector<std::array<int, 3>> tris;
    for (int f = 0; f < mesh.m_F.Count(); ++f) {
        const ON_MeshFace& F = mesh.m_F[f];
        tris.push_back({F.vi[0], F.vi[1], F.vi[2]});
        if (F.IsQuad()) tris.push_back({F.vi[0], F.vi[2], F.vi[3]});
    }
    const ON_BoundingBox box = mesh.BoundingBox();
    const double cell = 0.5;
    std::map<std::array<int, 3>, std::vector<int>> grid;
    auto cellOf = [&](const ON_3dPoint& p) {
        return std::array<int, 3>{int(std::floor((p.x - box.m_min.x) / cell)), int(std::floor((p.y - box.m_min.y) / cell)),
                                  int(std::floor((p.z - box.m_min.z) / cell))};
    };
    for (size_t t = 0; t < tris.size(); ++t) {
        ON_BoundingBox tb;
        for (int v : tris[t]) tb.Set(ON_3dPoint(mesh.m_V[v]), tb.IsValid());
        const auto lo = cellOf(tb.m_min), hi = cellOf(tb.m_max);
        for (int x = lo[0]; x <= hi[0]; ++x)
            for (int y = lo[1]; y <= hi[1]; ++y)
                for (int z = lo[2]; z <= hi[2]; ++z) grid[{x, y, z}].push_back(int(t));
    }
    int crossings = 0;
    std::set<std::pair<int, int>> tried;
    for (const auto& [c, ts] : grid)
        for (size_t i = 0; i < ts.size(); ++i)
            for (size_t j = i + 1; j < ts.size(); ++j) {
                const int A = std::min(ts[i], ts[j]), B = std::max(ts[i], ts[j]);
                if (!tried.insert({A, B}).second) continue;
                bool shares = false;
                for (int u : tris[size_t(A)])
                    for (int v : tris[size_t(B)])
                        if (u == v || ON_3dPoint(mesh.m_V[u]).DistanceTo(ON_3dPoint(mesh.m_V[v])) < 1e-9) shares = true;
                if (shares) continue;
                ON_3dPoint pa[3], pb[3];
                for (int k = 0; k < 3; ++k) pa[k] = ON_3dPoint(mesh.m_V[tris[size_t(A)][size_t(k)]]), pb[k] = ON_3dPoint(mesh.m_V[tris[size_t(B)][size_t(k)]]);
                if (trianglesCross(pa, pb)) ++crossings;
            }
    std::printf("  %zu triangles of the smooth surface, %d crossings\n", tris.size(), crossings);
    CHECK(crossings == 0);
}

// 8. The user's DONG BALLOON LAB hummingbird: 39 tubes, 21 spheres, colours kept.
TEST(balloon_8_import_hummingbird)
{
    const std::string path = std::string(DNURBS_SOURCE_DIR) + "/tests/data/dong_hummingbird.json";
    dn::Document doc;
    std::vector<dn::ObjectId> ids;
    std::string report;
    doc.beginUndo("Import");
    const bool ok = dn::importFile(doc, path, ON_Xform::IdentityTransformation, ids, report);
    doc.endUndo();
    std::printf("  %s\n", report.c_str());
    CHECK(ok);
    int tubes = 0, spheres = 0, curves = 0;
    std::map<std::string, ON_Color> colourById;
    for (const auto& o : doc.objects()) {
        if (ON_Curve::Cast(o.geometry.get())) ++curves;
        const auto info = dn::balloonInfo(*o.geometry);
        if (!info) continue;
        (info->sphere ? spheres : tubes)++;
        colourById[o.name] = o.color;
    }
    CHECK(tubes == 39);
    CHECK(spheres == 21);
    CHECK(curves == 39);
    // Colours as in the file, e.g. the first tube's #e21dce and the first sphere's #043e39; y up turned to z up.
    CHECK(colourById["t_mo9nqios_banav"] == ON_Color(0xe2, 0x1d, 0xce));
    CHECK(colourById["s_mo9o94ta_rh75o"] == ON_Color(0x04, 0x3e, 0x39));
    for (const auto& o : doc.objects())
        if (o.name == "s_mo9o94ta_rh75o")
            if (const auto info = dn::balloonInfo(*o.geometry); info && info->sphere) {
                CHECK(info->center.DistanceTo(P(0.94, 0.032, 2.299)) < 1e-9);
                CHECK(std::abs(info->radius - 0.18) < 1e-12);
            }
    // Each tube is its centerline's History child; all SubD.
    int withHistory = 0;
    size_t cvs = 0;
    for (const auto& o : doc.objects())
        if (const auto* s = ON_SubD::Cast(o.geometry.get())) {
            if (dn::hasHistory(o)) ++withHistory;
            cvs += dn::subdNet(*s).pts.size();
        }
    std::printf("  %d tubes with History, %zu control points in all\n", withHistory, cvs);
    CHECK(withHistory == 39);
    // SnapToBalloons runs on every mouse move: a ray through the bird (and one missing it) stays quick.
    {
        const auto t0 = std::chrono::steady_clock::now();
        int hits = 0;
        for (int k = 0; k < 50; ++k) {
            if (dn::balloonRayHit(doc, ON_Line(P(0.2 + 0.01 * k, -20, 2.5), P(0.2 + 0.01 * k, 20, 2.5)))) ++hits;
            dn::balloonRayHit(doc, ON_Line(P(30, -20, 2.5), P(30, 20, 2.5)));
        }
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 100;
        std::printf("  ray to the bird: %d of 50 hit, %.2f ms a ray\n", hits, ms);
        CHECK(hits > 0);
        CHECK(ms < testing::loadScaled(20));
    }
    // Not a scene: refused with a reason.
    std::vector<dn::DongBalloon> out;
    std::string why;
    CHECK(!dn::readDongBalloons("{\"layers\": []}", out, why) && !why.empty());
    // One undo step takes it all away.
    doc.undo();
    CHECK(doc.objects().empty());
}

}  // namespace

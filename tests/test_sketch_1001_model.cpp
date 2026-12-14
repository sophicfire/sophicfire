// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Sketch architectural tools, the geometry (docs/commands/sketch_1001_*.md; src/core/Sketch1001.h). The commands'
// acceptance rows are in test_sketch_1001.cpp.
#include <cmath>
#include <memory>

#include "core/Document.h"
#include "core/Sketch1001.h"
#include "core/SketchModel.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double tol = 0.001;
bool near(double a, double b, double e = 1e-6) { return std::abs(a - b) <= e * (1 + std::abs(b)); }
bool closedSolid(const dn::SketchModel& m)
{
    for (int e = 0; e < int(m.edges().size()); ++e)
        if (m.edges()[size_t(e)].alive && m.facesOfEdge(e).size() != 2) return false;
    return m.faceCount() > 0;
}
double volume(const dn::SketchModel& m)
{
    auto b = m.toBrep();
    return b ? std::abs(dn::meshVolume(*b)) : -1;
}
}  // namespace

TEST(s1001_spread_positions)
{
    using namespace dn::s1001;
    auto c = spreadPositions(10, Spread::Count, 4, Arrange::Ends, 0, From::Start, 0);
    CHECK(c.size() == 5 && near(c[1], 2.5) && near(c[4], 10));
    auto mids = spreadPositions(10, Spread::Count, 4, Arrange::Middles, 0, From::Start, 0);
    CHECK(mids.size() == 4 && near(mids[0], 1.25));
    auto d = spreadPositions(10, Spread::Distance, 0, Arrange::Ends, 3, From::Middle, 0);
    CHECK(d.size() == 3 && near(d[0], 2) && near(d[1], 5) && near(d[2], 8));
    auto ds = spreadPositions(10, Spread::Distance, 0, Arrange::Ends, 3, From::MiddleSpaced, 0);
    CHECK(ds.size() == 4 && near(ds[1], 3.5) && near(ds[2], 6.5));
    auto st = spreadPositions(10, Spread::Distance, 0, Arrange::Ends, 3, From::Start, 0);
    CHECK(st.size() == 4 && near(st[3], 9));
    auto mx = spreadPositions(10, Spread::MaxLength, 0, Arrange::Ends, 0, From::Start, 3);
    CHECK(mx.size() == 5 && near(mx[1], 2.5));
}

TEST(s1001_fillet_chamfer_extend)
{
    using namespace dn::s1001;
    dn::SketchModel m(tol);
    m.addPolyline({P(0, 0), P(10, 0), P(10, 6), P(0, 6)}, true);
    std::string why;
    CHECK(filletCorner(m, m.findVertex(P(10, 6)), 2, 6, &why));
    CHECK(m.faceCount() == 1 && m.findVertex(P(10, 6)) < 0);
    CHECK(m.findVertex(P(8, 6)) >= 0 && m.findVertex(P(10, 4)) >= 0);
    int onArc = 0;
    for (const auto& v : m.vertices())
        if (v.alive && near(v.p.DistanceTo(P(8, 4)), 2, 1e-9)) ++onArc;
    CHECK(onArc == 7);
    CHECK(chamferCorner(m, m.findVertex(P(0, 0)), 2, 3, &why));
    CHECK(m.faceCount() == 1 && m.findVertex(P(2, 0)) >= 0 && m.findVertex(P(0, 3)) >= 0 && m.findVertex(P(0, 0)) < 0);
    // A solid's corner is refused.
    dn::SketchModel b(tol);
    b.addPolyline({P(0, 0), P(4, 0), P(4, 4), P(0, 4)}, true);
    b.pushPull(0, 4);
    CHECK(!filletCorner(b, b.findVertex(P(4, 4, 4)), 1, 4, &why));
    // Extend: a short line between two walls reaches the far one.
    dn::SketchModel e(tol);
    e.addEdge(P(0, 0), P(0, 10));
    e.addEdge(P(10, 0), P(10, 10));
    e.addEdge(P(0, 5), P(3, 5));
    const int s = e.findEdge(e.findVertex(P(0, 5)), e.findVertex(P(3, 5)));
    CHECK(near(extendEdge(e, s, e.findVertex(P(3, 5))), 7));
    CHECK(e.findEdge(e.findVertex(P(3, 5)), e.findVertex(P(10, 5))) >= 0);
    CHECK(e.edgesAt(e.findVertex(P(10, 5))).size() == 3);
}

TEST(s1001_extrusions_and_revolve)
{
    using namespace dn::s1001;
    std::string why;
    dn::SketchModel m(tol);
    m.addPolyline({P(0, 0), P(1, 0), P(1, 1), P(0, 1)}, true);
    CHECK(extrudeAlong(m, 0, {P(0, 0), P(5, 0, 5)}, &why) == 6);
    CHECK(m.faceCount() == 6 && closedSolid(m) && near(volume(m), 5, 1e-6));
    dn::SketchModel t(tol);
    t.addPolyline({P(0, 0), P(10, 0), P(10, 10), P(0, 10)}, true);
    CHECK(extrudeTaper(t, 0, 5, 2, &why) == 6);
    CHECK(t.faceCount() == 6 && closedSolid(t) && t.findVertex(P(2, 2, 5)) >= 0 && t.findVertex(P(8, 8, 5)) >= 0);
    // Taper on a box's top: grows on the solid.
    dn::SketchModel b(tol);
    b.addPolyline({P(0, 0), P(10, 0), P(10, 10), P(0, 10)}, true);
    b.pushPull(0, 2);
    CHECK(extrudeTaper(b, b.faceAt(P(5, 5, 2)), 3, 1, &why) == 5);
    CHECK(b.faceCount() == 10 && closedSolid(b));
    // Revolve a rectangle about an edge: a closed cylinder, the meridians soft.
    dn::SketchModel r(tol);
    CHECK(revolve(r, {P(0, 0), P(2, 0), P(2, 0, 3), P(0, 0, 3)}, true, ON_Line(P(0, 0), P(0, 0, 1)), 360, 12, 1, &why) > 0);
    CHECK(closedSolid(r));
    int soft = 0;
    for (const auto& e : r.edges()) soft += e.alive && e.soft;
    CHECK(soft == 12);
    const double cyl = 0.5 * 12 * 4 * std::sin(2 * ON_PI / 12) * 3;
    CHECK(near(volume(r), cyl, 1e-6));
    auto br = r.toBrep();
    CHECK(br && br->IsValid() && br->IsSolid());
    // Half way: capped.
    dn::SketchModel h(tol);
    CHECK(revolve(h, {P(1, 0), P(2, 0), P(2, 0, 3), P(1, 0, 3)}, true, ON_Line(P(0, 0), P(0, 0, 1)), 180, 6, 1, &why) > 0);
    CHECK(closedSolid(h));
}

TEST(s1001_walls_openings_grooves)
{
    using namespace dn::s1001;
    std::string why;
    dn::SketchModel w(tol);
    CHECK(wallFromChain(w, {P(0, 0), P(10, 0), P(10, 6)}, false, Align::Center, 0.2, 3, &why));
    CHECK(closedSolid(w) && near(volume(w), (10 + 6) * 0.2 * 3, 1e-6));
    dn::SketchModel ring(tol);
    CHECK(wallFromChain(ring, {P(0, 0), P(10, 0), P(10, 6), P(0, 6)}, true, Align::Left, 0.2, 3, &why));
    CHECK(ring.faceCount() == 10 && closedSolid(ring));
    // Left of a counterclockwise loop is inside: the outer face is the line's.
    CHECK(ring.findVertex(P(0, 0)) >= 0 && ring.findVertex(P(0.2, 0.2)) >= 0);
    // An opening through a wall.
    dn::SketchModel s(tol);
    CHECK(wallFromChain(s, {P(0, 0), P(10, 0)}, false, Align::Left, 0.2, 3, &why));
    int front = -1;
    for (int f = 0; f < int(s.faces().size()); ++f)
        if (s.faces()[size_t(f)].alive && s.faces()[size_t(f)].normal.y < -0.9) front = f;
    CHECK(front >= 0);
    CHECK(cutOpening(s, front, P(5, 0, 0.5), 1, 2, 0.2, &why));
    CHECK(closedSolid(s) && near(volume(s), 10 * 0.2 * 3 - 1 * 2 * 0.2, 1e-6));
    // Grooves on a box's front: 3 cuts, trapezoid narrowed.
    dn::SketchModel g(tol);
    g.addPolyline({P(0, 0), P(10, 0), P(10, 2), P(0, 2)}, true);
    g.pushPull(0, 10);
    const int gf = g.faceAt(P(5, 0, 5));
    CHECK(cutGrooves(g, gf, P(5, 0, 2), 0.4, 0.2, 0.1, 2, 3, &why) == 3);
    CHECK(closedSolid(g));
    CHECK(g.findVertex(P(0, 0.1, 2.1)) >= 0 && g.findVertex(P(0, 0.1, 2.3)) >= 0);
}

TEST(s1001_stairs)
{
    using namespace dn::s1001;
    StairParams p;
    p.riser = 0.17, p.tread = 0.28, p.risers = 10, p.width = 1.2, p.railOffset = 0.05, p.railHeight = 0.9;
    dn::SketchModel s(tol);
    buildFlight(s, P(0, 0), ON_3dVector::XAxis, p);
    const auto bb = s.boundingBox();
    CHECK(near(bb.m_max.z, 1.7 + 0.9) && near(bb.m_max.x, 2.8) && near(bb.m_min.y, -1.2));
    // Solid: area of the side profile x width (10 steps: sum of k*R*T).
    s.looseEdgeCount();
    CHECK(near(volume(s), 0.17 * 0.28 * 55 * 1.2, 1e-6));
    CHECK(s.looseEdgeCount() >= 4);
    StairParams sl = p;
    sl.style = StairParams::Style::Slab;
    sl.rails = false;
    dn::SketchModel b(tol);
    buildFlight(b, P(0, 0), ON_3dVector::XAxis, sl);
    CHECK(closedSolid(b));
    StairParams st = p;
    st.style = StairParams::Style::Stringers;
    st.rails = false;
    dn::SketchModel c(tol);
    buildFlight(c, P(0, 0), ON_3dVector::XAxis, st);
    CHECK(c.faceCount() == 12 * 6 || c.faceCount() > 60);
    StairUParams u;
    u.riser = 0.17, u.tread = 0.28, u.risers = 8, u.risers2 = 8, u.width = 1.2, u.gap = 0.1;
    dn::SketchModel uu(tol);
    buildStairU(uu, P(0, 0), ON_3dVector::XAxis, u);
    CHECK(near(uu.boundingBox().m_max.z, 16 * 0.17 + u.railHeight));
    SpiralParams sp;
    sp.riser = 0.18, sp.risers = 12, sp.angleDeg = 30, sp.width = 0.9, sp.pole = 0.15, sp.thickness = 0.05, sp.railHeight = 0.9;
    dn::SketchModel spi(tol);
    buildSpiral(spi, P(0, 0), ON_3dVector::XAxis, sp);
    CHECK(near(spi.boundingBox().m_max.z, 12 * 0.18 + 0.9));
    EscalatorParams ep;
    ep.unit = 0.001, ep.width = 1, ep.side = 0.1, ep.height = 4.5;
    dn::SketchModel es(tol);
    buildEscalator(es, P(0, 0), ON_3dVector::XAxis, ep);
    CHECK(closedSolid(es) && near(es.boundingBox().m_max.z, 4.5 + 0.9));
}

TEST(s1001_frames_roofs)
{
    using namespace dn::s1001;
    std::string why;
    // A standing 2 x 1 face (facing -Y).
    dn::SketchModel m(tol);
    m.addFaceRaw({P(0, 0, 0), P(2, 0, 0), P(2, 0, 1), P(0, 0, 1)}, {}, -ON_3dVector::YAxis);
    FrameParams fp;
    fp.width = 0.1, fp.depth = 0.2;
    dn::SketchModel fr(tol);
    CHECK(buildFrame(fr, m, 0, false, fp, &why));
    CHECK(closedSolid(fr) && near(volume(fr), (2 - 1.8 * 0.8) * 0.2, 1e-6));
    CHECK(fr.boundingBox().m_min.y < -0.19);  // in front (-Y)
    dn::SketchModel door(tol);
    CHECK(buildFrame(door, m, 0, true, fp, &why));
    CHECK(closedSolid(door) && near(volume(door), (2 * 1 - 1.8 * 0.9) * 0.2, 1e-6));
    dn::SketchModel pd(tol);
    CHECK(buildPanelDivide(pd, m, 0, 2, 3, 0.05, fp, &why));
    CHECK(closedSolid(pd));
    dn::SketchModel scr(tol);
    dn::SketchModel big(tol);
    big.addFaceRaw({P(0, 0, 0), P(4, 0, 0), P(4, 0, 3), P(0, 0, 3)}, {}, -ON_3dVector::YAxis);
    CHECK(buildScreen(scr, big, 0, 0.5, 0.5, 1, 1, 0, 0.05, Location::Middle, &why) == 12);
    CHECK(closedSolid(scr));
    dn::SketchModel lv(tol);
    CHECK(buildLouvres(lv, big, 0, false, 0.2, 0.02, 0.5, 30, Location::Front, &why) == 6);
    dn::SketchModel gr(tol);
    CHECK(buildGrille(gr, big, 0, false, 0.05, 0.05, 1, 1, 0, Location::Middle, &why) == 3 + 2);
    dn::SketchModel cg(tol);
    CHECK(buildGrille(cg, big, 0, true, 0.05, 0.05, 0.5, 0, 8, Location::Middle, &why) == 2 + 8);
    // Rafters on a slope: across 4, every 0.6.
    dn::SketchModel roof(tol);
    roof.addFaceRaw({P(0, 0, 0), P(4, 0, 0), P(4, 3, 2), P(0, 3, 2)}, {}, ON_3dVector(0, -2, 3));
    dn::SketchModel rf(tol);
    int purl = 0;
    CHECK(buildRoofFrame(rf, roof, 0, 0.05, 0.15, 0.6, true, 0.04, 0.03, 0.4, &purl, &why) == 7);
    CHECK(purl == 9 && rf.boundingBox().m_max.z < 2.0001 + 0.01);
    dn::SketchModel base(tol);
    base.addPolyline({P(0, 0), P(10, 0), P(10, 6), P(0, 6)}, true);
    dn::SketchModel hip(tol);
    CHECK(buildHipRoof(hip, base, 0, 30, 0, &why));
    CHECK(closedSolid(hip) && hip.findVertex(P(3, 3, 3 * std::tan(ON_PI / 6))) >= 0 && hip.findVertex(P(7, 3, 3 * std::tan(ON_PI / 6))) >= 0);
    // The whole hip roof framed: rafters every 0.6 from each corner meet the hips in pairs; the long faces have 4 + 8 +
    // 4 (even between the hips), the ends 4 + 1 + 4 (the king rafter at the apex); one ridge board, four hip rafters.
    int sloped = -1;
    for (size_t i = 0; i < hip.faces().size(); ++i)
        if (hip.faces()[i].alive && hip.faces()[i].normal.z > 0.05 && hip.faces()[i].normal.z < 0.999) sloped = int(i);
    CHECK(sloped >= 0);
    RoofFrameSizes rs;
    rs.rw = 0.05, rs.rd = 0.15, rs.rs = 0.6, rs.mw = 0.05, rs.md = 0.2;
    RoofFrameCount rc;
    dn::SketchModel whole(tol);
    CHECK(buildRoofFrameAll(whole, hip, sloped, rs, &rc, &why) == 50);
    CHECK(rc.faces == 4 && rc.ridges == 1 && rc.hips == 4 && rc.valleys == 0 && closedSolid(whole));
    // Paired: the frame is symmetric about both middle lines, and nothing pokes up through the roof.
    const auto wb = whole.boundingBox();
    CHECK(std::abs(wb.m_min.x + wb.m_max.x - 10) < 1e-6 && std::abs(wb.m_min.y + wb.m_max.y - 6) < 1e-6);
    CHECK(wb.m_max.z < 3 * std::tan(ON_PI / 6) + 1e-6);
    for (const auto& v : whole.vertices()) {
        if (!v.alive) continue;
        const double roofZ = std::min({v.p.x, 10 - v.p.x, v.p.y, 6 - v.p.y}) * std::tan(ON_PI / 6);
        CHECK(v.p.z < roofZ + 1e-6);
    }
    // Every hip point has a rafter end from each side: the rafters' top-end corners near the hip from (0,0) come in
    // mirrored pairs (x, y) and (y, x) (below where the hip meets the ridge board).
    int pairs = 0, nearHip = 0;
    for (const auto& v : whole.vertices()) {
        if (!v.alive || v.p.x > 2.7 || v.p.y > 2.7 || std::abs(v.p.x - v.p.y) > 0.2 || std::abs(v.p.x - v.p.y) < 1e-6) continue;
        if (v.p.z < std::min(v.p.x, v.p.y) * std::tan(ON_PI / 6) - 1e-6) continue;  // top corners only
        ++nearHip;
        if (whole.findVertex(ON_3dPoint(v.p.y, v.p.x, v.p.z)) >= 0) ++pairs;
    }
    CHECK(nearHip >= 8 && pairs == nearHip);
    // One face alone (WholeRoof=No): as before.
    rs.whole = false;
    dn::SketchModel one(tol);
    CHECK(buildRoofFrameAll(one, hip, sloped, rs, &rc, &why) > 0 && rc.ridges == 0 && rc.hips == 0 && rc.faces == 1);
}

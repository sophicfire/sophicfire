// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card SK-PUSH (docs/commands/sketch_push_pull.md, section 7): push/pull on a closed Sketch solid cuts and joins like a
// solid: lines where faces cross, no doubled faces, holes with nothing left beyond.
#include <cmath>
#include <memory>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Openings.h"
#include "core/SketchModel.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double tol = 0.001;
bool near(double a, double b, double e = 1e-6) { return std::abs(a - b) <= e * (1 + std::abs(b)); }

std::unique_ptr<ON_Brep> brepOf(const dn::SketchModel& m)
{
    auto g = m.toGeometry();
    if (g.size() != 1 || !ON_Brep::Cast(g[0].get())) return nullptr;
    return std::unique_ptr<ON_Brep>(static_cast<ON_Brep*>(g[0].release()));
}
double volume(const dn::SketchModel& m)
{
    auto b = brepOf(m);
    return b ? std::abs(dn::meshVolume(*b)) : -1;
}
// Closed and valid: every edge between exactly two faces, no loose edges, a valid solid brep with no open rims, and no
// two faces in one plane overlapping (a doubled face).
bool solidOk(const dn::SketchModel& m)
{
    for (int e = 0; e < int(m.edges().size()); ++e)
        if (m.edges()[size_t(e)].alive && m.facesOfEdge(e).size() != 2) return false;
    auto b = brepOf(m);
    if (!b || !b->IsValid() || !b->IsSolid()) return false;
    if (!dn::openingsOf(*b).rims.empty()) return false;
    for (int f = 0; f < int(m.faces().size()); ++f) {
        if (!m.faces()[size_t(f)].alive) continue;
        for (int g = 0; g < int(m.faces().size()); ++g) {
            if (g == f || !m.faces()[size_t(g)].alive || !m.coplanar(f, g)) continue;
            // Points well inside f (its centre, and just inside each side's middle) must not be inside g.
            const auto& F = m.faces()[size_t(f)];
            std::vector<ON_3dPoint> tries{m.faceCenter(f)};
            for (size_t i = 0; i < F.outer.size(); ++i) {
                const ON_3dPoint a = m.point(F.outer[i]), c = m.point(F.outer[(i + 1) % F.outer.size()]);
                ON_3dVector in = ON_CrossProduct(F.normal, c - a);
                if (!in.Unitize()) continue;
                tries.push_back(0.5 * (a + c) + 0.05 * in);
            }
            for (const auto& q : tries)
                if (m.pointInFace(f, q) && m.pointInFace(g, q)) return false;
        }
    }
    return true;
}
// Faces facing n lying at height z (the bottom pieces: facesFacing(m, -Z) counts faces down at z 0).
int facesFacing(const dn::SketchModel& m, const ON_3dVector& n, double z = 0)
{
    int k = 0;
    for (const auto& f : m.faces())
        if (f.alive && f.normal * n > 0.999 && std::abs(m.point(f.outer[0]).z - z) < 1e-6) ++k;
    return k;
}
// An edge from a to b (or a run of edges along it) is there.
bool edgeAlong(const dn::SketchModel& m, const ON_3dPoint& a, const ON_3dPoint& b)
{
    double covered = 0;
    const ON_3dVector d = b - a;
    const double L = d.Length();
    for (const auto& e : m.edges()) {
        if (!e.alive) continue;
        const ON_3dPoint p = m.point(e.v[0]), q = m.point(e.v[1]);
        const ON_Line line(a, b);
        if (line.MinimumDistanceTo(p) > 1e-6 || line.MinimumDistanceTo(q) > 1e-6) continue;
        double tp = 0, tq = 0;
        line.ClosestPointTo(p, &tp);
        line.ClosestPointTo(q, &tq);
        covered += std::abs(tq - tp) * L;
    }
    return near(covered, L, 1e-6);
}
// A free rectangle (or other loop) pulled into a block.
dn::SketchModel block(const std::vector<ON_3dPoint>& footprint, double h)
{
    dn::SketchModel m(tol);
    m.addPolyline(footprint, true);
    m.pushPull(0, h);
    return m;
}
}  // namespace

TEST(sketch_push_solid_side_rect_at_bottom)
{
    // The user's case on a box 100 x 60 x 40: a rectangle on the east side from its bottom edge (y 20..40, z 0..15),
    // pushed in partway, exactly through, beyond, and pulled out.
    for (double d : {-60.0, -100.0, -150.0, 30.0}) {
        auto m = block({P(0, 0), P(100, 0), P(100, 60), P(0, 60)}, 40);
        m.addPolyline({P(100, 20, 0), P(100, 40, 0), P(100, 40, 15), P(100, 20, 15)}, true);
        CHECK(m.faceCount() == 7);
        const int f = m.faceAt(P(100, 30, 7));
        CHECK(f >= 0);
        const auto r = m.pushPull(f, d);
        CHECK(r.ok);
        CHECK(solidOk(m));
        const double cut = 20 * 15 * std::min(-d, 100.0);
        if (d < 0) {
            CHECK(near(volume(m), 240000 - cut, 1e-6));
            CHECK(r.through == (d <= -100));
            // The bottom is cut open under the tunnel, not doubled: no face there.
            const double endX = std::max(100 + d, 0.0);
            CHECK(m.faceAt(P((100 + endX) / 2, 30, 0)) < 0);
            // The tunnel's roof faces down.
            const int roof = m.faceAt(P((100 + endX) / 2, 30, 15));
            CHECK(roof >= 0 && m.faces()[size_t(roof)].normal.z < -0.999);
            // Lines where the tunnel meets the faces: on the east side, and on the west side when through.
            CHECK(edgeAlong(m, P(100, 20, 15), P(100, 40, 15)));
            if (d <= -100) {
                CHECK(edgeAlong(m, P(0, 20, 15), P(0, 40, 15)) && edgeAlong(m, P(0, 20, 0), P(0, 20, 15)));
                CHECK(m.faceAt(P(0, 30, 7)) < 0);  // a hole in the west side
                // Nothing beyond the far side.
                CHECK(m.boundingBox().m_min.x > -tol);
                // The bottom in two pieces either side of the slot, each facing down.
                CHECK(facesFacing(m, -ON_3dVector::ZAxis) == 2);
                CHECK(m.faceCount() == 4 + 1 + 2 + 3);  // east, west, north, south; top; 2 bottoms; tunnel walls + roof
            } else {
                CHECK(facesFacing(m, -ON_3dVector::ZAxis) == 1);  // one bottom with a notch, no doubled piece
                CHECK(m.faceAt(P(100 + d, 30, 7)) >= 0);           // the end of the slot
            }
        } else {
            // Pulled out: the bottom grows with it as one face; one top piece above at 15.
            CHECK(near(volume(m), 240000 + 20 * 15 * d, 1e-6));
            CHECK(facesFacing(m, -ON_3dVector::ZAxis) == 1);
            CHECK(m.faceAt(P(115, 30, 0)) == m.faceAt(P(50, 30, 0)));
            CHECK(r.face >= 0 && near(m.faceCenter(r.face).x, 130));
        }
    }
}

TEST(sketch_push_solid_user_pentagon)
{
    // The user's model (2026-12-05): a five-sided footprint pulled up 77.886, a rectangle on the east side from its
    // bottom edge (z 0..57.982), pushed in 200 (through and 55 beyond the west side), and pulled out instead.
    const std::vector<ON_3dPoint> foot{P(-34.03, 99.7652), P(115.254, 94.6784), P(117.261, 233.435), P(14.0593, 229.806), P(-36.7732, 102.68)};
    auto onEast = [&](double y, double z) {
        const ON_3dPoint a = foot[1], b = foot[2];
        const double t = (y - a.y) / (b.y - a.y);
        return P(a.x + t * (b.x - a.x), y, z);
    };
    for (double d : {-60.0, -200.0, 40.0}) {
        auto m = block(foot, 77.886);
        CHECK(m.faceCount() == 7 && solidOk(m));
        const double v0 = volume(m);
        m.addPolyline({onEast(135.773, 0), onEast(188.799, 0), onEast(188.799, 57.982), onEast(135.773, 57.982)}, true);
        const int f = m.faceAt(onEast(162, 29));
        CHECK(f >= 0 && m.faceCount() == 8);
        if (f < 0) continue;
        const ON_3dVector n = m.faces()[size_t(f)].normal;
        const double width = onEast(135.773, 0).DistanceTo(onEast(188.799, 0));
        const auto r = m.pushPull(f, d);
        CHECK(r.ok && solidOk(m));
        if (d > 0) {
            CHECK(near(volume(m), v0 + width * 57.982 * d, 1e-6));
            CHECK(facesFacing(m, -ON_3dVector::ZAxis) == 1);
            continue;
        }
        // The chord inside the block along -n from the two sides of the rectangle (the west side there is one straight
        // side, from foot[3] to foot[4]): the volume taken is the rectangle's height times the area between them.
        auto chord = [&](double y) {
            const ON_3dPoint s = onEast(y, 0);
            const ON_3dPoint c = foot[3], e = foot[4];
            // s - t n hits the line c + u (e - c).
            const ON_3dVector dn = -n, de = e - c;
            const double det = dn.x * (-de.y) - dn.y * (-de.x);
            const double t = ((c.x - s.x) * (-de.y) - (c.y - s.y) * (-de.x)) / det;
            return std::min(t, -d);
        };
        const double taken = 57.982 * width * 0.5 * (chord(135.773) + chord(188.799));
        CHECK(near(volume(m), v0 - taken, 1e-5));
        if (d == -200) {
            CHECK(r.through);
            CHECK(facesFacing(m, -ON_3dVector::ZAxis) == 2);  // the bottom cut in two by the slot, not doubled
            // Nothing beyond the west side.
            ON_BoundingBox bb;
            for (const auto& p : foot) bb.Set(p, bb.IsValid());
            CHECK(m.boundingBox().m_min.x >= bb.m_min.x - tol);
            // Lines where the tunnel's roof meets the west side.
            int westRoof = 0;
            for (const auto& e : m.edges())
                if (e.alive && near(m.point(e.v[0]).z, 57.982) && near(m.point(e.v[1]).z, 57.982) && m.point(e.v[0]).x < 20) ++westRoof;
            CHECK(westRoof >= 1);
        } else {
            CHECK(!r.through && facesFacing(m, -ON_3dVector::ZAxis) == 1);
        }
    }
}

TEST(sketch_push_solid_through_other_face)
{
    // An L-shaped block (upper part x 0..10 up to 30, lower step x 10..30 up to 10, y 0..10).
    auto L = [] {
        dn::SketchModel m(tol);
        m.addPolyline({P(0, 0, 0), P(30, 0, 0), P(30, 0, 10), P(10, 0, 10), P(10, 0, 30), P(0, 0, 30)}, true);
        m.pushPull(0, m.faces()[0].normal.y < 0 ? -10 : 10);
        return m;
    };
    {
        auto m = L();
        CHECK(m.faceCount() == 8 && solidOk(m) && near(volume(m), 5000, 1e-6));
        // A rectangle on the step against the riser, pulled up past the top of the upper part: the riser is cut where
        // the new part lies on it (faces facing each other cancel), with lines up its sides.
        m.addPolyline({P(10, 3, 10), P(16, 3, 10), P(16, 7, 10), P(10, 7, 10)}, true);
        const auto r = m.pushPull(m.faceAt(P(13, 5, 10)), 30);
        CHECK(r.ok && solidOk(m) && near(volume(m), 5000 + 6 * 4 * 30, 1e-6));
        CHECK(edgeAlong(m, P(10, 3, 10), P(10, 3, 30)) && edgeAlong(m, P(10, 7, 10), P(10, 7, 30)));
        CHECK(m.faceAt(P(10, 5, 20)) < 0);  // no riser left between them
        CHECK(edgeAlong(m, P(10, 0, 30), P(10, 10, 30)));
    }
    {
        // A rectangle in the middle of the riser pushed in through the upper part (exactly, and beyond): a hole.
        for (double d : {-10.0, -25.0}) {
            auto m = L();
            m.addPolyline({P(10, 3, 15), P(10, 7, 15), P(10, 7, 20), P(10, 3, 20)}, true);
            const auto r = m.pushPull(m.faceAt(P(10, 5, 17)), d);
            CHECK(r.ok && r.through && solidOk(m) && near(volume(m), 5000 - 4 * 5 * 10, 1e-6));
            CHECK(m.faceAt(P(0, 5, 17)) < 0 && m.boundingBox().m_min.x > -tol);
        }
    }
    {
        // A U-shaped block: a rectangle on the inside of one arm pulled out across the gap and through the other arm.
        auto m = block({P(0, 0), P(30, 0), P(30, 30), P(20, 30), P(20, 10), P(10, 10), P(10, 30), P(0, 30)}, 10);
        CHECK(solidOk(m) && near(volume(m), 7000, 1e-6));
        m.addPolyline({P(10, 15, 3), P(10, 20, 3), P(10, 20, 6), P(10, 15, 6)}, true);
        const auto r = m.pushPull(m.faceAt(P(10, 17, 4)), 25);
        CHECK(r.ok && solidOk(m) && near(volume(m), 7000 + 10 * 5 * 3 + 5 * 5 * 3, 1e-6));
        // Lines where it goes into the other arm and out of it.
        CHECK(edgeAlong(m, P(20, 15, 3), P(20, 20, 3)) && edgeAlong(m, P(30, 15, 6), P(30, 20, 6)));
        CHECK(m.faceAt(P(20, 17, 4)) < 0 && m.faceAt(P(30, 17, 4)) < 0);  // no faces left inside it
        CHECK(r.face >= 0 && near(m.faceCenter(r.face).x, 35));
    }
}

TEST(sketch_push_solid_near_edge_and_kept_behaviour)
{
    // Pushed in near an edge: a pocket 1 from the side.
    auto m = block({P(0, 0), P(10, 0), P(10, 10), P(0, 10)}, 10);
    m.addPolyline({P(1, 1, 10), P(4, 1, 10), P(4, 9, 10), P(1, 9, 10)}, true);
    auto r = m.pushPull(m.faceAt(P(2, 5, 10)), -6);
    CHECK(r.ok && !r.through && solidOk(m) && m.faceCount() == 11 && near(volume(m), 1000 - 3 * 8 * 6, 1e-6));
    CHECK(r.face >= 0 && near(m.faceCenter(r.face).z, 4));
    // Right at the edge (the rectangle on the side's line): a step, no sliver left.
    auto s = block({P(0, 0), P(10, 0), P(10, 10), P(0, 10)}, 10);
    s.addPolyline({P(0, 0, 10), P(3, 0, 10), P(3, 10, 10), P(0, 10, 10)}, true);
    r = s.pushPull(s.faceAt(P(1, 5, 10)), -4);
    CHECK(r.ok && solidOk(s) && s.faceCount() == 8 && near(volume(s), 1000 - 120, 1e-6));
    // A user's line on a face (two faces in one plane) stays when another face is pushed.
    auto u = block({P(0, 0), P(10, 0), P(10, 10), P(0, 10)}, 10);
    u.addEdge(P(0, 0, 5), P(0, 10, 5));  // splits the west side
    CHECK(u.faceCount() == 7);
    r = u.pushPull(u.faceAt(P(5, 5, 10)), 5);  // the top up: the sides stretch
    CHECK(r.ok && solidOk(u) && u.faceCount() == 7 && near(volume(u), 1500, 1e-6) && edgeAlong(u, P(0, 0, 5), P(0, 10, 5)));
    // Colours carried: the pushed face's colour on the face where it ended.
    auto c = block({P(0, 0), P(10, 0), P(10, 10), P(0, 10)}, 10);
    c.addPolyline({P(3, 3, 10), P(7, 3, 10), P(7, 7, 10), P(3, 7, 10)}, true);
    const int cf = c.faceAt(P(5, 5, 10));
    c.setFaceColor(cf, ON_Color(200, 30, 30));
    r = c.pushPull(cf, -4);
    CHECK(r.ok && r.face >= 0 && c.faces()[size_t(r.face)].color == ON_Color(200, 30, 30));
    // A circle pushed into a box: its walls stay smooth.
    auto k = block({P(-10, -10), P(10, -10), P(10, 10), P(-10, 10)}, 10);
    const int curve = k.newCurveId();
    std::vector<ON_3dPoint> pts;
    for (int i = 0; i < 24; ++i) pts.push_back(P(5 * std::cos(2 * ON_PI * i / 24), 5 * std::sin(2 * ON_PI * i / 24), 10));
    k.addPolyline(pts, true, curve);
    r = k.pushPull(k.faceAt(P(0, 0, 10)), -15);
    CHECK(r.ok && r.through && solidOk(k));
    int soft = 0;
    for (const auto& e : k.edges())
        if (e.alive && e.soft) ++soft;
    CHECK(soft == 24);
    // An open sketch keeps the old way: a free face makes a block.
    dn::SketchModel o(tol);
    o.addPolyline({P(0, 0), P(4, 0), P(4, 4), P(0, 4)}, true);
    CHECK(o.pushPull(0, 3).ok && o.faceCount() == 6);
}

TEST(sketch_push_solid_command)
{
    // SketchPushPull on the side of a Sketch box, a rectangle from the bottom edge pushed through: one solid, no doubled
    // bottom, undo back.
    dn::Document doc;
    dn::CommandRunner run{doc};
    auto m = block({P(0, 0), P(100, 0), P(100, 60), P(0, 60)}, 40);
    m.addPolyline({P(100, 20, 0), P(100, 40, 0), P(100, 40, 15), P(100, 20, 15)}, true);
    const auto ids = dn::storeSketch(doc, 0, m);
    CHECK(ids.size() == 1);
    if (ids.size() != 1) return;
    const auto id = ids[0];
    auto cur = dn::sketchModelOf(doc, id);
    const int f = cur->faceAt(P(100, 30, 7));
    int brepFace = 0;
    for (int i = 0; i < f; ++i)
        if (cur->faces()[size_t(i)].alive) ++brepFace;
    run.typed("SketchPushPull");
    run.input(dn::Input::pickedFace(id, brepFace, P(100, 30, 7)));
    run.typed("-150");
    cur = dn::sketchModelOf(doc, id);
    CHECK(!run.active() && cur && solidOk(*cur) && near(volume(*cur), 240000 - 20 * 15 * 100, 1e-6));
    CHECK(facesFacing(*cur, -ON_3dVector::ZAxis) == 2);
    run.typed("Undo");
    cur = dn::sketchModelOf(doc, id);
    CHECK(cur && cur->faceCount() == 7);
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39R (docs/commands/batch39_plan.md): mesh subdivision on the user's graph (39P's 20 lines -> MeshFromLines ->
// Face Frames 2.8 -> Thicken Mesh 3.31 -> Doo-Sabin / Loop / Catmull-Clark level 3), and what feeds it.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <array>
#include <memory>

#include "core/MeshFromCurves.h"
#include "core/Meshing.h"
#include "core/MeshPrimitives.h"
#include "core/ModelCheck.h"
#include "core/PolyMesh.h"
#include "testing.h"

using namespace dn;

namespace {

ON_3dPoint P39r(double x, double y, double z) { return ON_3dPoint(x, y, z); }

// The user's 30 lines (39P's test has the same network as curves).
std::vector<ON_Line> userLines39r()
{
    const ON_3dPoint A(6.09569, 12.9857, 27.775);
    const std::vector<ON_3dPoint> bottom = {P39r(-14.0808, 27.8446, 0), P39r(-36.0958, 6.38155, 0), P39r(-7.0886, -20.3465, 0),
                                            P39r(25.6099, -11.9739, 0), P39r(34.9174, 12.0922, 0), P39r(25.156, 27.3672, 0)};
    const std::vector<ON_3dPoint> top = {P39r(-14.0808, 38.0194, 10.4023), P39r(-55.4034, 6.38155, 26.1098), P39r(-7.0886, -20.3465, 22.4975),
                                         P39r(25.6099, -23.4911, 23.0574), P39r(49.9742, 12.0922, 24.5574),   P39r(25.156, 37.049, 26.1098)};
    std::vector<ON_Line> out;
    for (const auto* ring : {&bottom, &top})
        for (size_t i = 0; i < ring->size(); ++i) out.emplace_back((*ring)[i], (*ring)[(i + 1) % ring->size()]);
    for (const ON_3dPoint& t : top) out.emplace_back(A, t);
    const std::vector<std::pair<ON_3dPoint, ON_3dPoint>> lines = {
        {top[3], bottom[2]}, {top[3], bottom[3]}, {top[4], bottom[4]}, {bottom[3], top[4]}, {top[5], bottom[4]}, {top[5], bottom[5]},
        {top[0], bottom[0]}, {top[1], bottom[1]}, {top[2], bottom[2]}, {top[2], bottom[1]}, {bottom[1], top[0]}, {top[0], bottom[5]}};
    for (const auto& [a, b] : lines) out.emplace_back(a, b);
    return out;
}

PolyMesh userFrames39r(FrameJoints joints)
{
    const LinesMesh r = meshFromLines(userLines39r(), ON_3dVector::ZAxis, 0.001);
    return frameFaces(polyFromMesh(r.mesh), std::vector<double>{2.8}, false, nullptr, nullptr, joints);
}

struct Solid39r {
    int naked = 0, over = 0;
    double volume = 0, thinnest = 0, mean = 0, thinShare = 0;
    size_t crossings = 0;
    bool checked = false;
    ON_3dPoint at;
};

Solid39r measure39r(const PolyMesh& pm, const char* what)
{
    Solid39r s;
    const PolyEdges e = polyEdges(pm);
    for (const auto& fs : e.faces) {
        if (fs.size() > 2) ++s.over;
        if (fs.size() == 1) ++s.naked;
    }
    const ON_Mesh m = meshFromPoly(pm);
    s.volume = meshSignedVolume(m);
    s.crossings = meshSelfIntersections(m, 0.001, 50, &s.checked).size();
    auto g = std::make_shared<ON_Mesh>(m);
    const WallResult w = thinnestWall(g, 3.31 / 2);  // the share of the surface thinner than half the user's 3.31
    s.thinnest = w.measured ? w.thinnest : -1;
    s.mean = w.mean;
    s.at = w.at;
    s.thinShare = w.thinShare;
    std::printf("  39R %s: %d faces, naked %d, over two %d, volume %.1f, crossings %zu, thinnest %.3f at (%.2f, %.2f, %.2f), thinner than 1.655: %.2f%%, "
                "mean %.3f\n",
                what, m.m_F.Count(), s.naked, s.over, s.volume, s.crossings, s.thinnest, s.at.x, s.at.y, s.at.z, s.thinShare * 100, s.mean);
    return s;
}

bool printable39r(const Solid39r& s) { return s.naked == 0 && s.over == 0 && s.volume > 0 && s.checked && s.crossings == 0; }

}  // namespace

// Items 1, 2 and 6: the user's graph (Face Frames 2.8, Thicken 3.31 one side, then each subdivision at level 3, Keep
// Borders No), with the frames' joints as before (Point) and as nodes. Before card 39R (Point): the thickened solid
// 0.149 at the thinnest (a fold whose offset was cut back to 75% four times), Loop 14 crossings and 0.000,
// Doo-Sabin 0.655, Catmull-Clark 1.005.
TEST(mesh_subdiv_39r_1_user_graph)
{
    for (FrameJoints joints : {FrameJoints::Point, FrameJoints::Node}) {
        const bool node = joints == FrameJoints::Node;
        const char* jn = node ? "node" : "point";
        ThickenReport rep;
        const PolyMesh solid = thicken(userFrames39r(joints), std::vector<double>{3.31}, false, &rep);
        std::printf("  39R thicken (%s joints): shortened %d (to %.2f), thin places %d\n", jn, rep.shortened, rep.thinnest, rep.thinPlaces);
        const Solid39r t = measure39r(solid, (std::string("thicken ") + jn).c_str());
        // Closed, facing out, nothing through itself; no point left nearer than half the distance to its faces (the
        // folds keep their walls). The thinnest ray is at a sharp edge where a wall along the open ground ring meets a
        // layer (the point there averages an upright, a slope and a diagonal): with Point joints 0.2, with nodes 1.44.
        CHECK(printable39r(t) && rep.thinPlaces == 0);
        CHECK(t.thinShare < (node ? 0.001 : 0.01));
        CHECK(t.thinnest > (node ? 1.35 : 0.18));  // card 39S: measured along angle-weighted normals (1.389, 0.191)
        const Solid39r cc = measure39r(catmullClark(solid, 3, false), (std::string("catmull-clark ") + jn).c_str());
        const Solid39r lp = measure39r(loopSubdivide(solid, 3, false), (std::string("loop ") + jn).c_str());
        const Solid39r ds = measure39r(dooSabin(solid, 3, false), (std::string("doo-sabin ") + jn).c_str());
        CHECK(printable39r(cc) && printable39r(lp) && printable39r(ds));
        // Card 39S: walls measured along angle-weighted normals (Catmull-Clark 1.870 / 0.967); Loop with a Catmull-Clark
        // step first (1.681 / 0.434).
        CHECK(cc.thinnest > (node ? 1.8 : 0.95) && ds.thinnest > (node ? 2.5 : 0.95) && lp.thinnest > (node ? 1.5 : 0.4));
        CHECK(cc.thinShare < 0.004 && ds.thinShare < 0.002 && lp.thinShare < (node ? 0.002 : 0.006));
    }
}

namespace {

PolyMesh cube39r(double s)
{
    std::array<ON_3dPoint, 8> c = {ON_3dPoint(0, 0, 0), ON_3dPoint(s, 0, 0), ON_3dPoint(s, s, 0), ON_3dPoint(0, s, 0),
                                   ON_3dPoint(0, 0, s), ON_3dPoint(s, 0, s), ON_3dPoint(s, s, s), ON_3dPoint(0, s, s)};
    return polyFromMesh(*meshBox(c, 1, 1, 1));
}

}  // namespace

// Item 3: Loop on a single square gives a result as symmetric as the square (left-right and on both diagonals).
TEST(mesh_subdiv_39r_2_loop_quad_symmetric)
{
    PolyMesh sq;
    sq.v = {ON_3dPoint(0, 0, 0), ON_3dPoint(2, 0, 0), ON_3dPoint(2, 2, 0), ON_3dPoint(0, 2, 0)};
    sq.f = {{0, 1, 2, 3}};
    sq.resetParents();
    for (bool keep : {true, false}) {
        const PolyMesh r = loopSubdivide(sq, 2, keep);
        CHECK(r.f.size() == 4 * 2 * 4);  // card 39S: a Catmull-Clark step (4 quads, 2 triangles each), then Loop
        auto has = [&](const ON_3dPoint& q) {
            for (const ON_3dPoint& p : r.v)
                if (p.DistanceTo(q) < 1e-9) return true;
            return false;
        };
        bool sym = true;
        for (const ON_3dPoint& p : r.v)
            sym = sym && has(ON_3dPoint(2 - p.x, p.y, 0)) && has(ON_3dPoint(p.x, 2 - p.y, 0)) && has(ON_3dPoint(p.y, p.x, 0)) &&
                  has(ON_3dPoint(2 - p.y, 2 - p.x, 0));
        CHECK(sym);
    }
}

// Item 4: Doo-Sabin's corners are the standard weights: a triangle's corner 2/3 on itself and 1/6 on each other, a
// quad's 9/16, 3/16, 3/16, 1/16 (on a cube, a corner of each face a quarter in from both its sides), a pentagon's 1/2
// on itself and (3 + 2 cos(2 pi k / 5)) / 20 on the others.
TEST(mesh_subdiv_39r_3_doo_sabin_weights)
{
    const PolyMesh c = dooSabin(cube39r(1), 1, true);
    CHECK(c.f.size() == 26 && c.v.size() == 24);
    bool found = false;
    for (const ON_3dPoint& p : c.v) found = found || p.DistanceTo(ON_3dPoint(0.25, 0.25, 0)) < 1e-12;
    CHECK(found);
    PolyMesh t;
    t.v = {ON_3dPoint(0, 0, 0), ON_3dPoint(6, 0, 0), ON_3dPoint(0, 6, 0), ON_3dPoint(0, 0, 6)};
    t.f = {{0, 2, 1}, {0, 1, 3}, {1, 2, 3}, {0, 3, 2}};
    t.resetParents();
    const PolyMesh d = dooSabin(t, 1, true);
    CHECK(d.f.size() == 4 + 6 + 4);
    bool corner = false;  // face {0, 2, 1} at point 1: (2/3)(6,0,0) + (1/6)((0,0,0) + (0,6,0)) = (4, 1, 0)
    for (const ON_3dPoint& p : d.v) corner = corner || p.DistanceTo(ON_3dPoint(4, 1, 0)) < 1e-12;
    CHECK(corner);
    PolyMesh pent;
    for (int i = 0; i < 5; ++i) pent.v.push_back(ON_3dPoint(std::cos(2 * ON_PI * i / 5), std::sin(2 * ON_PI * i / 5), 0));
    pent.f = {{0, 1, 2, 3, 4}};
    pent.resetParents();
    const PolyMesh dp = dooSabin(pent, 1, true);
    ON_3dVector want(0, 0, 0);
    for (int j = 0; j < 5; ++j) want += (j == 0 ? 0.5 : (3 + 2 * std::cos(2 * ON_PI * j / 5)) / 20) * ON_3dVector(pent.v[size_t(j)]);
    bool pc = false;
    for (const ON_3dPoint& p : dp.v) pc = pc || p.DistanceTo(ON_3dPoint(want)) < 1e-12;
    CHECK(pc);
}

// Item 5: Crease Angle 60 on a cube keeps it a cube for all three (every edge a crease: the edges stay straight, the
// corners stay, each face a flat patch between them); 0 rounds it.
TEST(mesh_subdiv_39r_4_creases_cube)
{
    const double s = 10;
    const PolyMesh cube = cube39r(s);
    CHECK(creaseEdges(cube, 60).size() == 12 && creaseEdges(cube, 0).empty() && creaseEdges(cube, 95).empty());
    const PolyMesh cc = catmullClark(cube, 3, false, 60), lp = loopSubdivide(cube, 3, false, 60), ds = dooSabin(cube, 3, false, 60);
    for (const PolyMesh* m : {&cc, &lp, &ds}) {
        const ON_Mesh mm = meshFromPoly(*m);
        const ON_BoundingBox b = mm.BoundingBox();
        std::printf("  39R crease cube: %zu faces, box (%.3f..%.3f), volume %.3f\n", m->f.size(), b.m_min.x, b.m_max.x, meshSignedVolume(mm));
        CHECK(b.m_min.DistanceTo(ON_3dPoint(0, 0, 0)) < 1e-9 && b.m_max.DistanceTo(ON_3dPoint(s, s, s)) < 1e-9);
        CHECK(std::abs(meshSignedVolume(mm) - s * s * s) < 1e-6);
        bool checked = false;
        CHECK(meshSelfIntersections(mm, 1e-6, 5, &checked).empty() && checked);
        int over = 0, naked = 0;
        for (const auto& fs : polyEdges(*m).faces) {
            over += fs.size() > 2 ? 1 : 0;
            naked += fs.size() == 1 ? 1 : 0;
        }
        CHECK(over == 0 && naked == 0);
    }
    CHECK(meshSignedVolume(meshFromPoly(catmullClark(cube, 3, false, 0))) < 0.8 * s * s * s);
    // A wedge (a box with a slanted roof): only the edges sharper than 60 degrees are creases; the roof's ridge (where
    // the roof meets the front at 45 degrees from flat) smooths. The bottom edges stay straight lines on the ground.
    PolyMesh w;
    w.v = {ON_3dPoint(0, 0, 0), ON_3dPoint(s, 0, 0), ON_3dPoint(s, s, 0), ON_3dPoint(0, s, 0), ON_3dPoint(0, 0, s), ON_3dPoint(s, 0, s)};
    w.f = {{0, 3, 2, 1}, {0, 1, 5, 4}, {3, 4, 5, 2}, {0, 4, 3}, {1, 2, 5}};
    w.resetParents();
    const PolyMesh wc = catmullClark(w, 3, false, 60);
    double lowest = 1e9;
    for (const ON_3dPoint& p : wc.v) lowest = std::min(lowest, p.z);
    CHECK(std::abs(lowest) < 1e-9);
    CHECK(meshSignedVolume(meshFromPoly(wc)) > 0);
    // A thickened frame (sharp walls everywhere): creases keep the bars square, nothing passes through itself.
    const PolyMesh lattice = thicken(frameFaces(cube, std::vector<double>{2.0}, false, nullptr, nullptr, FrameJoints::Node), std::vector<double>{1.5}, false);
    for (double angle : {0.0, 60.0}) {
        const Solid39r a = measure39r(catmullClark(lattice, 2, false, angle), angle > 0 ? "lattice cc crease 60" : "lattice cc");
        const Solid39r b = measure39r(loopSubdivide(lattice, 2, false, angle), angle > 0 ? "lattice loop crease 60" : "lattice loop");
        const Solid39r c = measure39r(dooSabin(lattice, 2, false, angle), angle > 0 ? "lattice doo-sabin crease 60" : "lattice doo-sabin");
        CHECK(printable39r(a) && printable39r(b) && printable39r(c));
    }
}

// Item 2: Face Frames with Joints Node on a cube: a frame round each face (its corners cut, so eight sides) and a node
// at each corner (three triangles round its middle); a manifold shell with the holes open; thickened cleanly.
TEST(mesh_subdiv_39r_5_frame_nodes)
{
    const PolyMesh cube = cube39r(10);
    PolyMesh holes;
    int clamped = 0;
    const PolyMesh fr = frameFaces(cube, std::vector<double>{1.0}, false, &holes, &clamped, FrameJoints::Node);
    int over = 0, naked = 0;
    for (const auto& fs : polyEdges(fr).faces) {
        over += fs.size() > 2 ? 1 : 0;
        naked += fs.size() == 1 ? 1 : 0;
    }
    int tris = 0;
    for (const auto& f : fr.f) tris += f.size() == 3 ? 1 : 0;
    std::printf("  39R node frames on a cube: %zu faces (%d triangles), %zu points, naked %d, over two %d, clamped %d, holes %zu\n", fr.f.size(), tris,
                fr.v.size(), naked, over, clamped, holes.f.size());
    CHECK(tris == 8 * 3 && fr.f.size() == 6 * 8 + 8 * 3 && over == 0 && clamped == 0 && holes.f.size() == 6);
    CHECK(naked == 6 * 8);  // each hole an octagon (its corners cut)
    for (bool inward : {true, false}) {
        ThickenReport rep;
        const PolyMesh solid = thicken(fr, std::vector<double>{inward ? -0.5 : 1.0}, false, &rep);
        const Solid39r s = measure39r(solid, inward ? "node frames cube thickened in" : "node frames cube thickened out");
        CHECK(printable39r(s) && rep.thinPlaces == 0 && s.thinnest > 0.25);
    }
    // An open grid: nodes on the border close through the point.
    PolyMesh g;
    for (int j = 0; j <= 2; ++j)
        for (int i = 0; i <= 2; ++i) g.v.push_back(ON_3dPoint(4 * i, 4 * j, 0));
    for (int j = 0; j < 2; ++j)
        for (int i = 0; i < 2; ++i) {
            const int a = j * 3 + i;
            g.f.push_back({a, a + 1, a + 4, a + 3});
        }
    g.resetParents();
    const PolyMesh gf = frameFaces(g, std::vector<double>{0.5}, false, nullptr, nullptr, FrameJoints::Node);
    over = 0;
    for (const auto& fs : polyEdges(gf).faces) over += fs.size() > 2 ? 1 : 0;
    std::printf("  39R node frames on a grid: %zu faces\n", gf.f.size());
    CHECK(over == 0 && gf.f.size() == 4 * 8 + 4 * 1 + 4 * 2 + 4);  // nodes: a corner's 1 triangle, a side's 2, the middle's 4
    for (size_t f = 0; f < gf.f.size(); ++f) CHECK(faceNormalOf(gf, int(f)).z > 0.99);
}

// The user, 2026-12-07: Loop, Catmull-Clark and Doo-Sabin on a meshed flat star face looked like overlapping faces. The
// ear-clipped fan's long thin triangles folded over each other once subdivided; the subdivision nodes now make a flat
// face's triangles Delaunay first (same points), so the subdivided faces all keep facing up and cover the star once.
TEST(mesh_subdiv_39r_6_flat_star_no_folds)
{
    ON_Polyline star;
    for (int k = 0; k <= 10; ++k) {
        const double a = ON_PI * 2 * (k % 10) / 10, r = k % 2 ? 22.0 : 60.0;
        star.Append(ON_3dPoint(r * std::cos(a), r * std::sin(a), 0));
    }
    ON_PolylineCurve outline(star);
    std::unique_ptr<ON_Brep> b(ON_BrepTrimmedPlane(ON_Plane::World_xy, outline));
    CHECK(b != nullptr);
    if (!b) return;
    MeshSettings set = meshQuality(*b, 0);
    set.maxEdge = 0;
    PolyMesh pm = polyFromMesh(closedMesh(*b, set));
    CHECK(flipFlatTriangles(pm) > 0);  // as the subdivision nodes do first
    auto folds = [](const PolyMesh& m, double& cover) {
        int folded = 0;
        cover = 0;
        for (const auto& f : m.f) {
            double a = 0;
            for (size_t k = 0; k < f.size(); ++k) {
                const auto &p = m.v[size_t(f[k])], &q = m.v[size_t(f[(k + 1) % f.size()])];
                a += p.x * q.y - q.x * p.y;
            }
            cover += std::abs(a) / 2;
            if (a < 0) ++folded;
        }
        return folded;
    };
    double area = 0;
    CHECK(folds(pm, area) == 0);
    for (const PolyMesh& sub : {loopSubdivide(pm, 2, true), catmullClark(pm, 2, true)}) {
        double cover = 0;
        CHECK(folds(sub, cover) == 0);
        CHECK(std::abs(cover - area) < 1e-6 * area);
    }
    // Doo-Sabin with Keep Borders still laps a little at the star's inner corners (its faces round a border point that
    // turns inward), but no longer across the face: under 1% here (it was the fans across the whole star before).
    double cover = 0;
    folds(dooSabin(pm, 2, true), cover);
    CHECK(std::abs(cover - area) < 0.01 * area);
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 63B (docs/commands/batch63_pattern_cloth.md, "63B 布料求解"): the cloth solve (core/Cloth.h): meshing with seam
// points matched by arc length, two pieces sewn, a sheet draped on a sphere, the WEINKLE reference case (from the user's
// file when it is there, and the same kind of case built here), the frame time at about 4000 particles, the ClothSim
// command (undo and redo of its result, its parameters saved and read back), the bodies, the nodes and MCP's op=sim.
#include <cstdlib>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>

#include "core/Cloth.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/MoreIntersect.h"
#include "core/Pattern.h"
#include "core/Sdf.h"
#include "core/SubD.h"
#include "core/nodes/Evaluator.h"
#include "testing.h"
#include "timing.h"

namespace ph = dn::nodes::physics;

namespace {

const ON_Geometry* geometryOfValue(const dn::nodes::Value& v)
{
    const auto* g = v.asGeometry();
    return g ? g->get() : nullptr;
}

dn::ObjectId rect(dn::Document& doc, double x0, double y0, double w, double h)
{
    ON_Polyline p;
    p.Append(ON_3dPoint(x0, y0, 0));
    p.Append(ON_3dPoint(x0 + w, y0, 0));
    p.Append(ON_3dPoint(x0 + w, y0 + h, 0));
    p.Append(ON_3dPoint(x0, y0 + h, 0));
    p.Append(p[0]);
    ON_PolylineCurve c(p);
    return doc.add(c);
}

dn::ObjectId piece(dn::Document& doc, dn::ObjectId curve, const std::string& name)
{
    std::string why;
    if (!dn::makePiece(doc, curve, name, &why)) std::printf("  (piece %s: %s)\n", name.c_str(), why.c_str());
    return curve;
}

dn::SeamSide side(const dn::Document& doc, const std::string& ref)
{
    dn::ObjectId id = 0;
    int seg = 0;
    std::string why;
    if (!dn::parseSegmentRef(doc, ref, id, seg, &why)) {
        std::printf("  (%s)\n", why.c_str());
        return {};
    }
    return {doc.find(id)->uuid, seg};
}

bool sew(dn::Document& doc, const std::string& a, const std::string& b, bool reversed)
{
    dn::SeamOptions o;
    o.reversed = reversed;
    std::string why;
    const bool ok = dn::addSeam(doc, side(doc, a), {side(doc, b)}, o, &why);
    if (!ok) std::printf("  (seam %s-%s: %s)\n", a.c_str(), b.c_str(), why.c_str());
    return ok;
}

// Sewn so the two starts that lie nearer (in 3D) meet.
bool sewNear(dn::Document& doc, const std::string& a, const std::string& b)
{
    const dn::SeamSide sa = side(doc, a), sb = side(doc, b);
    const dn::Object* pa = dn::pieceByUuid(doc, sa.piece);
    const dn::Object* pb = dn::pieceByUuid(doc, sb.piece);
    if (!pa || !pb) return false;
    const ON_3dPoint a0 = dn::segmentPointAt(doc, *pa, *dn::segmentOf(*pa->pattern, sa.segment), 0, true);
    const ON_3dPoint b0 = dn::segmentPointAt(doc, *pb, *dn::segmentOf(*pb->pattern, sb.segment), 0, true);
    const ON_3dPoint b1 = dn::segmentPointAt(doc, *pb, *dn::segmentOf(*pb->pattern, sb.segment), 1, true);
    return sew(doc, a, b, a0.DistanceTo(b0) > a0.DistanceTo(b1));
}

void setForce(dn::Document& doc, dn::ObjectId p, double force)
{
    dn::setPieceProperties(doc, p, [&](dn::PatternPiece& pp) { pp.force = force; });
}

void place(dn::Document& doc, dn::ObjectId p, const ON_Xform& x) { dn::setPlacement(doc, p, x); }

ON_Xform frameTo(const ON_Plane& from, const ON_Plane& to)
{
    ON_Xform x;
    x.Rotation(from, to);
    return x;
}

double seconds(std::chrono::steady_clock::time_point t0) { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); }

ON_BoundingBox clothBox(const dn::ClothSim& sim, bool rigidToo = false)
{
    ON_BoundingBox b;
    for (size_t i = 0; i < sim.meshing().pieces.size(); ++i) {
        if (sim.meshing().pieces[i].rigid && !rigidToo) continue;
        for (const ON_3dPoint& p : sim.piecePoints(i)) b.Set(p, b.IsValid());
    }
    return b;
}

std::string tempPath(const char* name) { return (std::filesystem::temp_directory_path() / name).string(); }

// The lantern of the WEINKLE reference case, built here: two rigid square frames (80 wide) at heights 650 and 420, four
// cloth panels 230 x 300 standing round them (middle at 380, 180 out), each panel's top sewn to the upper frame's side,
// its bottom to the lower frame's, its sides to its neighbours'; the cloth pushed up (force +210).
void lantern(dn::Document& doc)
{
    const dn::ObjectId top = piece(doc, rect(doc, -40, -40, 80, 80), "Top");
    const dn::ObjectId low = piece(doc, rect(doc, 200, -40, 80, 80), "Low");
    dn::setPieceProperties(doc, top, [](dn::PatternPiece& p) { p.rigid = true; });
    dn::setPieceProperties(doc, low, [](dn::PatternPiece& p) { p.rigid = true; });
    place(doc, top, frameTo(ON_Plane(ON_3dPoint(0, 0, 0), ON_3dVector::XAxis, ON_3dVector::YAxis), ON_Plane(ON_3dPoint(0, 0, 650), ON_3dVector::XAxis, ON_3dVector::YAxis)));
    place(doc, low, frameTo(ON_Plane(ON_3dPoint(240, 0, 0), ON_3dVector::XAxis, ON_3dVector::YAxis), ON_Plane(ON_3dPoint(0, 0, 420), ON_3dVector::XAxis, ON_3dVector::YAxis)));
    // The panels: front (-y), right (+x), back (+y), left (-x), standing, facing out.
    const char* names[4] = {"Front", "Right", "Back", "Left"};
    const ON_3dVector out[4] = {-ON_3dVector::YAxis, ON_3dVector::XAxis, ON_3dVector::YAxis, -ON_3dVector::XAxis};
    dn::ObjectId panels[4];
    for (int i = 0; i < 4; ++i) {
        const double x0 = 400 + 300 * i;
        panels[i] = piece(doc, rect(doc, x0, -150, 230, 300), names[i]);
        setForce(doc, panels[i], 210);
        // The panel's x: to the right seen from outside, so it faces out (x cross z is `out`).
        const ON_3dVector across = ON_CrossProduct(ON_3dVector::ZAxis, out[i]);
        place(doc, panels[i], frameTo(ON_Plane(ON_3dPoint(x0 + 115, 0, 0), ON_3dVector::XAxis, ON_3dVector::YAxis),
                                      ON_Plane(ON_3dPoint(0, 0, 380) + out[i] * 180, across, ON_3dVector::ZAxis)));
    }
    // The frames' sides, matched to the panels by which way they lie: seg1 -y, seg2 +x, seg3 +y, seg4 -x.
    const char* frameSide[4] = {"seg1", "seg2", "seg3", "seg4"};
    for (int i = 0; i < 4; ++i) {
        const std::string p = names[i];
        sewNear(doc, p + ".seg3", std::string("Top.") + frameSide[i]);   // the panel's top
        sewNear(doc, p + ".seg1", std::string("Low.") + frameSide[i]);   // its bottom
        sewNear(doc, p + ".seg2", std::string(names[(i + 1) % 4]) + ".seg4");  // its right side to the next one's left (going round)
    }
}

}  // namespace

// The meshing: seam points are mesh vertices, the same number on both sides, at the same fractions of their lengths;
// a one-to-two seam has its junction on both sides.
TEST(cloth_63b_1_mesh_seam_points)
{
    dn::Document doc;
    const dn::ObjectId a = piece(doc, rect(doc, 0, 0, 200, 300), "A");
    const dn::ObjectId b = piece(doc, rect(doc, 300, 0, 150, 300), "B");
    const dn::ObjectId c = piece(doc, rect(doc, 500, 0, 120, 150), "C");
    const dn::ObjectId d = piece(doc, rect(doc, 700, 0, 120, 150), "D");
    (void)a, (void)b, (void)c, (void)d;
    CHECK(sew(doc, "A.seg2", "B.seg4", true));
    // B's right side (300) to C's and D's left sides (150 + 150): one to two.
    dn::SeamOptions o;
    std::string why;
    CHECK(dn::addSeam(doc, side(doc, "B.seg2"), {side(doc, "C.seg4"), side(doc, "D.seg4")}, o, &why));
    const dn::ClothMeshing m = dn::meshPattern(doc, 10);
    CHECK(m.pieces.size() == 4 && m.seams.size() == 2 && m.problems.empty());
    for (const auto& p : m.problems) std::printf("  problem: %s\n", p.c_str());
    for (const dn::ClothSeamPairs& s : m.seams) {
        CHECK(s.matched);
        // Each pair: two vertices at the same place along their segments (the flat lengths say so: A's 300 against B's
        // 300, step for step), every point of each side in one pair.
        std::set<std::pair<int, int>> sideA, sideB;
        for (const auto& q : s.pairs) sideA.insert({q[0], q[1]}), sideB.insert({q[2], q[3]});
        std::printf("  %s: %zu pairs, %zu points on A, %zu on B\n", s.name.c_str(), s.pairs.size(), sideA.size(), sideB.size());
        // One to one: as many points on each side; one to two: the junction is a point on each of the two B segments
        // (C's end and D's start), both paired with A's point there.
        const size_t junctions = s.name == "seam2" ? 1 : 0;
        CHECK(sideB.size() == sideA.size() + junctions);
        CHECK(s.pairs.size() == sideB.size());
    }
    // seam1 (A right, going up; B left, going down; reversed): each pair at the same height.
    double worst = 0;
    for (const auto& q : m.seams[0].pairs) worst = std::max(worst, std::fabs(m.pieces[size_t(q[0])].flat[size_t(q[1])].y - m.pieces[size_t(q[2])].flat[size_t(q[3])].y));
    std::printf("  seam1 pairs' heights differ by at most %.2e\n", worst);
    CHECK(worst < 1e-6);
    // seam2 (one to two): the junction (B's middle, y 150) is a vertex paired with C's end and D's start.
    bool junction = false;
    for (const auto& q : m.seams[1].pairs)
        if (std::fabs(m.pieces[size_t(q[0])].flat[size_t(q[1])].y - 150) < 1e-6) junction = true;
    CHECK(junction);
    // Triangles counter-clockwise (normals along the piece's frame z), every outline edge a triangle edge, cells about 10.
    for (const dn::ClothPieceMesh& p : m.pieces) {
        int bad = 0;
        for (const auto& t : p.triangles) {
            const ON_3dVector n = ON_CrossProduct(p.flat[size_t(t[1])] - p.flat[size_t(t[0])], p.flat[size_t(t[2])] - p.flat[size_t(t[0])]);
            bad += n.z <= 0;
        }
        CHECK(bad == 0);
        double mean = 0;
        for (double l : p.edgeLength) mean += l;
        mean /= double(p.edgeLength.size());
        std::printf("  %s: %zu points, %zu triangles, mean edge %.2f\n", p.name.c_str(), p.flat.size(), p.triangles.size(), mean);
        CHECK(mean > 7 && mean < 13);
    }
    // The density sets the cell: about meshDensity cells across the largest cloth piece (WEINKLE's rule).
    const double c26 = dn::clothCellSize(doc, 26), c40 = dn::clothCellSize(doc, 40);
    std::printf("  cell at density 26: %.2f, at 40: %.2f\n", c26, c40);
    CHECK(c26 > c40 && std::fabs(c26 - 300 / (26 * 1.08)) < 1e-6);
}

// Two rectangles sewn along one edge, apart at first: at rest the seam's gap is below a tolerance.
TEST(cloth_63b_2_two_rects_sewn)
{
    dn::Document doc;
    piece(doc, rect(doc, 0, 0, 200, 300), "A");
    piece(doc, rect(doc, 300, 0, 200, 300), "B");
    CHECK(sew(doc, "A.seg2", "B.seg4", true));
    dn::ClothRunOptions o;
    o.params = dn::clothParams(doc);
    o.params.meshDensity = 20;
    o.floor = false;
    dn::ClothSim sim;
    std::string why;
    CHECK(sim.setup(doc, o, &why));
    const double before = sim.status().seamGaps.at(0).gap;
    ph::RunLimit l;
    l.steps = 60000;
    l.seconds = 60;
    const auto t0 = std::chrono::steady_clock::now();
    const ph::RunReport r = sim.run(l);
    const dn::ClothStatus s = sim.status();
    const double tol = 0.01 * sim.meshing().cell;
    std::printf("  two rects (%d particles, cell %.2f): %s after %lld iterations, %.2f s; seam gap %.1f -> %.2e (tolerance %.3f); max stretch %.2f%%\n",
                s.particles, sim.meshing().cell, r.stoppedBy.c_str(), r.iterations, seconds(t0), before, s.seamGaps[0].gap, tol, 100 * s.maxStretch);
    CHECK(before > 99);
    CHECK(r.stoppedBy == "rest");
    CHECK(s.seamGaps[0].gap < tol);
    CHECK(!s.seamGaps[0].open);
    CHECK(s.maxStretch < 0.02);
    // The same on the floor (lying at its height): it stays where it lies.
    o.floor = true;
    dn::ClothSim onFloor;
    CHECK(onFloor.setup(doc, o, &why));
    const ph::RunReport r2 = onFloor.run(l);
    const ON_BoundingBox fb = clothBox(onFloor);
    std::printf("  on the floor: %s after %lld iterations; x %.1f..%.1f, z %.2f..%.2f; seam gap %.2e\n", r2.stoppedBy.c_str(), r2.iterations, fb.m_min.x, fb.m_max.x,
                fb.m_min.z, fb.m_max.z, onFloor.status().seamGaps[0].gap);
    CHECK(r2.stoppedBy == "rest" && fb.m_max.z < sim.meshing().cell && fb.m_min.x > -1 && fb.m_max.x < 501);
}

// A sheet draped on a sphere: at rest no point is inside it and edges stretch a few percent at most.
TEST(cloth_63b_3_drape_on_sphere)
{
    dn::Document doc;
    ON_Brep* ball = ON_BrepSphere(ON_Sphere(ON_3dPoint(0, 0, 0), 100));
    const dn::ObjectId sphere = doc.add(*ball);
    delete ball;
    const dn::ObjectId sheet = piece(doc, rect(doc, -180, -180, 360, 360), "Sheet");
    setForce(doc, sheet, -120);
    place(doc, sheet, frameTo(ON_Plane::World_xy, ON_Plane(ON_3dPoint(0, 0, 112), ON_3dVector::XAxis, ON_3dVector::YAxis)));
    dn::ClothRunOptions o;
    o.params = dn::clothParams(doc);
    o.params.meshDensity = 30;
    o.floor = false;
    dn::ClothSim sim;
    CHECK(sim.setup(doc, o));
    CHECK(sim.status().bodyKinds.size() == 1 && sim.status().bodyKinds[0] == "sphere");
    ph::RunLimit l;
    l.steps = 120000;
    l.seconds = 90;
    const auto t0 = std::chrono::steady_clock::now();
    const ph::RunReport r = sim.run(l);
    const dn::ClothStatus s = sim.status();
    double nearest = 1e300, lowest = 1e300;
    for (const ON_3dPoint& p : sim.solver().positions()) nearest = std::min(nearest, p.DistanceTo(ON_3dPoint::Origin)), lowest = std::min(lowest, p.z);
    const ON_BoundingBox b = clothBox(sim);
    std::printf("  draped (%d particles, cell %.2f): %s after %lld iterations, %.2f s; nearest to the centre %.4f (radius 100, gap %.2f); "
                "max stretch %.2f%%, mean %.2f%%; lowest point %.1f; box %.0f x %.0f centred at (%.1f, %.1f); energy %.3g\n",
                s.particles, sim.meshing().cell, r.stoppedBy.c_str(), r.iterations, seconds(t0), nearest, 0.25 * sim.meshing().cell,
                100 * s.maxStretch, 100 * s.meanStretch, lowest, b.m_max.x - b.m_min.x, b.m_max.y - b.m_min.y, b.Center().x, b.Center().y, s.energy);
    // Settled: at rest, or 1000 iterations more move no point more than a tenth of a cell (friction lets a point slip a
    // little now and then, so the solver's own "rest" may come late).
    const std::vector<ON_3dPoint> was = sim.solver().positions();
    l.steps = 1000;
    l.seconds = 0;
    sim.run(l);
    double drift = 0;
    for (size_t i = 0; i < was.size(); ++i) drift = std::max(drift, was[i].DistanceTo(sim.solver().positions()[i]));
    std::printf("  stopped by %s, the last move %.2e; 1000 iterations more move a point %.3f at most (cell %.2f)\n", r.stoppedBy.c_str(), r.lastMove, drift,
                sim.meshing().cell);
    CHECK(r.stoppedBy == "rest" || drift < 0.1 * sim.meshing().cell);
    CHECK(nearest >= 100 - 1e-6);
    // A flat sheet cannot lie on a sphere without stretching or folding: a few percent on the whole, more where it
    // folds over the sphere's shoulder.
    CHECK(s.meanStretch < 0.03);
    CHECK(s.maxStretch < 0.12);
    // It hangs over the sphere (the edges below its top, well down its sides), still on it.
    CHECK(lowest < 0);
    CHECK(std::fabs(b.Center().x) < 20 && std::fabs(b.Center().y) < 20);
    // Kept in the model: the result mesh on the 布料 layer.
    doc.beginUndo("ClothSim");
    const auto made = dn::applyClothResult(doc, sim);
    doc.endUndo();
    CHECK(made.size() == 1 && dn::clothResultOf(doc, doc.find(sheet)->uuid));
    (void)sphere;
}

// The WEINKLE reference case (a rigid ring and four rectangles): from the user's file when it is there.
TEST(cloth_63b_4_weinkle_reference_file)
{
    const char* given = std::getenv("DNURBS_CLOTH_REFERENCE");  // the project file's path
    const std::string path = given ? given : "";
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        std::printf("  (skipped: the WEINKLE reference project is not there: %s; cloth_63b_5 builds the same kind of case)\n", path.c_str());
        return;
    }
    std::stringstream ss;
    ss << in.rdbuf();
    dn::Document doc;
    dn::WeinkleImport w;
    CHECK(dn::importWeinkle(doc, ss.str(), w));
    dn::ClothRunOptions o;
    o.params = dn::clothParams(doc);
    dn::ClothSim sim;
    std::string why;
    CHECK(sim.setup(doc, o, &why));
    ph::RunLimit l;
    l.steps = 60000;
    l.seconds = 90;
    const auto t0 = std::chrono::steady_clock::now();
    const ph::RunReport r = sim.run(l);
    const dn::ClothStatus s = sim.status();
    const ON_BoundingBox cloth = clothBox(sim), all = clothBox(sim, true);
    double widest = 0, widestZ = 0;
    const ON_3dPoint axis = all.Center();
    for (size_t i = 0; i < sim.meshing().pieces.size(); ++i)
        if (!sim.meshing().pieces[i].rigid)
            for (const ON_3dPoint& p : sim.piecePoints(i))
                if (std::hypot(p.x - axis.x, p.y - axis.y) > widest) widest = std::hypot(p.x - axis.x, p.y - axis.y), widestZ = p.z;
    double worstGap = 0;
    for (const auto& g : s.seamGaps) worstGap = std::max(worstGap, g.gap);
    std::printf("  WEINKLE reference (meshDensity %.0f: %d particles, cell %.2f): %s after %lld iterations, %.2f s; worst seam gap %.3f; "
                "max stretch %.1f%%; cloth z %.0f..%.0f; widest %.0f from the axis at z %.0f; energy %.3g\n",
                o.params.meshDensity, s.particles, sim.meshing().cell, r.stoppedBy.c_str(), r.iterations, seconds(t0), worstGap, 100 * s.maxStretch,
                cloth.m_min.z, cloth.m_max.z, widest, widestZ, s.energy);
    CHECK(!s.diverged);
    CHECK(worstGap < 0.25 * sim.meshing().cell);
    // A lantern: the cloth gathered into the two frames (80 wide) and bulging out between them.
    CHECK(widest > 80);
    CHECK(cloth.m_max.z < all.m_max.z + 300);
    // Against the user's own WEINKLE result of this project (its exported mesh, read once by hand: cloth from 418 to 668
    // high, widest 131 from the axis at 566): the same kind of shape within a band (ours bulges less: about 100).
    CHECK(cloth.m_min.z > 380 && cloth.m_max.z > 600 && cloth.m_max.z < 720);
    CHECK(widest > 80 && widest < 170);
}

// The same kind of case built here: two rigid frames, four panels, sewn round; pushed up.
TEST(cloth_63b_5_lantern_own_data)
{
    dn::Document doc;
    lantern(doc);
    CHECK(dn::allSeams(doc).size() == 12);
    dn::ClothRunOptions o;
    o.params = dn::clothParams(doc);
    o.params.meshDensity = 24;
    dn::ClothSim sim;
    std::string why;
    CHECK(sim.setup(doc, o, &why));
    CHECK(sim.meshing().problems.empty());
    for (const auto& p : sim.meshing().problems) std::printf("  problem: %s\n", p.c_str());
    ph::RunLimit l;
    l.steps = 60000;
    l.seconds = 90;
    const auto t0 = std::chrono::steady_clock::now();
    const ph::RunReport r = sim.run(l);
    const dn::ClothStatus s = sim.status();
    const ON_BoundingBox cloth = clothBox(sim);
    double widest = 0, widestZ = 0, worstGap = 0;
    for (size_t i = 0; i < sim.meshing().pieces.size(); ++i)
        if (!sim.meshing().pieces[i].rigid)
            for (const ON_3dPoint& p : sim.piecePoints(i))
                if (std::hypot(p.x, p.y) > widest) widest = std::hypot(p.x, p.y), widestZ = p.z;
    for (const auto& g : s.seamGaps) worstGap = std::max(worstGap, g.gap);
    std::printf("  lantern (%d particles, cell %.2f): %s after %lld iterations, %.2f s; worst seam gap %.3f; max stretch %.1f%%; "
                "cloth z %.0f..%.0f, x %.0f..%.0f, y %.0f..%.0f; widest %.0f at z %.0f\n",
                s.particles, sim.meshing().cell, r.stoppedBy.c_str(), r.iterations, seconds(t0), worstGap, 100 * s.maxStretch, cloth.m_min.z,
                cloth.m_max.z, cloth.m_min.x, cloth.m_max.x, cloth.m_min.y, cloth.m_max.y, widest, widestZ);
    CHECK(!s.diverged);
    CHECK(worstGap < 0.25 * sim.meshing().cell);
    // Gathered into both frames, bulging between, square round its axis.
    CHECK(widest > 80);
    CHECK(widestZ > 300 && widestZ < 700);
    CHECK(std::fabs(cloth.Center().x) < 15 && std::fabs(cloth.Center().y) < 15);
    CHECK(std::fabs((cloth.m_max.x - cloth.m_min.x) - (cloth.m_max.y - cloth.m_min.y)) < 30);
}

// About 4000 particles (two sheets sewn, a sphere under them, the floor): the time of one iteration and of a frame of the
// live preview (aiming for 16 ms or less).
TEST(cloth_63b_6_frame_time)
{
    dn::Document doc;
    ON_Brep* ball = ON_BrepSphere(ON_Sphere(ON_3dPoint(0, 0, 0), 150));
    doc.add(*ball);
    delete ball;
    const dn::ObjectId a = piece(doc, rect(doc, -400, -200, 400, 400), "A");
    const dn::ObjectId b = piece(doc, rect(doc, 0, -200, 400, 400), "B");
    CHECK(sew(doc, "A.seg2", "B.seg4", true));
    setForce(doc, a, -120), setForce(doc, b, -120);
    const ON_Xform up = frameTo(ON_Plane::World_xy, ON_Plane(ON_3dPoint(0, 0, 170), ON_3dVector::XAxis, ON_3dVector::YAxis));
    place(doc, a, up), place(doc, b, up);
    dn::ClothRunOptions o;
    o.params = dn::clothParams(doc);
    o.params.meshDensity = 38;
    o.floorZ = -200;
    dn::ClothSim sim;
    auto t0 = std::chrono::steady_clock::now();
    CHECK(sim.setup(doc, o));
    const double setupS = seconds(t0);
    const int n = sim.status().particles;
    // Iterations alone.
    ph::RunLimit l;
    l.steps = 200;
    t0 = std::chrono::steady_clock::now();
    sim.run(l);
    const double perIteration = seconds(t0) / 200 * 1000;
    // Frames of the preview (12 ms of work each), and the status line's cost.
    double worst = 0, sum = 0;
    int iters = 0;
    for (int f = 0; f < 20; ++f) {
        sim.frame(0.012);
        worst = std::max(worst, sim.status().frameMs);
        sum += sim.status().frameMs;
        iters += sim.status().frameIterations;
    }
    t0 = std::chrono::steady_clock::now();
    const dn::ClothStatus st = sim.status();
    const double statusMs = seconds(t0) * 1000;
    t0 = std::chrono::steady_clock::now();
    const auto meshes = sim.meshes();
    const double meshMs = seconds(t0) * 1000;
    std::printf("  %d particles, %d triangles: setup %.0f ms; one iteration %.2f ms; preview frames %.1f ms mean, %.1f ms worst, %.1f "
                "iterations each; status %.1f ms, meshes %.1f ms\n",
                n, st.triangles, setupS * 1000, perIteration, sum / 20, worst, iters / 20.0, statusMs, meshMs);
    CHECK(n > 3600 && n < 4600);
    CHECK(perIteration < testing::loadScaled(16));
    CHECK(worst < testing::loadScaled(60));  // 12 ms of work a frame; more only when the machine is busy (card 75D: by the load)
}

// ClothSim as a command: kept with Enter as one undo step (meshes on the 布料 layer); undo and redo; run again: the same
// objects changed.
TEST(cloth_63b_7_command_undo_redo)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    run.typed("ClothSim");
    CHECK(!run.active() && said.find("no pattern pieces") != std::string::npos);
    piece(doc, rect(doc, 0, 0, 200, 300), "A");
    piece(doc, rect(doc, 260, 0, 200, 300), "B");
    CHECK(sew(doc, "A.seg2", "B.seg4", true));
    const size_t objects = doc.objects().size();
    run.typed("ClothSim");
    CHECK(run.active());
    CHECK(run.promptLine().find("MeshDensity=") != std::string::npos && run.promptLine().find("Stiffness=") != std::string::npos);
    run.typed("MeshDensity=16");
    // The live preview: a few frames through poll, the cloth shown and the status in the readout.
    for (int i = 0; i < 5; ++i) run.poll();
    const dn::Preview pv = run.preview(ON_3dPoint::UnsetPoint);
    CHECK(pv.meshes.size() == 2);
    CHECK(pv.readout.find("particles") != std::string::npos && pv.readout.find("max stretch") != std::string::npos);
    std::printf("  readout: %s\n", pv.readout.c_str());
    run.typed("Pause");
    std::printf("  paused: %s\n  said: %s\n", run.promptLine().c_str(), said.substr(said.size() > 600 ? said.size() - 600 : 0).c_str());
    CHECK(run.promptLine().find("Pause=Yes") != std::string::npos);
    run.input(dn::Input::enter());
    CHECK(!run.active());
    CHECK(doc.objects().size() == objects + 2);
    const dn::Object* ra = dn::clothResultOf(doc, dn::pieceNamed(doc, "A")->uuid);
    CHECK(ra && ON_Mesh::Cast(ra->geometry.get()) && doc.layers()[size_t(ra->layer)].name == dn::kClothLayer);
    const dn::ObjectId raId = ra ? ra->id : 0;
    // The seam closed in the kept meshes: A's right side meets B's left side.
    double gap = 0;
    if (ra) {
        const ON_BoundingBox ba = ra->geometry->BoundingBox();
        const ON_BoundingBox bb = dn::clothResultOf(doc, dn::pieceNamed(doc, "B")->uuid)->geometry->BoundingBox();
        gap = bb.m_min.x - ba.m_max.x;
        std::printf("  kept A x %.1f..%.1f z %.1f..%.1f, B x %.1f..%.1f\n", ba.m_min.x, ba.m_max.x, ba.m_min.z, ba.m_max.z, bb.m_min.x, bb.m_max.x);
    }
    std::printf("  kept: A's right %.3f from B's left\n", gap);
    CHECK(std::fabs(gap) < 1);
    CHECK(std::fabs(dn::clothParams(doc).meshDensity - 16) < 1e-12);
    doc.undo();
    CHECK(doc.objects().size() == objects && !dn::clothResultOf(doc, dn::pieceNamed(doc, "A")->uuid));
    CHECK(std::fabs(dn::clothParams(doc).meshDensity - 16) > 1);  // the parameters went back too
    doc.redo();
    CHECK(doc.objects().size() == objects + 2 && dn::clothResultOf(doc, dn::pieceNamed(doc, "A")->uuid));
    CHECK(std::fabs(dn::clothParams(doc).meshDensity - 16) < 1e-12);
    // Again with a stronger pull: the same objects, changed.
    run.typed("ClothSim");
    run.typed("Stiffness=0.3");
    run.input(dn::Input::enter());
    CHECK(doc.objects().size() == objects + 2);
    CHECK(dn::clothResultOf(doc, dn::pieceNamed(doc, "A")->uuid)->id == raId);
    // Escape drops the run: nothing changes, the document's parameters stay.
    run.typed("ClothSim");
    run.typed("Stiffness=0.9");
    run.input(dn::Input::escape());
    CHECK(std::fabs(dn::clothParams(doc).stiffness - 0.3) < 1e-12);
}

// The parameters: WEINKLE's ranges; the run's own copy written back when kept; saved in the 3dm and read back.
TEST(cloth_63b_8_params_save_reload)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    piece(doc, rect(doc, 0, 0, 120, 120), "A");
    run.typed("ClothSim");
    run.typed("Stiffness=1.5");
    CHECK(said.find("Stiffness is from 0.2 to 1") != std::string::npos);
    run.typed("MeshDensity=12.5");
    CHECK(said.find("MeshDensity is a whole number from 10 to 42") != std::string::npos);
    run.typed("Damping=0.95");
    run.typed("SeamStrength=0.5");
    run.typed("Stiffness=0.4");
    run.typed("MeshDensity=14");
    // Not written while it runs.
    CHECK(std::fabs(dn::clothParams(doc).stiffness - 0.4) > 1e-6);
    run.input(dn::Input::enter());
    dn::ClothParams p = dn::clothParams(doc);
    CHECK(std::fabs(p.stiffness - 0.4) < 1e-12 && std::fabs(p.damping - 0.95) < 1e-12 && std::fabs(p.seamStrength - 0.5) < 1e-12 && p.meshDensity == 14);
    const std::string path = tempPath("f63b_params.3dm");
    CHECK(dn::write3dm(doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const dn::ClothParams q = dn::clothParams(back);
    std::printf("  read back: meshDensity %g, seamStrength %g, stiffness %g, damping %g; cloth results %d\n", q.meshDensity, q.seamStrength, q.stiffness,
                q.damping, dn::clothResultOf(back, dn::pieceNamed(back, "A")->uuid) ? 1 : 0);
    CHECK(q.meshDensity == 14 && std::fabs(q.seamStrength - 0.5) < 1e-12 && std::fabs(q.stiffness - 0.4) < 1e-12 && std::fabs(q.damping - 0.95) < 1e-12);
    CHECK(dn::clothResultOf(back, dn::pieceNamed(back, "A")->uuid) != nullptr);
    std::filesystem::remove(path);
}

// Shrink changed mid-run eases in; a pin holds; dragging pulls the cloth (the solver's grab); a click pins through the
// command.
TEST(cloth_63b_9_shrink_pin_drag)
{
    dn::Document doc;
    const dn::ObjectId a = piece(doc, rect(doc, -100, -100, 200, 200), "A");
    dn::ClothRunOptions o;
    o.params = dn::clothParams(doc);
    o.params.meshDensity = 14;
    o.floor = false;
    dn::ClothSim sim;
    CHECK(sim.setup(doc, o));
    ph::RunLimit l;
    l.steps = 20;
    sim.run(l);
    // Shrink to 0.8: the rest lengths ease there (not at once), and the sheet ends 80% as wide.
    sim.setShrink(doc.find(a)->uuid, 0.8);
    l.steps = 40;
    sim.run(l);
    const ON_BoundingBox mid = clothBox(sim);
    l.steps = 40000;
    sim.run(l);
    const ON_BoundingBox end = clothBox(sim);
    std::printf("  shrink 0.8: %.1f wide after 40 iterations, %.1f at rest (from 200)\n", mid.m_max.x - mid.m_min.x, end.m_max.x - end.m_min.x);
    CHECK(mid.m_max.x - mid.m_min.x > 170);
    CHECK(std::fabs((end.m_max.x - end.m_min.x) - 160) < 4);
    // A pin where the corner is; a drag on the opposite corner pulls it out; the pin holds.
    ON_UUID pp;
    ON_3dPoint at;
    CHECK(sim.pinNear(end.m_min, &pp, &at));
    const ON_Line ray(ON_3dPoint(end.m_max.x, end.m_max.y, 500), ON_3dPoint(end.m_max.x, end.m_max.y, -500));
    CHECK(sim.grab(ray, 10) >= 0);
    sim.dragTo(ON_3dPoint(end.m_max.x + 60, end.m_max.y + 60, 0));
    l.steps = 3000;
    sim.run(l);
    const ON_BoundingBox pulled = clothBox(sim);
    double pinNow = 1e300;
    for (const ON_3dPoint& p : sim.solver().positions()) pinNow = std::min(pinNow, p.DistanceTo(at));
    std::printf("  dragged: box now %.1f..%.1f; the pinned point %.2e from its pin\n", pulled.m_min.x, pulled.m_max.x, pinNow);
    CHECK(pulled.m_max.x > end.m_max.x + 30);
    CHECK(pinNow < 1e-6);
    sim.release();
    CHECK(!sim.dragging() && sim.solver().grabs().empty());
    // Through the command: a press and release on the cloth without moving pins it there; kept on the piece with Enter.
    dn::CommandRunner run{doc};
    run.typed("ClothSim");
    run.typed("Pause");
    const ON_Line down(ON_3dPoint(0, 0, 500), ON_3dPoint(0, 0, -500));
    run.setCursorRay(down, [](const ON_3dPoint&) { return 1.0; });
    dn::Input in;
    in.kind = dn::Input::Kind::Drag;
    in.point = ON_3dPoint(0, 0, 0);
    in.part = 0;
    run.input(in);
    in.part = 2;
    run.input(in);
    run.input(dn::Input::enter());
    CHECK(doc.find(a)->pattern->pins.size() == 1);
    if (!doc.find(a)->pattern->pins.empty()) CHECK(doc.find(a)->pattern->pins[0].target.DistanceTo(ON_3dPoint(0, 0, 0)) < 20);
}

// Bodies: the fast kinds by their formulas, other solids by their distance (mesh grid, SubD, SDF).
TEST(cloth_63b_10_bodies)
{
    const double tol = 0.001;
    auto distance = [](const ph::Body& b, const ON_3dPoint& p) {
        ON_3dPoint c;
        ON_3dVector n;
        return b.distance(p, c, n);
    };
    std::string kind;
    std::shared_ptr<const ON_Geometry> sphere(ON_BrepSphere(ON_Sphere(ON_3dPoint(0, 0, 0), 10)));
    auto bs = dn::clothBodyOf(sphere, tol, 5, &kind);
    CHECK(bs && kind == "sphere" && std::fabs(distance(*bs, ON_3dPoint(0, 0, 13)) - 3) < 1e-9);
    const ON_3dPoint corners[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(20, 0, 0), ON_3dPoint(20, 10, 0), ON_3dPoint(0, 10, 0),
                                   ON_3dPoint(0, 0, 5), ON_3dPoint(20, 0, 5), ON_3dPoint(20, 10, 5), ON_3dPoint(0, 10, 5)};
    std::shared_ptr<const ON_Geometry> box(ON_BrepBox(corners));
    auto bb = dn::clothBodyOf(box, tol, 5, &kind);
    CHECK(bb && kind == "box" && std::fabs(distance(*bb, ON_3dPoint(10, 5, 7)) - 2) < 1e-9 && std::fabs(distance(*bb, ON_3dPoint(10, 5, 4)) + 1) < 1e-9);
    ON_Cylinder cyl(ON_Circle(ON_Plane::World_xy, 4), 12);
    std::shared_ptr<const ON_Geometry> cylinder(ON_BrepCylinder(cyl, true, true));
    auto bc = dn::clothBodyOf(cylinder, tol, 5, &kind);
    CHECK(bc && kind == "cylinder" && std::fabs(distance(*bc, ON_3dPoint(6, 0, 6)) - 2) < 1e-6 && std::fabs(distance(*bc, ON_3dPoint(0, 0, 14)) - 2) < 1e-6);
    // A mesh (the box's): within the band, near and the side right; beyond it nothing.
    std::unique_ptr<ON_Mesh> bm = dn::meshOfBrep(*static_cast<const ON_Brep*>(box.get()), tol);
    std::shared_ptr<const ON_Geometry> mesh(bm.release());
    auto bmesh = dn::clothBodyOf(mesh, tol, 5, &kind);
    CHECK(bmesh && kind == "mesh");
    if (bmesh) {
        const double out = distance(*bmesh, ON_3dPoint(10, 5, 7)), in = distance(*bmesh, ON_3dPoint(10, 5, 4)), corner = distance(*bmesh, ON_3dPoint(21, 11, 6));
        std::printf("  mesh body: above %.4f, inside %.4f, off a corner %.4f, far %.3g\n", out, in, corner, distance(*bmesh, ON_3dPoint(100, 0, 0)));
        CHECK(std::fabs(out - 2) < 1e-6 && std::fabs(in + 1) < 1e-6 && std::fabs(corner - std::sqrt(3.0)) < 1e-6);
        CHECK(distance(*bmesh, ON_3dPoint(100, 0, 0)) > 1e6);
    }
    // A SubD (its limit mesh) and an SDF sphere (its field).
    std::unique_ptr<ON_SubD> sd = dn::subdFromMesh(*static_cast<const ON_Mesh*>(mesh.get()), false);
    if (sd) {
        std::shared_ptr<const ON_Geometry> subd(sd.release());
        auto bsub = dn::clothBodyOf(subd, tol, 5, &kind);
        CHECK(bsub && kind == "mesh");
        if (bsub) CHECK(distance(*bsub, ON_3dPoint(10, 5, 2.5)) < 0);
    }
    dn::SdfTree t;
    dn::SdfNode ball;
    ball.shape = dn::SdfShape::Sphere;
    ball.size = ON_3dVector(5, 5, 5);
    t.root.children.push_back(ball);
    ON_Xform at = ON_Xform::TranslationTransformation(ON_3dVector(50, 0, 0));
    std::shared_ptr<const ON_Geometry> sdf(new ON_Mesh(dn::sdfObjectMesh(t, at)));
    auto bsdf = dn::clothBodyOf(sdf, tol, 5, &kind);
    CHECK(bsdf && kind == "sdf");
    if (bsdf) {
        ON_3dPoint c;
        ON_3dVector n;
        const double d = bsdf->distance(ON_3dPoint(50, 0, 8), c, n);
        std::printf("  sdf body: %.4f above, closest (%.3f, %.3f, %.3f), normal z %.4f\n", d, c.x, c.y, c.z, n.z);
        CHECK(std::fabs(d - 3) < 1e-3 && c.DistanceTo(ON_3dPoint(50, 0, 5)) < 1e-3 && n.z > 0.999);
    }
    // WEINKLE's supports: full widths, a cylinder standing along its up.
    dn::ClothParams p;
    dn::ClothSupport s;
    s.type = "cylinder";
    s.position = ON_3dPoint(0, 0, 100);
    s.size = ON_3dVector(60, 60, 200);
    p.supports.push_back(s);
    const auto sup = dn::clothSupportBodies(p);
    CHECK(sup.size() == 1 && std::fabs(distance(*sup[0], ON_3dPoint(40, 0, 100)) - 10) < 1e-9 && std::fabs(distance(*sup[0], ON_3dPoint(0, 0, 210)) - 10) < 1e-9);
}

// The cloth.* nodes: the same goals as the command; Cloth Pattern into a Solver drapes the pieces.
TEST(cloth_63b_11_nodes)
{
    using namespace dn::nodes;
    dn::Document model;
    piece(model, rect(model, 0, 0, 100, 100), "A");
    piece(model, rect(model, 150, 0, 100, 100), "B");
    CHECK(sew(model, "A.seg2", "B.seg4", true));
    Graph g;
    Evaluator ev(g);
    EvalContext ctx;
    ctx.model = &model;
    const NodeId pat = g.add("cloth.pattern"), solver = g.add("phys.solver");
    CHECK(pat && solver);
    g.setValue(pat, "Density", {Value::number(12)});
    g.setValue(pat, "Floor", {Value::boolean(false)});
    CHECK(g.connect(pat, "Goals", solver, "Goals"));
    ev.runAll(ctx);
    const NodeState* ps = g.state(pat);
    CHECK(ps && ps->error.empty());
    const NodeState* ss = g.state(solver);
    CHECK(ss && ss->error.empty());
    if (ps && ss) {
        std::printf("  Cloth Pattern: %zu goals, %zu meshes, %lld particles; Solver: %zu shapes back, %s\n", ps->outputs[0].size(), ps->outputs[1].size(),
                    ps->outputs[2].empty() ? -1LL : *ps->outputs[2][0].asInteger(), ss->outputs[0].size(),
                    ss->outputs[6].empty() ? "" : ss->outputs[6][0].asText()->c_str());
        CHECK(ps->outputs[1].size() == 2);
        // The two meshes back from the Solver, the seam closed: A's right side meets B's left.
        CHECK(ss->outputs[0].size() == 2);
        if (ss->outputs[0].size() == 2) {
            const ON_Geometry* ga = geometryOfValue(ss->outputs[0][0]);
            const ON_Geometry* gb = geometryOfValue(ss->outputs[0][1]);
            CHECK(ga && gb);
            if (ga && gb) {
                const double gap = gb->BoundingBox().m_min.x - ga->BoundingBox().m_max.x;
                std::printf("  solved by the Solver node: gap %.3f (was 50)\n", gap);
                CHECK(std::fabs(gap) < 1);
            }
        }
    }
    // Cloth Mesh, Cloth Goals and Cloth Collide from simple inputs.
    auto circle = std::make_shared<ON_ArcCurve>(ON_Circle(ON_Plane::World_xy, 50));
    const NodeId cm = g.add("cloth.mesh"), cg = g.add("cloth.goals"), cc = g.add("cloth.collide");
    g.setValue(cm, "Curve", {Value::geometry(circle)});
    g.setValue(cm, "Cell Size", {Value::number(10)});
    CHECK(g.connect(cm, "Mesh", cg, "Mesh"));
    g.setValue(cg, "Force", {Value::number(-120)});
    CHECK(g.connect(cm, "Mesh", cc, "Points"));
    std::shared_ptr<const ON_Geometry> ball(ON_BrepSphere(ON_Sphere(ON_3dPoint(0, 0, -40), 30)));
    g.setValue(cc, "Solid", {Value::geometry(ball)});
    ev.runAll(ctx);
    const NodeState* ms = g.state(cm);
    const NodeState* gs = g.state(cg);
    const NodeState* cs = g.state(cc);
    CHECK(ms && ms->error.empty() && ms->outputs[0].size() == 1);
    CHECK(gs && gs->error.empty() && gs->outputs[0].size() == 3);  // stretch, hinges, the force
    CHECK(cs && cs->error.empty() && cs->outputs[0].size() == 1 && *cs->outputs[1][0].asText() == "sphere");
    if (ms && !ms->outputs[0].empty()) {
        const auto* m = ON_Mesh::Cast(geometryOfValue(ms->outputs[0][0]));
        CHECK(m && m->m_V.Count() > 60);
        if (m) std::printf("  Cloth Mesh: a circle of radius 50 at cell 10: %d points, %d triangles\n", m->m_V.Count(), m->m_F.Count());
    }
}

// MCP's op=sim: solved headless, kept as one undo step; the answer names the seams still open and where.
TEST(cloth_63b_12_mcp_sim)
{
    dn::Document doc;
    piece(doc, rect(doc, 0, 0, 200, 300), "A");
    piece(doc, rect(doc, 300, 0, 200, 300), "B");
    CHECK(sew(doc, "A.seg2", "B.seg4", true));
    dn::ClothRunOptions o;
    o.params = dn::clothParams(doc);
    o.params.meshDensity = 14;
    o.floor = false;
    // A few steps only: the seam still open, said with where.
    doc.beginUndo("[AI] cloth sim");
    dn::ClothSimRun r = dn::runCloth(doc, o, 5, 10, false);
    doc.endUndo();
    CHECK(r.ok && r.made.empty() && r.report.stoppedBy == "steps");
    std::string j = dn::clothRunInfo(r).json();
    std::printf("  5 steps: %s\n", j.substr(0, 400).c_str());
    CHECK(j.find("\"open_seams\":[\"seam1\"]") != std::string::npos && j.find("\"where\"") != std::string::npos);
    // To rest, kept.
    const size_t n = doc.objects().size();
    doc.beginUndo("[AI] cloth sim");
    r = dn::runCloth(doc, o, 0, 60, true);
    doc.endUndo();
    j = dn::clothRunInfo(r).json();
    std::printf("  to rest: %s\n", j.substr(0, 300).c_str());
    CHECK(r.ok && r.made.size() == 2 && r.report.stoppedBy == "rest" && doc.objects().size() == n + 2);
    CHECK(j.find("\"open_seams\":[]") != std::string::npos && j.find("\"Seam\"") != std::string::npos);
    const std::string st = dn::clothResultsInfo(doc).json();
    CHECK(st.find("result_object") != std::string::npos);
    doc.undo();
    CHECK(doc.objects().size() == n);
}

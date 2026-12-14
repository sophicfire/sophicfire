// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 23 card F (docs/commands/subd_nodes_tiles.md): the tile morph, tiling counts, the tile library, SubD parts and
// the SubD / tile nodes.
#include <cmath>
#include <filesystem>
#include <map>
#include <set>
#include <memory>

#include "core/SubD.h"
#include "core/SubDNet.h"
#include "core/SubDParts.h"
#include "core/TileFaces.h"
#include "core/nodes/Evaluator.h"
#include "testing.h"

using namespace dn;

namespace {

ON_3dPoint P(double x, double y, double z) { return ON_3dPoint(x, y, z); }

SubDNet cubeNet()
{
    SubDNet n;
    n.pts = {P(0, 0, 0), P(1, 0, 0), P(1, 1, 0), P(0, 1, 0), P(0, 0, 1), P(1, 0, 1), P(1, 1, 1), P(0, 1, 1)};
    n.faces = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
    return n;
}
std::unique_ptr<ON_SubD> cube()
{
    const SubDNet n = cubeNet();
    return subdOfNet(n);
}
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double tol = 1e-9) { return a.DistanceTo(b) <= tol; }

}  // namespace

TEST(tile_morph_corners_exact)
{
    TileCell cell;
    const ON_3dPoint pts[8] = {P(0.3, -1, 2), P(4.1, 0.2, 1.5), P(3.7, 3.3, 2.2), P(-0.4, 2.9, 1.9),
                               P(0.1, -1.2, 3), P(4.4, 0.1, 2.9), P(3.9, 3.6, 3.4), P(-0.6, 3.1, 3.3)};
    for (int k = 0; k < 8; ++k) cell.c[size_t(k)] = pts[k];
    // The unit box's corners land exactly on the cell's: floor 0..3 at w = 0, roof 4..7 at w = 1.
    const ON_3dPoint unit[8] = {P(0, 0, 0), P(1, 0, 0), P(1, 1, 0), P(0, 1, 0), P(0, 0, 1), P(1, 0, 1), P(1, 1, 1), P(0, 1, 1)};
    for (int k = 0; k < 8; ++k) CHECK(near(tileMorph(cell, unit[k]), pts[k], 1e-12));
    // The middle is the mean of the eight; edge midpoints the mean of their two corners.
    ON_3dPoint mean(0, 0, 0);
    for (const ON_3dPoint& p : pts) mean += p;
    CHECK(near(tileMorph(cell, P(0.5, 0.5, 0.5)), mean / 8, 1e-12));
    CHECK(near(tileMorph(cell, P(0.5, 0, 0)), (pts[0] + pts[1]) / 2, 1e-12));
    CHECK(near(tileMorph(cell, P(0, 0, 0.5)), (pts[0] + pts[4]) / 2, 1e-12));
}

TEST(tile_cell_from_cage)
{
    const auto s = cube();
    CHECK(s != nullptr);
    const TileCage cage = tileCageOfSubD(*s, false);
    CHECK(cage.pts.size() == 8 && cage.faces.size() == 6 && cage.normals.size() == 8);
    // The corner normals point out of the cube (along the diagonal from its middle).
    for (size_t i = 0; i < 8; ++i) {
        ON_3dVector out = cage.pts[i] - ON_3dPoint(0.5, 0.5, 0.5);
        out.Unitize();
        CHECK(cage.normals[i] * out > 0.999);
    }
    // Floor at Offset, roof Thickness further along the normals; turns move the start corner on.
    const TileCell c = tileCell(cage, cage.faces[1], 0, false, 0.5, 2.0);
    for (int k = 0; k < 4; ++k) {
        const ON_3dPoint& p = cage.pts[size_t(cage.faces[1][size_t(k)])];
        const ON_3dVector& n = cage.normals[size_t(cage.faces[1][size_t(k)])];
        CHECK(near(c.c[size_t(k)], p + 0.5 * n) && near(c.c[size_t(k + 4)], p + 2.5 * n));
    }
    const TileCell turned = tileCell(cage, cage.faces[1], 1, false, 0, 1);
    CHECK(near(turned.c[0], cage.pts[size_t(cage.faces[1][1])]));
    const TileCell mirrored = tileCell(cage, cage.faces[1], 0, true, 0, 1);
    CHECK(near(mirrored.c[0], cage.pts[size_t(cage.faces[1][0])]) && near(mirrored.c[1], cage.pts[size_t(cage.faces[1][3])]));
    // A smooth cage: its points on the limit surface (inside the control net's box).
    const TileCage smooth = tileCageOfSubD(*s, true);
    CHECK(smooth.pts.size() == 8);
    for (const ON_3dPoint& p : smooth.pts) CHECK(p.x > 0.01 && p.x < 0.99 && p.z > 0.01 && p.z < 0.99);
}

TEST(tile_builtin_units)
{
    // Card TILE-LIB: about forty units, the first ten among them.
    CHECK(tileBuiltInNames().size() >= 40);
    for (const char* old : {"lattice", "woven", "chainmail", "honeycomb", "stud", "pyramid", "frame", "brace", "wavefin", "knot"})
        CHECK(tileBuiltIn(old).has_value());
    for (const std::string& n : tileBuiltInNames()) {
        const auto u = tileBuiltIn(n);
        CHECK(u.has_value());
        if (!u) continue;
        CHECK(u->m_V.Count() > 4 && u->m_F.Count() > 3);
        const ON_BoundingBox bb = u->BoundingBox();
        // In the box (rings and scales may reach a little into the next face's).
        const bool inside = bb.m_min.x > -0.35 && bb.m_min.y > -0.35 && bb.m_min.z > -1e-6 && bb.m_max.x < 1.35 &&
                            bb.m_max.y < 1.35 && bb.m_max.z < 1 + 1e-6;
        if (!inside) std::printf("  unit %s leaves the box\n", n.c_str());
        CHECK(inside);
        // Light: a low-poly cage.
        CHECK(u->m_F.Count() <= 1200);
        // Its cuts match (the seamless rule), or it is a piece of its own; and it closes up with its caps, facing out:
        // the volume of the unit and its four caps is positive.
        const TileSeam seam = tileSeamCheck(*u);
        if (seam.kind == "open" || seam.loose) std::printf("  unit %s: %s %s loose %d\n", n.c_str(), seam.kind.c_str(), seam.why.c_str(), seam.loose);
        CHECK(seam.kind != "open" && seam.loose == 0);
        ON_Mesh m = *u;
        for (int s = 0; s < 4; ++s) {
            const ON_Mesh cap = tileCap(*u, s);
            const int base = m.m_V.Count();
            for (int i = 0; i < cap.m_V.Count(); ++i) m.m_V.Append(cap.m_V[i]);
            for (int i = 0; i < cap.m_F.Count(); ++i) {
                ON_MeshFace f = cap.m_F[i];
                for (int k = 0; k < 4; ++k) f.vi[k] += base;
                m.m_F.Append(f);
            }
        }
        weldMeshPoints(m, 1e-6);
        const TileMeshCheck mc = tileMeshCheck(m);
        if (!mc.closed()) std::printf("  unit %s with caps: naked %d non-manifold %d\n", n.c_str(), mc.naked, mc.nonManifold);
        CHECK(mc.closed());
        double vol = 0;
        for (int i = 0; i < m.m_F.Count(); ++i) {
            const ON_MeshFace& f = m.m_F[i];
            const ON_3dPoint a(m.m_V[f.vi[0]]), b(m.m_V[f.vi[1]]), c(m.m_V[f.vi[2]]), d(m.m_V[f.vi[3]]);
            vol += ON_TripleProduct(ON_3dVector(a), ON_3dVector(b), ON_3dVector(c)) / 6;
            if (f.IsQuad()) vol += ON_TripleProduct(ON_3dVector(a), ON_3dVector(c), ON_3dVector(d)) / 6;
        }
        if (!(vol > 0)) std::printf("  unit %s volume %g\n", n.c_str(), vol);
        CHECK(vol > 0);
        CHECK(tileUnitMesh(*u).m_V.Count() == u->m_V.Count());  // kept as it is: it lies in the box
        CHECK(tileBuiltInInfoOf(n) != nullptr);
        CHECK(!tileBuiltInTitle(n).empty());
    }
    CHECK(!tileBuiltIn("no such tile"));
}

TEST(tile_faces_counts)
{
    const auto s = cube();
    const TileCage cage = tileCageOfSubD(*s, false);
    // A pyramid of 5 points and 5 faces (base on the face, tip in the middle at full height).
    ON_Mesh pyramid;
    for (const ON_3dPoint& p : {P(0, 0, 0), P(1, 0, 0), P(1, 1, 0), P(0, 1, 0), P(0.5, 0.5, 1)}) pyramid.m_V.Append(ON_3fPoint(p));
    const int pf[5][4] = {{0, 3, 2, 1}, {0, 1, 4, 4}, {1, 2, 4, 4}, {2, 3, 4, 4}, {3, 0, 4, 4}};
    for (const auto& f : pf) {
        ON_MeshFace mf;
        for (int k = 0; k < 4; ++k) mf.vi[k] = f[k];
        pyramid.m_F.Append(mf);
    }
    TileOptions o;
    o.weld = false;
    TileResult r = tileFaces(cage, pyramid, o);
    CHECK(r.tiles == 6 && r.skipped == 0);
    CHECK(r.mesh.m_V.Count() == 30 && r.mesh.m_F.Count() == 30);
    // Welded: the cube's 8 corners shared by the pyramids' bases, and 6 tips.
    o.weld = true;
    r = tileFaces(cage, pyramid, o);
    CHECK(r.tiles == 6 && r.mesh.m_V.Count() == 14 && r.welded == 16);
    // The tips lie Thickness out along the corner normals' blend: the top face's tip above the cube.
    bool tipAbove = false;
    for (int i = 0; i < r.mesh.m_V.Count(); ++i)
        if (r.mesh.m_V[i].z > 1.5) tipAbove = true;
    CHECK(tipAbove);
    // Honeycomb and chain-mail: one tile per face, each with all the unit's points (no weld).
    o.weld = false;
    for (const char* n : {"honeycomb", "chainmail"}) {
        const ON_Mesh u = *tileBuiltIn(n);
        const TileResult t = tileFaces(cage, u, o);
        CHECK(t.tiles == 6 && t.mesh.m_V.Count() == 6 * u.m_V.Count() && t.mesh.m_F.Count() == 6 * u.m_F.Count());
    }
    // The alternate marks: neighbours across a side differ where they can (a cube's faces cannot all round: a walk).
    const auto alt = tileAlternation(cage);
    CHECK(alt.size() == 6);
}

TEST(tile_faces_triangles_and_ngons)
{
    // A quad, two triangles and a pentagon.
    TileCage c;
    c.pts = {P(0, 0, 0), P(1, 0, 0), P(1, 1, 0), P(0, 1, 0), P(2, 0, 0), P(2, 1, 0), P(3, 0.5, 0), P(1.5, -1, 0), P(-1, 0.5, 0)};
    c.faces = {{0, 1, 2, 3}, {1, 4, 2}, {4, 6, 5}, {0, 3, 8, 7, 1}};
    tileCageNormals(c);
    const ON_Mesh frame = *tileBuiltIn("frame");
    TileOptions o;
    o.weld = false;
    o.triangles = false;
    TileResult r = tileFaces(c, frame, o);
    CHECK(r.tiles == 1 && r.skipped == 3);
    o.triangles = true;
    r = tileFaces(c, frame, o);
    CHECK(r.tiles == 3 && r.skipped == 1);
    // Flat faces with normals up: the tiles lie from z = 0 to Thickness.
    o.thickness = 0.25;
    r = tileFaces(c, frame, o);
    const ON_BoundingBox bb = r.mesh.BoundingBox();
    CHECK(std::fabs(bb.m_min.z) < 1e-6 && std::fabs(bb.m_max.z - 0.25) < 1e-6);
}

TEST(tile_user_units)
{
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "dnurbs_test_tiles";
    std::error_code ec;
    fs::remove_all(dir, ec);
    setTileUserFolder(dir.string());
    CHECK(tileUserNames().empty());
    // A small box mesh, off the origin and not a unit size: saved fitted into the unit box.
    ON_Mesh box;
    const ON_3dPoint lo(5, 5, 5), hi(7, 6, 5.5);
    for (int k = 0; k < 8; ++k) box.m_V.Append(ON_3fPoint(ON_3dPoint(k & 1 ? hi.x : lo.x, k & 2 ? hi.y : lo.y, k & 4 ? hi.z : lo.z)));
    const int q[6][4] = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
    for (const auto& f : q) {
        ON_MeshFace mf;
        for (int k = 0; k < 4; ++k) mf.vi[k] = f[k];
        box.m_F.Append(mf);
    }
    std::string why;
    CHECK(!saveUserTile("bad/name", box, why) && !why.empty());
    CHECK(!saveUserTile("Honeycomb", box, why));
    CHECK(saveUserTile("My Block", box, why));
    CHECK(fs::exists(dir / "My Block.json") && fs::exists(dir / "My Block.obj"));
    CHECK(tileUserNames() == std::vector<std::string>{"My Block"});
    const auto all = tileAllNames();
    CHECK(all.size() == tileBuiltInNames().size() + 1 && all.back() == "My Block");
    const auto u = tileUnit("my block");
    CHECK(u.has_value());
    if (u) {
        CHECK(u->m_V.Count() == 8 && u->m_F.Count() == 6);
        const ON_BoundingBox bb = u->BoundingBox();
        CHECK(near(bb.m_min, ON_3dPoint(0, 0, 0), 1e-6) && near(bb.m_max, ON_3dPoint(1, 1, 1), 1e-6));
        // Used on the cube: 6 tiles, welded where they meet (the cube's 8 corners and the 8 above them).
        const auto s = cube();
        TileOptions o;
        const TileResult r = tileFaces(tileCageOfSubD(*s, false), *u, o);
        CHECK(r.tiles == 6 && r.mesh.m_V.Count() == 16);
    }
    // OBJ round trip.
    ON_Mesh back;
    CHECK(meshFromObj(meshToObj(box), back) && back.m_V.Count() == 8 && back.m_F.Count() == 6);
    setTileUserFolder({});
    fs::remove_all(dir, ec);
}

// Card TILE-LIB: the seamless rule. Every unit welds into a closed surface on a flat grid (its border capped); units
// whose cuts match all round ("any") also on a round cage where three, four and five faces meet.
// Smoothing keeps it closed and makes four times the faces each level.
TEST(tile_seamless_library)
{
    TileCage flat;
    for (int j = 0; j <= 4; ++j)
        for (int i = 0; i <= 4; ++i) flat.pts.push_back(P(i, j, 0));
    for (int j = 0; j < 4; ++j)
        for (int i = 0; i < 4; ++i) {
            const int a = j * 5 + i;
            flat.faces.push_back({a, a + 1, a + 6, a + 5});
        }
    flat.normals.assign(flat.pts.size(), ON_3dVector::ZAxis);
    // The round cage: an icosahedron's triangles split into quads (points of 3, 4 and 5 faces), on a sphere.
    const double t = (1 + std::sqrt(5.0)) / 2;
    TileCage ico;
    const double v[12][3] = {{-1, t, 0}, {1, t, 0}, {-1, -t, 0}, {1, -t, 0}, {0, -1, t}, {0, 1, t},
                             {0, -1, -t}, {0, 1, -t}, {t, 0, -1}, {t, 0, 1}, {-t, 0, -1}, {-t, 0, 1}};
    for (const auto& p : v) ico.pts.push_back(P(p[0], p[1], p[2]));
    const int f[20][3] = {{0, 11, 5}, {0, 5, 1}, {0, 1, 7}, {0, 7, 10}, {0, 10, 11}, {1, 5, 9}, {5, 11, 4}, {11, 10, 2}, {10, 7, 6}, {7, 1, 8},
                          {3, 9, 4},  {3, 4, 2}, {3, 2, 6}, {3, 6, 8}, {3, 8, 9},   {4, 9, 5}, {2, 4, 11}, {6, 2, 10}, {8, 6, 7},  {9, 8, 1}};
    for (const auto& q : f) ico.faces.push_back({q[0], q[1], q[2]});
    TileCage round = tileSplitQuads(ico);
    CHECK(round.faces.size() == 60);
    std::map<int, int> valence;
    for (const auto& face : round.faces)
        for (int i : face) ++valence[i];
    std::set<int> kinds;
    for (const auto& [i, n] : valence) kinds.insert(n);
    CHECK(kinds == (std::set<int>{3, 4, 5}));
    for (size_t i = 0; i < round.pts.size(); ++i) {
        ON_3dVector d(round.pts[i]);
        d.Unitize();
        round.pts[i] = ON_3dPoint(3 * d);
        round.normals[i] = d;
    }
    int anyCount = 0;
    for (const auto& info : tileBuiltInInfo()) {
        const ON_Mesh u = *tileUnit(info.name);
        const TileSeam seam = tileSeamCheck(u);
        TileOptions o;
        o.thickness = 0.5;
        o.rotateAlternate = info.alternate;
        o.randomRotate = info.random;
        const TileMeshCheck cf = tileMeshCheck(tileFaces(flat, u, o).mesh);
        if (!cf.closed()) std::printf("  %s on the grid: naked %d non-manifold %d duplicates %d\n", info.name.c_str(), cf.naked, cf.nonManifold, cf.duplicates);
        CHECK(cf.closed());
        if (seam.kind == "any") {
            ++anyCount;
            const TileMeshCheck cr = tileMeshCheck(tileFaces(round, u, o).mesh);
            if (!cr.closed()) std::printf("  %s on the round cage: naked %d non-manifold %d duplicates %d\n", info.name.c_str(), cr.naked, cr.nonManifold, cr.duplicates);
            CHECK(cr.closed());
            // Lattices and plates weld into one piece (strands of a weave stay pieces of their own).
            if (info.name.rfind("lattice_", 0) == 0 || info.name.rfind("perf_", 0) == 0) {
                if (cf.pieces != 1 || cr.pieces != 1) std::printf("  %s pieces %d / %d\n", info.name.c_str(), cf.pieces, cr.pieces);
                CHECK(cf.pieces == 1 && cr.pieces == 1);
            }
        }
    }
    CHECK(anyCount >= 25);
    // Smoothing: four times the faces each level, still closed.
    const ON_Mesh weave = *tileUnit("weave_plain");
    TileOptions o;
    const TileResult r0 = tileFaces(flat, weave, o);
    o.level = 2;
    const TileResult r2 = tileFaces(flat, weave, o);
    int quads = 0, tris = 0;
    for (int i = 0; i < r0.mesh.m_F.Count(); ++i) (r0.mesh.m_F[i].IsQuad() ? quads : tris)++;
    CHECK(r2.mesh.m_F.Count() == 4 * (4 * quads + 3 * tris));
    CHECK(tileMeshCheck(r2.mesh).closed());
    // SplitQuads: triangles and n-gons tiled too, the sides still matching.
    TileCage mixed;
    mixed.pts = {P(0, 0, 0), P(1, 0, 0), P(1, 1, 0), P(0, 1, 0), P(2, 0.5, 0), P(0.5, 2, 0), P(-0.6, 1.5, 0)};
    mixed.faces = {{0, 1, 2, 3}, {1, 4, 2}, {3, 2, 5, 6}};
    tileCageNormals(mixed);
    TileOptions so;
    so.splitQuads = true;
    const TileResult rs = tileFaces(mixed, *tileUnit("perf_round"), so);
    CHECK(rs.tiles == 11 && rs.skipped == 0 && tileMeshCheck(rs.mesh).closed());
}

// Strand and ring units: separate strands, rings and courses keep apart on a 4 x 4 grid (smoothed twice, Thickness 1:
// gaps in face widths). The old corner-strut "lattice" is the body-centred lattice now (it joins up).
TEST(tile_strand_clearance)
{
    for (const std::string& n : tileStrandUnits()) {
        const auto u = tileUnit(n);
        CHECK(u.has_value());
        if (!u) continue;
        TileOptions o;
        o.level = 2;
        o.thickness = 1;
        const TileClearance c = tileClearance(*u, o);
        if (!(c.gap > 0.005)) std::printf("  %s: least gap %g\n", n.c_str(), c.gap);
        CHECK(c.gap > 0.005);
    }
    CHECK(tileUnit("lattice").has_value() && tileUnit("lattice")->m_F.Count() == tileUnit("lattice_bcc")->m_F.Count());
}

// SaveTile's seam check: which side does not match.
TEST(tile_seam_check_user_unit)
{
    // A bar along u (open at both ends): its x sides match when its ends are the same.
    auto bar = [](double z1) {
        ON_Mesh m;
        const double y0 = 0.4, y1 = 0.6, z0 = 0.4;
        const ON_3dPoint c[8] = {P(0, y0, z0), P(0, y1, z0), P(0, y1, 0.6), P(0, y0, 0.6), P(1, y0, z0), P(1, y1, z0), P(1, y1, z1), P(1, y0, z1)};
        for (const auto& p : c) m.m_V.Append(ON_3fPoint(p));
        const int q[4][4] = {{0, 4, 5, 1}, {1, 5, 6, 2}, {2, 6, 7, 3}, {3, 7, 4, 0}};
        for (const auto& f : q) {
            ON_MeshFace mf;
            for (int k = 0; k < 4; ++k) mf.vi[k] = f[k];
            m.m_F.Append(mf);
        }
        return m;
    };
    const TileSeam good = tileSeamCheck(bar(0.6));
    CHECK(good.kind == "grid" && good.points[1] == 4 && good.points[3] == 4 && good.points[0] == 0);
    const TileSeam bad = tileSeamCheck(bar(0.8));
    CHECK(bad.kind == "open" && bad.why.find("x = 1") != std::string::npos);
    // Its caps close each end.
    CHECK(tileCap(bar(0.6), 1).m_F.Count() == 2 && tileCap(bar(0.6), 0).m_F.Count() == 0);
}

TEST(subd_parts_select_edit)
{
    const SubDNet net = cubeNet();
    const SubDParts p = subdParts(net);
    CHECK(p.points.size() == 8 && p.edges.size() == 12 && p.faces.size() == 6);
    CHECK(std::fabs(p.areas[0] - 1) < 1e-12 && near(p.centers[1], ON_3dPoint(0.5, 0.5, 1)));
    CHECK(subdFacesByNormal(net, ON_3dVector::ZAxis, 30) == std::vector<int>{1});
    CHECK(subdFacesByNormal(net, ON_3dVector::ZAxis, 91).size() == 5);
    CHECK(subdFacesByArea(net, 0.5, 1.5).size() == 6 && subdFacesByArea(net, 2, 3).empty());
    ON_BoundingBox box(ON_3dPoint(-1, -1, 0.5), ON_3dPoint(2, 2, 2));
    const SubDBoxParts in = subdPartsInBox(net, box);
    CHECK(in.points.size() == 4 && in.edges.size() == 4 && in.faces == std::vector<int>{1});
    CHECK((validIndices({0, -1, 9, 0, 3}, 6) == std::vector<int>{0, 5, 3}));
    // Inset of the top face: it stays face 1, shrunk, with four ring faces.
    SubDNet a = net;
    std::string why;
    const auto ring = insetSubDFaces(a, {1}, 0.25, &why);
    CHECK(ring.size() == 4 && a.faces.size() == 10 && a.pts.size() == 12);
    CHECK(near(a.pts[size_t(a.faces[1][0])], ON_3dPoint(0.125, 0.125, 1)));
    CHECK(subdOfNet(a) != nullptr);
    CHECK(insetSubDFaces(a, {1}, 1.5, &why).empty() && !why.empty());
    // Creases and moves.
    SubDNet b = net;
    CHECK(setSubDCreases(b, {0, 1}, true) && b.creases.size() == 2);
    CHECK(!setSubDCreases(b, {99}, true, &why));
    CHECK(moveSubDPoints(b, {6, 7}, {ON_3dVector(0, 0, 1)}) && near(b.pts[6], ON_3dPoint(1, 1, 2)) && near(b.pts[7], ON_3dPoint(0, 1, 2)));
    CHECK(indexListText({3, 1, 2}) == "3,1,2");
    CHECK((readIndexList("0, 1;2 3") == std::vector<int>{0, 1, 2, 3}) && !readIndexList("0,a"));
}

TEST(subd_nodes_chain)
{
    using namespace dn::nodes;
    Graph g;
    Evaluator ev{g};
    EvalContext ctx;
    // Construct a cube SubD, pick its top face by normal, extrude it, tile the result with honeycomb.
    const NodeId make = g.add("subd.construct");
    const NodeId top = g.add("subd.faces_normal");
    const NodeId ext = g.add("subd.extrude");
    const NodeId parts = g.add("subd.deconstruct");
    const NodeId unit = g.add("subd.tile_unit");
    const NodeId tiles = g.add("subd.tile_faces");
    const NodeId inset = g.add("subd.inset");
    const NodeId sub = g.add("subd.subdivide");
    const NodeId mesh = g.add("subd.to_mesh");
    const NodeId back = g.add("subd.from_mesh");
    const NodeId del = g.add("subd.delete");
    const NodeId crease = g.add("subd.crease");
    const NodeId move = g.add("subd.move");
    const NodeId boxed = g.add("subd.in_box");
    const NodeId byIndex = g.add("subd.faces_index");
    const NodeId byArea = g.add("subd.faces_area");
    for (NodeId id : {make, top, ext, parts, unit, tiles, inset, sub, mesh, back, del, crease, move, boxed, byIndex, byArea}) CHECK(id != 0);
    Data pts, faces;
    for (const ON_3dPoint& p : cubeNet().pts) pts.push_back(Value::point(p));
    for (const auto& f : cubeNet().faces) faces.push_back(Value::text(indexListText(f)));
    CHECK(g.setValue(make, "Vertices", pts) && g.setValue(make, "Faces", faces));
    CHECK(g.connect(make, "SubD", top, "SubD"));
    CHECK(g.connect(make, "SubD", ext, "SubD") && g.connect(top, "Faces", ext, "Faces"));
    CHECK(g.connect(ext, "SubD", parts, "SubD"));
    CHECK(g.connect(ext, "SubD", tiles, "Geometry") && g.connect(unit, "Unit", tiles, "Unit"));
    CHECK(g.connect(make, "SubD", inset, "SubD") && g.connect(top, "Faces", inset, "Faces"));
    CHECK(g.connect(make, "SubD", sub, "SubD") && g.connect(sub, "SubD", mesh, "SubD") && g.connect(mesh, "Mesh", back, "Mesh"));
    CHECK(g.connect(make, "SubD", del, "SubD") && g.connect(top, "Faces", del, "Faces"));
    CHECK(g.connect(make, "SubD", crease, "SubD") && g.connect(make, "SubD", move, "SubD"));
    CHECK(g.connect(make, "SubD", boxed, "SubD") && g.connect(make, "SubD", byIndex, "SubD") && g.connect(make, "SubD", byArea, "SubD"));
    CHECK(g.setValue(move, "Vertices", {Value::integer(6)}));
    CHECK(g.setValue(byIndex, "Indices", {Value::integer(-1), Value::integer(2)}));
    CHECK(g.setValue(boxed, "Corner A", {Value::point(P(-1, -1, 0.5))}) && g.setValue(boxed, "Corner B", {Value::point(P(2, 2, 2))}));
    ev.runAll(ctx);
    for (NodeId id : {make, top, ext, parts, unit, tiles, inset, sub, mesh, back, del, crease, move, boxed, byIndex, byArea}) {
        const NodeState* s = g.state(id);
        if (!s->error.empty()) std::printf("  node %s: %s\n", g.node(id)->kind.c_str(), s->error.c_str());
        CHECK(s->error.empty());
    }
    auto out = [&](NodeId id, const char* port) -> const Data& { return g.state(id)->outputs[size_t(g.kindOf(id)->outputIndex(port))]; };
    CHECK(out(top, "Faces").size() == 1 && *out(top, "Faces")[0].asInteger() == 1);
    // The extruded cube: 6 + 4 faces, 12 points; its top 1 higher.
    CHECK(out(parts, "Faces").size() == 10 && out(parts, "Vertices").size() == 12 && out(parts, "Edges").size() == 20);
    double highest = 0;
    for (const Value& v : out(parts, "Vertices")) highest = std::max(highest, v.asPoint()->z);
    CHECK(std::fabs(highest - 2) < 1e-9);
    CHECK(out(ext, "Side Faces").size() == 4);
    CHECK(*out(tiles, "Count")[0].asInteger() == 10);
    CHECK(out(unit, "Names").size() >= 10);
    CHECK(out(inset, "Ring Faces").size() == 4);
    const ON_SubD* subdivided = ON_SubD::Cast(out(sub, "SubD")[0].asGeometry()->get());
    CHECK(subdivided && subdNet(*subdivided).faces.size() == 24);
    CHECK(ON_SubD::Cast(out(back, "SubD")[0].asGeometry()->get()) != nullptr);
    const ON_SubD* deleted = ON_SubD::Cast(out(del, "SubD")[0].asGeometry()->get());
    CHECK(deleted && subdNet(*deleted).faces.size() == 5);
    CHECK(out(boxed, "Faces").size() == 1 && out(boxed, "Vertices").size() == 4);
    CHECK(out(byIndex, "Faces").size() == 2 && *out(byIndex, "Faces")[0].asInteger() == 5);
    CHECK(out(byArea, "Count").size() == 1 && *out(byArea, "Count")[0].asInteger() == 6);
    // Every SubD node's description is there (the editor's library shows it).
    for (const NodeKind& k : nodeKinds())
        if (k.key.rfind("subd.", 0) == 0) CHECK(!kindDescription(k.key).empty() && k.category == "SubD");
}

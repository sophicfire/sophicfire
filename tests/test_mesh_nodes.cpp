// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The Mesh nodes (docs/commands/mesh_nodes.md; batch 23 card A): the polygon mesh core (core/PolyMesh.h) checked
// against hand-worked numbers, and the node kinds run in a graph (box -> Catmull-Clark -> frames -> thicken -> bake).
#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "core/Document.h"
#include "core/MeshPrimitives.h"
#include "core/PolyMesh.h"
#include "core/nodes/Bake.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/KindsMesh.h"
#include "testing.h"

using namespace dn;
using namespace dn::nodes;

namespace {

bool close(const ON_3dPoint& a, const ON_3dPoint& b, double tol = 1e-9) { return a.DistanceTo(b) <= tol; }

PolyMesh unitCube()
{
    std::array<ON_3dPoint, 8> c = {ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(1, 1, 0), ON_3dPoint(0, 1, 0),
                                   ON_3dPoint(0, 0, 1), ON_3dPoint(1, 0, 1), ON_3dPoint(1, 1, 1), ON_3dPoint(0, 1, 1)};
    return polyFromMesh(*meshBox(c, 1, 1, 1));
}

// A flat n x n grid of quads over [0,n] x [0,n], facing +z.
PolyMesh grid(int n)
{
    PolyMesh pm;
    for (int j = 0; j <= n; ++j)
        for (int i = 0; i <= n; ++i) pm.v.push_back(ON_3dPoint(i, j, 0));
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const int a = j * (n + 1) + i;
            pm.f.push_back({a, a + 1, a + n + 2, a + n + 1});
        }
    pm.resetParents();
    return pm;
}

int nakedCount(const PolyMesh& pm)
{
    const PolyEdges e = polyEdges(pm);
    int n = 0;
    for (size_t i = 0; i < e.ends.size(); ++i) n += e.naked(int(i)) ? 1 : 0;
    return n;
}

int euler(const PolyMesh& pm) { return int(pm.v.size()) - int(polyEdges(pm).ends.size()) + int(pm.f.size()); }

double volume(const PolyMesh& pm) { return meshSignedVolume(meshFromPoly(pm)); }

ON_BoundingBox box(const PolyMesh& pm)
{
    ON_BoundingBox b;
    for (const ON_3dPoint& p : pm.v) b.Set(p, b.IsValid());
    return b;
}

bool allSides(const PolyMesh& pm, size_t n)
{
    for (const auto& f : pm.f)
        if (f.size() != n) return false;
    return true;
}

}  // namespace

TEST(mesh_nodes_1_convert_and_faces)
{
    const PolyMesh cube = unitCube();
    CHECK(cube.v.size() == 8 && cube.f.size() == 6 && allSides(cube, 4));
    CHECK(nakedCount(cube) == 0 && euler(cube) == 2);
    CHECK(std::abs(volume(cube) - 1) < 1e-6);
    for (size_t f = 0; f < cube.f.size(); ++f) CHECK(std::abs(faceAreaOf(cube, int(f)) - 1) < 1e-9);
    // Normals point out of the box.
    for (size_t f = 0; f < cube.f.size(); ++f) {
        const ON_3dVector out = faceCentre(cube, int(f)) - ON_3dPoint(0.5, 0.5, 0.5);
        CHECK(faceNormalOf(cube, int(f)) * out > 0.49);
    }
    // A five-cornered face goes into an ON_Mesh as one n-gon and comes back as one face.
    PolyMesh penta;
    for (int i = 0; i < 5; ++i) penta.v.push_back(ON_3dPoint(std::cos(i * 2 * ON_PI / 5), std::sin(i * 2 * ON_PI / 5), 0));
    penta.f = {{0, 1, 2, 3, 4}};
    penta.resetParents();
    const ON_Mesh m = meshFromPoly(penta);
    CHECK(m.m_F.Count() == 5 && m.NgonCount() == 1 && m.m_V.Count() == 6);  // card 39S: a fan round a point at its centre
    const PolyMesh back = polyFromMesh(m);
    CHECK(back.f.size() == 1 && back.f[0] == std::vector<int>({0, 1, 2, 3, 4}));
    // An L-shaped (not convex) six-cornered face cut into four triangles inside it.
    PolyMesh ell;
    ell.v = {ON_3dPoint(0, 0, 0), ON_3dPoint(2, 0, 0), ON_3dPoint(2, 1, 0), ON_3dPoint(1, 1, 0), ON_3dPoint(1, 2, 0), ON_3dPoint(0, 2, 0)};
    ell.f = {{0, 1, 2, 3, 4, 5}};
    const PolyMesh tris = triangulatePoly(ell);
    CHECK(tris.f.size() == 4 && allSides(tris, 3));
    double area = 0;
    for (size_t f = 0; f < tris.f.size(); ++f) {
        area += faceAreaOf(tris, int(f));
        CHECK(faceNormalOf(tris, int(f)).z > 0.99);  // none turned over
    }
    CHECK(std::abs(area - 3) < 1e-9);
    // Faces as text.
    std::vector<int> f;
    CHECK(faceText({0, 1, 2, 3}) == "0,1,2,3");
    CHECK(readFace("{4;5;6}", f) && f == std::vector<int>({4, 5, 6}));
    CHECK(readFace("1 2 3 4", f) && f.size() == 4);
    CHECK(!readFace("a,b,c", f) && !readFace("0,1", f) && !readFace("0,-1,2", f));
}

TEST(mesh_nodes_2_catmull_clark)
{
    const PolyMesh cube = unitCube();
    const PolyMesh one = catmullClark(cube, 1, true);
    CHECK(one.f.size() == 24 && one.v.size() == 26 && allSides(one, 4) && euler(one) == 2 && nakedCount(one) == 0);
    // A cube corner after one level: (Q + 2R) / 3 with Q = (1/3, 1/3, 1/3) and R = (1/6, 1/6, 1/6): 2/9 each way.
    bool corner = false;
    for (const ON_3dPoint& p : one.v) corner = corner || close(p, ON_3dPoint(2.0 / 9, 2.0 / 9, 2.0 / 9));
    CHECK(corner);
    // Parents: each face of the cube made four.
    std::map<int, int> per;
    for (int p : one.parent) ++per[p];
    CHECK(per.size() == 6);
    for (const auto& [p, n] : per) CHECK(p >= 0 && p < 6 && n == 4);
    const PolyMesh two = catmullClark(cube, 2, true);
    CHECK(two.f.size() == 96 && two.v.size() == 98 && euler(two) == 2);
    per.clear();
    for (int p : two.parent) ++per[p];
    for (const auto& [p, n] : per) CHECK(n == 16);
    CHECK(volume(two) > 0.3 && volume(two) < 0.45);  // shrinks towards a rounded shape, still facing out
    CHECK(std::abs(subdividedFaceCount(cube, 2, "cc") - 96) < 1e-9);
    // An open grid: with Keep Borders the corners stay; without, they draw in along the border.
    const PolyMesh g = grid(2);
    const PolyMesh kept = catmullClark(g, 1, true), loose = catmullClark(g, 1, false);
    CHECK(close(kept.v[0], ON_3dPoint(0, 0, 0)));
    CHECK(!close(loose.v[0], ON_3dPoint(0, 0, 0)));
    CHECK(close(box(kept).m_min, ON_3dPoint(0, 0, 0)) && close(box(kept).m_max, ON_3dPoint(2, 2, 0)));
    CHECK(nakedCount(kept) == 16);
}

TEST(mesh_nodes_3_loop_doo_sabin_splits)
{
    const PolyMesh cube = unitCube();
    const PolyMesh loop = loopSubdivide(cube, 1, true);  // card 39S: one Catmull-Clark step (24 quads), each two triangles
    CHECK(loop.f.size() == 48 && allSides(loop, 3) && euler(loop) == 2 && nakedCount(loop) == 0);
    CHECK(volume(loop) > 0.3 && volume(loop) < 1.0);
    // Doo-Sabin on a cube: a face for each of the 6 faces, 12 edges and 8 corners; 4 points per face.
    const PolyMesh ds = dooSabin(cube, 1, true);
    CHECK(ds.f.size() == 26 && ds.v.size() == 24 && euler(ds) == 2 && nakedCount(ds) == 0);
    CHECK(volume(ds) > 0.5 && volume(ds) < 1.0);
    // ... on an open grid it keeps its border, or draws in without.
    const PolyMesh g = grid(2);
    const PolyMesh dk = dooSabin(g, 1, true), dl = dooSabin(g, 1, false);
    CHECK(close(box(dk).m_min, ON_3dPoint(0, 0, 0)) && close(box(dk).m_max, ON_3dPoint(2, 2, 0)));
    CHECK(box(dl).m_min.x > 0.1 && box(dl).m_max.x < 1.9);
    for (size_t f = 0; f < dk.f.size(); ++f) CHECK(faceNormalOf(dk, int(f)).z > 0.99);  // every face still faces up
    // Linear splits keep points where they were.
    const PolyMesh qs = quadSplit(cube, 1);
    CHECK(qs.f.size() == 24 && allSides(qs, 4) && std::abs(volume(qs) - 1) < 1e-9);
    const PolyMesh ts = triangleSplit(cube, 1);
    CHECK(ts.f.size() == 48 && allSides(ts, 3) && std::abs(volume(ts) - 1) < 1e-9 && nakedCount(ts) == 0);
    PolyMesh tri;
    tri.v = {ON_3dPoint(0, 0, 0), ON_3dPoint(4, 0, 0), ON_3dPoint(0, 4, 0)};
    tri.f = {{0, 1, 2}};
    CHECK(triangleSplit(tri, 2).f.size() == 16);
    const PolyMesh s1 = sierpinski(tri, 1), s3 = sierpinski(tri, 3);
    CHECK(s1.f.size() == 3 && s1.v.size() == 6 && s3.f.size() == 27);
    double a = 0;
    for (size_t f = 0; f < s1.f.size(); ++f) a += faceAreaOf(s1, int(f));
    CHECK(std::abs(a - 6) < 1e-9);  // three quarters of 8
}

TEST(mesh_nodes_4_dual_frame_thicken_stellate)
{
    const PolyMesh cube = unitCube();
    // The dual of a cube is an octahedron.
    const PolyMesh oct = dualMesh(cube);
    CHECK(oct.v.size() == 6 && oct.f.size() == 8 && allSides(oct, 3) && euler(oct) == 2);
    CHECK(volume(oct) > 0.16 && volume(oct) < 0.17);  // 1/6
    // A grid's dual has only its inner point's face.
    CHECK(dualMesh(grid(2)).f.size() == 1);
    // Frames: by ratio and by width.
    PolyMesh holes;
    const PolyMesh fr = frameFaces(cube, 0.2, true, &holes);
    CHECK(fr.f.size() == 24 && allSides(fr, 4) && holes.f.size() == 6 && nakedCount(fr) == 24);
    const PolyMesh sq = grid(1);
    const PolyMesh fw = frameFaces(sq, 0.1, false, &holes);
    bool inner = false;
    for (const ON_3dPoint& p : fw.v) inner = inner || close(p, ON_3dPoint(0.1, 0.1, 0));
    CHECK(inner && holes.f.size() == 1 && std::abs(faceAreaOf(holes, 0) - 0.64) < 1e-9);
    int clamped = 0;
    frameFaces(sq, 0.9, false, nullptr, &clamped);
    CHECK(clamped == 4);
    // Thicken a single square by 1: a closed unit box, facing out (either way round).
    const PolyMesh slab = thicken(sq, 1, false);
    CHECK(slab.f.size() == 6 && nakedCount(slab) == 0 && std::abs(volume(slab) - 1) < 1e-6);
    CHECK(std::abs(volume(thicken(sq, -1, false)) - 1) < 1e-6);
    const PolyMesh both = thicken(sq, 1, true);
    CHECK(std::abs(box(both).m_min.z + 0.5) < 1e-9 && std::abs(box(both).m_max.z - 0.5) < 1e-9);
    // The framed cube thickened inward: closed, every face facing out.
    const PolyMesh shell = thicken(fr, -0.05, false);
    CHECK(nakedCount(shell) == 0 && shell.f.size() == 24 * 2 + 24 && volume(shell) > 0);
    // Stellate.
    const PolyMesh st = stellate(cube, 1);
    CHECK(st.f.size() == 24 && allSides(st, 3) && std::abs(volume(st) - (1 + 6.0 / 3)) < 1e-6);  // + six pyramids of 1/3
    bool apex = false;
    for (const ON_3dPoint& p : st.v) apex = apex || close(p, ON_3dPoint(0.5, 0.5, 2));
    CHECK(apex);
}

TEST(mesh_nodes_5_offset_weld_flip_quads_smooth)
{
    const PolyMesh cube = unitCube();
    // Offset a flat grid: every point moves up by the distance.
    const PolyMesh up = offsetPoly(grid(2), 0.5);
    for (const ON_3dPoint& p : up.v) CHECK(std::abs(p.z - 0.5) < 1e-9);
    // Join and weld: two squares a hair apart along one edge.
    PolyMesh a = grid(1), b = grid(1);
    for (ON_3dPoint& p : b.v) p.x += 1 + 1e-4;
    const PolyMesh joined = joinPoly({a, b});
    CHECK(joined.v.size() == 8 && joined.f.size() == 2 && nakedCount(joined) == 8);
    const PolyMesh welded = weldPoints(joined, 0.001);
    CHECK(welded.v.size() == 6 && nakedCount(welded) == 6);
    CHECK(weldPoints(joined, 1e-6).v.size() == 8);
    // Flip turns the volume round.
    CHECK(std::abs(volume(flipFaces(cube)) + 1) < 1e-6);
    // Triangulate then quadrangulate a cube gets the six quads back.
    const PolyMesh tri = triangulatePoly(cube);
    CHECK(tri.f.size() == 12 && allSides(tri, 3));
    const PolyMesh quads = quadrangulatePoly(tri, 1);
    CHECK(quads.f.size() == 6 && allSides(quads, 4) && std::abs(volume(quads) - 1) < 1e-6);
    CHECK(quadrangulatePoly(tri, 1).parent.size() == 6);
    // Smooth: a raised middle point of a grid comes down; the border stays.
    PolyMesh g = grid(2);
    g.v[4].z = 1;
    const PolyMesh sm = smoothPoly(g, 1, 1, true);
    CHECK(std::abs(sm.v[4].z) < 1e-9 && close(sm.v[0], ON_3dPoint(0, 0, 0)));
    PolyMesh bent = grid(2);
    bent.v[1].y = 0.5;  // a border point pushed in
    const PolyMesh sl = smoothPoly(bent, 1, 1, false);
    CHECK(std::abs(sl.v[1].y) < 1e-9);  // back on the border line, between its border neighbours
    // Polylines: two squares sharing an edge.
    ON_Polyline p1, p2;
    for (const ON_3dPoint& p : {ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(1, 1, 0), ON_3dPoint(0, 1, 0), ON_3dPoint(0, 0, 0)}) p1.Append(p);
    for (const ON_3dPoint& p : {ON_3dPoint(1, 0, 0), ON_3dPoint(2, 0, 0), ON_3dPoint(2, 1, 0), ON_3dPoint(1, 1, 0)}) p2.Append(p);
    const PolyMesh pl = polyFromPolylines({p1, p2}, 0.001);
    CHECK(pl.v.size() == 6 && pl.f.size() == 2 && nakedCount(pl) == 6);
}

namespace {
Data N(double d) { return {Value::number(d)}; }
Data I(long long i) { return {Value::integer(i)}; }
Data B(bool b) { return {Value::boolean(b)}; }

std::set<std::string>& ranMesh()
{
    static std::set<std::string> s;
    return s;
}

const ON_Mesh* meshAt(const Graph& g, NodeId id, size_t output = 0)
{
    const NodeState* s = g.state(id);
    if (!s || s->outputs.size() <= output || s->outputs[output].empty()) return nullptr;
    const auto* geo = s->outputs[output][0].asGeometry();
    return geo && *geo ? ON_Mesh::Cast(geo->get()) : nullptr;
}
}  // namespace

TEST(mesh_nodes_6_graph_box_cc_frame_thicken_bake)
{
    Document model;
    Graph g;
    Evaluator ev(g);
    EvalContext ctx;
    ctx.model = &model;
    const NodeId bx = g.add("mesh.box"), cc = g.add("mesh.catmull_clark"), fr = g.add("mesh.frame"), th = g.add("mesh.thicken");
    for (const char* k : {"mesh.box", "mesh.catmull_clark", "mesh.frame", "mesh.thicken"}) ranMesh().insert(k);
    CHECK(bx && cc && fr && th);
    g.setValue(cc, "Level", I(2));
    g.setValue(fr, "Width", N(0.25));
    g.setValue(th, "Distance", N(-0.5));
    CHECK(g.connect(bx, "Mesh", cc, "Mesh"));
    CHECK(g.connect(cc, "Mesh", fr, "Mesh"));
    CHECK(g.connect(fr, "Mesh", th, "Mesh"));
    ev.runAll(ctx);
    for (NodeId id : {bx, cc, fr, th}) CHECK(g.state(id)->error.empty());
    const ON_Mesh* box = meshAt(g, bx);
    CHECK(box && box->m_V.Count() == 8 && box->m_F.Count() == 6);
    CHECK(meshAt(g, cc) && meshAt(g, cc)->m_F.Count() == 96);
    CHECK(g.state(cc)->outputs[1].size() == 96);
    CHECK(meshAt(g, fr) && meshAt(g, fr)->m_F.Count() == 96 * 4);
    CHECK(meshAt(g, fr, 1) && meshAt(g, fr, 1)->m_F.Count() == 96);
    const ON_Mesh* solid = meshAt(g, th);
    CHECK(solid && solid->m_F.Count() == 96 * 4 * 2 + 96 * 4);
    CHECK(solid && solid->IsClosed() && meshSignedVolume(*solid) > 0);
    // Level too high is refused before working it out.
    g.setValue(cc, "Level", I(9));
    ev.runAll(ctx);
    CHECK(!g.state(cc)->error.empty());
    g.setValue(cc, "Level", I(2));
    ev.runAll(ctx);
    // Bake: one mesh object.
    const size_t before = model.objects().size();
    CHECK(bake(g, {th}, model).size() == 1 && model.objects().size() == before + 1);
}

TEST(mesh_nodes_7_every_kind)
{
    Document model;
    EvalContext ctx;
    ctx.model = &model;
    auto run = [&](const char* key, std::map<std::string, Data> set, std::function<void(Graph&, NodeId)> wire = nullptr) {
        auto g = std::make_unique<Graph>();
        Evaluator ev(*g);
        const NodeId bx = g->add("mesh.box");
        g->setValue(bx, "X", N(2));
        g->setValue(bx, "X Count", I(2));
        const NodeId id = g->add(key);
        CHECK(id);
        ranMesh().insert(key);
        const NodeKind* k = g->kindOf(id);
        if (k && !k->inputs.empty() && k->inputs[0].name == "Mesh") CHECK(g->connect(bx, "Mesh", id, "Mesh"));
        if (k && !k->inputs.empty() && k->inputs[0].name == "Meshes") CHECK(g->connect(bx, "Mesh", id, "Meshes"));
        for (auto& [n, d] : set) CHECK(g->setValue(id, n, d));
        if (wire) wire(*g, id);
        ev.runAll(ctx);
        const NodeState* s = g->state(id);
        if (s && !s->error.empty()) std::printf("  %s: %s\n", key, s->error.c_str());
        CHECK(s && s->error.empty());
        return std::make_pair(std::move(g), id);
    };
    auto count = [](const std::pair<std::unique_ptr<Graph>, NodeId>& r, size_t o) { return r.first->state(r.second)->outputs[o].size(); };
    auto faces = [](const std::pair<std::unique_ptr<Graph>, NodeId>& r) {
        const ON_Mesh* m = meshAt(*r.first, r.second);
        return m ? polyFromMesh(*m).f.size() : size_t(0);
    };
    // The box: 2 x 1 x 1 faces along X, Y, Z: 10 faces.
    CHECK(faces(run("mesh.loop", {{"Level", I(1)}})) == 2 * (4 * 10));  // card 39S: a Catmull-Clark step, each quad two triangles
    CHECK(faces(run("mesh.doo_sabin", {{"Level", I(1)}, {"Keep Borders", B(false)}})) == 10 + 20 + 12);
    CHECK(faces(run("mesh.quad_split", {})) == 40);
    CHECK(faces(run("mesh.triangle_split", {})) == 80);
    CHECK(faces(run("mesh.sierpinski", {})) == 40);
    CHECK(faces(run("mesh.dual", {})) == 12);
    CHECK(faces(run("mesh.stellate", {{"Height", N(0.5)}})) == 40);
    CHECK(faces(run("mesh.offset", {{"Distance", N(0.1)}})) == 10);
    CHECK(faces(run("mesh.join", {})) == 10);
    CHECK(faces(run("mesh.weld", {})) == 10);
    CHECK(faces(run("mesh.unweld", {{"Angle", N(30)}})) == 10);
    CHECK(faces(run("mesh.flip", {})) == 10);
    CHECK(faces(run("mesh.triangulate", {})) == 20);
    CHECK(faces(run("mesh.quadrangulate", {{"Angle", N(1)}}, [](Graph& g, NodeId id) {
              const NodeId t = g.add("mesh.triangulate");
              CHECK(g.connect(g.links()[0].from, "Mesh", t, "Mesh"));
              CHECK(g.connect(t, "Mesh", id, "Mesh"));
          })) == 10);
    CHECK(faces(run("mesh.smooth", {{"Iterations", I(3)}})) == 10);
    const auto dec = run("mesh.deconstruct", {});
    CHECK(count(dec, 0) == 12 && count(dec, 1) == 10 && count(dec, 2) == 12);
    const auto ed = run("mesh.edges", {});
    CHECK(count(ed, 0) == 20 && count(ed, 1) == 0);
    const auto fp = run("mesh.face_props", {});
    CHECK(count(fp, 0) == 10 && count(fp, 2) == 10);
    double area = 0;
    for (const Value& v : fp.first->state(fp.second)->outputs[2]) area += *v.asNumber();
    CHECK(std::abs(area - 2 * (2 * 10 + 2 * 10 + 10 * 10)) < 1e-6);  // the 2 x 10 x 10 box's surface
    // Deconstruct -> Construct gives the same faces back.
    const auto con = run("mesh.construct", {}, [](Graph& g, NodeId id) {
        const NodeId d = g.add("mesh.deconstruct");
        CHECK(g.connect(g.nodes()[0].id, "Mesh", d, "Mesh"));
        CHECK(g.connect(d, "Vertices", id, "Points"));
        CHECK(g.connect(d, "Faces", id, "Faces"));
    });
    CHECK(faces(con) == 10);
    // Mesh from polylines: the edges of a square from Polyline nodes would do; here a closed polyline given directly.
    const auto fpl = run("mesh.from_polylines", {}, [](Graph& g, NodeId id) {
        ON_Polyline sq;
        for (const ON_3dPoint& p : {ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(1, 1, 0), ON_3dPoint(0, 1, 0), ON_3dPoint(0, 0, 0)}) sq.Append(p);
        Data d{Value::geometry(std::make_shared<ON_PolylineCurve>(sq))};
        CHECK(g.setValue(id, "Polylines", d));
    });
    CHECK(faces(fpl) == 1);
    // Card NODEGAP2: a pyramid: six sides and the hexagon base (one face again once read back as polygons).
    CHECK(faces(run("mesh.pyramid", {{"Sides", I(6)}})) == 6 + 1);
}

// Every Mesh kind ran above, has its sentence, its words, and its category in the library.
TEST(mesh_nodes_z_coverage)
{
    const std::vector<std::string>& w = meshKindWords();
    auto has = [&](const std::string& s) { return std::find(w.begin(), w.end(), s) != w.end(); };
    int kinds = 0;
    for (const NodeKind& k : nodeKinds()) {
        if (k.key.rfind("mesh.", 0) != 0) continue;
        if (meshKindDescription(k.key).empty()) continue;  // batch 24 card M's mesh.* kinds are checked in their own test
        ++kinds;
        CHECK(k.category == "Mesh");
        CHECK(!kindDescription(k.key).empty());
        bool ok = has(k.name) && has(k.category);
        for (const Port& p : k.inputs) ok = ok && has(p.name);
        for (const Port& p : k.outputs) ok = ok && has(p.name);
        if (!ok) std::printf("  missing words for %s\n", k.key.c_str());
        CHECK(ok);
        if (!ranMesh().count(k.key)) std::printf("  not run: %s\n", k.key.c_str());
        CHECK(ranMesh().count(k.key) == 1);
    }
    CHECK(kinds == 25);
    CHECK(std::find(basicCategories().begin(), basicCategories().end(), "Mesh") != basicCategories().end());
}

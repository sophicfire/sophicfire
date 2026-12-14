// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39P (docs/commands/batch39_plan.md): three things met on the user's own graph, Pick from Model (20 curves) ->
// Explode Curve -> MeshFromLines -> Face Frames -> Thicken Mesh. The network is the user's, rebuilt here from its
// coordinates: a hexagon on the ground, a larger tilted hexagon above it joined by uprights and diagonals, and a low
// peak over the top one.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

#include "core/Document.h"
#include "core/MeshFromCurves.h"
#include "core/MeshNets.h"
#include "core/MeshPrimitives.h"
#include "core/ModelCheck.h"
#include "core/PolyMesh.h"
#include "core/nodes/Bake.h"
#include "core/nodes/CommandNodes.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/KindsMesh.h"
#include "testing.h"

using namespace dn;
using namespace dn::nodes;

namespace {

void ensureCommands39p()
{
    static const bool done = [] {
        std::ifstream f(std::string(DNURBS_SOURCE_DIR) + "/registry/commands.json");
        std::stringstream s;
        s << f.rdbuf();
        return registerCommandNodes(readRegistry(s.str())) > 100;
    }();
    CHECK(done);
}

ON_3dPoint P(double x, double y, double z) { return ON_3dPoint(x, y, z); }

// The user's 20 curves: two closed polylines and 18 lines.
std::vector<std::unique_ptr<ON_Curve>> userCurves()
{
    const ON_3dPoint A(6.09569, 12.9857, 27.775);
    const std::vector<ON_3dPoint> bottom = {P(-14.0808, 27.8446, 0), P(-36.0958, 6.38155, 0), P(-7.0886, -20.3465, 0),
                                            P(25.6099, -11.9739, 0), P(34.9174, 12.0922, 0), P(25.156, 27.3672, 0)};
    const std::vector<ON_3dPoint> top = {P(-14.0808, 38.0194, 10.4023), P(-55.4034, 6.38155, 26.1098), P(-7.0886, -20.3465, 22.4975),
                                         P(25.6099, -23.4911, 23.0574), P(49.9742, 12.0922, 24.5574),   P(25.156, 37.049, 26.1098)};
    std::vector<std::unique_ptr<ON_Curve>> out;
    for (const auto* ring : {&bottom, &top}) {
        ON_Polyline pl;
        for (const ON_3dPoint& p : *ring) pl.Append(p);
        pl.Append((*ring)[0]);
        out.push_back(std::make_unique<ON_PolylineCurve>(pl));
    }
    for (const ON_3dPoint& t : top) out.push_back(std::make_unique<ON_LineCurve>(A, t));
    const std::vector<std::pair<ON_3dPoint, ON_3dPoint>> lines = {
        {top[3], bottom[2]}, {top[3], bottom[3]}, {top[4], bottom[4]}, {bottom[3], top[4]}, {top[5], bottom[4]}, {top[5], bottom[5]},
        {top[0], bottom[0]}, {top[1], bottom[1]}, {top[2], bottom[2]}, {top[2], bottom[1]}, {bottom[1], top[0]}, {top[0], bottom[5]}};
    for (const auto& [a, b] : lines) out.push_back(std::make_unique<ON_LineCurve>(a, b));
    return out;
}

// The same as single lines (what Explode Curve gives, flattened).
std::vector<ON_Line> userLines()
{
    std::vector<ON_Line> lines;
    for (const auto& c : userCurves()) {
        ON_Polyline pl;
        if (c->IsPolyline(&pl) >= 2)
            for (int i = 0; i + 1 < pl.Count(); ++i) lines.emplace_back(pl[i], pl[i + 1]);
    }
    return lines;
}

// How many edges have more than two faces, and how many only one.
void edgeUse(const PolyMesh& pm, int& over, int& naked)
{
    const PolyEdges e = polyEdges(pm);
    over = naked = 0;
    for (const auto& fs : e.faces) {
        if (fs.size() > 2) ++over;
        if (fs.size() == 1) ++naked;
    }
}

const ON_Mesh* meshOut(const Graph& g, NodeId id, size_t o = 0)
{
    const NodeState* s = g.state(id);
    if (!s || s->outputs.size() <= o || s->outputs[o].empty()) return nullptr;
    const auto* geo = s->outputs[o][0].asGeometry();
    return geo && *geo ? ON_Mesh::Cast(geo->get()) : nullptr;
}

std::string joined(const std::vector<std::string>& ws)
{
    std::string s;
    for (const std::string& w : ws) s += w + "\n";
    return s;
}

// The Thicken result of the user's graph, checked: closed, outward, manifold, no faces through each other, a wall
// near the distance asked.
void checkSolid(const ON_Mesh& m, double distance, const char* what)
{
    const PolyMesh pm = polyFromMesh(m);
    int over = 0, naked = 0;
    edgeUse(pm, over, naked);
    const double vol = meshSignedVolume(m);
    bool checked = false;
    const auto crossings = meshSelfIntersections(m, 1e-6, 50, &checked);
    auto g = std::make_shared<ON_Mesh>(m);
    const WallResult wall = thinnestWall(g, distance * 0.5);
    std::printf("  39P %s: %d faces, naked %d, over two %d, volume %.1f, crossings %zu, thinnest %.3f (thinner than half: %.1f%%), mean %.3f\n", what,
                m.m_F.Count(), naked, over, vol, crossings.size(), wall.thinnest, wall.thinShare * 100, wall.mean);
    CHECK(naked == 0 && over == 0);
    CHECK(vol > 0);
    CHECK(checked && crossings.empty());
    // The thinnest rays are at the sharp edges where the walls along the open ground ring meet slanting bars (a ray
    // from near such an edge leaves through the other face soon); the walls themselves are about the distance.
    CHECK(wall.measured && wall.thinnest > 0.08 * distance && wall.thinShare < 0.02);
    CHECK(wall.mean > 0.8 * distance && wall.mean < 1.6 * distance);
}

// Thicken as it was before card 39P, for the record of what went wrong: the offset copy along the points' normals, the
// mesh turned back, walls along open edges; faces turned only for a negative distance.
PolyMesh thickenBefore(const PolyMesh& pm, double distance)
{
    const PolyMesh up = offsetPoly(pm, distance);
    const size_t nv = pm.v.size();
    PolyMesh out;
    out.v = up.v;
    out.v.insert(out.v.end(), pm.v.begin(), pm.v.end());
    for (const auto& f : pm.f) out.f.push_back(f);
    for (const auto& f : pm.f) {
        std::vector<int> r;
        for (auto it = f.rbegin(); it != f.rend(); ++it) r.push_back(int(nv) + *it);
        out.f.push_back(r);
    }
    const PolyEdges e = polyEdges(pm);
    for (size_t i = 0; i < e.ends.size(); ++i) {
        if (e.faces[i].size() != 1) continue;
        const auto& f = pm.f[size_t(e.faces[i][0])];
        int a = e.ends[i].first, b = e.ends[i].second;
        const auto at = std::find(f.begin(), f.end(), a);
        if (f[size_t((at - f.begin() + 1)) % f.size()] != b) std::swap(a, b);
        out.f.push_back({b, a, int(nv) + a, int(nv) + b});
    }
    out.resetParents();
    return out;
}

}  // namespace

// Item 3, the source: MeshFromLines on the user's 30 lines made 18 triangles and one quad lying over four of them (the
// quad round one corner of the top ring, through the peak, two ring corners and a ground corner), so four edges had
// three faces. A quad whose edges already have two faces each is not a face.
TEST(node_fixes_39p_1_mesh_from_lines_no_quad_over_triangles)
{
    const std::vector<ON_Line> lines = userLines();
    CHECK(lines.size() == 30);
    const LinesMesh r = meshFromLines(lines, ON_3dVector::ZAxis, 0.001);
    CHECK(r.triangles == 18 && r.quads == 0 && r.unused == 0);
    const PolyMesh pm = polyFromMesh(r.mesh);
    int over = 0, naked = 0;
    edgeUse(pm, over, naked);
    CHECK(over == 0 && naked == 6);  // open along the ground ring only
    // The node's own Mesh from Lines (loops turning right) on the same lines.
    const LineMeshResult n = dn::meshFromLines(lines, 0.001, 6);
    edgeUse(n.mesh, over, naked);
    CHECK(over == 0);
    // A square pyramid's base still is a face (its edges have one triangle each).
    std::vector<ON_Line> pyr = {ON_Line(P(0, 0, 0), P(1, 0, 0)), ON_Line(P(1, 0, 0), P(1, 1, 0)), ON_Line(P(1, 1, 0), P(0, 1, 0)),
                                ON_Line(P(0, 1, 0), P(0, 0, 0))};
    for (const ON_3dPoint& c : {P(0, 0, 0), P(1, 0, 0), P(1, 1, 0), P(0, 1, 0)}) pyr.emplace_back(c, P(0.5, 0.5, 1));
    const LinesMesh py = meshFromLines(pyr, ON_3dVector::ZAxis, 1e-6);
    CHECK(py.triangles == 4 && py.quads == 1 && py.mesh.IsClosed());
}

// Item 3: Face Frames (2.8, not by ratio) then Thicken Mesh (1.71, one side) on that mesh: a closed solid facing out,
// with no faces through each other at the folds, its walls about the distance.
TEST(node_fixes_39p_2_frames_thicken_solid)
{
    const LinesMesh r = meshFromLines(userLines(), ON_3dVector::ZAxis, 0.001);
    const PolyMesh frames = frameFaces(polyFromMesh(r.mesh), 2.8, false);
    for (bool flip : {false, true}) {  // the faces either way round give the same solid
        const PolyMesh in = flip ? flipFaces(frames) : frames;
        checkSolid(meshFromPoly(thicken(in, std::vector<double>{1.71}, false)), 1.71, flip ? "flipped" : "as made");
    }
    checkSolid(meshFromPoly(thicken(frames, std::vector<double>{-1.71}, false)), 1.71, "inward");
    checkSolid(meshFromPoly(thicken(frames, std::vector<double>{1.71}, true)), 1.71, "both sides");
}

// Items 1 and 3 through the nodes, as the user wired them: Pick from Model -> Explode Curve -> MeshFromLines (command
// node) -> Face Frames -> Thicken Mesh.
TEST(node_fixes_39p_3_user_graph)
{
    ensureCommands39p();
    Document model;
    std::vector<std::string> refs;
    for (const auto& c : userCurves()) {
        const ObjectId id = model.add(*c);
        char uuid[64];
        ON_UuidToString(model.find(id)->uuid, uuid);
        refs.push_back(uuid);
    }
    Graph g;
    Evaluator ev(g);
    EvalContext ctx;
    ctx.model = &model;
    const NodeId pick = g.add("model.pick"), ex = g.add("curve.explode"), mfl = g.add("cmd:mesh.mesh_from_lines"), fr = g.add("mesh.frame"),
                 th = g.add("mesh.thicken");
    CHECK(pick && ex && mfl && fr && th);
    g.setRefs(pick, refs);
    g.setValue(fr, "Width", {Value::number(2.8)});
    g.setValue(fr, "By Ratio", {Value::boolean(false)});
    g.setValue(th, "Distance", {Value::number(1.71)});
    g.setValue(th, "Both Sides", {Value::boolean(false)});
    CHECK(g.connect(pick, "Geometry", ex, "Curve"));
    CHECK(g.connect(ex, "Segments", mfl, "Geometry"));
    CHECK(g.connect(mfl, "Result", fr, "Mesh"));
    CHECK(g.connect(fr, "Mesh", th, "Mesh"));
    g.modelChanged(model);
    ev.runAll(ctx);
    // Item 1: 20 branches, a run each, every one fails: the error says to Flatten.
    const std::string err = g.state(mfl)->error;
    std::printf("  39P branched: %s\n", err.c_str());
    CHECK(err.find("20 branches") != std::string::npos && err.find("Flatten Geometry") != std::string::npos);
    // Flattened: one run, one mesh.
    CHECK(g.setModifiers(mfl, false, "Geometry", ModFlatten));
    ev.runAll(ctx);
    CHECK(g.state(mfl)->error.empty());
    const ON_Mesh* m = meshOut(g, mfl);
    CHECK(m && m->m_F.Count() == 18 && m->QuadCount() == 0);
    CHECK(g.state(fr)->error.empty() && g.state(th)->error.empty());
    std::printf("  39P thicken warnings: %s\n", joined(g.state(th)->warnings).c_str());
    const ON_Mesh* solid = meshOut(g, th);
    CHECK(solid != nullptr);
    if (solid) checkSolid(*solid, 1.71, "graph");
}

// What the user's result had, rebuilt: the quad MeshFromLines used to add over four triangles (A, T0, B1, T2 round the
// top ring's corner T1) gives four edges of three faces; framed and thickened as before, eight such edges in the solid.
TEST(node_fixes_39p_4_before)
{
    const LinesMesh r = meshFromLines(userLines(), ON_3dVector::ZAxis, 0.001);
    PolyMesh pm = polyFromMesh(r.mesh);
    auto at = [&](const ON_3dPoint& p) {
        for (size_t v = 0; v < pm.v.size(); ++v)
            if (pm.v[v].DistanceTo(p) < 1e-6) return int(v);
        return -1;
    };
    const int a = at(P(6.09569, 12.9857, 27.775)), t0 = at(P(-14.0808, 38.0194, 10.4023)), b1 = at(P(-36.0958, 6.38155, 0)),
              t2 = at(P(-7.0886, -20.3465, 22.4975));
    CHECK(a >= 0 && t0 >= 0 && b1 >= 0 && t2 >= 0);
    pm.f.push_back({t2, b1, t0, a});
    pm.resetParents();
    int over = 0, naked = 0;
    edgeUse(pm, over, naked);
    CHECK(over == 4);
    const PolyMesh frames = frameFaces(pm, 2.8, false);
    for (bool flip : {false, true}) {
        const ON_Mesh before = meshFromPoly(thickenBefore(flip ? flipFaces(frames) : frames, 1.71));
        edgeUse(polyFromMesh(before), over, naked);
        bool checked = false;
        const size_t crossings = meshSelfIntersections(before, 1e-6, 100, &checked).size();
        std::printf("  39P before (%s): %d faces, over two %d, volume %.1f, crossings %zu\n", flip ? "flipped" : "as made", before.m_F.Count(), over,
                    meshSignedVolume(before), crossings);
        CHECK(over == 8);
        // Now: warned about, and facing out.
        ThickenReport rep;
        const ON_Mesh now = meshFromPoly(thicken(flip ? flipFaces(frames) : frames, std::vector<double>{1.71}, false, &rep));
        CHECK(rep.nonManifold == 4 && meshSignedVolume(now) > 0);
    }
    // Faces that disagree with their neighbours (the cap round the peak turned, as making faces agree across edges of
    // three faces can leave them): the points where they meet get normals that nearly cancel.
    PolyMesh mixed = pm;
    for (auto& f : mixed.f)
        if (f.size() == 3 && std::find(f.begin(), f.end(), a) != f.end()) std::reverse(f.begin(), f.end());
    const PolyMesh mixedFrames = frameFaces(mixed, 2.8, false);
    const ON_Mesh before = meshFromPoly(thickenBefore(mixedFrames, 1.71));
    auto g = std::make_shared<ON_Mesh>(before);
    std::printf("  39P before (mixed): volume %.1f, thinnest %.4f\n", meshSignedVolume(before), thinnestWall(g, 0.85).thinnest);
    ThickenReport rep;
    const ON_Mesh now = meshFromPoly(thicken(mixedFrames, std::vector<double>{1.71}, false, &rep));
    std::printf("  39P now (mixed): volume %.1f, turned %d\n", meshSignedVolume(now), rep.turned);
    CHECK(rep.turned > 0 && meshSignedVolume(now) > 0);
}

// Item 2: Face Frames' Openings (the faces of the holes) were drawn with the frames in one colour and filled them; Even
// Triangles' Dual lay over its triangles. Such outputs are set aside: not previewed nor baked with the node, still given
// downstream and baked when chosen by name.
TEST(node_fixes_39p_5_aside_outputs)
{
    Document model;
    Graph g;
    Evaluator ev(g);
    EvalContext ctx;
    ctx.model = &model;
    const NodeId bx = g.add("mesh.box"), fr = g.add("mesh.frame");
    CHECK(g.connect(bx, "Mesh", fr, "Mesh"));
    ev.runAll(ctx);
    CHECK(g.state(fr)->error.empty() && g.state(fr)->outputs[1].size() == 1);
    const auto shown = g.geometryOf(fr);
    CHECK(shown.size() == 1 && ON_Mesh::Cast(shown[0].get()) && ON_Mesh::Cast(shown[0].get())->m_F.Count() == 24);
    CHECK(bake(g, {fr}, model).size() == 1);
    CHECK(bake(g, {fr}, model, "Openings").size() == 1);
    const NodeKind* k = findKind("mesh.tri_remesh");
    CHECK(k && k->outputs.size() == 2 && !k->outputs[0].aside && k->outputs[1].aside);
}

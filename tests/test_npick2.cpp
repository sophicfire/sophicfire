// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card NPICK-2 (docs/commands/node_point_pick.md): even triangles on flat faces from Mesh, the subdivision nodes on flat
// meshes, Pick Points merging coincident candidates (lines from Mesh Edges), Pick Points fed through Cull Duplicates.
// `./dnurbs_tests npick2`. With NPICK2_3DM=<file> (the user's star, not in the repository) it also prints the numbers for
// the user's shape.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <set>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/FlatMeshRefine.h"
#include "core/Meshing.h"
#include "core/PolyMesh.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/PointPick.h"
#include "testing.h"

using namespace dn;
using namespace dn::nodes;
namespace pk = dn::nodes::pick;

namespace {

std::unique_ptr<ON_Brep> starBrep(int points = 5, double inner = 22, double outer = 60)
{
    ON_Polyline star;
    for (int k = 0; k <= 2 * points; ++k) {
        const double a = ON_PI * 2 * (k % (2 * points)) / (2 * points), r = k % 2 ? inner : outer;
        star.Append(ON_3dPoint(r * std::cos(a), r * std::sin(a), 0));
    }
    ON_PolylineCurve outline(star);
    return std::unique_ptr<ON_Brep>(ON_BrepTrimmedPlane(ON_Plane::World_xy, outline));
}

// An X: two crossing bars 100 long, 16 wide (the kind of flat cross the user meshed).
std::unique_ptr<ON_Brep> crossBrep()
{
    const double a = 50, w = 8;
    ON_Polyline x;
    for (const ON_3dPoint& p : {ON_3dPoint(-w, -a, 0), ON_3dPoint(w, -a, 0), ON_3dPoint(w, -w, 0), ON_3dPoint(a, -w, 0), ON_3dPoint(a, w, 0), ON_3dPoint(w, w, 0),
                                ON_3dPoint(w, a, 0), ON_3dPoint(-w, a, 0), ON_3dPoint(-w, w, 0), ON_3dPoint(-a, w, 0), ON_3dPoint(-a, -w, 0), ON_3dPoint(-w, -w, 0),
                                ON_3dPoint(-w, -a, 0)})
        x.Append(p);
    ON_PolylineCurve outline(x);
    return std::unique_ptr<ON_Brep>(ON_BrepTrimmedPlane(ON_Plane::World_xy, outline));
}

// The Mesh command's mesh of a brep (as the Mesh node gives it), with `options` typed before Enter.
ON_Mesh meshByCommand(const ON_Brep& b, const std::vector<std::string>& options = {})
{
    Document doc;
    CommandRunner run(doc);
    const ObjectId id = doc.add(b);
    doc.setSelection({id});
    run.typed("Mesh");
    for (const auto& o : options) run.typed(o);
    run.typed("");
    for (const Object& o : doc.objects())
        if (const auto* m = ON_Mesh::Cast(o.geometry.get())) return *m;
    return {};
}

std::vector<std::array<int, 3>> trianglesOf(const PolyMesh& pm)
{
    std::vector<std::array<int, 3>> t;
    for (const auto& f : pm.f) {
        if (f.size() == 3) t.push_back({f[0], f[1], f[2]});
        else if (f.size() == 4) {
            t.push_back({f[0], f[1], f[2]});
            t.push_back({f[0], f[2], f[3]});
        }
    }
    return t;
}

TriangleQuality qualityOf(const PolyMesh& pm) { return triangleQuality(pm.v, trianglesOf(pm)); }

// Each border point lies on the outline polygon (within `tol`), and every outline corner is a point of the mesh.
bool keepsOutline(const PolyMesh& pm, const ON_Polyline& outline, double tol)
{
    const PolyEdges e = polyEdges(pm);
    const std::vector<bool> border = borderPoints(pm, e);
    for (size_t v = 0; v < pm.v.size(); ++v) {
        if (!border[v]) continue;
        double best = 1e300;
        for (int k = 0; k + 1 < outline.Count(); ++k) {
            const ON_Line l(outline[k], outline[k + 1]);
            double t = 0;
            l.ClosestPointTo(pm.v[v], &t);
            best = std::min(best, l.PointAt(std::clamp(t, 0.0, 1.0)).DistanceTo(pm.v[v]));
        }
        if (best > tol) return false;
    }
    for (int k = 0; k + 1 < outline.Count(); ++k) {
        bool has = false;
        for (const auto& p : pm.v) has = has || p.DistanceTo(outline[k]) <= tol;
        if (!has) return false;
    }
    return true;
}

ON_Polyline outlineOf(const ON_Brep& b)
{
    ON_Polyline pl;
    const ON_BrepLoop* loop = b.m_F[0].OuterLoop();
    for (int i = 0; loop && i < loop->TrimCount(); ++i) {
        const ON_BrepTrim* t = loop->Trim(i);
        if (t && t->Edge()) pl.Append(t->m_bRev3d ? t->Edge()->PointAtEnd() : t->Edge()->PointAtStart());
    }
    if (pl.Count()) pl.Append(pl[0]);
    return pl;
}

double area(const PolyMesh& pm)
{
    double a = 0;
    for (const auto& t : trianglesOf(pm)) a += 0.5 * ON_CrossProduct(pm.v[size_t(t[1])] - pm.v[size_t(t[0])], pm.v[size_t(t[2])] - pm.v[size_t(t[0])]).Length();
    return a;
}

void print(const char* what, const TriangleQuality& q)
{
    std::printf("  %-34s %6d tri  min %5.1f°  mean-min %5.1f°  edge spread %.2f  max/min %.1f\n", what, q.triangles, q.minAngle, q.meanMinAngle, q.edgeSpread,
                q.edgeMaxOverMin);
}

void run(Graph& g)
{
    static dn::Document model;
    EvalContext ctx;
    ctx.model = &model;
    Evaluator ev(g);
    ev.runAll(ctx);
}

Data meshData(const ON_Mesh& m) { return {Value::geometry(std::shared_ptr<const ON_Geometry>(new ON_Mesh(m)))}; }

}  // namespace

// Mesh on a flat star and a flat cross: even, near-equilateral triangles (none under 28 degrees where the outline allows,
// edges of about one length), the outline kept, the area the face's; EvenFlat=No gives the outline's fan as before.
TEST(npick2_mesh_flat_even)
{
    struct Shape {
        const char* name;
        std::unique_ptr<ON_Brep> b;
        double minAngle;
    };
    std::vector<Shape> shapes;
    shapes.push_back({"star", starBrep(), 25});  // tips of 34 degrees: the triangles next to them a little less even
    shapes.push_back({"cross", crossBrep(), 28});
    for (const Shape& s : shapes) {
        CHECK(s.b != nullptr);
        if (!s.b) continue;
        const ON_Mesh fan = meshByCommand(*s.b, {"EvenFlat=No"});
        const ON_Mesh even = meshByCommand(*s.b);
        const PolyMesh pf = polyFromMesh(fan), pe = polyFromMesh(even);
        const TriangleQuality qf = qualityOf(pf), qe = qualityOf(pe);
        std::printf("  npick2 %s\n", s.name);
        print("Mesh EvenFlat=No (outline only)", qf);
        print("Mesh (even)", qe);
        CHECK(pf.f.size() == size_t(outlineOf(*s.b).Count() - 1 - 2));  // the outline's points only: n - 2 triangles
        CHECK(qe.minAngle >= s.minAngle);
        CHECK(qe.meanMinAngle >= 45);
        CHECK(qe.edgeSpread < 0.25);
        CHECK(qe.triangles > 100 && qe.triangles < 2000);
        CHECK(keepsOutline(pe, outlineOf(*s.b), 1e-6));
        CHECK(std::fabs(area(pe) - area(pf)) < 1e-6 * area(pf));
        // Every triangle faces up, as the face does.
        bool up = true;
        for (const auto& t : trianglesOf(pe)) up = up && ON_CrossProduct(pe.v[size_t(t[1])] - pe.v[size_t(t[0])], pe.v[size_t(t[2])] - pe.v[size_t(t[0])]).z > 0;
        CHECK(up);
    }
    // Max Edge given: triangles of that side.
    const auto star = starBrep();
    const PolyMesh fine = polyFromMesh(meshByCommand(*star, {"MaxEdge", "4"}));
    const TriangleQuality qfine = qualityOf(fine);
    print("Mesh MaxEdge=4", qfine);
    CHECK(qfine.minAngle >= 25 && qfine.edgeMean < 4.4 && qfine.edgeMean > 2.5);
}

// Solids stay closed with even flat faces; a box (faces already well shaped: two right triangles each) is left as it was,
// 12 triangles.
TEST(npick2_even_mesh_closed)
{
    ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0), ON_3dPoint(10, 10, 0), ON_3dPoint(0, 10, 0),
                       ON_3dPoint(0, 0, 10), ON_3dPoint(10, 0, 10), ON_3dPoint(10, 10, 10), ON_3dPoint(0, 10, 10)};
    std::unique_ptr<ON_Brep> box(ON_BrepBox(c));
    CHECK(box != nullptr);
    if (box) {
        const ON_Mesh m = meshByCommand(*box);
        std::printf("  box: %d faces, closed %d\n", m.FaceCount(), int(m.IsClosed()));
        CHECK(m.FaceCount() == 12 && m.IsClosed());
    }
    ON_Polyline star;
    for (int k = 0; k <= 10; ++k) {
        const double a = ON_PI * 2 * (k % 10) / 10, r = k % 2 ? 22 : 60;
        star.Append(ON_3dPoint(r * std::cos(a), r * std::sin(a), 0));
    }
    ON_Extrusion prism;
    CHECK(prism.SetOuterProfile(new ON_PolylineCurve(star), true) && prism.SetPathAndUp(ON_3dPoint(0, 0, 0), ON_3dPoint(0, 0, 20), ON_3dVector(0, 1, 0)));
    std::unique_ptr<ON_Brep> solid(prism.BrepForm());
    CHECK(solid != nullptr);
    if (solid) {
        const ON_Mesh m = meshByCommand(*solid);
        const TriangleQuality q = triangleQuality(m);
        std::printf("  star prism: %d faces, closed %d\n", m.FaceCount(), int(m.IsClosed()));
        print("star prism (even)", q);
        CHECK(m.IsClosed() && m.FaceCount() > 100);
        CHECK(q.minAngle >= 20);
    }
}

// The subdivision nodes on the even mesh: face counts as each scheme gives them, the outline kept (Keep Borders), the
// triangles still well shaped. On the old fan, Loop and Triangle Split first make it Delaunay (it has no inner points to
// even out).
TEST(npick2_subdivision_on_flat_meshes)
{
    const auto star = starBrep();
    const ON_Polyline outline = outlineOf(*star);
    const ON_Mesh even = meshByCommand(*star), fan = meshByCommand(*star, {"EvenFlat=No"});
    const size_t F = polyFromMesh(even).f.size(), Ffan = polyFromMesh(fan).f.size();
    struct Case {
        const char* kind;
        int level;
        size_t faces;
    };
    for (const Case& c : {Case{"mesh.loop", 1, 4 * F}, Case{"mesh.loop", 2, 16 * F}, Case{"mesh.triangle_split", 2, 16 * F}, Case{"mesh.catmull_clark", 1, 3 * F},
                          Case{"mesh.doo_sabin", 1, 0}}) {
        for (int which = 0; which < 2; ++which) {
            Graph g;
            const NodeId src = g.add("geometry"), sub = g.add(c.kind);
            g.setValue(src, "Geometry", meshData(which ? fan : even));
            g.setValue(sub, "Level", {Value::integer(c.level)});
            CHECK(g.connect(src, "Geometry", sub, "Mesh"));
            run(g);
            const NodeState* s = g.state(sub);
            CHECK(s && s->error.empty() && !s->outputs[0].empty());
            if (!s || s->outputs[0].empty()) continue;
            const PolyMesh r = polyFromMesh(*ON_Mesh::Cast(s->outputs[0][0].asGeometry()->get()));
            const TriangleQuality q = qualityOf(r);
            char what[96];
            std::snprintf(what, sizeof what, "%s L%d on %s", c.kind + 5, c.level, which ? "fan" : "even");
            print(what, q);
            const size_t base = which ? Ffan : F;
            if (c.faces) CHECK(r.f.size() == c.faces / F * base);
            CHECK(keepsOutline(r, outline, 1e-6));
            if (!which && std::string(c.kind) != "mesh.doo_sabin") CHECK(q.minAngle >= 12 && q.meanMinAngle >= 28);  // quads counted as two triangles
        }
    }
}

// relaxFlatTriangles: a flat mesh's badly placed inner point moved to even it out, the border never moved; a bent mesh
// untouched.
TEST(npick2_relax_flat_triangles)
{
    PolyMesh pm;
    pm.v = {ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0), ON_3dPoint(10, 10, 0), ON_3dPoint(0, 10, 0), ON_3dPoint(9, 9, 0)};
    pm.f = {{0, 1, 4}, {1, 2, 4}, {2, 3, 4}, {3, 0, 4}};
    pm.resetParents();
    const double before = qualityOf(pm).minAngle;
    CHECK(relaxFlatTriangles(pm) > 0);
    CHECK(qualityOf(pm).minAngle > before + 20);
    CHECK(pm.v[4].DistanceTo(ON_3dPoint(5, 5, 0)) < 0.5 && pm.v[0].DistanceTo(ON_3dPoint(0, 0, 0)) == 0);
    PolyMesh bent = pm;
    bent.v[4] = ON_3dPoint(9, 9, 3);
    const ON_3dPoint was = bent.v[4];
    relaxFlatTriangles(bent);
    CHECK(bent.v[4].DistanceTo(was) == 0);
}

// Card NPICK-2, A5: lines meeting at points (as Mesh Edges gives them) offer each place once; a box over all of them picks
// each once; Indices count in the merged list; Merge Coincident off offers every line's ends.
TEST(npick2_pick_merges_coincident)
{
    // A mesh of 2 triangles -> Mesh Edges (5 lines, 4 places) -> Pick Points.
    ON_Mesh m(2, 4, false, false);
    m.SetVertex(0, ON_3dPoint(0, 0, 0));
    m.SetVertex(1, ON_3dPoint(10, 0, 0));
    m.SetVertex(2, ON_3dPoint(10, 10, 0));
    m.SetVertex(3, ON_3dPoint(0, 10, 0));
    m.SetTriangle(0, 0, 1, 2);
    m.SetTriangle(1, 0, 2, 3);
    Graph g;
    const NodeId src = g.add("geometry"), edges = g.add("mesh.edges"), pick = g.add(pk::kPickKind);
    g.setValue(src, "Geometry", meshData(m));
    CHECK(g.connect(src, "Geometry", edges, "Mesh") && g.connect(edges, "Edges", pick, pk::kInput));
    run(g);
    CHECK(g.state(edges)->outputs[0].size() == 5);  // each edge once (B4: no duplicate lines)
    const Tree in = g.inputTree(pick, pk::kInput);
    const double tol = pk::mergeDistance(g, pick, 0.001);
    CHECK(std::fabs(tol - 0.001) < 1e-12);
    CHECK(pk::candidates(in).size() == 10 && pk::candidates(in, tol).size() == 4);
    const auto project = [](const ON_3dPoint& p) { return ON_2dPoint(100 + 10 * p.x, 200 - 10 * p.y); };
    const auto boxed = pk::picksInRect(in, project, ON_2dPoint(0, 0), ON_2dPoint(400, 400), tol);
    CHECK(boxed.size() == 4);
    g.setProp(pick, pk::kPicksProp, pk::writePicks(boxed));
    run(g);
    const NodeState* s = g.state(pick);
    CHECK(s->outputs[0].size() == 4 && s->outputs[2].size() == 4);
    for (size_t i = 0; i < s->outputs[2].size(); ++i) CHECK(*s->outputs[2][i].asInteger() == (long long)i);
    // Off: every line's two ends.
    g.setValue(pick, pk::kMergeInput, {Value::boolean(false)});
    CHECK(pk::mergeDistance(g, pick, 0.001) == 0);
    CHECK(pk::picksInRect(in, project, ON_2dPoint(0, 0), ON_2dPoint(400, 400), 0).size() == 10);
    // A pick on a merged-away candidate (line 2's start, the same place as line 0's start) is the first one's.
    std::vector<pk::Pick> one{pk::pickOf(pk::candidates(in)[4])};
    const pk::Resolved r = pk::resolve(one, in, tol);
    CHECK(r.points.size() == 1 && r.indices.size() == 1 && r.indices[0] >= 0 && r.indices[0] < 4);
}

// A6: Pick Points fed by Cull Duplicates fed by points (and by another Pick Points' points) has candidates.
TEST(npick2_pick_after_cull_duplicates)
{
    Graph g;
    const NodeId src = g.add("geometry"), cull = g.add("pt.cull.dup"), pick = g.add(pk::kPickKind), first = g.add(pk::kPickKind), pick2 = g.add(pk::kPickKind);
    Data pts;
    for (const ON_3dPoint& p : {ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(0, 0, 0), ON_3dPoint(2, 0, 0)}) pts.push_back(Value::point(p));
    g.setValue(src, "Geometry", pts);
    CHECK(g.connect(src, "Geometry", cull, "Points") && g.connect(cull, "Points", pick, pk::kInput));
    CHECK(g.connect(src, "Geometry", first, pk::kInput) && g.connect(first, "Rest", pick2, pk::kInput));
    run(g);
    const Tree in = g.inputTree(pick, pk::kInput);
    CHECK(pk::candidates(in, 0.001).size() == 3);
    g.setProp(pick, pk::kPicksProp, pk::writePicks(pk::picksFromIndices(in, {2}, nullptr, 0.001)));
    run(g);
    CHECK(g.state(pick)->outputs[0].size() == 1 && g.state(pick)->outputs[0][0].asPoint()->DistanceTo(ON_3dPoint(2, 0, 0)) < 1e-9);
    // Nothing picked on the first: all its points are its Rest, which the second picks from (the doubled one once).
    CHECK(pk::candidates(g.inputTree(pick2, pk::kInput), 0.001).size() == 3);
}

// The numbers for the user's own shape (NPICK2_3DM=<their .3dm>): Mesh, then each subdivision node as in their graph.
TEST(npick2_user_shape_numbers)
{
    const char* path = std::getenv("NPICK2_3DM");
    if (!path || !*path) return;
    ONX_Model model;
    CHECK(model.Read(path));
    const ON_Brep* brep = nullptr;
    ONX_ModelComponentIterator it(model, ON_ModelComponent::Type::ModelGeometry);
    for (const ON_ModelComponent* c = it.FirstComponent(); c && !brep; c = it.NextComponent())
        if (const auto* mg = ON_ModelGeometryComponent::Cast(c)) brep = ON_Brep::Cast(mg->Geometry(nullptr));
    CHECK(brep != nullptr);
    if (!brep) return;
    const ON_BoundingBox bb = brep->BoundingBox();
    std::printf("  user shape: %d faces, %d edges, box %.3g x %.3g x %.3g\n", brep->m_F.Count(), brep->m_E.Count(), bb.Diagonal().x, bb.Diagonal().y, bb.Diagonal().z);
    for (int which = 0; which < 2; ++which) {
        const ON_Mesh mesh = meshByCommand(*brep, which ? std::vector<std::string>{} : std::vector<std::string>{"EvenFlat=No"});
        const PolyMesh pm = polyFromMesh(mesh);
        // B4: Mesh Edges' lines, and whether any comes twice.
        std::set<std::pair<std::array<long long, 3>, std::array<long long, 3>>> seen;
        int twice = 0;
        auto q = [](const ON_3dPoint& p) { return std::array<long long, 3>{std::llround(p.x * 1e6), std::llround(p.y * 1e6), std::llround(p.z * 1e6)}; };
        for (const auto& [a, b] : polyEdges(pm).ends) {
            auto ka = q(pm.v[size_t(a)]), kb = q(pm.v[size_t(b)]);
            if (kb < ka) std::swap(ka, kb);
            if (!seen.insert({ka, kb}).second) ++twice;
        }
        std::printf("  %s: mesh %d vertices (%zu welded), %zu edges, %d edges twice\n", which ? "EVEN" : "BEFORE", mesh.VertexCount(), pm.v.size(),
                    polyEdges(pm).ends.size(), twice);
        CHECK(twice == 0);
        print(which ? "Mesh (even)" : "Mesh EvenFlat=No", qualityOf(pm));
        for (const char* kind : {"mesh.loop", "mesh.catmull_clark", "mesh.doo_sabin", "mesh.triangle_split"}) {
            Graph g;
            const NodeId src = g.add("geometry"), sub = g.add(kind);
            g.setValue(src, "Geometry", meshData(mesh));
            if (std::string(kind) != "mesh.loop" && std::string(kind) != "mesh.doo_sabin") g.setValue(sub, "Level", {Value::integer(3)});
            g.connect(src, "Geometry", sub, "Mesh");
            run(g);
            const NodeState* s = g.state(sub);
            if (!s || s->outputs[0].empty()) continue;
            const PolyMesh r = polyFromMesh(*ON_Mesh::Cast(s->outputs[0][0].asGeometry()->get()));
            char what[64];
            std::snprintf(what, sizeof what, "  %s", kind + 5);
            print(what, qualityOf(r));
        }
    }
}

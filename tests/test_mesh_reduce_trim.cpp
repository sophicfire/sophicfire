// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ReduceMesh, QuadrangulateMesh, RebuildMesh, MeshToNURB, ExtractMeshPart, MeshSplit, MeshTrim, ExtractMeshEdges,
// PolygonCount and the CollapseMeshFaces commands (docs/commands/mesh_reduce_trim.md, section 5).
#include <random>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <string>

#include "core/CommandRunner.h"
#include "core/Measure.h"
#include "core/MeshBoolean.h"
#include "core/MeshPrimitives.h"
#include "core/MeshReduce.h"
#include "core/MeshWeld.h"
#include "core/SubD.h"
#include "core/commands/MeshReduceCommands.h"
#include "core/QuadRemesh.h"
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
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        dn::ReduceMeshCommand::remembered() = {};
        dn::MeshToolCommand::remembered() = {};
    }
    void type(std::initializer_list<const char*> words)
    {
        for (const char* w : words) run.typed(w);
    }
    const ON_Mesh* mesh(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
    }
    std::vector<const ON_Mesh*> meshes() const
    {
        std::vector<const ON_Mesh*> out;
        for (const dn::Object& o : doc.objects())
            if (const auto* m = ON_Mesh::Cast(o.geometry.get())) out.push_back(m);
        return out;
    }
};

std::unique_ptr<ON_Mesh> sphere(double r, int vertical, int around)
{
    return dn::meshEllipsoid(ON_xy_plane, r, r, r, vertical, around);
}

std::unique_ptr<ON_Mesh> box(double s, int n)
{
    std::array<ON_3dPoint, 8> c = {P(0, 0, 0), P(s, 0, 0), P(s, s, 0), P(0, s, 0), P(0, 0, s), P(s, 0, s), P(s, s, s), P(0, s, s)};
    return dn::meshBox(c, n, n, n);
}

// A flat w x h grid of n x n quads, each cut into two triangles.
ON_Mesh triangulatedPlane(double w, double h, int n)
{
    auto quads = dn::meshPlane({P(0, 0), P(w, 0), P(w, h), P(0, h)}, n, n);
    ON_Mesh m;
    for (int i = 0; i < quads->m_V.Count(); ++i) m.SetVertex(i, ON_3dPoint(quads->m_V[i]));
    int f = 0;
    for (int q = 0; q < quads->m_F.Count(); ++q) {
        const ON_MeshFace& F = quads->m_F[q];
        m.SetTriangle(f++, F.vi[0], F.vi[1], F.vi[2]);
        m.SetTriangle(f++, F.vi[0], F.vi[2], F.vi[3]);
    }
    m.ComputeFaceNormals();
    m.ComputeVertexNormals();
    return m;
}

}  // namespace

TEST(mesh_reduce_1_sphere_to_ten_percent)
{
    Session s;
    auto ball = sphere(10, 100, 200);  // 20,000 faces
    CHECK(ball && ball->FaceCount() == 20000);
    const dn::ObjectId id = s.doc.add(*ball);
    s.doc.setSelection({id});
    // On the command line (no window here): Percent=10, Enter.
    s.type({"ReduceMesh", "Percent=10", ""});
    const ON_Mesh* m = s.mesh(id);
    CHECK(m && !s.run.active());
    if (!m) return;
    CHECK(m->FaceCount() >= 1950 && m->FaceCount() <= 2000 && m->IsValid() && m->IsClosed());
    double worst = 0;
    for (int i = 0; i < m->m_V.Count(); ++i) worst = std::max(worst, std::abs(ON_3dPoint(m->m_V[i]).DistanceTo(P(0, 0, 0)) - 10));
    CHECK(worst < 0.1);  // within 1 % of the radius
    std::printf("  sphere 20000 -> %d faces, worst %.4f\n", m->FaceCount(), worst);
    CHECK(s.said.find("Reduced from 20000 faces to") != std::string::npos);
    CHECK(s.doc.undo() && s.mesh(id)->FaceCount() == 20000);
}

TEST(mesh_reduce_2_keep_boundary_and_creases)
{
    // An open patch: its outline stays exactly; a box: its edges and corners stay.
    ON_Mesh plane = triangulatedPlane(10, 10, 20);
    dn::ReduceSettings rs;
    rs.target = 120;  // its 80 outline points all stay
    const ON_Mesh r = dn::reduceMesh(plane, rs);
    CHECK(r.FaceCount() <= 120 && r.FaceCount() >= 80 && r.IsValid());
    CHECK(std::abs(dn::meshArea(r) - 100) < 1e-6);
    CHECK(dn::meshEdges(r, dn::MeshEdgeKind::Naked).size() == 1);
    auto b = box(4, 6);
    rs.target = 150;  // the points on its 12 edges stay
    const ON_Mesh rb = dn::reduceMesh(*b, rs);
    CHECK(rb.FaceCount() <= 150 && rb.FaceCount() < b->FaceCount() * 2 && rb.IsValid());
    CHECK(std::abs(dn::meshVolume(rb) - 64) < 1e-6);
    // Its sharp edges are split, so they shade sharp: 12 crease runs meet at 8 corners.
    CHECK(rb.BoundingBox().m_min.DistanceTo(P(0, 0, 0)) < 1e-9 && rb.BoundingBox().m_max.DistanceTo(P(4, 4, 4)) < 1e-9);
}

TEST(mesh_reduce_3_large_speed)
{
    auto big = sphere(50, 500, 500);  // 250,000 quads: 500,000 triangles
    CHECK(big != nullptr);
    if (!big) return;
    dn::ReduceSettings rs;
    rs.target = 50000;
    const testing::Stopwatch clock;
    const ON_Mesh r = dn::reduceMesh(*big, rs);
    std::printf("  500,000 triangles -> %d in %.2f s\n", r.FaceCount(), clock.wall());
    CHECK(r.FaceCount() <= 50000 && r.FaceCount() > 49000);
    CHECK(clock.within(3, "reduce"));  // card 75D: 3 s on an idle machine, stretched by the load
}

TEST(mesh_reduce_4_quadrangulate)
{
    Session s;
    const dn::ObjectId id = s.doc.add(triangulatedPlane(6, 4, 5));
    s.doc.setSelection({id});
    s.type({"QuadrangulateMesh", ""});
    const ON_Mesh* m = s.mesh(id);
    CHECK(m && m->FaceCount() == 25 && m->QuadCount() == 25 && m->TriangleCount() == 0);
    CHECK(m && std::abs(dn::meshArea(*m) - 24) < 1e-9 && m->IsValid());
    CHECK(s.said.find("25 pairs of triangles made quads") != std::string::npos);
}

TEST(mesh_reduce_5_rebuild_and_count)
{
    Session s;
    auto b = box(2, 2);
    ON_Mesh m(*b);
    m.m_N.Destroy();
    m.SetVertex(m.m_V.Count(), P(9, 9, 9));  // unused
    for (int i = 0; i < m.m_V.Count(); ++i) m.m_C.Append(ON_Color(255, 0, 0));
    const dn::ObjectId id = s.doc.add(m);
    s.doc.setSelection({id});
    s.type({"RebuildMesh", "Type=Clean", ""});  // Clean: the faces as they are (what RebuildMesh did before it took a count)
    const ON_Mesh* r = s.mesh(id);
    CHECK(r && r->m_C.Count() == 0 && r->VertexCount() == b->VertexCount() && r->HasVertexNormals());
    CHECK(s.said.find("colours and 1 unused vertex dropped") != std::string::npos);
    s.doc.setSelection({id});
    s.said.clear();
    s.type({"PolygonCount"});
    CHECK(s.said.find("24 polygons (0 triangles, 24 quads), 26 vertices") != std::string::npos);
    // A SubD: what it is drawn with.
    s.doc.add(*dn::subdFromMesh(*box(2, 1), false));
    s.doc.setSelection({s.doc.objects().back().id});
    s.said.clear();
    s.type({"PolygonCount"});
    CHECK(s.said.find("1536 quads") != std::string::npos);
}

TEST(mesh_reduce_6_split_box_by_plane)
{
    Session s;
    const dn::ObjectId id = s.doc.add(*box(4, 2));
    // The cutter: a plane surface through the box's middle, standing up (x = 1.5).
    ON_PlaneSurface ps(ON_Plane(P(1.5, 0, 0), ON_3dVector::XAxis));
    ps.SetExtents(0, ON_Interval(-1, 5));
    ps.SetExtents(1, ON_Interval(-1, 5));
    ON_Brep cutter;
    ON_Surface* srf = new ON_PlaneSurface(ps);
    cutter.Create(srf);
    const dn::ObjectId cut = s.doc.add(cutter);
    const double area = dn::meshArea(*s.mesh(id));
    s.doc.setSelection({id});
    s.type({"MeshSplit"});
    s.doc.setSelection({cut});
    s.type({""});
    const auto ms = s.meshes();
    CHECK(ms.size() == 2);
    double sum = 0;
    for (const ON_Mesh* m : ms) sum += dn::meshArea(*m);
    CHECK(std::abs(sum - area) < 1e-6);
    CHECK(s.said.find("1 mesh split into 2 pieces") != std::string::npos);
    CHECK(s.doc.undo() && s.meshes().size() == 1);
}

TEST(mesh_reduce_7_trim_half)
{
    Session s;
    const dn::ObjectId id = s.doc.add(*sphere(5, 10, 16));
    ON_PlaneSurface ps(ON_Plane(P(0, 0, 0.3), ON_3dVector::ZAxis));
    ps.SetExtents(0, ON_Interval(-8, 8));
    ps.SetExtents(1, ON_Interval(-8, 8));
    ON_Brep cutter;
    ON_Surface* srf = new ON_PlaneSurface(ps);
    cutter.Create(srf);
    const dn::ObjectId cut = s.doc.add(cutter);
    s.doc.setSelection({cut});
    s.type({"MeshTrim"});
    CHECK(s.run.active());
    // Click the top: the top is cut away.
    s.run.input(dn::Input::pickedFace(id, 0, P(0, 0, 5)));
    s.type({""});
    const ON_Mesh* m = s.mesh(id);
    CHECK(m && m->BoundingBox().m_max.z < 0.3 + 1e-9 && m->BoundingBox().m_min.z < -4.5);
    if (m) {
        // The cut edge: one closed curve.
        const auto naked = dn::meshEdges(*m, dn::MeshEdgeKind::Naked);
        CHECK(naked.size() == 1 && naked[0].size() > 3 && naked[0].front().DistanceTo(naked[0].back()) < 1e-12);
    }
}

TEST(mesh_reduce_8_extract_edges_and_part)
{
    Session s;
    // An open mesh: Naked gives its outline.
    const dn::ObjectId id = s.doc.add(triangulatedPlane(3, 2, 3));
    s.doc.setSelection({id});
    s.type({"ExtractMeshEdges", "Type=Naked", ""});
    int curves = 0;
    double length = 0;
    for (const dn::Object& o : s.doc.objects())
        if (const auto* c = ON_Curve::Cast(o.geometry.get())) {
            ++curves;
            const auto* pl = ON_PolylineCurve::Cast(c);
            const double l = pl ? pl->m_pline.Length() : 0;
            length += l;
            CHECK(c->IsClosed());
        }
    CHECK(curves == 1 && std::abs(length - 10) < 1e-9);
    // Creases of a box: its 12 edges joined into runs.
    Session t;
    auto sides = box(2, 2);
    dn::unweldMesh(*sides, 60, true);  // each side its own points
    const dn::ObjectId b = t.doc.add(*sides);
    t.doc.setSelection({b});
    t.type({"ExtractMeshEdges", "Type=Creases", ""});
    double total = 0;
    for (const dn::Object& o : t.doc.objects())
        if (const auto* c = ON_Curve::Cast(o.geometry.get())) {
            const auto* pl = ON_PolylineCurve::Cast(c);
            const double l = pl ? pl->m_pline.Length() : 0;
            total += l;
        }
    CHECK(std::abs(total - 24) < 1e-9);
    // ExtractMeshPart: the box's sides are unwelded from each other, so one click takes one side.
    t.type({"ExtractMeshPart"});
    t.run.input(dn::Input::pickedFace(b, 0, ON_3dPoint::UnsetPoint));
    t.type({""});
    CHECK(t.mesh(b) && t.mesh(b)->FaceCount() == 20);
    CHECK(t.doc.selected().size() == 1 && t.mesh(t.doc.selected()[0]) && t.mesh(t.doc.selected()[0])->FaceCount() == 4);
}

TEST(mesh_reduce_9_collapse_small_faces)
{
    Session s;
    // A plane of 2 x 2 squares with one tiny sliver triangle row: a 10 x 10 plane, one row of points pulled close.
    ON_Mesh m = triangulatedPlane(10, 10, 5);
    for (int i = 0; i < m.m_V.Count(); ++i) {
        ON_3dPoint p(m.m_V[i]);
        if (std::abs(p.y - 2) < 1e-9) m.SetVertex(i, P(p.x, 0.01));
    }
    m.ComputeFaceNormals();
    const dn::ObjectId id = s.doc.add(m);
    const double area = dn::meshArea(m);
    s.doc.setSelection({id});
    s.type({"CollapseMeshFacesByArea", "0.1"});
    const ON_Mesh* r = s.mesh(id);
    CHECK(r && r->IsValid() && r->FaceCount() == 40);
    CHECK(s.said.find("10 faces collapsed and deleted") != std::string::npos);
    CHECK(r && std::abs(dn::meshArea(*r) - area) < 0.06);
    // By edge length and by aspect ratio do the same here.
    Session t;
    const dn::ObjectId a = t.doc.add(m);
    t.doc.setSelection({a});
    t.type({"CollapseMeshFacesByEdgeLength", "0.05"});
    CHECK(t.mesh(a) && t.mesh(a)->IsValid() && t.mesh(a)->FaceCount() == 40);
    Session u;
    const dn::ObjectId c = u.doc.add(m);
    u.doc.setSelection({c});
    u.type({"CollapseMeshFacesByAspectRatio", "50"});
    CHECK(u.mesh(c) && u.mesh(c)->IsValid() && u.mesh(c)->FaceCount() == 40);
}

TEST(mesh_reduce_10_mesh_to_nurb)
{
    Session s;
    const dn::ObjectId id = s.doc.add(*box(2, 2));
    s.doc.setSelection({id});
    s.type({"MeshToNURB", ""});
    const ON_Brep* b = nullptr;
    for (const dn::Object& o : s.doc.objects())
        if (ON_Brep::Cast(o.geometry.get())) b = ON_Brep::Cast(o.geometry.get());
    CHECK(b && b->m_F.Count() == 24 && b->IsSolid() && s.mesh(id));
    if (b) CHECK(std::abs(dn::brepVolume(*b).value - 8) < 1e-6);
    // Above 10,000 faces it asks first; No leaves things as they were.
    Session t;
    const dn::ObjectId big = t.doc.add(*sphere(5, 100, 120));
    t.doc.setSelection({big});
    t.type({"MeshToNURB", ""});
    CHECK(t.run.active());
    t.type({"No"});
    CHECK(!t.run.active() && t.doc.objects().size() == 1);
}

// RebuildMesh with a face count (the user, 2026-11-18: "RebuildMesh ... 不能改目标面数"), like Rebuild's point count: a
// box mesh made again as about 600 even quads, or 600 triangles; Type=Keep leaves the faces. In place, one undo step.
TEST(mesh_rebuild_to_a_face_count)
{
    Session s;
    const dn::ObjectId id = s.doc.add(*box(2, 2));
    const int before = s.mesh(id)->FaceCount();
    s.doc.setSelection({id});
    s.type({"RebuildMesh", "Type=Quad", "KeepEdges=Yes"});
    CHECK(s.run.active());
    // It starts from the mesh's own count, shown on the prompt.
    CHECK(s.run.prompt().text.find("<" + std::to_string(before) + ">") != std::string::npos);
    s.type({"600"});
    CHECK(!s.run.preview(ON_3dPoint::UnsetPoint).shapes.empty());  // the would-be edges
    s.type({""});
    CHECK(!s.run.active());
    const ON_Mesh* q = s.mesh(id);
    CHECK(q && q->QuadCount() == q->FaceCount());
    CHECK(q && q->FaceCount() > 450 && q->FaceCount() < 750);
    const auto quality = q ? dn::quadMeshQuality(*q) : dn::QuadMeshQuality{};
    CHECK(quality.closedManifold());
    std::printf("  box as quads: %d faces (asked 600); %s\n", q ? q->FaceCount() : 0, dn::describeQuality(quality).c_str());
    s.doc.undo();
    CHECK(s.mesh(id) && s.mesh(id)->FaceCount() == before);  // one step back
    // Triangles: the count is triangles.
    s.doc.setSelection({id});
    s.type({"RebuildMesh", "Type=Triangle", "FaceCount=600", ""});
    const ON_Mesh* t = s.mesh(id);
    CHECK(t && t->TriangleCount() == t->FaceCount() && t->FaceCount() > 450 && t->FaceCount() < 750);
    std::printf("  box as triangles: %d faces (asked 600)\n", t ? t->FaceCount() : 0);
    s.type({"RebuildMesh", "Type=Adjust"});  // the next one starts with the default again
    s.run.input({dn::Input::Kind::Escape});
    CHECK(!s.run.active() && s.mesh(id)->FaceCount() == t->FaceCount());  // Esc: nothing changed
}

// A coarse round mesh is not "edged": RebuildMesh with KeepEdges=Yes does not keep its facets' edges (every edge of a
// 10 x 10 sphere is about 36 degrees), so the result is an even grid, about as round as the input.
TEST(mesh_rebuild_coarse_sphere_is_smooth)
{
    Session s;
    ON_Mesh sphere;
    const int around = 10, rings = 10;
    for (int j = 0; j <= rings; ++j)
        for (int i = 0; i < around; ++i) {
            const double v = ON_PI * j / rings - ON_PI / 2, u = 2 * ON_PI * i / around;
            sphere.m_V.Append(ON_3fPoint(float(5 * std::cos(v) * std::cos(u)), float(5 * std::cos(v) * std::sin(u)), float(5 * std::sin(v))));
        }
    // poles welded: ring 0 and ring `rings` collapse to one point each
    auto at = [&](int i, int j) { return j == 0 ? 0 : j == rings ? rings * around : (i % around) + j * around; };
    for (int j = 0; j < rings; ++j)
        for (int i = 0; i < around; ++i) {
            ON_MeshFace f;
            f.vi[0] = at(i, j), f.vi[1] = at(i + 1, j), f.vi[2] = at(i + 1, j + 1), f.vi[3] = at(i, j + 1);
            if (j == 0) f.vi[1] = f.vi[2], f.vi[2] = f.vi[3];
            else if (j == rings - 1) f.vi[3] = f.vi[2];
            sphere.m_F.Append(f);
        }
    sphere.Compact();
    sphere.ComputeVertexNormals();
    const dn::ObjectId id = s.doc.add(sphere);
    s.doc.setSelection({id});
    s.type({"RebuildMesh", "Type=Quad", "KeepEdges=Yes", "500", ""});
    const ON_Mesh* q = s.mesh(id);
    CHECK(q && q->FaceCount() > 350 && q->FaceCount() < 700);
    const auto quality = q ? dn::quadMeshQuality(*q) : dn::QuadMeshQuality{};
    std::printf("  coarse sphere rebuilt: %s\n", dn::describeQuality(quality).c_str());
    CHECK(quality.closedManifold());
    CHECK(quality.valence4Share > 0.85);
}

// Type=Adjust, the default (the user, 2026-11-18: "加密变疏为默认"): the mesh's own layout made denser (each face cut
// n x n: the shape exactly the same, still all quads) or sparser (ReduceMesh's way, quads again).
TEST(mesh_rebuild_adjust_refines_and_coarsens)
{
    Session s;
    const dn::ObjectId id = s.doc.add(*box(2, 2));  // 24 quads
    const ON_BoundingBox bb0 = s.mesh(id)->BoundingBox();
    const double area0 = dn::meshArea(*s.mesh(id));
    s.doc.setSelection({id});
    s.type({"RebuildMesh", "Type=Adjust"});  // the default (an earlier test may have left another)
    CHECK(s.run.prompt().options.size() >= 2 && s.run.prompt().options[1].value == "Adjust");
    s.type({"600", ""});  // sqrt(600 / 24) = 5: each quad into 5 x 5
    const ON_Mesh* r = s.mesh(id);
    CHECK(r && r->FaceCount() == 600 && r->QuadCount() == 600);
    CHECK(r && std::abs(dn::meshArea(*r) - area0) < 1e-6 && r->BoundingBox().Diagonal().Length() == bb0.Diagonal().Length());
    CHECK(r && dn::quadMeshQuality(*r).closedManifold());  // neighbours share the new points: no cracks
    // Sparser again.
    s.doc.setSelection({id});
    s.type({"RebuildMesh", "100", ""});
    const ON_Mesh* c = s.mesh(id);
    std::printf("  box 600 -> asked 100: %d faces (%d quads), area %.4f (was %.4f)\n", c ? c->FaceCount() : 0, c ? c->QuadCount() : 0,
                c ? dn::meshArea(*c) : 0.0, area0);
    // Along its own lines (strips taken out), the box's edges kept: it stops at the nearest step and says so; same shape.
    CHECK(c && c->FaceCount() < 600 && std::abs(dn::meshArea(*c) - area0) < 1e-6);
    CHECK(s.said.find("a step at a time along the mesh's own lines") != std::string::npos);
    CHECK(c && c->QuadCount() == c->FaceCount());  // still all quads (its sharp edges unwelded, so they shade sharp)
    // A round mesh (no sharp edges) goes down to about the count asked.
    ON_Mesh ball;
    const int around = 40, rings = 20;
    for (int j = 1; j < rings; ++j)
        for (int i = 0; i < around; ++i) {
            const double v = ON_PI * j / rings - ON_PI / 2, u = 2 * ON_PI * i / around;
            ball.m_V.Append(ON_3fPoint(float(5 * std::cos(v) * std::cos(u)), float(5 * std::cos(v) * std::sin(u)), float(5 * std::sin(v))));
        }
    const int south = ball.m_V.Count(), north = south + 1;
    ball.m_V.Append(ON_3fPoint(0, 0, -5)), ball.m_V.Append(ON_3fPoint(0, 0, 5));
    auto at = [&](int i, int j) { return (i % around) + (j - 1) * around; };
    for (int i = 0; i < around; ++i) {
        ball.SetTriangle(ball.m_F.Count(), south, at(i + 1, 1), at(i, 1));
        ball.SetTriangle(ball.m_F.Count(), north, at(i, rings - 1), at(i + 1, rings - 1));
        for (int j = 1; j + 1 < rings; ++j) ball.SetQuad(ball.m_F.Count(), at(i, j), at(i + 1, j), at(i + 1, j + 1), at(i, j + 1));
    }
    ball.ComputeVertexNormals();
    const dn::ObjectId bid = s.doc.add(ball);
    s.doc.setSelection({bid});
    s.type({"RebuildMesh", "200", ""});
    const ON_Mesh* bc = s.mesh(bid);
    std::printf("  ball %d -> asked 200: %d faces (%d quads)\n", ball.FaceCount(), bc ? bc->FaceCount() : 0, bc ? bc->QuadCount() : 0);
    CHECK(bc && bc->FaceCount() >= 170 && bc->FaceCount() <= 230);
    CHECK(bc && bc->QuadCount() * 2 > bc->FaceCount());  // mostly quads again
    // Triangles stay triangles when refined.
    ON_Mesh tri(*box(2, 2));
    tri.ConvertQuadsToTriangles();
    const dn::ObjectId t = s.doc.add(tri);
    s.doc.setSelection({t});
    s.type({"RebuildMesh", "200", ""});  // 48 triangles, sqrt(200 / 48) ~ 2: 192
    const ON_Mesh* rt = s.mesh(t);
    if (rt) std::printf("  48 triangles -> asked 200: %d faces, %d triangles; %s\n", rt->FaceCount(), rt->TriangleCount(), dn::describeQuality(dn::quadMeshQuality(*rt)).c_str());
    CHECK(rt && rt->FaceCount() == 192 && rt->TriangleCount() == 192 && dn::quadMeshQuality(*rt).closedManifold());
}

// A ball cut by a flat sheet whose diagonal passes the ball's own points, and by a box with sides through them, with
// every coordinate moved by its last digit: whatever the rounding, the cut goes through and the solids stay closed
// (before: about every second such ball stayed in one piece, and the Booleans were left open).
TEST(mesh_cut_the_same_whatever_the_last_digit)
{
    std::mt19937 rng(1);
    auto shaken = [&](ON_Mesh m) {
        for (int i = 0; i < m.m_dV.Count(); ++i) {
            for (int d = 0; d < 3; ++d) {
                double& x = m.m_dV[i][d];
                const int q = int(rng() % 3) - 1;
                if (std::abs(x) < 1e-12) x = q * 6.1e-16;
                else if (q) x = std::nextafter(x, q * 1e9);
            }
            m.m_V[i] = ON_3fPoint(m.m_dV[i]);
        }
        return m;
    };
    auto boxFrom = [](double o, double s) {
        const double e = o + s;
        return dn::meshBox({P(o, o, o), P(e, o, o), P(e, e, o), P(o, e, o), P(o, o, e), P(e, o, e), P(e, e, e), P(o, e, e)}, 1, 1, 1);
    };
    auto sheet = dn::meshPlane({P(-8, -8, 0.3), P(8, -8, 0.3), P(8, 8, 0.3), P(-8, 8, 0.3)}, 1, 1);
    const auto ball = sphere(5, 10, 16);
    CHECK(ball->HasDoublePrecisionVertices());
    int whole = 0, open = 0;
    double least = 1e300, most = 0;
    for (int i = 0; i < 60; ++i) {
        const ON_Mesh b = shaken(*ball);
        whole += dn::meshCut(b, *sheet).meshes.size() != 2;
        for (const auto op : {dn::MeshBoolOp::Union, dn::MeshBoolOp::Intersection, dn::MeshBoolOp::Difference}) {
            const auto r = dn::meshBoolean(b, shaken(*boxFrom(0, 5)), op);
            if (r.meshes.size() != 1 || !r.meshes[0].IsClosed() || r.lostFaces) ++open;
            else if (op == dn::MeshBoolOp::Union) {
                const double a = dn::meshArea(r.meshes[0]);
                least = std::min(least, a), most = std::max(most, a);
            }
        }
    }
    CHECK(whole == 0);
    CHECK(open == 0);
    CHECK(most - least < 1e-6);
}

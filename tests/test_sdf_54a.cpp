// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 54A (docs/commands/batch54_sdf_region.md, docs/commands/batch54_plan.md): the exact-preserving engine. Outside
// the blends' bands the field is exactly its owner's; converting keeps the parts' own geometry there, makes patches only
// in the bands and stitches them on without naked edges.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>
#include <string>

#include <filesystem>

#include "core/CommandRunner.h"
#include "core/File3dm.h"
#include "core/Measure.h"
#include "core/ObjectInfo.h"
#include "core/Sdf.h"
#include "core/SdfExact.h"
#include "testing.h"

namespace {

dn::SdfNode part54(dn::SdfShape s, ON_3dVector size, ON_3dVector at = ON_3dVector(0, 0, 0))
{
    dn::SdfNode n;
    n.shape = s;
    n.size = size;
    n.xform = ON_Xform::TranslationTransformation(at);
    n.name = dn::sdfShapeName(s);
    return n;
}

// The card's example: a box (side 20) with a ball (radius 8) on its top, blend 2.
dn::SdfTree boxBall54(double blend = 2)
{
    dn::SdfTree t;
    t.root.children.push_back(part54(dn::SdfShape::Box, ON_3dVector(20, 20, 20)));
    dn::SdfNode b = part54(dn::SdfShape::Sphere, ON_3dVector(8, 8, 8), ON_3dVector(0, 0, 12));
    b.blend = blend;
    t.root.children.push_back(b);
    return t;
}

int naked54(const ON_Mesh& m, int show = 0)
{
    ON_Mesh c(m);
    c.CombineIdenticalVertices(true, true);
    const ON_MeshTopology& top = c.Topology();
    int n = 0;
    for (int e = 0; e < top.m_tope.Count(); ++e) {
        if (top.m_tope[e].m_topf_count != 1) continue;
        if (n < show) {
            const ON_3dPoint a = top.TopVertexPoint(top.m_tope[e].m_topvi[0]), b = top.TopVertexPoint(top.m_tope[e].m_topvi[1]);
            std::printf("    naked %.4f,%.4f,%.4f - %.4f,%.4f,%.4f\n", a.x, a.y, a.z, b.x, b.y, b.z);
        }
        ++n;
    }
    return n;
}

double volume54(const ON_Mesh& m)
{
    double v = 0;
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& mf = m.m_F[f];
        const ON_3dVector a(m.Vertex(mf.vi[0])), b(m.Vertex(mf.vi[1])), c(m.Vertex(mf.vi[2]));
        v += ON_DotProduct(a, ON_CrossProduct(b, c)) / 6;
        if (mf.IsQuad()) {
            const ON_3dVector d(m.Vertex(mf.vi[3]));
            v += ON_DotProduct(a, ON_CrossProduct(c, d)) / 6;
        }
    }
    return v;
}

}  // namespace

TEST(sdf_54a_formula_exact_outside_bands)
{
    // Outside the band the smooth seams are exactly min / max (difference 0), for a thousand points.
    std::mt19937 rng(54);
    std::uniform_real_distribution<double> u(-20, 20);
    int outside = 0, exact = 0;
    for (int i = 0; i < 4000 && outside < 1000; ++i) {
        const double a = u(rng), b = u(rng), k = 2;
        if (std::abs(a - b) < k) continue;
        ++outside;
        exact += dn::sdfSmin(a, b, k) == std::min(a, b) && dn::sdfSmax(a, b, k) == std::max(a, b);
    }
    CHECK(outside == 1000);
    CHECK(exact == 1000);
    // The tags: on the box's side far from the ball, the box owns it, no band; on the seam, a band.
    const dn::SdfTree t = boxBall54();
    dn::SdfField f(t);
    CHECK(f.leaves().size() == 2);
    const dn::SdfTag side = f.tagged(ON_3dPoint(10, 0, 0));
    CHECK(side.leaf == 0 && !side.band && std::abs(side.d) < 1e-12);
    const dn::SdfTag top = f.tagged(ON_3dPoint(0, 0, 18));
    CHECK(top.leaf == 1 && !top.band);
    const dn::SdfTag seam = f.tagged(ON_3dPoint(8.2, 0, 10));
    CHECK(seam.band);
    // The field agrees with the plain distance everywhere.
    double worst = 0;
    for (int i = 0; i < 500; ++i) {
        const ON_3dPoint p(u(rng), u(rng), u(rng));
        worst = std::max(worst, std::abs(f.distance(p) - dn::sdfDistance(t, p)));
    }
    CHECK(worst < 1e-12);
}

TEST(sdf_54a_box_ball_mesh_keeps_the_box)
{
    const dn::SdfTree t = boxBall54();
    const auto r = dn::sdfExactMesh(t);
    std::printf("  54A box+ball: %s; faces %d, h %.3g\n", r.text().c_str(), r.mesh.FaceCount(), r.h);
    CHECK(r.ok());
    CHECK(r.parts.size() == 2 && r.parts[0].exact && r.parts[1].exact);
    CHECK(r.patches >= 1);
    CHECK(r.nakedEdges == 0);
    CHECK(naked54(r.mesh, 12) == 0);
    // Every point that came from the box lies on one of its planes (exactly), every point from the ball on the sphere.
    double offBox = 0, offBall = 0;
    for (int fi = 0; fi < r.mesh.FaceCount(); ++fi) {
        const int src = r.faceSource[size_t(fi)];
        for (int k = 0; k < 3; ++k) {
            const ON_3dPoint p = r.mesh.Vertex(r.mesh.m_F[fi].vi[k]);
            if (src == 0) {
                const double d = std::min({std::abs(std::abs(p.x) - 10), std::abs(std::abs(p.y) - 10), std::abs(std::abs(p.z) - 10)});
                if (d > 1e-9 && d > offBox) std::printf("    off the box: %.9f,%.9f,%.9f\n", p.x, p.y, p.z);
                offBox = std::max(offBox, d);
            } else if (src == 1) {
                offBall = std::max(offBall, std::abs(p.DistanceTo(ON_3dPoint(0, 0, 12)) - 8));
            }
        }
    }
    std::printf("  off the box planes %.3g, off the ball %.3g\n", offBox, offBall);
    CHECK(offBox < 1e-9);
    CHECK(offBall < 1e-6);
    // Against the whole conversion: volume within 1 %, far fewer faces.
    dn::SdfMeshSettings ms;
    ms.resolution = t.resolution;
    const ON_Mesh whole = dn::sdfMesh(t, ms);
    const double va = std::abs(volume54(r.mesh)), vb = std::abs(volume54(whole));
    std::printf("  volume exact %.2f, whole %.2f (%.3f %%); faces %d vs %d\n", va, vb, 100 * (va - vb) / vb, r.mesh.FaceCount(), whole.FaceCount());
    CHECK(std::abs(va - vb) / vb < 0.01);
    CHECK(r.mesh.FaceCount() < whole.FaceCount());
    CHECK(volume54(r.mesh) > 0);  // faces outwards
}

TEST(sdf_54a_border_points_on_band_edge)
{
    // The cut points on the box's top lie where |d_box - d_ball| = k (to 1e-9).
    const dn::SdfTree t = boxBall54();
    const auto r = dn::sdfExactMesh(t);
    dn::SdfTree box, ball;
    box.root.children.push_back(t.root.children[0]);
    ball.root.children.push_back(t.root.children[1]);
    ball.root.children[0].blend = 0;
    double worst = 0;
    int n = 0;
    // Box-owned points on the top face near the ball: the border is the circle where d_ball = 2 on z = 10.
    for (int fi = 0; fi < r.mesh.FaceCount(); ++fi) {
        if (r.faceSource[size_t(fi)] != 0) continue;
        for (int k = 0; k < 3; ++k) {
            const ON_3dPoint p = r.mesh.Vertex(r.mesh.m_F[fi].vi[k]);
            if (std::abs(p.z - 10) > 1e-9) continue;
            const double db = dn::sdfDistance(ball, p), da = dn::sdfDistance(box, p);
            if (std::abs(std::abs(da - db) - 2) < 1e-6) worst = std::max(worst, std::abs(std::abs(da - db) - 2)), ++n;
        }
    }
    std::printf("  border points %d, worst |da-db|-k %.3g\n", n, worst);
    CHECK(n > 8);
    CHECK(worst < 1e-9);
}

TEST(sdf_54a_sharp_subtract_matches_plain)
{
    // A box minus a cylinder, no blend: nothing is converted (no patch) and the mesh is closed.
    dn::SdfTree t;
    t.root.children.push_back(part54(dn::SdfShape::Box, ON_3dVector(30, 20, 10)));
    dn::SdfNode c = part54(dn::SdfShape::Cylinder, ON_3dVector(4, 4, 20));
    c.op = dn::SdfOp::Subtract;
    t.root.children.push_back(c);
    const auto r = dn::sdfExactMesh(t);
    std::printf("  54A box-cylinder: %s\n", r.text().c_str());
    CHECK(r.ok());
    CHECK(r.patches == 0);
    CHECK(naked54(r.mesh, 12) == 0);
    const double v = volume54(r.mesh), want = 30 * 20 * 10 - ON_PI * 16 * 10;
    std::printf("  volume %.4f want %.4f\n", v, want);
    CHECK(std::abs(v - want) / want < 2e-3);  // the cylinder's chords

    // NURBS: the parts' own solids through the Boolean (planes and the cylinder exactly).
    const auto b = dn::sdfExactBrep(t, 0.001);
    std::printf("  NURBS: %s\n", b.brep ? "made" : b.why.c_str());
    CHECK(b.brep != nullptr);
    if (b.brep) {
        CHECK(b.brep->IsSolid());
        double vol = 0;

        vol = std::abs(dn::brepVolume(*b.brep).value);
        int planes = 0;
        for (int fi = 0; fi < b.brep->m_F.Count(); ++fi) planes += b.brep->m_F[fi].IsPlanar(nullptr, 1e-12) ? 1 : 0;
        std::printf("  NURBS volume %.6f want %.6f; %d faces, %d planar\n", vol, want, b.brep->m_F.Count(), planes);
        CHECK(std::abs(vol - want) / want < 1e-5);  // the volume integration itself
        CHECK(planes >= 6);
    }
    // A blend: since card SDF-CONV the Boolean with the blend filled (a fillet along the seam), or no brep when that fails;
    // never the sharp Boolean alone.
    dn::SdfTree bl = t;
    bl.root.children[1].blend = 1;
    const dn::SdfExactBrepResult be = dn::sdfExactBrep(bl, 0.001);
    std::printf("  blended: %s\n", be.brep ? be.text().c_str() : be.why.c_str());
    if (be.brep) {
        CHECK(be.brep->IsSolid());
        CHECK(be.seams > 0);
        CHECK(be.fittedFaces > 0);
    }
}

TEST(sdf_54a_many_parts_speed)
{
    // A row of 6 x 5 boxes each with a ball blended on: the whole conversion against the exact one.
    dn::SdfTree t;
    for (int i = 0; i < 6; ++i)
        for (int j = 0; j < 5; ++j) {
            dn::SdfNode b = part54(dn::SdfShape::Box, ON_3dVector(8, 8, 8), ON_3dVector(i * 12.0, j * 12.0, 0));
            t.root.children.push_back(b);
            dn::SdfNode s = part54(dn::SdfShape::Sphere, ON_3dVector(3, 3, 3), ON_3dVector(i * 12.0, j * 12.0, 4));
            s.blend = 1;
            t.root.children.push_back(s);
        }
    t.resolution = 256;
    auto a = std::chrono::steady_clock::now();
    dn::SdfMeshSettings ms;
    ms.resolution = t.resolution;
    // Roadmap 15, item 2 (2026-12-24): the whole meshing now works out only the parts near each point and takes a
    // tenth of the time here (3.5 s -> 0.33 s). The exact conversion is measured, as when this test was written,
    // against the whole meshing with every part everywhere.
    dn::sdfSetNearParts(false);
    const ON_Mesh whole = dn::sdfMesh(t, ms);
    const double wholeS = std::chrono::duration<double>(std::chrono::steady_clock::now() - a).count();
    dn::sdfSetNearParts(true);
    a = std::chrono::steady_clock::now();
    const ON_Mesh wholeNear = dn::sdfMesh(t, ms);
    const double wholeNearS = std::chrono::duration<double>(std::chrono::steady_clock::now() - a).count();
    CHECK(wholeNear.FaceCount() == whole.FaceCount());
    const auto r = dn::sdfExactMesh(t);
    std::printf("  54A 60 parts: whole %.2f s with every part everywhere, %.2f s with the near parts only (%d faces), exact %.2f s (%d faces; pieces %.2f, patches %.2f, stitch %.2f); %s\n",
                wholeS, wholeNearS, whole.FaceCount(), r.seconds, r.mesh.FaceCount(), r.piecesSeconds, r.patchSeconds, r.stitchSeconds, r.text().c_str());
    CHECK(r.ok());
    CHECK(r.nakedEdges == 0);
    const double va = std::abs(volume54(r.mesh)), vb = std::abs(volume54(whole));
    CHECK(std::abs(va - vb) / vb < 0.01);
    CHECK(r.seconds < 1.5 * wholeS);  // faster in a quiet run; room for a busy machine

    // The field skips parts that cannot reach a point: the values stay exactly the plain ones.
    dn::SdfField f(t);
    double worst = 0;
    for (long long i = 0; i < 4000; ++i) {  // (int overflowed, and the loop never ended on Linux)
        const ON_3dPoint p(-8 + 0.0187 * ((i * 7919) % 4000), -8 + 0.0163 * ((i * 104729) % 4000), -6 + 0.0041 * ((i * 1299709) % 4000));
        worst = std::max(worst, std::abs(f.distance(p) - dn::sdfDistance(t, p)));
    }
    std::printf("  culling: worst difference %.3g\n", worst);
    CHECK(worst == 0);
}

namespace {

std::optional<dn::SdfObject> sdf54(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    return o && o->geometry ? dn::sdfOf(*o->geometry) : std::nullopt;
}

}  // namespace

TEST(sdf_54a_commands_keep_source_refresh_save)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    // A box solid sampled: the part keeps the box itself and its id.
    std::unique_ptr<ON_Brep> box(ON_BrepBox(std::array<ON_3dPoint, 8>{ON_3dPoint(0, 0, 0), ON_3dPoint(20, 0, 0), ON_3dPoint(20, 20, 0),
                                                                       ON_3dPoint(0, 20, 0), ON_3dPoint(0, 0, 20), ON_3dPoint(20, 0, 20),
                                                                       ON_3dPoint(20, 20, 20), ON_3dPoint(0, 20, 20)}
                                                 .data()));
    const dn::ObjectId boxId = doc.add(*box);
    const ON_UUID boxUuid = doc.find(boxId)->uuid;
    doc.setSelection({boxId});
    run.start("SDFFromObjects", "Cells=40");
    run.input(dn::Input::enter());
    dn::ObjectId sdf = 0;
    for (const auto& o : doc.objects())
        if (o.geometry && dn::isSdf(*o.geometry)) sdf = o.id;
    CHECK(sdf != 0);
    auto o = sdf54(doc, sdf);
    CHECK(o && o->tree.root.children.size() == 1);
    if (!o || o->tree.root.children.empty()) return;
    CHECK(o->tree.root.children[0].source != nullptr);
    CHECK(o->tree.root.children[0].sourceId == boxUuid);
    // get_object: the part is exact (it has its source).
    {
        const dn::Info info = dn::objectDetails(doc, *doc.find(sdf));
        const dn::Info* f = info.get("sdf_field");
        const dn::Info* pe = f ? f->get("parts_exact") : nullptr;
        CHECK(pe && pe->list.size() == 1 && pe->list[0].get("exact") && pe->list[0].get("exact")->flag);
    }
    // Save and read back: version 3 keeps the source.
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_sdf_54a.3dm").string();
    CHECK(dn::write3dm(doc, path));
    dn::Document again;
    CHECK(dn::read3dm(again, path));
    std::filesystem::remove(path);
    bool kept = false;
    for (const auto& x : again.objects())
        if (x.geometry && dn::isSdf(*x.geometry)) {
            const auto t = dn::sdfOf(*x.geometry);
            kept = t && !t->tree.root.children.empty() && t->tree.root.children[0].source &&
                   ON_Brep::Cast(t->tree.root.children[0].source.get()) && t->tree.root.children[0].sourceId == boxUuid;
        }
    CHECK(kept);
    // SDFToMesh Keep=Exact: the box's own triangles (on its planes), closed, one undo step.
    const size_t steps = doc.undoNames().size();
    doc.setSelection({sdf});
    said.clear();
    run.start("SDFToMesh", "Output=Mesh Keep=Exact");
    run.input(dn::Input::enter());
    std::printf("    SDFToMesh Keep=Exact: %s", said.c_str());
    CHECK(said.find("exact piece") != std::string::npos);
    CHECK(doc.undoNames().size() == steps + 1);
    const auto* m = ON_Mesh::Cast(doc.objects().back().geometry.get());
    CHECK(m && !dn::isSdf(*m) && naked54(*m, 0) == 0);
    double off = 0;
    for (int i = 0; m && i < m->VertexCount(); ++i) {
        const ON_3dPoint v = m->Vertex(i);
        off = std::max(off, std::min({std::abs(v.x), std::abs(v.x - 20), std::abs(v.y), std::abs(v.y - 20), std::abs(v.z), std::abs(v.z - 20)}));
    }
    CHECK(off < 1e-9);
    CHECK(doc.undo());
    // Keep=None: the old whole conversion (no exact pieces named).
    said.clear();
    doc.setSelection({sdf});
    run.start("SDFToMesh", "Output=Mesh Keep=None");
    run.input(dn::Input::enter());
    CHECK(said.find("exact piece") == std::string::npos);
    CHECK(doc.undo());
    // The box moved, then SDFEdit Refresh: the part follows.
    {
        std::unique_ptr<ON_Geometry> moved(doc.find(boxId)->geometry->Duplicate());
        const ON_Xform xf = ON_Xform::TranslationTransformation(0, 0, 5);
        moved->Transform(xf);
        CHECK(doc.replace(boxId, *moved, &xf));
    }
    CHECK(doc.find(boxId)->uuid == boxUuid);
    const double before = dn::sdfDistance(sdf54(doc, sdf)->tree, ON_3dPoint(10, 10, 22));
    doc.setSelection({sdf});
    said.clear();
    run.start("SDFEdit");
    run.typed("Part=0");
    run.typed("Refresh");
    run.input(dn::Input::enter());
    const double after = dn::sdfDistance(sdf54(doc, sdf)->tree, ON_3dPoint(10, 10, 22));
    std::printf("    Refresh: distance at (10,10,22) %.3f -> %.3f; %s", before, after, said.c_str());
    CHECK(before > 1.5 && after < -2.5);
    // A box minus a cylinder made into an SDF object, then SDFToNURBS: the Boolean of the parts' own solids.
    dn::SdfTree t;
    t.root.children.push_back(part54(dn::SdfShape::Box, ON_3dVector(30, 20, 10), ON_3dVector(100, 0, 0)));
    dn::SdfNode c = part54(dn::SdfShape::Cylinder, ON_3dVector(4, 4, 20), ON_3dVector(100, 0, 0));
    c.op = dn::SdfOp::Subtract;
    t.root.children.push_back(c);
    const dn::ObjectId cut = doc.add(dn::sdfObjectMesh(t, ON_Xform::IdentityTransformation));
    doc.setSelection({cut});
    said.clear();
    run.start("SDFToNURBS");
    run.input(dn::Input::enter());
    std::printf("    SDFToNURBS: %s", said.c_str());
    const auto* b = ON_Brep::Cast(doc.objects().back().geometry.get());
    CHECK(b && b->IsSolid() && b->m_F.Count() == 7);
    CHECK(said.find("Boolean") != std::string::npos);
}

TEST(sdf_54a_ball_on_a_corner)
{
    // A box of 4 (z 0..4) and a ball of 1.5 on its top edge, Blend 1.5: the band crosses the box's edge.
    dn::SdfTree t;
    t.root.children.push_back(part54(dn::SdfShape::Box, ON_3dVector(4, 4, 4), ON_3dVector(0, 0, 2)));
    dn::SdfNode b = part54(dn::SdfShape::Sphere, ON_3dVector(1.5, 1.5, 1.5), ON_3dVector(2, 0, 4));
    b.blend = 1.5;
    t.root.children.push_back(b);
    t.resolution = 64;
    const auto r = dn::sdfExactMesh(t);
    std::printf("  54A ball on a corner: %s; faces %d\n", r.text().c_str(), r.mesh.FaceCount());
    CHECK(r.ok());
    CHECK(naked54(r.mesh, 12) == 0);
    dn::SdfMeshSettings ms;
    ms.resolution = 64;
    const ON_Mesh whole = dn::sdfMesh(t, ms);
    const double va = std::abs(volume54(r.mesh)), vb = std::abs(volume54(whole));
    std::printf("  volume exact %.4f whole %.4f\n", va, vb);
    CHECK(std::abs(va - vb) / vb < 0.01);

    // The ball of 8 centred on the box's top face, Blend 2: the band's border on the top face is the circle of 10, just
    // touching the box's four edges. Still closed.
    const dn::SdfTree touch = [] {
        dn::SdfTree x;
        x.root.children.push_back(part54(dn::SdfShape::Box, ON_3dVector(20, 20, 20)));
        dn::SdfNode s = part54(dn::SdfShape::Sphere, ON_3dVector(8, 8, 8), ON_3dVector(0, 0, 10));
        s.blend = 2;
        x.root.children.push_back(s);
        return x;
    }();
    const auto rt = dn::sdfExactMesh(touch);
    std::printf("  54A touching the edges: %s\n", rt.text().c_str());
    CHECK(rt.ok() && rt.nakedEdges == 0 && naked54(rt.mesh, 6) == 0);

    // A ball exactly one blend away from the box (the band is a single point): two closed bodies.
    dn::SdfTree apart;
    apart.root.children.push_back(part54(dn::SdfShape::Box, ON_3dVector(8, 8, 8)));
    dn::SdfNode s2 = part54(dn::SdfShape::Sphere, ON_3dVector(3, 3, 3), ON_3dVector(0, 0, 8));
    s2.blend = 1;
    apart.root.children.push_back(s2);
    apart.resolution = 64;
    const auto ra = dn::sdfExactMesh(apart);
    std::printf("  54A one blend apart: %s\n", ra.text().c_str());
    CHECK(ra.ok() && ra.nakedEdges == 0 && naked54(ra.mesh, 6) == 0);
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 54B (docs/commands/batch54_plan.md, "54B 面上局部 SDF"): the SdfRegion modifier. An SDF part worked into an
// ordinary object only where a region field says; outside it the object stays exactly as it was.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Fields.h"
#include "core/File3dm.h"
#include "core/Meshing.h"
#include "core/Modifiers.h"
#include "core/ObjectInfo.h"
#include "core/Sdf.h"
#include "core/SdfRegion.h"
#include "core/VoxelField.h"
#include "testing.h"

namespace {

std::unique_ptr<ON_Brep> slab54b(double w = 40, double d = 40, double h = 10)
{
    return std::unique_ptr<ON_Brep>(ON_BrepBox(std::array<ON_3dPoint, 8>{ON_3dPoint(0, 0, 0), ON_3dPoint(w, 0, 0), ON_3dPoint(w, d, 0),
                                                                         ON_3dPoint(0, d, 0), ON_3dPoint(0, 0, h), ON_3dPoint(w, 0, h),
                                                                         ON_3dPoint(w, d, h), ON_3dPoint(0, d, h)}
                                                   .data()));
}

ON_Mesh slabMesh54b()
{
    auto b = slab54b();
    dn::MeshSettings ms;
    ms.maxDeviation = 0.01;
    ON_Mesh m = dn::closedMesh(*b, ms);
    m.ConvertQuadsToTriangles();
    return m;
}

dn::SdfObject ball54b(double r, ON_3dPoint at)
{
    dn::SdfObject o;
    dn::SdfNode n;
    n.shape = dn::SdfShape::Sphere;
    n.size = ON_3dVector(r, r, r);
    n.name = "Ball";
    o.tree.root.children.push_back(n);
    o.toWorld = ON_Xform::TranslationTransformation(ON_3dVector(at));
    return o;
}

dn::FieldDef sphereField54b(ON_3dPoint at, double r, double falloff)
{
    dn::FieldDef f;
    dn::FieldLayer l;
    l.id = "f1";
    l.kind = dn::FieldKind::Sphere;
    l.frame = ON_Plane(at, ON_3dVector::ZAxis);
    l.radius = r;
    l.falloff = falloff;
    f.layers.push_back(l);
    f.nextId = 2;
    return f;
}

int naked54b(const ON_Mesh& m)
{
    ON_Mesh c(m);
    c.CombineIdenticalVertices(true, true);
    const ON_MeshTopology& top = c.Topology();
    int n = 0;
    for (int e = 0; e < top.m_tope.Count(); ++e) n += top.m_tope[e].m_topf_count == 1;
    return n;
}

double topZ54b(const ON_Mesh& m)
{
    double z = -1e300;
    for (int i = 0; i < m.VertexCount(); ++i) z = std::max(z, double(m.Vertex(i).z));
    return z;
}

}  // namespace

// A ball half sunk in a slab's top, blended in: the topology is kept, so Auto displaces; the slab's own points outside
// the region are all there as they were.
TEST(sdf_54b_displace_mesh_bump)
{
    const ON_Mesh base = slabMesh54b();
    const auto part = ball54b(4, ON_3dPoint(20, 20, 10));
    const dn::FieldDef mask = sphereField54b(ON_3dPoint(20, 20, 10), 8, 3);
    dn::SdfRegionSettings s;
    s.blend = 1;
    s.maxDepth = 6;
    s.resolution = 80;
    const auto r = dn::sdfRegionApply(base, part, &mask, s);
    std::printf("    %s\n", r.text().c_str());
    CHECK(r.geometry != nullptr);
    CHECK(r.mode == "Displace");
    CHECK(r.outsideUnchanged && r.outsideChecked > 0);
    const auto* m = ON_Mesh::Cast(r.geometry.get());
    CHECK(m && naked54b(*m) == 0);
    if (m) {
        const double top = topZ54b(*m);
        std::printf("    top %.4f (ball top 14)\n", top);
        CHECK(std::abs(top - 14) < 40.0 / 80);
    }
    // Displace asked: the same.
    s.mode = "Displace";
    CHECK(dn::sdfRegionApply(base, part, &mask, s).mode == "Displace");
}

// Displace and Replace on the same shallow bump agree within a cell.
TEST(sdf_54b_displace_and_replace_agree)
{
    const ON_Mesh base = slabMesh54b();
    const auto part = ball54b(5, ON_3dPoint(20, 20, 7));
    const dn::FieldDef mask = sphereField54b(ON_3dPoint(20, 20, 10), 9, 3);
    dn::SdfRegionSettings s;
    s.blend = 1.5;
    s.maxDepth = 6;
    s.resolution = 80;
    s.mode = "Displace";
    const auto d = dn::sdfRegionApply(base, part, &mask, s);
    s.mode = "Replace";
    const auto r = dn::sdfRegionApply(base, part, &mask, s);
    std::printf("    %s\n    %s\n", d.text().c_str(), r.text().c_str());
    CHECK(d.geometry && r.geometry);
    if (!d.geometry || !r.geometry) return;
    CHECK(r.mode == "Replace" && r.outsideUnchanged && r.outsideChecked > 0);
    const auto* dm = ON_Mesh::Cast(d.geometry.get());
    const auto* rm = ON_Mesh::Cast(r.geometry.get());
    CHECK(dm && rm && naked54b(*rm) == 0);
    if (!dm || !rm) return;
    dn::TriangleTree tt(dn::trianglesOfMeshes({dm}));
    double worst = 0;
    for (int i = 0; i < rm->VertexCount(); ++i) worst = std::max(worst, tt.nearest(rm->Vertex(i)).distance);
    std::printf("    Replace's points from Displace's surface: at most %.4f (cell %.3f)\n", worst, 40.0 / 80);
    CHECK(worst < 40.0 / 80);
}

// A ball floating just above the top, blended: along the normals there are three roots, so Auto replaces (a new
// handle-like bridge) and says why; the result stays closed.
TEST(sdf_54b_auto_replaces_when_topology_changes)
{
    const ON_Mesh base = slabMesh54b();
    const auto part = ball54b(3, ON_3dPoint(20, 20, 14));
    dn::SdfRegionSettings s;
    s.blend = 0.5;
    s.maxDepth = 8;
    s.resolution = 64;
    const auto r = dn::sdfRegionApply(base, part, nullptr, s);
    std::printf("    %s\n", r.text().c_str());
    CHECK(r.geometry && r.mode == "Replace");
    CHECK(r.reason.find("more than one root") != std::string::npos);
    const auto* m = ON_Mesh::Cast(r.geometry.get());
    CHECK(m && naked54b(*m) == 0 && r.outsideUnchanged);
    if (m) CHECK(std::abs(topZ54b(*m) - 17) < 0.2);
    // Displace asked: refused, with the reason.
    s.mode = "Displace";
    const auto d = dn::sdfRegionApply(base, part, nullptr, s);
    CHECK(!d.geometry && d.why.find("more than one root") != std::string::npos);
    // An open surface cannot be replaced.
    ON_Mesh open = base;
    open.m_F.Remove(0);
    open.m_FN.SetCount(0);
    s.mode = "Replace";
    CHECK(!dn::sdfRegionApply(open, part, nullptr, s).geometry);
}

// One NURBS surface stays a NURBS surface: knots put in where the part reaches, control points moved there only.
TEST(sdf_54b_displace_nurbs_surface)
{
    ON_NurbsSurface flat;
    ON_PlaneSurface ps(ON_Plane::World_xy);
    ps.SetExtents(0, ON_Interval(0, 40), true);
    ps.SetExtents(1, ON_Interval(0, 40), true);
    ps.GetNurbForm(flat);
    flat.IncreaseDegree(0, 3);
    flat.IncreaseDegree(1, 3);
    std::unique_ptr<ON_Brep> b(ON_Brep::New());
    ON_NurbsSurface* own = new ON_NurbsSurface(flat);
    b->Create(own);
    const auto part = ball54b(5, ON_3dPoint(20, 20, -2));
    dn::SdfRegionSettings s;
    s.blend = 1;
    s.maxDepth = 6;
    s.resolution = 60;
    const auto r = dn::sdfRegionApply(*b, part, nullptr, s);
    std::printf("    %s\n", r.text().c_str());
    CHECK(r.geometry && r.mode == "Displace");
    const ON_Brep* out = r.geometry ? ON_Brep::Cast(r.geometry.get()) : nullptr;
    CHECK(out && out->m_F.Count() == 1 && out->IsValid());
    if (!out) return;
    const ON_NurbsSurface* ns = ON_NurbsSurface::Cast(out->m_S[0]);
    CHECK(ns != nullptr);
    if (!ns) return;
    std::printf("    %d x %d control points (were 4 x 4), %d moved\n", ns->CVCount(0), ns->CVCount(1), r.moved);
    CHECK(r.moved > 0 && ns->CVCount(0) > 4);
    // The top of the bump where the ball is (3 above the plane), the corners where they were.
    double u = 0, v = 0;
    ON_3dPoint top = ns->PointAt(ns->Domain(0).Mid(), ns->Domain(1).Mid());
    (void)u, (void)v;
    std::printf("    middle z %.4f (3), corner %.3g,%.3g,%.3g\n", top.z, ns->PointAt(0, 0).x, ns->PointAt(0, 0).y, ns->PointAt(0, 0).z);
    CHECK(std::abs(top.z - 3) < 0.1);
    CHECK(ns->PointAt(ns->Domain(0).Min(), ns->Domain(1).Min()).DistanceTo(ON_3dPoint(0, 0, 0)) < 1e-12);
    ON_3dPoint c0, c1;
    ns->GetCV(0, 0, c0);
    ns->GetCV(ns->CVCount(0) - 1, ns->CVCount(1) - 1, c1);
    CHECK(c0 == ON_3dPoint(0, 0, 0) && c1 == ON_3dPoint(40, 40, 0));
    CHECK(r.deviation < 1e-3);
}

// The layer on an object: Part=#id, Mask=#field; it follows the SDF object when that moves, undoes, and is saved.
TEST(sdf_54b_modifier_follows_part_undo_save)
{
    dn::Document doc;
    const dn::ObjectId slab = doc.add(slabMesh54b());
    dn::SdfObject part = ball54b(4, ON_3dPoint(20, 20, 10));
    const dn::ObjectId sdf = doc.add(dn::sdfObjectMesh(part.tree, part.toWorld));
    const dn::ObjectId field = dn::addField(doc, sphereField54b(ON_3dPoint(20, 20, 10), 8, 3), "Region");
    CHECK(slab && sdf && field);
    auto st = dn::stackOf(doc, *doc.find(slab));
    auto n = dn::editedCopy(*st, st->layers.size());
    n->layers.push_back(dn::defaultModifier(dn::ModKind::SdfRegion, *doc.find(slab)->geometry, ON_Plane::World_xy));
    n->layers.back().id = "m" + std::to_string(n->nextId++);
    std::string why;
    dn::Modifier& m = n->layers.back();
    CHECK(dn::setParam(m, "Part", "#" + std::to_string(sdf), &doc, why));
    CHECK(dn::setParam(m, "Mask", "#" + std::to_string(field), &doc, why));
    CHECK(dn::setParam(m, "Blend", "1", &doc, why));
    CHECK(dn::setParam(m, "MaxDepth", "8", &doc, why));
    CHECK(!dn::setParam(m, "Mode", "Sideways", &doc, why));
    CHECK(!dn::setParam(m, "Part", "#" + std::to_string(slab), &doc, why));  // not an SDF object
    doc.beginUndo("SdfRegion");
    CHECK(dn::applyStack(doc, slab, n, &why));
    doc.endUndo();
    const auto* res = ON_Mesh::Cast(doc.find(slab)->geometry.get());
    CHECK(res && std::abs(topZ54b(*res) - 14) < 0.6);
    const std::string text = dn::modifiersInfo(*doc.find(slab), &doc).json();
    CHECK(text.find("SdfRegion") != std::string::npos && text.find("Displace") != std::string::npos);
    // The ball moved up 2: the bump follows.
    doc.beginUndo("Move ball");
    part.toWorld = ON_Xform::TranslationTransformation(ON_3dVector(20, 20, 12));
    CHECK(doc.replace(sdf, dn::sdfObjectMesh(part.tree, part.toWorld)));
    doc.endUndo();
    res = ON_Mesh::Cast(doc.find(slab)->geometry.get());
    std::printf("    top after the ball moved up 2: %.3f (16)\n", res ? topZ54b(*res) : -1);
    CHECK(res && std::abs(topZ54b(*res) - 16) < 0.6);
    // Saved and read back: the layer and its part are kept.
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_sdf_54b.3dm").string();
    CHECK(dn::write3dm(doc, path));
    dn::Document again;
    CHECK(dn::read3dm(again, path));
    std::filesystem::remove(path);
    bool kept = false;
    for (const auto& o : again.objects())
        if (o.modifiers && !o.modifiers->layers.empty() && o.modifiers->layers.back().kind == dn::ModKind::SdfRegion)
            kept = o.modifiers->layers.back().param("Shape")->geometry != nullptr;
    CHECK(kept);
    // Undo twice: the plain slab.
    CHECK(doc.undo());
    CHECK(doc.undo());
    res = ON_Mesh::Cast(doc.find(slab)->geometry.get());
    CHECK(res && std::abs(topZ54b(*res) - 10) < 1e-9);
}

// A flat ring floating just over a box's top, blended: a handle-like loop joined on (Replace), closed.
TEST(sdf_54b_ring_handle_closed)
{
    auto box = slab54b();
    dn::SdfObject ring;
    dn::SdfNode n;
    n.shape = dn::SdfShape::Torus;
    n.size = ON_3dVector(7, 2.1, 0);
    ring.tree.root.children.push_back(n);
    ring.toWorld = ON_Xform::TranslationTransformation(ON_3dVector(20, 20, 13));
    dn::SdfRegionSettings s;
    s.blend = 1.5;
    s.maxDepth = 8;
    s.resolution = 96;
    const auto r = dn::sdfRegionApply(*box, ring, nullptr, s);
    std::printf("    %s\n", r.text().c_str());
    CHECK(r.geometry && r.mode == "Replace");
    const auto* m = r.geometry ? ON_Mesh::Cast(r.geometry.get()) : nullptr;
    const int nk = m ? naked54b(*m) : -1;
    std::printf("    naked edges %d\n", nk);
    CHECK(nk == 0);
}

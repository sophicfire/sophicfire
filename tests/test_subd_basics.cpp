// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SubD display, primitives, ToSubD and ToNURBS (docs/commands/subd_basics.md, section 5).
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <initializer_list>
#include <string>

#include "core/CommandRunner.h"
#include "core/ControlPoints.h"
#include "core/Export.h"
#include "core/File3dm.h"
#include "core/Measure.h"
#include "core/Meshing.h"
#include "core/MeshPrimitives.h"
#include "core/Picking.h"
#include "core/SketchModel.h"
#include "core/SubD.h"
#include "core/commands/SubDCommands.h"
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
        for (auto k : {dn::PrimitiveShape::Kind::Box, dn::PrimitiveShape::Kind::Plane, dn::PrimitiveShape::Kind::Sphere,
                       dn::PrimitiveShape::Kind::Cylinder, dn::PrimitiveShape::Kind::Cone, dn::PrimitiveShape::Kind::TruncatedCone,
                       dn::PrimitiveShape::Kind::Torus, dn::PrimitiveShape::Kind::Ellipsoid})
            dn::SubDPrimitiveCommand::remembered(k) = [k] {
                dn::SubDFaceCounts c;
                if (k == dn::PrimitiveShape::Kind::Cylinder || k == dn::PrimitiveShape::Kind::Cone ||
                    k == dn::PrimitiveShape::Kind::TruncatedCone)
                    c.vertical = 2;
                return c;
            }();
        dn::SubDConvertCommand::sharpCorners() = false;
        dn::SubDConvertCommand::deleteInput() = true;
    }
    void type(std::initializer_list<const char*> words)
    {
        for (const char* w : words) run.typed(w);
    }
    const dn::Object* last() const { return doc.objects().empty() ? nullptr : &doc.objects().back(); }
    const ON_SubD* subd() const { return last() ? ON_SubD::Cast(last()->geometry.get()) : nullptr; }
};

std::string tempFile(const char* name) { return (std::filesystem::temp_directory_path() / name).string(); }

// The farthest and nearest any limit mesh vertex is from `c`.
std::pair<double, double> radii(const ON_Mesh& m, const ON_3dPoint& c)
{
    double lo = 1e300, hi = 0;
    for (int i = 0; i < m.m_V.Count(); ++i) {
        const double d = ON_3dPoint(m.m_V[i]).DistanceTo(c);
        lo = std::min(lo, d), hi = std::max(hi, d);
    }
    return {lo, hi};
}

double brepArea(const ON_Brep& b) { return dn::brepArea(b).value; }

}  // namespace

TEST(subd_1_file_shown)
{
    // A SubD written by openNURBS (as Rhino would write one), read back: shown, smooth, nothing "not shown".
    ON_3dPoint c[8] = {P(0, 0, 0), P(4, 0, 0), P(4, 4, 0), P(0, 4, 0), P(0, 0, 4), P(4, 0, 4), P(4, 4, 4), P(0, 4, 4)};
    std::unique_ptr<ON_SubD> box(ON_SubD::CreateSubDBox(c, ON_SubDEdgeTag::Smooth, 1, 1, 1, nullptr));
    CHECK(box && box->IsValid() && box->FaceCount() == 6);
    ONX_Model model;
    model.AddDefaultLayer(nullptr, ON_Color::Black);
    ON_3dmObjectAttributes attrs;
    model.AddModelGeometryComponent(box.get(), &attrs);
    const std::string path = tempFile("dnurbs_subd_written.3dm");
    CHECK(model.Write(path.c_str(), 0, nullptr));
    dn::Document doc;
    CHECK(dn::read3dm(doc, path));
    CHECK(doc.objects().size() == 1 && dn::notShownSummary(doc).empty());
    const dn::Object& o = doc.objects().front();
    CHECK(dn::canShow(*o.geometry) && doc.isSelectable(o));
    const auto mesh = dn::cachedMesh(o.geometry);
    CHECK(mesh && mesh->faces.size() == 6u * 256u);  // 6 faces, subdivided 4 times
    // Smooth: the limit surface lies inside the net, round (a cube's net gives a near-sphere-like blob), symmetric.
    const auto sm = dn::cachedSubDMesh(o.geometry);
    CHECK(sm && sm->IsClosed());
    if (sm) {
        const auto [lo, hi] = radii(*sm, P(2, 2, 2));
        CHECK(lo > 1.6 && hi < 1.8);
        ON_BoundingBox bb = sm->BoundingBox();
        CHECK(std::abs(bb.m_min.x - (4 - bb.m_max.x)) < 1e-9 && bb.m_min.x > 0.3);
    }
    CHECK(dn::cachedWire(o.geometry)->size() == 12);  // a line over each of the net's 12 edges
    CHECK(dn::objectLabel(doc, o.id).find("SubD") == 0);
    std::filesystem::remove(path);
}

TEST(subd_2_box_to_nurbs)
{
    Session s;
    s.type({"SubDBox", "0,0,0", "2,2,0", "2"});
    const ON_SubD* sd = s.subd();
    CHECK(!s.run.active() && sd);
    if (!sd) return;
    CHECK(sd->FaceCount() == 24 && sd->VertexCount() == 26 && sd->IsSolid());
    const ON_Mesh limit = dn::subdSurfaceMesh(*sd, 4);
    const double meshArea = dn::meshFacesArea(limit);
    CHECK(limit.IsClosed() && meshArea > 10 && meshArea < 24);
    s.type({"ToNURBS"});
    const ON_Brep* b = s.last() ? ON_Brep::Cast(s.last()->geometry.get()) : nullptr;
    CHECK(b && s.doc.objects().size() == 1);  // DeleteInput=Yes: the SubD is replaced
    if (!b) return;
    CHECK(b->m_F.Count() == 24 && b->IsSolid() && b->IsValid());
    const double area = brepArea(*b);
    CHECK(std::abs(area - meshArea) / meshArea < 0.01);
    // One undo step brings the SubD back.
    CHECK(s.doc.undo() && s.subd() && s.doc.objects().size() == 1);
}

TEST(subd_3_drag_point_live)
{
    Session s;
    s.type({"SubDBox", "0,0,0", "2,2,0", "2"});
    const dn::Object* o = s.last();
    CHECK(o && ON_SubD::Cast(o->geometry.get()));
    if (!o) return;
    const dn::ObjectId id = o->id;
    s.doc.setSelection({id});
    s.type({"PointsOn"});
    CHECK(s.doc.pointsOn(id) && s.said.find("Control points on for 1 SubD object.") != std::string::npos);
    const auto pts = dn::controlPoints(*o->geometry);
    CHECK(pts.size() == 26 && dn::controlPolygons(*o->geometry).size() == 48);
    // The top middle point (2 x 2 faces on top: the one in the middle of the top).
    int top = -1;
    for (size_t i = 0; i < pts.size(); ++i)
        if (pts[i].DistanceTo(P(1, 1, 2)) < 1e-9) top = int(i);
    CHECK(top >= 0);
    if (top < 0) return;
    const double before = dn::subdSurfaceMesh(*ON_SubD::Cast(o->geometry.get())).BoundingBox().m_max.z;
    // What a drag shows each time the mouse moves: the moved SubD's curves (made in milliseconds).
    const auto t0 = std::chrono::steady_clock::now();
    auto moved = dn::withPointsTransformed(*o->geometry, {top}, ON_Xform::TranslationTransformation(0, 0, 3));
    const auto wire = moved ? dn::wireframe(*moved) : std::vector<std::vector<ON_3dPoint>>{};
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK(moved && ON_SubD::Cast(moved.get()) && !wire.empty() && ms < testing::loadScaled(200));
    if (!moved) return;
    const double after = dn::subdSurfaceMesh(*ON_SubD::Cast(moved.get())).BoundingBox().m_max.z;
    CHECK(after > before + 0.5);
    s.doc.beginUndo("Drag control points");
    CHECK(s.doc.replace(id, *moved));
    s.doc.endUndo();
    CHECK(dn::controlPoints(*s.doc.find(id)->geometry)[size_t(top)].DistanceTo(P(1, 1, 5)) < 1e-9);
    CHECK(s.doc.undo() && dn::controlPoints(*s.doc.find(id)->geometry)[size_t(top)].DistanceTo(P(1, 1, 2)) < 1e-9);
}

TEST(subd_4_to_subd_corners)
{
    Session s;
    std::array<ON_3dPoint, 8> c = {P(0, 0, 0), P(4, 0, 0), P(4, 4, 0), P(0, 4, 0), P(0, 0, 4), P(4, 0, 4), P(4, 4, 4), P(0, 4, 4)};
    auto box = dn::meshBox(c, 2, 2, 2);
    CHECK(box != nullptr);
    if (!box) return;
    const dn::ObjectId a = s.doc.add(*box);
    s.doc.setSelection({a});
    s.type({"ToSubD"});
    const ON_SubD* smooth = s.subd();
    CHECK(smooth && smooth->FaceCount() == 24 && smooth->IsSolid());
    if (!smooth) return;
    // Rounded: the box's corners pulled in (the middles of its sides stay on them: a 2 x 2 net's middle point).
    auto nearestTo = [](const ON_Mesh& m, const ON_3dPoint& p) {
        double best = 1e300;
        for (int i = 0; i < m.m_V.Count(); ++i) best = std::min(best, ON_3dPoint(m.m_V[i]).DistanceTo(p));
        return best;
    };
    CHECK(nearestTo(dn::subdSurfaceMesh(*smooth), P(4, 4, 4)) > 0.5);
    s.doc.undo();
    s.doc.clearSelection();
    s.type({"ToSubD", "Corners=Sharp"});
    CHECK(s.run.active());
    s.doc.setSelection({a});
    s.type({""});
    const ON_SubD* sharp = s.subd();
    CHECK(sharp && sharp != smooth);
    if (!sharp) return;
    const ON_Mesh sm = dn::subdSurfaceMesh(*sharp);
    const ON_BoundingBox hb = sm.BoundingBox();
    CHECK(hb.m_min.DistanceTo(P(0, 0, 0)) < 1e-6 && hb.m_max.DistanceTo(P(4, 4, 4)) < 1e-6);
    // Sharp corners: a corner of the box is a point of the smooth surface.
    CHECK(nearestTo(sm, P(4, 4, 4)) < 1e-9);
}

TEST(subd_5_save_round_trip)
{
    Session s;
    s.type({"SubDSphere", "0,0,0", "5"});
    const ON_SubD* sd = s.subd();
    CHECK(sd != nullptr);
    if (!sd) return;
    const auto pts = dn::subdControlPoints(*sd);
    const std::string path = tempFile("dnurbs_subd_round.3dm");
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const ON_SubD* r = back.objects().size() == 1 ? ON_SubD::Cast(back.objects().front().geometry.get()) : nullptr;
    CHECK(r && r->FaceCount() == sd->FaceCount());
    if (r) {
        const auto q = dn::subdControlPoints(*r);
        bool same = q.size() == pts.size();
        for (size_t i = 0; same && i < q.size(); ++i) same = q[i].DistanceTo(pts[i]) < 1e-12;
        CHECK(same);
    }
    std::filesystem::remove(path);
}

TEST(subd_6_primitives)
{
    Session s;
    // QuadSphere: 6 x 2 x 2 faces, the smooth surface on the sphere within 1 % of the radius.
    s.type({"SubDSphere", "1,2,3", "10"});
    const ON_SubD* sd = s.subd();
    CHECK(sd && sd->FaceCount() == 24 && sd->IsSolid());
    if (sd) {
        const auto [lo, hi] = radii(dn::subdSurfaceMesh(*sd), P(1, 2, 3));
        CHECK(lo > 9.9 && hi < 10.1);
    }
    s.type({"SubDSphere", "Type=GlobeSphere", "30,0,0", "10"});
    sd = s.subd();
    CHECK(sd && sd->FaceCount() == 32 && sd->IsSolid());
    if (sd) {
        const auto [lo, hi] = radii(dn::subdSurfaceMesh(*sd), P(30, 0, 0));
        CHECK(lo > 9.8 && hi < 10.2);
    }
    s.type({"SubDCylinder", "60,0,0", "5", "8"});
    sd = s.subd();
    CHECK(sd && sd->IsSolid());
    if (sd) {
        // The rim is a crease: the top runs flat out to it.
        const ON_BoundingBox bb = dn::subdSurfaceMesh(*sd).BoundingBox();
        CHECK(std::abs(bb.m_max.z - 8) < 0.05 && std::abs(bb.m_min.z) < 0.05 && std::abs(bb.m_max.x - 65) < 0.1);
    }
    s.type({"SubDCone", "80,0,0", "5", "8"});
    CHECK(s.subd() && s.subd()->IsSolid());
    s.type({"SubDTruncatedCone", "100,0,0", "5", "8", "2"});
    CHECK(s.subd() && s.subd()->IsSolid());
    s.type({"SubDTorus", "130,0,0", "10", "3"});
    sd = s.subd();
    CHECK(sd && sd->IsSolid() && sd->FaceCount() == 32);
    if (sd) {
        const ON_BoundingBox bb = dn::subdSurfaceMesh(*sd).BoundingBox();
        CHECK(std::abs(bb.m_max.z - 3) < 0.1 && std::abs(bb.m_max.x - 143) < 0.15);
    }
    // Round corners (the user, 2026-12-14: a SubDPlane looked the same flat and smooth): the sides' middles stay.
    s.type({"SubDPlane", "Corners=Round", "0,40,0", "10,46,0"});
    sd = s.subd();
    CHECK(sd && sd->IsValid() && sd->FaceCount() == 4);
    if (sd) {
        const ON_Mesh m = dn::subdSurfaceMesh(*sd);
        double corner = 1e9, side = 1e9;
        for (int i = 0; i < m.VertexCount(); ++i) corner = std::min(corner, m.Vertex(i).DistanceTo(P(0, 40, 0))), side = std::min(side, m.Vertex(i).DistanceTo(P(5, 40, 0)));
        CHECK(corner > 0.5 && side < 1e-9);
        CHECK(dn::subdControlNetMesh(*sd).BoundingBox().m_min.DistanceTo(P(0, 40, 0)) < 1e-9);
    }
    s.type({"SubDPlane", "Corners=Sharp", "0,40,0", "10,46,0"});
    sd = s.subd();
    CHECK(sd && sd->FaceCount() == 4 && !sd->IsSolid());
    if (sd) {
        const ON_BoundingBox bb = dn::subdSurfaceMesh(*sd).BoundingBox();
        CHECK(bb.m_min.DistanceTo(P(0, 40, 0)) < 1e-9 && bb.m_max.DistanceTo(P(10, 46, 0)) < 1e-9);
    }
    s.type({"SubDEllipsoid", "0,80,0", "6,80,0", "0,83,0", "2"});
    sd = s.subd();
    CHECK(sd && sd->IsSolid());
    if (sd) {
        const ON_BoundingBox bb = dn::subdSurfaceMesh(*sd).BoundingBox();
        CHECK(std::abs(bb.m_max.x - 6) < 0.1 && std::abs(bb.m_max.y - 83) < 0.06 && std::abs(bb.m_max.z - 2) < 0.04);
    }
}

TEST(subd_7_transform_and_meshes)
{
    Session s;
    s.type({"SubDSphere", "0,0,0", "5"});
    const dn::ObjectId id = s.last()->id;
    s.doc.setSelection({id});
    // Move, and a mirror keeps the faces facing out.
    auto moved = dn::transformedTarget(s.doc, id, ON_Xform::TranslationTransformation(10, 0, 0));
    CHECK(moved && ON_SubD::Cast(moved.get()));
    if (moved) CHECK(std::abs(dn::subdSurfaceMesh(*ON_SubD::Cast(moved.get())).BoundingBox().Center().x - 10) < 1e-6);
    ON_Xform mirror = ON_Xform::MirrorTransformation(ON_PlaneEquation(1, 0, 0, 0));
    auto m = dn::transformedTarget(s.doc, id, mirror);
    CHECK(m && ON_SubD::Cast(m.get()));
    if (m) {
        const ON_Mesh mm = dn::subdSurfaceMesh(*ON_SubD::Cast(m.get()));
        double out = 0;
        for (int f = 0; f < mm.m_F.Count(); ++f) {
            const ON_MeshFace& F = mm.m_F[f];
            const ON_3dPoint c = (ON_3dPoint(mm.m_V[F.vi[0]]) + ON_3dPoint(mm.m_V[F.vi[2]])) * 0.5;
            out += ON_3dVector(mm.m_FN[f]) * (c - ON_3dPoint::Origin);
        }
        CHECK(out > 0);
    }
    // Commands on meshes get the smooth surface.
    const auto me = dn::meshOfObject(s.last()->geometry);
    CHECK(me && me->IsClosed() && me->FaceCount() > 1000);
    CHECK(dn::selectKindAllows(dn::SelectMeshes, *s.last()->geometry) && !dn::selectKindAllows(dn::SelectSurfaces, *s.last()->geometry));
    CHECK(dn::exportMesh(*s.last()->geometry, 1).FaceCount() == me->FaceCount());
    // MeshBooleanUnion takes the SubD's smooth surface: with a mesh box through it, one closed mesh.
    std::array<ON_3dPoint, 8> c = {P(3, -2, -2), P(9, -2, -2), P(9, 2, -2), P(3, 2, -2), P(3, -2, 2), P(9, -2, 2), P(9, 2, 2), P(3, 2, 2)};
    const dn::ObjectId bx = s.doc.add(*dn::meshBox(c, 2, 2, 2));
    s.doc.setSelection({id, bx});
    s.type({"MeshBooleanUnion"});
    const ON_Mesh* u = s.doc.objects().empty() ? nullptr : ON_Mesh::Cast(s.doc.objects().back().geometry.get());
    CHECK(u && u->IsClosed() && u->BoundingBox().m_max.x > 8.9 && u->BoundingBox().m_min.x < -4.9);
}

TEST(subd_8_display_toggle_and_select)
{
    Session s;
    s.type({"SubDBox", "0,0,0", "2,2,0", "2"});
    s.type({"Line", "10,0,0", "12,0,0"});
    s.type({"SubDSphere", "20,0,0", "3"});
    s.doc.clearSelection();
    s.type({"SelSubD"});
    CHECK(s.doc.selected().size() == 2);
    s.type({"SubDDisplayToggle"});
    int flat = 0;
    for (const dn::Object& o : s.doc.objects())
        if (const auto* sd = ON_SubD::Cast(o.geometry.get())) flat += dn::subdShownSmooth(*sd) ? 0 : 1;
    CHECK(flat == 2);
    // Flat: the box draws its 24 net faces, and lines on the net's 48 edges.
    const dn::Object& box = s.doc.objects().front();
    CHECK(dn::cachedMesh(box.geometry) && dn::cachedMesh(box.geometry)->faces.size() == 24 && dn::cachedWire(box.geometry)->size() == 48);
    CHECK(s.doc.undo());
    flat = 0;
    for (const dn::Object& o : s.doc.objects())
        if (const auto* sd = ON_SubD::Cast(o.geometry.get())) flat += dn::subdShownSmooth(*sd) ? 0 : 1;
    CHECK(flat == 0);
}

TEST(subd_9_sphere_mesh_speed)
{
    // A SubD sphere's display mesh is made once (cached): drawing it again costs what a mesh of as many faces does.
    Session s;
    s.type({"SubDSphere", "0,0,0", "5"});
    const auto g = s.last()->geometry;
    const auto t0 = std::chrono::steady_clock::now();
    const auto a = dn::cachedMesh(g);
    const double first = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    const auto t1 = std::chrono::steady_clock::now();
    const auto b = dn::cachedMesh(g);
    const double again = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
    CHECK(a && a == b && again < testing::loadScaled(1.0) && first < testing::loadScaled(500));
    CHECK(a && a->faces.size() == 24u * 256u);
    std::printf("  SubDSphere display mesh: %zu quads, made in %.1f ms\n", a ? a->faces.size() : 0, first);
}

// The user (2026-11-14): SubDBox, ToNURBS, then ToSubD gave a net of tangled triangles (the display mesh). A polysurface
// of untrimmed four-sided faces now becomes a grid on each face: back to the box's 24 quads, the same size; a plain box
// becomes 6 quads.
TEST(subd_to_subd_from_polysurface_faces)
{
    Session s;
    s.type({"SubDBox", "0,0,0", "2,2,0", "2"});
    const ON_BoundingBox before = s.subd() ? dn::subdSurfaceMesh(*s.subd(), 3).BoundingBox() : ON_BoundingBox();
    s.type({"ToNURBS"});
    s.type({"SelAll", "ToSubD"});
    const ON_SubD* back = s.subd();
    CHECK(back != nullptr);
    if (!back) return;
    std::printf("    ToSubD of the ToNURBS box: %u faces, %u vertices\n", back->FaceCount(), back->VertexCount());
    CHECK(back->FaceCount() == 24 && back->IsSolid());
    for (const ON_SubDFace* f = ON_SubDFaceIterator(*back).FirstFace(); f; f = nullptr) CHECK(f->EdgeCount() == 4);
    const ON_BoundingBox after = dn::subdSurfaceMesh(*back, 3).BoundingBox();
    CHECK(after.m_min.DistanceTo(before.m_min) < 0.02 && after.m_max.DistanceTo(before.m_max) < 0.02);

    Session t;
    t.type({"Box", "0,0,0", "10,10,0", "10"});
    t.type({"SelAll", "ToSubD"});
    const ON_SubD* cube = t.subd();
    CHECK(cube && cube->FaceCount() == 6 && cube->IsSolid());
}

// The user (2026-11-16): a Sketch object turns into SubD too, its faces the control net: a hexagonal prism (a Sketch object
// made from a polysurface) gives 8 SubD faces, the two hexagons one face each, not their triangles.
TEST(subd_sketch_to_subd)
{
    Session s;
    ON_Polyline hex;
    for (int k = 0; k < 6; ++k) hex.Append(P(10 * std::cos(k * ON_PI / 3), 10 * std::sin(k * ON_PI / 3)));
    hex.Append(hex[0]);
    ON_Extrusion prism;
    CHECK(prism.SetOuterProfile(new ON_PolylineCurve(hex), true) && prism.SetPathAndUp(P(0, 0, 0), P(0, 0, 5), ON_3dVector::YAxis));
    std::unique_ptr<ON_Brep> b(prism.BrepForm());
    CHECK(b != nullptr);
    if (!b) return;
    const auto id = s.doc.add(*b);
    CHECK(id != 0);
    s.doc.select(id);
    s.run.start("SketchFromPolysurface", "Panels=Quads U=Auto V=Auto");
    CHECK(s.doc.find(id) && dn::isSketchObject(*s.doc.find(id)));
    s.doc.clearSelection();
    s.doc.select(id);
    s.type({"ToSubD"});
    const ON_SubD* sd = s.subd();
    CHECK(sd && sd->FaceCount() == 8);
    std::printf("    Sketch prism to SubD: %u faces\n", sd ? sd->FaceCount() : 0);
}

// Moved or turned, a SubD is shown by what was made for it before, moved along: the same as made again.
TEST(subd_moved_shown_without_making_again)
{
    Session s;
    s.type({"SubDBox", "0,0,0", "10,20", "30"});
    CHECK(s.subd() != nullptr);
    if (!s.subd()) return;
    const dn::ObjectId id = s.last()->id;
    dn::cachedSubDShown(s.last()->geometry);
    ON_Xform turn(1.0), shrink(1.0);
    turn.Rotation(0.7, ON_3dVector(0, 0, 1), P(3, 4));
    const ON_Xform xf = ON_Xform::TranslationTransformation(100, -50, 7) * turn;
    for (const ON_Xform& x : {xf, ON_Xform::DiagonalTransformation(2.0)}) {  // the second is no rigid move: made again
        ON_SubD moved(*s.subd());
        CHECK(moved.Transform(x));
        CHECK(s.doc.replace(id, moved, &x));
        const auto shown = dn::cachedSubDShown(s.last()->geometry);
        const dn::SubDShown fresh = dn::subdSmoothShown(*s.subd(), dn::subdDisplayLevels(*s.subd()));
        CHECK(shown->mesh.VertexCount() == fresh.mesh.VertexCount() && shown->wire.size() == fresh.wire.size());
        CHECK(shown->faceOwner == fresh.faceOwner && shown->wireOwner == fresh.wireOwner);
        double far = 0, turned = 0;
        for (int i = 0; i < fresh.mesh.VertexCount(); ++i) {
            far = std::max(far, shown->mesh.Vertex(i).DistanceTo(fresh.mesh.Vertex(i)));
            turned = std::max(turned, (ON_3dVector(shown->mesh.m_N[i]) - ON_3dVector(fresh.mesh.m_N[i])).Length());
        }
        for (size_t i = 0; i < fresh.wire.size(); ++i)
            for (size_t k = 0; k < fresh.wire[i].size(); ++k) far = std::max(far, shown->wire[i][k].DistanceTo(fresh.wire[i][k]));
        CHECK(far < 1e-4);
        CHECK(turned < 1e-3);
    }
}

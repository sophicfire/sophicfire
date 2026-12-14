// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SDF objects (docs/commands/sdf.md, section 5): distances, meshing, the file, the commands and the nodes.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/File3dm.h"
#include "core/Sdf.h"
#include "core/VoxelField.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeGraph.h"
#include "core/nodes/NodeKinds.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double tol = 1e-6) { return std::abs(a - b) <= tol; }

double meshVolume(const ON_Mesh& m)
{
    double v = 0;
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        auto tri = [&](int a, int b, int c) {
            const ON_3dPoint p = m.Vertex(a), q = m.Vertex(b), r = m.Vertex(c);
            v += ON_DotProduct(ON_3dVector(p), ON_CrossProduct(ON_3dVector(q), ON_3dVector(r))) / 6;
        };
        tri(F.vi[0], F.vi[1], F.vi[2]);
        if (F.IsQuad()) tri(F.vi[0], F.vi[2], F.vi[3]);
    }
    return v;
}

// Every edge has exactly two faces (a closed mesh).
bool closed(const ON_Mesh& m)
{
    const ON_MeshTopology& t = m.Topology();
    for (int e = 0; e < t.m_tope.Count(); ++e)
        if (t.m_tope[e].m_topf_count != 2) return false;
    return t.m_tope.Count() > 0;
}

dn::SdfNode part(dn::SdfShape s, ON_3dVector size, ON_3dVector at = ON_3dVector(0, 0, 0))
{
    dn::SdfNode n;
    n.shape = s;
    n.size = size;
    n.xform = ON_Xform::TranslationTransformation(at);
    return n;
}

// A 2 x 2 x 2 box at the origin smooth-joined with a sphere of radius 1 at (1, 0, 1), blend `k`.
dn::SdfTree boxAndSphere(double k)
{
    dn::SdfTree t;
    t.root.children.push_back(part(dn::SdfShape::Box, ON_3dVector(2, 2, 2)));
    dn::SdfNode s = part(dn::SdfShape::Sphere, ON_3dVector(1, 1, 1), ON_3dVector(1, 0, 1));
    s.blend = k;
    t.root.children.push_back(s);
    return t;
}

}  // namespace

TEST(sdf_distances_primitives)
{
    using dn::SdfShape;
    auto d = [](const dn::SdfNode& n, ON_3dPoint p) { return dn::sdfDistance(n, p); };
    const auto sphere = part(SdfShape::Sphere, ON_3dVector(2, 0, 0));
    CHECK(near(d(sphere, P(3, 0, 0)), 1));
    CHECK(near(d(sphere, P(0, 0, 0)), -2));
    const auto box = part(SdfShape::Box, ON_3dVector(2, 4, 6));
    CHECK(near(d(box, P(2, 0, 0)), 1));
    CHECK(near(d(box, P(0, 0, 0)), -1));  // nearest face is x = 1
    CHECK(near(d(box, P(2, 3, 0)), std::sqrt(2.0)));  // past the edge
    auto rbox = box;
    rbox.rounding = 0.5;
    CHECK(near(d(rbox, P(2, 0, 0)), 1));
    CHECK(d(rbox, P(1, 2, 0)) > 0.1);  // the corner is rounded away
    const auto cyl = part(SdfShape::Cylinder, ON_3dVector(1, 0, 4));
    CHECK(near(d(cyl, P(3, 0, 0)), 2));
    CHECK(near(d(cyl, P(0, 0, 3)), 1));
    CHECK(near(d(cyl, P(0, 0, 0)), -1));
    const auto cap = part(SdfShape::Capsule, ON_3dVector(1, 0, 4));
    CHECK(near(d(cap, P(0, 0, 3)), 1));  // the round end reaches z = 2
    CHECK(near(d(cap, P(2, 0, 0)), 1));
    const auto cone = part(SdfShape::Cone, ON_3dVector(1, 0, 2));
    CHECK(near(d(cone, P(0, 0, -2)), 1));
    CHECK(d(cone, P(0, 0, 0)) < 0);
    CHECK(d(cone, P(0.9, 0, 0.9)) > 0);
    const auto torus = part(SdfShape::Torus, ON_3dVector(3, 1, 0));
    CHECK(near(d(torus, P(3, 0, 0)), -1));
    CHECK(near(d(torus, P(0, 0, 0)), 2));
    const auto plane = part(SdfShape::Plane, ON_3dVector(0, 0, 0));
    CHECK(near(d(plane, P(5, 5, 2)), 2));
    // Extrude: a 2 x 2 square with a 1 x 1 hole, 3 high.
    dn::SdfNode ex = part(SdfShape::Extrude, ON_3dVector(1, 1, 3));
    ex.loops = {{ON_2dPoint(-1, -1), ON_2dPoint(1, -1), ON_2dPoint(1, 1), ON_2dPoint(-1, 1)},
                {ON_2dPoint(-0.5, -0.5), ON_2dPoint(0.5, -0.5), ON_2dPoint(0.5, 0.5), ON_2dPoint(-0.5, 0.5)}};
    CHECK(d(ex, P(0, 0, 1.5)) > 0);          // in the hole
    CHECK(near(d(ex, P(0.75, 0, 1.5)), -0.25));
    CHECK(near(d(ex, P(0.75, 0, 4)), 1));    // above the top
    CHECK(near(d(ex, P(0.75, 0, -0.5)), 0.5));
    // Revolve: a rectangle from r = 1 to 2, z 0..1: a ring.
    dn::SdfNode rev = part(SdfShape::Revolve, ON_3dVector(1, 1, 1));
    rev.loops = {{ON_2dPoint(1, 0), ON_2dPoint(2, 0), ON_2dPoint(2, 1), ON_2dPoint(1, 1)}};
    CHECK(near(d(rev, P(0, 1.5, 0.5)), -0.5));
    CHECK(near(d(rev, P(0, 0, 0.5)), 1));
    // A revolve touching the axis has no surface along it.
    dn::SdfNode rod = part(SdfShape::Revolve, ON_3dVector(1, 1, 1));
    rod.loops = {{ON_2dPoint(0, 0), ON_2dPoint(1, 0), ON_2dPoint(1, 2), ON_2dPoint(0, 2)}};
    CHECK(near(d(rod, P(0, 0, 1)), -1));
}

TEST(sdf_operations_and_blend)
{
    dn::SdfTree hard = boxAndSphere(0);
    dn::SdfTree soft = boxAndSphere(0.6);
    // In the crease between the box's top and the sphere, the blend fills material in (smaller distance).
    const ON_3dPoint crease(-0.1, 0, 1.1);
    CHECK(dn::sdfDistance(soft, crease) < dn::sdfDistance(hard, crease) - 0.05);
    CHECK(near(dn::sdfDistance(hard, P(0, 0, 0)), -1));
    // Subtract: the sphere carved out of the box.
    dn::SdfTree sub = hard;
    sub.root.children[1].op = dn::SdfOp::Subtract;
    CHECK(dn::sdfDistance(sub, P(1, 0, 1)) > 0);
    CHECK(dn::sdfDistance(sub, P(-0.5, 0, -0.5)) < 0);
    // Intersect: only where both are.
    dn::SdfTree in = hard;
    in.root.children[1].op = dn::SdfOp::Intersect;
    CHECK(dn::sdfDistance(in, P(0.5, 0, 0.5)) < 0);
    CHECK(dn::sdfDistance(in, P(-0.8, 0, -0.8)) > 0);
    // Emboss raises a band no higher than its depth; deboss carves no deeper.
    dn::SdfTree em;
    em.root.children.push_back(part(dn::SdfShape::Box, ON_3dVector(4, 4, 2)));
    dn::SdfNode stamp = part(dn::SdfShape::Cylinder, ON_3dVector(1, 0, 10));
    stamp.op = dn::SdfOp::Emboss;
    stamp.depth = 0.3;
    em.root.children.push_back(stamp);
    CHECK(dn::sdfDistance(em, P(0, 0, 1.2)) < 0);   // raised 0.3 above the top (z = 1)
    CHECK(dn::sdfDistance(em, P(0, 0, 1.4)) > 0);
    CHECK(dn::sdfDistance(em, P(1.5, 0, 1.2)) > 0);  // not outside the stamp
    em.root.children[1].op = dn::SdfOp::Deboss;
    CHECK(dn::sdfDistance(em, P(0, 0, 0.8)) > 0);    // carved 0.3 down
    CHECK(dn::sdfDistance(em, P(0, 0, 0.6)) < 0);
    // Push dents the surface by how deep the tool reaches in.
    em.root.children[1] = part(dn::SdfShape::Sphere, ON_3dVector(0.5, 0, 0), ON_3dVector(0, 0, 1));
    em.root.children[1].op = dn::SdfOp::Push;
    em.root.children[1].depth = 0;
    CHECK(dn::sdfDistance(em, P(0, 0, 0.9)) > 0);
    CHECK(dn::sdfDistance(em, P(1.5, 0, 0.9)) < 0);
    // Smooth min / max.
    CHECK(near(dn::sdfSmin(1, 2, 0), 1));
    CHECK(dn::sdfSmin(1, 1, 0.5) < 1);
    CHECK(dn::sdfSmax(1, 1, 0.5) > 1);
}

TEST(sdf_modifiers)
{
    using dn::SdfModKind;
    dn::SdfNode bar = part(dn::SdfShape::Box, ON_3dVector(4, 0.5, 0.5));
    auto with = [&](dn::SdfModifier m) {
        dn::SdfNode n = bar;
        n.mods.push_back(m);
        return n;
    };
    // Round grows the box.
    CHECK(near(dn::sdfDistance(with({SdfModKind::Round, 0.1}), P(2.1, 0, 0)), 0, 1e-9));
    // Shell: hollow, a wall 0.1 thick round the old surface.
    const auto shell = with({SdfModKind::Shell, 0.1});
    CHECK(dn::sdfDistance(shell, P(0, 0, 0)) > 0);
    CHECK(dn::sdfDistance(shell, P(2, 0, 0)) < 0);
    // Twist 90 degrees per unit along z on a tall box: at z = 1 its long side lies along y.
    dn::SdfNode tall = part(dn::SdfShape::Box, ON_3dVector(2, 0.4, 4));
    tall.mods.push_back({SdfModKind::Twist, 90});
    CHECK(dn::sdfDistance(tall, P(0.9, 0, 0)) < 0);
    CHECK(dn::sdfDistance(tall, P(0, 0.9, 1)) < 0);
    CHECK(dn::sdfDistance(tall, P(0.9, 0, 1)) > 0);
    // Bend: a bar along x bent round y lifts its end.
    dn::SdfNode bent = with({SdfModKind::Bend, 20});
    CHECK(dn::sdfDistance(bent, P(1.9, 0, 0)) > 0);
    // Taper: narrower higher up.
    dn::SdfNode tp = part(dn::SdfShape::Box, ON_3dVector(2, 2, 4));
    tp.mods.push_back({SdfModKind::Taper, -0.2});
    CHECK(dn::sdfDistance(tp, P(0.9, 0, 1.5)) > 0);
    CHECK(dn::sdfDistance(tp, P(0.9, 0, -1.5)) < 0);
    // Repeat: copies 3 apart along x.
    dn::SdfNode ball = part(dn::SdfShape::Sphere, ON_3dVector(1, 0, 0));
    ball.mods.push_back({SdfModKind::Repeat, 3, 0, 4, 0});
    CHECK(dn::sdfDistance(ball, P(9, 0, 0)) < 0);
    CHECK(dn::sdfDistance(ball, P(12, 0, 0)) > 0);  // only 4 copies
    CHECK(dn::sdfDistance(ball, P(-3, 0, 0)) > 0);
    // Radial repeat: 6 copies round z.
    dn::SdfNode off = part(dn::SdfShape::Sphere, ON_3dVector(0.5, 0, 0));
    dn::SdfNode ring;
    ring.shape = dn::SdfShape::Group;
    off.xform = ON_Xform::TranslationTransformation(2, 0, 0);
    ring.children.push_back(off);
    ring.mods.push_back({SdfModKind::RadialRepeat, 0, 0, 6, 0});
    CHECK(dn::sdfDistance(ring, P(2 * std::cos(ON_PI / 3), 2 * std::sin(ON_PI / 3), 0)) < 0);
    CHECK(dn::sdfDistance(ring, P(2 * std::cos(ON_PI / 6), 2 * std::sin(ON_PI / 6), 0)) > 0);
    // Mirror: the +x half copied to -x.
    dn::SdfNode one = part(dn::SdfShape::Sphere, ON_3dVector(0.5, 0, 0), ON_3dVector(2, 0, 0));
    dn::SdfNode mir;
    mir.shape = dn::SdfShape::Group;
    mir.children.push_back(one);
    mir.mods.push_back({SdfModKind::Mirror, 0, 0, 0, 0});
    CHECK(dn::sdfDistance(mir, P(-2, 0, 0)) < 0);
    // Noise: bumps no higher than the amount, and smooth.
    dn::SdfNode bumpy = part(dn::SdfShape::Sphere, ON_3dVector(2, 0, 0));
    bumpy.mods.push_back({SdfModKind::Noise, 0.2, 0.5});
    double most = 0;
    for (int i = 0; i < 200; ++i) {
        const double a = i * 0.1, b = i * 0.37;
        const ON_3dPoint p(2 * std::cos(a) * std::cos(b), 2 * std::sin(a) * std::cos(b), 2 * std::sin(b));
        most = std::max(most, std::abs(dn::sdfDistance(bumpy, p)));
    }
    CHECK(most > 0.01 && most <= 0.2 + 1e-9);
}

TEST(sdf_mesh_closed_and_close_to_surface)
{
    dn::SdfTree t = boxAndSphere(0.5);
    dn::SdfMeshSettings s;
    s.resolution = 48;
    const ON_Mesh m = dn::sdfMesh(t, s);
    CHECK(m.FaceCount() > 500);
    CHECK(closed(m));
    double worst = 0;
    for (int i = 0; i < m.VertexCount(); ++i) worst = std::max(worst, std::abs(dn::sdfDistance(t, m.Vertex(i))));
    CHECK(worst < 0.01);
    CHECK(m.HasVertexNormals());
    // A sphere of radius 1 alone: its volume within 2 %.
    dn::SdfTree ball;
    ball.root.children.push_back(part(dn::SdfShape::Sphere, ON_3dVector(1, 0, 0)));
    s.resolution = 40;
    const ON_Mesh bm = dn::sdfMesh(ball, s);
    CHECK(closed(bm));
    CHECK(std::abs(meshVolume(bm) - 4.0 / 3 * ON_PI) < 0.02 * 4.0 / 3 * ON_PI);
    // A plane cutting a sphere in half closes at the cut.
    dn::SdfNode cut = part(dn::SdfShape::Plane, ON_3dVector(0, 0, 0));
    cut.op = dn::SdfOp::Intersect;
    ball.root.children.push_back(cut);
    const ON_Mesh half = dn::sdfMesh(ball, s);
    CHECK(closed(half));
    CHECK(std::abs(meshVolume(half) - 2.0 / 3 * ON_PI) < 0.03 * 2.0 / 3 * ON_PI);
    // Coarse is quicker and smaller.
    s.resolution = 24;
    CHECK(dn::sdfMesh(t, s).FaceCount() < m.FaceCount());
}

TEST(sdf_file_round_trip_and_user_data)
{
    dn::SdfTree t = boxAndSphere(0.4);
    t.root.children[0].mods.push_back({dn::SdfModKind::Twist, 15});
    t.root.children[1].name = "Ball";
    dn::SdfNode g;
    g.shape = dn::SdfShape::Group;
    g.name = "Holes";
    g.op = dn::SdfOp::Subtract;
    g.children.push_back(part(dn::SdfShape::Cylinder, ON_3dVector(0.3, 0, 4)));
    t.root.children.push_back(g);
    t.resolution = 50;
    const std::string bytes = dn::sdfWrite(t);
    CHECK(!bytes.empty());
    const auto back = dn::sdfRead(bytes);
    CHECK(back.has_value());
    CHECK(back->resolution == 50);
    CHECK(back->root.children.size() == 3);
    CHECK(back->root.children[1].name == "Ball");
    CHECK(back->root.children[0].mods.size() == 1 && back->root.children[0].mods[0].kind == dn::SdfModKind::Twist);
    CHECK(back->root.children[2].op == dn::SdfOp::Subtract && back->root.children[2].children.size() == 1);
    CHECK(near(dn::sdfDistance(*back, P(0.3, 0.2, 0.4)), dn::sdfDistance(t, P(0.3, 0.2, 0.4))));
    // The object mesh carries the tree; a move takes it along.
    const ON_Xform at = ON_Xform::TranslationTransformation(10, 0, 0);
    ON_Mesh m = dn::sdfObjectMesh(t, at, true);
    CHECK(m.FaceCount() > 0);
    CHECK(dn::isSdf(m));
    m.Transform(ON_Xform::TranslationTransformation(0, 5, 0));
    const auto o = dn::sdfOf(m);
    CHECK(o.has_value());
    CHECK(near((o->toWorld * ON_3dPoint::Origin).x, 10) && near((o->toWorld * ON_3dPoint::Origin).y, 5));
    // Edited as a mesh (a point added): no longer an SDF.
    ON_Mesh edited = m;
    edited.SetVertex(edited.VertexCount(), ON_3dPoint(0, 0, 0));
    CHECK(!dn::isSdf(edited));
}

TEST(sdf_push_pull_and_tree_edits)
{
    dn::SdfTree t = boxAndSphere(0);
    // Pull the box's +x face out by 1: x from -1..1 to -1..2.
    CHECK(dn::sdfPushPull(t, {0}, 0, 1));
    CHECK(near(t.root.children[0].size.x, 3));
    CHECK(near(dn::sdfDistance(t.root.children[0], P(2.5, 0, 0)), 0.5));
    CHECK(near(dn::sdfDistance(t.root.children[0], P(-1.5, 0, 0)), 0.5));
    // Push the -z face in by 0.5 (the top stays).
    CHECK(dn::sdfPushPull(t, {0}, 5, -0.5));
    CHECK(near(dn::sdfDistance(t.root.children[0], P(0, 0, 1.5)), 0.5));
    CHECK(near(dn::sdfDistance(t.root.children[0], P(0, 0, -1)), 0.5));
    CHECK(!dn::sdfPushPull(t, {1}, 0, 1));  // a sphere has no faces
    // The ray finds the box's +x face.
    const auto hit = dn::sdfRayHit(t, ON_Line(P(10, 0, 0.2), P(0, 0, 0.2)));
    CHECK(hit.has_value());
    CHECK(hit && hit->part == dn::SdfPath{0} && hit->face == 0);
    CHECK(hit && near(hit->point.x, 2, 1e-4));
    CHECK(!dn::sdfRayHit(t, ON_Line(P(10, 50, 0), P(0, 50, 0))).has_value());
    // Duplicate, move, group, remove.
    auto d = dn::sdfDuplicate(t, {1});
    CHECK(d && *d == dn::SdfPath{2});
    CHECK(t.root.children.size() == 3);
    auto mv = dn::sdfMove(t, {2}, -2);
    CHECK(mv && *mv == dn::SdfPath{0});
    auto g = dn::sdfGroup(t, {0});
    CHECK(g && sdfAt(t, {0})->isGroup() && sdfAt(t, {0, 0})->shape == dn::SdfShape::Sphere);
    const auto in = dn::sdfInsert(t, {0}, dn::sdfDefaultPart(dn::SdfShape::Torus, 1, &t));
    CHECK(in == (dn::SdfPath{0, 1}));
    CHECK(dn::sdfPartCount(t) == 4);
    auto r = dn::sdfRemove(t, {0, 1});
    CHECK(r && dn::sdfPartCount(t) == 3);
    CHECK(dn::sdfPathText({2, 0}) == "2/0");
    CHECK(dn::sdfPathRead("2/0") == (dn::SdfPath{2, 0}));
    CHECK(dn::sdfPathRead("") == dn::SdfPath{});
    CHECK(!dn::sdfPathRead("a/1").has_value());
}

TEST(sdf_field_from_mesh)
{
    // A closed mesh of a sphere, sampled, gives a distance negative inside, about the radius' error.
    dn::SdfTree ball;
    ball.root.children.push_back(part(dn::SdfShape::Sphere, ON_3dVector(2, 0, 0)));
    dn::SdfMeshSettings s;
    s.resolution = 40;
    const ON_Mesh m = dn::sdfMesh(ball, s);
    std::string why;
    auto f = dn::sdfFieldFromMeshes({&m}, 48, &why);
    CHECK(f != nullptr);
    dn::SdfNode fp;
    fp.shape = dn::SdfShape::Field;
    fp.field = f;
    CHECK(dn::sdfDistance(fp, P(0, 0, 0)) < -1.5);
    CHECK(near(dn::sdfDistance(fp, P(2.5, 0, 0)), 0.5, 0.15));
    CHECK(dn::sdfDistance(fp, P(10, 0, 0)) > 7);  // outside the grid: still growing
    dn::SdfTree t;
    t.root.children.push_back(fp);
    const auto back = dn::sdfRead(dn::sdfWrite(t));
    CHECK(back && back->root.children[0].field && back->root.children[0].field->count() == f->count());
}

namespace {

std::vector<dn::ObjectId> sdfObjects(const dn::Document& doc)
{
    std::vector<dn::ObjectId> ids;
    for (const auto& o : doc.objects())
        if (o.geometry && dn::isSdf(*o.geometry)) ids.push_back(o.id);
    return ids;
}

std::optional<dn::SdfObject> sdfIn(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    return o && o->geometry ? dn::sdfOf(*o->geometry) : std::nullopt;
}

// SDFNew a box of side 4 at the origin, then SDFAdd a sphere of radius 1.5 at (2, 0, 4) with blend 0.8.
dn::ObjectId boxThenBall(dn::Document& doc, dn::CommandRunner& run)
{
    run.start("SDFNew", "Shape=Box Op=Union Blend=0");
    run.input(dn::Input::picked(P(0, 0, 2)));  // batch 31C: a box is centred on the point (it stood on it): z 0..4
    run.input(dn::Input::typed("4"));
    CHECK(!run.active());
    const auto ids = sdfObjects(doc);
    CHECK(ids.size() == 1);
    if (ids.empty()) return 0;
    doc.setSelection({ids[0]});
    run.start("SDFAdd", "Shape=Sphere Blend=0.8");
    run.input(dn::Input::picked(P(2, 0, 4)));
    run.input(dn::Input::typed("1.5"));
    CHECK(!run.active());
    return ids[0];
}

}  // namespace

// Rows 8 and 9: a box smooth-joined with a ball, the blend changed live then for good, a twist, undo, save and reopen,
// SDFToMesh.
TEST(sdf_8_commands_box_ball_blend_twist_undo)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const dn::ObjectId id = boxThenBall(doc, run);
    CHECK(sdfObjects(doc).size() == 1);
    auto o = sdfIn(doc, id);
    CHECK(o && o->tree.root.children.size() == 2);
    CHECK(o && o->tree.root.children[1].shape == dn::SdfShape::Sphere && near(o->tree.root.children[1].blend, 0.8));
    // The box centred at z = 2: its bottom at z = 0, its top at z = 4.
    CHECK(o && near(dn::sdfDistance(o->tree, P(0, 0, -1)), 1, 1e-6));
    const size_t steps = doc.undoNames().size();
    // SDFEdit: choose the ball, drag the blend live (no undo step), then let go (one step).
    doc.setSelection({id});
    run.start("SDFEdit");
    CHECK(run.active() && dn::sdfEditState().active && dn::sdfEditState().object == id);
    run.typed("Part=1");
    CHECK(dn::sdfEditState().selected == dn::SdfPath{1});
    const int facesBefore = ON_Mesh::Cast(doc.find(id)->geometry.get())->FaceCount();
    run.input(dn::Input::typed("~Blend=1.5"));
    CHECK(doc.undoNames().size() == steps);
    const int facesLive = ON_Mesh::Cast(doc.find(id)->geometry.get())->FaceCount();
    // Coarse while dragging (修正 2026-11-19: the idle mesh is reduced, so it may have fewer faces than the coarse one).
    {
        auto live = sdfIn(doc, id);
        CHECK(live && facesLive == dn::sdfObjectMesh(live->tree, live->toWorld, true).FaceCount() && facesLive != facesBefore);
    }
    run.input(dn::Input::typed("Blend=1.5"));
    CHECK(doc.undoNames().size() == steps + 1);
    o = sdfIn(doc, id);
    CHECK(o && near(o->tree.root.children[1].blend, 1.5));
    // A twist on the whole object.
    run.typed("Part=Root");
    run.typed("Modifier=Twist");
    o = sdfIn(doc, id);
    CHECK(o && o->tree.root.mods.size() == 1 && o->tree.root.mods[0].kind == dn::SdfModKind::Twist);
    run.typed("ModA=0,10");
    o = sdfIn(doc, id);
    CHECK(o && near(o->tree.root.mods[0].a, 10));
    CHECK(doc.undoNames().size() == steps + 3);
    // Moving the ball by the gumball's transform (in the model).
    run.typed("Part=1");
    run.input(dn::Input::typed("~Transform=1,0,0,1,0,1,0,0,0,0,1,0,0,0,0,1"));
    run.input(dn::Input::typed("~Transform=1,0,0,2,0,1,0,0,0,0,1,0,0,0,0,1"));  // the whole move so far, not added up
    run.input(dn::Input::typed("Transform=1,0,0,2,0,1,0,0,0,0,1,0,0,0,0,1"));
    o = sdfIn(doc, id);
    CHECK(o && near((dn::sdfToTree(o->tree, {1}) * ON_3dPoint::Origin).x, 4, 1e-9));
    run.input(dn::Input::enter());
    CHECK(!run.active() && !dn::sdfEditState().active);
    // Undo the move, the twist value, the twist, the blend: back to 0.8, no modifiers.
    for (int i = 0; i < 4; ++i) CHECK(doc.undo());
    o = sdfIn(doc, id);
    CHECK(o && near(o->tree.root.children[1].blend, 0.8) && o->tree.root.mods.empty());
    CHECK(doc.redo());
    o = sdfIn(doc, id);
    CHECK(o && near(o->tree.root.children[1].blend, 1.5));
    // Mesh and SubD.
    doc.setSelection({id});
    run.start("SDFToMesh", "Output=Mesh");
    run.input(dn::Input::enter());
    CHECK(doc.objects().size() == 2);
    const auto* m = ON_Mesh::Cast(doc.objects().back().geometry.get());
    CHECK(m && m->FaceCount() > 100 && !dn::isSdf(*m) && closed(*m));
}

TEST(sdf_9_save_reopen_keeps_tree)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const dn::ObjectId id = boxThenBall(doc, run);
    {
        const dn::Object* o = doc.find(id);
        std::unique_ptr<ON_Geometry> moved(o->geometry->Duplicate());
        const ON_Xform xf = ON_Xform::TranslationTransformation(10, 0, 0);
        moved->Transform(xf);
        CHECK(doc.replace(id, *moved, &xf));
    }
    const auto before = sdfIn(doc, id);
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_sdf.3dm").string();
    CHECK(dn::write3dm(doc, path));
    dn::Document again;
    CHECK(dn::read3dm(again, path));
    const auto ids = sdfObjects(again);
    CHECK(ids.size() == 1);
    const auto after = ids.empty() ? std::nullopt : sdfIn(again, ids[0]);
    CHECK(after && before && after->tree.root.children.size() == 2);
    CHECK(after && before && near(dn::sdfDistance(after->tree, P(1, 0.5, 3.9)), dn::sdfDistance(before->tree, P(1, 0.5, 3.9))));
    CHECK(after && near((after->toWorld * ON_3dPoint::Origin).x, 10));
    // What another program reads: a mesh where the shape is.
    ONX_Model model;
    CHECK(model.Read(path.c_str()));
    int meshes = 0;
    ONX_ModelComponentIterator it(model, ON_ModelComponent::Type::ModelGeometry);
    for (const ON_ModelComponent* c = it.FirstComponent(); c; c = it.NextComponent()) {
        const auto* mg = ON_ModelGeometryComponent::Cast(c);
        const auto* m = mg ? ON_Mesh::Cast(mg->Geometry(nullptr)) : nullptr;
        if (!m) continue;
        ++meshes;
        const ON_BoundingBox b = m->BoundingBox();
        CHECK(near(b.m_min.x, 8, 0.05) && near(b.m_min.z, 0, 0.05) && b.m_max.z > 5);
    }
    CHECK(meshes == 1);
    std::filesystem::remove(path);
    // A second SDFEdit after reopening works on the read tree.
    again.setSelection({ids[0]});
    dn::CommandRunner run2(again);
    run2.start("SDFEdit");
    run2.typed("Part=0");
    run2.typed("Op=Subtract");
    run2.input(dn::Input::enter());
    const auto edited = sdfIn(again, ids[0]);
    CHECK(edited && edited->tree.root.children[0].op == dn::SdfOp::Subtract);
}

TEST(sdf_8b_push_pull_command_and_from_objects)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    run.start("SDFNew", "Shape=Box Op=Union Blend=0");
    run.input(dn::Input::picked(P(0, 0, 1)));  // batch 31C: centred on the point, so z 0..2 as before
    run.input(dn::Input::typed("2"));
    const dn::ObjectId id = sdfObjects(doc).at(0);
    // Drag the +x face (at x = 1) out to x = 3: the cursor's ray passing x = 3 looking down.
    run.start("SDFPushPull");
    const size_t steps = doc.undoNames().size();
    auto drag = [&](int phase, ON_3dPoint from, ON_3dPoint to) {
        run.setCursorRay(ON_Line(from, to), {});
        dn::Input in;
        in.kind = dn::Input::Kind::Drag;
        in.part = phase;
        in.point = to;
        run.input(in);
    };
    drag(0, P(10, 0, 1), P(0, 0, 1));
    drag(1, P(3, -10, 1), P(3, 10, 1));
    CHECK(doc.undoNames().size() == steps);
    drag(2, P(3, -10, 1), P(3, 10, 1));
    CHECK(doc.undoNames().size() == steps + 1);
    auto o = sdfIn(doc, id);
    CHECK(o && near(o->tree.root.children[0].size.x, 4, 1e-6));
    CHECK(o && near(dn::sdfDistance(o->tree, P(-1.5, 0, 1)), 0.5, 1e-6));  // the -x face stayed
    run.typed("1");  // exactly 1 from where that drag began
    o = sdfIn(doc, id);
    CHECK(o && near(o->tree.root.children[0].size.x, 3, 1e-6));
    run.input(dn::Input::enter());
    // SDFFromObjects on the SDF's own mesh made plain.
    ON_Mesh plain = dn::sdfMesh(o->tree, {});
    const dn::ObjectId mid = doc.add(plain);
    doc.setSelection({mid});
    run.start("SDFFromObjects", "Cells=40");
    run.input(dn::Input::enter());
    const auto ids = sdfObjects(doc);
    CHECK(ids.size() == 2);
    const auto f = ids.size() == 2 ? sdfIn(doc, ids[1]) : std::nullopt;
    CHECK(f && f->tree.root.children.size() == 1 && f->tree.root.children[0].shape == dn::SdfShape::Field);
    CHECK(f && dn::sdfDistance(f->tree, P(0, 0, 1)) < -0.5);
}

// Row 10: nodes: a box and a ball smooth-joined, twisted, meshed.
TEST(sdf_10_nodes_box_ball_twist_mesh)
{
    using namespace dn::nodes;
    Graph g;
    Evaluator ev{g};
    EvalContext ctx;
    const NodeId box = g.add("sdf.box"), ball = g.add("sdf.sphere"), uni = g.add("sdf.union"), tw = g.add("sdf.twist"),
                 mesh = g.add("sdf.mesh");
    CHECK(box && ball && uni && tw && mesh);
    CHECK(g.setValue(ball, "Plane", Data{Value::plane(ON_Plane(P(5, 0, 5), ON_3dVector::ZAxis))}));
    CHECK(g.setValue(uni, "Blend", Data{Value::number(2)}));
    CHECK(g.setValue(mesh, "Resolution", Data{Value::integer(32)}));
    CHECK(g.connect(box, "SDF", uni, "A"));
    CHECK(g.connect(ball, "SDF", uni, "B"));
    CHECK(g.connect(uni, "SDF", tw, "SDF"));
    CHECK(g.connect(tw, "SDF", mesh, "SDF"));
    ev.runAll(ctx);
    const NodeState* s = g.state(mesh);
    CHECK(s && s->error.empty());
    const auto* m = s && !s->outputs.empty() && !s->outputs[0].empty() && s->outputs[0][0].asGeometry()
                        ? ON_Mesh::Cast(s->outputs[0][0].asGeometry()->get())
                        : nullptr;
    CHECK(m && m->FaceCount() > 100 && closed(*m));
    CHECK(m && dn::isSdf(*m));  // Keep SDF: baking it gives an SDF object
    const auto t = m ? dn::sdfOf(*m) : std::nullopt;
    CHECK(t && dn::sdfDistance(t->tree, P(5, 0, 5)) < 0);
    CHECK(findKind("sdf.noise") && findKind("sdf.revolve") && findKind("sdf.combine"));
}

// 修正 2026-11-19 (user: several SDFNew shapes could not be made): every shape, at a few sizes, gives a valid mesh (the
// document takes only valid ones).
TEST(sdf_every_shape_makes_a_valid_mesh)
{
    for (double size : {1.0, 10.0, 37.0})
        for (dn::SdfShape s : {dn::SdfShape::Sphere, dn::SdfShape::Box, dn::SdfShape::Cylinder, dn::SdfShape::Capsule,
                               dn::SdfShape::Cone, dn::SdfShape::Torus}) {
            dn::SdfTree t;
            t.root.children.push_back(dn::sdfDefaultPart(s, size, &t));
            const ON_Mesh m = dn::sdfObjectMesh(t, ON_Xform::IdentityTransformation);
            ON_wString w;
            ON_TextLog log(w);
            const bool ok = m.FaceCount() > 0 && m.IsValid(&log);
            if (!ok) std::printf("  %s at %g: %s\n", dn::sdfShapeName(s), size, ON_String(w).Array());
            CHECK(ok);
        }
}

// 修正 2026-11-19 (user: SDF objects heavy and ragged): dual contouring gives closed, valid meshes with straight sharp
// edges and far fewer faces; the points of a box's mesh lie on its surface.
TEST(sdf_11_dual_contour_closed_light_and_on_the_surface)
{
    unsigned seed = 7;
    auto rnd = [&]() {
        seed = seed * 1103515245u + 12345u;
        return double((seed >> 8) & 0xffff) / 65535.0;
    };
    int open = 0, made = 0;
    for (int i = 0; i < 120; ++i) {
        dn::SdfTree t;
        t.root.children.push_back(dn::sdfDefaultPart(dn::SdfShape::Box, 10, &t));
        dn::SdfNode b = dn::sdfDefaultPart(i % 3 == 0 ? dn::SdfShape::Cylinder : i % 2 ? dn::SdfShape::Sphere : dn::SdfShape::Box, 5 + 10 * rnd(), &t);
        b.xform = ON_Xform::TranslationTransformation(ON_3dVector(30 * rnd() - 15, 30 * rnd() - 15, 30 * rnd() - 15));
        b.blend = i % 3 ? 10 * rnd() : 0;
        b.op = i % 5 == 0 ? dn::SdfOp::Subtract : dn::SdfOp::Union;
        t.root.children.push_back(b);
        const ON_Mesh m = dn::sdfMesh(t);
        if (m.FaceCount() == 0) continue;  // all cut away
        ++made;
        if (!m.IsValid() || !closed(m)) ++open;
    }
    std::printf("  %d meshes, %d not closed or not valid\n", made, open);
    CHECK(made > 100 && open == 0);
    dn::SdfTree box;
    box.root.children.push_back(part(dn::SdfShape::Box, ON_3dVector(20, 20, 20)));
    const ON_Mesh m = dn::sdfMesh(box);
    CHECK(m.FaceCount() > 0 && m.FaceCount() < 60000 && closed(m));
    double worst = 0;
    for (int i = 0; i < m.VertexCount(); ++i) worst = std::max(worst, std::abs(dn::sdfDistance(box, ON_3dPoint(m.Vertex(i)))));
    std::printf("  box: %d faces, farthest point %.5f from the surface\n", m.FaceCount(), worst);
    CHECK(worst < 0.01);  // the cells are about 0.33: corners and edges sit on the box
    // The finished mesh (128 cells) reduced where the shape allows: a box's flat sides to few faces.
    const ON_Mesh idle = dn::sdfObjectMesh(box, ON_Xform::IdentityTransformation);
    std::printf("  box idle mesh: %d faces\n", idle.FaceCount());
    dn::SdfMeshSettings fine;
    fine.resolution = box.resolution;
    CHECK(idle.FaceCount() > 0 && idle.FaceCount() < dn::sdfMesh(box, fine).FaceCount() && idle.IsValid());
}

// 修正 2026-11-19 (user: Push/Pull sometimes did nothing): it works on round parts too.
TEST(sdf_12_push_pull_round_parts)
{
    dn::SdfTree t;
    t.root.children.push_back(part(dn::SdfShape::Sphere, ON_3dVector(1, 1, 1)));
    t.root.children.push_back(part(dn::SdfShape::Cylinder, ON_3dVector(1, 1, 2), ON_3dVector(10, 0, 0)));
    // The ray (looking along +x) finds the sphere's side (face 6, facing -x).
    const auto hit = dn::sdfRayHit(t, ON_Line(P(-5, 0, 0), P(5, 0, 0)));
    CHECK(hit && hit->part == dn::SdfPath{0} && hit->face == 6 && near(hit->normal.x, -1, 1e-3));
    // Pulled out by 1 there: the +x side stays at 1, the -x side goes to -2.
    CHECK(hit && dn::sdfPushPull(t, {0}, hit->face, hit->normal, 1));
    CHECK(near(dn::sdfDistance(t, P(1, 0, 0)), 0, 1e-6) && near(dn::sdfDistance(t, P(-2, 0, 0)), 0, 1e-6));
    // The cylinder's top (face 4) pulled up by 1: from -1..1 to -1..2.
    const auto top = dn::sdfRayHit(t, ON_Line(P(10, 0, 5), P(10, 0, -5)));
    CHECK(top && top->part == dn::SdfPath{1} && top->face == 4);
    CHECK(top && dn::sdfPushPull(t, {1}, top->face, top->normal, 1));
    CHECK(near(dn::sdfDistance(t, P(10, 0, 2)), 0, 1e-6) && near(dn::sdfDistance(t, P(10, 0, -1)), 0, 1e-6));
    // Its side pushed in by 0.5 at +x: radius 0.75, the -x side stays at x = 9.
    const auto side = dn::sdfRayHit(t, ON_Line(P(15, 0, 0), P(14, 0, 0)));
    CHECK(side && side->face == 6);
    CHECK(side && dn::sdfPushPull(t, {1}, side->face, side->normal, -0.5));
    CHECK(near(dn::sdfDistance(t, P(9, 0, 0)), 0, 1e-6) && near(dn::sdfDistance(t, P(10.5, 0, 0)), 0, 1e-6));
}

// 修正 2026-11-19 (user: SDFAdd sometimes did nothing; the object stayed yellow while editing): SDFAdd with no SDF object
// selected asks which one (Enter: a new one); SDFEdit shows the object unselected while it runs.
TEST(sdf_13_add_asks_and_edit_unselects)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const dn::ObjectId id = boxThenBall(doc, run);
    doc.clearSelection();
    run.start("SDFAdd", "Shape=Sphere");
    CHECK(run.active() && run.prompt().text.find("SDF object to add the part to") != std::string::npos);
    run.input(dn::Input::enter());  // a new one
    run.input(dn::Input::picked(P(20, 0, 0)));
    run.input(dn::Input::typed("1"));
    CHECK(!run.active() && sdfObjects(doc).size() == 2);
    doc.setSelection({id});
    run.start("SDFEdit");
    CHECK(run.active() && dn::sdfEditState().object == id && doc.selected().empty());
    run.input(dn::Input::enter());
    CHECK(!run.active() && doc.selected() == std::vector<dn::ObjectId>{id});
}

// 修正 2026-11-19 (user: add chamfer and stairs seams): the seams' distances, closed meshes, kept in the file, set by
// SDFEdit.
TEST(sdf_14_chamfer_and_stairs_seams)
{
    // Far from the seam both are the plain minimum; on the 45° cut the chamfer is 0.
    CHECK(near(dn::sdfChamferMin(2, 3, 1), 2) && near(dn::sdfStairsMin(5, 6, 1, 4), 5));
    CHECK(near(dn::sdfChamferMin(0.5, 0.5, 1), 0) && dn::sdfChamferMin(0.2, 0.2, 1) < 0);
    CHECK(near(dn::sdfChamferMax(-2, -3, 1), -2));
    // Stairs never above the plain minimum, and a different shape from the chamfer inside the band.
    bool below = true, differs = false;
    for (double a = -1; a <= 1.5; a += 0.05)
        for (double b = -1; b <= 1.5; b += 0.05) {
            const double st = dn::sdfStairsMin(a, b, 1, 3);
            below = below && st <= std::min(a, b) + 1e-12;
            differs = differs || std::abs(st - dn::sdfChamferMin(a, b, 1)) > 0.05;
        }
    CHECK(below && differs);
    for (dn::SdfBlendStyle style : {dn::SdfBlendStyle::Chamfer, dn::SdfBlendStyle::Stairs})
        for (dn::SdfOp op : {dn::SdfOp::Union, dn::SdfOp::Subtract}) {
            dn::SdfTree t;
            t.root.children.push_back(part(dn::SdfShape::Box, ON_3dVector(4, 4, 4)));
            dn::SdfNode b = part(dn::SdfShape::Box, ON_3dVector(2, 2, 2), ON_3dVector(1, 1, 2));
            b.blend = 0.8, b.blendStyle = style, b.steps = 3, b.op = op;
            t.root.children.push_back(b);
            const ON_Mesh m = dn::sdfMesh(t);
            CHECK(m.FaceCount() > 0 && m.IsValid() && closed(m));
            // Kept in the file.
            const auto back = dn::sdfRead(dn::sdfWrite(t));
            CHECK(back && back->root.children[1].blendStyle == style && back->root.children[1].steps == 3);
        }
    // In the corner where the small box meets the big one's top, the chamfer fills in material.
    dn::SdfTree sharp, cham;
    for (dn::SdfTree* t : {&sharp, &cham}) {
        t->root.children.push_back(part(dn::SdfShape::Box, ON_3dVector(4, 4, 4)));
        dn::SdfNode b = part(dn::SdfShape::Box, ON_3dVector(2, 2, 2), ON_3dVector(0, 0, 3));
        if (t == &cham) b.blend = 0.8, b.blendStyle = dn::SdfBlendStyle::Chamfer;
        t->root.children.push_back(b);
    }
    CHECK(dn::sdfDistance(sharp, P(1.15, 0, 2.15)) > 0 && dn::sdfDistance(cham, P(1.15, 0, 2.15)) < 0);
    // SDFEdit sets them.
    dn::Document doc;
    dn::CommandRunner run(doc);
    const dn::ObjectId id = boxThenBall(doc, run);
    doc.setSelection({id});
    run.start("SDFEdit");
    run.typed("Part=1");
    run.typed("Style=Stairs");
    run.typed("Steps=5");
    run.input(dn::Input::enter());
    const auto o = sdfIn(doc, id);
    CHECK(o && o->tree.root.children[1].blendStyle == dn::SdfBlendStyle::Stairs && o->tree.root.children[1].steps == 5);
}

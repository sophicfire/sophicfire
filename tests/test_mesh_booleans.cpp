// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// MeshBooleanUnion, MeshBooleanDifference, MeshBooleanIntersection, MeshBooleanSplit (docs/commands/mesh_booleans.md,
// section 5).
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Measure.h"
#include "core/MeshBoolean.h"
#include "core/MeshEditing.h"
#include "core/MeshEvenFlat.h"
#include "core/MeshPrimitives.h"
#include "core/MeshWeld.h"
#include "core/commands/MeshBooleanCommands.h"
#include "testing.h"
#include "timing.h"

namespace {

ON_Mesh box(double x0, double y0, double z0, double x1, double y1, double z1, int n = 1)
{
    const std::array<ON_3dPoint, 8> c{ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y0, z0), ON_3dPoint(x1, y1, z0), ON_3dPoint(x0, y1, z0),
                                      ON_3dPoint(x0, y0, z1), ON_3dPoint(x1, y0, z1), ON_3dPoint(x1, y1, z1), ON_3dPoint(x0, y1, z1)};
    return *dn::meshBox(c, n, n, n);
}

ON_Mesh sphere(double r, int vertical, int around, ON_3dPoint at = ON_3dPoint::Origin)
{
    ON_Plane frame = ON_xy_plane;
    frame.origin = at;
    frame.UpdateEquation();
    return *dn::meshEllipsoid(frame, r, r, r, vertical, around);
}

// Closed, every edge shared by two faces (matched by place), and enclosing a positive volume (normals outward).
bool closedOutward(const ON_Mesh& m)
{
    if (m.FaceCount() == 0 || !m.IsClosed() || dn::meshOpenings(m) != 0) return false;
    double v = 0;
    const ON_3dPoint o = m.BoundingBox().Center();
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        const ON_3dPoint a = m.Vertex(F.vi[0]), b = m.Vertex(F.vi[1]), c = m.Vertex(F.vi[2]), d = m.Vertex(F.vi[3]);
        v += ON_CrossProduct(a - o, b - o) * (c - o) / 6;
        if (F.IsQuad()) v += ON_CrossProduct(a - o, c - o) * (d - o) / 6;
    }
    return v > 0;
}

double volume(const ON_Mesh& m) { return dn::meshVolume(m); }

bool near(double a, double b, double tol = 1e-9) { return std::fabs(a - b) <= tol * std::max(1.0, std::fabs(b)); }

}  // namespace

// 1–3: two crossing boxes.
TEST(mesh_boolean_boxes_union_difference_intersection)
{
    const ON_Mesh a = box(0, 0, 0, 2, 2, 2), b = box(1, 1, 1, 3, 3, 3);
    auto u = dn::meshBoolean(a, b, dn::MeshBoolOp::Union);
    CHECK(u.met);
    CHECK(u.meshes.size() == 1);
    CHECK(u.lostFaces == 0);
    if (u.meshes.size() == 1) {
        CHECK(closedOutward(u.meshes[0]));
        CHECK(near(volume(u.meshes[0]), 15));
    }
    auto d = dn::meshBoolean(a, b, dn::MeshBoolOp::Difference);
    CHECK(d.meshes.size() == 1);
    if (d.meshes.size() == 1) {
        CHECK(closedOutward(d.meshes[0]));
        CHECK(near(volume(d.meshes[0]), 7));
    }
    auto i = dn::meshBoolean(a, b, dn::MeshBoolOp::Intersection);
    CHECK(i.meshes.size() == 1);
    if (i.meshes.size() == 1) {
        CHECK(closedOutward(i.meshes[0]));
        CHECK(near(volume(i.meshes[0]), 1));
    }
}

// Boxes in general position, finer meshes, the crossing through faces' diagonals and grid lines.
TEST(mesh_boolean_boxes_general)
{
    const ON_Mesh a = box(0, 0, 0, 2, 2, 2, 3), b = box(0.7, 0.4, 1.3, 2.9, 1.6, 3.1, 2);
    const double va = 8, vb = 2.2 * 1.2 * 1.8, vo = 1.3 * 1.2 * 0.7;
    auto u = dn::meshBoolean(a, b, dn::MeshBoolOp::Union);
    auto d = dn::meshBoolean(a, b, dn::MeshBoolOp::Difference);
    auto i = dn::meshBoolean(a, b, dn::MeshBoolOp::Intersection);
    CHECK(u.meshes.size() == 1 && d.meshes.size() == 1 && i.meshes.size() == 1);
    if (u.meshes.size() == 1 && d.meshes.size() == 1 && i.meshes.size() == 1) {
        CHECK(closedOutward(u.meshes[0]) && closedOutward(d.meshes[0]) && closedOutward(i.meshes[0]));
        CHECK(near(volume(u.meshes[0]), va + vb - vo));
        CHECK(near(volume(d.meshes[0]), va - vo));
        CHECK(near(volume(i.meshes[0]), vo));
    }
}

// 4: a mesh sphere split by a box: two pieces whose volumes add up to the sphere's.
TEST(mesh_boolean_split_sphere_by_box)
{
    const ON_Mesh s = sphere(10, 20, 30), b = box(0, -20, -20, 20, 20, 20);
    auto r = dn::meshSplit(s, b);
    CHECK(r.met);
    CHECK(r.meshes.size() == 2);
    double sum = 0;
    for (const auto& m : r.meshes) {
        CHECK(closedOutward(m));
        sum += volume(m);
    }
    CHECK(near(sum, volume(s), 1e-9));
    // An off-centre cut too.
    auto r2 = dn::meshSplit(s, box(3.3, -4.1, -20, 30, 30, 30));
    CHECK(r2.meshes.size() == 2);
    sum = 0;
    for (const auto& m : r2.meshes) {
        CHECK(closedOutward(m));
        sum += volume(m);
    }
    CHECK(near(sum, volume(s), 1e-9));
}

// 5: boxes side by side, faces lying on each other.
TEST(mesh_boolean_coplanar_boxes)
{
    {
        auto u = dn::meshBoolean(box(0, 0, 0, 1, 1, 1), box(1, 0, 0, 2, 1, 1), dn::MeshBoolOp::Union);
        CHECK(u.meshes.size() == 1);
        if (u.meshes.size() == 1) {
            CHECK(closedOutward(u.meshes[0]));
            CHECK(near(volume(u.meshes[0]), 2));
        }
    }
    {
        auto u = dn::meshBoolean(box(0, 0, 0, 1, 1, 1), box(1, 0.5, 0.25, 2, 1.5, 1.25), dn::MeshBoolOp::Union);
        CHECK(u.meshes.size() == 1);
        if (u.meshes.size() == 1) {
            CHECK(closedOutward(u.meshes[0]));
            CHECK(near(volume(u.meshes[0]), 2));
        }
    }
    {
        // Overlapping, with their bottom, front and back faces in one plane.
        const ON_Mesh a = box(0, 0, 0, 2, 2, 2), b = box(1, 0, 0, 3, 2, 2);
        auto u = dn::meshBoolean(a, b, dn::MeshBoolOp::Union);
        auto d = dn::meshBoolean(a, b, dn::MeshBoolOp::Difference);
        auto i = dn::meshBoolean(a, b, dn::MeshBoolOp::Intersection);
        CHECK(u.meshes.size() == 1 && d.meshes.size() == 1 && i.meshes.size() == 1);
        if (u.meshes.size() == 1 && d.meshes.size() == 1 && i.meshes.size() == 1) {
            CHECK(closedOutward(u.meshes[0]) && closedOutward(d.meshes[0]) && closedOutward(i.meshes[0]));
            CHECK(near(volume(u.meshes[0]), 12));
            CHECK(near(volume(d.meshes[0]), 4));
            CHECK(near(volume(i.meshes[0]), 4));
        }
    }
}

// Not crossing: Union keeps both in one mesh; Difference leaves the first as it was.
TEST(mesh_boolean_apart)
{
    const ON_Mesh a = box(0, 0, 0, 1, 1, 1), b = box(3, 0, 0, 4, 1, 1);
    auto u = dn::meshBoolean(a, b, dn::MeshBoolOp::Union);
    CHECK(!u.met);
    CHECK(u.meshes.size() == 1 && u.meshes[0].FaceCount() == 24);
    auto i = dn::meshBoolean(a, b, dn::MeshBoolOp::Intersection);
    CHECK(i.meshes.empty());
}

// 6: a sphere of about 20 000 faces against a box, within 2 s.
TEST(mesh_boolean_speed)
{
    const ON_Mesh s = sphere(10, 100, 200), b = box(2, -3, -4, 15, 13, 12);
    CHECK(s.FaceCount() >= 20000);
    const auto t0 = std::chrono::steady_clock::now();
    auto r = dn::meshBoolean(s, b, dn::MeshBoolOp::Difference);
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("  MeshBooleanDifference, %d faces against a box: %.3f s\n", s.FaceCount(), secs);
    CHECK(secs < testing::loadScaled(2.0));
    CHECK(r.meshes.size() == 1);
    if (r.meshes.size() == 1) CHECK(closedOutward(r.meshes[0]));
}

// Many placements: U = A + B − I and D = A − I, every result closed and facing outward (spheres crossing spheres and
// boxes, boxes turned at odd angles, boxes sharing faces, edges and corners).
TEST(mesh_boolean_volume_identities)
{
    struct Case {
        ON_Mesh a, b;
        const char* what;
    };
    std::vector<Case> cases;
    cases.push_back({sphere(5, 12, 18), sphere(4, 10, 16, ON_3dPoint(4, 1, 0.5)), "spheres"});
    cases.push_back({sphere(5, 12, 18), box(0, 0, 0, 6, 6, 6, 2), "sphere and box at its centre"});
    cases.push_back({box(0, 0, 0, 1, 1, 1, 2), box(0.5, 0.5, 0, 1.5, 1.5, 1, 1), "boxes sharing top and bottom"});
    cases.push_back({box(0, 0, 0, 1, 1, 1), box(1, 1, 1, 2, 2, 2), "boxes sharing a corner"});
    cases.push_back({box(0, 0, 0, 1, 1, 1), box(1, 1, 0, 2, 2, 1), "boxes sharing an edge"});
    cases.push_back({box(0, 0, 0, 2, 2, 2, 2), box(0.5, 0.5, 0.5, 1.5, 1.5, 1.5), "box inside a box"});
    for (int k = 0; k < 6; ++k) {
        ON_Mesh b = box(-1, -1, -1, 1, 1, 1, 1 + k % 3);
        ON_Xform r;
        r.Rotation(0.3 + 0.7 * k, ON_3dVector(1, 2 + k, 3).UnitVector(), ON_3dPoint::Origin);
        b.Transform(r);
        b.Transform(ON_Xform::TranslationTransformation(ON_3dVector(0.8, 0.3 * k, -0.2)));
        cases.push_back({box(0, 0, 0, 2, 2, 2, 1 + (k + 1) % 3), b, "turned boxes"});
    }
    for (const Case& c : cases) {
        const double va = volume(c.a), vb = volume(c.b);
        auto u = dn::meshBoolean(c.a, c.b, dn::MeshBoolOp::Union);
        auto d = dn::meshBoolean(c.a, c.b, dn::MeshBoolOp::Difference);
        auto i = dn::meshBoolean(c.a, c.b, dn::MeshBoolOp::Intersection);
        const bool shapes = u.meshes.size() == 1 && d.meshes.size() == 1 && i.meshes.size() <= 1;
        if (!shapes) std::printf("  %s: %zu %zu %zu meshes\n", c.what, u.meshes.size(), d.meshes.size(), i.meshes.size());
        CHECK(shapes);
        if (!shapes) continue;
        const double vu = volume(u.meshes[0]), vd = volume(d.meshes[0]), vi = i.meshes.empty() ? 0 : volume(i.meshes[0]);
        const bool closed = closedOutward(u.meshes[0]) && closedOutward(d.meshes[0]) && (i.meshes.empty() || closedOutward(i.meshes[0]));
        const bool sums = near(vu, va + vb - vi, 1e-9) && near(vd, va - vi, 1e-9);
        if (!closed || !sums)
            std::printf("  %s: closed %d, A %.9g B %.9g U %.9g D %.9g I %.9g\n", c.what, int(closed), va, vb, vu, vd, vi);
        CHECK(closed);
        CHECK(sums);
    }
}

// The commands: Union of the selection with DeleteInput (one undo step); Difference picking both sets; Split keeping the
// cutter; Intersection of meshes apart says so.
TEST(mesh_boolean_commands)
{
    dn::MeshBooleanCommand::rememberedDeleteInput() = true;
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    const auto a = doc.add(box(0, 0, 0, 2, 2, 2)), b = doc.add(box(1, 1, 1, 3, 3, 3));
    doc.setSelection({a, b});
    run.typed("MeshBooleanUnion");
    CHECK(!run.active() && said.find("1 mesh made.") != std::string::npos);
    CHECK(doc.objects().size() == 1 && !doc.find(a) && !doc.find(b));
    if (doc.objects().size() == 1) CHECK(near(volume(*ON_Mesh::Cast(doc.objects().front().geometry.get())), 15));
    run.typed("Undo");
    CHECK(doc.objects().size() == 2 && doc.find(a) && doc.find(b));

    // Difference: the first set, Enter, the second, Enter; DeleteInput=No keeps them.
    doc.clearSelection();
    run.typed("MeshBooleanDifference");
    CHECK(run.prompt().selectObjects && run.prompt().selectKinds == dn::SelectMeshes);
    CHECK(run.promptLine().find("DeleteInput=Yes") != std::string::npos);
    run.typed("DeleteInput");
    CHECK(run.promptLine().find("DeleteInput=No") != std::string::npos);
    doc.setSelection({a});
    run.input(dn::Input::enter());
    CHECK(run.prompt().text.find("subtract with") != std::string::npos);
    doc.setSelection({b});
    run.input(dn::Input::enter());
    CHECK(!run.active() && doc.objects().size() == 3 && doc.find(a) && doc.find(b));
    CHECK(near(volume(*ON_Mesh::Cast(doc.objects().back().geometry.get())), 7));
    CHECK(!dn::MeshBooleanCommand::rememberedDeleteInput());
    dn::MeshBooleanCommand::rememberedDeleteInput() = true;
    run.typed("Undo");

    // Split: the sphere becomes two pieces; the cutter stays.
    const auto s = doc.add(sphere(10, 20, 30)), c = doc.add(box(0, -20, -20, 20, 20, 20));
    doc.setSelection({s});
    run.typed("MeshBooleanSplit");
    doc.setSelection({c});
    run.input(dn::Input::enter());
    CHECK(said.find("1 mesh split into 2 pieces.") != std::string::npos);
    CHECK(!doc.find(s) && doc.find(c) && doc.objects().size() == 5);

    // Apart: nothing to intersect.
    const auto f = doc.add(box(50, 50, 50, 51, 51, 51));
    doc.setSelection({a});
    run.typed("MeshBooleanIntersection");
    doc.setSelection({f});
    run.input(dn::Input::enter());
    CHECK(said.find("The meshes do not overlap. Nothing was changed.") != std::string::npos && doc.find(a) && doc.find(f));
}

// 7: a mesh with holes is refused, saying how many.
TEST(mesh_boolean_open_refused)
{
    dn::MeshBooleanCommand::rememberedDeleteInput() = true;
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    const ON_Mesh whole = box(0, 0, 0, 2, 2, 2, 2);
    std::vector<int> keep;
    for (int i = 2; i < whole.FaceCount(); ++i) keep.push_back(i);
    const ON_Mesh open = dn::meshOfFaces(whole, keep);
    CHECK(dn::meshOpenings(open) >= 1);
    const auto a = doc.add(open), b = doc.add(box(1, 1, 1, 3, 3, 3));
    doc.setSelection({a, b});
    run.typed("MeshBooleanUnion");
    CHECK(said.find("Only closed meshes can be used: a mesh has " + std::to_string(dn::meshOpenings(open)) + " hole") != std::string::npos);
    CHECK(said.find("Nothing was changed.") != std::string::npos && doc.find(a) && doc.find(b) && doc.objects().size() == 2);
    // Split may cut an open mesh.
    said.clear();
    doc.setSelection({a});
    run.typed("MeshBooleanSplit");
    doc.setSelection({b});
    run.input(dn::Input::enter());
    CHECK(said.find("split into") != std::string::npos && !doc.find(a));
}

// Sharp along the crossing and where the inputs were sharp; smooth where they were smooth.
TEST(mesh_boolean_sharp_edges)
{
    // Boxes with their corners unwelded (sharp): every corner of the result shaded flat.
    ON_Mesh a = box(0, 0, 0, 2, 2, 2), b = box(1, 1, 1, 3, 3, 3);
    dn::unweldMesh(a, 30, true);
    dn::unweldMesh(b, 30, true);
    auto u = dn::meshBoolean(a, b, dn::MeshBoolOp::Union);
    CHECK(u.meshes.size() == 1);
    if (u.meshes.size() == 1) {
        const ON_Mesh& m = u.meshes[0];
        bool flat = m.HasVertexNormals();
        for (int f = 0; f < m.FaceCount(); ++f)
            for (int k = 0; k < 3; ++k) flat = flat && ON_3dVector(m.m_N[m.m_F[f].vi[k]]) * ON_3dVector(m.m_FN[f]) > 0.9999;
        CHECK(flat);
    }
    const ON_Mesh s = sphere(10, 20, 30);
    auto d = dn::meshBoolean(s, box(5, -20, -20, 20, 20, 20), dn::MeshBoolOp::Difference);
    CHECK(d.meshes.size() == 1);
    if (d.meshes.size() == 1) {
        const ON_Mesh& m = d.meshes[0];
        // Away from the cut, a vertex normal points from the centre (the sphere stays smooth).
        int smooth = 0, far = 0;
        for (int v = 0; v < m.VertexCount(); ++v) {
            const ON_3dPoint p = m.Vertex(v);
            if (p.x > 3) continue;
            ++far;
            if (ON_3dVector(m.m_N[v]) * (p - ON_3dPoint::Origin).UnitVector() > 0.99) ++smooth;
        }
        CHECK(far > 0 && smooth == far);
        // On the cut, the flat face's corners face +x, the sphere's do not.
        int onCut = 0, flatCorners = 0;
        for (int f = 0; f < m.FaceCount(); ++f)
            for (int k = 0; k < 3; ++k) {
                const int v = m.m_F[f].vi[k];
                if (std::fabs(m.Vertex(v).x - 5) > 1e-9) continue;
                ++onCut;
                const bool flatFace = ON_3dVector(m.m_FN[f]).x > 0.999;
                if (flatFace == (ON_3dVector(m.m_N[v]).x > 0.999)) ++flatCorners;
            }
        CHECK(onCut > 0 && flatCorners == onCut);
    }
}

// A dense form less many small balls one after another (the sculpting way of opening holes): each cut must stay quick.
TEST(mesh_boolean_many_small_cutters_stay_quick)
{
    ON_Mesh acc = sphere(500, 120, 180);  // 43,000 triangles
    const int n = std::getenv("DN_BOOL_BENCH") ? std::atoi(std::getenv("DN_BOOL_BENCH")) : 12;
    double worst = 0, total = 0;
    for (int i = 0; i < n; ++i) {
        const double a = 2.399963 * i, z = 400.0 * (2.0 * (i + 0.5) / n - 1.0), rr = std::sqrt(500.0 * 500.0 - z * z);
        const ON_Mesh ball = sphere(30 + 5 * (i % 4), 10, 16, ON_3dPoint(rr * std::cos(a), rr * std::sin(a), z));
        const auto t0 = std::chrono::steady_clock::now();
        auto d = dn::meshBoolean(acc, ball, dn::MeshBoolOp::Difference);
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        worst = std::max(worst, s);
        total += s;
        CHECK(d.meshes.size() == 1 && d.lostFaces == 0);
        if (d.meshes.size() != 1) break;
        acc = d.meshes[0];
        if (std::getenv("DN_BOOL_BENCH")) std::printf("cut %d: %.2f s, %d faces\n", i, s, acc.FaceCount());
    }
    CHECK(closedOutward(acc));
    if (std::getenv("DN_BOOL_BENCH")) std::printf("total %.1f s, worst %.2f s\n", total, worst);
    // What made each cut slower than the last: the flat faces of every earlier cut worked through again. Given the
    // inputs, only faces this cut went through are looked at: a mesh against itself has none.
    ON_Mesh again(acc);
    CHECK(dn::evenFlatRegions(again, 15, {&acc}).regions == 0);
    // One more cut far from the others: only its own flat faces are meshed again (a ball's few facets), not the earlier ones'.
    const ON_Mesh last = sphere(30, 10, 16, ON_3dPoint(0, 0, 500));
    auto d = dn::meshBoolean(acc, last, dn::MeshBoolOp::Difference);
    CHECK(d.meshes.size() == 1 && d.evenRegions <= 10 * 16);
}

// Many cutters at once: the work says how far it is after each, and stops when told to (nothing made).
TEST(mesh_boolean_sets_progress_and_cancel)
{
    const ON_Mesh body = box(0, 0, 0, 100, 20, 20, 4);
    std::vector<ON_Mesh> balls;
    for (int i = 0; i < 6; ++i) balls.push_back(sphere(6, 8, 12, ON_3dPoint(10 + 15 * i, 10, 20)));
    std::vector<const ON_Mesh*> second;
    for (const ON_Mesh& b : balls) second.push_back(&b);
    std::vector<double> told;
    auto all = dn::meshBooleanSets({&body}, second, dn::MeshBoolOp::Difference, true, [&](double x) {
        told.push_back(x);
        return true;
    });
    CHECK(all.error.empty() && all.meshes.size() == 1);
    CHECK(told.size() == 7 && told.front() == 0 && told.back() > 0.99 && told.back() < 1);
    for (size_t i = 1; i < told.size(); ++i) CHECK(told[i] > told[i - 1]);
    int calls = 0;
    auto stopped = dn::meshBooleanSets({&body}, second, dn::MeshBoolOp::Difference, true, [&](double) { return ++calls < 3; });
    CHECK(stopped.error == "Cancelled." && stopped.meshes.empty());
    CHECK(calls == 3);
    // The same result with and without being watched.
    auto plain = dn::meshBooleanSets({&body}, second, dn::MeshBoolOp::Difference);
    CHECK(plain.meshes.size() == 1 && all.meshes.size() == 1 && plain.meshes[0].FaceCount() == all.meshes[0].FaceCount());
}

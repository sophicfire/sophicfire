// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Cage editing (docs/commands/cage_edit.md, section 5).
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <string>

#include "core/Cage.h"
#include "core/Gumball.h"
#include "core/commands/TransformCommand.h"
#include "core/CommandRunner.h"
#include "core/ControlPoints.h"
#include "core/File3dm.h"
#include "core/Snap.h"
#include "core/SubD.h"
#include "testing.h"
#include "timing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

dn::ObjectId addSphere(dn::Document& doc, double r)
{
    std::unique_ptr<ON_Brep> b(ON_BrepSphere(ON_Sphere(ON_3dPoint::Origin, r)));
    return doc.add(*b);
}

ON_BoundingBox boxOf(const dn::Document& doc, dn::ObjectId id) { return doc.find(id)->geometry->BoundingBox(); }

dn::ObjectId theCage(const dn::Document& doc)
{
    for (const auto& o : doc.objects())
        if (dn::isCage(*o.geometry)) return o.id;
    return 0;
}

// Cage round `ids` with the command (its options as remembered).
dn::ObjectId cageRound(dn::Document& doc, dn::CommandRunner& run, const std::vector<dn::ObjectId>& ids)
{
    run.typed("Cage");
    doc.setSelection(ids);
    run.input(dn::Input::enter());
    return theCage(doc);
}

// Dragging the cage's control points with index (i, j, k) passing `pick` by `xf`: one undo step, as the window does.
void dragPoints(dn::Document& doc, dn::ObjectId cage, const ON_Xform& xf, bool (*pick)(int, int, int, int))
{
    const auto* m = ON_MorphControl::Cast(doc.find(cage)->geometry.get());
    const int n0 = m->m_nurbs_cage.CVCount(0), n1 = m->m_nurbs_cage.CVCount(1), n2 = m->m_nurbs_cage.CVCount(2);
    std::vector<int> idx;
    for (int k = 0; k < n2; ++k)
        for (int j = 0; j < n1; ++j)
            for (int i = 0; i < n0; ++i)
                if (pick(i, j, k, n2)) idx.push_back(i + n0 * (j + n1 * k));
    doc.beginUndo("Drag control points");
    auto g = dn::withPointsTransformed(*doc.find(cage)->geometry, idx, xf);
    CHECK(g != nullptr);
    if (g) doc.replace(cage, *g);
    doc.endUndo();
}

bool topRow(int, int, int k, int n2) { return k == n2 - 1; }
bool allPoints(int, int, int, int) { return true; }

std::string tempPath(const char* name)
{
    const char* dir = std::getenv("TMPDIR");
    return std::string(dir ? dir : "/tmp") + "/" + name;
}

}  // namespace

// The cage maps its own box onto itself: nothing moves when it is made.
TEST(cage_box_is_identity)
{
    dn::CageOptions o;
    o.points[0] = 6, o.points[1] = 4, o.points[2] = 5;
    o.degree[2] = 2;
    ON_BoundingBox box(P(-3, -2, -1), P(7, 4, 9));
    auto m = dn::makeCage(box, ON_xy_plane, o);
    CHECK(m != nullptr && m->IsValid());
    if (!m) return;
    CHECK(m->m_nurbs_cage.CVCount(0) == 6 && m->m_nurbs_cage.Order(2) == 3);
    for (const ON_3dPoint& p : {P(-3, -2, -1), P(0, 0, 0), P(7, 4, 9), P(1.3, 3.1, 8.2)}) {
        const ON_3dPoint u = m->m_nurbs_cage0 * p;
        CHECK(m->m_nurbs_cage.PointAt(u.x, u.y, u.z).DistanceTo(p) < 1e-9);
    }
    CHECK(dn::isCage(*m) && dn::controlIdOf(*m) != ON_nil_uuid);
    // A flat box gets some thickness.
    auto flat = dn::makeCage(ON_BoundingBox(P(0, 0, 0), P(10, 10, 0)), ON_xy_plane, o);
    CHECK(flat && flat->BoundingBox().Diagonal().z > 0.1);
}

// 1, 6: a sphere caged, the top row pulled up: it gets longer, the bottom stays, the surface is valid; one undo.
TEST(cage_1_sphere_top_row_up)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto sphere = addSphere(doc, 10);
    const ON_BoundingBox before = boxOf(doc, sphere);
    const dn::ObjectId cage = cageRound(doc, run, {sphere});
    CHECK(cage != 0);
    CHECK(doc.pointsOn(cage));  // its points show at once
    CHECK(dn::isCaptive(doc, *doc.find(sphere)));
    CHECK(dn::isControlObject(*doc.find(cage)) && !dn::isControlObject(*doc.find(sphere)));
    CHECK(dn::controlPoints(*doc.find(cage)->geometry).size() == 64);
    // Caught without moving.
    CHECK(boxOf(doc, sphere).m_max.DistanceTo(before.m_max) < 1e-6);
    dragPoints(doc, cage, ON_Xform::TranslationTransformation(0, 0, 10), topRow);
    const ON_BoundingBox after = boxOf(doc, sphere);
    CHECK(after.m_max.z > before.m_max.z + 3);
    CHECK(std::abs(after.m_min.z - before.m_min.z) < 0.5);
    CHECK(doc.find(sphere)->geometry->IsValid());
    CHECK(ON_Brep::Cast(doc.find(sphere)->geometry.get()) != nullptr);
    CHECK(dn::isCaptive(doc, *doc.find(sphere)));
    // One undo puts back both the cage and the sphere.
    CHECK(doc.undo());
    CHECK(boxOf(doc, sphere).m_max.DistanceTo(before.m_max) < 1e-6);
    CHECK(doc.redo());
    CHECK(boxOf(doc, sphere).m_max.z > before.m_max.z + 3);
    // The cage moved whole takes the sphere with it (Move replaces the cage).
    dragPoints(doc, cage, ON_Xform::TranslationTransformation(5, 0, 0), allPoints);
    CHECK(std::abs(boxOf(doc, sphere).m_min.x - (after.m_min.x + 5)) < 1e-6);
}

// 2: a mesh of 20 000 faces follows at once.
TEST(cage_2_big_mesh)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    ON_Mesh mesh;
    const int n = 100;
    for (int j = 0; j <= n; ++j)
        for (int i = 0; i <= n; ++i) mesh.SetVertex(j * (n + 1) + i, ON_3dPoint(i, j, 0.1 * std::sin(i * 0.3)));
    int f = 0;
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const int a = j * (n + 1) + i;
            mesh.SetTriangle(f++, a, a + 1, a + n + 2);
            mesh.SetTriangle(f++, a, a + n + 2, a + n + 1);
        }
    mesh.ComputeVertexNormals();
    CHECK(mesh.FaceCount() == 20000 && mesh.IsValid());
    const auto id = doc.add(mesh);
    const dn::ObjectId cage = cageRound(doc, run, {id});
    const auto t0 = std::chrono::steady_clock::now();
    dragPoints(doc, cage, ON_Xform::TranslationTransformation(0, 0, 20), topRow);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("  cage: 20000-face mesh followed in %.1f ms\n", ms);
    CHECK(ms < testing::loadScaled(1000));
    const auto* m = ON_Mesh::Cast(doc.find(id)->geometry.get());
    CHECK(m && m->FaceCount() == 20000 && m->IsValid());
    CHECK(boxOf(doc, id).m_max.z > 5);
}

// 3: released, it no longer follows; the cage deleted, the shape stays.
TEST(cage_3_release_and_delete)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto a = addSphere(doc, 5);
    const auto b = doc.add(ON_LineCurve(P(-4, 0, 0), P(4, 0, 0)));
    const dn::ObjectId cage = cageRound(doc, run, {a, b});
    CHECK(dn::isCaptive(doc, *doc.find(b)));
    run.typed("ReleaseFromCage");
    doc.setSelection({a});
    run.input(dn::Input::enter());
    CHECK(!dn::isCaptive(doc, *doc.find(a)));
    const ON_BoundingBox held = boxOf(doc, a);
    dragPoints(doc, cage, ON_Xform::TranslationTransformation(0, 0, 6), topRow);
    CHECK(boxOf(doc, a).m_max.DistanceTo(held.m_max) < 1e-9);
    // SelCaptives: the line only now.
    doc.setSelection({cage});
    run.typed("SelCaptives");
    CHECK(doc.isSelected(b) && !doc.isSelected(a) && !doc.isSelected(cage));
    // Deleting the cage: the line keeps its shape and is caught no more.
    const ON_BoundingBox line = boxOf(doc, b);
    doc.beginUndo("Delete");
    doc.remove(cage);
    doc.endUndo();
    CHECK(!dn::isCaptive(doc, *doc.find(b)));
    CHECK(boxOf(doc, b).m_max.DistanceTo(line.m_max) < 1e-9);
}

// 4: saved and opened again, the cage still drives its captives.
TEST(cage_4_file)
{
    dn::initOpenNurbs();
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto sphere = addSphere(doc, 10);
    cageRound(doc, run, {sphere});
    const std::string path = tempPath("dnurbs_cage_test.3dm");
    std::string error;
    CHECK(dn::write3dm(doc, path, &error));
    dn::Document back;
    CHECK(dn::read3dm(back, path, &error));
    std::remove(path.c_str());
    const dn::ObjectId cage = theCage(back);
    CHECK(cage != 0);
    dn::ObjectId s = 0;
    for (const auto& o : back.objects())
        if (ON_Brep::Cast(o.geometry.get())) s = o.id;
    CHECK(s != 0 && dn::isCaptive(back, *back.find(s)));
    if (!cage || !s) return;
    const double top = boxOf(back, s).m_max.z;
    dragPoints(back, cage, ON_Xform::TranslationTransformation(0, 0, 10), topRow);
    CHECK(boxOf(back, s).m_max.z > top + 3);
}

// 5: ExtractOriginalCaptives gives the shape as it was caught, where it was.
TEST(cage_5_extract_original)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto sphere = addSphere(doc, 10);
    const ON_BoundingBox before = boxOf(doc, sphere);
    const dn::ObjectId cage = cageRound(doc, run, {sphere});
    dragPoints(doc, cage, ON_Xform::TranslationTransformation(0, 0, 10), topRow);
    doc.setSelection({sphere});
    run.typed("ExtractOriginalCaptives");
    const auto sel = doc.selected();
    CHECK(sel.size() == 1);
    if (sel.size() != 1) return;
    CHECK(sel.front() != sphere);
    CHECK(boxOf(doc, sel.front()).m_max.DistanceTo(before.m_max) < 1e-6);
    CHECK(boxOf(doc, sel.front()).m_min.DistanceTo(before.m_min) < 1e-6);
    CHECK(!dn::isCaptive(doc, *doc.find(sel.front())));
}

// CageEdit onto a curve: the captives bend with it; a copied cage has an id of its own; Preserve adds points.
TEST(cage_edit_curve_and_copies)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    ON_NurbsCurve spine(3, false, 2, 4);
    for (int i = 0; i < 4; ++i) spine.SetCV(i, P(i * 10, 0, 0));
    spine.MakeClampedUniformKnotVector(1.0);
    const auto curve = doc.add(spine);
    const auto stick = doc.add(ON_LineCurve(P(0, 2, 0), P(30, 2, 0)));
    run.typed("CageEdit");
    doc.setSelection({stick});
    run.input(dn::Input::enter());
    doc.setSelection({curve});
    run.input(dn::Input::enter());
    CHECK(dn::isCaptive(doc, *doc.find(stick)));
    CHECK(dn::isControlObject(*doc.find(curve)));
    // The far end of the curve lifted: the stick's far end goes up too, its start stays.
    doc.beginUndo("Drag control points");
    auto g = dn::withPointsTransformed(*doc.find(curve)->geometry, {3}, ON_Xform::TranslationTransformation(0, 0, 8));
    CHECK(g != nullptr);
    if (g) doc.replace(curve, *g);
    doc.endUndo();
    const auto* c = ON_Curve::Cast(doc.find(stick)->geometry.get());
    CHECK(c != nullptr);
    if (c) {
        CHECK(c->PointAtStart().DistanceTo(P(0, 2, 0)) < 0.2);
        CHECK(c->PointAtEnd().z > 4);
    }
    CHECK(dn::isControlObject(*doc.find(curve)));  // still a control after its points moved
    // Released: the curve is a plain curve again.
    doc.setSelection({stick});
    run.typed("ReleaseFromCage");
    CHECK(!dn::isControlObject(*doc.find(curve)));
    // A copy of a cage controls nothing of the original's.
    const auto ball = addSphere(doc, 3);
    const dn::ObjectId cage = cageRound(doc, run, {ball});
    const auto copy = doc.add(*doc.find(cage)->geometry);
    CHECK(dn::controlIdOf(*doc.find(copy)->geometry) != dn::controlIdOf(*doc.find(cage)->geometry));
    doc.setSelection({copy});
    run.typed("SelCaptives");
    CHECK(doc.selected().empty());
    // A cage cannot be caught by another cage.
    CHECK(dn::catchOnControl(doc, cage, {copy}, false) == 0);
}

// Preserve=Yes: the surface gets points added and follows the cage closer.
TEST(cage_preserve)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto plain = addSphere(doc, 10);
    const dn::ObjectId c1 = cageRound(doc, run, {plain});
    run.typed("Cage");
    run.input(dn::Input::typed("Preserve"));
    CHECK(run.promptLine().find("Preserve=Yes") != std::string::npos);
    const auto fine = addSphere(doc, 10);
    doc.setSelection({fine});
    run.input(dn::Input::enter());
    dn::ObjectId c2 = 0;
    for (const auto& o : doc.objects())
        if (dn::isCage(*o.geometry) && o.id != c1) c2 = o.id;
    CHECK(c2 != 0);
    if (!c2) return;
    dragPoints(doc, c1, ON_Xform::TranslationTransformation(0, 0, 10), topRow);
    dragPoints(doc, c2, ON_Xform::TranslationTransformation(0, 0, 10), topRow);
    CHECK(dn::controlPoints(*doc.find(fine)->geometry).size() > dn::controlPoints(*doc.find(plain)->geometry).size());
    CHECK(doc.find(fine)->geometry->IsValid());
    // Back to No for other tests (remembered when a run ends).
    const auto last = addSphere(doc, 1);
    run.typed("Cage");
    CHECK(run.promptLine().find("Preserve=Yes") != std::string::npos);
    run.input(dn::Input::typed("Preserve"));
    doc.setSelection({last});
    run.input(dn::Input::enter());
}

// Merging batch 7 (2026-11-14): a SubD caged and the top row pulled up gets taller; its bottom stays.
TEST(cage_subd_follows)
{
    ON_Mesh box(6, 8, false, false);
    const double v[8][3] = {{0, 0, 0}, {10, 0, 0}, {10, 10, 0}, {0, 10, 0}, {0, 0, 10}, {10, 0, 10}, {10, 10, 10}, {0, 10, 10}};
    for (const auto& p : v) box.SetVertex(box.VertexCount(), ON_3dPoint(p[0], p[1], p[2]));
    const int f[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
    for (int i = 0; i < 6; ++i) box.SetQuad(i, f[i][0], f[i][1], f[i][2], f[i][3]);
    auto subd = dn::subdFromMesh(box, false);
    CHECK(subd != nullptr);
    if (!subd) return;
    dn::Document doc;
    dn::CommandRunner run(doc);
    const dn::ObjectId s = doc.add(*subd);
    const ON_BoundingBox before = boxOf(doc, s);
    const dn::ObjectId cage = cageRound(doc, run, {s});
    CHECK(cage != 0 && dn::isCaptive(doc, *doc.find(s)));
    if (!cage) return;
    dragPoints(doc, cage, ON_Xform::TranslationTransformation(0, 0, 10), topRow);
    const ON_BoundingBox after = boxOf(doc, s);
    CHECK(ON_SubD::Cast(doc.find(s)->geometry.get()) != nullptr);
    CHECK(after.m_max.z > before.m_max.z + 3);
    CHECK(std::abs(after.m_min.z - before.m_min.z) < 0.5);
}

// The user (2026-11-14): CageEdit should make a cage itself. Enter with no control object picked makes one round the
// captives (as Cage does); dragging it moves them.
TEST(cage_edit_makes_a_cage)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto sphere = addSphere(doc, 10);
    const ON_BoundingBox before = boxOf(doc, sphere);
    run.typed("CageEdit");
    doc.setSelection({sphere});
    run.input(dn::Input::enter());   // the captives
    run.input(dn::Input::enter());   // no control object: a cage round them
    CHECK(!run.active());
    const dn::ObjectId cage = theCage(doc);
    CHECK(cage != 0 && dn::isCaptive(doc, *doc.find(sphere)) && doc.pointsOn(cage));
    if (!cage) return;
    dragPoints(doc, cage, ON_Xform::TranslationTransformation(0, 0, 10), topRow);
    CHECK(boxOf(doc, sphere).m_max.z > before.m_max.z + 3);
}

// The user (2026-11-14): the cage CageEdit makes takes its own point counts and degrees, typed at the control step.
TEST(cage_edit_cage_options)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto sphere = addSphere(doc, 10);
    run.typed("CageEdit");
    doc.setSelection({sphere});
    run.input(dn::Input::enter());
    run.input(dn::Input::typed("XPointCount"));
    run.input(dn::Input::typed("6"));
    run.input(dn::Input::typed("ZDegree"));
    run.input(dn::Input::typed("2"));
    run.input(dn::Input::enter());
    CHECK(!run.active());
    const dn::ObjectId cage = theCage(doc);
    CHECK(cage != 0);
    if (!cage) return;
    const auto* m = ON_MorphControl::Cast(doc.find(cage)->geometry.get());
    CHECK(m && m->m_nurbs_cage.CVCount(0) == 6 && m->m_nurbs_cage.CVCount(1) == 4 && m->m_nurbs_cage.Order(2) == 3);
    CHECK(dn::isCaptive(doc, *doc.find(sphere)));
}

// The user (2026-11-14): a cage and its object moved together came apart (the object moved twice). Now the object is
// left to the cage: it moves once, stays in the cage, and still follows the cage's points after.
TEST(cage_moved_with_its_captives)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto sphere = addSphere(doc, 10);
    const dn::ObjectId cage = cageRound(doc, run, {sphere});
    CHECK(cage != 0);
    if (!cage) return;
    const ON_BoundingBox before = boxOf(doc, sphere);
    // Move (the transform commands' shared path), cage and sphere together.
    std::vector<dn::ObjectId> copies;
    doc.beginUndo("Move");
    dn::applyTransform(doc, {sphere, cage}, ON_Xform::TranslationTransformation(5, 0, 0), false, copies);
    doc.endUndo();
    CHECK(boxOf(doc, sphere).m_min.DistanceTo(before.m_min + ON_3dVector(5, 0, 0)) < 1e-6);
    CHECK(dn::isCaptive(doc, *doc.find(sphere)));
    // The gumball, turned a quarter round z through the origin.
    doc.setSelection({cage, sphere});
    ON_Xform turn;
    turn.Rotation(ON_PI / 2, ON_3dVector::ZAxis, ON_3dPoint::Origin);
    dn::applyGumball(doc, turn, false);
    const ON_3dPoint c = boxOf(doc, sphere).Center();
    CHECK(c.DistanceTo(ON_3dPoint(0, 5, 0)) < 1e-6);
    // Still in the cage: its top row pulled up, the sphere gets taller.
    const double top = boxOf(doc, sphere).m_max.z;
    dragPoints(doc, cage, ON_Xform::TranslationTransformation(0, 0, 10), topRow);
    CHECK(boxOf(doc, sphere).m_max.z > top + 3);
}

// The same through the commands as typed: Move, then Rotate, cage and sphere selected together.
TEST(cage_moved_with_its_captives_by_command)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto sphere = addSphere(doc, 10);
    const dn::ObjectId cage = cageRound(doc, run, {sphere});
    doc.allPointsOff();
    const ON_BoundingBox cb = boxOf(doc, cage), sb = boxOf(doc, sphere);
    doc.setSelection({sphere, cage});
    run.typed("Move");
    run.input(dn::Input::typed("0,0,0"));
    run.input(dn::Input::typed("30,0,0"));
    CHECK(!run.active());
    CHECK(std::abs(boxOf(doc, cage).m_min.x - cb.m_min.x - 30) < 1e-6);
    CHECK(std::abs(boxOf(doc, sphere).m_min.x - sb.m_min.x - 30) < 1e-6);
    CHECK(dn::isCaptive(doc, *doc.find(sphere)));
    doc.setSelection({sphere, cage});
    run.typed("Rotate");
    run.input(dn::Input::typed("0,0,0"));
    run.input(dn::Input::typed("90"));
    CHECK(!run.active());
    CHECK(boxOf(doc, sphere).Center().DistanceTo(ON_3dPoint(0, 30, 0)) < 1e-6);
    CHECK(boxOf(doc, cage).Center().DistanceTo(boxOf(doc, sphere).Center()) < 1e-6);
}

// The user (2026-11-14): the toolbar's points button (PointsOn) did not show a cage's points.
TEST(cage_points_on)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto sphere = addSphere(doc, 10);
    const dn::ObjectId cage = cageRound(doc, run, {sphere});
    doc.allPointsOff();
    CHECK(!doc.pointsOn(cage));
    doc.setSelection({cage});
    run.typed("PointsOn");
    CHECK(!run.active() && doc.pointsOn(cage));
}

// The user (2026-12-27): object snaps did not work on the cage's frame.
TEST(cage_osnap_on_the_frame)
{
    const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(500 + 20 * p.x, 500 - 20 * p.y); };
    auto near = [&](double x, double y, double dx, double dy) { return ON_2dPoint(500 + 20 * x + dx, 500 - 20 * y + dy); };
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto made = dn::makeCage(ON_BoundingBox(P(-10, -10, -10), P(10, 10, 10)), ON_xy_plane, dn::CageOptions());
    CHECK(made != nullptr);
    if (!made) return;
    const dn::ObjectId cage = doc.add(*made);
    dn::SnapSettings s;  // End, Mid, Int, Near
    auto snap = [&](const ON_2dPoint& at, const std::vector<dn::ObjectId>& skip = {}) {
        return dn::findSnap(doc, top, at, s, std::nullopt, {}, {}, skip);
    };
    auto onZ = [](const ON_3dPoint& p) { return std::abs(std::abs(p.z) - 10) < 1e-9; };
    for (const bool points : {false, true}) {
        if (points) doc.setPointsOn(cage, true);
        else doc.allPointsOff();
        CHECK(doc.pointsOn(cage) == points);
        // A corner, the middle of an edge, anywhere on an edge.
        dn::SnapResult r = snap(near(10, 10, 3, 2));
        CHECK(r.kind == dn::SnapKind::End && std::abs(r.point.x - 10) < 1e-9 && std::abs(r.point.y - 10) < 1e-9 && onZ(r.point));
        r = snap(near(0, 10, 2, 3));
        CHECK(r.kind == dn::SnapKind::Mid && std::abs(r.point.x) < 1e-9 && std::abs(r.point.y - 10) < 1e-9);
        r = snap(near(6, 10, 0, 4));
        CHECK(r.kind == dn::SnapKind::Near && std::abs(r.point.y - 10) < 1e-9 && std::abs(r.point.x - 6) < 0.01);
        // A control point on the face (x = 10/3): the net is there only with the points shown.
        r = snap(near(10.0 / 3, 10.0 / 3, 3, 2));
        if (points) CHECK(r.kind == dn::SnapKind::End && std::abs(r.point.x - 10.0 / 3) < 1e-9 && std::abs(r.point.y - 10.0 / 3) < 1e-9);
        else CHECK(!r);
        // No Mids and no crossings in the middle of the net's fields.
        CHECK(!snap(near(0, 0, 0, 0)));
        // Skipped (its own points dragged), hidden, or locked with SnapToLocked off: nothing.
        CHECK(!snap(near(10, 10, 3, 2), {cage}));
    }
    doc.allPointsOff();
    s.lockedObjects = false;
    doc.setSelection({cage});
    run.typed("Lock");
    CHECK(!snap(near(10, 10, 3, 2)));
    run.typed("Unlock");
    CHECK(bool(snap(near(10, 10, 3, 2))));

    // Bent: the frame's own curve, not the control points.
    dragPoints(doc, cage, ON_Xform::TranslationTransformation(ON_3dVector(0, 6, 0)), [](int i, int j, int, int) { return j == 3 && (i == 1 || i == 2); });
    const auto* mc = ON_MorphControl::Cast(doc.find(cage)->geometry.get());
    const auto lines = dn::cageLines(*mc);
    const auto edges = dn::cageEdgeCurves(*mc);
    CHECK(edges.size() == 12 && lines.size() == 12);
    for (size_t e = 0; e < edges.size() && e < lines.size(); ++e)
        for (size_t i = 0; i < lines[e].size(); ++i)
            CHECK(edges[e]->PointAt(edges[e]->Domain().ParameterAt(double(i) / double(lines[e].size() - 1))).DistanceTo(lines[e][i]) < 1e-9);
    const dn::SnapResult r = snap(near(0, 14.5, 2, 2));  // 10 + 3/4 of 6
    CHECK(r.kind == dn::SnapKind::Mid && std::abs(r.point.x) < 1e-6 && std::abs(r.point.y - 14.5) < 1e-6);
}

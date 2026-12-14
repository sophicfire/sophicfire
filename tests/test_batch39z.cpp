// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39Z (docs/commands/batch39_plan.md): tool problems the chair test (build B) ran into. MultiPipe's rounded ends on
// the curves' ends and node radii that do not remake the pipe one by one; a reference hidden and shown without picking
// it; check deviation with several ids taken together; a photo's camera from point pairs; what is wrong with a mesh.
// Every model is made here.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <initializer_list>
#include <memory>
#include <string>
#include <vector>

#include "core/CameraFromPoints.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/MeshCleanup.h"
#include "core/ModelCheck.h"
#include "core/ObjectInfo.h"
#include "core/SubD.h"
#include "core/SubDMultiPipe.h"
#include "core/ThroughPoints.h"
#include "core/ToolsFiles.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    void type(std::initializer_list<const char*> words)
    {
        for (const char* w : words) run.typed(w);
    }
    const ON_SubD* lastSubD() const
    {
        for (auto it = doc.objects().rbegin(); it != doc.objects().rend(); ++it)
            if (const auto* s = ON_SubD::Cast(it->geometry.get())) return s;
        return nullptr;
    }
};

bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

// MultiPipe remembers its options between runs (in this process too): put back its defaults after a test that changed
// them, so later tests start as a fresh run does.
void resetMultiPipeOptions()
{
    Session s;
    s.doc.setSelection({s.doc.add(ON_LineCurve(P(0, 0), P(10, 0)))});
    s.run.holdOptions({{"Radius", "1"}, {"Sides", "4"}, {"StrutSegments", "1"}, {"Cap", "Round"}, {"FitToCurves", "Yes"}});
    s.run.start("MultiPipe");
    s.run.input(dn::Input::enter());
}

ON_BoundingBox limitBox(const ON_SubD& s)
{
    const ON_Mesh m = dn::subdSurfaceMesh(s, 4);
    ON_BoundingBox b;
    for (int i = 0; i < m.m_V.Count(); ++i) b.Set(ON_3dPoint(m.m_V[i]), true);
    return b;
}

// A closed box mesh between a and b (quads, outward).
ON_Mesh boxMesh(const ON_3dPoint& a, const ON_3dPoint& b)
{
    ON_Mesh m;
    const double xs[] = {a.x, b.x}, ys[] = {a.y, b.y}, zs[] = {a.z, b.z};
    for (int k = 0; k < 8; ++k) m.m_V.Append(ON_3fPoint(float(xs[k & 1]), float(ys[(k >> 1) & 1]), float(zs[(k >> 2) & 1])));
    const int f[6][4] = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
    for (const auto& q : f) m.SetQuad(m.FaceCount(), q[0], q[1], q[2], q[3]);
    m.ComputeVertexNormals();
    return m;
}

}  // namespace

// 1. Cap=Round: the smooth tip on the curve's end (it stood about a radius short), fitted or not, 4 to 8 sides.
TEST(c39z_multipipe_round_tip_on_end)
{
    for (bool fit : {false, true})
        for (int sides : {4, 6, 8}) {
            std::vector<std::unique_ptr<ON_Curve>> keep;
            keep.emplace_back(new ON_LineCurve(P(0, 0, 0), P(0, 0, 100)));
            dn::MultiPipeOptions o;
            o.radius = 10, o.sides = sides, o.fit = fit, o.cap = dn::SubDEnd::Round;
            const auto m = dn::multiPipe({keep[0].get()}, o);
            CHECK(m.subd);
            if (!m.subd) continue;
            const ON_BoundingBox b = limitBox(*m.subd);
            CHECK(std::abs(b.m_min.z) < 0.5);         // within 5 % of the radius (was about -10 in)
            CHECK(std::abs(b.m_max.z - 100) < 0.5);
            if (std::abs(b.m_min.z) >= 0.5 || std::abs(b.m_max.z - 100) >= 0.5)
                std::printf("  fit %d sides %d: z %.3f .. %.3f\n", int(fit), sides, b.m_min.z, b.m_max.z);
        }
    // A short piece too (the next ring close to the end), and two pieces meeting with free ends: each end on its point.
    std::vector<std::unique_ptr<ON_Curve>> keep;
    keep.emplace_back(new ON_LineCurve(P(0, 0, 0), P(0, 0, 30)));
    keep.emplace_back(new ON_LineCurve(P(0, 0, 30), P(80, 0, 60)));
    dn::MultiPipeOptions o;
    o.radius = 8, o.sides = 6, o.fit = false;
    const auto m = dn::multiPipe({keep[0].get(), keep[1].get()}, o);
    CHECK(m.subd);
    if (m.subd) {
        const ON_BoundingBox b = limitBox(*m.subd);
        CHECK(std::abs(b.m_min.z) < 0.8);
        CHECK(b.m_max.x > 80 - 0.8 * 0.5 && b.m_max.x < 80 + 8);  // the far end's tip reaches its point (slanted end)
    }
    // Cap=Flat and None are not moved.
    o.cap = dn::SubDEnd::Flat;
    const auto flat = dn::multiPipe({keep[0].get()}, o);
    CHECK(flat.subd && std::abs(limitBox(*flat.subd).m_min.z) < 1e-6);
}

// 1. Node radii typed one after another do not remake the pipe each time: the preview shows rings, Enter makes it once
// with every radius, the same pipe multiPipe makes with them.
TEST(c39z_multipipe_node_radii_deferred)
{
    Session s;
    std::vector<dn::ObjectId> ids;
    for (int k = 0; k < 3; ++k) {
        const double a = k * 2 * ON_PI / 3;
        ids.push_back(s.doc.add(ON_LineCurve(P(0, 0), P(100 * std::cos(a), 100 * std::sin(a)))));
    }
    s.doc.setSelection(ids);
    s.type({"MultiPipe", "Radius=5", "Cap=Round"});
    const auto before = s.run.preview(ON_3dPoint::UnsetPoint);
    CHECK(!before.shapes.empty() && before.guides.empty());
    s.type({"0,0,0", "9"});
    const auto ringed = s.run.preview(ON_3dPoint::UnsetPoint);
    CHECK(ringed.guides.size() == 3);           // three rings round the node: the radius shown at once
    CHECK(has(s.run.promptLine(), "with the radii given"));
    s.type({"100,0,0", "3"});
    CHECK(s.run.preview(ON_3dPoint::UnsetPoint).guides.size() == 6);
    s.type({""});
    const ON_SubD* sd = s.lastSubD();
    CHECK(sd);
    if (!sd) return;
    std::vector<std::unique_ptr<ON_Curve>> keep;
    std::vector<const ON_Curve*> cs;
    for (int k = 0; k < 3; ++k) {
        const double a = k * 2 * ON_PI / 3;
        keep.emplace_back(new ON_LineCurve(P(0, 0), P(100 * std::cos(a), 100 * std::sin(a))));
        cs.push_back(keep.back().get());
    }
    dn::MultiPipeOptions o;
    o.radius = 5, o.cap = dn::SubDEnd::Round, o.tol = s.doc.absoluteTolerance();
    o.nodeRadii = {{P(0, 0), 9}, {P(100, 0), 3}};
    const auto direct = dn::multiPipe(cs, o);
    CHECK(direct.subd && direct.subd->VertexCount() == sd->VertexCount());
    if (direct.subd) {
        const ON_BoundingBox a = limitBox(*sd), b = limitBox(*direct.subd);
        CHECK(a.m_min.DistanceTo(b.m_min) < 1e-6 && a.m_max.DistanceTo(b.m_max) < 1e-6);
    }
    // Typing 20 node radii costs about nothing next to making the pipe (each one remade it before).
    Session t;
    std::vector<dn::ObjectId> grid;
    for (int i = 0; i < 6; ++i) {
        grid.push_back(t.doc.add(ON_LineCurve(P(i * 40, 0), P(i * 40, 200))));
        grid.push_back(t.doc.add(ON_LineCurve(P(0, i * 40), P(200, i * 40))));
    }
    t.doc.setSelection(grid);
    auto clock = std::chrono::steady_clock::now();
    t.type({"MultiPipe", "Radius=4", "Sides=6"});
    const double one = std::chrono::duration<double>(std::chrono::steady_clock::now() - clock).count();
    clock = std::chrono::steady_clock::now();
    for (int i = 0; i < 5; ++i)
        for (int j = 0; j < 4; ++j) {
            const std::string at = std::to_string(i * 40) + "," + std::to_string(j * 40) + ",0";
            t.run.typed(at);
            t.run.typed("6");
        }
    const double typed = std::chrono::duration<double>(std::chrono::steady_clock::now() - clock).count();
    std::printf("  one make %.3f s, 20 node radii typed %.3f s\n", one, typed);
    CHECK(typed < 3 * one + 0.05);
    t.type({""});
    CHECK(t.lastSubD() != nullptr);
    resetMultiPipeOptions();
}

// 1. The chair test's frame (B's 22 curves, its options and 18 node radii, as run_code gave them): made, timed, and the
// four feet's rounded tips on the curves' ends (z -13; they stood about 13 higher).
TEST(c39z_multipipe_chair_b_frame)
{
    const std::vector<std::vector<ON_3dPoint>> half = {
        {P(318, -378, -13), P(318, -335, 200), P(312, -275, 370), P(306, -245, 445)},
        {P(306, -245, 445), P(336, -203, 505), P(347, -165, 550), P(342, -120, 585)},
        {P(342, -120, 585), P(340, -50, 640), P(334, 0, 677), P(322, 50, 697), P(302, 100, 712), P(280, 160, 724), P(245, 222, 724)},
        {P(300, -65, 462), P(306, -75, 510), P(322, -88, 550), P(342, -120, 585)},
        {P(306, -245, 445), P(305, -160, 455), P(300, -65, 462)},
        {P(300, -65, 462), P(280, 40, 458), P(250, 135, 452), P(205, 207, 445)},
        {P(205, 207, 445), P(204, 236, 395), P(203, 300, 220), P(210, 378, -13)},
        {P(306, -245, 445), P(150, -258, 450), P(0, -262, 452)},
        {P(205, 207, 445), P(100, 222, 455), P(0, 226, 458)},
        {P(245, 222, 724), P(212, 272, 768), P(135, 320, 790), P(0, 335, 798)},
        {P(245, 222, 724), P(205, 240, 696), P(135, 270, 690), P(0, 290, 690)}};
    Session s;
    std::vector<dn::ObjectId> ids;
    for (const auto& c : half)
        for (double sx : {1.0, -1.0}) {
            std::vector<ON_3dPoint> pts;
            for (const auto& p : c) pts.push_back(P(sx * p.x, p.y, p.z));
            ids.push_back(s.doc.add(*dn::curveFromPoints(pts, 3, true, false)));
        }
    s.doc.setSelection(ids);
    const auto clock = std::chrono::steady_clock::now();
    s.run.holdOptions({{"Radius", "14"}, {"Sides", "6"}, {"StrutSegments", "1"}, {"Cap", "Round"}, {"FitToCurves", "No"}});
    s.run.start("MultiPipe");
    const double started = std::chrono::duration<double>(std::chrono::steady_clock::now() - clock).count();
    {
        const auto c0 = std::chrono::steady_clock::now();
        const auto pv = s.run.preview(ON_3dPoint::UnsetPoint);
        std::printf("  B's frame: one preview %.3f s (%zu lines)\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - c0).count(), pv.shapes.size());
    }
    const double radii[][4] = {{318, -378, -13, 10}, {-318, -378, -13, 10}, {210, 378, -13, 8}, {-210, 378, -13, 8},
                               {306, -245, 445, 32}, {-306, -245, 445, 32}, {342, -120, 585, 26}, {-342, -120, 585, 26},
                               {300, -65, 462, 15},  {-300, -65, 462, 15},  {205, 207, 445, 18}, {-205, 207, 445, 18},
                               {245, 222, 724, 25},  {-245, 222, 724, 25},  {0, -262, 452, 12},  {0, 226, 458, 11},
                               {0, 335, 798, 20},    {0, 290, 690, 13}};
    for (const auto& r : radii) {
        s.run.input(dn::Input::picked(P(r[0], r[1], r[2])));
        s.run.typed(std::to_string(r[3]));
    }
    const double typed = std::chrono::duration<double>(std::chrono::steady_clock::now() - clock).count() - started;
    s.run.input(dn::Input::enter());
    const double all = std::chrono::duration<double>(std::chrono::steady_clock::now() - clock).count();
    std::printf("  B's frame: started (options given) %.2f s, 18 node radii %.2f s, all %.2f s\n", started, typed, all);
    const ON_SubD* sd = s.lastSubD();
    CHECK(sd);
    if (!sd) return;
    CHECK(has(s.said, "1 SubD pipe made"));
    const ON_BoundingBox b = limitBox(*sd);
    std::printf("  B's frame: z %.2f .. %.2f\n", b.m_min.z, b.m_max.z);
    CHECK(std::abs(b.m_min.z + 13) < 1.0);
    resetMultiPipeOptions();
}

// 1. A command line left waiting (MultiPipe at its node prompt), then finished with Enter without the player being told
// (the chair test: "playing" stayed true for minutes, nothing running): resumeIfEnded lets the lines go on and end.
TEST(c39z_player_resumes_when_command_ended)
{
    Session s;
    std::vector<dn::ObjectId> ids;
    for (int k = 0; k < 3; ++k) {
        const double a = k * 2 * ON_PI / 3;
        ids.push_back(s.doc.add(ON_LineCurve(P(0, 0), P(50 * std::cos(a), 50 * std::sin(a)))));
    }
    s.doc.setSelection(ids);
    dn::CommandFilePlayer player{s.run};
    player.play(dn::commandFileLines("MultiPipe Radius=3 0,0,0 6"), "test");
    CHECK(player.playing() && player.waiting() && s.run.active());
    CHECK(!player.resumeIfEnded());   // still running: nothing to do
    s.run.input(dn::Input::enter());  // made; the window's callback (commandEnded) is not wired here
    CHECK(!s.run.active() && s.lastSubD());
    CHECK(player.playing());          // as the chair test saw it
    CHECK(player.resumeIfEnded());
    CHECK(!player.playing() && player.stoppedAt() == -1);
    resetMultiPipeOptions();
}

// 2. A reference hidden and shown again by SetReference Visible=, still a reference; select says why it cannot pick one.
TEST(c39z_reference_visible)
{
    Session s;
    const dn::ObjectId id = s.doc.add(boxMesh(P(0, 0, 0), P(10, 10, 10)));
    s.run.start("SetReference", "Id=" + std::to_string(id));
    const dn::Object* o = s.doc.find(id);
    CHECK(o && o->reference && o->locked && !o->hidden);
    CHECK(has(dn::notSelectableWhy(s.doc, *o), "reference_mesh op=reference visible=false"));
    s.run.start("SetReference", "Visible=No");
    o = s.doc.find(id);
    CHECK(o && o->reference && o->locked && o->hidden);
    CHECK(has(s.said, "Hidden (still a reference)"));
    s.run.start("SetReference", "Visible=Yes Id=" + std::to_string(id));
    o = s.doc.find(id);
    CHECK(o && o->reference && o->locked && !o->hidden);
    // Undone in one step each.
    s.run.start("SetReference", "Visible=No");
    s.doc.undo();
    o = s.doc.find(id);
    CHECK(o && !o->hidden && o->reference);
    // Not a reference: refused.
    Session t;
    t.doc.add(boxMesh(P(0, 0, 0), P(1, 1, 1)));
    t.run.start("SetReference", "Visible=No");
    CHECK(has(t.said, "no object is a reference"));
}

// 3. check deviation together: a frame and a seat against one reference that is both; apart each misses the other's part.
TEST(c39z_check_deviation_together)
{
    dn::Document doc;
    const dn::ObjectId a = doc.add(boxMesh(P(0, 0, 0), P(100, 100, 10)));
    const dn::ObjectId b = doc.add(boxMesh(P(0, 0, 200), P(100, 100, 210)));
    ON_Mesh both = boxMesh(P(0, 0, 0), P(100, 100, 10));
    both.Append(boxMesh(P(0, 0, 200), P(100, 100, 210)));
    const dn::ObjectId ref = doc.add(both);
    doc.setReference(ref, true);
    dn::CheckRequest q;
    q.ids = {a, b};
    q.against = {ref};
    q.checks = {"deviation"};
    const std::string apart = dn::runChecks(doc, q).json();
    CHECK(has(apart, "\"max\":19") || has(apart, "\"max\":2"));  // each id's far side: the other box, ~190 away
    q.together = true;
    const dn::Info r = dn::runChecks(doc, q);
    const std::string json = r.json();
    CHECK(has(json, "\"together\":true"));
    const dn::Info* results = r.get("results");
    CHECK(results && results->list.size() == 1);
    if (results && results->list.size() == 1) {
        const dn::Info* mx = results->list[0].get("max");
        CHECK(mx && mx->number < 1e-3);
        CHECK(has(json, "together to"));
    }
    q.against.clear();
    CHECK(has(dn::runChecks(doc, q).json(), "give against"));
}

// 4. A photo's camera from point pairs: the eye, direction and lens come back from pixels a known camera made.
TEST(c39z_camera_from_point_pairs)
{
    const double W = 720, H = 960, VW = 996, VH = 700;
    const ON_3dPoint eye(900, -1400, 650), target(0, 0, 400);
    ON_3dVector d = target - eye;
    d.Unitize();
    ON_3dVector up = ON_3dVector::ZAxis - (ON_3dVector::ZAxis * d) * d;
    up.Unitize();
    up.Rotate(3 * ON_PI / 180, d);  // a little roll
    const double lens = 84;
    const double f = dn::photoFocalForLens(lens, W, H, VW, VH);
    // The lens as the vanishing-point camera tells it (one definition).
    CHECK(std::abs(dn::lensForPhotoFocal(f, W, H, VW, VH) - lens) < 1e-9);
    const std::vector<ON_3dPoint> pts = {P(318, -378, 0), P(-318, -378, 0), P(210, 378, 0), P(-210, 378, 0), P(306, -245, 445),
                                         P(-306, -245, 445), P(0, 335, 798), P(342, -120, 585), P(-342, -120, 585)};
    std::vector<ON_2dPoint> px;
    for (const auto& p : pts) px.push_back(dn::projectToPhoto(eye, d, up, f, W, H, p));
    const auto c = dn::cameraFromPointPairs(pts, px, W, H, VW, VH);
    CHECK(c.ok);
    CHECK(c.rms < 0.01);
    CHECK(std::abs(c.lens - lens) < 0.05);
    CHECK(c.direction * d > std::cos(0.01 * ON_PI / 180));
    // The eye on the line it lies on (the target's place along the line is the points' middle).
    CHECK(c.eye.DistanceTo(eye) < 1.0);
    CHECK(std::abs(c.roll) > 2.5 && std::abs(c.roll) < 3.5);
    // Pixels read to about a pixel: still close, the miss told.
    std::vector<ON_2dPoint> noisy = px;
    for (size_t i = 0; i < noisy.size(); ++i) noisy[i] = noisy[i] + ON_2dVector(i % 2 ? 1.0 : -0.8, i % 3 ? 0.7 : -1.0);
    const auto n = dn::cameraFromPointPairs(pts, noisy, W, H, VW, VH);
    CHECK(n.ok && n.rms > 0.3 && n.rms < 2 && std::abs(n.lens - lens) < 6);
    // A misread pixel stands out as the worst.
    noisy[4] = noisy[4] + ON_2dVector(60, -40);
    const auto bad = dn::cameraFromPointPairs(pts, noisy, W, H, VW, VH);
    CHECK(bad.ok && bad.worstPair == 4);
    // The lens given: three pairs are enough.
    const std::vector<ON_3dPoint> three = {pts[0], pts[3], pts[6], pts[7]};
    std::vector<ON_2dPoint> threePx = {px[0], px[3], px[6], px[7]};
    const auto g = dn::cameraFromPointPairs(three, threePx, W, H, VW, VH, lens);
    CHECK(g.ok && g.rms < 0.05 && g.eye.DistanceTo(eye) < 2);
    // Too few, or sizes missing: said.
    CHECK(!dn::cameraFromPointPairs({pts[0], pts[1], pts[2]}, {px[0], px[1], px[2]}, W, H, VW, VH).ok);
    CHECK(has(dn::cameraFromPointPairs({pts[0]}, {px[0], px[1]}, W, H, VW, VH).why, "differ in number"));
}

// 5. What is wrong with a mesh: turned-over faces, non-manifold edges, pieces, faces with no area, unused vertices.
TEST(c39z_mesh_problems)
{
    ON_Mesh good = boxMesh(P(0, 0, 0), P(1, 1, 1));
    CHECK(!dn::meshProblems(good).any());
    CHECK(dn::meshProblems(good).text() == "no problems found");
    ON_Mesh flipped = good;
    std::swap(flipped.m_F[0].vi[1], flipped.m_F[0].vi[3]);  // one face turned over
    const auto f = dn::meshProblems(flipped);
    CHECK(f.flippedEdges == 4 && f.pieces == 1 && has(f.text(), "turned over"));
    ON_Mesh two = good;
    two.Append(boxMesh(P(5, 0, 0), P(6, 1, 1)));
    // A third face on one edge (non-manifold), a face with a corner twice, a vertex nobody uses.
    const int v = two.m_V.Count();
    two.m_V.Append(ON_3fPoint(0.5f, -1.0f, 0.0f));
    two.SetTriangle(two.FaceCount(), 0, 1, v);
    two.SetTriangle(two.FaceCount(), 2, 2, 3);
    two.m_V.Append(ON_3fPoint(9, 9, 9));
    const auto p = dn::meshProblems(two);
    CHECK(p.pieces == 2);
    CHECK(p.nonManifoldEdges == 1);
    CHECK(p.degenerateFaces == 1 && p.firstDegenerateFace == two.FaceCount() - 1);
    CHECK(p.unusedVertices == 1);
    const std::string t = p.text();
    CHECK(has(t, "non-manifold") && has(t, "2 separate pieces") && has(t, "no area") && has(t, "no face uses"));
}

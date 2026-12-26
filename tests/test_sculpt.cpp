// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Sculpt (docs/commands/sculpt.md, section 5): one test per acceptance row, and a few more.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/File3dm.h"
#include "core/Meshing.h"
#include "core/Picking.h"
#include "core/PrimitiveShape.h"
#include "core/Sculpt.h"
#include "core/SubD.h"
#include "core/SubDFollow.h"
#include "testing.h"
#include "timing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    unsigned held = 0;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.setHeldKeys([this] { return held; });
        dn::rememberedSculpt() = dn::SculptSettings{};
    }
    void type(std::initializer_list<const char*> words)
    {
        for (const char* w : words) run.typed(w);
    }
    // A drag along rays: each pair is the ray's start and end.
    void stroke(const std::vector<ON_Line>& rays, const std::string& text = {})
    {
        for (size_t k = 0; k <= rays.size(); ++k) {
            const ON_Line& r = rays[std::min(k, rays.size() - 1)];
            run.setCursorRay(r, {});
            dn::Input in;
            in.kind = dn::Input::Kind::Drag;
            in.part = k == 0 ? 0 : k == rays.size() ? 2 : 1;
            in.text = text;
            run.input(in);
        }
    }
    const ON_Geometry* geometry(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? o->geometry.get() : nullptr;
    }
};

// A ray straight down onto (x, y).
ON_Line down(double x, double y) { return ON_Line(P(x, y, 50), P(x, y, -50)); }
// A ray along -X onto (y, z) from the +X side.
ON_Line fromRight(double y, double z) { return ON_Line(P(50, y, z), P(-50, y, z)); }

// A UV sphere mesh of quads (triangles at the poles), with its seam's vertices doubled (so they must be joined).
ON_Mesh sphereMesh(double r, int around, int rings)
{
    ON_Mesh m;
    for (int j = 0; j <= rings; ++j)
        for (int i = 0; i <= around; ++i) {
            const double v = ON_PI * j / rings - ON_PI / 2, u = 2 * ON_PI * (i % around) / around;
            ON_3dPoint p(r * std::cos(v) * std::cos(u), r * std::cos(v) * std::sin(u), r * std::sin(v));
            for (int a = 0; a < 3; ++a)
                if (std::abs(p[a]) < 1e-9) p[a] = 0;  // the poles' copies at one place (cos(pi / 2) is not quite 0)
            m.m_V.Append(ON_3fPoint(p));
            m.m_N.Append(ON_3fVector(ON_3dVector(p) / r));
        }
    auto at = [&](int i, int j) { return i + j * (around + 1); };
    for (int j = 0; j < rings; ++j)
        for (int i = 0; i < around; ++i) {
            ON_MeshFace f;
            f.vi[0] = at(i, j), f.vi[1] = at(i + 1, j), f.vi[2] = at(i + 1, j + 1), f.vi[3] = at(i, j + 1);
            if (j == 0) f.vi[1] = f.vi[2], f.vi[2] = f.vi[3];
            else if (j == rings - 1) f.vi[3] = f.vi[2];
            m.m_F.Append(f);
        }
    return m;
}

ON_SubD subdSphere(double r)
{
    dn::PrimitiveShape sh;
    sh.kind = dn::PrimitiveShape::Kind::Sphere;
    sh.circle = ON_Circle(ON_xy_plane, r);
    dn::SubDFaceCounts c;
    c.quadSphere = true;
    c.sphereFaces = 4;
    auto s = dn::subdForShape(sh, c);
    return s ? *s : ON_SubD();
}

std::vector<ON_3dPoint> verticesOf(const ON_Mesh& m)
{
    std::vector<ON_3dPoint> out;
    for (int i = 0; i < m.VertexCount(); ++i) out.push_back(m.Vertex(i));
    return out;
}

}  // namespace

// 1: a Clay stroke on a SubD sphere raises a bump; still a SubD, same number of control points.
TEST(sculpt_1_clay_on_subd_sphere)
{
    Session s;
    const ON_SubD sphere = subdSphere(5);
    CHECK(sphere.VertexCount() > 20);
    const auto id = s.doc.add(sphere);
    const auto before = dn::subdControlPoints(sphere);
    s.doc.setSelection({id});
    s.type({"Sculpt", "Symmetry=Off", "Brush=Clay", "Radius=3", "Strength=80"});
    CHECK(s.run.prompt().sculpt && s.run.prompt().brushDrag);
    s.stroke({down(1, 0), down(1.5, 0), down(2, 0), down(2.5, 0)});
    const auto* sd = ON_SubD::Cast(s.geometry(id));
    CHECK(sd != nullptr);
    if (!sd) return;
    const auto after = dn::subdControlPoints(*sd);
    CHECK(after.size() == before.size());
    // Raised: the control points near the stroke went out (farther from the middle), none went in much.
    double most = 0, least = 0;
    for (size_t k = 0; k < after.size(); ++k) {
        const double d = after[k].DistanceTo(ON_3dPoint::Origin) - before[k].DistanceTo(ON_3dPoint::Origin);
        most = std::max(most, d), least = std::min(least, d);
    }
    CHECK(most > 0.05);
    CHECK(least > -0.05);
    // The smooth surface rose there too.
    const ON_Mesh m = dn::subdSurfaceMesh(*sd, 2), m0 = dn::subdSurfaceMesh(sphere, 2);
    double top = 0, top0 = 0;
    for (int i = 0; i < m.VertexCount(); ++i) top = std::max(top, double(m.m_V[i].z));
    for (int i = 0; i < m0.VertexCount(); ++i) top0 = std::max(top0, double(m0.m_V[i].z));
    CHECK(top > top0 + 0.02);
    CHECK(s.doc.undoName() == "Sculpt");
    s.run.input({dn::Input::Kind::Enter});
    CHECK(!s.run.active());
}

// 2: the same with X symmetry: the other side rises the same, within 1e-9.
TEST(sculpt_2_symmetry_x_mirrors_exactly)
{
    Session s;
    const ON_SubD sphere = subdSphere(5);
    const auto id = s.doc.add(sphere);
    const auto before = dn::subdControlPoints(sphere);
    s.doc.setSelection({id});
    s.type({"Sculpt", "Brush=Clay", "Radius=3", "Strength=80"});
    CHECK(dn::rememberedSculpt().symX);  // on by default
    s.stroke({down(2, -1), down(2.5, 0), down(3, 1)});
    const auto* sd = ON_SubD::Cast(s.geometry(id));
    if (!sd) { CHECK(false); return; }
    const auto after = dn::subdControlPoints(*sd);
    double worst = 0, moved = 0;
    int pairs = 0;
    for (size_t i = 0; i < before.size(); ++i) {
        // Its mirror partner across x = 0.
        const ON_3dPoint m(-before[i].x, before[i].y, before[i].z);
        for (size_t j = 0; j < before.size(); ++j)
            if (before[j].DistanceTo(m) < 1e-9) {
                const ON_3dPoint a = after[i], b = after[j];
                worst = std::max(worst, ON_3dPoint(-a.x, a.y, a.z).DistanceTo(b));
                ++pairs;
            }
        moved = std::max(moved, after[i].DistanceTo(before[i]));
    }
    CHECK(pairs == int(before.size()));
    CHECK(moved > 0.05);
    CHECK(worst <= 1e-9);
    std::printf("  sculpt symmetry: moved up to %.4f, left/right differ by %.2e\n", moved, worst);
}

// 3: half a mesh sphere masked, then Inflate over all of it: the masked half does not move.
// 4: MaskInvert, Inflate again: the other half moves, the first does not.
TEST(sculpt_3_4_mask_then_inflate_then_invert)
{
    Session s;
    const ON_Mesh sphere = sphereMesh(5, 48, 24);
    const auto id = s.doc.add(sphere);
    s.doc.setSelection({id});
    // Three dabs at the +X pole with a radius reaching the meridian x = 0 (5 x sqrt 2): each press is a dab.
    s.type({"Sculpt", "Symmetry=Off", "Brush=Mask", "Radius=7.0710678", "Strength=100"});
    for (int k = 0; k < 3; ++k) s.stroke({fromRight(0, 0)});
    const auto* m1 = ON_Mesh::Cast(s.geometry(id));
    if (!m1) { CHECK(false); return; }
    const auto mask = dn::sculptMask(*m1);
    CHECK(mask.size() == size_t(m1->VertexCount()));
    if (mask.size() != size_t(m1->VertexCount())) return;
    int full = 0, freeLeft = 0;
    bool rightAllMasked = true, leftAllFree = true;
    for (int v = 0; v < m1->VertexCount(); ++v) {
        const double x = m1->m_V[v].x;
        if (x > 3.0 && mask[size_t(v)] < 1) rightAllMasked = false;
        if (x < -0.01 && mask[size_t(v)] > 0) leftAllFree = false;
        full += mask[size_t(v)] >= 1;
        freeLeft += x < -0.01;
    }
    CHECK(rightAllMasked);
    CHECK(leftAllFree);
    CHECK(full > 100);
    CHECK(dn::hasSculptMask(*m1));
    // Inflate everything (a brush bigger than the sphere).
    const auto v1 = verticesOf(*m1);
    s.type({"Brush=Inflate", "Radius=30", "Strength=100"});
    s.stroke({down(0, 0), down(0.2, 0)});
    const auto* m2 = ON_Mesh::Cast(s.geometry(id));
    if (!m2) { CHECK(false); return; }
    const auto v2 = verticesOf(*m2);
    bool maskedStill = true;
    int movedFree = 0;
    for (size_t v = 0; v < v2.size(); ++v) {
        if (mask[v] >= 1 && v2[v] != v1[v]) maskedStill = false;
        if (mask[v] == 0 && v2[v].DistanceTo(v1[v]) > 1e-3) ++movedFree;
    }
    CHECK(maskedStill);
    CHECK(movedFree >= freeLeft - 2);
    // 4: inverted: the first half moves now, the other stays.
    s.type({"MaskInvert"});
    const auto* m3 = ON_Mesh::Cast(s.geometry(id));
    if (!m3) { CHECK(false); return; }
    const auto inv = dn::sculptMask(*m3);
    CHECK(inv.size() == mask.size());
    if (inv.size() != mask.size()) return;
    for (size_t v = 0; v < inv.size(); ++v) CHECK(std::abs(inv[v] - (1 - mask[v])) < 1e-6);
    const auto v3 = verticesOf(*m3);
    s.stroke({down(0, 0), down(0.2, 0)});
    const auto* m4 = ON_Mesh::Cast(s.geometry(id));
    if (!m4) { CHECK(false); return; }
    const auto v4 = verticesOf(*m4);
    bool firstMoved = true, otherStill = true;
    for (size_t v = 0; v < v4.size(); ++v) {
        if (mask[v] >= 1 && v4[v].DistanceTo(v3[v]) < 1e-3) firstMoved = false;
        if (mask[v] == 0 && v4[v] != v3[v]) otherStill = false;
    }
    CHECK(firstMoved);
    CHECK(otherStill);
    // MaskClear takes it off.
    s.type({"MaskClear"});
    CHECK(!dn::hasSculptMask(*s.geometry(id)));
}

// 5: a Standard stroke on a NURBS surface pushes its control points up; same degree, same number of points.
TEST(sculpt_5_standard_on_nurbs_surface)
{
    Session s;
    ON_NurbsSurface ns(3, true, 4, 4, 8, 8);
    for (int d = 0; d < 2; ++d) ns.MakeClampedUniformKnotVector(d, 10.0 / 5);
    for (int i = 0; i < 8; ++i)
        for (int j = 0; j < 8; ++j) ns.SetCV(i, j, P(10.0 * i / 7, 10.0 * j / 7, 0));
    ON_Brep b;
    ON_NurbsSurface* srf = new ON_NurbsSurface(ns);
    b.Create(srf);
    CHECK(b.IsValid());
    const auto id = s.doc.add(b);
    s.doc.setSelection({id});
    s.type({"Sculpt", "Symmetry=Off", "Brush=Standard", "Radius=3", "Strength=100"});
    s.stroke({down(4, 5), down(4.5, 5), down(5, 5), down(5.5, 5), down(6, 5)});
    const auto* out = ON_Brep::Cast(s.geometry(id));
    if (!out) { CHECK(false); return; }
    CHECK(out->m_F.Count() == 1);
    ON_NurbsSurface got;
    CHECK(out->m_F[0].GetNurbForm(got) != 0);
    CHECK(got.Degree(0) == 3 && got.Degree(1) == 3);
    CHECK(got.CVCount(0) == 8 && got.CVCount(1) == 8);
    double up = 0;
    for (int i = 0; i < 8; ++i)
        for (int j = 0; j < 8; ++j) {
            ON_3dPoint cv;
            got.GetCV(i, j, cv);
            up = std::max(up, cv.z);
            CHECK(cv.z >= -1e-9);
        }
    CHECK(up > 0.1);
    std::printf("  sculpt surface: control points pushed up to %.3f\n", up);
}

// 6: Move from the object out past its outline: it keeps following, at the depth it began.
TEST(sculpt_6_move_off_the_outline_keeps_depth)
{
    Session s;
    const ON_Mesh sphere = sphereMesh(5, 32, 16);
    const auto id = s.doc.add(sphere);
    s.doc.setSelection({id});
    s.type({"Sculpt", "Symmetry=Off", "Brush=Move", "Radius=2"});
    std::vector<ON_Line> rays;
    for (int k = 0; k <= 24; ++k) rays.push_back(down(0.5 * k, 0));  // from the top to x = 12, far off the sphere
    s.stroke(rays);
    const auto* m = ON_Mesh::Cast(s.geometry(id));
    if (!m) { CHECK(false); return; }
    // The top pole (the vertex at (0, 0, 5)) went with the cursor, staying at z = 5.
    double best = 1e300;
    ON_3dPoint top;
    for (int v = 0; v < m->VertexCount(); ++v) {
        const ON_3dPoint p = m->Vertex(v);
        if (std::abs(p.z - 5) < 1e-4 && p.DistanceTo(P(12, 0, 5)) < best) best = p.DistanceTo(P(12, 0, 5)), top = p;
    }
    CHECK(best < 1e-4);
    CHECK(std::abs(top.z - 5) < 1e-5);
    std::printf("  sculpt move: the grabbed point ended %.2e from the cursor\n", best);
}

// 7: Undo after a stroke puts it back exactly; the undo step keeps only the moved points (less than a tenth of the mesh).
TEST(sculpt_7_undo_keeps_only_moved_points)
{
    Session s;
    const ON_Mesh sphere = sphereMesh(5, 320, 160);
    const auto id = s.doc.add(sphere);
    const std::shared_ptr<const ON_Geometry> original = s.doc.find(id)->geometry;
    const auto* m0 = ON_Mesh::Cast(original.get());
    s.doc.setSelection({id});
    s.type({"Sculpt", "Brush=Clay", "Radius=1", "Strength=60"});
    s.stroke({fromRight(0, 0), fromRight(0.5, 0), fromRight(1, 0.3)});
    const auto* m1 = ON_Mesh::Cast(s.geometry(id));
    if (!m1 || !m0) { CHECK(false); return; }
    const auto after = verticesOf(*m1);
    CHECK(after != verticesOf(*m0));
    const size_t kept = s.doc.lastUndoBytes(), whole = m0->SizeOf();
    CHECK(kept > 0);
    CHECK(kept * 10 < whole);
    std::printf("  sculpt undo: the step keeps %zu bytes, the mesh is %zu\n", kept, whole);
    s.run.input({dn::Input::Kind::Enter});
    CHECK(s.doc.undo());
    const auto* m2 = ON_Mesh::Cast(s.geometry(id));
    if (!m2) { CHECK(false); return; }
    CHECK(verticesOf(*m2) == verticesOf(*m0));
    bool normals = true;
    for (int v = 0; v < m0->VertexCount(); ++v) normals = normals && m2->m_N[v] == m0->m_N[v];
    CHECK(normals);
    CHECK(s.doc.redo());
    CHECK(verticesOf(*ON_Mesh::Cast(s.geometry(id))) == after);
    // A SubD's stroke undone too.
    const auto sid = s.doc.add(subdSphere(5));
    const auto sp = dn::subdControlPoints(*ON_SubD::Cast(s.geometry(sid)));
    s.doc.setSelection({sid});
    s.type({"Sculpt"});
    s.stroke({fromRight(0, 0), fromRight(0.5, 0)});
    CHECK(dn::subdControlPoints(*ON_SubD::Cast(s.geometry(sid))) != sp);
    s.run.input({dn::Input::Kind::Enter});
    CHECK(s.doc.undo());
    CHECK(dn::subdControlPoints(*ON_SubD::Cast(s.geometry(sid))) == sp);
}

// 8: continuous strokes on a mesh of half a million faces: each move (brush, object made again, display mesh) within
// 16 ms.
TEST(sculpt_8_half_million_faces_fast)
{
    Session s;
    const ON_Mesh sphere = sphereMesh(5, 708, 354);  // 250,632 quads... doubled below
    ON_Mesh dense = sphere;
    // Quads cut in two: about half a million triangles.
    dense.m_F.SetCount(0);
    for (int f = 0; f < sphere.FaceCount(); ++f) {
        const ON_MeshFace& q = sphere.m_F[f];
        ON_MeshFace a, b;
        a.vi[0] = q.vi[0], a.vi[1] = q.vi[1], a.vi[2] = a.vi[3] = q.vi[2];
        dense.m_F.Append(a);
        if (!q.IsTriangle()) {
            b.vi[0] = q.vi[0], b.vi[1] = q.vi[2], b.vi[2] = b.vi[3] = q.vi[3];
            dense.m_F.Append(b);
        }
    }
    CHECK(dense.FaceCount() >= 490000);
    const auto id = s.doc.add(dense);
    s.doc.setSelection({id});
    s.type({"Sculpt", "Brush=Clay", "Radius=0.6", "Strength=50"});
    (void)dn::cachedMesh(s.doc.find(id)->geometry);
    std::vector<double> times;
    for (int k = 0; k <= 30; ++k) {
        s.run.setCursorRay(down(-1.5 + 0.1 * k, 0.3 * std::sin(0.3 * k)), {});
        dn::Input in;
        in.kind = dn::Input::Kind::Drag;
        in.part = k == 0 ? 0 : 1;
        const auto t0 = std::chrono::steady_clock::now();
        s.run.input(in);
        (void)dn::cachedMesh(s.doc.find(id)->geometry);  // what the viewport draws: the faces and the outline
        (void)dn::cachedOutline(s.doc.find(id)->geometry);
        times.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    }
    dn::Input up;
    up.kind = dn::Input::Kind::Drag;
    up.part = 2;
    s.run.input(up);
    double sum = 0, most = 0;
    for (size_t k = 1; k < times.size(); ++k) sum += times[k], most = std::max(most, times[k]);
    const double avg = sum / double(times.size() - 1);
    std::printf("  sculpt 500k faces: %d faces, a move takes %.2f ms on average, %.2f ms at most\n", dense.FaceCount(), avg, most);
    CHECK(avg <= testing::loadScaled(16));  // card 75D: 16 ms on an idle machine, by the load
    CHECK(s.doc.undoName() == "Sculpt");
}

// Card SCULPT-AI-P (docs/commands/sculpt_ai.md): the display mesh of each move says which points the move changed
// (DisplayMesh::liveSeries, liveFrame, liveChanges), so a view sends only those to the graphics card. Here three "views"
// keep a copy of the points as a card would: one brought up to date at every move, one at every third, one at every
// eleventh (further back than the list reaches: it must see that and take every point). Each must end up with exactly
// the mesh's points and normals, or a view would show a stale surface.
TEST(sculpt_p_live_changes_complete)
{
    Session s;
    const auto id = s.doc.add(sphereMesh(5, 160, 80));
    s.doc.setSelection({id});
    s.type({"Sculpt", "Brush=Clay", "Radius=0.8", "Strength=60", "Symmetry=Off", "DynamicTopology=Off"});
    struct View {
        int every = 1;
        std::uint64_t series = 0;
        long frame = 0;
        std::vector<ON_3dPoint> points;
        std::vector<ON_3dVector> normals;
        int whole = 0, partial = 0;
        void show(const dn::DisplayMesh& m)
        {
            if (series != m.liveSeries || points.size() != m.vertices.size()) {
                series = m.liveSeries, frame = m.liveFrame, points = m.vertices, normals = m.normals, ++whole;
                return;
            }
            if (frame == m.liveFrame) return;
            const auto& lc = m.liveChanges;
            const bool reaches = lc && !lc->empty() && m.liveFrame > frame && lc->front().first <= frame + 1 && lc->back().first == m.liveFrame &&
                                 lc->back().first - lc->front().first + 1 == long(lc->size());
            if (!reaches) {
                points = m.vertices, normals = m.normals, ++whole;
            } else {
                for (const auto& [f, verts] : *lc)
                    if (f > frame)
                        for (int v : *verts) points[size_t(v)] = m.vertices[size_t(v)], normals[size_t(v)] = m.normals[size_t(v)];
                ++partial;
            }
            frame = m.liveFrame;
        }
        bool same(const dn::DisplayMesh& m) const
        {
            if (points.size() != m.vertices.size()) return false;
            for (size_t i = 0; i < points.size(); ++i)
                if (points[i] != m.vertices[i] || normals[i] != m.normals[i]) return false;
            return true;
        }
    };
    View each{1}, third{3}, far{11};
    std::uint64_t series = 0;
    long lastFrame = 0;
    int moves = 0, wrong = 0, steps = 0;
    size_t fewest = 0, most = 0;
    for (int stroke = 0; stroke < 2; ++stroke) {
        for (int k = 0; k <= 24; ++k) {
            s.run.setCursorRay(down(-1.2 + 0.1 * k, (stroke ? 0.9 : -0.4) + 0.2 * std::sin(0.4 * k)), {});
            dn::Input in;
            in.kind = dn::Input::Kind::Drag;
            in.part = k == 0 ? 0 : 1;
            s.run.input(in);
            const auto dm = dn::cachedMesh(s.doc.find(id)->geometry);
            if (!dm || !dm->liveSeries) continue;  // nothing moved yet (the press beside the object)
            ++moves;
            if (!series) series = dm->liveSeries;
            CHECK(dm->liveSeries == series);  // the same faces all along
            if (lastFrame) steps += dm->liveFrame == lastFrame + 1 || dm->liveFrame == lastFrame;
            lastFrame = dm->liveFrame;
            CHECK(dm->liveChanges && !dm->liveChanges->empty() && dm->liveChanges->back().first == dm->liveFrame);
            CHECK(dm->liveChanges && dm->liveChanges->size() <= 8);
            if (dm->liveChanges && !dm->liveChanges->empty()) {
                const size_t n = dm->liveChanges->back().second->size();
                fewest = fewest ? std::min(fewest, n) : n, most = std::max(most, n);
            }
            for (View* v : {&each, &third, &far})
                if (moves % v->every == 0 || v->points.empty()) {
                    v->show(*dm);
                    wrong += !v->same(*dm);
                }
        }
        dn::Input up;
        up.kind = dn::Input::Kind::Drag;
        up.part = 2;
        s.run.input(up);
    }
    std::printf("  sculpt live changes: %d moves, a move changes %zu to %zu of %zu points; views: whole/partial %d/%d, %d/%d, %d/%d\n", moves,
                fewest, most, each.points.size(), each.whole, each.partial, third.whole, third.partial, far.whole, far.partial);
    CHECK(moves >= 40);
    CHECK(steps == moves - 1);          // a frame a move, none skipped
    CHECK(wrong == 0);                  // every view holds exactly the mesh's points
    CHECK(each.whole == 1 && each.partial >= moves - 8);  // sent whole once, then only what moved (a move that moved nothing: nothing)
    CHECK(third.whole == 1 && third.partial >= 10);       // three moves back: the list reaches
    CHECK(far.whole >= 3);                                // eleven back: it does not, and the view sees that
    CHECK(most * 4 < each.points.size());                 // a move changes a small part of the mesh
    s.type({""});
    // After the stroke and after Sculpt the object's own display mesh is an ordinary one again.
    const auto after = dn::cachedMesh(s.doc.find(id)->geometry);
    CHECK(after && after->vertices.size() > 0);
}

// 9: saved and opened again: the mask is still there and the shape the same (the file read as Rhino would: the mask is
// DNURBS user data, the mesh an ordinary mesh).
TEST(sculpt_9_mask_saved_in_3dm)
{
    Session s;
    const ON_Mesh sphere = sphereMesh(5, 24, 12);
    const auto id = s.doc.add(sphere);
    const auto sid = s.doc.add(subdSphere(3));
    s.doc.setSelection({id, sid});
    s.type({"Sculpt", "Brush=Mask", "Radius=4", "Strength=100"});
    s.stroke({down(0, 0), down(0.5, 0)});
    s.type({"Brush=Clay"});
    s.stroke({fromRight(0, 0), fromRight(0, 0.4)});
    s.run.input({dn::Input::Kind::Enter});
    const auto mask = dn::sculptMask(*s.geometry(id)), smask = dn::sculptMask(*s.geometry(sid));
    CHECK(!mask.empty());
    CHECK(!smask.empty());
    const auto shape = verticesOf(*ON_Mesh::Cast(s.geometry(id)));
    const auto sshape = dn::subdControlPoints(*ON_SubD::Cast(s.geometry(sid)));
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_sculpt_mask.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    CHECK(back.objects().size() == 2);
    int found = 0;
    for (const auto& o : back.objects()) {
        if (const auto* m = ON_Mesh::Cast(o.geometry.get())) {
            CHECK(dn::sculptMask(*m) == mask);
            CHECK(verticesOf(*m) == shape);
            ++found;
        } else if (const auto* sd = ON_SubD::Cast(o.geometry.get())) {
            CHECK(dn::sculptMask(*sd) == smask);
            CHECK(dn::subdControlPoints(*sd) == sshape);
            ++found;
        }
    }
    CHECK(found == 2);
    // The file read by plain openNURBS: an ordinary mesh with user data that names DNURBS.
    ONX_Model model;
    CHECK(model.Read(path.c_str()));
    int meshes = 0;
    ONX_ModelComponentIterator it(model, ON_ModelComponent::Type::ModelGeometry);
    for (const ON_ModelComponent* c = it.FirstComponent(); c; c = it.NextComponent()) {
        const auto* mg = ON_ModelGeometryComponent::Cast(c);
        const auto* m = mg ? ON_Mesh::Cast(mg->Geometry(nullptr)) : nullptr;
        if (!m) continue;
        ++meshes;
        CHECK(m->VertexCount() == int(shape.size()));
        CHECK(m->FirstUserData() != nullptr);
    }
    CHECK(meshes == 1);
    // DNURBS_SCULPT_KEEP_3DM=<file>: a copy kept (to open it in Rhino and compare).
    if (const char* keep = std::getenv("DNURBS_SCULPT_KEEP_3DM")) std::filesystem::copy_file(path, keep, std::filesystem::copy_options::overwrite_existing);
    std::filesystem::remove(path);
}

// More: the mask API keeps its layout; SculptSubdividePatch adds points where the brush is; MaskByCavity masks hollows.
TEST(sculpt_mask_api_layouts)
{
    ON_Mesh m = sphereMesh(1, 8, 4);
    CHECK(dn::sculptMaskSize(m) == size_t(m.VertexCount()));
    CHECK(dn::sculptMask(m).empty());
    std::vector<float> mask(size_t(m.VertexCount()), 0.f);
    mask[3] = 0.5f;
    CHECK(dn::setSculptMask(m, mask));
    CHECK(dn::sculptMask(m) == mask);
    CHECK(!dn::setSculptMask(m, std::vector<float>(3, 1.f)));  // wrong size
    std::unique_ptr<ON_Mesh> copy(static_cast<ON_Mesh*>(m.Duplicate()));
    CHECK(dn::sculptMask(*copy) == mask);  // copied with the geometry
    CHECK(dn::setSculptMask(m, {}));
    CHECK(!dn::hasSculptMask(m));
    // SubD: by vertex id.
    ON_SubD sd = subdSphere(2);
    std::vector<float> sm(dn::sculptMaskSize(sd), 0.f);
    sm[0] = 1;
    CHECK(dn::setSculptMask(sd, sm));
    CHECK(dn::sculptMask(sd) == sm);
    // Pieces drawn dark.
    std::shared_ptr<const ON_Geometry> g(copy.release());
    const auto pieces = dn::sculptMaskPieces(g);
    CHECK(!pieces.empty());
}

TEST(sculpt_subdivide_patch_mesh_and_subd)
{
    Session s;
    const ON_Mesh sphere = sphereMesh(5, 16, 8);
    const auto id = s.doc.add(sphere);
    s.doc.setSelection({id});
    s.type({"SculptSubdividePatch", "Radius=3", "EdgeLength=0.5"});
    s.stroke({down(0, 0)});
    const auto* m = ON_Mesh::Cast(s.geometry(id));
    if (!m) { CHECK(false); return; }
    CHECK(m->VertexCount() > sphere.VertexCount());
    CHECK(m->IsValid());
    // No cracks: every edge of the result has two faces (the sphere is closed once its seam is joined).
    auto net = dn::sculptNetOf(*m);
    CHECK(net.has_value());
    s.run.input({dn::Input::Kind::Enter});
    CHECK(s.doc.undoName() == "SculptSubdividePatch");
    // SubD: faces there subdivided once.
    const auto sid = s.doc.add(subdSphere(5));
    const unsigned before = ON_SubD::Cast(s.geometry(sid))->VertexCount();
    s.doc.setSelection({sid});
    s.type({"SculptSubdividePatch", "Radius=3"});
    s.stroke({down(0, 0)});
    s.run.input({dn::Input::Kind::Enter});
    const auto* sd = ON_SubD::Cast(s.geometry(sid));
    CHECK(sd && sd->VertexCount() > before);
}

// Symmetry holds for Subdivide too (the user, 2026-12-22): both sides gain the same points, a face both copies reach once.
TEST(sculpt_subdivide_patch_is_symmetric)
{
    // The different places of the points (a mesh's seam has two vertices at one place).
    const auto places = [](const ON_Geometry* g) {
        std::vector<ON_3dPoint> all, p;
        if (const auto* m = ON_Mesh::Cast(g)) all = verticesOf(*m);
        if (const auto* sd = ON_SubD::Cast(g)) {
            ON_SubDVertexIterator it(*sd);
            for (const ON_SubDVertex* v = it.FirstVertex(); v; v = it.NextVertex()) all.push_back(v->ControlNetPoint());
        }
        for (const auto& a : all)
            if (std::none_of(p.begin(), p.end(), [&](const ON_3dPoint& b) { return b.DistanceTo(a) < 1e-4; })) p.push_back(a);
        return p;
    };
    const auto mirrored = [&](const ON_Geometry* g) {
        const auto p = places(g);
        return !p.empty() && std::all_of(p.begin(), p.end(), [&](const ON_3dPoint& a) {
            return std::any_of(p.begin(), p.end(), [&](const ON_3dPoint& b) { return b.DistanceTo(P(-a.x, a.y, a.z)) < 1e-4; });
        });
    };
    const auto points = [&](const ON_Geometry* g) { return int(places(g).size()); };
    ON_SubD ball = subdSphere(5);
    ball.GlobalSubdivide(2u);
    ball.ClearInactiveLevels();  // as the commands leave it
    const ON_Mesh sphere = sphereMesh(5, 16, 8);
    for (const ON_Geometry* shape : {static_cast<const ON_Geometry*>(&ball), static_cast<const ON_Geometry*>(&sphere)})
        for (const bool inSculpt : {true, false}) {
            const auto gained = [&](const char* symmetry, double x, bool& even) {
                Session s;
                const auto id = ON_SubD::Cast(shape) ? s.doc.add(ball) : s.doc.add(sphere);
                const int before = points(s.geometry(id));
                CHECK(mirrored(s.geometry(id)));
                s.doc.setSelection({id});
                if (inSculpt) {
                    s.type({"Sculpt", "Move", "Radius=1.5", symmetry});
                    s.stroke({down(x, 0.3)});  // pressed and let go: nothing moves
                    s.type({"Subdivide"});
                } else {
                    s.type({"SculptSubdividePatch", "Radius=1.5", symmetry});
                    s.stroke({down(x, 0.3)});
                }
                s.run.input({dn::Input::Kind::Enter});
                even = mirrored(s.geometry(id));
                return points(s.geometry(id)) - before;
            };
            bool even = false;
            const int one = gained("Symmetry=Off", 3, even);
            CHECK(one > 0 && !even);
            const int two = gained("Symmetry=X", 3, even);
            std::printf("  subdivide patch: %d points on one side, %d with symmetry, even: %d\n", one, two, int(even));
            CHECK(two == 2 * one && even);
            // Across the plane: the two copies overlap, no face refined twice.
            const int middle = gained("Symmetry=X", 0.4, even);
            CHECK(middle > 0 && even);
            CHECK(middle < 2 * gained("Symmetry=Off", 0.4, even));
        }
}

// The edges a view draws follow the brush at every move on a dense mesh too (the user, 2026-12-22: after a remesh the
// strokes showed only when let go), made again only near the brush.
TEST(sculpt_dense_mesh_edges_follow_live)
{
    const ON_Mesh sphere = sphereMesh(10, 240, 120);  // 28800 faces
    using Edge = std::array<double, 6>;
    const auto edgeOf = [](ON_3dPoint a, ON_3dPoint b) {
        for (int k = 0; k < 3; ++k) a[k] = double(float(a[k])) + 0.0, b[k] = double(float(b[k])) + 0.0;  // no -0
        if (std::lexicographical_compare(&b.x, &b.x + 3, &a.x, &a.x + 3)) std::swap(a, b);
        return Edge{a.x, a.y, a.z, b.x, b.y, b.z};
    };
    const auto tidy = [](std::vector<Edge>& e) { std::sort(e.begin(), e.end()), e.erase(std::unique(e.begin(), e.end()), e.end()); };
    for (const char* brush : {"Clay", "Move", "SnakeHook"}) {
        Session s;
        const auto id = s.doc.add(sphere);
        s.doc.setSelection({id});
        s.type({"Sculpt", brush, "Radius=2", "Symmetry=X"});
        std::vector<std::shared_ptr<const std::vector<dn::WireSamples>>> before;
        for (int k = 0; k < 6; ++k) {
            // Above the sphere's side, moving out and along.
            s.run.setCursorRay(ON_Line(P(3 + 0.4 * k, -50, 2 + 0.3 * k), P(3 + 0.4 * k, 50, 2 + 0.3 * k)), {});
            dn::Input in;
            in.kind = dn::Input::Kind::Drag;
            in.part = k == 0 ? 0 : 1;
            s.run.input(in);
            if (k == 0) continue;
            const auto g = s.doc.find(id)->geometry;
            const auto pieces = dn::seededMeshWirePieces(g);
            CHECK(!pieces.empty());
            std::vector<Edge> shown, real;
            for (const auto& piece : pieces)
                if (piece)
                    for (const auto& w : *piece) shown.push_back(edgeOf(w.pts[0], w.pts[1]));
            const auto* m = ON_Mesh::Cast(g.get());
            for (int f = 0; f < m->FaceCount(); ++f) {
                const ON_MeshFace& F = m->m_F[f];
                const int n = F.IsTriangle() ? 3 : 4;
                for (int c = 0; c < n; ++c)
                    if (F.vi[c] != F.vi[(c + 1) % n]) real.push_back(edgeOf(m->Vertex(F.vi[c]), m->Vertex(F.vi[(c + 1) % n])));
            }
            tidy(shown), tidy(real);
            CHECK(shown == real);
            if (k > 1) {
                int kept = 0, all = 0;
                for (size_t c = 0; c < pieces.size(); ++c)
                    if (pieces[c]) ++all, kept += c < before.size() && pieces[c] == before[c];
                if (k == 5) std::printf("  live edges, %s: %d of %d pieces kept in a move, %d edges\n", brush, kept, all, int(shown.size()));
                CHECK(kept > all / 2);
            }
            before = pieces;
        }
        s.stroke({ON_Line(P(5, -50, 3.5), P(5, 50, 3.5))});
        s.run.input({dn::Input::Kind::Enter});
        CHECK(dn::seededMeshWirePieces(s.doc.find(id)->geometry).empty());
    }
}

TEST(sculpt_mask_by_cavity_masks_hollows)
{
    Session s;
    ON_Mesh plane;
    const int n = 21;
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const double x = i - 10, y = j - 10;
            // A groove along y = 0.
            plane.m_V.Append(ON_3fPoint(float(x), float(y), float(std::abs(y) < 0.5 ? -0.8 : 0)));
        }
    for (int j = 0; j + 1 < n; ++j)
        for (int i = 0; i + 1 < n; ++i) plane.SetQuad(plane.m_F.Count(), i + j * n, i + 1 + j * n, i + 1 + (j + 1) * n, i + (j + 1) * n);
    plane.ComputeVertexNormals();
    const auto id = s.doc.add(plane);
    s.doc.setSelection({id});
    s.type({"MaskByCavity"});
    const auto mask = dn::sculptMask(*s.geometry(id));
    CHECK(mask.size() == size_t(n * n));
    if (mask.size() != size_t(n * n)) return;
    CHECK(mask[size_t(10 + 10 * n)] > 0.9f);  // in the groove
    CHECK(mask[size_t(10 + 2 * n)] == 0.f);   // flat
}

// Polysurfaces keep their seams closed; Twist and SnakeHook move points; Shift smooths.
TEST(sculpt_polysurface_keeps_seams)
{
    Session s;
    ON_3dPoint c[8] = {P(0, 0, 0), P(10, 0, 0), P(10, 10, 0), P(0, 10, 0), P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10)};
    std::unique_ptr<ON_Brep> box(ON_BrepBox(c));
    // Six flat faces of 2 x 2 control points: the corners, each shared by three faces (welded: they move together).
    CHECK(box->IsValid());
    const auto id = s.doc.add(*box);
    s.doc.setSelection({id});
    s.type({"Sculpt", "Symmetry=Off", "Brush=Standard", "Radius=8", "Strength=100"});
    s.stroke({down(5, 5), down(5.5, 5), down(6, 5)});
    const auto* b = ON_Brep::Cast(s.geometry(id));
    if (!b) { CHECK(false); return; }
    CHECK(b->m_F.Count() == 6);
    CHECK(b->IsSolid());
    CHECK(b->IsValid());
    // The top corners went up together, the bottom ones stayed.
    ON_BoundingBox bb = b->BoundingBox();
    CHECK(bb.m_max.z > 10.005);
    CHECK(std::abs(bb.m_min.z) < 1e-9);
}

TEST(sculpt_other_brushes_move_points)
{
    for (const char* brush : {"Brush=Crease", "Brush=Flatten", "Brush=Pinch", "Brush=SnakeHook", "Brush=Twist", "Brush=Smooth", "Brush=Standard"}) {
        Session s;
        ON_Mesh sphere = sphereMesh(5, 32, 16);
        // A little noise so Smooth and Flatten have something to do.
        for (int v = 0; v < sphere.VertexCount(); ++v) sphere.m_V[v] = sphere.m_V[v] * float(1 + 0.02 * std::sin(v * 1.7));
        const auto id = s.doc.add(sphere);
        const auto before = verticesOf(sphere);
        s.doc.setSelection({id});
        s.type({"Sculpt", brush, "Radius=2", "Strength=80", "DynamicTopology=Off"});  // same vertices, compared one by one
        s.stroke({down(0, 0), down(0.5, 0.2), down(1, 0.6), down(1.5, 0.6)});
        const auto after = verticesOf(*ON_Mesh::Cast(s.geometry(id)));
        double moved = 0;
        for (size_t k = 0; k < after.size(); ++k) moved = std::max(moved, after[k].DistanceTo(before[k]));
        if (!(moved > 1e-3)) std::printf("  %s moved nothing\n", brush);
        CHECK(moved > 1e-3);
    }
    // Shift: Smooth for the stroke, whatever the brush.
    Session s;
    ON_Mesh sphere = sphereMesh(5, 32, 16);
    for (int v = 0; v < sphere.VertexCount(); ++v) sphere.m_V[v] = sphere.m_V[v] * float(1 + 0.05 * std::sin(v * 1.7));
    const auto id = s.doc.add(sphere);
    s.doc.setSelection({id});
    s.type({"Sculpt", "Brush=Inflate", "Radius=3", "Strength=100"});
    s.held = dn::CommandContext::HeldShift;
    auto rough = [](const ON_Mesh& m) {
        double r = 0;
        for (int v = 0; v < m.VertexCount(); ++v) r += std::abs(ON_3dVector(m.Vertex(v)).Length() - 5);
        return r;
    };
    const double r0 = rough(sphere);
    s.stroke({down(0, 0), down(0.5, 0), down(1, 0)});
    CHECK(rough(*ON_Mesh::Cast(s.geometry(id))) < r0);
    // The brush is still Inflate afterwards.
    CHECK(dn::rememberedSculpt().brush == dn::SculptBrush::Inflate);
}

TEST(sculpt_options_and_lazy_mouse)
{
    Session s;
    const auto id = s.doc.add(sphereMesh(5, 32, 16));
    s.doc.setSelection({id});
    s.type({"Sculpt", "Brush=Pinch", "Symmetry=XZ", "SymmetryFrame=CPlane", "LazyMouse=On", "Falloff=Linear", "Invert=Yes"});
    const auto& st = dn::rememberedSculpt();
    CHECK(st.brush == dn::SculptBrush::Pinch);
    CHECK(st.symX && !st.symY && st.symZ && st.symFrame == dn::SculptSettings::SymmetryFrame::CPlane);
    CHECK(st.lazy && st.invert && st.falloff == dn::SculptFalloff::Linear);
    const double r = st.radius;
    s.type({"BrushLarger"});
    CHECK(std::abs(dn::rememberedSculpt().radius - r * 1.25) < 1e-12);
    s.type({"Grab"});  // DONG CLAY's names work too
    CHECK(dn::rememberedSculpt().brush == dn::SculptBrush::Move);
    CHECK(dn::sculptBrushNamed("spiral") == dn::SculptBrush::Twist);
    // LazyMouse: the stroke still works, with the tip behind the cursor.
    s.type({"Brush=Clay", "Symmetry=Off", "Invert=No"});
    const auto before = verticesOf(*ON_Mesh::Cast(s.geometry(id)));
    s.stroke({down(0, 0), down(1, 0), down(2, 0), down(3, 0)});
    CHECK(verticesOf(*ON_Mesh::Cast(s.geometry(id))) != before);
}

// The user, 2026-11-17: symmetry about the object itself (SymmetryFrame=Object): its own centre and axes. A SubD sphere
// moved off the origin and turned 30 degrees: a stroke on one side comes out mirrored about the sphere's own plane, which
// the world's planes would miss entirely.
TEST(sculpt_symmetry_about_the_object_itself)
{
    // The copies alone: through the object's centre, across its own x axis.
    {
        dn::SculptSettings st;
        st.symFrame = dn::SculptSettings::SymmetryFrame::Object;
        ON_Plane own(P(20, 5, 3), ON_3dVector(std::cos(0.5), std::sin(0.5), 0), ON_3dVector(-std::sin(0.5), std::cos(0.5), 0));
        const auto copies = dn::sculptSymmetric({own.PointAt(2, 1, 0.5), own.xaxis, false}, st, ON_xy_plane, own);
        CHECK(copies.size() == 2);
        if (copies.size() == 2) {
            CHECK(copies[1].centre.DistanceTo(own.PointAt(-2, 1, 0.5)) < 1e-12);
            CHECK((copies[1].drag + own.xaxis).Length() < 1e-12);
            CHECK(copies[1].mirrored);
        }
        // An object's frame: its own axes through its box's centre.
        ON_Mesh m = sphereMesh(2, 8, 4);
        m.Translate(ON_3dVector(7, 0, 0));
        const ON_Plane f = dn::sculptObjectFrame(m, ON_xy_plane);
        CHECK(f.origin.DistanceTo(P(7, 0, 0)) < 1e-6);
        CHECK(f.xaxis == ON_xy_plane.xaxis);
    }
    Session s;
    ON_SubD sphere = subdSphere(5);
    ON_Xform turn, move;
    turn.Rotation(ON_PI / 6, ON_3dVector::ZAxis, ON_3dPoint::Origin);
    move.Translation(20, 5, 3);
    const ON_Xform place = move * turn;
    sphere.Transform(place);
    ON_Plane frame = ON_xy_plane;
    frame.Transform(place);
    const auto id = s.doc.add(sphere, -1, &frame);
    const auto before = dn::subdControlPoints(sphere);
    s.doc.setSelection({id});
    s.type({"Sculpt", "Brush=Clay", "Radius=3", "Strength=80", "Symmetry=X", "SymmetryFrame=Object"});
    CHECK(dn::rememberedSculpt().symFrame == dn::SculptSettings::SymmetryFrame::Object);
    // A stroke across the sphere's own +x side, seen from above.
    std::vector<ON_Line> rays;
    for (int k = 0; k <= 4; ++k) {
        const ON_3dPoint p = frame.PointAt(2.5, -1 + 0.5 * k, 0);
        rays.push_back(down(p.x, p.y));
    }
    s.stroke(rays);
    const auto* sd = ON_SubD::Cast(s.geometry(id));
    if (!sd) {
        CHECK(false);
        return;
    }
    const auto after = dn::subdControlPoints(*sd);
    ON_Xform mirror;
    mirror.Mirror(frame.origin, frame.xaxis);
    double worst = 0, movedPlus = 0, movedMinus = 0;
    int pairs = 0;
    for (size_t i = 0; i < before.size(); ++i) {
        const ON_3dPoint m = mirror * before[i];
        for (size_t j = 0; j < before.size(); ++j)
            if (before[j].DistanceTo(m) < 1e-9) {
                worst = std::max(worst, (mirror * after[i]).DistanceTo(after[j]));
                ++pairs;
            }
        double x = 0, y = 0, z = 0;
        frame.ClosestPointTo(before[i], &x, &y);
        (void)z;
        const double d = after[i].DistanceTo(before[i]);
        (x > 0 ? movedPlus : movedMinus) = std::max(x > 0 ? movedPlus : movedMinus, d);
    }
    CHECK(pairs == int(before.size()));
    CHECK(movedPlus > 0.05);
    CHECK(movedMinus > 0.05);  // the mirrored side moved too
    CHECK(worst <= 1e-9);
    std::printf("  sculpt object symmetry: moved up to %.3f, mirror sides differ by %.2e\n", std::max(movedPlus, movedMinus), worst);
    s.run.input({dn::Input::Kind::Enter});
    // World planes would not have reached the other side: there it stays (a fresh sphere, world X symmetry).
    Session w;
    const auto id2 = w.doc.add(sphere, -1, &frame);
    w.doc.setSelection({id2});
    w.type({"Sculpt", "Brush=Clay", "Radius=3", "Strength=80", "Symmetry=X", "SymmetryFrame=World"});
    w.stroke(rays);
    const auto after2 = dn::subdControlPoints(*ON_SubD::Cast(w.geometry(id2)));
    double minus2 = 0;
    for (size_t i = 0; i < before.size(); ++i) {
        double x = 0, y = 0;
        frame.ClosestPointTo(before[i], &x, &y);
        if (x < -1) minus2 = std::max(minus2, after2[i].DistanceTo(before[i]));
    }
    CHECK(minus2 < 1e-12);
}

// The user, 2026-11-17: Cmd+Z ended Sculpt. Undo and Redo inside the mode take back and make again its strokes; Sculpt
// goes on, a stroke after an Undo works on the object as undone, and steps from before Sculpt are left alone.
TEST(sculpt_undo_redo_inside_the_mode)
{
    Session s;
    const auto id = s.doc.add(sphereMesh(5, 64, 32));
    const auto v0 = verticesOf(*ON_Mesh::Cast(s.geometry(id)));
    const size_t stepsBefore = s.doc.undoCount();
    s.doc.setSelection({id});
    s.type({"Sculpt", "Brush=Clay", "Radius=1.5", "Strength=60"});
    s.stroke({fromRight(0, 0), fromRight(0.5, 0), fromRight(1, 0.3)});
    const auto v1 = verticesOf(*ON_Mesh::Cast(s.geometry(id)));
    CHECK(v1 != v0);
    s.type({"Undo"});
    CHECK(s.run.active());
    CHECK(verticesOf(*ON_Mesh::Cast(s.geometry(id))) == v0);
    s.type({"Redo"});
    CHECK(s.run.active());
    CHECK(verticesOf(*ON_Mesh::Cast(s.geometry(id))) == v1);
    s.type({"Undo"});
    s.type({"Undo"});  // nothing more of Sculpt's: the object's making is left alone
    CHECK(s.run.active());
    CHECK(s.doc.find(id) != nullptr);
    CHECK(s.doc.undoCount() == stepsBefore);
    CHECK(s.said.find("Nothing more to undo in Sculpt") != std::string::npos);
    // A new stroke after the Undo starts from the object as it is now.
    s.stroke({fromRight(0, 0), fromRight(-0.5, 0)});
    const auto v2 = verticesOf(*ON_Mesh::Cast(s.geometry(id)));
    CHECK(v2 != v0 && v2 != v1);
    s.run.input({dn::Input::Kind::Enter});
    CHECK(!s.run.active());
    CHECK(s.doc.undo());
    CHECK(verticesOf(*ON_Mesh::Cast(s.geometry(id))) == v0);
}

// The user, 2026-11-17: the remesh tools in Sculpt. Remesh voxel-remeshes each sculpted object without leaving Sculpt
// (like ZBrush's DynaMesh): one undo step ("Sculpt Remesh") that gives each object its new mesh with the mask carried
// over; Sculpt goes on with them, and Undo / Redo inside Sculpt take the step back and make it again. Card SCULPT-AI-E
// (docs/commands/sculpt_ai.md): each stays the object it was, its id, name and colour kept (a SubD becomes a mesh under
// its own id), so whoever holds the id goes on using it.
TEST(sculpt_remesh_inside_the_mode)
{
    Session s;
    ON_Mesh m = sphereMesh(5, 48, 24);
    std::vector<float> mask(size_t(m.m_V.Count()), 0.f);
    for (int i = 0; i < m.m_V.Count(); ++i)
        if (m.m_V[i].x > 2) mask[size_t(i)] = 1.f;  // the +X cap masked
    CHECK(dn::setSculptMask(m, mask));
    const auto a = s.doc.add(m);
    const auto b = s.doc.add(subdSphere(3));  // a SubD too: each object remeshed on its own
    ON_Xform move = ON_Xform::TranslationTransformation(20, 0, 0);
    {
        auto g = std::shared_ptr<ON_Geometry>(s.geometry(b)->Duplicate());
        g->Transform(move);
        s.doc.replace(b, *g);
    }
    s.doc.setObjectName(a, "clay");
    s.doc.setObjectName(b, "ball");
    s.doc.setObjectColor(a, ON_Color(200, 80, 40));
    const auto before = verticesOf(*ON_Mesh::Cast(s.geometry(a)));
    const size_t stepsBefore = s.doc.undoCount(), objectsBefore = s.doc.objects().size();
    s.doc.setSelection({a, b});
    s.type({"Sculpt", "RemeshResolution=48", "Remesh"});
    CHECK(s.run.active());
    CHECK(s.doc.undoName() == "Sculpt Remesh");
    CHECK(s.doc.undoCount() == stepsBefore + 1);
    // The same two objects, each now its remeshed mesh: ids, names and colour as they were.
    CHECK(s.doc.objects().size() == objectsBefore);
    const dn::Object* oa = s.doc.find(a);
    const dn::Object* ob = s.doc.find(b);
    CHECK(oa != nullptr && ob != nullptr);
    if (!oa || !ob) return;
    CHECK(oa->name == "clay" && ob->name == "ball");
    CHECK(oa->color == ON_Color(200, 80, 40));
    const ON_Mesh* na = ON_Mesh::Cast(s.geometry(a));
    const ON_Mesh* nb = ON_Mesh::Cast(s.geometry(b));
    CHECK(na != nullptr && nb != nullptr);
    if (!na || !nb) return;
    // Each its own closed mesh of even triangles, where it was.
    CHECK(na->IsClosed() && nb->IsClosed());
    CHECK(std::abs(na->BoundingBox().Center().x) < 0.5 && std::abs(nb->BoundingBox().Center().x - 20) < 0.5);
    // The mask kept: the +X cap masked, the rest not.
    const auto nm = dn::sculptMask(*na);
    CHECK(nm.size() == size_t(na->m_V.Count()));
    int wrong = 0;
    for (int i = 0; i < na->m_V.Count() && nm.size() == size_t(na->m_V.Count()); ++i) {
        const double x = na->m_V[i].x;
        if ((x > 2.5 && nm[size_t(i)] < 0.5f) || (x < 1.5 && nm[size_t(i)] > 0.5f)) ++wrong;
    }
    CHECK(wrong == 0);
    CHECK(s.said.find("Remeshed:") != std::string::npos);
    // Sculpt goes on with the new mesh: a stroke on its unmasked side moves it.
    const auto r0 = verticesOf(*na);
    CHECK(r0 != before);
    s.type({"Brush=Clay", "Radius=1.5", "Strength=60", "Symmetry=Off"});
    s.stroke({fromRight(0, 0), fromRight(0.5, 0)});  // from +X: the masked cap, nothing moves
    CHECK(verticesOf(*ON_Mesh::Cast(s.geometry(a))) == r0);
    s.stroke({ON_Line(P(-50, 0, 0), P(50, 0, 0)), ON_Line(P(-50, 0.5, 0), P(50, 0.5, 0))});  // from -X
    const auto r1 = verticesOf(*ON_Mesh::Cast(s.geometry(a)));
    CHECK(r1 != r0);
    // Undo inside Sculpt: the stroke, then the remesh (the objects as they were before it: the old mesh, the SubD).
    s.type({"Undo"});
    CHECK(verticesOf(*ON_Mesh::Cast(s.geometry(a))) == r0);
    s.type({"Undo"});  // the stroke on the masked cap (a step that moved nothing)
    CHECK(s.doc.undoName() == "Sculpt Remesh");
    s.type({"Undo"});
    CHECK(s.run.active());
    CHECK(s.doc.find(a) != nullptr && s.doc.find(b) != nullptr);
    CHECK(s.doc.objects().size() == objectsBefore);
    if (!s.doc.find(a) || !ON_Mesh::Cast(s.geometry(a))) return;
    const auto o0 = verticesOf(*ON_Mesh::Cast(s.geometry(a)));
    CHECK(o0 == before);
    CHECK(ON_SubD::Cast(s.geometry(b)) != nullptr);
    CHECK(s.doc.find(a)->name == "clay");
    // Redo: remeshed again, and Sculpt works on it.
    s.type({"Redo"});
    CHECK(ON_Mesh::Cast(s.geometry(b)) != nullptr);
    CHECK(verticesOf(*ON_Mesh::Cast(s.geometry(a))) == r0);
    s.stroke({ON_Line(P(-50, 0, 0), P(50, 0, 0)), ON_Line(P(-50, 0.5, 0), P(50, 0.5, 0))});
    CHECK(verticesOf(*ON_Mesh::Cast(s.geometry(a))) != r0);
    s.type({"Undo", "Undo"});
    CHECK(verticesOf(*ON_Mesh::Cast(s.geometry(a))) == before);
    // A stroke now goes on the object as it was before the remesh.
    s.stroke({ON_Line(P(-50, 0, 0), P(50, 0, 0)), ON_Line(P(-50, 0.5, 0), P(50, 0.5, 0))});
    CHECK(verticesOf(*ON_Mesh::Cast(s.geometry(a))) != o0);
    s.run.input({dn::Input::Kind::Enter});
    CHECK(!s.run.active());
    CHECK(s.doc.find(a) != nullptr && s.doc.find(a)->name == "clay");
}

// The user, 2026-11-17: more Strength. 1 to 500 now; at 500 a Standard dab goes five times as far as at 100; Move still
// follows the mouse at most twice as far; above 500 is refused.
TEST(sculpt_strength_up_to_500)
{
    auto pushed = [](const char* strength) {
        Session s;
        const auto id = s.doc.add(sphereMesh(5, 64, 32));
        const auto v0 = verticesOf(*ON_Mesh::Cast(s.geometry(id)));
        s.doc.setSelection({id});
        s.type({"Sculpt", "Symmetry=Off", "Brush=Standard", "Radius=2", "Spacing=2"});
        s.type({strength});
        s.stroke({fromRight(0, 0), fromRight(0, 0)});
        const auto v1 = verticesOf(*ON_Mesh::Cast(s.geometry(id)));
        double most = 0;
        for (size_t k = 0; k < v0.size() && k < v1.size(); ++k) most = std::max(most, v0[k].DistanceTo(v1[k]));
        return most;
    };
    const double at100 = pushed("Strength=100"), at500 = pushed("Strength=500");
    CHECK(at100 > 0);
    CHECK(std::abs(at500 / at100 - 5) < 0.5);
    Session s;
    s.doc.setSelection({s.doc.add(sphereMesh(5, 16, 8))});
    s.type({"Sculpt", "Strength=500"});
    CHECK(dn::rememberedSculpt().strength == 500);
    s.type({"Strength=600"});
    CHECK(dn::rememberedSculpt().strength == 500);
}

// The user, 2026-11-17: a button for the polygon frame, and the right button turns the view. Frame (off at first, kept
// while DNURBS runs, Shift+F and the panel's button type it) names the sculpted objects in the preview's `frame` (the
// viewport draws their face edges from the display mesh, also mid-stroke); the prompt no longer offers the right button
// for inverting (Option only).
TEST(sculpt_frame_display_and_right_button)
{
    Session s;
    const auto id = s.doc.add(sphereMesh(5, 32, 16));
    s.doc.setSelection({id});
    s.type({"Sculpt"});
    CHECK(s.run.active());
    auto option = [&](const char* name) {
        for (const auto& o : s.run.prompt().options)
            if (o.name == name) return o.value;
        return std::string("?");
    };
    CHECK(!dn::rememberedSculpt().frame && option("Frame") == "Off");
    CHECK(s.run.preview(ON_3dPoint::UnsetPoint).frame.empty());
    s.type({"Frame"});  // as Shift+F types it
    CHECK(dn::rememberedSculpt().frame && option("Frame") == "On");
    const auto pv = s.run.preview(ON_3dPoint::UnsetPoint);
    CHECK(pv.frame.size() == 1 && pv.frame.front() == id);
    // While a stroke is under way the frame stays (drawn from each move's display mesh).
    s.run.setCursorRay(fromRight(0, 0), {});
    dn::Input in;
    in.kind = dn::Input::Kind::Drag;
    in.part = 0;
    s.run.input(in);
    s.run.setCursorRay(fromRight(0.5, 0), {});
    in.part = 1;
    s.run.input(in);
    CHECK(s.run.preview(ON_3dPoint::UnsetPoint).frame.size() == 1);
    in.part = 2;
    s.run.input(in);
    s.type({"Frame=Off"});
    CHECK(!dn::rememberedSculpt().frame && s.run.preview(ON_3dPoint::UnsetPoint).frame.empty());
    s.type({"Frame=On"});
    s.run.input({dn::Input::Kind::Enter});
    CHECK(!s.run.active());
    CHECK(dn::rememberedSculpt().frame);  // kept for the next Sculpt
    // Option inverts; the right button is no longer offered for it.
    s.doc.setSelection({id});
    s.type({"Sculpt"});
    CHECK(s.run.prompt().text.find("right button") == std::string::npos);
    CHECK(s.run.prompt().text.find("Option inverts") != std::string::npos);
    s.run.input({dn::Input::Kind::Enter});
}

// The polygon frame's lines (displayMeshEdges): each side of the faces once. A 4 x 4 grid of quads has 40 sides; with a
// triangle pair and an open fan they are counted the same way.
TEST(sculpt_frame_edges_each_once)
{
    dn::DisplayMesh m;
    for (int j = 0; j <= 4; ++j)
        for (int i = 0; i <= 4; ++i) m.vertices.push_back(ON_3dPoint(i, j, 0)), m.normals.push_back(ON_3dVector::ZAxis);
    for (int j = 0; j < 4; ++j)
        for (int i = 0; i < 4; ++i) {
            const int a = j * 5 + i;
            m.faces.push_back({a, a + 1, a + 6, a + 5});
        }
    const auto e = dn::displayMeshEdges(m);
    CHECK(e.size() == 2 * 40);
    std::set<std::pair<int, int>> seen;
    for (size_t k = 0; k + 1 < e.size(); k += 2) seen.insert({int(std::min(e[k], e[k + 1])), int(std::max(e[k], e[k + 1]))});
    CHECK(seen.size() == 40);  // none twice
    CHECK(seen.count({6, 7}) == 1 && seen.count({0, 1}) == 1 && seen.count({0, 5}) == 1);
    // Two triangles sharing a diagonal: 5 sides.
    dn::DisplayMesh t;
    t.vertices = {ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(1, 1, 0), ON_3dPoint(0, 1, 0)};
    t.faces = {{0, 1, 2, 2}, {0, 2, 3, 3}};
    CHECK(dn::displayMeshEdges(t).size() == 2 * 5);
}

// The shaded mesh and the mesh's edge lines keep up with the brush (the user, 2026-11-18: on a coarse sphere the frame
// lines and the surface drifted apart while sculpting). Mid-stroke and after it, the display mesh's points are the
// mesh's, and every edge line ends on mesh points.
TEST(sculpt_display_and_lines_follow_the_brush)
{
    Session s;
    const auto id = s.doc.add(sphereMesh(5, 10, 10));
    s.doc.setSelection({id});
    s.type({"Sculpt", "Brush=Move", "Radius=6", "Symmetry=Off"});
    auto agree = [&](const char* when) {
        const dn::Object* o = s.doc.find(id);
        const auto* m = o ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
        CHECK(m != nullptr);
        if (!m) return;
        const auto shown = dn::cachedMesh(o->geometry);
        CHECK(shown && shown->vertices.size() >= size_t(m->VertexCount()));
        double off = 0;
        if (shown)
            for (int v = 0; v < m->VertexCount(); ++v) off = std::max(off, shown->vertices[size_t(v)].DistanceTo(m->Vertex(v)));
        double lineOff = 0;
        if (const auto ws = dn::cachedWire(o->geometry))
            for (const auto& w : *ws)
                for (const ON_3dPoint& p : w.pts) {
                    double best = 1e9;
                    for (int v = 0; v < m->VertexCount(); ++v) best = std::min(best, p.DistanceTo(m->Vertex(v)));
                    // a line point lies on an edge, so it is never further from a vertex than half the longest edge
                    lineOff = std::max(lineOff, best);
                }
        std::printf("  %s: display off %.4g, line point off %.4g\n", when, off, lineOff);
        CHECK(off < 1e-6);
        CHECK(lineOff < 1e-6);  // the lines are the mesh's edges as it is now (wire points are its vertices)
    };
    s.run.setCursorRay(fromRight(0, 0), {});
    dn::Input in;
    in.kind = dn::Input::Kind::Drag;
    in.part = 0;
    s.run.input(in);
    for (int k = 1; k <= 6; ++k) {
        s.run.setCursorRay(fromRight(0, 0.5 * k), {});
        in.part = 1;
        s.run.input(in);
        (void)s.run.preview(ON_3dPoint::UnsetPoint);
    }
    agree("mid-stroke");
    in.part = 2;
    s.run.input(in);
    (void)s.run.preview(ON_3dPoint::UnsetPoint);
    agree("after the stroke");
    s.run.input({dn::Input::Kind::Enter});
    agree("after Sculpt");
}

// The edges made again at each move cost little even at the most faces that still show them (20 000).
TEST(sculpt_live_edges_cheap_at_the_limit)
{
    Session s;
    const auto id = s.doc.add(sphereMesh(5, 200, 100));  // 20 000 faces
    s.doc.setSelection({id});
    s.type({"Sculpt", "Brush=Clay", "Radius=2", "Symmetry=Off"});
    s.run.setCursorRay(fromRight(0, 0), {});
    dn::Input in;
    in.kind = dn::Input::Kind::Drag;
    in.part = 0;
    s.run.input(in);
    double worst = 0, total = 0;
    const int moves = 30;
    for (int k = 1; k <= moves; ++k) {
        s.run.setCursorRay(fromRight(-3 + 0.2 * k, 0), {});  // steps longer than the brush spacing
        in.part = 1;
        const auto t0 = std::chrono::steady_clock::now();
        s.run.input(in);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        worst = std::max(worst, ms), total += ms;
    }
    in.part = 2;
    s.run.input(in);
    CHECK(s.doc.undoName() == "Sculpt");  // the stroke did change the mesh
    std::printf("  20 000 faces with live edges: a move takes %.2f ms on average, %.2f ms at most\n", total / moves, worst);
    CHECK(total / moves < 30.0);
    s.run.input({dn::Input::Kind::Enter});
}

// ---------------------------------------------------------------- a SubD's drawing kept up to date (2026-12-22)

namespace {

// Every shown face corner, line point and vertex where subdividing the whole net again puts it; the normals within
// `degrees` of the smooth surface's own.
void checkFollows(const dn::SubDFollower& f, const ON_SubD& s, double degrees)
{
    const auto got = f.shown();
    const auto shaded = f.display();
    const dn::SubDShown want = dn::subdSmoothShown(s, dn::subdDisplayLevels(s));
    CHECK(got->mesh.FaceCount() == want.mesh.FaceCount());
    CHECK(int(shaded->faces.size()) == want.mesh.FaceCount());
    CHECK(got->faceOwner == want.faceOwner);
    CHECK(got->wireOwner == want.wireOwner);
    CHECK(got->wire.size() == want.wire.size());
    CHECK(got->vertices.size() == want.vertices.size());
    if (got->mesh.FaceCount() != want.mesh.FaceCount() || got->wire.size() != want.wire.size() || got->vertices.size() != want.vertices.size()) return;
    double off = 0, turned = 0;
    for (int k = 0; k < want.mesh.FaceCount(); ++k)
        for (int i = 0; i < 4; ++i) {
            const int a = got->mesh.m_F[k].vi[i], b = want.mesh.m_F[k].vi[i], c = shaded->faces[size_t(k)][size_t(i)];
            off = std::max({off, got->mesh.Vertex(a).DistanceTo(want.mesh.Vertex(b)), shaded->vertices[size_t(c)].DistanceTo(want.mesh.Vertex(b))});
            turned = std::max(turned, ON_3dVector::Angle(ON_3dVector(got->mesh.m_N[a]), ON_3dVector(want.mesh.m_N[b])));
        }
    for (size_t k = 0; k < want.wire.size(); ++k) {
        CHECK(got->wire[k].size() == want.wire[k].size());
        for (size_t i = 0; i < std::min(got->wire[k].size(), want.wire[k].size()); ++i) off = std::max(off, got->wire[k][i].DistanceTo(want.wire[k][i]));
    }
    for (size_t k = 0; k < want.vertices.size(); ++k) {
        CHECK(got->vertices[k].first == want.vertices[k].first);
        off = std::max(off, got->vertices[k].second.DistanceTo(want.vertices[k].second));
    }
    CHECK(off < 1e-5);
    CHECK(turned * 180 / ON_PI < degrees);
    std::printf("  off by %.1e at most, normals by %.2f degrees\n", off, turned * 180 / ON_PI);
}

std::vector<ON_3dPoint> pointsById(const ON_SubD& s)
{
    std::vector<std::pair<unsigned, ON_3dPoint>> v;
    ON_SubDVertexIterator it(s);
    for (const ON_SubDVertex* p = it.FirstVertex(); p; p = it.NextVertex()) v.push_back({p->m_id, p->ControlNetPoint()});
    std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<ON_3dPoint> out;
    for (const auto& p : v) out.push_back(p.second);
    return out;
}

// Follows some moves of a few points and is checked after each.
void followSome(ON_SubD s, double degrees)
{
    auto f = dn::SubDFollower::make(s);
    CHECK(f != nullptr);
    if (!f) return;
    checkFollows(*f, s, degrees);
    for (int round = 0; round < 3; ++round) {
        ON_SubDVertexIterator it(s);
        int k = 0;
        for (const ON_SubDVertex* v = it.FirstVertex(); v; v = it.NextVertex(), ++k)
            if (k % 7 == round) const_cast<ON_SubDVertex*>(v)->SetControlNetPoint(v->ControlNetPoint() + ON_3dVector(0.05 * round, 0.04, 0.06), true);
        s.ClearEvaluationCache();
        CHECK(f->moveTo(pointsById(s)));
        checkFollows(*f, s, degrees);
    }
}

}  // namespace

TEST(sculpt_subd_follower_as_subdivided)
{
    // A smooth ball of quads, one with a creased face, an open sheet with triangles in it, a dart (a crease that ends inside).
    auto ball = [] { return std::make_unique<ON_SubD>(subdSphere(3)); };
    followSome(*ball(), 6);
    {
        auto s = ball();  // a crease along every edge of one face, and round one point
        ON_SimpleArray<ON_SubDComponentPtr> some;
        ON_SubDFaceIterator fit(*s);
        const ON_SubDFace* f = fit.FirstFace();
        for (unsigned i = 0; i < f->EdgeCount(); ++i) some.Append(ON_SubDComponentPtr::Create(f->Edge(i)));
        s->SetEdgeTags(some, ON_SubDEdgeTag::Crease);
        s->UpdateAllTagsAndSectorCoefficients(true);
        followSome(*s, 10);
    }
    {
        // A sheet with a triangle in it and open edges.
        ON_Mesh m;
        for (int j = 0; j < 5; ++j)
            for (int i = 0; i < 5; ++i) m.SetVertex(j * 5 + i, ON_3dPoint(i, j, 0.2 * i * j));
        int k = 0;
        for (int j = 0; j < 4; ++j)
            for (int i = 0; i < 4; ++i) {
                const int a = j * 5 + i;
                if (i == 1 && j == 1) m.SetTriangle(k++, a, a + 1, a + 6), m.SetTriangle(k++, a, a + 6, a + 5);
                else m.SetQuad(k++, a, a + 1, a + 6, a + 5);
            }
        const auto s = dn::subdFromMesh(m, false);
        CHECK(s != nullptr);
        if (s) followSome(*s, 10);
    }
    {
        auto s = ball();
        ON_SimpleArray<ON_SubDComponentPtr> one;
        ON_SubDEdgeIterator it(*s);
        one.Append(ON_SubDComponentPtr::Create(it.FirstEdge()));
        s->SetEdgeTags(one, ON_SubDEdgeTag::Crease);
        s->UpdateAllTagsAndSectorCoefficients(true);
        followSome(*s, 30);
    }
}

// A stroke on a SubD of a few thousand faces: what it shows is ready with each move.
TEST(sculpt_subd_moves_fast)
{
    Session s;
    ON_SubD ball = subdSphere(5);
    ball.GlobalSubdivide(3u);  // 6144 faces
    ball.ClearLowerSubdivisionLevels(ball.ActiveLevelIndex());
    const auto id = s.doc.add(ball);
    s.doc.setSelection({id});
    s.type({"Sculpt", "Brush=Clay", "Radius=2", "Symmetry=Off"});
    s.run.setCursorRay(fromRight(0, 0), {});
    dn::Input in;
    in.kind = dn::Input::Kind::Drag;
    in.part = 0;
    s.run.input(in);
    double worst = 0, total = 0;
    const int moves = 20;
    for (int k = 1; k <= moves; ++k) {
        s.run.setCursorRay(fromRight(-3 + 0.3 * k, 0), {});
        in.part = 1;
        const auto t0 = std::chrono::steady_clock::now();
        s.run.input(in);
        const auto g = s.doc.find(id)->geometry;
        const auto shown = dn::cachedSubDShown(g);
        const auto mesh = dn::cachedMesh(g);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        CHECK(shown && mesh && int(mesh->faces.size()) == shown->mesh.FaceCount());
        worst = std::max(worst, ms), total += ms;
    }
    in.part = 2;
    s.run.input(in);
    std::printf("  a SubD of %u faces: a move takes %.1f ms on average, %.1f ms at most\n", ON_SubD::Cast(s.doc.find(id)->geometry.get())->FaceCount(),
                total / moves, worst);
    // Against the same net subdivided whole, as each move did before.
    const ON_SubD& now = *ON_SubD::Cast(s.doc.find(id)->geometry.get());
    const auto t0 = std::chrono::steady_clock::now();
    const auto whole = dn::subdSmoothShown(now, dn::subdDisplayLevels(now));
    const double wholeMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("  subdivided whole: %.1f ms\n", wholeMs);
    CHECK(whole.mesh.FaceCount() > 0);
    CHECK(total / moves < 0.5 * wholeMs);
    s.run.input({dn::Input::Kind::Enter});
}

// ---------------------------------------------------------------- dynamic topology (the user, 2026-11-18: "sculpt 里的
// snakehook 能在画的时候加面吗？")

namespace {

// The longest edge; with `original`, only among edges with both ends more than 0.05 from every vertex it had (the edges
// the stroke pulled or made; at the brush's rim, where points hardly move, the mesh keeps the edges it had).
double longestEdge(const ON_Mesh& m, const ON_Mesh* original = nullptr)
{
    std::vector<char> moved(size_t(m.VertexCount()), 1);
    if (original)
        for (int v = 0; v < m.VertexCount(); ++v) {
            double best = 1e300;
            for (int w = 0; w < original->VertexCount(); ++w) best = std::min(best, m.Vertex(v).DistanceTo(original->Vertex(w)));
            moved[size_t(v)] = best > 0.05;
        }
    double most = 0;
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        const int n = F.IsTriangle() ? 3 : 4;
        for (int k = 0; k < n; ++k)
            if (moved[size_t(F.vi[k])] && moved[size_t(F.vi[(k + 1) % n])])
                most = std::max(most, m.Vertex(F.vi[k]).DistanceTo(m.Vertex(F.vi[(k + 1) % n])));
    }
    return most;
}

// A SnakeHook pull from the sphere's +X side (5, 0, 0) straight up by `up`, in steps of 0.25.
void pullUp(Session& s, double up, double y = 0)
{
    std::vector<ON_Line> rays;
    for (int k = 0; k <= int(up / 0.25); ++k) rays.push_back(fromRight(y, 0.25 * k));
    s.stroke(rays);
}

double farthest(const ON_Mesh& m)
{
    double r = 0;
    for (int v = 0; v < m.VertexCount(); ++v) r = std::max(r, ON_3dVector(m.Vertex(v)).Length());
    return r;
}

}  // namespace

// A long SnakeHook pull keeps its edges within 1.5 x the detail size (Auto: the sphere's mean edge length, at most half
// the radius); without dynamic topology the same pull stretches them many times longer.
TEST(sculpt_dyntopo_long_pull_keeps_edge_length)
{
    double stretched = 0;
    {
        Session s;
        const auto id = s.doc.add(sphereMesh(5, 32, 16));
        s.doc.setSelection({id});
        s.type({"Sculpt", "Brush=SnakeHook", "Radius=1.5", "Strength=100", "Symmetry=Off", "DynamicTopology=Off"});
        pullUp(s, 8);
        const auto* m = ON_Mesh::Cast(s.geometry(id));
        const ON_Mesh sphere = sphereMesh(5, 32, 16);
        CHECK(m && m->FaceCount() == 512);
        if (m) stretched = longestEdge(*m, &sphere);
    }
    Session s;
    const ON_Mesh sphere = sphereMesh(5, 32, 16);
    const auto id = s.doc.add(sphere);
    s.doc.setSelection({id});
    s.type({"Sculpt", "Brush=SnakeHook", "Radius=1.5", "Strength=100", "Symmetry=Off"});
    CHECK(dn::rememberedSculpt().dynTopo);  // on by default
    pullUp(s, 8);
    const auto* m = ON_Mesh::Cast(s.geometry(id));
    if (!m) { CHECK(false); return; }
    auto net = dn::sculptNetOf(sphere);
    const double detail = std::min(dn::sculptMeanEdgeLength(*net), 0.75);
    const double longest = longestEdge(*m, &sphere);
    std::printf("  dyntopo pull: %d -> %d faces, detail %.3f, longest edge %.3f (%.2f x detail; %.3f without), reach %.2f\n",
                sphere.FaceCount(), m->FaceCount(), detail, longest, longest / detail, stretched, farthest(*m));
    CHECK(m->FaceCount() > sphere.FaceCount() + 50);
    CHECK(longest <= dn::kSculptSplitAbove * detail * 1.0001);
    CHECK(stretched > 3 * detail);
    CHECK(farthest(*m) > 8);  // it did pull out a horn
    CHECK(m->IsValid());
    CHECK(m->IsClosed());
    CHECK(s.doc.undoName() == "Sculpt");
    // The stroke's lists are made afresh after it: a second pull works on the new faces.
    pullUp(s, 3, 0.5);
    CHECK(ON_Mesh::Cast(s.geometry(id))->IsValid());
    s.run.input({dn::Input::Kind::Enter});
}

// Undo puts the mesh back exactly (the very geometry the stroke began with), inside Sculpt and after it; Redo the pulled one.
TEST(sculpt_dyntopo_undo_restores_exactly)
{
    Session s;
    const ON_Mesh sphere = sphereMesh(5, 32, 16);
    const auto id = s.doc.add(sphere);
    const auto original = s.doc.find(id)->geometry;
    s.doc.setSelection({id});
    s.type({"Sculpt", "Brush=SnakeHook", "Radius=1.5", "Strength=100", "Symmetry=Off"});
    pullUp(s, 5);
    const int pulled = ON_Mesh::Cast(s.geometry(id))->FaceCount();
    CHECK(pulled > sphere.FaceCount());
    s.type({"Undo"});  // inside Sculpt
    CHECK(s.doc.find(id)->geometry == original);
    CHECK(s.run.active());
    s.type({"Redo"});
    CHECK(ON_Mesh::Cast(s.geometry(id))->FaceCount() == pulled);
    s.run.input({dn::Input::Kind::Enter});
    CHECK(s.doc.undo());
    const auto* m = ON_Mesh::Cast(s.geometry(id));
    CHECK(m && m->FaceCount() == sphere.FaceCount() && verticesOf(*m) == verticesOf(sphere));
    bool same = m != nullptr;
    for (int f = 0; same && f < sphere.FaceCount(); ++f)
        for (int k = 0; k < 4; ++k) same = same && m->m_F[f].vi[k] == sphere.m_F[f].vi[k];
    CHECK(same);
    CHECK(s.doc.redo());
    CHECK(ON_Mesh::Cast(s.geometry(id))->FaceCount() == pulled);
}

// New points take the mask of the edge they cut (halfway between its ends); fully masked edges are left alone.
TEST(sculpt_dyntopo_carries_the_mask)
{
    Session s;
    ON_Mesh sphere = sphereMesh(5, 32, 16);
    std::vector<float> mask(size_t(sphere.VertexCount()));
    int full = 0;
    for (int v = 0; v < sphere.VertexCount(); ++v) mask[size_t(v)] = sphere.m_V[v].x < -1 ? 1.f : 0.25f;
    CHECK(dn::setSculptMask(sphere, mask));
    {
        auto net = dn::sculptNetOf(sphere);
        for (float m : net->mask) full += m == 1.f;
    }
    const auto id = s.doc.add(sphere);
    s.doc.setSelection({id});
    s.type({"Sculpt", "Brush=SnakeHook", "Radius=1.5", "Strength=100", "Symmetry=Off"});
    pullUp(s, 6);
    const auto* m = ON_Mesh::Cast(s.geometry(id));
    if (!m) { CHECK(false); return; }
    CHECK(m->FaceCount() > sphere.FaceCount());
    const auto after = dn::sculptMask(*m);
    CHECK(after.size() == size_t(m->VertexCount()));
    int fullAfter = 0, other = 0;
    for (float v : after) {
        if (v == 1.f) ++fullAfter;
        else if (std::abs(v - 0.25f) > 1e-6f) ++other;
    }
    std::printf("  dyntopo mask: %d points fully masked before, %d after, %d with another value\n", full, fullAfter, other);
    CHECK(fullAfter == full);
    CHECK(other == 0);
}

// X symmetry: both sides are pulled and both get the new faces; the shapes mirror within the detail size (the faces are
// made one side after the other, so they need not mirror one for one).
TEST(sculpt_dyntopo_symmetry)
{
    Session s;
    const auto id = s.doc.add(sphereMesh(5, 32, 16));
    s.doc.setSelection({id});
    s.type({"Sculpt", "Brush=SnakeHook", "Radius=1.5", "Strength=100", "Symmetry=X"});
    pullUp(s, 6);
    const auto* m = ON_Mesh::Cast(s.geometry(id));
    if (!m) { CHECK(false); return; }
    int right = 0, left = 0;
    double topR = -1e9, topL = -1e9;
    for (int v = 0; v < m->VertexCount(); ++v) {
        const ON_3dPoint p = m->Vertex(v);
        if (p.x > 2) ++right, topR = std::max(topR, p.z);
        if (p.x < -2) ++left, topL = std::max(topL, p.z);
    }
    double off = 0;
    for (int v = 0; v < m->VertexCount(); ++v) {
        const ON_3dPoint p = m->Vertex(v), q(-p.x, p.y, p.z);
        double best = 1e300;
        for (int w = 0; w < m->VertexCount(); ++w) best = std::min(best, q.DistanceTo(m->Vertex(w)));
        off = std::max(off, best);
    }
    std::printf("  dyntopo symmetry: %d points on +X, %d on -X, tops %.3f / %.3f, mirror off by %.3f at most\n", right, left, topR, topL, off);
    CHECK(topR > 6 && std::abs(topR - topL) < 0.05 * topR);
    CHECK(std::abs(right - left) <= std::max(right, left) / 5);
    CHECK(off < 0.75);
}

// Only meshes: a SubD keeps its control points (SnakeHook moves them as before); other brushes never change faces.
TEST(sculpt_dyntopo_meshes_and_snakehook_only)
{
    Session s;
    const auto sid = s.doc.add(subdSphere(5));
    const size_t cvs = dn::subdControlPoints(*ON_SubD::Cast(s.geometry(sid))).size();
    s.doc.setSelection({sid});
    s.type({"Sculpt", "Brush=SnakeHook", "Radius=2", "Strength=100", "Symmetry=Off"});
    pullUp(s, 4);
    CHECK(dn::subdControlPoints(*ON_SubD::Cast(s.geometry(sid))).size() == cvs);
    s.run.input({dn::Input::Kind::Enter});
    const auto id = s.doc.add(sphereMesh(5, 32, 16));
    s.doc.setSelection({id});
    s.type({"Sculpt", "Brush=Standard", "Radius=3", "Strength=300"});
    s.stroke({fromRight(0, 0), fromRight(0.5, 0), fromRight(1, 0)});
    CHECK(ON_Mesh::Cast(s.geometry(id))->FaceCount() == 512);
    // Options.
    s.type({"DynamicTopology=Off"});
    CHECK(!dn::rememberedSculpt().dynTopo);
    s.type({"DynamicTopology"});
    CHECK(dn::rememberedSculpt().dynTopo);
    s.type({"Detail=0.4"});
    CHECK(dn::rememberedSculpt().detail == 0.4);
    s.run.input({dn::Input::Kind::Enter});
    // An explicit detail finer than the mesh: what the pull moved keeps its edges within 1.5 x 0.4 under the brush; where
    // its rim passed, an edge between two new points just outside the radius is left as it is (up to 1.75 x).
    const ON_Mesh sphere = sphereMesh(5, 32, 16);
    const auto id2 = s.doc.add(sphere);
    s.doc.setSelection({id2});
    s.type({"Sculpt", "Brush=SnakeHook", "Radius=1.5", "Strength=100", "Symmetry=Off"});
    pullUp(s, 4);
    const double longest = longestEdge(*ON_Mesh::Cast(s.geometry(id2)), &sphere);
    std::printf("  dyntopo Detail=0.4: %d faces, longest pulled edge %.3f\n", ON_Mesh::Cast(s.geometry(id2))->FaceCount(), longest);
    CHECK(longest <= 1.75 * 0.4);
    s.type({"Detail=Auto"});
    CHECK(dn::rememberedSculpt().detail == 0);
    s.run.input({dn::Input::Kind::Enter});
}

// Live speed: a SnakeHook pull with dynamic topology on a 51 200-face mesh: each move (brush, faces split and merged,
// mesh, display mesh and lines made again) well within a frame.
TEST(sculpt_dyntopo_speed)
{
    Session s;
    const auto id = s.doc.add(sphereMesh(5, 320, 160));
    s.doc.setSelection({id});
    s.type({"Sculpt", "Brush=SnakeHook", "Radius=0.8", "Strength=100", "Symmetry=X"});
    s.run.setCursorRay(fromRight(0, 0), {});
    dn::Input in;
    in.kind = dn::Input::Kind::Drag;
    in.part = 0;
    s.run.input(in);
    std::vector<double> times;
    for (int k = 1; k <= 40; ++k) {
        s.run.setCursorRay(fromRight(0, 0.1 * k), {});
        in.part = 1;
        const auto t0 = std::chrono::steady_clock::now();
        s.run.input(in);
        (void)dn::cachedMesh(s.doc.find(id)->geometry);
        (void)dn::cachedOutline(s.doc.find(id)->geometry);
        times.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    }
    const int faces = ON_Mesh::Cast(s.geometry(id))->FaceCount();
    in.part = 2;
    const auto t0 = std::chrono::steady_clock::now();
    s.run.input(in);
    const double end = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    double sum = 0, most = 0;
    for (double t : times) sum += t, most = std::max(most, t);
    if (getenv("DYNTIMES"))
        for (double t : times) std::printf(" %.1f", t);
    std::printf("  dyntopo speed: 51200 -> %d faces, a move takes %.2f ms on average, %.2f ms at most; the stroke's end %.1f ms\n",
                faces, sum / double(times.size()), most, end);
    CHECK(faces > 51200);
    CHECK(sum / double(times.size()) < testing::loadScaled(16));  // card 75D: 16 ms on an idle machine, by the load
    s.run.input({dn::Input::Kind::Enter});
}

// At the default strength the pull keeps up with the cursor (the points the brush moves are never relaxed back or
// merged backwards) and what it pulls out is a tube of about the brush's size, not a hair (SnakeHook's curve is smooth
// while it makes faces).
TEST(sculpt_dyntopo_pulls_a_tube)
{
    auto pull = [](bool on, double& reach, double& width) {
        Session s;
        const auto id = s.doc.add(sphereMesh(5, 32, 16));
        s.doc.setSelection({id});
        s.type({"Sculpt", "Brush=SnakeHook", "Radius=1.5", "Symmetry=Off", on ? "DynamicTopology=On" : "DynamicTopology=Off"});
        pullUp(s, 8);
        const auto* m = ON_Mesh::Cast(s.geometry(id));
        reach = 0, width = 0;
        if (!m) return;
        reach = farthest(*m);
        // The horn's width above the sphere (z 6 to 7): the farthest apart two of its points there are, across it (y).
        double lo = 1e9, hi = -1e9;
        for (int v = 0; v < m->VertexCount(); ++v) {
            const ON_3dPoint p = m->Vertex(v);
            if (p.z > 6 && p.z < 7 && p.x > 2) lo = std::min(lo, p.y), hi = std::max(hi, p.y);
        }
        width = hi > lo ? hi - lo : 0;
    };
    double reachOn = 0, widthOn = 0, reachOff = 0, widthOff = 0;
    pull(true, reachOn, widthOn);
    pull(false, reachOff, widthOff);
    std::printf("  dyntopo tube at strength 50: reach %.2f (%.2f without), width at z 6-7 %.2f (%.2f without)\n", reachOn, reachOff,
                widthOn, widthOff);
    CHECK(reachOn > 0.9 * reachOff);
    CHECK(widthOn > 0.5);  // the brush is 3 across
}

// Roadmap 15, item 4: the mesh shown while a stroke moves it keeps its box (it grows by the points moved, it is not
// found again from every vertex); when the stroke ends the box is exact again.
TEST(sculpt_live_mesh_box)
{
    const auto close = [](double a, double b) { return std::abs(a - b) < 1e-5; };
    const ON_Mesh sphere = sphereMesh(10, 96, 48);
    const ON_BoundingBox b0 = sphere.BoundingBox();
    {
        dn::SculptLiveMesh live(sphere);
        CHECK(ON_Mesh::Cast(&live) != nullptr);
        CHECK(live.BoundingBox().m_min == b0.m_min && live.BoundingBox().m_max == b0.m_max);
        live.m_V[5] = ON_3fPoint(0, 0, 30);
        live.InvalidateBoundingBoxes();
        live.grow(P(0, 0, 30));
        CHECK(close(live.BoundingBox().m_max.z, 30));
        CHECK(close(live.BoundingBox().m_min.z, b0.m_min.z));
        // Pushed back in: the kept box stays as large until the stroke ends.
        live.m_V[5] = sphere.m_V[5];
        live.InvalidateBoundingBoxes();
        CHECK(close(live.BoundingBox().m_max.z, 30));
        // Grown onto a box given.
        double lo[3] = {-50, -50, -50}, hi[3] = {-40, -40, -40};
        CHECK(live.GetBBox(lo, hi, true));
        CHECK(close(lo[0], -50) && close(hi[2], 30));
        live.exact();
        CHECK(close(live.BoundingBox().m_max.z, b0.m_max.z));
        // Brought up to date from another mesh: that one's box, then the points moved.
        live.startFrom(ON_BoundingBox(P(-1, -1, -1), P(1, 1, 1)));
        live.grow(P(0, 4, 0));
        CHECK(close(live.BoundingBox().m_max.y, 4) && close(live.BoundingBox().m_max.x, 1));
        // A copy is a plain mesh with its own, exact box.
        std::unique_ptr<ON_Object> copy(live.Duplicate());
        CHECK(ON_Mesh::Cast(copy.get()) != nullptr);
        CHECK(dynamic_cast<dn::SculptLiveMesh*>(copy.get()) == nullptr);
        CHECK(close(ON_Mesh::Cast(copy.get())->BoundingBox().m_max.y, b0.m_max.y));
    }
    const auto exactBox = [](const ON_Mesh& m) {
        ON_BoundingBox b;
        for (int v = 0; v < m.VertexCount(); ++v) b.Set(ON_3dPoint(m.Vertex(v)), b.IsValid());
        return b;
    };
    const auto same = [](const ON_BoundingBox& a, const ON_BoundingBox& b) {
        return a.m_min.DistanceTo(b.m_min) < 1e-5 && a.m_max.DistanceTo(b.m_max) < 1e-5;
    };
    for (const char* brush : {"Move", "Clay", "Smooth"}) {
        Session s;
        const auto id = s.doc.add(sphere);
        s.doc.setSelection({id});
        s.type({"Sculpt", brush, "Radius=3", "Strength=100", "Symmetry=Off"});
        // From the top, out to the side: the Move brush pulls the top out of the first box.
        int live = 0;
        for (int k = 0; k < 8; ++k) {
            s.run.setCursorRay(ON_Line(P(0.9 * k, 0.2 * k, 50), P(0.9 * k, 0.2 * k, -50)), {});
            dn::Input in;
            in.kind = dn::Input::Kind::Drag;
            in.part = k == 0 ? 0 : 1;
            s.run.input(in);
            const auto* m = ON_Mesh::Cast(s.geometry(id));
            CHECK(m != nullptr);
            if (!m) return;
            live += dynamic_cast<const dn::SculptLiveMesh*>(m) != nullptr;
            // While it moves: never smaller than the mesh.
            const ON_BoundingBox kept = m->BoundingBox(), real = exactBox(*m);
            CHECK(kept.Includes(real) || same(kept, real));
        }
        CHECK(live >= 6);
        {
            dn::Input in;
            in.kind = dn::Input::Kind::Drag;
            in.part = 2;
            s.run.input(in);
        }
        // The stroke over: exact.
        const auto* after = ON_Mesh::Cast(s.geometry(id));
        CHECK(after && same(after->BoundingBox(), exactBox(*after)));
        if (std::string(brush) == "Move") CHECK(after && !same(after->BoundingBox(), b0));
        // A second stroke starts from that mesh (recycled buffers): still never smaller, exact when over.
        s.stroke({down(-3, 2), down(-4, 2.5), down(-5, 3), down(-6, 3.5)});
        after = ON_Mesh::Cast(s.geometry(id));
        CHECK(after && same(after->BoundingBox(), exactBox(*after)));
        s.run.input({dn::Input::Kind::Enter});
        after = ON_Mesh::Cast(s.geometry(id));
        CHECK(after && same(after->BoundingBox(), exactBox(*after)));
        s.type({"Undo"});
        s.type({"Undo"});
        after = ON_Mesh::Cast(s.geometry(id));
        CHECK(after && same(after->BoundingBox(), b0));
    }
}

// Roadmap 15, item 4: a large mesh's edge lines are made without leaving a topology with the mesh (168 bytes a face,
// kept before with every version in the undo list), and they are the same lines.
TEST(sculpt_large_mesh_edges_leave_no_topology)
{
    ON_Mesh open = sphereMesh(10, 720, 300);  // 216,000 faces
    // A hole: the faces of one patch left out, so there is an outline.
    ON_Mesh holed;
    holed.m_V = open.m_V;
    for (int f = 0; f < open.FaceCount(); ++f)
        if (f % 720 > 40 || f / 720 < 100 || f / 720 > 130) holed.m_F.Append(open.m_F[f]);
    CHECK(holed.FaceCount() > 200000);
    CHECK(!holed.HasMeshTopology());
    const auto total = [](const std::vector<std::vector<ON_3dPoint>>& runs) {
        size_t n = 0;
        double len = 0;
        for (const auto& r : runs) {
            n += r.size();
            for (size_t k = 1; k < r.size(); ++k) len += r[k].DistanceTo(r[k - 1]);
        }
        return std::pair<size_t, double>(n, len);
    };
    testing::Stopwatch sw;
    const auto all = dn::meshEdgeRuns(holed, false);
    const double ms = sw.wall() * 1000;
    const auto outline = dn::meshEdgeRuns(holed, true);
    std::vector<double> cosines;
    const auto creases = dn::meshEdgeRuns(holed, false, std::cos(30.0 * ON_PI / 180.0), &cosines);
    CHECK(!holed.HasMeshTopology());
    // The same with a topology of its own (as a mesh that had one before is still read).
    ON_Mesh with = holed;
    with.Topology();
    CHECK(with.HasMeshTopology());
    const auto all2 = dn::meshEdgeRuns(with, false);
    const auto outline2 = dn::meshEdgeRuns(with, true);
    CHECK(with.HasMeshTopology());
    CHECK(all.size() == all2.size() && outline.size() == outline2.size());
    CHECK(total(all).first == total(all2).first);
    CHECK(std::abs(total(all).second - total(all2).second) < 1e-6 * total(all2).second);
    CHECK(!outline.empty());
    CHECK(std::abs(total(outline).second - total(outline2).second) < 1e-9 + 1e-9 * total(outline2).second);
    CHECK(creases.size() == cosines.size());
    std::printf("  edge runs of %d faces without a topology kept: %.0f ms, %zu runs, %zu points\n", holed.FaceCount(), ms, all.size(),
                total(all).first);
}

// Roadmap 15, item 4: above a million faces a mesh's lines are kept to a budget of points; the outline stays whole.
TEST(sculpt_dense_mesh_wire_budget)
{
    // Below the limit: every edge, as before.
    {
        const ON_Mesh small = sphereMesh(10, 200, 100);
        std::vector<std::vector<ON_3dPoint>> runs = dn::meshEdgeRuns(small, false);
        size_t points = 0;
        for (const auto& r : runs) points += r.size();
        size_t shown = 0;
        for (const auto& r : dn::wireframe(small)) shown += r.size();
        CHECK(shown == points);
    }
    ON_Mesh ball = sphereMesh(10, 1600, 700);
    ON_Mesh holed;
    holed.m_V = ball.m_V;
    for (int f = 0; f < ball.FaceCount(); ++f)
        if (f % 1600 > 60 || f / 1600 < 300 || f / 1600 > 360) holed.m_F.Append(ball.m_F[f]);
    CHECK(holed.FaceCount() > dn::kDenseMeshFaces);
    const auto outline = dn::meshEdgeRuns(holed, true);
    double outlineLength = 0;
    size_t outlinePoints = 0;
    for (const auto& r : outline) {
        outlinePoints += r.size();
        for (size_t k = 1; k < r.size(); ++k) outlineLength += r[k].DistanceTo(r[k - 1]);
    }
    CHECK(outlineLength > 1);
    testing::Stopwatch sw;
    const auto wires = dn::wireframe(holed);
    const double ms = sw.wall() * 1000;
    size_t points = 0;
    for (const auto& r : wires) points += r.size();
    CHECK(points > dn::kDenseMeshWirePoints / 4);
    CHECK(points <= dn::kDenseMeshWirePoints + dn::kDenseMeshWirePoints / 10 + outlinePoints);
    // The outline whole: its last runs are the open edges, to their full length.
    double tail = 0;
    for (size_t k = wires.size() - outline.size(); k < wires.size(); ++k)
        for (size_t i = 1; i < wires[k].size(); ++i) tail += wires[k][i].DistanceTo(wires[k][i - 1]);
    CHECK(std::abs(tail - outlineLength) < 1e-6 * outlineLength);
    // The lines kept lie all over the mesh, not in one part of it: every eighth of the ball has some.
    int octants[8] = {};
    for (const auto& r : wires)
        if (!r.empty()) ++octants[(r[0].x > 0) + 2 * (r[0].y > 0) + 4 * (r[0].z > 0)];
    for (int o : octants) CHECK(o > 0);
    CHECK(!holed.HasMeshTopology());
    std::printf("  wires of %d faces: %zu points in %zu runs (budget %zu), %.0f ms\n", holed.FaceCount(), points, wires.size(),
                dn::kDenseMeshWirePoints, ms);
}

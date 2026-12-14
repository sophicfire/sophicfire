// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// FillMeshHole, FillMeshHoles, DupMeshHoleBoundary (docs/commands/mesh_holes.md, section 5).
#include <algorithm>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/MeshEditing.h"
#include "core/MeshHoles.h"
#include "core/MeshPrimitives.h"
#include "core/commands/MeshHoleCommands.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

ON_3dPoint centreOf(const ON_Mesh& m, int f)
{
    const ON_MeshFace& F = m.m_F[f];
    const int k = F.IsQuad() ? 4 : 3;
    ON_3dVector c = ON_3dVector::ZeroVector;
    for (int i = 0; i < k; ++i) c += ON_3dVector(m.Vertex(F.vi[i]));
    return ON_3dPoint(c / k);
}

// The mesh without the `count` faces nearest each of `near`.
ON_Mesh without(const ON_Mesh& m, const std::vector<ON_3dPoint>& near, int count)
{
    std::vector<char> drop(size_t(m.m_F.Count()), 0);
    for (const auto& p : near) {
        std::vector<int> order(size_t(m.m_F.Count()));
        for (int i = 0; i < m.m_F.Count(); ++i) order[size_t(i)] = i;
        std::sort(order.begin(), order.end(), [&](int a, int b) { return centreOf(m, a).DistanceTo(p) < centreOf(m, b).DistanceTo(p); });
        for (int i = 0; i < count; ++i) drop[size_t(order[size_t(i)])] = 1;
    }
    std::vector<int> keep;
    for (int i = 0; i < m.m_F.Count(); ++i)
        if (!drop[size_t(i)]) keep.push_back(i);
    return dn::meshOfFaces(m, keep);
}

ON_Mesh sphere()
{
    ON_Plane frame = ON_xy_plane;
    return *dn::meshEllipsoid(frame, 10, 10, 10, 20, 30);
}

bool allAwayFrom(const ON_Mesh& m, const ON_3dPoint& inside)
{
    for (int f = 0; f < m.m_F.Count(); ++f)
        if ((centreOf(m, f) - inside) * dn::faceNormal(m, f) <= 0) return false;
    return true;
}

bool vertexNormalsAgree(const ON_Mesh& m)
{
    if (m.m_N.Count() != m.m_V.Count()) return false;
    for (int f = 0; f < m.m_F.Count(); ++f)
        for (int i = 0; i < (m.m_F[f].IsQuad() ? 4 : 3); ++i)
            if (ON_3dVector(m.m_N[m.m_F[f].vi[i]]) * dn::faceNormal(m, f) < 0.3) return false;
    return true;
}

}  // namespace

TEST(mesh_holes_1_sphere_one_hole)
{
    const ON_Mesh m0 = without(sphere(), {P(9.8, 1, 1.5)}, 3);
    CHECK(m0.IsValid() && !m0.IsClosed());
    const auto holes = dn::meshHoles(m0);
    CHECK(holes.size() == 1 && holes[0].points.size() == 8);
    CHECK(dn::outerBoundary(m0, holes) == -1);  // nearly closed: no outer boundary
    ON_Mesh m(m0);
    const dn::FillHolesResult r = dn::fillMeshHoles(m, false);
    CHECK(r.filled == 1 && r.faces == 6 && r.left == 0 && r.skipped == 0);
    CHECK(m.m_F.Count() == m0.m_F.Count() + 6 && m.IsValid() && m.IsClosed());
    CHECK(allAwayFrom(m, P(0, 0, 0)));
    CHECK(dn::meshSignedVolume(m) > 0);
    CHECK(vertexNormalsAgree(m));
    // The gentle join shares the vertices round the hole: no new vertices.
    CHECK(m.m_V.Count() == m0.m_V.Count());
    CHECK(dn::meshHoles(m).empty());
}

TEST(mesh_holes_2_fill_the_picked_one)
{
    dn::MeshHoleCommand::rememberedFillOuter() = false;
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    const ON_Mesh m0 = without(sphere(), {P(9.8, 1, 1.5), P(-9.8, -1, -1.5)}, 1);
    const auto holes = dn::meshHoles(m0);
    CHECK(holes.size() == 2);
    const int a = holes[0].points[0].x > 0 ? 0 : 1;
    const auto id = doc.add(m0);
    run.typed("FillMeshHole");
    CHECK(run.prompt().pickCurve);
    // A click away from any hole is refused and asked again.
    const auto* cur = ON_Mesh::Cast(doc.find(id)->geometry.get());
    run.input(dn::Input::pickedCurve(id, cur->Vertex(cur->m_F[0].vi[0])));
    CHECK(run.active() && said.find("not on a hole") != std::string::npos);
    const ON_3dPoint mid = 0.5 * (holes[size_t(a)].points[0] + holes[size_t(a)].points[1]);
    run.input(dn::Input::pickedCurve(id, mid));
    CHECK(!run.active() && said.find("Filled 1 hole (2 faces added). 1 hole left.") != std::string::npos);
    const auto* m = ON_Mesh::Cast(doc.find(id)->geometry.get());
    const auto left = dn::meshHoles(*m);
    CHECK(left.size() == 1 && left[0].points[0].x < 0 && m->m_F.Count() == m0.m_F.Count() + 2);
}

TEST(mesh_holes_3_flat_patch_outer_boundary)
{
    auto plane = dn::meshPlane({P(0, 0), P(6, 0), P(6, 6), P(0, 6)}, 6, 6);
    const ON_Mesh m0 = without(*plane, {P(2.5, 2.5)}, 1);
    const auto holes = dn::meshHoles(m0);
    CHECK(holes.size() == 2 && dn::outerBoundary(m0, holes) >= 0 && holes[size_t(dn::outerBoundary(m0, holes))].points.size() == 24);
    ON_Mesh m(m0);
    dn::FillHolesResult r = dn::fillMeshHoles(m, false);
    CHECK(r.filled == 1 && r.faces == 2 && r.left == 1);
    bool up = true;
    for (int f = 0; f < m.m_F.Count(); ++f) up = up && dn::faceNormal(m, f).z > 0.99;
    CHECK(up && dn::meshHoles(m).size() == 1 && !m.IsClosed());
    // FillOuter=Yes: the outer boundary too (24 corners: 22 triangles, facing down); the mesh closes.
    ON_Mesh both(m0);
    r = dn::fillMeshHoles(both, true);
    CHECK(r.filled == 2 && r.faces == 2 + 22 && r.left == 0 && both.IsValid() && both.IsClosed());
    int down = 0;
    for (int f = m0.m_F.Count(); f < both.m_F.Count(); ++f) down += dn::faceNormal(both, f).z < -0.99 ? 1 : 0;
    CHECK(down == 22);
    // Batch 32A: the fill is welded to the rim, also at the sharp (180 degree) join: no new vertices.
    CHECK(both.m_V.Count() == m0.m_V.Count());
}

TEST(mesh_holes_4_dup_boundaries)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    const ON_Mesh m0 = without(sphere(), {P(9.8, 1, 1.5), P(-9.8, -1, -1.5)}, 3);
    const auto id = doc.add(m0);
    const auto holes = dn::meshHoles(m0);
    doc.setSelection({id});
    run.typed("DupMeshHoleBoundary");
    CHECK(!run.active() && said.find("2 hole boundaries made.") != std::string::npos);
    CHECK(doc.objects().size() == 3 && doc.selected().size() == 2);
    int matched = 0;
    for (auto sel : doc.selected()) {
        const auto* c = ON_PolylineCurve::Cast(doc.find(sel)->geometry.get());
        if (!c || !c->IsClosed() || c->PointCount() != 9) continue;
        for (const auto& h : holes) {
            bool same = true;
            for (int i = 0; i < 8; ++i) same = same && c->m_pline[i].DistanceTo(h.points[size_t(i)]) < 1e-9;
            matched += same ? 1 : 0;
        }
    }
    CHECK(matched == 2);
    // The ring's points are the mesh's vertices there.
    bool onVertices = true;
    for (const auto& h : holes)
        for (size_t i = 0; i < h.points.size(); ++i) onVertices = onVertices && h.points[i].DistanceTo(m0.Vertex(h.vertices[i])) == 0;
    CHECK(onVertices);
}

TEST(mesh_holes_5_no_holes)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    const ON_Mesh s = sphere();
    const auto id = doc.add(s);
    doc.setSelection({id});
    run.typed("FillMeshHoles");
    CHECK(!run.active() && said.find("No holes.") != std::string::npos);
    CHECK(ON_Mesh::Cast(doc.find(id)->geometry.get())->m_F.Count() == s.m_F.Count());
    said.clear();
    doc.setSelection({id});
    run.typed("DupMeshHoleBoundary");
    CHECK(said.find("No holes.") != std::string::npos && doc.objects().size() == 1);
    // FillMeshHole on a closed mesh says so and asks again.
    run.typed("FillMeshHole");
    run.input(dn::Input::pickedCurve(id, s.Vertex(0)));
    CHECK(run.active() && said.find("This mesh has no holes.") != std::string::npos);
    run.input(dn::Input::escape());
}

TEST(mesh_holes_6_undo_escape_remembered)
{
    dn::MeshHoleCommand::rememberedFillOuter() = false;
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    auto plane = dn::meshPlane({P(0, 0), P(6, 0), P(6, 6), P(0, 6)}, 6, 6);
    const ON_Mesh m0 = without(*plane, {P(2.5, 2.5)}, 1);
    const auto id = doc.add(m0);
    auto faces = [&] { return ON_Mesh::Cast(doc.find(id)->geometry.get())->m_F.Count(); };
    // Esc after changing FillOuter: nothing done, nothing kept.
    run.typed("FillMeshHoles");
    CHECK(run.prompt().selectObjects && run.promptLine().find("FillOuter=No") != std::string::npos);
    run.typed("FillOuter");
    CHECK(run.promptLine().find("FillOuter=Yes") != std::string::npos);
    run.input(dn::Input::escape());
    CHECK(faces() == m0.m_F.Count() && !dn::MeshHoleCommand::rememberedFillOuter());
    // Done with the selection: one undo step.
    doc.setSelection({id});
    run.typed("FillMeshHoles");
    CHECK(said.find("Filled 1 hole (2 faces added). 1 ring left open.") != std::string::npos && faces() == m0.m_F.Count() + 2);
    run.typed("Undo");
    CHECK(faces() == m0.m_F.Count());
    // FillOuter=Yes kept when the run finishes.
    doc.clearSelection();
    run.typed("FillMeshHoles");
    run.typed("FillOuter");
    doc.setSelection({id});
    run.input(dn::Input::enter());
    CHECK(said.find("Filled 2 holes (24 faces added).") != std::string::npos && dn::MeshHoleCommand::rememberedFillOuter());
    run.typed("Undo");
    run.typed("FillMeshHole");
    run.input(dn::Input::escape());
    CHECK(!run.active() && faces() == m0.m_F.Count());
    dn::MeshHoleCommand::rememberedFillOuter() = false;
}

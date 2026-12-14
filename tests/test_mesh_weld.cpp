// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Weld, Unweld, UnifyMeshNormals, RebuildMeshNormals (docs/commands/mesh_weld.md, section 5).
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/MeshPrimitives.h"
#include "core/MeshWeld.h"
#include "core/commands/MeshWeldCommands.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::unique_ptr<ON_Mesh> box8()
{
    return dn::meshBox({P(0, 0), P(10, 0), P(10, 10), P(0, 10), P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10)}, 1, 1, 1);
}

ON_3dVector normalOf(const ON_Mesh& m, int f)
{
    ON_3dVector n;
    m.m_F[f].ComputeFaceNormal(m.m_V.Array(), n);
    return n;
}

ON_3dPoint centreOf(const ON_Mesh& m, int f)
{
    const ON_MeshFace& F = m.m_F[f];
    const int k = F.IsQuad() ? 4 : 3;
    ON_3dVector c = ON_3dVector::ZeroVector;
    for (int i = 0; i < k; ++i) c += ON_3dVector(m.Vertex(F.vi[i]));
    return ON_3dPoint(c / k);
}

bool allAwayFrom(const ON_Mesh& m, const ON_3dPoint& inside)
{
    for (int f = 0; f < m.m_F.Count(); ++f)
        if ((centreOf(m, f) - inside) * normalOf(m, f) <= 0) return false;
    return true;
}

// Every vertex normal agrees with the faces using that vertex.
bool normalsAgree(const ON_Mesh& m, double leastDot)
{
    if (!m.HasVertexNormals() || m.m_N.Count() != m.m_V.Count()) return false;
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_3dVector n = normalOf(m, f);
        for (int i = 0; i < (m.m_F[f].IsQuad() ? 4 : 3); ++i)
            if (ON_3dVector(m.m_N[m.m_F[f].vi[i]]) * n < leastDot) return false;
    }
    return true;
}

}  // namespace

TEST(weld_1_box_by_angle)
{
    auto m = box8();
    CHECK(m && m->m_V.Count() == 8);
    CHECK(dn::unweldMesh(*m, 0, true) == 24 && m->m_F.Count() == 6);
    ON_Mesh split(*m);
    CHECK(dn::weldMesh(*m, 22.5, 0.001) == 24);  // the edges are 90 degrees: nothing joins
    CHECK(dn::weldMesh(*m, 180, 0.001) == 8 && m->m_F.Count() == 6 && m->IsClosed());
    // The faces and their corners did not move.
    bool same = true;
    for (int f = 0; f < 6; ++f)
        for (int i = 0; i < 4; ++i) same = same && m->Vertex(m->m_F[f].vi[i]).DistanceTo(split.Vertex(split.m_F[f].vi[i])) < 1e-9;
    CHECK(same);
}

TEST(weld_2_sphere_smooth)
{
    ON_Plane frame = ON_xy_plane;
    auto m = dn::meshEllipsoid(frame, 10, 10, 10, 20, 30);
    CHECK(m && m->m_V.Count() == 2 + 19 * 30);
    if (!m) return;
    const int corners = 60 * 3 + 18 * 30 * 4;
    CHECK(dn::unweldMesh(*m, 0, true) == corners);
    CHECK(dn::weldMesh(*m, 22.5, 0.001) == 2 + 19 * 30 && m->IsClosed());
    // Smooth: each vertex normal points away from the middle, along the radius.
    bool radial = true;
    for (int i = 0; i < m->m_V.Count(); ++i) {
        ON_3dVector r(m->Vertex(i));
        r.Unitize();
        radial = radial && ON_3dVector(m->m_N[i]) * r > 0.99;
    }
    CHECK(radial);
}

TEST(weld_3_unweld_box)
{
    auto m = box8();
    CHECK(dn::unweldMesh(*m, 22.5, true) == 24);
    // Each face's vertex normals square to it.
    CHECK(normalsAgree(*m, 0.999999));
    // A smooth sphere is left alone at 22.5 (its faces bend less than that); ModifyNormals=No keeps the normals.
    ON_Plane frame = ON_xy_plane;
    auto s = dn::meshEllipsoid(frame, 10, 10, 10, 20, 30);
    const ON_3fVector n0 = s->m_N[5];
    CHECK(dn::unweldMesh(*s, 22.5, false) == 2 + 19 * 30 && ON_3dVector(s->m_N[5] - n0).Length() < 1e-9);
}

TEST(weld_4_unify)
{
    // A closed box with half its faces turned inward, shared vertices and all separate.
    auto m = dn::meshBox({P(0, 0), P(10, 0), P(10, 10), P(0, 10), P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10)}, 3, 3, 3);
    for (int f = 0; f < m->m_F.Count(); f += 2) m->m_F[f].Flip();
    CHECK(!allAwayFrom(*m, P(5, 5, 5)));
    ON_Mesh loose(*m);
    dn::unweldMesh(loose, 0, true);
    CHECK(dn::unifyMeshNormals(*m) == m->m_F.Count() / 2 && allAwayFrom(*m, P(5, 5, 5)) && normalsAgree(*m, 0.5));
    CHECK(dn::unifyMeshNormals(loose) > 0 && allAwayFrom(loose, P(5, 5, 5)));
    // All of them inward: turned outward as a whole.
    auto in = box8();
    in->Flip();
    CHECK(dn::unifyMeshNormals(*in) == 6 && allAwayFrom(*in, P(5, 5, 5)));
    // Open: all made to agree with the first face.
    auto plane = dn::meshPlane({P(0, 0), P(10, 0), P(10, 10), P(0, 10)}, 4, 4);
    for (int f = 1; f < plane->m_F.Count(); f += 3) plane->m_F[f].Flip();
    dn::unifyMeshNormals(*plane);
    bool up = true;
    for (int f = 0; f < plane->m_F.Count(); ++f) up = up && normalOf(*plane, f).z > 0.99;
    CHECK(up);
    CHECK(dn::unifyMeshNormals(*plane) == 0);
}

TEST(weld_5_rebuild_normals)
{
    auto m = box8();
    dn::unweldMesh(*m, 0, true);
    for (int i = 0; i < m->m_N.Count(); ++i) m->m_N[i] = ON_3fVector(0, 0, -1);  // wrong
    for (int i = 0; i < m->m_FN.Count(); ++i) m->m_FN[i] = ON_3fVector(1, 0, 0);
    CHECK(!normalsAgree(*m, 0.99));
    dn::rebuildMeshNormals(*m);
    CHECK(normalsAgree(*m, 0.999999) && m->m_FN.Count() == 6);
    bool faces = true;
    for (int f = 0; f < 6; ++f) faces = faces && ON_3dVector(m->m_FN[f]) * normalOf(*m, f) > 0.999999;
    CHECK(faces && m->m_V.Count() == 24);
}

TEST(weld_6_commands_undo_escape_remembered)
{
    dn::MeshWeldCommand::rememberedAngle(dn::MeshWeldCommand::Kind::Weld) = 22.5;
    dn::MeshWeldCommand::rememberedAngle(dn::MeshWeldCommand::Kind::Unweld) = 22.5;
    dn::MeshWeldCommand::rememberedModifyNormals() = true;
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    auto m = box8();
    dn::unweldMesh(*m, 0, true);
    const auto id = doc.add(*m);
    auto count = [&] { return ON_Mesh::Cast(doc.find(id)->geometry.get())->m_V.Count(); };
    // Nothing selected: asks, Enter with nothing selected stops.
    run.typed("Weld");
    CHECK(run.prompt().selectObjects);
    doc.setSelection({id});
    run.input(dn::Input::enter());
    CHECK(run.promptLine().find("Angle tolerance <22.5>") != std::string::npos);
    run.typed("180");
    CHECK(said.find("Welded: 24 vertices -> 8.") != std::string::npos && count() == 8 && !run.active());
    // One undo.
    run.typed("Undo");
    CHECK(count() == 24);
    // Remembered: 180 next time; Escape changes nothing and keeps nothing.
    doc.setSelection({id});
    run.typed("Weld");
    CHECK(run.promptLine().find("<180>") != std::string::npos);
    run.input(dn::Input::escape());
    CHECK(count() == 24);
    doc.setSelection({id});
    run.typed("Unweld");
    CHECK(run.promptLine().find("ModifyNormals=Yes") != std::string::npos);
    run.typed("ModifyNormals");
    run.typed("90");  // not more than 90: nothing splits, but the new 90 is kept
    CHECK(said.find("Unwelded: 24 vertices -> 24.") != std::string::npos);
    doc.setSelection({id});
    run.typed("Unweld");
    CHECK(run.promptLine().find("<90>") != std::string::npos && run.promptLine().find("ModifyNormals=No") != std::string::npos);
    run.typed("200");
    CHECK(said.find("The angle must be from 0 to 180 degrees.") != std::string::npos && run.active());
    run.input(dn::Input::escape());
    // UnifyMeshNormals, RebuildMeshNormals: straight away.
    doc.setSelection({id});
    run.typed("UnifyMeshNormals");
    CHECK(!run.active() && said.find("The faces already agree.") != std::string::npos);
    doc.setSelection({id});
    run.typed("RebuildMeshNormals");
    CHECK(!run.active() && said.find("Normals rebuilt on 1 mesh.") != std::string::npos);
}

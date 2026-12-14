// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Mesh primitives (docs/commands/mesh_primitives.md, section 5).
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <string>

#include "core/CommandRunner.h"
#include "core/MeshPrimitives.h"
#include "core/commands/MeshPrimitiveCommands.h"
#include "testing.h"

namespace {

constexpr double kPi = 3.14159265358979323846;

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double tol = 1e-9) { return std::abs(a - b) <= tol; }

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
            dn::MeshPrimitiveCommand::remembered(k) = {};
    }
    void type(std::initializer_list<const char*> words)
    {
        for (const char* w : words) run.typed(w);
    }
    const ON_Mesh* mesh() const { return doc.objects().empty() ? nullptr : ON_Mesh::Cast(doc.objects().back().geometry.get()); }
};

// No two vertices at the same place.
bool noRepeats(const ON_Mesh& m)
{
    for (int i = 0; i < m.m_V.Count(); ++i)
        for (int j = i + 1; j < m.m_V.Count(); ++j)
            if (ON_3dPoint(m.m_V[i]).DistanceTo(ON_3dPoint(m.m_V[j])) < 1e-6) return false;
    return true;
}

// Shaded as its shape is: every vertex's normal within 40 degrees of each face using it (a vertex shared across a sharp
// edge would have its normal halfway, and the edge would show rounded: marked 20261113-212459).
bool shadesRight(const ON_Mesh& m)
{
    if (!m.HasVertexNormals()) return false;
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        const ON_3dPoint a = m.m_V[F.vi[0]], b = m.m_V[F.vi[1]], c = m.m_V[F.vi[2]], d = m.m_V[F.vi[3]];
        ON_3dVector n = ON_CrossProduct(c - a, d - b);
        if (!n.Unitize()) continue;
        for (int k = 0; k < 4; ++k) {
            ON_3dVector vn = m.m_N[F.vi[k]];
            if (vn.Unitize() && vn * n < std::cos(40 * ON_PI / 180)) return false;
        }
    }
    return true;
}

// Every face turned away from `inside` (a point inside a convex mesh).
bool facesAwayFrom(const ON_Mesh& m, const ON_3dPoint& inside)
{
    for (int f = 0; f < m.m_F.Count(); ++f) {
        ON_3dVector n;
        if (!m.m_F[f].ComputeFaceNormal(m.m_V.Array(), n)) return false;
        const ON_MeshFace& F = m.m_F[f];
        ON_3dPoint c = ON_3dPoint::Origin;
        const int k = F.IsQuad() ? 4 : 3;
        for (int i = 0; i < k; ++i) c += ON_3dVector(ON_3dPoint(m.m_V[F.vi[i]]));
        c = c / k;
        if ((c - inside) * n <= 0) return false;
    }
    return true;
}

int faceCount(const ON_Mesh& m) { return m.m_F.Count(); }

}  // namespace

TEST(mesh_prim_1_box)
{
    Session s;
    s.type({"MeshBox", "0,0,0", "10,10,0", "10"});
    const ON_Mesh* m = s.mesh();
    CHECK(!s.run.active() && m);
    if (!m) return;
    CHECK(m->QuadCount() == 600 && m->TriangleCount() == 0 && m->m_V.Count() == 6 * 11 * 11);  // each side its own vertices: sharp edges
    CHECK(m->IsClosed() && near(dn::meshSignedVolume(*m), 1000, 1e-6));
    CHECK(facesAwayFrom(*m, P(5, 5, 5)) && shadesRight(*m));
    CHECK(s.doc.selected().size() == 1);
    // A box drawn downward and mirrored corners: still outward.
    s.type({"MeshBox", "20,0,0", "15,-4,0", "-3"});
    CHECK(s.mesh() && s.mesh()->IsClosed() && near(dn::meshSignedVolume(*s.mesh()), 60, 1e-6) && facesAwayFrom(*s.mesh(), P(17.5, -2, -1.5)));
}

TEST(mesh_prim_2_sphere)
{
    Session s;
    s.type({"MeshSphere", "1,2,3", "10"});
    const ON_Mesh* m = s.mesh();
    CHECK(m && m->IsClosed());
    if (!m) return;
    CHECK(faceCount(*m) == 100 && m->TriangleCount() == 20 && m->QuadCount() == 80);
    CHECK(m->m_V.Count() == 2 + 9 * 10 && noRepeats(*m) && shadesRight(*m));
    bool onSphere = true;
    for (int i = 0; i < m->m_V.Count(); ++i) onSphere = onSphere && near(ON_3dPoint(m->m_V[i]).DistanceTo(P(1, 2, 3)), 10, 1e-5);
    CHECK(onSphere && facesAwayFrom(*m, P(1, 2, 3)) && dn::meshSignedVolume(*m) > 0);
    // The triangles are the ones at the poles.
    bool polesOnly = true;
    for (int f = 0; f < m->m_F.Count(); ++f)
        if (m->m_F[f].IsTriangle()) {
            bool pole = false;
            for (int i = 0; i < 3; ++i) pole = pole || near(std::abs(m->m_V[m->m_F[f].vi[i]].z - 3.0), 10, 1e-5);
            polesOnly = polesOnly && pole;
        }
    CHECK(polesOnly);
}

TEST(mesh_prim_3_cylinder_caps)
{
    Session s;
    s.type({"MeshCylinder", "0,0,0", "5", "8"});
    const ON_Mesh* m = s.mesh();
    CHECK(m && m->IsClosed() && facesAwayFrom(*m, P(0, 0, 4)) && shadesRight(*m));
    if (!m) return;
    // Side 10 x 10 quads; each Quads cap: a ring of 10 triangles round the middle, then capRings - 1 rings of quads.
    const int rings = dn::capRings(10);
    CHECK(rings == 2);
    CHECK(m->QuadCount() == 100 + 2 * 10 * (rings - 1) && m->TriangleCount() == 20);
    // The volume of the 10-sided prism it is.
    CHECK(near(dn::meshSignedVolume(*m), 8 * 0.5 * 10 * 25 * std::sin(2 * kPi / 10), 1e-4));
    s.type({"MeshCylinder", "CapStyle", "None", "20,0,0", "5", "8"});
    m = s.mesh();
    CHECK(m && !m->IsClosed() && m->QuadCount() == 100 && m->TriangleCount() == 0 && facesAwayFrom(*m, P(20, 0, 4)));
    s.type({"MeshCylinder", "CapStyle=Triangles", "40,0,0", "5", "-8"});
    m = s.mesh();
    CHECK(m && m->IsClosed() && m->QuadCount() == 100 && m->TriangleCount() == 20 && facesAwayFrom(*m, P(40, 0, -4)));
}

TEST(mesh_prim_4_cones)
{
    Session s;
    s.type({"MeshCone", "0,0,0", "5", "12"});
    const ON_Mesh* m = s.mesh();
    CHECK(m && m->IsClosed() && facesAwayFrom(*m, P(0, 0, 3)) && shadesRight(*m));
    if (!m) return;
    // The point: the last band of triangles, each with its own vertex there (its normal along its side, so the side shades
    // right up to the point); the base a Quads cap.
    int atTip = 0;
    for (int i = 0; i < m->m_V.Count(); ++i) atTip += ON_3dPoint(m->m_V[i]).DistanceTo(P(0, 0, 12)) < 1e-9;
    CHECK(atTip == 10 && m->TriangleCount() == 10 + 10 && m->QuadCount() == 90 + 10);
    s.type({"MeshTruncatedCone", "20,0,0", "5", "4", "2"});
    m = s.mesh();
    CHECK(m && m->IsClosed() && facesAwayFrom(*m, P(20, 0, 2)) && m->QuadCount() == 100 + 10 + 10 && m->TriangleCount() == 20);
    s.type({"MeshCone", "40,0,0", "5", "-12"});  // downward
    CHECK(s.mesh() && s.mesh()->IsClosed() && facesAwayFrom(*s.mesh(), P(40, 0, -3)));
}

TEST(mesh_prim_5_torus)
{
    Session s;
    s.type({"MeshTorus", "0,0,0", "10", "3"});
    const ON_Mesh* m = s.mesh();
    CHECK(m && m->IsClosed());
    if (!m) return;
    CHECK(faceCount(*m) == 100 && m->QuadCount() == 100 && m->m_V.Count() == 100 && noRepeats(*m) && dn::meshSignedVolume(*m) > 0);
    // Every vertex 3 from the circle of radius 10.
    bool onTube = true;
    for (int i = 0; i < m->m_V.Count(); ++i) {
        const ON_3dPoint p(m->m_V[i]);
        onTube = onTube && near(std::hypot(std::hypot(p.x, p.y) - 10, p.z), 3, 1e-5);
    }
    CHECK(onTube);
}

TEST(mesh_prim_6_ellipsoid_plane)
{
    Session s;
    // The same points as the NURBS Ellipsoid's test: half axes 5, 3, 2 round (1, 2, 3).
    s.type({"MeshEllipsoid", "1,2,3", "6,2,3", "1,5,3", "2"});
    const ON_Mesh* m = s.mesh();
    CHECK(m && m->IsClosed() && facesAwayFrom(*m, P(1, 2, 3)));
    if (!m) return;
    bool on = true;
    for (int i = 0; i < m->m_V.Count(); ++i) {
        const ON_3dPoint p(m->m_V[i]);
        const double x = (p.x - 1) / 5, y = (p.y - 2) / 3, z = (p.z - 3) / 2;
        on = on && near(x * x + y * y + z * z, 1, 1e-6);
    }
    const ON_BoundingBox bb = m->BoundingBox();
    CHECK(on && near(bb.m_min.x, -4, 1e-6) && near(bb.m_max.x, 6, 1e-6) && near(bb.m_min.z, 1, 1e-6) && near(bb.m_max.z, 5, 1e-6));
    s.type({"MeshPlane", "0,0,0", "20,8,0"});
    m = s.mesh();
    CHECK(m && m->QuadCount() == 100 && m->m_V.Count() == 121 && !m->IsClosed());
    if (!m) return;
    CHECK(near(m->BoundingBox().m_max.x, 20) && near(m->BoundingBox().m_max.y, 8) && near(m->BoundingBox().Diagonal().z, 0));
    ON_3dVector n;
    CHECK(m->m_F[0].ComputeFaceNormal(m->m_V.Array(), n) && n.z > 0.99);  // facing the construction plane's z
}

TEST(mesh_prim_7_options_remembered_escape_undo)
{
    Session s;
    s.type({"MeshSphere", "AroundFaces", "20", "0,0,0", "5"});
    CHECK(s.mesh() && s.mesh()->m_F.Count() == 10 * 20);
    // The next run starts at 20.
    s.run.typed("MeshSphere");
    CHECK(s.run.promptLine().find("AroundFaces=20") != std::string::npos);
    // Changed, then Escape: not kept.
    s.type({"VerticalFaces=4"});
    CHECK(s.run.promptLine().find("VerticalFaces=4") != std::string::npos);
    s.run.input(dn::Input::escape());
    s.run.typed("MeshSphere");
    CHECK(s.run.promptLine().find("VerticalFaces=10") != std::string::npos);
    // Out of range refused; the value kept.
    s.type({"AroundFaces", "2"});
    CHECK(s.said.find("Type a whole number from 3 to 1000.") != std::string::npos);
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active());
    // Each kind keeps its own: MeshTorus still at 10.
    s.run.typed("MeshTorus");
    CHECK(s.run.promptLine().find("AroundFaces=10") != std::string::npos);
    s.run.input(dn::Input::escape());
    // One undo step removes the mesh.
    const size_t before = s.doc.objects().size();
    s.type({"MeshBox", "XFaces=2", "YFaces=3", "ZFaces=4", "30,0,0", "32,3,0", "4"});
    CHECK(s.doc.objects().size() == before + 1 && s.mesh() && s.mesh()->QuadCount() == 2 * (2 * 3 + 3 * 4 + 2 * 4));
    s.run.typed("Undo");
    CHECK(s.doc.objects().size() == before);
    // The NURBS commands still make solids.
    s.type({"Sphere", "0,0,0", "4"});
    CHECK(ON_Brep::Cast(s.doc.objects().back().geometry.get()) != nullptr);
}

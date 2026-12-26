// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 54C (docs/commands/batch54_plan.md, "54C 导入的模型转 SDF"): a mesh's health before it becomes an SDF, open sheets
// given a Thickness, OBJ materials and texture coordinates (kept outside the blends), and the timings of a large model.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Import.h"
#include "core/MeshHealth.h"
#include "core/Meshing.h"
#include "core/Sdf.h"
#include "core/SdfExact.h"
#include "testing.h"

namespace {

using Clock54c = std::chrono::steady_clock;
double since54c(Clock54c::time_point t) { return std::chrono::duration<double>(Clock54c::now() - t).count(); }

ON_Mesh box54c(ON_3dPoint lo, ON_3dPoint hi)
{
    std::unique_ptr<ON_Brep> b(ON_BrepBox(std::array<ON_3dPoint, 8>{ON_3dPoint(lo.x, lo.y, lo.z), ON_3dPoint(hi.x, lo.y, lo.z), ON_3dPoint(hi.x, hi.y, lo.z),
                                                                    ON_3dPoint(lo.x, hi.y, lo.z), ON_3dPoint(lo.x, lo.y, hi.z), ON_3dPoint(hi.x, lo.y, hi.z),
                                                                    ON_3dPoint(hi.x, hi.y, hi.z), ON_3dPoint(lo.x, hi.y, hi.z)}
                                              .data()));
    dn::MeshSettings ms;
    ON_Mesh m = dn::closedMesh(*b, ms);
    m.ConvertQuadsToTriangles();
    return m;
}

// A flat square sheet of n x n cells (one layer, no thickness).
ON_Mesh sheet54c(double size, int n)
{
    ON_Mesh m;
    for (int j = 0; j <= n; ++j)
        for (int i = 0; i <= n; ++i) m.SetVertex(m.VertexCount(), ON_3dPoint(size * i / n, size * j / n, 0));
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const int a = j * (n + 1) + i;
            m.SetTriangle(m.FaceCount(), a, a + 1, a + n + 2);
            m.SetTriangle(m.FaceCount(), a, a + n + 2, a + n + 1);
        }
    return m;
}

// A sphere of about 2 * rings * segs triangles (welded, closed), with texture coordinates (u along, v up).
ON_Mesh sphere54c(double r, int rings, int segs, bool uv)
{
    ON_Mesh m;
    for (int j = 0; j <= rings; ++j)
        for (int i = 0; i <= segs; ++i) {
            const double th = ON_PI * j / rings, ph = 2 * ON_PI * (i % segs) / segs;
            const double sr = (j == 0 || j == rings) ? 0.0 : r * std::sin(th);  // the poles one point each
            m.SetVertex(m.VertexCount(), ON_3dPoint(sr * std::cos(ph), sr * std::sin(ph), j == 0 ? r : j == rings ? -r : r * std::cos(th)));
            if (uv) m.m_T.Append(ON_2fPoint(float(double(i) / segs), float(1 - double(j) / rings)));
        }
    for (int j = 0; j < rings; ++j)
        for (int i = 0; i < segs; ++i) {
            const int a = j * (segs + 1) + i, b = a + 1, c = a + segs + 1, d = c + 1;
            if (j > 0) m.SetTriangle(m.FaceCount(), a, c, b);
            if (j < rings - 1) m.SetTriangle(m.FaceCount(), b, c, d);
        }
    return m;
}

}  // namespace

// Four known bad meshes and a good one: the health check names what is wrong with each.
TEST(sdf_54c_health_four_bad_meshes)
{
    const ON_Mesh good = box54c(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 10, 10));
    const dn::MeshHealth g = dn::meshHealth(good);
    std::printf("    good: %s\n", g.text().c_str());
    CHECK(g.closedSolid() && g.shells == 1 && g.selfIntersections == 0 && g.sheets == 0);
    // Open: a face left out.
    ON_Mesh open = good;
    open.m_F.Remove(0);
    open.m_FN.SetCount(0);
    const dn::MeshHealth o = dn::meshHealth(open);
    std::printf("    open: %s\n", o.text().c_str());
    CHECK(o.openEdges == 3 && !o.closedSolid() && o.sheets == 1);
    // A single sheet: open, a thickness suggested.
    const dn::MeshHealth s = dn::meshHealth(sheet54c(20, 10), 64);
    std::printf("    sheet: %s\n", s.text().c_str());
    CHECK(s.sheets == 1 && s.openEdges == 40 && std::abs(s.suggestedThickness - 3.0 * 20 / 64) < 1e-9);
    // Flipped: one face turned over.
    ON_Mesh flip = good;
    std::swap(flip.m_F[0].vi[1], flip.m_F[0].vi[2]);
    flip.m_F[0].vi[3] = flip.m_F[0].vi[2];
    const dn::MeshHealth f = dn::meshHealth(flip);
    std::printf("    flipped: %s\n", f.text().c_str());
    CHECK(f.inconsistentShells == 1 && f.openEdges == 0 && !f.closedSolid());
    // Crossing: two overlapping boxes in one mesh.
    ON_Mesh two = good;
    two.Append(box54c(ON_3dPoint(5.3, 4.7, 5.6), ON_3dPoint(15.3, 14.7, 15.6)));
    const dn::MeshHealth x = dn::meshHealth(two);
    std::printf("    crossing: %s\n", x.text().c_str());
    CHECK(x.shells == 2 && x.selfIntersections > 0 && x.openEdges == 0);
}

// SDFFromObjects on an open sheet: sampled as a shell (the suggested Thickness, or the one given); the answer says so.
// A flat face that lies askew to the axes, meshed in rows: its triangles lie in one plane and none passes through
// another. (On the wall of a membrane with a thickness they were counted as crossing, 2026-12-26: a segment in a
// triangle's plane was told from one through it by a number that rounding never brings to nothing; it is told by the
// angle now. That case is in test_membrane_tip_thickness.cpp; here: the rule loses no crossing at a small angle.)
TEST(sdf_54c_health_flat_face_askew_in_rows)
{
    ON_Mesh wall;
    const ON_3dPoint a(103.3223, -133.5413, -1);
    const ON_3dVector along(0.6257, -1.7377, 0), up(0, 0, 0.125);
    const int nx = 12, ny = 16;
    // (Its points as a surface's are when worked out: off the plane by rounding, here up to 1e-12.)
    unsigned seed = 12345;
    auto rounding = [&] {
        seed = seed * 1664525u + 1013904223u;
        return (double(seed >> 8) / double(1u << 24) - 0.5) * 2e-12;
    };
    for (int j = 0; j <= ny; ++j)
        for (int i = 0; i <= nx; ++i) wall.SetVertex(wall.VertexCount(), a + i * along + j * up + ON_3dVector(rounding(), rounding(), 0));
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) wall.SetQuad(wall.FaceCount(), j * (nx + 1) + i, j * (nx + 1) + i + 1, (j + 1) * (nx + 1) + i + 1, (j + 1) * (nx + 1) + i);
    const dn::MeshHealth h = dn::meshHealth(wall);
    std::printf("    a flat wall askew to the axes, %d faces: %d self-intersection(s)\n", wall.FaceCount(), h.selfIntersections);
    CHECK(h.selfIntersections == 0 && h.shells == 1);
    // A second wall through it at a slight angle is still found.
    ON_Mesh two = wall;
    const int off = two.VertexCount();
    const ON_3dVector other(0.6657, -1.7177, 0);
    const ON_3dPoint b = a + 6.37 * along - 6.21 * other + ON_3dVector(0, 0, 0.0313);
    for (int j = 0; j <= ny; ++j)
        for (int i = 0; i <= nx; ++i) two.SetVertex(two.VertexCount(), b + i * other + j * up);
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) two.SetQuad(two.FaceCount(), off + j * (nx + 1) + i, off + j * (nx + 1) + i + 1, off + (j + 1) * (nx + 1) + i + 1, off + (j + 1) * (nx + 1) + i);
    const dn::MeshHealth x = dn::meshHealth(two);
    std::printf("    with a second wall through it at 1.3 degrees: %d self-intersection(s)\n", x.selfIntersections);
    CHECK(x.selfIntersections > 0 && x.shells == 2);
}

TEST(sdf_54c_sheet_thickness_closes)
{
    for (const char* opt : {"", "Thickness=1"}) {
        dn::Document doc;
        dn::CommandRunner run(doc);
        std::string said;
        run.onMessage([&](const std::string& m) { said += m + "\n"; });
        const dn::ObjectId id = doc.add(sheet54c(20, 10));
        doc.setSelection({id});
        run.start("SDFFromObjects", std::string("Cells=48 ") + opt);
        run.input(dn::Input::enter());
        std::printf("    %s", said.c_str());
        CHECK(said.find("open sheet") != std::string::npos && said.find("sampled as a shell") != std::string::npos);
        const ON_Mesh* m = nullptr;
        for (const auto& o : doc.objects())
            if (o.geometry && dn::isSdf(*o.geometry)) m = ON_Mesh::Cast(o.geometry.get());
        CHECK(m && m->FaceCount() > 0);
        if (!m) continue;
        CHECK(dn::meshHealth(*m).closedSolid());
        const ON_BoundingBox b = m->BoundingBox();
        const double t = *opt ? 1.0 : 3.0 * 20 / 48;
        std::printf("    thickness %.3f (want %.3f)\n", b.m_max.z - b.m_min.z, t);
        CHECK(std::abs((b.m_max.z - b.m_min.z) - t) < 20.0 / 48);
    }
}

// OBJ: materials (name, Kd colour) and texture coordinates read; converted with a ball blended on, the sphere's own
// triangles keep their texture coordinates outside the band.
TEST(sdf_54c_obj_materials_uv_kept)
{
    const auto dir = std::filesystem::temp_directory_path() / "dnurbs_test_54c";
    std::filesystem::create_directories(dir);
    {
        std::ofstream mtl(dir / "ball.mtl");
        mtl << "newmtl Clay\nKd 0.8 0.4 0.2\n";
        std::ofstream obj(dir / "ball.obj");
        obj << "mtllib ball.mtl\no Ball\nusemtl Clay\n";
        const ON_Mesh s = sphere54c(10, 24, 48, true);
        for (int v = 0; v < s.VertexCount(); ++v) obj << "v " << s.m_V[v].x << " " << s.m_V[v].y << " " << s.m_V[v].z << "\n";
        for (int v = 0; v < s.VertexCount(); ++v) obj << "vt " << s.m_T[v].x << " " << s.m_T[v].y << "\n";
        for (int f = 0; f < s.FaceCount(); ++f)
            obj << "f " << s.m_F[f].vi[0] + 1 << "/" << s.m_F[f].vi[0] + 1 << " " << s.m_F[f].vi[1] + 1 << "/" << s.m_F[f].vi[1] + 1 << " "
                << s.m_F[f].vi[2] + 1 << "/" << s.m_F[f].vi[2] + 1 << "\n";
    }
    dn::Document doc;
    std::vector<dn::ObjectId> ids;
    std::string report;
    CHECK(dn::importFile(doc, (dir / "ball.obj").string(), ON_Xform::IdentityTransformation, ids, report));
    std::printf("    %s\n", report.c_str());
    std::filesystem::remove_all(dir);
    CHECK(ids.size() == 1);
    if (ids.size() != 1) return;
    const dn::Object* o = doc.find(ids[0]);
    CHECK(o->name.find("Clay") != std::string::npos);
    CHECK(o->color == ON_Color(204, 102, 51));
    const ON_Mesh* m = ON_Mesh::Cast(o->geometry.get());
    CHECK(m && m->HasTextureCoordinates() && m->m_T.Count() == m->VertexCount());
    if (!m) return;
    // The sampled part with the imported mesh as its source, a small ball blended on its top.
    dn::SdfTree t;
    dn::SdfNode part;
    part.shape = dn::SdfShape::Field;
    part.field = dn::sdfFieldFromMeshes({m}, 32);
    part.source = std::make_shared<ON_Mesh>(*m);
    t.root.children.push_back(part);
    dn::SdfNode ball;
    ball.shape = dn::SdfShape::Sphere;
    ball.size = ON_3dVector(3, 3, 3);
    ball.xform = ON_Xform::TranslationTransformation(0, 0, 11);
    ball.blend = 1.5;
    t.root.children.push_back(ball);
    t.resolution = 64;
    const dn::SdfExactResult r = dn::sdfExactMesh(t);
    std::printf("    %s\n", r.text().c_str());
    CHECK(r.ok() && r.textured && r.mesh.m_T.Count() == r.mesh.VertexCount());
    // Every point of the result that is one of the sphere's own (below the band) has the same texture coordinates.
    std::map<std::array<float, 3>, std::vector<ON_2fPoint>> uv;  // a place may have several (the seam, the poles)
    for (int v = 0; v < m->VertexCount(); ++v) uv[{m->m_V[v].x, m->m_V[v].y, m->m_V[v].z}].push_back(m->m_T[v]);
    int same = 0, differ = 0;
    for (int v = 0; v < r.mesh.VertexCount(); ++v) {
        const ON_3fPoint p = r.mesh.m_V[v];
        if (p.z > 5) continue;  // the band and the ball are above
        auto it = uv.find({p.x, p.y, p.z});
        if (it == uv.end()) continue;
        bool match = false;
        for (const ON_2fPoint& q : it->second) match = match || (std::abs(q.x - r.mesh.m_T[v].x) < 1e-6 && std::abs(q.y - r.mesh.m_T[v].y) < 1e-6);
        if (match) ++same;
        else ++differ;
    }
    std::printf("    texture coordinates outside the band: %d the same, %d different\n", same, differ);
    CHECK(same > 500 && differ == 0);
}

// A large model: about 500k faces read from OBJ, its health checked, sampled, a ball blended on, converted Keep=Exact.
TEST(sdf_54c_large_model_timings)
{
    const auto dir = std::filesystem::temp_directory_path() / "dnurbs_test_54c_big";
    std::filesystem::create_directories(dir);
    const ON_Mesh s = sphere54c(50, 360, 700, false);
    auto t0 = Clock54c::now();
    {
        std::ofstream obj(dir / "big.obj");
        obj.precision(10);
        for (int v = 0; v < s.VertexCount(); ++v) obj << "v " << s.m_V[v].x << " " << s.m_V[v].y << " " << s.m_V[v].z << "\n";
        for (int f = 0; f < s.FaceCount(); ++f) obj << "f " << s.m_F[f].vi[0] + 1 << " " << s.m_F[f].vi[1] + 1 << " " << s.m_F[f].vi[2] + 1 << "\n";
    }
    const double write = since54c(t0);
    dn::Document doc;
    std::vector<dn::ObjectId> ids;
    std::string report;
    t0 = Clock54c::now();
    CHECK(dn::importFile(doc, (dir / "big.obj").string(), ON_Xform::IdentityTransformation, ids, report));
    const double import = since54c(t0);
    std::printf("    %s\n", report.c_str());
    std::filesystem::remove_all(dir);
    if (ids.size() != 1) return;
    const ON_Mesh* m = ON_Mesh::Cast(doc.find(ids[0])->geometry.get());
    CHECK(m && m->FaceCount() > 490000);
    t0 = Clock54c::now();
    const dn::MeshHealth h = dn::meshHealth(*m);
    const double health = since54c(t0);
    CHECK(h.selfIntersections == 0 && h.nonManifoldEdges == 0 && h.shells == 1);
    t0 = Clock54c::now();
    dn::SdfTree t;
    dn::SdfNode part;
    part.shape = dn::SdfShape::Field;
    part.field = dn::sdfFieldFromMeshes({m}, 64);
    part.source = std::make_shared<ON_Mesh>(*m);
    t.root.children.push_back(part);
    const double sample = since54c(t0);
    dn::SdfNode ball;
    ball.shape = dn::SdfShape::Sphere;
    ball.size = ON_3dVector(12, 12, 12);
    ball.xform = ON_Xform::TranslationTransformation(0, 0, 55);
    ball.blend = 4;
    t.root.children.push_back(ball);
    t.resolution = 96;
    t0 = Clock54c::now();
    const dn::SdfExactResult r = dn::sdfExactMesh(t);
    const double exact = since54c(t0);
    std::printf("    %d faces: write %.2f s, import %.2f s, health %.2f s (%s), sample %.2f s, Keep=Exact %.2f s (%d faces; %s)\n", m->FaceCount(), write,
                import, health, h.text().c_str(), sample, exact, r.mesh.FaceCount(), r.text().c_str());
    CHECK(r.ok() && r.nakedEdges == 0);
    CHECK(import + health + sample + exact < 120);
}

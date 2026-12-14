// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// MeshPolyline, MeshFromLines, MeshFromPoints, AppendToMesh (docs/commands/mesh_from_curves_points.md, section 5).
#include <algorithm>
#include <cmath>
#include <random>
#include <string>

#include "core/CommandRunner.h"
#include "core/MeshFromCurves.h"
#include "core/MeshPrimitives.h"
#include "core/commands/MeshFromCurvesCommands.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

ON_PolylineCurve loop(std::vector<ON_3dPoint> pts)
{
    pts.push_back(pts.front());
    ON_Polyline pl;
    for (const auto& p : pts) pl.Append(p);
    return ON_PolylineCurve(pl);
}

double meshArea(const ON_Mesh& m)
{
    double a = 0;
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        const ON_3dPoint A = m.Vertex(F.vi[0]), B = m.Vertex(F.vi[1]), C = m.Vertex(F.vi[2]);
        a += 0.5 * ON_CrossProduct(B - A, C - A).Length();
        if (F.IsQuad()) a += 0.5 * ON_CrossProduct(C - A, ON_3dPoint(m.Vertex(F.vi[3])) - A).Length();
    }
    return a;
}

// The meshes in the document (in order).
std::vector<const ON_Mesh*> meshes(const dn::Document& doc)
{
    std::vector<const ON_Mesh*> out;
    for (const auto& o : doc.objects())
        if (const auto* m = ON_Mesh::Cast(o.geometry.get())) out.push_back(m);
    return out;
}

bool hasVertex(const ON_Mesh& m, const ON_3dPoint& p)
{
    for (int i = 0; i < m.m_V.Count(); ++i)
        if (ON_3dPoint(m.Vertex(i)).DistanceTo(p) < 1e-6) return true;
    return false;
}

std::string runOnSelected(dn::CommandRunner& run, const char* name)
{
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    run.typed(name);
    if (run.active()) run.input(dn::Input::enter());
    return said;
}

double cross(const ON_2dPoint& o, const ON_2dPoint& a, const ON_2dPoint& b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); }

double hullArea(std::vector<ON_2dPoint> p)
{
    std::sort(p.begin(), p.end(), [](const ON_2dPoint& a, const ON_2dPoint& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    std::vector<ON_2dPoint> h(2 * p.size());
    size_t k = 0;
    for (size_t i = 0; i < p.size(); ++i) {
        while (k >= 2 && cross(h[k - 2], h[k - 1], p[i]) <= 0) --k;
        h[k++] = p[i];
    }
    for (size_t i = p.size() - 1, t = k + 1; i > 0; --i) {
        while (k >= t && cross(h[k - 2], h[k - 1], p[i - 1]) <= 0) --k;
        h[k++] = p[i - 1];
    }
    h.resize(k - 1);
    double a = 0;
    for (size_t i = 0; i < h.size(); ++i) a += h[i].x * h[(i + 1) % h.size()].y - h[(i + 1) % h.size()].x * h[i].y;
    return a / 2;
}

}  // namespace

TEST(mesh_from_curves_1_square_polyline)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    doc.select(doc.add(loop({P(0, 0), P(10, 0), P(10, 10), P(0, 10)})));
    const std::string said = runOnSelected(run, "MeshPolyline");
    const auto ms = meshes(doc);
    CHECK(!run.active() && ms.size() == 1 && doc.objects().size() == 2);  // the polyline stays
    CHECK(ms[0]->IsValid() && std::abs(meshArea(*ms[0]) - 100) < 1e-9);
    for (int i = 0; i < ms[0]->m_V.Count(); ++i) CHECK(std::abs(ms[0]->Vertex(i).z) < 1e-12);  // flat
    CHECK(ms[0]->m_FN.Count() == ms[0]->m_F.Count() && ms[0]->m_FN[0].z > 0.99);  // facing up
    CHECK(said.find("1 mesh made") != std::string::npos);
    run.typed("Undo");
    CHECK(meshes(doc).empty());
}

TEST(mesh_from_curves_2_polyline_with_hole)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    doc.select(doc.add(loop({P(0, 0), P(10, 0), P(10, 10), P(0, 10)})));
    doc.select(doc.add(loop({P(2, 2), P(2, 5), P(5, 5), P(5, 2)})));
    runOnSelected(run, "MeshPolyline");
    const auto ms = meshes(doc);
    CHECK(ms.size() == 1 && ms[0]->IsValid() && std::abs(meshArea(*ms[0]) - 91) < 1e-9);
    // No face inside the hole.
    for (int f = 0; f < ms[0]->m_F.Count(); ++f) {
        ON_3dPoint c = ON_3dPoint::Origin;
        for (int k = 0; k < 3; ++k) c += ON_3dPoint(ms[0]->Vertex(ms[0]->m_F[f].vi[k])) / 3.0;
        CHECK(!(c.x > 2 && c.x < 5 && c.y > 2 && c.y < 5));
    }
    // An island inside the hole is meshed on its own.
    dn::Document doc2;
    std::vector<std::vector<ON_3dPoint>> loops{{P(0, 0), P(10, 0), P(10, 10), P(0, 10)},
                                               {P(2, 2), P(8, 2), P(8, 8), P(2, 8)},
                                               {P(4, 4), P(6, 4), P(6, 6), P(4, 6)}};
    const auto made = dn::meshPolylines(loops, ON_3dVector::ZAxis, 1e-6);
    CHECK(made.size() == 2);
    if (made.size() == 2) CHECK(std::abs(meshArea(made[0]) + meshArea(made[1]) - (100 - 36 + 4)) < 1e-9);
}

TEST(mesh_from_curves_3_non_planar_hexagon)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::vector<ON_3dPoint> hex;
    for (int k = 0; k < 6; ++k) hex.push_back(P(5 * std::cos(k * ON_PI / 3), 5 * std::sin(k * ON_PI / 3), k % 2 ? 1.0 : -1.0));
    doc.select(doc.add(loop(hex)));
    runOnSelected(run, "MeshPolyline");
    const auto ms = meshes(doc);
    CHECK(ms.size() == 1 && ms[0]->IsValid() && ms[0]->m_V.Count() == 6 && ms[0]->m_F.Count() == 4);
    for (const auto& p : hex) CHECK(hasVertex(*ms[0], p));
}

TEST(mesh_from_curves_4_grid_of_lines)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    // A 3 x 3 grid of unit cells drawn as 24 short lines.
    for (int i = 0; i <= 3; ++i)
        for (int j = 0; j < 3; ++j) {
            doc.select(doc.add(ON_LineCurve(P(j, i), P(j + 1, i))));
            doc.select(doc.add(ON_LineCurve(P(i, j), P(i, j + 1))));
        }
    CHECK(doc.selected().size() == 24);
    const std::string said = runOnSelected(run, "MeshFromLines");
    auto ms = meshes(doc);
    CHECK(ms.size() == 1 && ms[0]->m_F.Count() == 9 && ms[0]->QuadCount() == 9 && ms[0]->m_V.Count() == 16 && ms[0]->IsValid());
    CHECK(std::abs(meshArea(*ms[0]) - 9) < 1e-9 && said.find("9 quads") != std::string::npos);
    // The same grid as 8 long lines crossing, plus one stray line: 9 quads, the stray one reported.
    dn::Document doc2;
    dn::CommandRunner run2(doc2);
    for (int i = 0; i <= 3; ++i) {
        doc2.select(doc2.add(ON_LineCurve(P(0, i), P(3, i))));
        doc2.select(doc2.add(ON_LineCurve(P(i, 0), P(i, 3))));
    }
    doc2.select(doc2.add(ON_LineCurve(P(5, 5), P(7, 5))));
    const std::string said2 = runOnSelected(run2, "MeshFromLines");
    ms = meshes(doc2);
    CHECK(ms.size() == 1 && ms[0]->QuadCount() == 9 && ms[0]->m_F.Count() == 9);
    CHECK(said2.find("1 line was not used") != std::string::npos);
    // A cube's 12 edges: its 6 faces, closed.
    std::vector<ON_Line> cube;
    for (int a = 0; a < 2; ++a)
        for (int b = 0; b < 2; ++b) {
            cube.emplace_back(P(0, a, b), P(1, a, b));
            cube.emplace_back(P(a, 0, b), P(a, 1, b));
            cube.emplace_back(P(a, b, 0), P(a, b, 1));
        }
    const dn::LinesMesh c = dn::meshFromLines(cube, ON_3dVector::ZAxis, 1e-6);
    CHECK(c.quads == 6 && c.triangles == 0 && c.unused == 0 && c.mesh.IsClosed());
    // A triangle with a line from a corner to the middle of the far side: two triangles, not three.
    const dn::LinesMesh t = dn::meshFromLines({ON_Line(P(0, 0), P(4, 0)), ON_Line(P(4, 0), P(2, 3)), ON_Line(P(2, 3), P(0, 0)),
                                               ON_Line(P(2, 3), P(2, 0))},
                                              ON_3dVector::ZAxis, 1e-6);
    CHECK(t.triangles == 2 && t.quads == 0);
}

TEST(mesh_from_curves_5_random_points)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::mt19937 rng(7);
    std::uniform_real_distribution<double> u(0, 100), h(0, 20);
    std::vector<ON_3dPoint> pts;
    for (int k = 0; k < 100; ++k) {
        pts.push_back(P(u(rng), u(rng), h(rng)));
        doc.select(doc.add(ON_Point(pts.back())));
    }
    doc.select(doc.add(ON_Point(pts[3])));  // one twice: used once
    const std::string said = runOnSelected(run, "MeshFromPoints");
    const auto ms = meshes(doc);
    CHECK(ms.size() == 1 && ms[0]->IsValid() && ms[0]->m_V.Count() == 100);
    for (const auto& p : pts) CHECK(hasVertex(*ms[0], p));
    CHECK(said.find("1 point was at the place of another") != std::string::npos);
    // Seen from Top no triangles overlap: all turn the same way and their areas add up to the hull's.
    double sum = 0;
    bool allUp = true;
    std::vector<ON_2dPoint> flat;
    for (const auto& p : pts) flat.emplace_back(p.x, p.y);
    for (int f = 0; f < ms[0]->m_F.Count(); ++f) {
        const ON_MeshFace& F = ms[0]->m_F[f];
        const ON_3dPoint A = ms[0]->Vertex(F.vi[0]), B = ms[0]->Vertex(F.vi[1]), C = ms[0]->Vertex(F.vi[2]);
        const double a = 0.5 * ((B.x - A.x) * (C.y - A.y) - (B.y - A.y) * (C.x - A.x));
        allUp = allUp && a > 0;
        sum += a;
    }
    CHECK(allUp && std::abs(sum - hullArea(flat)) < 1e-6 * hullArea(flat));
    CHECK(ms[0]->m_F.Count() <= 2 * 100 - 5);
}

TEST(mesh_from_curves_6_max_edge_length)
{
    // A 3 x 3 grid of points one apart and one point far off.
    std::vector<ON_3dPoint> pts;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) pts.push_back(P(i, j));
    pts.push_back(P(12, 1));
    const dn::PointsMesh all = dn::meshFromPoints(pts, ON_xy_plane, 0, 1e-6);
    CHECK(all.mesh.m_V.Count() == 10 && all.tooLong == 0);
    const dn::PointsMesh cut = dn::meshFromPoints(pts, ON_xy_plane, 2, 1e-6);
    CHECK(cut.mesh.m_F.Count() == 8 && cut.mesh.m_V.Count() == 9 && cut.tooLong > 0 && cut.mesh.IsValid());
    // Through the command: the option, typed.
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    run.typed("MeshFromPoints");
    CHECK(run.prompt().selectObjects && run.prompt().selectKinds == dn::SelectPoints);
    run.typed("MaxEdgeLength");
    run.typed("2");
    for (const auto& p : pts) doc.select(doc.add(ON_Point(p)));
    run.input(dn::Input::enter());
    const auto ms = meshes(doc);
    CHECK(ms.size() == 1 && ms[0]->m_F.Count() == 8 && said.find("longer than MaxEdgeLength left out") != std::string::npos);
    dn::MeshFromCurvesCommand::rememberedMaxEdge() = 0;
}

TEST(mesh_from_curves_7_append_two_spheres)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    ON_Plane f1 = ON_xy_plane, f2 = ON_xy_plane;
    f2.SetOrigin(P(30, 0));
    const auto a = doc.add(*dn::meshEllipsoid(f1, 5, 5, 5, 8, 12));
    const auto b = doc.add(*dn::meshEllipsoid(f2, 5, 5, 5, 8, 12));
    const int va = meshes(doc)[0]->m_V.Count(), vb = meshes(doc)[1]->m_V.Count();
    const int fa = meshes(doc)[0]->m_F.Count(), fb = meshes(doc)[1]->m_F.Count();
    run.typed("AppendToMesh");
    CHECK(run.prompt().selectKinds == dn::SelectMeshes);
    doc.select(a);
    run.input(dn::Input::enter());
    CHECK(run.active() && doc.selected().empty());
    doc.select(b);
    run.input(dn::Input::enter());
    const auto ms = meshes(doc);
    CHECK(!run.active() && doc.objects().size() == 1 && doc.find(a) && !doc.find(b));
    CHECK(ms.size() == 1 && ms[0]->m_V.Count() == va + vb && ms[0]->m_F.Count() == fa + fb && ms[0]->IsValid());
    run.typed("Undo");
    CHECK(doc.objects().size() == 2);
}

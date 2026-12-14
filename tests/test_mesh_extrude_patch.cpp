// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ExtrudeMesh, MeshPatch, PatchSingleFace, MatchMeshEdge, ExtractControlPolygon (docs/commands/mesh_extrude_patch.md,
// section 5).
#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/MeshEditing.h"
#include "core/MeshExtrudePatch.h"
#include "core/MeshHoles.h"
#include "core/MeshPrimitives.h"
#include "core/MeshWeld.h"
#include "core/SubD.h"
#include "core/SurfaceIntersect.h"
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

// The `count` faces nearest p.
std::vector<int> nearest(const ON_Mesh& m, const ON_3dPoint& p, int count)
{
    std::vector<int> order(size_t(m.m_F.Count()));
    for (int i = 0; i < m.m_F.Count(); ++i) order[size_t(i)] = i;
    std::sort(order.begin(), order.end(), [&](int a, int b) { return centreOf(m, a).DistanceTo(p) < centreOf(m, b).DistanceTo(p); });
    order.resize(size_t(count));
    return order;
}

bool allAwayFrom(const ON_Mesh& m, const ON_3dPoint& inside)
{
    for (int f = 0; f < m.m_F.Count(); ++f)
        if ((centreOf(m, f) - inside) * dn::faceNormal(m, f) <= 0) return false;
    return true;
}

const ON_Mesh* meshIn(dn::Document& doc, dn::ObjectId id) { return ON_Mesh::Cast(doc.find(id)->geometry.get()); }

int nakedEdges(const ON_Mesh& m)
{
    const ON_MeshTopology& t = m.Topology();
    int n = 0;
    for (int e = 0; e < t.m_tope.Count(); ++e) n += t.m_tope[e].m_topf_count == 1 ? 1 : 0;
    return n;
}

}  // namespace

TEST(mesh_extrude_patch_1_sphere_faces)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    ON_Plane frame = ON_xy_plane;
    const ON_Mesh s = *dn::meshEllipsoid(frame, 10, 10, 10, 20, 30);
    CHECK(s.IsClosed());
    const auto id = doc.add(s);
    const std::vector<int> four = nearest(s, P(10, 0, 0), 4);
    run.typed("ExtrudeMesh");
    CHECK(run.prompt().pickFaces && run.prompt().pickMeshFaces && run.promptLine().find("Direction=Normal") != std::string::npos);
    std::vector<std::pair<std::uint64_t, int>> parts;
    for (int f : four) parts.push_back({id, f});
    run.input(dn::Input::pickedFaces(parts));
    run.input(dn::Input::enter());
    CHECK(run.active() && run.prompt().constrainTo.has_value());
    run.typed("2");
    CHECK(!run.active() && said.find("Closed.") != std::string::npos);
    const ON_Mesh& m = *meshIn(doc, id);
    // Four faces moved out, eight side faces round them; still closed, still facing out.
    CHECK(m.m_F.Count() == s.m_F.Count() + 8 && m.IsClosed() && m.IsValid());
    CHECK(dn::meshSignedVolume(m) > dn::meshSignedVolume(s) + 1);
    double furthest = 0;
    for (int v = 0; v < m.m_V.Count(); ++v) furthest = std::max(furthest, m.Vertex(v).x);
    CHECK(furthest > 11.8 && furthest < 12.1);
    // Only one face's worth turned: the sides face out of the bump.
    CHECK(allAwayFrom(m, P(0, 0, 0)));
}

TEST(mesh_extrude_patch_2_whole_open_solid)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    auto plane = dn::meshPlane({P(0, 0), P(10, 0), P(10, 10), P(0, 10)}, 5, 5);
    CHECK(!plane->IsClosed());
    const auto id = doc.add(*plane);
    doc.setSelection({id});
    run.typed("ExtrudeMesh");
    CHECK(run.active() && run.promptLine().find("Solid=Yes") != std::string::npos);
    run.typed("2");
    const ON_Mesh& m = *meshIn(doc, id);
    CHECK(m.IsClosed() && m.IsValid());
    CHECK(std::abs(dn::meshSignedVolume(m) - 200) < 1e-6);
    // Along a vector (the construction plane's normal), the same here.
    const ON_Mesh v = dn::extrudeWholeMesh(*plane, 0, ON_3dVector(0, 0, -3), true).mesh;
    CHECK(v.IsClosed() && std::abs(dn::meshSignedVolume(v) - 300) < 1e-6);
    // Without Solid: the moved mesh and the sides, open at the bottom.
    const ON_Mesh o = dn::extrudeWholeMesh(*plane, 0, ON_3dVector(0, 0, 3), false).mesh;
    CHECK(!o.IsClosed() && nakedEdges(o) == 20);
}

TEST(mesh_extrude_patch_3_patch_single_face)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    auto cyl = dn::meshRound(ON_Circle(ON_xy_plane, 5), 10, 5, 4, 24, dn::MeshCapStyle::Triangles);
    CHECK(cyl->IsClosed());
    // The top taken off.
    std::vector<int> keep;
    for (int f = 0; f < cyl->m_F.Count(); ++f)
        if (!(centreOf(*cyl, f).z > 10 - 1e-9 && std::abs(dn::faceNormal(*cyl, f).z) > 0.99)) keep.push_back(f);
    const ON_Mesh open = dn::meshOfFaces(*cyl, keep);
    CHECK(!open.IsClosed());
    const auto id = doc.add(open);
    run.typed("PatchSingleFace");
    CHECK(run.prompt().pickCurve);
    run.input(dn::Input::pickedCurve(id, P(5, 0, 10)));
    CHECK(!run.active() && said.find("The mesh is closed.") != std::string::npos);
    const ON_Mesh& m = *meshIn(doc, id);
    CHECK(m.IsClosed() && m.IsValid());
    // One face (an n-gon of 24 corners), facing out (up).
    CHECK(m.NgonCount() == 1 && m.Ngon(0) && m.Ngon(0)->m_Vcount == 24 && m.Ngon(0)->m_Fcount == 22);
    CHECK(m.m_F.Count() == open.m_F.Count() + 22);
    for (int f = open.m_F.Count(); f < m.m_F.Count(); ++f) CHECK(dn::faceNormal(m, f).z > 0.99);
    CHECK(dn::meshSignedVolume(m) > 0);
}

TEST(mesh_extrude_patch_4_match_mesh_edge)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    // Two meshes side by side, 0.3 apart, 5 and 6 vertices along the edges that face each other.
    auto a = dn::meshPlane({P(0, 0), P(10, 0), P(10, 10), P(0, 10)}, 4, 4);
    auto b = dn::meshPlane({P(10.3, 0), P(20, 0), P(20, 10), P(10.3, 10)}, 3, 5);
    const auto ia = doc.add(*a), ib = doc.add(*b);
    run.typed("MatchMeshEdge");
    CHECK(run.promptLine().find("Mode=Average") != std::string::npos);
    run.input(dn::Input::pickedCurve(ia, P(10, 5)));
    run.input(dn::Input::pickedCurve(ib, P(10.3, 5)));
    CHECK(!run.active() && said.find("Edges matched") != std::string::npos);
    const ON_Mesh& ma = *meshIn(doc, ia);
    const ON_Mesh& mb = *meshIn(doc, ib);
    CHECK(ma.IsValid() && mb.IsValid());
    // Both edges at x 10.15 with the same vertices: 0, 2, 2.5, 4, 5, 6, 7.5, 8, 10.
    auto edgeYs = [](const ON_Mesh& m) {
        std::vector<double> ys;
        for (int v = 0; v < m.m_V.Count(); ++v)
            if (std::abs(m.Vertex(v).x - 10.15) < 1e-9) ys.push_back(m.Vertex(v).y);
        std::sort(ys.begin(), ys.end());
        ys.erase(std::unique(ys.begin(), ys.end(), [](double x, double y) { return std::abs(x - y) < 1e-9; }), ys.end());
        return ys;
    };
    const std::vector<double> want{0, 2, 2.5, 4, 5, 6, 7.5, 8, 10};
    auto same = [&](const std::vector<double>& ys) {
        if (ys.size() != want.size()) return false;
        for (size_t i = 0; i < ys.size(); ++i)
            if (std::abs(ys[i] - want[i]) > 1e-9) return false;
        return true;
    };
    CHECK(same(edgeYs(ma)) && same(edgeYs(mb)));
    // Joined and welded: no seam (only the outer boundary is open, 4 + 4 + 5 + 3 ... edges round it).
    ON_Mesh j(ma);
    j.Append(mb);
    dn::weldMesh(j, 180, 0.001);
    const auto holes = dn::meshHoles(j);
    CHECK(holes.size() == 1);
    int seam = 0;
    const ON_MeshTopology& t = j.Topology();
    for (int e = 0; e < t.m_tope.Count(); ++e) {
        if (t.m_tope[e].m_topf_count != 1) continue;
        const ON_3dPoint p = t.TopEdgeLine(e).PointAt(0.5);
        if (std::abs(p.x - 10.15) < 1e-6 && p.y > 1e-6 && p.y < 10 - 1e-6) ++seam;
    }
    CHECK(seam == 0);
    // ToFirst: the second mesh's edge onto the first's.
    ON_Mesh a2(*a), b2(*b);
    dn::MatchMeshResult r = dn::matchMeshEdges(a2, P(10, 5), b2, P(10.3, 5), dn::MatchMeshMode::ToFirst, 1, 0.001);
    CHECK(r.ok);
    bool aStill = true;
    for (int v = 0; v < a2.m_V.Count(); ++v) aStill = aStill && a2.Vertex(v).x <= 10 + 1e-9;
    double bMin = 100;
    for (int v = 0; v < b2.m_V.Count(); ++v) bMin = std::min(bMin, b2.Vertex(v).x);
    CHECK(aStill && std::abs(bMin - 10) < 1e-9);
    // Further apart than the Distance: refused.
    ON_Mesh a3(*a), b3(*b);
    CHECK(!dn::matchMeshEdges(a3, P(10, 5), b3, P(10.3, 5), dn::MatchMeshMode::Average, 0.1, 0.001).ok);
}

TEST(mesh_extrude_patch_5_mesh_patch)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    // A ring of four curves, one of them bowed up.
    std::vector<dn::ObjectId> ids;
    ids.push_back(doc.add(ON_LineCurve(P(0, 0), P(10, 0))));
    ids.push_back(doc.add(ON_LineCurve(P(10, 0), P(10, 10))));
    auto arc = dn::curveThrough({P(10, 10, 0), P(5, 10, 3), P(0, 10, 0)}, false);
    ids.push_back(doc.add(*arc));
    ids.push_back(doc.add(ON_LineCurve(P(0, 0), P(0, 10))));  // drawn the other way
    doc.setSelection(ids);
    run.typed("MeshPatch");
    CHECK(run.promptLine().find("Density=Medium") != std::string::npos);
    run.input(dn::Input::enter());
    CHECK(!run.active() && doc.objects().size() == 5);
    const auto sel = doc.selected();
    CHECK(sel.size() == 1);
    const ON_Mesh& m = *meshIn(doc, sel[0]);
    CHECK(m.IsValid() && m.m_F.Count() == 144 && !m.IsClosed());
    // Its open edge lies on the curves, and it faces up.
    std::vector<const ON_Curve*> cs;
    for (size_t i = 0; i < 4; ++i) cs.push_back(ON_Curve::Cast(doc.find(ids[i])->geometry.get()));
    const auto holes = dn::meshHoles(m);
    CHECK(holes.size() == 1 && holes[0].points.size() == 48);
    bool onCurves = true;
    for (const ON_3dPoint& p : holes[0].points) {
        double best = 1e9;
        for (const ON_Curve* c : cs) {
            // Sampled finely: the patch's ring points are taken from the curves' own points.
            for (int i = 0; i <= 2000; ++i) best = std::min(best, c->PointAt(c->Domain().ParameterAt(i / 2000.0)).DistanceTo(p));
        }
        onCurves = onCurves && best < 0.02;
    }
    CHECK(onCurves);
    int up = 0;
    for (int f = 0; f < m.m_F.Count(); ++f) up += dn::faceNormal(m, f).z > 0 ? 1 : 0;
    CHECK(up == m.m_F.Count());
    // A ring of points makes a patch too.
    std::string why;
    const ON_Mesh pts = dn::meshPatch({{P(0, 0)}, {P(4, 0)}, {P(5, 4, 1)}, {P(0, 3)}}, 6, ON_3dVector::ZAxis, why);
    CHECK(pts.m_F.Count() > 0 && dn::meshHoles(pts).size() == 1);
}

TEST(mesh_extrude_patch_6_extract_control_polygon)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::array<ON_3dPoint, 8> c{P(0, 0, 0), P(4, 0, 0), P(4, 4, 0), P(0, 4, 0), P(0, 0, 4), P(4, 0, 4), P(4, 4, 4), P(0, 4, 4)};
    auto boxMesh = dn::meshBox(c, 1, 1, 1);
    auto subd = dn::subdFromMesh(*boxMesh, false);
    CHECK(subd != nullptr);
    const auto id = doc.add(*subd);
    run.typed("ExtractControlPolygon");
    CHECK(run.prompt().selectObjects);
    doc.setSelection({id});
    run.input(dn::Input::enter());
    CHECK(!run.active() && doc.objects().size() == 2);
    const auto sel = doc.selected();
    CHECK(sel.size() == 1 && sel[0] != id);
    const ON_Mesh& m = *meshIn(doc, sel[0]);
    CHECK(m.m_V.Count() == 8 && m.m_F.Count() == 6 && m.QuadCount() == 6 && m.IsClosed());
    CHECK(dn::meshSignedVolume(m) > 63.9);
    // Started with the SubD selected: done at once.
    doc.setSelection({id});
    run.typed("ExtractControlPolygon");
    CHECK(!run.active() && doc.objects().size() == 3);
}

TEST(mesh_extrude_patch_7_undo_one_step)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    auto plane = dn::meshPlane({P(0, 0), P(10, 0), P(10, 10), P(0, 10)}, 5, 5);
    const auto id = doc.add(*plane);
    run.typed("ExtrudeMesh");
    run.input(dn::Input::pickedFace(id, 12, P(5, 5)));
    run.input(dn::Input::enter());
    run.typed("1.5");
    CHECK(meshIn(doc, id)->m_F.Count() == 25 + 4);
    run.typed("Undo");
    CHECK(meshIn(doc, id)->m_F.Count() == 25);
    // MatchMeshEdge changes two meshes: one undo step puts both back.
    auto b = dn::meshPlane({P(10.2, 0), P(20, 0), P(20, 10), P(10.2, 10)}, 3, 3);
    const auto ib = doc.add(*b);
    run.typed("MatchMeshEdge");
    run.input(dn::Input::pickedCurve(id, P(10, 5)));
    run.input(dn::Input::pickedCurve(ib, P(10.2, 5)));
    CHECK(meshIn(doc, id)->m_V.Count() > plane->m_V.Count() && meshIn(doc, ib)->m_V.Count() > b->m_V.Count());
    run.typed("Undo");
    CHECK(meshIn(doc, id)->m_V.Count() == plane->m_V.Count() && meshIn(doc, ib)->m_V.Count() == b->m_V.Count());
    // PatchSingleFace on a closed mesh says so.
    ON_Plane frame = ON_xy_plane;
    const auto s = doc.add(*dn::meshEllipsoid(frame, 3, 3, 3, 8, 12));
    std::string said;
    run.onMessage([&](const std::string& t) { said += t + "\n"; });
    run.typed("PatchSingleFace");
    run.input(dn::Input::pickedCurve(s, P(3, 0, 0)));
    CHECK(run.active() && said.find("This mesh has no holes.") != std::string::npos);
    run.input(dn::Input::escape());
}

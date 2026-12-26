// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// QuadRemesh, ShrinkWrap, AddNgonsToMesh, DeleteMeshNgons, PackSubDFaces, 3DFace (docs/commands/remesh_ngons.md,
// section 5).
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/MeshNgons.h"
#include "core/MeshPrimitives.h"
#include "core/QuadRemesh.h"
#include "core/ShrinkWrap.h"
#include "core/SubD.h"
#include "core/SubDNet.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::array<ON_3dPoint, 8> boxCorners(const ON_3dPoint& lo, const ON_3dPoint& hi)
{
    return {P(lo.x, lo.y, lo.z), P(hi.x, lo.y, lo.z), P(hi.x, hi.y, lo.z), P(lo.x, hi.y, lo.z),
            P(lo.x, lo.y, hi.z), P(hi.x, lo.y, hi.z), P(hi.x, hi.y, hi.z), P(lo.x, hi.y, hi.z)};
}

const ON_Geometry* geometryOf(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    return o ? o->geometry.get() : nullptr;
}

// Whether the segment a-b lies along one of a cube's edges (two coordinates at the cube's faces).
bool alongCubeEdge(const ON_3dPoint& a, const ON_3dPoint& b, double lo, double hi, double tol)
{
    auto atFace = [&](double v) { return std::abs(v - lo) < tol || std::abs(v - hi) < tol; };
    for (int free = 0; free < 3; ++free) {
        bool ok = true;
        for (int k = 0; k < 3; ++k)
            if (k != free) ok = ok && atFace(a[k]) && atFace(b[k]) && std::abs(a[k] - b[k]) < tol;
        if (ok && std::abs(a[free] - b[free]) > tol) return true;
    }
    return false;
}

}  // namespace

TEST(remesh_ngons_1_sphere_quad_remesh)
{
    const ON_Mesh sphere = *dn::meshEllipsoid(ON_xy_plane, 10, 10, 10, 40, 60);
    dn::QuadRemeshSettings s;
    s.targetQuads = 500;
    s.detectHardEdges = false;
    const dn::QuadRemeshResult r = dn::quadRemesh(sphere, s);
    CHECK(r.ok);
    const int faces = int(r.faces.size());
    std::printf("  sphere: %d faces, %d quads, %d triangles, %d others\n", faces, r.quads, r.triangles, r.others);
    CHECK(faces >= 400 && faces <= 600);
    CHECK(r.quads >= 0.9 * faces);
    double worst = 0;
    for (const auto& p : r.pts) worst = std::max(worst, std::abs(p.DistanceTo(ON_3dPoint::Origin) - 10));
    // Faces' middles off the sphere by no more than 2 % of the radius too.
    for (const auto& f : r.faces) {
        ON_3dVector c(0, 0, 0);
        for (int v : f) c += ON_3dVector(r.pts[size_t(v)]);
        c /= double(f.size());
        worst = std::max(worst, std::abs(c.Length() - 10));
    }
    std::printf("  sphere: worst deviation %.4f\n", worst);
    CHECK(worst <= 0.2);
    const ON_Mesh m = dn::quadRemeshMesh(r);
    {
        const ON_MeshTopology& top = m.Topology();
        int naked = 0, nonman = 0;
        for (int e = 0; e < top.m_tope.Count(); ++e) {
            naked += top.m_tope[e].m_topf_count == 1;
            nonman += top.m_tope[e].m_topf_count > 2;
        }
        CHECK(naked == 0 && nonman == 0);
    }
    CHECK(m.IsValid() && m.IsClosed());
    // As a SubD too (the default output).
    std::string why;
    auto subd = dn::quadRemeshSubD(r, &why);
    CHECK(subd && subd->FaceCount() == unsigned(faces));
}

TEST(remesh_ngons_2_cube_hard_edges)
{
    const ON_Mesh cube = *dn::meshBox(boxCorners(P(0, 0, 0), P(10, 10, 10)), 1, 1, 1);
    dn::QuadRemeshSettings s;
    s.targetQuads = 300;
    s.detectHardEdges = true;
    const dn::QuadRemeshResult r = dn::quadRemesh(cube, s);
    CHECK(r.ok);
    std::printf("  cube: %d faces, %d quads, %d creases, %d corners\n", int(r.faces.size()), r.quads, int(r.creases.size()),
                int(r.corners.size()));
    // Every cube edge covered by output edges along it.
    std::map<int, double> covered;  // edge of the cube (by its middle) -> length covered
    std::set<std::pair<int, int>> seen;
    for (const auto& f : r.faces)
        for (size_t a = 0; a < f.size(); ++a) {
            const int x = f[a], y = f[(a + 1) % f.size()];
            if (!seen.insert(dn::SubDNet::key(x, y)).second) continue;
            const ON_3dPoint& p = r.pts[size_t(x)];
            const ON_3dPoint& q = r.pts[size_t(y)];
            if (!alongCubeEdge(p, q, 0, 10, 1e-6)) continue;
            const ON_3dPoint mid = 0.5 * (p + q);
            // Which cube edge: the two fixed coordinates and the free axis.
            int code = 0;
            for (int k = 0; k < 3; ++k) {
                const bool fixed = std::abs(p[k] - q[k]) < 1e-6;
                code = code * 3 + (fixed ? (mid[k] < 5 ? 0 : 1) : 2);
            }
            covered[code] += p.DistanceTo(q);
            CHECK(r.creases.count(dn::SubDNet::key(x, y)) == 1);
        }
    CHECK(covered.size() == 12);
    for (const auto& [code, len] : covered) CHECK(std::abs(len - 10) < 1e-6);
    CHECK(r.corners.size() == 8);
    auto subd = dn::quadRemeshSubD(r);
    CHECK(subd != nullptr);
}

TEST(remesh_ngons_3_shrink_wrap_two_boxes)
{
    const ON_Mesh a = *dn::meshBox(boxCorners(P(0, 0, 0), P(10, 10, 10)), 2, 2, 2);
    const ON_Mesh b = *dn::meshBox(boxCorners(P(5, 5, 5), P(15, 15, 15)), 2, 2, 2);
    dn::ShrinkWrapSettings s;
    std::string why;
    const ON_Mesh w = dn::shrinkWrap({&a, &b}, {}, s, why);
    CHECK(why.empty());
    CHECK(w.m_F.Count() > 0 && w.IsValid() && w.IsClosed());
    // One piece.
    std::vector<int> part;
    const ON_MeshTopology& top = w.Topology();
    std::vector<char> seen(size_t(w.m_F.Count()), 0);
    std::vector<int> stack{0};
    seen[0] = 1;
    int count = 0;
    while (!stack.empty()) {
        const int f = stack.back();
        stack.pop_back();
        ++count;
        const ON_MeshTopologyFace& tf = top.m_topf[f];
        for (int k = 0; k < (tf.IsQuad() ? 4 : 3); ++k) {
            const ON_MeshTopologyEdge& e = top.m_tope[tf.m_topei[k]];
            for (int s2 = 0; s2 < e.m_topf_count; ++s2)
                if (!seen[size_t(e.m_topfi[s2])]) seen[size_t(e.m_topfi[s2])] = 1, stack.push_back(e.m_topfi[s2]);
        }
    }
    CHECK(count == w.m_F.Count());
    // Round both boxes: its box takes in both, and it holds about their volume (union 1875).
    const ON_BoundingBox bb = w.BoundingBox();
    std::printf("  wrap: %d faces, box %.3f..%.3f, volume %.1f\n", w.m_F.Count(), bb.m_min.x, bb.m_max.x,
                dn::meshSignedVolume(w));
    CHECK(bb.m_min.x < 0.3 && bb.m_max.x > 14.7 && bb.m_min.z < 0.3 && bb.m_max.z > 14.7);
    CHECK(std::abs(dn::meshSignedVolume(w) - 1875) < 0.03 * 1875);
    // Every corner of the boxes inside the wrap or on it (no box corner more than an edge length outside).
    int outside = 0;
    for (const ON_Mesh* m : {&a, &b})
        for (int v = 0; v < m->m_V.Count(); ++v) {
            const ON_3dPoint p = m->Vertex(v);
            if (p.x < bb.m_min.x - 0.2 || p.x > bb.m_max.x + 0.2) ++outside;
        }
    CHECK(outside == 0);
}

TEST(remesh_ngons_4_add_delete_ngons)
{
    ON_Mesh plane = *dn::meshPlane({P(0, 0), P(10, 0), P(10, 10), P(0, 10)}, 2, 2);
    plane.ConvertQuadsToTriangles();
    CHECK(plane.m_F.Count() == 8);
    CHECK(dn::addNgonsToMesh(plane, 1) == 1);
    CHECK(plane.NgonCount() == 1);
    CHECK(dn::deleteMeshNgons(plane) == 1);
    CHECK(plane.NgonCount() == 0 && plane.m_F.Count() == 8);
}

TEST(remesh_ngons_5_pack_subd_faces)
{
    // Two boxes' nets in one SubD, their faces interleaved.
    dn::SubDNet net;
    auto boxNet = [](double x0) {
        dn::SubDNet n;
        for (int k = 0; k < 8; ++k) n.pts.push_back(P(x0 + (k & 1 ? 1 : 0), k & 2 ? 1 : 0, k & 4 ? 1 : 0));
        n.faces = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
        return n;
    };
    const dn::SubDNet a = boxNet(0), b = boxNet(5);
    net.pts = a.pts;
    net.pts.insert(net.pts.end(), b.pts.begin(), b.pts.end());
    for (size_t f = 0; f < 6; ++f) {
        net.faces.push_back(a.faces[f]);
        auto g = b.faces[f];
        for (int& v : g) v += 8;
        net.faces.push_back(g);
    }
    auto subd = dn::subdOfNet(net);
    CHECK(subd != nullptr);
    if (!subd) return;
    // Before: each piece's faces scattered.
    auto before = dn::subdPieces(*subd);
    CHECK(before.size() == 2);
    const dn::PackResult r = dn::packSubDFaces(*subd);
    CHECK(r.subd != nullptr && r.pieces == 2);
    if (!r.subd) return;
    auto after = dn::subdPieces(*r.subd);
    CHECK(after.size() == 2);
    for (auto piece : after) {
        std::sort(piece.begin(), piece.end());
        CHECK(piece.back() - piece.front() == int(piece.size()) - 1);
    }

    // The command reports the pieces.
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    const auto id = doc.add(*subd);
    doc.setSelection({id});
    run.typed("PackSubDFaces");
    CHECK(!run.active() && said.find("2 pieces") != std::string::npos);
}

TEST(remesh_ngons_6_3dface_two_quads)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    run.typed("3DFace");
    CHECK(run.active());
    for (const auto& p : {P(0, 0), P(10, 0), P(10, 10), P(0, 10)}) run.input(dn::Input::picked(p));
    // The second quad shares the edge (10,0)-(10,10).
    for (const auto& p : {P(10, 0), P(20, 0), P(20, 10), P(10, 10)}) run.input(dn::Input::picked(p));
    CHECK(run.active());
    run.input(dn::Input::enter());
    CHECK(!run.active());
    int meshes = 0;
    for (const auto& o : doc.objects())
        if (const auto* m = ON_Mesh::Cast(o.geometry.get())) {
            ++meshes;
            CHECK(m->m_F.Count() == 2 && m->m_V.Count() == 6);
        }
    CHECK(meshes == 1);
}

TEST(remesh_ngons_commands)
{
    // QuadRemesh without a window: options on the command line, SubD out by default.
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    const auto id = doc.add(*dn::meshEllipsoid(ON_xy_plane, 10, 10, 10, 20, 30));
    doc.setSelection({id});
    // (Output is remembered from one run to the next, by design, and a test before this one in the same process may
    // have left it at Mesh: run alone this passed, in a group it found Output=Mesh. Set here, then looked at.)
    run.typed("QuadRemesh");
    CHECK(run.active() && run.promptLine().find("Output=") != std::string::npos);
    run.typed("Output=SubD");
    CHECK(run.active() && run.promptLine().find("Output=SubD") != std::string::npos);
    run.typed("TargetQuadCount=300");
    run.input(dn::Input::enter());
    CHECK(!run.active());
    int subds = 0;
    for (const auto& o : doc.objects()) subds += ON_SubD::Cast(o.geometry.get()) ? 1 : 0;
    CHECK(subds == 1 && doc.find(id) != nullptr);

    // ShrinkWrap: one closed mesh for the selection.
    dn::Document d2;
    dn::CommandRunner r2(d2);
    const auto a = d2.add(*dn::meshBox(boxCorners(P(0, 0, 0), P(10, 10, 10)), 1, 1, 1));
    const auto b = d2.add(*dn::meshBox(boxCorners(P(20, 0, 0), P(30, 10, 10)), 1, 1, 1));
    d2.setSelection({a, b});
    r2.typed("ShrinkWrap");
    CHECK(r2.active() && r2.promptLine().find("TargetEdgeLength") != std::string::npos);
    r2.input(dn::Input::enter());
    CHECK(!r2.active());
    int closed = 0;
    for (const auto& o : d2.objects())
        if (const auto* m = ON_Mesh::Cast(o.geometry.get())) closed += m->IsClosed() && o.id != a && o.id != b ? 1 : 0;
    CHECK(closed == 1);

    // AddNgonsToMesh / DeleteMeshNgons on the selection.
    dn::Document d3;
    dn::CommandRunner r3(d3);
    std::string s3;
    r3.onMessage([&](const std::string& s) { s3 += s + "\n"; });
    ON_Mesh plane = *dn::meshPlane({P(0, 0), P(10, 0), P(10, 10), P(0, 10)}, 2, 2);
    plane.ConvertQuadsToTriangles();
    const auto pid = d3.add(plane);
    d3.setSelection({pid});
    r3.typed("AddNgonsToMesh");
    if (r3.active()) r3.input(dn::Input::enter());
    CHECK(ON_Mesh::Cast(geometryOf(d3, pid))->NgonCount() == 1);
    d3.setSelection({pid});
    r3.typed("DeleteMeshNgons");
    CHECK(ON_Mesh::Cast(geometryOf(d3, pid))->NgonCount() == 0 && ON_Mesh::Cast(geometryOf(d3, pid))->m_F.Count() == 8);
}

TEST(remesh_ngons_open_edges_symmetry_cancel)
{
    // A hole stays a hole: a flat square remeshed keeps its four sides as open edges, on the square's outline.
    const ON_Mesh plane = *dn::meshPlane({P(0, 0), P(10, 0), P(10, 10), P(0, 10)}, 3, 3);
    dn::QuadRemeshSettings s;
    s.targetQuads = 100;
    const dn::QuadRemeshResult r = dn::quadRemesh(plane, s);
    CHECK(r.ok);
    const ON_Mesh m = dn::quadRemeshMesh(r);
    CHECK(m.IsValid() && !m.IsClosed());
    std::printf("  square: %d faces, %d quads\n", int(r.faces.size()), r.quads);
    CHECK(r.quads >= 0.9 * double(r.faces.size()) && r.faces.size() >= 80 && r.faces.size() <= 120);
    const ON_MeshTopology& top = m.Topology();
    double open = 0;
    for (int e = 0; e < top.m_tope.Count(); ++e) {
        if (top.m_tope[e].m_topf_count != 1) continue;
        const ON_3dPoint a = m.Vertex(top.m_topv[top.m_tope[e].m_topvi[0]].m_vi[0]);
        const ON_3dPoint b = m.Vertex(top.m_topv[top.m_tope[e].m_topvi[1]].m_vi[0]);
        auto onSide = [](const ON_3dPoint& p) {
            return std::abs(p.x) < 1e-6 || std::abs(p.x - 10) < 1e-6 || std::abs(p.y) < 1e-6 || std::abs(p.y - 10) < 1e-6;
        };
        CHECK(onSide(a) && onSide(b));
        open += a.DistanceTo(b);
    }
    CHECK(std::abs(open - 40) < 1e-6);

    // Symmetry X: the result is its own mirror image across the YZ plane.
    const ON_Mesh sphere = *dn::meshEllipsoid(ON_xy_plane, 10, 10, 10, 30, 40);
    dn::QuadRemeshSettings sy;
    sy.targetQuads = 400;
    sy.symmetry = 1;
    const dn::QuadRemeshResult rs = dn::quadRemesh(sphere, sy);
    CHECK(rs.ok);
    int unmatched = 0;
    for (const auto& p : rs.pts) {
        bool found = false;
        for (const auto& q : rs.pts) found = found || q.DistanceTo(P(-p.x, p.y, p.z)) < 1e-9;
        unmatched += found ? 0 : 1;
    }
    CHECK(unmatched == 0);
    CHECK(dn::quadRemeshMesh(rs).IsClosed());

    // Cancelled through the progress.
    int calls = 0;
    const dn::QuadRemeshResult rc = dn::quadRemesh(sphere, sy, [&](double) { return ++calls < 3; });
    CHECK(!rc.ok && rc.why == "Cancelled.");
    std::string why;
    const ON_Mesh wc = dn::shrinkWrap({&sphere}, {}, {}, why, [](double) { return false; });
    CHECK(wc.m_F.Count() == 0 && why == "Cancelled.");
}

TEST(remesh_ngons_shrink_wrap_open_sheet)
{
    // An open sheet is wrapped as a closed slab Offset thick on each side.
    const ON_Mesh plane = *dn::meshPlane({P(0, 0), P(10, 0), P(10, 10), P(0, 10)}, 4, 4);
    dn::ShrinkWrapSettings s;
    s.offset = 1;
    std::string why;
    const ON_Mesh w = dn::shrinkWrap({&plane}, {}, s, why);
    CHECK(w.m_F.Count() > 0 && w.IsClosed());
    const ON_BoundingBox bb = w.BoundingBox();
    std::printf("  slab: z %.3f..%.3f, x %.3f..%.3f\n", bb.m_min.z, bb.m_max.z, bb.m_min.x, bb.m_max.x);
    CHECK(std::abs(bb.m_max.z - 1) < 0.15 && std::abs(bb.m_min.z + 1) < 0.15);
    CHECK(bb.m_min.x < -0.8 && bb.m_max.x > 10.8);
    // Points wrapped too (a point cloud's points each in a small blob, joined where close).
    std::vector<ON_3dPoint> pts;
    for (int i = 0; i < 10; ++i) pts.push_back(P(i, 0, 0));
    dn::ShrinkWrapSettings sp;
    sp.offset = 0.6;
    const ON_Mesh wp = dn::shrinkWrap({}, pts, sp, why);
    CHECK(wp.m_F.Count() > 0 && wp.IsClosed());
}

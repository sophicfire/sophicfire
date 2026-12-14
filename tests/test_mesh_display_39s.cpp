// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39S (docs/commands/batch39_plan.md): mesh display. An n-gon's lines are its sides only; its triangles a fan round
// its centre where the centre sees every side; vertex normals weighted by angle; Loop on faces that are not triangles,
// compared on the user's graph (39P's 20 lines -> MeshFromLines -> Face Frames 2.8 -> Thicken Mesh 3.31 -> Loop 3).
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "core/MeshFromCurves.h"
#include "core/MeshPrimitives.h"
#include "core/ModelCheck.h"
#include "core/Picking.h"
#include "core/PolyMesh.h"
#include "testing.h"

using namespace dn;

namespace {

// The user's 20 curves as 30 lines (as tests/test_mesh_subdiv_39r.cpp).
std::vector<ON_Line> userLines39s()
{
    const ON_3dPoint A(6.09569, 12.9857, 27.775);
    const std::vector<ON_3dPoint> bottom = {ON_3dPoint(-14.0808, 27.8446, 0), ON_3dPoint(-36.0958, 6.38155, 0), ON_3dPoint(-7.0886, -20.3465, 0),
                                            ON_3dPoint(25.6099, -11.9739, 0), ON_3dPoint(34.9174, 12.0922, 0),  ON_3dPoint(25.156, 27.3672, 0)};
    const std::vector<ON_3dPoint> top = {ON_3dPoint(-14.0808, 38.0194, 10.4023), ON_3dPoint(-55.4034, 6.38155, 26.1098),
                                         ON_3dPoint(-7.0886, -20.3465, 22.4975), ON_3dPoint(25.6099, -23.4911, 23.0574),
                                         ON_3dPoint(49.9742, 12.0922, 24.5574),  ON_3dPoint(25.156, 37.049, 26.1098)};
    std::vector<ON_Line> out;
    for (const auto* ring : {&bottom, &top})
        for (size_t i = 0; i < ring->size(); ++i) out.emplace_back((*ring)[i], (*ring)[(i + 1) % ring->size()]);
    for (const ON_3dPoint& t : top) out.emplace_back(A, t);
    const std::vector<std::pair<ON_3dPoint, ON_3dPoint>> lines = {
        {top[3], bottom[2]}, {top[3], bottom[3]}, {top[4], bottom[4]}, {bottom[3], top[4]}, {top[5], bottom[4]}, {top[5], bottom[5]},
        {top[0], bottom[0]}, {top[1], bottom[1]}, {top[2], bottom[2]}, {top[2], bottom[1]}, {bottom[1], top[0]}, {top[0], bottom[5]}};
    for (const auto& [a, b] : lines) out.emplace_back(a, b);
    return out;
}

PolyMesh userSolid39s(FrameJoints joints)
{
    const LinesMesh r = meshFromLines(userLines39s(), ON_3dVector::ZAxis, 0.001);
    const PolyMesh fr = frameFaces(polyFromMesh(r.mesh), std::vector<double>{2.8}, false, nullptr, nullptr, joints);
    return thicken(fr, std::vector<double>{3.31}, false);
}

size_t segmentsOf(const std::vector<WireSamples>& ws)
{
    size_t n = 0;
    for (const auto& w : ws) n += w.pts.size() > 1 ? w.pts.size() - 1 : 0;
    return n;
}

// How far adjacent triangles turn from each other (degrees), over the mesh's inner edges.
struct Folds {
    double largest = 0, p99 = 0, mean = 0;
    size_t over30 = 0, edges = 0;
};

Folds foldsOf(const ON_Mesh& m)
{
    Folds f;
    const ON_MeshTopology& top = m.Topology();
    std::vector<ON_3dVector> fn(size_t(m.m_F.Count()));
    for (int i = 0; i < m.m_F.Count(); ++i) {
        const ON_MeshFace& F = m.m_F[i];
        ON_3dVector n = F.IsTriangle() ? ON_CrossProduct(ON_3dPoint(m.Vertex(F.vi[1])) - ON_3dPoint(m.Vertex(F.vi[0])),
                                                         ON_3dPoint(m.Vertex(F.vi[2])) - ON_3dPoint(m.Vertex(F.vi[0])))
                                       : ON_CrossProduct(ON_3dPoint(m.Vertex(F.vi[2])) - ON_3dPoint(m.Vertex(F.vi[0])),
                                                         ON_3dPoint(m.Vertex(F.vi[3])) - ON_3dPoint(m.Vertex(F.vi[1])));
        n.Unitize();
        fn[size_t(i)] = n;
    }
    std::vector<double> a;
    for (int e = 0; e < top.m_tope.Count(); ++e) {
        const ON_MeshTopologyEdge& te = top.m_tope[e];
        if (te.m_topf_count != 2) continue;
        const double c = std::clamp(fn[size_t(te.m_topfi[0])] * fn[size_t(te.m_topfi[1])], -1.0, 1.0);
        a.push_back(std::acos(c) * 180 / ON_PI);
    }
    if (a.empty()) return f;
    std::sort(a.begin(), a.end());
    f.edges = a.size();
    f.largest = a.back();
    f.p99 = a[size_t(0.99 * double(a.size() - 1))];
    double s = 0;
    for (double x : a) s += x, f.over30 += x > 30 ? 1 : 0;
    f.mean = s / double(a.size());
    return f;
}

struct Solid39s {
    bool printable = false;
    double thinnest = -1, volume = 0;
    size_t faces = 0, crossings = 0;
};

Solid39s solidOf(const PolyMesh& pm)
{
    Solid39s s;
    int naked = 0, over = 0;
    for (const auto& fs : polyEdges(pm).faces) {
        naked += fs.size() == 1 ? 1 : 0;
        over += fs.size() > 2 ? 1 : 0;
    }
    const ON_Mesh m = meshFromPoly(pm);
    s.faces = size_t(m.m_F.Count());
    s.volume = meshSignedVolume(m);
    bool checked = false;
    s.crossings = meshSelfIntersections(m, 0.001, 50, &checked).size();
    s.printable = naked == 0 && over == 0 && s.volume > 0 && checked && s.crossings == 0;
    const WallResult w = thinnestWall(std::make_shared<ON_Mesh>(m), 3.31 / 2);
    s.thinnest = w.measured ? w.thinnest : -1;
    return s;
}

}  // namespace

// Item 1: an n-gon's lines are its sides. A regular pentagon (a fan round its centre: 5 inner edges) and an L-shaped
// hexagon (its centre does not see every side: cut by ears, 3 inner edges) each draw as their own sides only.
TEST(mesh_display_39s_1_ngon_lines)
{
    PolyMesh pm;
    for (int i = 0; i < 5; ++i) pm.v.push_back(ON_3dPoint(std::cos(2 * ON_PI * i / 5), std::sin(2 * ON_PI * i / 5), 0));
    const int base = int(pm.v.size());
    for (const auto& [x, y] : std::vector<std::pair<double, double>>{{3, 0}, {7, 0}, {7, 1}, {4, 1}, {4, 4}, {3, 4}})
        pm.v.push_back(ON_3dPoint(x, y, 0));
    pm.f = {{0, 1, 2, 3, 4}, {base, base + 1, base + 2, base + 3, base + 4, base + 5}};
    pm.resetParents();
    const ON_Mesh m = meshFromPoly(pm);
    CHECK(m.NgonCount() == 2 && m.m_F.Count() == 5 + 4 && m.m_V.Count() == 11 + 1);  // the pentagon's centre added
    const std::vector<char> inner = meshNgonInnerEdges(m);
    CHECK(std::count(inner.begin(), inner.end(), 1) == 5 + 3);
    auto g = std::make_shared<const ON_Mesh>(m);
    std::shared_ptr<const ON_Geometry> geo = g;
    const size_t wires = segmentsOf(*cachedWire(geo)), outline = segmentsOf(*cachedOutline(geo));
    std::printf("  39S n-gon lines: %zu segments drawn (5 + 6 sides), outline %zu, topology edges %d\n", wires, outline, m.Topology().m_tope.Count());
    CHECK(wires == 11 && outline == 11);
    size_t runs = 0;
    for (const auto& r : meshEdgeRuns(m, false)) runs += r.size() - 1;
    CHECK(runs == 11);
    // A mesh without n-gons keeps every edge (a quad box: 12 edges).
    std::array<ON_3dPoint, 8> c = {ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(1, 1, 0), ON_3dPoint(0, 1, 0),
                                   ON_3dPoint(0, 0, 1), ON_3dPoint(1, 0, 1), ON_3dPoint(1, 1, 1), ON_3dPoint(0, 1, 1)};
    std::shared_ptr<const ON_Geometry> box = std::shared_ptr<const ON_Mesh>(meshBox(c, 1, 1, 1));
    CHECK(segmentsOf(*cachedWire(box)) == 12);
}

// Items 1 and 2: n-gons from Doo-Sabin on the user's graph (both joints; Face Frames' own faces are quads and
// triangles, its Node joints too): valid (opennurbs agrees each
// n-gon's outer boundary is its corners), written to a 3dm archive and read back unchanged, and read back as the same
// polygon mesh (the centres, inner points, dropped).
TEST(mesh_display_39s_2_ngons_valid_and_read_back)
{
    const PolyMesh frames = dooSabin(userSolid39s(FrameJoints::Node), 1, false);
    const PolyMesh ds = dooSabin(userSolid39s(FrameJoints::Point), 2, false);
    for (const PolyMesh* pm : {&frames, &ds}) {
        const ON_Mesh m = meshFromPoly(*pm);
        size_t big = 0;
        for (const auto& f : pm->f) big += f.size() > 4 ? 1 : 0;
        ON_TextLog log;
        CHECK(m.IsValid(&log));
        CHECK(size_t(m.NgonCount()) == big && big > 0);
        size_t centres = 0, boundaryOk = 0;
        for (int k = 0; k < m.NgonCount(); ++k) {
            const ON_MeshNgon* g = m.Ngon(unsigned(k));
            ON_SimpleArray<unsigned> outer;
            const unsigned n = m.GetNgonOuterBoundary(g->m_Fcount, g->m_fi, outer);
            bool same = n == g->m_Vcount;
            if (same) {  // the same ring, from wherever it starts and either way round
                unsigned at = 0;
                while (at < n && outer[int(at)] != g->m_vi[0]) ++at;
                bool fwd = at < n, back = at < n;
                for (unsigned i = 0; i < n && (fwd || back); ++i) {
                    fwd = fwd && outer[int((at + i) % n)] == g->m_vi[i];
                    back = back && outer[int((at + n - i) % n)] == g->m_vi[i];
                }
                same = fwd || back;
            }
            boundaryOk += same ? 1 : 0;
            centres += g->m_Fcount == g->m_Vcount ? 1 : 0;
        }
        std::printf("  39S n-gons: %d (%zu round a centre), boundaries as their corners %zu, points %d (poly %zu)\n", m.NgonCount(), centres,
                    boundaryOk, m.m_V.Count(), pm->v.size());
        CHECK(boundaryOk == size_t(m.NgonCount()));
        ON_Write3dmBufferArchive w(0, 0, ON_BinaryArchive::CurrentArchiveVersion(), ON::Version());
        CHECK(w.WriteObject(m));
        ON_Read3dmBufferArchive rd(w.SizeOfArchive(), w.Buffer(), false, ON_BinaryArchive::CurrentArchiveVersion(), ON::Version());
        ON_Object* o = nullptr;
        CHECK(rd.ReadObject(&o) == 1);
        std::unique_ptr<ON_Object> held(o);
        const ON_Mesh* back = ON_Mesh::Cast(o);
        CHECK(back != nullptr);
        if (!back) continue;
        CHECK(back->m_V.Count() == m.m_V.Count() && back->m_F.Count() == m.m_F.Count() && back->NgonCount() == m.NgonCount());
        bool ngonsSame = true;
        for (int k = 0; k < m.NgonCount() && ngonsSame; ++k) {
            const ON_MeshNgon *a = m.Ngon(unsigned(k)), *b = back->Ngon(unsigned(k));
            ngonsSame = b && a->m_Vcount == b->m_Vcount && a->m_Fcount == b->m_Fcount &&
                        std::equal(a->m_vi, a->m_vi + a->m_Vcount, b->m_vi) && std::equal(a->m_fi, a->m_fi + a->m_Fcount, b->m_fi);
        }
        CHECK(ngonsSame);
        const PolyMesh again = polyFromMesh(*back);
        bool facesSame = again.f.size() == pm->f.size() && again.v.size() == pm->v.size();
        for (size_t f = 0; f < pm->f.size() && facesSame; ++f) {
            facesSame = again.f[f].size() == pm->f[f].size();
            for (size_t i = 0; i < pm->f[f].size() && facesSame; ++i)
                facesSame = again.v[size_t(again.f[f][i])].DistanceTo(pm->v[size_t(pm->f[f][i])]) < 1e-5;
        }
        CHECK(facesSame);
    }
}

// Item 3: a box corner's normal is the three faces' normals in equal parts, however the faces are cut: here the top
// face is cut into a fan of four triangles at the corner (four narrow corners there), which counts once, not four times.
TEST(mesh_display_39s_3_angle_weighted_normals)
{
    ON_Mesh m;
    const ON_3dPoint P[] = {ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(1, 1, 0), ON_3dPoint(0, 1, 0), ON_3dPoint(0, 0, 1),
                            ON_3dPoint(1, 0, 1), ON_3dPoint(1, 1, 1), ON_3dPoint(0, 1, 1), ON_3dPoint(0.5, 1, 1), ON_3dPoint(0, 0.5, 1)};
    for (int i = 0; i < 10; ++i) m.SetVertex(i, P[i]);
    int f = 0;
    m.SetQuad(f++, 0, 3, 2, 1);  // bottom
    m.SetQuad(f++, 0, 1, 5, 4);  // front
    m.SetQuad(f++, 1, 2, 6, 5);  // right
    m.SetQuad(f++, 2, 3, 7, 8), m.SetTriangle(f++, 2, 8, 6);  // back (7..8..6 along its top)
    m.SetQuad(f++, 3, 0, 4, 9), m.SetTriangle(f++, 3, 9, 7);  // left (4..9..7 along its top)
    // Top: four triangles from corner 5 (to 4, 9, 7, 8, 6 in turn).
    m.SetTriangle(f++, 5, 6, 8), m.SetTriangle(f++, 5, 8, 7), m.SetTriangle(f++, 5, 7, 9), m.SetTriangle(f++, 5, 9, 4);
    m.ComputeFaceNormals();
    setAngleWeightedNormals(m);
    const ON_3dVector want = ON_3dVector(1, -1, 1) / std::sqrt(3.0);
    const ON_3dVector got(m.m_N[5]);
    std::printf("  39S corner normal: (%.4f, %.4f, %.4f), want (%.4f, %.4f, %.4f)\n", got.x, got.y, got.z, want.x, want.y, want.z);
    CHECK((got - want).Length() < 1e-6);  // normals are kept as floats
    // An even corner: point 0 of the plain box parts (bottom, front, left).
    CHECK((ON_3dVector(m.m_N[0]) - ON_3dVector(-1, -1, -1) / std::sqrt(3.0)).Length() < 1e-6);
    // meshFromPoly uses it: a cube made of quads has its corners on the diagonals.
    PolyMesh cube = polyFromMesh(m);
    const ON_Mesh made = meshFromPoly(cube);
    CHECK(made.HasVertexNormals());
}

// Item 2: the cut of an n-gon. On the user's graph (Doo-Sabin level 3 of the thickened frames, Point and Node joints),
// each n-gon cut by ears (before) and round its centre (now): the narrowest corner of any of its triangles, and how far
// two of its own triangles fold from each other.
TEST(mesh_display_39s_4_ngon_cut_compared)
{
    const PolyMesh frames = dooSabin(userSolid39s(FrameJoints::Node), 3, false);
    const PolyMesh ds = dooSabin(userSolid39s(FrameJoints::Point), 3, false);
    const char* names[] = {"doo-sabin 3 node", "doo-sabin 3 point"};
    int which = 0;
    for (const PolyMesh* pm : {&frames, &ds}) {
        double earMin = 180, fanMin = 180, earFold = 0, fanFold = 0, earFoldSum = 0, fanFoldSum = 0;
        size_t count = 0, fans = 0, earSlivers = 0, fanSlivers = 0;
        for (const auto& face : pm->f) {
            if (face.size() < 5) continue;
            std::vector<ON_3dPoint> p;
            for (int i : face) p.push_back(pm->v[size_t(i)]);
            ON_3dVector s(0, 0, 0);
            for (const auto& q : p) s += ON_3dVector(q);
            std::vector<ON_3dPoint> pc = p;
            pc.push_back(ON_3dPoint(s / double(p.size())));
            bool centre = false;
            const auto fan = ngonTriangles(p, &centre);
            const auto ear = earTriangles(p);
            ++count;
            fans += centre ? 1 : 0;
            auto measure = [&](const std::vector<std::array<int, 3>>& tris, double& minAngle, double& fold, double& foldSum, size_t& slivers) {
                std::vector<ON_3dVector> n;
                double faceFold = 0;
                for (const auto& t : tris) {
                    for (int k = 0; k < 3; ++k) {
                        const ON_3dPoint& a = pc[size_t(t[size_t(k)])];
                        const ON_3dVector u = pc[size_t(t[size_t((k + 1) % 3)])] - a, v = pc[size_t(t[size_t((k + 2) % 3)])] - a;
                        const double ang = std::acos(std::clamp(u * v / (u.Length() * v.Length()), -1.0, 1.0)) * 180 / ON_PI;
                        minAngle = std::min(minAngle, ang);
                        slivers += ang < 10 ? 1 : 0;
                    }
                    ON_3dVector nn = ON_CrossProduct(pc[size_t(t[1])] - pc[size_t(t[0])], pc[size_t(t[2])] - pc[size_t(t[0])]);
                    nn.Unitize();
                    n.push_back(nn);
                }
                for (size_t i = 0; i < n.size(); ++i)
                    for (size_t j = i + 1; j < n.size(); ++j)
                        faceFold = std::max(faceFold, std::acos(std::clamp(n[i] * n[j], -1.0, 1.0)) * 180 / ON_PI);
                fold = std::max(fold, faceFold);
                foldSum += faceFold;
            };
            measure(ear, earMin, earFold, earFoldSum, earSlivers);
            measure(fan, fanMin, fanFold, fanFoldSum, fanSlivers);
        }
        std::printf("  39S n-gon cut, %s: %zu n-gons (%zu round a centre). By ears: narrowest corner %.1f deg, corners under 10 deg %zu, "
                    "fold inside an n-gon largest %.1f mean %.2f. Now: narrowest %.1f, under 10 %zu, fold largest %.1f mean %.2f\n",
                    names[which++], count, fans, earMin, earSlivers, earFold, earFoldSum / double(std::max<size_t>(count, 1)), fanMin, fanSlivers,
                    fanFold, fanFoldSum / double(std::max<size_t>(count, 1)));
        CHECK(fanSlivers <= earSlivers);
        CHECK(fanFold <= earFold + 1e-9);
    }
}

// Item 4: Loop on faces that are not triangles: one Catmull-Clark step first, its quads cut along the shorter diagonal,
// then Loop. On the user's graph at level 3 (both joints), compared (when the card was done) with a fan round each
// face's centre (39R) and the shorter diagonal straight away:
//   Point: centre fan 43008 faces, largest fold 148.9 deg, 99% under 63.5, 3116 edges over 30, thinnest 0.118;
//          shorter diagonal 21504, 129.2, 46.6, 1240, 0.030; Catmull-Clark first 21504, 106.8, 35.2, 580, 0.434.
//   Node:  centre fan 91904, 118.5, 27.4, 1078, 0.549; shorter diagonal 49664, 75.9, 21.7, 298, 2.624;
//          Catmull-Clark first 53376, 83.8, 18.6, 211, 1.681.
// All printable. Catmull-Clark first is kept: the fewest sharp folds on both, the smallest on the user's own (Point).
TEST(mesh_display_39s_5_loop_user_graph)
{
    for (FrameJoints joints : {FrameJoints::Point, FrameJoints::Node}) {
        const bool node = joints == FrameJoints::Node;
        const PolyMesh lp = loopSubdivide(userSolid39s(joints), 3, false);
        const Solid39s s = solidOf(lp);
        const Folds f = foldsOf(meshFromPoly(lp));
        std::printf("  39S loop %s joints: %zu faces, printable %d (crossings %zu), thinnest %.3f, volume %.1f; fold largest %.1f deg, "
                    "99%% under %.2f, mean %.3f, over 30 deg %zu\n",
                    node ? "node" : "point", s.faces, int(s.printable), s.crossings, s.thinnest, s.volume, f.largest, f.p99, f.mean, f.over30);
        bool tris = true;
        for (const auto& face : lp.f) tris = tris && face.size() == 3;
        CHECK(tris && s.printable);
        CHECK(s.faces == (node ? 53376u : 21504u));
        CHECK(f.largest < (node ? 90 : 110) && f.p99 < (node ? 20 : 36) && f.over30 < (node ? 250u : 650u));
        CHECK(s.thinnest > (node ? 1.5 : 0.4));
    }
    // All triangles: Loop as it was (no Catmull-Clark step): a tetrahedron's 4 faces x 4 x 4.
    PolyMesh t;
    t.v = {ON_3dPoint(0, 0, 0), ON_3dPoint(6, 0, 0), ON_3dPoint(0, 6, 0), ON_3dPoint(0, 0, 6)};
    t.f = {{0, 2, 1}, {0, 1, 3}, {1, 2, 3}, {0, 3, 2}};
    t.resetParents();
    CHECK(loopSubdivide(t, 2, false).f.size() == 64);
}

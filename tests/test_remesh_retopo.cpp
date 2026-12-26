// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// VoxelRemesh, QuadRemesh's guides, density and groups, RetopoDraw, ProjectToTarget, Polygroups
// (docs/commands/remesh_retopo.md, section 5).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/MeshPrimitives.h"
#include "core/Polygroups.h"
#include "core/ProjectToTarget.h"
#include "core/QuadRemesh.h"
#include "core/RetopoDraw.h"
#include "core/Sculpt.h"
#include "core/SubD.h"
#include "core/SubDNet.h"
#include "core/VoxelField.h"
#include "core/VoxelRemesh.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

ON_Mesh sphereMesh(const ON_3dPoint& c, double r, int nu = 40, int nv = 60)
{
    ON_Plane pl = ON_xy_plane;
    pl.SetOrigin(c);
    return *dn::meshEllipsoid(pl, r, r, r, nu, nv);
}

// Edge lengths of a mesh (each edge once).
std::vector<double> edgeLengths(const ON_Mesh& m)
{
    std::set<std::pair<int, int>> seen;
    std::vector<double> out;
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        const int k = F.IsQuad() ? 4 : 3;
        for (int i = 0; i < k; ++i) {
            int a = F.vi[i], b = F.vi[(i + 1) % k];
            if (a > b) std::swap(a, b);
            if (seen.insert({a, b}).second) out.push_back(m.Vertex(a).DistanceTo(m.Vertex(b)));
        }
    }
    return out;
}

// Closed: every edge has two faces.
bool closedMesh(const ON_Mesh& m)
{
    std::map<std::pair<int, int>, int> uses;
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        const int k = F.IsQuad() ? 4 : 3;
        for (int i = 0; i < k; ++i) {
            int a = F.vi[i], b = F.vi[(i + 1) % k];
            if (a > b) std::swap(a, b);
            ++uses[{a, b}];
        }
    }
    for (const auto& [e, n] : uses)
        if (n != 2) return false;
    return !uses.empty();
}

std::array<ON_3dPoint, 8> boxCorners(const ON_3dPoint& lo, const ON_3dPoint& hi)
{
    return {P(lo.x, lo.y, lo.z), P(hi.x, lo.y, lo.z), P(hi.x, hi.y, lo.z), P(lo.x, hi.y, lo.z),
            P(lo.x, lo.y, hi.z), P(hi.x, lo.y, hi.z), P(hi.x, hi.y, hi.z), P(lo.x, hi.y, hi.z)};
}

double toPolyline(const ON_3dPoint& p, const std::vector<ON_3dPoint>& pl)
{
    double d = 1e300;
    for (size_t k = 0; k + 1 < pl.size(); ++k) {
        const ON_3dVector v = pl[k + 1] - pl[k];
        const double t = std::clamp((p - pl[k]) * v / std::max(v * v, 1e-300), 0.0, 1.0);
        d = std::min(d, p.DistanceTo(pl[k] + t * v));
    }
    return d;
}

// The edges of faces (each once).
std::vector<std::pair<int, int>> faceEdges(const std::vector<std::vector<int>>& faces)
{
    std::set<std::pair<int, int>> seen;
    std::vector<std::pair<int, int>> out;
    for (const auto& f : faces)
        for (size_t a = 0; a < f.size(); ++a) {
            int x = f[a], y = f[(a + 1) % f.size()];
            if (x > y) std::swap(x, y);
            if (seen.insert({x, y}).second) out.push_back({x, y});
        }
    return out;
}

const ON_Geometry* geometryOf(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    return o ? o->geometry.get() : nullptr;
}

dn::Input dragInput(int part)
{
    dn::Input in;
    in.kind = dn::Input::Kind::Drag;
    in.part = part;
    return in;
}

// A drag along these points on a ball round the origin, seen from far outside each point.
void dragOver(dn::CommandRunner& run, const std::vector<ON_3dPoint>& pts)
{
    for (size_t i = 0; i < pts.size(); ++i) {
        ON_3dVector out = pts[i] - ON_3dPoint::Origin;
        out.Unitize();
        run.setCursorRay(ON_Line(pts[i] + 50 * out, pts[i]), {});
        run.input(dragInput(i == 0 ? 0 : i + 1 == pts.size() ? 2 : 1));
    }
}

}  // namespace

TEST(remesh_retopo_winding_number)
{
    const ON_Mesh s = sphereMesh(P(0, 0, 0), 5);
    dn::TriangleTree t(dn::trianglesOfMeshes({&s}));
    CHECK(std::abs(t.winding(P(0, 0, 0)) - 1) < 0.02);
    CHECK(std::abs(t.winding(P(3, 1, 0))) > 0.9);
    CHECK(std::abs(t.winding(P(8, 0, 0))) < 0.05);
    CHECK(std::abs(t.winding(P(30, 10, 0))) < 0.01);
    const auto n = t.nearest(P(9, 0, 0));
    CHECK(std::abs(n.distance - 4) < 0.05);
    double tt = 0;
    CHECK(t.ray(P(-20, 0, 0), ON_3dVector(1, 0, 0), tt));
    CHECK(std::abs(tt - 15) < 0.05);
    // A ray starting inside (an orthographic view's mouse ray): the hit a viewer looking along it sees first.
    CHECK(t.firstAlongLine(P(0, 0, 1), ON_3dVector(0, 0, -1), tt));
    CHECK(std::abs(tt - (-4)) < 0.05);
}

// 1. Two overlapping balls, Resolution=64: one closed mesh, no inside faces, edges about even.
TEST(remesh_retopo_1_two_balls)
{
    const ON_Mesh a = sphereMesh(P(0, 0, 0), 5), b = sphereMesh(P(6, 0, 0), 5);
    dn::VoxelRemeshSettings s;
    s.resolution = 64;
    const auto r = dn::voxelRemesh({&a, &b}, s);
    CHECK(r.ok);
    CHECK(closedMesh(r.mesh));
    // No inside faces: no point lies inside either ball by more than a voxel.
    int inside = 0;
    for (int i = 0; i < r.mesh.m_V.Count(); ++i) {
        const ON_3dPoint p = r.mesh.Vertex(i);
        if (p.DistanceTo(P(0, 0, 0)) < 5 - 2 * r.voxel && p.DistanceTo(P(6, 0, 0)) > 5 - 2 * r.voxel) ++inside;
        if (p.DistanceTo(P(6, 0, 0)) < 5 - 2 * r.voxel && p.DistanceTo(P(0, 0, 0)) > 5 - 2 * r.voxel) ++inside;
    }
    CHECK(inside == 0);
    // One piece: the topology has one connected part.
    ON_Mesh m(r.mesh);
    CHECK(dn::polygroupCount(dn::meshGroupsByConnection(m)) == 1);
    auto e = edgeLengths(r.mesh);
    std::sort(e.begin(), e.end());
    const double ratio = e.back() / e.front();
    {
        int s1 = 0, s2 = 0;
        for (double x : e) s1 += x < 0.5 * r.voxel, s2 += x < 0.7 * r.voxel;
        std::printf("    edges %d: under half a voxel %d, under 0.7 %d; 1%% %.3f 99%% %.3f\n", int(e.size()), s1, s2, e[e.size() / 100], e[e.size() * 99 / 100]);
    }
    std::printf("    two balls: %d faces, voxel %.4f, edges %.4f .. %.4f (ratio %.2f)\n", r.mesh.m_F.Count(), r.voxel,
                e.front(), e.back(), ratio);
    CHECK(ratio < 3);
}

// 2. A mesh pulled long in one place (as SnakeHook does): the triangles there come out as big as elsewhere.
TEST(remesh_retopo_2_stretched)
{
    ON_Mesh m = sphereMesh(P(0, 0, 0), 5, 24, 36);
    // Points near +x pulled out along x: a long snout of long thin triangles.
    for (int i = 0; i < m.m_V.Count(); ++i) {
        ON_3dPoint p = m.Vertex(i);
        if (p.x > 3) {
            const double w = (p.x - 3) / 2;
            p.x += 12 * w;
            m.SetVertex(i, p);
        }
    }
    m.DestroyTopology();
    auto before = edgeLengths(m);
    dn::VoxelRemeshSettings s;
    s.resolution = 96;
    const auto r = dn::voxelRemesh({&m}, s);
    CHECK(r.ok);
    CHECK(closedMesh(r.mesh));
    double inSnout = 0, elsewhere = 0;
    int ns = 0, ne = 0;
    std::set<std::pair<int, int>> seen;
    for (int f = 0; f < r.mesh.m_F.Count(); ++f) {
        const ON_MeshFace& F = r.mesh.m_F[f];
        for (int k = 0; k < 3; ++k) {
            int a = F.vi[k], b = F.vi[(k + 1) % 3];
            if (a > b) std::swap(a, b);
            if (!seen.insert({a, b}).second) continue;
            const ON_3dPoint pa = r.mesh.Vertex(a), pb = r.mesh.Vertex(b);
            const double l = pa.DistanceTo(pb);
            if (pa.x > 8 && pb.x > 8) inSnout += l, ++ns;
            else if (pa.x < 0 && pb.x < 0) elsewhere += l, ++ne;
        }
    }
    CHECK(ns > 50 && ne > 50);
    const double ratio = (inSnout / ns) / (elsewhere / ne);
    std::printf("    stretched: snout %.4f, elsewhere %.4f (ratio %.2f)\n", inSnout / ns, elsewhere / ne, ratio);
    CHECK(ratio > 0.8 && ratio < 1.25);
}

// 3. A mesh with a hole: the result is closed (the hole bridged).
TEST(remesh_retopo_3_hole)
{
    ON_Mesh m = sphereMesh(P(0, 0, 0), 5, 24, 36);
    // Faces with their middle near +z taken off: a round hole at the top.
    ON_Mesh holed;
    holed.m_V = m.m_V;
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        ON_3dPoint c(0, 0, 0);
        const int k = F.IsQuad() ? 4 : 3;
        for (int i = 0; i < k; ++i) c += m.Vertex(F.vi[i]);
        c /= k;
        if (c.z > 3.5) continue;
        holed.m_F.Append(F);
    }
    holed.Compact();
    CHECK(!holed.IsClosed());
    dn::VoxelRemeshSettings s;
    s.resolution = 64;
    const auto r = dn::voxelRemesh({&holed}, s);
    CHECK(r.ok);
    CHECK(closedMesh(r.mesh));
    // The bridge lies across the hole, near the cut (z about 3.5 to 5).
    double top = -1e9;
    for (int i = 0; i < r.mesh.m_V.Count(); ++i) top = std::max(top, r.mesh.Vertex(i).z);
    CHECK(top > 3.3 && top < 5.2);
}

// 4. QuadRemesh with a guide running round a cylinder (tilted, not where the quads would run by themselves): a ring of
// edges follows it, no further off than half the mean edge.
TEST(remesh_retopo_4_guide_round_cylinder)
{
    const ON_Mesh cyl = *dn::meshRound(ON_Circle(ON_xy_plane, 5), 20, 5, 40, 64, dn::MeshCapStyle::None);
    std::vector<ON_3dPoint> guide;
    for (int k = 0; k <= 240; ++k) {
        const double t = 2 * ON_PI * k / 240;
        guide.push_back(P(5 * std::cos(t), 5 * std::sin(t), 10 + 3 * std::cos(t)));
    }
    dn::QuadRemeshSettings s;
    s.targetQuads = 800;
    s.adaptiveSize = 0;
    s.detectHardEdges = false;
    s.guides = {guide};
    const auto r = dn::quadRemesh(cyl, s);
    CHECK(r.ok);
    const auto edges = faceEdges(r.faces);
    double mean = 0;
    for (const auto& [a, b] : edges) mean += r.pts[size_t(a)].DistanceTo(r.pts[size_t(b)]);
    mean /= double(edges.size());
    // The edges along the guide: both ends and the middle within half a mean edge of it.
    std::vector<std::pair<ON_3dPoint, ON_3dPoint>> along;
    for (const auto& [a, b] : edges) {
        const ON_3dPoint p = r.pts[size_t(a)], q = r.pts[size_t(b)];
        if (toPolyline(p, guide) < 0.5 * mean && toPolyline(q, guide) < 0.5 * mean && toPolyline(0.5 * (p + q), guide) < 0.5 * mean)
            along.push_back({p, q});
    }
    // They make a ring: every point of the guide has one of them near.
    double worst = 0;
    for (const auto& g : guide) {
        double d = 1e300;
        for (const auto& [p, q] : along) d = std::min(d, toPolyline(g, {p, q}));
        worst = std::max(worst, d);
    }
    double length = 0;
    for (const auto& [p, q] : along) length += p.DistanceTo(q);
    double guideLength = 0;
    for (size_t k = 0; k + 1 < guide.size(); ++k) guideLength += guide[k].DistanceTo(guide[k + 1]);
    std::printf("    guide: %d quads, mean edge %.3f, %d edges along (%.1f of %.1f), worst gap %.3f\n", r.quads, mean,
                int(along.size()), length, guideLength, worst);
    CHECK(worst < 0.5 * mean);
    CHECK(length > 0.9 * guideLength && length < 1.3 * guideLength);
}

// 5. QuadRemesh Symmetry=X: the result is its own mirror image, point for point.
TEST(remesh_retopo_5_symmetry_x)
{
    ON_Plane pl = ON_xy_plane;
    pl.SetOrigin(P(0, 1, 0));
    const ON_Mesh e = *dn::meshEllipsoid(pl, 6, 4, 3, 30, 48);
    dn::QuadRemeshSettings s;
    s.targetQuads = 600;
    s.symmetry = 1;
    const auto r = dn::quadRemesh(e, s);
    CHECK(r.ok);
    double worst = 0;
    for (const auto& p : r.pts) {
        double d = 1e300;
        for (const auto& q : r.pts) d = std::min(d, P(-p.x, p.y, p.z).DistanceTo(q));
        worst = std::max(worst, d);
    }
    CHECK(worst < 1e-6);
}

// 5b. Symmetry=Auto (the user, 2026-12-22: an even shape remeshed, sculpted evenly and quad remeshed came out uneven):
// found by the surface, the points anywhere; about the object's own middle too; an uneven one laid out whole.
// The user, 2026-12-22: QuadRemesh hung. One solve of many quads takes tens of seconds; Cancel must work within it.
TEST(remesh_retopo_5c_cancel_while_solving)
{
    const ON_Mesh egg = *dn::meshEllipsoid(ON_xy_plane, 6, 4, 3, 100, 160);
    dn::QuadRemeshSettings s;
    s.targetQuads = 20000;
    s.symmetry = 0;
    using Clock = std::chrono::steady_clock;
    const auto t0 = Clock::now();
    auto asked = t0, said = t0;
    double longest = 0;
    bool stopped = false;
    const auto r = dn::quadRemesh(egg, s, [&](double) {
        const auto now = Clock::now();
        longest = std::max(longest, std::chrono::duration<double>(now - asked).count());
        asked = now;
        if (!stopped && now - t0 > std::chrono::seconds(8)) stopped = true, said = now;
        return !stopped;
    });
    const double after = std::chrono::duration<double>(Clock::now() - said).count();
    std::printf("    cancelled after 8 s: ended %.2f s later, longest without asking %.2f s\n", after, longest);
    CHECK(stopped && !r.ok && r.why == "Cancelled.");
    CHECK(after < 5);
}

TEST(remesh_retopo_5b_symmetry_auto)
{
    const auto uneven = [](const std::vector<ON_3dPoint>& pts, int axis, double at) {
        double worst = 0;
        for (ON_3dPoint p : pts) {
            p[axis] = 2 * at - p[axis];
            double d = 1e300;
            for (const auto& q : pts) d = std::min(d, p.DistanceTo(q));
            worst = std::max(worst, d);
        }
        return worst;
    };
    dn::QuadRemeshSettings s;
    s.targetQuads = 800;
    s.symmetry = dn::kQuadSymmetryAuto;
    // As the user did it: a shape remeshed (its triangles are not even), then pulled up on both sides alike.
    ON_Mesh egg = *dn::meshEllipsoid(ON_xy_plane, 6, 4, 3, 30, 48);
    dn::VoxelRemeshSettings vs;
    vs.resolution = 64;
    const auto v = dn::voxelRemesh({&egg}, vs);
    CHECK(v.ok);
    ON_Mesh ears = v.mesh;
    for (int k = 0; k < ears.m_V.Count(); ++k) {
        ON_3dPoint p = ears.Vertex(k);
        const double r = P(std::abs(p.x), p.y, p.z).DistanceTo(P(3, 0.8, 2.3));
        if (r < 2) p.z += 2 * std::pow(1 - r / 2, 2), p.y += 0.5 * (1 - r / 2);
        ears.SetVertex(k, p);
    }
    std::vector<ON_3dPoint> own;
    for (int k = 0; k < ears.m_V.Count(); ++k) own.push_back(ears.Vertex(k));
    const auto found = dn::quadSymmetryOf(ears, s);
    CHECK(found.axis == 0 && found.at == 0);
    const auto r = dn::quadRemesh(ears, s);
    std::printf("    auto: the input's points off by %.3f, the surface by %.4f; %d quads off by %.2g\n", uneven(own, 0, 0), found.worst, r.quads,
                uneven(r.pts, 0, 0));
    CHECK(r.ok && uneven(own, 0, 0) > 1e-3 && uneven(r.pts, 0, 0) < 1e-6);
    CHECK(dn::quadMeshQuality(r.pts, r.faces).closedManifold());
    // Away from the world planes: about its own middle, and left where it is.
    ON_Mesh away = ears;
    away.Translate(ON_3dVector(40, 7, 0));
    const auto ra = dn::quadRemesh(away, s);
    const auto fa = dn::quadSymmetryOf(away, s);
    CHECK(fa.axis == 0 && std::abs(fa.at - 40) < 0.1);
    CHECK(ra.ok && uneven(ra.pts, 0, fa.at) < 1e-6);
    ON_BoundingBox ba, bi = away.BoundingBox();
    for (const auto& p : ra.pts) ba.Set(p, ba.IsValid());
    CHECK(ba.m_min.DistanceTo(bi.m_min) < 0.5 && ba.m_max.DistanceTo(bi.m_max) < 0.5);
    // One ear only: not even across x, and its ear is kept.
    ON_Mesh one = v.mesh;
    for (int k = 0; k < one.m_V.Count(); ++k) {
        ON_3dPoint p = one.Vertex(k);
        const double q = p.DistanceTo(P(-3, 0.8, 2.3));
        if (q < 2) p.z += 2 * std::pow(1 - q / 2, 2), p.y += 0.5 * (1 - q / 2);
        one.SetVertex(k, p);
    }
    CHECK(dn::quadSymmetryOf(one, s).axis == -1);
    // An uneven guide: laid out whole.
    s.guides = {{P(2, -4, 1), P(3, -3, 2), P(4, 0, 2.5)}};
    CHECK(dn::quadSymmetryOf(ears, s).axis == -1);
}

// 6. RetopoDraw on a ball: 4 meridians and 2 parallels; every cell they enclose is a face, every point on the ball.
TEST(remesh_retopo_6_lines_on_ball)
{
    const ON_Mesh ball = sphereMesh(P(0, 0, 0), 5, 60, 90);
    dn::TriangleTree ref(dn::trianglesOfMeshes({&ball}));
    std::vector<dn::RetopoLine> lines;
    for (int m = 0; m < 4; ++m) {
        const double a = m * ON_PI / 2 + 0.2;
        dn::RetopoLine l;
        for (int k = 0; k <= 60; ++k) {
            const double t = ON_PI * k / 60;
            l.push_back(P(5 * std::sin(t) * std::cos(a), 5 * std::sin(t) * std::sin(a), 5 * std::cos(t)));
        }
        lines.push_back(dn::retopoPull(l, ref, 0.2));
    }
    for (double z : {-2.5, 2.5}) {
        const double rr = std::sqrt(25 - z * z);
        dn::RetopoLine l;
        for (int k = 0; k <= 90; ++k) {
            const double t = 2 * ON_PI * k / 90;
            l.push_back(P(rr * std::cos(t), rr * std::sin(t), z));
        }
        lines.push_back(dn::retopoPull(l, ref, 0.2));
    }
    const dn::RetopoNet net = dn::retopoNet(lines, ref, 0.05);
    int tris = 0, quads = 0;
    for (const auto& f : net.faces) (f.size() == 3 ? tris : quads)++;
    std::printf("    ball: %d points, %d triangles, %d quads, %d holes\n", int(net.pts.size()), tris, quads, int(net.holes.size()));
    CHECK(net.pts.size() == 10);
    CHECK(tris == 8 && quads == 4 && net.holes.empty());
    for (const auto& p : net.pts) CHECK(std::abs(p.DistanceTo(ON_3dPoint::Origin) - 5) < 0.02);
    auto subd = dn::retopoSubD(net);
    CHECK(subd && subd->FaceCount() == 12);
    // Faces turn the same way as the ball's outside: their normals point outwards.
    const ON_Mesh m = dn::retopoMesh(net);
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        const ON_3dPoint c = (m.Vertex(F.vi[0]) + m.Vertex(F.vi[1]) + m.Vertex(F.vi[2])) / 3;
        const ON_3dVector n = ON_CrossProduct(m.Vertex(F.vi[1]) - m.Vertex(F.vi[0]), m.Vertex(F.vi[2]) - m.Vertex(F.vi[0]));
        CHECK(n * (c - ON_3dPoint::Origin) > 0);
    }
    // Symmetry X: half the meridians drawn, the rest mirrored.
    const dn::RetopoNet mirrored = dn::retopoNet({lines[0], lines[4], lines[5]}, ref, 0.05, true);
    std::printf("    mirrored: %d faces\n", int(mirrored.faces.size()));
    CHECK(mirrored.faces.size() == 6);
}

// 7. RetopoDraw Strip, one stroke of 8 segments (through the command, dragging over a ball): 8 quads in a band, on the
// ball.
TEST(remesh_retopo_7_strip)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    const auto ball = doc.add(sphereMesh(P(0, 0, 0), 5, 60, 90));
    doc.setSelection({ball});
    run.typed("RetopoDraw");
    CHECK(run.active());
    run.typed("Mode=Strip");
    run.typed("Segments=8");
    run.typed("Width=1.5");
    std::vector<ON_3dPoint> stroke;
    for (int k = 0; k <= 40; ++k) {
        const double t = -1.0 + 2.0 * k / 40;
        stroke.push_back(P(5 * std::cos(t), 5 * std::sin(t), 0.3 * std::sin(2 * t)));
    }
    const size_t before = doc.undoCount();
    dragOver(run, stroke);
    CHECK(doc.undoCount() == before + 1);  // the stroke is one undo step
    CHECK(run.active());
    run.input(dn::Input::enter());
    CHECK(!run.active());
    const auto sel = doc.selected();
    CHECK(sel.size() == 1);
    const auto* s = sel.empty() ? nullptr : ON_SubD::Cast(geometryOf(doc, sel[0]));
    CHECK(s != nullptr);
    if (!s) return;
    std::printf("    strip: %u faces\n", s->FaceCount());
    CHECK(s->FaceCount() == 8);
    ON_SubDFaceIterator fit(*s);
    for (const ON_SubDFace* f = fit.FirstFace(); f; f = fit.NextFace()) CHECK(f->EdgeCount() == 4);
    for (const auto& p : dn::subdControlPoints(*s)) CHECK(std::abs(p.DistanceTo(ON_3dPoint::Origin) - 5) < 0.05);
    // One band: 18 points, each quad shares an edge with the next.
    CHECK(s->VertexCount() == 18);
}

// 8. A light SubD projected onto a sculpted high mesh, Iterations=3: its smooth surface lies within 0.5 % of the high
// mesh's size of it on average.
TEST(remesh_retopo_8_project_to_target)
{
    ON_Mesh high = sphereMesh(P(0, 0, 0), 5, 120, 180);
    for (int i = 0; i < high.m_V.Count(); ++i) {
        ON_3dPoint p = high.Vertex(i);
        ON_3dVector n = p - ON_3dPoint::Origin;
        n.Unitize();
        const double bump = 0.4 * std::sin(3 * std::atan2(p.y, p.x)) * std::sin(2 * std::acos(std::clamp(p.z / 5, -1.0, 1.0)));
        high.SetVertex(i, p + bump * n);
    }
    high.DestroyTopology();
    const ON_Mesh low = *dn::meshBox(boxCorners(P(-3, -3, -3), P(3, 3, 3)), 2, 2, 2);
    auto subd = dn::subdFromMesh(low, false);
    CHECK(subd != nullptr);
    if (!subd) return;
    dn::TriangleTree target(dn::trianglesOfMeshes({&high}));
    dn::ProjectToTargetSettings ps;
    ps.iterations = 3;
    const auto out = dn::projectSubDToTarget(*subd, target, ps);
    CHECK(out != nullptr);
    if (!out) return;
    const ON_Mesh limit = dn::subdSurfaceMesh(*out, 2);
    double sum = 0;
    for (int i = 0; i < limit.m_V.Count(); ++i) sum += target.nearest(limit.Vertex(i)).distance;
    const double mean = sum / limit.m_V.Count();
    const ON_3dVector size = high.BoundingBox().Diagonal();
    const double longest = std::max({size.x, size.y, size.z});
    std::printf("    project: %u faces, mean distance %.4f (%.3f %% of %.2f)\n", out->FaceCount(), mean, 100 * mean / longest, longest);
    CHECK(mean < 0.005 * longest);
    // A mesh projects too.
    const ON_Mesh pm = dn::projectMeshToTarget(low, target, ps);
    CHECK(pm.m_F.Count() == low.m_F.Count() * 16);
}

// 9. Polygroups by normal angle on a cube mesh: 6 groups; QuadRemesh KeepPolygroups keeps the 12 edges between them as
// edges of the SubD.
TEST(remesh_retopo_9_polygroups_cube)
{
    ON_Mesh cube = *dn::meshBox(boxCorners(P(0, 0, 0), P(10, 10, 10)), 3, 3, 3);
    const auto g = dn::meshGroupsByAngle(cube, 30);
    CHECK(dn::polygroupCount(g) == 6);
    dn::setMeshPolygroups(cube, g);
    CHECK(dn::meshPolygroups(cube) == g);
    const auto borders = dn::polygroupBorders(cube);
    CHECK(!borders.empty());
    dn::QuadRemeshSettings s;
    s.targetQuads = 300;
    s.detectHardEdges = false;  // only the groups keep the edges
    s.guides = borders;
    const auto r = dn::quadRemesh(cube, s);
    CHECK(r.ok);
    std::map<int, double> covered;
    for (const auto& [x, y] : faceEdges(r.faces)) {
        const ON_3dPoint p = r.pts[size_t(x)], q = r.pts[size_t(y)];
        int fixed = 0, code = 0;
        bool onFaces = true;
        for (int k = 0; k < 3; ++k) {
            const bool same = std::abs(p[k] - q[k]) < 1e-6;
            const bool atFace = std::abs(p[k]) < 1e-6 || std::abs(p[k] - 10) < 1e-6;
            if (same) {
                ++fixed;
                onFaces = onFaces && atFace;
            }
            code = code * 3 + (same ? (p[k] < 5 ? 0 : 1) : 2);
        }
        if (fixed == 2 && onFaces) covered[code] += p.DistanceTo(q);
    }
    std::printf("    groups: %d quads, %d cube edges kept\n", r.quads, int(covered.size()));
    CHECK(covered.size() == 12);
    for (const auto& [code, len] : covered) CHECK(std::abs(len - 10) < 1e-6);
    CHECK(r.creases.empty());  // edges, not creases
    auto subd = dn::quadRemeshSubD(r);
    CHECK(subd != nullptr);
}

TEST(remesh_retopo_polygroups_data)
{
    CHECK(dn::encodePolygroups({0, 0, 0, 2, 2, 1}) == "0*3,2*2,1*1");
    CHECK((dn::decodePolygroups("0*3,2*2,1*1") == std::vector<int>{0, 0, 0, 2, 2, 1}));
    CHECK(dn::decodePolygroups("junk").empty());
    // A SubD: groups by angle on a SubD box, kept as data and as face colours; GroupsToCreases creases the borders.
    const ON_Mesh boxMesh = *dn::meshBox(boxCorners(P(0, 0, 0), P(4, 4, 4)), 2, 2, 2);
    auto subd = dn::subdFromMesh(boxMesh, false);
    CHECK(subd != nullptr);
    if (!subd) return;
    auto g = dn::subdGroupsByAngle(*subd, 30);
    std::set<int> distinct;
    for (const auto& [f, k] : g) distinct.insert(k);
    CHECK(distinct.size() == 6);
    dn::setSubDPolygroups(*subd, g);
    CHECK(dn::subdPolygroups(*subd) == g);
    ON_SubDFaceIterator fit(*subd);
    for (const ON_SubDFace* f = fit.FirstFace(); f; f = fit.NextFace()) CHECK(f->PerFaceColor() == dn::polygroupColour(g[f->m_id]));
    // Copies keep them (the user string travels with the geometry).
    ON_SubD copy(*subd);
    CHECK(dn::subdPolygroups(copy) == g);
    int creased = 0;
    auto c = dn::subdGroupsToCreases(*subd, &creased);
    CHECK(c != nullptr && creased == 24);  // 12 cube edges, two control edges each
    CHECK(!dn::polygroupBorders(*subd).empty());
    // Shown in colours: one piece a group.
    const std::shared_ptr<const ON_Geometry> sg = std::make_shared<ON_SubD>(*subd);
    CHECK(dn::polygroupColourPieces(sg).size() == 6);
    ON_Mesh m = boxMesh;
    dn::setMeshPolygroups(m, dn::meshGroupsByAngle(m, 30));
    const std::shared_ptr<const ON_Geometry> mg = std::make_shared<ON_Mesh>(m);
    CHECK(dn::polygroupColourPieces(mg).size() == 6);
    CHECK(dn::meshGroupsByConnection(m) == std::vector<int>(size_t(m.m_F.Count()), 0));
}

TEST(remesh_retopo_fill)
{
    // A ring of 4 lines drawn round a hole of 3 x 2 cells on a flat sheet: Fill lays the lines across it.
    const ON_Mesh sheet = *dn::meshPlane({P(-10, -10), P(10, -10), P(10, 10), P(-10, 10)}, 20, 20);
    dn::TriangleTree ref(dn::trianglesOfMeshes({&sheet}));
    std::vector<dn::RetopoLine> lines;
    // A square of side 6 whose sides have crossings: short ticks across them so each side has 3 or 2 segments.
    lines.push_back({P(-3, -2), P(3, -2)});
    lines.push_back({P(3, -2), P(3, 2)});
    lines.push_back({P(3, 2), P(-3, 2)});
    lines.push_back({P(-3, 2), P(-3, -2)});
    // (drawn slanting, as a hand does, so they do not run along the lines Fill adds)
    for (double x : {-1.0, 1.0}) lines.push_back({P(x - 0.3, -2.4), P(x + 0.3, -1.6)}), lines.push_back({P(x - 0.3, 1.6), P(x + 0.3, 2.4)});
    lines.push_back({P(-3.4, -0.3), P(-2.6, 0.3)});
    lines.push_back({P(2.6, -0.3), P(3.4, 0.3)});
    for (auto& l : lines) l = dn::retopoPull(l, ref, 0.1);
    const auto net = dn::retopoNet(lines, ref, 0.02);
    CHECK(net.faces.empty());
    CHECK(net.holes.size() == 1 && net.holes[0].size() == 10);
    std::string why;
    const auto fill = dn::retopoFill(net, P(0.2, 0.3), ref, &why);
    CHECK(fill.size() == 3);  // 2 lines across one way, 1 the other
    for (const auto& l : fill) lines.push_back(l);
    const auto filled = dn::retopoNet(lines, ref, 0.02);
    std::printf("    fill: %d lines, %d faces, %d holes (%s)\n", int(fill.size()), int(filled.faces.size()), int(filled.holes.size()), why.c_str());
    CHECK(filled.faces.size() == 6 && filled.holes.empty());
    // Nothing there to fill.
    CHECK(dn::retopoFill(filled, P(8, 8), ref, &why).empty() && !why.empty());
}

TEST(remesh_retopo_commands)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    // VoxelRemesh: two balls in, one closed mesh out.
    const auto a = doc.add(sphereMesh(P(0, 0, 0), 5, 20, 30));
    const auto b = doc.add(sphereMesh(P(6, 0, 0), 5, 20, 30));
    doc.setSelection({a, b});
    run.typed("VoxelRemesh");
    CHECK(run.active() && run.promptLine().find("Resolution=128") != std::string::npos);
    run.typed("Resolution=48");
    run.typed("DeleteInput=Yes");
    const size_t undoBefore = doc.undoCount();
    run.input(dn::Input::enter());
    CHECK(!run.active());
    CHECK(said.find("VoxelRemesh:") != std::string::npos);
    CHECK(doc.find(a) == nullptr && doc.find(b) == nullptr);
    CHECK(doc.undoCount() == undoBefore + 1);
    const auto sel = doc.selected();
    CHECK(sel.size() == 1);
    const auto* m = sel.empty() ? nullptr : ON_Mesh::Cast(geometryOf(doc, sel[0]));
    CHECK(m && closedMesh(*m));
    // Output=SubD.
    run.typed("VoxelRemesh");
    run.typed("Output=SubD");
    run.input(dn::Input::enter());
    CHECK(!run.active());
    const auto sel2 = doc.selected();
    CHECK(sel2.size() == 1 && !sel2.empty() && ON_SubD::Cast(geometryOf(doc, sel2[0])) != nullptr);

    // Polygroups on a SubD, then GroupsToCreases.
    auto subd = dn::subdFromMesh(*dn::meshBox(boxCorners(P(20, 0, 0), P(24, 4, 4)), 2, 2, 2), false);
    const auto sid = doc.add(*subd);
    doc.setSelection({sid});
    said.clear();
    run.typed("Polygroups");
    run.typed("By=Angle");
    run.input(dn::Input::enter());
    CHECK(!run.active() && said.find("6 groups") != std::string::npos);
    doc.setSelection({sid});
    run.typed("GroupsToCreases");
    CHECK(!run.active() && said.find("Creased 24 edges") != std::string::npos);

    // ProjectToTarget: a SubD box onto a ball.
    const auto ballId = doc.add(sphereMesh(P(40, 0, 0), 5, 40, 60));
    auto low = dn::subdFromMesh(*dn::meshBox(boxCorners(P(37, -3, -3), P(43, 3, 3)), 1, 1, 1), false);
    const auto lowId = doc.add(*low);
    doc.setSelection({lowId});
    said.clear();
    run.typed("ProjectToTarget");
    run.typed("Iterations=2");
    doc.setSelection({ballId});
    run.input(dn::Input::enter());
    CHECK(!run.active() && said.find("Projected 1 object") != std::string::npos);
    const auto* projected = ON_SubD::Cast(geometryOf(doc, lowId));
    CHECK(projected && projected->FaceCount() == 24);

    // QuadRemesh: a guide curve picked with the object, KeepPolygroups, painted density.
    const auto cubeId = doc.add(*dn::meshBox(boxCorners(P(0, 30, 0), P(10, 40, 10)), 3, 3, 3));
    doc.setSelection({cubeId});
    run.typed("Polygroups");
    run.input(dn::Input::enter());
    doc.setSelection({cubeId});
    said.clear();
    run.typed("QuadRemesh");
    CHECK(run.active() && run.promptLine().find("KeepPolygroups=Yes") != std::string::npos);
    run.typed("TargetQuadCount=300");
    run.typed("DetectHardEdges=No");
    run.typed("Output=Mesh");
    run.input(dn::Input::enter());
    CHECK(!run.active() && said.find("Remeshed 1 object") != std::string::npos);

    // Painting density: a press-drag-release over the cube's top paints its points red.
    const auto ball2 = doc.add(sphereMesh(P(0, -40, 0), 5, 30, 40));
    doc.setSelection({ball2});
    run.typed("QuadRemesh");
    run.typed("PaintDensity");
    CHECK(run.prompt().brushDrag);
    run.typed("Radius=3");
    std::vector<ON_3dPoint> spot{P(0, -40, 5), P(0.5, -40, 4.97), P(1, -40, 4.9)};
    for (size_t i = 0; i < spot.size(); ++i) {
        run.setCursorRay(ON_Line(spot[i] + ON_3dVector(0, 0, 50), spot[i]), {});
        run.input(dragInput(i == 0 ? 0 : i + 1 == spot.size() ? 2 : 1));
    }
    run.input(dn::Input::enter());  // back to the options
    CHECK(run.active() && run.promptLine().find("DensityPaint=Yes") != std::string::npos);
    run.typed("TargetQuadCount=400");
    run.typed("Output=Mesh");
    run.input(dn::Input::enter());
    CHECK(!run.active());
    const auto* painted = ON_Mesh::Cast(geometryOf(doc, ball2));
    CHECK(painted && painted->HasVertexColors());
}

// Density paint: the painted side of a ball gets smaller quads.
TEST(remesh_retopo_density_paint)
{
    ON_Mesh ball = sphereMesh(P(0, 0, 0), 5, 40, 60);
    ball.m_C.SetCount(0);
    for (int i = 0; i < ball.m_V.Count(); ++i) ball.m_C.Append(ball.Vertex(i).z > 0 ? ON_Color(255, 0, 0) : ON_Color(255, 255, 255));
    dn::QuadRemeshSettings s;
    s.targetQuads = 600;
    s.adaptiveSize = 0;
    s.detectHardEdges = false;
    s.densityPaint = true;
    const auto r = dn::quadRemesh(ball, s);
    CHECK(r.ok);
    double up = 0, down = 0;
    int nu = 0, nd = 0;
    for (const auto& [a, b] : faceEdges(r.faces)) {
        const ON_3dPoint p = r.pts[size_t(a)], q = r.pts[size_t(b)];
        if (p.z > 1.5 && q.z > 1.5) up += p.DistanceTo(q), ++nu;
        if (p.z < -1.5 && q.z < -1.5) down += p.DistanceTo(q), ++nd;
    }
    std::printf("    density: painted %.3f, unpainted %.3f\n", up / nu, down / nd);
    CHECK(nu > 0 && nd > 0 && up / nu < 0.75 * (down / nd));
}

// QuadRemesh through its window (a stand-in here): OK runs it with the window's settings; Paint density... paints first and
// comes back to the window.
TEST(remesh_retopo_quad_remesh_window)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    int asked = 0;
    run.setQuadRemeshAsker([&](const dn::QuadRemeshSettings& start, long, std::function<void(const dn::QuadRemeshSettings&)>) {
        ++asked;
        dn::QuadRemeshSettings s = start;
        s.targetQuads = 300;
        s.outputSubD = false;
        s.paintRequested = asked == 1;
        return std::optional<dn::QuadRemeshSettings>(s);
    });
    const auto id = doc.add(sphereMesh(P(0, 0, 0), 5, 20, 30));
    doc.setSelection({id});
    run.typed("QuadRemesh");
    CHECK(run.active() && run.prompt().brushDrag);  // painting, asked for from the window
    run.input(dn::Input::enter());                  // back to the window, then OK
    CHECK(asked == 2);
    CHECK(!run.active() && said.find("Remeshed 1 object") != std::string::npos);
}

TEST(remesh_retopo_quad_remesh_grouped_subd_preview)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    auto subd = dn::subdFromMesh(*dn::meshBox(boxCorners(P(0, 0, 0), P(6, 6, 6)), 2, 2, 2), false);
    const auto id = doc.add(*subd);
    doc.setSelection({id});
    run.typed("Polygroups");
    run.input(dn::Input::enter());
    doc.setSelection({id});
    run.typed("GroupsToCreases");
    doc.setSelection({id});
    int previews = 0;
    run.setQuadRemeshAsker([&](const dn::QuadRemeshSettings& start, long, std::function<void(const dn::QuadRemeshSettings&)> changed) {
        dn::QuadRemeshSettings s = start;
        s.targetQuads = 300;
        changed(s);
        ++previews;
        return std::optional<dn::QuadRemeshSettings>(s);
    });
    run.typed("QuadRemesh");
    CHECK(previews == 1);
    CHECK(!run.active() && said.find("Remeshed 1 object") != std::string::npos);
}

// The user, 2026-11-18 (crash): Enter and typed words reaching the command line while QuadRemesh's window computed its
// preview (its progress bar lets events through) finished the command under itself; the window then returned into a
// deleted command, and the next QuadRemesh crashed. Input arriving while a command's own code runs is now dropped.
TEST(remesh_retopo_quad_remesh_input_during_preview)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    const auto id = doc.add(*dn::meshEllipsoid(ON_xy_plane, 5, 5, 5, 20, 30));
    doc.setSelection({id});
    bool inPreview = false;
    int fed = 0;
    // As the progress bar's processEvents: what the user typed meanwhile comes in.
    run.setProgress([&](const std::string&, double) {
        if (inPreview && fed < 3) {
            ++fed;
            CHECK(run.busy());
            run.typed("");                // Enter
            run.typed("-ShowSafeFrame");  // a word typed meanwhile
            run.input(dn::Input::enter());
            CHECK(run.active());          // still the same QuadRemesh, not finished under itself
        }
        return true;
    });
    int asked = 0;
    run.setQuadRemeshAsker([&](const dn::QuadRemeshSettings& start, long, std::function<void(const dn::QuadRemeshSettings&)> changed) {
        ++asked;
        dn::QuadRemeshSettings s = start;
        s.targetQuads = 200;
        inPreview = true;
        changed(s);
        inPreview = false;
        return std::optional<dn::QuadRemeshSettings>(s);
    });
    run.typed("QuadRemesh");
    CHECK(fed > 0);
    CHECK(!run.active() && !run.busy());
    // Enter again repeats it (where the crash came), and it runs as normal.
    doc.setSelection({id});
    fed = 0;
    run.typed("");
    CHECK(asked == 2);
    CHECK(!run.active());
    size_t remeshed = 0;
    for (size_t at = said.find("Remeshed 1 object"); at != std::string::npos; at = said.find("Remeshed 1 object", at + 1)) ++remeshed;
    CHECK(remeshed == 2);
    CHECK(doc.objects().size() == 3);
}

TEST(remesh_retopo_quad_remesh_grouped_subd_box)
{
    // As in the app: a SubDBox (smooth corners), Polygroups by angle, QuadRemesh KeepPolygroups without hard edges.
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    run.typed("SubDBox");
    run.typed("0,0,0");
    run.typed("6,6,0");
    run.typed("6");
    std::vector<dn::ObjectId> all;
    for (const auto& o : doc.objects()) all.push_back(o.id);
    doc.setSelection(all);
    run.typed("Polygroups");
    run.input(dn::Input::enter());
    doc.setSelection(all);
    run.typed("QuadRemesh");
    run.typed("TargetQuadCount=300");
    run.typed("DetectHardEdges=No");
    run.input(dn::Input::enter());
    CHECK(said.find("Remeshed 1 object") != std::string::npos);
}

// The borders of a smooth SubD's groups meet at round corners: the result still a closed manifold (a SubD).
TEST(remesh_retopo_subd_group_borders_round_corners)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    // The face counts are given, not taken from what other tests left remembered (59E: the full slice failed here).
    run.typed("SubDBox");
    run.typed("XFaces=2");
    run.typed("YFaces=2");
    run.typed("ZFaces=2");
    run.typed("0,0,0");
    run.typed("6,6,0");
    run.typed("6");
    const ON_SubD* s0 = nullptr;
    for (const auto& o : doc.objects()) s0 = ON_SubD::Cast(o.geometry.get());
    CHECK(s0 != nullptr);
    if (!s0) return;
    ON_SubD s(*s0);
    dn::setSubDPolygroups(s, dn::subdGroupsByAngle(s, 30));
    auto borders = dn::polygroupBorders(s);
    dn::QuadRemeshSettings qs;
    qs.targetQuads = 300;
    qs.detectHardEdges = false;
    qs.guides = borders;
    const auto r = dn::quadRemesh(dn::meshForRemesh(s), qs);
    CHECK(r.ok);
    std::map<std::pair<int, int>, int> uses, dir;
    for (const auto& f : r.faces)
        for (size_t a = 0; a < f.size(); ++a) {
            int x = f[a], y = f[(a + 1) % f.size()];
            ++dir[{x, y}];
            if (x > y) std::swap(x, y);
            ++uses[{x, y}];
        }
    int over = 0, same = 0, open = 0;
    for (const auto& [e, n] : uses) over += n > 2, open += n == 1;
    for (const auto& [e, n] : dir) same += n > 1;
    CHECK(borders.size() == 24);  // 12 cube edges, two control edges each
    CHECK(over == 0 && same == 0 && open == 0);
    std::string why;
    auto sd = dn::quadRemeshSubD(r, &why);
    CHECK(sd != nullptr);
}

// Merge of batch 18: VoxelRemesh's KeepMask carries the sculpt card's mask (docs/commands/sculpt.md) onto the result.
TEST(remesh_retopo_keep_mask)
{
    ON_Mesh ball = sphereMesh(P(0, 0, 0), 5, 30, 40);
    std::vector<float> mask(size_t(ball.VertexCount()), 0.f);
    for (int i = 0; i < ball.VertexCount(); ++i) mask[size_t(i)] = ball.Vertex(i).x > 1 ? 1.f : 0.f;
    CHECK(dn::setSculptMask(ball, mask));
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    const auto id = doc.add(ball);
    for (const char* out : {"Mesh", "SubD"}) {
        doc.setSelection({id});
        run.typed("VoxelRemesh");
        run.typed("Resolution=48");
        run.typed(std::string("Output=") + out);
        run.typed("DeleteInput=No");  // options are remembered from earlier runs
        run.typed("KeepMask=Yes");
        run.input(dn::Input::enter());
        CHECK(!run.active());
        CHECK(said.find("mask kept") != std::string::npos);
        const auto sel = doc.selected();
        CHECK(sel.size() == 1 && sel[0] != id);
        const ON_Geometry* g = sel.empty() ? nullptr : geometryOf(doc, sel[0]);
        CHECK(g != nullptr);
        if (!g) return;
        const auto m = dn::sculptMask(*g);
        const auto pts = dn::sculptMaskPoints(*g);
        CHECK(!m.empty() && m.size() == pts.size());
        int right = 0, wrong = 0;
        for (size_t k = 0; k < m.size() && k < pts.size(); ++k) {
            if (std::abs(pts[k].x - 1) < 0.6) continue;  // near the mask's edge either value will do
            ((pts[k].x > 1) == (m[k] > 0.5f) ? right : wrong) += 1;
        }
        CHECK(right > 50 && wrong == 0);
        said.clear();
    }
    // KeepMask=No: no mask on the result.
    doc.setSelection({id});
    run.typed("VoxelRemesh");
    run.typed("Resolution=48");
    run.typed("Output=Mesh");
    run.typed("KeepMask=No");
    run.input(dn::Input::enter());
    const auto sel = doc.selected();
    const ON_Geometry* g = sel.empty() ? nullptr : geometryOf(doc, sel[0]);
    CHECK(g && !dn::hasSculptMask(*g));
    CHECK(said.find("mask kept") == std::string::npos);
}

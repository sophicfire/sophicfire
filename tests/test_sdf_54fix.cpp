// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 54-FIX (docs/commands/batch54_plan.md, "54-FIX 完成"): Keep=Exact's kept flat faces meshed evenly next to the
// blend bands (no long fans), and the nearest point of a triangle of no area (shared by every TriangleTree user).
#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>
#include <string>

#include "core/FlatMeshRefine.h"
#include "core/Meshing.h"
#include "core/PointsFromObjects.h"
#include "core/Sdf.h"
#include "core/SdfExact.h"
#include "core/SdfRegion.h"
#include "core/VoxelField.h"
#include "testing.h"

namespace {

// The nearest point of segment ab.
ON_3dPoint segNearest54f(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b)
{
    const ON_3dVector ab = b - a;
    const double l2 = ab * ab;
    return l2 > 0 ? a + ab * std::clamp(((p - a) * ab) / l2, 0.0, 1.0) : a;
}

// The true distance to a triangle by brute force: its sides, and its inside sampled finely (enough for a reference that
// is never shorter than the truth by more than the sampling's spacing).
double triDistance54f(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c)
{
    double d = std::min({p.DistanceTo(segNearest54f(p, a, b)), p.DistanceTo(segNearest54f(p, b, c)), p.DistanceTo(segNearest54f(p, c, a))});
    const int n = 60;
    for (int i = 0; i <= n; ++i)
        for (int j = 0; j <= n - i; ++j) {
            const double u = double(i) / n, v = double(j) / n;
            d = std::min(d, p.DistanceTo(a + u * (b - a) + v * (c - a)));
        }
    return d;
}

// The formula as it was before this card (for the record: how often it went wrong).
ON_3dPoint closestOld54f(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c)
{
    const ON_3dVector ab = b - a, ac = c - a, ap = p - a;
    const double d1 = ab * ap, d2 = ac * ap;
    if (d1 <= 0 && d2 <= 0) return a;
    const ON_3dVector bp = p - b;
    const double d3 = ab * bp, d4 = ac * bp;
    if (d3 >= 0 && d4 <= d3) return b;
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + ab * (d1 / (d1 - d3));
    const ON_3dVector cp = p - c;
    const double d5 = ab * cp, d6 = ac * cp;
    if (d6 >= 0 && d5 <= d6) return c;
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + ac * (d2 / (d2 - d6));
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
    const double sum = va + vb + vc;
    if (!(sum > 0)) return a;
    return a + ab * (vb / sum) + ac * (vc / sum);
}

// Degenerate triangles like the ones a surface through grid nodes makes: corners in a line (float positions), two
// corners at one place, all three at one place.
std::vector<dn::Triangle3> degenerate54f(std::mt19937& rng, int count)
{
    std::uniform_real_distribution<double> u(-1, 1);
    std::vector<dn::Triangle3> out;
    for (int i = 0; i < count; ++i) {
        const ON_3dPoint a(u(rng), u(rng), u(rng));
        ON_3dVector d(u(rng), u(rng), u(rng));
        const int kind = i % 4;
        auto f = [](const ON_3dPoint& p) { return ON_3dPoint(float(p.x), float(p.y), float(p.z)); };
        if (kind == 0) out.push_back({f(a), f(a + 0.4 * d), f(a + 1.0 * d)});          // in a line, the middle one second
        else if (kind == 1) out.push_back({f(a + 0.3 * d), f(a), f(a + 0.9 * d)});    // in a line, mixed order
        else if (kind == 2) out.push_back({a, a, a + d});                              // two at one place
        else out.push_back({a, a, a});                                                 // one point
    }
    return out;
}

dn::SdfNode part54f(dn::SdfShape s, ON_3dVector size, ON_3dVector at = ON_3dVector(0, 0, 0))
{
    dn::SdfNode n;
    n.shape = s;
    n.size = size;
    n.xform = ON_Xform::TranslationTransformation(at);
    n.name = dn::sdfShapeName(s);
    return n;
}

int naked54f(const ON_Mesh& m)
{
    ON_Mesh c(m);
    c.CombineIdenticalVertices(true, true);
    const ON_MeshTopology& top = c.Topology();
    int n = 0;
    for (int e = 0; e < top.m_tope.Count(); ++e) n += top.m_tope[e].m_topf_count == 1;
    return n;
}

double volume54f(const ON_Mesh& m)
{
    double v = 0;
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& mf = m.m_F[f];
        const ON_3dVector a(m.Vertex(mf.vi[0])), b(m.Vertex(mf.vi[1])), c(m.Vertex(mf.vi[2]));
        v += ON_DotProduct(a, ON_CrossProduct(b, c)) / 6;
        if (mf.IsQuad()) v += ON_DotProduct(a, ON_CrossProduct(c, ON_3dVector(m.Vertex(mf.vi[3])))) / 6;
    }
    return v;
}

// Quality of the faces whose source passes `keep` (all: nullptr).
dn::TriangleQuality quality54f(const ON_Mesh& m, const std::vector<int>* source, const std::function<bool(int)>& keep)
{
    std::vector<ON_3dPoint> v;
    for (int i = 0; i < m.VertexCount(); ++i) v.push_back(m.Vertex(i));
    std::vector<std::array<int, 3>> t;
    for (int f = 0; f < m.FaceCount(); ++f)
        if (!source || keep((*source)[size_t(f)])) t.push_back({m.m_F[f].vi[0], m.m_F[f].vi[1], m.m_F[f].vi[2]});
    return dn::triangleQuality(v, t);
}

// Triangles of the faces whose source passes `keep` with their smallest angle under `deg`.
int under54f(const ON_Mesh& m, const std::vector<int>& source, const std::function<bool(int)>& keep, double deg)
{
    int n = 0;
    for (int f = 0; f < m.FaceCount(); ++f) {
        if (!keep(source[size_t(f)])) continue;
        const std::vector<ON_3dPoint> v{m.Vertex(m.m_F[f].vi[0]), m.Vertex(m.m_F[f].vi[1]), m.Vertex(m.m_F[f].vi[2])};
        n += dn::triangleQuality(v, {{0, 1, 2}}).minAngle < deg;
    }
    return n;
}

void report54f(const char* what, const dn::SdfExactResult& r, const std::function<bool(int)>& flatPart)
{
    const auto all = quality54f(r.mesh, nullptr, nullptr);
    const auto kept = quality54f(r.mesh, &r.faceSource, flatPart);
    std::printf("  %-22s faces %6d | kept flat parts: %6d tris, min angle %5.2f, mean min angle %5.2f, under 10 deg %d | all: min %5.2f, mean min %5.2f | "
                "naked %d | %.2f s (even %.3f s, %d faces %d -> %d tris)\n",
                what, r.mesh.FaceCount(), kept.triangles, kept.minAngle, kept.meanMinAngle, under54f(r.mesh, r.faceSource, flatPart, 10), all.minAngle,
                all.meanMinAngle, naked54f(r.mesh), r.seconds, r.evenSeconds, r.evenFaces, r.evenBefore, r.evenAfter);
}

}  // namespace

// The nearest point of a triangle of no area lies on it: never nearer p than the triangle's true distance.
TEST(sdf_54fix_closest_on_degenerate_triangle)
{
    std::mt19937 rng(54);
    std::uniform_real_distribution<double> u(-2, 2);
    const auto tris = degenerate54f(rng, 400);
    int oldShort = 0, newShort = 0;
    double newWorst = 0, oldWorst = 0;
    for (const auto& T : tris)
        for (int k = 0; k < 10; ++k) {
            const ON_3dPoint p(u(rng), u(rng), u(rng));
            const double truth = triDistance54f(p, T[0], T[1], T[2]);
            const ON_3dPoint qn = dn::closestOnTriangle(p, T[0], T[1], T[2]);
            const ON_3dPoint qo = closestOld54f(p, T[0], T[1], T[2]);
            // On the triangle: the returned point's own distance to the triangle is (about) 0.
            const double offNew = triDistance54f(qn, T[0], T[1], T[2]);
            newWorst = std::max(newWorst, std::max(offNew, truth - p.DistanceTo(qn)));
            oldWorst = std::max(oldWorst, truth - p.DistanceTo(qo));
            newShort += p.DistanceTo(qn) < truth - 1e-6 || offNew > 1e-6;
            oldShort += p.DistanceTo(qo) < truth - 1e-6;
            CHECK(std::abs(p.DistanceTo(qn) - truth) < 1e-6);
        }
    std::printf("  degenerate triangles: before %d of 4000 too near (worst %.3g short), now %d (worst %.3g)\n", oldShort, oldWorst, newShort,
                newWorst);
    CHECK(newShort == 0);
    // Ordinary triangles: the same answers as before.
    double same = 0;
    for (int i = 0; i < 2000; ++i) {
        const ON_3dPoint a(u(rng), u(rng), u(rng)), b(u(rng), u(rng), u(rng)), c(u(rng), u(rng), u(rng)), p(u(rng), u(rng), u(rng));
        same = std::max(same, dn::closestOnTriangle(p, a, b, c).DistanceTo(closestOld54f(p, a, b, c)));
    }
    std::printf("  ordinary triangles: largest change %.3g\n", same);
    CHECK(same < 1e-9);
}

// TriangleTree::nearest over a mesh with degenerate triangles among ordinary ones: never shorter than brute force.
TEST(sdf_54fix_triangle_tree_nearest_with_slivers)
{
    std::mt19937 rng(7);
    std::uniform_real_distribution<double> u(-1, 1);
    std::vector<dn::Triangle3> tris = degenerate54f(rng, 200);
    for (int i = 0; i < 200; ++i) {
        const ON_3dPoint a(u(rng), u(rng), u(rng));
        tris.push_back({a, a + ON_3dVector(0.2 * u(rng), 0.2 * u(rng), 0.2), a + ON_3dVector(0.2, 0.2 * u(rng), 0.2 * u(rng))});
    }
    const dn::TriangleTree tree(tris);
    std::uniform_real_distribution<double> w(-3, 3);
    double worst = 0;
    for (int i = 0; i < 300; ++i) {
        const ON_3dPoint p(w(rng), w(rng), w(rng));
        double truth = 1e300;
        for (const auto& T : tris) {
            // Degenerate: its sides (exact); ordinary: the formula, which is right there.
            const bool flat = ON_CrossProduct(T[1] - T[0], T[2] - T[0]).Length() < 1e-6;
            truth = std::min(truth, flat ? std::min({p.DistanceTo(segNearest54f(p, T[0], T[1])), p.DistanceTo(segNearest54f(p, T[1], T[2])),
                                                     p.DistanceTo(segNearest54f(p, T[2], T[0]))})
                                         : p.DistanceTo(closestOld54f(p, T[0], T[1], T[2])));
        }
        const auto n = tree.nearest(p);
        worst = std::max(worst, std::abs(n.distance - truth));
    }
    std::printf("  tree nearest against brute force: worst %.3g\n", worst);
    CHECK(worst < 1e-6);
}

// The card's box and ball, blended: the box's flat faces round the band come out even, the mesh closed, the box's points
// on its planes, the volume as it was.
TEST(sdf_54fix_box_ball_even_flat)
{
    dn::SdfTree t;
    t.root.children.push_back(part54f(dn::SdfShape::Box, ON_3dVector(20, 20, 20)));
    dn::SdfNode b = part54f(dn::SdfShape::Sphere, ON_3dVector(8, 8, 8), ON_3dVector(0, 0, 12));
    b.blend = 2;
    t.root.children.push_back(b);
    dn::SdfExactSettings off;
    off.evenFlat = false;
    const auto r0 = dn::sdfExactMesh(t, off);
    const auto r1 = dn::sdfExactMesh(t);
    auto box = [](int s) { return s == 0; };
    report54f("box+ball before", r0, box);
    report54f("box+ball after", r1, box);
    CHECK(r1.ok() && r1.nakedEdges == 0 && naked54f(r1.mesh) == 0);
    CHECK(r1.evenFaces >= 1);
    double offBox = 0;
    for (int fi = 0; fi < r1.mesh.FaceCount(); ++fi)
        if (r1.faceSource[size_t(fi)] == 0)
            for (int k = 0; k < 3; ++k) {
                const ON_3dPoint p = r1.mesh.Vertex(r1.mesh.m_F[fi].vi[k]);
                offBox = std::max(offBox, std::min({std::abs(std::abs(p.x) - 10), std::abs(std::abs(p.y) - 10), std::abs(std::abs(p.z) - 10)}));
            }
    std::printf("  off the box planes %.3g; volume before %.4f after %.4f\n", offBox, volume54f(r0.mesh), volume54f(r1.mesh));
    CHECK(offBox < 1e-9);
    CHECK(std::abs(volume54f(r1.mesh) - volume54f(r0.mesh)) < 1e-6 * std::abs(volume54f(r0.mesh)));
    const auto q0 = quality54f(r0.mesh, &r0.faceSource, box), q1 = quality54f(r1.mesh, &r1.faceSource, box);
    CHECK(q1.meanMinAngle > q0.meanMinAngle + 10);
    CHECK(q1.meanMinAngle > 35);
    CHECK(q1.minAngle >= q0.minAngle);
}

// A flat ring blended onto a box's top (SDFRegion Replace): the box's top round the handle even, closed.
TEST(sdf_54fix_box_handle_even_flat)
{
    std::unique_ptr<ON_Brep> box(ON_BrepBox(std::array<ON_3dPoint, 8>{ON_3dPoint(0, 0, 0), ON_3dPoint(40, 0, 0), ON_3dPoint(40, 40, 0),
                                                                     ON_3dPoint(0, 40, 0), ON_3dPoint(0, 0, 10), ON_3dPoint(40, 0, 10),
                                                                     ON_3dPoint(40, 40, 10), ON_3dPoint(0, 40, 10)}
                                               .data()));
    dn::SdfObject ring;
    dn::SdfNode n;
    n.shape = dn::SdfShape::Torus;
    n.size = ON_3dVector(7, 2.1, 0);
    ring.tree.root.children.push_back(n);
    ring.toWorld = ON_Xform::TranslationTransformation(ON_3dVector(20, 20, 13));
    dn::SdfRegionSettings s;
    s.mode = "Replace";
    s.blend = 1.5;
    s.maxDepth = 8;
    s.resolution = 96;
    setenv("DN_SDFEXACT_NO_EVEN", "1", 1);
    const auto a = std::chrono::steady_clock::now();
    const auto r0 = dn::sdfRegionApply(*box, ring, nullptr, s);
    const double s0 = std::chrono::duration<double>(std::chrono::steady_clock::now() - a).count();
    unsetenv("DN_SDFEXACT_NO_EVEN");
    const auto b = std::chrono::steady_clock::now();
    const auto r1 = dn::sdfRegionApply(*box, ring, nullptr, s);
    const double s1 = std::chrono::duration<double>(std::chrono::steady_clock::now() - b).count();
    const auto* m0 = r0.geometry ? ON_Mesh::Cast(r0.geometry.get()) : nullptr;
    const auto* m1 = r1.geometry ? ON_Mesh::Cast(r1.geometry.get()) : nullptr;
    CHECK(m0 && m1);
    if (!m0 || !m1) return;
    // The box's faces: triangles with all three points on the box's planes and on its top (z = 10) or sides.
    auto onBox = [](const ON_Mesh& m) {
        std::vector<int> src(size_t(m.FaceCount()), -1);
        for (int f = 0; f < m.FaceCount(); ++f) {
            bool all = true;
            for (int k = 0; k < 3; ++k) {
                const ON_3dPoint p = m.Vertex(m.m_F[f].vi[k]);
                all = all && (std::abs(p.z - 10) < 1e-9 || std::abs(p.z) < 1e-9 || std::abs(p.x) < 1e-9 || std::abs(p.x - 40) < 1e-9 ||
                              std::abs(p.y) < 1e-9 || std::abs(p.y - 40) < 1e-9);
            }
            src[size_t(f)] = all ? 0 : -1;
        }
        return src;
    };
    const auto src0 = onBox(*m0), src1 = onBox(*m1);
    auto flat = [](int s) { return s == 0; };
    const auto q0 = quality54f(*m0, &src0, flat), q1 = quality54f(*m1, &src1, flat);
    const auto a0 = dn::triangleQuality(*m0), a1 = dn::triangleQuality(*m1);
    std::printf("  box+handle before: faces %d | box faces %d, min angle %.2f, mean min angle %.2f, under 10 deg %d | all: min %.2f mean min %.2f | naked %d | %.2f s\n",
                m0->FaceCount(), q0.triangles, q0.minAngle, q0.meanMinAngle, under54f(*m0, src0, flat, 10), a0.minAngle, a0.meanMinAngle, naked54f(*m0), s0);
    std::printf("  box+handle after:  faces %d | box faces %d, min angle %.2f, mean min angle %.2f, under 10 deg %d | all: min %.2f mean min %.2f | naked %d | %.2f s\n",
                m1->FaceCount(), q1.triangles, q1.minAngle, q1.meanMinAngle, under54f(*m1, src1, flat, 10), a1.minAngle, a1.meanMinAngle, naked54f(*m1), s1);
    std::printf("  volume before %.4f after %.4f\n", volume54f(*m0), volume54f(*m1));
    CHECK(naked54f(*m1) == 0);
    CHECK(std::abs(volume54f(*m1) - volume54f(*m0)) < 1e-6 * std::abs(volume54f(*m0)));
    CHECK(q1.meanMinAngle > q0.meanMinAngle + 10);
    CHECK(q1.minAngle >= q0.minAngle);
}

// The 60-part row (30 boxes, each with a ball blended on): quality and time before and after.
TEST(sdf_54fix_many_parts_even_flat)
{
    dn::SdfTree t;
    for (int i = 0; i < 6; ++i)
        for (int j = 0; j < 5; ++j) {
            t.root.children.push_back(part54f(dn::SdfShape::Box, ON_3dVector(8, 8, 8), ON_3dVector(i * 12.0, j * 12.0, 0)));
            dn::SdfNode s = part54f(dn::SdfShape::Sphere, ON_3dVector(3, 3, 3), ON_3dVector(i * 12.0, j * 12.0, 4));
            s.blend = 1;
            t.root.children.push_back(s);
        }
    t.resolution = 256;
    dn::SdfExactSettings off;
    off.evenFlat = false;
    const auto r0 = dn::sdfExactMesh(t, off);
    const auto r1 = dn::sdfExactMesh(t);
    auto boxes = [](int s) { return s >= 0 && s % 2 == 0; };
    report54f("60 parts before", r0, boxes);
    report54f("60 parts after", r1, boxes);
    CHECK(r1.ok() && r1.nakedEdges == 0 && naked54f(r1.mesh) == 0);
    CHECK(r1.evenFaces >= 30);
    CHECK(std::abs(volume54f(r1.mesh) - volume54f(r0.mesh)) < 1e-6 * std::abs(volume54f(r0.mesh)));
    const auto q0 = quality54f(r0.mesh, &r0.faceSource, boxes), q1 = quality54f(r1.mesh, &r1.faceSource, boxes);
    CHECK(q1.meanMinAngle > q0.meanMinAngle + 10);
    CHECK(r1.evenSeconds < 0.5 * r1.seconds + 0.2);
}


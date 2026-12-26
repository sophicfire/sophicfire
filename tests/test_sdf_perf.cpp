// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Roadmap 15, item 2 (long commands): what adding a part to an SDF object costs as the object grows, and that working
// out only the parts near a point gives the very same numbers and the very same mesh as every part everywhere.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>

#include "core/Sdf.h"
#include "testing.h"

namespace {
double seconds(const std::chrono::steady_clock::time_point& t0) { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); }

// The scene measured since batch 56: spheres of radius 5 on a grid 8 apart, blend 3.
dn::SdfTree spheres(int n)
{
    dn::SdfTree t;
    for (int k = 0; k < n; ++k) {
        dn::SdfNode p = dn::sdfDefaultPart(dn::SdfShape::Sphere, 5, &t);
        p.xform = ON_Xform::TranslationTransformation(ON_3dVector((k % 10) * 8.0, (k / 10) * 8.0, 0));
        p.blend = 3;
        t.root.children.push_back(p);
    }
    return t;
}

struct Rand {
    std::mt19937 g;
    explicit Rand(unsigned seed) : g(seed) {}
    double in(double a, double b) { return std::uniform_real_distribution<double>(a, b)(g); }
    int upTo(int n) { return std::uniform_int_distribution<int>(0, n - 1)(g); }
};

ON_Xform placed(Rand& r, double spread, double scale)
{
    ON_3dVector axis(r.in(-1, 1), r.in(-1, 1), r.in(-1, 1));
    if (!axis.Unitize()) axis = ON_3dVector::ZAxis;
    ON_Xform rot, sc = ON_Xform::DiagonalTransformation(scale);
    rot.Rotation(r.in(0, 6.28), axis, ON_3dPoint::Origin);
    return ON_Xform::TranslationTransformation(ON_3dVector(r.in(0, spread), r.in(0, spread), r.in(0, spread * 0.3))) * rot * sc;
}

// Parts of every plain shape, turned, scaled evenly, joined by all three seams with round blends and none, some with
// Round / Shell / Mirror, one a group of two. `odd`: at that place one part of a kind the near-parts rule does not take
// (0 none; 1 a chamfer seam, 2 a push, 3 a twist, 4 noise, 5 an uneven scale, 6 a repeat, 7 stairs, 8 an emboss).
dn::SdfTree mixed(unsigned seed, int count, int oddAt = -1, int odd = 0)
{
    Rand r(seed);
    dn::SdfTree t;
    const dn::SdfShape shapes[] = {dn::SdfShape::Sphere, dn::SdfShape::Box, dn::SdfShape::Cylinder, dn::SdfShape::Capsule,
                                   dn::SdfShape::Cone, dn::SdfShape::Torus, dn::SdfShape::Extrude, dn::SdfShape::Revolve};
    for (int k = 0; k < count; ++k) {
        dn::SdfNode p = dn::sdfDefaultPart(shapes[r.upTo(8)], r.in(3, 7), &t);
        if (p.shape == dn::SdfShape::Extrude)
            p.loops = {{ON_2dPoint(-3, -2), ON_2dPoint(3, -2), ON_2dPoint(4, 1), ON_2dPoint(0, 3), ON_2dPoint(-4, 1)}, {ON_2dPoint(-1, -1), ON_2dPoint(1, -1), ON_2dPoint(0, 1)}};
        if (p.shape == dn::SdfShape::Revolve) p.loops = {{ON_2dPoint(0, -3), ON_2dPoint(3, -3), ON_2dPoint(4, 0), ON_2dPoint(2, 3), ON_2dPoint(0, 3)}};
        if (p.shape == dn::SdfShape::Box || p.shape == dn::SdfShape::Cylinder) p.rounding = r.upTo(2) ? 0.0 : 0.6;
        p.xform = placed(r, 70, r.in(0.6, 1.6));
        const int seam = r.upTo(10);
        p.op = seam < 7 ? dn::SdfOp::Union : seam < 9 ? dn::SdfOp::Subtract : dn::SdfOp::Intersect;
        if (p.op == dn::SdfOp::Intersect) {
            // A cut that keeps most of the object: a large box round the middle.
            p.shape = dn::SdfShape::Box, p.size = ON_3dVector(120, 120, 60), p.rounding = 0;
            p.xform = ON_Xform::TranslationTransformation(ON_3dVector(35 + r.in(-8, 8), 35 + r.in(-8, 8), 10));
        }
        p.blend = r.upTo(3) ? r.in(0.5, 3) : 0.0;
        const int mod = r.upTo(8);
        if (mod == 0) p.mods.push_back({dn::SdfModKind::Round, 0.4, 1, 2, 0});
        if (mod == 1) p.mods.push_back({dn::SdfModKind::Shell, 0.5, 1, 2, 0});
        if (mod == 2) p.mods.push_back({dn::SdfModKind::Mirror, 0, 1, 2, r.upTo(3)});
        if (k == oddAt) {
            p.op = dn::SdfOp::Union, p.blend = 1.5;
            if (odd == 1) p.blendStyle = dn::SdfBlendStyle::Chamfer;
            if (odd == 2) p.op = dn::SdfOp::Push;
            if (odd == 3) p.mods.push_back({dn::SdfModKind::Twist, 20, 1, 2, 0});
            if (odd == 4) p.mods.push_back({dn::SdfModKind::Noise, 0.3, 2, 2, 0});
            if (odd == 5) p.xform = p.xform * ON_Xform::DiagonalTransformation(1, 2, 0.5);
            if (odd == 6) p.mods.push_back({dn::SdfModKind::Repeat, 9, 1, 3, 0});
            if (odd == 7) p.blendStyle = dn::SdfBlendStyle::Stairs;
            if (odd == 8) p.op = dn::SdfOp::Emboss;
        }
        if (k == count / 2) {
            dn::SdfNode g;
            g.shape = dn::SdfShape::Group;
            g.name = "Pair";
            g.xform = placed(r, 60, 1.2);
            dn::SdfNode a = dn::sdfDefaultPart(dn::SdfShape::Box, 5, &t), b = dn::sdfDefaultPart(dn::SdfShape::Sphere, 4, &t);
            b.xform = ON_Xform::TranslationTransformation(ON_3dVector(3, 0, 0));
            b.op = dn::SdfOp::Subtract, b.blend = 1;
            g.children = {a, b};
            g.blend = 2;
            t.root.children.push_back(g);
        }
        t.root.children.push_back(p);
    }
    return t;
}

std::vector<ON_3dPoint> cloud(unsigned seed, const ON_BoundingBox& box, int n)
{
    Rand r(seed);
    std::vector<ON_3dPoint> pts;
    for (int i = 0; i < n; ++i) pts.emplace_back(r.in(box.m_min.x, box.m_max.x), r.in(box.m_min.y, box.m_max.y), r.in(box.m_min.z, box.m_max.z));
    return pts;
}

// Bit for bit: points, normals and faces.
bool sameMesh(const ON_Mesh& a, const ON_Mesh& b)
{
    if (a.VertexCount() != b.VertexCount() || a.FaceCount() != b.FaceCount() || a.m_N.Count() != b.m_N.Count()) return false;
    for (int i = 0; i < a.VertexCount(); ++i) {
        const ON_3dPoint p = a.Vertex(i), q = b.Vertex(i);
        if (std::memcmp(&p, &q, sizeof p) != 0) return false;
    }
    if (a.m_N.Count() > 0 && std::memcmp(a.m_N.Array(), b.m_N.Array(), size_t(a.m_N.Count()) * sizeof(ON_3fVector)) != 0) return false;
    return a.FaceCount() == 0 || std::memcmp(a.m_F.Array(), b.m_F.Array(), size_t(a.FaceCount()) * sizeof(ON_MeshFace)) == 0;
}

struct Restore {
    ~Restore() { dn::sdfSetNearParts(true); }
};
}  // namespace

TEST(sdf_perf_1_near_parts_same_numbers)
{
    Restore restore;
    // Every plain shape and seam: the numbers at 30,000 points are the same as point by point, and far fewer parts
    // are worked out.
    for (unsigned seed : {1u, 2u, 3u}) {
        const dn::SdfTree t = mixed(seed, 80);
        ON_BoundingBox box = dn::sdfBounds(t);
        CHECK(box.IsValid());
        const std::vector<ON_3dPoint> pts = cloud(seed + 10, box, 30000);
        double per = 0;
        const std::vector<double> d = dn::sdfDistances(t, pts, &per);
        int differ = 0, inside = 0;
        for (size_t i = 0; i < pts.size(); ++i) {
            const double one = dn::sdfDistance(t, pts[i]);
            if (std::memcmp(&one, &d[i], sizeof one) != 0) ++differ;
            if (one < 0) ++inside;
        }
        std::printf("    seed %u: 81 parts, %.1f worked out a block; %d of %zu points inside; %d numbers differ\n", seed, per, inside, pts.size(), differ);
        CHECK(differ == 0);
        CHECK(per < 30);
        CHECK(inside > 300 && inside < 29000);
    }
    // A part of a kind the rule does not take: the parts before it are still left out where they do not reach, the
    // parts after it never, and the numbers stay the same.
    for (int odd = 1; odd <= 8; ++odd) {
        const dn::SdfTree early = mixed(7, 80, 3, odd), late = mixed(7, 80, 70, odd);
        const std::vector<ON_3dPoint> pts = cloud(40 + unsigned(odd), dn::sdfBounds(late), 8000);
        double perEarly = 0, perLate = 0;
        const std::vector<double> a = dn::sdfDistances(early, pts, &perEarly), b = dn::sdfDistances(late, pts, &perLate);
        int differ = 0;
        for (size_t i = 0; i < pts.size(); ++i) {
            const double one = dn::sdfDistance(early, pts[i]), two = dn::sdfDistance(late, pts[i]);
            if (std::memcmp(&one, &a[i], sizeof one) != 0 || std::memcmp(&two, &b[i], sizeof two) != 0) ++differ;
        }
        std::printf("    odd part %d: placed 4th, %.1f parts a block; placed 71st, %.1f; %d numbers differ\n", odd, perEarly, perLate, differ);
        CHECK(differ == 0);
        CHECK(perEarly > 75);  // nothing after it can be left out
        CHECK(perLate < 45);
    }
    // Few parts, a root that is turned, a root with a fold: every part everywhere, as before.
    {
        dn::SdfTree few = mixed(5, 3);
        double per = 0;
        dn::sdfDistances(few, cloud(1, dn::sdfBounds(few), 100), &per);
        CHECK(per == 4);
        dn::SdfTree turned = mixed(5, 40);
        turned.root.xform = ON_Xform::TranslationTransformation(ON_3dVector(1, 0, 0));
        const std::vector<ON_3dPoint> pts = cloud(2, dn::sdfBounds(turned), 3000);
        const std::vector<double> d = dn::sdfDistances(turned, pts, &per);
        CHECK(per == 41);
        int differ = 0;
        for (size_t i = 0; i < pts.size(); ++i) differ += d[i] == dn::sdfDistance(turned, pts[i]) ? 0 : 1;
        CHECK(differ == 0);
    }
}

TEST(sdf_perf_2_near_parts_same_mesh)
{
    Restore restore;
    struct Case {
        const char* name;
        dn::SdfTree tree;
    };
    std::vector<Case> cases;
    cases.push_back({"40 spheres", spheres(40)});
    cases.push_back({"81 mixed parts", mixed(1, 80)});
    cases.push_back({"81 mixed parts, a chamfer seam 41st", mixed(2, 80, 40, 1)});
    {
        // Sharp seams only (boxes and cylinders cut and joined): the sharpened edges too.
        dn::SdfTree t = mixed(3, 60);
        for (dn::SdfNode& p : t.root.children) p.blend = 0;
        cases.push_back({"61 mixed parts, sharp seams", t});
    }
    for (const Case& c : cases) {
        dn::sdfSetNearParts(false);
        auto t0 = std::chrono::steady_clock::now();
        const ON_Mesh all = dn::sdfObjectMesh(c.tree, ON_Xform::IdentityTransformation);
        const double allS = seconds(t0);
        const ON_Mesh allCoarse = dn::sdfObjectMesh(c.tree, ON_Xform::IdentityTransformation, true);
        dn::sdfSetNearParts(true);
        t0 = std::chrono::steady_clock::now();
        const ON_Mesh nearOnly = dn::sdfObjectMesh(c.tree, ON_Xform::IdentityTransformation);
        const double nearS = seconds(t0);
        const ON_Mesh nearCoarse = dn::sdfObjectMesh(c.tree, ON_Xform::IdentityTransformation, true);
        std::printf("    %s: %d faces, %.3f s with every part everywhere, %.3f s with the near parts only\n", c.name, all.FaceCount(), allS, nearS);
        CHECK(all.FaceCount() > 1000 && all.IsValid());
        CHECK(sameMesh(all, nearOnly));
        CHECK(sameMesh(allCoarse, nearCoarse));
    }
}

TEST(sdf_perf_3_object_mesh_by_parts)
{
    Restore restore;
    // What the object's mesh costs by the number of parts (printed; the time of adding the part that makes it this many).
    // DNURBS_SDF_PERF_LOOP=n: the largest case meshed n times more (for a profiler).
    const int loop = std::getenv("DNURBS_SDF_PERF_LOOP") ? std::atoi(std::getenv("DNURBS_SDF_PERF_LOOP")) : 0;
    double first = 0, last = 0;
    for (int n : {10, 40, 100, 300}) {
        const dn::SdfTree t = spheres(n);
        double s[2] = {0, 0}, coarse[2] = {0, 0};
        int faces = 0;
        for (int on = 0; on < 2; ++on) {
            dn::sdfSetNearParts(on == 1);
            if (on == 0 && n > 100 && !std::getenv("DNURBS_SDF_PERF_ALL")) continue;  // 300 parts with every part everywhere: ten seconds
            s[on] = 1e9;
            for (int run = 0; run < 2; ++run) {
                auto t0 = std::chrono::steady_clock::now();
                const ON_Mesh m = dn::sdfObjectMesh(t, ON_Xform::IdentityTransformation);
                s[on] = std::min(s[on], seconds(t0));
                faces = m.FaceCount();
                if (on == 1) CHECK(m.FaceCount() > 0 && m.IsValid() && m.IsClosed());
            }
            auto t0 = std::chrono::steady_clock::now();
            dn::sdfObjectMesh(t, ON_Xform::IdentityTransformation, true);
            coarse[on] = seconds(t0);
        }
        std::printf("    %3d parts (%d faces): every part everywhere %.3f s (while dragging %.3f s); near parts only %.3f s (%.3f s)\n", n, faces, s[0], coarse[0], s[1], coarse[1]);
        if (n == 10) first = s[1];
        if (n == 300) last = s[1];
        if (n == 300)
            for (int k = 0; k < loop; ++k) dn::sdfObjectMesh(t, ON_Xform::IdentityTransformation);
    }
    // Thirty times the parts and thirty times the surface: the time grows with the surface, not with parts x surface
    // (which would be 900 times).
    CHECK(last < first * 150);
}

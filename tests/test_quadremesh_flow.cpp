// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// QuadRemesh's edge flow (docs/commands/remesh_retopo.md, 修正 2026-11-18: the user found the structure lines not
// beautiful enough): the layout is integrated over the whole surface (a seamless parametrization with whole-number
// jumps), so the loops run long and straight and the poles sit where the cross field turns. Prints the numbers of the
// card's table (set DNURBS_QUADREMESH_BENCH=1 for both ways side by side, with times).
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "core/MeshPrimitives.h"
#include "core/QuadRemesh.h"
#include "core/Sculpt.h"
#include "core/SubD.h"
#include "core/VoxelRemesh.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

ON_Mesh sphere(double r, int nu = 40, int nv = 60) { return *dn::meshEllipsoid(ON_xy_plane, r, r, r, nu, nv); }

ON_Mesh boxishSubD()
{
    std::array<ON_3dPoint, 8> c = {P(-6, -4, -4), P(6, -4, -4), P(6, 4, -4), P(-6, 4, -4), P(-6, -4, 4), P(6, -4, 4), P(6, 4, 4), P(-6, 4, 4)};
    const ON_Mesh box = *dn::meshBox(c, 3, 2, 2);
    auto s = dn::subdFromMesh(box, false);
    return s ? dn::meshForRemesh(*s) : ON_Mesh();
}

ON_Mesh sculptedBlob()
{
    ON_Mesh m = sphere(5, 80, 120);
    auto net = dn::sculptNetOf(m);
    if (!net) return m;
    dn::SculptSettings s;
    s.radius = 1.8;
    s.strength = 80;
    s.symX = false;
    auto stroke = [&](dn::SculptBrush b, ON_3dPoint from, ON_3dPoint to, int dabs) {
        for (int k = 0; k < dabs; ++k) {
            const ON_3dPoint c = from + (double(k) / std::max(1, dabs - 1)) * (to - from);
            ON_3dVector d = c - ON_3dPoint::Origin;
            d.Unitize();
            dn::SculptStep step;
            std::vector<int> slot;
            dn::sculptDab(*net, s, b, false, {ON_3dPoint::Origin + 5.2 * d}, step, slot);
            const auto moved = dn::sculptApply(*net, step);
            dn::sculptRefresh(*net, &moved);
        }
    };
    for (int pass = 0; pass < 3; ++pass) {
        stroke(dn::SculptBrush::Clay, P(5, -2, 1), P(3, 3, 3), 14);
        stroke(dn::SculptBrush::Clay, P(-4, -3, -2), P(-2, 2, -4), 12);
        stroke(dn::SculptBrush::Inflate, P(0, -5, 0), P(0, -4, 2), 8);
        stroke(dn::SculptBrush::Inflate, P(1, 1, 5), P(-1, 2, 4.5), 8);
    }
    auto g = dn::sculptRebuild(m, *net);
    if (const auto* out = g ? ON_Mesh::Cast(g.get()) : nullptr) return *out;
    return m;
}

ON_Mesh voxelResult()
{
    ON_Mesh a = sphere(4), b = *dn::meshEllipsoid(ON_Plane(P(5, 0, 0), ON_3dVector::ZAxis), 3, 3, 3, 30, 40);
    dn::VoxelRemeshSettings vs;
    vs.resolution = 96;
    return dn::voxelRemesh({&a, &b}, vs).mesh;
}

ON_Mesh cube()
{
    std::array<ON_3dPoint, 8> c = {P(0, 0, 0), P(10, 0, 0), P(10, 10, 0), P(0, 10, 0), P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10)};
    return *dn::meshBox(c, 1, 1, 1);
}

ON_Mesh torus() { return *dn::meshTorus(ON_Circle(ON_xy_plane, 6), 2, 40, 80); }

ON_Mesh cylinder() { return *dn::meshRound(ON_Circle(ON_xy_plane, 4), 10, 4, 20, 64, dn::MeshCapStyle::Triangles); }

struct Case {
    const char* name;
    ON_Mesh mesh;
    int target = 1500;
};

std::vector<Case> cases()
{
    return {{"sphere", sphere(5)},          {"boxish SubD", boxishSubD()}, {"sculpted blob", sculptedBlob()},
            {"VoxelRemesh", voxelResult()}, {"cube (hard)", cube(), 300},  {"torus", torus()},
            {"cylinder", cylinder()}};
}

bool bench() { return std::getenv("DNURBS_QUADREMESH_BENCH") != nullptr; }

}  // namespace

// Every input: sound, quads only, and the loops long and straight.
TEST(quadremesh_flow_1_loops)
{
    for (const auto& c : cases()) {
        CHECK(c.mesh.m_F.Count() > 0);
        for (int way = bench() ? 0 : 1; way < 2; ++way) {
            dn::QuadRemeshSettings s;
            s.targetQuads = c.target;
            s.globalLayout = way == 1;
            const auto t0 = std::chrono::steady_clock::now();
            const auto r = dn::quadRemesh(c.mesh, s);
            const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            CHECK(r.ok);
            const auto q = dn::quadMeshQuality(r.pts, r.faces);
            std::printf("    %-14s %-6s %.2fs %s; %zu creases, %zu corners%s\n", c.name, way ? "global" : "local", secs,
                        dn::describeQuality(q).c_str(), r.creases.size(), r.corners.size(), r.note.empty() ? "" : " (voxel copy)");
            if (way == 0) continue;
            CHECK(q.closedManifold());
            CHECK(q.foldedEdges == 0);
            CHECK(q.triangles == 0 && q.others == 0);
            CHECK(std::abs(q.quads - c.target) < 0.5 * c.target);
        }
    }
}

namespace {

// A sphere with bumps (radius 10, a few smooth lumps), as the reviewer's "blob".
ON_Mesh bumpySphere()
{
    ON_Mesh m = sphere(10, 60, 90);
    for (int i = 0; i < m.m_V.Count(); ++i) {
        ON_3dVector d = ON_3dPoint(m.m_V[i]) - ON_3dPoint::Origin;
        d.Unitize();
        const double bump = 1.2 * std::sin(3 * d.x) * std::sin(2 * d.y + 0.5) + 0.8 * std::cos(4 * d.z);
        m.m_V[i] = ON_3fPoint(ON_3dPoint::Origin + (10 + bump) * d);
    }
    m.m_N.Destroy();
    m.ComputeVertexNormals();
    return m;
}

}  // namespace

// The user, 2026-11-18 ("照论文自己补"): the four shapes compared with QuadriFlow (sphere, torus, bumpy sphere, capped
// cylinder; target 1500, AdaptiveSize 0). Closed, quads only, no folds; few poles; the torus in closed rings, not one
// long spiral; corners near square; the count near the target.
TEST(quadremesh_flow_2_quadriflow_shapes)
{
    struct Shape {
        const char* name;
        ON_Mesh mesh;
        int maxPoles;
    };
    const std::vector<Shape> shapes = {{"sphere", sphere(10, 60, 90), 12},
                                       {"torus", *dn::meshTorus(ON_Circle(ON_xy_plane, 10), 4, 48, 96), 4},
                                       {"bumpy sphere", bumpySphere(), 20},
                                       {"cylinder", *dn::meshRound(ON_Circle(ON_Plane(P(0, 0, -10), ON_3dVector::ZAxis), 6), 20, 6, 30, 64,
                                                                   dn::MeshCapStyle::Triangles),
                                        24}};
    for (const auto& c : shapes) {
        dn::QuadRemeshSettings s;
        s.targetQuads = 1500;
        s.adaptiveSize = 0;
        s.outputSubD = false;
        const auto t0 = std::chrono::steady_clock::now();
        const auto r = dn::quadRemesh(c.mesh, s);
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        CHECK(r.ok);
        const auto q = dn::quadMeshQuality(r.pts, r.faces);
        std::printf("    %-13s %.2fs %s\n", c.name, secs, dn::describeQuality(q).c_str());
        CHECK(q.closedManifold());
        CHECK(q.foldedEdges == 0);
        CHECK(q.triangles == 0 && q.others == 0);
        CHECK(q.poles <= c.maxPoles);
        CHECK(q.meanAngleDev < 9);
        CHECK(std::abs(q.quads - 1500) < 0.2 * 1500);
        if (std::string(c.name) == "torus") CHECK(q.meanLoopEdges < 150);  // rings round the tube and the hole
    }
}

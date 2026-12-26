// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Reading a form in numbers (docs/commands/sculpt_ai.md, card SCULPT-AI-C): curvature at places and over a region,
// depth and normals along a direction.
#include <cmath>
#include <cstdio>
#include <string>

#include "core/SculptProbe.h"
#include "testing.h"

namespace {

bool near(double a, double b, double tol) { return std::abs(a - b) <= tol; }

// z = f(x, y) over [-half, half]^2 in n x n quads, facing up.
template <class F> ON_Mesh sheet(double half, int n, F f)
{
    ON_Mesh m;
    for (int j = 0; j <= n; ++j)
        for (int i = 0; i <= n; ++i) {
            const double x = -half + 2 * half * i / n, y = -half + 2 * half * j / n;
            m.SetVertex(m.VertexCount(), ON_3dPoint(x, y, f(x, y)));
        }
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            ON_MeshFace q;
            q.vi[0] = i + j * (n + 1), q.vi[1] = i + 1 + j * (n + 1), q.vi[2] = i + 1 + (j + 1) * (n + 1), q.vi[3] = i + (j + 1) * (n + 1);
            m.m_F.Append(q);
        }
    m.ComputeVertexNormals();
    return m;
}

// A ball of radius r, its points welded, facing out.
ON_Mesh ball(double r, int around, int rings)
{
    ON_Mesh m;
    m.SetVertex(0, ON_3dPoint(0, 0, -r));
    for (int j = 1; j < rings; ++j)
        for (int i = 0; i < around; ++i) {
            const double v = ON_PI * j / rings - ON_PI / 2, u = 2 * ON_PI * i / around;
            m.SetVertex(m.VertexCount(), ON_3dPoint(r * std::cos(v) * std::cos(u), r * std::cos(v) * std::sin(u), r * std::sin(v)));
        }
    const int top = m.VertexCount();
    m.SetVertex(top, ON_3dPoint(0, 0, r));
    auto at = [&](int j, int i) { return 1 + (j - 1) * around + (i % around); };
    auto face = [&](int a, int b, int c, int d) {
        ON_MeshFace f;
        f.vi[0] = a, f.vi[1] = b, f.vi[2] = c, f.vi[3] = d;
        m.m_F.Append(f);
    };
    for (int i = 0; i < around; ++i) {
        face(0, at(1, i + 1), at(1, i), at(1, i));
        for (int j = 1; j + 1 < rings; ++j) face(at(j, i), at(j, i + 1), at(j + 1, i + 1), at(j + 1, i));
        face(at(rings - 1, i), at(rings - 1, i + 1), top, top);
    }
    m.ComputeVertexNormals();
    return m;
}

}  // namespace

TEST(sculpt_probe_1_curvature_of_known_forms)
{
    // A ball: 1 / r both ways, convex.
    const ON_Mesh b = ball(10, 96, 48);
    const dn::CurvatureProbe pb(b);
    for (const ON_3dPoint& p : {ON_3dPoint(10, 0, 0), ON_3dPoint(0, 7.07, 7.07), ON_3dPoint(-6, -6, 5.3)}) {
        const dn::ProbeCurvature c = pb.at(p);
        std::printf("ball at %.1f,%.1f,%.1f: k1 %.4f k2 %.4f mean %.4f gauss %.5f %s (fitted radius %.2f)\n", p.x, p.y, p.z, c.k1, c.k2, c.mean, c.gauss, c.shape, c.radius);
        CHECK(c.ok && near(c.k1, 0.1, 0.006) && near(c.k2, 0.1, 0.006) && near(c.gauss, 0.01, 0.0012));
        CHECK(std::string(c.shape) == "convex");
        CHECK(c.distance < 0.5 && near(c.at.DistanceTo(ON_3dPoint::Origin), 10, 1e-9));
    }
    // A point off the surface is brought to it, and its distance said.
    const dn::ProbeCurvature off = pb.at(ON_3dPoint(15, 0, 0));
    CHECK(off.ok && near(off.distance, 5, 0.2));
    // The inside of a bowl: the same ball facing in.
    ON_Mesh bowl = b;
    bowl.Flip();
    const dn::ProbeCurvature in = dn::CurvatureProbe(bowl).at(ON_3dPoint(10, 0, 0));
    CHECK(in.ok && near(in.k1, -0.1, 0.006) && near(in.k2, -0.1, 0.006) && std::string(in.shape) == "concave");
    // Half a pipe of radius 5 along y: a ridge, 1 / 5 across and nothing along.
    const ON_Mesh pipe = sheet(4, 64, [](double x, double) { return std::sqrt(25 - x * x); });
    const dn::ProbeCurvature r = dn::CurvatureProbe(pipe).at(ON_3dPoint(0, 0, 5));
    std::printf("pipe: k1 %.4f k2 %.5f %s\n", r.k1, r.k2, r.shape);
    CHECK(r.ok && near(r.k1, 0.2, 0.01) && near(r.k2, 0, 0.002) && std::string(r.shape) == "ridge");
    // A gutter: the same turned over.
    const ON_Mesh gutter = sheet(4, 64, [](double x, double) { return -std::sqrt(25 - x * x); });
    const dn::ProbeCurvature g = dn::CurvatureProbe(gutter).at(ON_3dPoint(0, 0, -5));
    CHECK(g.ok && near(g.k2, -0.2, 0.01) && near(g.k1, 0, 0.002) && std::string(g.shape) == "valley");
    // A saddle z = (x^2 - y^2) / 20: +0.1 and -0.1 at its middle.
    const ON_Mesh saddle = sheet(4, 64, [](double x, double y) { return (x * x - y * y) / 20; });
    const dn::ProbeCurvature s = dn::CurvatureProbe(saddle).at(ON_3dPoint(0, 0, 0));
    std::printf("saddle: k1 %.4f k2 %.4f %s\n", s.k1, s.k2, s.shape);
    CHECK(s.ok && near(s.k1, 0.1, 0.005) && near(s.k2, -0.1, 0.005) && near(s.mean, 0, 0.003) && std::string(s.shape) == "saddle");
    // Flat.
    const dn::ProbeCurvature f = dn::CurvatureProbe(sheet(4, 32, [](double, double) { return 2.0; })).at(ON_3dPoint(1, 1, 2));
    CHECK(f.ok && near(f.k1, 0, 1e-9) && near(f.k2, 0, 1e-9) && std::string(f.shape) == "flat");
}

TEST(sculpt_probe_2_a_region)
{
    // A flat sheet with one round bump (a Gaussian, height 1, width 1.5): the region over it finds the top the sharpest
    // convex place, flat ground round it, a hollow ring where the bump meets the ground.
    const ON_Mesh m = sheet(10, 120, [](double x, double y) { return std::exp(-(x * x + y * y) / (2 * 1.5 * 1.5)); });
    const dn::CurvatureProbe p(m);
    const dn::ProbeRegion r = p.region(ON_3dPoint(0, 0, 0.5), 8);
    std::printf("region: %d points, mean %.4f .. %.4f (median %.5f); convex %.2f concave %.2f saddle %.2f flat %.2f; sharpest at %.2f,%.2f %s k1 %.3f\n", r.points,
                r.meanMin, r.meanMax, r.meanMedian, r.convex, r.concave, r.saddle, r.flat, r.sharpest.at.x, r.sharpest.at.y, r.sharpest.shape, r.sharpest.k1);
    CHECK(r.ok && r.points > 1000);
    CHECK(std::hypot(r.sharpest.at.x, r.sharpest.at.y) < 0.6 && std::string(r.sharpest.shape) == "convex");
    CHECK(near(r.meanMax, 1 / (1.5 * 1.5), 0.03));  // the top of exp(-r^2 / 2s^2): 1 / s^2 both ways
    CHECK(r.meanMin < -0.02);                        // the hollow ring
    CHECK(r.flat > 0.2 && r.convex > 0.02 && r.convex < 0.5);
    CHECK(near(r.convex + r.concave + r.saddle + r.flat, 1, 1e-9));
    CHECK(std::hypot(r.flattest.at.x, r.flattest.at.y) > 4);
    const dn::ProbeRegion none = p.region(ON_3dPoint(100, 0, 0), 2);
    CHECK(!none.ok && !none.why.empty());
}

TEST(sculpt_probe_3_depth_and_normals)
{
    // A sheet at z = 0 with a block 1 high over x, y in [-2, 2], seen from above: depth 0 on the block, 1 on the ground.
    const ON_Mesh m = sheet(10, 200, [](double x, double y) { return std::abs(x) <= 2 && std::abs(y) <= 2 ? 1.0 : 0.0; });
    const dn::ProbeView top = dn::probeView(m, ON_3dVector(0, 0, -1), 20);
    CHECK(top.ok && top.columns == 20 && top.rows == 20 && near(top.cell, 1, 1e-9));
    CHECK(top.filled == 400 && near(top.depthMax, 1, 1e-9));
    auto cellAt = [&](const dn::ProbeView& v, double x, double y) {  // the cell holding a model point of the Top view
        const int col = int((x - (-10)) / v.cell), row = int((10 - y) / v.cell);
        return size_t(row) * v.columns + col;
    };
    CHECK(near(top.depth[cellAt(top, 0.5, 0.5)], 0, 1e-9) && near(top.depth[cellAt(top, 6.5, 6.5)], 1, 1e-9));
    CHECK(near(top.depth[cellAt(top, -1.5, 1.5)], 0, 1e-9) && near(top.depth[cellAt(top, -6.5, 1.5)], 1, 1e-9));
    CHECK(near(top.normal[cellAt(top, 6.5, 6.5)].z, 1, 1e-9));
    CHECK(top.right.IsParallelTo(ON_3dVector::XAxis) == 1 && top.up.IsParallelTo(ON_3dVector::YAxis) == 1);
    CHECK(near(top.corner.x, -10, 1e-9) && near(top.corner.y, 10, 1e-9) && near(top.corner.z, 1, 1e-9));
    // Only a part: a square of side 6 round the block's corner.
    const ON_3dPoint c(2, 2, 0);
    const dn::ProbeView part = dn::probeView(m, ON_3dVector(0, 0, -1), 12, &c, 3);
    CHECK(part.ok && part.columns == 12 && part.rows == 12 && near(part.cell, 0.5, 1e-9));
    CHECK(near(part.depth[size_t(11) * 12 + 0], 0, 1e-9) && near(part.depth[size_t(0) * 12 + 11], 1, 1e-9));  // bottom-left on the block, top-right off it
    // From the front (looking along +y): 20 wide, 1 high; the block's front nearer than the sheet's edge by nothing
    // seen (the sheet's edge is the nearest thing), the block standing above it.
    const dn::ProbeView front = dn::probeView(m, ON_3dVector(0, 1, 0), 40);
    CHECK(front.ok && front.columns == 40 && front.rows == 2 && near(front.cell, 0.5, 1e-9));
    CHECK(front.up.IsParallelTo(ON_3dVector::ZAxis) == 1 && front.right.IsParallelTo(ON_3dVector::XAxis) == 1);
    CHECK(front.filled > 0 && near(front.depthMax, 8, 0.11));  // the block's front wall is 8 behind the sheet's front edge
    CHECK(!dn::probeView(m, ON_3dVector(0, 0, 0), 20).ok);
    // The mesh of an object that has none.
    std::string why;
    const ON_LineCurve line(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0));
    CHECK(dn::probeMesh(line, why).FaceCount() == 0 && !why.empty());
    why.clear();
    CHECK(dn::probeMesh(m, why).FaceCount() == m.FaceCount() && why.empty());
}

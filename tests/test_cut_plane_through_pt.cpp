// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// CutPlane and PlaneThroughPt (docs/commands/cut_plane_through_pt.md, section 5).
#include <array>
#include <cmath>
#include <memory>
#include <string>

#include "core/CommandRunner.h"
#include "core/PlaneTools.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

ON_BoundingBox cube()
{
    return ON_BoundingBox(P(0, 0, 0), P(10, 10, 10));
}

bool near(const ON_3dPoint& a, const ON_3dPoint& b, double e = 1e-9) { return a.DistanceTo(b) <= e; }

const ON_PlaneSurface* planeOf(const ON_Brep& b) { return ON_PlaneSurface::Cast(b.m_F[0].SurfaceOf()); }

// Every corner of `box` lies on the rectangle's plane's side within its extents (projected).
bool covers(const ON_Brep& b, const ON_BoundingBox& box)
{
    const ON_PlaneSurface* s = planeOf(b);
    if (!s) return false;
    ON_3dPoint c[8];
    box.GetCorners(c);
    for (const auto& p : c) {
        double u = 0, v = 0;
        s->m_plane.ClosestPointTo(p, &u, &v);
        if (!s->Extents(0).Includes(u) || !s->Extents(1).Includes(v)) return false;
    }
    return true;
}

}  // namespace

TEST(cut_plane_1_5)
{
    std::string why;
    // 1: Top view, a line along y = 5: a vertical plane at y = 5 over the cube and 5 % more each side.
    auto a = dn::cutPlane(cube(), P(-20, 5), P(20, 5), ON_xy_plane, why);
    CHECK(a && a->IsValid());
    if (a) {
        const ON_BoundingBox bb = a->BoundingBox();
        CHECK(near(bb.m_min, P(-0.5, 5, -0.5), 1e-9) && near(bb.m_max, P(10.5, 5, 10.5), 1e-9));
    }
    // 2: a short line: just as big.
    auto b = dn::cutPlane(cube(), P(0, 5), P(2, 5), ON_xy_plane, why);
    CHECK(b && near(b->BoundingBox().m_min, P(-0.5, 5, -0.5)) && near(b->BoundingBox().m_max, P(10.5, 5, 10.5)));
    // 3: a slanted line: along it, still covering the cube.
    auto c = dn::cutPlane(cube(), P(0, 0), P(10, 10), ON_xy_plane, why);
    CHECK(c && covers(*c, cube()));
    if (c) {
        ON_3dVector n = planeOf(*c)->m_plane.zaxis;
        CHECK(std::abs(n * ON_3dVector(1, 1, 0)) < 1e-9 && std::abs(n.z) < 1e-9);  // vertical, through the diagonal
    }
    // 4: Front view (its construction plane x, z; normal -y), a level line: a level plane.
    const ON_Plane front(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::ZAxis);
    auto d = dn::cutPlane(cube(), P(-20, 0, 5), P(20, 0, 5), front, why);
    CHECK(d && std::abs(std::abs(planeOf(*d)->m_plane.zaxis.z) - 1) < 1e-9 && covers(*d, cube()));
    // A line straight along the view's normal has no length in the view.
    CHECK(!dn::cutPlane(cube(), P(0, 0, 0), P(0, 0, 5), ON_xy_plane, why) && !why.empty());
    // 5: the command with nothing selected: said.
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    run.typed("CutPlane");
    run.input(dn::Input::enter());
    CHECK(said.find("Select the objects to cut first") != std::string::npos && doc.objects().empty());
    // And with a box selected: two clicks make the plane; Undo takes it away.
    const auto box = doc.add(*std::unique_ptr<ON_Brep>(ON_BrepBox(std::array<ON_3dPoint, 8>{P(0, 0), P(10, 0), P(10, 10), P(0, 10), P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10)}.data())));
    doc.setSelection({box});
    run.typed("CutPlane");
    run.input(dn::Input::picked(P(-20, 5)));
    run.input(dn::Input::picked(P(20, 5)));
    CHECK(doc.objects().size() == 2 && said.find("Cutting plane made.") != std::string::npos);
    run.typed("Undo");
    CHECK(doc.objects().size() == 1);
}

TEST(plane_through_pt_6_11)
{
    // 6: points on z = 2x + 1: through them, the normal along (-2, 0, 1).
    std::vector<ON_3dPoint> pts;
    for (int i = 0; i < 50; ++i) {
        const double x = (i * 37 % 50) / 5.0, y = (i * 11 % 50) / 7.0;
        pts.push_back(P(x, y, 2 * x + 1));
    }
    dn::PlaneFit f = dn::planeThroughPoints(pts, ON_3dVector::ZAxis);
    CHECK(f.brep && f.farthest < 1e-9 && f.count == 50);
    if (f.brep) {
        ON_3dVector n = planeOf(*f.brep)->m_plane.zaxis, want(-2, 0, 1);
        want.Unitize();
        CHECK(std::abs(n * want - 1) < 1e-9);  // facing up's side
    }
    // 7: with noise of up to 0.01: about 0.01 off at most, as reported.
    std::vector<ON_3dPoint> noisy = pts;
    for (size_t i = 0; i < noisy.size(); ++i) noisy[i].z += 0.01 * ((int(i) * 7919 % 21) - 10) / 10.0;
    dn::PlaneFit g = dn::planeThroughPoints(noisy, ON_3dVector::ZAxis);
    CHECK(g.brep && g.farthest > 0.003 && g.farthest < 0.012 && g.average > 0 && g.average < g.farthest);
    // 8: points spread 100 along x and 10 along y: the long side along x.
    std::vector<ON_3dPoint> strip;
    for (int i = 0; i <= 20; ++i)
        for (int j = 0; j <= 2; ++j) strip.push_back(P(5.0 * i, 5.0 * j));
    dn::PlaneFit h = dn::planeThroughPoints(strip, ON_3dVector::ZAxis);
    CHECK(h.brep && std::abs(std::abs(planeOf(*h.brep)->m_plane.xaxis.x) - 1) < 1e-9);
    CHECK(h.brep && std::abs(planeOf(*h.brep)->Extents(0).Length() - 100) < 1e-9 && std::abs(planeOf(*h.brep)->Extents(1).Length() - 10) < 1e-9);
    // 9: on a line, or two points: refused.
    CHECK(!dn::planeThroughPoints({P(0, 0), P(1, 1), P(2, 2)}, ON_3dVector::ZAxis).brep);
    CHECK(!dn::planeThroughPoints({P(0, 0), P(1, 1)}, ON_3dVector::ZAxis).brep);
    // 10, 11: the command from a point cloud, a curve's control points and a mesh's vertices; Undo.
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    ON_PointCloud cloud;
    for (int i = 0; i < 10; ++i) cloud.m_P.Append(P(i, i % 3, 5));
    ON_3dPointArray pl;
    for (const auto& p : {P(0, 10, 5), P(5, 12, 5), P(10, 10, 5)}) pl.Append(p);
    ON_Mesh mesh;
    mesh.m_V.Append(ON_3fPoint(0, -5, 5)), mesh.m_V.Append(ON_3fPoint(5, -5, 5)), mesh.m_V.Append(ON_3fPoint(5, -8, 5));
    mesh.SetTriangle(0, 0, 1, 2);
    const auto i1 = doc.add(cloud), i2 = doc.add(ON_PolylineCurve(pl)), i3 = doc.add(mesh);
    doc.setSelection({i1, i2, i3});
    run.typed("PlaneThroughPt");
    CHECK(said.find("Plane through 16 points: farthest 0 off it") != std::string::npos && doc.objects().size() == 4);
    const auto* made = ON_Brep::Cast(doc.objects().back().geometry.get());
    CHECK(made && std::abs(made->BoundingBox().m_min.z - 5) < 1e-9 && std::abs(made->BoundingBox().m_max.z - 5) < 1e-9);
    run.typed("Undo");
    CHECK(doc.objects().size() == 3);
}

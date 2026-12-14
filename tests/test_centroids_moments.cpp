// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// AreaCentroid, VolumeCentroid, AreaMoments, VolumeMoments (docs/commands/centroids_moments.md, section 5).
#include <cmath>
#include <memory>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Measure.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
bool near(double a, double b, double rel = 1e-6) { return std::abs(a - b) <= rel * std::max(1.0, std::abs(b)); }
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double tol = 1e-6) { return a.DistanceTo(b) <= tol; }
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said, window;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.setTextWindow([this](const std::string&, const std::string& t) { window = t; });
    }
    void runOn(const char* cmd, std::vector<dn::ObjectId> ids)
    {
        said.clear();
        window.clear();
        doc.setSelection(ids);
        run.typed(cmd);
    }
};
std::unique_ptr<ON_Brep> plane(double x0, double y0, double sx, double sy)
{
    auto* ps = new ON_PlaneSurface(ON_xy_plane);
    ps->SetExtents(0, ON_Interval(x0, x0 + sx), true);
    ps->SetExtents(1, ON_Interval(y0, y0 + sy), true);
    std::unique_ptr<ON_Brep> b(ON_Brep::New());
    ON_Surface* s = ps;
    b->Create(s);
    return b;
}
std::unique_ptr<ON_Brep> box(double sx, double sy, double sz)
{
    ON_3dPoint c[8] = {P(0, 0, 0), P(sx, 0, 0), P(sx, sy, 0), P(0, sy, 0), P(0, 0, sz), P(sx, 0, sz), P(sx, sy, sz), P(0, sy, sz)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
ON_Mesh meshBox(double sx, double sy, double sz)
{
    ON_Mesh m(6, 8, false, false);
    const ON_3dPoint c[8] = {P(0, 0, 0), P(sx, 0, 0), P(sx, sy, 0), P(0, sy, 0), P(0, 0, sz), P(sx, 0, sz), P(sx, sy, sz), P(0, sy, sz)};
    for (const auto& p : c) m.SetVertex(m.VertexCount(), p);
    const int f[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};  // outward
    for (const auto& q : f) m.SetQuad(m.FaceCount(), q[0], q[1], q[2], q[3]);
    return m;
}
}  // namespace

TEST(centroids_1_6)
{
    Session s;
    // 1: a 10 x 20 plane: its middle, a point put there and selected.
    const auto pl = s.doc.add(*plane(0, 0, 10, 20));
    const bool couldUndo = s.doc.canUndo();
    s.runOn("AreaCentroid", {pl});
    CHECK(has(s.said, "Area centroid = 5.000, 10.000, 0.000 (+/- "));
    CHECK(s.doc.selected().size() == 1);
    for (auto id : s.doc.selected()) CHECK(near(ON_Point::Cast(s.doc.find(id)->geometry.get())->point, P(5, 10, 0)));
    s.doc.undo();
    CHECK(s.doc.objects().size() == 1 && s.doc.canUndo() == couldUndo);

    // 2: a half ball's surface (open side down): its centroid half way up.
    ON_Arc quarter(ON_Circle(ON_Plane(P(0, 0, 0), ON_3dVector::XAxis, ON_3dVector::ZAxis), 5), ON_PI / 2);
    auto* rs = new ON_RevSurface();
    rs->m_curve = new ON_ArcCurve(quarter);
    rs->m_axis = ON_Line(P(0, 0, 0), P(0, 0, 1));
    std::unique_ptr<ON_Brep> dome(ON_BrepRevSurface(rs, false, false));
    const ON_3dPoint dc = dn::brepAreaProperties(*dome).centroid();
    CHECK(near(dc, P(0, 0, 2.5), 1e-7));

    // 3: a square with a hole off its middle: the centroid moves away from the hole.
    ON_3dPointArray pts;
    for (const auto& p : {P(0, 0), P(10, 0), P(10, 10), P(0, 10), P(0, 0)}) pts.Append(p);
    const auto outer = s.doc.add(ON_PolylineCurve(pts));
    const auto hole = s.doc.add(ON_ArcCurve(ON_Circle(P(7, 5), 2)));
    s.doc.setSelection({outer, hole});
    s.run.typed("PlanarSrf");
    dn::ObjectId face = 0;
    for (const auto& o : s.doc.objects())
        if (ON_Brep::Cast(o.geometry.get())) face = o.id;
    CHECK(face != 0);
    if (face) {
        const double a = 100 - 4 * ON_PI, x = (500 - 4 * ON_PI * 7) / a;
        const dn::MassProperties m = dn::brepAreaProperties(*ON_Brep::Cast(s.doc.find(face)->geometry.get()));
        CHECK(near(m.size, a, 1e-8) && near(m.centroid(), P(x, 5, 0), 1e-7));
    }

    // 4: a box (0,0,0)-(10,20,30): (5, 10, 15).
    const auto b = s.doc.add(*box(10, 20, 30));
    s.runOn("VolumeCentroid", {b});
    CHECK(has(s.said, "Volume centroid = 5.000, 10.000, 15.000"));
    // 5: a cone, base radius 5 at z = 0, height 12: a quarter of the way up.
    std::unique_ptr<ON_Brep> cone(ON_BrepCone(ON_Cone(ON_Plane(P(0, 0, 12), ON_3dVector::ZAxis), -12, 5), true));
    CHECK(cone && cone->IsSolid());
    if (cone) CHECK(near(dn::brepVolumeProperties(*cone).centroid(), P(0, 0, 3), 1e-7));
    // 6: an open polysurface: skipped and said.
    s.runOn("VolumeCentroid", {pl});
    CHECK(has(s.said, "1 object not closed, no volume measured."));

    // 11: two objects: two points, two lines, and the centroid of both.
    const auto p2 = s.doc.add(*plane(20, 0, 10, 20));
    s.runOn("AreaCentroid", {pl, p2});
    CHECK(has(s.said, "Area centroid 1 = 5.000, 10.000, 0.000") && has(s.said, "Area centroid 2 = 25.000, 10.000, 0.000"));
    CHECK(has(s.said, "Centroid of all = 15.000, 10.000, 0.000") && s.doc.selected().size() == 2);
}

TEST(moments_7_10)
{
    // 7: a 10 x 20 plane: about its centroid, the integral of y^2 = 10 * 20^3 / 12 and of x^2 = 20 * 10^3 / 12.
    const dn::MassProperties pm = dn::brepAreaProperties(*plane(0, 0, 10, 20));
    const dn::Inertia pi = dn::inertiaOf(pm);
    const double yy = 10 * 8000 / 12.0, xx = 20 * 1000 / 12.0;
    CHECK(near(pi.centroid[0], yy) && near(pi.centroid[1], xx) && near(pi.centroid[2], xx + yy));
    CHECK(near(pi.principal[0], xx + yy) && near(pi.principal[1], yy) && near(pi.principal[2], xx));
    CHECK(std::abs(std::abs(pi.axes[0].z) - 1) < 1e-9 && std::abs(std::abs(pi.axes[1].x) - 1) < 1e-9 && std::abs(std::abs(pi.axes[2].y) - 1) < 1e-9);

    // 8: a box 10 x 20 x 30: Ixx = V (20^2 + 30^2) / 12 and so on.
    const dn::MassProperties bm = dn::brepVolumeProperties(*box(10, 20, 30));
    const dn::Inertia bi = dn::inertiaOf(bm);
    const double V = 6000;
    CHECK(near(bm.size, V) && near(bi.centroid[0], V * 1300 / 12) && near(bi.centroid[1], V * 1000 / 12) && near(bi.centroid[2], V * 500 / 12));
    // About the world axes: moved by the centroid (5, 10, 15).
    CHECK(near(bi.world[0], V * 1300 / 12 + V * (100 + 225)));
    CHECK(near(bi.product[0], V * 5 * 10));

    // 9: a ball of radius 5: all three principal moments 2/5 V r^2.
    std::unique_ptr<ON_Brep> ball(ON_BrepSphere(ON_Sphere(P(1, 2, 3), 5)));
    const dn::MassProperties sm = dn::brepVolumeProperties(*ball);
    const dn::Inertia si = dn::inertiaOf(sm);
    const double sv = 4.0 / 3 * ON_PI * 125;
    CHECK(near(sm.size, sv, 1e-8) && near(sm.centroid(), P(1, 2, 3), 1e-8));
    for (double I : si.principal) CHECK(near(I, 0.4 * sv * 25, 1e-7));

    // 10: a mesh box: the same as the polysurface's.
    const ON_Mesh mb = meshBox(10, 20, 30);
    const dn::MassProperties mm = dn::meshVolumeProperties(mb);
    const dn::Inertia mi = dn::inertiaOf(mm);
    CHECK(near(mm.size, V) && near(mm.centroid(), P(5, 10, 15)));
    for (int i = 0; i < 3; ++i) CHECK(near(mi.centroid[i], bi.centroid[i]) && near(mi.world[i], bi.world[i]));
    const dn::MassProperties ma = dn::meshAreaProperties(mb), ba = dn::brepAreaProperties(*box(10, 20, 30));
    CHECK(near(ma.size, ba.size) && near(ma.centroid(), ba.centroid()));
    for (int i = 0; i < 3; ++i) CHECK(near(dn::inertiaOf(ma).centroid[i], dn::inertiaOf(ba).centroid[i]));

    // A circle (a closed planar curve): its area's moments, pi r^4 / 4 about a diameter.
    dn::MassProperties cm;
    CHECK(dn::curveAreaProperties(ON_ArcCurve(ON_Circle(P(3, 4), 2)), 0.001, cm));
    CHECK(near(cm.size, 4 * ON_PI, 1e-9) && near(cm.centroid(), P(3, 4, 0), 1e-9));
    CHECK(near(dn::inertiaOf(cm).centroid[0], ON_PI * 16 / 4, 1e-9));

    // The command: a window with the figures, nothing changed.
    Session s;
    const auto b = s.doc.add(*box(10, 20, 30));
    const bool couldUndo = s.doc.canUndo();
    s.runOn("VolumeMoments", {b});
    CHECK(has(s.said, "Moments of 1 object.") && has(s.window, "Volume = 6000.000") && has(s.window, "Centroid = 5.000, 10.000, 15.000"));
    CHECK(has(s.window, "Principal moments") && s.doc.objects().size() == 1 && s.doc.canUndo() == couldUndo);
    const auto b2 = s.doc.add(*box(10, 20, 30));
    s.runOn("AreaMoments", {b, b2});
    CHECK(has(s.said, "Moments of 2 objects.") && has(s.window, "All together"));
}

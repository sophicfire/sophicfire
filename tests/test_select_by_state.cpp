// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Selecting by shape state (docs/commands/select_by_state.md, section 5).
#include <cmath>
#include <memory>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    // The selection after running `cmd` (and any typed inputs) from nothing selected.
    size_t count(const char* cmd, std::initializer_list<const char*> in = {}, bool clear = true)
    {
        if (clear) doc.clearSelection();
        run.typed(cmd);
        for (const char* t : in) run.typed(t);
        return doc.selected().size();
    }
    bool selected(dn::ObjectId id) const { return doc.isSelected(id); }
};

ON_PolylineCurve polyline(std::initializer_list<ON_3dPoint> pts)
{
    ON_3dPointArray a;
    for (const auto& p : pts) a.Append(p);
    return ON_PolylineCurve(a);
}

std::unique_ptr<ON_Brep> brepOf(ON_Surface* s)
{
    std::unique_ptr<ON_Brep> b(ON_Brep::New());
    b->Create(s);
    return b;
}

std::unique_ptr<ON_Brep> square(double x0)
{
    auto* ps = new ON_PlaneSurface(ON_xy_plane);
    ps->SetExtents(0, ON_Interval(x0, x0 + 4), true);
    ps->SetExtents(1, ON_Interval(0, 4), true);
    return brepOf(ps);
}

// A wavy (lofted-looking) open surface.
std::unique_ptr<ON_Brep> wavy()
{
    auto* s = new ON_NurbsSurface(3, false, 4, 4, 5, 5);
    ON_MakeClampedUniformKnotVector(4, 5, s->m_knot[0], 1.0);
    ON_MakeClampedUniformKnotVector(4, 5, s->m_knot[1], 1.0);
    for (int i = 0; i < 5; ++i)
        for (int j = 0; j < 5; ++j) s->SetCV(i, j, P(20 + i, j, std::sin(i * 1.3) * std::cos(j)));
    return brepOf(s);
}

ON_Mesh cubeMesh(bool closed)
{
    ON_Mesh m;
    const ON_3dPoint v[8] = {P(0, 0, 0), P(1, 0, 0), P(1, 1, 0), P(0, 1, 0), P(0, 0, 1), P(1, 0, 1), P(1, 1, 1), P(0, 1, 1)};
    for (const auto& p : v) m.m_V.Append(ON_3fPoint(p));
    const int f[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
    for (int i = 0; i < (closed ? 6 : 1); ++i) {
        ON_MeshFace mf;
        for (int k = 0; k < 4; ++k) mf.vi[k] = f[i][k];
        m.m_F.Append(mf);
    }
    if (!closed) m.m_V.SetCount(8);
    m.ComputeVertexNormals();
    return m;
}
}  // namespace

TEST(sel_state_1_curves)
{
    Session s;
    const auto circle = s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 3)));
    const auto open = s.doc.add(polyline({P(0, 0), P(5, 0), P(5, 5)}));
    const auto closed = s.doc.add(polyline({P(10, 0), P(15, 0), P(15, 5), P(10, 0)}));
    std::vector<ON_3dPoint> pts = {P(0, 0, 0), P(1, 2, 3), P(2, -1, 0), P(3, 1, -2), P(4, 0, 1)};
    ON_NurbsCurve twisted;
    twisted.CreateClampedUniformNurbs(3, 4, 5, pts.data());
    const auto twist = s.doc.add(twisted);
    CHECK(s.count("SelClosedCrv") == 2 && s.selected(circle) && s.selected(closed));
    CHECK(s.count("SelOpenCrv") == 2 && s.selected(open) && s.selected(twist));
    CHECK(s.count("SelPlanarCrv") == 3 && !s.selected(twist));
    // 6: a hidden circle is passed over.
    s.doc.setState(circle, true, false);
    CHECK(s.count("SelClosedCrv") == 1 && s.selected(closed));
}

TEST(sel_state_2_short_curves)
{
    Session s;
    const auto a = s.doc.add(ON_LineCurve(P(0, 0), P(0.5, 0)));
    const auto b = s.doc.add(ON_LineCurve(P(0, 1), P(2, 1)));
    const auto c = s.doc.add(ON_LineCurve(P(0, 2), P(10, 2)));
    CHECK(s.count("SelShortCrv", {"3"}) == 2 && s.selected(a) && s.selected(b) && !s.selected(c));
    // Remembered: Enter takes 3 again. Two points measure the length (0.5 apart: nothing shorter but none).
    CHECK(s.count("SelShortCrv", {""}) == 2);
    CHECK(s.count("SelShortCrv", {"0,0,0", "1,0,0"}) == 1 && s.selected(a));
    // Typed with the command.
    s.doc.clearSelection();
    s.run.start("SelShortCrv", "0.1");
    CHECK(s.doc.selected().empty() && s.said.find("No curves that short found.") != std::string::npos);
}

TEST(sel_state_3_surfaces)
{
    Session s;
    std::unique_ptr<ON_Brep> ball(ON_BrepSphere(ON_Sphere(P(-20, 0), 3)));
    const auto sphere = s.doc.add(*ball);
    const auto open = s.doc.add(*wavy());
    const auto flat = s.doc.add(*square(0));
    const ON_PolylineCurve outer = polyline({P(10, 0), P(14, 0), P(14, 4), P(10, 4), P(10, 0)});
    const ON_ArcCurve hole(ON_Circle(P(12, 2), 1));
    auto holed = dn::planarSurfaces({&outer, &hole}, ON_3dVector::ZAxis, 0.001);
    CHECK(holed.breps.size() == 1);
    const auto withHole = s.doc.add(*holed.breps[0]);
    CHECK(s.count("SelClosedSrf") == 1 && s.selected(sphere));
    CHECK(s.count("SelOpenSrf") == 3 && !s.selected(sphere));
    CHECK(s.count("SelPlanarSrf") == 2 && s.selected(flat) && s.selected(withHole));
    CHECK(s.count("SelTrimmedSrf") == 1 && s.selected(withHole));
    CHECK(s.count("SelUntrimmedSrf") == 3 && s.selected(sphere) && s.selected(open) && s.selected(flat));
    // A box (every face flat) is a polysurface, not a planar surface.
    ON_3dPoint c[8] = {P(30, 0, 0), P(32, 0, 0), P(32, 2, 0), P(30, 2, 0), P(30, 0, 2), P(32, 0, 2), P(32, 2, 2), P(30, 2, 2)};
    std::unique_ptr<ON_Brep> box(ON_BrepBox(c));
    s.doc.add(*box);
    CHECK(s.count("SelPlanarSrf") == 2);
}

TEST(sel_state_4_polysurfaces)
{
    Session s;
    ON_3dPoint c[8] = {P(0, 0, 0), P(2, 0, 0), P(2, 2, 0), P(0, 2, 0), P(0, 0, 2), P(2, 0, 2), P(2, 2, 2), P(0, 2, 2)};
    std::unique_ptr<ON_Brep> box(ON_BrepBox(c));
    const auto whole = s.doc.add(*box);
    // The same box without its top face.
    ON_Brep topless(*box);
    for (int f = 0; f < topless.m_F.Count(); ++f) {
        ON_BoundingBox bb = topless.m_F[f].BoundingBox();
        if (std::abs(bb.m_min.z - 2) < 1e-9 && std::abs(bb.m_max.z - 2) < 1e-9) {
            topless.DeleteFace(topless.m_F[f], true);
            break;
        }
    }
    topless.Compact();
    ON_Xform move;
    move.Translation(10, 0, 0);
    topless.Transform(move);
    const auto open = s.doc.add(topless);
    CHECK(topless.m_F.Count() == 5);
    CHECK(s.count("SelClosedPolysrf") == 1 && s.selected(whole));
    CHECK(s.count("SelOpenPolysrf") == 1 && s.selected(open));
    // 8: adds to the selection: open surfaces then open polysurfaces.
    s.doc.add(*square(40));
    s.count("SelOpenSrf");
    CHECK(s.count("SelOpenPolysrf", {}, false) == 2);
}

TEST(sel_state_5_meshes)
{
    Session s;
    // 7: no meshes yet: nothing, and the selection stays.
    const auto line = s.doc.add(ON_LineCurve(P(0, 0), P(1, 0)));
    s.doc.setSelection({line});
    CHECK(s.count("SelOpenMesh", {}, false) == 1 && s.said.find("No open meshes found.") != std::string::npos);
    const auto closed = s.doc.add(cubeMesh(true));
    const auto open = s.doc.add(cubeMesh(false));
    CHECK(s.count("SelClosedMesh") == 1 && s.selected(closed));
    CHECK(s.count("SelOpenMesh") == 1 && s.selected(open));
}

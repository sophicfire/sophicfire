// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Variable surfaces (docs/commands/variable_surfaces.md, section 5).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Meshing.h"
#include "core/SurfaceTools.h"
#include "core/VariableSrf.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct VSession {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    VSession()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId last() const { return doc.objects().back().id; }
    dn::ObjectId quad(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, const ON_3dPoint& d)
    {
        char s[4][64];
        const ON_3dPoint q[4] = {a, b, c, d};
        for (int i = 0; i < 4; ++i) std::snprintf(s[i], sizeof s[i], "%g,%g,%g", q[i].x, q[i].y, q[i].z);
        type({"SrfPt", s[0], s[1], s[2], s[3]});
        return last();
    }
    const ON_Brep* brep(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    }
    void face(dn::ObjectId id, const ON_3dPoint& at) { run.input(dn::Input::pickedFace(id, 0, at)); }
    void click(const ON_3dPoint& at) { run.input(dn::Input::picked(at)); }
};

// An L of size n: a top at z = n (x, y from 0 to n) and a side at x = n (y, z from 0 to n), meeting along x = z = n.
struct L {
    dn::ObjectId top, side;
    L(VSession& s, double n)
    {
        top = s.quad(P(0, 0, n), P(n, 0, n), P(n, n, n), P(0, n, n));
        side = s.quad(P(n, 0, 0), P(n, n, 0), P(n, n, n), P(n, 0, n));
    }
};

ON_BoundingBox meshBox(const ON_Brep& b)
{
    ON_BoundingBox bb;
    for (const auto& v : dn::meshBrep(b).vertices) bb.Set(v, bb.IsValid());
    return bb;
}

}  // namespace

TEST(variable_handles_interpolate)
{
    // Two handles: straight between them, the end values past the ends.
    CHECK(std::abs(dn::handleValueAt({{0, 2}, {1, 6}}, 0.25) - 3) < 1e-12);
    CHECK(std::abs(dn::handleValueAt({{0, 2}, {1, 6}}, -1) - 2) < 1e-12);
    // Three: through all of them, smooth (the middle a maximum, no kink: equal slopes either side).
    const std::vector<dn::SrfHandle> h{{0, 2}, {0.5, 10}, {1, 6}};
    CHECK(std::abs(dn::handleValueAt(h, 0.5) - 10) < 1e-12);
    CHECK(std::abs(dn::handleValueAt(h, 1) - 6) < 1e-12);
    const double e = 1e-6;
    const double left = (dn::handleValueAt(h, 0.5) - dn::handleValueAt(h, 0.5 - e)) / e;
    const double right = (dn::handleValueAt(h, 0.5 + e) - dn::handleValueAt(h, 0.5)) / e;
    CHECK(std::abs(left - right) < 1e-3);
    // Offset handles: bilinear between four corners.
    const std::vector<dn::OffsetHandle> c{{0, 0, 1}, {1, 0, 2}, {0, 1, 3}, {1, 1, 4}};
    CHECK(std::abs(dn::offsetHandleValueAt(c, 0, 0) - 1) < 1e-12);
    CHECK(std::abs(dn::offsetHandleValueAt(c, 1, 1) - 4) < 1e-12);
    CHECK(std::abs(dn::offsetHandleValueAt(c, 0.5, 0.5) - 2.5) < 1e-12);
    // A fifth handle in the middle is met exactly; the corners stay.
    auto c5 = c;
    c5.push_back({0.5, 0.5, 6});
    CHECK(std::abs(dn::offsetHandleValueAt(c5, 0.5, 0.5) - 6) < 1e-9);
    CHECK(std::abs(dn::offsetHandleValueAt(c5, 1, 0) - 2) < 1e-9);
}

// 1: two perpendicular surfaces, the ends 2 and 6: the radius changes from 2 to 6, tangent to both, both trimmed.
TEST(variable_fillet_1_two_to_six)
{
    VSession s;
    L l(s, 10);
    const size_t before = s.doc.objects().size();
    s.type({"VariableFilletSrf"});
    s.face(l.top, P(3, 5, 10));
    s.face(l.side, P(10, 5, 3));
    CHECK(s.run.prompt().text.find("handle") != std::string::npos);
    // The two handles sit at the ends of the edge (y = 0 and y = 10).
    s.click(P(10, 0, 10));
    s.type({"2"});
    s.click(P(10, 10, 10));
    s.type({"6"});
    s.run.input(dn::Input::enter());
    CHECK(s.doc.objects().size() == before + 1);
    const ON_Brep* f = s.brep(s.last());
    CHECK(f != nullptr);
    if (!f) return;
    // Each point of it on the arc round (10 - r, y, 10 - r) of radius r, r = 2 + 0.4 y.
    double worst = 0;
    for (const auto& v : dn::meshBrep(*f).vertices) {
        const double r = 2 + 0.4 * v.y;
        worst = std::max(worst, std::abs(std::hypot(v.x - (10 - r), v.z - (10 - r)) - r));
    }
    CHECK(worst < 0.01);
    // Light: a handful of control points along the rail (a straight change of radius needs few).
    {
        ON_NurbsSurface ns;
        f->m_F[0].SurfaceOf()->GetNurbForm(ns);
        CHECK(ns.CVCount(0) * ns.CVCount(1) <= 3 * 40);
    }
    // Trimmed: the top stops where the fillet starts, at x = 8 at y = 0 and x = 4 at y = 10.
    const ON_BoundingBox top = meshBox(*s.brep(l.top)), side = meshBox(*s.brep(l.side));
    CHECK(std::abs(top.m_max.x - 8) < 0.02);
    CHECK(std::abs(side.m_max.z - 8) < 0.02);
    // Tangent: at the feet the fillet's normal is the surfaces' (up on the top's side, +x on the side's).
    const ON_Surface* fs = f->m_F[0].SurfaceOf();
    for (double v : {0.1, 0.5, 0.9}) {
        const double vv = fs->Domain(1).ParameterAt(v);
        ON_3dVector n0 = fs->NormalAt(fs->Domain(0).Min(), vv), n1 = fs->NormalAt(fs->Domain(0).Max(), vv);
        CHECK(std::abs(std::abs(n0.z) - 1) < 1e-3 || std::abs(std::abs(n0.x) - 1) < 1e-3);
        CHECK(std::abs(std::abs(n1.z) - 1) < 1e-3 || std::abs(std::abs(n1.x) - 1) < 1e-3);
    }
    // One undo step takes it all back.
    s.type({"Undo"});
    CHECK(s.doc.objects().size() == before);
    CHECK(std::abs(meshBox(*s.brep(l.top)).m_max.x - 10) < 1e-6);
}

// 2: a handle added in the middle and set to 10: it bulges there, smoothly.
TEST(variable_fillet_2_middle_handle)
{
    VSession s;
    L l(s, 20);
    s.type({"VariableFilletSrf"});
    s.face(l.top, P(3, 10, 20));
    s.face(l.side, P(20, 10, 3));
    s.click(P(20, 0, 20));
    s.type({"2"});
    s.click(P(20, 20, 20));
    s.type({"6"});
    s.type({"AddHandle"});
    s.click(P(20, 10, 20));
    s.type({"10"});
    s.run.input(dn::Input::enter());
    const ON_Brep* f = s.brep(s.last());
    CHECK(f && f->m_F.Count() == 1);
    if (!f) return;
    // Largest in the middle: the top's trimmed edge comes in to x = 10 at y = 10.
    const auto mesh = dn::meshBrep(*f);
    double minX = 1e9, atY = -1;
    for (const auto& v : mesh.vertices)
        if (v.x < minX) minX = v.x, atY = v.y;
    // (A smooth curve through 2, 10, 6 peaks a little past the middle handle, a little over 10.)
    const std::vector<dn::SrfHandle> h{{0, 2}, {0.5, 10}, {1, 6}};
    double peak = 0, peakT = 0;
    for (int i = 0; i <= 1000; ++i)
        if (dn::handleValueAt(h, i / 1000.0) > peak) peak = dn::handleValueAt(h, i / 1000.0), peakT = i / 1000.0;
    CHECK(peak >= 10 && peak < 10.5);
    CHECK(std::abs(minX - (20 - peak)) < 0.05);
    CHECK(std::abs(atY - 20 * peakT) < 1.5);
    // Smooth: the radius along the rail, from the arc's points, follows the handles' curve.
    double worst = 0;
    for (const auto& v : mesh.vertices) {
        const double r = dn::handleValueAt(h, v.y / 20);
        worst = std::max(worst, std::abs(std::hypot(v.x - (20 - r), v.z - (20 - r)) - r));
    }
    CHECK(worst < 0.02);
}

// 3: VariableChamferSrf: the chamfer's width changes along the edge.
TEST(variable_chamfer_3_width_changes)
{
    VSession s;
    L l(s, 10);
    s.type({"VariableChamferSrf"});
    s.face(l.top, P(3, 5, 10));
    s.face(l.side, P(10, 5, 3));
    s.click(P(10, 0, 10));
    s.type({"1"});
    s.click(P(10, 10, 10));
    s.type({"3"});
    s.run.input(dn::Input::enter());
    const ON_Brep* f = s.brep(s.last());
    CHECK(f != nullptr);
    if (!f) return;
    // On the line from (10 - d, y, 10) to (10, y, 10 - d): x + z = 20 - d, d = 1 + 0.2 y.
    double worst = 0;
    for (const auto& v : dn::meshBrep(*f).vertices) worst = std::max(worst, std::abs(v.x + v.z - (20 - (1 + 0.2 * v.y))));
    CHECK(worst < 0.01);
    CHECK(std::abs(meshBox(*s.brep(l.top)).m_max.x - 9) < 0.02);
}

// VariableBlendSrf: a blend whose bulge changes along the edge.
TEST(variable_blend_makes_a_surface)
{
    VSession s;
    L l(s, 10);
    s.type({"VariableBlendSrf", "Distance", "2"});
    s.face(l.top, P(3, 5, 10));
    s.face(l.side, P(10, 5, 3));
    s.click(P(10, 10, 10));
    s.type({"1.5"});
    s.run.input(dn::Input::enter());
    const ON_Brep* f = s.brep(s.last());
    CHECK(f != nullptr && f->m_F.Count() == 1);
    CHECK(s.said.find("Variable blend made") != std::string::npos);
    CHECK(std::abs(meshBox(*s.brep(l.top)).m_max.x - 8) < 0.02);
}

// 4: VariableOffsetSrf with the corners at 1, 2, 3, 4: the offset is exactly that far from the surface there.
TEST(variable_offset_4_corners)
{
    VSession s;
    const dn::ObjectId plane = s.quad(P(0, 0, 0), P(10, 0, 0), P(10, 10, 0), P(0, 10, 0));
    s.type({"VariableOffsetSrf"});
    s.face(plane, P(5, 5, 0));
    // The four corners: click each, type its distance.
    const ON_Surface* srf = s.brep(plane)->m_F[0].SurfaceOf();
    const ON_Interval du = srf->Domain(0), dv = srf->Domain(1);
    const ON_3dPoint corner[4] = {srf->PointAt(du.Min(), dv.Min()), srf->PointAt(du.Max(), dv.Min()), srf->PointAt(du.Min(), dv.Max()),
                                  srf->PointAt(du.Max(), dv.Max())};
    const char* value[4] = {"1", "2", "3", "4"};
    for (int i = 0; i < 4; ++i) {
        s.click(corner[i]);
        s.type({value[i]});
    }
    s.run.input(dn::Input::enter());
    const ON_Brep* o = s.brep(s.last());
    CHECK(o != nullptr && s.last() != plane);
    if (!o) return;
    const ON_Surface* os = o->m_F[0].SurfaceOf();
    const ON_3dVector n = srf->NormalAt(du.Mid(), dv.Mid());
    for (int i = 0; i < 4; ++i) {
        const ON_3dPoint q = os->PointAt(os->Domain(0)[i % 2], os->Domain(1)[i / 2]);
        CHECK(std::abs(q.DistanceTo(corner[i]) - (i + 1)) < 1e-6);
        CHECK(std::abs((q - corner[i]) * n - (i + 1)) < 1e-6);
    }
}

// 5: ConnectSrf: two surfaces that do not meet are extended, trimmed where they meet, filleted.
TEST(connect_srf_5_extend_trim_fillet)
{
    for (double radius : {0.0, 1.0}) {
        VSession s;
        const dn::ObjectId top = s.quad(P(0, 0, 10), P(7, 0, 10), P(7, 10, 10), P(0, 10, 10));
        const dn::ObjectId side = s.quad(P(10, 0, 0), P(10, 10, 0), P(10, 10, 7), P(10, 0, 7));
        const size_t before = s.doc.objects().size();
        char r[16];
        std::snprintf(r, sizeof r, "%g", radius);
        s.type({"ConnectSrf", "Radius", r});
        s.face(top, P(6, 5, 10));
        s.face(side, P(10, 5, 6));
        const ON_BoundingBox a = meshBox(*s.brep(top)), b = meshBox(*s.brep(side));
        // Reaching the corner (sharp) or the fillet's feet (radius 1).
        CHECK(std::abs(a.m_max.x - (10 - radius)) < 0.02);
        CHECK(std::abs(b.m_max.z - (10 - radius)) < 0.02);
        CHECK(std::abs(a.m_min.x) < 1e-6 && std::abs(b.m_min.z) < 1e-6);
        CHECK(s.doc.objects().size() == before + (radius > 0 ? 1 : 0));
    }
}

// 6: a radius too large: said why, nothing made; the bad part shown red.
TEST(variable_fillet_6_too_large)
{
    VSession s;
    L l(s, 10);
    const size_t before = s.doc.objects().size();
    s.type({"VariableFilletSrf"});
    s.face(l.top, P(3, 5, 10));
    s.face(l.side, P(10, 5, 3));
    s.click(P(10, 10, 10));
    s.type({"30"});
    const dn::Preview pv = s.run.preview(P(0, 0, 0));
    bool red = false;
    for (const auto& m : pv.marks) red = red || (m.color == ON_Color(220, 30, 30) && (!m.curves.empty() || !m.dots.empty()));
    CHECK(red);
    s.run.input(dn::Input::enter());
    CHECK(s.doc.objects().size() == before);
    CHECK(s.said.find("Nothing made") != std::string::npos);
    CHECK(s.run.active());  // still at the handles, to fix them
    s.run.input(dn::Input::escape());
}

// FilletSrfToRail: one side of the fillet along a line on the top; the other touches the side.
TEST(fillet_srf_to_rail)
{
    VSession s;
    L l(s, 10);
    s.type({"Line", "7,0,10", "7,10,10"});
    const dn::ObjectId rail = s.last();
    const size_t before = s.doc.objects().size();
    s.type({"FilletSrfToRail"});
    s.run.input(dn::Input::pickedCurve(rail, P(7, 5, 10)));
    s.face(l.side, P(10, 5, 3));
    CHECK(s.doc.objects().size() == before + 1);
    const ON_Brep* f = s.brep(s.last());
    CHECK(f != nullptr);
    if (!f) return;
    // The ball's radius is 3 all along (the rail 3 from the side): round (7, y, 7).
    double worst = 0;
    for (const auto& v : dn::meshBrep(*f).vertices) worst = std::max(worst, std::abs(std::hypot(v.x - 7, v.z - 7) - 3));
    CHECK(worst < 0.01);
    CHECK(std::abs(meshBox(*s.brep(l.top)).m_max.x - 7) < 0.02);
    CHECK(std::abs(meshBox(*s.brep(l.side)).m_max.z - 7) < 0.02);
}

// FilletSrfCrv: from a line above a plane down to the plane.
TEST(fillet_srf_crv)
{
    VSession s;
    const dn::ObjectId plane = s.quad(P(0, 0, 0), P(20, 0, 0), P(20, 10, 0), P(0, 10, 0));
    s.type({"Line", "5,0,2", "5,10,2"});
    const dn::ObjectId line = s.last();
    s.type({"FilletSrfCrv", "Radius", "2"});
    s.face(plane, P(15, 5, 0));
    s.run.input(dn::Input::pickedCurve(line, P(5, 5, 2)));
    const ON_Brep* f = s.brep(s.last());
    CHECK(f != nullptr && s.last() != plane);
    if (!f) return;
    // A quarter circle of radius 2 round (7, y, 2): from the line down to the plane at x = 7.
    double worst = 0;
    for (const auto& v : dn::meshBrep(*f).vertices) worst = std::max(worst, std::abs(std::hypot(v.x - 7, v.z - 2) - 2));
    CHECK(worst < 0.01);
    // The plane trimmed at the fillet's foot, the picked part (x > 7) kept.
    CHECK(std::abs(meshBox(*s.brep(plane)).m_min.x - 7) < 0.02);
}

// A curved case: a cylinder standing on a plane, the rail a closed circle; radius 1 at the seam, 2 opposite.
TEST(variable_fillet_cylinder_on_plane)
{
    VSession s;
    const dn::ObjectId plane = s.quad(P(-20, -20, 0), P(20, -20, 0), P(20, 20, 0), P(-20, 20, 0));
    ON_Cylinder cyl(ON_Circle(ON_Plane::World_xy, 5), 10);
    std::unique_ptr<ON_Brep> side(ON_BrepCylinder(cyl, false, false));
    const dn::ObjectId tube = s.doc.add(*side);
    s.type({"VariableFilletSrf"});
    s.face(plane, P(15, 0, 0));
    s.face(tube, P(5, 0, 5));
    CHECK(s.run.prompt().text.find("handle") != std::string::npos);
    // Set every handle to 1, then one added half way round to 2.
    s.type({"1", "AddHandle"});
    s.click(P(-5, 0, 0));
    s.type({"2"});
    s.run.input(dn::Input::enter());
    CHECK(s.said.find("Variable fillet made") != std::string::npos);
    const ON_Brep* f = s.brep(s.last());
    CHECK(f && s.last() != tube);
    if (!f || s.last() == tube) return;
    // Every point within the ring between the cylinder (r = 5) and r = 5 + 2, below z = 2.
    double worst = 0;
    for (const auto& v : dn::meshBrep(*f).vertices) {
        const double rr = std::hypot(v.x, v.y);
        worst = std::max({worst, 5 - rr, rr - 7.01, v.z - 2.01, -v.z});
    }
    CHECK(worst < 0.01);
    // Both trimmed: the tube starts at the fillet's top (z = 1 at the seam), the plane has a hole round it.
    CHECK(s.said.find("both surfaces trimmed") != std::string::npos);
    CHECK(std::abs(meshBox(*s.brep(tube)).m_min.z - 1) < 0.02);
    double nearest = 1e9;
    for (const auto& v : dn::meshBrep(*s.brep(plane)).vertices) nearest = std::min(nearest, std::hypot(v.x, v.y));
    CHECK(nearest > 5.9);
}


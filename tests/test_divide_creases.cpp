// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// DivideAlongCreases (docs/commands/divide_along_creases.md, section 5).
#include <array>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/DivideCreases.h"
#include "core/Loft.h"
#include "core/Measure.h"
#include "core/SplitBrep.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

// A curve's NURBS form moved straight up by h: a surface (along the curve, then up).
std::unique_ptr<ON_Brep> extruded(const ON_NurbsCurve& c, double h)
{
    ON_NurbsSurface s(3, c.IsRational(), c.Order(), 2, c.CVCount(), 2);
    for (int i = 0; i < c.KnotCount(); ++i) s.m_knot[0][i] = c.m_knot[i];
    s.m_knot[1][0] = 0, s.m_knot[1][1] = 1;
    for (int i = 0; i < c.CVCount(); ++i) {
        ON_4dPoint cv;
        c.GetCV(i, cv);
        s.SetCV(i, 0, cv);
        s.SetCV(i, 1, ON_4dPoint(cv.x + 0, cv.y, cv.z + h * cv.w, cv.w));
    }
    auto b = std::make_unique<ON_Brep>();
    ON_Surface* srf = new ON_NurbsSurface(s);
    b->Create(srf);
    return b;
}

ON_NurbsCurve polyline(const std::vector<ON_3dPoint>& pts)
{
    ON_3dPointArray a;
    for (const auto& p : pts) a.Append(p);
    ON_NurbsCurve n;
    ON_PolylineCurve(a).GetNurbForm(n);
    return n;
}

double area(const ON_Brep& b) { return dn::brepAreaProperties(b).size; }

}  // namespace

TEST(divide_creases_1_5_shapes)
{
    const double tol = 0.001, angle = ON_PI / 180;
    // 1: a Z (two right angles) moved up: three faces, joined, the area kept.
    auto z = extruded(polyline({P(0, 0), P(10, 0), P(10, 10), P(20, 10)}), 5);
    dn::CreaseResult r = dn::divideAlongCreases(*z, false, angle, tol);
    CHECK(r.brep && r.creases == 2);
    if (r.brep) {
        CHECK(r.brep->m_F.Count() == 3 && r.brep->IsValid() && std::abs(area(*r.brep) - area(*z)) < 1e-6);
        int shared = 0;
        for (int e = 0; e < r.brep->m_E.Count(); ++e) shared += r.brep->m_E[e].m_ti.Count() == 2;
        CHECK(shared == 2);
    }
    // 2: a profile of two lines at an angle turned round: a lampshade on a cylinder, two faces.
    auto* rev = new ON_RevSurface();
    ON_3dPointArray prof;
    prof.Append(P(10, 0, 0)), prof.Append(P(10, 0, 10)), prof.Append(P(5, 0, 15));
    rev->m_curve = new ON_PolylineCurve(prof);
    rev->m_axis = ON_Line(P(0, 0), P(0, 0, 1));
    rev->m_angle = ON_Interval(0, 2 * ON_PI);
    rev->m_t = rev->m_angle;
    ON_Brep shade;
    ON_Surface* rs = rev;
    shade.Create(rs);
    dn::CreaseResult s = dn::divideAlongCreases(shade, false, angle, tol);
    CHECK(s.brep && s.brep->m_F.Count() == 2 && s.creases == 1);
    // 3: a smooth surface of several cubic spans: nothing.
    ON_NurbsSurface ns(3, false, 4, 4, 7, 7);
    ON_MakeClampedUniformKnotVector(4, 7, ns.m_knot[0], 1.0);
    ON_MakeClampedUniformKnotVector(4, 7, ns.m_knot[1], 1.0);
    for (int i = 0; i < 7; ++i)
        for (int j = 0; j < 7; ++j) ns.SetCV(i, j, P(i * 5, j * 5, 3 * std::sin(i) * std::cos(j)));
    ON_Brep smoothB;
    ON_Surface* ss = new ON_NurbsSurface(ns);
    smoothB.Create(ss);
    dn::CreaseResult n = dn::divideAlongCreases(smoothB, true, angle, tol);
    CHECK(!n.brep && n.creases == 0 && n.smooth == 0);
    // 4, 5: a line running into a tangent arc, moved up: left as it is (one smooth seam told), or divided with
    // atTangents.
    ON_PolyCurve pc;
    pc.Append(new ON_LineCurve(P(0, 0), P(10, 0)));
    pc.Append(new ON_ArcCurve(ON_Arc(P(10, 0), P(10 + 5 * std::sin(ON_PI / 4), 5 - 5 * std::cos(ON_PI / 4)), P(15, 5))));
    ON_NurbsCurve lc;
    pc.GetNurbForm(lc);
    auto la = extruded(lc, 5);
    dn::CreaseResult left = dn::divideAlongCreases(*la, false, angle, tol);
    CHECK(!left.brep && left.smooth == 1);
    dn::CreaseResult both = dn::divideAlongCreases(*la, true, angle, tol);
    CHECK(both.brep && both.brep->m_F.Count() == 2);
}

TEST(divide_creases_6_8_closed_trimmed)
{
    const double tol = 0.001, angle = ON_PI / 180;
    // 8 and 6: a square moved up (closed, its seam at a corner) capped: a closed solid of 3 faces; the tube divided
    // into 4 at the 3 other corners, still closed.
    auto tube = extruded(polyline({P(0, 0), P(10, 0), P(10, 10), P(0, 10), P(0, 0)}), 5);
    dn::CapResult cap = dn::capPlanarHoles(*tube, tol);
    CHECK(cap.brep && cap.brep->m_F.Count() == 3 && cap.brep->IsSolid());
    if (cap.brep) {
        dn::CreaseResult r = dn::divideAlongCreases(*cap.brep, false, angle, tol);
        CHECK(r.brep && r.creases == 3);
        if (r.brep) CHECK(r.brep->m_F.Count() == 6 && r.brep->IsSolid() && r.brep->IsValid());
    }
    // 7: a Z face with a hole across a crease: divided, the hole's edge shared out, joined.
    auto z = extruded(polyline({P(0, 0), P(10, 0), P(10, 10), P(20, 10)}), 5);
    const ON_Surface* s = z->m_F[0].SurfaceOf();
    ON_3dPointArray a2, a3;
    for (int i = 0; i <= 48; ++i) {
        const double u = 1 + 0.3 * std::cos(2 * ON_PI * i / 48), v = 0.5 + 0.25 * std::sin(2 * ON_PI * i / 48);
        a2.Append(P(u, v)), a3.Append(s->PointAt(u, v));
    }
    ON_PolylineCurve uv(a2), c3(a3);
    dn::SplitResult cut = dn::splitFaces(*z, {dn::FaceCurve{0, &uv, &c3}}, tol);
    CHECK(cut.brep && cut.brep->m_F.Count() == 2);
    if (cut.brep)
        for (int f = 0; f < cut.brep->m_F.Count(); ++f)
            if (cut.brep->m_F[f].m_li.Count() == 2) {
                std::unique_ptr<ON_Brep> holed(cut.brep->DuplicateFace(f, false));
                dn::CreaseResult r = dn::divideAlongCreases(*holed, false, angle, tol);
                CHECK(r.brep && r.brep->m_F.Count() == 3 && r.brep->IsValid());
                if (r.brep) CHECK(std::abs(area(*r.brep) - area(*holed)) < 1e-4 * area(*holed));
            }
}

TEST(divide_creases_loft_box_curve)
{
    // (Marked 20261113-194843: "why does nothing work for me?") A box's folds are edges already: nothing, said why;
    // a curve among them: said it is left; a Loft through two Z polylines: one face with two creases inside.
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    const auto box = doc.add(*std::unique_ptr<ON_Brep>(ON_BrepBox(std::array<ON_3dPoint, 8>{P(0, 0), P(4, 0), P(4, 3), P(0, 3), P(0, 0, 2), P(4, 0, 2), P(4, 3, 2), P(0, 3, 2)}.data())));
    ON_3dPointArray a;
    a.Append(P(0, 10)), a.Append(P(10, 10)), a.Append(P(10, 20));
    const auto curve = doc.add(ON_PolylineCurve(a));
    doc.setSelection({box, curve});
    run.typed("DivideAlongCreases");
    CHECK(said.find("already edges between faces") != std::string::npos && said.find("Curves are left as they are") != std::string::npos);
    ON_3dPointArray z0, z1;
    for (const auto& p : {P(0, 0), P(10, 0), P(10, 10), P(20, 10)}) z0.Append(p), z1.Append(p + ON_3dVector(0, 0, 8));
    ON_PolylineCurve c0(z0), c1(z1);
    dn::LoftResult l = dn::loftCurves({&c0, &c1}, dn::LoftStyle::Normal, false, 0.001);
    CHECK(l.brep && l.brep->m_F.Count() == 1);
    if (l.brep) {
        dn::CreaseResult r = dn::divideAlongCreases(*l.brep, false, ON_PI / 180, 0.001);
        CHECK(r.brep && r.brep->m_F.Count() == 3);
    }
}

TEST(divide_creases_9_10_command)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    // A line into a tangent arc, moved up; and a Z.
    ON_PolyCurve pc;
    pc.Append(new ON_LineCurve(P(0, 0), P(10, 0)));
    pc.Append(new ON_ArcCurve(ON_Arc(P(10, 0), P(10 + 5 * std::sin(ON_PI / 4), 5 - 5 * std::cos(ON_PI / 4)), P(15, 5))));
    ON_NurbsCurve lc;
    pc.GetNurbForm(lc);
    const auto arcId = doc.add(*extruded(lc, 5), 0);
    const auto z = doc.add(*extruded(polyline({P(0, 20), P(10, 20), P(10, 30), P(20, 30)}), 5));
    // 10: its colour and name kept.
    {
        dn::Object* o = const_cast<dn::Object*>(doc.find(z));
        o->name = "zed";
        o->color = ON_Color(200, 10, 10);
    }
    run.typed("DivideAlongCreases");
    doc.setSelection({z, arcId});
    run.input(dn::Input::enter());
    CHECK(said.find("Divided 1 object into 3 faces along 2 creases.") != std::string::npos);
    CHECK(said.find("1 smooth seam") != std::string::npos);
    const auto* zb = ON_Brep::Cast(doc.find(z)->geometry.get());
    CHECK(zb && zb->m_F.Count() == 3 && doc.objects().size() == 2);
    CHECK(doc.find(z)->name == "zed" && doc.find(z)->color == ON_Color(200, 10, 10));
    // 9: one Undo.
    run.typed("Undo");
    CHECK(ON_Brep::Cast(doc.find(z)->geometry.get())->m_F.Count() == 1);
    // Escape: nothing, the option not kept.
    run.typed("DivideAlongCreases");
    run.input(dn::Input::typed("SplitAtTangents"));
    run.input(dn::Input::escape());
    // 5: the right-click way (once, Yes): the arc face divided; the left button still No after.
    doc.setSelection({arcId});
    run.start("DivideAlongCreases", "split at tangents");
    CHECK(ON_Brep::Cast(doc.find(arcId)->geometry.get())->m_F.Count() == 2);
    run.typed("Undo");
    said.clear();
    doc.setSelection({arcId});
    run.typed("DivideAlongCreases");
    CHECK(said.find("No creases found") != std::string::npos && ON_Brep::Cast(doc.find(arcId)->geometry.get())->m_F.Count() == 1);
}

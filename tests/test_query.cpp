// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// What, EvaluatePt, EvaluateUVPt, Domain (docs/commands/query.md, section 5).
#include <cmath>
#include <memory>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }
size_t count(const std::string& s, const char* part)
{
    size_t n = 0;
    for (size_t i = s.find(part); i != std::string::npos; i = s.find(part, i + 1)) ++n;
    return n;
}
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said, window;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.setTextWindow([this](const std::string&, const std::string& t) { window = t; });
    }
    std::string what(std::vector<dn::ObjectId> ids)
    {
        said.clear();
        window.clear();
        doc.setSelection(ids);
        run.typed("What");
        return window;
    }
};
std::unique_ptr<ON_Brep> box()
{
    ON_3dPoint c[8] = {P(0, 0, 0), P(10, 0, 0), P(10, 10, 0), P(0, 10, 0), P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
}  // namespace

TEST(query_1_5_what)
{
    Session s;
    const bool couldUndo = s.doc.canUndo();
    // 1: a box.
    const auto b = s.doc.add(*box());
    std::string w = s.what({b});
    CHECK(has(w, "Polysurface (closed solid), layer \"") && has(w, "Valid.") && has(w, "6 faces, 12 edges, 8 vertices"));
    CHECK(count(w, "(like a plane), 10 × 10, untrimmed") == 6);  // ON_BrepBox makes NURBS faces
    CHECK(has(w, "Bounding box: (0, 0, 0) to (10, 10, 10)"));
    CHECK(has(s.said, "1 object described."));

    // 2: a line and an arc as one curve: two segments, a line and an arc with its radius.
    ON_PolyCurve pc;
    pc.Append(new ON_LineCurve(P(0, 20), P(10, 20)));
    ON_Arc arc(ON_Circle(ON_Plane(P(10, 23), ON_3dVector::ZAxis), 3), ON_PI / 2);
    arc.Rotate(-ON_PI / 2, ON_3dVector::ZAxis, P(10, 23));
    pc.Append(new ON_ArcCurve(arc));
    const auto poly = s.doc.add(pc);
    w = s.what({poly});
    CHECK(has(w, "polycurve, 2 segments") && has(w, "Segment 1: line, length 10") && has(w, "Segment 2: arc, radius 3"));
    CHECK(has(w, "From (0, 20, 0) to (13, 23, 0)"));

    // 3: a cylinder as NURBS: like a cylinder, its radius.
    std::unique_ptr<ON_Brep> cyl(ON_BrepCylinder(ON_Cylinder(ON_Circle(P(30, 0, 0), 5), 10), false, false));
    ON_NurbsSurface ns;
    cyl->m_F[0].SurfaceOf()->GetNurbForm(ns);
    std::unique_ptr<ON_Brep> nb(ON_Brep::New());
    ON_Surface* nsp = new ON_NurbsSurface(ns);
    nb->Create(nsp);  // the brep owns it
    const auto n = s.doc.add(*nb);
    w = s.what({n});
    CHECK(has(w, "NURBS, degree") && has(w, "(like a cylinder, radius 5"));
    CHECK(has(w, "closed in"));

    // 4: a broken object: not valid, with why.
    ON_Brep bad(*box());
    bad.m_C3[bad.m_E[0].m_c3i]->Translate(ON_3dVector(0, 0, 1));
    const auto broken = s.doc.add(bad, -1, nullptr, true);
    w = s.what({broken});
    CHECK(has(w, "NOT valid") && !has(w, "  Valid."));

    // 5: three objects: three parts, "3 objects described."
    w = s.what({b, poly, n});
    CHECK(has(s.said, "3 objects described.") && has(w, "Polysurface") && has(w, "Curve") && has(w, "Surface"));
    CHECK(count(w, "Bounding box") == 3);

    // Without a window: on the command line.
    Session t;
    const auto pt = t.doc.add(ON_Point(P(1, 2, 3)));
    t.doc.setSelection({pt});
    t.run.setTextWindow({});
    t.run.typed("What");
    CHECK(has(t.said, "1 object described.") && has(t.said, "Point") && has(t.said, "At (1, 2, 3)"));
    // 11: nothing changed.
    CHECK(s.doc.canUndo() == couldUndo);
}

TEST(query_6_10_points_and_domains)
{
    Session s;
    // 6: the world plane: once.
    s.run.typed("EvaluatePt");
    s.run.input(dn::Input::picked(P(12.5, 3, 0)));
    CHECK(has(s.said, "World: 12.500, 3.000, 0.000") && !has(s.said, "CPlane"));
    // 7: a turned construction plane: both.
    s.said.clear();
    ON_Plane turned = ON_xy_plane;
    turned.Rotate(ON_PI / 2, ON_3dVector::ZAxis);
    turned.origin = P(10, 0, 0);
    s.run.setCPlane(turned);
    s.run.typed("EvaluatePt");
    s.run.input(dn::Input::picked(P(12.5, 3, 0)));
    CHECK(has(s.said, "World: 12.500, 3.000, 0.000   CPlane: 3.000, -2.500, 0.000"));
    s.run.setCPlane(ON_xy_plane);

    // 8: the middle of a plane: (0.5, 0.5).
    auto* ps = new ON_PlaneSurface(ON_xy_plane);
    ps->SetExtents(0, ON_Interval(0, 10), true);
    ps->SetExtents(1, ON_Interval(0, 20), true);
    std::unique_ptr<ON_Brep> pb(ON_Brep::New());
    ON_Surface* sp = ps;
    pb->Create(sp);
    const auto plane = s.doc.add(*pb);
    s.said.clear();
    s.run.typed("EvaluateUVPt");
    s.run.input(dn::Input::pickedFace(plane, 0, P(5, 10, 0)));
    CHECK(has(s.said, "(normalized: 0.50, 0.50)") && has(s.said, "Point: 5.000, 10.000, 0.000"));

    // 9: a circle of radius 5 as openNURBS makes it (ON_ArcCurve): parameters by length, 0 to 10 pi.
    const auto circle = s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 5)));
    s.said.clear();
    s.run.typed("Domain");
    s.run.input(dn::Input::pickedEdge(circle, -1, P(5, 0)));
    CHECK(has(s.said, "Domain: 0 to 31.4159  (curve)"));
    // 10: a ball: both ranges.
    const auto ball = s.doc.add(*std::unique_ptr<ON_Brep>(ON_BrepSphere(ON_Sphere(P(30, 0, 0), 5))));
    s.said.clear();
    s.run.typed("Domain");
    s.run.input(dn::Input::pickedFace(ball, 0, P(35, 0, 0)));
    CHECK(has(s.said, "U domain: ") && has(s.said, "V domain: "));
    CHECK(!s.run.active());
}

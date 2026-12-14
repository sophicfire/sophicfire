// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Pull and InterpCrvOnSrf (docs/commands/pull_interp_on_srf.md), one test per acceptance row.
#include <cmath>

#include "core/CommandRunner.h"
#include "core/CrvOnSrf.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/Meshing.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    std::vector<const ON_Curve*> made(std::size_t skip) const
    {
        std::vector<const ON_Curve*> v;
        std::size_t i = 0;
        for (const auto& o : doc.objects())
            if (i++ >= skip)
                if (const auto* c = ON_Curve::Cast(o.geometry.get())) v.push_back(c);
        return v;
    }
    void pull(const std::vector<dn::ObjectId>& cs, const std::vector<dn::ObjectId>& ts, std::initializer_list<const char*> options = {})
    {
        doc.setSelection(cs);
        run.typed("Pull");
        for (const char* o : options) run.typed(o);
        doc.setSelection(ts);
        run.typed("");
    }
};

dn::ObjectId addSphere(dn::Document& doc, double r)
{
    std::unique_ptr<ON_Brep> b(ON_BrepSphere(ON_Sphere(ON_origin, r)));
    return doc.add(*b);
}

dn::ObjectId addCylinder(dn::Document& doc, double r, double h)
{
    std::unique_ptr<ON_Brep> b(ON_BrepCylinder(ON_Cylinder(ON_Circle(ON_xy_plane, r), h), false, false));
    return doc.add(*b);
}

dn::ObjectId addBox(dn::Document& doc, double size)
{
    ON_3dPoint c[8] = {P(0, 0, 0), P(size, 0, 0), P(size, size, 0), P(0, size, 0),
                       P(0, 0, size), P(size, 0, size), P(size, size, size), P(0, size, size)};
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
    return doc.add(*b);
}

template <class F>
bool everywhere(const ON_Curve& c, int n, F ok)
{
    for (int i = 0; i <= n; ++i)
        if (!ok(c.PointAt(c.Domain().ParameterAt(double(i) / n)))) return false;
    return true;
}

double distToCurve(const ON_Curve& c, const ON_3dPoint& p) { return c.PointAt(dn::closestParameter(c, p)).DistanceTo(p); }
}  // namespace

TEST(pull_1_line_onto_sphere_gives_arc_on_it)
{
    Session s;
    const double tol = s.doc.absoluteTolerance();
    const auto sp = addSphere(s.doc, 10);
    const auto ln = s.doc.add(ON_LineCurve(P(-6, -2, 15), P(6, 3, 15)));
    s.pull({ln}, {sp});
    const auto r = s.made(2);
    CHECK(!s.run.active() && r.size() == 1);
    if (r.size() != 1) return;
    CHECK(everywhere(*r[0], 400, [&](const ON_3dPoint& q) { return std::abs(ON_3dVector(q).Length() - 10) < tol; }));
    // It is an arc of the great circle under the line: its ends are where the line's ends pull to.
    CHECK(r[0]->PointAtStart().DistanceTo(10 * ON_3dVector(P(-6, -2, 15)).UnitVector()) < tol);
    CHECK(r[0]->PointAtEnd().DistanceTo(10 * ON_3dVector(P(6, 3, 15)).UnitVector()) < tol);
    const auto* n = ON_NurbsCurve::Cast(r[0]);
    CHECK(n && n->CVCount() < 60);  // light: not hundreds of control points
}

TEST(pull_2_differs_from_project_and_is_nearest_point)
{
    Session s;
    const double tol = s.doc.absoluteTolerance();
    const auto sp = addSphere(s.doc, 10);
    const ON_LineCurve line(P(-7, 1, 14), P(7, 1, 14));
    const auto ln = s.doc.add(line);
    s.pull({ln}, {sp});
    s.doc.setSelection({ln});
    s.run.typed("Project");
    s.doc.setSelection({sp});
    s.run.typed("");
    const auto r = s.made(2);
    CHECK(r.size() == 3);  // the pull, and the projection's two sides... at least the top one
    if (r.size() < 2) return;
    const ON_Curve& pulled = *r[0];
    // Every pulled point is the nearest point of the sphere to the line's point.
    bool nearest = true;
    for (int i = 0; i <= 50; ++i) {
        const ON_3dPoint p = line.PointAt(line.Domain().ParameterAt(i / 50.0));
        nearest = nearest && distToCurve(pulled, 10 * ON_3dVector(p).UnitVector()) < tol;
    }
    CHECK(nearest);
    // The projection from Top lies straight under the line (y = 1), the pull does not.
    const ON_Curve* top = nullptr;
    for (size_t i = 1; i < r.size(); ++i)
        if (r[i]->PointAtStart().z > 0) top = r[i];
    CHECK(top != nullptr);
    if (top) {
        CHECK(everywhere(*top, 50, [](const ON_3dPoint& q) { return std::abs(q.y - 1) < 1e-3; }));
        CHECK(!everywhere(pulled, 50, [](const ON_3dPoint& q) { return std::abs(q.y - 1) < 1e-2; }));
    }
}

TEST(pull_3_box_one_piece_per_face_joined)
{
    Session s;
    const double tol = s.doc.absoluteTolerance();
    const auto bx = addBox(s.doc, 10);
    // From above the top, past the top-right edge, to beside the side x = 10.
    const auto ln = s.doc.add(ON_LineCurve(P(8, 1, 13), P(13, 9, 8)));
    s.pull({ln}, {bx});
    const auto r = s.made(2);
    CHECK(!s.run.active() && r.size() == 1);
    if (r.size() != 1) return;
    const auto* pc = ON_PolyCurve::Cast(r[0]);
    CHECK(pc && pc->Count() >= 2);
    auto onBox = [&](const ON_3dPoint& q) {
        const bool inside = q.x > -tol && q.x < 10 + tol && q.y > -tol && q.y < 10 + tol && q.z > -tol && q.z < 10 + tol;
        const double toFace = std::min({std::abs(q.x), std::abs(q.x - 10), std::abs(q.y), std::abs(q.y - 10), std::abs(q.z), std::abs(q.z - 10)});
        return inside && toFace < tol;
    };
    CHECK(everywhere(*r[0], 400, onBox));
    CHECK(r[0]->PointAtStart().DistanceTo(P(8, 1, 10)) < tol);
    CHECK(r[0]->PointAtEnd().DistanceTo(P(10, 9, 8)) < tol);
    // On the top face and on the side face.
    bool top = false, side = false;
    everywhere(*r[0], 100, [&](const ON_3dPoint& q) {
        top = top || (std::abs(q.z - 10) < tol && q.x < 9.5);
        side = side || (std::abs(q.x - 10) < tol && q.z < 9.5);
        return true;
    });
    CHECK(top && side);
}

TEST(pull_4_onto_mesh_sphere_gives_polyline_on_mesh)
{
    Session s;
    const double tol = s.doc.absoluteTolerance();
    std::unique_ptr<ON_Brep> sphere(ON_BrepSphere(ON_Sphere(ON_origin, 10)));
    dn::MeshSettings ms;
    ms.maxDeviation = 0.2;
    const ON_Mesh mesh = dn::closedMesh(*sphere, ms);
    CHECK(mesh.FaceCount() > 50);
    const auto me = s.doc.add(mesh);
    const auto ln = s.doc.add(ON_LineCurve(P(-6, -2, 15), P(6, 3, 15)));
    s.pull({ln}, {me});
    const auto r = s.made(2);
    CHECK(!s.run.active() && r.size() == 1);
    if (r.size() != 1) return;
    ON_SimpleArray<ON_3dPoint> pts;
    CHECK(r[0]->IsPolyline(&pts) > 2);
    bool on = true;
    for (int i = 0; i < pts.Count(); ++i) {
        on = on && dn::nearestOnMesh(mesh, pts[i]).distance < tol;
        if (i > 0) on = on && dn::nearestOnMesh(mesh, 0.5 * (pts[i] + pts[i - 1])).distance < tol;  // the segments too
    }
    CHECK(on);
}

TEST(pull_loose_keeps_control_points_and_options_are_remembered)
{
    Session s;
    const auto sp = addSphere(s.doc, 10);
    ON_3dPoint cv[4] = {P(-6, 0, 12), P(-2, 2, 13), P(2, -2, 13), P(6, 0, 12)};
    ON_NurbsCurve n(3, false, 4, 4);
    for (int i = 0; i < 4; ++i) n.SetCV(i, cv[i]);
    n.MakeClampedUniformKnotVector();
    const auto c = s.doc.add(n);
    s.pull({c}, {sp}, {"Loose", "DeleteInput"});
    const auto r = s.made(1);
    CHECK(r.size() == 1 && !s.doc.find(c));
    if (r.size() == 1) {
        const auto* m = ON_NurbsCurve::Cast(r[0]);
        CHECK(m && m->CVCount() == 4);
        bool on = true;
        for (int i = 0; m && i < 4; ++i) {
            ON_3dPoint q;
            m->GetCV(i, q);
            on = on && std::abs(ON_3dVector(q).Length() - 10) < 1e-6;
        }
        CHECK(on);
    }
    // Both options stay on for the next Pull; switched back off there, they are remembered off once it is done.
    s.run.typed("Pull");
    CHECK(s.run.promptLine().find("DeleteInput=Yes") != std::string::npos && s.run.promptLine().find("Loose=Yes") != std::string::npos);
    s.run.typed("Loose");
    s.run.typed("DeleteInput");
    s.run.input(dn::Input::escape());
    s.run.typed("Pull");
    CHECK(s.run.promptLine().find("DeleteInput=Yes") != std::string::npos);  // Esc did not remember the change
    s.run.input(dn::Input::escape());
    const auto other = s.doc.add(ON_LineCurve(P(-3, 0, 12), P(3, 0, 12)));
    s.pull({other}, {sp}, {"Loose", "DeleteInput"});
    CHECK(s.doc.find(other) != nullptr);
    s.run.typed("Pull");
    CHECK(s.run.promptLine().find("DeleteInput=No") != std::string::npos && s.run.promptLine().find("Loose=No") != std::string::npos);
    s.run.input(dn::Input::escape());
}

TEST(pull_points_to_nearest)
{
    Session s;
    const auto sp = addSphere(s.doc, 10);
    const auto pt = s.doc.add(ON_Point(P(0, 0, 20)));
    s.pull({pt}, {sp});
    const auto* q = s.doc.objects().size() == 3 ? ON_Point::Cast(s.doc.objects().back().geometry.get()) : nullptr;
    CHECK(q && q->point.DistanceTo(P(0, 0, 10)) < 1e-6);
}

TEST(interp_5_on_cylinder_through_four_points)
{
    Session s;
    const double tol = s.doc.absoluteTolerance();
    const auto cy = addCylinder(s.doc, 10, 10);
    const ON_3dPoint picks[4] = {P(10, 0, 1), P(0, 10, 4), P(-10, 0, 3), P(0, -10, 8)};
    s.run.typed("InterpCrvOnSrf");
    s.run.input(dn::Input::pickedFace(cy, 0, picks[0]));
    for (const ON_3dPoint& p : picks) s.run.input(dn::Input::picked(p));
    s.run.typed("");
    const auto r = s.made(1);
    CHECK(!s.run.active() && r.size() == 1);
    if (r.size() != 1) return;
    for (const ON_3dPoint& p : picks) CHECK(distToCurve(*r[0], p) < tol);
    CHECK(everywhere(*r[0], 500, [&](const ON_3dPoint& q) { return std::abs(ON_2dVector(q.x, q.y).Length() - 10) < tol; }));
    CHECK(r[0]->PointAtStart().DistanceTo(picks[0]) < tol && r[0]->PointAtEnd().DistanceTo(picks[3]) < tol);
}

TEST(interp_6_closed_undo_and_escape)
{
    const ON_3dPoint picks[4] = {P(10, 0, 2), P(0, 10, 4), P(-10, 0, 6), P(0, -10, 4)};
    {  // Closed: a periodic curve all round the cylinder (across its seam), still on it.
        Session s;
        const auto cy = addCylinder(s.doc, 10, 10);
        s.run.typed("InterpCrvOnSrf");
        s.run.input(dn::Input::pickedFace(cy, 0, picks[0]));
        s.run.typed("Closed");
        for (const ON_3dPoint& p : picks) s.run.input(dn::Input::picked(p));
        s.run.typed("");
        const auto r = s.made(1);
        CHECK(r.size() == 1);
        if (r.size() == 1) {
            CHECK(r[0]->IsClosed() && r[0]->IsPeriodic());
            for (const ON_3dPoint& p : picks) CHECK(distToCurve(*r[0], p) < s.doc.absoluteTolerance());
            CHECK(everywhere(*r[0], 500, [&](const ON_3dPoint& q) {
                return std::abs(ON_2dVector(q.x, q.y).Length() - 10) < s.doc.absoluteTolerance();
            }));
        }
    }
    {  // Undo takes back the last point.
        Session s;
        const auto cy = addCylinder(s.doc, 10, 10);
        s.run.typed("InterpCrvOnSrf");
        s.run.input(dn::Input::pickedFace(cy, 0, picks[0]));
        for (const ON_3dPoint& p : picks) s.run.input(dn::Input::picked(p));
        s.run.typed("Undo");
        s.run.typed("");
        const auto r = s.made(1);
        CHECK(r.size() == 1);
        if (r.size() == 1) {
            CHECK(r[0]->PointAtEnd().DistanceTo(picks[2]) < 1e-3);
            CHECK(distToCurve(*r[0], picks[3]) > 1);
        }
    }
    {  // Esc: nothing made.
        Session s;
        const auto cy = addCylinder(s.doc, 10, 10);
        s.run.typed("InterpCrvOnSrf");
        s.run.input(dn::Input::pickedFace(cy, 0, picks[0]));
        for (const ON_3dPoint& p : picks) s.run.input(dn::Input::picked(p));
        s.run.input(dn::Input::escape());
        CHECK(!s.run.active() && s.doc.objects().size() == 1);
    }
}

TEST(pull_steps_take_only_their_kinds)
{
    // 2026-11-14, the user: Pull's first step took a surface. Step 1 takes curves and points, step 2 surfaces,
    // polysurfaces and meshes; clicks and boxes pass over the rest.
    dn::Document doc;
    dn::CommandRunner run(doc);
    run.typed("Pull");
    const unsigned first = run.prompt().selectKinds;
    ON_LineCurve line(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0));
    ON_Point pt(ON_3dPoint(0, 0, 0));
    ON_PlaneSurface plane(ON_Plane::World_xy);
    plane.SetExtents(0, ON_Interval(0, 1));
    plane.SetExtents(1, ON_Interval(0, 1));
    ON_Brep srf;
    ON_Surface* face = static_cast<ON_Surface*>(plane.Duplicate());
    srf.Create(face);
    ON_Mesh mesh(1, 4, false, false);
    CHECK(dn::selectKindAllows(first, line) && dn::selectKindAllows(first, pt));
    CHECK(!dn::selectKindAllows(first, srf) && !dn::selectKindAllows(first, mesh));
    doc.add(line);
    doc.setSelection({doc.objects().back().id});
    run.input(dn::Input::enter());
    const unsigned second = run.prompt().selectKinds;
    CHECK(dn::selectKindAllows(second, srf) && dn::selectKindAllows(second, mesh));
    CHECK(!dn::selectKindAllows(second, line) && !dn::selectKindAllows(second, pt));
    run.input(dn::Input::escape());
    // A step without a filter takes everything.
    CHECK(dn::selectKindAllows(dn::SelectAnyKind, srf) && dn::selectKindAllows(dn::SelectAnyKind, line));
}

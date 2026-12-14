// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Project (docs/commands/project.md).
#include <cmath>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    std::vector<const ON_Curve*> made(std::size_t skip) const
    {
        std::vector<const ON_Curve*> v;
        std::size_t i = 0;
        for (const auto& o : doc.objects())
            if (i++ >= skip)
                if (const auto* c = ON_Curve::Cast(o.geometry.get())) v.push_back(c);
        return v;
    }
    // Run Project on curves `cs` and targets `ts` (in the current construction plane).
    void project(const std::vector<dn::ObjectId>& cs, const std::vector<dn::ObjectId>& ts, std::initializer_list<const char*> options = {})
    {
        doc.setSelection(cs);
        run.typed("Project");
        for (const char* o : options) run.typed(o);
        doc.setSelection(ts);
        run.typed("");
    }
};

dn::ObjectId addPlane(dn::Document& doc, double size, double z = 0)
{
    auto* ps = new ON_PlaneSurface(ON_Plane(P(0, 0, z), ON_3dVector(0, 0, 1)));
    ps->SetExtents(0, ON_Interval(-size / 2, size / 2), true);
    ps->SetExtents(1, ON_Interval(-size / 2, size / 2), true);
    ON_Brep b;
    b.Create(reinterpret_cast<ON_Surface*&>(ps));
    return doc.add(b);
}
// Every point of `c` within `tol` of the sphere of radius r about the origin.
bool onSphere(const ON_Curve& c, double r, double tol)
{
    for (int i = 0; i <= 50; ++i)
        if (std::abs(ON_3dVector(c.PointAt(c.Domain().ParameterAt(i / 50.0))).Length() - r) > tol) return false;
    return true;
}
}  // namespace

TEST(project_1_circle_onto_plane)
{
    Session s;
    const auto pl = addPlane(s.doc, 20);
    const auto c = s.doc.add(ON_ArcCurve(ON_Circle(ON_Plane(P(0, 0, 5), ON_3dVector(0, 0, 1)), 3)));
    s.project({c}, {pl});
    const auto r = s.made(2);
    CHECK(!s.run.active() && r.size() == 1);
    if (r.size() == 1) {
        bool ok = r[0]->IsClosed();
        for (int i = 0; i <= 20 && ok; ++i) {
            const ON_3dPoint q = r[0]->PointAt(r[0]->Domain().ParameterAt(i / 20.0));
            ok = std::abs(q.z) < 1e-3 && std::abs(ON_2dVector(q.x, q.y).Length() - 3) < 1e-3;
        }
        CHECK(ok);
    }
    CHECK(s.doc.find(c) && s.doc.selected().size() == 1);  // the original stays; the new curve is selected
}

TEST(project_2_onto_sphere_both_sides)
{
    Session s;
    s.type({"Sphere", "0,0,0", "10"});
    const auto sphere = s.doc.objects().back().id;
    const auto c = s.doc.add(ON_ArcCurve(ON_Circle(ON_Plane(P(0, 0, 20), ON_3dVector(0, 0, 1)), 6)));
    s.project({c}, {sphere});
    const auto r = s.made(2);
    CHECK(r.size() == 2);
    bool ok = r.size() == 2;
    for (const auto* x : r) ok = ok && onSphere(*x, 10, 1e-3);
    CHECK(ok);
}

TEST(project_3_only_the_part_on_the_surface)
{
    Session s;
    const auto pl = addPlane(s.doc, 10);
    const auto l = s.doc.add(ON_LineCurve(P(-20, 0, 3), P(20, 0, 3)));
    s.project({l}, {pl});
    const auto r = s.made(2);
    CHECK(r.size() == 1);
    if (r.size() == 1) CHECK(std::abs(dn::arcLength(*r[0], r[0]->Domain().Min(), r[0]->Domain().Max()) - 10) < 1e-3);
}

TEST(project_4_over_box_faces)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "5"});
    const auto box = s.doc.objects().back().id;
    // A line across the top, past both sides: viewed from the front (y), it crosses top and bottom?
    // From the top: it lands on the top and the bottom faces.
    const auto l = s.doc.add(ON_LineCurve(P(-5, 5, 20), P(15, 5, 20)));
    s.project({l}, {box});
    CHECK(s.made(2).size() == 2);  // top and bottom
    // From the front view, a horizontal line at mid height lands on the front and back faces.
    Session t;
    t.type({"Box", "0,0", "10,10", "5"});
    const auto box2 = t.doc.objects().back().id;
    const auto l2 = t.doc.add(ON_LineCurve(P(2, -10, 2.5), P(8, -10, 2.5)));
    t.run.setCPlane(ON_Plane(P(0, 0, 0), ON_3dVector(1, 0, 0), ON_3dVector(0, 0, 1)));  // the Front view: normal along -y
    t.project({l2}, {box2});
    const auto r = t.made(2);
    CHECK(r.size() == 2);
    bool ok = r.size() == 2;
    for (const auto* c : r) ok = ok && (std::abs(c->PointAtStart().y) < 1e-6 || std::abs(c->PointAtStart().y - 10) < 1e-6);
    CHECK(ok);
}

TEST(project_5_two_curves_two_targets)
{
    Session s;
    const auto p1 = addPlane(s.doc, 20, 0);
    const auto p2 = addPlane(s.doc, 20, -5);
    const auto a = s.doc.add(ON_LineCurve(P(-3, 0, 5), P(3, 0, 5)));
    const auto b = s.doc.add(ON_LineCurve(P(0, -3, 5), P(0, 3, 5)));
    s.project({a, b}, {p1, p2});
    CHECK(s.made(4).size() == 4);
}

TEST(project_6_miss)
{
    Session s;
    const auto pl = addPlane(s.doc, 10);
    const auto l = s.doc.add(ON_LineCurve(P(20, 0, 3), P(30, 0, 3)));
    s.project({l}, {pl});
    CHECK(!s.run.active() && s.made(2).empty() && s.said.find("Nothing to project") != std::string::npos);
}

TEST(project_7_delete_input)
{
    Session s;
    const auto pl = addPlane(s.doc, 20);
    const auto c = s.doc.add(ON_LineCurve(P(-3, 0, 5), P(3, 0, 5)));
    s.project({c}, {pl}, {"DeleteInput"});
    CHECK(!s.doc.find(c) && s.doc.objects().size() == 2);
    s.type({"Undo"});
    CHECK(s.doc.find(c) && s.doc.objects().size() == 2);
}

TEST(project_8_loose)
{
    Session s;
    s.type({"Sphere", "0,0,0", "10"});
    const auto sphere = s.doc.objects().back().id;
    ON_3dPoint cv[] = {P(-5, -2, 15), P(-3, 2, 15), P(-1, -1, 15), P(1, 2, 15), P(3, -2, 15), P(5, 1, 15)};
    ON_NurbsCurve nc;
    nc.CreateClampedUniformNurbs(3, 4, 6, cv);
    const auto c = s.doc.add(nc);
    s.project({c}, {sphere}, {"Loose"});
    const auto r = s.made(2);
    CHECK(r.size() == 1);
    if (const auto* out = r.empty() ? nullptr : ON_NurbsCurve::Cast(r[0])) {
        CHECK(out->CVCount() == 6);
        bool on = true;
        for (int i = 0; i < 6; ++i) {
            ON_3dPoint q;
            out->GetCV(i, q);
            on = on && std::abs(ON_3dVector(q).Length() - 10) < 1e-3 && q.z > 0;  // the nearer (upper) side
        }
        CHECK(on);
    }
}

TEST(project_10_file)
{
    Session s;
    const auto pl = addPlane(s.doc, 20);
    const auto c = s.doc.add(ON_ArcCurve(ON_Circle(ON_Plane(P(0, 0, 5), ON_3dVector(0, 0, 1)), 3)));
    s.project({c}, {pl});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_project.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    CHECK(back.objects().size() == 3);
    std::filesystem::remove(path);
}

TEST(project_tilted_box_free_form_loop)
{
    // A box tilted 40 degrees about y, and a free-form closed curve above it running over the top face's
    // edge onto a side: the pieces traced on each face must join into valid, closed loops (user's case,
    // 2026-11-08: tiny gaps between traced pieces made the top loop invalid, so it was lost).
    Session s;
    s.type({"Box", "0,0", "20,20", "10"});
    const auto box = s.doc.objects().back().id;
    s.doc.setSelection({box});
    s.type({"Rotate3D", "0,0,0", "0,10,0", "40"});
    // Inside the box's outline seen from above (x 0..21.7, y 0..20), across the edge between the top
    // face and the tilted side.
    ON_3dPoint cv[] = {P(4, 4, 40), P(11, 2, 40), P(19, 5, 40), P(18, 15, 40), P(11, 18, 40), P(3, 14, 40)};
    ON_NurbsCurve nc;
    nc.CreatePeriodicUniformNurbs(3, 4, 6, cv);
    const auto c = s.doc.add(nc);
    s.project({c}, {box});
    const auto r = s.made(2);
    CHECK(r.size() >= 2);
    bool ok = !r.empty();
    for (const auto* x : r) ok = ok && x->IsValid() && x->IsClosed();
    CHECK(ok);
    CHECK(s.said.find("invalid") == std::string::npos);
}

#include "core/CurveTools.h"
TEST(join_closes_hairline_gaps_between_free_form_pieces)
{
    // Two free-form halves of a loop whose ends miss by 3e-10 (as numerically traced pieces do): joined,
    // the loop must be valid and closed (user's case, 2026-11-08: the projected loop was dropped).
    ON_3dPoint a[] = {P(0, 0), P(3, 4), P(7, 4), P(10, 0)};
    ON_3dPoint b[] = {P(10, 3e-10), P(7, -4), P(3, -4), P(0, -3e-10)};
    ON_NurbsCurve ca, cb;
    ca.CreateClampedUniformNurbs(3, 4, 4, a);
    cb.CreateClampedUniformNurbs(3, 4, 4, b);
    const auto j = dn::joinCurves({&ca, &cb}, 0.001);
    CHECK(j.curves.size() == 1);
    if (j.curves.size() == 1) CHECK(j.curves[0]->IsValid() && j.curves[0]->IsClosed());
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card B-A (docs/commands/buttons_finish.md): the toolbar buttons that run a command with an option, each run the way its
// button runs it (the command's name and the option) and checked.
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/History.h"
#include "core/commands/SphereCommand.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double tol = 1e-6) { return std::abs(a - b) <= tol; }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    std::vector<std::pair<std::string, double>> ops;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        dn::CommandContext::CameraInfo cam;
        cam.perspective = true;
        cam.eye = ON_3dPoint(100, -80, 60);
        cam.target = ON_3dPoint::Origin;
        run.setCameraInfo([cam] { return std::optional<dn::CommandContext::CameraInfo>(cam); });
        run.setViewActions([this](const std::string& op, double v) {
            ops.emplace_back(op, v);
            return true;
        });
    }
    // The button: the command started with its option.
    void button(const char* command, const char* option) { CHECK(run.start(command, option)); }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId newest() const
    {
        dn::ObjectId id = 0;
        for (const auto& o : doc.objects()) id = std::max(id, o.id);
        return id;
    }
    ON_BoundingBox box(dn::ObjectId id) const { return doc.find(id)->geometry->BoundingBox(); }
    dn::ObjectId curve(const ON_3dPoint& a, const ON_3dPoint& b) { return doc.add(ON_LineCurve(a, b)); }
    size_t count() const { return doc.objects().size(); }
    bool asked(const std::string& op, double v) const
    {
        for (const auto& o : ops)
            if (o.first == op && std::abs(o.second - v) < 1e-9) return true;
        return false;
    }
};

bool sameBox(const ON_BoundingBox& b, const ON_3dPoint& lo, const ON_3dPoint& hi, double tol = 1e-3)
{
    return b.m_min.DistanceTo(lo) < tol && b.m_max.DistanceTo(hi) < tol;
}
}  // namespace

// Hide A / Show A, Hide C / Show C: objects hidden into a set come back with that set only.
TEST(buttons_finish_hide_show_sets)
{
    Session s;
    const auto a = s.curve(P(0, 0), P(1, 0)), b = s.curve(P(0, 1), P(1, 1)), c = s.curve(P(0, 2), P(1, 2));
    s.doc.setSelection({a, b});
    s.button("Hide", "A");
    CHECK(s.doc.find(a)->hidden && s.doc.find(b)->hidden && !s.doc.find(c)->hidden);
    s.doc.setSelection({c});
    s.button("Hide", "C");
    CHECK(s.doc.find(c)->hidden);
    s.button("Show", "A");
    CHECK(!s.doc.find(a)->hidden && !s.doc.find(b)->hidden && s.doc.find(c)->hidden);
    CHECK(has(s.said, "2 objects of set A shown."));
    s.button("Show", "A");
    CHECK(has(s.said, "Set A has no hidden objects."));
    s.button("Show", "C");
    CHECK(!s.doc.find(c)->hidden);
    // One undo step each.
    CHECK(s.doc.undo() && s.doc.find(c)->hidden);
}

// Box, Diagonal: two opposite corners (one above the construction plane) make the box; two on it give the base, then
// the height.
TEST(buttons_finish_box_diagonal)
{
    Session s;
    s.button("Box", "Diagonal");
    s.type({"10,5,3", "0,0,0"});
    CHECK(!s.run.active());
    CHECK(sameBox(s.box(s.newest()), P(0, 0, 0), P(10, 5, 3)));
    s.button("Box", "Diagonal");
    s.type({"20,0,0", "30,5,0"});
    CHECK(s.run.active());
    s.type({"4"});
    CHECK(sameBox(s.box(s.newest()), P(20, 0, 0), P(30, 5, 4)));
    CHECK(ON_Brep::Cast(s.doc.find(s.newest())->geometry.get())->IsSolid());
    s.button("Box", "Diagonal");
    s.type({"0,0,0", "0,5,5"});
    CHECK(s.run.active() && has(s.said, "must differ along both directions"));
    s.run.input(dn::Input::escape());
}

// Sphere: 4Point through four points; FitPoints to the selected points (refused in one plane); AroundCurve and
// Tangent with their equator drawn as Circle draws it.
TEST(buttons_finish_spheres)
{
    {
        Session s;
        s.button("Sphere", "4Point");
        s.type({"10,0,0", "-10,0,0", "0,10,0", "0,0,10"});
        CHECK(sameBox(s.box(s.newest()), P(-10, -10, -10), P(10, 10, 10)));
        s.button("Sphere", "4Point");
        s.type({"1,0,0", "0,1,0", "-1,0,0", "0,-1,0"});  // in one plane: refused, the fourth asked again
        CHECK(s.run.active() && has(s.said, "lie in one plane"));
        s.run.input(dn::Input::escape());
    }
    {
        Session s;
        std::vector<dn::ObjectId> pts;
        for (const ON_3dPoint& p : {P(5, 1, 2), P(-3, 1, 2), P(1, 5, 2), P(1, -3, 2), P(1, 1, 6), P(1, 1, -2)})
            pts.push_back(s.doc.add(ON_Point(p)));
        s.doc.setSelection(pts);
        s.button("Sphere", "FitPoints");
        CHECK(!s.run.active());
        CHECK(sameBox(s.box(s.newest()), P(-3, -3, -2), P(5, 5, 6)));
        CHECK(has(s.said, "Sphere fitted to 6 points"));
        const auto fit = dn::SphereCommand::fitSphere({P(0, 0), P(1, 0), P(0, 1), P(1, 1), P(2, 3)});
        CHECK(!fit);  // all in one plane
    }
    {
        Session s;
        const auto ln = s.curve(P(0, 0, 0), P(20, 0, 0));
        s.button("Sphere", "AroundCurve");
        s.run.input(dn::Input::pickedCurve(ln, P(10, 0, 0)));
        s.type({"3"});
        CHECK(sameBox(s.box(s.newest()), P(7, -3, -3), P(13, 3, 3)));
        CHECK(s.count() == 2);  // the sphere, no circle left behind
    }
    {
        Session s;
        const auto l1 = s.curve(P(-10, 5, 0), P(10, 5, 0)), l2 = s.curve(P(-10, -5, 0), P(10, -5, 0));
        s.button("Sphere", "Tangent");
        s.run.input(dn::Input::pickedCurve(l1, P(0, 5, 0)));
        s.run.input(dn::Input::pickedCurve(l2, P(0, -5, 0)));
        s.type({"5"});
        CHECK(sameBox(s.box(s.newest()), P(-5, -5, -5), P(5, 5, 5)));
        CHECK(s.count() == 3);
    }
}

// Ellipse / Ellipsoid, AroundCurve: square to the curve where it was picked.
TEST(buttons_finish_around_curve)
{
    Session s;
    const auto ln = s.curve(P(0, 0, 0), P(20, 0, 0));
    s.button("Ellipse", "AroundCurve");
    s.run.input(dn::Input::pickedCurve(ln, P(10, 0, 0)));
    s.type({"4", "2"});
    CHECK(!s.run.active());
    CHECK(sameBox(s.box(s.newest()), P(10, -4, -2), P(10, 4, 2)));
    s.button("Ellipsoid", "AroundCurve");
    s.run.input(dn::Input::pickedCurve(ln, P(10, 0, 0)));
    s.type({"4", "2", "6"});
    CHECK(sameBox(s.box(s.newest()), P(4, -4, -2), P(16, 4, 2)));
}

// DimRotated, Continue: dimensions one after another along the same line until Enter.
TEST(buttons_finish_dim_rotated_continue)
{
    Session s;
    s.button("DimRotated", "Continue");
    s.type({"0", "0,0", "10,0", "0,5", "25,0", "40,0"});
    CHECK(s.run.active());
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active() && s.count() == 3 && has(s.said, "3 dimensions made."));
    CHECK(s.doc.undo() && s.count() == 0);  // one undo step
}

// History, Record Yes / No ("Record Yes" written as two words on the button); HistoryUpdate All.
TEST(buttons_finish_history)
{
    Session s;
    dn::historySettings() = dn::HistorySettings{};
    s.button("History", "Record Yes");
    CHECK(dn::historySettings().record && !has(s.said, "Unknown option"));
    s.button("History", "Record No");
    CHECK(!dn::historySettings().record);
    s.button("History", "Lock=Yes");
    CHECK(dn::historySettings().lock);
    s.button("History", "Lock=No");
    CHECK(!dn::historySettings().lock);
    // Two lofted surfaces with history, Update off, both parents moved: HistoryUpdate All brings both up to date.
    std::vector<dn::ObjectId> kids, rails;
    for (int k = 0; k < 2; ++k) {
        ON_NurbsCurve a, b;
        ON_Circle(ON_Plane(P(30 * k, 0, 0), ON_3dVector::ZAxis), 5).GetNurbForm(a);
        ON_Circle(ON_Plane(P(30 * k, 0, 10), ON_3dVector::ZAxis), 5).GetNurbForm(b);
        const auto ca = s.doc.add(a), cb = s.doc.add(b);
        dn::historySettings().record = true;
        s.doc.setSelection({ca, cb});
        s.run.typed("Loft");
        s.run.input(dn::Input::enter());
        kids.push_back(s.newest());
        rails.push_back(cb);
    }
    CHECK(dn::hasHistory(*s.doc.find(kids[0])) && dn::hasHistory(*s.doc.find(kids[1])));
    dn::historySettings().update = false;
    for (auto id : rails) {
        s.doc.beginUndo("Move");
        std::unique_ptr<ON_Geometry> g(s.doc.find(id)->geometry->Duplicate());
        const ON_Xform xf = ON_Xform::TranslationTransformation(ON_3dVector(0, 0, 5));
        g->Transform(xf);
        s.doc.replace(id, *g, &xf);
        s.doc.endUndo();
    }
    CHECK(near(s.box(kids[0]).m_max.z, 10) && near(s.box(kids[1]).m_max.z, 10));
    s.doc.clearSelection();
    s.button("HistoryUpdate", "All");
    CHECK(!s.run.active());
    CHECK(near(s.box(kids[0]).m_max.z, 15, 1e-3) && near(s.box(kids[1]).m_max.z, 15, 1e-3));
    CHECK(has(s.said, "2 objects updated."));
    dn::historySettings() = dn::HistorySettings{};
}

// Layer, Current (asks for the layer) and Layer, On All (one undo step).
TEST(buttons_finish_layer)
{
    Session s;
    s.type({"-Layer", "New", "Walls"});
    s.run.input(dn::Input::enter());
    const int walls = int(s.doc.layers().size()) - 1;
    s.button("Layer", "Current");
    CHECK(s.run.active());
    s.type({"Walls"});
    CHECK(!s.run.active() && s.doc.currentLayer() == walls);
    s.doc.setCurrentLayer(0);
    dn::Layer l = s.doc.layers()[size_t(walls)];
    l.visible = false;
    s.doc.setLayer(walls, l);
    s.button("Layer", "On, All");
    CHECK(s.doc.layers()[size_t(walls)].visible);
    CHECK(s.doc.undo() && !s.doc.layers()[size_t(walls)].visible);
}

// Rebuild, SelectMasterCurve: the selected curves take the picked curve's point count and degree; the master stays.
TEST(buttons_finish_rebuild_master)
{
    Session s;
    ON_3dPointArray a, b;
    for (int i = 0; i <= 6; ++i) a.Append(P(5 * i, (i % 2) * 5));
    for (int i = 0; i <= 3; ++i) b.Append(P(10 * i, 10 + (i % 2) * 5));
    ON_NurbsCurve ma, mb;
    ma.CreateClampedUniformNurbs(3, 4, a.Count(), a.Array());
    mb.CreateClampedUniformNurbs(3, 2, b.Count(), b.Array());
    const auto master = s.doc.add(ma), other = s.doc.add(mb);
    s.doc.setSelection({other});
    s.button("Rebuild", "SelectMasterCurve");
    CHECK(s.run.active());
    s.run.input(dn::Input::pickedCurve(master, P(15, 0)));
    CHECK(has(s.said, "Master curve: 7 points, degree 3."));
    s.run.input(dn::Input::enter());
    const auto* n = ON_NurbsCurve::Cast(s.doc.find(other)->geometry.get());
    CHECK(n && n->CVCount() == 7 && n->Degree() == 3);
    CHECK(ON_NurbsCurve::Cast(s.doc.find(master)->geometry.get())->CVCount() == 7);
}

// WalkAbout's buttons: one step or a step size each, without WalkAbout running; typed while it runs, it goes on.
// Turntable, One cycle: asks the window for one turn.
TEST(buttons_finish_walk_and_turntable)
{
    Session s;
    s.button("WalkAbout", "Walk forward");
    CHECK(!s.run.active() && s.asked("walkstep", 0));
    s.button("WalkAbout", "Elevator down");
    CHECK(s.asked("walkstep", 5));
    s.button("WalkAbout", "step size medium large");
    CHECK(s.asked("walksize", 0.02));
    s.button("WalkAbout", "step size custom");
    CHECK(s.run.active());
    s.type({"50"});
    CHECK(!s.run.active() && s.asked("walksize", -50));
    s.type({"WalkAbout"});
    CHECK(s.run.active());
    s.type({"Walk left"});
    CHECK(s.run.active() && s.asked("walkstep", 2));
    s.run.input(dn::Input::escape());
    s.button("Turntable", "One cycle");
    CHECK(s.run.active() && s.asked("turntable:start", 1));
    s.run.input(dn::Input::enter());  // the window ends it after one turn
    CHECK(!s.run.active() && has(s.said, "One turn done."));
}

// NewLayout "1 Detail" / "4 details", Layout "four details" / "one detail", Detail "Add".
TEST(buttons_finish_layouts)
{
    Session s;
    s.button("NewLayout", "1 Detail");
    CHECK(has(s.said, "1 detail.") && s.doc.pages().size() == 1);
    s.button("NewLayout", "4 details");
    CHECK(has(s.said, "4 details.") && s.doc.pages().size() == 2);
    s.button("Layout", "four details");
    s.button("Layout", "one detail");
    CHECK(s.doc.pages().size() == 4);
    const size_t before = s.count();
    s.button("Detail", "Add");
    CHECK(s.run.active());
    s.type({"20,20", "120,90"});
    CHECK(!s.run.active() && s.count() == before + 1);
}

// ClippingSections Dir=X / Y / CPlane / Custom: a new clipping plane through the point given, its section shown.
TEST(buttons_finish_clipping_sections_dir)
{
    Session s;
    const ON_3dPoint corners[8] = {P(0, 0, 0), P(10, 0, 0), P(10, 10, 0), P(0, 10, 0), P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10)};
    std::unique_ptr<ON_Brep> cube(ON_BrepBox(corners));
    s.doc.add(*cube);
    s.button("ClippingSections", "Dir=X");
    s.type({"5,5,5"});
    CHECK(!s.run.active());
    ON_BoundingBox b = s.box(s.newest());
    CHECK(near(b.m_min.x, 5) && near(b.m_max.x, 5) && b.m_min.y < 0 && b.m_max.y > 10);
    s.button("ClippingSections", "Dir=Y");
    s.type({"5,4,5"});
    b = s.box(s.newest());
    CHECK(near(b.m_min.y, 4) && near(b.m_max.y, 4));
    s.button("ClippingSections", "Dir=CPlane");
    s.type({"5,5,3"});
    b = s.box(s.newest());
    CHECK(near(b.m_min.z, 3) && near(b.m_max.z, 3));
    s.button("ClippingSections", "Dir=Custom");
    s.type({"0,0", "10,10"});
    b = s.box(s.newest());
    CHECK(!s.run.active() && b.m_max.z > 10 && b.m_min.z < 0);
    CHECK(has(s.said, "showing its section"));
}

// MatchSrf, Multiple Matches: two pairs of edges in one run, then Enter; one undo step for both.
TEST(buttons_finish_match_srf_multiple)
{
    Session s;
    auto plate = [&](double x0, double y0, double z) {
        auto* n = new ON_NurbsSurface(3, false, 4, 4, 4, 4);
        n->MakeClampedUniformKnotVector(0, 1.0);
        n->MakeClampedUniformKnotVector(1, 1.0);
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j) n->SetCV(i, j, P(x0 + 10.0 * i / 3, y0 + 10.0 * j / 3, z));
        ON_Brep b;
        ON_Surface* srf = n;
        b.Create(srf);
        return s.doc.add(b);
    };
    const auto a = plate(0, 0, 0), right = plate(10.5, 0, 1), top = plate(0, 10.5, 1);
    auto edgeNear = [&](dn::ObjectId id, double x, double y) {
        const ON_Brep* b = ON_Brep::Cast(s.doc.find(id)->geometry.get());
        int best = -1;
        double bd = 1e9;
        for (int i = 0; i < b->m_E.Count(); ++i) {
            const ON_3dPoint m = b->m_E[i].PointAt(b->m_E[i].Domain().Mid());
            const double d = std::hypot(m.x - x, m.y - y);
            if (d < bd) bd = d, best = i;
        }
        return best;
    };
    s.button("MatchSrf", "Multiple Matches");  // Curvature, the default (left as it is for the other tests)
    s.run.input(dn::Input::pickedEdge(a, edgeNear(a, 10, 5), ON_3dPoint::UnsetPoint));
    s.run.input(dn::Input::pickedEdge(right, edgeNear(right, 10.5, 5), ON_3dPoint::UnsetPoint));
    s.run.input(dn::Input::enter());
    CHECK(s.run.active());  // on to the next pair
    s.run.input(dn::Input::pickedEdge(a, edgeNear(a, 5, 10), ON_3dPoint::UnsetPoint));
    s.run.input(dn::Input::pickedEdge(top, edgeNear(top, 5, 10.5), ON_3dPoint::UnsetPoint));
    s.run.input(dn::Input::enter());
    CHECK(s.run.active());
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active() && has(s.said, "2 edges matched."));
    const ON_BoundingBox b = s.box(a);
    CHECK(near(b.m_max.x, 10.5, 1e-3) && near(b.m_max.y, 10.5, 1e-3) && near(b.m_max.z, 1, 1e-3));
    CHECK(s.doc.undo() && near(s.box(a).m_max.x, 10, 1e-6));
}

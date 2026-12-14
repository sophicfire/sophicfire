// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// One-shot object snaps (docs/commands/osnap_oneshot.md, section 5), with a top-view projection as in test_snap.cpp.
// `Desk` does what the window does with them: a word typed while a command asks for a point goes to the one-shots, the
// cursor's point comes from OneShotSnaps::at, and a click's points from OneShotSnaps::take go to the command.
#include <cmath>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/OneShotSnap.h"
#include "core/Snap.h"
#include "testing.h"

namespace {
// Top view at 10 px per unit, origin at (100,100), screen y pointing down.
const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(100 + 10 * p.x, 100 - 10 * p.y); };
ON_2dPoint screen(double x, double y) { return top(ON_3dPoint(x, y, 0)); }
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double tol = 1e-6) { return a.IsValid() && a.DistanceTo(b) <= tol; }

struct Desk {
    dn::Document doc;
    dn::CommandRunner runner{doc};
    dn::OneShotSnaps oneShot;
    dn::SnapSettings settings;  // the ticked snaps
    std::string said;
    Desk()
    {
        runner.onMessage([this](const std::string& m) { said += m + "\n"; });
        runner.onPromptChanged([this] {
            if (!runner.active() || !dn::promptWantsPoint(runner.prompt())) oneShot.clear();  // as the window does
        });
    }
    // A word on the command line.
    void type(const std::string& text)
    {
        const dn::OneShot k = dn::oneShotFor(text);
        if (k != dn::OneShot::None) {
            std::string m;
            if (!runner.active()) said += std::string(dn::oneShotName(k)) + ": only while picking a point\n";
            else {
                oneShot.type(k, runner.prompt(), m);
                said += m + "\n";
            }
            return;
        }
        if (runner.active() && oneShot.active())
            if (const auto p = oneShot.typedPoint(text, runner.cplane(), runner.lastPoint(), &doc)) {
                give(oneShot.take(*p, query(std::nullopt), m_last));
                return;
            }
        runner.typed(text);
    }
    dn::OneShotQuery query(std::optional<ON_2dPoint> at) const
    {
        dn::OneShotQuery q;
        q.doc = &doc;
        if (at) {
            q.project = top;
            q.cursor = *at;
            q.plain = ON_3dPoint((at->x - 100) / 10, (100 - at->y) / 10, 0);
        }
        q.settings = settings;
        q.last = runner.lastPoint();
        return q;
    }
    // Where the cursor's point is at world (x, y) moved by (dx, dy) pixels.
    dn::OneShotPoint at(double x, double y, double dx = 0, double dy = 0) const
    {
        const ON_2dPoint s = screen(x, y) + ON_2dVector(dx, dy);
        if (oneShot.active()) return oneShot.at(query(s));
        dn::OneShotPoint r;
        r.snap = dn::findSnap(doc, top, s, settings, runner.lastPoint());
        r.point = r.snap ? r.snap.point : query(s).plain;
        return r;
    }
    void click(double x, double y, double dx = 0, double dy = 0)
    {
        const ON_2dPoint s = screen(x, y) + ON_2dVector(dx, dy);
        const dn::OneShotPoint r = at(x, y, dx, dy);
        if (!oneShot.active()) {
            runner.input(dn::Input::picked(r.point));
            return;
        }
        give(oneShot.take(r.point, query(s), m_last));
    }
    void give(const std::vector<ON_3dPoint>& pts)
    {
        for (const ON_3dPoint& p : pts) runner.input(dn::Input::picked(p));
    }
    // The last curve made.
    const ON_Curve* lastCurve() const
    {
        const ON_Curve* c = nullptr;
        for (const dn::Object& o : doc.objects())
            if (const auto* cc = ON_Curve::Cast(o.geometry.get())) c = cc;
        return c;
    }
    size_t count() const { return doc.objects().size(); }
    std::string m_last;
};
}  // namespace

TEST(osnap_oneshot_names)
{
    CHECK(dn::oneShotFor("End") == dn::OneShot::End);
    CHECK(dn::oneShotFor("end") == dn::OneShot::End);
    CHECK(dn::oneShotFor("Endobjectsnap") == dn::OneShot::End);
    CHECK(dn::oneShotFor("_Mid") == dn::OneShot::Mid);
    CHECK(dn::oneShotFor("Midpointobjectsnap") == dn::OneShot::Mid);
    CHECK(dn::oneShotFor("PerpendicularFromobjectsnap") == dn::OneShot::PerpFrom);
    CHECK(dn::oneShotFor("Multipleobjectsnaps") == dn::OneShot::Multiple);
    CHECK(dn::oneShotFor("MultipleOsnaps") == dn::OneShot::Multiple);
    CHECK(dn::oneShotFor("NoSnapobjectsnap") == dn::OneShot::NoSnap);
    CHECK(dn::oneShotFor("OnPolysurfaceobjectsnap") == dn::OneShot::OnPolysrf);
    CHECK(dn::oneShotFor("Line") == dn::OneShot::None);
    CHECK(dn::oneShotMenu().size() == 23);  // Percentage added in batch 19
    for (dn::OneShot k : dn::oneShotMenu())
        CHECK(dn::oneShotFor(dn::oneShotName(k)) == k && dn::oneShotFor(dn::oneShotCommandName(k)) == k);
}

TEST(osnap_oneshot_1_end_then_back_to_persistent)
{
    Desk d;
    d.settings.on = {dn::SnapKind::Near};
    d.doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)));
    d.runner.start("Line");
    // Near only: close to the end, Near gives a point beside it, not the end.
    const auto before = d.at(10, 0, -3, 0);
    CHECK(before.snap.kind == dn::SnapKind::Near && !near(before.point, ON_3dPoint(10, 0, 0)));
    d.type("End");
    CHECK(d.oneShot.label() == "[End]");
    const auto r = d.at(10, 0, -3, 2);
    CHECK(r.snap.kind == dn::SnapKind::End && near(r.point, ON_3dPoint(10, 0, 0)));
    d.click(10, 0, -3, 2);
    CHECK(!d.oneShot.active());  // used once
    // The next point: Near again, End not.
    const auto after = d.at(10, 0, -3, 0);
    CHECK(after.snap.kind == dn::SnapKind::Near);
    d.click(0, 0, 3, 0);
    const auto* c = d.lastCurve();
    CHECK(c && near(c->PointAtStart(), ON_3dPoint(10, 0, 0)) && near(c->PointAtEnd(), ON_3dPoint(0.3, 0, 0)));
}

TEST(osnap_oneshot_2_mid_cen_quad_int)
{
    Desk d;
    d.settings.on = {dn::SnapKind::Near};
    d.doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)));
    d.doc.add(ON_LineCurve(ON_3dPoint(4, -4, 0), ON_3dPoint(10, 8, 0)));  // crosses the first at (6, 0)
    d.doc.add(ON_ArcCurve(ON_Circle(ON_3dPoint(30, 0, 0), 5)));
    d.runner.start("Line");
    d.type("Mid");
    auto r = d.at(5, 0, 6, 1);
    CHECK(r.snap.kind == dn::SnapKind::Mid && near(r.point, ON_3dPoint(5, 0, 0)));
    d.type("Cen");  // replaces Mid (not used yet)
    CHECK(d.oneShot.label() == "[Cen]");
    r = d.at(35, 0, 0, 2);  // on the circle: its centre
    CHECK(r.snap.kind == dn::SnapKind::Cen && near(r.point, ON_3dPoint(30, 0, 0)));
    d.type("Quad");
    r = d.at(30, 5, 3, 1);
    CHECK(r.snap.kind == dn::SnapKind::Quad && near(r.point, ON_3dPoint(30, 5, 0)));
    d.type("Int");
    r = d.at(6, 0, 4, 3);
    CHECK(r.snap.kind == dn::SnapKind::Int && near(r.point, ON_3dPoint(6, 0, 0)));
    // Each found exactly with clicks too: a line from the intersection to the circle's centre.
    d.click(6, 0, 4, 3);
    d.type("Cen");
    d.click(35, 0, 0, 2);
    const auto* c = d.lastCurve();
    CHECK(c && near(c->PointAtStart(), ON_3dPoint(6, 0, 0)) && near(c->PointAtEnd(), ON_3dPoint(30, 0, 0)));
    // Nothing of that kind near the cursor: the cursor's own point, no snap (Near is not used meanwhile).
    d.runner.start("Line");
    d.type("Cen");
    r = d.at(5, 0, 0, 3);
    CHECK(!r.snap && near(r.point, ON_3dPoint(5, -0.3, 0)));
}

TEST(osnap_oneshot_2b_knot_and_vertex)
{
    Desk d;
    // A degree-3 curve with an inner knot at 0.5.
    ON_NurbsCurve nc(3, false, 4, 5);
    const double knots[] = {0, 0, 0, 0.5, 1, 1, 1};
    for (int i = 0; i < 7; ++i) nc.SetKnot(i, knots[i]);
    const ON_3dPoint cvs[] = {ON_3dPoint(0, 0, 0), ON_3dPoint(3, 6, 0), ON_3dPoint(6, -6, 0), ON_3dPoint(9, 6, 0), ON_3dPoint(12, 0, 0)};
    for (int i = 0; i < 5; ++i) nc.SetCV(i, cvs[i]);
    d.doc.add(nc);
    const ON_3dPoint k = nc.PointAt(0.5);
    d.runner.start("Line");
    d.type("Knot");
    const auto r = d.at(k.x, k.y, 3, 2);
    CHECK(r.snap.kind == dn::SnapKind::Knot && near(r.point, k));
    CHECK(dn::snapImplemented(dn::SnapKind::Knot));
    // A polyline's corners are its knots.
    Desk p;
    ON_Polyline pl;
    for (const ON_3dPoint& q : {ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0), ON_3dPoint(10, 10, 0)}) pl.Append(q);
    p.doc.add(ON_PolylineCurve(pl));
    p.runner.start("Line");
    p.type("Knot");
    CHECK(p.at(10, 0, -3, 2).snap.kind == dn::SnapKind::Knot);
    CHECK(!p.at(0, 0, 3, 2).snap);  // an end is not a knot
    // Vertex: a mesh's corner, with nothing ticked.
    Desk m;
    m.settings.on.clear();
    ON_Mesh mesh(1, 3, false, false);
    mesh.SetVertex(0, ON_3dPoint(0, 0, 0));
    mesh.SetVertex(1, ON_3dPoint(10, 0, 0));
    mesh.SetVertex(2, ON_3dPoint(0, 10, 0));
    mesh.SetTriangle(0, 0, 1, 2);
    m.doc.add(mesh);
    m.runner.start("Line");
    CHECK(!m.at(10, 0, -3, 2).snap);
    m.type("Vertex");
    const auto v = m.at(10, 0, -3, 2);
    CHECK(v.snap.kind == dn::SnapKind::Vertex && near(v.point, ON_3dPoint(10, 0, 0)));
}

TEST(osnap_oneshot_3_perp_to_a_line)
{
    Desk d;
    d.settings.on = {dn::SnapKind::End};
    d.doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(20, 0, 0)));
    d.runner.start("Line");
    d.type("3,8");
    d.type("Perp");
    const auto r = d.at(7, 0, 0, 2);  // anywhere on the line: its foot
    CHECK(r.snap.kind == dn::SnapKind::Perp && near(r.point, ON_3dPoint(3, 0, 0)));
    d.click(7, 0, 0, 2);
    const auto* c = d.lastCurve();
    CHECK(c != nullptr);
    if (!c) return;
    const ON_3dVector v = c->PointAtEnd() - c->PointAtStart();
    CHECK(std::abs(v * ON_3dVector::XAxis) < 1e-9 && near(c->PointAtEnd(), ON_3dPoint(3, 0, 0)));
}

TEST(osnap_oneshot_4_between)
{
    Desk d;
    d.runner.start("Line");
    d.type("Between");
    CHECK(d.oneShot.label() == "[Between: first point]");
    d.type("0,0");
    CHECK(d.oneShot.label() == "[Between: second point]");
    d.type("10,0");
    CHECK(!d.oneShot.active());
    CHECK(d.runner.lastPoint() && near(*d.runner.lastPoint(), ON_3dPoint(5, 0, 0)));
    d.type("5,7");
    const auto* c = d.lastCurve();
    CHECK(c && near(c->PointAtStart(), ON_3dPoint(5, 0, 0)));
    // Between inside Between: the middle of (0,0) and the middle of (10,0)-(10,10).
    d.runner.start("Line");
    d.type("Between");
    d.type("0,0");
    d.type("Between");
    CHECK(d.oneShot.label() == "[Between › Between: first point]");
    d.type("10,0");
    d.type("10,10");
    CHECK(d.runner.lastPoint() && near(*d.runner.lastPoint(), ON_3dPoint(5, 2.5, 0)));
    // With clicks, snapped by the ticked snaps.
    Desk e;
    e.settings.on = {dn::SnapKind::End};
    e.doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)));
    e.runner.start("Line");
    e.type("Between");
    e.click(0, 0, 2, 2);
    e.click(10, 0, -2, 2);
    CHECK(e.runner.lastPoint() && near(*e.runner.lastPoint(), ON_3dPoint(5, 0, 0)));
}

TEST(osnap_oneshot_5_from_then_relative)
{
    Desk d;
    d.runner.start("Line");
    d.type("1,1");
    d.type("From");
    CHECK(d.oneShot.label() == "[From: base point]");
    d.type("10,0");
    CHECK(d.oneShot.fromBase() && near(*d.oneShot.fromBase(), ON_3dPoint(10, 0, 0)));
    d.type("@0,5");
    const auto* c = d.lastCurve();
    CHECK(c && near(c->PointAtStart(), ON_3dPoint(1, 1, 0)) && near(c->PointAtEnd(), ON_3dPoint(10, 5, 0)));
    CHECK(!d.oneShot.active());
    // From, then Mid for the base (section 4.4): the base is the middle of the line, the point relative to it.
    Desk e;
    e.doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)));
    e.settings.on = {dn::SnapKind::End};
    e.runner.start("Line");
    e.type("From");
    e.type("Mid");
    CHECK(e.oneShot.label() == "[From › Mid]");
    e.click(5, 0, 6, 2);
    CHECK(e.oneShot.fromBase() && near(*e.oneShot.fromBase(), ON_3dPoint(5, 0, 0)));
    e.type("@0,3");
    CHECK(e.runner.lastPoint() && near(*e.runner.lastPoint(), ON_3dPoint(5, 3, 0)));
}

TEST(osnap_oneshot_6_along_line)
{
    Desk d;
    d.runner.start("Line");
    d.type("AlongLine");
    d.type("0,0");
    d.type("10,10");
    CHECK(d.oneShot.label() == "[AlongLine]");
    const auto r = d.at(5, 4);
    CHECK(near(r.point, ON_3dPoint(4.5, 4.5, 0)));
    // Guides: the line drawn long, and the label beside the cursor.
    dn::Preview pv;
    d.oneShot.decorate(pv, r.point);
    CHECK(pv.guides.size() == 1 && pv.labels.size() == 1 && pv.labels[0].second == "[AlongLine]");
    d.click(5, 4);
    CHECK(d.runner.lastPoint() && near(*d.runner.lastPoint(), ON_3dPoint(4.5, 4.5, 0)));
    CHECK(!d.oneShot.active());
    // On the line's extension too.
    d.type("AlongLine");
    d.type("0,0");
    d.type("10,10");
    d.click(20, 21);
    const auto* c = d.lastCurve();
    CHECK(c && near(c->PointAtEnd(), ON_3dPoint(20.5, 20.5, 0)));
}

TEST(osnap_oneshot_6b_along_parallel)
{
    Desk d;
    d.runner.start("Line");
    d.type("AlongParallel");
    d.type("0,0");
    d.type("10,10");  // the direction
    d.type("0,5");    // where the parallel line passes
    const auto r = d.at(5, 4);
    CHECK(near(r.point, ON_3dPoint(2, 7, 0)));
    d.click(5, 4);
    CHECK(d.runner.lastPoint() && near(*d.runner.lastPoint(), ON_3dPoint(2, 7, 0)));
}

TEST(osnap_oneshot_7_multiple_osnaps)
{
    Desk d;
    d.settings.on = {dn::SnapKind::Near};
    ON_Polyline pl;
    for (const ON_3dPoint& p : {ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0), ON_3dPoint(10, 10, 0), ON_3dPoint(0, 10, 0)}) pl.Append(p);
    d.doc.add(ON_PolylineCurve(pl));
    d.runner.start("Polyline");
    d.type("MultipleOsnaps");
    d.type("End");
    CHECK(d.oneShot.multiple() && d.oneShot.label() == "[Multiple End]");
    d.click(0, 0, 3, 3);
    d.click(10, 0, -3, 3);
    d.click(10, 10, -3, -3);
    CHECK(d.oneShot.active());  // still on
    CHECK(d.at(0, 10, 3, 3).snap.kind == dn::SnapKind::End);
    d.runner.typed("");  // Enter: done
    const auto* c = d.lastCurve();
    ON_Polyline got;
    CHECK(c && c->IsPolyline(&got) == 3);
    CHECK(got.Count() == 3 && near(got[0], ON_3dPoint(0, 0, 0)) && near(got[1], ON_3dPoint(10, 0, 0)) &&
          near(got[2], ON_3dPoint(10, 10, 0)));
    CHECK(!d.oneShot.active());  // the command ended
    // More kinds at once with MultipleOsnaps; typed again: off, the one-shots dropped.
    d.runner.start("Line");
    d.type("MultipleOsnaps");
    d.type("End");
    d.type("Mid");
    CHECK(d.oneShot.label() == "[Multiple End+Mid]");
    CHECK(d.at(5, 0, 2, 2).snap.kind == dn::SnapKind::Mid);
    d.type("MultipleOsnaps");
    CHECK(!d.oneShot.active());
}

TEST(osnap_oneshot_8_not_at_a_point_prompt)
{
    Desk d;
    d.doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)));
    const size_t n = d.count();
    d.type("End");  // no command
    CHECK(d.said.find("only while picking a point") != std::string::npos);
    CHECK(!d.runner.active() && !d.oneShot.active() && d.count() == n && !d.doc.canUndo());
    // A command selecting objects: not taken either.
    d.said.clear();
    d.runner.start("Move");
    CHECK(d.runner.active() && d.runner.prompt().selectObjects);
    std::string m;
    CHECK(!d.oneShot.type(dn::OneShot::End, d.runner.prompt(), m));
    CHECK(m.find("only while a point is asked for") != std::string::npos && !d.oneShot.active());
}

TEST(osnap_oneshot_nosnap_and_esc)
{
    Desk d;
    d.settings.on = {dn::SnapKind::End};
    d.doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)));
    d.runner.start("Line");
    d.type("NoSnap");
    auto r = d.at(10, 0, -3, 2);
    CHECK(!r.snap && near(r.point, ON_3dPoint(9.7, -0.2, 0)));
    d.click(10, 0, -3, 2);
    CHECK(d.at(10, 0, -3, 2).snap.kind == dn::SnapKind::End);  // the next point snaps again
    // Even with Osnap off, a one-shot End works.
    d.settings.enabled = false;
    d.type("End");
    CHECK(d.at(10, 0, -3, 2).snap.kind == dn::SnapKind::End);
    d.oneShot.clear();  // Esc
    CHECK(!d.oneShot.active() && !d.at(10, 0, -3, 2).snap);
}

TEST(osnap_oneshot_on_crv_and_perp_from)
{
    Desk d;
    d.doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(20, 0, 0)));
    d.doc.add(ON_ArcCurve(ON_Circle(ON_3dPoint(0, 30, 0), 5)));
    d.runner.start("Line");
    d.type("OnCrv");
    CHECK(d.oneShot.label() == "[OnCrv: pick a curve]");
    d.click(4, 0, 0, 2);  // picks the line
    CHECK(d.oneShot.label() == "[OnCrv]");
    auto r = d.at(7, 3);  // far off: still on the line
    CHECK(near(r.point, ON_3dPoint(7, 0, 0)));
    d.click(7, 3);
    CHECK(d.runner.lastPoint() && near(*d.runner.lastPoint(), ON_3dPoint(7, 0, 0)));
    d.oneShot.clear();
    d.runner.start("Line");  // the Line above still waits for its end
    d.oneShot.clear();
    // PerpFrom: the line starts on the circle, square to it, towards the point clicked next.
    d.runner.start("Line");
    d.type("PerpFrom");
    d.click(5, 30, 2, 0);  // the circle
    d.click(15, 30);
    const auto* c = d.lastCurve();
    CHECK(c && near(c->PointAtStart(), ON_3dPoint(5, 30, 0)) && near(c->PointAtEnd(), ON_3dPoint(15, 30, 0)));
    // TanFrom: from the circle, tangent, to a point (0, 30 + 10): the touching point is where the radius is square to it.
    d.runner.start("Line");
    d.type("TanFrom");
    d.click(3.5, 33.5, 2, 0);
    d.click(0, 40);
    c = d.lastCurve();
    CHECK(c != nullptr);
    if (c) {
        const ON_3dVector radius = c->PointAtStart() - ON_3dPoint(0, 30, 0), along = c->PointAtEnd() - c->PointAtStart();
        CHECK(std::abs(radius.Length() - 5) < 1e-6 && std::abs(radius * along) < 1e-6 && near(c->PointAtEnd(), ON_3dPoint(0, 40, 0)));
    }
}

TEST(osnap_oneshot_tan_to_free_form)
{
    // Tan to a free-form curve (findSnap only knows circles): worked out on the curve under the cursor.
    Desk d;
    ON_NurbsCurve nc(3, false, 3, 3);
    nc.MakeClampedUniformKnotVector();
    const ON_3dPoint cvs[] = {ON_3dPoint(0, 0, 0), ON_3dPoint(10, 10, 0), ON_3dPoint(20, 0, 0)};  // a parabola, top at (10, 5)
    for (int i = 0; i < 3; ++i) nc.SetCV(i, cvs[i]);
    d.doc.add(nc);
    d.runner.start("Line");
    d.type("10,7.5");  // the tangents from here touch at x = 10 -+ sqrt(50)
    d.type("Tan");
    const auto r = d.at(3, 2.55, 0, 0);  // the cursor on the curve near the left one
    CHECK(r.snap.kind == dn::SnapKind::Tan && std::abs(r.point.x - (10 - std::sqrt(50.0))) < 1e-6);
    // The curve is y = x - x^2/20 (slope 1 - x/10): the line from (10,7.5) to the point found has that slope there.
    const ON_3dPoint p = r.point;
    const double slope = 1 - p.x / 10;
    CHECK(std::abs((7.5 - p.y) - slope * (10 - p.x)) < 1e-6);
}

TEST(osnap_oneshot_on_srf)
{
    Desk d;
    // A plain square plane at z = 2.
    ON_PlaneSurface ps(ON_Plane(ON_3dPoint(0, 0, 2), ON_3dVector::ZAxis));
    ps.SetExtents(0, ON_Interval(0, 10));
    ps.SetExtents(1, ON_Interval(0, 10));
    ON_Brep sq;
    ON_Surface* srf = new ON_PlaneSurface(ps);
    sq.Create(srf);
    d.doc.add(sq);
    d.runner.start("Line");
    d.type("OnSrf");
    d.click(5, 5);  // picks the face
    CHECK(d.oneShot.label() == "[OnSrf]");
    const auto r = d.at(3, 4);
    CHECK(near(r.point, ON_3dPoint(3, 4, 2), 1e-6));
    const auto off = d.at(14, 4);  // off it: its nearest point
    CHECK(near(off.point, ON_3dPoint(10, 4, 2), 1e-6));
    d.click(3, 4);
    CHECK(d.runner.lastPoint() && near(*d.runner.lastPoint(), ON_3dPoint(3, 4, 2), 1e-6));
}

// Batch 19 (docs/commands/analysis_annotation.md, section 5, test 11): Percentage on a line 100 long, picked near its
// start: 25 typed gives the point 25 from the start; the cursor goes in 1 % steps; picked near the end, it measures
// from the end.
TEST(osnap_oneshot_percentage)
{
    CHECK(dn::oneShotFor("Percentage") == dn::OneShot::Percentage);
    Desk d;
    d.doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)));
    d.runner.start("Line");
    d.type("Percentage");
    CHECK(d.oneShot.active());
    d.click(2, 0);  // the curve, near its start
    CHECK(d.oneShot.active() && d.count() == 1);
    const auto r = d.at(3.33, 0);
    CHECK(near(r.point, ON_3dPoint(3.3, 0, 0), 1e-9));  // 33 %
    CHECK(d.oneShot.label().find("33%") != std::string::npos);
    d.type("25");
    CHECK(!d.oneShot.active());
    CHECK(near(*d.runner.lastPoint(), ON_3dPoint(2.5, 0, 0), 1e-9));
    // Again, picked near the end: 10 % is 1 from the end.
    d.type("Percentage");
    d.click(9, 0);
    d.type("10%");
    const auto* c = d.lastCurve();
    CHECK(d.count() == 2 && c && near(c->PointAtStart(), ON_3dPoint(2.5, 0, 0)) && near(c->PointAtEnd(), ON_3dPoint(9, 0, 0), 1e-9));
}

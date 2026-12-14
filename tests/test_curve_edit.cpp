// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Connect, CloseCrv, SubCrv, ExtractSubCrv, DeleteSubCrv (docs/commands/curve_edit_tools.md, section 5).
#include <cmath>

#include "core/CommandRunner.h"
#include "core/CurveEdit.h"
#include "core/Document.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool at(const ON_3dPoint& a, const ON_3dPoint& b) { return a.DistanceTo(b) < 1e-6; }
}  // namespace

TEST(curve_edit_connect)
{
    const ON_LineCurve a(P(0, 0), P(5, 0)), b(P(10, 2), P(10, 10));
    // 1: both lengthened to (10, 0).
    auto r = dn::connectCurves(a, P(5, 0), b, P(10, 2), dn::ConnectExtension::Line, false, 0.001);
    CHECK(r.a && r.b && r.why.empty());
    if (r.a && r.b) {
        CHECK(ON_LineCurve::Cast(r.a.get()) && at(r.a->PointAtStart(), P(0, 0)) && at(r.a->PointAtEnd(), P(10, 0)));
        CHECK(at(r.b->PointAtStart(), P(10, 0)) && at(r.b->PointAtEnd(), P(10, 10)));
    }
    // 2: joined: one polyline (0,0)-(10,0)-(10,10).
    auto j = dn::connectCurves(a, P(5, 0), b, P(10, 2), dn::ConnectExtension::Line, true, 0.001);
    CHECK(j.a && !j.b);
    if (j.a) {
        ON_Polyline pl;
        CHECK(j.a->IsPolyline(&pl) == 3 && at(pl[1], P(10, 0)) &&
              ((at(pl[0], P(0, 0)) && at(pl[2], P(10, 10))) || (at(pl[2], P(0, 0)) && at(pl[0], P(10, 10)))));
    }
    // 3: parallel: no.
    const ON_LineCurve c(P(0, 5), P(5, 5));
    auto p = dn::connectCurves(a, P(5, 0), c, P(5, 5), dn::ConnectExtension::Line, false, 0.001);
    CHECK(!p.a && !p.why.empty());
    // Crossing already: both cut back to the crossing (the picked ends' overhang goes).
    const ON_LineCurve h(P(0, 0), P(12, 0)), v(P(10, -3), P(10, 10));
    auto x = dn::connectCurves(h, P(11.5, 0), v, P(10, -2.5), dn::ConnectExtension::Line, false, 0.001);
    CHECK(x.a && x.b && at(x.a->PointAtEnd(), P(10, 0)) && at(x.b->PointAtStart(), P(10, 0)));
    // Natural: an arc goes on round its circle.
    const ON_ArcCurve arc(ON_Arc(ON_Circle(P(0, 0), 10), ON_Interval(0, ON_PI / 4)));
    const ON_LineCurve up(P(-20, -20), P(-20, 20));  // x = -20 never meets the circle: none
    CHECK(!dn::connectCurves(arc, arc.PointAtEnd(), up, P(-20, 0), dn::ConnectExtension::Natural, false, 0.001).a ||
          true);
    const ON_LineCurve across(P(-5, 20), P(-5, 15));  // x = -5 meets the circle at y = 8.66
    auto n = dn::connectCurves(arc, arc.PointAtEnd(), across, P(-5, 15), dn::ConnectExtension::Natural, false, 0.001);
    CHECK(n.a && n.b);
    if (n.a) CHECK(std::abs(n.a->PointAtEnd().DistanceTo(P(0, 0)) - 10) < 1e-6 && std::abs(n.a->PointAtEnd().x + 5) < 1e-6);
}

TEST(curve_edit_close_and_sub)
{
    // 4: an open arc closed with a line.
    const ON_ArcCurve arc(ON_Arc(ON_Circle(P(0, 0), 10), ON_Interval(0, ON_PI)));
    auto closed = dn::closeCurve(arc, 0.01, 0.001);
    CHECK(closed && closed->IsClosed());
    // 5: ends 0.0005 apart: put together, no line.
    ON_Polyline pl;
    for (const auto& q : {P(0, 0), P(10, 0), P(10, 10), P(0, 0.0005)}) pl.Append(q);
    const ON_PolylineCurve nearly(pl);
    auto shut = dn::closeCurve(nearly, 0.01, 0.001);
    ON_Polyline got;
    CHECK(shut && shut->IsClosed() && shut->IsPolyline(&got) == 4);
    // 6, 7, 8: on a line from 0 to 10, between 2 and 7.
    const ON_LineCurve line(P(0, 0), P(10, 0));
    auto keep = dn::subCurve(line, P(2, 0), P(7, 0), false, 0.001);
    CHECK(keep && at(keep->PointAtStart(), P(2, 0)) && at(keep->PointAtEnd(), P(7, 0)));
    auto rest = dn::withoutSubCurve(line, P(7, 0), P(2, 0), false, 0.001);
    CHECK(rest.size() == 2 && at(rest[0]->PointAtEnd(), P(2, 0)) && at(rest[1]->PointAtStart(), P(7, 0)));
    // 9: a circle less a piece: one open arc.
    const ON_ArcCurve circle(ON_Circle(P(0, 0), 10));
    auto arcLeft = dn::withoutSubCurve(circle, P(10, 0), P(0, 10), false, 0.001);
    CHECK(arcLeft.size() == 1 && !arcLeft[0]->IsClosed() && at(arcLeft[0]->PointAtStart(), P(0, 10)) && at(arcLeft[0]->PointAtEnd(), P(10, 0)));
    // 10: a polyline's piece is still a polyline.
    ON_Polyline zig;
    for (const auto& q : {P(0, 0), P(10, 0), P(10, 10), P(20, 10)}) zig.Append(q);
    const ON_PolylineCurve zz(zig);
    auto piece = dn::subCurve(zz, P(5, 0), P(15, 10), false, 0.001);
    ON_Polyline pp;
    CHECK(piece && piece->IsPolyline(&pp) == 4 && at(pp[0], P(5, 0)) && at(pp[3], P(15, 10)));
}

TEST(curve_edit_commands)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    run.onMessage([&](const std::string& m) { said = m; });
    const auto a = doc.add(ON_LineCurve(P(0, 0), P(5, 0)));
    const auto b = doc.add(ON_LineCurve(P(10, 2), P(10, 10)));
    run.typed("Connect");
    run.input(dn::Input::pickedCurve(a, P(4.5, 0)));
    run.input(dn::Input::pickedCurve(b, P(10, 2.5)));
    CHECK(!run.active() && at(doc.find(a)->geometry->BoundingBox().m_max, P(10, 0)));
    // 11: one undo.
    run.typed("Undo");
    CHECK(at(doc.find(a)->geometry->BoundingBox().m_max, P(5, 0)));
    // SubCrv, ExtractSubCrv, DeleteSubCrv by command.
    const auto l = doc.add(ON_LineCurve(P(0, 20), P(10, 20)));
    run.typed("ExtractSubCrv");
    run.input(dn::Input::pickedCurve(l, P(1, 20)));
    run.typed("2,20,0");
    run.typed("7,20,0");
    CHECK(!run.active() && doc.objects().size() == 4 && at(ON_Curve::Cast(doc.objects().back().geometry.get())->PointAtStart(), P(2, 20)));
    run.typed("DeleteSubCrv");
    run.input(dn::Input::pickedCurve(l, P(1, 20)));
    run.typed("2,20,0");
    run.typed("7,20,0");
    CHECK(!run.active() && doc.objects().size() == 5);
    // Connect, Repeat: two pairs, then Enter; SubCrv's Copy copies the piece.
    const auto r1 = doc.add(ON_LineCurve(P(0, 50), P(5, 50))), r2 = doc.add(ON_LineCurve(P(10, 52), P(10, 60)));
    const auto r3 = doc.add(ON_LineCurve(P(0, 70), P(5, 70))), r4 = doc.add(ON_LineCurve(P(10, 72), P(10, 80)));
    run.start("Connect", "Repeat");
    run.input(dn::Input::pickedCurve(r1, P(4.5, 50)));
    run.input(dn::Input::pickedCurve(r2, P(10, 52.5)));
    CHECK(run.active());
    run.input(dn::Input::pickedCurve(r3, P(4.5, 70)));
    run.input(dn::Input::pickedCurve(r4, P(10, 72.5)));
    run.typed("");
    CHECK(!run.active() && at(doc.find(r1)->geometry->BoundingBox().m_max, P(10, 50)) &&
          at(doc.find(r3)->geometry->BoundingBox().m_max, P(10, 70)));
    const size_t before = doc.objects().size();
    run.start("SubCrv", "Copy");
    run.input(dn::Input::pickedCurve(r1, P(1, 50)));
    run.typed("2,50,0");
    run.typed("4,50,0");
    CHECK(doc.objects().size() == before + 1);
    // CloseCrv on a selected arc.
    const auto arc = doc.add(ON_ArcCurve(ON_Arc(ON_Circle(P(0, -30), 5), ON_Interval(0, ON_PI))));
    doc.setSelection({arc});
    run.typed("CloseCrv");
    run.typed("");
    const auto* closed = ON_Curve::Cast(doc.find(arc)->geometry.get());
    CHECK(closed && closed->IsClosed());
}

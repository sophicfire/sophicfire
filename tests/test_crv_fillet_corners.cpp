// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// FilletCorners (docs/commands/crv_fillet_corners.md, section 5).
#include <cmath>
#include <memory>

#include "core/CommandRunner.h"
#include "core/CurveCorners.h"
#include "core/CurveTools.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

ON_PolylineCurve poly(std::initializer_list<ON_3dPoint> pts)
{
    ON_3dPointArray a;
    for (const auto& p : pts) a.Append(p);
    return ON_PolylineCurve(a);
}

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    const ON_Curve* curve(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
    }
    // FilletCorners on these curves with this radius ("" for the remembered one).
    void corners(std::vector<dn::ObjectId> ids, const char* radius)
    {
        doc.setSelection(ids);
        type({"FilletCorners", radius});
        if (run.active()) run.input(dn::Input::escape());
    }
};

// Every joint of `c` smooth (the same point, the same direction), all round when closed; arcs of radius `r` counted.
bool smooth(const ON_Curve& c, double r, int& arcs)
{
    auto segs = dn::explodeCurve(c, 1e-6);
    arcs = 0;
    for (const auto& s : segs) {
        ON_Arc arc;
        if (s->IsArc(nullptr, &arc, 1e-6) && std::abs(arc.Radius() - r) < 1e-6) ++arcs;
    }
    const size_t n = segs.size();
    for (size_t i = 0; i + 1 < n || (c.IsClosed() && i < n); ++i) {
        const ON_Curve &a = *segs[i], &b = *segs[(i + 1) % n];
        if (a.PointAtEnd().DistanceTo(b.PointAtStart()) > 1e-6) return false;
        if ((a.TangentAt(a.Domain().Max()) - b.TangentAt(b.Domain().Min())).Length() > 1e-6) return false;
    }
    return true;
}

// The length of a curve of lines and arcs.
double length(const ON_Curve& c)
{
    double len = 0;
    for (const auto& s : dn::explodeCurve(c, 1e-6)) {
        ON_Arc arc;
        len += s->IsArc(nullptr, &arc, 1e-9) ? arc.Length() : s->PointAtStart().DistanceTo(s->PointAtEnd());
    }
    return len;
}

}  // namespace

TEST(crv_fillet_corners_1_3_rectangle_and_open)
{
    Session s;
    const auto rect = s.doc.add(poly({P(0, 0), P(10, 0), P(10, 6), P(0, 6), P(0, 0)}));
    s.corners({rect}, "1");
    const ON_Curve* c = s.curve(rect);
    int arcs = 0;
    CHECK(c && c->IsClosed() && std::abs(length(*c) - (32 - 8 + 2 * ON_PI)) < 1e-6);
    CHECK(c && smooth(*c, 1, arcs) && arcs == 4);
    CHECK(s.said.find("4 corners filleted.") != std::string::npos);

    const auto open = s.doc.add(poly({P(0, 0), P(10, 0), P(10, 10), P(20, 10)}));
    s.corners({open}, "2");
    c = s.curve(open);
    CHECK(c && !c->IsClosed() && c->PointAtStart().DistanceTo(P(0, 0)) < 1e-9 && c->PointAtEnd().DistanceTo(P(20, 10)) < 1e-9);
    CHECK(c && smooth(*c, 2, arcs) && arcs == 2);
}

TEST(crv_fillet_corners_4_too_large)
{
    Session s;
    // The side from (10,0) to (10,1) is 1 long with a right angle at each end: radius 2 does not fit there.
    const auto id = s.doc.add(poly({P(0, 0), P(10, 0), P(10, 1), P(20, 1), P(20, 10)}));
    s.corners({id}, "2");
    int arcs = 0;
    const ON_Curve* c = s.curve(id);
    CHECK(c && arcs == 0 && c->IsValid());
    dn::CornersResult r = dn::filletCorners(poly({P(0, 0), P(10, 0), P(10, 1), P(20, 1), P(20, 10)}), 2, 0.001, ON_PI / 180);
    CHECK(r.corners == 3 && r.filleted == 1 && r.skipped == 2 && std::abs(r.largest - 0.5) < 1e-3);
    CHECK(s.said.find("1 corner filleted; 2 skipped") != std::string::npos && s.said.find("largest that fits: 0.5") != std::string::npos);
    // The corner at (20,1) is round, the two at the short side still sharp.
    auto segs = dn::explodeCurve(*c, 1e-6);
    CHECK(segs.size() == 5);
}

TEST(crv_fillet_corners_5_8_arcs_3d_nurbs)
{
    // 5: a line running smoothly into an arc: nothing to do.
    {
        Session s;
        ON_PolyCurve pc;
        pc.Append(new ON_LineCurve(P(0, 0), P(10, 0)));
        pc.Append(new ON_ArcCurve(ON_Arc(ON_Circle(P(10, 5), 5), ON_Interval(-ON_PI / 2, 0))));
        const auto id = s.doc.add(pc);
        s.corners({id}, "1");
        CHECK(s.said.find("no sharp corners") != std::string::npos);
        CHECK(ON_PolyCurve::Cast(s.curve(id)) && ON_PolyCurve::Cast(s.curve(id))->Count() == 2);
    }
    // 6: a line meeting an arc at a corner: rounded, the arc still an arc of radius 5.
    {
        Session s;
        ON_PolyCurve pc;
        pc.Append(new ON_LineCurve(P(0, 0), P(10, 0)));
        auto* arc = new ON_ArcCurve(ON_Arc(ON_Circle(P(15, 0), 5), ON_Interval(ON_PI / 2, ON_PI)));
        arc->Reverse();  // from (10,0) up round to (15,5)
        pc.Append(arc);
        const auto id = s.doc.add(pc);
        s.corners({id}, "1");
        const ON_Curve* c = s.curve(id);
        int ones = 0, fives = 0;
        CHECK(c && smooth(*c, 1, ones) && ones == 1);
        CHECK(c && smooth(*c, 5, fives) && fives == 1);
    }
    // 7: a polyline in 3D: each arc tangent to both sides.
    {
        Session s;
        const auto id = s.doc.add(poly({P(0, 0, 0), P(10, 0, 0), P(10, 10, 5), P(0, 20, 0)}));
        s.corners({id}, "1.5");
        int arcs = 0;
        CHECK(s.curve(id) && smooth(*s.curve(id), 1.5, arcs) && arcs == 2);
    }
    // 8: a degree-1 NURBS curve (one curve, three points): split at its corner and rounded.
    {
        Session s;
        ON_3dPoint pts[3] = {P(0, 0), P(10, 0), P(10, 10)};
        ON_NurbsCurve n;
        n.CreateClampedUniformNurbs(3, 2, 3, pts, 1.0);
        const auto id = s.doc.add(n);
        s.corners({id}, "1");
        int arcs = 0;
        CHECK(ON_PolyCurve::Cast(s.curve(id)) && smooth(*s.curve(id), 1, arcs) && arcs == 1);
    }
}

TEST(crv_fillet_corners_9_11_many_undo_remembered)
{
    Session s;
    const auto a = s.doc.add(poly({P(0, 0), P(10, 0), P(10, 10)}));
    const auto b = s.doc.add(poly({P(20, 0), P(30, 0), P(30, 10), P(20, 10), P(20, 0)}));
    const auto c = s.doc.add(poly({P(40, 0), P(50, 5), P(60, 0)}));
    s.corners({a, b, c}, "2");
    CHECK(s.said.find("6 corners filleted.") != std::string::npos);
    s.type({"Undo"});
    CHECK(ON_PolylineCurve::Cast(s.curve(a)) && ON_PolylineCurve::Cast(s.curve(b)) && ON_PolylineCurve::Cast(s.curve(c)));
    // 11: the radius is remembered.
    s.doc.setSelection({a});
    s.type({"FilletCorners"});
    CHECK(s.run.prompt().text.find("<2>") != std::string::npos);
    // 10: radius 0 refused, Esc leaves it.
    s.type({"0"});
    CHECK(s.said.find("greater than 0") != std::string::npos && s.run.active());
    s.run.input(dn::Input::escape());
    CHECK(ON_PolylineCurve::Cast(s.curve(a)) != nullptr);
    // A curve without corners.
    const auto circle = s.doc.add(ON_ArcCurve(ON_Circle(P(0, 50), 3)));
    s.corners({circle}, "1");
    CHECK(s.said.find("That curve has no sharp corners.") != std::string::npos);
    // Nothing selected first: asks for curves, then the radius (Enter: the remembered 1, from the circle).
    const auto d = s.doc.add(poly({P(0, 100), P(10, 100), P(10, 110)}));
    s.doc.clearSelection();
    s.type({"FilletCorners"});
    s.doc.setSelection({d});
    s.type({"", ""});
    int arcs = 0;
    CHECK(s.curve(d) && smooth(*s.curve(d), 1, arcs) && arcs == 1);
}

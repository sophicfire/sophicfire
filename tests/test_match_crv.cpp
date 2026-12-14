// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Match (docs/commands/match_crv.md, section 5).
#include <array>
#include <cmath>
#include <memory>

#include "core/CommandRunner.h"
#include "core/Continuity.h"
#include "core/MatchCrv.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::unique_ptr<ON_NurbsCurve> cubic(std::initializer_list<ON_3dPoint> pts, int order = 4)
{
    std::vector<ON_3dPoint> v(pts);
    auto c = std::make_unique<ON_NurbsCurve>();
    c->CreateClampedUniformNurbs(3, order, int(v.size()), v.data(), 1.0);
    return c;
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
    void pick(dn::ObjectId id, const ON_3dPoint& at) { run.input(dn::Input::pickedCurve(id, at)); }
    void pickEdge(dn::ObjectId id, int e, const ON_3dPoint& at) { run.input(dn::Input::pickedEdge(id, e, at)); }
    const ON_Curve* curve(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
    }
    // An option set to a value (typed until the prompt shows it): options are remembered from the last match.
    void set(const std::string& name, const std::string& value)
    {
        for (int i = 0; i < 5; ++i) {
            for (const auto& o : run.prompt().options)
                if (o.name == name && o.value == value) return;
            run.typed(name);
        }
    }
    // Match with these options ("Continuity=Tangency"; the rest as by default), the curve near `pa`, the target near `pb`.
    void begin(std::initializer_list<const char*> opts)
    {
        type({"Match"});
        set("Continuity", "Curvature");
        set("Preserve", "Position");
        set("Average", "No");
        set("Join", "No");
        for (const char* o : opts) {
            const std::string s = o;
            const auto eq = s.find('=');
            set(s.substr(0, eq), s.substr(eq + 1));
        }
    }
    void match(std::initializer_list<const char*> opts, dn::ObjectId a, const ON_3dPoint& pa, dn::ObjectId b, const ON_3dPoint& pb)
    {
        begin(opts);
        pick(a, pa);
        pick(b, pb);
        type({""});
        if (run.active()) run.input(dn::Input::escape());
    }
};

dn::ContinuityLimits strict()
{
    dn::ContinuityLimits l;
    l.distance = 1e-6;
    l.angle = 0.01 * ON_PI / 180;
    l.curvature = 0.01;
    return l;
}

int level(const ON_Curve& a, bool aEnd, const ON_Curve& b, bool bEnd) { return dn::compareCurveEnds(a, aEnd, b, bEnd, strict()).level; }

bool same(const ON_3dPoint& a, const ON_3dPoint& b, double e = 1e-9) { return a.DistanceTo(b) <= e; }
bool sameDir(const ON_3dVector& a, const ON_3dVector& b, double e = 1e-9) { return (a - b).Length() <= e; }

}  // namespace

TEST(match_crv_1_4_continuity_and_preserve)
{
    // A ends at (10, 0.5), B starts at (10.5, 0): a gap.
    const auto a0 = cubic({P(0, 0), P(3, 2), P(7, 3), P(10, 0.5)});
    const auto b0 = cubic({P(10.5, 0), P(13, -2), P(17, -1), P(20, 1)});
    const char* names[] = {"Position", "Tangency", "Curvature"};
    for (int want = 0; want < 3; ++want) {
        Session s;
        const auto a = s.doc.add(*a0), b = s.doc.add(*b0);
        const std::string opt = std::string("Continuity=") + names[want];
        s.match({opt.c_str()}, a, P(9.9, 0.6), b, P(10.6, 0));
        const ON_Curve* ca = s.curve(a);
        CHECK(ca && level(*ca, true, *s.curve(b), false) >= want);
        CHECK(ca && same(ca->PointAtStart(), P(0, 0)));                  // the other end stays (Preserve=Position)
        CHECK(same(s.curve(b)->PointAtStart(), P(10.5, 0)));             // the target is not touched
        if (want == 1 && ca) CHECK(dn::compareCurveEnds(*ca, true, *s.curve(b), false, strict()).angle < 1e-6);  // not folded back
    }
    // 4: Preserve=Tangency keeps the other end's point and direction.
    {
        Session s;
        const auto a = s.doc.add(*a0), b = s.doc.add(*b0);
        const ON_3dVector t0 = a0->TangentAt(a0->Domain().Min());
        s.match({"Preserve=Tangency"}, a, P(9.9, 0.6), b, P(10.6, 0));
        const ON_Curve* ca = s.curve(a);
        CHECK(ca && level(*ca, true, *s.curve(b), false) == 2);
        CHECK(ca && same(ca->PointAtStart(), P(0, 0)) && sameDir(ca->TangentAt(ca->Domain().Min()), t0, 1e-9));
    }
}

TEST(match_crv_5_7_few_points_line_arc)
{
    const auto target = cubic({P(10, 1), P(13, 3), P(16, 2), P(20, 5)});
    // 5: a degree-2 curve with 3 control points, Curvature + Preserve=Tangency: knots added, G2, the other end kept.
    {
        Session s;
        const auto a = s.doc.add(*cubic({P(0, 0), P(5, 4), P(9.5, 0)}, 3)), b = s.doc.add(*target);
        const ON_3dVector t0 = s.curve(a)->TangentAt(0);
        s.match({"Preserve=Tangency"}, a, P(9.5, 0), b, P(10, 1));
        const ON_Curve* ca = s.curve(a);
        CHECK(ca && level(*ca, true, *s.curve(b), false) == 2);
        CHECK(ca && same(ca->PointAtStart(), P(0, 0)) && sameDir(ca->TangentAt(ca->Domain().Min()), t0, 1e-9));
        CHECK(s.said.find("added") != std::string::npos);
    }
    // 6: a line, Tangency: raised to degree 3, tangent.
    {
        Session s;
        const auto a = s.doc.add(ON_LineCurve(P(0, 0), P(9, 0))), b = s.doc.add(*target);
        s.match({"Continuity=Tangency"}, a, P(9, 0), b, P(10, 1));
        const ON_Curve* ca = s.curve(a);
        ON_NurbsCurve n;
        CHECK(ca && ca->GetNurbForm(n) && n.Degree() == 3);
        CHECK(ca && level(*ca, true, *s.curve(b), false) >= 1);
        CHECK(s.said.find("degree 3") != std::string::npos);
    }
    // 7: an arc: refitted without weights, then G2.
    {
        Session s;
        ON_ArcCurve arc(ON_Arc(ON_Circle(P(5, 0), 5), ON_Interval(0, ON_PI)));  // from (10,0) round to (0,0)
        const auto a = s.doc.add(arc), b = s.doc.add(*target);
        s.match({}, a, P(10, 0), b, P(10, 1));
        const ON_Curve* ca = s.curve(a);
        ON_NurbsCurve n;
        CHECK(ca && ca->GetNurbForm(n) && !n.IsRational());
        CHECK(ca && level(*ca, false, *s.curve(b), false) == 2);
        CHECK(s.said.find("without weights") != std::string::npos);
    }
}

TEST(match_crv_8_9_average_join)
{
    const auto a0 = cubic({P(0, 0), P(3, 2), P(7, 3), P(10, 0.5)});
    const auto b0 = cubic({P(10.5, 0), P(13, -2), P(17, -1), P(20, 1)});
    // 8: Average: both move, meeting halfway between the old ends, G2.
    {
        Session s;
        const auto a = s.doc.add(*a0), b = s.doc.add(*b0);
        s.match({"Average=Yes"}, a, P(9.9, 0.6), b, P(10.6, 0));
        const ON_Curve *ca = s.curve(a), *cb = s.curve(b);
        CHECK(ca && cb && same(ca->PointAtEnd(), P(10.25, 0.25), 1e-9) && same(cb->PointAtStart(), P(10.25, 0.25), 1e-9));
        CHECK(ca && cb && level(*ca, true, *cb, false) == 2);
        CHECK(same(ca->PointAtStart(), P(0, 0)) && same(cb->PointAtEnd(), P(20, 1)));
    }
    // 9: Join: one curve; where the two met it is still G2 (the pieces of the joined curve compared).
    {
        Session s;
        const auto a = s.doc.add(*a0), b = s.doc.add(*b0);
        s.match({"Join=Yes"}, a, P(9.9, 0.6), b, P(10.6, 0));
        CHECK(s.doc.objects().size() == 1);
        const auto* pc = ON_PolyCurve::Cast(s.doc.objects().back().geometry.get());
        CHECK(pc && pc->Count() == 2 && pc->IsValid());
        if (pc && pc->Count() == 2) CHECK(level(*pc->SegmentCurve(0), true, *pc->SegmentCurve(1), false) == 2);
    }
}

TEST(match_crv_10_11_edge_polycurve)
{
    // 10: a curve matched to a box edge from (0,0,0) to (10,0,0), near its (10,0,0) end: tangent, leaving along +x.
    {
        Session s;
        const auto box = s.doc.add(*std::unique_ptr<ON_Brep>(ON_BrepBox(std::array<ON_3dPoint, 8>{P(0, 0), P(10, 0), P(10, 10), P(0, 10), P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10)}.data())));
        const auto* brep = ON_Brep::Cast(s.doc.find(box)->geometry.get());
        int edge = -1;
        for (int i = 0; i < brep->m_E.Count(); ++i) {
            const ON_3dPoint p = brep->m_E[i].PointAtStart(), q = brep->m_E[i].PointAtEnd();
            if ((same(p, P(0, 0)) && same(q, P(10, 0))) || (same(q, P(0, 0)) && same(p, P(10, 0)))) edge = i;
        }
        CHECK(edge >= 0);
        const auto a = s.doc.add(*cubic({P(20, 5), P(17, 4), P(13, 3), P(10.5, 0.5)}));
        s.begin({"Continuity=Tangency"});
        s.pick(a, P(10.5, 0.5));
        s.pickEdge(box, edge, P(9.9, 0));
        s.type({""});
        const ON_Curve* ca = s.curve(a);
        CHECK(ca && same(ca->PointAtEnd(), P(10, 0)));
        CHECK(ca && sameDir(ca->TangentAt(ca->Domain().Max()), ON_3dVector(-1, 0, 0), 1e-9));  // continues the edge
        CHECK(s.doc.find(box) != nullptr);
    }
    // 11: a polycurve: only its last piece changes.
    {
        Session s;
        ON_PolyCurve pc;
        pc.Append(new ON_LineCurve(P(0, 0), P(5, 0)));
        pc.Append(cubic({P(5, 0), P(7, 1), P(8, 2), P(9.6, 0.4)}).release());
        const auto a = s.doc.add(pc), b = s.doc.add(*cubic({P(10, 0), P(12, -1), P(15, 0), P(18, 2)}));
        s.match({}, a, P(9.6, 0.4), b, P(10, 0));
        const auto* r = ON_PolyCurve::Cast(s.doc.find(a)->geometry.get());
        CHECK(r && r->Count() == 2);
        if (r && r->Count() == 2) {
            CHECK(same(r->SegmentCurve(0)->PointAtStart(), P(0, 0)) && same(r->SegmentCurve(0)->PointAtEnd(), P(5, 0)));
            CHECK(same(r->SegmentCurve(1)->PointAtStart(), P(5, 0)));
            CHECK(level(*r, true, *s.curve(b), false) == 2);
        }
    }
}

TEST(match_crv_12_closed_escape_undo)
{
    Session s;
    const auto circle = s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 3)));
    const auto a0 = cubic({P(0, 0), P(3, 2), P(7, 3), P(10, 0.5)});
    const auto b0 = cubic({P(10.5, 0), P(13, -2), P(17, -1), P(20, 1)});
    const auto a = s.doc.add(*a0), b = s.doc.add(*b0);
    // A closed curve is refused.
    s.begin({});
    s.pick(circle, P(3, 0));
    CHECK(s.said.find("closed") != std::string::npos);
    s.run.input(dn::Input::escape());
    // Esc after both picks: nothing changes.
    s.begin({});
    s.pick(a, P(9.9, 0.6));
    s.pick(b, P(10.6, 0));
    s.run.input(dn::Input::escape());
    CHECK(same(s.curve(a)->PointAtEnd(), P(10, 0.5)));
    // Matched, then undone in one step.
    s.match({}, a, P(9.9, 0.6), b, P(10.6, 0));
    CHECK(same(s.curve(a)->PointAtEnd(), P(10.5, 0)));
    s.type({"Undo"});
    CHECK(same(s.curve(a)->PointAtEnd(), P(10, 0.5)));
    // Both ends of one open curve: it closes, smoothly.
    {
        Session t;
        const auto c = t.doc.add(*cubic({P(0, 0), P(4, 5), P(8, 6), P(12, 2), P(10, -2), P(1, -1)}));
        t.match({}, c, P(1, -1), c, P(0, 0));
        const ON_Curve* cc = t.curve(c);
        CHECK(cc && same(cc->PointAtStart(), cc->PointAtEnd()));
        CHECK(cc && level(*cc, true, *cc, false) == 2);
    }
    // The core alone: a frame whose curvature is zero (a straight target) gives a curve straight at that end.
    {
        const auto c = cubic({P(0, 0), P(3, 3), P(6, 1), P(9, 1)});
        dn::MatchFrame f{P(10, 0), ON_3dVector(1, 0, 0), ON_3dVector(0, 0, 0)};
        const auto r = dn::matchCurveEnd(*c, true, f, dn::Continuity::Curvature, dn::Preserve::Position, 0.001);
        ON_3dVector T, K;
        ON_3dPoint p;
        ON_3dVector d1, d2;
        CHECK(r.curve != nullptr);
        if (r.curve) {
            r.curve->Ev2Der(r.curve->Domain().Max(), p, d1, d2, -1);
            ON_EvCurvature(d1, d2, T, K);
            CHECK(same(p, P(10, 0)) && K.Length() < 1e-9 && sameDir(T, ON_3dVector(1, 0, 0)));
        }
    }
}

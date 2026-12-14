// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Convert, ConvertToArcs, SimplifyCrv (docs/commands/crv_convert.md, section 5).
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>

#include "core/CommandRunner.h"
#include "core/CurveConvert.h"
#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::unique_ptr<ON_NurbsCurve> cubic(std::vector<ON_3dPoint> v)
{
    auto c = std::make_unique<ON_NurbsCurve>();
    c->CreateClampedUniformNurbs(3, 4, int(v.size()), v.data(), 1.0);
    return c;
}

// The largest distance from points along `a` to `b` and back.
double apart(const ON_Curve& a, const ON_Curve& b)
{
    double worst = 0;
    for (const auto* x : {&a, &b}) {
        const ON_Curve& y = x == &a ? b : a;
        for (int i = 0; i <= 400; ++i) {
            const ON_3dPoint p = x->PointAt(x->Domain().ParameterAt(i / 400.0));
            worst = std::max(worst, p.DistanceTo(y.PointAt(dn::closestParameter(y, p))));
        }
    }
    return worst;
}

int count(const ON_Curve& c, bool arcs)
{
    int n = 0;
    for (const auto& s : dn::explodeCurve(c, 1e-9)) n += (ON_ArcCurve::Cast(s.get()) != nullptr) == arcs;
    return n;
}

// Every joint smooth: the same point, the same direction (within `deg` degrees).
bool tangent(const ON_Curve& c, double deg)
{
    auto segs = dn::explodeCurve(c, 1e-9);
    const size_t n = segs.size();
    for (size_t i = 0; i + 1 < n || (c.IsClosed() && i < n); ++i) {
        const ON_Curve &a = *segs[i], &b = *segs[(i + 1) % n];
        if (a.PointAtEnd().DistanceTo(b.PointAtStart()) > 1e-6) return false;
        const double cosA = a.TangentAt(a.Domain().Max()) * b.TangentAt(b.Domain().Min());
        if (cosA < std::cos(deg * ON_PI / 180)) return false;
    }
    return true;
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
    void set(const std::string& name, const std::string& value)
    {
        for (int i = 0; i < 3; ++i) {
            for (const auto& o : run.prompt().options)
                if (o.name == name && o.value == value) return;
            run.typed(name);
        }
    }
    const ON_Curve* curve(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
    }
};

}  // namespace

TEST(convert_1_3_circle_and_s_curve)
{
    const ON_ArcCurve circle(ON_Circle(P(0, 0), 10));
    dn::ConvertOptions o;
    o.simplifyInput = false;
    // 1: lines within 0.01, about the theoretical count.
    dn::ConvertResult r = dn::convertCurve(circle, o, 0.001);
    CHECK(r.curve && r.curve->IsClosed() && r.arcs == 0);
    CHECK(r.curve && apart(*r.curve, circle) <= 0.0101);
    const double ideal = ON_PI / std::acos(1 - 0.01 / 10);
    CHECK(r.lines >= int(ideal) && r.lines <= int(2.2 * ideal));
    // 2: arcs: radius 10, within 0.01.
    o.arcs = true;
    r = dn::convertCurve(circle, o, 0.001);
    CHECK(r.curve && r.lines == 0 && r.arcs >= 1 && apart(*r.curve, circle) <= 0.0101);
    for (const auto& s : dn::explodeCurve(*r.curve, 1e-9))
        if (const auto* a = ON_ArcCurve::Cast(s.get())) CHECK(std::abs(a->m_arc.Radius() - 10) < 0.01);
    // 3: an S curve by arcs: every piece an arc or line, all tangent, within the tolerance.
    const auto s = cubic({P(0, 0), P(10, 15), P(20, -15), P(30, 0)});
    r = dn::convertCurve(*s, o, 0.001);
    CHECK(r.curve && r.arcs > 2 && apart(*r.curve, *s) <= 0.0101 && tangent(*r.curve, 0.01));
}

TEST(convert_4_8_corners_lengths_3d)
{
    // 4: a line meeting a free-form curve at a right angle: the corner stays, the line as it was.
    ON_PolyCurve pc;
    pc.Append(new ON_LineCurve(P(0, 0), P(10, 0)));
    pc.Append(cubic({P(10, 0), P(10, 5), P(15, 10), P(20, 10)}).release());
    dn::ConvertOptions o;
    dn::ConvertResult r = dn::convertCurve(pc, o, 0.001);
    CHECK(r.curve && apart(*r.curve, pc) <= 0.0101);
    auto segs = dn::explodeCurve(*r.curve, 1e-9);
    CHECK(!segs.empty() && segs[0]->PointAtStart().DistanceTo(P(0, 0)) < 1e-9 && segs[0]->PointAtEnd().DistanceTo(P(10, 0)) < 1e-9);
    o.arcs = true;
    r = dn::convertCurve(pc, o, 0.001);
    segs = dn::explodeCurve(*r.curve, 1e-9);
    CHECK(segs.size() > 2 && segs[0]->PointAtEnd().DistanceTo(P(10, 0)) < 1e-9);
    // The corner is still a right angle (the arcs start along the curve's own direction there).
    CHECK(std::abs(segs[0]->TangentAt(segs[0]->Domain().Max()) * segs[1]->TangentAt(segs[1]->Domain().Min())) < 1e-6);
    // 5: MaxLength 2 on a line 10 long: halved until no piece is longer, 8 of 1.25.
    dn::ConvertOptions m;
    m.maxLength = 2;
    r = dn::convertCurve(ON_LineCurve(P(0, 0), P(10, 0)), m, 0.001);
    CHECK(r.curve && r.lines == 8 && r.curve->PointAtEnd().DistanceTo(P(10, 0)) < 1e-9);
    // 6: AngleTolerance 5: neighbours turn at most 5 degrees.
    dn::ConvertOptions a;
    a.tolerance = 1;  // loose, so the angle decides
    a.angle = 5 * ON_PI / 180;
    a.simplifyInput = false;
    r = dn::convertCurve(ON_ArcCurve(ON_Circle(P(0, 0), 10)), a, 0.001);
    CHECK(r.curve && tangent(*r.curve, 5.0001) && !tangent(*r.curve, 1));
    // 8: a helix by arcs: tangent, within the tolerance.
    std::vector<ON_3dPoint> h;
    for (int i = 0; i <= 24; ++i) h.push_back(P(5 * std::cos(i * ON_PI / 6), 5 * std::sin(i * ON_PI / 6), i * 0.5));
    const auto helix = dn::curveThroughPoints(h, 3, false);
    dn::ConvertOptions ha;
    ha.arcs = true;
    r = dn::convertCurve(*helix, ha, 0.001);
    CHECK(r.curve && apart(*r.curve, *helix) <= 0.0101 && tangent(*r.curve, 0.01));
}

TEST(convert_7_11_12_command)
{
    Session s;
    const auto id = s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 10)));
    // 7: DeleteInput=No: the circle stays, a converted one added.
    s.doc.setSelection({id});
    s.type({"Convert"});
    CHECK(s.said.find("lines") != std::string::npos);  // the preview's count
    s.set("Output", "Lines");
    s.set("SimplifyInput", "Yes");
    s.set("DeleteInput", "No");
    s.type({""});
    CHECK(s.doc.objects().size() == 2 && ON_ArcCurve::Cast(s.curve(id)));
    CHECK(s.said.find("1 curve converted:") != std::string::npos);
    // Replacing (DeleteInput=Yes), then undone in one step.
    s.doc.setSelection({id});
    s.type({"Convert"});
    s.set("DeleteInput", "Yes");
    s.type({"Tolerance", "0.1", ""});
    CHECK(s.doc.objects().size() == 2 && ON_PolylineCurve::Cast(s.curve(id)));
    s.type({"Undo"});
    CHECK(ON_ArcCurve::Cast(s.curve(id)) != nullptr);
    // 12: remembered: the tolerance 0.1.
    s.doc.setSelection({id});
    s.type({"Convert"});
    bool remembered = false;
    for (const auto& o : s.run.prompt().options) remembered = remembered || (o.name == "Tolerance" && o.value == "0.1");
    CHECK(remembered);
    // Esc: nothing changes.
    s.run.input(dn::Input::escape());
    CHECK(ON_ArcCurve::Cast(s.curve(id)) != nullptr);
    // The Convert to arcs button: arcs for that run, Convert's own Output kept.
    s.doc.setSelection({id});
    s.type({"ConvertToArcs", ""});
    CHECK(s.curve(id) && count(*s.curve(id), true) >= 1 && count(*s.curve(id), false) == 0);
    s.type({"Convert"});
    bool lines = false;
    for (const auto& o : s.run.prompt().options) lines = lines || (o.name == "Output" && o.value == "Lines");
    CHECK(lines);
    s.run.input(dn::Input::escape());
    // Back to the defaults for the tests after.
    s.doc.setSelection({id});
    s.type({"Convert"});
    s.set("DeleteInput", "Yes");
    s.type({"Tolerance", "0.01", ""});
}

TEST(convert_9_10_simplify)
{
    // 9: a line and an arc as NURBS, and two lines in a row along one line: true lines and an arc, the lines one.
    ON_PolyCurve pc;
    ON_NurbsCurve l1, l2, arcN;
    ON_LineCurve(P(0, 0), P(5, 0)).GetNurbForm(l1);
    ON_LineCurve(P(5, 0), P(10, 0)).GetNurbForm(l2);
    ON_ArcCurve(ON_Arc(ON_Circle(P(10, 5), 5), ON_Interval(-ON_PI / 2, 0))).GetNurbForm(arcN);
    pc.Append(l1.DuplicateCurve());
    pc.Append(l2.DuplicateCurve());
    pc.Append(arcN.DuplicateCurve());
    dn::SimplifyResult r = dn::simplifyCurve(pc, 0.001);
    CHECK(r.curve && r.lines == 1 && r.arcs == 1 && apart(*r.curve, pc) < 0.001);
    Session s;
    const auto id = s.doc.add(pc);
    s.doc.setSelection({id});
    s.type({"SimplifyCrv"});
    CHECK(s.said.find("1 curve simplified: 1 line, 1 arc.") != std::string::npos);
    // 10: a real free-form curve: nothing.
    const auto free = s.doc.add(*cubic({P(0, 0), P(3, 5), P(7, -2), P(10, 3)}));
    s.doc.setSelection({free});
    s.type({"SimplifyCrv"});
    CHECK(s.said.find("Nothing to simplify.") != std::string::npos);
    // A rational circle as NURBS: a true circle.
    ON_NurbsCurve cn;
    ON_ArcCurve(ON_Circle(P(0, 0), 3)).GetNurbForm(cn);
    r = dn::simplifyCurve(cn, 0.001);
    CHECK(r.curve && ON_ArcCurve::Cast(r.curve.get()) && r.curve->IsClosed());
}

TEST(convert_menu_items_set_the_output)
{
    // Curve > Convert > Curve to Arcs / Curve to Polyline (and the Curve Tools button): the output for that run only.
    Session s;
    const auto id = s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 10)));
    s.doc.setSelection({id});
    s.run.start("Convert", "Curve to arcs");
    bool arcs = false;
    for (const auto& o : s.run.prompt().options) arcs = arcs || (o.name == "Output" && o.value == "Arcs");
    CHECK(arcs);
    s.set("DeleteInput", "No");
    s.type({""});
    CHECK(s.doc.objects().size() == 2 && count(*ON_Curve::Cast(s.doc.objects().back().geometry.get()), true) >= 1);
    // Convert itself still starts with Lines.
    s.doc.setSelection({id});
    s.type({"Convert"});
    bool lines = false;
    for (const auto& o : s.run.prompt().options) lines = lines || (o.name == "Output" && o.value == "Lines");
    CHECK(lines);
    s.run.input(dn::Input::escape());
    s.doc.setSelection({id});
    s.run.start("Convert", "Curve to polyline");
    lines = false;
    for (const auto& o : s.run.prompt().options) lines = lines || (o.name == "Output" && o.value == "Lines");
    CHECK(lines);
    s.set("DeleteInput", "Yes");
    s.type({""});
    CHECK(ON_PolylineCurve::Cast(s.curve(id)) != nullptr);
}

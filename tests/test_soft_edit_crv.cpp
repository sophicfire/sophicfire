// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SoftEditCrv (docs/commands/soft_edit_crv.md, section 5).
#include <cmath>
#include <memory>
#include <string>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/SoftEdit.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::unique_ptr<ON_NurbsCurve> flat(int cvs, double len)
{
    std::vector<ON_3dPoint> v;
    for (int i = 0; i < cvs; ++i) v.push_back(P(len * i / (cvs - 1), 0));
    return dn::curveFromControlPoints(v, 3, false);
}

// The height of the curve above x (the point of it nearest (x, 0) with y up; the curves here run along x).
double heightAt(const ON_Curve& c, double x)
{
    double lo = c.Domain().Min(), hi = c.Domain().Max();
    for (int i = 0; i < 80; ++i) {
        const double mid = 0.5 * (lo + hi);
        (c.PointAt(mid).x < x ? lo : hi) = mid;
    }
    return c.PointAt(0.5 * (lo + hi)).y;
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
    const ON_Curve* curve(dn::ObjectId id) const { return ON_Curve::Cast(doc.find(id)->geometry.get()); }
};

}  // namespace

TEST(soft_edit_1_3)
{
    // 1, 2: a straight 20 long (20 control points), (10, 0) pulled to (10, 3), length 5: lands exactly; a smooth
    // symmetric bump; nothing moves beyond the reach (and the control points' own spread past it, under two spacings).
    const auto line = flat(20, 20);
    dn::SoftEditResult r = dn::softEditCurve(*line, P(10, 0), ON_3dVector(0, 3, 0), 5, false);
    CHECK(r.curve != nullptr);
    if (r.curve) {
        const auto& c = *r.curve;
        CHECK(c.PointAt(dn::closestParameter(c, P(10, 3))).DistanceTo(P(10, 3)) < 1e-9);
        for (double d : {1.0, 2.5, 4.0}) CHECK(std::abs(heightAt(c, 10 - d) - heightAt(c, 10 + d)) < 1e-3);
        CHECK(heightAt(c, 7.5) > 0.5 && heightAt(c, 7.5) < 3);
        const double spread = 2 * 20.0 / 19;
        for (double x : {0.5, 5 - spread - 0.1, 15 + spread + 0.1, 19.5}) CHECK(std::abs(heightAt(c, x)) < 1e-9);
        // No crease at the edges of the reach: the direction turns smoothly through x = 5.
        const double a = std::atan2(heightAt(c, 5.01) - heightAt(c, 4.99), 0.02);
        const double b = std::atan2(heightAt(c, 5.03) - heightAt(c, 5.01), 0.02);
        CHECK(std::abs(a - b) < 0.01);
        ON_NurbsCurve n;
        CHECK(c.GetNurbForm(n) && n.CVCount() == 20 && r.knotsAdded == 0);
    }
    // 3: only four control points: knots added so the bump stays within reach.
    const auto four = flat(4, 20);
    dn::SoftEditResult f = dn::softEditCurve(*four, P(10, 0), ON_3dVector(0, 3, 0), 5, false);
    CHECK(f.curve && f.knotsAdded > 0);
    if (f.curve) {
        CHECK(f.curve->PointAt(dn::closestParameter(*f.curve, P(10, 3))).DistanceTo(P(10, 3)) < 1e-9);
        CHECK(std::abs(heightAt(*f.curve, 0.5)) < 1e-9 && std::abs(heightAt(*f.curve, 19.5)) < 1e-9);
    }
}

TEST(soft_edit_4_7)
{
    // 4: a closed curve pulled next to its seam: both sides of the seam follow; still closed.
    const ON_ArcCurve circle(ON_Circle(P(0, 0), 10));
    const ON_3dPoint at = P(10 * std::cos(0.05), 10 * std::sin(0.05));
    dn::SoftEditResult r = dn::softEditCurve(circle, at, ON_3dVector(2, 0, 0), 5, false);
    CHECK(r.curve && r.curve->IsClosed());
    if (r.curve) {
        const auto& c = *r.curve;
        auto radiusAt = [&](double angle) {
            const ON_3dPoint q = P(20 * std::cos(angle), 20 * std::sin(angle));
            // Along the ray from the centre: the point of the curve nearest it on that side.
            double best = 0, bestCos = -2;
            for (int i = 0; i < 4000; ++i) {
                const ON_3dPoint p = c.PointAt(c.Domain().ParameterAt(i / 4000.0));
                ON_3dVector u = p - P(0, 0), w = q - P(0, 0);
                u.Unitize(), w.Unitize();
                if (u * w > bestCos) bestCos = u * w, best = p.DistanceTo(P(0, 0));
            }
            return best;
        };
        CHECK(radiusAt(0.2) > 10.2 && radiusAt(-0.2) > 10.2);  // either side of the seam
        CHECK(std::abs(radiusAt(ON_PI) - 10) < 1e-6);         // the far side stays
    }
    // 5: a reach longer than the curve, ends fixed: the point lands, the ends stay.
    const auto line = flat(12, 20);
    dn::SoftEditResult e = dn::softEditCurve(*line, P(8, 0), ON_3dVector(0, 2, 0), 50, true);
    CHECK(e.curve && e.curve->PointAtStart().DistanceTo(P(0, 0)) < 1e-9 && e.curve->PointAtEnd().DistanceTo(P(20, 0)) < 1e-9);
    CHECK(e.curve && e.curve->PointAt(dn::closestParameter(*e.curve, P(8, 2))).DistanceTo(P(8, 2)) < 1e-9);
    // 7: a polyline: its corner out of reach stays where it was.
    ON_3dPointArray pl;
    for (const auto& p : {P(0, 0), P(10, 0), P(10, 10)}) pl.Append(p);
    dn::SoftEditResult k = dn::softEditCurve(ON_PolylineCurve(pl), P(10, 8), ON_3dVector(2, 0, 0), 2, false);
    CHECK(k.curve && k.curve->PointAt(dn::closestParameter(*k.curve, P(10, 0))).DistanceTo(P(10, 0)) < 1e-9);
    CHECK(k.curve && k.curve->PointAt(dn::closestParameter(*k.curve, P(12, 8))).DistanceTo(P(12, 8)) < 1e-9);
}

TEST(soft_edit_6_8_9_command)
{
    Session s;
    const auto id = s.doc.add(*flat(20, 20));
    // 6: Copy: the original stays, a new one added.
    s.type({"SoftEditCrv"});
    s.run.input(dn::Input::pickedCurve(id, P(10, 0)));
    s.type({"Length", "5", "Copy"});
    s.run.input(dn::Input::picked(P(10, 3)));
    CHECK(s.doc.objects().size() == 2 && std::abs(heightAt(*s.curve(id), 10)) < 1e-9);
    CHECK(std::abs(heightAt(*ON_Curve::Cast(s.doc.objects().back().geometry.get()), 10) - 3) < 1e-6);
    // 9: the length and Copy remembered.
    s.type({"SoftEditCrv"});
    bool five = false, copy = false;
    for (const auto& o : s.run.prompt().options) {
        five = five || (o.name == "Length" && o.value == "5");
        copy = copy || (o.name == "Copy" && o.value == "Yes");
    }
    CHECK(five && copy);
    // 8: Esc leaves it; replacing, then Undo in one step.
    s.run.input(dn::Input::pickedCurve(id, P(10, 0)));
    s.run.input(dn::Input::escape());
    CHECK(std::abs(heightAt(*s.curve(id), 10)) < 1e-9);
    s.type({"SoftEditCrv", "Copy"});
    s.run.input(dn::Input::pickedCurve(id, P(10, 0)));
    s.run.input(dn::Input::picked(P(10, -2)));
    CHECK(std::abs(heightAt(*s.curve(id), 10) + 2) < 1e-6);
    s.type({"Undo"});
    CHECK(std::abs(heightAt(*s.curve(id), 10)) < 1e-9);
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// TweenCurves (docs/commands/tween_curves.md, section 5).
#include <cmath>
#include <algorithm>
#include <memory>
#include <string>

#include "core/CommandRunner.h"
#include "core/Loft.h"
#include "core/Tween.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::unique_ptr<ON_NurbsCurve> cubic(std::vector<ON_3dPoint> v)
{
    auto c = std::make_unique<ON_NurbsCurve>();
    c->CreateClampedUniformNurbs(3, 4, int(v.size()), v.data(), 1.0);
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
    void setMatch(const std::string& value)
    {
        for (int i = 0; i < 4; ++i) {
            for (const auto& o : run.prompt().options)
                if (o.name == "MatchMethod" && o.value == value) return;
            run.typed("MatchMethod");
        }
    }
    // TweenCurves: number of curves, match method, then the two picks and Enter. The new curves.
    std::vector<const ON_Curve*> tween(int n, const char* match, dn::ObjectId a, const ON_3dPoint& pa, dn::ObjectId b,
                                       const ON_3dPoint& pb, const char* samples = nullptr)
    {
        const size_t before = doc.objects().size();
        type({"TweenCurves", "Number"});
        run.typed(std::to_string(n));
        setMatch(match);
        if (samples) type({"SampleNumber", samples});
        pick(a, pa);
        pick(b, pb);
        type({""});
        if (run.active()) run.input(dn::Input::escape());
        std::vector<const ON_Curve*> out;
        for (size_t i = before; i < doc.objects().size(); ++i) out.push_back(ON_Curve::Cast(doc.objects()[i].geometry.get()));
        return out;
    }
};

bool circleOf(const ON_Curve& c, const ON_3dPoint& centre, double r, double e)
{
    for (int i = 0; i <= 64; ++i) {
        const ON_3dPoint p = c.PointAt(c.Domain().ParameterAt(i / 64.0));
        if (std::abs(p.DistanceTo(centre) - r) > e) return false;
    }
    return true;
}

}  // namespace

TEST(tween_1_3_lines_and_direction)
{
    Session s;
    const auto a = s.doc.add(ON_LineCurve(P(0, 0), P(20, 0))), b = s.doc.add(ON_LineCurve(P(0, 10), P(20, 10)));
    auto one = s.tween(1, "None", a, P(5, 0), b, P(5, 10));
    CHECK(one.size() == 1 && one[0]->PointAtStart().DistanceTo(P(0, 5)) < 1e-9 && one[0]->PointAtEnd().DistanceTo(P(20, 5)) < 1e-9);
    CHECK(s.said.find("1 curve made.") != std::string::npos);
    auto four = s.tween(4, "None", a, P(5, 0), b, P(5, 10));
    CHECK(four.size() == 4);
    for (size_t k = 0; k < four.size(); ++k) CHECK(std::abs(four[k]->PointAt(four[k]->Domain().Mid()).y - 2.0 * double(k + 1)) < 1e-9);
    // 3: the second runs the other way: still no crossing.
    const auto c = s.doc.add(ON_LineCurve(P(20, 30), P(0, 30)));
    auto mid = s.tween(1, "None", a, P(5, 0), c, P(5, 30));
    CHECK(mid.size() == 1);
    const bool ok = (mid[0]->PointAtStart().DistanceTo(P(0, 15)) < 1e-9 && mid[0]->PointAtEnd().DistanceTo(P(20, 15)) < 1e-9) ||
                    (mid[0]->PointAtStart().DistanceTo(P(20, 15)) < 1e-9 && mid[0]->PointAtEnd().DistanceTo(P(0, 15)) < 1e-9);
    CHECK(ok);
}

TEST(tween_4_7_circles_and_exactness)
{
    // 4: concentric circles r 5 and 10: r 7.5.
    {
        Session s;
        const auto a = s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 5))), b = s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 10)));
        auto t = s.tween(1, "None", a, P(5, 0), b, P(10, 0));
        CHECK(t.size() == 1 && t[0]->IsClosed() && circleOf(*t[0], P(0, 0), 7.5, 1e-6));
    }
    // 5: the seams in different places (the second turned a quarter round): still a circle.
    {
        Session s;
        ON_Circle c2(ON_Plane(P(0, 0), ON_3dVector(0, 1, 0), ON_3dVector(-1, 0, 0)), 10);
        const auto a = s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 5))), b = s.doc.add(ON_ArcCurve(c2));
        auto t = s.tween(1, "None", a, P(5, 0), b, P(0, 10));
        CHECK(t.size() == 1 && circleOf(*t[0], P(0, 0), 7.5, 0.01));
    }
    // 6: 4 and 7 control points, None: exact, the middle curve the midpoint of the matched pair at each parameter.
    {
        const auto a = cubic({P(0, 0), P(3, 2), P(7, 2), P(10, 0)});
        const auto b = cubic({P(0, 10), P(2, 13), P(4, 9), P(5, 12), P(6, 9), P(8, 13), P(10, 10)});
        dn::TweenResult r = dn::tweenCurves(*a, *b, 1, dn::TweenMatch::None, 10, 0.001);
        std::vector<ON_NurbsCurve> m;
        std::string why;
        CHECK(r.curves.size() == 1 && dn::matchSections({a.get(), b.get()}, m, why));
        if (r.curves.size() == 1 && m.size() == 2) {
            double worst = 0;
            for (int i = 0; i <= 50; ++i) {
                const double t = i / 50.0;
                worst = std::max(worst, r.curves[0]->PointAt(t).DistanceTo(0.5 * (m[0].PointAt(t) + m[1].PointAt(t))));
            }
            CHECK(worst < 1e-9);
        }
        // 7: Refit: as many points as the larger.
        dn::TweenResult f = dn::tweenCurves(*a, *b, 1, dn::TweenMatch::Refit, 10, 0.001);
        CHECK(f.curves.size() == 1 && f.curves[0]->CVCount() == 7 && f.curves[0]->Degree() == 3);
    }
}

TEST(tween_auto_unlike_curves)
{
    // A rectangle and an ellipse inside it (the shapes of the markup of 2026-11-12): built differently, so Auto
    // samples them. The rectangle's corners fade along the row (the markup of 2026-11-13: not sharp to the last curve
    // and then suddenly round): no curve between has a corner, and each is convex (no dents).
    ON_3dPointArray ra;
    for (const auto& p : {P(11, 47), P(-65.6, 47), P(-65.6, -5.2), P(11, -5.2), P(11, 47)}) ra.Append(p);
    const ON_PolylineCurve rect(ra);
    ON_NurbsCurve ellipse;
    ON_Ellipse(ON_Plane(P(-41.7, 23.6), ON_3dVector(0.66, -0.75, 0), ON_3dVector(0.75, 0.66, 0)), 9.3, 6).GetNurbForm(ellipse);
    CHECK(!dn::sameStructure(rect, ellipse));
    const dn::TweenResult r = dn::tweenCurves(rect, ellipse, 10, dn::TweenMatch::Auto, 10, 0.001);
    CHECK(r.sampled && r.curves.size() == 10);
    for (const auto& c : r.curves) {
        double minK = 1e9, maxK = 0;
        for (int i = 0; i <= 8000; ++i) {
            ON_3dPoint p;
            ON_3dVector d1, d2;
            c->Ev2Der(c->Domain().ParameterAt(i / 8000.0), p, d1, d2);
            if (d1.Length() < 1e-12) continue;
            const double k = ON_CrossProduct(d1, d2).z / std::pow(d1.Length(), 3);
            minK = std::min(minK, k), maxK = std::max(maxK, k);
        }
        int kinks = 0;
        double t = c->Domain().Min(), t1 = 0;
        while (c->GetNextDiscontinuity(ON::continuity::G1_locus_continuous, t, c->Domain().Max(), &t1, nullptr, nullptr,
                                       std::cos(ON_PI / 180)) &&
               t1 > t && t1 < c->Domain().Max())
            ++kinks, t = t1;
        CHECK(minK > -1e-6);
        CHECK(kinks == 0);
        (void)maxK;
        CHECK(c->CVCount() < 100);  // light
    }
    double lastRadius = 0;
    // The markup of 2026-11-13: the rectangle's corners against a circle (radius 10.6), six curves: the tightest bend of
    // each (at the rectangle's corners) rounder than the one before, the last close to the circle.
    {
        ON_3dPointArray rb;
        for (const auto& p : {P(50, 14.3), P(-24.1, 14.3), P(-24.1, -36.4), P(50, -36.4), P(50, 14.3)}) rb.Append(p);
        const dn::TweenResult six = dn::tweenCurves(ON_PolylineCurve(rb), ON_ArcCurve(ON_Circle(P(12.95, -11.09), 10.64)), 6,
                                                    dn::TweenMatch::Auto, 10, 0.001);
        CHECK(six.curves.size() == 6);
        for (const auto& c : six.curves) {
            double maxK = 0;
            for (int i = 0; i <= 8000; ++i) {
                ON_3dPoint p;
                ON_3dVector d1, d2;
                c->Ev2Der(c->Domain().ParameterAt(i / 8000.0), p, d1, d2);
                if (d1.Length() > 1e-12) maxK = std::max(maxK, ON_CrossProduct(d1, d2).z / std::pow(d1.Length(), 3));
            }
            CHECK(1 / maxK > lastRadius);
            lastRadius = 1 / maxK;
        }
        CHECK(lastRadius > 9 && lastRadius < 10.64);
    }
    // Two circles are built alike: Auto takes their control points as they are (exact).
    const dn::TweenResult cc = dn::tweenCurves(ON_ArcCurve(ON_Circle(P(0, 0), 5)), ON_ArcCurve(ON_Circle(P(0, 0), 10)), 1,
                                               dn::TweenMatch::Auto, 10, 0.001);
    CHECK(!cc.sampled && cc.curves.size() == 1 && circleOf(*cc.curves[0], P(0, 0), 7.5, 1e-9));
    // The command says when it sampled.
    Session s;
    const auto a = s.doc.add(rect), b = s.doc.add(ellipse);
    auto made = s.tween(3, "Auto", a, P(11, 20), b, ellipse.PointAtStart());
    CHECK(made.size() == 3 && s.said.find("matched by length") != std::string::npos);
}

TEST(tween_8_11_samples_refusal_undo)
{
    Session s;
    // 8: a circle (r 10) and a square (20 wide) round the same centre, SamplePoints 20: each sample halfway.
    ON_3dPointArray sq;
    for (const auto& p : {P(10, 0), P(10, 10), P(-10, 10), P(-10, -10), P(10, -10), P(10, 0)}) sq.Append(p);
    const auto circle = s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 10))), square = s.doc.add(ON_PolylineCurve(sq));
    auto t = s.tween(1, "SamplePoints", circle, P(10, 0), square, P(10, 5), "20");
    CHECK(t.size() == 1 && t[0]->IsClosed());
    if (t.size() == 1) {
        // Every sampled point lies between the circle and the square: its distance from the centre between 10 and 14.15,
        // and at the seam (on +x) exactly 10 (both curves pass through (10,0)).
        bool between = true;
        for (int i = 0; i < 40; ++i) {
            const double d = t[0]->PointAt(t[0]->Domain().ParameterAt(i / 40.0)).DistanceTo(P(0, 0));
            between = between && d > 9.9 && d < 14.2;
        }
        CHECK(between);
        // Cut at the square's corners and made piece by piece: it stays convex like the true blend (no ripple round the
        // corners; one curve through samples straddling them turned the other way there, -0.0125). At the corners the
        // pieces end straight (curvature 0).
        double minK = 1e9;
        for (int i = 0; i <= 4000; ++i) {
            ON_3dPoint p;
            ON_3dVector d1, d2;
            t[0]->Ev2Der(t[0]->Domain().ParameterAt(i / 4000.0), p, d1, d2);
            minK = std::min(minK, ON_CrossProduct(d1, d2).z / std::pow(d1.Length(), 3));
        }
        CHECK(minK > -1e-6);
    }
    // Two concentric circles by SamplePoints (10 points to start with): close to the circle between.
    {
        const auto c5 = dn::tweenCurves(ON_ArcCurve(ON_Circle(P(0, 0), 5)), ON_ArcCurve(ON_Circle(P(0, 0), 10)), 1,
                                        dn::TweenMatch::SamplePoints, 10, 0.001);
        CHECK(c5.curves.size() == 1 && circleOf(*c5.curves[0], P(0, 0), 7.5, 0.05));
    }
    // 9: open and closed: refused.
    const auto line = s.doc.add(ON_LineCurve(P(0, 30), P(10, 30)));
    s.said.clear();
    s.type({"TweenCurves"});
    s.pick(circle, P(10, 0));
    s.pick(line, P(5, 30));
    CHECK(s.said.find("both closed or both open") != std::string::npos && s.run.active());
    s.run.input(dn::Input::escape());
    // 10: undo in one step; Esc makes nothing.
    const size_t n = s.doc.objects().size();
    const auto a = s.doc.add(ON_LineCurve(P(0, 50), P(10, 50))), b = s.doc.add(ON_LineCurve(P(0, 60), P(10, 60)));
    s.tween(3, "None", a, P(5, 50), b, P(5, 60));
    CHECK(s.doc.objects().size() == n + 5);
    s.type({"Undo"});
    CHECK(s.doc.objects().size() == n + 2);
    s.type({"TweenCurves"});
    s.pick(a, P(5, 50));
    s.pick(b, P(5, 60));
    s.run.input(dn::Input::escape());
    CHECK(s.doc.objects().size() == n + 2);
    // 11: the number is remembered (3 from the last made).
    s.type({"TweenCurves"});
    bool three = false;
    for (const auto& o : s.run.prompt().options) three = three || (o.name == "Number" && o.value == "3");
    CHECK(three);
    s.run.input(dn::Input::escape());
}

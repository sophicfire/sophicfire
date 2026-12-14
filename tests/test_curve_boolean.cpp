// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// CurveBoolean (docs/commands/curve_boolean.md, section 5).
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "core/CommandRunner.h"
#include "core/CurveBoolean.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double kTol = 0.001;

// The area a closed curve in the xy plane encloses (sampled finely), signed: counterclockwise positive.
double area(const ON_Curve& c)
{
    const ON_Interval d = c.Domain();
    const int n = 20000;
    double a = 0;
    ON_3dPoint prev = c.PointAt(d.Min());
    for (int i = 1; i <= n; ++i) {
        const ON_3dPoint p = c.PointAt(d.ParameterAt(double(i) / n));
        a += prev.x * p.y - p.x * prev.y;
        prev = p;
    }
    return a / 2;
}
// Two circles of radius 5, centres 6 apart: the lens they share.
double lens()
{
    const double r = 5, d = 6;
    return 2 * r * r * std::acos(d / (2 * r)) - d / 2 * std::sqrt(4 * r * r - d * d);
}
std::vector<const ON_Curve*> ptrs(const std::vector<std::unique_ptr<ON_Curve>>& v)
{
    std::vector<const ON_Curve*> out;
    for (const auto& c : v) out.push_back(c.get());
    return out;
}
}  // namespace

TEST(curve_boolean_1_2_3_two_circles)
{
    std::vector<std::unique_ptr<ON_Curve>> in;
    in.push_back(std::make_unique<ON_ArcCurve>(ON_Circle(P(0, 0), 5)));
    in.push_back(std::make_unique<ON_ArcCurve>(ON_Circle(P(6, 0), 5)));
    dn::CurveRegions r(ptrs(in), kTol);
    CHECK(r.error().empty() && r.count() == 3);
    const int mid = r.regionAt(P(3, 0)), left = r.regionAt(P(-3, 0)), right = r.regionAt(P(9, 0));
    CHECK(mid >= 0 && left >= 0 && right >= 0 && mid != left && mid != right && left != right);
    CHECK(r.regionAt(P(20, 20)) == -1);
    // The lens.
    auto one = r.outlines({mid}, true);
    CHECK(one.size() == 1 && one[0]->IsClosed());
    if (one.size() == 1) CHECK(std::abs(std::abs(area(*one[0])) - lens()) < 0.01);
    // All three combined: the union.
    auto all = r.outlines({left, mid, right}, true);
    CHECK(all.size() == 1 && all[0]->IsClosed());
    if (all.size() == 1) CHECK(std::abs(std::abs(area(*all[0])) - (2 * ON_PI * 25 - lens())) < 0.02);
    // Not combined: three.
    auto three = r.outlines({left, mid, right}, false);
    CHECK(three.size() == 3);
    double sum = 0;
    for (const auto& c : three) sum += std::abs(area(*c));
    CHECK(std::abs(sum - (2 * ON_PI * 25 - lens())) < 0.02);
    CHECK(r.curvesUsed({mid}) == std::vector<int>({0, 1}));
}

TEST(curve_boolean_4_hole)
{
    std::vector<std::unique_ptr<ON_Curve>> in;
    ON_Polyline pl;
    for (const auto& p : {P(0, 0), P(20, 0), P(20, 10), P(0, 10), P(0, 0)}) pl.Append(p);
    in.push_back(std::make_unique<ON_PolylineCurve>(pl));
    in.push_back(std::make_unique<ON_ArcCurve>(ON_Circle(P(10, 5), 3)));
    dn::CurveRegions r(ptrs(in), kTol);
    CHECK(r.error().empty() && r.count() == 2);
    const int ring = r.regionAt(P(2, 2)), disc = r.regionAt(P(10, 5));
    CHECK(ring >= 0 && disc >= 0 && ring != disc);
    auto out = r.outlines({ring}, true);
    CHECK(out.size() == 2);  // the rectangle and the hole
    double sum = 0;
    for (const auto& c : out) sum += area(*c);
    CHECK(std::abs(sum - (200 - ON_PI * 9)) < 0.02);  // outline counterclockwise, the hole clockwise
    // Picking both: just the rectangle.
    auto both = r.outlines({ring, disc}, true);
    CHECK(both.size() == 1 && both.size() == 1 && std::abs(std::abs(area(*both[0])) - 200) < 0.01);
}

TEST(curve_boolean_5_line_across_circle)
{
    std::vector<std::unique_ptr<ON_Curve>> in;
    in.push_back(std::make_unique<ON_ArcCurve>(ON_Circle(P(0, 0), 5)));
    in.push_back(std::make_unique<ON_LineCurve>(P(-8, 0), P(8, 0)));
    dn::CurveRegions r(ptrs(in), kTol);
    CHECK(r.error().empty() && r.count() == 2);
    auto top = r.outlines({r.regionAt(P(0, 2))}, true);
    CHECK(top.size() == 1 && top[0]->IsClosed());
    if (top.size() == 1) {
        CHECK(std::abs(std::abs(area(*top[0])) - ON_PI * 12.5) < 0.01);
        CHECK(top[0]->BoundingBox().m_min.y > -1e-6);
    }
}

TEST(curve_boolean_8_9_not_planar_and_mixed)
{
    std::vector<std::unique_ptr<ON_Curve>> in;
    in.push_back(std::make_unique<ON_ArcCurve>(ON_Circle(P(0, 0), 5)));
    in.push_back(std::make_unique<ON_ArcCurve>(ON_Circle(ON_Plane(P(0, 0, 0), ON_3dVector(1, 0, 0)), 5)));
    dn::CurveRegions bad(ptrs(in), kTol);
    CHECK(!bad.error().empty());
    // Polyline, arc and NURBS curve in a plane at z = 3: a square with a bulging NURBS cap and an arc cut.
    std::vector<std::unique_ptr<ON_Curve>> mix;
    ON_Polyline sq;
    for (const auto& p : {P(0, 0, 3), P(10, 0, 3), P(10, 10, 3), P(0, 10, 3), P(0, 0, 3)}) sq.Append(p);
    mix.push_back(std::make_unique<ON_PolylineCurve>(sq));
    ON_3dPointArray cv;
    for (const auto& p : {P(-2, 8, 3), P(5, 16, 3), P(12, 8, 3)}) cv.Append(p);
    auto nc = std::make_unique<ON_NurbsCurve>();
    nc->CreateClampedUniformNurbs(3, 3, cv.Count(), cv.Array());
    mix.push_back(std::move(nc));
    mix.push_back(std::make_unique<ON_ArcCurve>(ON_Arc(P(-2, 4, 3), P(5, 1, 3), P(12, 4, 3))));
    dn::CurveRegions r(ptrs(mix), kTol);
    CHECK(r.error().empty() && r.count() >= 3);
    const int mid = r.regionAt(P(5, 5, 3));
    CHECK(mid >= 0);
    auto out = r.outlines({mid}, true);
    CHECK(out.size() == 1 && out[0]->IsClosed());
    if (out.size() == 1) {
        // On the plane, and every point on one of the input curves.
        const ON_Interval d = out[0]->Domain();
        double worst = 0;
        for (int i = 0; i <= 400; ++i) {
            const ON_3dPoint p = out[0]->PointAt(d.ParameterAt(i / 400.0));
            CHECK(std::abs(p.z - 3) < 1e-6);
            double best = 1e9;
            for (const auto& c : mix) best = std::min(best, c->PointAt(dn::closestParameter(*c, p)).DistanceTo(p));
            worst = std::max(worst, best);
        }
        CHECK(worst < 1e-3);
    }
}

TEST(curve_boolean_circles_in_a_rectangle)
{
    std::vector<std::unique_ptr<ON_Curve>> in;
    in.push_back(std::make_unique<ON_ArcCurve>(ON_Circle(P(0, 0), 5)));
    in.push_back(std::make_unique<ON_ArcCurve>(ON_Circle(P(6, 0), 5)));
    ON_Polyline pl;
    for (const auto& p : {P(-8, -8), P(14, -8), P(14, 8), P(-8, 8), P(-8, -8)}) pl.Append(p);
    in.push_back(std::make_unique<ON_PolylineCurve>(pl));
    dn::CurveRegions r(ptrs(in), kTol);
    CHECK(r.error().empty() && r.count() == 4);
    const int lensR = r.regionAt(P(3, 0)), left = r.regionAt(P(-3, 2)), outside = r.regionAt(P(10, -6));
    CHECK(lensR >= 0 && left >= 0 && outside >= 0 && lensR != left && left != outside);
}

namespace {
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said = m; }); }
    void click(const ON_3dPoint& p) { run.input(dn::Input::picked(p)); }
};
}  // namespace

TEST(curve_boolean_command_6_7_10_11)
{
    Session s;
    const auto a = s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 5)));
    const auto b = s.doc.add(ON_ArcCurve(ON_Circle(P(6, 0), 5)));
    const auto far = s.doc.add(ON_LineCurve(P(30, 0), P(40, 0)));
    s.doc.setSelection({a, b});
    s.run.typed("CurveBoolean");
    CHECK(s.run.active() && s.doc.selected().empty());
    // Outside every region: refused.
    s.click(P(20, 20));
    CHECK(s.run.active() && s.said.find("not inside") != std::string::npos);
    // Pick the lens, the left part, then drop the left part again.
    s.click(P(3, 0));
    s.click(P(-3, 2));
    s.click(P(-3, -2));
    // Its preview: one region, tinted.
    CHECK(s.run.preview(ON_3dPoint::UnsetPoint).fills.size() == 1);
    s.run.typed("");
    CHECK(!s.run.active() && s.said == "1 curve made.");
    CHECK(s.doc.objects().size() == 4 && s.doc.selected().size() == 1);
    const auto* lensCurve = ON_Curve::Cast(s.doc.find(s.doc.selected()[0])->geometry.get());
    CHECK(lensCurve && lensCurve->IsClosed() && std::abs(std::abs(area(*lensCurve)) - lens()) < 0.01);
    s.run.typed("Undo");
    CHECK(s.doc.objects().size() == 3);
    // Right click: the curves used are deleted; the line not used stays.
    s.doc.setSelection({a, b, far});
    s.run.typed("CurveBooleanDeleteinputs");
    s.click(P(3, 0));
    s.run.typed("");
    CHECK(!s.doc.find(a) && !s.doc.find(b) && s.doc.find(far) && s.doc.objects().size() == 2);
    s.run.typed("Undo");
    CHECK(s.doc.find(a) && s.doc.find(b) && s.doc.objects().size() == 3);
    // Esc makes nothing.
    s.doc.setSelection({a, b});
    s.run.typed("CurveBoolean");
    s.click(P(3, 0));
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && s.doc.objects().size() == 3);
    // Curves not in a plane: refused.
    const auto tilted = s.doc.add(ON_ArcCurve(ON_Circle(ON_Plane(P(0, 0, 0), ON_3dVector(1, 0, 0)), 5)));
    s.doc.setSelection({a, tilted});
    s.run.typed("CurveBoolean");
    CHECK(!s.run.active() && s.said.find("not in one plane") != std::string::npos);
}

TEST(curve_boolean_12_file)
{
    Session s;
    const auto a = s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 5)));
    const auto b = s.doc.add(ON_ArcCurve(ON_Circle(P(6, 0), 5)));
    ON_Polyline pl;
    for (const auto& p : {P(20, 0), P(40, 0), P(40, 10), P(20, 10), P(20, 0)}) pl.Append(p);
    const auto rect = s.doc.add(ON_PolylineCurve(pl));
    const auto hole = s.doc.add(ON_ArcCurve(ON_Circle(P(30, 5), 3)));
    s.doc.setSelection({a, b});
    s.run.typed("CurveBoolean");
    s.click(P(3, 0));
    s.run.typed("");
    s.doc.setSelection({a, b});
    s.run.typed("CurveBoolean");
    for (const auto& p : {P(-3, 0), P(3, 0), P(9, 0)}) s.click(p);
    s.run.typed("");
    s.doc.setSelection({rect, hole});
    s.run.typed("CurveBoolean");
    s.click(P(22, 2));
    s.run.typed("");
    CHECK(s.doc.objects().size() == 4 + 1 + 1 + 2);
    const char* keep = std::getenv("DNURBS_CURVE_BOOLEAN_3DM");
    const std::string file = keep ? keep : (std::filesystem::temp_directory_path() / "dnurbs_test_curve_boolean.3dm").string();
    CHECK(dn::write3dm(s.doc, file));
    dn::Document back;
    CHECK(dn::read3dm(back, file) && back.objects().size() == 8);
    if (!keep) std::filesystem::remove(file);
}

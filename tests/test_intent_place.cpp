// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 33B (docs/commands/ai_native_intents.md): the arithmetic of MCP's placement intents (core/IntentPlace.h).
#include <algorithm>
#include <cmath>

#include "core/IntentPlace.h"
#include "testing.h"

using namespace dn::intent;

namespace {
bool near(double a, double b, double tol = 1e-9) { return std::abs(a - b) <= tol; }
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double tol = 1e-9) { return a.DistanceTo(b) <= tol; }
}  // namespace

TEST(intent_align_sides)
{
    const std::vector<Span> s = {{0, 10}, {5, 8}, {-3, 1}};
    auto m = alignShifts(s, Side::Min);
    CHECK(near(m[0], -3) && near(m[1], -8) && near(m[2], 0));
    m = alignShifts(s, Side::Max);
    CHECK(near(m[0], 0) && near(m[1], 2) && near(m[2], 9));
    m = alignShifts(s, Side::Centre);  // the group's span -3..10: centre 3.5
    CHECK(near(m[0], -1.5) && near(m[1], -3) && near(m[2], 4.5));
    m = alignShifts(s, Side::Min, 2.0);
    CHECK(near(m[0], 2) && near(m[1], -3) && near(m[2], 5));
}

TEST(intent_distribute)
{
    std::string why;
    // Three of size 10, 2, 4 at 0, 30, 100: evenly, the ends stay: gaps (100 - 10 - 2) / 2 = 44 -> the middle at 54.
    const std::vector<Span> s = {{100, 104}, {0, 10}, {30, 32}};
    auto m = distributeShifts(s, Spread::Even, 0, &why);
    CHECK(m.size() == 3 && near(m[0], 0) && near(m[1], 0) && near(m[2], 54 - 30));
    m = distributeShifts(s, Spread::Gap, 10, &why);  // 0..10, 20..22, 32..36
    CHECK(near(m[1], 0) && near(m[2], 20 - 30) && near(m[0], 32 - 100));
    m = distributeShifts(s, Spread::Step, 25, &why);  // centres 5, 30, 55
    CHECK(near(m[2], 30 - 31) && near(m[0], 55 - 102));
    CHECK(distributeShifts({{0, 1}, {2, 3}}, Spread::Even, 0, &why).empty() && why.find("three") != std::string::npos);
    CHECK(distributeShifts({{0, 1}, {2, 3}}, Spread::Step, 0, &why).empty());
}

TEST(intent_respace)
{
    const std::vector<double> row = {60, 0, 20, 40};
    auto p = respacePositions(row, 25, Keep::First);
    CHECK(near(p[1], 0) && near(p[2], 25) && near(p[3], 50) && near(p[0], 75));
    p = respacePositions(row, 25, Keep::Centre);  // middle 30: -7.5, 17.5, 42.5, 67.5
    CHECK(near(p[1], -7.5) && near(p[0], 67.5));
    p = respacePositions(row, 25, Keep::Last);
    CHECK(near(p[0], 60) && near(p[1], -15));
    // Growing: the outermost first (60 before 40 before 20); 0 does not move and comes last.
    const auto grow = respaceOrder(row, respacePositions(row, 25, Keep::First));
    CHECK(grow.size() == 4 && grow[0] == 0 && grow.back() == 1);
    CHECK(std::find(grow.begin(), grow.end(), 3) < std::find(grow.begin(), grow.end(), 2));
    // Shrinking: the innermost first (20 before 40 before 60).
    const auto shrink = respaceOrder(row, respacePositions(row, 15, Keep::First));
    CHECK(shrink[0] == 2 && shrink[1] == 3 && shrink[2] == 0 && shrink[3] == 1);
}

TEST(intent_rotations)
{
    ON_3dVector axis;
    double deg = 0;
    CHECK(rotationBetween(ON_3dVector::ZAxis, ON_3dVector::XAxis, axis, deg) && near(deg, 90) && near(axis.y, 1));
    CHECK(rotationBetween(ON_3dVector::ZAxis, ON_3dVector::ZAxis, axis, deg) && near(deg, 0));
    CHECK(rotationBetween(ON_3dVector::ZAxis, -ON_3dVector::ZAxis, axis, deg, ON_3dVector::YAxis) && near(deg, 180) && near(std::abs(axis.x), 1));
    CHECK(near(signedAngle(ON_3dVector::XAxis, ON_3dVector::YAxis, ON_3dVector::ZAxis), 90));
    CHECK(near(signedAngle(ON_3dVector::XAxis, -ON_3dVector::XAxis, ON_3dVector::ZAxis), 180));
    CHECK(near(lineAngle(ON_3dVector::XAxis, -ON_3dVector::XAxis, ON_3dVector::ZAxis), 0));
    CHECK(near(lineAngle(ON_3dVector::XAxis, ON_3dVector(-1, 1, 0), ON_3dVector::ZAxis), -45));
    CHECK(near(rotated(ON_3dPoint(10, 0, 0), ON_3dPoint::Origin, ON_3dVector::ZAxis, 90), ON_3dPoint(0, 10, 0), 1e-9));
}

TEST(intent_mirror_and_polar)
{
    CHECK(near(mirrorPoint(ON_3dPoint(3, 1, 2), ON_3dPoint(10, 0, 0), ON_3dVector::XAxis), ON_3dPoint(17, 1, 2)));
    const ON_3dVector v = mirrorVector(ON_3dVector(1, 1, 0), ON_3dVector::XAxis);
    CHECK(near(v.x, -1) && near(v.y, 1));
    const auto pts = planePoints(ON_3dPoint(5, 0, 0), ON_3dVector::XAxis, 10);
    CHECK(pts.size() == 3 && near(pts[1].x, 5) && near(pts[2].x, 5) && pts[1].DistanceTo(pts[2]) > 1);
    auto a = polarAngles(4, 360);
    CHECK(a.size() == 3 && near(a[0], 90) && near(a[2], 270));
    a = polarAngles(3, 90);
    CHECK(a.size() == 2 && near(a[0], 45) && near(a[1], 90));
    CHECK(polarAngles(1, 360).empty());
}

TEST(intent_words)
{
    CHECK(axisWord("-y") && near(axisWord("-y")->y, -1));
    CHECK(axisWord("Z") && near(axisWord("Z")->z, 1));
    CHECK(!axisWord("up"));
    CHECK(worldAxisOf(ON_3dVector(0, -2, 0)) == 1 && worldAxisOf(ON_3dVector(1, 1, 0)) == -1);
    CHECK(pointText(ON_3dPoint(1.5, -0.0000001, 25)) == "1.5,0,25");
    CHECK(numberText(-12.25) == "-12.25");
}

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card HARD's cutting failures (docs/commands/hard_cases.md): cuts on one face that cross one another, and a cut that
// touches the face's border on its way, each divide the face into valid pieces whose areas add up.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "core/Cutting.h"
#include "core/Measure.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {

const double kTol = 0.001;

std::unique_ptr<ON_Brep> square(double side)
{
    ON_Polyline pl;
    pl.Append(ON_3dPoint(0, 0, 0)), pl.Append(ON_3dPoint(side, 0, 0)), pl.Append(ON_3dPoint(side, side, 0)), pl.Append(ON_3dPoint(0, side, 0));
    pl.Append(ON_3dPoint(0, 0, 0));
    const ON_PolylineCurve c(pl);
    auto r = dn::planarSurfaces({&c}, ON_3dVector::ZAxis, kTol);
    return r.breps.empty() ? nullptr : std::move(r.breps[0]);
}

// The regions' areas, sorted; every region a valid surface (said where not).
std::vector<double> areas(const ON_Brep& target, const std::vector<const ON_Geometry*>& cutters, bool* valid)
{
    std::vector<double> out;
    *valid = true;
    const dn::BrepPieces p = dn::cutBrep(target, cutters, ON_3dVector::ZAxis, kTol);
    if (!p.whole) {
        std::printf("    the cut gave nothing: %s\n", p.warning.c_str());
        *valid = false;
        return out;
    }
    for (int r = 0; r < p.regions; ++r) {
        const auto b = dn::regionBrep(p, r);
        if (!b) {
            *valid = false;
            continue;
        }
        ON_wString w;
        ON_TextLog log(w);
        if (!b->IsValid(&log)) {
            *valid = false;
            std::printf("    region %d is not valid: %s\n", r, ON_String(w).Array());
        }
        out.push_back(dn::brepAreaProperties(*b).size);
    }
    std::sort(out.begin(), out.end());
    return out;
}

}  // namespace

TEST(cuts_that_meet_two_diagonals)
{
    const auto s = square(10);
    CHECK(s);
    const ON_LineCurve a(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 10, 0)), b(ON_3dPoint(0, 10, 0), ON_3dPoint(10, 0, 0));
    bool valid = false;
    const std::vector<double> got = areas(*s, {&a, &b}, &valid);
    CHECK(valid && got.size() == 4);
    for (double v : got) CHECK(std::abs(v - 25) < 0.02);
}

TEST(cuts_that_meet_a_grid_of_lines)
{
    const auto s = square(100);
    CHECK(s);
    std::vector<ON_LineCurve> lines;
    for (int i = 1; i < 10; ++i)
        lines.emplace_back(ON_3dPoint(10.0 * i, 0, 0), ON_3dPoint(10.0 * i, 100, 0)), lines.emplace_back(ON_3dPoint(0, 10.0 * i, 0), ON_3dPoint(100, 10.0 * i, 0));
    std::vector<const ON_Geometry*> cutters;
    for (const ON_LineCurve& l : lines) cutters.push_back(&l);
    bool valid = false;
    const std::vector<double> got = areas(*s, cutters, &valid);
    CHECK(valid && got.size() == 100);
    for (double v : got) CHECK(std::abs(v - 100) < 0.05);
}

// One cut ends on another, in its middle (a T): the one it ends on is broken there.
TEST(cuts_that_meet_one_ends_on_another)
{
    const auto s = square(10);
    CHECK(s);
    const ON_LineCurve across(ON_3dPoint(0, 5, 0), ON_3dPoint(10, 5, 0)), up(ON_3dPoint(5, 5, 0), ON_3dPoint(5, 10, 0));
    bool valid = false;
    const std::vector<double> got = areas(*s, {&across, &up}, &valid);
    CHECK(valid && got.size() == 3);
    if (got.size() == 3) CHECK(std::abs(got[0] - 25) < 0.02 && std::abs(got[1] - 25) < 0.02 && std::abs(got[2] - 50) < 0.02);
}

// A circle that touches all four sides: the disc and the four corners, each a piece.
TEST(cuts_that_meet_a_circle_touching_the_border)
{
    const auto s = square(10);
    CHECK(s);
    const ON_ArcCurve c(ON_Circle(ON_Plane(ON_3dPoint(5, 5, 0), ON_3dVector::ZAxis), 5));
    bool valid = false;
    const std::vector<double> got = areas(*s, {&c}, &valid);
    const double corner = (100 - 25 * ON_PI) / 4;
    CHECK(valid && got.size() == 5);
    if (got.size() == 5) {
        for (int i = 0; i < 4; ++i) CHECK(std::abs(got[size_t(i)] - corner) < 0.02);
        CHECK(std::abs(got[4] - 25 * ON_PI) < 0.05);
    }
}

// Two circles that touch each other in one point, inside the square: the two discs and what is round them.
TEST(cuts_that_meet_two_circles_touching_each_other)
{
    const auto s = square(10);
    CHECK(s);
    const ON_ArcCurve a(ON_Circle(ON_Plane(ON_3dPoint(3, 5, 0), ON_3dVector::ZAxis), 2)), b(ON_Circle(ON_Plane(ON_3dPoint(7, 5, 0), ON_3dVector::ZAxis), 2));
    bool valid = false;
    const std::vector<double> got = areas(*s, {&a, &b}, &valid);
    CHECK(valid && got.size() == 3);
    if (got.size() == 3) CHECK(std::abs(got[0] - 4 * ON_PI) < 0.02 && std::abs(got[1] - 4 * ON_PI) < 0.02 && std::abs(got[2] - (100 - 8 * ON_PI)) < 0.05);
}

// A circle that touches one side only closes off nothing but its disc: two pieces, as before.
TEST(cuts_that_meet_a_circle_touching_one_side)
{
    const auto s = square(10);
    CHECK(s);
    const ON_ArcCurve c(ON_Circle(ON_Plane(ON_3dPoint(5, 2, 0), ON_3dVector::ZAxis), 2));
    bool valid = false;
    const std::vector<double> got = areas(*s, {&c}, &valid);
    CHECK(valid && got.size() == 2);
    if (got.size() == 2) CHECK(std::abs(got[0] - 4 * ON_PI) < 0.02 && std::abs(got[1] - (100 - 4 * ON_PI)) < 0.05);
}

// A line from side to side through the inner corner of an L: two pieces, the corner a point of both.
TEST(cuts_that_meet_a_line_through_an_inner_corner)
{
    ON_Polyline pl;
    for (const ON_3dPoint& p : {ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0), ON_3dPoint(10, 5, 0), ON_3dPoint(5, 5, 0), ON_3dPoint(5, 10, 0), ON_3dPoint(0, 10, 0), ON_3dPoint(0, 0, 0)}) pl.Append(p);
    const ON_PolylineCurve outline(pl);
    auto r = dn::planarSurfaces({&outline}, ON_3dVector::ZAxis, kTol);
    CHECK(!r.breps.empty());
    if (r.breps.empty()) return;
    const ON_LineCurve l(ON_3dPoint(0, 5, 0), ON_3dPoint(5, 5, 0));  // ends in the inner corner
    const ON_LineCurve d(ON_3dPoint(0, 0, 0), ON_3dPoint(5, 5, 0));  // from the outer corner to the inner one
    bool valid = false;
    std::vector<double> got = areas(*r.breps[0], {&l}, &valid);
    CHECK(valid && got.size() == 2);
    if (got.size() == 2) CHECK(std::abs(got[0] - 25) < 0.02 && std::abs(got[1] - 50) < 0.02);
    got = areas(*r.breps[0], {&l, &d}, &valid);
    CHECK(valid && got.size() == 3);
    if (got.size() == 3) CHECK(std::abs(got[0] - 12.5) < 0.02 && std::abs(got[1] - 25) < 0.02 && std::abs(got[2] - 37.5) < 0.02);
}

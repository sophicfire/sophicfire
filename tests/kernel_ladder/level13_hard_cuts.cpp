// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card HARD (docs/commands/hard_cases.md), level 13: hard cuts. What Split and Trim share (core/Cutting.h: a surface
// or polysurface cut into regions by curves and surfaces), where it is known to be difficult: a cutter through the
// surface's corners, touching its border, ending inside it, lying on its border, running through a hole; a cut along
// a round surface's own seam or through its pole or apex; a cutter that only just dips in, and one that only touches;
// many cutters at once; a cut through a solid's edges.
// The answer is the regions: how many, and the area of each (sorted), in closed form. Split gives all of them, Trim
// takes one away, so both are right exactly when the regions are.
#include <algorithm>
#include <cmath>

#include "core/CurveMath.h"
#include "core/Cutting.h"
#include "core/Measure.h"
#include "kernel_ladder/shapes.h"

namespace {
using namespace ladder;
using namespace ladder::shapes;

std::unique_ptr<ON_Brep> flat(std::initializer_list<ON_3dPoint> pts, const ON_3dVector& up = ON_3dVector::ZAxis)
{
    ON_Polyline pl;
    for (const ON_3dPoint& p : pts) pl.Append(p);
    pl.Append(*pts.begin());
    const ON_PolylineCurve c(pl);
    auto r = dn::planarSurfaces({&c}, up, kTol);
    return r.breps.empty() ? nullptr : std::move(r.breps[0]);
}
std::unique_ptr<ON_Brep> square(double x0, double y0, double x1, double y1, double z = 0)
{
    return flat({P(x0, y0, z), P(x1, y0, z), P(x1, y1, z), P(x0, y1, z)});
}

// The length of a piece's free border.
double borderLength(const ON_Brep& b)
{
    double len = 0;
    for (int i = 0; i < b.m_E.Count(); ++i)
        if (b.m_E[i].m_ti.Count() == 1) len += dn::arcLength(b.m_E[i], b.m_E[i].Domain().Min(), b.m_E[i].Domain().Max());
    return len;
}

// The regions `cutters` cut `target` into, each a piece; their areas (sorted) must be `want`. A cut lies within the
// tolerance of where it should, so a region's area may be off by its border's length times the tolerance (and by a
// ten thousandth of itself, for the measuring). Timed: the cut and taking the regions out.
Made regions(const ON_Brep* target, const std::vector<const ON_Geometry*>& cutters, std::vector<double> want, const ON_3dVector& dir = ON_3dVector::ZAxis)
{
    Made m;
    if (!target) return Made{{}, "the surface to cut was not made"};
    for (const ON_Geometry* g : cutters)
        if (!g) return Made{{}, "a cutter was not made"};
    dn::BrepPieces p;
    std::vector<std::unique_ptr<ON_Brep>> pieces;
    m.opMs = timed([&] {
        p = dn::cutBrep(*target, cutters, dir, kTol);
        for (int r = 0; p.whole && r < p.regions; ++r) pieces.push_back(dn::regionBrep(p, r));
    });
    if (!p.whole) {
        m.why = "the cut gave nothing" + (p.warning.empty() ? std::string() : ": " + p.warning);
        return m;
    }
    std::vector<std::pair<double, double>> got;  // area, what it may be off by
    for (size_t r = 0; r < pieces.size(); ++r) {
        auto& b = pieces[r];
        if (!b) {
            m.problems.push_back("region " + std::to_string(r) + " of " + std::to_string(p.regions) + " could not be taken out");
            continue;
        }
        if (!b->IsValid()) m.problems.push_back("region " + std::to_string(r) + " is not a valid surface");
        const double area = dn::brepAreaProperties(*b).size;
        got.push_back({area, std::max(1e-4 * area, kTol * borderLength(*b))});
        m.add(std::move(b));
    }
    std::sort(got.begin(), got.end());
    std::sort(want.begin(), want.end());
    char text[160];
    if (got.size() != want.size()) {
        double sum = 0;
        for (const auto& g : got) sum += g.first;
        std::snprintf(text, sizeof text, "%zu regions (their areas add up to %.6g), want %zu", got.size(), sum, want.size());
        m.problems.push_back(text);
    } else {
        for (size_t i = 0; i < got.size(); ++i)
            if (std::abs(got[i].first - want[i]) > got[i].second) {
                std::snprintf(text, sizeof text, "a region's area is %.6g, want %.6g (may be off by %.2g)", got[i].first, want[i], got[i].second);
                m.problems.push_back(text);
            }
    }
    if (!p.warning.empty()) m.why = p.warning;
    return m;
}
// A capped loft's faces cut by a level plane at the height z: two regions that make up the whole.
Made loftCut(std::unique_ptr<ON_Brep> b, double z)
{
    auto plane = square(-9, -9, 9, 9, z);
    if (!b || !plane) return Made{{}, "an input was not made"};
    const double whole = dn::brepAreaProperties(*b).size;
    Made m;
    dn::BrepPieces p;
    std::vector<std::unique_ptr<ON_Brep>> pieces;
    m.opMs = timed([&] {
        p = dn::cutBrep(*b, {plane.get()}, ON_3dVector::ZAxis, kTol);
        for (int r = 0; p.whole && r < p.regions; ++r) pieces.push_back(dn::regionBrep(p, r));
    });
    if (!p.whole) {
        m.why = "the cut gave nothing" + (p.warning.empty() ? std::string() : ": " + p.warning);
        return m;
    }
    double sum = 0;
    for (auto& piece : pieces)
        if (piece) sum += dn::brepAreaProperties(*piece).size, m.add(std::move(piece));
    char text[160];
    if (p.regions != 2) std::snprintf(text, sizeof text, "%d regions, want 2", p.regions), m.problems.push_back(text);
    if (std::abs(sum - whole) > 1e-4 * whole) std::snprintf(text, sizeof text, "the regions' areas add up to %.6g, the whole is %.6g", sum, whole), m.problems.push_back(text);
    return m;
}
Expect openPieces()
{
    Expect e;
    e.closed = false;
    return e;
}
std::unique_ptr<ON_Brep> torus(double R, double r)
{
    return revolve(ON_ArcCurve(ON_Circle(ON_Plane(P(R, 0, 0), ON_3dVector::XAxis, ON_3dVector::ZAxis), r)), 2 * pi);
}

// ---- a curve across a flat surface
LADDER_TASK{"13_corner_to_corner", "a square cut by a line from one corner to the opposite one", true, false,
            [] {
                auto s = square(0, 0, 10, 10);
                const ON_LineCurve l(P(0, 0), P(10, 10));
                return regions(s.get(), {&l}, {50, 50});
            },
            openPieces()};

LADDER_TASK{"13_both_diagonals", "a square cut by both diagonals: they cross each other and end in the corners", true, false,
            [] {
                auto s = square(0, 0, 10, 10);
                const ON_LineCurve a(P(0, 0), P(10, 10)), b(P(0, 10), P(10, 0));
                return regions(s.get(), {&a, &b}, {25, 25, 25, 25});
            },
            openPieces()};

LADDER_TASK{"13_circle_touching_border", "a square cut by the circle that touches all four of its sides", true, false,
            [] {
                auto s = square(0, 0, 10, 10);
                const ON_ArcCurve c(ON_Circle(ON_Plane(P(5, 5, 0), ON_3dVector::ZAxis), 5));
                const double corner = (100 - 25 * pi) / 4;
                return regions(s.get(), {&c}, {25 * pi, corner, corner, corner, corner});
            },
            openPieces()};

LADDER_TASK{"13_ends_inside", "a line that stops inside the square: it cannot divide it, said with the reason", true, false,
            [] {
                auto s = square(0, 0, 10, 10);
                const ON_LineCurve l(P(0, 5), P(6, 5));
                return regions(s.get(), {&l}, {});
            },
            [] {
                Expect e;
                e.refused = true;
                return e;
            }()};

LADDER_TASK{"13_along_the_border", "a line lying on the square's own side: nothing is divided", true, false,
            [] {
                auto s = square(0, 0, 10, 10);
                const ON_LineCurve l(P(10, 0), P(10, 10));
                return regions(s.get(), {&l}, {100});
            },
            openPieces()};

LADDER_TASK{"13_through_a_hole", "a flat face with a round hole, cut by a line through the hole's middle", true, false,
            [] {
                ON_Polyline pl;
                for (const auto& p : {P(0, 0), P(20, 0), P(20, 10), P(0, 10), P(0, 0)}) pl.Append(p);
                const ON_PolylineCurve outline(pl);
                const ON_ArcCurve hole(ON_Circle(ON_Plane(P(10, 5, 0), ON_3dVector::ZAxis), 2));
                auto r = dn::planarSurfaces({&outline, &hole}, ON_3dVector::ZAxis, kTol);
                if (r.breps.size() != 1) return Made{{}, "the face with a hole was not made"};
                const ON_LineCurve l(P(10, -1), P(10, 11));
                return regions(r.breps[0].get(), {&l}, {100 - 2 * pi, 100 - 2 * pi});
            },
            openPieces()};

LADDER_TASK{"13_grid_of_18", "a 100 square cut by nine lines one way and nine the other: a hundred regions", false, false,
            [] {
                auto s = square(0, 0, 100, 100);
                std::vector<ON_LineCurve> lines;
                for (int i = 1; i < 10; ++i) lines.emplace_back(P(10.0 * i, 0), P(10.0 * i, 100)), lines.emplace_back(P(0, 10.0 * i), P(100, 10.0 * i));
                std::vector<const ON_Geometry*> cutters;
                for (const ON_LineCurve& l : lines) cutters.push_back(&l);
                return regions(s.get(), cutters, std::vector<double>(100, 100.0));
            },
            openPieces()};

// ---- a surface that only just dips in, and one that only touches
LADDER_TASK{"13_cylinder_dips_in", "a square cut by a cylinder (R 5) that dips 0.01 below it: a strip 0.632 wide", true, false,
            [] {
                auto s = square(0, 0, 10, 10);
                auto c = cylinder(ON_Plane(P(5, -1, 4.99), ON_3dVector::YAxis), 5, 12);
                const double w = 2 * std::sqrt(25 - 4.99 * 4.99);
                return regions(s.get(), {c.get()}, {10 * w, 5 * (10 - w), 5 * (10 - w)});
            },
            openPieces()};

LADDER_TASK{"13_cylinder_touches", "a square and a cylinder that only touches it along a line: nothing is divided", true, false,
            [] {
                auto s = square(0, 0, 10, 10);
                auto c = cylinder(ON_Plane(P(5, -1, 5), ON_3dVector::YAxis), 5, 12);
                return regions(s.get(), {c.get()}, {100});
            },
            openPieces()};

// ---- round surfaces: the seam, the poles, the apex
LADDER_TASK{"13_ball_along_seam", "a ball (R 5) cut by the plane its own seam and poles lie in: two halves", true, false,
            [] {
                auto s = sphere(P(0, 0, 0), 5);
                auto plane = flat({P(-7, 0, -7), P(7, 0, -7), P(7, 0, 7), P(-7, 0, 7)}, ON_3dVector::YAxis);
                return regions(s.get(), {plane.get()}, {50 * pi, 50 * pi});
            },
            Expect()};

LADDER_TASK{"13_ball_across_seam", "a ball (R 5) cut by a cylinder (R 2) that crosses its seam: two caps and the rest", true, false,
            [] {
                auto s = sphere(P(0, 0, 0), 5);
                auto c = cylinder(ON_Plane(P(-7, 0, 0), ON_3dVector::XAxis), 2, 14);
                const double cap = 2 * pi * 5 * (5 - std::sqrt(21.0));
                return regions(s.get(), {c.get()}, {cap, cap, 100 * pi - 2 * cap});
            },
            Expect()};

LADDER_TASK{"13_torus_through_equator", "a torus (R 8, r 2) cut by the plane of its outer rim, where its second seam lies: two halves", true, false,
            [] {
                auto t = torus(8, 2);
                auto plane = square(-12, -12, 12, 12);
                return regions(t.get(), {plane.get()}, {2 * pi * pi * 16, 2 * pi * pi * 16});
            },
            Expect()};

LADDER_TASK{"13_cone_through_apex", "a cone's side (R 5, height 10) cut by a plane through its apex: two halves", true, false,
            [] {
                auto c = revolve(ON_LineCurve(P(5, 0, 0), P(0, 0, 10)), 2 * pi);
                auto plane = flat({P(0, -7, -1), P(0, 7, -1), P(0, 7, 11), P(0, -7, 11)}, ON_3dVector::XAxis);
                const double half = pi * 5 * std::sqrt(125.0) / 2;
                return regions(c.get(), {plane.get()}, {half, half});
            },
            openPieces()};

// ---- a solid, and a free surface
LADDER_TASK{"13_cube_through_edges", "a cube's faces cut by the plane through two of its opposite edges: two halves of 300", true, false,
            [] {
                auto c = cube10();
                auto plane = flat({P(-2, -2, -2), P(12, -2, 12), P(12, 12, 12), P(-2, 12, -2)}, ON_3dVector(-1, 0, 1));
                return regions(c.get(), {plane.get()}, {300, 300});
            },
            Expect()};

LADDER_TASK{"13_smooth_loft_by_plane", "a capped loft through three circles off one axis, cut by a level plane (z 3)", true, false,
            [] {
                auto c0 = circleAt(0, 0, 0, 4), c1 = circleAt(0.5, 0, 5, 5), c2 = circleAt(0, 0.5, 10, 3);
                return loftCut(loftCapped({c0.get(), c1.get(), c2.get()}, dn::LoftStyle::Normal), 3);
            },
            Expect()};

LADDER_TASK{"13_free_loft_between_sections", "the free loft (level 04) cut by a level plane between two of its sections (z 3)", true, false,
            [] { return loftCut(dentedLoft(), 3); }, Expect()};

LADDER_TASK{"13_free_loft_at_section", "the free loft cut by a level plane at the height of its middle section (z 5): the cut runs along the surface's own knot line", true,
            false, [] { return loftCut(dentedLoft(), 5); }, Expect()};

}  // namespace

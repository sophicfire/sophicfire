// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card HARD (docs/commands/hard_cases.md), level 12: hard Booleans. BooleanUnion / Difference / Intersection as the
// app runs them, where they are known to be difficult: faces lying in one plane or on one cylinder, a solid with
// itself, one wholly inside the other, contact at a point, a cut along a surface's own seam, a wall near the
// tolerance, many solids at once, free surfaces through each other, a Boolean of an already filleted solid.
// Answers in closed form where there is one; the rest against OCCT's own Boolean of the same inputs.
#include <cmath>

#include "kernel_ladder/shapes.h"

namespace {
using namespace ladder;
using namespace ladder::shapes;
using dn::BooleanOp;

Expect solid(double v, int pieces = 1, int faces = -1, double rel = 1e-4)
{
    Expect e;
    e.volume = v, e.closed = true, e.pieces = pieces, e.rel = rel;
    if (faces >= 0) e.faces = faces;
    return e;
}
Expect likeOcct(int pieces = 1)
{
    Expect e;
    e.closed = true;
    if (pieces > 0) e.pieces = pieces;
    return e;
}
// The Boolean, timed by itself (making the inputs and OCCT's reference are left out).
Made boolean(const ON_Brep* a, const ON_Brep* b, BooleanOp op)
{
    Made m;
    const double ms = timed([&] { m = booleanOf(a, b, op); });
    m.opMs = ms;
    return m;
}
Made vsOcct(const ON_Brep* a, const ON_Brep* b, BooleanOp op)
{
    Made m = boolean(a, b, op);
    if (a && b) m.refVolume = occtBooleanVolume(*a, *b, op == BooleanOp::Union ? 0 : op == BooleanOp::Difference ? 1 : 2, m.refWhy);
    return m;
}
Made booleanOfSets(const std::vector<const ON_Brep*>& a, const std::vector<const ON_Brep*>& b, BooleanOp op)
{
    Made m;
    const double ms = timed([&] { m = sets(a, b, op); });
    m.opMs = ms;
    return m;
}
std::unique_ptr<ON_Brep> torus(double R, double r)
{
    return revolve(ON_ArcCurve(ON_Circle(ON_Plane(P(R, 0, 0), ON_3dVector::XAxis, ON_3dVector::ZAxis), r)), 2 * pi);
}

// ---- faces in one plane, on one cylinder
LADDER_TASK{"12_flush_side_union", "a box against a larger box's side, their bottoms in one plane: the touching faces overlap in part", true, false,
            [] {
                auto a = cube10(), b = box(10, 2, 0, 18, 8, 6);
                return boolean(a.get(), b.get(), BooleanOp::Union);
            },
            solid(1000 + 8 * 6 * 6)};

LADDER_TASK{"12_flush_corner_difference", "a corner taken out of a cube by a box whose three outer faces lie in the cube's", true, false,
            [] {
                auto a = cube10(), b = box(6, 6, 6, 10, 10, 10);
                return boolean(a.get(), b.get(), BooleanOp::Difference);
            },
            solid(1000 - 64, 1, 9)};

LADDER_TASK{"12_coaxial_cylinders_union", "two cylinders of one radius on one axis, overlapping by 4: their round faces lie on one cylinder", true, false,
            [] {
                auto a = upright(0, 0, 0, 5, 10), b = upright(0, 0, 6, 5, 10);
                return boolean(a.get(), b.get(), BooleanOp::Union);
            },
            solid(25 * pi * 16)};

// ---- a solid with itself
LADDER_TASK{"12_same_union", "a cube united with a copy of itself: the cube", true, false,
            [] {
                auto a = cube10(), b = cube10();
                return boolean(a.get(), b.get(), BooleanOp::Union);
            },
            solid(1000, 1, 6)};

LADDER_TASK{"12_same_intersection", "a cube's intersection with a copy of itself: the cube", true, false,
            [] {
                auto a = cube10(), b = cube10();
                return boolean(a.get(), b.get(), BooleanOp::Intersection);
            },
            solid(1000, 1, 6)};

// Nothing left is an answer, not an error: the kernel gives no solid and no error, and the command says "Nothing is left".
LADDER_TASK{"12_same_difference", "a cube less a copy of itself: nothing is left, and that is not an error", true, false,
            [] {
                auto a = cube10(), b = cube10();
                Made m = boolean(a.get(), b.get(), BooleanOp::Difference);
                if (m.breps.empty() && m.why.empty()) m.why = "nothing is left, no error (the right answer)";
                else if (m.breps.empty()) m.problems.push_back("an error where the answer is that nothing is left: " + m.why);
                return m;
            },
            [] {
                Expect e;
                e.refused = true;
                return e;
            }()};

// ---- inside, and touching at a point
LADDER_TASK{"12_void_inside", "a small box wholly inside a cube taken out: a solid with a hollow (992)", true, false,
            [] {
                auto a = cube10(), b = box(4, 4, 4, 6, 6, 6);
                return boolean(a.get(), b.get(), BooleanOp::Difference);
            },
            [] {
                Expect e;
                e.volume = 992, e.closed = true, e.area = 624;
                return e;
            }()};

LADDER_TASK{"12_balls_touch_union", "two balls touching at one point, united: two solids as they were", true, false,
            [] {
                auto a = sphere(P(0, 0, 0), 5), b = sphere(P(10, 0, 0), 5);
                return boolean(a.get(), b.get(), BooleanOp::Union);
            },
            solid(2 * 4 * pi * 125 / 3, 2)};

// ---- along a surface's own seam
LADDER_TASK{"12_torus_along_seam", "a torus (R 8, r 2) cut in half by a box whose face lies in the plane of the torus's seam", true, false,
            [] {
                auto t = torus(8, 2), b = box(-12, 0, -3, 12, 12, 3);
                return boolean(t.get(), b.get(), BooleanOp::Difference);
            },
            solid(pi * pi * 8 * 4)};

// ---- near the tolerance
LADDER_TASK{"12_sliver_walls", "a pocket that leaves walls 0.002 thick (twice the tolerance) round a cube", true, false,
            [] {
                auto a = cube10(), b = box(0.002, 0.002, 0.002, 9.998, 9.998, 11);
                Made m = boolean(a.get(), b.get(), BooleanOp::Difference);
                if (m.breps.empty() && m.why.empty()) m.why = "no solid and no error: the command would say that nothing is left and remove both";
                return m;
            },
            solid(1000 - 9.996 * 9.996 * 9.998, 1, 11)};

// ---- many at once
LADDER_TASK{"12_hundred_holes", "a hundred round holes through a plate in one difference", false, false,
            [] {
                auto plate = box(0, 0, 0, 100, 100, 2);
                std::vector<std::unique_ptr<ON_Brep>> holes;
                std::vector<const ON_Brep*> hp;
                for (int i = 0; i < 10; ++i)
                    for (int j = 0; j < 10; ++j) holes.push_back(upright(5 + 10 * i, 5 + 10 * j, -1, 2, 4)), hp.push_back(holes.back().get());
                return booleanOfSets({plate.get()}, hp, BooleanOp::Difference);
            },
            solid(20000 - 100 * 8 * pi, 1, 106)};

// Six 10 x 10 x 3 slabs about one axis, 15 degrees apart: a 24 pointed star. Its outline has corners at 5 sqrt 2 and
// inner corners at 5 / cos 37.5 from the axis, 7.5 degrees apart: 48 triangles.
LADDER_TASK{"12_star_of_six", "six square slabs turned 15 degrees apart about one axis, united: a star of 24 points", false, false,
            [] {
                std::vector<std::unique_ptr<ON_Brep>> slabs;
                std::vector<const ON_Brep*> rest;
                for (int i = 0; i < 6; ++i) {
                    ON_Xform turn;
                    turn.Rotation(i * pi / 12, ON_3dVector::ZAxis, P(0, 0, 0));
                    auto b = box(-5, -5, 0, 5, 5, 3);
                    slabs.push_back(transformed(b.get(), turn));
                    if (i) rest.push_back(slabs.back().get());
                }
                return booleanOfSets({slabs[0].get()}, rest, BooleanOp::Union);
            },
            solid(3 * 24 * (5 * std::sqrt(2.0)) * (5 / std::cos(37.5 * pi / 180)) * std::sin(7.5 * pi / 180))};

// ---- free surfaces, and a solid that was filleted first
LADDER_TASK{"12_smooth_through_smooth", "a loft through three circles off one axis and a copy turned 90 degrees through it, intersected", true, true,
            [] {
                auto c0 = circleAt(0, 0, 0, 4), c1 = circleAt(0.5, 0, 5, 5), c2 = circleAt(0, 0.5, 10, 3);
                auto a = loftCapped({c0.get(), c1.get(), c2.get()}, dn::LoftStyle::Normal);
                ON_Xform turn;
                turn.Rotation(pi / 2, ON_3dVector::XAxis, P(0, 0, 5));
                auto b = a ? transformed(a.get(), turn) : nullptr;
                return vsOcct(a.get(), b.get(), BooleanOp::Intersection);
            },
            likeOcct()};

// The free loft's middle section has a corner, so its side has a faint crease from bottom to top.
LADDER_TASK{"12_free_through_free", "the free loft (level 04, its side creased) and a copy turned 90 degrees through it, intersected", false, true,
            [] {
                auto a = dentedLoft();
                ON_Xform turn;
                turn.Rotation(pi / 2, ON_3dVector::XAxis, P(0, 0, 5));
                auto b = a ? transformed(a.get(), turn) : nullptr;
                return vsOcct(a.get(), b.get(), BooleanOp::Intersection);
            },
            likeOcct()};

LADDER_TASK{"12_free_minus_free", "the free loft less the copy turned through it", false, true,
            [] {
                auto a = dentedLoft();
                ON_Xform turn;
                turn.Rotation(pi / 2, ON_3dVector::XAxis, P(0, 0, 5));
                auto b = a ? transformed(a.get(), turn) : nullptr;
                return vsOcct(a.get(), b.get(), BooleanOp::Difference);
            },
            likeOcct(0)};

LADDER_TASK{"12_filleted_minus_cylinder", "a cube with every edge rounded (r 1), a cylinder (R 2) taken out through two of its faces", true, true,
            [] {
                auto c = cube10();
                std::vector<int> all;
                for (int i = 0; i < c->m_E.Count(); ++i) all.push_back(i);
                auto f = only(round(c.get(), all, 1, false));
                auto d = cylinder(ON_Plane(P(-1, 5, 5), ON_3dVector::XAxis), 2, 12);
                return vsOcct(f.get(), d.get(), BooleanOp::Difference);
            },
            // The rounded cube (level 05) less the cylinder's 10 inside it.
            [] {
                Expect e = solid(512 + 384 + 24 * pi + 4 * pi / 3 - 40 * pi, 1, 27);
                return e;
            }()};

LADDER_TASK{"12_ball_minus_torus", "a ball (R 9) less a torus (R 8, r 2) round it: a groove whose two edges are circles on the ball", true, true,
            [] {
                auto s = sphere(P(0, 0, 0), 9), t = torus(8, 2);
                return vsOcct(s.get(), t.get(), BooleanOp::Difference);
            },
            likeOcct()};

}  // namespace

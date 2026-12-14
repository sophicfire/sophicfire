// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 60B, level 02: Booleans of level 01's solids. Overlaps, coincident and coplanar faces, solids touching only
// along an edge or at a corner, tangent and nearly tangent (1e-3 and 1e-6) contact, a cut through a seam and the poles,
// knife edges. Answers in closed form.
#include <cmath>

#include "kernel_ladder/shapes.h"

namespace {
using namespace ladder;
using namespace ladder::shapes;
using Op = dn::BooleanOp;

Expect solid(double v, int pieces = 1)
{
    Expect e;
    e.volume = v, e.closed = true, e.pieces = pieces;
    return e;
}
template <class F>
Expect with(Expect e, F f)
{
    f(e);
    return e;
}

LADDER_TASK{"02_union_overlap", "two cubes overlapping at a corner, union", true, false, [] { return one(cornerUnion()); },
            with(solid(1875), [](Expect& e) {
                e.area = 1050, e.centroid = P(7.5, 7.5, 7.5), e.faces = 12, e.box = Box{P(0, 0, 0), P(15, 15, 15)};
            })};

LADDER_TASK{"02_diff_overlap", "a cube minus a cube at its corner", true, false, [] { return one(cornerNotch()); },
            with(solid(875), [](Expect& e) {
                e.area = 600, e.centroid = P(1, 1, 1) * ((5000 - 937.5) / 875), e.faces = 9;
            })};

LADDER_TASK{"02_intersect_overlap", "two cubes overlapping at a corner, intersection", true, false,
            [] {
                auto a = cube10(), b = box(5, 5, 5, 15, 15, 15);
                return booleanOf(a.get(), b.get(), Op::Intersection);
            },
            with(solid(125), [](Expect& e) { e.area = 150, e.centroid = P(7.5, 7.5, 7.5), e.faces = 6, e.edges = 12; })};

LADDER_TASK{"02_union_shared_face", "two cubes sharing a whole face", true, false,
            [] {
                auto a = cube10(), b = box(10, 0, 0, 20, 10, 10);
                return booleanOf(a.get(), b.get(), Op::Union);
            },
            with(solid(2000), [](Expect& e) { e.area = 1000, e.centroid = P(10, 5, 5), e.faces = 6, e.edges = 12; })};

LADDER_TASK{"02_union_coplanar_overlap", "two boxes on one base overlapping (top and bottom coplanar)", true, false,
            [] { return one(coplanarUnion()); },
            with(solid(1750), [](Expect& e) { e.area = 950, e.centroid = P(7.5, 7.5, 5), e.faces = 10, e.edges = 24; })};

LADDER_TASK{"02_diff_pocket_coplanar_top", "a pocket whose top is the cube's top", true, false,
            [] {
                auto a = cube10(), b = box(2, 2, 5, 8, 8, 10);
                return booleanOf(a.get(), b.get(), Op::Difference);
            },
            with(solid(820), [](Expect& e) {
                e.area = 720, e.centroid = P(5, 5, (5000 - 180 * 7.5) / 820), e.faces = 11, e.edges = 24;
            })};

LADDER_TASK{"02_diff_through_coplanar", "a square hole flush with both ends", true, false,
            [] {
                auto a = cube10(), b = box(2, 2, 0, 8, 8, 10);
                return booleanOf(a.get(), b.get(), Op::Difference);
            },
            with(solid(640), [](Expect& e) { e.area = 768, e.centroid = P(5, 5, 5), e.faces = 10, e.edges = 24; })};

// Touching only along an edge, or at a corner: no shared volume, two separate solids (a valid solid cannot be
// non-manifold).
LADDER_TASK{"02_union_edge_touch", "two cubes touching along one edge", true, false,
            [] {
                auto a = cube10(), b = box(10, 10, 0, 20, 20, 10);
                return booleanOf(a.get(), b.get(), Op::Union);
            },
            with(solid(2000, 2), [](Expect& e) { e.area = 1200; })};

LADDER_TASK{"02_union_vertex_touch", "two cubes touching at one corner", true, false,
            [] {
                auto a = cube10(), b = box(10, 10, 10, 20, 20, 20);
                return booleanOf(a.get(), b.get(), Op::Union);
            },
            with(solid(2000, 2), [](Expect& e) { e.area = 1200; })};

// The cylinder r 5 in the box 10 x 10: tangent along four lines.
LADDER_TASK{"02_tangent_union", "a cylinder tangent inside a box, union", true, false,
            [] {
                auto a = box(-5, -5, 0, 5, 5, 10), b = upright(0, 0, 0, 5, 10);
                return booleanOf(a.get(), b.get(), Op::Union);
            },
            with(solid(1000), [](Expect& e) { e.area = 600, e.faces = 6; })};

LADDER_TASK{"02_tangent_difference", "a box minus the cylinder tangent inside it: four corner pieces", true, false,
            [] {
                auto a = box(-5, -5, 0, 5, 5, 10), b = upright(0, 0, 0, 5, 10);
                return booleanOf(a.get(), b.get(), Op::Difference);
            },
            with(solid(1000 - 250 * pi, 4), [](Expect& e) { e.area = 2 * (100 - 25 * pi) + 400 + 100 * pi; })};

// A cylinder r 5 and a box reaching `depth` into it: a sliver of a circular segment.
double segment(double r, double h) { return r * r * std::acos((r - h) / r) - (r - h) * std::sqrt(2 * r * h - h * h); }
Made nearTangent(double depth)
{
    auto a = upright(0, 0, 0, 5, 10), b = box(5 - depth, -5, 0, 15, 5, 10);
    return booleanOf(a.get(), b.get(), Op::Union);
}
LADDER_TASK{"02_near_tangent_1e-3", "a box reaching 0.001 into a cylinder, union", true, false, [] { return nearTangent(1e-3); },
            solid(250 * pi + 10 * 10 * (10 + 1e-3) - 10 * segment(5, 1e-3))};
LADDER_TASK{"02_near_tangent_1e-6", "a box reaching 0.000001 into a cylinder (below tolerance), union", true, false,
            [] { return nearTangent(1e-6); }, with(solid(250 * pi + 1000), [](Expect& e) { e.pieces.reset(); e.rel = 1e-5; })};

// A slot through the cylinder's seam (at +x): removed area is the integral over |y| < 1 of sqrt(25 - y^2) - 3.
double slotArea()
{
    auto F = [](double y) { return y / 2 * std::sqrt(25 - y * y) + 12.5 * std::asin(y / 5); };
    return F(1) - F(-1) - 6;
}
LADDER_TASK{"02_cut_through_seam", "a slot cut across a cylinder's seam", true, false,
            [] {
                auto a = upright(0, 0, 0, 5, 10), b = box(3, -1, -1, 7, 1, 11);
                return booleanOf(a.get(), b.get(), Op::Difference);
            },
            solid(10 * (25 * pi - slotArea()))};

LADDER_TASK{"02_sphere_half_through_poles", "a sphere cut in half through its poles and seam", true, false,
            [] { return one(hemisphere()); },
            with(solid(250 * pi / 3), [](Expect& e) { e.area = 75 * pi, e.centroid = P(-15.0 / 8, 0, 0), e.faces = 2; })};

// A cylinder along x, its axis on the box's top and tangent to its bottom: two pieces, each with a knife edge.
LADDER_TASK{"02_knife_edges", "a box minus a cylinder tangent to its bottom: two pieces with knife edges", true, false,
            [] {
                auto a = box(0, 0, 0, 10, 10, 5), b = cylinder(ON_Plane(P(-1, 5, 5), P(-1, 6, 5), P(-1, 5, 6)), 5, 12);
                return booleanOf(a.get(), b.get(), Op::Difference);
            },
            solid(500 - 125 * pi, 2)};

LADDER_TASK{"02_steinmetz", "two crossing cylinders r 5, intersection", true, false,
            [] {
                auto a = cylinder(ON_Plane(P(0, 0, -6), ON_3dVector::ZAxis), 5, 12);
                auto b = cylinder(ON_Plane(P(-6, 0, 0), P(-6, 1, 0), P(-6, 0, 1)), 5, 12);
                return booleanOf(a.get(), b.get(), Op::Intersection);
            },
            with(solid(16 * 125 / 3.0), [](Expect& e) { e.area = 400, e.centroid = P(0, 0, 0); })};

LADDER_TASK{"02_coaxial_stack", "a cylinder r 3 on a cylinder r 5 (faces on each other)", true, false,
            [] {
                auto a = upright(0, 0, 0, 5, 10), b = upright(0, 0, 10, 3, 5);
                return booleanOf(a.get(), b.get(), Op::Union);
            },
            with(solid(295 * pi), [](Expect& e) { e.area = 180 * pi, e.centroid = P(0, 0, (1250 + 45 * 12.5) / 295), e.faces = 5; })};

LADDER_TASK{"02_coaxial_bore", "a cylinder minus a coaxial one of the same height (ends coplanar)", true, false,
            [] {
                auto a = upright(0, 0, 0, 5, 10), b = upright(0, 0, 0, 3, 10);
                return booleanOf(a.get(), b.get(), Op::Difference);
            },
            with(solid(160 * pi), [](Expect& e) { e.area = 192 * pi, e.faces = 4; })};

}  // namespace

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 60B, level 01: primitives. Every answer in closed form.
#include <cmath>

#include "kernel_ladder/shapes.h"

namespace {
using namespace ladder;
using namespace ladder::shapes;

Expect solid(double v, double a, ON_3dPoint c, Box b, int faces = -1, int edges = -1)
{
    Expect e;
    e.volume = v, e.area = a, e.centroid = c, e.box = b, e.closed = true, e.pieces = 1;
    if (faces >= 0) e.faces = faces;
    if (edges >= 0) e.edges = edges;
    return e;
}

LADDER_TASK{"01_box", "box 10 x 20 x 30", true, false, [] { return one(box(0, 0, 0, 10, 20, 30)); },
            solid(6000, 2200, P(5, 10, 15), {P(0, 0, 0), P(10, 20, 30)}, 6, 12)};

LADDER_TASK{"01_cylinder", "cylinder r 5, h 10", true, false, [] { return one(upright(0, 0, 0, 5, 10)); },
            solid(250 * pi, 150 * pi, P(0, 0, 5), {P(-5, -5, 0), P(5, 5, 10)}, 3)};

LADDER_TASK{"01_sphere", "sphere r 5 at (1,2,3)", true, false, [] { return one(sphere(P(1, 2, 3), 5)); },
            solid(4.0 / 3 * pi * 125, 100 * pi, P(1, 2, 3), {P(-4, -3, -2), P(6, 7, 8)}, 1)};

LADDER_TASK{"01_cone", "cone r 4, h 9", true, false,
            [] { return one(dn::coneSolid(ON_Circle(ON_Plane::World_xy, 4), 9, kTol)); },
            solid(48 * pi, 16 * pi + 4 * pi * std::sqrt(97.0), P(0, 0, 9.0 / 4), {P(-4, -4, 0), P(4, 4, 9)}, 2)};

// Frustum R 4, r 2, h 6: V = pi h (R^2 + Rr + r^2) / 3, centroid h (R^2 + 2Rr + 3r^2) / (4 (R^2 + Rr + r^2)).
LADDER_TASK{"01_truncated_cone", "frustum r 4 to 2, h 6", true, false,
            [] { return one(dn::truncatedConeSolid(ON_Circle(ON_Plane::World_xy, 4), 6, 2, kTol)); },
            solid(56 * pi, 20 * pi + 6 * pi * std::sqrt(40.0), P(0, 0, 6.0 * (16 + 16 + 12) / (4 * 28)), {P(-4, -4, 0), P(4, 4, 6)}, 3)};

LADDER_TASK{"01_torus", "torus R 10, r 2", true, false,
            [] { return one(dn::torusSolid(ON_Circle(ON_Plane::World_xy, 10), 2, kTol)); },
            solid(2 * pi * pi * 10 * 4, 4 * pi * pi * 10 * 2, P(0, 0, 0), {P(-12, -12, -2), P(12, 12, 2)}, 1)};

LADDER_TASK{"01_tube", "tube r 5 / 3, h 10", true, false,
            [] { return one(dn::tubeSolid(ON_Circle(ON_Plane::World_xy, 5), 3, 10, kTol)); },
            solid(160 * pi, 192 * pi, P(0, 0, 5), {P(-5, -5, 0), P(5, 5, 10)}, 4)};

// No closed form for the ellipsoid's area: OCCT measures it too.
LADDER_TASK{"01_ellipsoid", "ellipsoid 3 x 4 x 5", true, true,
            [] { return one(dn::ellipsoidSolid(ON_Plane::World_xy, 3, 4, 5, kTol)); },
            [] {
                Expect e = solid(80 * pi, 0, P(0, 0, 0), {P(-3, -4, -5), P(3, 4, 5)}, 1);
                e.area.reset();
                e.crossCheck = true;
                return e;
            }()};

LADDER_TASK{"01_pyramid", "square pyramid 10, h 12", true, false,
            [] { return one(dn::pyramidSolid({P(-5, -5), P(5, -5), P(5, 5), P(-5, 5)}, 12, kTol)); },
            solid(400, 360, P(0, 0, 3), {P(-5, -5, 0), P(5, 5, 12)}, 5, 8)};

}  // namespace

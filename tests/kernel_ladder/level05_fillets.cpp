// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 60B, level 05: fillets (FilletEdge as the app runs it, Kernel=Auto) on level 01-03 shapes: constant radius,
// a ring of edges, all edges with corners, a round edge, concave edges, a variable radius, one too big to fit.
// Closed forms by Pappus where the edge is straight or round; the rest measured again by OCCT.
#include <cmath>

#include "kernel_ladder/shapes.h"

namespace {
using namespace ladder;
using namespace ladder::shapes;

Expect solid(double v, double a = -1, int faces = -1)
{
    Expect e;
    e.volume = v, e.closed = true, e.pieces = 1;
    if (a >= 0) e.area = a;
    if (faces >= 0) e.faces = faces;
    return e;
}
Expect crossed()
{
    Expect e;
    e.closed = true, e.pieces = 1, e.crossCheck = true;
    return e;
}
const double q = 1 - pi / 4;  // the corner a ball of radius 1 leaves, per unit length

bool vertical(const ON_3dPoint& p) { return (at(p.x, 0) || at(p.x, 10)) && (at(p.y, 0) || at(p.y, 10)); }

LADDER_TASK{"05_cube_one_edge", "one vertical edge of a cube, r 1", true, false, [] { return one(filletedCubeOneEdge()); },
            [] {
                Expect e = solid(1000 - q * 10, 600 - 20 + 5 * pi - 2 * q, 7);
                e.box = Box{P(0, 0, 0), P(10, 10, 10)};
                return e;
            }()};

LADDER_TASK{"05_cube_four_vertical", "the four vertical edges of a cube, r 2", true, false, [] { return one(filletedCubeVertical(2)); },
            [] {
                Expect e = solid(1000 - 40 * (4 - pi), 408 + 48 * pi, 10);
                e.centroid = P(5, 5, 5);
                return e;
            }()};

// Every edge r 1: the inner box 8^3 grown by a ball of radius 1.
LADDER_TASK{"05_cube_all_edges", "all twelve edges of a cube, r 1 (corners)", true, false,
            [] {
                auto c = cube10();
                std::vector<int> all;
                for (int i = 0; i < c->m_E.Count(); ++i) all.push_back(i);
                return round(c.get(), all, 1, false);
            },
            [] {
                Expect e = solid(512 + 384 + 24 * pi + 4 * pi / 3, 384 + 52 * pi, 26);
                e.centroid = P(5, 5, 5);
                return e;
            }()};

// The top rim of a cylinder R 5, h 10, r 1: the corner square [4,5] x [9,10] less the quarter disc round (4, 9),
// revolved (its centroid (4.5 - pi - 1/3) / q from the axis); the round face by Pappus (arc centroid 4 + 2/pi).
LADDER_TASK{"05_cylinder_top_rim", "the top rim of a cylinder, r 1", true, false,
            [] {
                auto c = upright(0, 0, 0, 5, 10);
                return round(c.get(), edgesWhere(*c, [](const ON_3dPoint& p) { return at(p.z, 10); }), 1, false);
            },
            [] {
                Expect e = solid(250 * pi - 2 * pi * (4.5 - pi - 1.0 / 3), 133 * pi + 4 * pi * pi, 4);
                e.centroid.reset();
                return e;
            }()};

// The top rim of plateWithHole's hole (R 2, plate 2 thick), r 0.5: the corner [2, 2.5] x [1.5, 2] less the quarter disc
// round (2.5, 1.5), revolved round the hole's axis.
LADDER_TASK{"05_hole_rim", "the top rim of a hole through a plate (level 02), r 0.5", true, false,
            [] {
                auto b = plateWithHole();
                if (!b) return Made{{}, "the plate was not made"};
                const ON_3dPoint c(10, 5, 2);
                return round(b.get(), edgesWhere(*b, [&](const ON_3dPoint& p) { return at(p.z, 2) && near(p.DistanceTo(c), 2); }), 0.5, false);
            },
            solid(400 - 8 * pi - 2 * pi * 0.25 * (2.25 - 0.625 * pi + 1.0 / 6))};

LADDER_TASK{"05_concave_l", "the inside vertical edge of level 03's L block, r 1 (adds material)", true, false,
            [] {
                auto b = lBlock();
                return round(b.get(), edgesWhere(*b, [](const ON_3dPoint& p) { return at(p.x, 3) && at(p.y, 3); }), 1, false);
            },
            solid(180 + q * 4, -1, 9)};

LADDER_TASK{"05_coplanar_union_concave", "the two inside edges of level 02's coplanar union, r 1", true, false,
            [] {
                auto b = coplanarUnion();
                if (!b) return Made{{}, "the union was not made"};
                return round(b.get(), edgesWhere(*b, [](const ON_3dPoint& p) { return (at(p.x, 10) && at(p.y, 5)) || (at(p.x, 5) && at(p.y, 10)); }), 1, false);
            },
            solid(1750 + 2 * q * 10, -1, 12)};

LADDER_TASK{"05_notch_inner_corner", "the three concave edges at level 02's notch corner, r 1", true, true,
            [] {
                auto b = cornerNotch();
                if (!b) return Made{{}, "the notch was not made"};
                return round(b.get(), edgesWhere(*b, [](const ON_3dPoint& p) {
                    const int fives = int(at(p.x, 5)) + int(at(p.y, 5)) + int(at(p.z, 5));
                    return fives >= 2 && p.x >= 5 - 1e-9 && p.y >= 5 - 1e-9 && p.z >= 5 - 1e-9;
                }), 1, false);
            },
            [] {
                Expect e = crossed();
                return e;
            }()};

LADDER_TASK{"05_hemisphere_rim", "the flat rim of level 02's hemisphere, r 1", true, true,
            [] {
                auto b = hemisphere();
                if (!b) return Made{{}, "the hemisphere was not made"};
                return round(b.get(), edgesWhere(*b, [](const ON_3dPoint& p) { return near(p.x, 0) && near(p.DistanceTo(P(0, 0, 0)), 5); }), 1, false);
            },
            crossed()};

LADDER_TASK{"05_variable_radius", "one vertical edge of a cube, radius 1 at the foot to 2 at the top (OCCT)", true, true,
            [] {
                auto c = cube10();
                const auto es = edgesWhere(*c, [](const ON_3dPoint& p) { return at(p.x, 10) && at(p.y, 10); });
                if (es.size() != 1) return Made{{}, "edge not found"};
                dn::EdgeShape sh;
                sh.edge = es[0];
                sh.radii = {{P(10, 10, 0), 1.0}, {P(10, 10, 10), 2.0}};
                dn::EdgeRoundResult r = dn::shapeEdges(*c, {sh}, false, kTol);
                return one(std::move(r.brep), r.failed.empty() ? "" : (r.why.empty() ? "failed" : r.why[0]));
            },
            [] {
                Expect e = crossed();
                e.faces = 7;
                return e;
            }()};

LADDER_TASK{"05_too_big_refused", "the four vertical edges of a 10 cube with r 6: cannot fit, refused", true, false,
            [] {
                auto c = cube10();
                return round(c.get(), edgesWhere(*c, vertical), 6, false);
            },
            [] {
                Expect e;
                e.refused = true;
                return e;
            }()};

}  // namespace

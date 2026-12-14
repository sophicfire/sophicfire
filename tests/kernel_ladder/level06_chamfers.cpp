// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 60B, level 06: chamfers (ChamferEdge as the app runs it) on level 01-05 shapes, two distances, and a Boolean
// through a bevel (a known weak spot: docs/commands/batch46_plan.md).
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
const double r2 = std::sqrt(2.0);

LADDER_TASK{"06_cube_one_edge", "one vertical edge of a cube, 1", true, false,
            [] {
                auto c = cube10();
                return round(c.get(), edgesWhere(*c, [](const ON_3dPoint& p) { return at(p.x, 10) && at(p.y, 10); }), 1, true);
            },
            solid(995, 600 - 20 + 10 * r2 - 1, 7)};

// The ring round the top face: the top layer becomes a frustum from 10^2 to 8^2.
LADDER_TASK{"06_cube_top_ring", "the four edges round a cube's top, 1", true, false,
            [] {
                auto c = cube10();
                return round(c.get(), edgesWhere(*c, [](const ON_3dPoint& p) { return at(p.z, 10); }), 1, true);
            },
            solid(1000 - (100 - (100 + 64 + 80) / 3.0), 524 + 36 * r2, 10)};

LADDER_TASK{"06_cube_all_edges", "all twelve edges of a cube, 1 (corners)", true, true,
            [] {
                auto c = cube10();
                std::vector<int> all;
                for (int i = 0; i < c->m_E.Count(); ++i) all.push_back(i);
                return round(c.get(), all, 1, true);
            },
            [] {
                Expect e = crossed();
                e.centroid = P(5, 5, 5);
                return e;
            }()};

// The triangle of legs 1 at the top rim of a cylinder R 5, revolved (centroid R - 1/3 from the axis).
LADDER_TASK{"06_cylinder_top_rim", "the top rim of a cylinder, 1", true, true,
            [] {
                auto c = upright(0, 0, 0, 5, 10);
                return round(c.get(), edgesWhere(*c, [](const ON_3dPoint& p) { return at(p.z, 10); }), 1, true);
            },
            [] {
                Expect e = solid(250 * pi - 14 * pi / 3, 131 * pi + 9 * r2 * pi, 4);
                e.crossCheck = true;
                return e;
            }()};

LADDER_TASK{"06_hole_rim", "the top rim of level 02's hole through a plate, 0.5", true, false,
            [] {
                auto b = plateWithHole();
                if (!b) return Made{{}, "the plate was not made"};
                const ON_3dPoint c(10, 5, 2);
                return round(b.get(), edgesWhere(*b, [&](const ON_3dPoint& p) { return at(p.z, 2) && near(p.DistanceTo(c), 2); }), 0.5, true);
            },
            solid(400 - 8 * pi - 2 * pi * (2 + 0.5 / 3) * 0.125)};

LADDER_TASK{"06_two_distances", "one edge of a cube, 1 on one face and 2 on the other (OCCT)", true, true,
            [] {
                auto c = cube10();
                const auto es = edgesWhere(*c, [](const ON_3dPoint& p) { return at(p.x, 10) && at(p.y, 10); });
                if (es.size() != 1) return Made{{}, "edge not found"};
                dn::EdgeShape sh;
                sh.edge = es[0];
                sh.d1 = 1, sh.d2 = 2;
                sh.face = c->m_E[es[0]].m_ti.Count() ? c->m_T[c->m_E[es[0]].m_ti[0]].Face()->m_face_index : -1;
                dn::EdgeRoundResult r = dn::shapeEdges(*c, {sh}, true, kTol);
                return one(std::move(r.brep), r.failed.empty() ? "" : (r.why.empty() ? "failed" : r.why[0]));
            },
            solid(990, -1, 7)};

LADDER_TASK{"06_after_fillet", "the top ring of level 05's filleted cube (a round edge in it), 0.5", true, true,
            [] {
                auto b = filletedCubeOneEdge();
                if (!b) return Made{{}, "the fillet was not made"};
                return round(b.get(), edgesWhere(*b, [](const ON_3dPoint& p) { return at(p.z, 10); }), 0.5, true);
            },
            crossed()};

// A bevel 3 on the cube's top edge along x (y 10, z 10), then a hole r 1 drilled down through the bevel at y 8.5. The
// bevel is a plane, so the hole takes pi r^2 times the height at its axis (8.5).
LADDER_TASK{"06_hole_through_bevel", "a hole drilled through a bevel (Boolean on a chamfer face)", true, false,
            [] {
                auto c = cube10();
                auto b = only(round(c.get(), edgesWhere(*c, [](const ON_3dPoint& p) { return at(p.y, 10) && at(p.z, 10); }), 3, true));
                if (!b) return Made{{}, "the bevel was not made"};
                auto h = upright(5, 8.5, -1, 1, 12);
                return booleanVsOcct(b.get(), h.get(), dn::BooleanOp::Difference);
            },
            solid(955 - 8.5 * pi)};

}  // namespace

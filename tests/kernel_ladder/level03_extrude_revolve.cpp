// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 60B, level 03: extrusions and revolutions of line-and-arc profiles. Answers in closed form (Pappus for the
// revolutions).
#include <cmath>

#include "kernel_ladder/shapes.h"

namespace {
using namespace ladder;
using namespace ladder::shapes;

Expect solid(double v, double a, ON_3dPoint c, int faces = -1, int edges = -1)
{
    Expect e;
    e.volume = v, e.area = a, e.centroid = c, e.closed = true, e.pieces = 1;
    if (faces >= 0) e.faces = faces;
    if (edges >= 0) e.edges = edges;
    return e;
}

LADDER_TASK{"03_extrude_l", "an L profile extruded 4", true, false, [] { return one(lBlock()); },
            solid(180, 234, P(172.5 / 45, 127.5 / 45, 2), 8, 18)};

LADDER_TASK{"03_extrude_slot", "a slot (two lines, two half circles) extruded 3", true, false,
            [] {
                std::string why;
                return one(dn::extrudeCurve(*slot(8, 2), ON_3dVector(0, 0, 3), true, kTol, why), why);
            },
            solid(3 * (32 + 4 * pi), 2 * (32 + 4 * pi) + 3 * (16 + 4 * pi), P(4, 0, 1.5), 6, 12)};

LADDER_TASK{"03_extrude_rounded_rect", "a rounded rectangle 20 x 10 r 3 extruded 5", true, false,
            [] {
                std::string why;
                return one(dn::extrudeCurve(*roundedRect(20, 10, 3), ON_3dVector(0, 0, 5), true, kTol, why), why);
            },
            solid(5 * (200 - 9 * (4 - pi)), 2 * (200 - 9 * (4 - pi)) + 5 * (36 + 6 * pi), P(10, 5, 2.5), 10)};

// Along (3, 0, 4): the sides are parallelograms (x-edges 20 long, 4 high; y-edges 16 long, 5 high).
LADDER_TASK{"03_extrude_slanted", "the L profile extruded along a slanted direction", true, false,
            [] {
                std::string why;
                return one(dn::extrudeCurve(lProfile(), ON_3dVector(3, 0, 4), true, kTol, why), why);
            },
            solid(180, 90 + 80 + 80, P(172.5 / 45 + 1.5, 127.5 / 45, 2), 8, 18)};

LADDER_TASK{"03_extrude_face_with_hole", "a square face with a round hole extruded 5", true, false,
            [] {
                ON_Polyline sq;
                for (const auto& p : {P(0, 0), P(10, 0), P(10, 10), P(0, 10), P(0, 0)}) sq.Append(p);
                ON_PolylineCurve outer(sq);
                ON_ArcCurve hole(ON_Circle(P(5, 5), 2));
                dn::PlanarSurfaces ps = dn::planarSurfaces({&outer, &hole}, ON_3dVector::ZAxis, kTol);
                if (ps.breps.size() != 1) return Made{{}, "PlanarSrf made " + std::to_string(ps.breps.size()) + " faces"};
                return one(dn::extrudeBrep(*ps.breps[0], ON_3dVector(0, 0, 5), kTol));
            },
            solid(5 * (100 - 4 * pi), 2 * (100 - 4 * pi) + 200 + 20 * pi, P(5, 5, 2.5), 7)};

LADDER_TASK{"03_revolve_rect_tube", "a rectangle off the axis revolved 360: a tube", true, false,
            [] { return one(revolve(rectXZ(3, 0, 5, 10), 2 * pi)); }, solid(160 * pi, 192 * pi, P(0, 0, 5), 4)};

// 270 degrees: an annular sector; its centroid 2 (R^3 - r^3) sin(t/2) / (3 (R^2 - r^2) t/2) from the axis, at t/2.
ON_3dPoint sectorCentroid()
{
    const double t = 1.5 * pi, d = 2 * (125 - 27) * std::sin(t / 2) / (3 * 16 * (t / 2));
    return P(d * std::cos(t / 2), d * std::sin(t / 2), 5);
}
LADDER_TASK{"03_revolve_rect_270", "the rectangle revolved 270 degrees, its flat ends capped", true, false,
            [] {
                auto b = revolve(rectXZ(3, 0, 5, 10), 1.5 * pi);
                if (!b) return Made{{}, "nothing revolved"};
                dn::CapResult c = dn::capPlanarHoles(*b, kTol);
                return one(std::move(c.brep), c.brep ? "" : "Cap closed nothing");
            }, solid(120 * pi, 144 * pi + 40, sectorCentroid(), 6)};

// A D: a line on x = 6 and the half circle r 2 bulging out to x = 8. Area 2 pi, its centroid 6 + 8 / (3 pi) from the
// axis; the arc's centroid 6 + 4 / pi.
LADDER_TASK{"03_revolve_d_profile", "a D profile (line and half circle) revolved 360", true, false,
            [] {
                ON_PolyCurve pc;
                pc.Append(new ON_LineCurve(P(6, 0, 2), P(6, 0, -2)));
                pc.Append(new ON_ArcCurve(ON_Arc(P(6, 0, -2), P(8, 0, 0), P(6, 0, 2))));
                return one(revolve(pc, 2 * pi));
            },
            solid(4 * pi * pi * (6 + 8 / (3 * pi)), 48 * pi + 4 * pi * pi * (6 + 4 / pi), P(0, 0, 0), 2)};

LADDER_TASK{"03_revolve_triangle_cone", "a right triangle on the axis revolved 360: a cone", true, false,
            [] {
                ON_Polyline pl;
                for (const auto& p : {P(0, 0, 0), P(4, 0, 0), P(0, 0, 9), P(0, 0, 0)}) pl.Append(p);
                return one(revolve(ON_PolylineCurve(pl), 2 * pi));
            },
            solid(48 * pi, 16 * pi + 4 * pi * std::sqrt(97.0), P(0, 0, 9.0 / 4))};

}  // namespace

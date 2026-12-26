// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card HARD (docs/commands/hard_cases.md), level 11: hard fillets. FilletEdge as the app runs it (Kernel=Auto) where
// it is known to be difficult: sharp and blunt edges, a radius that uses a face up entirely, one that cannot fit,
// chains through arcs and free curves, convex and concave edges meeting at corners, rings where round faces meet,
// a radius near the tolerance and one near half the solid.
//
// Answers in closed form wherever there is one:
//   - an edge between faces at the angle t (inside the solid) loses r^2 (cot(t/2) - (pi - t)/2) of its section;
//   - the top rim of a prism whose outline has the area A and the length P loses P q r^2 - c r^3 (5/3 - pi/2), with
//     q = 1 - pi/4 and c = pi for a smooth outline, or the sum of the corners' 2 tan(a/2) for a polygon (4 for a
//     rectangle): the section at the depth z is the outline set in by d = r - sqrt(r^2 - z^2), whose area is
//     A - P d + c d^2;
//   - every edge of a convex solid: the solid set in by r, grown by a ball of radius r (Steiner's formula);
//   - a ring round an axis: Pappus.
// The rest is measured again by OCCT on the same result.
#include <cmath>

#include "core/CurveMath.h"
#include "core/ExtrudeVariants.h"
#include "kernel_ladder/shapes.h"

namespace {
using namespace ladder;
using namespace ladder::shapes;

const double q = 1 - pi / 4;          // what a ball of radius 1 leaves of a right corner, per unit length
const double rim3 = 5.0 / 3 - pi / 2;  // the integral of (1 - sqrt(1 - z^2))^2 over 0..1

Expect solid(double v, int faces = -1, double rel = 1e-4)
{
    Expect e;
    e.volume = v, e.closed = true, e.pieces = 1, e.rel = rel;
    if (faces >= 0) e.faces = faces;
    return e;
}
Expect crossed()
{
    Expect e;
    e.closed = true, e.pieces = 1, e.crossCheck = true;
    return e;
}

std::unique_ptr<ON_Brep> prism(std::initializer_list<ON_3dPoint> pts, double h)
{
    ON_Polyline pl;
    for (const ON_3dPoint& p : pts) pl.Append(p);
    pl.Append(*pts.begin());
    std::string why;
    return dn::extrudeCurve(ON_PolylineCurve(pl), ON_3dVector(0, 0, h), true, kTol, why);
}
std::vector<int> verticalAt(const ON_Brep& b, double x, double y)
{
    return edgesWhere(b, [=](const ON_3dPoint& p) { return near(p.x, x) && near(p.y, y); });
}
// FilletEdge, timed by itself (the solid it is run on is made before).
Made rounded(const ON_Brep* b, const std::vector<int>& edges, double r)
{
    Made m;
    const double ms = timed([&] { m = round(b, edges, r, false); });
    m.opMs = ms;
    return m;
}
std::vector<int> allEdges(const ON_Brep& b)
{
    std::vector<int> all;
    for (int i = 0; i < b.m_E.Count(); ++i) all.push_back(i);
    return all;
}
double edgeLoss(double degrees) { return 1 / std::tan(degrees * pi / 360) - (pi - degrees * pi / 180) / 2; }
// What a ring loses (or gains) when the corner at the radius R is rounded with r, the ball's centre at R + r.
double ringOutside(double R, double r) { return 2 * pi * (r * r * (R + r / 2) - pi * r * r / 4 * (R + r - 4 * r / (3 * pi))); }
// A box a x b x c grown by a ball of radius r.
double grownBox(double a, double b, double c, double r)
{
    return a * b * c + 2 * r * (a * b + b * c + c * a) + pi * r * r * (a + b + c) + 4 * pi * r * r * r / 3;
}
const double wedgeY = 20 * std::tan(pi / 6);

// ---- sharp and blunt edges
LADDER_TASK{"11_wedge_30", "a 30 degree edge of a wedge, r 1 (the fillet reaches 3.73 along each face)", true, false,
            [] {
                auto b = prism({P(0, 0), P(20, 0), P(20, wedgeY)}, 10);
                return b ? rounded(b.get(), verticalAt(*b, 0, 0), 1) : Made{{}, "the wedge was not made"};
            },
            solid(10 * (10 * wedgeY - edgeLoss(30)), 6, 1e-5)};

LADDER_TASK{"11_blunt_150", "a 150 degree edge, r 2 (the fillet is 1.04 wide and 0.035 deep)", true, false,
            [] {
                auto b = prism({P(0, 0), P(10, 0), P(10 + 10 * std::cos(pi / 6), 5), P(10 + 10 * std::cos(pi / 6), 15), P(0, 15)}, 10);
                return b ? rounded(b.get(), verticalAt(*b, 10, 0), 2) : Made{{}, "the prism was not made"};
            },
            // The outline's area: the 10 x 15 rectangle, and the trapezium beside it (heights 15 and 10 over 8.66).
            solid(10 * (150 + 10 * std::cos(pi / 6) * 12.5 - 4 * edgeLoss(150)), 8, 1e-5)};

// ---- a radius that uses a face up, and one that cannot fit
LADDER_TASK{"11_full_round", "both long edges of a 2 thick plate's side, r 1: the side face is used up (a full round)", true, false,
            [] {
                auto b = box(0, 0, 0, 20, 10, 2);
                return rounded(b.get(), edgesWhere(*b, [](const ON_3dPoint& p) { return at(p.y, 0) && (at(p.z, 0) || at(p.z, 2)); }), 1);
            },
            [] {
                Expect e = solid(400 - 40 * q);
                e.box = Box{P(0, 0, 0), P(20, 10, 2)};
                return e;
            }()};

LADDER_TASK{"11_cannot_fit", "the same two edges, r 1.2: the two fillets would cross, the right answer is a refusal with the reason", true, false,
            [] {
                auto b = box(0, 0, 0, 20, 10, 2);
                return rounded(b.get(), edgesWhere(*b, [](const ON_3dPoint& p) { return at(p.y, 0) && (at(p.z, 0) || at(p.z, 2)); }), 1.2);
            },
            [] {
                Expect e;
                e.refused = true;
                return e;
            }()};

LADDER_TASK{"11_tube_rim_full_round", "both top rims of a tube 1 thick, r 0.5: the flat top is used up", false, false,
            [] {
                auto outer = upright(0, 0, 0, 5, 10), inner = upright(0, 0, -1, 4, 12);
                auto t = only(booleanOf(outer.get(), inner.get(), dn::BooleanOp::Difference));
                return t ? rounded(t.get(), edgesWhere(*t, [](const ON_3dPoint& p) { return at(p.z, 10); }), 0.5) : Made{{}, "the tube was not made"};
            },
            // The wall up to 9.5, and half a torus (a half disc of radius 0.5 round the axis at 4.5).
            solid(9 * pi * 9.5 + 2 * pi * 4.5 * (pi * 0.25 / 2))};

// ---- chains
LADDER_TASK{"11_slot_top_rim", "the whole top rim of a slot (two lines and two arcs, tangent), r 1", true, false,
            [] {
                std::string why;
                auto b = dn::extrudeCurve(*slot(10, 3), ON_3dVector(0, 0, 5), true, kTol, why);
                return b ? rounded(b.get(), edgesWhere(*b, [](const ON_3dPoint& p) { return at(p.z, 5); }), 1) : Made{{}, why};
            },
            solid(5 * (60 + 9 * pi) - (20 + 6 * pi) * q + pi * rim3)};

LADDER_TASK{"11_cube_top_rim", "the four top edges of a cube, r 2 (three faces meet at each corner)", true, false,
            [] {
                auto b = cube10();
                return rounded(b.get(), edgesWhere(*b, [](const ON_3dPoint& p) { return at(p.z, 10); }), 2);
            },
            solid(1000 - 40 * q * 4 + 4 * 8 * rim3)};

// The top rim of a prism on a free closed curve: its area A and length P are measured on the prism itself.
LADDER_TASK{"11_blob_top_rim", "the top rim of a prism on a free closed curve, r 0.5", true, false,
            [] {
                auto c = blobCurve();
                std::string why;
                auto b = c ? dn::extrudeCurve(*c, ON_3dVector(0, 0, 5), true, kTol, why) : nullptr;
                if (!b) return Made{{}, "the prism was not made: " + why};
                const double len = dn::arcLength(*c, c->Domain().Min(), c->Domain().Max());
                const double v0 = measure({b.get()}).volume, r = 0.5;
                Made m = rounded(b.get(), edgesWhere(*b, [](const ON_3dPoint& p) { return at(p.z, 5); }), r);
                m.refVolume = v0 - len * q * r * r + pi * r * r * r * rim3;
                m.refName = "the closed form (the prism less the rim)";
                return m;
            },
            [] {
                Expect e;
                e.closed = true, e.pieces = 1, e.rel = 1e-5;
                return e;
            }()};

// ---- every edge, corners where three meet
LADDER_TASK{"11_tetrahedron_all", "all six edges of a regular tetrahedron (edge 10), r 0.5: sharp corners of three 70.5 degree edges", true, false,
            [] {
                ON_Polyline pl;
                for (const auto& p : {P(0, 0), P(10, 0), P(5, 5 * std::sqrt(3.0)), P(0, 0)}) pl.Append(p);
                std::string why;
                auto b = dn::extrudeCurveToPoint(ON_PolylineCurve(pl), P(5, 5 / std::sqrt(3.0), 10 * std::sqrt(2.0 / 3)), true, kTol, why);
                return b ? rounded(b.get(), allEdges(*b), 0.5) : Made{{}, "the tetrahedron was not made: " + why};
            },
            [] {
                // The tetrahedron set in by r (its inscribed ball 10 / (2 sqrt 6) less r), grown by a ball of radius r.
                const double r = 0.5, in = 10 / (2 * std::sqrt(6.0)), a = 10 * (in - r) / in;
                const double v = a * a * a / (6 * std::sqrt(2.0)), s = std::sqrt(3.0) * a * a, mean = 0.5 * 6 * a * (pi - std::acos(1.0 / 3));
                return solid(v + s * r + mean * r * r + 4 * pi * r * r * r / 3, 14);
            }()};

LADDER_TASK{"11_cube_r49", "all twelve edges of a cube, r 4.9: the flat faces left are 0.2 wide", true, false,
            [] {
                auto c = cube10();
                return rounded(c.get(), allEdges(*c), 4.9);
            },
            [] {
                Expect e = solid(grownBox(0.2, 0.2, 0.2, 4.9), 26);
                e.centroid = P(5, 5, 5);
                return e;
            }()};

LADDER_TASK{"11_plate_hole_all", "every edge of a plate with a hole through it (level 02), r 0.5: 12 straight edges, 8 corners, 2 rims", true, false,
            [] {
                auto b = plateWithHole();
                return b ? rounded(b.get(), allEdges(*b), 0.5) : Made{{}, "the plate was not made"};
            },
            // The plate grown from 19 x 9 x 1, less the hole (R 2 through 2), less what the two rims lose.
            solid(grownBox(19, 9, 1, 0.5) - 8 * pi - 2 * ringOutside(2, 0.5))};

LADDER_TASK{"11_l_block_all", "every edge of an L block: a concave edge meets convex ones at both its ends, r 0.5", true, true,
            [] {
                auto b = lBlock();
                return b ? rounded(b.get(), allEdges(*b), 0.5) : Made{{}, "the block was not made"};
            },
            crossed()};

// ---- rings where round faces meet
LADDER_TASK{"11_boss_root", "the ring where a round boss (R 4) stands on a plate, r 1 (concave: material is added)", true, false,
            [] {
                auto plate = box(0, 0, 0, 20, 20, 2), boss = upright(10, 10, 1, 4, 7);
                auto u = only(booleanOf(plate.get(), boss.get(), dn::BooleanOp::Union));
                if (!u) return Made{{}, "the boss was not made"};
                return rounded(u.get(), edgesWhere(*u, [](const ON_3dPoint& p) { return at(p.z, 2) && near(p.DistanceTo(P(10, 10, 2)), 4); }), 1);
            },
            solid(800 + 16 * pi * 6 + ringOutside(4, 1))};

LADDER_TASK{"11_ball_on_post", "the ring where a ball (R 6) sits on a post (R 4), r 0.5: a sphere meets a cylinder", true, true,
            [] {
                auto post = upright(0, 0, 0, 4, 10), ball = sphere(P(0, 0, 10), 6);
                auto u = only(booleanOf(post.get(), ball.get(), dn::BooleanOp::Union));
                if (!u) return Made{{}, "the union was not made"};
                const double z = 10 - std::sqrt(20.0);
                return rounded(u.get(), edgesWhere(*u, [=](const ON_3dPoint& p) { return near(p.z, z) && near(std::hypot(p.x, p.y), 4); }), 0.5);
            },
            crossed()};

LADDER_TASK{"11_smooth_loft_rim", "the top rim of a loft through three circles off one axis, r 0.5: a flat cap meets a free surface at a changing angle", true, true,
            [] {
                auto c0 = circleAt(0, 0, 0, 4), c1 = circleAt(0.5, 0, 5, 5), c2 = circleAt(0, 0.5, 10, 3);
                auto b = loftCapped({c0.get(), c1.get(), c2.get()}, dn::LoftStyle::Normal);
                return b ? rounded(b.get(), edgesWhere(*b, [](const ON_3dPoint& p) { return at(p.z, 10); }), 0.5) : Made{{}, "the loft was not made"};
            },
            crossed()};

// The free loft's middle section has a corner, so its side has a faint crease that runs up to the rim and fades there.
LADDER_TASK{"11_free_loft_rim", "the top rim of the free loft (level 04), r 0.5: its side has a faint crease that runs up to the rim", true, true,
            [] {
                auto b = dentedLoft();
                return b ? rounded(b.get(), edgesWhere(*b, [](const ON_3dPoint& p) { return at(p.z, 10); }), 0.5) : Made{{}, "the loft was not made"};
            },
            crossed()};

// ---- sizes
LADDER_TASK{"11_tiny_radius", "one edge of a 100 cube, r 0.01 (ten times the tolerance)", true, false,
            [] {
                auto b = box(0, 0, 0, 100, 100, 100);
                return rounded(b.get(), verticalAt(*b, 100, 100), 0.01);
            },
            [] {
                Expect e = solid(1e6 - 100 * q * 1e-4, 7, 1e-6);  // the volume cannot tell (the fillet takes 0.002): the seventh face does
                e.box = Box{P(0, 0, 0), P(100, 100, 100)};
                return e;
            }()};

}  // namespace

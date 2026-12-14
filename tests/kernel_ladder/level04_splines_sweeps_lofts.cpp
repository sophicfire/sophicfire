// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 60B, level 04: splines, sweeps and lofts. Closed forms where the result is a known solid (a loft of two equal
// circles is a cylinder, a swept square along an arc is a Pappus solid); free forms are measured again by OCCT.
#include <cmath>

#include "core/Measure.h"
#include "core/Pipe.h"
#include "core/Sweep.h"
#include "kernel_ladder/shapes.h"

namespace {
using namespace ladder;
using namespace ladder::shapes;

Expect solid(double v, double a, ON_3dPoint c, double rel = 1e-4)
{
    Expect e;
    e.volume = v, e.area = a, e.centroid = c, e.closed = true, e.pieces = 1, e.rel = rel;
    return e;
}
Expect crossed(bool closed = true)
{
    Expect e;
    e.closed = closed, e.pieces = 1, e.crossCheck = true, e.rel = 1e-4;
    return e;
}

Made capped(std::unique_ptr<ON_Brep> b, const std::string& why)
{
    if (!b) return Made{{}, why.empty() ? "nothing made" : why};
    if (b->IsSolid()) return one(std::move(b));
    dn::CapResult cr = dn::capPlanarHoles(*b, kTol);
    return one(std::move(cr.brep), cr.brep ? "" : "Cap closed nothing");
}

LADDER_TASK{"04_loft_cylinder", "a loft of two equal circles, capped: a cylinder", true, false,
            [] {
                auto a = circleAt(0, 0, 0, 4), b = circleAt(0, 0, 10, 4);
                return one(loftCapped({a.get(), b.get()}, dn::LoftStyle::Normal));
            },
            solid(160 * pi, 112 * pi, P(0, 0, 5))};

LADDER_TASK{"04_loft_straight_frustum", "a straight loft of circles r 4 and r 2, capped: a frustum", true, false,
            [] {
                auto a = circleAt(0, 0, 0, 4), b = circleAt(0, 0, 6, 2);
                return one(loftCapped({a.get(), b.get()}, dn::LoftStyle::Straight));
            },
            solid(56 * pi, 20 * pi + 6 * pi * std::sqrt(40.0), P(0, 0, 6.0 * 44 / 112))};

LADDER_TASK{"04_loft_free_form", "a loft through a circle, a dented section and a smaller circle", true, true,
            [] { return one(dentedLoft()); }, crossed()};

LADDER_TASK{"04_loft_square_to_circle", "a loft from a square to a circle, capped", true, true,
            [] {
                ON_Polyline sq;
                for (const auto& p : {P(-4, -4), P(4, -4), P(4, 4), P(-4, 4), P(-4, -4)}) sq.Append(p);
                ON_PolylineCurve s(sq);
                auto c = circleAt(0, 0, 8, 3);
                return one(loftCapped({&s, c.get()}, dn::LoftStyle::Normal));
            },
            crossed()};

LADDER_TASK{"04_loft_closed_ring", "a closed loft through four circles round a ring", false, true,
            [] {
                std::vector<std::unique_ptr<ON_NurbsCurve>> cs;
                std::vector<const ON_Curve*> ps;
                for (int i = 0; i < 4; ++i) {
                    const double a = i * pi / 2;
                    const ON_3dPoint c(10 * std::cos(a), 10 * std::sin(a), 0);
                    const ON_3dVector radial(std::cos(a), std::sin(a), 0);
                    auto n = std::make_unique<ON_NurbsCurve>();
                    ON_Circle(ON_Plane(c, radial, ON_3dVector::ZAxis), 2 + 0.5 * (i % 2)).GetNurbForm(*n);
                    ps.push_back(n.get());
                    cs.push_back(std::move(n));
                }
                return one(loftCapped(ps, dn::LoftStyle::Normal, true));
            },
            crossed()};

LADDER_TASK{"04_sweep_circle_straight", "a circle r 3 swept along a straight rail, capped: a cylinder", true, false,
            [] {
                ON_LineCurve rail(P(0, 0, 0), P(0, 0, 10));
                ON_ArcCurve prof(ON_Circle(P(0, 0, 0), 3));
                dn::SweepResult r = dn::sweep1(rail, {&prof}, dn::SweepFrame::Freeform, false, ON_3dVector::ZAxis, kTol);
                return capped(std::move(r.brep), r.error);
            },
            solid(90 * pi, 60 * pi + 18 * pi, P(0, 0, 5))};

// A 2 x 2 square swept a quarter round a circle of radius 20: V = 4 * 20 * pi / 2; sides 19 pi + 21 pi + 2 * 20 pi,
// ends 2 * 4.
LADDER_TASK{"04_sweep_square_arc", "a square swept along a quarter circle (Pappus)", true, false,
            [] {
                ON_ArcCurve rail(ON_Arc(ON_Circle(P(0, 0, 0), 20), ON_Interval(0, pi / 2)));
                ON_Polyline sq;
                for (const auto& p : {P(19, 0, -1), P(21, 0, -1), P(21, 0, 1), P(19, 0, 1), P(19, 0, -1)}) sq.Append(p);
                ON_PolylineCurve prof(sq);
                dn::SweepResult r = dn::sweep1(rail, {&prof}, dn::SweepFrame::Roadlike, false, ON_3dVector::ZAxis, kTol);
                return capped(std::move(r.brep), r.error);
            },
            [] {
                // The quarter ring 19..21 (z -1..1): its centroid 2 (R^3 - r^3) sin(t/2) / (3 (R^2 - r^2) t/2) out, at 45 degrees.
                const double t = pi / 2, c = 2 * (21.0 * 21 * 21 - 19.0 * 19 * 19) * std::sin(t / 2) / (3 * (441.0 - 361) * (t / 2));
                Expect e = solid(40 * pi, 80 * pi + 8, P(c * std::cos(t / 2), c * std::sin(t / 2), 0), 1e-3);
                return e;
            }()};

LADDER_TASK{"04_pipe_half_circle", "a pipe r 1 along a half circle of radius 10, flat ends", true, false,
            [] {
                ON_ArcCurve path(ON_Arc(ON_Circle(P(0, 0, 0), 10), ON_Interval(0, pi)));
                dn::PipeResult r = dn::makePipe(path, {{P(10, 0, 0), 1.0}}, dn::PipeCap::Flat, kTol);
                return one(std::move(r.brep), r.error);
            },
            [] {
                Expect e = solid(10 * pi * pi, 20 * pi * pi + 2 * pi, P(0, 0, 0), 1e-3);
                e.centroid.reset();
                return e;
            }()};

LADDER_TASK{"04_extrude_spline", "a closed cubic spline extruded 5", true, true,
            [] {
                auto c = blobCurve();
                if (!c) return Made{{}, "no curve"};
                std::string why;
                return one(dn::extrudeCurve(*c, ON_3dVector(0, 0, 5), true, kTol, why), why);
            },
            [] {
                Expect e = crossed();
                auto c = blobCurve();
                dn::Measured a;
                if (c && dn::enclosedArea(*c, kTol, a)) e.volume = 5 * std::abs(a.value);
                return e;
            }()};

LADDER_TASK{"04_revolve_spline", "an open cubic profile revolved 360", true, true,
            [] {
                const ON_3dPoint cv[] = {P(0, 0, 0), P(6, 0, 0), P(2, 0, 4), P(5, 0, 8), P(3, 0, 12), P(0, 0, 12)};
                ON_NurbsCurve c;
                c.Create(3, false, 4, 6);
                for (int i = 0; i < 6; ++i) c.SetCV(i, cv[i]);
                c.MakeClampedUniformKnotVector();
                return one(revolve(c, 2 * pi));
            },
            crossed()};

}  // namespace

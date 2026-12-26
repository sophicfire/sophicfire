// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card HARD (docs/commands/hard_cases.md), level 14: hard blends. BlendSrf (a surface from one open edge to another)
// and BlendCrv (a curve from one curve's end to another's), where they are known to be difficult: edges that run in
// opposite directions, of different lengths, on a trimmed border, closed rims, a free edge, a U turn, a gap near the
// tolerance, a large bulge; curve ends that nearly touch, that touch, that turn back.
//
// A blend is judged at its seams, by what is measured there, not by its control points:
//   position   the blend's border is within the tolerance (0.001) of the edge, along all of it, both ways;
//   tangency   the angle between the blend's and the surface's normals is at most 0.1 degrees;
//   curvature  the curvature across the seam (the normal curvature in the direction leaving the edge) differs by at
//              most 2% of the surface's, or by 0.0005 (a radius of 2000) where the surface is flat.
// The surfaces blended from are planes and cylinders, so their normals and curvatures are known exactly. The largest
// values found are written into the task's note.
#include <algorithm>
#include <cmath>
#include <functional>

#include "core/Blend.h"
#include "core/BlendSrf.h"
#include "core/CurveMath.h"
#include "core/Cutting.h"
#include "core/Measure.h"
#include "kernel_ladder/shapes.h"

namespace {
using namespace ladder;
using namespace ladder::shapes;
using dn::Continuity;

constexpr double kAngle = 0.1;       // degrees
constexpr double kCurveRel = 0.02;   // of the surface's curvature
constexpr double kCurveFlat = 5e-4;  // where the surface is flat

// A surface a blend leaves from, known exactly: its unit normal at a point, and its normal curvature there in a unit
// direction lying in it (signed against that normal).
struct Known {
    std::function<ON_3dVector(const ON_3dPoint&)> normal;
    std::function<double(const ON_3dPoint&, const ON_3dVector&)> curvature;
};
Known planeOf(ON_3dVector n)
{
    n.Unitize();
    return {[n](const ON_3dPoint&) { return n; }, [](const ON_3dPoint&, const ON_3dVector&) { return 0.0; }};
}
Known sphereOf(const ON_3dPoint& centre, double R)
{
    return {[=](const ON_3dPoint& p) {
                ON_3dVector v = p - centre;
                v.Unitize();
                return v;
            },
            [=](const ON_3dPoint&, const ON_3dVector&) { return -1 / R; }};
}
Known cylinderOf(const ON_3dPoint& on, ON_3dVector axis, double R)
{
    axis.Unitize();
    return {[=](const ON_3dPoint& p) {
                ON_3dVector v = p - on;
                v -= (v * axis) * axis;
                v.Unitize();
                return v;
            },
            [=](const ON_3dPoint&, const ON_3dVector& t) { return -(1 - (t * axis) * (t * axis)) / R; }};
}

struct Side {
    const ON_Brep* brep = nullptr;
    int edge = -1;
    Continuity c = Continuity::Curvature;
    double bulge = 1;
    const Known* known = nullptr;  // null: only the position is checked
};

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
template <class Pred> int edgeWhere(const ON_Brep* b, Pred pred)
{
    if (!b) return -1;
    const std::vector<int> e = edgesWhere(*b, pred);
    return e.size() == 1 ? e[0] : -1;
}

// The part of `b` that `cutter` leaves nearest `at` (Split, then the piece picked).
std::unique_ptr<ON_Brep> cutKeep(const ON_Brep* b, const ON_Brep* cutter, const ON_3dPoint& at)
{
    if (!b || !cutter) return nullptr;
    const dn::BrepPieces p = dn::cutBrep(*b, {cutter}, ON_3dVector::ZAxis, kTol);
    if (!p.whole || p.regions < 2) return nullptr;
    const int r = dn::regionAt(p, -1, at);
    return r < 0 ? nullptr : dn::regionBrep(p, r);
}
// An open tube about the line from `from` along `axis` (unit), the radius R and the length h.
std::unique_ptr<ON_Brep> tube(const ON_3dPoint& from, const ON_3dVector& axis, double R, double h)
{
    auto t = revolve(ON_LineCurve(P(R, 0, 0), P(R, 0, h)), 2 * pi);
    ON_Xform turn, move;
    turn.Rotation(ON_3dVector::ZAxis, axis, P(0, 0, 0));
    move = ON_Xform::TranslationTransformation(from - P(0, 0, 0));
    return transformed(t.get(), move * turn);
}

// What is measured where `blend` meets the edge of `s`: written into `note`, and into `problems` when over the limit.
void seam(const ON_Brep& blend, const Side& s, const char* name, std::string& note, std::vector<std::string>& problems)
{
    const ON_Surface* srf = blend.m_F.Count() == 1 ? blend.m_F[0].SurfaceOf() : nullptr;
    char text[240];
    if (!srf) {
        problems.push_back("the blend is not one surface");
        return;
    }
    const ON_BrepEdge& edge = s.brep->m_E[s.edge];
    // Which of the blend's four borders lies on this edge: the one nearest it at three places.
    int dir = 0, end = 0;
    double best = 1e300;
    for (int d = 0; d < 2; ++d)
        for (int e = 0; e < 2; ++e) {
            double worst = 0;
            for (double f : {0.2, 0.5, 0.8}) {
                const double along = srf->Domain(1 - d).ParameterAt(f), at = e ? srf->Domain(d).Max() : srf->Domain(d).Min();
                const ON_3dPoint p = d == 0 ? srf->PointAt(at, along) : srf->PointAt(along, at);
                worst = std::max(worst, p.DistanceTo(edge.PointAt(dn::closestParameter(edge, p))));
            }
            if (worst < best) best = worst, dir = d, end = e;
        }
    const double at = end ? srf->Domain(dir).Max() : srf->Domain(dir).Min();
    std::unique_ptr<ON_Curve> border(srf->IsoCurve(1 - dir, at));
    double gap = 0, angle = 0, dk = 0, dkRel = 0;
    bool curveBad = false;
    for (int i = 0; i <= 40; ++i) {
        const double f = i / 40.0, along = srf->Domain(1 - dir).ParameterAt(f);
        const double u = dir == 0 ? at : along, v = dir == 0 ? along : at;
        ON_3dPoint p;
        ON_3dVector su, sv, suu, suv, svv;
        if (!srf->Ev2Der(u, v, p, su, sv, suu, suv, svv)) continue;
        const ON_3dPoint onEdge = edge.PointAt(dn::closestParameter(edge, p));
        gap = std::max(gap, p.DistanceTo(onEdge));
        // The other way: every place of the edge has the blend's border beside it.
        if (border) {
            const ON_3dPoint e = edge.PointAt(edge.Domain().ParameterAt(f));
            gap = std::max(gap, e.DistanceTo(border->PointAt(dn::closestParameter(*border, e))));
        }
        if (!s.known || s.c == Continuity::Position) continue;
        ON_3dVector n = ON_CrossProduct(su, sv);
        if (!n.Unitize()) continue;
        ON_3dVector ns = s.known->normal(onEdge);
        const double dot = std::clamp(n * ns, -1.0, 1.0);
        angle = std::max(angle, std::acos(std::abs(dot)) * 180 / pi);
        if (s.c != Continuity::Curvature) continue;
        const ON_3dVector d1 = dir == 0 ? su : sv, d2 = dir == 0 ? suu : svv;
        if (d1.Length() < 1e-12) continue;
        ON_3dVector across = d1;
        across.Unitize();
        const double kb = (d2 * n) / (d1 * d1) * (dot < 0 ? -1 : 1), ks = s.known->curvature(onEdge, across);
        const double diff = std::abs(kb - ks);
        dk = std::max(dk, diff);
        if (std::abs(ks) > 0.01) dkRel = std::max(dkRel, diff / std::abs(ks));  // as a share only where the surface bends (a radius under 100)
        if (diff > std::max(kCurveRel * std::abs(ks), kCurveFlat)) curveBad = true;
    }
    std::snprintf(text, sizeof text, "%s%s: %.2g off", note.empty() ? "" : "; ", name, gap);
    note += text;
    if (s.known && s.c != Continuity::Position) std::snprintf(text, sizeof text, ", %.2g deg", angle), note += text;
    if (s.known && s.c == Continuity::Curvature) std::snprintf(text, sizeof text, ", curvature off by %.2g (%.2g%%)", dk, 100 * dkRel), note += text;
    if (gap > kTol) std::snprintf(text, sizeof text, "%s: the blend's border is %.3g from the edge (tolerance 0.001)", name, gap), problems.push_back(text);
    if (angle > kAngle) std::snprintf(text, sizeof text, "%s: not tangent, %.3g degrees between the normals", name, angle), problems.push_back(text);
    if (curveBad) std::snprintf(text, sizeof text, "%s: the curvature across the seam differs by %.3g (%.3g%%)", name, dk, 100 * dkRel), problems.push_back(text);
}

Made blend(const Side& a, const Side& b)
{
    Made m;
    if (!a.brep || !b.brep || a.edge < 0 || b.edge < 0) return Made{{}, "a surface or its edge was not found"};
    std::string why;
    std::unique_ptr<ON_Brep> r;
    m.opMs = timed([&] { r = dn::blendSurfaces({a.brep, a.edge, a.c, a.bulge}, {b.brep, b.edge, b.c, b.bulge}, kTol, why); });
    if (!r) {
        m.why = why.empty() ? "no blend" : why;
        return m;
    }
    if (!r->IsValid()) m.problems.push_back("the blend is not a valid surface");
    seam(*r, a, "first edge", m.why, m.problems);
    seam(*r, b, "second edge", m.why, m.problems);
    m.add(std::move(r));
    return m;
}
Expect made(double area = -1)
{
    Expect e;
    e.pieces = 1, e.faces = 1;
    if (area >= 0) e.area = area;
    return e;
}
// With the numbers written out: ON_3dVector::ZAxis may not be set yet when this file's constants are.
const Known kUp = planeOf(ON_3dVector(0, 0, 1)), kAcross = planeOf(ON_3dVector(1, 0, 0));
bool atX(const ON_3dPoint& p, double x) { return at(p.x, x); }

// ---- flat to flat
LADDER_TASK{"14_flat_gap", "two squares in one plane, 5 apart: the blend is the flat strip between them", true, false,
            [] {
                auto a = square(0, 0, 10, 10), b = square(15, 0, 25, 10);
                return blend({a.get(), edgeWhere(a.get(), [](const ON_3dPoint& p) { return atX(p, 10); }), Continuity::Curvature, 1, &kUp},
                             {b.get(), edgeWhere(b.get(), [](const ON_3dPoint& p) { return atX(p, 15); }), Continuity::Curvature, 1, &kUp});
            },
            [] {
                Expect e = made(50);
                e.box = Box{P(10, 0, 0), P(15, 10, 0)};
                return e;
            }()};

LADDER_TASK{"14_opposite_directions", "the same, the second square turned over so that its edge runs the other way: no twist", true, false,
            [] {
                auto a = square(0, 0, 10, 10), b0 = square(15, 0, 25, 10);
                ON_Xform over;
                over.Rotation(pi, ON_3dVector::XAxis, P(0, 5, 0));
                auto b = transformed(b0.get(), over);
                return blend({a.get(), edgeWhere(a.get(), [](const ON_3dPoint& p) { return atX(p, 10); }), Continuity::Curvature, 1, &kUp},
                             {b.get(), edgeWhere(b.get(), [](const ON_3dPoint& p) { return atX(p, 15); }), Continuity::Curvature, 1, &kUp});
            },
            [] {
                Expect e = made(50);
                e.box = Box{P(10, 0, 0), P(15, 10, 0)};
                return e;
            }()};

LADDER_TASK{"14_tiny_gap", "two squares in one plane 0.01 apart (ten times the tolerance)", true, false,
            [] {
                auto a = square(0, 0, 10, 10), b = square(10.01, 0, 20.01, 10);
                return blend({a.get(), edgeWhere(a.get(), [](const ON_3dPoint& p) { return atX(p, 10); }), Continuity::Curvature, 1, &kUp},
                             {b.get(), edgeWhere(b.get(), [](const ON_3dPoint& p) { return atX(p, 10.01); }), Continuity::Curvature, 1, &kUp});
            },
            made(0.1)};

LADDER_TASK{"14_touching_edges", "two squares that share an edge: there is nothing to blend, said with the reason", true, false,
            [] {
                auto a = square(0, 0, 10, 10), b = square(10, 0, 20, 10);
                return blend({a.get(), edgeWhere(a.get(), [](const ON_3dPoint& p) { return atX(p, 10); }), Continuity::Curvature, 1, &kUp},
                             {b.get(), edgeWhere(b.get(), [](const ON_3dPoint& p) { return atX(p, 10); }), Continuity::Curvature, 1, &kUp});
            },
            [] {
                Expect e;
                e.refused = true;
                return e;
            }()};

LADDER_TASK{"14_short_to_long", "an edge 10 long to an edge 20 long in the same plane: the blend stays flat", true, false,
            [] {
                auto a = square(0, 0, 10, 10), b = square(20, -5, 30, 15);
                return blend({a.get(), edgeWhere(a.get(), [](const ON_3dPoint& p) { return atX(p, 10); }), Continuity::Curvature, 1, &kUp},
                             {b.get(), edgeWhere(b.get(), [](const ON_3dPoint& p) { return atX(p, 20); }), Continuity::Curvature, 1, &kUp});
            },
            [] {
                Expect e = made();
                e.box = Box{P(10, -5, 0), P(20, 15, 0)};
                return e;
            }()};

// ---- round a corner, and back on itself
LADDER_TASK{"14_right_angle", "a level square to an upright one, curvature continuous at both", true, false,
            [] {
                auto a = square(0, 0, 10, 10), b = flat({P(15, 0, 5), P(15, 10, 5), P(15, 10, 15), P(15, 0, 15)}, ON_3dVector::XAxis);
                return blend({a.get(), edgeWhere(a.get(), [](const ON_3dPoint& p) { return atX(p, 10); }), Continuity::Curvature, 1, &kUp},
                             {b.get(), edgeWhere(b.get(), [](const ON_3dPoint& p) { return at(p.z, 5); }), Continuity::Curvature, 1, &kAcross});
            },
            made()};

LADDER_TASK{"14_right_angle_bulge_3", "the same with the bulge 3 at both edges", true, false,
            [] {
                auto a = square(0, 0, 10, 10), b = flat({P(15, 0, 5), P(15, 10, 5), P(15, 10, 15), P(15, 0, 15)}, ON_3dVector::XAxis);
                return blend({a.get(), edgeWhere(a.get(), [](const ON_3dPoint& p) { return atX(p, 10); }), Continuity::Curvature, 3, &kUp},
                             {b.get(), edgeWhere(b.get(), [](const ON_3dPoint& p) { return at(p.z, 5); }), Continuity::Curvature, 3, &kAcross});
            },
            made()};

LADDER_TASK{"14_curvature_to_position", "the same, curvature continuous at the first edge and only meeting the second", true, false,
            [] {
                auto a = square(0, 0, 10, 10), b = flat({P(15, 0, 5), P(15, 10, 5), P(15, 10, 15), P(15, 0, 15)}, ON_3dVector::XAxis);
                return blend({a.get(), edgeWhere(a.get(), [](const ON_3dPoint& p) { return atX(p, 10); }), Continuity::Curvature, 1, &kUp},
                             {b.get(), edgeWhere(b.get(), [](const ON_3dPoint& p) { return at(p.z, 5); }), Continuity::Position, 1, &kAcross});
            },
            made()};

LADDER_TASK{"14_u_turn", "two squares one above the other, their edges on the same side: the blend turns back on itself", true, false,
            [] {
                auto a = square(0, 0, 10, 10), b = square(0, 0, 10, 10, 6);
                return blend({a.get(), edgeWhere(a.get(), [](const ON_3dPoint& p) { return atX(p, 10); }), Continuity::Curvature, 1, &kUp},
                             {b.get(), edgeWhere(b.get(), [](const ON_3dPoint& p) { return atX(p, 10); }), Continuity::Curvature, 1, &kUp});
            },
            made()};

LADDER_TASK{"14_skew_position", "two edges askew in space, only meeting them: the ruled surface between", true, false,
            [] {
                auto a = square(0, 0, 10, 10), b = flat({P(15, 2, 3), P(25, 2, 3), P(25, 12, 8), P(15, 12, 8)}, ON_3dVector(0, -1, 2));
                return blend({a.get(), edgeWhere(a.get(), [](const ON_3dPoint& p) { return atX(p, 10); }), Continuity::Position, 1, nullptr},
                             {b.get(), edgeWhere(b.get(), [](const ON_3dPoint& p) { return atX(p, 15); }), Continuity::Position, 1, nullptr});
            },
            made()};

// ---- a trimmed border
LADDER_TASK{"14_trimmed_edge", "from a triangle's long side (a trimmed border, not the surface's own edge) to a tilted rectangle", true, false,
            [] {
                auto a = flat({P(0, 0), P(10, 0), P(0, 10)});
                auto b = flat({P(12, 2, 3), P(15, 5, 7), P(5, 15, 7), P(2, 12, 3)}, ON_3dVector(-2, -2, 3));
                static const Known tilted = planeOf(ON_3dVector(-2, -2, 3));
                return blend({a.get(), edgeWhere(a.get(), [](const ON_3dPoint& p) { return near(p.x + p.y, 10); }), Continuity::Curvature, 1, &kUp},
                             {b.get(), edgeWhere(b.get(), [](const ON_3dPoint& p) { return at(p.z, 3); }), Continuity::Curvature, 1, &tilted});
            },
            made()};

// ---- a cylinder: along its straight edge, and round its rim
LADDER_TASK{"14_cylinder_straight_edge", "from a half cylinder's straight edge (R 5) to a plane: the curvature at the cylinder is 1/5", true, false,
            [] {
                auto a = revolve(ON_LineCurve(P(5, 0, 0), P(5, 0, 10)), pi);
                auto b = flat({P(8, -4, 0), P(18, -4, 0), P(18, -4, 10), P(8, -4, 10)}, ON_3dVector::YAxis);
                static const Known round = cylinderOf(P(0, 0, 0), ON_3dVector::ZAxis, 5), wall = planeOf(ON_3dVector::YAxis);
                return blend({a.get(), edgeWhere(a.get(), [](const ON_3dPoint& p) { return at(p.x, 5) && at(p.y, 0); }), Continuity::Curvature, 1, &round},
                             {b.get(), edgeWhere(b.get(), [](const ON_3dPoint& p) { return atX(p, 8); }), Continuity::Curvature, 1, &wall});
            },
            made()};

LADDER_TASK{"14_closed_rims", "from a tube's rim (R 5) to a narrower tube's rim (R 3) 6 further on: a blend closed round the axis", true, false,
            [] {
                auto a = revolve(ON_LineCurve(P(5, 0, 0), P(5, 0, 10)), 2 * pi), b = revolve(ON_LineCurve(P(3, 0, 16), P(3, 0, 26)), 2 * pi);
                static const Known wide = cylinderOf(P(0, 0, 0), ON_3dVector::ZAxis, 5), narrow = cylinderOf(P(0, 0, 0), ON_3dVector::ZAxis, 3);
                Made m = blend({a.get(), edgeWhere(a.get(), [](const ON_3dPoint& p) { return at(p.z, 10); }), Continuity::Curvature, 1, &wide},
                               {b.get(), edgeWhere(b.get(), [](const ON_3dPoint& p) { return at(p.z, 16); }), Continuity::Curvature, 1, &narrow});
                if (!m.breps.empty()) {
                    const ON_Surface* s = m.breps[0]->m_F[0].SurfaceOf();
                    if (s && !s->IsClosed(0) && !s->IsClosed(1)) m.problems.push_back("the blend is not closed round the axis");
                }
                return m;
            },
            made()};

LADDER_TASK{"14_free_rim_to_tube", "from the free loft's top rim (level 04, not capped) to a tube's rim", true, false,
            [] {
                auto c0 = circleAt(0, 0, 0, 4), c1 = circleAt(0.5, 0, 5, 5), c2 = circleAt(0, 0.5, 10, 3);
                dn::LoftResult lr = dn::loftCurves({c0.get(), c1.get(), c2.get()}, dn::LoftStyle::Normal, false, kTol);
                auto b = revolve(ON_LineCurve(P(5, 0, 16), P(5, 0, 26)), 2 * pi);
                static const Known tube = cylinderOf(P(0, 0, 0), ON_3dVector::ZAxis, 5);
                return blend({lr.brep.get(), edgeWhere(lr.brep.get(), [](const ON_3dPoint& p) { return at(p.z, 10); }), Continuity::Curvature, 1, nullptr},
                             {b.get(), edgeWhere(b.get(), [](const ON_3dPoint& p) { return at(p.z, 16); }), Continuity::Curvature, 1, &tube});
            },
            made()};

// ---- edges cut into round surfaces, a twist, an apex, a closed rim to an open edge
LADDER_TASK{"14_ball_cut_rim_to_tube", "from the rim a plane cuts into a ball (R 5; an edge that is no line of the surface) to a tube's rim (R 2)", true, false,
            [] {
                auto ball = sphere(P(0, 0, 0), 5);
                auto plane = flat({P(-3, -7, -7), P(-3, 7, -7), P(-3, 7, 7), P(-3, -7, 7)}, ON_3dVector::XAxis);
                auto a = cutKeep(ball.get(), plane.get(), P(5, 0, 0));
                auto b = tube(P(-9, 0, 0), ON_3dVector(-1, 0, 0), 2, 6);
                if (!a) return Made{{}, "the ball was not cut (the input of this task)"};
                static const Known round = sphereOf(P(0, 0, 0), 5), pipe = cylinderOf(P(0, 0, 0), ON_3dVector(1, 0, 0), 2);
                return blend({a.get(), edgeWhere(a.get(), [](const ON_3dPoint& p) { return near(p.x, -3); }), Continuity::Curvature, 1, &round},
                             {b.get(), edgeWhere(b.get(), [](const ON_3dPoint& p) { return near(p.x, -9); }), Continuity::Curvature, 1, &pipe});
            },
            made()};

LADDER_TASK{"14_slanted_cut_to_hole", "from the ellipse a slanted plane cuts into a tube (R 3) to a round hole (R 5) in a flat plate above", true, false,
            [] {
                auto pipe = revolve(ON_LineCurve(P(3, 0, 0), P(3, 0, 12)), 2 * pi);
                auto plane = flat({P(-6, -6, 3.6), P(6, -6, 8.4), P(6, 6, 8.4), P(-6, 6, 3.6)}, ON_3dVector(-0.4, 0, 1));
                auto a = cutKeep(pipe.get(), plane.get(), P(0, 3, 0));
                ON_Polyline pl;
                for (const auto& p : {P(-9, -9, 14), P(9, -9, 14), P(9, 9, 14), P(-9, 9, 14), P(-9, -9, 14)}) pl.Append(p);
                const ON_PolylineCurve outline(pl);
                const ON_ArcCurve hole(ON_Circle(ON_Plane(P(0, 0, 14), ON_3dVector::ZAxis), 5));
                auto plate = dn::planarSurfaces({&outline, &hole}, ON_3dVector::ZAxis, kTol);
                if (!a || plate.breps.size() != 1) return Made{{}, "the tube was not cut or the plate was not made (the inputs of this task)"};
                const ON_Brep* b = plate.breps[0].get();
                static const Known round = cylinderOf(P(0, 0, 0), ON_3dVector::ZAxis, 3);
                return blend({a.get(), edgeWhere(a.get(), [](const ON_3dPoint& p) { return near(p.z, 6 + 0.4 * p.x); }), Continuity::Curvature, 1, &round},
                             {b, edgeWhere(b, [](const ON_3dPoint& p) { return near(std::hypot(p.x, p.y), 5); }), Continuity::Curvature, 1, &kUp});
            },
            made()};

LADDER_TASK{"14_quarter_twist", "two flat edges 10 apart, the second turned 90 degrees about the line between them: the blend twists", true, false,
            [] {
                auto a = square(0, 0, 10, 10), b = flat({P(20, 5, -5), P(30, 5, -5), P(30, 5, 5), P(20, 5, 5)}, ON_3dVector::YAxis);
                static const Known wall = planeOf(ON_3dVector(0, 1, 0));
                return blend({a.get(), edgeWhere(a.get(), [](const ON_3dPoint& p) { return atX(p, 10); }), Continuity::Curvature, 1, &kUp},
                             {b.get(), edgeWhere(b.get(), [](const ON_3dPoint& p) { return atX(p, 20); }), Continuity::Curvature, 1, &wall});
            },
            made()};

LADDER_TASK{"14_edge_into_apex", "from a half cone's straight edge, which ends in the apex, to a flat edge, tangent at both", true, false,
            [] {
                auto a = revolve(ON_LineCurve(P(5, 0, 0), P(0, 0, 10)), pi);
                auto b = flat({P(0, -4, 0), P(5, -4, 0), P(5, -10, 0), P(0, -10, 0)});
                // Along that edge the cone's tangent plane holds the edge and the Y axis.
                static const Known side = planeOf(ON_3dVector(2, 0, 1));
                return blend({a.get(), edgeWhere(a.get(), [](const ON_3dPoint& p) { return at(p.y, 0) && p.x > -1e-6 && near(2 * p.x + p.z, 10); }), Continuity::Tangency, 1, &side},
                             {b.get(), edgeWhere(b.get(), [](const ON_3dPoint& p) { return at(p.y, -4); }), Continuity::Tangency, 1, &kUp});
            },
            made()};

// 2026-12-25: the same at both ends of an edge, and with the bending asked for. A half ball's edge runs from pole to
// pole; the ball bends the same everywhere, so curvature can be asked for too.
LADDER_TASK{"14_edge_between_poles", "from a half ball's edge, which runs from pole to pole, to a flat edge, tangent at both", true, false,
            [] {
                const ON_ArcCurve half(ON_Arc(ON_Circle(ON_Plane(P(0, 0, 0), ON_3dVector::XAxis, ON_3dVector::ZAxis), 5), ON_Interval(-pi / 2, pi / 2)));
                auto a = revolve(half, pi);
                auto b = flat({P(0, -6, -5), P(0, -6, 5), P(0, -12, 5), P(0, -12, -5)}, ON_3dVector::XAxis);
                static const Known round = sphereOf(P(0, 0, 0), 5), wall = planeOf(ON_3dVector::XAxis);
                return blend({a.get(), edgeWhere(a.get(), [](const ON_3dPoint& p) { return at(p.y, 0) && p.x > -1e-6; }), Continuity::Tangency, 1, &round},
                             {b.get(), edgeWhere(b.get(), [](const ON_3dPoint& p) { return at(p.y, -6); }), Continuity::Tangency, 1, &wall});
            },
            made()};

LADDER_TASK{"14_edge_between_poles_curvature", "the same, curvature asked for at both", true, false,
            [] {
                const ON_ArcCurve half(ON_Arc(ON_Circle(ON_Plane(P(0, 0, 0), ON_3dVector::XAxis, ON_3dVector::ZAxis), 5), ON_Interval(-pi / 2, pi / 2)));
                auto a = revolve(half, pi);
                auto b = flat({P(0, -6, -5), P(0, -6, 5), P(0, -12, 5), P(0, -12, -5)}, ON_3dVector::XAxis);
                static const Known round = sphereOf(P(0, 0, 0), 5), wall = planeOf(ON_3dVector::XAxis);
                return blend({a.get(), edgeWhere(a.get(), [](const ON_3dPoint& p) { return at(p.y, 0) && p.x > -1e-6; }), Continuity::Curvature, 1, &round},
                             {b.get(), edgeWhere(b.get(), [](const ON_3dPoint& p) { return at(p.y, -6); }), Continuity::Curvature, 1, &wall});
            },
            made()};

LADDER_TASK{"14_closed_to_open", "from a tube's closed rim to a square's straight edge: no blend, said with the reason", true, false,
            [] {
                auto a = revolve(ON_LineCurve(P(5, 0, 0), P(5, 0, 10)), 2 * pi), b = square(-5, -5, 5, 5, 16);
                static const Known wide = cylinderOf(P(0, 0, 0), ON_3dVector::ZAxis, 5);
                return blend({a.get(), edgeWhere(a.get(), [](const ON_3dPoint& p) { return at(p.z, 10); }), Continuity::Curvature, 1, &wide},
                             {b.get(), edgeWhere(b.get(), [](const ON_3dPoint& p) { return atX(p, 5); }), Continuity::Curvature, 1, &kUp});
            },
            [] {
                Expect e;
                e.refused = true;
                return e;
            }()};

// ---- BlendCrv: a curve from one curve's end to another's
struct End {
    const ON_Curve* curve = nullptr;
    bool atEnd = true;
    Continuity c = Continuity::Curvature;
    double bulge = 1;
};
// The direction the blend has at this end, going from the first curve to the second: out of the first, into the second.
void endFrame(const End& e, bool first, ON_3dPoint& p, ON_3dVector& t, ON_3dVector& k)
{
    const double at = e.atEnd ? e.curve->Domain().Max() : e.curve->Domain().Min();
    e.curve->EvCurvature(at, p, t, k);
    if (first != e.atEnd) t = -t;
}
Made blendCrv(const End& a, const End& b, int degree)
{
    Made m;
    std::string why;
    std::unique_ptr<ON_NurbsCurve> c;
    m.opMs = timed([&] { c = dn::blendCurves({a.curve, a.atEnd, a.c, a.bulge}, {b.curve, b.atEnd, b.c, b.bulge}, why); });
    if (!c) {
        m.why = why.empty() ? "no blend" : why;
        return m;
    }
    char text[200];
    if (!c->IsValid()) m.problems.push_back("the blend is not a valid curve");
    if (c->Degree() != degree) std::snprintf(text, sizeof text, "degree %d, want %d", c->Degree(), degree), m.problems.push_back(text);
    const End* ends[2] = {&a, &b};
    for (int i = 0; i < 2; ++i) {
        ON_3dPoint p, q;
        ON_3dVector t, k, bt, bk;
        endFrame(*ends[i], i == 0, p, t, k);
        c->EvCurvature(i == 0 ? c->Domain().Min() : c->Domain().Max(), q, bt, bk);
        const char* name = i == 0 ? "first end" : "second end";
        const double gap = p.DistanceTo(q), angle = std::acos(std::clamp(t * bt, -1.0, 1.0)) * 180 / pi, dk = (k - bk).Length();
        std::snprintf(text, sizeof text, "%s%s: %.2g off, %.2g deg, curvature off by %.2g", m.why.empty() ? "" : "; ", name, gap, angle, dk);
        m.why += text;
        if (gap > 1e-9) std::snprintf(text, sizeof text, "%s: %.3g from the curve's end", name, gap), m.problems.push_back(text);
        if (ends[i]->c != Continuity::Position && angle > 1e-4)
            std::snprintf(text, sizeof text, "%s: not tangent, %.3g degrees", name, angle), m.problems.push_back(text);
        if (ends[i]->c == Continuity::Curvature && dk > 1e-6 * std::max(1.0, k.Length()))
            std::snprintf(text, sizeof text, "%s: the curvature differs by %.3g", name, dk), m.problems.push_back(text);
    }
    m.curves.push_back(std::move(c));
    return m;
}

LADDER_TASK{"14_crv_line_to_arc", "BlendCrv from a line's end to an arc's start (R 5), curvature continuous: none at the line, 1/5 at the arc", true, false,
            [] {
                const ON_LineCurve a(P(0, 0), P(10, 0));
                const ON_ArcCurve b(ON_Arc(P(15, 5), P(20, 10), P(25, 5)));
                return blendCrv({&a, true}, {&b, false}, 5);
            },
            Expect()};

LADDER_TASK{"14_crv_s_between_parallels", "BlendCrv between two parallel lines 5 apart: an S", true, false,
            [] {
                const ON_LineCurve a(P(0, 0), P(10, 0)), b(P(20, 5), P(30, 5));
                Made m = blendCrv({&a, true}, {&b, false}, 5);
                if (!m.curves.empty()) {
                    const ON_3dPoint mid = m.curves[0]->PointAt(m.curves[0]->Domain().Mid());
                    if (mid.DistanceTo(P(15, 2.5)) > 1e-9) m.problems.push_back("the S's middle is not halfway between the two ends");
                }
                return m;
            },
            Expect()};

LADDER_TASK{"14_crv_u_turn", "BlendCrv from a line's end to the end of a parallel line beside it: a U turn", true, false,
            [] {
                const ON_LineCurve a(P(0, 0), P(10, 0)), b(P(0, 6), P(10, 6));
                return blendCrv({&a, true}, {&b, true}, 5);
            },
            Expect()};

LADDER_TASK{"14_crv_tangent_only", "BlendCrv with tangency at both ends: a cubic", true, false,
            [] {
                const ON_LineCurve a(P(0, 0), P(10, 0));
                const ON_ArcCurve b(ON_Arc(P(15, 5), P(20, 10), P(25, 5)));
                return blendCrv({&a, true, Continuity::Tangency}, {&b, false, Continuity::Tangency}, 3);
            },
            Expect()};

LADDER_TASK{"14_crv_out_of_plane", "BlendCrv from a line to an arc standing in another plane, bulges 0.2 and 3", true, false,
            [] {
                const ON_LineCurve a(P(0, 0, 0), P(10, 0, 0));
                const ON_ArcCurve b(ON_Arc(P(15, 5, 3), P(15, 8, 6), P(15, 5, 9)));
                return blendCrv({&a, true, Continuity::Curvature, 0.2}, {&b, false, Continuity::Curvature, 3}, 5);
            },
            Expect()};

LADDER_TASK{"14_crv_nearly_touching", "BlendCrv between ends 0.00001 apart that turn a right angle", true, false,
            [] {
                const ON_LineCurve a(P(0, 0), P(10, 0)), b(P(10.00001, 0), P(10.00001, 10));
                return blendCrv({&a, true}, {&b, false}, 5);
            },
            Expect()};

LADDER_TASK{"14_crv_same_point", "BlendCrv between ends at the same point: nothing to blend, said with the reason", true, false,
            [] {
                const ON_LineCurve a(P(0, 0), P(10, 0)), b(P(10, 0), P(20, 5));
                return blendCrv({&a, true}, {&b, false}, 5);
            },
            [] {
                Expect e;
                e.refused = true;
                return e;
            }()};

}  // namespace

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 60B: the ladder's shapes, level by level. A later level builds on the shapes of the levels before it (a fillet
// on a Boolean's result, a shell of a filleted box, an array of extrusions ...), so a break low down shows up the
// ladder. Made with Sophicfire's own functions, the way the commands make them.

#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "core/Boolean.h"
#include "core/Loft.h"
#include "core/RoundSolids.h"
#include "core/SolidKernel.h"
#include "core/SurfaceTools.h"
#include "kernel_ladder/Ladder.h"
#include "opennurbs.h"

namespace ladder::shapes {

inline ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
inline constexpr double pi = ON_PI;

// ---- 01 primitives
inline std::unique_ptr<ON_Brep> box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    ON_Polyline pl;
    for (const auto& p : {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0), P(x0, y0, z0)}) pl.Append(p);
    std::string why;
    return dn::extrudeCurve(ON_PolylineCurve(pl), ON_3dVector(0, 0, z1 - z0), true, kTol, why);
}
inline std::unique_ptr<ON_Brep> cube10() { return box(0, 0, 0, 10, 10, 10); }

inline std::unique_ptr<ON_Brep> cylinder(const ON_Plane& base, double r, double h)
{
    std::string why;
    return dn::extrudeCurve(ON_ArcCurve(ON_Circle(base, r)), h * base.zaxis, true, kTol, why);
}
inline std::unique_ptr<ON_Brep> upright(double x, double y, double z0, double r, double h)
{
    return cylinder(ON_Plane(P(x, y, z0), ON_3dVector::ZAxis), r, h);
}

inline std::unique_ptr<ON_Brep> sphere(const ON_3dPoint& c, double r)
{
    const ON_ArcCurve hc(ON_Arc(c + ON_3dVector(0, 0, -r), c + ON_3dVector(r, 0, 0), c + ON_3dVector(0, 0, r)));
    std::string why;
    return dn::revolveCurve(hc, ON_Line(c, c + ON_3dVector(0, 0, 1)), 2 * pi, kTol, why);
}

// ---- 02 Booleans
inline Made booleanOf(const ON_Brep* a, const ON_Brep* b, dn::BooleanOp op)
{
    Made m;
    if (!a || !b) {
        m.why = "an input was not made";
        return m;
    }
    dn::BooleanResult r = dn::booleanSolids(*a, *b, op, kTol);
    for (auto& x : r.breps) m.add(std::move(x));
    m.why = r.error.empty() ? r.note : r.error;
    return m;
}
// The same, and OCCT's own Boolean of the same inputs for comparison (the volume must agree).
inline Made booleanVsOcct(const ON_Brep* a, const ON_Brep* b, dn::BooleanOp op)
{
    Made m = booleanOf(a, b, op);
    if (a && b) m.refVolume = occtBooleanVolume(*a, *b, op == dn::BooleanOp::Union ? 0 : op == dn::BooleanOp::Difference ? 1 : 2, m.refWhy);
    return m;
}
inline std::unique_ptr<ON_Brep> only(Made m) { return m.breps.size() == 1 ? std::move(m.breps[0]) : nullptr; }
inline Made sets(const std::vector<const ON_Brep*>& a, const std::vector<const ON_Brep*>& b, dn::BooleanOp op)
{
    Made m;
    for (const ON_Brep* x : a)
        if (!x) return Made{{}, "an input was not made"};
    for (const ON_Brep* x : b)
        if (!x) return Made{{}, "an input was not made"};
    dn::BooleanResult r = dn::booleanSets(a, b, op, kTol);
    for (auto& x : r.breps) m.add(std::move(x));
    m.why = r.error.empty() ? r.note : r.error;
    return m;
}

// Two cubes overlapping at a corner (02_union_overlap), and the union of two squares on one base (coplanar faces).
inline std::unique_ptr<ON_Brep> cornerUnion()
{
    auto a = cube10(), b = box(5, 5, 5, 15, 15, 15);
    return only(booleanOf(a.get(), b.get(), dn::BooleanOp::Union));
}
inline std::unique_ptr<ON_Brep> cornerNotch()
{
    auto a = cube10(), b = box(5, 5, 5, 15, 15, 15);
    return only(booleanOf(a.get(), b.get(), dn::BooleanOp::Difference));
}
inline std::unique_ptr<ON_Brep> coplanarUnion()
{
    auto a = cube10(), b = box(5, 5, 0, 15, 15, 10);
    return only(booleanOf(a.get(), b.get(), dn::BooleanOp::Union));
}
// A 20 x 10 x 2 plate with a hole of radius 2 through its middle.
inline std::unique_ptr<ON_Brep> plateWithHole()
{
    auto plate = box(0, 0, 0, 20, 10, 2), hole = upright(10, 5, -1, 2, 4);
    return only(booleanOf(plate.get(), hole.get(), dn::BooleanOp::Difference));
}
// The sphere of radius 5 at the origin cut in half through its poles and seam (x < 0 kept).
inline std::unique_ptr<ON_Brep> hemisphere()
{
    auto s = sphere(P(0, 0, 0), 5), b = box(0, -6, -6, 6, 6, 6);
    return only(booleanOf(s.get(), b.get(), dn::BooleanOp::Difference));
}

// ---- 03 extrusions and revolutions of line-and-arc profiles
inline ON_PolylineCurve lProfile()  // area 45, perimeter 36
{
    ON_Polyline pl;
    for (const auto& p : {P(0, 0), P(10, 0), P(10, 3), P(3, 3), P(3, 8), P(0, 8), P(0, 0)}) pl.Append(p);
    return ON_PolylineCurve(pl);
}
inline std::unique_ptr<ON_Brep> lBlock(double h = 4)
{
    std::string why;
    return dn::extrudeCurve(lProfile(), ON_3dVector(0, 0, h), true, kTol, why);
}
// A stadium: two half circles of radius r round (0,0) and (len,0).
inline std::unique_ptr<ON_PolyCurve> slot(double len, double r)
{
    auto pc = std::make_unique<ON_PolyCurve>();
    pc->Append(new ON_LineCurve(P(0, -r), P(len, -r)));
    pc->Append(new ON_ArcCurve(ON_Arc(P(len, -r), P(len + r, 0), P(len, r))));
    pc->Append(new ON_LineCurve(P(len, r), P(0, r)));
    pc->Append(new ON_ArcCurve(ON_Arc(P(0, r), P(-r, 0), P(0, -r))));
    return pc;
}
// The rounded rectangle w x h (corner radius r) at the origin.
inline std::unique_ptr<ON_PolyCurve> roundedRect(double w, double h, double r)
{
    auto pc = std::make_unique<ON_PolyCurve>();
    auto line = [&](ON_3dPoint a, ON_3dPoint b) { pc->Append(new ON_LineCurve(a, b)); };
    auto arc = [&](ON_3dPoint c, double a0) {
        pc->Append(new ON_ArcCurve(ON_Arc(ON_Circle(ON_Plane(c, ON_3dVector::ZAxis), r), ON_Interval(a0, a0 + pi / 2))));
    };
    line(P(r, 0), P(w - r, 0));
    arc(P(w - r, r), -pi / 2);
    line(P(w, r), P(w, h - r));
    arc(P(w - r, h - r), 0);
    line(P(w - r, h), P(r, h));
    arc(P(r, h - r), pi / 2);
    line(P(0, h - r), P(0, r));
    arc(P(r, r), pi);
    return pc;
}
inline std::unique_ptr<ON_Brep> revolve(const ON_Curve& c, double angle)
{
    std::string why;
    return dn::revolveCurve(c, ON_Line(P(0, 0, 0), P(0, 0, 1)), angle, kTol, why);
}
inline ON_PolylineCurve rectXZ(double x0, double z0, double x1, double z1)
{
    ON_Polyline pl;
    for (const auto& p : {P(x0, 0, z0), P(x1, 0, z0), P(x1, 0, z1), P(x0, 0, z1), P(x0, 0, z0)}) pl.Append(p);
    return ON_PolylineCurve(pl);
}

// ---- 04 splines, sweeps, lofts
inline std::unique_ptr<ON_NurbsCurve> circleAt(double x, double y, double z, double r)
{
    auto c = std::make_unique<ON_NurbsCurve>();
    ON_Circle(ON_Plane(P(x, y, z), ON_3dVector::ZAxis), r).GetNurbForm(*c);
    return c;
}
inline std::unique_ptr<ON_Brep> loftCapped(const std::vector<const ON_Curve*>& sections, dn::LoftStyle style, bool closed = false)
{
    dn::LoftResult lr = dn::loftCurves(sections, style, closed, kTol);
    if (!lr.brep) return nullptr;
    if (closed) return std::move(lr.brep);
    dn::CapResult cr = dn::capPlanarHoles(*lr.brep, kTol);
    return std::move(cr.brep);
}
// A free-form solid: a loft through a circle, a dented section and a smaller circle, capped.
inline std::unique_ptr<ON_Brep> dentedLoft()
{
    auto c0 = circleAt(0, 0, 0, 4), c1 = circleAt(0.5, 0, 5, 5), c2 = circleAt(0, 0.5, 10, 3);
    ON_4dPoint cv;
    c1->GetCV(2, cv);
    c1->SetCV(2, ON_4dPoint(cv.x * 0.6, cv.y * 0.6, cv.z, cv.w));
    c1->GetCV(5, cv);
    c1->SetCV(5, ON_4dPoint(cv.x * 1.3, cv.y * 1.3, cv.z, cv.w));
    return loftCapped({c0.get(), c1.get(), c2.get()}, dn::LoftStyle::Normal);
}
// A closed smooth cubic through six points round the origin (periodic).
inline std::unique_ptr<ON_NurbsCurve> blobCurve(double z = 0)
{
    const ON_3dPoint pts[] = {P(8, 0, z), P(5, 6, z), P(-2, 7, z), P(-7, 2, z), P(-5, -5, z), P(2, -6, z)};
    auto c = std::make_unique<ON_NurbsCurve>();
    if (!c->CreatePeriodicUniformNurbs(3, 4, 6, pts)) return nullptr;
    return c;
}

// ---- 05 fillets, 06 chamfers
template <class Pred>
std::vector<int> edgesWhere(const ON_Brep& b, Pred pred)
{
    std::vector<int> out;
    for (int i = 0; i < b.m_E.Count(); ++i) {
        const ON_BrepEdge& e = b.m_E[i];
        if (pred(e.PointAtStart()) && pred(e.PointAtEnd()) && pred(e.PointAt(e.Domain().Mid()))) out.push_back(i);
    }
    return out;
}
inline bool at(double a, double b) { return std::abs(a - b) < 1e-6; }
// Within the model tolerance: for edges a Boolean made (intersection curves are fitted within it).
inline bool near(double a, double b) { return std::abs(a - b) < kTol; }
// FilletEdge / ChamferEdge as the app runs them (Kernel=Auto: OCCT first, then Sophicfire's own).
inline Made round(const ON_Brep* b, const std::vector<int>& edges, double size, bool chamfer)
{
    Made m;
    if (!b) return Made{{}, "the input was not made"};
    if (edges.empty()) return Made{{}, "no edges found to round"};
    dn::EdgeRoundResult r = dn::roundEdges(*b, edges, size, chamfer, kTol);
    if (!r.failed.empty()) {
        m.why = std::to_string(r.failed.size()) + "/" + std::to_string(edges.size()) + " edges not done" + (r.why.empty() ? "" : ": " + r.why[0]);
        return m;
    }
    m.add(std::move(r.brep));
    if (m.breps.empty() && m.why.empty()) m.why = "no result";
    return m;
}
inline std::unique_ptr<ON_Brep> filletedCubeOneEdge()  // the vertical edge at (10, 10), radius 1
{
    auto c = cube10();
    return only(round(c.get(), edgesWhere(*c, [](const ON_3dPoint& p) { return at(p.x, 10) && at(p.y, 10); }), 1, false));
}
inline std::unique_ptr<ON_Brep> filletedCubeVertical(double r)  // the four vertical edges
{
    auto c = cube10();
    return only(round(c.get(), edgesWhere(*c, [](const ON_3dPoint& p) { return (at(p.x, 0) || at(p.x, 10)) && (at(p.y, 0) || at(p.y, 10)); }), r, false));
}

// ---- 08 arrays and mirror
inline std::unique_ptr<ON_Brep> transformed(const ON_Brep* b, const ON_Xform& x)
{
    if (!b) return nullptr;
    auto c = std::make_unique<ON_Brep>(*b);
    c->Transform(x);
    // A mirror turns the faces inside out: turn them back.
    if (x.Determinant() < 0) c->Flip();
    return c;
}

}  // namespace ladder::shapes

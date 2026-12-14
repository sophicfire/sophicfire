// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Solids for the OCCT conversion test and the comparison (docs/commands/occt_boolean_fillet.md), made with DNURBS's own
// tools so they are breps as the app makes them.

#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "core/Boolean.h"
#include "core/Loft.h"
#include "core/SurfaceTools.h"
#include "opennurbs.h"

namespace occt_shapes {

inline constexpr double kTol = 0.001;

inline ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

inline std::unique_ptr<ON_Brep> box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    ON_Polyline pl;
    for (const auto& p : {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0), P(x0, y0, z0)}) pl.Append(p);
    std::string why;
    return dn::extrudeCurve(ON_PolylineCurve(pl), ON_3dVector(0, 0, z1 - z0), true, kTol, why);
}

inline std::unique_ptr<ON_Brep> cylinder(const ON_Plane& base, double r, double h)
{
    std::string why;
    return dn::extrudeCurve(ON_ArcCurve(ON_Circle(base, r)), h * base.zaxis, true, kTol, why);
}

inline std::unique_ptr<ON_Brep> sphere(double r, const ON_3dPoint& c)
{
    const ON_ArcCurve hc(ON_Arc(c + ON_3dVector(0, 0, -r), c + ON_3dVector(r, 0, 0), c + ON_3dVector(0, 0, r)));
    std::string why;
    return dn::revolveCurve(hc, ON_Line(c, c + ON_3dVector(0, 0, 1)), 2 * ON_PI, kTol, why);
}

// A 20 x 10 x 2 plate with a hole of radius 2 through its middle.
inline std::unique_ptr<ON_Brep> plateWithHole()
{
    auto plate = box(0, 0, 0, 20, 10, 2);
    auto hole = cylinder(ON_Plane(P(10, 5, -1), ON_3dVector::ZAxis), 2, 4);
    dn::BooleanResult r = dn::booleanSolids(*plate, *hole, dn::BooleanOp::Difference, kTol);
    return r.breps.size() == 1 ? std::move(r.breps[0]) : nullptr;
}

// A free-form solid: a loft through a circle, a dented closed curve and a smaller circle, capped.
inline std::unique_ptr<ON_Brep> loftSolid()
{
    ON_NurbsCurve c0, c1, c2;
    ON_Circle(ON_Plane(P(0, 0, 0), ON_3dVector::ZAxis), 4).GetNurbForm(c0);
    ON_Circle(ON_Plane(P(0.5, 0, 5), ON_3dVector::ZAxis), 5).GetNurbForm(c1);
    ON_Circle(ON_Plane(P(0, 0.5, 10), ON_3dVector::ZAxis), 3).GetNurbForm(c2);
    // Dent the middle section (CVs 2 and 5; the seam CVs 0 and 8 stay put, so it stays closed).
    ON_4dPoint cv;
    c1.GetCV(2, cv);
    c1.SetCV(2, ON_4dPoint(cv.x * 0.6, cv.y * 0.6, cv.z, cv.w));
    c1.GetCV(5, cv);
    c1.SetCV(5, ON_4dPoint(cv.x * 1.3, cv.y * 1.3, cv.z, cv.w));
    const std::vector<const ON_Curve*> sections{&c0, &c1, &c2};
    dn::LoftResult lr = dn::loftCurves(sections, dn::LoftStyle::Normal, false, kTol);
    if (!lr.brep) return nullptr;
    dn::CapResult cr = dn::capPlanarHoles(*lr.brep, kTol);
    return std::move(cr.brep);
}

// The rounded rectangle 20 x 10 (corner radius 3) extruded 5 high.
inline std::unique_ptr<ON_Brep> roundedSlab()
{
    const double w = 20, h = 10, r = 3;
    ON_PolyCurve pc;
    auto line = [&](ON_3dPoint a, ON_3dPoint b) { pc.Append(new ON_LineCurve(a, b)); };
    auto arc = [&](ON_3dPoint c, double a0) {
        pc.Append(new ON_ArcCurve(ON_Arc(ON_Circle(ON_Plane(c, ON_3dVector::ZAxis), r), ON_Interval(a0, a0 + ON_PI / 2))));
    };
    line(P(r, 0), P(w - r, 0));
    arc(P(w - r, r), -ON_PI / 2);
    line(P(w, r), P(w, h - r));
    arc(P(w - r, h - r), 0);
    line(P(w - r, h), P(r, h));
    arc(P(r, h - r), ON_PI / 2);
    line(P(0, h - r), P(0, r));
    arc(P(r, r), ON_PI);
    std::string why;
    return dn::extrudeCurve(pc, ON_3dVector(0, 0, 5), true, kTol, why);
}

// Edges whose both ends (and middle) satisfy `pred`.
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

// Edges touching the point.
inline std::vector<int> edgesAt(const ON_Brep& b, const ON_3dPoint& p)
{
    std::vector<int> out;
    for (int i = 0; i < b.m_E.Count(); ++i) {
        const ON_BrepEdge& e = b.m_E[i];
        if (e.PointAtStart().DistanceTo(p) < 1e-6 || e.PointAtEnd().DistanceTo(p) < 1e-6) out.push_back(i);
    }
    return out;
}

// The face whose middle is highest and points up.
inline int topFace(const ON_Brep& b)
{
    int best = -1;
    double z = -1e300;
    for (int i = 0; i < b.m_F.Count(); ++i) {
        const ON_BrepFace& f = b.m_F[i];
        const ON_Interval u = f.Domain(0), v = f.Domain(1);
        ON_3dVector n = f.NormalAt(u.Mid(), v.Mid());
        if (f.m_bRev) n = -n;
        const ON_3dPoint p = f.PointAt(u.Mid(), v.Mid());
        if (n.z > 0.99 && p.z > z) {
            z = p.z;
            best = i;
        }
    }
    return best;
}

}  // namespace occt_shapes

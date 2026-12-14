// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Intersect.h"

#include <algorithm>
#include <cmath>

namespace dn {

// Exact 3D intersection of two segments, if they meet within their lengths.
std::optional<ON_3dPoint> segmentIntersection(const ON_Line& a, const ON_Line& b)
{
    double s = 0, t = 0;
    if (!ON_Intersect(a, b, &s, &t)) return std::nullopt;
    const double e = 1e-12;
    if (s < -e || s > 1 + e || t < -e || t > 1 + e) return std::nullopt;
    const ON_3dPoint p = a.PointAt(s), q = b.PointAt(t);
    if (p.DistanceTo(q) > ON_ZERO_TOLERANCE * (1 + p.MaximumCoordinate())) return std::nullopt;
    return p;
}

// Whether a point of the arc's circle lies within the arc's angle.
bool onArc(const ON_Arc& arc, const ON_3dPoint& p)
{
    if (arc.IsCircle()) return true;
    double t = 0;
    if (!arc.ClosestPointTo(p, &t)) return false;
    return arc.PointAt(t).DistanceTo(p) <= 1e-9 * (1 + arc.Radius());
}

// Points where an infinite line meets a circle (in 3D): 0, 1 or 2, with their line parameters.
std::vector<std::pair<double, ON_3dPoint>> lineCircle(const ON_Line& line, const ON_Arc& arc)
{
    const ON_Plane& pl = arc.plane;
    const ON_3dPoint c = arc.Center();
    const double r = arc.Radius(), eps = 1e-9 * (1 + r);
    const ON_3dVector d = line.to - line.from;
    const double h0 = (line.from - c) * pl.zaxis, h1 = (line.to - c) * pl.zaxis;
    std::vector<std::pair<double, ON_3dPoint>> out;
    if (std::abs(h0) <= eps && std::abs(h1) <= eps) {
        // In the circle's plane: |from + t d - c| = r.
        const ON_3dVector f = line.from - c;
        const double a = d * d, b = 2 * (f * d), cc = f * f - r * r;
        if (a <= 0) return out;
        const double disc = b * b - 4 * a * cc;
        if (disc < -eps * eps * a) return out;
        const double sq = std::sqrt(std::max(0.0, disc));
        for (double t : {(-b - sq) / (2 * a), (-b + sq) / (2 * a)}) {
            out.push_back({t, line.PointAt(t)});
            if (sq == 0) break;
        }
        return out;
    }
    if (std::abs(h1 - h0) <= 1e-15) return out;  // parallel to the plane, off it
    const double t = h0 / (h0 - h1);              // crosses the plane here
    const ON_3dPoint p = line.PointAt(t);
    if (std::abs(p.DistanceTo(c) - r) <= eps) out.push_back({t, p});
    return out;
}

// Intersections of two circles (in 3D).
std::vector<ON_3dPoint> circleCircle(const ON_Arc& a, const ON_Arc& b)
{
    const ON_3dPoint ca = a.Center(), cb = b.Center();
    const double ra = a.Radius(), rb = b.Radius(), eps = 1e-9 * (1 + ra + rb);
    const ON_3dVector na = a.plane.zaxis, nb = b.plane.zaxis;
    std::vector<ON_3dPoint> out;
    const ON_3dVector axis = ON_CrossProduct(na, nb);
    if (axis.Length() <= 1e-12) {
        if (std::abs((cb - ca) * na) > eps) return out;  // parallel planes
        // Same plane: the classic two-circle construction.
        ON_3dVector u = cb - ca;
        const double d = u.Length();
        if (d <= eps || d > ra + rb + eps || d < std::abs(ra - rb) - eps || !u.Unitize()) return out;
        const double x = (d * d + ra * ra - rb * rb) / (2 * d);
        const double y = std::sqrt(std::max(0.0, ra * ra - x * x));
        const ON_3dVector w = ON_CrossProduct(na, u);
        out.push_back(ca + x * u + y * w);
        if (y > eps) out.push_back(ca + x * u - y * w);
        return out;
    }
    // Different planes: intersect circle a with the line where the planes meet, keep points on b.
    ON_3dVector dir = axis;
    dir.Unitize();
    // A point on both planes: ca + s * (dir x na) reaches plane b.
    ON_3dVector inA = ON_CrossProduct(dir, na);
    const double den = inA * nb;
    if (std::abs(den) <= 1e-15) return out;
    const ON_3dPoint p0 = ca + ((cb - ca) * nb / den) * inA;
    for (const auto& tp : lineCircle(ON_Line(p0, p0 + dir), a))
        if (std::abs(tp.second.DistanceTo(cb) - rb) <= eps) out.push_back(tp.second);
    return out;
}


}  // namespace dn

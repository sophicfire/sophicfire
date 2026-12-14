// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/RevCloud.h"

#include <algorithm>
#include <cmath>

#include "core/ArcMath.h"
#include "core/CurveMath.h"

namespace dn {

namespace {

// Parameters where `c` turns a corner (not tangent-continuous), between its ends.
std::vector<double> cornerParameters(const ON_Curve& c)
{
    std::vector<double> ts;
    const ON_Interval dom = c.Domain();
    double t0 = dom.Min();
    for (int guard = 0; guard < 100000; ++guard) {
        double t = 0;
        if (!c.GetNextDiscontinuity(ON::continuity::G1_continuous, t0, dom.Max(), &t)) break;
        if (!(t > t0) || t >= dom.Max()) break;
        ts.push_back(t);
        t0 = t;
    }
    return ts;
}

}  // namespace

double defaultCloudArcLength(double viewWidth)
{
    const double x = viewWidth / 40;
    if (!(x > 0) || !std::isfinite(x)) return 1;
    if (x >= 1) return std::round(x);
    const double p = std::pow(10.0, std::floor(std::log10(x)));
    return std::max(p, std::round(x / p) * p);
}

RevCloudResult revCloud(const ON_Curve& c, double step, double tol)
{
    RevCloudResult r;
    if (!(step > tol)) {
        r.why = "The arc length must be more than the tolerance.";
        return r;
    }
    if (!c.IsClosed()) {
        r.why = "The curve is not closed.";
        return r;
    }
    ON_Plane plane;
    if (!c.IsPlanar(&plane, tol)) {
        r.why = "The curve is not planar.";
        return r;
    }
    // The plane's normal turned so the curve runs counterclockwise round it: then right of the way it runs is out.
    if (ON_ClosedCurveOrientation(c, plane) < 0) plane.Flip();
    const ON_3dVector normal = plane.zaxis;

    // Points along each stretch between corners, evenly by length.
    const ON_Interval dom = c.Domain();
    std::vector<double> ends{dom.Min()};
    for (double t : cornerParameters(c)) ends.push_back(t);
    ends.push_back(dom.Max());
    std::vector<double> lengths;  // from the curve's start, where a point goes
    double along = 0;
    for (size_t i = 0; i + 1 < ends.size(); ++i) {
        const double l = arcLength(c, ends[i], ends[i + 1]);
        if (l <= tol) continue;
        const int n = std::max(1, int(std::lround(l / step)));
        for (int k = 0; k < n; ++k) lengths.push_back(along + l * k / n);
        along += l;
    }
    if (lengths.size() < 3) {  // too short for its arc length: three arcs all the same
        lengths = {0, along / 3, 2 * along / 3};
    }
    if (!(along > 3 * tol)) {
        r.why = "The curve is too small.";
        return r;
    }
    std::vector<ON_3dPoint> pts;
    for (double t : parametersAtLengths(c, lengths)) pts.push_back(c.PointAt(t));

    r.curve = std::make_unique<ON_PolyCurve>();
    for (size_t i = 0; i < pts.size(); ++i) {
        const ON_3dPoint a = pts[i], b = pts[(i + 1) % pts.size()];
        const ON_3dVector chord = b - a;
        const double len = chord.Length();
        if (len <= tol) continue;
        ON_3dVector out = ON_CrossProduct(chord, normal);
        out.Unitize();
        const auto arc = arcStartPointEnd(a, ON_3dPoint((a + b) * 0.5) + out * (len / 4), b, tol);
        if (!arc) continue;
        r.curve->Append(new ON_ArcCurve(*arc));
    }
    r.arcs = r.curve->Count();
    if (r.arcs < 3) {
        r.curve.reset();
        r.arcs = 0;
        r.why = "The curve is too small for a cloud.";
    }
    return r;
}

RevCloudResult revCloudPolygon(const std::vector<ON_3dPoint>& corners, double step, double tol)
{
    if (corners.size() < 3) {
        RevCloudResult r;
        r.why = "A polygon needs at least three points.";
        return r;
    }
    ON_Polyline pl;
    for (const ON_3dPoint& p : corners)
        if (pl.Count() == 0 || pl.Last()->DistanceTo(p) > tol) pl.Append(p);
    if (pl.Count() > 1 && pl[0].DistanceTo(*pl.Last()) <= tol) pl.Remove();
    pl.Append(pl[0]);
    return revCloud(ON_PolylineCurve(pl), step, tol);
}

std::unique_ptr<ON_PolyCurve> calligraphyInner(const ON_PolyCurve& cloud, double width)
{
    const int n = cloud.Count();
    if (n < 3 || !(width > 0)) return nullptr;
    std::vector<ON_3dPoint> a(static_cast<size_t>(n)), b(static_cast<size_t>(n));
    std::vector<ON_3dVector> out(static_cast<size_t>(n));
    std::vector<double> bulge(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        const auto* arc = ON_ArcCurve::Cast(cloud.SegmentCurve(i));
        if (!arc) return nullptr;
        a[size_t(i)] = arc->PointAtStart();
        b[size_t(i)] = arc->PointAtEnd();
        const ON_3dPoint mid = arc->PointAt(arc->Domain().Mid());
        ON_3dVector o = mid - 0.5 * (a[size_t(i)] + b[size_t(i)]);
        bulge[size_t(i)] = o.Length();
        if (!o.Unitize()) return nullptr;
        out[size_t(i)] = o;
    }
    // Each point (the start of arc i, the end of arc i - 1) moved inwards along the two arcs' outward directions' mean.
    std::vector<ON_3dPoint> moved(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        ON_3dVector in = -(out[size_t(i)] + out[size_t((i + n - 1) % n)]);
        if (!in.Unitize()) in = -out[size_t(i)];
        moved[size_t(i)] = a[size_t(i)] + width * in;
    }
    auto inner = std::make_unique<ON_PolyCurve>();
    for (int i = 0; i < n; ++i) {
        const ON_3dPoint p = moved[size_t(i)], q = moved[size_t((i + 1) % n)];
        const ON_3dPoint m = 0.5 * (p + q) + 0.5 * bulge[size_t(i)] * out[size_t(i)];
        ON_Arc arc;
        if (!arc.Create(p, m, q)) return nullptr;
        inner->Append(new ON_ArcCurve(arc));
    }
    if (!inner->IsClosed() || !inner->IsValid()) return nullptr;
    return inner;
}

std::vector<ON_3dPoint> freehandCorners(const std::vector<ON_3dPoint>& stroke, double arcLength)
{
    std::vector<ON_3dPoint> out;
    for (const ON_3dPoint& p : stroke) {
        if (!p.IsValid()) continue;
        if (out.empty() || p.DistanceTo(out.back()) >= arcLength) out.push_back(p);
    }
    // A last point too close to the first (the stroke came back round to its start) is dropped: the cloud closes there.
    while (out.size() > 3 && out.back().DistanceTo(out.front()) < 0.5 * arcLength) out.pop_back();
    return out;
}

}  // namespace dn

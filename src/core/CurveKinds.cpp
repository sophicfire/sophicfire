// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/CurveKinds.h"

#include <memory>
#include <vector>

#include "core/CurveMath.h"

namespace dn {

bool isLineCurve(const ON_Curve& c, double tol)
{
    if (c.IsClosed()) return false;
    if (const auto* pc = ON_PolyCurve::Cast(&c)) return pc->Count() == 1 && pc->SegmentCurve(0) && isLineCurve(*pc->SegmentCurve(0), tol);
    if (ON_LineCurve::Cast(&c)) return true;
    if (const auto* pl = ON_PolylineCurve::Cast(&c)) return pl->PointCount() == 2;
    if (const auto* n = ON_NurbsCurve::Cast(&c); n && n->Degree() == 1) return n->CVCount() == 2;
    return c.IsLinear(tol);
}

bool isPolylineCurve(const ON_Curve& c, double tol)
{
    return !isLineCurve(c, tol) && c.IsPolyline(nullptr, nullptr) >= 3;
}

bool curveSelfIntersects(const ON_Curve& c, double tol)
{
    // The curve cut into small pieces (each span in four, so no piece loops on itself); pieces that are not
    // neighbours must not meet at all, neighbours only where they join.
    const int spans = c.SpanCount();
    if (spans < 1) return false;
    std::vector<double> sv(size_t(spans) + 1);
    if (!c.GetSpanVector(sv.data())) return false;
    constexpr int kCuts = 4;
    std::vector<std::unique_ptr<ON_Curve>> pieces;
    std::vector<ON_BoundingBox> boxes;
    for (int i = 0; i < spans; ++i)
        for (int k = 0; k < kCuts; ++k) {
            const double a = sv[size_t(i)] + (sv[size_t(i) + 1] - sv[size_t(i)]) * k / kCuts;
            const double b = sv[size_t(i)] + (sv[size_t(i) + 1] - sv[size_t(i)]) * (k + 1) / kCuts;
            if (!(b > a)) continue;
            std::unique_ptr<ON_Curve> p(c.DuplicateCurve());
            if (!p || !p->Trim(ON_Interval(a, b))) continue;
            ON_BoundingBox box = p->BoundingBox();
            box.m_min -= ON_3dVector(tol, tol, tol);
            box.m_max += ON_3dVector(tol, tol, tol);
            boxes.push_back(box);
            pieces.push_back(std::move(p));
        }
    const size_t m = pieces.size();
    const bool closed = c.IsClosed();
    const double near = 10 * tol;
    for (size_t i = 0; i < m; ++i)
        for (size_t j = i + 1; j < m; ++j) {
            if (boxes[i].IsDisjoint(boxes[j])) continue;
            const bool next = j == i + 1, wrap = closed && i == 0 && j == m - 1;
            for (const CurveHit& h : intersectCurves(*pieces[i], *pieces[j], tol)) {
                if (next && h.point.DistanceTo(pieces[i]->PointAtEnd()) <= near) continue;
                if (wrap && h.point.DistanceTo(pieces[i]->PointAtStart()) <= near) continue;
                return true;
            }
        }
    return false;
}

bool boxInView(const Make2DView& v, const ON_BoundingBox& box)
{
    if (!box.IsValid()) return false;
    if (!(v.halfWidth > 0 && v.halfHeight > 0) || !v.center.IsValid()) return true;
    ON_3dPoint corners[8];
    box.GetCorners(corners);
    // Each corner across, up and along the view, from the eye (perspective) or the middle (parallel).
    const ON_3dPoint origin = v.perspective ? v.eye : v.center;
    double x[8], y[8], z[8];
    for (int i = 0; i < 8; ++i) {
        const ON_3dVector q = corners[i] - origin;
        x[i] = q * v.right, y[i] = q * v.up, z[i] = q * v.forward;
    }
    // The view's sides at depth z: |x| <= sx * z (perspective) or |x| <= halfWidth (parallel).
    double sx = 0, sy = 0;
    if (v.perspective) {
        const double d = (v.center - v.eye) * v.forward;
        if (!(d > 0)) return true;
        sx = v.halfWidth / d, sy = v.halfHeight / d;
    }
    auto allOutside = [&](auto outside) {
        for (int i = 0; i < 8; ++i)
            if (!outside(i)) return false;
        return true;
    };
    if (v.perspective) {
        if (allOutside([&](int i) { return z[i] <= 0; })) return false;
        if (allOutside([&](int i) { return x[i] > sx * z[i]; })) return false;
        if (allOutside([&](int i) { return x[i] < -sx * z[i]; })) return false;
        if (allOutside([&](int i) { return y[i] > sy * z[i]; })) return false;
        if (allOutside([&](int i) { return y[i] < -sy * z[i]; })) return false;
        return true;
    }
    if (allOutside([&](int i) { return x[i] > v.halfWidth; })) return false;
    if (allOutside([&](int i) { return x[i] < -v.halfWidth; })) return false;
    if (allOutside([&](int i) { return y[i] > v.halfHeight; })) return false;
    if (allOutside([&](int i) { return y[i] < -v.halfHeight; })) return false;
    return true;
}

}  // namespace dn

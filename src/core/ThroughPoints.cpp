// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ThroughPoints.h"

#include <cmath>
#include <limits>

#include "core/CurveTools.h"

namespace dn {

namespace {

// The chain from `first`, and its length.
std::vector<size_t> chainFrom(const std::vector<ON_3dPoint>& pts, size_t first, double& length)
{
    std::vector<size_t> order{first};
    std::vector<bool> used(pts.size(), false);
    used[first] = true;
    length = 0;
    while (order.size() < pts.size()) {
        const ON_3dPoint& at = pts[order.back()];
        size_t next = 0;
        double best = std::numeric_limits<double>::infinity();
        for (size_t i = 0; i < pts.size(); ++i)
            if (!used[i] && at.DistanceTo(pts[i]) < best) {
                best = at.DistanceTo(pts[i]);
                next = i;
            }
        used[next] = true;
        order.push_back(next);
        length += best;
    }
    return order;
}

ON_3dPoint centreOf(const std::vector<ON_3dPoint>& pts)
{
    ON_3dVector c(0, 0, 0);
    for (const ON_3dPoint& p : pts) c += ON_3dVector(p);
    return ON_3dPoint(c / double(pts.size()));
}

}  // namespace

std::vector<ON_3dPoint> chainNearest(const std::vector<ON_3dPoint>& points)
{
    if (points.size() < 3) return points;
    std::vector<size_t> starts;
    if (points.size() <= 300) {
        for (size_t i = 0; i < points.size(); ++i) starts.push_back(i);
    } else {
        const ON_3dPoint c = centreOf(points);
        size_t far = 0;
        for (size_t i = 1; i < points.size(); ++i)
            if (points[i].DistanceTo(c) > points[far].DistanceTo(c)) far = i;
        starts.push_back(far);
    }
    std::vector<size_t> best;
    double bestLength = std::numeric_limits<double>::infinity();
    for (size_t s : starts) {
        double length = 0;
        std::vector<size_t> order = chainFrom(points, s, length);
        if (length < bestLength - 1e-12 * (1 + length)) {
            bestLength = length;
            best = std::move(order);
        }
    }
    std::vector<ON_3dPoint> out;
    for (size_t i : best) out.push_back(points[i]);
    return out;
}

std::unique_ptr<ON_NurbsCurve> curveFromPoints(const std::vector<ON_3dPoint>& points, int degree, bool interpolate,
                                               bool closed)
{
    if (points.size() < (closed ? 3u : 2u)) return nullptr;
    for (size_t i = 1; i < points.size(); ++i)
        if (points[i].DistanceTo(points[i - 1]) <= ON_ZERO_TOLERANCE) return nullptr;
    if (closed && points.back().DistanceTo(points.front()) <= ON_ZERO_TOLERANCE) return nullptr;
    if (interpolate) return curveThroughPoints(points, degree <= 1 ? 1 : 3, closed);
    return curveFromControlPoints(points, std::max(1, degree), closed);
}

bool fitLine(const std::vector<ON_3dPoint>& points, ON_Line& line, double& maxOff)
{
    if (points.size() < 2) return false;
    const ON_3dPoint c = centreOf(points);
    double m[3][3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
    size_t far = 0;
    for (size_t k = 0; k < points.size(); ++k) {
        const ON_3dVector d = points[k] - c;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) m[i][j] += d[i] * d[j];
        if (points[k].DistanceTo(c) > points[far].DistanceTo(c)) far = k;
    }
    // The direction of the largest spread: power steps from the direction to the farthest point.
    ON_3dVector v = points[far] - c;
    if (!v.Unitize()) return false;
    for (int it = 0; it < 500; ++it) {
        ON_3dVector w(m[0][0] * v.x + m[0][1] * v.y + m[0][2] * v.z, m[1][0] * v.x + m[1][1] * v.y + m[1][2] * v.z,
                      m[2][0] * v.x + m[2][1] * v.y + m[2][2] * v.z);
        if (!w.Unitize()) return false;
        const bool still = (w - v).Length() < 1e-15;
        v = w;
        if (still) break;
    }
    double lo = std::numeric_limits<double>::infinity(), hi = -lo;
    maxOff = 0;
    for (const ON_3dPoint& p : points) {
        const double t = (p - c) * v;
        lo = std::min(lo, t);
        hi = std::max(hi, t);
        maxOff = std::max(maxOff, ((p - c) - t * v).Length());
    }
    if (!(hi - lo > ON_ZERO_TOLERANCE)) return false;
    line = ON_Line(c + lo * v, c + hi * v);
    return true;
}

bool polylineVertices(const ON_Curve& c, std::vector<ON_3dPoint>& vertices, bool& closed)
{
    ON_SimpleArray<ON_3dPoint> pts;
    if (c.IsPolyline(&pts) < 2) return false;
    vertices.assign(pts.Array(), pts.Array() + pts.Count());
    closed = vertices.size() > 2 && vertices.front().DistanceTo(vertices.back()) <= ON_ZERO_TOLERANCE;
    if (closed) vertices.pop_back();
    return true;
}

}  // namespace dn

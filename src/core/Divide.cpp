// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Divide.h"

#include <cmath>
#include <memory>

#include "core/CurveMath.h"
#include "core/CurveTools.h"

namespace dn {

std::vector<double> divideCurve(const ON_Curve& c, const DivideSpec& spec, double tol, std::string& why)
{
    const ON_Interval d = c.Domain();
    const double total = arcLength(c, d.Min(), d.Max());
    const bool closed = c.IsClosed();
    std::vector<double> lengths;
    if (!spec.byLength) {
        if (spec.count < 1) {
            why = "The number of segments must be at least 1.";
            return {};
        }
        const int n = spec.count;
        for (int k = 0; k <= n; ++k) lengths.push_back(total * k / n);
    } else {
        if (!(spec.length > tol)) {
            why = "The segment length must be more than zero.";
            return {};
        }
        if (spec.length > total + tol) {
            why = "The segment length is longer than the curve.";
            return {};
        }
        // Every `length` from the start; what is left at the end (less than a segment) gets no point.
        const int n = int(std::floor(total / spec.length + 1e-9));
        for (int k = 0; k <= n; ++k) lengths.push_back(std::min(total, spec.length * k));
    }
    const bool endsAtEnd = std::abs(lengths.back() - total) <= tol;
    if (closed) {
        if (endsAtEnd && lengths.size() > 1) lengths.pop_back();  // the end is the start again
    } else if (!spec.markEnds) {
        lengths.erase(lengths.begin());
        if (endsAtEnd && !lengths.empty()) lengths.pop_back();
    }
    if (lengths.empty()) {
        why = "No division points: the curve is too short for this.";
        return {};
    }
    return parametersAtLengths(c, lengths);
}

std::vector<std::unique_ptr<ON_Curve>> divideIntoSegments(const ON_Curve& c, const DivideSpec& spec, double tol,
                                                           std::string& why)
{
    DivideSpec s = spec;
    s.markEnds = true;
    const auto ts = divideCurve(c, s, tol, why);
    if (ts.empty()) return {};
    std::vector<double> cuts;
    const double n = double(segmentCount(c, tol));
    for (double t : ts) {
        double pos = positionNear(c, c.PointAt(t), tol);
        if (c.IsClosed() && pos >= n - 1e-9) pos = 0;  // the seam: one cut, at the start
        cuts.push_back(pos);
    }
    auto pieces = splitCurve(c, cuts, tol);
    if (pieces.size() < 2) {
        why = "Nothing to cut: one segment is the whole curve.";
        return {};
    }
    return pieces;
}

}  // namespace dn

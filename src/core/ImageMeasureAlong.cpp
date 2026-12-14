// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39G2 (docs/commands/batch39_plan.md): reference_image op=measure along a known direction. A length measured on
// a plane facing the camera is the length across the view; a thickness or a height seen at a slant is shorter there by
// the slant's cosine. With the direction known, the second end is the point on that line its ray passes closest to.
#include <algorithm>
#include <cmath>

#include "core/ImageMeasure.h"

namespace dn {

std::optional<AlongLength> lengthAlong(const ON_3dPoint& from, const ON_3dVector& dir0, const ON_Line& ray)
{
    ON_3dVector d = dir0, e = ray.Direction();
    if (!d.Unitize() || !e.Unitize()) return std::nullopt;
    // The closest points of from + s d and ray.from + t e.
    const ON_3dVector w = from - ray.from;
    const double b = d * e, dd = d * w, ee = e * w;
    const double den = 1 - b * b;
    if (den < 1e-10) return std::nullopt;  // the ray runs along the line: no length can be read
    const double s = (b * ee - dd) / den, t = (ee - b * dd) / den;
    const ON_3dPoint p = from + s * d, q = ray.from + t * e;
    return AlongLength{s, p.DistanceTo(q)};
}

double imageAngleDeg(const ON_2dVector& a, const ON_2dVector& b)
{
    const double la = a.Length(), lb = b.Length();
    if (la < 1e-12 || lb < 1e-12) return 90;
    const double c = std::min(1.0, std::fabs(a * b) / (la * lb));
    return std::acos(c) * 180 / ON_PI;
}

}  // namespace dn

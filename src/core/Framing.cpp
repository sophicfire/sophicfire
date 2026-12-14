// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Framing.h"

#include <algorithm>
#include <cmath>

namespace dn {

namespace {

// The box grown about its centre to at least the smallest size shown.
ON_BoundingBox atLeastMin(ON_BoundingBox b)
{
    const ON_3dPoint c = b.Center();
    for (int i = 0; i < 3; ++i)
        if (b.m_max[i] - b.m_min[i] < kMinZoomSize) {
            b.m_min[i] = c[i] - 0.5 * kMinZoomSize;
            b.m_max[i] = c[i] + 0.5 * kMinZoomSize;
        }
    return b;
}

}  // namespace

ON_BoundingBox zoomBox(const Document& doc, bool selectedOnly)
{
    ON_BoundingBox box;
    for (const Object& o : doc.objects()) {
        if (!o.geometry) continue;
        if (!doc.isVisible(o)) continue;  // hidden layers and hidden objects; locked ones count
        if (selectedOnly && !doc.isSelected(o.id)) continue;
        // A broken object's box can be NaN (docs/commands/open_broken_objects.md): such a box is left out.
        const ON_BoundingBox b = o.geometry->BoundingBox();
        if (b.IsValid() && b.Diagonal().IsValid()) box.Union(b);
    }
    return box;
}

OrthoFit fitOrtho(const ON_BoundingBox& in, const ON_Plane& plane, double w, double h)
{
    const ON_BoundingBox box = atLeastMin(in);
    ON_3dPoint corners[8];
    box.GetCorners(corners);
    double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
    for (const ON_3dPoint& p : corners) {
        const double x = ON_3dVector(p) * plane.xaxis, y = ON_3dVector(p) * plane.yaxis;
        x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
    }
    const double ex = std::max(x1 - x0, kMinZoomSize), ey = std::max(y1 - y0, kMinZoomSize);
    OrthoFit f;
    f.scale = std::min(kZoomFill * w / ex, kZoomFill * h / ey);
    // The box's middle at the screen's middle: pan cancels its offset.
    f.panX = -f.scale * 0.5 * (x0 + x1);
    f.panY = f.scale * 0.5 * (y0 + y1);
    return f;
}

PerspectiveFit fitPerspective(const ON_BoundingBox& in, const ON_3dVector& forward, const ON_3dVector& right,
                              const ON_3dVector& up, double focal, double w, double h)
{
    const ON_BoundingBox box = atLeastMin(in);
    PerspectiveFit f;
    f.target = box.Center();
    ON_3dPoint corners[8];
    box.GetCorners(corners);
    // A corner at offset v from the target is inside when |v.right| * focal <= (fill w / 2) * depth,
    // depth = v.forward + distance; the same up the screen. The nearest distance that holds for all.
    const double hw = 0.5 * kZoomFill * w, hh = 0.5 * kZoomFill * h;
    double d = 0;
    for (const ON_3dPoint& p : corners) {
        const ON_3dVector v = p - f.target;
        d = std::max(d, std::abs(v * right) * focal / hw - v * forward);
        d = std::max(d, std::abs(v * up) * focal / hh - v * forward);
        d = std::max(d, 1.05 * -(v * forward) + 1e-6);  // every corner in front of the camera
    }
    f.distance = d;
    return f;
}

}  // namespace dn

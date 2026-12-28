// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/ClippingPlane.h"

#include <algorithm>

#include "core/Document.h"

namespace dn {

const ON_ClippingPlaneSurface* asClippingPlane(const ON_Geometry& g) { return ON_ClippingPlaneSurface::Cast(&g); }

bool isClippingPlane(const ON_Geometry& g) { return asClippingPlane(g) != nullptr; }

ON_ClippingPlaneSurface makeClippingPlane(const ON_Plane& plane, double x0, double x1, double y0, double y1,
                                          const std::vector<ON_UUID>& viewports)
{
    ON_ClippingPlaneSurface c(plane);
    c.SetExtents(0, ON_Interval(std::min(x0, x1), std::max(x0, x1)), true);
    c.SetExtents(1, ON_Interval(std::min(y0, y1), std::max(y0, y1)), true);
    c.m_clipping_plane.m_plane = plane;
    c.m_clipping_plane.m_plane_id = ON_CreateId();
    c.m_clipping_plane.m_bEnabled = true;
    for (const ON_UUID& id : viewports) c.m_clipping_plane.m_viewport_ids.AddUuid(id, true);
    return c;
}

bool isOnIn(const ON_ClippingPlaneSurface& c, const ON_UUID& viewport)
{
    return c.m_clipping_plane.m_bEnabled && c.m_clipping_plane.m_viewport_ids.FindUuid(viewport);
}

std::unique_ptr<ON_ClippingPlaneSurface> withViewport(const ON_ClippingPlaneSurface& c, const ON_UUID& viewport, bool on)
{
    auto out = std::make_unique<ON_ClippingPlaneSurface>(c);
    if (on) out->m_clipping_plane.m_viewport_ids.AddUuid(viewport, true);
    else out->m_clipping_plane.m_viewport_ids.RemoveUuid(viewport);
    out->m_clipping_plane.m_bEnabled = true;
    return out;
}

std::vector<ON_PlaneEquation> activeClippingPlanes(const Document& doc, const ON_UUID& viewport,
                                                   const std::vector<std::uint64_t>& moved, const ON_Xform& xf)
{
    std::vector<ON_PlaneEquation> out;
    for (const Object& o : doc.objects()) {
        const auto* c = o.geometry ? asClippingPlane(*o.geometry) : nullptr;
        if (!c || !doc.isVisible(o) || !isOnIn(*c, viewport)) continue;
        ON_Plane p = c->m_clipping_plane.m_plane;
        if (std::find(moved.begin(), moved.end(), o.id) != moved.end()) p.Transform(xf);
        ON_PlaneEquation e;
        if (!e.Create(p.origin, p.zaxis)) continue;
        out.push_back(e);
        if (int(out.size()) == kMaxClippingPlanes) break;
    }
    return out;
}

bool clippedAway(const std::vector<ON_PlaneEquation>& planes, const ON_3dPoint& p)
{
    // A point on the plane is kept, whatever the last digits say: a tilted plane's own frame and corners lie on it, and
    // were cut away or not by rounding (2026-12-27: they could not be snapped to).
    const double on = 1e-11 * (1 + p.MaximumCoordinate());
    for (const ON_PlaneEquation& e : planes)
        if (e.ValueAt(p) > on) return true;
    return false;
}

bool clipSegment(const std::vector<ON_PlaneEquation>& planes, ON_3dPoint& a, ON_3dPoint& b)
{
    for (const ON_PlaneEquation& e : planes) {
        const double va = e.ValueAt(a), vb = e.ValueAt(b);
        if (va > 0 && vb > 0) return false;
        if (va > 0) a = a + (b - a) * (va / (va - vb));
        else if (vb > 0) b = b + (a - b) * (vb / (vb - va));
    }
    return true;
}

std::vector<std::vector<ON_3dPoint>> clippingPlaneLines(const ON_ClippingPlaneSurface& c)
{
    std::vector<std::vector<ON_3dPoint>> out;
    const ON_Interval u = c.Domain(0), v = c.Domain(1);
    ON_3dPoint q[4] = {c.PointAt(u[0], v[0]), c.PointAt(u[1], v[0]), c.PointAt(u[1], v[1]), c.PointAt(u[0], v[1])};
    out.push_back({q[0], q[1], q[2], q[3], q[0]});
    // The arrow: from the middle along the normal, a third of the shorter side long, with a two-stroke head.
    const ON_Plane& pl = c.m_clipping_plane.m_plane;
    const ON_3dPoint mid = c.PointAt(u.Mid(), v.Mid());
    const double len = std::max(1e-6, std::min(q[0].DistanceTo(q[1]), q[0].DistanceTo(q[3])) / 3);
    const ON_3dPoint tip = mid + pl.zaxis * len;
    out.push_back({mid, tip});
    const double h = len * 0.25;
    out.push_back({tip - pl.zaxis * h + pl.xaxis * h * 0.5, tip, tip - pl.zaxis * h - pl.xaxis * h * 0.5});
    out.push_back({tip - pl.zaxis * h + pl.yaxis * h * 0.5, tip, tip - pl.zaxis * h - pl.yaxis * h * 0.5});
    return out;
}

std::vector<std::uint64_t> clippingPlanesIn(const Document& doc, const ON_UUID* viewport)
{
    std::vector<std::uint64_t> out;
    for (const Object& o : doc.objects()) {
        const auto* c = o.geometry ? asClippingPlane(*o.geometry) : nullptr;
        if (!c || !doc.isSelectable(o)) continue;
        if (viewport && !isOnIn(*c, *viewport)) continue;
        out.push_back(o.id);
    }
    return out;
}

}  // namespace dn

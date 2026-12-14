// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Grid and grid snap (docs/commands/grid_snap.md).
#include "core/GridSnap.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace dn {

namespace {

constexpr int kMaxLines = 5000;  // grid lines each way, at most

bool finitePositive(double v) { return std::isfinite(v) && v > 0; }

}  // namespace

GridSettings saneGrid(GridSettings g)
{
    const GridSettings d;
    if (!finitePositive(g.spacing)) g.spacing = d.spacing;
    if (!finitePositive(g.snapSpacing)) g.snapSpacing = g.spacing;
    if (g.majorEvery < 1) g.majorEvery = 1;
    if (!finitePositive(g.extents)) g.extents = d.extents;
    g.extents = std::clamp(g.extents, g.spacing, g.spacing * kMaxLines);
    return g;
}

void gridToView(const GridSettings& in, ON_3dmView& view)
{
    const GridSettings g = saneGrid(in);
    ON_3dmConstructionPlane& c = view.m_cplane;
    c.m_grid_spacing = g.spacing;
    c.m_snap_spacing = g.snapSpacing;
    c.m_grid_line_count = std::max(1, int(std::lround(g.extents / g.spacing)));
    c.m_grid_thick_frequency = g.majorEvery;
    view.m_bShowConstructionGrid = g.showGrid;
    view.m_bShowConstructionAxes = g.showAxes;
    view.m_bShowWorldAxes = g.showWorldAxes;
}

GridSettings gridFromView(const ON_3dmView& view)
{
    const ON_3dmConstructionPlane& c = view.m_cplane;
    GridSettings g;
    g.showGrid = view.m_bShowConstructionGrid;
    g.showAxes = view.m_bShowConstructionAxes;
    g.showWorldAxes = view.m_bShowWorldAxes;
    if (finitePositive(c.m_grid_spacing)) g.spacing = c.m_grid_spacing;
    g.snapSpacing = finitePositive(c.m_snap_spacing) ? c.m_snap_spacing : g.spacing;
    if (c.m_grid_thick_frequency >= 1) g.majorEvery = c.m_grid_thick_frequency;
    if (c.m_grid_line_count >= 1) g.extents = c.m_grid_line_count * g.spacing;
    return saneGrid(g);
}

std::vector<std::pair<double, bool>> gridLineOffsets(const GridSettings& in)
{
    const GridSettings g = saneGrid(in);
    std::vector<std::pair<double, bool>> out;
    const int n = std::min(kMaxLines, int(std::floor(g.extents / g.spacing + 1e-9)));
    out.reserve(size_t(2 * n));
    for (int i = -n; i <= n; ++i) {
        if (i == 0) continue;
        out.emplace_back(i * g.spacing, i % g.majorEvery == 0);
    }
    return out;
}

double stepped(double v, double step)
{
    if (!finitePositive(step) || !std::isfinite(v)) return v;
    return std::round(v / step) * step;
}

ON_3dPoint gridPoint(const ON_3dPoint& p, const ON_Plane& cplane, double step)
{
    if (!p.IsValid() || !finitePositive(step)) return p;
    const ON_3dVector d = p - cplane.origin;
    const double u = d * cplane.xaxis, v = d * cplane.yaxis, w = d * cplane.zaxis;
    return cplane.origin + stepped(u, step) * cplane.xaxis + stepped(v, step) * cplane.yaxis + w * cplane.zaxis;
}

ON_3dPoint orthoAnglePoint(const ON_3dPoint& base, const ON_3dPoint& p, const ON_Plane& cplane, double angleDegrees)
{
    if (!base.IsValid() || !p.IsValid()) return p;
    const ON_3dVector d = p - base;
    const double x = d * cplane.xaxis, y = d * cplane.yaxis;
    if (!(std::isfinite(angleDegrees) && angleDegrees > 1e-6) || std::abs(angleDegrees - 90) < 1e-9) {
        // The plain Ortho: along the plane's x or y, whichever is nearer.
        return std::abs(x) >= std::abs(y) ? base + x * cplane.xaxis : base + y * cplane.yaxis;
    }
    if (std::hypot(x, y) < 1e-300) return base;
    const double step = angleDegrees * ON_PI / 180.0;
    const double a = std::round(std::atan2(y, x) / step) * step;
    const ON_3dVector dir = std::cos(a) * cplane.xaxis + std::sin(a) * cplane.yaxis;
    return base + (x * std::cos(a) + y * std::sin(a)) * dir;
}

ON_3dPoint steppedAlong(const ON_3dPoint& base, const ON_3dPoint& p, double step)
{
    if (!base.IsValid() || !p.IsValid() || !finitePositive(step)) return p;
    ON_3dVector d = p - base;
    const double len = d.Length();
    if (len < 1e-300 || !d.Unitize()) return p;
    return base + stepped(len, step) * d;
}

ON_3dPoint steppedFrom(const ON_3dPoint& base, const ON_3dPoint& p, const ON_Plane& cplane, double step)
{
    if (!base.IsValid()) return p;
    ON_Plane at = cplane;
    at.SetOrigin(base);
    return gridPoint(p, at, step);
}

GumballDrag steppedGumballDrag(const GumballShape& g, GumballPart part, const ON_Plane& cplane, GumballDrag d, double step)
{
    if (!d.ok || !finitePositive(step)) return d;
    if (isMovePart(part) || isExtrudePart(part)) {
        const ON_3dVector axis = g.axis(gumballAxis(part));
        d.value = stepped(d.value, step);
        d.move = d.value * axis;
        d.xf = ON_Xform::TranslationTransformation(d.move);
        return d;
    }
    if (isPlanePart(part) || part == GumballPart::Center) {
        ON_3dVector u, v;
        if (part == GumballPart::Center) u = cplane.xaxis, v = cplane.yaxis;
        else {
            const int a = gumballAxis(part);
            u = g.axis((a + 1) % 3), v = g.axis((a + 2) % 3);
        }
        d.move = stepped(d.move * u, step) * u + stepped(d.move * v, step) * v;
        d.xf = ON_Xform::TranslationTransformation(d.move);
        d.value = d.move.Length();
        return d;
    }
    return d;
}

std::string gridSummary(const GridSettings& in)
{
    const GridSettings g = saneGrid(in);
    char buf[200];
    std::snprintf(buf, sizeof buf, "Grid %s, axes %s, world axes icon %s, spacing %.6g, thick every %d, extents %.6g, snap spacing %.6g",
                  g.showGrid ? "on" : "off", g.showAxes ? "on" : "off", g.showWorldAxes ? "on" : "off", g.spacing, g.majorEvery, g.extents, g.snapSpacing);
    return buf;
}

}  // namespace dn

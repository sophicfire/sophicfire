// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MoreDims.h"

#include <cmath>
#include <cstdio>

#include "core/Annotation.h"
#include "core/CurveMath.h"
#include "core/Measure.h"

namespace dn {

namespace {


// A dimension whose number was moved: it sits where it was put, in the dimension's plane.
void placeMovedText(const ON_Dimension& d, DimDrawing& out)
{
    if (d.UseDefaultTextPoint()) return;
    const ON_2dPoint tp = d.TextPoint();
    if (!tp.IsValid()) return;
    out.textCenter = d.Plane().PointAt(tp.x, tp.y);
    out.lineMiddle = out.textCenter;  // turned round to read, it stays where it was put
    out.textAlign = 0;
}

}  // namespace

// ---------------------------------------------------------------- rotated

std::unique_ptr<ON_DimLinear> makeRotatedDimension(const ON_Plane& cplane, double angle, const ON_3dPoint& p1In,
                                                   const ON_3dPoint& p2In, const ON_3dPoint& lineIn)
{
    const ON_3dPoint p1 = cplane.ClosestPointTo(p1In), p2 = cplane.ClosestPointTo(p2In), lp = cplane.ClosestPointTo(lineIn);
    ON_3dVector dir = std::cos(angle) * cplane.xaxis + std::sin(angle) * cplane.yaxis;
    dir.Unitize();
    if (std::abs((p2 - p1) * dir) <= ON_ZERO_TOLERANCE) return nullptr;
    std::unique_ptr<ON_DimLinear> d(
        ON_DimLinear::CreateRotated(p1, p2, ON_Line(lp, lp + dir), cplane.zaxis, defaultDimStyle().Id(), nullptr));
    if (!d || !d->IsValid()) return nullptr;
    return d;
}

// ---------------------------------------------------------------- ordinate

OrdinateAxis ordinateAxisFor(const ON_Plane& plane, const ON_3dPoint& point, const ON_3dPoint& leaderPoint)
{
    const ON_3dVector v = leaderPoint - point;
    return std::abs(v * plane.xaxis) >= std::abs(v * plane.yaxis) ? OrdinateAxis::X : OrdinateAxis::Y;
}

std::unique_ptr<ON_DimOrdinate> makeOrdinateDimension(const ON_Plane& cplane, const ON_3dPoint& base, const ON_3dPoint& point,
                                                      const ON_3dPoint& leaderPoint, OrdinateAxis axis)
{
    ON_Plane pl = cplane;
    pl.SetOrigin(cplane.ClosestPointTo(base));
    const ON_3dPoint p = pl.ClosestPointTo(point), l = pl.ClosestPointTo(leaderPoint);
    if (p.DistanceTo(l) <= ON_ZERO_TOLERANCE) return nullptr;
    if (axis == OrdinateAxis::Auto) axis = ordinateAxisFor(pl, p, l);
    auto d = std::make_unique<ON_DimOrdinate>();
    // Kinks of no length: the leader runs from the point straight across (X) or up (Y) to the leader point's level,
    // then on to it; pulled straight that is one line.
    if (!d->Create(defaultDimStyle().Id(), pl,
                   axis == OrdinateAxis::X ? ON_DimOrdinate::MeasuredDirection::Xaxis : ON_DimOrdinate::MeasuredDirection::Yaxis,
                   pl.origin, p, l, 0.0, 0.0))
        return nullptr;
    // Kept in the file: without it openNURBS (and so Rhino) would take the axis from the leader the other way round
    // (a leader pulled up shows X there).
    d->SetMeasuredDirection(axis == OrdinateAxis::X ? ON_DimOrdinate::MeasuredDirection::Xaxis : ON_DimOrdinate::MeasuredDirection::Yaxis);
    return d->IsValid() ? std::move(d) : nullptr;
}

DimDrawing ordinateDrawing(const ON_DimOrdinate& d, const ON_DimStyle& style, double scale)
{
    DimDrawing out;
    const ON_Plane& pl = d.Plane();
    out.textHeight = style.TextHeight() * scale;
    const double gap = style.ExtOffset() * scale;
    const ON_2dPoint def = d.DefPt(), ldr = d.LeaderPt();
    if (!def.IsValid() || !ldr.IsValid()) return out;
    const bool x = d.GetMeasuredDirection() == ON_DimOrdinate::MeasuredDirection::Xaxis;
    // The leader: from the point up (X) or across (Y) to the leader point's level, then on to it (the kinks openNURBS
    // works out for kink offsets of no length).
    const ON_2dPoint corner = x ? ON_2dPoint(def.x, ldr.y) : ON_2dPoint(ldr.x, def.y);
    std::vector<ON_2dPoint> path{def};
    if (corner.DistanceTo(def) > ON_ZERO_TOLERANCE && corner.DistanceTo(ldr) > ON_ZERO_TOLERANCE) path.push_back(corner);
    path.push_back(ldr);
    // Starts just off the point, like an extension line.
    ON_2dVector first = path[1] - path[0];
    const double firstLength = first.Length();
    if (firstLength > gap && first.Unitize()) path[0] = path[0] + first * gap;
    std::vector<ON_3dPoint> line;
    for (const auto& q : path) line.push_back(pl.PointAt(q.x, q.y));
    out.lines.push_back(line);
    out.text = formatDimensionLength(d.Measurement(), style);
    out.textWidth = roughTextWidth(out.text) * out.textHeight;
    out.textX = pl.xaxis;
    out.textY = pl.yaxis;
    out.keepAsWritten = true;
    // The number just past the leader's end, the way its last piece runs.
    ON_2dVector last = path.back() - path[path.size() - 2];
    last.Unitize();
    const ON_3dPoint end = line.back();
    const double g = style.TextGap() * scale;
    if (std::abs(last.x) >= std::abs(last.y)) {
        const double s = last.x >= 0 ? 1 : -1;
        out.textAlign = s > 0 ? -1 : 1;
        out.textCenter = end + pl.xaxis * (s * g);
    } else {
        const double s = last.y >= 0 ? 1 : -1;
        out.textCenter = end + pl.yaxis * (s * (g + out.textHeight / 2));
    }
    out.lineMiddle = out.textCenter;
    placeMovedText(d, out);
    return out;
}

// ---------------------------------------------------------------- centre mark

std::unique_ptr<ON_Centermark> makeCentermark(const ON_Circle& circle, bool extend)
{
    if (!circle.IsValid()) return nullptr;
    auto d = std::make_unique<ON_Centermark>();
    if (!d->Create(defaultDimStyle().Id(), ON_Plane(circle.Center(), circle.plane.xaxis, circle.plane.yaxis), circle.Center(),
                   circle.Radius()))
        return nullptr;
    d->SetCenterMarkStyle(&defaultDimStyle(),
                          extend ? ON_DimStyle::centermark_style::MarkAndLines : ON_DimStyle::centermark_style::Mark);
    return d->IsValid() ? std::move(d) : nullptr;
}

DimDrawing centermarkDrawing(const ON_Centermark& d, const ON_DimStyle& style, double scale)
{
    DimDrawing out;
    out.textHeight = style.TextHeight() * scale;
    const ON_Plane& pl = d.Plane();
    ON_DimStyle::centermark_style kind = d.CenterMarkStyle(&style);
    if (kind == ON_DimStyle::centermark_style::None) kind = ON_DimStyle::centermark_style::Mark;  // a mark is never empty
    ON_Line lines[6];
    bool isLine[6] = {};
    ON_Dimension::GetCentermarkDisplay(pl, d.CenterPoint(), d.CenterMarkSize(&style) * scale, d.Radius(), kind, lines, isLine, 6);
    for (int i = 0; i < 6; ++i)
        if (isLine[i]) out.lines.push_back({lines[i].from, lines[i].to});
    out.textCenter = out.lineMiddle = pl.PointAt(d.CenterPoint().x, d.CenterPoint().y);
    out.textX = pl.xaxis;
    out.textY = pl.yaxis;
    return out;
}

// ---------------------------------------------------------------- curve length, area

std::string curveLengthText(const ON_Curve& c, const ON_DimStyle& style)
{
    return formatDimensionLength(arcLength(c, c.Domain().Min(), c.Domain().Max()), style);
}

std::unique_ptr<ON_Leader> makeCurveLengthDimension(const ON_Curve& c, const ON_Plane& cplane, const ON_3dPoint& location,
                                                    const std::string& text)
{
    if (!(arcLength(c, c.Domain().Min(), c.Domain().Max()) > ON_ZERO_TOLERANCE)) return nullptr;
    ON_Plane pl = cplane;
    ON_Plane own;
    if (!c.IsLinear(1e-9) && c.IsPlanar(&own, 1e-6)) {
        if (own.zaxis * cplane.zaxis < 0) own.Flip();
        pl = own;
    }
    // Which side, and how far: the location's distance from the curve across it (in the plane).
    const double t = closestParameter(c, location);
    const ON_3dPoint near = c.PointAt(t);
    auto across = [&](double s) {
        ON_3dVector n = ON_CrossProduct(pl.zaxis, c.TangentAt(s));
        n.Unitize();
        return n;
    };
    double offset = (location - near) * across(t);
    if (std::abs(offset) <= ON_ZERO_TOLERANCE) offset = 0;
    // Points beside the curve: its ends and, for a bent curve, enough between to follow it.
    const int n = c.IsLinear(1e-9) ? 1 : 48;
    std::vector<ON_3dPoint> pts;
    const ON_Interval dom = c.Domain();
    for (int i = 0; i <= n; ++i) {
        const double s = dom.ParameterAt(double(i) / n);
        pts.push_back(c.PointAt(s) + offset * across(s));
    }
    return makeLeader(pts, pl, text);
}

std::unique_ptr<ON_Leader> makeAreaDimension(const ON_3dPoint& target, const ON_3dPoint& textPoint, const ON_Plane& cplane,
                                             const std::string& text)
{
    ON_Plane pl = cplane;
    pl.SetOrigin(target);
    pl.UpdateEquation();
    return makeLeader({target, textPoint}, pl, text);
}

std::optional<double> areaOf(const ON_Geometry& g, double tolerance)
{
    if (const auto* c = ON_Curve::Cast(&g)) {
        Measured m;
        if (!enclosedArea(*c, tolerance, m)) return std::nullopt;
        return m.value;
    }
    if (const auto* b = ON_Brep::Cast(&g)) return brepArea(*b).value;
    if (const auto* m = ON_Mesh::Cast(&g)) return meshArea(*m);
    return std::nullopt;
}

// ---------------------------------------------------------------- text position

bool moveDimensionText(ON_Dimension& d, const ON_3dPoint& at)
{
    ON_2dPoint q;
    if (!d.Plane().ClosestPointTo(at, &q.x, &q.y)) return false;
    d.Set2dTextPoint(q);
    return true;
}

bool dimensionTextMoved(const ON_Geometry& g)
{
    const auto* d = ON_Dimension::Cast(&g);
    return d && !ON_Centermark::Cast(&g) && !d->UseDefaultTextPoint();
}

std::unique_ptr<ON_Geometry> recenteredDimension(const ON_Geometry& g)
{
    if (!dimensionTextMoved(g)) return nullptr;
    std::unique_ptr<ON_Geometry> copy(g.Duplicate());
    auto* d = ON_Dimension::Cast(copy.get());
    if (!d) return nullptr;
    d->SetUseDefaultTextPoint(true);
    return copy;
}

}  // namespace dn

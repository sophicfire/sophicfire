// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Dimension.h"

#include <cmath>
#include <cstdio>

#include "core/Annotation.h"
#include "core/CurveMath.h"
#include "core/MoreDims.h"

namespace dn {

const ON_DimStyle& defaultDimStyle()
{
    static const ON_DimStyle style = [] {
        ON_DimStyle s(ON_DimStyle::DefaultMillimeterSmall);
        s.SetName(L"DNURBS");
        s.SetId(ON_UuidFromString("6d1c2f0a-3b7e-4c51-9a2d-5e8f0b4c7d31"));
        s.SetIndex(-1);
        s.SetTextHeight(2.5);
        s.SetArrowSize(2.5);
        s.SetLengthResolution(2);
        s.SetAngleResolution(2);
        s.SetExtExtension(1.25);
        s.SetExtOffset(0.75);
        s.SetTextGap(0.6);
        s.SetDimScale(1.0);
        s.SetTextVerticalAlignment(ON::TextVerticalAlignment::Bottom);  // Text: its point at the lower left corner
        s.SetLeaderHasLanding(true);                                     // Leader: a short level line before the text
        s.SetLeaderLandingLength(2.5);
        s.SetCenterMark(1.25);  // Centermark: the cross reaches this far each way from the centre  // sizes are model units as they are (the style this starts from scales them by 10)
        return s;
    }();
    return style;
}

std::vector<std::shared_ptr<const ON_DimStyle>> standardAnnotationStyles()
{
    std::vector<std::shared_ptr<const ON_DimStyle>> out;
    auto own = std::make_shared<ON_DimStyle>(defaultDimStyle());
    own->SetName(L"Millimeters Decimal");
    out.push_back(own);
    auto whole = std::make_shared<ON_DimStyle>(defaultDimStyle());
    whole->SetName(L"Millimeters Whole");
    whole->SetId(ON_UuidFromString("6d1c2f0a-3b7e-4c51-9a2d-5e8f0b4c7d32"));
    whole->SetLengthResolution(0);
    whole->SetAngleResolution(0);
    out.push_back(whole);
    auto inch = std::make_shared<ON_DimStyle>(defaultDimStyle());
    inch->SetName(L"Inches Fractional");
    inch->SetId(ON_UuidFromString("6d1c2f0a-3b7e-4c51-9a2d-5e8f0b4c7d33"));
    inch->SetDimensionLengthDisplay(ON_DimStyle::LengthDisplay::InchesFractional);
    inch->SetLengthResolution(4);  // to a sixteenth
    out.push_back(inch);
    return out;
}

namespace {
ON::LengthUnitSystem g_modelUnits = ON::LengthUnitSystem::Millimeters;
}  // namespace

void setDimensionModelUnits(ON::LengthUnitSystem units) { g_modelUnits = units; }

std::string formatDimensionLength(double length, const ON_DimStyle& style)
{
    const ON_DimStyle::LengthDisplay display = style.DimensionLengthDisplay();
    double v = length * (style.LengthFactor() > 0 ? style.LengthFactor() : 1.0);
    const ON::LengthUnitSystem shown = ON_DimStyle::LengthUnitSystemFromLengthDisplay(display);
    if (display != ON_DimStyle::LengthDisplay::ModelUnits && shown != ON::LengthUnitSystem::None && shown != ON::LengthUnitSystem::Unset)
        v *= ON::UnitScale(g_modelUnits, shown);
    ON_wString text;
    if (display == ON_DimStyle::LengthDisplay::ModelUnits || display == ON_DimStyle::LengthDisplay::Millmeters ||
        display == ON_DimStyle::LengthDisplay::Centimeters || display == ON_DimStyle::LengthDisplay::Meters ||
        display == ON_DimStyle::LengthDisplay::Kilometers || display == ON_DimStyle::LengthDisplay::InchesDecimal ||
        display == ON_DimStyle::LengthDisplay::FeetDecimal || display == ON_DimStyle::LengthDisplay::Miles) {
        // Decimal: the places asked for, rounded as the style says, zeros taken off as it says.
        const int places = std::max(0, std::min(8, style.LengthResolution()));
        double r = v;
        if (style.RoundOff() > 0) r = std::round(v / style.RoundOff()) * style.RoundOff();
        char buf[64];
        std::snprintf(buf, sizeof buf, "%.*f", places, r);
        text = ON_wString(buf);
        ON_NumberFormatter::SuppressZeros(text, style.ZeroSuppress());
    } else if (!ON_NumberFormatter::FormatLength(v, display, style.RoundOff(), style.LengthResolution(), style.ZeroSuppress(), false, text)) {
        char buf[64];
        std::snprintf(buf, sizeof buf, "%.2f", v);
        text = ON_wString(buf);
    }
    const ON_String utf8(style.Prefix() + text + style.Suffix());
    return std::string(static_cast<const char*>(utf8));
}

namespace {

// A dimension whose number was moved (DimRecenterText puts it back): it sits where it was put, in its plane.
void placeMovedText(const ON_Dimension& d, DimDrawing& out)
{
    if (d.UseDefaultTextPoint()) return;
    const ON_2dPoint tp = d.TextPoint();
    if (!tp.IsValid()) return;
    out.textCenter = d.Plane().PointAt(tp.x, tp.y);
    out.lineMiddle = out.textCenter;  // turned round to read, it stays where it was put
}

}  // namespace

DimKind autoDirection(const ON_Plane& cplane, const ON_3dPoint& p1, const ON_3dPoint& p2, const ON_3dPoint& linePoint)
{
    double x1, y1, x2, y2, lx, ly;
    cplane.ClosestPointTo(p1, &x1, &y1);
    cplane.ClosestPointTo(p2, &x2, &y2);
    cplane.ClosestPointTo(linePoint, &lx, &ly);
    // How far the line point lies outside the two points' span in each direction: pulled up or down past them gives a
    // horizontal dimension, left or right a vertical one.
    auto outside = [](double v, double a, double b) {
        const double lo = std::min(a, b), hi = std::max(a, b);
        return v < lo ? lo - v : v > hi ? v - hi : 0.0;
    };
    // Points level with each other (or one straight above the other) have one length only, whichever way it is pulled.
    const double across = std::abs(x2 - x1), rise = std::abs(y2 - y1);
    if (rise <= 1e-9 * across) return DimKind::Horizontal;
    if (across <= 1e-9 * rise) return DimKind::Vertical;
    const double ox = outside(lx, x1, x2), oy = outside(ly, y1, y2);
    if (ox == 0 && oy == 0) return std::abs(x2 - x1) >= std::abs(y2 - y1) ? DimKind::Horizontal : DimKind::Vertical;
    return oy >= ox ? DimKind::Horizontal : DimKind::Vertical;
}

bool isHeight(const ON_Plane& cplane, const ON_3dPoint& p1, const ON_3dPoint& p2)
{
    const ON_3dVector v = p2 - p1;
    const double up = std::abs(v * cplane.zaxis);
    const double across = (v - (v * cplane.zaxis) * cplane.zaxis).Length();
    return up > ON_ZERO_TOLERANCE && up > across;
}

ON_3dVector heightSide(const ON_Plane& cplane, const ON_3dPoint& p1, const ON_3dPoint& p2, const ON_3dPoint& linePoint)
{
    ON_3dVector axis = p2 - p1;
    axis.Unitize();
    ON_3dVector off = linePoint - p1;
    off -= (off * axis) * axis;
    // The construction plane's axis (either way) nearest the line point's direction from the points, squared to them.
    ON_3dVector best = ON_3dVector::UnsetVector;
    double bestDot = -2;
    for (const ON_3dVector& a : {cplane.xaxis, -cplane.xaxis, cplane.yaxis, -cplane.yaxis}) {
        ON_3dVector v = a - (a * axis) * axis;
        if (!v.Unitize()) continue;
        const double d = off.Length() > ON_ZERO_TOLERANCE ? v * off / off.Length() : (a == -cplane.xaxis ? 1.0 : 0.0);
        if (d > bestDot) bestDot = d, best = v;
    }
    return best;
}

std::unique_ptr<ON_DimLinear> makeLinearDimension(DimKind kind, const ON_Plane& cplane, const ON_3dPoint& p1In,
                                                  const ON_3dPoint& p2In, const ON_3dPoint& lineIn)
{
    // Points one above the other (a height, picked in a Perspective view): the dimension stands upright in the plane
    // through them, on the side of the line point, and measures the true distance between them.
    if ((kind == DimKind::Auto || kind == DimKind::Aligned) && isHeight(cplane, p1In, p2In)) {
        ON_3dVector axis = p2In - p1In;
        axis.Unitize();
        ON_3dVector side = heightSide(cplane, p1In, p2In, lineIn);
        const ON_3dVector normal = ON_CrossProduct(axis, side);
        // The line point taken into that plane (its height along the axis does not matter).
        const double offset = (lineIn - p1In) * side;
        const ON_3dPoint lp = p1In + (offset == 0 ? 1.0 : offset) * side + ((p2In - p1In) * axis / 2) * axis;
        std::unique_ptr<ON_DimLinear> d(ON_DimLinear::CreateAligned(p1In, p2In, lp, normal, defaultDimStyle().Id(), nullptr));
        if (!d || !d->IsValid()) return nullptr;
        return d;
    }
    const ON_3dPoint p1 = cplane.ClosestPointTo(p1In), p2 = cplane.ClosestPointTo(p2In), lp = cplane.ClosestPointTo(lineIn);
    if (kind == DimKind::Auto) kind = autoDirection(cplane, p1, p2, lp);
    const ON_UUID style = defaultDimStyle().Id();
    std::unique_ptr<ON_DimLinear> d;
    if (kind == DimKind::Aligned) {
        if (p1.DistanceTo(p2) <= ON_ZERO_TOLERANCE) return nullptr;
        d.reset(ON_DimLinear::CreateAligned(p1, p2, lp, cplane.zaxis, style, nullptr));
    } else {
        const ON_3dVector dir = kind == DimKind::Horizontal ? cplane.xaxis : cplane.yaxis;
        if (std::abs((p2 - p1) * dir) <= ON_ZERO_TOLERANCE) return nullptr;
        d.reset(ON_DimLinear::CreateRotated(p1, p2, ON_Line(lp, lp + dir), cplane.zaxis, style, nullptr));
    }
    if (!d || !d->IsValid()) return nullptr;
    return d;
}

std::string dimensionText(const ON_DimLinear& d, const ON_DimStyle& style)
{
    return formatDimensionLength(d.Measurement(), style);  // docs/commands/annotation_styles.md
}

DimDrawing dimensionDrawing(const ON_DimLinear& d, const ON_DimStyle& style, bool modelSpaceScaling)
{
    DimDrawing out;
    const ON_Plane& pl = d.Plane();
    const double scale = modelSpaceScaling && style.DimScale() > 0 ? style.DimScale() : 1;
    const double arrow = style.ArrowSize() * scale, ext = style.ExtExtension() * scale, gap = style.ExtOffset() * scale;
    out.textHeight = style.TextHeight() * scale;
    const ON_2dPoint p1 = d.DefPoint1(), p2 = d.DefPoint2(), lp = d.DimlinePoint();
    auto at = [&](double x, double y) { return pl.PointAt(x, y); };
    // Extension lines: from just off each point to a little past the dimension line.
    auto extension = [&](const ON_2dPoint& p) {
        const double side = lp.y >= p.y ? 1 : -1;
        const double from = std::abs(lp.y - p.y) > gap ? p.y + side * gap : p.y;
        out.lines.push_back({at(p.x, from), at(p.x, lp.y + side * ext)});
    };
    extension(p1);
    extension(p2);
    const double xa = std::min(p1.x, p2.x), xb = std::max(p1.x, p2.x);
    out.lines.push_back({at(xa, lp.y), at(xb, lp.y)});
    // Arrows at both ends, pointing out to the extension lines.
    const double w = arrow / 6;
    out.arrows.push_back({at(xa, lp.y), at(xa + arrow, lp.y + w), at(xa + arrow, lp.y - w)});
    out.arrows.push_back({at(xb, lp.y), at(xb - arrow, lp.y + w), at(xb - arrow, lp.y - w)});
    // The number above the middle of the line.
    out.text = dimensionText(d, style);
    out.textX = pl.xaxis;
    out.textY = pl.yaxis;
    out.lineMiddle = at((xa + xb) / 2, lp.y);
    out.textCenter = at((xa + xb) / 2, lp.y + style.TextGap() * scale + out.textHeight / 2);
    out.textWidth = roughTextWidth(out.text) * out.textHeight;
    placeMovedText(d, out);
    return out;
}

// ---- radius, diameter and angle

bool isShownDimension(const ON_Geometry& g)
{
    return ON_DimLinear::Cast(&g) || ON_DimRadial::Cast(&g) || ON_DimAngular::Cast(&g) || ON_DimOrdinate::Cast(&g) ||
           ON_Centermark::Cast(&g) || ON_Text::Cast(&g) || ON_Leader::Cast(&g);
}

namespace {


std::array<ON_3dPoint, 3> arrowAt(const ON_3dPoint& tip, ON_3dVector towards, const ON_3dVector& across, double size)
{
    towards.Unitize();
    const ON_3dPoint base = tip - towards * size;
    return {tip, base + across * (size / 6), base - across * (size / 6)};
}

DimDrawing radialDrawing(const ON_DimRadial& d, const ON_DimStyle& style, double scale)
{
    DimDrawing out;
    const ON_Plane& pl = d.Plane();
    const double arrow = style.ArrowSize() * scale;
    out.textHeight = style.TextHeight() * scale;
    const ON_3dPoint c = pl.PointAt(d.CenterPoint().x, d.CenterPoint().y);
    const ON_3dPoint r = pl.PointAt(d.RadiusPoint().x, d.RadiusPoint().y);
    const ON_3dPoint lp = pl.PointAt(d.DimlinePoint().x, d.DimlinePoint().y);
    ON_3dVector out1 = r - c;  // from the centre out through the radius point
    const double radius = out1.Length();
    if (!out1.Unitize()) return out;
    const ON_3dVector across = ON_CrossProduct(pl.zaxis, out1);
    const bool diameter = d.Type() == ON::AnnotationType::Diameter;
    // The leader runs from the arrow on the circle to the dimension's own line point (as stored: one made elsewhere
    // need not lie on the radius line); a line point inside the circle draws it from the centre (radius) or across.
    const bool outside = lp.DistanceTo(c) > radius;
    const ON_3dPoint far = lp;
    ON_3dVector toArrow = r - lp;
    if (!toArrow.Unitize()) toArrow = -out1;
    if (diameter) {
        const ON_3dPoint other = c - out1 * radius;
        out.lines.push_back({other, r});
        if (outside) out.lines.push_back({r, lp});
        out.arrows.push_back(arrowAt(r, outside ? toArrow : out1, across, arrow));
        out.arrows.push_back(arrowAt(other, -out1, across, arrow));
    } else {
        out.lines.push_back({outside ? r : c, outside ? lp : r});
        out.arrows.push_back(arrowAt(r, outside ? toArrow : out1, across, arrow));
    }
    out.text = std::string(diameter ? "\xE2\x8C\x80" : "R") + formatDimensionLength(d.Measurement(), style);
    out.textWidth = roughTextWidth(out.text) * out.textHeight;
    // A short level landing at the leader's end, towards the side it points, and the number just past it, read along
    // the plane's x (as drawings do).
    const double sx = (lp - c) * pl.xaxis >= 0 ? 1 : -1;
    const ON_3dPoint landingEnd = far + pl.xaxis * (sx * arrow);
    out.lines.push_back({far, landingEnd});
    out.textX = pl.xaxis;
    out.textY = pl.yaxis;
    out.textCenter = landingEnd + pl.xaxis * (sx * (style.TextGap() * scale + out.textWidth / 2));
    out.lineMiddle = out.textCenter;  // turned round it stays where it is
    placeMovedText(d, out);
    return out;
}

DimDrawing angularDrawing(const ON_DimAngular& d, const ON_DimStyle& style, double scale)
{
    DimDrawing out;
    const ON_Plane& pl = d.Plane();
    const double arrow = style.ArrowSize() * scale, ext = style.ExtExtension() * scale, gap = style.ExtOffset() * scale;
    out.textHeight = style.TextHeight() * scale;
    double a0 = 0, a1 = 0, am = 0;
    if (!d.GetAngles(&a0, &a1, &am)) return out;
    // The arc runs counter-clockwise from a0 to a1, through am: an angle over 180 (or one that crosses angle 0)
    // can come back with a1 below a0, and must go the long way round, not the short way back.
    while (a1 < a0) a1 += 2 * ON_PI;
    while (a1 - a0 > 2 * ON_PI) a1 -= 2 * ON_PI;
    const double rad = d.Radius();
    const ON_3dPoint c = pl.PointAt(d.CenterPoint().x, d.CenterPoint().y);
    auto onArc = [&](double a, double r) { return c + r * (std::cos(a) * pl.xaxis + std::sin(a) * pl.yaxis); };
    std::vector<ON_3dPoint> arc;
    const int n = std::max(8, int(std::ceil(std::abs(a1 - a0) / (ON_PI / 90))));
    for (int i = 0; i <= n; ++i) arc.push_back(onArc(a0 + (a1 - a0) * i / n, rad));
    out.lines.push_back(arc);
    // Extension lines from each side's point out to a little past the arc.
    for (const auto& [def, a] : {std::pair{d.DefPoint1(), a0}, std::pair{d.DefPoint2(), a1}}) {
        const ON_3dPoint dp = pl.PointAt(def.x, def.y);
        const double from = (dp - c).Length();
        if (std::abs(from - rad) > gap) {
            const double s = rad > from ? 1 : -1;
            out.lines.push_back({onArc(a, from + s * gap), onArc(a, rad + s * ext)});
        }
    }
    // Arrows at both ends, along the arc, pointing out of it.
    auto tangent = [&](double a) { return -std::sin(a) * pl.xaxis + std::cos(a) * pl.yaxis; };
    auto radial = [&](double a) { return std::cos(a) * pl.xaxis + std::sin(a) * pl.yaxis; };
    out.arrows.push_back(arrowAt(onArc(a0, rad), -tangent(a0), radial(a0), arrow));
    out.arrows.push_back(arrowAt(onArc(a1, rad), tangent(a1), radial(a1), arrow));
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f\xC2\xB0", std::max(0, std::min(8, style.AngleResolution())), d.Measurement() * 180 / ON_PI);
    out.text = buf;
    out.textWidth = roughTextWidth(out.text) * out.textHeight;
    // Outside the arc at its middle, reading along it.
    out.textX = -tangent(am);
    out.textY = radial(am);
    out.lineMiddle = onArc(am, rad);
    out.textCenter = onArc(am, rad + style.TextGap() * scale + out.textHeight / 2);
    placeMovedText(d, out);
    return out;
}

ON_Plane planeOf(const ON_Circle& c) { return c.plane; }

}  // namespace

DimDrawing anyDimensionDrawing(const ON_Geometry& g, const ON_DimStyle& style, bool modelSpaceScaling)
{
    const double scale = modelSpaceScaling && style.DimScale() > 0 ? style.DimScale() : 1;
    DimDrawing out;
    if (const auto* d = ON_DimLinear::Cast(&g)) out = dimensionDrawing(*d, style, modelSpaceScaling);
    else if (const auto* d = ON_DimRadial::Cast(&g)) out = radialDrawing(*d, style, scale);
    else if (const auto* d = ON_DimAngular::Cast(&g)) out = angularDrawing(*d, style, scale);
    else if (const auto* d = ON_DimOrdinate::Cast(&g)) out = ordinateDrawing(*d, style, scale);
    else if (const auto* d = ON_Centermark::Cast(&g)) out = centermarkDrawing(*d, style, scale);
    else if (const auto* t = ON_Text::Cast(&g)) out = textDrawing(*t, style, scale);
    else if (const auto* l = ON_Leader::Cast(&g)) out = leaderDrawing(*l, style, scale);
    else return {};
    // docs/commands/annotation_styles.md: the style's arrowheads (a leader's own kind; a dimension's first and second)
    // and its font.
    const bool leader = ON_Leader::Cast(&g) != nullptr;
    for (size_t i = 0; i < out.arrows.size(); ++i)
        out.arrowKinds.push_back(int(leader ? style.LeaderArrowType() : i == 0 ? style.ArrowType1() : style.ArrowType2()));
    const ON_String family(style.Font().FamilyName());
    out.fontFamily = static_cast<const char*>(family);
    return out;
}

bool circleAt(const ON_Curve& c, const ON_3dPoint& at, ON_Circle& circle)
{
    ON_Arc arc;
    if (c.IsArc(nullptr, &arc, 1e-9)) {
        circle = ON_Circle(arc.plane, arc.radius);
        return true;
    }
    const double t = closestParameter(c, at);
    ON_3dPoint p;
    ON_3dVector d1, d2;
    if (!c.Ev2Der(t, p, d1, d2)) return false;
    ON_3dVector tangent, curvature;
    if (!ON_EvCurvature(d1, d2, tangent, curvature)) return false;
    const double k = curvature.Length();
    if (!(k > 1e-9)) return false;
    const ON_3dPoint centre = p + curvature / (k * k);
    ON_3dVector normal = ON_CrossProduct(tangent, curvature);
    if (!normal.Unitize()) return false;
    circle = ON_Circle(ON_Plane(centre, normal), 1 / k);
    return circle.IsValid();
}

std::unique_ptr<ON_DimRadial> makeRadialDimension(bool diameter, const ON_Circle& circle, const ON_3dPoint& linePoint)
{
    const ON_Plane pl = planeOf(circle);
    ON_3dPoint lp = pl.ClosestPointTo(linePoint);
    ON_3dVector dir = lp - pl.origin;
    if (!dir.Unitize()) dir = pl.xaxis, lp = pl.origin + 1.5 * circle.radius * dir;
    const ON_3dPoint r = pl.origin + circle.radius * dir;
    auto d = std::make_unique<ON_DimRadial>();
    if (!d->Create(diameter ? ON::AnnotationType::Diameter : ON::AnnotationType::Radius, defaultDimStyle().Id(),
                   ON_Plane(pl.origin, pl.zaxis), pl.origin, r, lp))
        return nullptr;
    return d->IsValid() ? std::move(d) : nullptr;
}

namespace {

// Two lines through a vertex make four angles round it. Find the one the arc point is in: write the point's
// direction as x a + y b and turn each side to the sign of its share.
std::pair<ON_3dVector, ON_3dVector> sidesTowards(const ON_3dPoint& vertex, const ON_3dVector& a, const ON_3dVector& b,
                                                 const ON_3dPoint& arcPoint)
{
    ON_3dVector n = ON_CrossProduct(a, b);
    n.Unitize();
    ON_3dVector w = arcPoint - vertex;
    w = w - (w * n) * n;
    const double ab = a * b, wa = w * a, wb = w * b, det = 1 - ab * ab;
    const double x = (wa - ab * wb) / det, y = (wb - ab * wa) / det;
    return {x < 0 ? -a : a, y < 0 ? -b : b};
}

}  // namespace

std::unique_ptr<ON_DimAngular> makeAngleDimension(const ON_Line& l1, const ON_3dPoint& on1, const ON_Line& l2, const ON_3dPoint& on2,
                                                  const ON_3dPoint& arcPoint)
{
    ON_3dVector a = l1.Direction(), b = l2.Direction();
    if (!a.Unitize() || !b.Unitize() || ON_CrossProduct(a, b).Length() < 1e-9) return nullptr;  // parallel
    // Where the two (endless) lines cross; lines that do not meet use the middle of their closest points.
    double t1 = 0, t2 = 0;
    if (!ON_Intersect(l1, l2, &t1, &t2)) return nullptr;
    const ON_3dPoint vertex = 0.5 * (l1.PointAt(t1) + l2.PointAt(t2));
    // Two segments that both start at the vertex (a polyline's corner, two lines drawn from one point) are
    // the angle's own sides: leave them to the from-points rule, where the side behind both is the angle over
    // 180. Lines that cross at the vertex have no "behind": there the four angles round it are all at most 180.
    auto rayFrom = [&](const ON_Line& l, ON_3dPoint& tip) {
        const double near = 1e-6 * std::max(l.Length(), 1.0);
        if (l.from.DistanceTo(vertex) <= near) return tip = l.to, true;
        if (l.to.DistanceTo(vertex) <= near) return tip = l.from, true;
        return false;
    };
    ON_3dPoint tip1, tip2;
    if (rayFrom(l1, tip1) && rayFrom(l2, tip2)) return makePointsAngleDimension(vertex, tip1, tip2, arcPoint);
    const auto [r1, r2] = sidesTowards(vertex, a, b, arcPoint);
    // Each side's point: the picked point when it is on that side of the vertex, otherwise the line's farthest
    // reach that way, or (when the line does not go that way at all) just off the vertex.
    const double rad = std::max(arcPoint.DistanceTo(vertex), 1e-6);
    auto sidePoint = [&](const ON_Line& l, const ON_3dPoint& on, const ON_3dVector& r) {
        double s = (on - vertex) * r;
        if (s <= 1e-9) s = std::max((l.from - vertex) * r, (l.to - vertex) * r);
        if (s <= 1e-9) s = 1e-3 * rad;
        return vertex + s * r;
    };
    return makePointsAngleDimension(vertex, sidePoint(l1, on1, r1), sidePoint(l2, on2, r2), arcPoint);
}

std::unique_ptr<ON_DimAngular> makeArcAngleDimension(const ON_Arc& arc, const ON_3dPoint& arcPoint)
{
    double offset = 0;
    if (arcPoint.IsValid()) offset = arc.plane.ClosestPointTo(arcPoint).DistanceTo(arc.Center()) - arc.Radius();
    auto d = std::make_unique<ON_DimAngular>();
    if (!d->Create(&defaultDimStyle(), arc, offset)) return nullptr;
    d->SetDimensionStyleId(defaultDimStyle().Id());
    return d->IsValid() ? std::move(d) : nullptr;
}

std::unique_ptr<ON_DimAngular> makePointsAngleDimension(const ON_3dPoint& vertex, const ON_3dPoint& p1, const ON_3dPoint& p2,
                                                        const ON_3dPoint& arcPoint)
{
    ON_3dVector a = p1 - vertex, b = p2 - vertex;
    ON_3dVector n = ON_CrossProduct(a, b);
    if (!a.Unitize() || !b.Unitize() || !n.Unitize() || ON_CrossProduct(a, b).Length() < 1e-9) return nullptr;
    // The point between the two sides: their angle. Beside one side, past the other: that other side turned
    // round, starting just off the vertex (the angle that makes 180 with theirs). Behind both: the angle over
    // 180, the long way round from one side to the other.
    ON_3dPoint q1 = p1, q2 = p2;
    const auto [r1, r2] = sidesTowards(vertex, a, b, arcPoint);
    const double small = 1e-3 * std::max(arcPoint.DistanceTo(vertex), 1e-3);
    const bool flip1 = r1 * a < 0, flip2 = r2 * b < 0;
    if (flip1 && flip2) {
        const ON_Plane pl(vertex, a, ON_CrossProduct(n, a));
        auto d = std::make_unique<ON_DimAngular>();
        if (!d->Create(defaultDimStyle().Id(), pl, pl.xaxis, vertex, p1, p2, pl.ClosestPointTo(arcPoint))) return nullptr;
        return d->IsValid() ? std::move(d) : nullptr;
    }
    if (flip1) a = r1, q1 = vertex + small * r1;
    if (flip2) b = r2, q2 = vertex + small * r2;
    n = ON_CrossProduct(a, b);
    n.Unitize();
    const ON_Plane pl(vertex, a, ON_CrossProduct(n, a));
    auto d = std::make_unique<ON_DimAngular>();
    if (!d->Create(defaultDimStyle().Id(), pl, pl.xaxis, vertex, q1, q2, pl.ClosestPointTo(arcPoint))) return nullptr;
    return d->IsValid() ? std::move(d) : nullptr;
}

}  // namespace dn

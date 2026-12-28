// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/DimPoints.h"

#include <algorithm>
#include <cmath>
#include <optional>

#include "core/Dimension.h"
#include "core/MoreDims.h"

namespace dn {

namespace {

thread_local std::function<const ON_DimStyle*(const ON_Annotation&)> tStyleOf;

ON_3dPoint numberAt(const ON_Annotation& a)
{
    const ON_DimStyle* s = tStyleOf ? tStyleOf(a) : nullptr;
    return anyDimensionDrawing(a, s ? *s : defaultDimStyle()).textCenter;
}

ON_3dPoint in(const ON_Plane& pl, const ON_2dPoint& p) { return pl.PointAt(p.x, p.y); }

// `from` with the plane and points of `made`: its style (with changes of its own), its words and what is kept with it stay.
std::unique_ptr<ON_Geometry> carried(const ON_DimLinear& from, const ON_DimLinear& made)
{
    auto out = std::make_unique<ON_DimLinear>(from);
    out->SetPlane(made.Plane());
    out->Set2dDefPoint2(made.DefPoint2());
    out->Set2dDimlinePoint(made.DimlinePoint());
    out->ClearText();
    return out;
}

std::unique_ptr<ON_Geometry> carried(const ON_DimRadial& from, const ON_DimRadial& made)
{
    auto out = std::make_unique<ON_DimRadial>(from);
    out->SetPlane(made.Plane());
    out->Set2dRadiusPoint(made.RadiusPoint());
    out->Set2dDimlinePoint(made.DimlinePoint());
    out->ClearText();
    return out;
}

std::unique_ptr<ON_Geometry> carried(const ON_DimAngular& from, const ON_DimAngular& made)
{
    auto out = std::make_unique<ON_DimAngular>(from);
    const ON_Plane& pl = made.Plane();
    if (!out->AdjustFromPoints(pl, pl.origin, in(pl, made.DefPoint1()), in(pl, made.DefPoint2()), in(pl, made.DimlinePoint()))) return nullptr;
    return out;
}

std::unique_ptr<ON_Geometry> carried(const ON_DimOrdinate& from, const ON_2dPoint& point, const ON_2dPoint& leader)
{
    auto out = std::make_unique<ON_DimOrdinate>(from);
    out->Set2dDefPt(point);
    out->Set2dLeaderPt(leader);
    out->ClearText();
    return out;
}

// The number of the changed dimension: where it was dragged to; one moved before goes along with the line (`along`).
void putNumber(const ON_Dimension& from, ON_Geometry& to, const std::optional<ON_3dPoint>& dragged, const ON_3dVector& along)
{
    auto* d = ON_Dimension::Cast(&to);
    if (!d) return;
    if (dragged) moveDimensionText(*d, *dragged);
    else if (dimensionTextMoved(from)) moveDimensionText(*d, in(from.Plane(), from.TextPoint()) + along);
}

}  // namespace

void setDimensionStyleLookup(std::function<const ON_DimStyle*(const ON_Annotation&)> lookup) { tStyleOf = std::move(lookup); }

std::vector<ON_3dPoint> dimensionPoints(const ON_Annotation& a)
{
    const ON_Plane& pl = a.Plane();
    if (const auto* d = ON_DimLinear::Cast(&a)) {
        const ON_2dPoint p1 = d->DefPoint1(), p2 = d->DefPoint2(), l = d->DimlinePoint();
        return {in(pl, p1), in(pl, p2), pl.PointAt(p1.x, l.y), pl.PointAt(p2.x, l.y), numberAt(a)};
    }
    if (const auto* d = ON_DimRadial::Cast(&a)) return {in(pl, d->CenterPoint()), in(pl, d->RadiusPoint()), in(pl, d->DimlinePoint())};
    if (const auto* d = ON_DimAngular::Cast(&a)) {
        double a0 = 0, a1 = 0, am = 0;
        if (!d->GetAngles(&a0, &a1, &am)) return {};
        const ON_3dPoint c = in(pl, d->CenterPoint());
        return {c, in(pl, d->DefPoint1()), in(pl, d->DefPoint2()), c + d->Radius() * (std::cos(am) * pl.xaxis + std::sin(am) * pl.yaxis), numberAt(a)};
    }
    if (const auto* d = ON_DimOrdinate::Cast(&a)) return {in(pl, d->DefPt()), in(pl, d->LeaderPt())};
    if (const auto* l = ON_Leader::Cast(&a)) {
        std::vector<ON_3dPoint> out;
        for (int i = 0; i < l->Points2d().Count(); ++i) out.push_back(in(pl, l->Points2d()[i]));
        return out;
    }
    return {};
}

std::unique_ptr<ON_Geometry> withDimensionPoints(const ON_Annotation& a, const std::vector<ON_3dPoint>& points, std::string& why)
{
    const std::vector<ON_3dPoint> was = dimensionPoints(a);
    if (was.empty() || points.size() != was.size()) return nullptr;
    const ON_Plane pl = a.Plane();
    ON_BoundingBox box;
    for (const ON_3dPoint& p : was) box.Set(p, box.IsValid());
    const double tiny = 1e-9 * (1 + box.Diagonal().Length());
    // All of them moved alike: the whole dimension moved, out of its plane too.
    const ON_3dVector first = points[0] - was[0];
    bool alike = true;
    for (size_t i = 1; i < was.size(); ++i) alike = alike && (points[i] - was[i] - first).Length() <= tiny;
    if (alike) {
        std::unique_ptr<ON_Geometry> out(a.Duplicate());
        if (first.Length() > 0) out->Translate(first);
        return out;
    }
    std::vector<ON_3dPoint> p;
    for (const ON_3dPoint& q : points) p.push_back(pl.ClosestPointTo(q));
    auto moved = [&](size_t i) { return p[i].DistanceTo(was[i]) > tiny; };

    if (const auto* d = ON_DimLinear::Cast(&a)) {
        why = "the two points would make no length to dimension.";
        const bool aligned = d->Type() == ON::AnnotationType::Aligned;
        ON_3dVector along = aligned ? p[1] - p[0] : pl.xaxis;
        if (!along.Unitize() || std::abs((p[1] - p[0]) * along) <= tiny) return nullptr;
        const ON_3dVector off = ON_CrossProduct(pl.zaxis, along);
        // The line: where an end of it was dragged (the one farther, of two), else as far from the first point as it was
        // (aligned), or where it was.
        ON_3dPoint line = was[2];
        if (moved(2) || moved(3)) {
            const bool second = std::abs((p[3] - was[3]) * off) > std::abs((p[2] - was[2]) * off);
            line = second ? p[3] : p[2];
        } else if (aligned) {
            ON_3dVector before = was[1] - was[0];
            before.Unitize();
            line = p[0] + ((was[2] - was[0]) * ON_CrossProduct(pl.zaxis, before)) * off;
        }
        auto made = makeLinearDimension(aligned ? DimKind::Aligned : DimKind::Horizontal, pl, p[0], p[1], line);
        if (!made) return nullptr;
        auto out = carried(*d, *made);
        const auto now = dimensionPoints(*ON_Annotation::Cast(out.get()));
        putNumber(*d, *out, moved(4) ? std::optional(p[4]) : std::nullopt, (now[2] + now[3]) / 2 - (was[2] + was[3]) / 2);
        return out;
    }
    if (const auto* d = ON_DimRadial::Cast(&a)) {
        // The centre alone moves the circle; the point on it makes it larger or smaller. The arrow points along the leader.
        why = "the circle would have no radius.";
        const double radius = (moved(1) ? p[1] : was[1]).DistanceTo(moved(1) ? p[0] : was[0]);
        ON_3dVector dir = (moved(1) && !moved(2) ? p[1] : p[2]) - p[0];
        if (radius <= tiny || !dir.Unitize()) return nullptr;
        const ON_3dPoint end = moved(1) && !moved(2) ? p[0] + (radius + was[2].DistanceTo(was[0]) - was[1].DistanceTo(was[0])) * dir : p[2];
        ON_Plane at = pl;
        at.SetOrigin(p[0]);
        auto made = std::make_unique<ON_DimRadial>();
        if (!made->Create(d->Type(), d->DimensionStyleId(), at, p[0], p[0] + radius * dir, end) || !made->IsValid()) return nullptr;
        auto out = carried(*d, *made);
        putNumber(*d, *out, std::nullopt, end - was[2]);
        return out;
    }
    if (const auto* d = ON_DimAngular::Cast(&a)) {
        why = "the two sides would make no angle.";
        // With a side or the vertex moved, the arc stays as far out, in the middle of the same angle.
        ON_3dPoint arc = p[3];
        if (!moved(3)) {
            ON_3dVector u = p[1] - p[0], v = p[2] - p[0], mid = was[3] - was[0];
            const double r = mid.Length();
            if (u.Unitize() && v.Unitize()) {
                ON_3dVector m = u + v, before = (was[1] - was[0]).UnitVector() + (was[2] - was[0]).UnitVector();
                if (m.Unitize()) arc = p[0] + (mid * before < 0 ? -r : r) * m;
            }
        }
        auto made = makePointsAngleDimension(p[0], p[1], p[2], arc);
        if (!made) return nullptr;
        auto out = carried(*d, *made);
        if (!out) return nullptr;
        putNumber(*d, *out, moved(4) ? std::optional(p[4]) : std::nullopt, dimensionPoints(*ON_Annotation::Cast(out.get()))[3] - was[3]);
        return out;
    }
    if (const auto* d = ON_DimOrdinate::Cast(&a)) {
        why = "the leader would have no length.";
        if (p[0].DistanceTo(p[1]) <= tiny) return nullptr;
        ON_2dPoint point, leader;
        pl.ClosestPointTo(p[0], &point.x, &point.y);
        pl.ClosestPointTo(p[1], &leader.x, &leader.y);
        auto out = carried(*d, point, leader);
        putNumber(*d, *out, std::nullopt, p[1] - was[1]);
        return out;
    }
    if (const auto* l = ON_Leader::Cast(&a)) {
        why = "two of the leader's points would lie in one place.";
        std::vector<ON_2dPoint> flat;
        for (const ON_3dPoint& q : p) {
            ON_2dPoint at;
            pl.ClosestPointTo(q, &at.x, &at.y);
            if (!flat.empty() && flat.back().DistanceTo(at) <= tiny) return nullptr;
            flat.push_back(at);
        }
        auto out = std::make_unique<ON_Leader>(*l);
        out->SetPoints2d(int(flat.size()), flat.data());
        return out;
    }
    return nullptr;
}

}  // namespace dn

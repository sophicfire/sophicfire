// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CurveEdit.h"

#include <algorithm>
#include <cmath>

#include "core/CurveTools.h"

namespace dn {

namespace {

// Whether `p` is nearer the end of `c` than its start.
bool nearEnd(const ON_Curve& c, const ON_3dPoint& p) { return p.DistanceTo(c.PointAtEnd()) < p.DistanceTo(c.PointAtStart()); }

// `c` with a straight piece of length `len` added at its start or end, along its tangent there.
std::unique_ptr<ON_Curve> withStraightEnd(const ON_Curve& c, bool atEnd, double len, double tol)
{
    ON_3dVector t = atEnd ? c.TangentAt(c.Domain().Max()) : -c.TangentAt(c.Domain().Min());
    if (!t.Unitize()) return nullptr;
    const ON_3dPoint from = atEnd ? c.PointAtEnd() : c.PointAtStart();
    std::vector<std::unique_ptr<ON_Curve>> parts;
    auto line = std::make_unique<ON_LineCurve>(from, from + t * len);
    std::unique_ptr<ON_Curve> self(c.DuplicateCurve());
    if (atEnd) {
        parts.push_back(std::move(self));
        parts.push_back(std::move(line));
    } else {
        line->Reverse();
        parts.push_back(std::move(line));
        parts.push_back(std::move(self));
    }
    std::vector<const ON_Curve*> raw;
    for (const auto& p : parts) raw.push_back(p.get());
    JoinResult j = joinCurves(raw, tol);
    if (j.curves.size() == 1) return std::move(j.curves[0]);
    return nullptr;
}

// `ext` (a lengthened copy of a curve whose kept end is the far one) cut back at the point nearest `meet`.
std::unique_ptr<ON_Curve> cutAt(const ON_Curve& ext, bool atEnd, const ON_3dPoint& meet, double tol)
{
    const double pos = positionNear(ext, meet, tol);
    const double n = segmentCount(ext, tol);
    return atEnd ? curvePiece(ext, 0, pos, tol) : curvePiece(ext, pos, n, tol);
}

// A lengthened end leaves the extension as a segment of its own lying straight on from the last one: a straight curve
// becomes one line again, and a polyline loses the corner-less point.
std::unique_ptr<ON_Curve> tidy(std::unique_ptr<ON_Curve> c, double tol)
{
    if (!c) return c;
    if (c->IsLinear(tol)) return std::make_unique<ON_LineCurve>(c->PointAtStart(), c->PointAtEnd());
    ON_Polyline pl;
    if (c->IsPolyline(&pl) >= 3) {
        ON_Polyline out;
        out.Append(pl[0]);
        for (int i = 1; i + 1 < pl.Count(); ++i) {
            ON_3dVector u = pl[i] - out[out.Count() - 1], v = pl[i + 1] - pl[i];
            if (u.Unitize() && v.Unitize() && ON_CrossProduct(u, v).Length() < 1e-9 && u * v > 0) continue;
            out.Append(pl[i]);
        }
        out.Append(pl[pl.Count() - 1]);
        if (out.Count() != pl.Count()) return std::make_unique<ON_PolylineCurve>(out);
    }
    return c;
}

}  // namespace

ConnectCurvesResult connectCurves(const ON_Curve& a, const ON_3dPoint& nearA, const ON_Curve& b, const ON_3dPoint& nearB,
                            ConnectExtension ext, bool join, double tol)
{
    ConnectCurvesResult r;
    if (a.IsClosed() || b.IsClosed()) {
        r.why = "Closed curves cannot be connected.";
        return r;
    }
    const bool endA = nearEnd(a, nearA), endB = nearEnd(b, nearB);
    ON_BoundingBox box = a.BoundingBox();
    box.Union(b.BoundingBox());
    const double far = 10 * std::max(box.Diagonal().Length(), 1.0);
    // Both lengthened a long way along their ends' tangents.
    std::unique_ptr<ON_Curve> longA = withStraightEnd(a, endA, far, tol), longB = withStraightEnd(b, endB, far, tol);
    if (!longA || !longB) {
        r.why = "The curves' ends have no direction.";
        return r;
    }
    if (ext == ConnectExtension::Natural) {
        // Lines straight on, arcs round their circles: each lengthened its own way to the other's long straight form,
        // then the second to the first as it now is.
        std::string why;
        std::unique_ptr<ON_Curve> na = extendCurve(a, endA, {longB.get()}, tol, why);
        if (na) {
            std::unique_ptr<ON_Curve> nb = extendCurve(b, endB, {na.get()}, tol, why);
            if (nb) longB = std::move(nb);
            longA = std::move(na);
        }
    }
    // Where the two (lengthened) curves meet: the crossing nearest the ends picked.
    const std::vector<double> at = cutPositions(*longA, {longB.get()}, tol);
    if (at.empty()) {
        r.why = "The curves do not meet, even lengthened (parallel, or not in one plane).";
        return r;
    }
    ON_3dPoint best = ON_3dPoint::UnsetPoint;
    double bestD = ON_DBL_MAX;
    const ON_3dPoint endPtA = endA ? a.PointAtEnd() : a.PointAtStart(), endPtB = endB ? b.PointAtEnd() : b.PointAtStart();
    const std::vector<std::unique_ptr<ON_Curve>> segs = explodeCurve(*longA, tol);
    for (double pos : at) {
        // The point at this position (segment i from i to i + 1).
        const int i = std::clamp(int(std::floor(pos)), 0, int(segs.size()) - 1);
        const ON_Interval d = segs[size_t(i)]->Domain();
        const ON_3dPoint p = segs[size_t(i)]->PointAt(d.ParameterAt(std::clamp(pos - i, 0.0, 1.0)));
        const double dist = p.DistanceTo(endPtA) + p.DistanceTo(endPtB);
        if (dist < bestD) bestD = dist, best = p;
    }
    r.a = tidy(cutAt(*longA, endA, best, tol), tol);
    r.b = tidy(cutAt(*longB, endB, best, tol), tol);
    if (!r.a || !r.b) {
        r.why = "Could not cut the curves where they meet.";
        r.a.reset();
        r.b.reset();
        return r;
    }
    // Exactly at the same point.
    if (endA) r.a->SetEndPoint(best);
    else r.a->SetStartPoint(best);
    if (endB) r.b->SetEndPoint(best);
    else r.b->SetStartPoint(best);
    if (join) {
        JoinResult j = joinCurves({r.a.get(), r.b.get()}, tol);
        if (j.curves.size() == 1) {
            r.a = std::move(j.curves[0]);
            r.b.reset();
        }
    }
    return r;
}

std::unique_ptr<ON_Curve> closeCurve(const ON_Curve& c, double gap, double tol)
{
    if (c.IsClosed()) return nullptr;
    const ON_3dPoint s = c.PointAtStart(), e = c.PointAtEnd();
    if (s.DistanceTo(e) <= gap) {
        // Close enough: the end moved onto the start.
        std::unique_ptr<ON_Curve> out(c.DuplicateCurve());
        if (!out->SetEndPoint(s)) return nullptr;
        return out->IsClosed() ? std::move(out) : nullptr;
    }
    ON_LineCurve line(e, s);
    JoinResult j = joinCurves({&c, &line}, tol);
    if (j.curves.size() != 1) return nullptr;
    return std::move(j.curves[0]);
}

std::unique_ptr<ON_Curve> subCurve(const ON_Curve& c, const ON_3dPoint& p1, const ON_3dPoint& p2, bool otherWay, double tol)
{
    double a = positionNear(c, p1, tol), b = positionNear(c, p2, tol);
    if (std::abs(a - b) < 1e-12) return nullptr;
    if (!c.IsClosed()) {
        if (a > b) std::swap(a, b);
        return curvePiece(c, a, b, tol);
    }
    // Closed: from p1 to p2 the curve's way round, or the other way.
    if (otherWay) std::swap(a, b);
    return curvePiece(c, a, b, tol);
}

std::vector<std::unique_ptr<ON_Curve>> withoutSubCurve(const ON_Curve& c, const ON_3dPoint& p1, const ON_3dPoint& p2,
                                                       bool otherWay, double tol)
{
    std::vector<std::unique_ptr<ON_Curve>> out;
    double a = positionNear(c, p1, tol), b = positionNear(c, p2, tol);
    if (std::abs(a - b) < 1e-12) return out;
    if (c.IsClosed()) {
        // The rest of the way round: from p2 back to p1.
        if (otherWay) std::swap(a, b);
        if (auto p = curvePiece(c, b, a, tol)) out.push_back(std::move(p));
        return out;
    }
    if (a > b) std::swap(a, b);
    const double n = segmentCount(c, tol);
    if (a > 1e-9)
        if (auto p = curvePiece(c, 0, a, tol)) out.push_back(std::move(p));
    if (b < n - 1e-9)
        if (auto p = curvePiece(c, b, n, tol)) out.push_back(std::move(p));
    return out;
}

}  // namespace dn

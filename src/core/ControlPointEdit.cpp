// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/ControlPointEdit.h"

#include <algorithm>
#include <cmath>

#include "core/KnotEdit.h"

namespace dn {

namespace {

const char* const kOnPoint = "Click on a side of the control polygon, away from its points.";

// The point of segment a-b nearest p, as a fraction along it.
double alongSegment(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& p)
{
    const ON_3dVector d = b - a;
    const double l2 = d * d;
    return l2 > 0 ? std::clamp(((p - a) * d) / l2, 0.0, 1.0) : 0.0;
}

// The parameter to insert a knot at so that the new control point on the side ending at control point `side`
// (knots `knots`, degree p) lands at `along` of the way in space, the side's ends having weights w0 and w1.
// knots[] is openNURBS's knot array (the full vector without its first and last entries).
double knotFor(const double* knots, int p, int side, double along, double w0, double w1)
{
    // Knot insertion puts the new point at (1 - a) P[side-1] + a P[side] in homogeneous form, with
    // a = (t - U[side]) / (U[side+p] - U[side]); in space that is `along` = a w1 / ((1 - a) w0 + a w1).
    const double a = along * w0 / (along * w0 + (1 - along) * w1);
    const double lo = knots[side - 1], hi = knots[side + p - 1];
    return lo + a * (hi - lo);
}

double paramTol(const ON_Interval& d) { return 1e-10 * std::max(1.0, d.Length()); }

int multiplicity(const double* knots, int count, double t, double tol)
{
    int m = 0;
    for (int i = 0; i < count; ++i)
        if (std::abs(knots[i] - t) <= tol) ++m;
    return m;
}

// t moved onto the existing knot it all but equals (openNURBS needs the exact value to add to its multiplicity).
double ontoKnot(const double* knots, int count, double t, double tol)
{
    for (int i = 0; i < count; ++i)
        if (std::abs(knots[i] - t) <= tol) return knots[i];
    return t;
}

}  // namespace

bool nearestPolygonSide(const ON_NurbsCurve& c, const ON_3dPoint& at, int& side, double& along)
{
    if (c.CVCount() < 2) return false;
    double best = 1e300;
    ON_3dPoint prev;
    c.GetCV(0, prev);
    for (int i = 1; i < c.CVCount(); ++i) {
        ON_3dPoint p;
        c.GetCV(i, p);
        const double s = alongSegment(prev, p, at);
        const double d = (prev + s * (p - prev)).DistanceTo(at);
        if (d < best) {
            best = d;
            side = i;
            along = s;
        }
        prev = p;
    }
    return true;
}

bool insertControlPoint(ON_NurbsCurve& c, const ON_3dPoint& at, int& index, std::string& why)
{
    c.ClampEnd(2);
    int side = 0;
    double along = 0;
    if (!nearestPolygonSide(c, at, side, along)) {
        why = "The curve has too few control points.";
        return false;
    }
    ON_3dPoint a, b;
    c.GetCV(side - 1, a);
    c.GetCV(side, b);
    const double len = a.DistanceTo(b);
    if (!(along * len > 1e-9 * std::max(1.0, len)) || !((1 - along) * len > 1e-9 * std::max(1.0, len))) {
        why = kOnPoint;
        return false;
    }
    const int p = c.Degree();
    const double ptol = paramTol(c.Domain());
    const double t = ontoKnot(c.m_knot, c.KnotCount(), knotFor(c.m_knot, p, side, along, c.Weight(side - 1), c.Weight(side)), ptol);
    const int m = multiplicity(c.m_knot, c.KnotCount(), t, ptol);
    if (m >= p) {
        why = "There is a kink there already; click a little to one side.";
        return false;
    }
    const int before = c.CVCount();
    if (!c.InsertKnot(t, m + 1) || c.CVCount() != before + 1) {
        why = "The control point could not be added.";
        return false;
    }
    index = side;
    return true;
}

bool insertControlRow(ON_NurbsSurface& s, int dir, const ON_3dPoint& at, std::string& why)
{
    s.ClampEnd(dir, 2);
    const int n = s.CVCount(dir), rows = s.CVCount(1 - dir);
    auto cv = [&](int i, int r) {
        ON_3dPoint q;
        dir == 0 ? s.GetCV(i, r, q) : s.GetCV(r, i, q);
        return q;
    };
    auto weight = [&](int i, int r) { return dir == 0 ? s.Weight(i, r) : s.Weight(r, i); };
    double best = 1e300, along = 0;
    int side = 0, row = 0;
    for (int r = 0; r < rows; ++r)
        for (int i = 1; i < n; ++i) {
            const ON_3dPoint a = cv(i - 1, r), b = cv(i, r);
            const double f = alongSegment(a, b, at);
            const double d = (a + f * (b - a)).DistanceTo(at);
            if (d < best) best = d, side = i, row = r, along = f;
        }
    if (!side) {
        why = "The surface has too few control points.";
        return false;
    }
    const double len = cv(side - 1, row).DistanceTo(cv(side, row));
    if (!(along * len > 1e-9 * std::max(1.0, len)) || !((1 - along) * len > 1e-9 * std::max(1.0, len))) {
        why = kOnPoint;
        return false;
    }
    const int p = s.Degree(dir);
    const double ptol = paramTol(s.Domain(dir));
    const double t = ontoKnot(s.m_knot[dir], s.KnotCount(dir), knotFor(s.m_knot[dir], p, side, along, weight(side - 1, row), weight(side, row)), ptol);
    const int m = multiplicity(s.m_knot[dir], s.KnotCount(dir), t, ptol);
    if (m >= p) {
        why = "There is a kink there already; click a little to one side.";
        return false;
    }
    if (!s.InsertKnot(dir, t, m + 1)) {
        why = "The control points could not be added.";
        return false;
    }
    return true;
}

int knotMultiplicityAt(const ON_NurbsCurve& c, double t)
{
    return multiplicity(c.m_knot, c.KnotCount(), t, paramTol(c.Domain()));
}

bool insertEditPoint(ON_NurbsCurve& c, double t, std::string& why)
{
    const ON_Interval d = c.Domain();
    if (t <= d.Min() + paramTol(d) || t >= d.Max() - paramTol(d)) {
        why = "The curve already ends there; click between its ends.";
        return false;
    }
    bool raised = false;
    return insertKnot(c, t, raised, why);
}

bool insertKink(ON_NurbsCurve& c, double t, std::string& why)
{
    const ON_Interval d = c.Domain();
    const int p = c.Degree();
    if (p < 2) {
        why = "A degree 1 curve already turns freely at every control point.";
        return false;
    }
    if (t <= d.Min() + paramTol(d) || t >= d.Max() - paramTol(d)) {
        why = "The curve ends there; click between its ends.";
        return false;
    }
    // A click on a knot (to within a little along the curve) takes that knot.
    const double near = 1e-6 * std::max(1.0, c.BoundingBox().Diagonal().Length());
    for (int i = p - 1; i < c.KnotCount() - p + 1; ++i)
        if (c.PointAt(c.m_knot[i]).DistanceTo(c.PointAt(t)) <= near && std::abs(c.m_knot[i] - t) < 1e-3 * d.Length()) {
            t = c.m_knot[i];
            break;
        }
    if (knotMultiplicityAt(c, t) >= p) {
        why = "There is a kink there already.";
        return false;
    }
    if (!c.InsertKnot(t, p)) {
        why = "The kink could not be added.";
        return false;
    }
    return true;
}

}  // namespace dn

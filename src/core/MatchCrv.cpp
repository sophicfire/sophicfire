// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MatchCrv.h"

#include <algorithm>
#include <cmath>

#include "core/Rebuild.h"

namespace dn {

MatchFrame endFrame(const ON_Curve& c, bool atEnd)
{
    const ON_Interval d = c.Domain();
    const double t = atEnd ? d.Max() : d.Min();
    ON_3dPoint p;
    ON_3dVector d1, d2, T, K;
    c.Ev2Der(t, p, d1, d2, atEnd ? -1 : 1);
    ON_EvCurvature(d1, d2, T, K);
    MatchFrame f;
    f.p = p;
    f.out = atEnd ? -T : T;
    f.k = K;
    return f;
}

MatchFrame averageFrame(const MatchFrame& a, const MatchFrame& b, MatchFrame& forB)
{
    // a leaves its end in a.out, b in b.out; met smoothly they leave the meeting point in opposite directions.
    ON_3dVector u = a.out - b.out;
    if (!u.Unitize()) u = a.out;
    ON_3dVector k = 0.5 * (a.k + b.k);
    k -= (k * u) * u;
    MatchFrame forA;
    forA.p = 0.5 * (a.p + b.p);
    forA.out = -u;  // the "target" for a leaves the other way, so a leaves in u
    forA.k = k;
    forB = forA;
    forB.out = u;
    return forA;
}

namespace {

int count(Continuity c) { return c == Continuity::Position ? 1 : c == Continuity::Tangency ? 2 : 3; }
int count(Preserve p) { return p == Preserve::None ? 0 : p == Preserve::Position ? 1 : p == Preserve::Tangency ? 2 : 3; }

ON_3dPoint cv(const ON_NurbsCurve& n, int i)
{
    ON_3dPoint p;
    n.GetCV(i, p);
    return p;
}

double greville(const ON_NurbsCurve& n, int i) { return ON_GrevilleAbcissa(n.Order(), n.Knot() + i); }

void secondDerivative(const ON_NurbsCurve& n, ON_3dVector& d1, ON_3dVector& d2)
{
    ON_3dPoint p;
    n.Ev2Der(n.Domain().Min(), p, d1, d2, 1);
}

// The start of `n` (non-rational, clamped, enough control points) matched to `f`, keeping `keep` control points at
// the other end and moving the rest by a share of the start's move that fades out towards them. Returns how far the
// curvature step moved the third control point, as a share of the first leg's length (0 without it).
double matchStart(ON_NurbsCurve& n, const MatchFrame& f, int k, int keep, bool rigid)
{
    const int m = n.CVCount();
    const ON_3dPoint p0 = cv(n, 0), p1 = cv(n, 1);
    double len = p0.DistanceTo(p1);
    if (len < ON_ZERO_TOLERANCE) len = std::max(n.ControlPolygonLength() / std::max(1, m - 1), 1e-6);
    const ON_3dVector move = f.p - p0;

    // Position: the move spread over the free control points, all of it for the ones the end sets.
    const int last = m - keep;  // first kept control point
    const double g0 = greville(n, std::max(0, k - 1)), g1 = greville(n, std::min(m - 1, std::max(k, last)));
    for (int i = 0; i < m; ++i) {
        double w = 1;
        if (!rigid) {
            if (i >= last) w = 0;
            else if (i >= k) {
                const double s = std::clamp((greville(n, i) - g0) / std::max(g1 - g0, 1e-300), 0.0, 1.0);
                w = 1 - s * s * (3 - 2 * s);
            }
        }
        if (w > 0) n.SetCV(i, cv(n, i) + w * move);
    }
    n.SetCV(0, f.p);
    if (k < 2) return 0;

    // Tangency: the second control point along the direction leaving the target, as far from the end as it was.
    const ON_3dVector T = -f.out;
    n.SetCV(1, f.p + len * T);
    if (k < 3) return 0;

    // Curvature: the third control point moved across T so the curvature vector there is the target's. The second
    // derivative at the start is a * P2 + (the rest), a found by moving P2 by one unit.
    ON_3dVector d1, c0, c1;
    secondDerivative(n, d1, c0);
    const ON_3dPoint p2 = cv(n, 2);
    n.SetCV(2, p2 + ON_3dVector(1, 0, 0));
    secondDerivative(n, d1, c1);
    const double a = c1.x - c0.x;
    n.SetCV(2, p2);
    if (std::abs(a) < 1e-300) return 0;
    const double s2 = d1 * d1;
    const ON_3dVector across = c0 - (c0 * T) * T;
    ON_3dVector delta = (s2 * f.k - across) / a;
    delta -= (delta * T) * T;
    n.SetCV(2, p2 + delta);
    return delta.Length() / len;
}

// A single curve (not a polycurve) as a clamped, non-rational NURBS ready to be matched.
bool prepare(const ON_Curve& c, Continuity continuity, double tol, ON_NurbsCurve& n, MatchResult& r)
{
    if (!c.GetNurbForm(n)) {
        r.why = "That curve could not be read as a NURBS curve.";
        return false;
    }
    if (n.IsPeriodic() && !n.ClampEnd(2)) {
        r.why = "That curve is closed: it has no end to match.";
        return false;
    }
    if (n.IsRational()) {
        bool same = true;
        for (int i = 1; i < n.CVCount(); ++i) same = same && std::abs(n.Weight(i) - n.Weight(0)) < 1e-12;
        if (same) n.MakeNonRational();
        else {
            // Refitted without weights, more control points until it lies within the tolerance.
            std::unique_ptr<ON_NurbsCurve> fit;
            for (int pts = std::max(n.CVCount(), 6); pts <= 512 && !fit; pts *= 2) {
                double dev = 0;
                std::string why;
                auto f = rebuildCurve(n, pts, 3, true, dev, why);
                if (f && dev <= tol) fit = std::move(f);
            }
            if (!fit) {
                r.why = "That curve could not be made without weights within the tolerance.";
                return false;
            }
            n = *fit;
            r.weightsRemoved = true;
        }
    }
    if (n.Degree() < 2 && continuity != Continuity::Position) {
        n.IncreaseDegree(3);
        r.degreeRaised = true;
    }
    n.ClampEnd(2);
    return true;
}

MatchResult matchSingle(const ON_Curve& c, bool atEnd, const MatchFrame& f, Continuity continuity, Preserve preserve, double tol)
{
    MatchResult r;
    ON_NurbsCurve n;
    if (!prepare(c, continuity, tol, n, r)) return r;
    if (atEnd) n.Reverse();
    const int k = count(continuity), keep = count(preserve);
    // Enough control points for both ends: knots added in the middle of the longest spans (the shape unchanged).
    while (n.CVCount() < k + keep && r.knotsAdded < 64) {
        int best = -1;
        double bestLen = 0;
        for (int i = n.Order() - 2; i < n.KnotCount() - n.Order() + 1; ++i) {
            const double len = n.Knot(i + 1) - n.Knot(i);
            if (len > bestLen) bestLen = len, best = i;
        }
        if (best < 0 || !n.InsertKnot(0.5 * (n.Knot(best) + n.Knot(best + 1)), 1)) break;
        ++r.knotsAdded;
    }
    if (n.CVCount() < k + keep) {
        r.why = "That curve has too few control points to match.";
        return r;
    }
    // The third control point's move across the tangent grows with the square of the first leg: when it is longer than
    // the leg (a curve bending the other way at a long first span: a hook), a knot in the first span and again.
    ON_NurbsCurve tried = n;
    for (int more = 0;; ++more) {
        const double swing = matchStart(tried, f, k, keep, preserve == Preserve::None);
        if (swing <= 1 || more == 4) break;
        if (!n.InsertKnot(0.5 * (n.Knot(n.Order() - 2) + n.Knot(n.Order() - 1)), 1)) break;
        ++r.knotsAdded;
        tried = n;
    }
    n = tried;
    if (atEnd) n.Reverse();
    if (!n.IsValid()) {
        r.why = "The matched curve is not valid.";
        return r;
    }
    r.curve = std::make_unique<ON_NurbsCurve>(n);
    return r;
}

}  // namespace

MatchResult matchCurveEnd(const ON_Curve& c, bool atEnd, const MatchFrame& target, Continuity continuity, Preserve preserve,
                          double tol)
{
    if (c.IsClosed()) {
        MatchResult r;
        r.why = "That curve is closed: it has no end to match.";
        return r;
    }
    const auto* pc = ON_PolyCurve::Cast(&c);
    if (!pc || pc->Count() < 2) {
        const ON_Curve* one = pc ? pc->SegmentCurve(0) : &c;
        return matchSingle(one ? *one : c, atEnd, target, continuity, preserve, tol);
    }
    // Only the piece at that end; its other end stays joined to the next piece.
    const int seg = atEnd ? pc->Count() - 1 : 0;
    const ON_Curve* piece = pc->SegmentCurve(seg);
    MatchResult r = matchCurveEnd(*piece, atEnd, target, continuity, std::max(preserve, Preserve::Position), tol);
    if (!r.curve) return r;
    auto out = std::make_unique<ON_PolyCurve>();
    for (int i = 0; i < pc->Count(); ++i) {
        if (i == seg) out->Append(r.curve.release());
        else out->Append(pc->SegmentCurve(i)->DuplicateCurve());
    }
    r.curve = std::move(out);
    return r;
}

}  // namespace dn

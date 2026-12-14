// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CurveCorners.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/Fillet.h"

namespace dn {

namespace {

using Pieces = std::vector<std::unique_ptr<ON_Curve>>;

}  // namespace

std::vector<std::unique_ptr<ON_Curve>> piecesAtCorners(const ON_Curve& c, double tol, double angleTol, bool bendJumps)
{
    using Pieces = std::vector<std::unique_ptr<ON_Curve>>;
    Pieces out;
    for (auto& p : explodeCurve(c, tol)) {
        const ON_Interval d = p->Domain();
        std::vector<double> kinks;
        double t = d.Min(), t1 = 0;
        const double cosTol = std::cos(angleTol);
        const ON::continuity kind = bendJumps ? ON::continuity::G2_locus_continuous : ON::continuity::G1_locus_continuous;
        while (p->GetNextDiscontinuity(kind, t, d.Max(), &t1, nullptr, nullptr, cosTol)) {
            if (!(t1 > t) || t1 >= d.Max()) break;
            kinks.push_back(t1);
            t = t1;
        }
        if (kinks.empty() || p->IsClosed()) {
            out.push_back(std::move(p));
            continue;
        }
        kinks.insert(kinks.begin(), d.Min());
        kinks.push_back(d.Max());
        for (size_t i = 0; i + 1 < kinks.size(); ++i) {
            std::unique_ptr<ON_Curve> piece(p->DuplicateCurve());
            if (piece->Trim(ON_Interval(kinks[i], kinks[i + 1]))) out.push_back(std::move(piece));
        }
    }
    return out;
}

namespace {

struct Corner {
    int a = 0, b = 0;         // the pieces before and after it
    bool on = true;           // being filleted
    double cutA = 0, cutB = 0;  // where a ends and b starts once filleted (their parameters)
    std::unique_ptr<ON_Curve> arc;
};

// Each corner filleted with `r` on its own; a corner that cannot be is turned off.
void place(const Pieces& ps, std::vector<Corner>& cs, double r, double tol)
{
    for (Corner& k : cs) {
        k.on = true;
        k.arc.reset();
        const ON_Curve &a = *ps[size_t(k.a)], &b = *ps[size_t(k.b)];
        const ON_3dPoint keepA = a.PointAt(a.Domain().Mid()), keepB = b.PointAt(b.Domain().Mid());
        CurveCorner f = filletCurves(a, keepA, b, keepB, a.PointAtEnd(), r, tol);
        if (!f.ok() || !f.a || !f.b || !f.link) {
            k.on = false;
            continue;
        }
        // Trimmed (never extended at a corner): a ends at its tangent point, b starts at its own.
        const ON_3dPoint ta = f.a->PointAtEnd(), tb = f.b->PointAtStart();
        k.cutA = closestParameter(a, ta);
        k.cutB = closestParameter(b, tb);
        if (a.PointAt(k.cutA).DistanceTo(ta) > 10 * tol || b.PointAt(k.cutB).DistanceTo(tb) > 10 * tol) {
            k.on = false;
            continue;
        }
        if (f.link->PointAtStart().DistanceTo(ta) > f.link->PointAtEnd().DistanceTo(ta)) f.link->Reverse();
        k.arc = std::move(f.link);
    }
}

// Corners whose arcs overlap on a piece between them are both turned off, until none do.
void settle(const Pieces& ps, std::vector<Corner>& cs, double tol)
{
    for (bool changed = true; changed;) {
        changed = false;
        for (size_t i = 0; i < ps.size(); ++i) {
            Corner *before = nullptr, *after = nullptr;  // the corner at the piece's start and at its end
            for (Corner& k : cs) {
                if (k.on && k.b == int(i)) before = &k;
                if (k.on && k.a == int(i)) after = &k;
            }
            if (!before || !after || before == after) continue;
            if (before->cutB <= after->cutA) continue;
            const ON_Curve& p = *ps[i];
            if (p.PointAt(before->cutB).DistanceTo(p.PointAt(after->cutA)) <= tol) continue;  // they just meet
            before->on = after->on = false;
            changed = true;
        }
    }
}

}  // namespace

std::unique_ptr<ON_NurbsCurve> curvatureBlend(const ON_3dPoint& p0, const ON_3dVector& t0, const ON_3dVector& k0, const ON_3dPoint& p1,
                                              const ON_3dVector& t1, const ON_3dVector& k1, double reach0, double reach1)
{
    // Degree n = 5: B'(0) = n (P1 - P0), B''(0) = n (n - 1) (P2 - 2 P1 + P0); with P1 - P0 = a T and
    // P2 - 2 P1 + P0 = h N the curvature is (n - 1) h / (n a^2): h = n a^2 kappa / (n - 1). The same at the other end.
    const double n = 5;
    const double a0 = 0.35 * reach0, a1 = 0.35 * reach1;
    ON_3dVector T0 = t0, T1 = t1;
    if (!T0.Unitize() || !T1.Unitize()) return nullptr;
    auto q = std::make_unique<ON_NurbsCurve>(3, false, 6, 6);
    for (int k = 0; k < 5; ++k) q->m_knot[k] = 0;
    for (int k = 5; k < 10; ++k) q->m_knot[k] = 1;
    q->SetCV(0, p0);
    q->SetCV(1, p0 + a0 * T0);
    q->SetCV(2, p0 + 2 * a0 * T0 + (n * a0 * a0 / (n - 1)) * k0);
    q->SetCV(3, p1 - 2 * a1 * T1 + (n * a1 * a1 / (n - 1)) * k1);
    q->SetCV(4, p1 - a1 * T1);
    q->SetCV(5, p1);
    return q;
}

CornersResult filletCorners(const ON_Curve& c, double radius, double tol, double angleTol, bool curvature)
{
    CornersResult r;
    const Pieces ps = piecesAtCorners(c, tol, angleTol, false);
    const bool closed = c.IsClosed() && ps.size() > 1;
    std::vector<Corner> cs;
    const size_t n = ps.size();
    for (size_t i = 0; i + 1 < n || (closed && i < n); ++i) {
        const ON_Curve &a = *ps[i], &b = *ps[(i + 1) % n];
        ON_3dVector ta = a.TangentAt(a.Domain().Max()), tb = b.TangentAt(b.Domain().Min());
        if (ta * tb >= std::cos(angleTol)) continue;  // already smooth there
        Corner k;
        k.a = int(i);
        k.b = int((i + 1) % n);
        cs.push_back(std::move(k));
    }
    r.corners = int(cs.size());
    if (cs.empty()) {
        r.why = "No sharp corners.";
        return r;
    }
    place(ps, cs, radius, tol);
    settle(ps, cs, tol);
    std::vector<bool> wanted(cs.size());
    for (size_t i = 0; i < cs.size(); ++i) {
        wanted[i] = !cs[i].on;
        if (cs[i].on) ++r.filleted;
        else ++r.skipped;
    }
    if (r.skipped) {
        // The largest radius that fits every corner skipped (each as filleted together with the rest).
        double lo = 0, hi = radius;
        for (int it = 0; it < 40; ++it) {
            const double mid = 0.5 * (lo + hi);
            std::vector<Corner> trial;
            for (const Corner& k : cs) {
                Corner t;
                t.a = k.a, t.b = k.b;
                trial.push_back(std::move(t));
            }
            place(ps, trial, mid, tol);
            settle(ps, trial, tol);
            bool all = true;
            for (size_t i = 0; i < trial.size(); ++i) all = all && (!wanted[i] || trial[i].on);
            (all ? lo : hi) = mid;
        }
        r.largest = lo > tol ? lo : 0;
    }
    if (!r.filleted) {
        r.why = "The radius is too large for every corner.";
        return r;
    }
    // Curvature-continuous corners: each arc replaced by the quintic between its tangent points, matching the sides'
    // curvature there; its control points run along the tangents towards where they cross (the corner).
    if (curvature) {
        r.tightest = 0;
        for (Corner& k : cs) {
            if (!k.on || !k.arc) continue;
            const ON_Curve &a = *ps[size_t(k.a)], &b = *ps[size_t(k.b)];
            ON_3dPoint p0, p1;
            ON_3dVector t0, t1, k0, k1;
            if (!a.EvCurvature(k.cutA, p0, t0, k0) || !b.EvCurvature(k.cutB, p1, t1, k1)) continue;
            // Where the tangent lines come closest (the corner of the two sides), else half the chord.
            double reach0 = 0.5 * p0.DistanceTo(p1), reach1 = reach0;
            const ON_3dVector w = p0 - p1;
            const double bb = t0 * t1, d = t0 * w, e = t1 * w, den = 1 - bb * bb;
            if (den > 1e-9) {
                const double s0 = (bb * e - d) / den, s1 = (e - bb * d) / den;
                if (s0 > 0 && s1 < 0) reach0 = s0, reach1 = -s1;
            }
            auto q = curvatureBlend(p0, t0, k0, p1, t1, k1, reach0, reach1);
            if (!q) continue;
            for (int i = 0; i <= 64; ++i) {
                ON_3dPoint p;
                ON_3dVector t, kv;
                if (!q->EvCurvature(q->Domain().ParameterAt(i / 64.0), p, t, kv)) continue;
                const double kk = kv.Length();
                if (kk > 1e-12) r.tightest = r.tightest > 0 ? std::min(r.tightest, 1 / kk) : 1 / kk;
            }
            k.arc = std::move(q);
        }
    }
    // The pieces cut back to the arcs, the arcs between them.
    Pieces segs;
    for (size_t i = 0; i < n; ++i) {
        const ON_Curve& p = *ps[i];
        double t0 = p.Domain().Min(), t1 = p.Domain().Max();
        const Corner *before = nullptr, *after = nullptr;
        for (const Corner& k : cs) {
            if (k.on && k.b == int(i)) before = &k;
            if (k.on && k.a == int(i)) after = &k;
        }
        if (before) t0 = before->cutB;
        if (after) t1 = after->cutA;
        if (t1 - t0 > 1e-12 && p.PointAt(t0).DistanceTo(p.PointAt(t1)) > tol) {
            std::unique_ptr<ON_Curve> piece(p.DuplicateCurve());
            if ((t0 > p.Domain().Min() || t1 < p.Domain().Max()) && !piece->Trim(ON_Interval(t0, t1))) {
                r.why = "A side could not be cut back.";
                return r;
            }
            segs.push_back(std::move(piece));
        }
        if (after) segs.push_back(std::unique_ptr<ON_Curve>(after->arc->DuplicateCurve()));
    }
    // A closed curve whose first piece starts with a corner's arc ends with it now; still one loop.
    r.curve = curveFromSegments(std::move(segs), closed);
    if (!r.curve) r.why = "The rounded curve could not be put together.";
    return r;
}

}  // namespace dn

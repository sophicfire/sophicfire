// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MergeSrf.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/CurveMath.h"
#include "core/KnotEdit.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

struct Side {
    int cross = 0;      // the parameter that runs across the edge
    bool atMin = true;  // the edge is at its start
    bool ok = false;
};

Side sideOf(const ON_Brep& b, int edge)
{
    Side s;
    if (edge < 0 || edge >= b.m_E.Count() || b.m_E[edge].m_ti.Count() != 1) return s;
    switch (b.m_T[b.m_E[edge].m_ti[0]].m_iso) {
    case ON_Surface::W_iso: return {0, true, true};
    case ON_Surface::E_iso: return {0, false, true};
    case ON_Surface::S_iso: return {1, true, true};
    case ON_Surface::N_iso: return {1, false, true};
    default: return s;
    }
}

// The surface turned so the edge runs along u at the end of v (`atEnd`) or its start.
bool arranged(const ON_Brep& b, int edge, bool atEnd, ON_NurbsSurface& out)
{
    const Side s = sideOf(b, edge);
    if (!s.ok || !surfaceForm(b, out)) return false;
    bool atMin = s.atMin;
    if (s.cross == 0) out.Transpose();
    if (atMin == atEnd) out.Reverse(1);
    return true;
}

double rowSpeed(const ON_NurbsSurface& s, bool atEnd)
{
    const double v = atEnd ? s.Domain(1).Max() : s.Domain(1).Min();
    double sum = 0;
    for (int i = 0; i <= 16; ++i) {
        ON_3dPoint p;
        ON_3dVector du, dv;
        s.Ev1Der(s.Domain(0).ParameterAt(i / 16.0), v, p, du, dv, atEnd ? 3 : 1);
        sum += dv.Length();
    }
    return sum / 17;
}

std::vector<std::pair<double, int>> knotsWithMultiplicity(const ON_NurbsSurface& s, int dir)
{
    std::vector<std::pair<double, int>> out;
    const double lo = s.Domain(dir).Min(), hi = s.Domain(dir).Max(), eps = 1e-9 * (hi - lo);
    for (int i = 0; i < s.KnotCount(dir); ++i) {
        const double k = s.Knot(dir, i);
        if (k <= lo + eps || k >= hi - eps) continue;
        if (!out.empty() && std::abs(out.back().first - k) <= eps) ++out.back().second;
        else out.push_back({k, 1});
    }
    return out;
}

// Gives each surface the knots along u the other has.
void shareKnots(ON_NurbsSurface& a, ON_NurbsSurface& b)
{
    const auto ka = knotsWithMultiplicity(a, 0), kb = knotsWithMultiplicity(b, 0);
    const double eps = 1e-9 * a.Domain(0).Length();
    auto into = [&](ON_NurbsSurface& s, const std::vector<std::pair<double, int>>& mine, const std::vector<std::pair<double, int>>& theirs) {
        for (const auto& [k, m] : theirs) {
            int have = 0;
            double at = k;
            for (const auto& [k2, m2] : mine)
                if (std::abs(k2 - k) <= eps) have = m2, at = k2;
            if (m > have) s.InsertKnot(0, at, m);
        }
    };
    into(a, ka, kb);
    into(b, kb, ka);
}

}  // namespace

double edgeGap(const ON_BrepEdge& e1, const ON_BrepEdge& e2)
{
    double far = 0;
    for (int i = 0; i <= 32; ++i) {
        const ON_3dPoint p = e1.PointAt(e1.Domain().ParameterAt(i / 32.0));
        far = std::max(far, p.DistanceTo(e2.PointAt(closestParameter(e2, p))));
        const ON_3dPoint q = e2.PointAt(e2.Domain().ParameterAt(i / 32.0));
        far = std::max(far, q.DistanceTo(e1.PointAt(closestParameter(e1, q))));
    }
    return far;
}

std::string mergeEdgeRefusal(const ON_Brep& b, int edge)
{
    if (b.m_F.Count() != 1) return "A polysurface cannot be merged: Explode it first.";
    if (!b.IsSurface()) return "A trimmed surface cannot be merged yet.";
    if (edge < 0 || edge >= b.m_E.Count()) return "Pick an edge of a surface.";
    if (b.m_E[edge].m_ti.Count() != 1) return "A seam cannot be merged.";
    if (!sideOf(b, edge).ok) return "This edge cannot be merged.";
    ON_NurbsSurface n;
    if (!surfaceForm(b, n)) return "This surface cannot be merged.";
    if (n.IsPeriodic(0) || n.IsPeriodic(1)) return "This surface is periodic: Rebuild it first.";
    return "";
}

MergeResult mergeSurfaces(const ON_Brep& a, int ea, const ON_Brep& b, int eb, bool smooth, double tol)
{
    MergeResult r;
    if (&a == &b) {
        r.why = "Pick an edge of a different surface.";
        return r;
    }
    for (const auto& [brep, edge] : {std::pair<const ON_Brep*, int>{&a, ea}, {&b, eb}}) {
        r.why = mergeEdgeRefusal(*brep, edge);
        if (!r.why.empty()) return r;
    }
    // The edges must lie on each other all along.
    {
        const double far = edgeGap(a.m_E[ea], b.m_E[eb]);
        if (far > tol) {
            char buf[160];
            std::snprintf(buf, sizeof buf, "The edges are up to %.4g apart: bring them together first (MatchSrf).", far);
            r.why = buf;
            return r;
        }
    }
    ON_NurbsSurface A, B;
    if (!arranged(a, ea, true, A) || !arranged(b, eb, false, B)) {
        r.why = "These surfaces cannot be merged.";
        return r;
    }
    // Both running the same way along the edge.
    const double a0 = A.Domain(0).Min(), a1 = A.Domain(0).Max(), vA = A.Domain(1).Max(), vB = B.Domain(1).Min();
    if (A.PointAt(a0, vA).DistanceTo(B.PointAt(B.Domain(0).Min(), vB)) > A.PointAt(a0, vA).DistanceTo(B.PointAt(B.Domain(0).Max(), vB))) B.Reverse(0);
    B.SetDomain(0, a0, a1);
    // The same degrees, the same knots along the edge.
    for (int dir = 0; dir < 2; ++dir) {
        const int d = std::max(A.Degree(dir), B.Degree(dir));
        A.IncreaseDegree(dir, d);
        B.IncreaseDegree(dir, d);
    }
    const bool rational = A.IsRational() || B.IsRational();
    if (rational) {
        A.MakeRational();
        B.MakeRational();
    }
    shareKnots(A, B);
    if (A.CVCount(0) != B.CVCount(0)) {
        r.why = "The edges could not be made to match.";
        return r;
    }
    const int nu = A.CVCount(0), na = A.CVCount(1), nb = B.CVCount(1), p = A.Degree(1);
    // Weights along the shared row must agree: scaling all of B's weights does not change its shape.
    if (rational) {
        double ratio = 0;
        for (int i = 0; i < nu; ++i) {
            const double wa = A.Weight(i, na - 1), wb = B.Weight(i, 0);
            const double q = wa / wb;
            if (i == 0) ratio = q;
            else if (std::abs(q - ratio) > 1e-9 * std::abs(ratio)) {
                r.why = "The weights along the two edges do not match: Rebuild the surfaces first.";
                return r;
            }
        }
        for (int i = 0; i < nu; ++i)
            for (int j = 0; j < nb; ++j) {
                ON_4dPoint c;
                B.GetCV(i, j, c);
                B.SetCV(i, j, ON_4dPoint(c.x * ratio, c.y * ratio, c.z * ratio, c.w * ratio));
            }
    }
    // The edges may run on different parameters: then the shared row is A's, and the difference is reported.
    for (int i = 0; i < nu; ++i) {
        ON_3dPoint pa, pb;
        A.GetCV(i, na - 1, pa);
        B.GetCV(i, 0, pb);
        r.deviation = std::max(r.deviation, pa.DistanceTo(pb));
    }
    // B's parameters across, scaled so both sides of the seam run at the same speed.
    const double speedA = rowSpeed(A, true), speedB = rowSpeed(B, false);
    const ON_Interval vb = B.Domain(1);
    const double length = speedA > 0 ? vb.Length() * speedB / speedA : vb.Length();
    B.SetDomain(1, vA, vA + length);
    // One knot vector across and the rows one after the other, the seam row once.
    ON_NurbsSurface out(3, rational, A.Order(0), A.Order(1), nu, na + nb - 1);
    for (int i = 0; i < A.KnotCount(0); ++i) out.SetKnot(0, i, A.Knot(0, i));
    int k = 0;
    for (int i = 0; i < A.KnotCount(1); ++i) out.SetKnot(1, k++, A.Knot(1, i));
    for (int i = p; i < B.KnotCount(1); ++i) out.SetKnot(1, k++, B.Knot(1, i));
    for (int i = 0; i < nu; ++i) {
        for (int j = 0; j < na; ++j) {
            ON_4dPoint c;
            A.GetCV(i, j, c);
            out.SetCV(i, j, c);
        }
        for (int j = 1; j < nb; ++j) {
            ON_4dPoint c;
            B.GetCV(i, j, c);
            out.SetCV(i, na - 1 + j, c);
        }
    }
    if (smooth && p > 1) {
        if (rational) {
            r.note = "The surfaces have weights: the crease at the seam is kept.";
        } else {
            std::string why;
            double moved = 0, dev = 0;
            // One copy less makes the seam tangent continuous (the knot then repeats degree - 1 times); taking more out
            // would force the curvature to match too, which the few points next to the seam can only do by moving a lot.
            for (int m = 0; m < 1; ++m) {
                if (!removeKnot(out, 1, vA, dev, why)) break;
                moved += dev;
            }
            r.deviation += moved;
        }
    }
    auto brep = std::make_unique<ON_Brep>();
    ON_Surface* made = new ON_NurbsSurface(out);
    if (!brep->Create(made)) {
        delete made;
        r.why = "The merged surface is not valid.";
        return r;
    }
    // The normal of the first surface.
    {
        const ON_Surface* sa = a.m_F[0].SurfaceOf();
        const double u = sa->Domain(0).Mid(), v = sa->Domain(1).Mid();
        ON_3dVector want = sa->NormalAt(u, v);
        if (a.m_F[0].m_bRev) want = -want;
        double s = 0, t = 0;
        nearestOnSurface(out, sa->PointAt(u, v), s, t);
        if (out.NormalAt(s, t) * want < 0) brep->Flip();
    }
    if (!brep->IsValid()) {
        r.why = "The merged surface is not valid.";
        return r;
    }
    r.brep = std::move(brep);
    return r;
}

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "EdgeSrf.h"

#include <algorithm>
#include <cmath>
#include <map>

#include "core/Loft.h"

namespace dn {

namespace {

// The curves in loop order, each running on from the one before; empty with `error` if they do not close.
std::vector<ON_NurbsCurve> loopOrder(const std::vector<const ON_Curve*>& curves, double tol, std::string& error)
{
    std::vector<ON_NurbsCurve> in(curves.size()), out;
    for (size_t i = 0; i < curves.size(); ++i)
        if (!curves[i]->GetNurbForm(in[i])) {
            error = "One of the curves cannot be used.";
            return {};
        }
    std::vector<bool> used(in.size(), false);
    out.push_back(in[0]);
    used[0] = true;
    while (out.size() < in.size()) {
        const ON_3dPoint end = out.back().PointAtEnd();
        bool found = false;
        for (size_t i = 0; i < in.size() && !found; ++i) {
            if (used[i]) continue;
            ON_NurbsCurve c = in[i];
            if (c.PointAtStart().DistanceTo(end) <= tol) found = true;
            else if (c.PointAtEnd().DistanceTo(end) <= tol) {
                c.Reverse();
                found = true;
            }
            if (found) {
                used[i] = true;
                out.push_back(c);
            }
        }
        if (!found) {
            char buf[160];
            std::snprintf(buf, sizeof buf, "The curves do not form a loop: nothing continues from (%.4g, %.4g, %.4g).", end.x, end.y, end.z);
            error = buf;
            return {};
        }
    }
    const ON_3dPoint gapA = out.back().PointAtEnd(), gapB = out.front().PointAtStart();
    if (gapA.DistanceTo(gapB) > tol) {
        char buf[160];
        std::snprintf(buf, sizeof buf, "The curves do not form a loop: a gap at (%.4g, %.4g, %.4g).", gapA.x, gapA.y, gapA.z);
        error = buf;
        return {};
    }
    // Corners exactly shared, ends weighted 1 (so corners agree in every blended part), domains 0..1.
    for (size_t i = 0; i < out.size(); ++i) {
        ON_NurbsCurve& c = out[i];
        const ON_NurbsCurve& next = out[(i + 1) % out.size()];
        c.SetDomain(0.0, 1.0);
        if (c.IsRational()) c.ChangeEndWeights(1.0, 1.0);
        c.SetEndPoint(next.PointAtStart());
    }
    return out;
}

int multiplicity(const ON_NurbsSurface& s, int dir, double v)
{
    int m = 0;
    for (int i = 0; i < s.KnotCount(dir); ++i) m += std::abs(s.Knot(dir, i) - v) <= 1e-12;
    return m;
}

// `s` with the degree and knots of `model` in direction `dir` (its own knots being a subset).
bool matchDir(ON_NurbsSurface& s, int dir, const ON_NurbsCurve& model)
{
    if (s.Degree(dir) < model.Degree() && !s.IncreaseDegree(dir, model.Degree())) return false;
    std::map<double, int> want;
    for (int i = model.Order() - 1; i < model.CVCount(); ++i) {  // interior knots (and their multiplicity)
        const double v = model.Knot(i);
        if (v > 1e-12 && v < 1 - 1e-12) ++want[v];
    }
    for (const auto& [v, m] : want)
        if (multiplicity(s, dir, v) < m && !s.InsertKnot(dir, v, m)) return false;
    return s.CVCount(dir) == model.CVCount();
}

// A surface of degree 1 in v between curves a (v = 0) and b (v = 1) that already match.
ON_NurbsSurface ruled(const ON_NurbsCurve& a, const ON_NurbsCurve& b)
{
    ON_NurbsSurface s(3, true, a.Order(), 2, a.CVCount(), 2);
    for (int i = 0; i < a.KnotCount(); ++i) s.SetKnot(0, i, a.Knot(i));
    s.SetKnot(1, 0, 0.0);
    s.SetKnot(1, 1, 1.0);
    for (int i = 0; i < a.CVCount(); ++i) {
        ON_4dPoint p, q;
        a.GetCV(i, p);
        b.GetCV(i, q);
        s.SetCV(i, 0, p);
        s.SetCV(i, 1, q);
    }
    return s;
}

// Matched copies of two curves (one degree, knots, all rational).
bool matchPair(const ON_NurbsCurve& a, const ON_NurbsCurve& b, ON_NurbsCurve& ma, ON_NurbsCurve& mb)
{
    std::vector<ON_NurbsCurve> m;
    std::string err;
    const ON_Curve* ab[2] = {&a, &b};
    if (!matchSections({ab[0], ab[1]}, m, err) || m.size() != 2) return false;
    ma = m[0];
    mb = m[1];
    ma.MakeRational();
    mb.MakeRational();
    // matchSections may turn the second to run like the first: both must keep their given direction.
    return ma.PointAtStart().DistanceTo(a.PointAtStart()) < 1e-9 && mb.PointAtStart().DistanceTo(b.PointAtStart()) < 1e-9;
}

}  // namespace

EdgeSrfResult edgeSurface(const std::vector<const ON_Curve*>& curves, double tol)
{
    EdgeSrfResult out;
    if (curves.size() < 2 || curves.size() > 4) {
        out.error = "Select 2, 3 or 4 curves.";
        return out;
    }
    if (curves.size() == 2) {
        LoftResult r = loftCurves(curves, LoftStyle::Straight, false, tol);
        if (!r.brep) out.error = r.error;
        out.brep = std::move(r.brep);
        return out;
    }
    std::vector<ON_NurbsCurve> e = loopOrder(curves, tol, out.error);
    if (e.empty()) return out;
    // Sides: bottom B (P00 to P10), right R (P10 to P11), top T (P01 to P11), left L (P00 to P01).
    ON_NurbsCurve B = e[0], R = e[1], T, L;
    if (e.size() == 4) {
        T = e[2];
        T.Reverse();
        L = e[3];
        L.Reverse();
    } else {  // three: the left side is the corner P00 itself
        T = e[2];
        T.Reverse();
    }
    for (ON_NurbsCurve* c : {&B, &R, &T, &L})
        if (c->IsValid()) c->SetDomain(0.0, 1.0);
    ON_NurbsCurve b, t, l, r;
    if (!matchPair(B, T, b, t)) {
        out.error = "The curves could not be matched up.";
        return out;
    }
    if (e.size() == 4) {
        if (!matchPair(L, R, l, r)) {
            out.error = "The curves could not be matched up.";
            return out;
        }
    } else {
        r = R;
        r.MakeRational();
        l = r;  // the same weights, every control point at the corner: the point itself
        const ON_3dPoint corner = B.PointAtStart();
        for (int i = 0; i < l.CVCount(); ++i) {
            const double w = l.Weight(i);
            l.SetCV(i, ON_4dPoint(corner.x * w, corner.y * w, corner.z * w, w));
        }
    }
    // Coons: the ruled surface across B and T, plus the one across L and R, less the bilinear corners.
    ON_NurbsSurface su = ruled(b, t);      // u along B and T
    ON_NurbsSurface sv0 = ruled(l, r);     // u along L and R (to be turned)
    ON_NurbsSurface sv = sv0;
    sv.Transpose();                        // now v along L and R, degree 1 in u
    ON_NurbsSurface c(3, true, 2, 2, 2, 2);
    for (int d = 0; d < 2; ++d) {
        c.SetKnot(d, 0, 0.0);
        c.SetKnot(d, 1, 1.0);
    }
    c.SetCV(0, 0, ON_4dPoint(B.PointAtStart().x, B.PointAtStart().y, B.PointAtStart().z, 1));
    c.SetCV(1, 0, ON_4dPoint(B.PointAtEnd().x, B.PointAtEnd().y, B.PointAtEnd().z, 1));
    c.SetCV(0, 1, ON_4dPoint(T.PointAtStart().x, T.PointAtStart().y, T.PointAtStart().z, 1));
    c.SetCV(1, 1, ON_4dPoint(T.PointAtEnd().x, T.PointAtEnd().y, T.PointAtEnd().z, 1));
    if (!matchDir(su, 1, l) || !matchDir(sv, 0, b) || !matchDir(c, 0, b) || !matchDir(c, 1, l)) {
        out.error = "The curves could not be matched up.";
        return out;
    }
    auto* s = new ON_NurbsSurface(su);
    for (int i = 0; i < s->CVCount(0); ++i)
        for (int j = 0; j < s->CVCount(1); ++j) {
            ON_4dPoint a, bb, cc;
            su.GetCV(i, j, a);
            sv.GetCV(i, j, bb);
            c.GetCV(i, j, cc);
            const ON_4dPoint sum(a.x + bb.x - cc.x, a.y + bb.y - cc.y, a.z + bb.z - cc.z, a.w + bb.w - cc.w);
            if (!(sum.w > 1e-12)) {
                delete s;
                out.error = "These curves give an invalid surface (weights).";
                return out;
            }
            s->SetCV(i, j, sum);
        }
    // All weights 1: store it plainly.
    bool plain = true;
    for (int i = 0; i < s->CVCount(0) && plain; ++i)
        for (int j = 0; j < s->CVCount(1) && plain; ++j) plain = std::abs(s->Weight(i, j) - 1) < 1e-14;
    if (plain) s->MakeNonRational();
    auto brep = std::make_unique<ON_Brep>();
    ON_Surface* srf = s;
    if (!brep->Create(srf) || !brep->IsValid()) {
        delete srf;
        out.error = "These curves give an invalid surface.";
        return out;
    }
    out.brep = std::move(brep);
    return out;
}

}  // namespace dn

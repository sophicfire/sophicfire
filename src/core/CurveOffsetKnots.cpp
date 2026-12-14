// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// OffsetMultiple, RibbonOffset, CSec, RemoveMultiKnot, RebuildCrvNonUniform, InsertLineIntoCrv and FitCurveToSurface
// (docs/commands/curve_offset_knots_more.md).
#include "core/CurveOffsetKnots.h"

#include <algorithm>
#include <cmath>

#include "core/CurveExtras.h"
#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/KnotEdit.h"
#include "core/Rebuild.h"

namespace dn {

namespace {

std::unique_ptr<ON_Curve> subCurve(const ON_Curve& c, double t0, double t1)
{
    if (!(t1 > t0)) return nullptr;
    std::unique_ptr<ON_Curve> d(c.DuplicateCurve());
    if (!d) return nullptr;
    const ON_Interval dom = c.Domain();
    if (t0 <= dom[0] && t1 >= dom[1]) return d;
    if (!d->Trim(ON_Interval(std::max(t0, dom[0]), std::min(t1, dom[1])))) return nullptr;
    return d;
}

// How far `a` strays from `b`, by points of a and their nearest points on b.
double strays(const ON_Curve& a, const ON_Curve& b, int n = 300)
{
    double worst = 0;
    for (int i = 0; i <= n; ++i) {
        const ON_3dPoint p = a.PointAt(a.Domain().ParameterAt(double(i) / n));
        worst = std::max(worst, p.DistanceTo(b.PointAt(closestParameter(b, p))));
    }
    return worst;
}

// The same, both ways.
double distanceBetween(const ON_Curve& a, const ON_Curve& b) { return std::max(strays(a, b), strays(b, a)); }

}  // namespace

// ---------------------------------------------------------------- OffsetMultiple

MultipleOffsets offsetMultiple(const ON_Curve& c, const ON_Plane& plane, double distance, int count, double side, bool both,
                               double tol)
{
    MultipleOffsets r;
    const double sides[2] = {side >= 0 ? 1.0 : -1.0, side >= 0 ? -1.0 : 1.0};
    for (int s = 0; s < (both ? 2 : 1); ++s) {
        for (int i = 1; i <= count; ++i) {
            auto o = offsetCurve(c, plane, sides[s] * distance * i, OffsetCorner::Sharp, tol);
            if (o.curves.empty()) {
                r.why = "Offset stopped after " + std::to_string(i - 1) + " of " + std::to_string(count) +
                        (both ? (s == 0 ? " on the first side" : " on the other side") : "") +
                        (o.why.empty() ? "." : ": " + o.why);
                break;
            }
            for (auto& oc : o.curves) r.curves.push_back(std::move(oc));
            ++r.made[s];
        }
    }
    return r;
}

// ---------------------------------------------------------------- RibbonOffset

Ribbon ribbonOffset(const ON_Curve& c, const ON_Plane& plane, double distance, bool connect, bool surface, double tol)
{
    Ribbon r;
    auto o = offsetCurve(c, plane, distance, OffsetCorner::Sharp, tol);
    if (o.curves.size() != 1) {
        r.why = o.curves.empty() ? (o.why.empty() ? "The curve could not be offset." : o.why)
                                 : "The offset falls apart into pieces; try a smaller distance.";
        return r;
    }
    r.offset = std::move(o.curves[0]);
    // The offset runs the same way as the curve; turned round if it does not (start nearer the curve's end).
    if (!c.IsClosed() && r.offset->PointAtStart().DistanceTo(c.PointAtStart()) > r.offset->PointAtEnd().DistanceTo(c.PointAtStart()))
        r.offset->Reverse();
    if (connect && !c.IsClosed()) {
        r.connectors.push_back(std::make_unique<ON_LineCurve>(c.PointAtStart(), r.offset->PointAtStart()));
        r.connectors.push_back(std::make_unique<ON_LineCurve>(c.PointAtEnd(), r.offset->PointAtEnd()));
    }
    if (surface) r.surface = ruledBetween(c, *r.offset);
    return r;
}

// ---------------------------------------------------------------- CSec

std::vector<double> curvePlaneHits(const ON_Curve& c, const ON_Plane& plane, double tol)
{
    std::vector<double> out;
    const ON_PlaneEquation eq = plane.plane_equation;
    auto f = [&](double t) { return eq.ValueAt(c.PointAt(t)); };
    const int spans = std::max(1, c.SpanCount());
    std::vector<double> sv(size_t(spans) + 1);
    if (!c.GetSpanVector(sv.data())) {
        sv = {c.Domain()[0], c.Domain()[1]};
    }
    std::vector<double> ts;
    for (size_t s = 0; s + 1 < sv.size(); ++s)
        for (int k = 0; k < 48; ++k) ts.push_back(sv[s] + (sv[s + 1] - sv[s]) * k / 48.0);
    ts.push_back(c.Domain()[1]);
    std::vector<double> fs(ts.size());
    for (size_t i = 0; i < ts.size(); ++i) fs[i] = f(ts[i]);
    auto add = [&](double t) {
        for (double u : out)
            if (c.PointAt(u).DistanceTo(c.PointAt(t)) <= tol) return;
        out.push_back(t);
    };
    for (size_t i = 0; i < ts.size(); ++i) {
        if (std::abs(fs[i]) <= tol * 1e-3) {
            add(ts[i]);
            continue;
        }
        if (i + 1 < ts.size() && fs[i] * fs[i + 1] < 0) {
            double lo = ts[i], hi = ts[i + 1], flo = fs[i];
            for (int it = 0; it < 80; ++it) {
                const double mid = 0.5 * (lo + hi), fm = f(mid);
                if ((fm < 0) == (flo < 0)) lo = mid, flo = fm;
                else hi = mid;
            }
            add(0.5 * (lo + hi));
        }
        // Touching without crossing: a smallest |f| between samples that comes within tol.
        if (i > 0 && i + 1 < ts.size() && std::abs(fs[i]) < std::abs(fs[i - 1]) && std::abs(fs[i]) < std::abs(fs[i + 1]) &&
            fs[i - 1] * fs[i + 1] > 0 && fs[i] * fs[i - 1] > 0) {
            double lo = ts[i - 1], hi = ts[i + 1];
            for (int it = 0; it < 80; ++it) {
                const double m1 = lo + (hi - lo) / 3, m2 = hi - (hi - lo) / 3;
                if (std::abs(f(m1)) < std::abs(f(m2))) hi = m2;
                else lo = m1;
            }
            const double t = 0.5 * (lo + hi);
            if (std::abs(f(t)) <= tol) add(t);
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::unique_ptr<ON_Curve> crossSection(const std::vector<const ON_Curve*>& rails, const ON_3dPoint& a, const ON_3dPoint& b,
                                       const ON_3dVector& view, double tol, std::vector<int>& missed)
{
    missed.clear();
    ON_3dVector x = b - a;
    ON_3dVector n = ON_CrossProduct(x, view);
    if (!x.Unitize() || !n.Unitize()) {
        for (int i = 0; i < int(rails.size()); ++i) missed.push_back(i);
        return nullptr;
    }
    ON_Plane plane(a, x, ON_CrossProduct(n, x));
    const ON_Line seg(a, b);
    std::vector<ON_3dPoint> pts;
    for (int i = 0; i < int(rails.size()); ++i) {
        const auto hits = curvePlaneHits(*rails[size_t(i)], plane, tol);
        if (hits.empty()) {
            missed.push_back(i);
            continue;
        }
        // The crossing nearest the drawn segment.
        ON_3dPoint best = ON_3dPoint::UnsetPoint;
        double bestD = ON_DBL_MAX;
        for (double t : hits) {
            const ON_3dPoint p = rails[size_t(i)]->PointAt(t);
            double s = 0;
            seg.ClosestPointTo(p, &s);
            const double d = p.DistanceTo(seg.PointAt(std::clamp(s, 0.0, 1.0)));
            if (d < bestD) bestD = d, best = p;
        }
        pts.push_back(best);
    }
    if (!missed.empty() || pts.size() < 2) return nullptr;
    if (pts.size() == 2) return std::make_unique<ON_LineCurve>(pts[0], pts[1]);
    return curveThroughPoints(pts, 3, false);
}

// ---------------------------------------------------------------- RemoveMultiKnot

MultiKnotResult removeMultiKnots(const ON_Curve& c, double tol)
{
    MultiKnotResult r;
    auto orig = curveForm(c);
    if (!orig) {
        r.why = "The curve has no NURBS form.";
        return r;
    }
    if (orig->IsRational()) {
        r.why = "The curve has weights; its knots are left.";
        return r;
    }
    auto multiplicity = [](const ON_NurbsCurve& n, double t) {
        int m = 0;
        const double eps = 1e-12 * std::max(1.0, n.Domain().Length());
        for (int k = 0; k < n.KnotCount(); ++k)
            if (std::abs(n.Knot(k) - t) <= eps) ++m;
        return m;
    };
    ON_NurbsCurve cur(*orig);
    for (double t : interiorKnots(*orig)) {
        const int m = multiplicity(cur, t);
        if (m < 2) continue;
        // As many copies as keep the shape (all but one if they can go; else fewer, a corner kept as it is).
        bool taken = false;
        for (int copies = m - 1; copies >= 1 && !taken; --copies) {
            ON_NurbsCurve trial(cur);
            bool ok = true;
            for (int i = 0; i < copies && ok; ++i) {
                double dev = 0;
                std::string why;
                ok = removeKnot(trial, t, dev, why);
            }
            const double d = ok ? distanceBetween(trial, *orig) : ON_DBL_MAX;
            if (!ok || d > tol) continue;
            taken = true;
            r.removed += copies;
            if (copies < m - 1) ++r.kept;
            r.deviation = std::max(r.deviation, d);
            cur = trial;
        }
        if (!taken) ++r.kept;
    }
    if (r.removed == 0) {
        r.why = r.kept ? "Every repeated knot would change the shape more than the tolerance; none was removed."
                       : "The curve has no repeated interior knots.";
        return r;
    }
    r.curve = std::make_unique<ON_NurbsCurve>(cur);
    return r;
}

// ---------------------------------------------------------------- RebuildCrvNonUniform

namespace {

struct PieceFit {
    std::vector<double> s;          // sample positions (length along the piece, 0..L)
    std::vector<ON_3dPoint> p;      // the piece's points there
    std::vector<double> breaks;     // knots (single) over 0..L
    std::unique_ptr<ON_NurbsCurve> fit;
    std::vector<double> spanError;  // the largest miss in each span
    ON_3dVector t0, t1;             // the directions at its ends, kept
};

ON_3dVector unitTangentAt(const ON_Curve& c, double t, bool fromBelow)
{
    ON_3dPoint p;
    ON_3dVector d;
    c.Ev1Der(t, p, d, fromBelow ? -1 : 1);
    d.Unitize();
    return d;
}

bool fitPiece(PieceFit& f)
{
    f.fit = fitCurveToSamplesWithBreaks(f.s, f.p, f.breaks, 3);
    if (!f.fit) return false;
    const int last = f.fit->CVCount() - 1;
    f.fit->SetCV(0, f.p.front());
    f.fit->SetCV(last, f.p.back());
    // The second and second-last control points on the end directions: the piece leaves and arrives as the curve did.
    if (last >= 3) {
        ON_3dPoint q;
        f.fit->GetCV(1, q);
        f.fit->SetCV(1, f.p.front() + std::max((q - f.p.front()) * f.t0, 1e-9) * f.t0);
        f.fit->GetCV(last - 1, q);
        f.fit->SetCV(last - 1, f.p.back() - std::max((f.p.back() - q) * f.t1, 1e-9) * f.t1);
    }
    f.spanError.assign(f.breaks.size() - 1, 0.0);
    size_t span = 0;
    for (size_t k = 0; k < f.s.size(); ++k) {
        while (span + 2 < f.breaks.size() && f.s[k] > f.breaks[span + 1]) ++span;
        f.spanError[span] = std::max(f.spanError[span], f.fit->PointAt(f.s[k]).DistanceTo(f.p[k]));
    }
    return true;
}

}  // namespace

NonUniformResult rebuildNonUniform(const ON_Curve& c, int maxPoints, double tol, double docTol)
{
    NonUniformResult r;
    tol = std::max(tol, docTol);
    // Pieces between sharp corners and places where the bending jumps (an arc running into a line): a smooth cubic
    // cannot follow a jump in bending, so each side is fitted on its own, the two kept tangent where they meet.
    std::vector<double> cuts{c.Domain()[0]};
    {
        double t = c.Domain()[0];
        int hint = 0;
        double next = 0;
        while (c.GetNextDiscontinuity(ON::continuity::G2_locus_continuous, t, c.Domain()[1], &next, &hint, nullptr,
                                      std::cos(ON_PI / 180), 1e-3) &&
               next > t && next < c.Domain()[1]) {
            cuts.push_back(next);
            t = next;
        }
    }
    cuts.push_back(c.Domain()[1]);
    std::vector<PieceFit> pieces;
    for (size_t i = 0; i + 1 < cuts.size(); ++i) {
        auto piece = subCurve(c, cuts[i], cuts[i + 1]);
        if (!piece) continue;
        const double L = arcLength(*piece, piece->Domain()[0], piece->Domain()[1]);
        if (!(L > docTol)) continue;
        PieceFit f;
        const int n = 2000;
        std::vector<double> lengths;
        for (int k = 0; k <= n; ++k) lengths.push_back(L * k / n);
        const auto ts = parametersAtLengths(*piece, lengths);
        for (int k = 0; k <= n; ++k) f.s.push_back(lengths[size_t(k)]), f.p.push_back(piece->PointAt(ts[size_t(k)]));
        f.breaks = {0.0, L};
        f.t0 = unitTangentAt(*piece, piece->Domain()[0], false);
        f.t1 = unitTangentAt(*piece, piece->Domain()[1], true);
        pieces.push_back(std::move(f));
    }
    if (pieces.empty()) {
        r.why = "The curve is too short.";
        return r;
    }
    const int least = int(pieces.size()) * 4;
    if (maxPoints < least) {
        r.why = "MaxPointCount must be at least " + std::to_string(least) + " for this curve.";
        return r;
    }
    auto pointsNow = [&] {
        int n = 0;
        for (const auto& f : pieces) n += int(f.breaks.size()) + 2;
        return n;
    };
    // Each round splits only the spans that miss by the most (within a factor of the worst): a span missing because its
    // neighbour bends (the fit is smooth across them) is left until that neighbour has its knots.
    for (int round = 0; round < 1000; ++round) {
        struct Bad {
            double err;
            size_t piece, span;
        };
        std::vector<Bad> bad;
        double worstErr = 0;
        for (size_t i = 0; i < pieces.size(); ++i) {
            if (!fitPiece(pieces[i])) {
                r.why = "The curve could not be fitted.";
                return r;
            }
            for (double e : pieces[i].spanError) worstErr = std::max(worstErr, e);
        }
        const double over = std::max(0.9 * tol, 0.3 * worstErr);
        for (size_t i = 0; i < pieces.size(); ++i)
            for (size_t s = 0; s < pieces[i].spanError.size(); ++s)
                if (pieces[i].spanError[s] > over) bad.push_back({pieces[i].spanError[s], i, s});
        if (worstErr <= 0.9 * tol || bad.empty()) break;
        const int room = maxPoints - pointsNow();
        if (room <= 0) {
            r.withinTolerance = false;
            break;
        }
        std::sort(bad.begin(), bad.end(), [](const Bad& a, const Bad& b) { return a.err > b.err; });
        if (int(bad.size()) > room) bad.resize(size_t(room));
        // Split the spans from the back so the indices stay good.
        std::sort(bad.begin(), bad.end(), [](const Bad& a, const Bad& b) { return a.piece != b.piece ? a.piece < b.piece : a.span > b.span; });
        for (const Bad& b : bad) {
            auto& br = pieces[b.piece].breaks;
            br.insert(br.begin() + long(b.span) + 1, 0.5 * (br[b.span] + br[b.span + 1]));
        }
    }
    // Put the pieces together, each over its running length along the whole curve (knot values are lengths).
    std::vector<std::unique_ptr<ON_Curve>> parts;
    double at = 0;
    for (auto& f : pieces) {
        if (!f.fit) fitPiece(f);
        const double L = f.breaks.back();
        f.fit->SetDomain(at, at + L);
        at += L;
        parts.emplace_back(f.fit.release());
    }
    std::unique_ptr<ON_Curve> joined;
    if (parts.size() == 1) {
        joined = std::move(parts[0]);
    } else {
        auto pc = curveFromSegments(std::move(parts), c.IsClosed());
        auto n = std::make_unique<ON_NurbsCurve>();
        if (pc && pc->GetNurbForm(*n)) joined = std::move(n);
        else joined = std::move(pc);
    }
    if (!joined || !joined->IsValid()) {
        r.why = "The rebuilt curve came out invalid.";
        return r;
    }
    if (const auto* n = ON_NurbsCurve::Cast(joined.get())) r.points = n->CVCount();
    r.deviation = distanceBetween(*joined, c);
    r.curve = std::move(joined);
    return r;
}

// ---------------------------------------------------------------- InsertLineIntoCrv

namespace {

// A cubic leaving p0 along d0 and arriving at p1 along d1 (unit directions).
std::unique_ptr<ON_Curve> tangentBlend(const ON_3dPoint& p0, const ON_3dVector& d0, const ON_3dPoint& p1, const ON_3dVector& d1)
{
    const double k = p0.DistanceTo(p1) / 3;
    if (!(k > ON_ZERO_TOLERANCE)) return nullptr;
    ON_BezierCurve bz(3, false, 4);
    bz.SetCV(0, p0);
    bz.SetCV(1, p0 + k * d0);
    bz.SetCV(2, p1 - k * d1);
    bz.SetCV(3, p1);
    auto n = std::make_unique<ON_NurbsCurve>();
    if (!bz.GetNurbForm(*n)) return nullptr;
    return n;
}

}  // namespace

std::unique_ptr<ON_Curve> insertLineIntoCurve(const ON_Curve& c, double t0, double t1, bool blend, double tol, std::string& why)
{
    if (t0 > t1) std::swap(t0, t1);
    const ON_Interval dom = c.Domain();
    const bool closed = c.IsClosed();
    const ON_3dPoint A = c.PointAt(t0), B = c.PointAt(t1);
    ON_3dVector dir = B - A;
    const double gap = dir.Length();
    if (!(gap > tol) || !dir.Unitize()) {
        why = "The two points are the same.";
        return nullptr;
    }
    if (!closed && t0 <= dom[0] + 1e-12 * dom.Length() && t1 >= dom[1] - 1e-12 * dom.Length()) {
        why = "The whole curve would become the line; pick points inside it.";
        return nullptr;
    }
    // The pieces of the curve that stay, before A and after B (a closed curve: one piece, from B round to A).
    const double total = arcLength(c, dom[0], dom[1]);
    const double toA = arcLength(c, dom[0], t0), toB = arcLength(c, dom[0], t1);
    auto at = [&](double len) {
        if (closed) len = std::fmod(std::fmod(len, total) + total, total);
        return parametersAtLengths(c, {std::clamp(len, 0.0, total)})[0];
    };
    // How much of the curve each blend takes on its side: a quarter of the line's length, at most half of what is left
    // there (a closed curve's other side is shared by both blends). An end with nothing before it has no blend.
    double hA = 0, hB = 0;
    if (blend) {
        if (closed) {
            hA = hB = std::min(0.25 * gap, 0.25 * (total - (toB - toA)));
        } else {
            hA = std::min(0.25 * gap, 0.5 * toA);
            hB = std::min(0.25 * gap, 0.5 * (total - toB));
        }
    }
    const double ta = hA > tol ? at(toA - hA) : t0;
    const double tb = hB > tol ? at(toB + hB) : t1;

    std::vector<std::unique_ptr<ON_Curve>> segs;
    auto push = [&](std::unique_ptr<ON_Curve> s) {
        if (s && s->PointAtStart().DistanceTo(s->PointAtEnd()) > ON_ZERO_TOLERANCE) segs.push_back(std::move(s));
    };
    std::unique_ptr<ON_Curve> blendA, blendB;
    if (hA > tol) {
        blendA = tangentBlend(c.PointAt(ta), unitTangentAt(c, ta, true), A, dir);
        if (!blendA) {
            why = "The blend before the line could not be made.";
            return nullptr;
        }
    }
    if (hB > tol) {
        blendB = tangentBlend(B, dir, c.PointAt(tb), unitTangentAt(c, tb, false));
        if (!blendB) {
            why = "The blend after the line could not be made.";
            return nullptr;
        }
    }
    if (closed) {
        // Line, blend out, the curve from tb round past the seam to ta, blend in.
        push(std::make_unique<ON_LineCurve>(A, B));
        push(std::move(blendB));
        if (tb < ta) {
            push(subCurve(c, tb, ta));
        } else {
            push(subCurve(c, tb, dom[1]));
            push(subCurve(c, dom[0], ta));
        }
        push(std::move(blendA));
    } else {
        if (ta > dom[0]) push(subCurve(c, dom[0], ta));
        push(std::move(blendA));
        push(std::make_unique<ON_LineCurve>(A, B));
        push(std::move(blendB));
        if (tb < dom[1]) push(subCurve(c, tb, dom[1]));
    }
    auto pc = std::make_unique<ON_PolyCurve>();
    for (auto& s : segs) {
        if (pc->Count() == 0) pc->Append(s.release());
        else pc->AppendAndMatch(s.release());
    }
    if (pc->Count() == 0 || !pc->IsValid()) {
        why = "The curve with the line came out invalid.";
        return nullptr;
    }
    return pc;
}

// ---------------------------------------------------------------- FitCurveToSurface

namespace {

// The nearest point of s to p, by a coarse grid then Newton: its (u, v).
void nearestUnseeded(const ON_Surface& s, const ON_3dPoint& p, double& u, double& v)
{
    const ON_Interval du = s.Domain(0), dv = s.Domain(1);
    double best = ON_DBL_MAX;
    for (int i = 0; i <= 24; ++i)
        for (int j = 0; j <= 24; ++j) {
            const double a = du.ParameterAt(i / 24.0), b = dv.ParameterAt(j / 24.0);
            const double d = s.PointAt(a, b).DistanceTo(p);
            if (d < best) best = d, u = a, v = b;
        }
    nearestOnSurfaceSeeded(s, p, u, v);
}

}  // namespace

FitToSurfaceResult fitCurveToSurface(const ON_Curve& c, const ON_Surface& srf, double tol)
{
    FitToSurfaceResult r;
    // The curve's nearest places on the surface along it, each found from the one before (a walk), kept as seeds.
    const int n = 256;
    const ON_Interval dom = c.Domain();
    std::vector<double> ts(size_t(n) + 1);
    std::vector<ON_2dPoint> uv(size_t(n) + 1);
    double u = 0, v = 0;
    nearestUnseeded(srf, c.PointAtStart(), u, v);
    for (int k = 0; k <= n; ++k) {
        ts[size_t(k)] = dom.ParameterAt(double(k) / n);
        const ON_3dPoint p = c.PointAt(ts[size_t(k)]);
        // A jump (the walk lost on a closed surface): start that point afresh.
        double uu = u, vv = v;
        const double seeded = nearestOnSurfaceSeeded(srf, p, uu, vv);
        double fu = 0, fv = 0;
        nearestUnseeded(srf, p, fu, fv);
        if (srf.PointAt(fu, fv).DistanceTo(p) < seeded - tol) uu = fu, vv = fv;
        u = uu, v = vv;
        uv[size_t(k)] = ON_2dPoint(u, v);
    }
    auto onSurface = [&](double t, ON_3dPoint& out) {
        const double x = std::clamp((t - dom[0]) / dom.Length(), 0.0, 1.0) * n;
        const size_t k = size_t(std::lround(x));
        double a = uv[k].x, b = uv[k].y;
        nearestOnSurfaceSeeded(srf, c.PointAt(t), a, b);
        out = srf.PointAt(a, b);
        return out.IsValid();
    };
    auto fit = fitPointFunction(onSurface, dom[0], dom[1], tol);
    if (!fit) {
        r.why = "The curve could not be fitted to the surface.";
        return r;
    }
    // How far the result lies from the surface (its points' nearest places, seeded from the walk).
    for (int i = 0; i <= 400; ++i) {
        const ON_3dPoint p = fit->PointAt(fit->Domain().ParameterAt(i / 400.0));
        const size_t k = size_t(std::lround(double(i) / 400 * n));
        double a = uv[k].x, b = uv[k].y;
        r.deviation = std::max(r.deviation, nearestOnSurfaceSeeded(srf, p, a, b));
    }
    r.curves.push_back(std::move(fit));
    return r;
}

}  // namespace dn

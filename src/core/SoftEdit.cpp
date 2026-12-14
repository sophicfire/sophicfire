// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SoftEdit.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/CurveMath.h"
#include "core/OffsetSrf.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

// Lengths along a curve at parameters (a fine polyline of it), and the length at any parameter.
struct Lengths {
    std::vector<double> ts, len;
    explicit Lengths(const ON_Curve& c)
    {
        const int n = 2000;
        const ON_Interval d = c.Domain();
        ts.resize(n + 1);
        len.assign(n + 1, 0.0);
        ON_3dPoint prev = c.PointAt(d.Min());
        for (int i = 0; i <= n; ++i) {
            ts[size_t(i)] = d.ParameterAt(double(i) / n);
            const ON_3dPoint p = c.PointAt(ts[size_t(i)]);
            if (i) len[size_t(i)] = len[size_t(i - 1)] + p.DistanceTo(prev);
            prev = p;
        }
    }
    double total() const { return len.back(); }
    double at(double t) const
    {
        size_t i = size_t(std::max<ptrdiff_t>(1, std::lower_bound(ts.begin(), ts.end(), t) - ts.begin()));
        i = std::min(i, ts.size() - 1);
        const double s = ts[i] > ts[i - 1] ? std::clamp((t - ts[i - 1]) / (ts[i] - ts[i - 1]), 0.0, 1.0) : 0;
        return (1 - s) * len[i - 1] + s * len[i];
    }
};

double smoother(double x)  // 0 at 0, 1 at 1, flat at both
{
    x = std::clamp(x, 0.0, 1.0);
    return x * x * x * (x * (6 * x - 15) + 10);
}

double greville(const ON_NurbsCurve& n, int i) { return ON_GrevilleAbcissa(n.Order(), n.Knot() + i); }

}  // namespace

double curveLength(const ON_Curve& c) { return Lengths(c).total(); }

SoftEditResult softEditCurve(const ON_Curve& c, const ON_3dPoint& at, const ON_3dVector& move, double length, bool fixEnds)
{
    SoftEditResult r;
    auto n = std::make_unique<ON_NurbsCurve>();
    if (!c.GetNurbForm(*n)) {
        r.why = "That curve could not be edited.";
        return r;
    }
    if (move.Length() <= 0) {
        r.curve = std::move(n);
        return r;
    }
    if (!(length > 0)) {
        r.why = "The length is a number greater than 0.";
        return r;
    }
    if (n->Degree() < 3) n->IncreaseDegree(3);  // a bump made of straight pieces otherwise (corners stay corners)
    const bool closed = c.IsClosed(), periodic = n->IsPeriodic();
    const double t = closestParameter(*n, at);
    const Lengths L(*n);
    const double total = L.total(), s0 = L.at(t);
    auto distance = [&](double s) {
        double d = std::abs(s - s0);
        if (closed) d = std::min(d, total - d);
        return d;
    };
    // Spans short enough within reach (none longer than a quarter of it): a long span there would carry the bump far
    // past the reach (a control point governs up to four spans), and too few points would make it lumpy.
    if (!periodic) {
        for (int added = 0; added < 64; ++added) {
            int best = -1;
            double bestLen = 0.25 * length;
            for (int k = n->Order() - 2; k < n->KnotCount() - n->Order() + 1; ++k) {
                const double a = n->Knot(k), b = n->Knot(k + 1);
                if (b <= a) continue;
                const double la = L.at(a), lb = L.at(b);
                // Within reach, and the spans the control points near its edge reach into (up to two quarters on).
                const bool touches = distance(la) < 1.5 * length || distance(lb) < 1.5 * length || (la <= s0 && s0 <= lb);
                if (touches && lb - la > bestLen) bestLen = lb - la, best = k;
            }
            if (best < 0 || !n->InsertKnot(0.5 * (n->Knot(best) + n->Knot(best + 1)), 1)) break;
            ++r.knotsAdded;
        }
    }
    // Each control point's share, by the distance along the curve of the place it governs.
    const int m = periodic ? n->CVCount() - n->Degree() : n->CVCount();
    std::vector<double> share(static_cast<size_t>(m));
    for (int i = 0; i < m; ++i) {
        double g = greville(*n, i);
        if (periodic) {
            const ON_Interval d = n->Domain();
            g = d.Min() + std::fmod(g - d.Min() + 10 * d.Length(), d.Length());
        }
        share[size_t(i)] = smoother(1 - distance(L.at(g)) / length);
    }
    if (fixEnds && !closed) share.front() = share.back() = 0;
    auto moved = [&](double scale) {
        auto out = std::make_unique<ON_NurbsCurve>(*n);
        for (int i = 0; i < out->CVCount(); ++i) {
            const double f = scale * share[size_t(periodic ? i % m : i)];
            if (f == 0) continue;
            ON_4dPoint h;
            out->GetCV(i, h);
            const double w = out->IsRational() ? h.w : 1.0;
            const ON_3dVector v = f * w * move;
            out->SetCV(i, ON_4dPoint(h.x + v.x, h.y + v.y, h.z + v.z, out->IsRational() ? h.w : 1.0));
        }
        return out;
    };
    // The point at t moves by a share of `move` (the control points' influences overlap): scaled so it lands exactly.
    const ON_3dPoint before = n->PointAt(t);
    const double got = ((moved(1)->PointAt(t) - before) * move) / (move * move);
    if (!(got > 1e-9)) {
        r.why = "That point cannot be moved there (nothing within reach moves it).";
        return r;
    }
    r.curve = moved(1 / got);
    return r;
}

// ---- surfaces

namespace {

// Lengths along one direction of a surface through a point: the line of the surface there, measured.
struct LineLengths {
    std::unique_ptr<ON_Curve> line;
    std::unique_ptr<Lengths> L;
    bool closed = false;
    double at0 = 0;
    LineLengths(const ON_Surface& s, int dir, double other, double here)
    {
        // IsoCurve(0, v): u varies; IsoCurve(1, u): v varies.
        line.reset(s.IsoCurve(dir, other));
        if (line) {
            L = std::make_unique<Lengths>(*line);
            closed = s.IsClosed(dir);
            at0 = L->at(here);
        }
    }
    double distance(double t) const
    {
        if (!L) return 0;
        double d = std::abs(L->at(t) - at0);
        if (closed) d = std::min(d, L->total() - d);
        return d;
    }
};

double grevilleOf(const ON_NurbsSurface& s, int dir, int i)
{
    return ON_GrevilleAbcissa(s.Order(dir), s.Knot(dir) + i);
}

}  // namespace

double defaultSurfaceReach(const ON_Brep& b)
{
    if (b.m_F.Count() != 1) return 1;
    const ON_Surface* s = b.m_F[0].SurfaceOf();
    if (!s) return 1;
    const ON_Interval u = s->Domain(0), v = s->Domain(1);
    std::unique_ptr<ON_Curve> a(s->IsoCurve(0, v.Mid())), c(s->IsoCurve(1, u.Mid()));
    const double la = a ? curveLength(*a) : 0, lc = c ? curveLength(*c) : 0;
    const double shorter = std::min(la > 0 ? la : lc, lc > 0 ? lc : la);
    return shorter > 0 ? 0.25 * shorter : 1;
}

ON_3dVector surfaceNormalNear(const ON_Brep& b, const ON_3dPoint& at)
{
    if (b.m_F.Count() < 1) return ON_3dVector::ZAxis;
    const ON_BrepFace& f = b.m_F[0];
    double u = 0, v = 0;
    const ON_Surface* s = f.SurfaceOf();
    if (!s) return ON_3dVector::ZAxis;
    nearestOnSurface(*s, at, u, v);
    ON_3dVector n = f.NormalAt(u, v);
    if (f.m_bRev) n = -n;
    return n;
}

SoftEditSrfResult softEditSurface(const ON_Brep& b, const ON_3dPoint& at, const ON_3dVector& move, double length, bool fixEdges,
                                  double tol)
{
    SoftEditSrfResult r;
    if (b.m_F.Count() != 1) {
        r.why = "Pick a single surface: a face of a polysurface would come apart from its neighbours (ExtractSrf it first).";
        return r;
    }
    if (!(length > 0)) {
        r.why = "The length is a number greater than 0.";
        return r;
    }
    const ON_Surface* s = b.m_F[0].SurfaceOf();
    if (!s) return r;
    auto n = std::make_unique<ON_NurbsSurface>();
    const int form = s->GetNurbForm(*n);
    if (!form) {
        r.why = "That surface could not be edited.";
        return r;
    }
    for (int dir = 0; dir < 2; ++dir)
        if (n->Degree(dir) < 3) n->IncreaseDegree(dir, 3);  // a plane would bulge in flat facets otherwise
    double u0 = 0, v0 = 0;
    nearestOnSurface(*n, at, u0, v0);
    const LineLengths alongU(*n, 0, v0, u0), alongV(*n, 1, u0, v0);
    // Rows of knots where spans within reach are long (each direction on its own), as for curves.
    for (int dir = 0; dir < 2; ++dir) {
        if (n->IsPeriodic(dir)) continue;
        const LineLengths& along = dir == 0 ? alongU : alongV;
        const double here = dir == 0 ? u0 : v0;
        for (int added = 0; added < 64; ++added) {
            int best = -1;
            double bestLen = 0.25 * length;
            for (int k = n->Order(dir) - 2; k < n->KnotCount(dir) - n->Order(dir) + 1; ++k) {
                const double a = n->Knot(dir, k), c = n->Knot(dir, k + 1);
                if (c <= a || !along.L) continue;
                const double la = along.L->at(a), lc = along.L->at(c);
                const bool touches = along.distance(a) < 1.5 * length || along.distance(c) < 1.5 * length || (a <= here && here <= c);
                if (touches && lc - la > bestLen) bestLen = lc - la, best = k;
            }
            if (best < 0 || !n->InsertKnot(dir, 0.5 * (n->Knot(dir, best) + n->Knot(dir, best + 1)), 1)) break;
            ++r.rowsAdded;
        }
    }
    const bool perU = n->IsPeriodic(0), perV = n->IsPeriodic(1);
    const int mu = perU ? n->CVCount(0) - n->Degree(0) : n->CVCount(0);
    const int mv = perV ? n->CVCount(1) - n->Degree(1) : n->CVCount(1);
    auto wrapped = [](double g, const ON_Interval& d, bool per) {
        return per ? d.Min() + std::fmod(g - d.Min() + 10 * d.Length(), d.Length()) : g;
    };
    std::vector<double> share(static_cast<size_t>(mu * mv), 0.0);
    for (int i = 0; i < mu; ++i) {
        const double du = alongU.distance(wrapped(grevilleOf(*n, 0, i), n->Domain(0), perU));
        for (int j = 0; j < mv; ++j) {
            const double dv = alongV.distance(wrapped(grevilleOf(*n, 1, j), n->Domain(1), perV));
            double f = smoother(1 - std::sqrt(du * du + dv * dv) / length);
            if (fixEdges && ((!perU && !n->IsClosed(0) && (i == 0 || i == mu - 1)) || (!perV && !n->IsClosed(1) && (j == 0 || j == mv - 1))))
                f = 0;
            share[size_t(i * mv + j)] = f;
        }
    }
    auto moved = [&](double scale) {
        auto out = std::make_unique<ON_NurbsSurface>(*n);
        for (int i = 0; i < out->CVCount(0); ++i)
            for (int j = 0; j < out->CVCount(1); ++j) {
                const double f = scale * share[size_t((perU ? i % mu : i) * mv + (perV ? j % mv : j))];
                if (f == 0) continue;
                ON_4dPoint h;
                out->GetCV(i, j, h);
                const double w = out->IsRational() ? h.w : 1.0;
                const ON_3dVector d = f * w * move;
                out->SetCV(i, j, ON_4dPoint(h.x + d.x, h.y + d.y, h.z + d.z, w));
            }
        return out;
    };
    if (move.Length() <= 0) {
        r.why = "The point is not moved.";
        return r;
    }
    const ON_3dPoint before = n->PointAt(u0, v0);
    const double got = ((moved(1)->PointAt(u0, v0) - before) * move) / (move * move);
    if (!(got > 1e-9)) {
        r.why = "That point cannot be moved there (nothing within reach moves it).";
        return r;
    }
    std::unique_ptr<ON_Surface> result(moved(1 / got).release());
    if (form == 1) {
        r.brep = replaceSurface(b, std::move(result), tol);
    } else {
        // The NURBS form runs on other parameters (a revolved surface): the trims follow.
        r.brep = replaceSurfaceRemapped(b, std::move(result),
                                        [s](double u, double v) {
                                            double a = u, c = v;
                                            s->GetNurbFormParameterFromSurfaceParameter(u, v, &a, &c);
                                            return ON_2dPoint(a, c);
                                        },
                                        tol);
    }
    if (!r.brep) r.why = "The edited surface could not be made.";
    return r;
}

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ShrinkSrf.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace dn {

namespace {

int cvCount(const ON_Surface& s)
{
    ON_NurbsSurface n;
    return s.GetNurbForm(n) ? n.CVCount(0) * n.CVCount(1) : 0;
}

// The box the face's trims take in (u, v).
bool trimBox(const ON_BrepFace& f, ON_Interval& u, ON_Interval& v)
{
    ON_BoundingBox box;
    const ON_Brep* b = f.Brep();
    for (int li = 0; li < f.m_li.Count(); ++li) {
        const ON_BrepLoop& loop = b->m_L[f.m_li[li]];
        for (int k = 0; k < loop.m_ti.Count(); ++k)
            if (const ON_Curve* c = b->m_T[loop.m_ti[k]].TrimCurveOf()) c->GetBoundingBox(box, true);
    }
    if (!box.IsValid()) return false;
    u.Set(box.m_min.x, box.m_max.x);
    v.Set(box.m_min.y, box.m_max.y);
    return true;
}

// `want` widened to the surface's knots in that direction just outside it (the largest at or below its start, the
// smallest at or above its end).
ON_Interval toKnots(const ON_Surface& s, int dir, const ON_Interval& want)
{
    const int spans = s.SpanCount(dir);
    std::vector<double> k(size_t(std::max(spans, 0) + 1));
    if (spans < 1 || !s.GetSpanVector(dir, k.data())) return s.Domain(dir);
    const double eps = 1e-9 * (k.back() - k.front());
    double lo = k.front(), hi = k.back();
    for (double x : k)
        if (x <= want.Min() + eps) lo = x;
    for (auto it = k.rbegin(); it != k.rend(); ++it)
        if (*it >= want.Max() - eps) hi = *it;
    return ON_Interval(lo, hi);
}

}  // namespace

ShrinkResult shrinkTrimmedFaces(const ON_Brep& b, bool toEdge)
{
    ShrinkResult r;
    auto out = std::make_unique<ON_Brep>(b);
    for (int fi = 0; fi < out->m_F.Count(); ++fi) {
        ON_BrepFace& f = out->m_F[fi];
        const ON_Surface* s = f.SurfaceOf();
        if (!s) continue;
        ON_Interval u, v;
        if (!trimBox(f, u, v)) continue;
        ON_Interval want[2] = {u, v};
        ON_Interval cut[2];
        bool shrinks = false;
        for (int dir = 0; dir < 2; ++dir) {
            const ON_Interval d = s->Domain(dir);
            ON_Interval w(std::max(d.Min(), want[dir].Min()), std::min(d.Max(), want[dir].Max()));
            cut[dir] = toEdge ? w : toKnots(*s, dir, w);
            const double eps = 1e-9 * d.Length();
            if (cut[dir].Min() > d.Min() + eps || cut[dir].Max() < d.Max() - eps) shrinks = true;
            else cut[dir] = d;
        }
        if (!shrinks) continue;
        std::unique_ptr<ON_Surface> ns(s->DuplicateSurface());
        bool ok = true;
        for (int dir = 0; dir < 2 && ok; ++dir)
            if (cut[dir] != s->Domain(dir)) ok = ns->Trim(dir, cut[dir]);
        if (!ok || !ns->IsValid()) continue;
        r.before += cvCount(*s);
        r.after += cvCount(*ns);
        const int si = out->AddSurface(ns.release());
        f.m_si = si;
        f.SetProxySurface(out->m_S[si]);
        f.ClearBoundingBox();
        ++r.faces;
    }
    if (!r.faces) return r;
    out->Compact();
    out->SetTrimIsoFlags();
    out->ClearBoundingBox();
    r.brep = std::move(out);
    return r;
}

}  // namespace dn

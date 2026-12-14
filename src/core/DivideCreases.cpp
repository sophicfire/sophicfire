// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "DivideCreases.h"

#include <algorithm>
#include <cmath>

#include "core/SurfaceTools.h"

namespace dn {

namespace {

// The bending across the line (along direction dir) at (u, v), from one side (quadrant).
double bendAcross(const ON_Surface& s, int dir, double u, double v, int quadrant)
{
    ON_3dPoint p;
    ON_3dVector du, dv, duu, duv, dvv;
    if (!s.Ev2Der(u, v, p, du, dv, duu, duv, dvv, quadrant)) return 0;
    const ON_3dVector d1 = dir == 0 ? du : dv, d2 = dir == 0 ? duu : dvv;
    const double l = d1.Length();
    if (!(l > 1e-14)) return 0;
    return ON_CrossProduct(d1, d2).Length() / (l * l * l);
}

}  // namespace

std::vector<IsoLine> creasesOf(const ON_BrepFace& f, bool atTangents, double angleTol, int* smooth)
{
    std::vector<IsoLine> lines;
    const ON_Surface* s = f.SurfaceOf();
    if (!s) return lines;
    const double cosTol = std::cos(angleTol);
    for (int dir = 0; dir < 2; ++dir) {
        const int spans = s->SpanCount(dir);
        if (spans < 2) continue;
        std::vector<double> sv(static_cast<size_t>(spans + 1));
        if (!s->GetSpanVector(dir, sv.data())) continue;
        // The two sides of a line at u = t (dir 0): from u+ (NE, 1) and u- (NW, 2); at v = t (dir 1): v+ (NE, 1) and
        // v- (SE, 4).
        const int plus = 1, minus = dir == 0 ? 2 : 4;
        for (int k = 1; k < spans; ++k) {
            const double t = sv[size_t(k)];
            const IsoLine line{dir, t};
            const auto parts = isoIntervals(f, line);
            if (parts.empty()) continue;
            bool folds = false, bends = false;
            for (const ON_Interval& iv : parts)
                for (int i = 0; i <= 16 && !folds; ++i) {
                    const double w = iv.ParameterAt(i / 16.0);
                    const double u = dir == 0 ? t : w, v = dir == 0 ? w : t;
                    ON_3dVector n0, n1;
                    if (!s->EvNormal(u, v, n0, plus) || !s->EvNormal(u, v, n1, minus)) continue;
                    if (n0 * n1 < cosTol) folds = true;
                    else {
                        const double k0 = bendAcross(*s, dir, u, v, plus), k1 = bendAcross(*s, dir, u, v, minus);
                        if (std::abs(k0 - k1) > 1e-6 + 1e-3 * std::max(k0, k1)) bends = true;
                    }
                }
            if (folds || (bends && atTangents)) lines.push_back(line);
            else if (bends && smooth) ++*smooth;
        }
    }
    return lines;
}

CreaseResult divideAlongCreases(const ON_Brep& b, bool atTangents, double angleTol, double tol)
{
    CreaseResult r;
    std::unique_ptr<ON_Brep> cur;
    bool changed = false;
    if (b.m_F.Count() == 1) {
        const auto lines = creasesOf(b.m_F[0], atTangents, angleTol, &r.smooth);
        if (lines.empty()) return r;
        IsoSplit sp = splitAtIsoLines(b, 0, lines, tol);
        if (sp.pieces.size() < 2) {
            r.why = sp.why.empty() ? "The surface could not be divided there." : sp.why;
            return r;
        }
        std::vector<const ON_Brep*> ptrs;
        for (const auto& p : sp.pieces) ptrs.push_back(p.get());
        JoinBrepsResult j = joinBreps(ptrs, tol);
        if (j.breps.size() != 1 || j.used[0].size() != ptrs.size()) {
            r.why = "The pieces could not be joined again.";
            return r;
        }
        cur = std::move(j.breps[0]);
        r.creases = int(lines.size());
        changed = true;
        // On to the faces one at a time: a closed surface's piece across its seam has the seam inside it now, and that is
        // a crease too when the seam is one (a closed loft through rectangles: the user, 2026-11-15, three faces, not four).
    } else {
        cur.reset(new ON_Brep(b));
    }
    // A polysurface: one face at a time (a divided face's new faces have their creases on their edges, not across).
    for (int guard = 0; guard < 10000; ++guard) {
        bool did = false;
        for (int f = 0; f < cur->m_F.Count() && !did; ++f) {
            int smooth = 0;
            const auto lines = creasesOf(cur->m_F[f], atTangents, angleTol, &smooth);
            if (lines.empty()) continue;
            IsoSplit sp = splitAtIsoLines(*cur, f, lines, tol);
            if (!sp.whole) {
                r.why = sp.why.empty() ? "A face could not be divided there." : sp.why;
                continue;
            }
            cur = std::move(sp.whole);
            r.creases += int(lines.size());
            did = changed = true;
        }
        if (!did) break;
    }
    // Sudden bends left, counted on the result (each face once).
    if (!atTangents)
        for (int f = 0; f < cur->m_F.Count(); ++f) creasesOf(cur->m_F[f], false, angleTol, &r.smooth);
    if (changed) {
        cur->ShrinkSurfaces();  // each face's surface no bigger than the face (one across a seam: its own half)
        r.brep = std::move(cur);
        r.why.clear();  // a line that no longer cuts a piece is no failure once something was divided
    }
    return r;
}

}  // namespace dn

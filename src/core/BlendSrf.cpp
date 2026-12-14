// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "BlendSrf.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/EdgeWalk.h"
#include "core/Rebuild.h"

namespace dn {

std::string blendEdgeRefusal(const ON_Brep& b, int edge)
{
    if (edge < 0 || edge >= b.m_E.Count()) return "Pick an edge of a surface.";
    if (b.m_E[edge].m_ti.Count() != 1) return "Pick an open edge: one that belongs to one face only.";
    return {};
}

std::unique_ptr<ON_Brep> blendSurfaces(const BlendSrfEdge& a, const BlendSrfEdge& b, double tol, std::string& why)
{
    if (!blendEdgeRefusal(*a.brep, a.edge).empty() || !blendEdgeRefusal(*b.brep, b.edge).empty()) {
        why = "Pick open edges.";
        return nullptr;
    }
    if (a.brep == b.brep && a.edge == b.edge) {
        why = "Pick two different edges.";
        return nullptr;
    }
    EdgeWalk A(a), B(b);
    const bool byLength = std::max(A.skew(), B.skew()) > 0.1;  // parameters that run evenly keep the edges' own spans
    A.walkByLength(byLength);
    B.walkByLength(byLength);
    if (A.closed() != B.closed()) {
        why = "One edge is closed and the other is not.";
        return nullptr;
    }
    const EdgePairing pairing = pairEdges(A, B);
    const bool closed = pairing.closed;
    auto gOf = [&](double f) { return pairing.other(f); };
    const int n = blendDegree(a.continuity, b.continuity);
    // The control points across, at fraction f along.
    ON_3dVector normalA, normalB;  // of the two surfaces at the last station asked for
    auto across = [&](double f, std::vector<ON_3dPoint>& out) {
        BlendFrame fa, fb;
        if (!A.frame(f, fa, &normalA) || !B.frame(gOf(f), fb, &normalB)) return false;
        out = blendControlPoints(fa, fb);
        return !out.empty();
    };
    // The spans of both surfaces break the blend at the same places: each piece is then smooth.
    std::vector<double> base = {0.0, 1.0}, ofA = A.breaks(), ofB;
    for (double f : ofA) base.push_back(f);
    for (double g : B.breaks()) {
        const double f = pairing.back(g);
        base.push_back(f);
        ofB.push_back(f);
    }
    std::sort(base.begin(), base.end());
    std::sort(ofA.begin(), ofA.end());
    std::sort(ofB.begin(), ofB.end());
    // Both edges broken at the same places: the blend can keep that structure, its lines running on from the
    // surfaces' own, as long as the tangent stays within half a degree.
    bool sameSpans = !byLength && ofA.size() == ofB.size();
    for (size_t i = 0; sameSpans && i < ofA.size(); ++i) sameSpans = std::abs(ofA[i] - ofB[i]) < 1e-6;
    const double tangentShare = sameSpans ? 8.7e-3 : 5e-4, curvatureShare = sameSpans ? 0.1 : 0.02;
    std::vector<double> firstBreaks;
    for (double f : base)
        if (firstBreaks.empty() || f - firstBreaks.back() > 1e-6) firstBreaks.push_back(f);
    firstBreaks.back() = 1.0;
    // How closely each column has to be followed. The edges themselves: within the tolerance. The columns next to
    // them set the tangent: a small angle at their distance. The next ones only shape the curvature: a share of how
    // far they sit off.
    auto allowed = [&](int j, const std::vector<ON_3dPoint>& cv) {
        const double fine = 0.25 * tol;
        if (j == 0 || j == n) return fine;
        if (j == 1) return std::max(fine, tangentShare * cv[1].DistanceTo(cv[0]));
        if (j == n - 1) return std::max(fine, tangentShare * cv[size_t(n - 1)].DistanceTo(cv[size_t(n)]));
        const ON_3dVector off = j == 2 ? cv[2] - (2 * cv[1] - ON_3dVector(cv[0])) : cv[3] - (2 * cv[4] - ON_3dVector(cv[5]));
        return std::max({fine, tangentShare * cv[size_t(j)].DistanceTo(cv[j == 2 ? 0 : size_t(n)]), curvatureShare * off.Length()});
    };
    std::vector<std::unique_ptr<ON_NurbsCurve>> rows;
    std::vector<double> breaks = firstBreaks;
    bool fitted = false;
    for (int round = 0; round < 10 && !fitted; ++round) {
        const int perPiece = 5;
        std::vector<double> ts;
        std::vector<std::vector<ON_3dPoint>> columns(size_t(n + 1));
        for (size_t k = 0; k + 1 < breaks.size(); ++k)
            for (int i = 0; i < perPiece + (k + 2 == breaks.size() ? 1 : 0); ++i) {
                const double f = breaks[k] + (breaks[k + 1] - breaks[k]) * i / perPiece;
                std::vector<ON_3dPoint> cv;
                if (!across(f, cv)) {
                    why = "The blend could not be made: the two edges touch, or a surface has no direction there.";
                    return nullptr;
                }
                ts.push_back(f);
                for (int j = 0; j <= n; ++j) columns[size_t(j)].push_back(cv[size_t(j)]);
            }
        rows.clear();
        for (int j = 0; j <= n; ++j) {
            auto c = fitCurveToSamplesWithBreaks(ts, columns[size_t(j)], breaks, 3);
            if (!c) {
                why = "The blend could not be fitted.";
                return nullptr;
            }
            rows.push_back(std::move(c));
        }
        // Check between the fitted samples; only the pieces that miss are split.
        std::vector<double> next = {breaks[0]};
        bool edgesOk = true;
        fitted = true;
        for (size_t k = 0; k + 1 < breaks.size(); ++k) {
            bool ok = true;
            for (int i = 0; i < perPiece; ++i) {
                const double f = breaks[k] + (breaks[k + 1] - breaks[k]) * (i + 0.5) / perPiece;
                std::vector<ON_3dPoint> cv;
                if (!across(f, cv)) continue;
                for (int j = 0; j <= n; ++j) {
                    const ON_3dVector off = rows[size_t(j)]->PointAt(f) - cv[size_t(j)];
                    double miss = off.Length();
                    if (sameSpans && j > 0 && j < n) {
                        // Off the surface is what spoils the tangent and the bending; sliding along it only reshapes
                        // the blend a little.
                        const ON_3dVector& nrm = 2 * j < n + 1 ? normalA : normalB;
                        const double base = cv[size_t(j)].DistanceTo(cv[2 * j < n + 1 ? 0 : size_t(n)]);
                        if (miss > 0.05 * base) ok = false;
                        miss = std::abs(off * nrm);
                    }
                    if (miss > allowed(j, cv)) ok = false;
                    if ((j <= 1 || j >= n - 1) && miss > allowed(j, cv)) edgesOk = false;
                }
            }
            if (!ok) {
                next.push_back(0.5 * (breaks[k] + breaks[k + 1]));
                fitted = false;
            }
            next.push_back(breaks[k + 1]);
        }
        if (fitted) break;
        if (next.size() > 400 || round == 9) {
            // Near enough along the edges is what the join needs; the curvature columns are close by now.
            if (edgesOk) break;
            why = "The blend could not be fitted within tolerance.";
            return nullptr;
        }
        breaks = std::move(next);
    }
    const int nu = rows[0]->CVCount();
    auto* s = new ON_NurbsSurface(3, false, 4, n + 1, nu, n + 1);
    for (int i = 0; i < rows[0]->KnotCount(); ++i) s->SetKnot(0, i, rows[0]->Knot(i));
    for (int k = 0; k < n; ++k) s->SetKnot(1, k, 0);
    for (int k = n; k < 2 * n; ++k) s->SetKnot(1, k, 1);
    for (int j = 0; j <= n; ++j)
        for (int i = 0; i < nu; ++i) {
            ON_3dPoint p;
            rows[size_t(j)]->GetCV(i, p);
            s->SetCV(i, j, p);
        }
    if (closed)
        for (int j = 0; j <= n; ++j) {
            ON_3dPoint p;
            s->GetCV(0, j, p);
            s->SetCV(nu - 1, j, p);
        }
    auto out = std::make_unique<ON_Brep>();
    ON_Surface* made = s;
    if (!out->Create(made)) {
        delete made;
        why = "The blend surface is not valid.";
        return nullptr;
    }
    if (!out->IsValid()) {
        why = "The blend surface is not valid.";
        return nullptr;
    }
    return out;
}

}  // namespace dn

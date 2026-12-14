// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MatchSrf.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/EdgeWalk.h"

namespace dn {

namespace {

struct EdgeSide {
    int cross = 0;      // the direction across the edge
    bool atMin = true;  // the edge is at the start of that direction
    bool ok = false;
};

EdgeSide sideOf(const ON_Brep& b, int edge)
{
    EdgeSide s;
    if (edge < 0 || edge >= b.m_E.Count() || b.m_E[edge].m_ti.Count() < 1) return s;
    switch (b.m_T[b.m_E[edge].m_ti[0]].m_iso) {
    case ON_Surface::W_iso: s = {0, true, true}; break;
    case ON_Surface::E_iso: s = {0, false, true}; break;
    case ON_Surface::S_iso: s = {1, true, true}; break;
    case ON_Surface::N_iso: s = {1, false, true}; break;
    default: break;
    }
    return s;
}

// Least squares along one direction of a NURBS surface: values at parameters, as control points of a curve on
// its knots. With `fixedEnds` the first and last control points are the first and last values.
class AlongFit {
public:
    explicit AlongFit(const ON_NurbsSurface& s, int dir) : m_order(s.Order(dir)), m_count(s.CVCount(dir)), m_knot(s.Knot(dir)) {}
    int count() const { return m_count; }
    int order() const { return m_order; }
    void basis(double t, int& k, std::vector<double>& N) const
    {
        k = ON_NurbsSpanIndex(m_order, m_count, m_knot, t, 0, 0);
        N.assign(size_t(m_order * m_order), 0.0);
        ON_EvaluateNurbsBasis(m_order, m_knot + k, t, N.data());
        N.resize(size_t(m_order));
    }
    ON_3dPoint value(const std::vector<ON_3dPoint>& cvs, double t) const
    {
        int k;
        std::vector<double> N;
        basis(t, k, N);
        ON_3dVector sum = ON_3dVector::ZeroVector;
        for (int i = 0; i < m_order; ++i) sum += N[size_t(i)] * ON_3dVector(cvs[size_t(k + i)]);
        return ON_3dPoint(sum);
    }
    bool fit(const std::vector<double>& ts, const std::vector<ON_3dPoint>& values, bool fixedEnds, std::vector<ON_3dPoint>& out) const
    {
        const int first = fixedEnds ? 1 : 0, last = fixedEnds ? m_count - 2 : m_count - 1, n = last - first + 1;
        out.assign(size_t(m_count), ON_3dPoint::Origin);
        if (fixedEnds) {
            out.front() = values.front();
            out.back() = values.back();
        }
        if (n <= 0) return true;
        const int band = m_order - 1;
        std::vector<double> A(size_t(n * (band + 1)), 0.0);  // lower band: A[row * (band + 1) + (row - col)]
        std::vector<ON_3dVector> rhs(size_t(n), ON_3dVector::ZeroVector);
        std::vector<double> N;
        for (size_t s = 0; s < ts.size(); ++s) {
            int k;
            basis(ts[s], k, N);
            ON_3dVector v(values[s]);
            if (fixedEnds) {
                if (k == 0) v -= N[0] * ON_3dVector(out.front());
                if (k + m_order - 1 == m_count - 1) v -= N[size_t(m_order - 1)] * ON_3dVector(out.back());
            }
            for (int a = 0; a < m_order; ++a) {
                const int ia = k + a;
                if (ia < first || ia > last) continue;
                rhs[size_t(ia - first)] += N[size_t(a)] * v;
                for (int b = 0; b <= a; ++b) {
                    const int ib = k + b;
                    if (ib < first || ib > last) continue;
                    A[size_t((ia - first) * (band + 1) + (ia - ib))] += N[size_t(a)] * N[size_t(b)];
                }
            }
        }
        // Band Cholesky.
        for (int i = 0; i < n; ++i) {
            for (int j = std::max(0, i - band); j <= i; ++j) {
                double sum = A[size_t(i * (band + 1) + (i - j))];
                for (int k = std::max({0, i - band, j - band}); k < j; ++k)
                    sum -= A[size_t(i * (band + 1) + (i - k))] * A[size_t(j * (band + 1) + (j - k))];
                if (i == j) {
                    if (sum <= 1e-14) return false;
                    A[size_t(i * (band + 1))] = std::sqrt(sum);
                } else {
                    A[size_t(i * (band + 1) + (i - j))] = sum / A[size_t(j * (band + 1))];
                }
            }
        }
        for (int i = 0; i < n; ++i) {
            ON_3dVector sum = rhs[size_t(i)];
            for (int j = std::max(0, i - band); j < i; ++j) sum -= A[size_t(i * (band + 1) + (i - j))] * rhs[size_t(j)];
            rhs[size_t(i)] = sum / A[size_t(i * (band + 1))];
        }
        for (int i = n - 1; i >= 0; --i) {
            ON_3dVector sum = rhs[size_t(i)];
            for (int j = i + 1; j <= std::min(n - 1, i + band); ++j) sum -= A[size_t(j * (band + 1) + (j - i))] * rhs[size_t(j)];
            rhs[size_t(i)] = sum / A[size_t(i * (band + 1))];
        }
        for (int i = 0; i < n; ++i) out[size_t(first + i)] = ON_3dPoint(rhs[size_t(i)]);
        return true;
    }
    // A plain fit first; then each control point moves as little as it can (`lambda`: how much that costs) so that, at
    // the stations, the row reaches values[i] along normals[i]. Sliding sideways freely would let the points wander
    // back and forth along the edge and fold the surface.
    bool fitAcrossPlane(const std::vector<double>& ts, const std::vector<ON_3dPoint>& values, const std::vector<ON_3dVector>& normals, double lambda,
                        std::vector<ON_3dPoint>& out) const
    {
        std::vector<ON_3dPoint> start;
        if (!fit(ts, values, false, start)) return false;
        const int n = 3 * m_count, band = 3 * m_order - 1;
        std::vector<double> A(size_t(n * (band + 1)), 0.0), rhs(size_t(n), 0.0);
        std::vector<double> N;
        for (size_t s = 0; s < ts.size(); ++s) {
            int k;
            basis(ts[s], k, N);
            const ON_3dVector& nrm = normals[s];
            const double M[3][3] = {{nrm.x * nrm.x, nrm.x * nrm.y, nrm.x * nrm.z},
                                    {nrm.y * nrm.x, nrm.y * nrm.y, nrm.y * nrm.z},
                                    {nrm.z * nrm.x, nrm.z * nrm.y, nrm.z * nrm.z}};
            for (int a = 0; a < m_order; ++a)
                for (int c = 0; c < 3; ++c) {
                    const int row = 3 * (k + a) + c;
                    for (int d = 0; d < 3; ++d) rhs[size_t(row)] += N[size_t(a)] * M[c][d] * values[s][d];
                    for (int b = 0; b < m_order; ++b)
                        for (int d = 0; d < 3; ++d) {
                            const int col = 3 * (k + b) + d;
                            if (col <= row) A[size_t(row * (band + 1) + (row - col))] += N[size_t(a)] * N[size_t(b)] * M[c][d];
                        }
                }
        }
        for (int k = 0; k < m_count; ++k)
            for (int c = 0; c < 3; ++c) {
                A[size_t((3 * k + c) * (band + 1))] += lambda;
                rhs[size_t(3 * k + c)] += lambda * start[size_t(k)][c];
            }
        for (int i = 0; i < n; ++i) {
            for (int j = std::max(0, i - band); j <= i; ++j) {
                double sum = A[size_t(i * (band + 1) + (i - j))];
                for (int k = std::max({0, i - band, j - band}); k < j; ++k)
                    sum -= A[size_t(i * (band + 1) + (i - k))] * A[size_t(j * (band + 1) + (j - k))];
                if (i == j) {
                    if (sum <= 1e-14) return false;
                    A[size_t(i * (band + 1))] = std::sqrt(sum);
                } else {
                    A[size_t(i * (band + 1) + (i - j))] = sum / A[size_t(j * (band + 1))];
                }
            }
        }
        for (int i = 0; i < n; ++i) {
            double sum = rhs[size_t(i)];
            for (int j = std::max(0, i - band); j < i; ++j) sum -= A[size_t(i * (band + 1) + (i - j))] * rhs[size_t(j)];
            rhs[size_t(i)] = sum / A[size_t(i * (band + 1))];
        }
        for (int i = n - 1; i >= 0; --i) {
            double sum = rhs[size_t(i)];
            for (int j = i + 1; j <= std::min(n - 1, i + band); ++j) sum -= A[size_t(j * (band + 1) + (j - i))] * rhs[size_t(j)];
            rhs[size_t(i)] = sum / A[size_t(i * (band + 1))];
        }
        out.resize(size_t(m_count));
        for (int i = 0; i < m_count; ++i) out[size_t(i)] = ON_3dPoint(rhs[size_t(3 * i)], rhs[size_t(3 * i + 1)], rhs[size_t(3 * i + 2)]);
        return true;
    }

private:
    int m_order, m_count;
    const double* m_knot;
};

// A station along the edge: the surface's own parameter there and what the target is doing.
struct Station {
    double t = 0, g = 0;
    BlendFrame target;
    ON_3dVector normal;
};

// How the first rows of a surface make up the derivatives across at one of its edges (in the surface's own parameter).
struct AcrossWeights {
    double first[3] = {0, 0, 0}, second[3] = {0, 0, 0};
};

AcrossWeights acrossWeights(const ON_NurbsSurface& s, int cross, bool atMin)
{
    AcrossWeights w;
    const int order = s.Order(cross), cvs = s.CVCount(cross);
    ON_NurbsCurve unit(3, false, order, cvs);
    for (int i = 0; i < unit.KnotCount(); ++i) unit.SetKnot(i, s.Knot(cross, i));
    for (int i = 0; i < cvs; ++i) unit.SetCV(i, ON_3dPoint::Origin);
    for (int r = 0; r < std::min(3, cvs); ++r) {
        ON_3dPoint e = ON_3dPoint::Origin;
        e[r] = 1;
        unit.SetCV(atMin ? r : cvs - 1 - r, e);
    }
    const ON_Interval d = s.Domain(cross);
    ON_3dPoint p;
    ON_3dVector d1, d2;
    unit.Ev2Der(atMin ? d.Min() : d.Max(), p, d1, d2, atMin ? 1 : -1);
    for (int r = 0; r < 3; ++r) w.first[r] = d1[r], w.second[r] = d2[r];
    return w;
}

bool clampedAt(const ON_NurbsSurface& s, int dir)
{
    const int kc = s.KnotCount(dir), o = s.Order(dir);
    return s.Knot(dir, 0) == s.Knot(dir, o - 2) && s.Knot(dir, kc - 1) == s.Knot(dir, kc - o + 1);
}

// When the target edge is a whole side of a plain surface with as many control points along it, the first rows can be
// worked out from the target's own control points: the rows are then as smooth along the edge as the target is, the
// match is exact and no points are added. Sampling and fitting station by station cannot give that. Null if the edge
// is not of this kind.
std::unique_ptr<ON_NurbsSurface> matchFromTargetRows(const ON_NurbsSurface& base, const EdgeSide& side, bool sideForward, const ON_Brep& target,
                                                     int targetEdge, bool reversedWalk, Continuity continuity)
{
    if (target.m_E[targetEdge].m_ti.Count() != 1) return nullptr;
    const EdgeSide ts = sideOf(target, targetEdge);
    if (!ts.ok) return nullptr;
    const ON_BrepTrim& trim = target.m_T[target.m_E[targetEdge].m_ti[0]];
    ON_NurbsSurface t;
    if (!trim.Face() || !trim.Face()->GetNurbForm(t) || t.IsRational() || t.IsPeriodic(0) || t.IsPeriodic(1)) return nullptr;
    const int cross = side.cross, along = 1 - cross, tCross = ts.cross, tAlong = 1 - tCross;
    if (t.Order(tAlong) != base.Order(along) || t.CVCount(tAlong) != base.CVCount(along)) return nullptr;
    if (!clampedAt(t, 0) || !clampedAt(t, 1) || !clampedAt(base, along) || !clampedAt(base, cross)) return nullptr;
    // The trim has to run over the whole side.
    const ON_Interval tSpan = t.Domain(tAlong);
    const double a0 = trim.PointAtStart()[tAlong], a1 = trim.PointAtEnd()[tAlong];
    const double reach = 1e-9 * tSpan.Length();
    if (std::abs(std::min(a0, a1) - tSpan.Min()) > reach || std::abs(std::max(a0, a1) - tSpan.Max()) > reach) return nullptr;
    const int m = continuity == Continuity::Position ? 0 : continuity == Continuity::Tangency ? 1 : 2;
    if (t.CVCount(tCross) < m + 1) return nullptr;
    const AcrossWeights sw = acrossWeights(base, cross, side.atMin), tw = acrossWeights(t, tCross, ts.atMin);
    if (m >= 1 && (sw.first[1] == 0 || tw.first[1] == 0)) return nullptr;
    if (m == 2 && std::abs(sw.second[2]) < 1e-12) return nullptr;

    // Index k on this surface's edge and the matching index on the target's.
    const int count = base.CVCount(along), rows = base.CVCount(cross);
    const bool targetForward = a1 > a0;
    const bool flip = (sideForward != targetForward) != reversedWalk;
    auto targetRow = [&](int row) {
        std::vector<ON_3dPoint> out(static_cast<size_t>(count));
        const int r = ts.atMin ? row : t.CVCount(tCross) - 1 - row;
        for (int k = 0; k < count; ++k) {
            const int j = flip ? count - 1 - k : k;
            if (tCross == 0) t.GetCV(r, j, out[size_t(k)]);
            else t.GetCV(j, r, out[size_t(k)]);
        }
        return out;
    };
    auto own = [&](int row, int k) {
        ON_3dPoint p;
        const int r = side.atMin ? row : rows - 1 - row;
        if (cross == 0) base.GetCV(r, k, p);
        else base.GetCV(k, r, p);
        return p;
    };

    const auto grev = [&](int r) { return base.GrevilleAbcissa(cross, side.atMin ? r : rows - 1 - r); };
    const auto T0 = targetRow(0);
    // Where a row goes if it just takes its share of the edge's move: the whole surface stretches evenly.
    auto carried = [&](int row, int k) {
        const double share = 1 - std::clamp((grev(row) - grev(0)) / (grev(rows - 2) - grev(0)), 0.0, 1.0);
        return own(row, k) + share * (T0[size_t(k)] - own(0, k));
    };
    std::vector<std::vector<ON_3dPoint>> made(static_cast<size_t>(m + 1));
    made[0] = T0;
    if (m >= 1) {
        const auto T1 = targetRow(1);
        std::vector<ON_3dVector> D1(static_cast<size_t>(count));
        double ownReach = 0, targetReach = 0;
        for (int k = 0; k < count; ++k) {
            D1[size_t(k)] = tw.first[0] * ON_3dVector(T0[size_t(k)]) + tw.first[1] * ON_3dVector(T1[size_t(k)]);
            ownReach += carried(1, k).DistanceTo(T0[size_t(k)]);
            targetReach += T1[size_t(k)].DistanceTo(T0[size_t(k)]);
            if (D1[size_t(k)].Length() < 1e-12) return nullptr;  // a side collapsed to a point
        }
        if (targetReach <= 0 || ownReach <= 0) return nullptr;
        // One factor for the whole edge: that is what keeps the match exact between the control points. The new rows
        // carry on past the edge, on the far side from the target.
        const double scale = ownReach / targetReach;
        const double c = -scale * sw.first[1] / tw.first[1];
        made[1].resize(static_cast<size_t>(count));
        for (int k = 0; k < count; ++k)
            made[1][size_t(k)] = ON_3dPoint((c * D1[size_t(k)] - sw.first[0] * ON_3dVector(T0[size_t(k)])) / sw.first[1]);
        if (m == 2) {
            const auto T2 = targetRow(t.CVCount(tCross) > 2 ? 2 : 1);
            std::vector<ON_3dVector> a(static_cast<size_t>(count)), b(static_cast<size_t>(count));
            double top = 0, bottom = 0;
            for (int k = 0; k < count; ++k) {
                const ON_3dVector D2 = tw.second[0] * ON_3dVector(T0[size_t(k)]) + tw.second[1] * ON_3dVector(T1[size_t(k)]) +
                                       (t.CVCount(tCross) > 2 ? tw.second[2] * ON_3dVector(T2[size_t(k)]) : ON_3dVector::ZeroVector);
                a[size_t(k)] = (c * c * D2 - sw.second[0] * ON_3dVector(T0[size_t(k)]) - sw.second[1] * ON_3dVector(made[1][size_t(k)])) / sw.second[2];
                b[size_t(k)] = D1[size_t(k)] / sw.second[2];
                // The one free amount: the speed-up along the surface, which does not change the shape at the edge.
                // Use it to keep the third row where the edge's move would have put it.
                const ON_3dVector goal(carried(2, k));
                top += b[size_t(k)] * (goal - a[size_t(k)]);
                bottom += b[size_t(k)] * b[size_t(k)];
            }
            const double e = bottom > 0 ? top / bottom : 0;
            made[2].resize(static_cast<size_t>(count));
            for (int k = 0; k < count; ++k) made[2][size_t(k)] = ON_3dPoint(a[size_t(k)] + e * b[size_t(k)]);
        }
    }

    auto out = std::make_unique<ON_NurbsSurface>(base);
    // The target's spacing of spans along the edge, in this surface's own parameter range.
    const ON_Interval own0 = base.Domain(along);
    const int kc = base.KnotCount(along);
    for (int i = 0; i < kc; ++i) {
        const double f = tSpan.NormalizedParameterAt(t.Knot(tAlong, flip ? kc - 1 - i : i));
        out->SetKnot(along, i, own0.ParameterAt(flip ? 1 - f : f));
    }
    auto setRow = [&](int row, int k, const ON_3dPoint& p) {
        const int r = side.atMin ? row : rows - 1 - row;
        if (cross == 0) out->SetCV(r, k, p);
        else out->SetCV(k, r, p);
    };
    for (int r = 0; r <= m; ++r)
        for (int k = 0; k < count; ++k) setRow(r, k, made[size_t(r)][size_t(k)]);
    // The rows in between share the move out; the opposite edge and the row next to it stay.
    const double from = grev(m), to = grev(rows - 2);
    for (int r = m + 1; r <= rows - 3; ++r) {
        const double share = 1 - std::clamp((grev(r) - from) / (to - from), 0.0, 1.0);
        // On top of the even stretch, what the fixed row needed beyond it fades out with no sudden stop at the far rows.
        for (int k = 0; k < count; ++k) setRow(r, k, carried(r, k) + share * share * (made[size_t(m)][size_t(k)] - carried(m, k)));
    }
    return out;
}

}  // namespace

std::string matchEdgeRefusal(const ON_Brep& b, int edge)
{
    if (b.m_F.Count() != 1) return "A polysurface cannot be changed: Explode it first.";
    if (!b.IsSurface()) return "A trimmed surface cannot be changed yet.";
    if (edge < 0 || edge >= b.m_E.Count()) return "Pick an edge of a surface.";
    if (b.m_E[edge].m_ti.Count() != 1) return "A seam cannot be matched.";
    if (!sideOf(b, edge).ok) return "This edge cannot be matched.";
    ON_NurbsSurface n;
    if (!b.m_F[0].GetNurbForm(n)) return "This surface cannot be changed.";
    if (n.IsRational()) return "This surface has weights (a circle-based surface): Rebuild it first.";
    if (n.IsPeriodic(0) || n.IsPeriodic(1)) return "This surface is periodic: Rebuild it first.";
    return {};
}

std::unique_ptr<ON_Brep> matchSurface(const ON_Brep& b, int edge, const ON_Brep& target, int targetEdge, Continuity continuity,
                                      double tol, int& added, std::string& why)
{
    added = 0;
    why = matchEdgeRefusal(b, edge);
    if (!why.empty()) return nullptr;
    if (&b == &target && edge == targetEdge) {
        why = "Pick a different target edge.";
        return nullptr;
    }
    if (targetEdge < 0 || targetEdge >= target.m_E.Count() || target.m_E[targetEdge].m_ti.Count() < 1) {
        why = "Pick an edge of a surface as the target.";
        return nullptr;
    }
    const EdgeSide side = sideOf(b, edge);
    ON_NurbsSurface base;
    b.m_F[0].GetNurbForm(base);
    const int cross = side.cross, along = 1 - cross;
    const int rowsNeeded = continuity == Continuity::Position ? 2 : continuity == Continuity::Tangency ? 3 : 4;
    if (base.CVCount(cross) < rowsNeeded) {
        why = std::string("This surface has too few control points across for that continuity: Rebuild it first.");
        return nullptr;
    }
    EdgeWalk from({&b, edge, continuity, 1}), onto({&target, targetEdge, continuity, 1});
    // Parameters that run evenly pair up by parameter: same spans on both edges then need no new points.
    const bool byLength = std::max(from.skew(), onto.skew()) > 0.1;
    from.walkByLength(byLength);
    onto.walkByLength(byLength);
    if (from.closed() != onto.closed()) {
        why = "One edge is closed and the other is not.";
        return nullptr;
    }
    const EdgePairing pairing = pairEdges(from, onto);
    const bool targetOpen = target.m_E[targetEdge].m_ti.Count() == 1;

    // Which way the trim runs along the surface's parameter.
    const ON_BrepTrim& trim = b.m_T[b.m_E[edge].m_ti[0]];
    const bool trimForward = trim.PointAtEnd()[along] > trim.PointAtStart()[along];
    const ON_Interval faceSpan = b.m_F[0].Domain(along);
    auto stationAt = [&](double t, Station& st) {
        double a = (t - faceSpan.Min()) / faceSpan.Length();
        a = std::clamp(trimForward ? a : 1 - a, 0.0, 1.0);
        st.t = t;
        st.g = pairing.other(byLength ? from.lengthFractionAt(a) : a);
        return onto.frame(st.g, st.target, &st.normal);
    };
    auto cvAt = [&](const ON_NurbsSurface& s, int row, int k, ON_3dPoint& p) {
        const int r = side.atMin ? row : s.CVCount(cross) - 1 - row;
        return cross == 0 ? s.GetCV(r, k, p) : s.GetCV(k, r, p);
    };
    auto setCv = [&](ON_NurbsSurface& s, int row, int k, const ON_3dPoint& p) {
        const int r = side.atMin ? row : s.CVCount(cross) - 1 - row;
        if (cross == 0) s.SetCV(r, k, p);
        else s.SetCV(k, r, p);
    };
    auto rowOf = [&](const ON_NurbsSurface& s, int row) {
        std::vector<ON_3dPoint> out(size_t(s.CVCount(along)));
        for (int k = 0; k < s.CVCount(along); ++k) cvAt(s, row, k, out[size_t(k)]);
        return out;
    };
    // At the edge, derivatives across as combinations of the first three rows.
    const AcrossWeights ownAcross = acrossWeights(base, cross, side.atMin);
    const double* firstD = ownAcross.first;
    const double* secondD = ownAcross.second;
    const double edgeAt = side.atMin ? base.Domain(cross).Min() : base.Domain(cross).Max();
    const int quadrantCross = side.atMin ? 1 : -1;
    (void)quadrantCross;

    const double positionLimit = 0.5 * tol, angleLimit = 0.5;
    double slide = 0.02;  // first with the points held well in place; a very wavy target may need them looser
    const ON_NurbsSurface original(base);
    std::unique_ptr<ON_NurbsSurface> result;
    if (!from.closed()) result = matchFromTargetRows(base, side, trimForward, target, targetEdge, pairing.reversed, continuity);
    for (int round = 0; round < 12 && !result; ++round) {
        AlongFit fit(base, along);
        const auto r0 = rowOf(base, 0);
        std::vector<ON_3dPoint> r1, r2;
        if (continuity != Continuity::Position) r1 = rowOf(base, 1);
        if (continuity == Continuity::Curvature) r2 = rowOf(base, 2);
        // Stations: several per span.
        std::vector<double> ts;
        const int spans = base.SpanCount(along);
        std::vector<double> knots(size_t(spans + 1));
        base.GetSpanVector(along, knots.data());
        const int perSpan = std::max(8, 2 * fit.order());
        for (int s = 0; s < spans; ++s)
            for (int i = 0; i <= perSpan; ++i) {
                if (i == perSpan && s + 1 < spans) continue;
                ts.push_back(knots[size_t(s)] + (knots[size_t(s + 1)] - knots[size_t(s)]) * i / perSpan);
            }
        std::vector<Station> stations(ts.size());
        for (size_t i = 0; i < ts.size(); ++i)
            if (!stationAt(ts[i], stations[i])) {
                why = "The target edge has no usable direction somewhere.";
                return nullptr;
            }
        std::vector<ON_3dPoint> values;
        for (const auto& st : stations) values.push_back(st.target.p);
        std::vector<ON_3dPoint> n0, n1, n2;
        if (!fit.fit(ts, values, true, n0)) {
            why = "The edge could not be fitted to the target.";
            return nullptr;
        }
        // The move of the edge, carried into the surface and dying away evenly towards the opposite edge, so the
        // surface stretches the same all the way across instead of piling the change up in one place. The opposite
        // edge and the row next to it stay where they are.
        const int rows = base.CVCount(cross);
        std::vector<double> carry(size_t(rows), 0.0);
        {
            const auto grev = [&](int r) { return base.GrevilleAbcissa(cross, side.atMin ? r : rows - 1 - r); };
            const double from0 = grev(0), to = grev(rows - 2);
            for (int r = 0; r <= rows - 3 && to != from0; ++r) {
                const double a = std::clamp((grev(r) - from0) / (to - from0), 0.0, 1.0);
                carry[size_t(r)] = 1 - a;
            }
            carry[0] = 1;
        }
        std::vector<std::vector<ON_3dPoint>> moved(static_cast<size_t>(rows));
        for (int r = 0; r < rows; ++r) {
            moved[size_t(r)] = rowOf(base, r);
            for (int k = 0; k < fit.count(); ++k) moved[size_t(r)][size_t(k)] += carry[size_t(r)] * (n0[size_t(k)] - r0[size_t(k)]);
        }
        if (continuity != Continuity::Position) r1 = moved[1];
        if (continuity == Continuity::Curvature) r2 = moved[2];
        if (continuity != Continuity::Position) {
            values.clear();
            for (const auto& st : stations) {
                ON_3dVector v = fit.value(r1, st.t) - fit.value(n0, st.t);
                const double len = v.Length();
                v -= (v * st.normal) * st.normal;
                if (targetOpen && v * st.target.out < 1e-9 * len) v = st.target.out;
                if (v.Unitize()) v *= len;
                values.push_back(fit.value(n0, st.t) + v);
            }
            std::vector<ON_3dVector> normals;
            for (const auto& st : stations) normals.push_back(st.normal);
            if (!fit.fitAcrossPlane(ts, values, normals, slide, n1)) {
                why = "The tangents could not be fitted.";
                return nullptr;
            }
        }
        if (continuity == Continuity::Curvature) {
            values.clear();
            for (const auto& st : stations) {
                const ON_3dPoint p0 = fit.value(n0, st.t), p1 = fit.value(n1, st.t);
                ON_3dPoint p2 = fit.value(r2, st.t);
                ON_3dVector sc = firstD[0] * ON_3dVector(p0) + firstD[1] * ON_3dVector(p1) + firstD[2] * ON_3dVector(p2);
                const double speed2 = sc * sc;
                if (!sc.Unitize()) {
                    values.push_back(p2);
                    continue;
                }
                const double kn = onto.normalCurvature(st.g, sc);
                const double now = (secondD[0] * ON_3dVector(p0) + secondD[1] * ON_3dVector(p1) + secondD[2] * ON_3dVector(p2)) * st.normal;
                p2 += ((kn * speed2 - now) / secondD[2]) * st.normal;
                values.push_back(p2);
            }
            std::vector<ON_3dVector> normals;
            for (const auto& st : stations) normals.push_back(st.normal);
            if (!fit.fitAcrossPlane(ts, values, normals, slide, n2)) {
                why = "The curvature could not be fitted.";
                return nullptr;
            }
        }
        if (from.closed()) {
            for (auto* row : {&n1, &n2})
                if (!row->empty()) {
                    const ON_3dPoint mid = 0.5 * (row->front() + row->back());
                    row->front() = row->back() = mid;
                }
        }
        auto candidate = std::make_unique<ON_NurbsSurface>(base);
        for (int r = 1; r < rows; ++r)
            for (int k = 0; k < fit.count(); ++k) setCv(*candidate, r, k, moved[size_t(r)][size_t(k)]);
        for (int k = 0; k < fit.count(); ++k) {
            setCv(*candidate, 0, k, n0[size_t(k)]);
            if (!n1.empty()) setCv(*candidate, 1, k, n1[size_t(k)]);
            if (!n2.empty()) setCv(*candidate, 2, k, n2[size_t(k)]);
        }
        // Check between the stations; the spans that miss get a knot.
        std::vector<double> toAdd;
        bool mainOk = true;
        for (int s = 0; s < spans; ++s) {
            bool spanOk = true;
            for (int i = 0; i < perSpan; ++i) {
                const double t = knots[size_t(s)] + (knots[size_t(s + 1)] - knots[size_t(s)]) * (i + 0.5) / perSpan;
                Station st;
                if (!stationAt(t, st)) continue;
                const double u = cross == 0 ? edgeAt : t, v = cross == 0 ? t : edgeAt;
                ON_3dPoint p;
                ON_3dVector Sc, Sa, Saa, Sac, Scc;
                if (cross == 0) candidate->Ev2Der(u, v, p, Sc, Sa, Scc, Sac, Saa);
                else candidate->Ev2Der(u, v, p, Sa, Sc, Saa, Sac, Scc);
                if (p.DistanceTo(st.target.p) > positionLimit) spanOk = mainOk = false;
                if (continuity != Continuity::Position) {
                    ON_3dVector n = ON_CrossProduct(Sa, Sc);
                    if (n.Unitize() && std::acos(std::min(1.0, std::abs(n * st.normal))) * 180 / ON_PI > angleLimit) spanOk = mainOk = false;
                }
                if (continuity == Continuity::Curvature) {
                    ON_3dVector c = Sc;
                    const double speed2 = Sc * Sc;
                    if (c.Unitize()) {
                        const double wanted = onto.normalCurvature(st.g, c), got = (Scc * st.normal) / speed2;
                        if (std::abs(got - wanted) > 0.1 * std::abs(wanted) + 3e-4) spanOk = false;
                    }
                }
            }
            if (!spanOk) toAdd.push_back(0.5 * (knots[size_t(s)] + knots[size_t(s + 1)]));
        }
        if (toAdd.empty() || (round == 11 && mainOk) || (base.CVCount(along) + int(toAdd.size()) > 2000 && mainOk)) {
            result = std::move(candidate);
            break;
        }
        if (round == 11 || base.CVCount(along) + int(toAdd.size()) > 2000) {
            if (slide > 1e-4) {
                slide = 1e-4;
                base = original;
                added = 0;
                round = -1;
                continue;
            }
            why = "The edge could not be matched within tolerance.";
            return nullptr;
        }
        if (round == 0 && !byLength) {
            // The first try at more points: where the target itself has its spans.
            std::vector<double> atTarget;
            for (double g : onto.breaks()) {
                const double f = pairing.back(g);
                const double a = trimForward ? f : 1 - f;
                const double t = faceSpan.ParameterAt(a);
                bool isNew = true;
                for (double k : knots) isNew = isNew && std::abs(k - t) > 1e-6 * faceSpan.Length();
                if (isNew) atTarget.push_back(t);
            }
            if (!atTarget.empty()) toAdd = std::move(atTarget);
        }
        for (double t : toAdd) base.InsertKnot(along, t, 1);
        added += int(toAdd.size());
    }
    auto out = std::make_unique<ON_Brep>();
    ON_Surface* made = result.release();
    if (!out->Create(made)) {
        delete made;
        why = "The matched surface is not valid.";
        return nullptr;
    }
    if (b.m_F[0].m_bRev) out->Flip();
    if (!out->IsValid()) {
        why = "The matched surface is not valid.";
        return nullptr;
    }
    return out;
}

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Walking along a surface's edge by the fraction of its length: the positions, directions and curvature that
// BlendSrf and MatchSrf need (docs/commands/blend_srf.md, match_srf.md).

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/BlendSrf.h"
#include "core/CurveMath.h"

namespace dn {

// One edge, walked by the fraction of its length.
class EdgeWalk {
public:
    explicit EdgeWalk(const BlendSrfEdge& in) : m_in(in), m_edge(in.brep->m_E[in.edge]), m_trim(in.brep->m_T[m_edge.m_ti[0]]), m_srf(*m_trim.Face()->SurfaceOf())
    {
        const ON_Interval d = m_trim.Domain();
        const int n = 512;
        m_t.resize(size_t(n + 1));
        m_len.resize(size_t(n + 1), 0.0);
        ON_3dPoint last;
        for (int i = 0; i <= n; ++i) {
            m_t[size_t(i)] = d.ParameterAt(double(i) / n);
            const ON_3dPoint q = m_trim.PointAt(m_t[size_t(i)]);
            const ON_3dPoint p = m_srf.PointAt(q.x, q.y);
            if (i) m_len[size_t(i)] = m_len[size_t(i - 1)] + p.DistanceTo(last);
            last = p;
        }
        m_closed = m_edge.IsClosed();
    }
    bool closed() const { return m_closed; }
    // The fraction of the length reached at this fraction of the trim's domain.
    double lengthFractionAt(double a) const
    {
        const double x = a * double(m_len.size() - 1);
        const size_t k = std::min(size_t(x), m_len.size() - 2);
        return (m_len[k] + (x - double(k)) * (m_len[k + 1] - m_len[k])) / m_len.back();
    }
    // How far the trim's own parameter strays from the length walked (as a fraction of the whole).
    double skew() const
    {
        double worst = 0;
        for (size_t i = 0; i < m_len.size(); ++i)
            worst = std::max(worst, std::abs(m_len[i] / m_len.back() - double(i) / (m_len.size() - 1)));
        return worst;
    }
    // Walk by the trim's own parameter (the edge's control points then fit exactly) or by length.
    void walkByLength(bool on) { m_byLength = on; }
    // Where the surface's own spans break along this edge, as fractions.
    std::vector<double> breaks() const
    {
        std::vector<double> ts;
        const ON_Interval d = m_trim.Domain();
        const ON_3dPoint q0 = m_trim.PointAtStart(), q1 = m_trim.PointAtEnd();
        int dir = -1;
        if (m_trim.m_iso == ON_Surface::W_iso || m_trim.m_iso == ON_Surface::E_iso || m_trim.m_iso == ON_Surface::x_iso) dir = 1;
        if (m_trim.m_iso == ON_Surface::S_iso || m_trim.m_iso == ON_Surface::N_iso || m_trim.m_iso == ON_Surface::y_iso) dir = 0;
        if (dir >= 0) {
            std::vector<double> k(size_t(std::max(m_srf.SpanCount(dir), 0) + 1));
            if (m_srf.SpanCount(dir) > 0 && m_srf.GetSpanVector(dir, k.data()))
                for (double v : k) ts.push_back(d.ParameterAt((v - q0[dir]) / (q1[dir] - q0[dir])));
        } else {
            std::vector<double> k(size_t(std::max(m_trim.SpanCount(), 0) + 1));
            if (m_trim.SpanCount() > 0 && m_trim.GetSpanVector(k.data()))
                for (double v : k) ts.push_back(v);
        }
        std::vector<double> out;
        for (double t : ts) {
            const double a = d.NormalizedParameterAt(t);
            if (a <= 0 || a >= 1) continue;
            out.push_back(m_byLength ? lengthFractionAt(a) : a);
        }
        return out;
    }
    double trimAt(double f) const
    {
        if (!m_byLength) return m_trim.Domain().ParameterAt(f);
        const double want = f * m_len.back();
        const size_t k = size_t(std::lower_bound(m_len.begin(), m_len.end(), want) - m_len.begin());
        if (k == 0) return m_t.front();
        if (k >= m_len.size()) return m_t.back();
        const double span = m_len[k] - m_len[k - 1];
        return m_t[k - 1] + (span > 0 ? (want - m_len[k - 1]) / span : 0.0) * (m_t[k] - m_t[k - 1]);
    }
    ON_3dPoint roughPoint(double f) const
    {
        const ON_3dPoint q = m_trim.PointAt(trimAt(f));
        return m_srf.PointAt(q.x, q.y);
    }
    // The trim's point in the surface's (u, v) at fraction f.
    ON_2dPoint uvAt(double f) const
    {
        const ON_3dPoint q = m_trim.PointAt(trimAt(f));
        return ON_2dPoint(q.x, q.y);
    }
    // The normal curvature of the surface at fraction f, going along `dir`; 0 where it has none.
    double normalCurvature(double f, const ON_3dVector& dir) const
    {
        const ON_2dPoint uv = uvAt(f);
        ON_3dPoint p;
        ON_3dVector Su, Sv, Suu, Suv, Svv;
        if (!m_srf.Ev2Der(uv.x, uv.y, p, Su, Sv, Suu, Suv, Svv)) return 0;
        ON_3dVector n = ON_CrossProduct(Su, Sv);
        if (!n.Unitize()) return 0;
        const double E = Su * Su, F = Su * Sv, G = Sv * Sv, det = E * G - F * F;
        if (std::abs(det) < 1e-30) return 0;
        const double r1 = dir * Su, r2 = dir * Sv;
        const double a = (G * r1 - F * r2) / det, b = (E * r2 - F * r1) / det;
        return (a * a * Suu + 2 * a * b * Suv + b * b * Svv) * n;
    }
    // The frame at fraction f. False where the surface has no usable direction.
    // 2026-12-25 (card HARD, 14_edge_into_apex): at an end of the edge that lies in a point where the surface is drawn
    // together (a cone's apex, a ball's pole) the surface has no normal of its own, but along the edge it has one all
    // the way up to that point: the frame is the one a little before the end (a millionth of the edge, then more),
    // at the end's own point. The bending across: where it settles towards the point (a ball's pole: the same a ten
    // thousandth and a thousandth of the edge before it) that value; where it grows without bound (a cone's apex) 0,
    // it has none there. Before, the blend was refused: "a surface has no direction there".
    bool frame(double f, BlendFrame& out, ON_3dVector* normal = nullptr) const
    {
        if (frameAtTrim(trimAt(f), out, normal)) return true;
        if (f > 1e-9 && f < 1 - 1e-9) return false;  // only an end of the edge
        ON_3dPoint q;
        ON_3dVector dq;
        if (!m_trim.Ev1Der(trimAt(f), q, dq)) return false;
        const ON_3dPoint p = m_srf.PointAt(q.x, q.y);
        for (double step : {1e-6, 1e-5, 1e-4, 1e-3}) {
            if (!frameAtTrim(trimAt(f < 0.5 ? f + step : f - step), out, normal)) continue;
            out.p = m_edge.PointAt(closestParameter(m_edge, p));
            out.k = ON_3dVector::ZeroVector;
            BlendFrame near, far;
            if (frameAtTrim(trimAt(f < 0.5 ? f + 1e-4 : f - 1e-4), near, nullptr) && frameAtTrim(trimAt(f < 0.5 ? f + 1e-3 : f - 1e-3), far, nullptr) &&
                (near.k - far.k).Length() <= 0.02 * std::max(near.k.Length(), far.k.Length()) + 1e-12)
                out.k = near.k;
            return true;
        }
        return false;
    }

private:
    bool frameAtTrim(double t, BlendFrame& out, ON_3dVector* normal) const
    {
        ON_3dPoint q, p;
        ON_3dVector dq, Su, Sv, Suu, Suv, Svv;
        if (!m_trim.Ev1Der(t, q, dq)) return false;
        if (!m_srf.Ev2Der(q.x, q.y, p, Su, Sv, Suu, Suv, Svv)) return false;
        ON_3dVector along = dq.x * Su + dq.y * Sv;
        // In (u, v) the surface lies left of the trim: its right is outward.
        ON_3dVector away = dq.y * Su - dq.x * Sv;
        if (!along.Unitize()) return false;
        away -= (away * along) * along;
        if (!away.Unitize()) return false;
        ON_3dVector n = ON_CrossProduct(Su, Sv);
        if (!n.Unitize()) return false;
        const double E = Su * Su, F = Su * Sv, G = Sv * Sv, det = E * G - F * F;
        if (std::abs(det) < 1e-30) return false;
        const double r1 = away * Su, r2 = away * Sv;
        const double a = (G * r1 - F * r2) / det, b = (E * r2 - F * r1) / det;
        out.p = m_edge.PointAt(closestParameter(m_edge, p));
        out.out = away;
        out.k = ((a * a * Suu + 2 * a * b * Suv + b * b * Svv) * n) * n;
        if (normal) *normal = n;
        out.continuity = m_in.continuity;
        out.bulge = m_in.bulge;
        return true;
    }

    BlendSrfEdge m_in;
    const ON_BrepEdge& m_edge;
    const ON_BrepTrim& m_trim;
    const ON_Surface& m_srf;
    std::vector<double> m_t, m_len;
    bool m_closed = false;
    bool m_byLength = true;
};

// Which point of b goes with which of a: the way round (and, for closed edges, the start) that travels least.
struct EdgePairing {
    bool closed = false, reversed = false;
    double start = 0;
    // The fraction on b for fraction f on a.
    double other(double f) const
    {
        if (closed) {
            double g = start + (reversed ? -f : f);
            g -= std::floor(g);
            return g;
        }
        return reversed ? 1 - f : f;
    }
    // The fraction on a for fraction g on b.
    double back(double g) const
    {
        double f = closed ? (reversed ? start - g : g - start) : (reversed ? 1 - g : g);
        f -= std::floor(f);
        return f;
    }
};

inline EdgePairing pairEdges(const EdgeWalk& A, const EdgeWalk& B)
{
    EdgePairing out;
    out.closed = A.closed();
    const bool closed = out.closed;
    const int samples = closed ? 720 : 1;
    const int probes = 48;
    std::vector<ON_3dPoint> pa(static_cast<size_t>(probes)), pb(static_cast<size_t>(closed ? samples : probes));
    for (int i = 0; i < probes; ++i) pa[size_t(i)] = A.roughPoint(closed ? double(i) / probes : (i + 0.5) / probes);
    for (int i = 0; i < int(pb.size()); ++i) pb[size_t(i)] = B.roughPoint(closed ? double(i) / samples : (i + 0.5) / probes);
    double best = 1e300;
    for (int rev = 0; rev < 2; ++rev)
        for (int off = 0; off < samples; ++off) {
            double cost = 0;
            for (int i = 0; i < probes; ++i) {
                size_t j;
                if (closed) {
                    const int step = i * samples / probes;
                    j = size_t((off + (rev ? samples - step : step)) % samples);
                } else {
                    j = size_t(rev ? probes - 1 - i : i);
                }
                cost += pa[size_t(i)].DistanceTo(pb[j]);
            }
            if (cost < best - 1e-12) best = cost, out.start = closed ? double(off) / samples : 0, out.reversed = rev != 0;
        }
    return out;
}

}  // namespace dn

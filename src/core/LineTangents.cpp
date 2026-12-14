// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "LineTangents.h"

#include <algorithm>
#include <cmath>

#include "core/CurveMath.h"

namespace dn {

std::unique_ptr<ON_Curve> pieceAt(const ON_Curve& c, double& t)
{
    if (const auto* pc = ON_PolyCurve::Cast(&c)) {
        const int i = std::clamp(pc->SegmentIndex(t), 0, pc->Count() - 1);
        if (const ON_Curve* seg = pc->SegmentCurve(i)) {
            const ON_3dPoint p = c.PointAt(t);
            std::unique_ptr<ON_Curve> out(seg->DuplicateCurve());
            t = closestParameter(*out, p);
            return pieceAt(*out, t);
        }
    }
    if (const auto* pl = ON_PolylineCurve::Cast(&c)) {
        const int n = pl->PointCount();
        if (n >= 2) {
            int i = 0;
            while (i + 2 < n && pl->m_t[i + 1] <= t) ++i;
            const ON_3dPoint p = c.PointAt(t);
            auto line = std::make_unique<ON_LineCurve>(pl->m_pline[i], pl->m_pline[i + 1]);
            t = closestParameter(*line, p);
            return line;
        }
    }
    return std::unique_ptr<ON_Curve>(c.DuplicateCurve());
}

std::optional<double> perpendicularFoot(const ON_Curve& c, const ON_3dPoint& p, double t)
{
    const ON_Interval d = c.Domain();
    auto residual = [&](double u) {
        ON_3dPoint q;
        ON_3dVector d1;
        c.Ev1Der(u, q, d1);
        ON_3dVector w = q - p;
        if (!w.Unitize() || !d1.Unitize()) return 0.0;
        return w * d1;
    };
    // The nearest point first: away from the ends it is a foot.
    const double near = closestParameter(c, p);
    if (std::abs(residual(near)) < 1e-9 || c.PointAt(near).DistanceTo(p) < 1e-12) return near;
    // Else Newton on (C - p) . C' = 0 from where it was picked.
    double u = std::clamp(t, d[0], d[1]);
    for (int i = 0; i < 60; ++i) {
        ON_3dPoint q;
        ON_3dVector d1, d2;
        c.Ev2Der(u, q, d1, d2);
        const ON_3dVector w = q - p;
        const double f = w * d1, df = d1 * d1 + w * d2;
        if (std::abs(df) < 1e-300) break;
        const double next = std::clamp(u - f / df, d[0], d[1]);
        if (std::abs(next - u) < 1e-15 * std::max(1.0, d.Length())) {
            u = next;
            break;
        }
        u = next;
    }
    if (std::abs(residual(u)) < 1e-9) return u;
    return std::nullopt;
}

ON_3dVector acrossCurve(const ON_Curve& c, double t, const ON_3dVector& n)
{
    ON_3dPoint p;
    ON_3dVector d1, d2, T, K;
    c.Ev2Der(t, p, d1, d2);
    ON_EvCurvature(d1, d2, T, K);
    ON_3dVector across = ON_CrossProduct(n, T);
    if (!across.Unitize()) {
        across = ON_CrossProduct(ON_3dVector::XAxis, T);
        if (!across.Unitize()) across = ON_CrossProduct(ON_3dVector::YAxis, T), across.Unitize();
    }
    if (K.Length() > 1e-12 && across * K > 0) across = -across;  // away from where it bends (out of a circle)
    return across;
}

std::optional<ON_Line> lineBetween(const ON_Curve& a, double s, const ON_Curve& b, double t, TwoCurveLine kind, const ON_3dVector& n,
                                   double tol)
{
    const ON_Interval da = a.Domain(), db = b.Domain();
    // The two conditions, each a cosine or sine between unit vectors (0 when met).
    auto conditions = [&](double u, double v, double f[2]) {
        ON_3dPoint pa, pb;
        ON_3dVector ta, tb;
        a.Ev1Der(u, pa, ta);
        b.Ev1Der(v, pb, tb);
        ON_3dVector w = pb - pa;
        if (!w.Unitize() || !ta.Unitize() || !tb.Unitize()) return false;
        const double perpA = w * ta, perpB = w * tb;
        const double tanA = ON_CrossProduct(w, ta) * n, tanB = ON_CrossProduct(w, tb) * n;
        switch (kind) {
        case TwoCurveLine::Perpendicular: f[0] = perpA, f[1] = perpB; break;
        case TwoCurveLine::Tangent: f[0] = tanA, f[1] = tanB; break;
        case TwoCurveLine::TangentPerpendicular: f[0] = tanA, f[1] = perpB; break;
        }
        return true;
    };
    double u = s, v = t;
    const double hu = 1e-7 * std::max(da.Length(), 1e-9), hv = 1e-7 * std::max(db.Length(), 1e-9);
    double f[2];
    if (!conditions(u, v, f)) return std::nullopt;
    // Damped Newton (it keeps to the solution nearest the start where there is a whole family, as between parallel lines).
    for (int it = 0; it < 100; ++it) {
        double fu[2], fv[2];
        const double u1 = std::clamp(u + hu, da[0], da[1]) == u ? u - hu : u + hu, v1 = std::clamp(v + hv, db[0], db[1]) == v ? v - hv : v + hv;
        if (!conditions(u1, v, fu) || !conditions(u, v1, fv)) return std::nullopt;
        const double J[2][2] = {{(fu[0] - f[0]) / (u1 - u), (fv[0] - f[0]) / (v1 - v)}, {(fu[1] - f[1]) / (u1 - u), (fv[1] - f[1]) / (v1 - v)}};
        // (J^T J + l I) step = -J^T f
        const double a11 = J[0][0] * J[0][0] + J[1][0] * J[1][0], a12 = J[0][0] * J[0][1] + J[1][0] * J[1][1],
                     a22 = J[0][1] * J[0][1] + J[1][1] * J[1][1];
        const double lambda = 1e-12 * (a11 + a22) + 1e-300;
        const double g1 = -(J[0][0] * f[0] + J[1][0] * f[1]), g2 = -(J[0][1] * f[0] + J[1][1] * f[1]);
        const double det = (a11 + lambda) * (a22 + lambda) - a12 * a12;
        if (std::abs(det) < 1e-300) break;
        const double du = (g1 * (a22 + lambda) - a12 * g2) / det, dv = ((a11 + lambda) * g2 - a12 * g1) / det;
        double nu = std::clamp(u + du, da[0], da[1]), nv = std::clamp(v + dv, db[0], db[1]);
        double nf[2];
        // Halve the step until it does not make things worse.
        double scale = 1;
        while (scale > 1e-6) {
            if (conditions(nu, nv, nf) && std::hypot(nf[0], nf[1]) <= std::hypot(f[0], f[1]) * (1 + 1e-12)) break;
            scale *= 0.5;
            nu = std::clamp(u + scale * du, da[0], da[1]);
            nv = std::clamp(v + scale * dv, db[0], db[1]);
        }
        if (scale <= 1e-6) break;
        const bool small = std::abs(nu - u) < 1e-15 * std::max(1.0, da.Length()) && std::abs(nv - v) < 1e-15 * std::max(1.0, db.Length());
        u = nu, v = nv, f[0] = nf[0], f[1] = nf[1];
        if (std::hypot(f[0], f[1]) < 1e-14 || small) break;
    }
    if (std::hypot(f[0], f[1]) > 1e-9) return std::nullopt;
    const ON_Line line(a.PointAt(u), b.PointAt(v));
    if (line.Length() <= tol) return std::nullopt;
    return line;
}

}  // namespace dn

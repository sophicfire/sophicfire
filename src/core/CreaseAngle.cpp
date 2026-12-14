// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// DimCreaseAngle (docs/commands/analysis_annotation.md).
#include "core/CreaseAngle.h"

#include <algorithm>
#include <cmath>

#include "core/CurveMath.h"
#include "core/Dimension.h"

namespace dn {

namespace {

// The parameters on `s` of its point nearest `p`, from `uv` (Gauss-Newton; kept on the domain).
ON_2dPoint closestOn(const ON_Surface& s, const ON_3dPoint& p, ON_2dPoint uv)
{
    const ON_Interval du = s.Domain(0), dv = s.Domain(1);
    for (int i = 0; i < 20; ++i) {
        ON_3dPoint q;
        ON_3dVector su, sv;
        if (!s.Ev1Der(uv.x, uv.y, q, su, sv)) break;
        const ON_3dVector f = q - p;
        const double a = su * su, b = su * sv, c = sv * sv, r1 = -(f * su), r2 = -(f * sv);
        const double det = a * c - b * b;
        if (std::abs(det) < 1e-300) break;
        const double x = (r1 * c - r2 * b) / det, y = (a * r2 - b * r1) / det;
        uv.x = std::clamp(uv.x + x, du.Min(), du.Max());
        uv.y = std::clamp(uv.y + y, dv.Min(), dv.Max());
        if (std::abs(x) < 1e-14 * du.Length() && std::abs(y) < 1e-14 * dv.Length()) break;
    }
    return uv;
}

}  // namespace

std::optional<CreaseAt> creaseAt(const ON_Brep& b, int edge, const ON_3dPoint& near, std::string& why)
{
    if (edge < 0 || edge >= b.m_E.Count()) {
        why = "That is not an edge of this object.";
        return std::nullopt;
    }
    const ON_BrepEdge& e = b.m_E[edge];
    if (e.m_ti.Count() != 2) {
        why = e.m_ti.Count() < 2 ? "This edge has only one face." : "More than two faces meet at this edge.";
        return std::nullopt;
    }
    CreaseAt c;
    const double te = closestParameter(e, near);
    c.at = e.PointAt(te);
    c.tangent = e.TangentAt(te);
    if (!c.tangent.Unitize()) {
        why = "The edge has no direction there.";
        return std::nullopt;
    }
    ON_3dVector dirs[2];
    for (int k = 0; k < 2; ++k) {
        const ON_BrepTrim& tr = b.m_T[e.m_ti[k]];
        const ON_BrepFace* face = tr.Face();
        const ON_Surface* s = face ? face->SurfaceOf() : nullptr;
        if (!s) {
            why = "A face of this edge has no surface.";
            return std::nullopt;
        }
        double sNorm = e.Domain().NormalizedParameterAt(te);
        if (tr.m_bRev3d) sNorm = 1 - sNorm;
        const double tt = tr.Domain().ParameterAt(sNorm);
        const ON_3dPoint uv3 = tr.PointAt(tt);
        const ON_2dPoint uv = closestOn(*s, c.at, ON_2dPoint(uv3.x, uv3.y));
        ON_3dVector t2 = tr.TangentAt(tt);
        ON_3dPoint q;
        ON_3dVector su, sv;
        s->Ev1Der(uv.x, uv.y, q, su, sv);
        // The face lies to the left of its trims in (u, v).
        ON_3dVector d = (-t2.y) * su + t2.x * sv;
        d = d - (d * c.tangent) * c.tangent;
        if (!d.Unitize()) {
            why = "A face's direction cannot be found there.";
            return std::nullopt;
        }
        dirs[k] = d;
    }
    c.dir1 = dirs[0];
    c.dir2 = dirs[1];
    c.angle = std::acos(std::clamp(c.dir1 * c.dir2, -1.0, 1.0)) * 180.0 / ON_PI;
    if (c.angle > 179.5) {
        why = "The faces meet smoothly here: there is no crease.";
        return std::nullopt;
    }
    return c;
}

std::unique_ptr<ON_DimAngular> creaseDimension(const CreaseAt& c, const ON_3dPoint& arcPoint)
{
    ON_3dPoint p = arcPoint - ((arcPoint - c.at) * c.tangent) * c.tangent;
    const double r = p.DistanceTo(c.at);
    if (!(r > 0)) return nullptr;
    return makePointsAngleDimension(c.at, c.at + r * c.dir1, c.at + r * c.dir2, p);
}

}  // namespace dn

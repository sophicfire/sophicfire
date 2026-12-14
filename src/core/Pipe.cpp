// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Pipe.h"

#include <algorithm>
#include <cmath>

#include "core/CurveMath.h"
#include "core/Sweep.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

// The open edge of `b` whose middle is nearest `c` (the circle at one end of the pipe).
const ON_BrepEdge* openEdgeNear(const ON_Brep& b, const ON_3dPoint& c)
{
    const ON_BrepEdge* best = nullptr;
    double bd = 1e300;
    for (int i = 0; i < b.m_E.Count(); ++i) {
        const ON_BrepEdge& e = b.m_E[i];
        if (e.m_ti.Count() != 1) continue;
        const double d = e.PointAt(e.Domain().Mid()).DistanceTo(c) + e.PointAt(e.Domain().Min()).DistanceTo(c);
        if (d < bd) {
            bd = d;
            best = &e;
        }
    }
    return best;
}

// Half a sphere closing the pipe's end at `c` (outward along `out`), starting where that end's edge
// starts so the two edges match point for point.
std::unique_ptr<ON_Brep> roundEnd(const ON_Brep& pipe, const ON_3dPoint& c, ON_3dVector out, double tol)
{
    const ON_BrepEdge* e = openEdgeNear(pipe, c);
    if (!e || !out.Unitize()) return nullptr;
    const ON_3dPoint p0 = e->PointAtStart();
    const ON_3dVector side = p0 - c;
    const double r = side.Length();
    if (r <= tol) return nullptr;
    const ON_3dPoint tip = c + r * out;
    const ON_3dPoint mid = c + std::sqrt(0.5) * side + std::sqrt(0.5) * r * out;
    const ON_ArcCurve quarter(ON_Arc(p0, mid, tip));
    std::string why;
    return revolveCurve(quarter, ON_Line(c, c + out), 2 * ON_PI, tol, why);
}

// The tightest bend of the path, as a radius (infinite for straight paths).
double tightestBend(const ON_Curve& c)
{
    double k = 0;
    const ON_Interval d = c.Domain();
    for (int i = 0; i <= 400; ++i) {
        const ON_3dVector kv = c.CurvatureAt(d.ParameterAt(i / 400.0));
        k = std::max(k, kv.Length());
    }
    return k > 1e-12 ? 1.0 / k : 1e300;
}

}  // namespace

PipeResult makePipe(const ON_Curve& path, const std::vector<std::pair<ON_3dPoint, double>>& radii, PipeCap cap, double tol)
{
    PipeResult out;
    if (radii.empty()) {
        out.error = "No radius given.";
        return out;
    }
    double biggest = 0;
    for (const auto& [p, r] : radii) {
        if (!(r > tol)) {
            out.error = "The radius must be more than zero.";
            return out;
        }
        biggest = std::max(biggest, r);
    }
    const bool closed = path.IsClosed();
    SweepResult s = sweepCircles(path, radii, closed, tol);
    if (!s.brep) {
        out.error = s.error.empty() ? "The pipe could not be made." : s.error;
        return out;
    }
    if (biggest > tightestBend(path) + tol)
        out.warning = "The radius is larger than the path's bend somewhere: the pipe may run into itself there.";
    if (closed || cap == PipeCap::None) {
        out.brep = std::move(s.brep);
        return out;
    }
    if (cap == PipeCap::Flat) {
        // Card NODEDRAG: which way is out is seen from the path (a point of the tube and its normal point away from the
        // nearest point of the path), not from a mesh of the whole solid (two thirds of a polyline pipe's time).
        CapResult c = capPlanarHoles(*s.brep, tol, false);
        if (c.brep && c.brep->IsSolid() && c.brep->m_F.Count() > 0) {
            const ON_BrepFace& f = c.brep->m_F[0];  // the tube (the caps come after it)
            const ON_Interval du = f.Domain(0), dv = f.Domain(1);
            ON_3dPoint p;
            ON_3dVector n;
            if (f.EvNormal(du.ParameterAt(0.37), dv.ParameterAt(0.41), p, n)) {
                const ON_3dPoint q = path.PointAt(closestParameter(path, p));
                if ((p - q) * n < 0) c.brep->Flip();
                c.brep->SetSolidOrientationForExperts(1);
            } else
                finishSolid(*c.brep);
        }
        if (c.brep) out.brep = std::move(c.brep);
        else out.brep = std::move(s.brep), out.warning = "The ends could not be capped.";
        return out;
    }
    // Round: half spheres at both ends, joined on.
    const ON_Interval d = path.Domain();
    auto a = roundEnd(*s.brep, path.PointAtStart(), -path.TangentAt(d.Min()), tol);
    auto b = roundEnd(*s.brep, path.PointAtEnd(), path.TangentAt(d.Max()), tol);
    if (a && b) {
        JoinBrepsResult j = joinBreps({s.brep.get(), a.get(), b.get()}, std::max(tol, 1e-6));
        if (j.breps.size() == 1 && j.used[0].size() == 3 && j.breps[0]->IsSolid()) {
            out.brep = std::move(j.breps[0]);
            return out;
        }
    }
    out.brep = std::move(s.brep);
    out.warning = "The round ends could not be joined on; the pipe is left open.";
    return out;
}

}  // namespace dn

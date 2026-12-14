// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Project.h"

#include <algorithm>
#include <cmath>

#include "core/CurveTools.h"
#include "core/SurfaceIntersect.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

// A length that reaches from anywhere on `c` past all of `target` along any direction.
double reach(const ON_Curve& c, const ON_Brep& target)
{
    ON_BoundingBox box = c.BoundingBox();
    box.Union(target.BoundingBox());
    return 2 * box.Diagonal().Length() + 1;
}

// Card NODEGAP2 (9-8, small squares projected onto folded panels): a polyline onto a flat face needs no surface
// intersection: each corner is moved along `d` onto the face's plane, and the projected polyline is kept where it lies
// inside the face's loops (even-odd over all of them, so holes stay out). Hundreds of these took 90 ms each as general
// intersections. False when the face is not flat (the caller intersects then).
bool polylineOntoFlatFace(const ON_SimpleArray<ON_3dPoint>& pts, const ON_BrepFace& f, const ON_3dVector& d, double tol,
                          std::vector<std::unique_ptr<ON_Curve>>& out)
{
    ON_Plane plane;
    const ON_Surface* srf = f.SurfaceOf();
    if (!srf || !srf->IsPlanar(&plane, tol)) return false;
    const double dn = d * plane.zaxis;
    if (std::abs(dn) < 1e-9) return true;  // seen edge-on: nothing lands
    std::vector<std::pair<ON_2dPoint, ON_2dPoint>> edges;  // the loops' sides, in the plane's (x, y)
    for (int li = 0; li < f.LoopCount(); ++li) {
        const ON_BrepLoop* loop = f.Loop(li);
        std::vector<ON_2dPoint> poly;
        for (int ti = 0; loop && ti < loop->TrimCount(); ++ti) {
            const ON_BrepTrim* t = loop->Trim(ti);
            if (!t) continue;
            const ON_Interval dom = t->Domain();
            const int n = t->IsLinear(1e-9) ? 1 : 64;
            for (int k = 0; k < n; ++k) {
                const ON_3dPoint uv = t->PointAt(dom.ParameterAt(double(k) / n));
                double x = 0, y = 0;
                plane.ClosestPointTo(srf->PointAt(uv.x, uv.y), &x, &y);
                poly.emplace_back(x, y);
            }
        }
        for (size_t i = 0; i < poly.size(); ++i) edges.emplace_back(poly[i], poly[(i + 1) % poly.size()]);
    }
    auto inside = [&](const ON_2dPoint& q) {
        bool in = false;
        for (const auto& [a, b] : edges)
            if ((a.y > q.y) != (b.y > q.y) && q.x < a.x + (q.y - a.y) * (b.x - a.x) / (b.y - a.y)) in = !in;
        return in;
    };
    std::vector<ON_2dPoint> flat;
    for (int i = 0; i < pts.Count(); ++i) {
        const ON_3dPoint q = pts[i] + (((plane.origin - pts[i]) * plane.zaxis) / dn) * d;
        double x = 0, y = 0;
        plane.ClosestPointTo(q, &x, &y);
        flat.emplace_back(x, y);
    }
    ON_3dPointArray run;
    auto finish = [&] {
        if (run.Count() >= 2 && run[0].DistanceTo(*run.Last()) + (run.Count() > 2 ? 1.0 : 0.0) > tol)
            out.push_back(std::make_unique<ON_PolylineCurve>(run));
        run.Empty();
    };
    auto add = [&](const ON_2dPoint& q) {
        const ON_3dPoint p = plane.PointAt(q.x, q.y);
        if (run.Count() == 0 || run.Last()->DistanceTo(p) > 1e-12) run.Append(p);
    };
    for (size_t i = 0; i + 1 < flat.size(); ++i) {
        const ON_2dPoint a = flat[i], b = flat[i + 1];
        const ON_2dVector ab = b - a;
        std::vector<double> ts = {0.0, 1.0};
        for (const auto& [p, q] : edges) {
            const ON_2dVector pq = q - p, ap = p - a;
            const double den = ab.x * pq.y - ab.y * pq.x;
            if (std::abs(den) < 1e-300) continue;
            const double t = (ap.x * pq.y - ap.y * pq.x) / den, u = (ap.x * ab.y - ap.y * ab.x) / den;
            if (t > 0 && t < 1 && u >= 0 && u <= 1) ts.push_back(t);
        }
        std::sort(ts.begin(), ts.end());
        for (size_t k = 0; k + 1 < ts.size(); ++k) {
            if (ts[k + 1] - ts[k] < 1e-12) continue;
            const double m = 0.5 * (ts[k] + ts[k + 1]);
            if (inside(a + m * ab)) {
                add(a + ts[k] * ab);
                add(a + ts[k + 1] * ab);
            } else {
                finish();
            }
        }
    }
    finish();
    return true;
}

}  // namespace

std::vector<std::unique_ptr<ON_Curve>> projectCurve(const ON_Curve& c, const ON_Brep& target, const ON_3dVector& dir,
                                                    double tol)
{
    std::vector<std::unique_ptr<ON_Curve>> out;
    ON_3dVector d = dir;
    if (!d.Unitize()) return out;
    // The curve swept along the direction, from far behind to far in front: a sheet (or a tube for a
    // closed curve) whose meeting with the target is the projection.
    {
        ON_SimpleArray<ON_3dPoint> pts;
        bool flat = c.IsPolyline(&pts) >= 2;
        for (int fi = 0; flat && fi < target.m_F.Count(); ++fi) {
            ON_Plane pl;
            flat = target.m_F[fi].SurfaceOf() && target.m_F[fi].SurfaceOf()->IsPlanar(&pl, tol);
        }
        if (flat) {
            std::vector<std::unique_ptr<ON_Curve>> kept;
            for (int fi = 0; fi < target.m_F.Count(); ++fi) polylineOntoFlatFace(pts, target.m_F[fi], d, tol, kept);
            for (auto& x : joinAll(std::move(kept), tol)) out.push_back(std::move(x));
            return out;
        }
    }
    const double L = reach(c, target);
    std::unique_ptr<ON_Curve> back(c.DuplicateCurve());
    if (!back || !back->Translate(-L * d)) return out;
    std::string why;
    auto sheet = extrudeCurve(*back, 2 * L * d, false, tol, why);
    if (!sheet) return out;
    // Face by face, leaving out pieces that run along the direction itself: those lie on faces seen
    // edge-on (a box's sides, from above), where nothing lands. Then join what touches.
    BrepCuts cuts = cutsBetween(*sheet, target, tol);
    std::vector<std::unique_ptr<ON_Curve>> kept;
    for (auto& cut : cuts.cuts) {
        if (!cut.curve) continue;
        bool along = true;
        const ON_Interval dom = cut.curve->Domain();
        for (int i = 0; i <= 4 && along; ++i) {
            const ON_3dVector t = cut.curve->TangentAt(dom.ParameterAt(i / 4.0));
            along = std::abs(t * d) > 1 - 1e-6;
        }
        if (!along) kept.push_back(std::move(cut.curve));
    }
    for (auto& c : joinAll(std::move(kept), tol)) out.push_back(std::move(c));
    return out;
}

std::unique_ptr<ON_Curve> projectControlPoints(const ON_Curve& c, const ON_Brep& target, const ON_3dVector& dir,
                                               double tol, std::string& why)
{
    if (target.m_F.Count() != 1) {
        why = "Loose projects onto a single surface only.";
        return nullptr;
    }
    ON_3dVector d = dir;
    if (!d.Unitize()) return nullptr;
    auto nc = std::make_unique<ON_NurbsCurve>();
    if (!c.GetNurbForm(*nc)) {
        why = "That curve cannot be projected loosely.";
        return nullptr;
    }
    const double L = reach(c, target);
    for (int i = 0; i < nc->CVCount(); ++i) {
        ON_4dPoint h;
        nc->GetCV(i, h);
        const double w = nc->IsRational() ? h.w : 1.0;
        const ON_3dPoint p(h.x / w, h.y / w, h.z / w);
        const ON_LineCurve ray(p - L * d, p + L * d);
        const auto hits = intersectCurveBrep(ray, target, tol);
        if (hits.empty()) {
            why = "Some control points fall outside the surface.";
            return nullptr;
        }
        const ON_3dPoint q = *std::min_element(hits.begin(), hits.end(), [&](const ON_3dPoint& a, const ON_3dPoint& b) {
            return a.DistanceTo(p) < b.DistanceTo(p);
        });
        nc->SetCV(i, ON_4dPoint(q.x * w, q.y * w, q.z * w, w));
    }
    return nc;
}

}  // namespace dn

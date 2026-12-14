// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "TransformMore.h"

#include <algorithm>
#include <cmath>

#include "core/ControlPoints.h"
#include "core/CurveMath.h"
#include "core/SurfaceTools.h"
#include "core/Document.h"
#include "core/OrientOnSrf.h"

namespace dn {

namespace {

// A unit vector square to `t`, as near the construction plane as it can be.
ON_3dVector acrossInPlane(const ON_3dVector& t, const ON_Plane& cplane)
{
    ON_3dVector n = ON_CrossProduct(cplane.zaxis, t);
    if (!n.Unitize()) {
        n = ON_CrossProduct(t, cplane.xaxis);
        n.Unitize();
    }
    return n;
}

bool curveFrame(const ON_Curve& c, int index, const ON_Plane& cplane, UVNFrame& out)
{
    const int count = int(controlPoints(c).size());
    if (index < 0 || index >= count) return false;
    double t = 0;
    ON_NurbsCurve n;
    if (c.GetNurbForm(n) && n.CVCount() >= count && index < n.CVCount()) {
        t = n.GrevilleAbcissa(index);
    } else {
        // A polyline's vertex, or a point we can only find again: the curve's place nearest it.
        t = closestParameter(c, controlPoints(c)[size_t(index)]);
    }
    t = std::clamp(t, c.Domain().Min(), c.Domain().Max());
    ON_3dPoint p;
    ON_3dVector d1, d2;
    if (!c.Ev2Der(t, p, d1, d2)) return false;
    ON_3dVector T = d1;
    if (!T.Unitize()) {
        T = c.TangentAt(t);
        if (!T.Unitize()) return false;
    }
    // Towards the bend; where the curve is straight, across it in the construction plane.
    ON_3dVector T2, N;
    if (!ON_EvCurvature(d1, d2, T2, N)) N = ON_3dVector::ZeroVector;
    if (N.Length() < 1e-12 || !N.Unitize()) N = acrossInPlane(T, cplane);
    ON_3dVector B = ON_CrossProduct(T, N);
    B.Unitize();
    out = {p, T, N, B};
    return true;
}

const ON_Brep* oneFace(const ON_Geometry& g)
{
    const auto* b = ON_Brep::Cast(&g);
    return b && b->m_F.Count() == 1 ? b : nullptr;
}

bool surfaceFrame(const ON_Geometry& g, int index, UVNFrame& out)
{
    const ON_Brep* b = oneFace(g);
    if (!b) return false;
    int nu = 0, nv = 0;
    std::vector<int> grid;
    if (!controlPointGrid(g, nu, nv, grid)) return false;
    const ON_BrepFace& face = b->m_F[0];
    ON_NurbsSurface ns;
    if (!face.GetNurbForm(ns) || ns.CVCount(0) != nu || ns.CVCount(1) != nv) return false;
    // The first grid place of this point (a seam's two sides share one number: either will do).
    int gi = -1, gj = -1;
    for (int j = 0; j < nv && gi < 0; ++j)
        for (int i = 0; i < nu; ++i)
            if (grid[size_t(i + j * nu)] == index) {
                gi = i, gj = j;
                break;
            }
    if (gi < 0) return false;
    double u = std::clamp(ns.GrevilleAbcissa(0, gi), ns.Domain(0).Min(), ns.Domain(0).Max());
    double v = std::clamp(ns.GrevilleAbcissa(1, gj), ns.Domain(1).Min(), ns.Domain(1).Max());
    ON_3dPoint p;
    ON_3dVector su, sv;
    auto eval = [&](double uu, double vv) { return face.Ev1Der(uu, vv, p, su, sv); };
    if (!eval(u, v)) return false;
    // A side collapsed to a point (a pole) has no direction there: taken from a little way in.
    if (su.Length() < 1e-12 || sv.Length() < 1e-12) {
        const ON_Interval du = face.Domain(0), dv = face.Domain(1);
        const double uu = du.ParameterAt(std::clamp(du.NormalizedParameterAt(u), 1e-4, 1 - 1e-4));
        const double vv = dv.ParameterAt(std::clamp(dv.NormalizedParameterAt(v), 1e-4, 1 - 1e-4));
        ON_3dPoint keep = p;
        if (!eval(uu, vv)) return false;
        p = keep;
    }
    ON_3dVector n = ON_CrossProduct(su, sv);
    if (!su.Unitize() || !sv.Unitize() || !n.Unitize()) return false;
    if (face.m_bRev) n = -n;
    out = {p, su, sv, n};
    return true;
}

}  // namespace

bool uvnFrame(const ON_Geometry& g, int index, const ON_Plane& cplane, UVNFrame& out)
{
    if (const auto* c = ON_Curve::Cast(&g)) return curveFrame(*c, index, cplane, out);
    return surfaceFrame(g, index, out);
}

std::unique_ptr<ON_Geometry> movedUVN(const ON_Geometry& g, const std::vector<int>& indices, double du, double dv, double dn,
                                      const ON_Plane& cplane, double tol)
{
    std::vector<ON_3dPoint> pts = controlPoints(g);
    // Every frame from the shape as it was, so moving one point does not turn the next one's directions.
    std::vector<std::pair<int, ON_3dVector>> moves;
    for (int i : indices) {
        if (i < 0 || i >= int(pts.size())) continue;
        UVNFrame f;
        if (!uvnFrame(g, i, cplane, f)) return nullptr;
        moves.emplace_back(i, du * f.u + dv * f.v + dn * f.n);
    }
    if (moves.empty()) return nullptr;
    for (const auto& [i, d] : moves) pts[size_t(i)] += d;
    return withControlPoints(g, pts, tol);
}

std::string applyUVN(Document& doc, double du, double dv, double dn, const ON_Plane& cplane, int& moved)
{
    moved = 0;
    std::string problem;
    for (const auto& [id, indices] : doc.selectedPoints()) {
        const Object* o = doc.find(id);
        if (!o || indices.empty()) continue;
        if (!ON_Curve::Cast(o->geometry.get()) && !oneFace(*o->geometry)) {
            problem = "MoveUVN moves the control points of curves and surfaces only.";
            continue;
        }
        auto g = movedUVN(*o->geometry, indices, du, dv, dn, cplane, doc.absoluteTolerance());
        if (!g) {
            problem = kPointsNotMoved;
            continue;
        }
        doc.replace(id, *g);
        moved += int(indices.size());
    }
    return problem;
}

std::unique_ptr<ON_Curve> fixedLengthEdit(const ON_Curve& c, int index, const ON_3dPoint& to, double length)
{
    std::vector<ON_3dPoint> pts = controlPoints(c);
    if (index < 0 || index >= int(pts.size()) || !(length > 0)) return nullptr;
    pts[size_t(index)] = to;
    auto g = withControlPoints(c, pts);
    auto* moved = ON_Curve::Cast(g.get());
    if (!moved) return nullptr;
    const double now = arcLength(*moved, moved->Domain().Min(), moved->Domain().Max());
    if (!(now > 1e-12)) return nullptr;
    moved->Transform(ON_Xform::ScaleTransformation(to, length / now));
    g.release();
    return std::unique_ptr<ON_Curve>(moved);
}

ON_Plane curveOwnPlane(const ON_Curve& c, const ON_Plane& cplane)
{
    ON_Plane pl;
    const ON_BoundingBox box = c.BoundingBox();
    if (!c.IsPlanar(&pl, 1e-6)) pl = cplane;
    // Keep the curve's own plane but name its x the construction plane's x (as near as the plane allows), so a curve
    // drawn on the construction plane keeps its look.
    ON_3dVector x = cplane.xaxis - (cplane.xaxis * pl.zaxis) * pl.zaxis;
    if (!x.Unitize()) {
        x = cplane.yaxis - (cplane.yaxis * pl.zaxis) * pl.zaxis;
        x.Unitize();
    }
    ON_3dVector z = pl.zaxis;
    if (z * cplane.zaxis < 0) z = -z;
    ON_3dPoint o = pl.ClosestPointTo(box.Center());
    return ON_Plane(o, x, ON_CrossProduct(z, x));
}

ON_Plane acrossEdgePlane(const ON_Curve& edge, const ON_3dPoint& p, const ON_3dVector& up)
{
    const double t = closestParameter(edge, p);
    ON_3dVector T = edge.TangentAt(t);
    T.Unitize();
    ON_3dVector x = up - (up * T) * T;
    if (!x.Unitize()) {
        x = ON_CrossProduct(T, ON_3dVector::ZAxis);
        if (!x.Unitize()) x = ON_CrossProduct(T, ON_3dVector::XAxis);
        x.Unitize();
    }
    const ON_3dVector y = ON_CrossProduct(T, x);
    return ON_Plane(edge.PointAt(t), x, y);
}

double maelstromShare(double distance, double radius)
{
    if (!(radius > 0) || distance >= radius) return 0;
    const double s = std::max(0.0, distance / radius);
    return (1 - s) * (1 - s) * (1 + 2 * s);  // 1 at the axis, 0 at the radius, flat at both
}

Morph maelstromMorph(const ON_Plane& plane, double radius, double angle)
{
    return [plane, radius, angle](const ON_3dPoint& x) {
        const ON_3dVector d = x - plane.origin;
        const double a = d * plane.xaxis, b = d * plane.yaxis, h = d * plane.zaxis;
        const double share = maelstromShare(std::hypot(a, b), radius);
        if (share == 0) return x;
        const double t = angle * share, c = std::cos(t), s = std::sin(t);
        return plane.origin + (a * c - b * s) * plane.xaxis + (a * s + b * c) * plane.yaxis + h * plane.zaxis;
    };
}

ON_Xform splopXform(const ON_Plane& from, const ON_BrepFace& face, const ON_3dPoint& p, double scale, double degrees)
{
    ON_Plane to;
    if (!faceFrameAt(face, p, false, degrees, to)) return ON_Xform::Nan;
    ON_Xform change;
    change.Rotation(from, to);
    return change * ON_Xform::ScaleTransformation(from.origin, scale > 0 ? scale : 1);
}

Morph splopMorph(const ON_Plane& from, const ON_BrepFace& face, const ON_3dPoint& p, double scale, double degrees)
{
    ON_Plane to;
    double u0 = 0, v0 = 0;
    if (!faceFrameAt(face, p, false, degrees, to) || !face.SurfaceOf()) return {};
    nearestOnSurface(*face.SurfaceOf(), p, u0, v0);
    const double k = scale > 0 ? scale : 1;
    const ON_BrepFace* f = &face;
    const ON_Interval du = face.Domain(0), dv = face.Domain(1);
    const double side = face.m_bRev ? -1 : 1;
    return [=](const ON_3dPoint& x) {
        const ON_3dVector d = x - from.origin;
        const double a = k * (d * from.xaxis), b = k * (d * from.yaxis), h = k * (d * from.zaxis);
        // The offset across, walked along the face in a few steps (each by the face's first derivatives there).
        ON_3dVector across = a * to.xaxis + b * to.yaxis;
        double u = u0, v = v0;
        const int steps = 8;
        for (int i = 0; i < steps; ++i) {
            ON_3dPoint q;
            ON_3dVector su, sv;
            if (!f->Ev1Der(u, v, q, su, sv)) break;
            const ON_3dVector step = across / steps;
            const double a11 = su * su, a12 = su * sv, a22 = sv * sv, det = a11 * a22 - a12 * a12;
            if (std::abs(det) < 1e-24) break;
            const double r1 = su * step, r2 = sv * step;
            u = std::clamp(u + (a22 * r1 - a12 * r2) / det, du.Min(), du.Max());
            v = std::clamp(v + (a11 * r2 - a12 * r1) / det, dv.Min(), dv.Max());
            // The rest of the way keeps square to the normal here.
            ON_3dVector n = ON_CrossProduct(su, sv);
            if (n.Unitize()) across = across - (across * n) * n;
        }
        ON_3dPoint q;
        ON_3dVector n;
        if (!f->EvNormal(u, v, q, n)) return to.PointAt(a, b, h);
        return q + side * h * n;
    };
}

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Freeform and primitive surface nodes (docs/commands/surface_intersect_nodes.md; batch 24 card J): surfaces from
// corners, boundaries and edge curves, extrusions (straight, between planes, to a point, along a curve, with sloped
// sides), lofts (plain with options, fitted, through control points), network, revolve and rail revolve, ruled and sum
// surfaces, surfaces from a grid of points, pipes, sweeps and patches; boxes in several ways, spheres (plain, of quad
// patches, through four points, fitted), cylinders, cones, and rectangles through a box or round a shape.
// The geometry is the core's (Loft.h, EdgeSrf.h, ExtrudeVariants.h, Sweep.h, Pipe.h, PatchDrape.h ...).
#include <algorithm>
#include <cmath>

#include "core/Contour.h"
#include "core/EdgeSrf.h"
#include "core/ExtrudeSrf.h"
#include "core/ExtrudeVariants.h"
#include "core/Loft.h"
#include "core/NetworkSrf.h"
#include "core/PatchDrape.h"
#include "core/Pipe.h"
#include "core/RailRevolve.h"
#include "core/Rebuild.h"
#include "core/SurfaceTools.h"
#include "core/Sweep.h"
#include "core/BoundingBox.h"
#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/ThroughPoints.h"
#include "core/Tr.h"
#include "core/nodes/KindsSrfShared.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib::srfx {

namespace {

bool outBrep(RunArgs& a, size_t o, std::unique_ptr<ON_Brep> b, const std::string& why, std::string& error)
{
    if (!b) {
        error = why.empty() ? tr("The surface could not be made.") : tr(why.c_str());
        return false;
    }
    a.out[o].push_back(geometry(std::move(b)));
    return true;
}

const ON_Curve* curveIn(const Data& d, std::string& error, const std::string& what)
{
    const ON_Curve* c = curveOf(d);
    if (!c) error = what;
    return c;
}

// A line from a line (or any curve: start to end) input; the world Z axis through the origin when empty.
bool axisOf(const Data& d, ON_Line& line, std::string& error)
{
    if (d.empty() || d[0].empty()) {
        line = ON_Line(ON_3dPoint::Origin, ON_3dPoint(0, 0, 1));
        return true;
    }
    const ON_Curve* c = curveOf(d);
    if (!c || c->PointAtStart().DistanceTo(c->PointAtEnd()) <= ON_ZERO_TOLERANCE) {
        error = tr("Axis takes a line.");
        return false;
    }
    line = ON_Line(c->PointAtStart(), c->PointAtEnd());
    return true;
}

// A bilinear patch through four corners (D the same as C makes a three-sided one).
std::unique_ptr<ON_Brep> bilinear(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, const ON_3dPoint& d)
{
    ON_NurbsSurface s(3, false, 2, 2, 2, 2);
    s.MakeClampedUniformKnotVector(0, 1.0);
    s.MakeClampedUniformKnotVector(1, 1.0);
    s.SetCV(0, 0, a);
    s.SetCV(1, 0, b);
    s.SetCV(1, 1, c);
    s.SetCV(0, 1, d);
    return std::unique_ptr<ON_Brep>(s.BrepForm());
}

// Joined into one polysurface when they meet; the first when they do not.
std::unique_ptr<ON_Brep> joined(std::vector<std::unique_ptr<ON_Brep>> parts, double tol)
{
    std::vector<const ON_Brep*> ptrs;
    for (auto& p : parts)
        if (p) ptrs.push_back(p.get());
    if (ptrs.empty()) return nullptr;
    if (ptrs.size() == 1) return std::move(parts[0]);
    JoinBrepsResult j = joinBreps(ptrs, tol);
    if (!j.breps.empty()) {
        std::unique_ptr<ON_Brep> b = std::move(j.breps[0]);
        if (b->IsSolid()) finishSolid(*b);
        return b;
    }
    auto all = std::make_unique<ON_Brep>();
    for (const ON_Brep* p : ptrs) all->Append(*p);
    return all;
}

// A rectangle surface on `p` covering x and y.
std::unique_ptr<ON_Brep> rectangleOn(const ON_Plane& p, ON_Interval x, ON_Interval y)
{
    if (x.Length() <= ON_ZERO_TOLERANCE || y.Length() <= ON_ZERO_TOLERANCE) return nullptr;
    ON_PlaneSurface ps(p);
    ps.SetExtents(0, x, true);
    ps.SetExtents(1, y, true);
    return std::unique_ptr<ON_Brep>(ps.BrepForm());
}

// The extent of geometry in a plane's coordinates.
ON_BoundingBox boxInPlane(const ON_Geometry& g, const ON_Plane& p)
{
    // Card 77H: found from the shape itself (tightBoxIn), not its control points: a circle of radius 3 on a turned plane
    // has a 6 x 6 box, not the box of its control polygon.
    return dn::tightBoxIn({&g}, p);
}

bool sphereOut(RunArgs& a, const ON_3dPoint& centre, double r, std::string& error)
{
    if (!(r > ON_ZERO_TOLERANCE) || !std::isfinite(r)) {
        error = tr("The points do not make a sphere.");
        return false;
    }
    a.out[0].push_back(Value::point(centre));
    a.out[1].push_back(Value::number(r));
    a.out[2].push_back(geometry(ON_BrepSphere(ON_Sphere(centre, r))));
    return true;
}

// Solves the 4 x 4 system m x = r (Gaussian elimination with pivoting); false when singular.
bool solve4(double m[4][5], double x[4])
{
    for (int c = 0; c < 4; ++c) {
        int piv = c;
        for (int r = c + 1; r < 4; ++r)
            if (std::abs(m[r][c]) > std::abs(m[piv][c])) piv = r;
        if (std::abs(m[piv][c]) < 1e-14) return false;
        for (int k = 0; k < 5; ++k) std::swap(m[c][k], m[piv][k]);
        for (int r = 0; r < 4; ++r) {
            if (r == c) continue;
            const double f = m[r][c] / m[c][c];
            for (int k = c; k < 5; ++k) m[r][k] -= f * m[c][k];
        }
    }
    for (int i = 0; i < 4; ++i) x[i] = m[i][4] / m[i][i];
    return true;
}

// The sphere x^2+y^2+z^2 + D x + E y + F z + G = 0 nearest the points (least squares; exact through four).
bool fitSphere(const std::vector<ON_3dPoint>& pts, ON_3dPoint& centre, double& r)
{
    if (pts.size() < 4) return false;
    // Relative to the points' mean, for a well-conditioned system.
    ON_3dVector mean(0, 0, 0);
    for (const auto& p : pts) mean += ON_3dVector(p);
    mean /= double(pts.size());
    double m[4][5] = {};
    for (const auto& q : pts) {
        const ON_3dVector p = ON_3dVector(q) - mean;
        const double row[4] = {p.x, p.y, p.z, 1}, rhs = -(p.x * p.x + p.y * p.y + p.z * p.z);
        for (int i = 0; i < 4; ++i) {
            for (int j = 0; j < 4; ++j) m[i][j] += row[i] * row[j];
            m[i][4] += row[i] * rhs;
        }
    }
    double x[4];
    if (!solve4(m, x)) return false;
    const ON_3dVector c(-x[0] / 2, -x[1] / 2, -x[2] / 2);
    const double rr = c * c - x[3];
    if (rr <= 0) return false;
    centre = ON_3dPoint(c + mean);
    r = std::sqrt(rr);
    return true;
}

// A closed polyline's corners (without the repeated last), false when it is not one.
bool corners(const ON_Curve& c, std::vector<ON_3dPoint>& pts)
{
    bool closed = false;
    if (!polylineVertices(c, pts, closed) || !closed) return false;
    if (pts.size() > 1 && pts.front().DistanceTo(pts.back()) <= ON_ZERO_TOLERANCE) pts.pop_back();
    return pts.size() >= 3;
}

std::vector<NodeKind> freeformKinds()
{
    std::vector<NodeKind> ks;
    // ---------------------------------------------------------------- freeform
    {
        NodeKind k = kind("sf.four_point", "Four Point Surface", "Surface");
        k.inputs = {in("A", Type::Point, point(0, 0, 0)), in("B", Type::Point, point(10, 0, 0)), in("C", Type::Point, point(10, 10, 0)),
                    maybe(in("D", Type::Point))};
        k.outputs = {out("Surface", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_3dPoint A = pointOf(a.in[0]), B = pointOf(a.in[1]), C = pointOf(a.in[2]);
            const ON_3dPoint D = a.in[3].empty() ? C : pointOf(a.in[3]);
            if (ON_CrossProduct(B - A, C - A).Length() <= ON_ZERO_TOLERANCE && ON_CrossProduct(C - A, D - A).Length() <= ON_ZERO_TOLERANCE) {
                error = tr("The corners lie on one line.");
                return false;
            }
            return outBrep(a, 0, bilinear(A, B, C, D), "", error);
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A surface with three or four corner points")));
    }
    {
        NodeKind k = kind("sf.boundary", "Boundary Surfaces", "Surface");
        k.inputs = {whole("Curves", Type::Geometry)};
        k.outputs = {out("Surfaces", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            auto curves = curvesIn(a.in[0]);
            if (curves.empty()) {
                error = tr("Curves takes closed planar curves.");
                return false;
            }
            const double tol = tolerance(a.ctx);
            // Card 77H (58L: sections of a capped loft, 24/10 guides): a section through a seam or a cap's edge can come
            // in two pieces, or with a gap a little over the tolerance, and was left out as open. Open curves are joined,
            // and a gap under a hundredth of the curve's length closed with a straight piece, before the surfaces are made.
            std::vector<std::unique_ptr<ON_Curve>> mended;
            {
                ON_SimpleArray<const ON_Curve*> open;
                std::vector<const ON_Curve*> kept;
                for (const ON_Curve* c : curves)
                    if (c->IsClosed()) kept.push_back(c);
                    else open.Append(c);
                if (open.Count() > 0) {
                    ON_SimpleArray<ON_Curve*> joined;
                    ON_JoinCurves(open, joined, std::max(tol * 10, 1e-6), false);
                    for (int i = 0; i < joined.Count(); ++i) {
                        std::unique_ptr<ON_Curve> c(joined[i]);
                        if (!c) continue;
                        const double gap = c->PointAtStart().DistanceTo(c->PointAtEnd());
                        const double len = arcLength(*c, c->Domain().Min(), c->Domain().Max());
                        if (!c->IsClosed() && gap > 0 && gap < len * 0.01) {
                            auto pc = std::make_unique<ON_PolyCurve>();
                            ON_3dPoint from = c->PointAtEnd(), to = c->PointAtStart();
                            pc->Append(c.release());
                            pc->Append(new ON_LineCurve(from, to));
                            c = std::move(pc);
                        }
                        mended.push_back(std::move(c));
                    }
                    for (auto& c : mended) kept.push_back(c.get());
                    curves = kept;
                }
            }
            PlanarSurfaces ps = planarSurfaces(curves, ON_3dVector::ZAxis, tol);
            if (ps.open || ps.nonPlanar) a.warnings.push_back(tr("Some curves are open or not planar: they are left out."));
            if (!ps.crossing.empty()) {  // N-G2: say which, by their place in the list
                std::string which;
                for (size_t i : ps.crossing) which += (which.empty() ? "" : ", ") + std::to_string(i);
                a.warnings.push_back(tr("Curve %1 crosses another curve: it is a surface of its own, not a hole (Region Difference cuts a notch).", which));
            }
            for (auto& b : ps.breps) a.out[0].push_back(geometry(std::move(b)));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Flat surfaces inside closed planar curves; curves inside others make holes")));
    }
    {
        NodeKind k = kind("sf.edge", "Edge Surface", "Surface");
        k.inputs = {in("A", Type::Geometry), in("B", Type::Geometry), maybe(in("C", Type::Geometry)), maybe(in("D", Type::Geometry))};
        k.outputs = {out("Surface", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<const ON_Curve*> cs;
            for (size_t i = 0; i < 4; ++i)
                if (const ON_Curve* c = curveOf(a.in[i])) cs.push_back(c);
            if (cs.size() < 2) {
                error = tr("Edge Surface takes two, three or four curves.");
                return false;
            }
            EdgeSrfResult r = edgeSurface(cs, tolerance(a.ctx));
            return outBrep(a, 0, std::move(r.brep), r.error, error);
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A surface from two, three or four edge curves")));
    }
    {
        NodeKind k = kind("sf.extrude", "Extrude", "Surface");
        k.inputs = {in("Base", Type::Any), in("Direction", Type::Vector, vector(0, 0, 10))};
        k.outputs = {out("Extrusion", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_3dVector dir = vectorOf(a.in[1]);
            if (dir.Length() <= ON_ZERO_TOLERANCE) {
                error = tr("Direction must not be zero.");
                return false;
            }
            const double tol = tolerance(a.ctx);
            std::string why;
            // A point makes a line; a curve an open surface; a surface or polysurface a closed solid.
            if (const ON_3dPoint* p = a.in[0][0].asPoint()) {
                a.out[0].push_back(geometry(std::make_unique<ON_LineCurve>(*p, *p + dir)));
                return true;
            }
            if (const auto* po = ON_Point::Cast(geometryOf(a.in[0]))) {
                a.out[0].push_back(geometry(std::make_unique<ON_LineCurve>(po->point, po->point + dir)));
                return true;
            }
            if (const ON_Curve* c = curveOf(a.in[0])) return outBrep(a, 0, extrudeCurve(*c, dir, false, tol, why), why, error);
            std::shared_ptr<const ON_Brep> keep;
            if (const ON_Brep* b = brepOf(a.in[0], keep)) return outBrep(a, 0, extrudeSurface(*b, dir, true, tol, why), why, error);
            error = tr("Base takes a point, curve or surface.");
            return false;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A point, curve or surface pushed along a vector (a surface becomes a solid)")));
    }
    {
        NodeKind k = kind("sf.extrude_linear", "Extrude between Planes", "Surface");
        k.inputs = {in("Profile", Type::Geometry), in("Profile Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Axis", Type::Geometry),
                    in("Axis Plane", Type::Plane, plane(ON_Plane::World_xy))};
        k.outputs = {out("Extrusion", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            ON_Line axis;
            if (!curveOf(a.in[2])) {
                error = tr("Axis takes a line.");
                return false;
            }
            if (!axisOf(a.in[2], axis, error)) return false;
            // The profile carried from its plane to the axis plane, then pushed along the axis.
            ON_Xform x;
            x.Rotation(planeOf(a.in[1]), planeOf(a.in[3]));
            Value moved;
            std::string why;
            if (!transformValue(a.in[0][0], x, moved, why)) {
                error = why;
                return false;
            }
            const double tol = tolerance(a.ctx);
            const ON_3dVector dir = axis.Direction();
            if (const auto* c = ON_Curve::Cast(geometryOf(moved))) return outBrep(a, 0, extrudeCurve(*c, dir, false, tol, why), why, error);
            std::shared_ptr<const ON_Brep> keep;
            if (const ON_Brep* b = brepOf(Data{moved}, keep)) return outBrep(a, 0, extrudeSurface(*b, dir, true, tol, why), why, error);
            error = tr("Profile takes a curve or surface.");
            return false;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A profile moved from its plane to the axis plane, then pushed along the axis line")));
    }
    {
        NodeKind k = kind("sf.extrude_point", "Extrude to Point", "Surface");
        k.inputs = {in("Base", Type::Geometry), in("Point", Type::Point, point(0, 0, 10))};
        k.outputs = {out("Extrusion", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const double tol = tolerance(a.ctx);
            std::string why;
            const ON_3dPoint apex = pointOf(a.in[1]);
            if (const ON_Curve* c = curveOf(a.in[0])) return outBrep(a, 0, extrudeCurveToPoint(*c, apex, c->IsClosed(), tol, why), why, error);
            std::shared_ptr<const ON_Brep> keep;
            if (const ON_Brep* b = brepOf(a.in[0], keep)) return outBrep(a, 0, extrudeSurfaceToPoint(*b, apex, true, tol, why), why, error);
            error = tr("Base takes a curve or surface.");
            return false;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A curve or surface drawn to a point (a cone or pyramid; closed curves are capped)")));
    }
    {
        NodeKind k = kind("sf.extrude_along", "Extrude Along", "Surface");
        k.inputs = {in("Base", Type::Geometry), in("Curve", Type::Geometry)};
        k.outputs = {out("Extrusion", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* path = curveIn(a.in[1], error, tr("Curve takes a curve."));
            if (!path) return false;
            const double tol = tolerance(a.ctx);
            std::string why;
            if (const ON_Curve* c = curveOf(a.in[0])) return outBrep(a, 0, extrudeCurveAlong(*c, *path, false, tol, why), why, error);
            std::shared_ptr<const ON_Brep> keep;
            if (const ON_Brep* b = brepOf(a.in[0], keep)) return outBrep(a, 0, extrudeSurfaceAlong(*b, *path, true, tol, why), why, error);
            error = tr("Base takes a curve or surface.");
            return false;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A curve or surface moved along a path curve without turning")));
    }
    {
        NodeKind k = kind("sf.extrude_angled", "Extrude Angled", "Surface");
        k.inputs = {in("Polyline", Type::Geometry), in("Base Height", Type::Number, num(0)), in("Top Height", Type::Number, num(3)),
                    whole("Angles", Type::Number, num(20))};
        k.outputs = {out("Shape", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveIn(a.in[0], error, tr("Polyline takes a closed planar polyline."));
            if (!c) return false;
            std::vector<ON_3dPoint> pts;
            ON_Plane pl;
            if (!corners(*c, pts) || !c->IsPlanar(&pl, tolerance(a.ctx))) {
                error = tr("Polyline takes a closed planar polyline.");
                return false;
            }
            // Counter-clockwise seen from the plane's normal, which points up where it can.
            if (pl.zaxis * ON_3dVector::ZAxis < 0) pl.Flip();
            const size_t n = pts.size();
            std::vector<ON_2dPoint> q(n);
            for (size_t i = 0; i < n; ++i) {
                double x, y;
                pl.ClosestPointTo(pts[i], &x, &y);
                q[i] = ON_2dPoint(x, y);
            }
            double area2 = 0;
            for (size_t i = 0; i < n; ++i) area2 += q[i].x * q[(i + 1) % n].y - q[(i + 1) % n].x * q[i].y;
            if (area2 < 0) std::reverse(q.begin(), q.end());
            std::vector<double> angles;
            for (const Value& v : a.in[3])
                if (const double* d = v.asNumber()) angles.push_back(*d);
            if (angles.empty()) angles.push_back(0);
            const double h0 = number(a.in[1]), h1 = number(a.in[2]), rise = h1 - h0;
            if (std::abs(rise) <= ON_ZERO_TOLERANCE) {
                error = tr("Top Height must differ from Base Height.");
                return false;
            }
            // Each side leans in by its angle from upright: its top edge is the bottom edge moved in by rise * tan.
            std::vector<ON_2dPoint> top(n);
            for (size_t i = 0; i < n; ++i) {
                const size_t ip = (i + n - 1) % n;
                auto offsetLine = [&](size_t e, ON_2dPoint& p, ON_2dVector& d) {
                    const ON_2dPoint s = q[e], t = q[(e + 1) % n];
                    d = ON_2dVector(t - s);
                    d.Unitize();
                    const ON_2dVector inward(-d.y, d.x);
                    const double ang = angles[std::min(e, angles.size() - 1)] * ON_PI / 180.0;
                    p = s + inward * (rise * std::tan(ang));
                };
                ON_2dPoint p0, p1;
                ON_2dVector d0, d1;
                offsetLine(ip, p0, d0);
                offsetLine(i, p1, d1);
                const double den = d0.x * d1.y - d0.y * d1.x;
                if (std::abs(den) < 1e-12) top[i] = p1;
                else {
                    const double t = ((p1.x - p0.x) * d1.y - (p1.y - p0.y) * d1.x) / den;
                    top[i] = p0 + d0 * t;
                }
            }
            // The top must not turn inside out: every top edge runs the way its bottom edge does.
            bool turned = false;
            for (size_t i = 0; i < n && !turned; ++i) {
                const size_t j = (i + 1) % n;
                turned = (top[j].x - top[i].x) * (q[j].x - q[i].x) + (top[j].y - top[i].y) * (q[j].y - q[i].y) <= 1e-12;
            }
            if (turned) {
                error = tr("The sides lean in too far: they meet below the top.");
                return false;
            }
            auto at = [&](const ON_2dPoint& p, double h) { return pl.PointAt(p.x, p.y) + h * pl.zaxis; };
            std::vector<std::unique_ptr<ON_Brep>> faces;
            for (size_t i = 0; i < n; ++i) {
                const size_t j = (i + 1) % n;
                faces.push_back(bilinear(at(q[i], h0), at(q[j], h0), at(top[j], h1), at(top[i], h1)));
            }
            for (int cap = 0; cap < 2; ++cap) {
                ON_Polyline loop;
                for (size_t i = 0; i < n; ++i) loop.Append(cap ? at(top[i], h1) : at(q[i], h0));
                loop.Append(loop[0]);
                ON_PolylineCurve pc(loop);
                PlanarSurfaces ps = planarSurfaces({&pc}, pl.zaxis, tolerance(a.ctx));
                for (auto& b : ps.breps) faces.push_back(std::move(b));
            }
            return outBrep(a, 0, joined(std::move(faces), tolerance(a.ctx)), "", error);
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A closed planar polyline raised into a solid whose sides lean in by their angles (degrees from upright)")));
    }
    {
        NodeKind k = kind("sf.loft", "Loft", "Surface");
        k.inputs = {whole("Curves", Type::Geometry), in("Type", Type::Integer, integer(0)), in("Closed", Type::Boolean, boolean(false)),
                    in("Rebuild", Type::Integer, integer(0))};
        k.outputs = {out("Surface", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<const ON_Curve*> cs = curvesIn(a.in[0]);
            if (cs.size() < 2) {
                error = tr("Curves takes two or more curves.");
                return false;
            }
            const long long type = integerOf(a.in[1]);
            if (type < 0 || type > 5) {
                error = tr("Type must be 0 to 5: normal, straight, loose, tight, uniform, developable.");
                return false;
            }
            // Rebuild: each section first made a cubic with that many control points (0: as it is).
            const long long rebuild = integerOf(a.in[3]);
            std::vector<std::unique_ptr<ON_NurbsCurve>> rebuilt;
            if (rebuild > 0) {
                if (rebuild < 4 || rebuild > 1000) {
                    error = tr("Rebuild must be 0, or 4 to 1000 points.");
                    return false;
                }
                for (auto& c : cs) {
                    double dev = 0;
                    std::string why;
                    auto r = rebuildCurve(*c, int(rebuild), 3, false, dev, why);
                    if (!r) {
                        error = why.empty() ? tr("A section could not be rebuilt.") : tr(why.c_str());
                        return false;
                    }
                    c = r.get();
                    rebuilt.push_back(std::move(r));
                }
            }
            LoftResult r = loftCurves(cs, LoftStyle(int(type)), yes(a.in[2]), tolerance(a.ctx));
            return outBrep(a, 0, std::move(r.brep), r.error, error);
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A surface through section curves; Type 0 normal, 1 straight, 2 loose, 3 tight, 4 uniform, 5 developable")));
    }
    {
        NodeKind k = kind("sf.fit_loft", "Fit Loft", "Surface");
        k.inputs = {whole("Curves", Type::Geometry), in("U Count", Type::Integer, integer(10)), in("U Degree", Type::Integer, integer(3)),
                    in("V Degree", Type::Integer, integer(3))};
        k.outputs = {out("Surface", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const std::vector<const ON_Curve*> cs = curvesIn(a.in[0]);
            const long long count = integerOf(a.in[1]), du = integerOf(a.in[2]), dv = integerOf(a.in[3]);
            if (cs.size() < 2) {
                error = tr("Curves takes two or more curves.");
                return false;
            }
            if (du < 1 || du > 11 || dv < 1 || dv > 11 || count <= du || count > 1000) {
                error = tr("Degrees must be 1 to 11, and U Count more than U Degree (at most 1000).");
                return false;
            }
            // Every section rebuilt alike, then each column of control points interpolated across the sections at shared
            // parameters: the surface passes through the rebuilt sections.
            std::vector<std::unique_ptr<ON_NurbsCurve>> secs;
            for (const ON_Curve* c : cs) {
                double dev = 0;
                std::string why;
                auto r = rebuildCurve(*c, int(count), int(du), false, dev, why);
                if (!r) {
                    error = why.empty() ? tr("A section could not be rebuilt.") : tr(why.c_str());
                    return false;
                }
                secs.push_back(std::move(r));
            }
            const int nv = int(secs.size());
            const int degV = int(std::min<long long>(dv, nv - 1));
            std::vector<double> ts(size_t(nv), 0);
            for (int s = 1; s < nv; ++s) {
                double d = 0;
                for (int i = 0; i < int(count); ++i) {
                    ON_3dPoint p, q;
                    secs[size_t(s)]->GetCV(i, p);
                    secs[size_t(s - 1)]->GetCV(i, q);
                    d += p.DistanceTo(q);
                }
                ts[size_t(s)] = ts[size_t(s - 1)] + std::max(d / double(count), 1e-9);
            }
            ON_NurbsSurface srf(3, false, int(du) + 1, degV + 1, int(count), nv);
            for (int i = 0; i < secs[0]->KnotCount(); ++i) srf.SetKnot(0, i, secs[0]->Knot(i));
            std::unique_ptr<ON_NurbsCurve> col0;
            for (int i = 0; i < int(count); ++i) {
                std::vector<ON_3dPoint> col;
                for (int s = 0; s < nv; ++s) {
                    ON_3dPoint p;
                    secs[size_t(s)]->GetCV(i, p);
                    col.push_back(p);
                }
                std::unique_ptr<ON_NurbsCurve> fit = fitCurveToSamples(ts, col, nv, degV);
                if (!fit || fit->CVCount() != nv) {
                    error = tr("The sections could not be fitted.");
                    return false;
                }
                if (i == 0)
                    for (int kk = 0; kk < fit->KnotCount(); ++kk) srf.SetKnot(1, kk, fit->Knot(kk));
                for (int s = 0; s < nv; ++s) {
                    ON_3dPoint p;
                    fit->GetCV(s, p);
                    srf.SetCV(i, s, p);
                }
            }
            if (!srf.IsValid()) {
                error = tr("The surface could not be made.");
                return false;
            }
            return outBrep(a, 0, std::unique_ptr<ON_Brep>(srf.BrepForm()), "", error);
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A loft through sections first rebuilt with U Count points of U Degree, V Degree across them")));
    }
    {
        NodeKind k = kind("sf.cp_loft", "Control Point Loft", "Surface");
        k.inputs = {whole("Curves", Type::Geometry), in("Degree", Type::Integer, integer(3))};
        k.outputs = {out("Surface", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const std::vector<const ON_Curve*> cs = curvesIn(a.in[0]);
            const long long deg = integerOf(a.in[1]);
            if (cs.size() < 2) {
                error = tr("Curves takes two or more curves.");
                return false;
            }
            if (deg < 1 || deg > 11) {
                error = tr("Degree must be 1 to 11.");
                return false;
            }
            // The sections made alike (same degree and knots), their control points the rows of the surface's.
            std::vector<ON_NurbsCurve> m;
            std::string why;
            if (!matchSections(cs, m, why)) {
                error = why.empty() ? tr("The sections could not be matched.") : tr(why.c_str());
                return false;
            }
            const int nv = int(m.size()), degV = int(std::min<long long>(deg, nv - 1));
            const bool rational = std::any_of(m.begin(), m.end(), [](const ON_NurbsCurve& c) { return c.IsRational(); });
            ON_NurbsSurface srf(3, rational, m[0].Order(), degV + 1, m[0].CVCount(), nv);
            for (int i = 0; i < m[0].KnotCount(); ++i) srf.SetKnot(0, i, m[0].Knot(i));
            srf.MakeClampedUniformKnotVector(1, 1.0);
            for (int s = 0; s < nv; ++s) {
                if (rational) m[size_t(s)].MakeRational();
                for (int i = 0; i < m[0].CVCount(); ++i) {
                    ON_4dPoint p;
                    m[size_t(s)].GetCV(i, p);
                    if (rational) srf.SetCV(i, s, p);
                    else srf.SetCV(i, s, ON_3dPoint(p.x, p.y, p.z));
                }
            }
            if (!srf.IsValid()) {
                error = tr("The surface could not be made.");
                return false;
            }
            return outBrep(a, 0, std::unique_ptr<ON_Brep>(srf.BrepForm()), "", error);
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A surface whose control points are the sections' control points, Degree across them")));
    }
    {
        NodeKind k = kind("sf.network", "Network Surface", "Surface");
        k.inputs = {whole("Curves U", Type::Geometry), whole("Curves V", Type::Geometry)};
        k.outputs = {out("Surface", Type::Geometry), out("Deviation", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<const ON_Curve*> cs = curvesIn(a.in[0]);
            for (const ON_Curve* c : curvesIn(a.in[1])) cs.push_back(c);
            if (cs.size() < 4) {
                error = tr("A network needs at least two curves each way.");
                return false;
            }
            NetworkResult r = networkSurface(cs, tolerance(a.ctx));
            if (!outBrep(a, 0, std::move(r.brep), r.why, error)) return false;
            a.out[1].push_back(Value::number(r.deviation));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A surface through a net of crossing curves (the two sets may also be mixed)")));
    }
    {
        NodeKind k = kind("sf.revolve", "Revolve", "Surface");
        k.inputs = {in("Curve", Type::Geometry), maybe(in("Axis", Type::Geometry)), in("Start Angle", Type::Number, num(0)),
                    in("End Angle", Type::Number, num(360))};
        k.outputs = {out("Surface", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveIn(a.in[0], error, tr("Curve takes a curve."));
            if (!c) return false;
            ON_Line axis;
            if (!axisOf(a.in[1], axis, error)) return false;
            const double s = number(a.in[2]), e = number(a.in[3]);
            if (std::abs(e - s) <= 1e-9 || std::abs(e - s) > 360 + 1e-9) {
                error = tr("The angle swept must be more than 0 and at most 360 degrees.");
                return false;
            }
            RevolveOptions opt;
            opt.startAngle = std::min(s, e) * ON_PI / 180.0;
            std::string why;
            return outBrep(a, 0, revolveCurve(*c, axis, std::abs(e - s) * ON_PI / 180.0, tolerance(a.ctx), why, &opt), why, error);
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A curve turned round an axis line (world Z when none) from Start to End Angle (degrees)")));
    }
    {
        NodeKind k = kind("sf.rail_revolve", "Rail Revolve", "Surface");
        k.inputs = {in("Curve", Type::Geometry), in("Rail", Type::Geometry), maybe(in("Axis", Type::Geometry)), in("Scale Height", Type::Boolean, boolean(false))};
        k.outputs = {out("Surface", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveIn(a.in[0], error, tr("Curve takes a curve."));
            const ON_Curve* rail = c ? curveIn(a.in[1], error, tr("Rail takes a curve.")) : nullptr;
            if (!rail) return false;
            ON_Line axis;
            if (!axisOf(a.in[2], axis, error)) return false;
            RailRevolveResult r = railRevolve(*c, *rail, axis, yes(a.in[3]), tolerance(a.ctx));
            return outBrep(a, 0, std::move(r.brep), r.why, error);
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A profile turned round an axis while its far end follows a rail curve")));
    }
    {
        NodeKind k = kind("sf.ruled", "Ruled Surface", "Surface");
        k.inputs = {in("A", Type::Geometry), in("B", Type::Geometry)};
        k.outputs = {out("Surface", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* ca = curveIn(a.in[0], error, tr("A takes a curve."));
            const ON_Curve* cb = ca ? curveIn(a.in[1], error, tr("B takes a curve.")) : nullptr;
            if (!cb) return false;
            LoftResult r = loftCurves({ca, cb}, LoftStyle::Straight, false, tolerance(a.ctx));
            return outBrep(a, 0, std::move(r.brep), r.error, error);
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The surface of straight lines between two curves")));
    }
    {
        NodeKind k = kind("sf.sum", "Sum Surface", "Surface");
        k.inputs = {in("A", Type::Geometry), in("B", Type::Geometry)};
        k.outputs = {out("Surface", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* ca = curveIn(a.in[0], error, tr("A takes a curve."));
            const ON_Curve* cb = ca ? curveIn(a.in[1], error, tr("B takes a curve.")) : nullptr;
            if (!cb) return false;
            // S(u, v) = A(u) + B(v) - B(start): A carried along B without turning.
            ON_NurbsCurve na, nb;
            if (!ca->GetNurbForm(na) || !cb->GetNurbForm(nb)) {
                error = tr("The curves have no NURBS form.");
                return false;
            }
            const bool rational = na.IsRational() || nb.IsRational();
            if (rational && a.item == 0) a.warnings.push_back(tr("Rational curves: the sum is close, not exact."));
            ON_NurbsSurface srf(3, false, na.Order(), nb.Order(), na.CVCount(), nb.CVCount());
            for (int i = 0; i < na.KnotCount(); ++i) srf.SetKnot(0, i, na.Knot(i));
            for (int i = 0; i < nb.KnotCount(); ++i) srf.SetKnot(1, i, nb.Knot(i));
            ON_3dPoint b0;
            nb.GetCV(0, b0);
            for (int i = 0; i < na.CVCount(); ++i)
                for (int j = 0; j < nb.CVCount(); ++j) {
                    ON_3dPoint p, q;
                    na.GetCV(i, p);
                    nb.GetCV(j, q);
                    srf.SetCV(i, j, p + (q - b0));
                }
            return outBrep(a, 0, std::unique_ptr<ON_Brep>(srf.BrepForm()), "", error);
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Curve A slid along curve B without turning (a translational surface)")));
    }
    {
        NodeKind k = kind("sf.from_points", "Surface from Points", "Surface");
        k.inputs = {whole("Points", Type::Point), in("U Count", Type::Integer, integer(4)), in("Interpolate", Type::Boolean, boolean(true))};
        k.outputs = {out("Surface", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const std::vector<ON_3dPoint> pts = pointsIn(a.in[0]);
            const long long nu = integerOf(a.in[1]);
            if (nu < 2 || pts.size() % size_t(nu) != 0 || pts.size() / size_t(nu) < 2) {
                error = tr("Points must be a grid: a whole number (2 or more) of rows of U Count points.");
                return false;
            }
            const int nv = int(pts.size() / size_t(nu));
            // Rows of U Count points (u running fastest); each row a curve, then lofted (interpolating) or the
            // points used as control points.
            if (yes(a.in[2])) {
                std::vector<std::unique_ptr<ON_NurbsCurve>> rows;
                std::vector<const ON_Curve*> cs;
                for (int j = 0; j < nv; ++j) {
                    std::vector<ON_3dPoint> row(pts.begin() + j * nu, pts.begin() + (j + 1) * nu);
                    auto c = curveThroughPoints(row, nu >= 4 ? 3 : int(nu) - 1, false);
                    if (!c) {
                        error = tr("A row of points does not make a curve.");
                        return false;
                    }
                    cs.push_back(c.get());
                    rows.push_back(std::move(c));
                }
                LoftResult r = loftCurves(cs, LoftStyle::Normal, false, tolerance(a.ctx));
                return outBrep(a, 0, std::move(r.brep), r.error, error);
            }
            const int du = std::min<int>(3, int(nu) - 1), dv = std::min(3, nv - 1);
            ON_NurbsSurface srf(3, false, du + 1, dv + 1, int(nu), nv);
            srf.MakeClampedUniformKnotVector(0, 1.0);
            srf.MakeClampedUniformKnotVector(1, 1.0);
            for (int j = 0; j < nv; ++j)
                for (int i = 0; i < int(nu); ++i) srf.SetCV(i, j, pts[size_t(j * nu + i)]);
            return outBrep(a, 0, std::unique_ptr<ON_Brep>(srf.BrepForm()), "", error);
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A surface through (or controlled by) a grid of points given row by row, U Count to a row")));
    }
    {
        NodeKind k = kind("sf.pipe", "Pipe", "Surface");
        k.inputs = {in("Curve", Type::Geometry), in("Radius", Type::Number, num(1)), in("Caps", Type::Integer, integer(1))};
        k.outputs = {out("Pipe", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveIn(a.in[0], error, tr("Curve takes a curve."));
            if (!c) return false;
            const double r = number(a.in[1]);
            const long long caps = integerOf(a.in[2]);
            if (r <= ON_ZERO_TOLERANCE || caps < 0 || caps > 2) {
                error = tr("Radius must be more than zero and Caps 0 (none), 1 (flat) or 2 (round).");
                return false;
            }
            PipeResult p = makePipe(*c, {{c->PointAtStart(), r}}, PipeCap(int(caps)), tolerance(a.ctx));
            if (!p.warning.empty()) a.warnings.push_back(tr(p.warning.c_str()));
            return outBrep(a, 0, std::move(p.brep), p.error, error);
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A round tube along a curve; Caps 0 none, 1 flat, 2 round")));
    }
    {
        NodeKind k = kind("sf.pipe_variable", "Pipe Variable", "Surface");
        k.inputs = {in("Curve", Type::Geometry), whole("Parameters", Type::Number, num(0)), whole("Radii", Type::Number, num(1)),
                    in("Caps", Type::Integer, integer(1))};
        k.outputs = {out("Pipe", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveIn(a.in[0], error, tr("Curve takes a curve."));
            if (!c) return false;
            const long long caps = integerOf(a.in[3]);
            std::vector<std::pair<ON_3dPoint, double>> radii;
            const ON_Interval dom = c->Domain();
            const Data ts = withoutEmpty(a, 1, "Parameters");
            const Data rs = withoutEmpty(a, 2, "Radii");
            for (size_t i = 0; i < std::max(ts.size(), rs.size()); ++i) {
                const double t = ts.empty() ? 0 : *ts[std::min(i, ts.size() - 1)].asNumber();
                const double r = rs.empty() ? 1 : *rs[std::min(i, rs.size() - 1)].asNumber();
                if (r <= ON_ZERO_TOLERANCE) {
                    error = tr("Every radius must be more than zero.");
                    return false;
                }
                // Parameters are 0 to 1 along the curve's domain.
                radii.emplace_back(c->PointAt(dom.ParameterAt(std::clamp(t, 0.0, 1.0))), r);
            }
            if (caps < 0 || caps > 2) {
                error = tr("Caps must be 0 (none), 1 (flat) or 2 (round).");
                return false;
            }
            PipeResult p = makePipe(*c, radii, PipeCap(int(caps)), tolerance(a.ctx));
            if (!p.warning.empty()) a.warnings.push_back(tr(p.warning.c_str()));
            return outBrep(a, 0, std::move(p.brep), p.error, error);
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A tube along a curve whose radius changes: Radii at Parameters (0 to 1 along it)")));
    }
    {
        NodeKind k = kind("sf.sweep1", "Sweep One Rail", "Surface");
        k.inputs = {in("Rail", Type::Geometry), whole("Sections", Type::Geometry), in("Closed", Type::Boolean, boolean(false))};
        k.outputs = {out("Surface", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* rail = curveIn(a.in[0], error, tr("Rail takes a curve."));
            if (!rail) return false;
            const auto secs = curvesIn(a.in[1]);
            if (secs.empty()) {
                error = tr("Sections takes curves.");
                return false;
            }
            SweepResult r = sweep1(*rail, secs, SweepFrame::Freeform, yes(a.in[2]) && rail->IsClosed(), ON_3dVector::ZAxis, tolerance(a.ctx));
            return outBrep(a, 0, std::move(r.brep), r.error, error);
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Section curves swept along one rail curve")));
    }
    {
        NodeKind k = kind("sf.sweep2", "Sweep Two Rails", "Surface");
        k.inputs = {in("Rail 1", Type::Geometry), in("Rail 2", Type::Geometry), whole("Sections", Type::Geometry), in("Same Height", Type::Boolean, boolean(false))};
        k.outputs = {out("Surface", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* r1 = curveIn(a.in[0], error, tr("Rail 1 takes a curve."));
            const ON_Curve* r2 = r1 ? curveIn(a.in[1], error, tr("Rail 2 takes a curve.")) : nullptr;
            if (!r2) return false;
            const auto secs = curvesIn(a.in[2]);
            if (secs.empty()) {
                error = tr("Sections takes curves.");
                return false;
            }
            Sweep2Result r = sweep2(*r1, *r2, secs, yes(a.in[3]), false, tolerance(a.ctx), 0.01);
            return outBrep(a, 0, std::move(r.brep), r.error, error);
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Section curves swept along two rail curves")));
    }
    {
        NodeKind k = kind("sf.patch", "Patch", "Surface");
        k.inputs = {whole("Curves", Type::Geometry), maybe(whole("Points", Type::Point)), in("Spans", Type::Integer, integer(10)),
                    in("Stiffness", Type::Number, num(1)), in("Trim", Type::Boolean, boolean(true))};
        k.outputs = {out("Patch", Type::Geometry), out("Deviation", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            PatchInput pin;
            pin.curves = curvesIn(a.in[0]);
            pin.points = pointsIn(a.in[1]);
            if (pin.curves.empty() && pin.points.size() < 3) {
                error = tr("Patch takes curves, or three or more points.");
                return false;
            }
            const long long spans = integerOf(a.in[2]);
            if (spans < 1 || spans > 100) {
                error = tr("Spans must be 1 to 100.");
                return false;
            }
            PatchOptions o;
            o.uSpans = o.vSpans = int(spans);
            o.stiffness = std::max(1e-3, number(a.in[3]));
            o.autoTrim = yes(a.in[4]);
            PatchResult r = patchSurface(pin, o, ON_3dVector::ZAxis, tolerance(a.ctx));
            if (!outBrep(a, 0, std::move(r.brep), r.why, error)) return false;
            a.out[1].push_back(Value::number(r.deviation));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A surface fitted to curves and points, trimmed by the outer closed curve")));
    }
    {
        NodeKind k = kind("sf.fragment_patch", "Fragment Patch", "Surface");
        k.inputs = {in("Boundary", Type::Geometry)};
        k.outputs = {out("Patch", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveIn(a.in[0], error, tr("Boundary takes a closed polyline."));
            if (!c) return false;
            std::vector<ON_3dPoint> pts;
            if (!corners(*c, pts)) {
                error = tr("Boundary takes a closed polyline.");
                return false;
            }
            // Pieces meeting at the corners' average: two sides of the boundary and the centre each (a three-sided
            // piece for an odd one left over).
            ON_3dVector sum(0, 0, 0);
            for (const auto& p : pts) sum += ON_3dVector(p);
            const ON_3dPoint centre(sum / double(pts.size()));
            const size_t n = pts.size();
            std::vector<std::unique_ptr<ON_Brep>> pieces;
            for (size_t i = 0; i < n; i += 2) {
                const ON_3dPoint& p0 = pts[i];
                const ON_3dPoint& p1 = pts[(i + 1) % n];
                if (i + 1 < n) pieces.push_back(bilinear(p0, p1, pts[(i + 2) % n], centre));
                else pieces.push_back(bilinear(p0, p1, centre, centre));
            }
            return outBrep(a, 0, joined(std::move(pieces), tolerance(a.ctx)), "", error);
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A closed polyline filled with four-sided pieces meeting at its middle")));
    }
    // ---------------------------------------------------------------- primitives
    auto boxOut = [](RunArgs& a, const BoxShape& b, std::string& error) {
        std::unique_ptr<ON_Brep> brep = b.brep();
        if (!brep) {
            error = tr("The box is flat: every size must be more than zero.");
            return false;
        }
        a.out[0].push_back(geometry(std::move(brep)));
        return true;
    };
    {
        NodeKind k = kind("sf.box_2pt", "Box from Two Points", "Surface");
        k.inputs = {in("A", Type::Point, point(0, 0, 0)), in("B", Type::Point, point(10, 10, 10)), in("Plane", Type::Plane, plane(ON_Plane::World_xy))};
        k.outputs = {out("Box", Type::Geometry)};
        k.run = [boxOut](RunArgs& a, std::string& error) {
            ON_Plane p = planeOf(a.in[2]);
            double ax, ay, bx, by;
            const ON_3dPoint A = pointOf(a.in[0]), B = pointOf(a.in[1]);
            p.ClosestPointTo(A, &ax, &ay);
            p.ClosestPointTo(B, &bx, &by);
            const double az = (A - p.origin) * p.zaxis, bz = (B - p.origin) * p.zaxis;
            return boxOut(a, boxOnPlane(p, ON_Interval(std::min(ax, bx), std::max(ax, bx)), ON_Interval(std::min(ay, by), std::max(ay, by)),
                                        ON_Interval(std::min(az, bz), std::max(az, bz))),
                          error);
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A box with opposite corners at A and B, points in the world (where they are is where the box is). Plane only turns the box: its sides follow the plane's axes, and the plane's origin does not move it. To place a box by a plane, use Center Box")));
    }
    {
        NodeKind k = kind("sf.center_box", "Center Box", "Surface");
        k.inputs = {in("Base", Type::Plane, plane(ON_Plane::World_xy)), in("X", Type::Number, num(1)), in("Y", Type::Number, num(1)), in("Z", Type::Number, num(1))};
        k.outputs = {out("Box", Type::Geometry)};
        k.run = [boxOut](RunArgs& a, std::string& error) {
            const double x = std::abs(number(a.in[1])), y = std::abs(number(a.in[2])), z = std::abs(number(a.in[3]));
            return boxOut(a, boxOnPlane(planeOf(a.in[0]), ON_Interval(-x, x), ON_Interval(-y, y), ON_Interval(-z, z)), error);
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A box centred on a plane's origin; X, Y, Z are from the centre to each side")));
    }
    {
        NodeKind k = kind("sf.box_rect", "Box from Rectangle", "Surface");
        k.inputs = {in("Rectangle", Type::Geometry), in("Height", Type::Number, num(10))};
        k.outputs = {out("Box", Type::Geometry)};
        k.run = [boxOut](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveIn(a.in[0], error, tr("Rectangle takes a closed four-sided polyline."));
            if (!c) return false;
            std::vector<ON_3dPoint> pts;
            if (!corners(*c, pts) || pts.size() != 4) {
                error = tr("Rectangle takes a closed four-sided polyline.");
                return false;
            }
            const ON_3dVector x = pts[1] - pts[0], y = pts[3] - pts[0];
            if (std::abs(ON_3dVector(x).UnitVector() * ON_3dVector(y).UnitVector()) > 1e-6) {
                error = tr("Rectangle takes a closed four-sided polyline.");
                return false;
            }
            const double h = number(a.in[1]);
            ON_Plane p(pts[0], x, y);
            return boxOut(a, boxOnPlane(p, ON_Interval(0, x.Length()), ON_Interval(0, y.Length()), ON_Interval(std::min(0.0, h), std::max(0.0, h))), error);
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A box standing on a rectangle, Height tall")));
    }
    {
        NodeKind k = kind("sf.domain_box", "Domain Box", "Surface");
        k.inputs = {in("Base", Type::Plane, plane(ON_Plane::World_xy)), in("X Start", Type::Number, num(0)), in("X End", Type::Number, num(1)),
                    in("Y Start", Type::Number, num(0)), in("Y End", Type::Number, num(1)), in("Z Start", Type::Number, num(0)), in("Z End", Type::Number, num(1))};
        k.outputs = {out("Box", Type::Geometry)};
        k.run = [boxOut](RunArgs& a, std::string& error) {
            auto iv = [&](size_t i) {
                ON_Interval r(number(a.in[i]), number(a.in[i + 1]));
                r.MakeIncreasing();
                return r;
            };
            return boxOut(a, boxOnPlane(planeOf(a.in[0]), iv(1), iv(3), iv(5)), error);
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A box spanning from start to end along each of a plane's axes")));
    }
    {
        NodeKind k = kind("sf.sphere", "Sphere", "Surface");
        k.inputs = {in("Base", Type::Plane, plane(ON_Plane::World_xy)), in("Radius", Type::Number, num(1))};
        k.outputs = {out("Sphere", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const double r = number(a.in[1]);
            if (r <= ON_ZERO_TOLERANCE) {
                error = tr("Radius must be more than zero.");
                return false;
            }
            ON_Sphere s(planeOf(a.in[0]).origin, r);
            s.plane = planeOf(a.in[0]);
            a.out[0].push_back(geometry(ON_BrepSphere(s)));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A sphere round a plane's origin, its poles on the plane's Z axis")));
    }
    {
        NodeKind k = kind("sf.quad_sphere", "Quad Sphere", "Surface");
        k.inputs = {in("Base", Type::Plane, plane(ON_Plane::World_xy)), in("Radius", Type::Number, num(1))};
        k.outputs = {out("Sphere", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const double r = number(a.in[1]);
            if (!(r > ON_ZERO_TOLERANCE) || farOut(r)) {  // card 40G: an infinite or NaN radius crashed openNURBS
                error = tr("Radius must be more than zero.");
                return false;
            }
            const ON_Plane p = planeOf(a.in[0]);
            std::unique_ptr<ON_Brep> b(ON_BrepQuadSphere(ON_3dPoint::Origin, r));
            if (!b) {
                error = tr("The sphere could not be made.");
                return false;
            }
            ON_Xform x;
            x.Rotation(ON_Plane::World_xy, p);
            b->Transform(x);
            a.out[0].push_back(geometry(std::move(b)));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A sphere of six four-sided patches (no poles), round a plane's origin")));
    }
    {
        NodeKind k = kind("sf.sphere_4pt", "Sphere through Four Points", "Surface");
        k.inputs = {in("A", Type::Point, point(1, 0, 0)), in("B", Type::Point, point(0, 1, 0)), in("C", Type::Point, point(-1, 0, 0)), in("D", Type::Point, point(0, 0, 1))};
        k.outputs = {out("Center", Type::Point), out("Radius", Type::Number), out("Sphere", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            ON_3dPoint c;
            double r = 0;
            if (!fitSphere({pointOf(a.in[0]), pointOf(a.in[1]), pointOf(a.in[2]), pointOf(a.in[3])}, c, r)) {
                error = tr("The points do not make a sphere.");
                return false;
            }
            return sphereOut(a, c, r, error);
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The sphere through four points not in one plane")));
    }
    {
        NodeKind k = kind("sf.sphere_fit", "Sphere Fit", "Surface");
        k.inputs = {whole("Points", Type::Point)};
        k.outputs = {out("Center", Type::Point), out("Radius", Type::Number), out("Sphere", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            ON_3dPoint c;
            double r = 0;
            if (!fitSphere(pointsIn(a.in[0]), c, r)) {
                error = tr("The points do not make a sphere (four or more, not all in one plane).");
                return false;
            }
            return sphereOut(a, c, r, error);
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The sphere nearest some points (least squares)")));
    }
    {
        NodeKind k = kind("sf.cylinder", "Cylinder", "Surface");
        k.inputs = {in("Base", Type::Plane, plane(ON_Plane::World_xy)), in("Radius", Type::Number, num(1)), in("Length", Type::Number, num(10)),
                    in("Caps", Type::Boolean, boolean(true))};
        k.outputs = {out("Cylinder", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const double r = number(a.in[1]), len = number(a.in[2]);
            if (r <= ON_ZERO_TOLERANCE || std::abs(len) <= ON_ZERO_TOLERANCE) {
                error = tr("Radius and Length must not be zero.");
                return false;
            }
            ON_Cylinder cyl(ON_Circle(planeOf(a.in[0]), r), len);
            std::unique_ptr<ON_Brep> b(ON_BrepCylinder(cyl, yes(a.in[3]), yes(a.in[3])));
            if (b && b->IsSolid()) finishSolid(*b);
            return outBrep(a, 0, std::move(b), "", error);
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A cylinder standing on a plane, Length along its Z axis, capped or open")));
    }
    {
        NodeKind k = kind("sf.cone", "Cone", "Surface");
        k.inputs = {in("Base", Type::Plane, plane(ON_Plane::World_xy)), in("Radius", Type::Number, num(1)), in("Length", Type::Number, num(10)),
                    in("Cap", Type::Boolean, boolean(true))};
        k.outputs = {out("Cone", Type::Geometry), out("Tip", Type::Point)};
        k.run = [](RunArgs& a, std::string& error) {
            const double r = number(a.in[1]), len = number(a.in[2]);
            if (r <= ON_ZERO_TOLERANCE || std::abs(len) <= ON_ZERO_TOLERANCE) {
                error = tr("Radius and Length must not be zero.");
                return false;
            }
            // The cone's own frame has its apex at the origin and its base Height along Z: put the apex Length up.
            ON_Plane p = planeOf(a.in[0]);
            const ON_3dPoint tip = p.origin + len * p.zaxis;
            p.origin = tip;
            p.UpdateEquation();
            ON_Cone cone(p, -len, r);
            std::unique_ptr<ON_Brep> b(ON_BrepCone(cone, yes(a.in[3])));
            if (b && b->IsSolid()) finishSolid(*b);
            if (!outBrep(a, 0, std::move(b), "", error)) return false;
            a.out[1].push_back(Value::point(tip));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A cone standing on a plane, its tip Length along its Z axis")));
    }
    {
        NodeKind k = kind("sf.plane_box", "Plane through Box", "Surface");
        k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Box", Type::Geometry), in("Inflate", Type::Number, num(0))};
        k.outputs = {out("Surface", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Geometry* g = geometryOf(a.in[1]);
            BoxShape box;
            bool exact = false;
            if (!g || !boxOf(*g, box, exact)) {
                error = tr("Box takes a box or other geometry.");
                return false;
            }
            const ON_Plane p = planeOf(a.in[0]);
            // Where the plane crosses the box's twelve edges: the rectangle round those points, in the plane.
            const auto c = box.corners();
            static const int e[12][2] = {{0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6}, {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
            ON_BoundingBox bb;
            for (const auto& ed : e) {
                const double d0 = p.DistanceTo(c[size_t(ed[0])]), d1 = p.DistanceTo(c[size_t(ed[1])]);
                if ((d0 > 0) == (d1 > 0) && std::abs(d0) > 1e-12 && std::abs(d1) > 1e-12) continue;
                const double t = std::abs(d0 - d1) > 1e-300 ? d0 / (d0 - d1) : 0;
                const ON_3dPoint q = c[size_t(ed[0])] + t * (c[size_t(ed[1])] - c[size_t(ed[0])]);
                double x, y;
                p.ClosestPointTo(q, &x, &y);
                bb.Set(ON_3dPoint(x, y, 0), true);
            }
            if (!bb.IsValid()) {
                error = tr("The plane misses the box.");
                return false;
            }
            const double inf = number(a.in[2]);
            return outBrep(a, 0, rectangleOn(p, ON_Interval(bb.m_min.x - inf, bb.m_max.x + inf), ON_Interval(bb.m_min.y - inf, bb.m_max.y + inf)),
                           "", error);
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A rectangle on a plane just covering where the plane cuts a box, grown by Inflate")));
    }
    {
        NodeKind k = kind("sf.plane_shape", "Plane through Shape", "Surface");
        k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Shape", Type::Geometry), in("Inflate", Type::Number, num(0))};
        k.outputs = {out("Surface", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Geometry* g = geometryOf(a.in[1]);
            if (!g) {
                error = tr("Shape takes geometry.");
                return false;
            }
            const ON_Plane p = planeOf(a.in[0]);
            const ON_BoundingBox bb = boxInPlane(*g, p);
            if (!bb.IsValid()) {
                error = tr("Shape takes geometry.");
                return false;
            }
            const double inf = number(a.in[2]);
            return outBrep(a, 0, rectangleOn(p, ON_Interval(bb.m_min.x - inf, bb.m_max.x + inf), ON_Interval(bb.m_min.y - inf, bb.m_max.y + inf)),
                           "", error);
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A rectangle on a plane covering a shape seen square onto the plane, grown by Inflate")));
    }
    {
        NodeKind k = kind("sf.bbox_plane", "Bounding Box on Plane", "Surface");
        k.inputs = {whole("Content", Type::Any), in("Union", Type::Boolean, boolean(true)), in("Plane", Type::Plane, plane(ON_Plane::World_xy))};
        k.outputs = {out("Box", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Plane p = planeOf(a.in[2]);
            // Union: one box round everything; otherwise one box per item.
            ON_BoundingBox all;
            std::vector<ON_BoundingBox> each;
            for (const Value& v : a.in[0]) {
                ON_BoundingBox bb;
                if (const ON_3dPoint* pt = v.asPoint()) {
                    double x, y;
                    p.ClosestPointTo(*pt, &x, &y);
                    bb.Set(ON_3dPoint(x, y, (*pt - p.origin) * p.zaxis), false);
                } else if (const ON_Geometry* g = geometryOf(v)) bb = boxInPlane(*g, p);
                if (!bb.IsValid()) continue;
                each.push_back(bb);
                all.Union(bb);
            }
            if (each.empty()) {
                error = tr("Content takes geometry or points.");
                return false;
            }
            if (yes(a.in[1])) each = {all};
            // Flat content (curves in the plane, a flat surface) gives the rectangle round it, content along a line that
            // line, as the BoundingBox command does; only a single point has no box.
            for (const ON_BoundingBox& bb : each) {
                dn::BoxShape b = dn::boxShape(bb, p, tolerance(a.ctx));
                for (auto& g : b.shapes) a.out[0].push_back(geometry(std::move(g)));
                if (b.shapes.empty() && a.item == 0) a.warnings.push_back(tr("A single point: no box."));
            }
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The box round geometry, its sides along a plane's axes; one for all or one each; a rectangle when flat")));
    }
    return ks;
}

[[maybe_unused]] const char* const kWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Four Point Surface"), QT_TRANSLATE_NOOP("DNURBS", "Boundary Surfaces"), QT_TRANSLATE_NOOP("DNURBS", "Edge Surface"),
    QT_TRANSLATE_NOOP("DNURBS", "Extrude"), QT_TRANSLATE_NOOP("DNURBS", "Extrude between Planes"), QT_TRANSLATE_NOOP("DNURBS", "Extrude to Point"),
    QT_TRANSLATE_NOOP("DNURBS", "Extrude Along"), QT_TRANSLATE_NOOP("DNURBS", "Extrude Angled"), QT_TRANSLATE_NOOP("DNURBS", "Loft"),
    QT_TRANSLATE_NOOP("DNURBS", "Fit Loft"), QT_TRANSLATE_NOOP("DNURBS", "Control Point Loft"), QT_TRANSLATE_NOOP("DNURBS", "Network Surface"),
    QT_TRANSLATE_NOOP("DNURBS", "Revolve"), QT_TRANSLATE_NOOP("DNURBS", "Rail Revolve"), QT_TRANSLATE_NOOP("DNURBS", "Ruled Surface"),
    QT_TRANSLATE_NOOP("DNURBS", "Sum Surface"), QT_TRANSLATE_NOOP("DNURBS", "Surface from Points"), QT_TRANSLATE_NOOP("DNURBS", "Pipe"),
    QT_TRANSLATE_NOOP("DNURBS", "Pipe Variable"), QT_TRANSLATE_NOOP("DNURBS", "Sweep One Rail"), QT_TRANSLATE_NOOP("DNURBS", "Sweep Two Rails"),
    QT_TRANSLATE_NOOP("DNURBS", "Patch"), QT_TRANSLATE_NOOP("DNURBS", "Fragment Patch"), QT_TRANSLATE_NOOP("DNURBS", "Box from Two Points"),
    QT_TRANSLATE_NOOP("DNURBS", "Center Box"), QT_TRANSLATE_NOOP("DNURBS", "Box from Rectangle"), QT_TRANSLATE_NOOP("DNURBS", "Domain Box"),
    QT_TRANSLATE_NOOP("DNURBS", "Sphere"), QT_TRANSLATE_NOOP("DNURBS", "Quad Sphere"), QT_TRANSLATE_NOOP("DNURBS", "Sphere through Four Points"),
    QT_TRANSLATE_NOOP("DNURBS", "Sphere Fit"), QT_TRANSLATE_NOOP("DNURBS", "Cylinder"), QT_TRANSLATE_NOOP("DNURBS", "Cone"),
    QT_TRANSLATE_NOOP("DNURBS", "Plane through Box"), QT_TRANSLATE_NOOP("DNURBS", "Plane through Shape"), QT_TRANSLATE_NOOP("DNURBS", "Bounding Box on Plane"),
    // Ports.
    QT_TRANSLATE_NOOP("DNURBS", "Surfaces"), QT_TRANSLATE_NOOP("DNURBS", "Base"), QT_TRANSLATE_NOOP("DNURBS", "Extrusion"),
    QT_TRANSLATE_NOOP("DNURBS", "Profile"), QT_TRANSLATE_NOOP("DNURBS", "Profile Plane"), QT_TRANSLATE_NOOP("DNURBS", "Axis"),
    QT_TRANSLATE_NOOP("DNURBS", "Axis Plane"), QT_TRANSLATE_NOOP("DNURBS", "Polyline"), QT_TRANSLATE_NOOP("DNURBS", "Base Height"),
    QT_TRANSLATE_NOOP("DNURBS", "Top Height"), QT_TRANSLATE_NOOP("DNURBS", "Angles"), QT_TRANSLATE_NOOP("DNURBS", "Type"),
    QT_TRANSLATE_NOOP("DNURBS", "Rebuild"), QT_TRANSLATE_NOOP("DNURBS", "U Degree"), QT_TRANSLATE_NOOP("DNURBS", "V Degree"),
    QT_TRANSLATE_NOOP("DNURBS", "Curves U"), QT_TRANSLATE_NOOP("DNURBS", "Curves V"), QT_TRANSLATE_NOOP("DNURBS", "Deviation"),
    QT_TRANSLATE_NOOP("DNURBS", "Start Angle"), QT_TRANSLATE_NOOP("DNURBS", "End Angle"), QT_TRANSLATE_NOOP("DNURBS", "Rail"),
    QT_TRANSLATE_NOOP("DNURBS", "Scale Height"), QT_TRANSLATE_NOOP("DNURBS", "Interpolate"), QT_TRANSLATE_NOOP("DNURBS", "Caps"),
    QT_TRANSLATE_NOOP("DNURBS", "Radii"), QT_TRANSLATE_NOOP("DNURBS", "Sections"), QT_TRANSLATE_NOOP("DNURBS", "Rail 1"),
    QT_TRANSLATE_NOOP("DNURBS", "Rail 2"), QT_TRANSLATE_NOOP("DNURBS", "Same Height"), QT_TRANSLATE_NOOP("DNURBS", "Spans"),
    QT_TRANSLATE_NOOP("DNURBS", "Stiffness"), QT_TRANSLATE_NOOP("DNURBS", "Trim"), QT_TRANSLATE_NOOP("DNURBS", "Boundary"),
    QT_TRANSLATE_NOOP("DNURBS", "Rectangle"), QT_TRANSLATE_NOOP("DNURBS", "Height"), QT_TRANSLATE_NOOP("DNURBS", "X Start"),
    QT_TRANSLATE_NOOP("DNURBS", "X End"), QT_TRANSLATE_NOOP("DNURBS", "Y Start"), QT_TRANSLATE_NOOP("DNURBS", "Y End"),
    QT_TRANSLATE_NOOP("DNURBS", "Z Start"), QT_TRANSLATE_NOOP("DNURBS", "Z End"), QT_TRANSLATE_NOOP("DNURBS", "Cap"),
    QT_TRANSLATE_NOOP("DNURBS", "Tip"), QT_TRANSLATE_NOOP("DNURBS", "Inflate"), QT_TRANSLATE_NOOP("DNURBS", "Content"),
    QT_TRANSLATE_NOOP("DNURBS", "Union"), QT_TRANSLATE_NOOP("DNURBS", "Shape"), QT_TRANSLATE_NOOP("DNURBS", "Length"),
};

}  // namespace

// Made when the list of kinds is first used (NodeKinds.h, addKindSource).
[[maybe_unused]] const bool srfFreeformAdded = addKindSource([] { return freeformKinds(); });

}  // namespace dn::nodes::kindlib::srfx

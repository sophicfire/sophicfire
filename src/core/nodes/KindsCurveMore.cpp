// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 24 card I: what the curve nodes share (KindsCurveMore.h), and where they are added to the list of kinds.
#include "core/nodes/KindsCurveMore.h"

#include <algorithm>
#include <cmath>

#include "core/CurveMath.h"
#include "core/Divide.h"
#include "core/ThroughPoints.h"
#include "core/Tr.h"

namespace dn::nodes::kindlib::crv {

NodeKind ck(const char* key, const char* name, const char* group, const char* text)
{
    NodeKind k = kind(key, name, "Curve");
    k.group = group;
    addKindDescription(key, text);
    return k;
}

const ON_Curve* needCurve(RunArgs& a, size_t i, std::string& error, const char* port)
{
    if (const ON_Curve* c = curveOf(a.in[i])) return c;
    error = tr("%1 takes a curve.", tr(port));
    return nullptr;
}

const ON_BrepFace* needFace(RunArgs& a, size_t i, std::shared_ptr<const ON_Brep>& keep, std::string& error)
{
    const ON_Brep* b = brepOf(a.in[i], keep);
    if (!b || b->m_F.Count() == 0) {
        error = tr("Surface takes a surface.");
        return nullptr;
    }
    if (b->m_F.Count() > 1 && a.item == 0) a.warnings.push_back(tr("A polysurface: its first face is used."));
    return &b->m_F[0];
}

ON_3dVector unitTangent(const ON_Curve& c, double t)
{
    ON_3dVector d = c.TangentAt(t);
    d.Unitize();
    return d;
}

ON_3dVector anyPerpendicular(const ON_3dVector& d)
{
    ON_3dVector p;
    p.PerpendicularTo(d);
    p.Unitize();
    return p;
}

ON_3dVector curvatureAt(const ON_Curve& c, double t)
{
    ON_3dPoint p;
    ON_3dVector d1, d2, tan, k;
    if (!c.Ev2Der(t, p, d1, d2)) return ON_3dVector::ZeroVector;
    if (!ON_EvCurvature(d1, d2, tan, k)) return ON_3dVector::ZeroVector;
    return k;
}

ON_Plane curvatureFrame(const ON_Curve& c, double t)
{
    const ON_3dVector x = unitTangent(c, t);
    ON_3dVector y = curvatureAt(c, t);
    if (!y.Unitize()) y = anyPerpendicular(x);
    return ON_Plane(c.PointAt(t), x, y);
}

ON_Plane horizontalFrame(const ON_Curve& c, double t)
{
    const ON_3dVector x = unitTangent(c, t);
    ON_3dVector y = ON_CrossProduct(ON_3dVector::ZAxis, x);
    if (!y.Unitize()) y = ON_3dVector::YAxis;  // a vertical tangent: any level direction
    return ON_Plane(c.PointAt(t), x, y);
}

namespace {
// One double-reflection step (Wang, Juttler, Zheng and Liu 2008): the reference vector r carried from (x0, t0) to
// (x1, t1) turning as little as it can.
ON_3dVector reflect(const ON_3dPoint& x0, const ON_3dVector& t0, const ON_3dVector& r0, const ON_3dPoint& x1, const ON_3dVector& t1)
{
    const ON_3dVector v1 = x1 - x0;
    const double c1 = v1 * v1;
    ON_3dVector rL = r0, tL = t0;
    if (c1 > 1e-24) {
        rL = r0 - (2.0 / c1) * (v1 * r0) * v1;
        tL = t0 - (2.0 / c1) * (v1 * t0) * v1;
    }
    const ON_3dVector v2 = t1 - tL;
    const double c2 = v2 * v2;
    ON_3dVector r1 = c2 > 1e-24 ? rL - (2.0 / c2) * (v2 * rL) * v2 : rL;
    // Keep it square to the tangent and of unit length (rounding creeps in over many steps).
    r1 = r1 - (r1 * t1) * t1;
    if (!r1.Unitize()) r1 = anyPerpendicular(t1);
    return r1;
}
}  // namespace

std::vector<ON_Plane> perpFrames(const ON_Curve& c, const std::vector<double>& ts, bool align)
{
    std::vector<ON_Plane> out;
    if (ts.empty()) return out;
    const ON_Interval dom = c.Domain();
    // The first reference: in the curve's plane when it has one (so frames of a flat curve lie the same way), else
    // towards the centre of curvature, else any.
    const double tStart = dom[0];
    // Card N-A: r starts at zero (left unset, a curve that is not flat started from whatever the stack held: the first frame
    // turned differently from run to run, and test curve_nodes_chain's loft failed now and then).
    ON_3dVector t0 = unitTangent(c, tStart), r = ON_3dVector::ZeroVector;
    ON_Plane pl;
    if (c.IsPlanar(&pl, 1e-6)) r = ON_CrossProduct(pl.zaxis, t0);
    if (!r.Unitize()) {
        r = curvatureAt(c, tStart);
        if (!r.Unitize()) r = anyPerpendicular(t0);
    }
    r = r - (r * t0) * t0;  // square to the tangent, whichever way it was found
    if (!r.Unitize()) r = anyPerpendicular(t0);
    ON_3dPoint x = c.PointAt(tStart);
    double tPrev = tStart;
    const int stepsPerSpan = 48;
    const double step = dom.Length() / std::max(64, stepsPerSpan * std::max(1, c.SpanCount()));
    std::vector<ON_3dVector> refs;
    auto carryTo = [&](double t) {
        const int n = std::max(1, int(std::ceil((t - tPrev) / step)));
        for (int i = 1; i <= n; ++i) {
            const double s = tPrev + (t - tPrev) * i / n;
            const ON_3dPoint x1 = c.PointAt(s);
            const ON_3dVector t1 = unitTangent(c, s);
            r = reflect(x, t0, r, x1, t1);
            x = x1, t0 = t1;
        }
        tPrev = t;
    };
    for (double t : ts) {
        if (t > tPrev) carryTo(t);
        refs.push_back(r);
    }
    if (align && c.IsClosed() && ts.size() > 1) {
        // The twist after going once round: the angle from the reference carried to the end back to the first one.
        const ON_3dVector rStart = refs.front();
        const ON_3dVector tS = unitTangent(c, ts.front());
        carryTo(dom[1] + (ts.front() - dom[0]));  // past the seam to where the first frame is
        double twist = std::atan2(ON_CrossProduct(r, rStart) * tS, r * rStart);
        const double total = lengthOf(c);
        for (size_t i = 0; i < ts.size(); ++i) {
            const double f = total > 0 ? (lengthTo(c, ts[i]) - lengthTo(c, ts.front())) / total : 0;
            ON_3dVector ri = refs[i];
            ri.Rotate(twist * f, unitTangent(c, ts[i]));
            refs[i] = ri;
        }
    }
    for (size_t i = 0; i < ts.size(); ++i) {
        const ON_3dVector t = unitTangent(c, ts[i]);
        ON_3dVector x = refs[i] - (refs[i] * t) * t;
        if (!x.Unitize()) x = anyPerpendicular(t);
        ON_Plane pl;
        pl.origin = c.PointAt(ts[i]);
        pl.xaxis = x, pl.zaxis = t, pl.yaxis = ON_CrossProduct(t, x);
        pl.UpdateEquation();
        out.push_back(pl);
    }
    return out;
}

double lengthOf(const ON_Curve& c) { return arcLength(c, c.Domain()[0], c.Domain()[1]); }
double lengthTo(const ON_Curve& c, double t) { return arcLength(c, c.Domain()[0], std::clamp(t, c.Domain()[0], c.Domain()[1])); }

std::vector<double> equalLengths(const ON_Curve& c, int count)
{
    DivideSpec spec;
    spec.count = count;
    std::string why;
    return divideCurve(c, spec, 1e-6, why);
}

std::unique_ptr<ON_Curve> piece(const ON_Curve& c, double t0, double t1)
{
    const ON_Interval dom = c.Domain();
    t0 = std::clamp(t0, dom[0], dom[1]);
    t1 = std::clamp(t1, dom[0], dom[1]);
    if (!(t1 - t0 > dom.Length() * 1e-10)) return nullptr;
    std::unique_ptr<ON_Curve> d(c.DuplicateCurve());
    if (std::abs(t0 - dom[0]) < 1e-14 && std::abs(t1 - dom[1]) < 1e-14) return d;
    if (!d || !d->Trim(ON_Interval(t0, t1))) return nullptr;
    return d;
}

bool curvePlane(const ON_Curve& c, double tol, ON_Plane& out) { return c.IsPlanar(&out, tol); }

std::vector<ON_3dPoint> samples(const ON_Curve& c, int perSpan, std::vector<double>* params)
{
    const ON_Interval dom = c.Domain();
    const int n = std::max(64, perSpan * std::max(1, c.SpanCount()));
    std::vector<ON_3dPoint> p;
    p.reserve(size_t(n) + 1);
    for (int i = 0; i <= n; ++i) {
        const double t = dom.ParameterAt(double(i) / n);
        p.push_back(c.PointAt(t));
        if (params) params->push_back(t);
    }
    return p;
}

bool polyVertices(const ON_Curve& c, std::vector<ON_3dPoint>& v, bool& closed) { return polylineVertices(c, v, closed); }

std::unique_ptr<ON_PolylineCurve> polylineOf(const std::vector<ON_3dPoint>& v, bool closed)
{
    ON_Polyline pl;
    for (const ON_3dPoint& p : v) pl.Append(p);
    if (closed && v.size() > 2) pl.Append(v.front());
    return std::make_unique<ON_PolylineCurve>(pl);
}

bool fitPlane(const std::vector<ON_3dPoint>& pts, ON_Plane& out)
{
    if (pts.size() < 3) return false;
    ON_3dPoint m(0, 0, 0);
    for (const auto& p : pts) m += p;
    m /= double(pts.size());
    double xx = 0, yy = 0, zz = 0, xy = 0, yz = 0, xz = 0;
    for (const auto& p : pts) {
        const ON_3dVector d = p - m;
        xx += d.x * d.x, yy += d.y * d.y, zz += d.z * d.z, xy += d.x * d.y, yz += d.y * d.z, xz += d.x * d.z;
    }
    double e[3];
    ON_3dVector v[3];
    if (!ON_Sym3x3EigenSolver(xx, yy, zz, xy, yz, xz, &e[0], v[0], &e[1], v[1], &e[2], v[2])) return false;
    int lo = 0, hi = 0;
    for (int i = 1; i < 3; ++i) {
        if (e[i] < e[lo]) lo = i;
        if (e[i] > e[hi]) hi = i;
    }
    const int mid = 3 - lo - hi;
    if (lo == hi || !(e[mid] > 1e-24 * std::max(1.0, e[hi]))) return false;  // all in a line
    out = ON_Plane(m, v[hi], v[mid]);
    return out.IsValid();
}

std::vector<double> numbers(const Data& d)
{
    std::vector<double> out;
    for (const Value& v : d)
        if (const auto c = convert(v, Type::Number); c && c->asNumber()) out.push_back(*c->asNumber());
    return out;
}

std::vector<ON_3dPoint> points(const Data& d)
{
    std::vector<ON_3dPoint> out;
    for (const Value& v : d)
        if (const auto c = convert(v, Type::Point); c && c->asPoint()) out.push_back(*c->asPoint());
    return out;
}

const std::vector<std::string>& curveMoreWords()
{
    static const std::vector<std::string> w = {
        QT_TRANSLATE_NOOP("DNURBS", "Arc Center"),
        QT_TRANSLATE_NOOP("DNURBS", "Analysis"),
        QT_TRANSLATE_NOOP("DNURBS", "Is Closed"),
        QT_TRANSLATE_NOOP("DNURBS", "Is Planar"),
        QT_TRANSLATE_NOOP("DNURBS", "Point in Curve"),
        QT_TRANSLATE_NOOP("DNURBS", "Point in Curves"),
        QT_TRANSLATE_NOOP("DNURBS", "Control Points"),
        QT_TRANSLATE_NOOP("DNURBS", "Control Polygon"),
        QT_TRANSLATE_NOOP("DNURBS", "Curvature"),
        QT_TRANSLATE_NOOP("DNURBS", "Curvature Graph"),
        QT_TRANSLATE_NOOP("DNURBS", "Torsion"),
        QT_TRANSLATE_NOOP("DNURBS", "Derivatives"),
        QT_TRANSLATE_NOOP("DNURBS", "Curve Middle"),
        QT_TRANSLATE_NOOP("DNURBS", "Length at Parameter"),
        QT_TRANSLATE_NOOP("DNURBS", "Length of Part"),
        QT_TRANSLATE_NOOP("DNURBS", "Segment Lengths"),
        QT_TRANSLATE_NOOP("DNURBS", "Discontinuities"),
        QT_TRANSLATE_NOOP("DNURBS", "Extremes"),
        QT_TRANSLATE_NOOP("DNURBS", "Curve Depth"),
        QT_TRANSLATE_NOOP("DNURBS", "Curve Proximity"),
        QT_TRANSLATE_NOOP("DNURBS", "Nearest Object"),
        QT_TRANSLATE_NOOP("DNURBS", "Curve Side"),
        QT_TRANSLATE_NOOP("DNURBS", "Deconstruct Arc"),
        QT_TRANSLATE_NOOP("DNURBS", "Deconstruct Rectangle"),
        QT_TRANSLATE_NOOP("DNURBS", "Polygon Center"),
        QT_TRANSLATE_NOOP("DNURBS", "Divide by Distance"),
        QT_TRANSLATE_NOOP("DNURBS", "Divide"),
        QT_TRANSLATE_NOOP("DNURBS", "Divide by Deviation"),
        QT_TRANSLATE_NOOP("DNURBS", "Curve Contour"),
        QT_TRANSLATE_NOOP("DNURBS", "Curve Contour by Offsets"),
        QT_TRANSLATE_NOOP("DNURBS", "Shatter"),
        QT_TRANSLATE_NOOP("DNURBS", "Dash Pattern"),
        QT_TRANSLATE_NOOP("DNURBS", "Curve"),
        QT_TRANSLATE_NOOP("DNURBS", "Parameter"),
        QT_TRANSLATE_NOOP("DNURBS", "Frame"),
        QT_TRANSLATE_NOOP("DNURBS", "Count"),
        QT_TRANSLATE_NOOP("DNURBS", "Align"),
        QT_TRANSLATE_NOOP("DNURBS", "Frames"),
        QT_TRANSLATE_NOOP("DNURBS", "Parameters"),
        QT_TRANSLATE_NOOP("DNURBS", "Arc"),
        QT_TRANSLATE_NOOP("DNURBS", "Center"),
        QT_TRANSLATE_NOOP("DNURBS", "Radius"),
        QT_TRANSLATE_NOOP("DNURBS", "Closed"),
        QT_TRANSLATE_NOOP("DNURBS", "Periodic"),
        QT_TRANSLATE_NOOP("DNURBS", "Planar"),
        QT_TRANSLATE_NOOP("DNURBS", "Plane"),
        QT_TRANSLATE_NOOP("DNURBS", "Deviation"),
        QT_TRANSLATE_NOOP("DNURBS", "Point"),
        QT_TRANSLATE_NOOP("DNURBS", "Relationship"),
        QT_TRANSLATE_NOOP("DNURBS", "Curves"),
        QT_TRANSLATE_NOOP("DNURBS", "Index"),
        QT_TRANSLATE_NOOP("DNURBS", "Points"),
        QT_TRANSLATE_NOOP("DNURBS", "Weights"),
        QT_TRANSLATE_NOOP("DNURBS", "Knots"),
        QT_TRANSLATE_NOOP("DNURBS", "Polygon"),
        QT_TRANSLATE_NOOP("DNURBS", "Circle"),
        QT_TRANSLATE_NOOP("DNURBS", "Density"),
        QT_TRANSLATE_NOOP("DNURBS", "Scale"),
        QT_TRANSLATE_NOOP("DNURBS", "Hairs"),
        QT_TRANSLATE_NOOP("DNURBS", "Graph"),
        QT_TRANSLATE_NOOP("DNURBS", "Midpoint"),
        QT_TRANSLATE_NOOP("DNURBS", "Before"),
        QT_TRANSLATE_NOOP("DNURBS", "After"),
        QT_TRANSLATE_NOOP("DNURBS", "Start"),
        QT_TRANSLATE_NOOP("DNURBS", "End"),
        QT_TRANSLATE_NOOP("DNURBS", "Length"),
        QT_TRANSLATE_NOOP("DNURBS", "Shortest"),
        QT_TRANSLATE_NOOP("DNURBS", "Shortest Start"),
        QT_TRANSLATE_NOOP("DNURBS", "Shortest End"),
        QT_TRANSLATE_NOOP("DNURBS", "Longest"),
        QT_TRANSLATE_NOOP("DNURBS", "Longest Start"),
        QT_TRANSLATE_NOOP("DNURBS", "Longest End"),
        QT_TRANSLATE_NOOP("DNURBS", "Level"),
        QT_TRANSLATE_NOOP("DNURBS", "Highest"),
        QT_TRANSLATE_NOOP("DNURBS", "Lowest"),
        QT_TRANSLATE_NOOP("DNURBS", "Min Parameter"),
        QT_TRANSLATE_NOOP("DNURBS", "Min Depth"),
        QT_TRANSLATE_NOOP("DNURBS", "Max Parameter"),
        QT_TRANSLATE_NOOP("DNURBS", "Max Depth"),
        QT_TRANSLATE_NOOP("DNURBS", "Curve A"),
        QT_TRANSLATE_NOOP("DNURBS", "Curve B"),
        QT_TRANSLATE_NOOP("DNURBS", "Point A"),
        QT_TRANSLATE_NOOP("DNURBS", "Point B"),
        QT_TRANSLATE_NOOP("DNURBS", "Distance"),
        QT_TRANSLATE_NOOP("DNURBS", "Geometry"),
        QT_TRANSLATE_NOOP("DNURBS", "Side"),
        QT_TRANSLATE_NOOP("DNURBS", "Left"),
        QT_TRANSLATE_NOOP("DNURBS", "Right"),
        QT_TRANSLATE_NOOP("DNURBS", "Start Angle"),
        QT_TRANSLATE_NOOP("DNURBS", "End Angle"),
        QT_TRANSLATE_NOOP("DNURBS", "Rectangle"),
        QT_TRANSLATE_NOOP("DNURBS", "X Size"),
        QT_TRANSLATE_NOOP("DNURBS", "Y Size"),
        QT_TRANSLATE_NOOP("DNURBS", "Polyline"),
        QT_TRANSLATE_NOOP("DNURBS", "Vertices Center"),
        QT_TRANSLATE_NOOP("DNURBS", "Edges Center"),
        QT_TRANSLATE_NOOP("DNURBS", "Area Center"),
        QT_TRANSLATE_NOOP("DNURBS", "Tangents"),
        QT_TRANSLATE_NOOP("DNURBS", "Direction"),
        QT_TRANSLATE_NOOP("DNURBS", "Offsets"),
        QT_TRANSLATE_NOOP("DNURBS", "Distances"),
        QT_TRANSLATE_NOOP("DNURBS", "Segments"),
        QT_TRANSLATE_NOOP("DNURBS", "Pattern"),
        QT_TRANSLATE_NOOP("DNURBS", "Dashes"),
        QT_TRANSLATE_NOOP("DNURBS", "Gaps"),
        QT_TRANSLATE_NOOP("DNURBS", "Primitives"),
        QT_TRANSLATE_NOOP("DNURBS", "Arc 3 Points"),
        QT_TRANSLATE_NOOP("DNURBS", "Arc Start End Direction"),
        QT_TRANSLATE_NOOP("DNURBS", "Modified Arc"),
        QT_TRANSLATE_NOOP("DNURBS", "Biarc"),
        QT_TRANSLATE_NOOP("DNURBS", "Tangent Arcs"),
        QT_TRANSLATE_NOOP("DNURBS", "Circle 3 Points"),
        QT_TRANSLATE_NOOP("DNURBS", "Circle Center Normal"),
        QT_TRANSLATE_NOOP("DNURBS", "Fit Circle"),
        QT_TRANSLATE_NOOP("DNURBS", "Circle Tangent to 3"),
        QT_TRANSLATE_NOOP("DNURBS", "Circle Tangent to 2"),
        QT_TRANSLATE_NOOP("DNURBS", "In Circle"),
        QT_TRANSLATE_NOOP("DNURBS", "In Ellipse"),
        QT_TRANSLATE_NOOP("DNURBS", "Ellipse"),
        QT_TRANSLATE_NOOP("DNURBS", "Fit Line"),
        QT_TRANSLATE_NOOP("DNURBS", "Line between Planes"),
        QT_TRANSLATE_NOOP("DNURBS", "Line on Line"),
        QT_TRANSLATE_NOOP("DNURBS", "Polygon from Edge"),
        QT_TRANSLATE_NOOP("DNURBS", "Rectangle 2 Points"),
        QT_TRANSLATE_NOOP("DNURBS", "Rectangle 3 Points"),
        QT_TRANSLATE_NOOP("DNURBS", "Tangent Lines from Point"),
        QT_TRANSLATE_NOOP("DNURBS", "Tangent Lines Inner"),
        QT_TRANSLATE_NOOP("DNURBS", "Tangent Lines Outer"),
        QT_TRANSLATE_NOOP("DNURBS", "A"),
        QT_TRANSLATE_NOOP("DNURBS", "B"),
        QT_TRANSLATE_NOOP("DNURBS", "C"),
        QT_TRANSLATE_NOOP("DNURBS", "Start Tangent"),
        QT_TRANSLATE_NOOP("DNURBS", "End Tangent"),
        QT_TRANSLATE_NOOP("DNURBS", "Ratio"),
        QT_TRANSLATE_NOOP("DNURBS", "First Arc"),
        QT_TRANSLATE_NOOP("DNURBS", "Second Arc"),
        QT_TRANSLATE_NOOP("DNURBS", "Circle A"),
        QT_TRANSLATE_NOOP("DNURBS", "Circle B"),
        QT_TRANSLATE_NOOP("DNURBS", "Arc A"),
        QT_TRANSLATE_NOOP("DNURBS", "Arc B"),
        QT_TRANSLATE_NOOP("DNURBS", "Normal"),
        QT_TRANSLATE_NOOP("DNURBS", "Curve C"),
        QT_TRANSLATE_NOOP("DNURBS", "Radius 1"),
        QT_TRANSLATE_NOOP("DNURBS", "Radius 2"),
        QT_TRANSLATE_NOOP("DNURBS", "Focus 1"),
        QT_TRANSLATE_NOOP("DNURBS", "Focus 2"),
        QT_TRANSLATE_NOOP("DNURBS", "Line"),
        QT_TRANSLATE_NOOP("DNURBS", "Plane A"),
        QT_TRANSLATE_NOOP("DNURBS", "Plane B"),
        QT_TRANSLATE_NOOP("DNURBS", "Fillet Radius"),
        QT_TRANSLATE_NOOP("DNURBS", "Corner Radius"),
        QT_TRANSLATE_NOOP("DNURBS", "Edge Radius"),
        QT_TRANSLATE_NOOP("DNURBS", "Tangent 1"),
        QT_TRANSLATE_NOOP("DNURBS", "Tangent 2"),
        QT_TRANSLATE_NOOP("DNURBS", "NURBS Curve"),
        QT_TRANSLATE_NOOP("DNURBS", "Splines"),
        QT_TRANSLATE_NOOP("DNURBS", "NURBS from Points Weights Knots"),
        QT_TRANSLATE_NOOP("DNURBS", "Knot Vector"),
        QT_TRANSLATE_NOOP("DNURBS", "Interpolate with Tangents"),
        QT_TRANSLATE_NOOP("DNURBS", "Curve through Tangents"),
        QT_TRANSLATE_NOOP("DNURBS", "Interpolate with Kinks"),
        QT_TRANSLATE_NOOP("DNURBS", "Bezier Span"),
        QT_TRANSLATE_NOOP("DNURBS", "Poly Arc"),
        QT_TRANSLATE_NOOP("DNURBS", "Swing Arcs"),
        QT_TRANSLATE_NOOP("DNURBS", "Sub Curve"),
        QT_TRANSLATE_NOOP("DNURBS", "Blend Curves"),
        QT_TRANSLATE_NOOP("DNURBS", "Blend Curves through Point"),
        QT_TRANSLATE_NOOP("DNURBS", "Connect Curves"),
        QT_TRANSLATE_NOOP("DNURBS", "Match Curve"),
        QT_TRANSLATE_NOOP("DNURBS", "Tween Curve"),
        QT_TRANSLATE_NOOP("DNURBS", "Catenary"),
        QT_TRANSLATE_NOOP("DNURBS", "Curve on Surface"),
        QT_TRANSLATE_NOOP("DNURBS", "Geodesic"),
        QT_TRANSLATE_NOOP("DNURBS", "Extend Curve"),
        QT_TRANSLATE_NOOP("DNURBS", "Utilities"),
        QT_TRANSLATE_NOOP("DNURBS", "Curve Frame"),
        QT_TRANSLATE_NOOP("DNURBS", "Perp Frame"),
        QT_TRANSLATE_NOOP("DNURBS", "Horizontal Frame"),
        QT_TRANSLATE_NOOP("DNURBS", "Curve Frames"),
        QT_TRANSLATE_NOOP("DNURBS", "Horizontal Frames"),
        QT_TRANSLATE_NOOP("DNURBS", "Perp Frames"),
        QT_TRANSLATE_NOOP("DNURBS", "Frame"),
        QT_TRANSLATE_NOOP("DNURBS", "Count"),
        QT_TRANSLATE_NOOP("DNURBS", "Fillet at Parameter"),
        QT_TRANSLATE_NOOP("DNURBS", "Fillet Corners"),
        QT_TRANSLATE_NOOP("DNURBS", "Fillet by Distance"),
        QT_TRANSLATE_NOOP("DNURBS", "Fit Curve"),
        QT_TRANSLATE_NOOP("DNURBS", "Rebuild Curve"),
        QT_TRANSLATE_NOOP("DNURBS", "Simplify Curve"),
        QT_TRANSLATE_NOOP("DNURBS", "Curve to Polyline"),
        QT_TRANSLATE_NOOP("DNURBS", "Explode Curve"),
        QT_TRANSLATE_NOOP("DNURBS", "Seam"),
        QT_TRANSLATE_NOOP("DNURBS", "Offset Loose 3D"),
        QT_TRANSLATE_NOOP("DNURBS", "Offset Loose"),
        QT_TRANSLATE_NOOP("DNURBS", "Offset on Surface"),
        QT_TRANSLATE_NOOP("DNURBS", "Project Curve"),
        QT_TRANSLATE_NOOP("DNURBS", "Pull Curve"),
        QT_TRANSLATE_NOOP("DNURBS", "Collapse Polyline"),
        QT_TRANSLATE_NOOP("DNURBS", "Reduce Polyline"),
        QT_TRANSLATE_NOOP("DNURBS", "Smooth Polyline"),
        QT_TRANSLATE_NOOP("DNURBS", "Degree"),
        QT_TRANSLATE_NOOP("DNURBS", "Blend"),
        QT_TRANSLATE_NOOP("DNURBS", "Angle"),
        QT_TRANSLATE_NOOP("DNURBS", "Tangent"),
        QT_TRANSLATE_NOOP("DNURBS", "Centers"),
        QT_TRANSLATE_NOOP("DNURBS", "Circles"),
        QT_TRANSLATE_NOOP("DNURBS", "Bulge A"),
        QT_TRANSLATE_NOOP("DNURBS", "Bulge B"),
        QT_TRANSLATE_NOOP("DNURBS", "Continuity"),
        QT_TRANSLATE_NOOP("DNURBS", "Close"),
        QT_TRANSLATE_NOOP("DNURBS", "Bulge"),
        QT_TRANSLATE_NOOP("DNURBS", "Factor"),
        QT_TRANSLATE_NOOP("DNURBS", "Tween"),
        QT_TRANSLATE_NOOP("DNURBS", "Gravity"),
        QT_TRANSLATE_NOOP("DNURBS", "Surface"),
        QT_TRANSLATE_NOOP("DNURBS", "UV"),
        QT_TRANSLATE_NOOP("DNURBS", "Type"),
        QT_TRANSLATE_NOOP("DNURBS", "Tolerance"),
        QT_TRANSLATE_NOOP("DNURBS", "Simplified"),
        QT_TRANSLATE_NOOP("DNURBS", "Min Edge"),
        QT_TRANSLATE_NOOP("DNURBS", "Max Edge"),
        QT_TRANSLATE_NOOP("DNURBS", "Recursive"),
        QT_TRANSLATE_NOOP("DNURBS", "Vertices"),
        QT_TRANSLATE_NOOP("DNURBS", "Brep"),
        QT_TRANSLATE_NOOP("DNURBS", "Removed"),
        QT_TRANSLATE_NOOP("DNURBS", "Strength"),
        QT_TRANSLATE_NOOP("DNURBS", "Times"),
    };
    return w;
}

namespace {
[[maybe_unused]] const bool kCurveMoreAdded = addKindSource([] {
    std::vector<NodeKind> ks;
    for (auto* make : {&primitiveKinds, &splineKinds, &analysisKinds, &divisionKinds, &utilityKinds})
        for (NodeKind& k : make()) ks.push_back(std::move(k));
    return ks;
});
}  // namespace

}  // namespace dn::nodes::kindlib::crv

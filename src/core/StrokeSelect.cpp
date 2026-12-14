// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/StrokeSelect.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <set>

#include "core/AreaSelect.h"
#include "core/ControlPoints.h"
#include "core/CurveMath.h"
#include "core/SubDPicking.h"

namespace dn {

namespace {

bool finite(const ON_2dPoint& p) { return std::isfinite(p.x) && std::isfinite(p.y); }

double cross(const ON_2dPoint& o, const ON_2dPoint& a, const ON_2dPoint& b)
{
    return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
}

bool segmentsMeet(const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& c, const ON_2dPoint& d)
{
    const double d1 = cross(c, d, a), d2 = cross(c, d, b), d3 = cross(a, b, c), d4 = cross(a, b, d);
    return ((d1 > 0 && d2 < 0) || (d1 < 0 && d2 > 0)) && ((d3 > 0 && d4 < 0) || (d3 < 0 && d4 > 0));
}

double pointSegment(const ON_2dPoint& p, const ON_2dPoint& a, const ON_2dPoint& b)
{
    const ON_2dVector ab = b - a;
    const double len2 = ab.x * ab.x + ab.y * ab.y;
    const double t = len2 > 0 ? std::clamp(((p - a).x * ab.x + (p - a).y * ab.y) / len2, 0.0, 1.0) : 0.0;
    return p.DistanceTo(a + t * ab);
}

double segmentSegment(const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& c, const ON_2dPoint& d)
{
    if (segmentsMeet(a, b, c, d)) return 0;
    return std::min({pointSegment(a, c, d), pointSegment(b, c, d), pointSegment(c, a, b), pointSegment(d, a, b)});
}

// Hidden behind a face nearer the viewer where it is drawn (Shaded views).
bool hidden(const Document& doc, const Projector& project, const std::function<double(const ON_3dPoint&)>& distance,
            const ON_3dPoint& at)
{
    if (!distance) return false;
    double faceD = 0;
    const double d = distance(at);
    return pickFace(doc, project, distance, project(at), &faceD) &&
           faceD < d - std::max(doc.absoluteTolerance(), 2e-3 * std::abs(d));
}

// Whether some drawn point of the object inside the region shows (not hidden by a face nearer the viewer).
bool showsInside(const Document& doc, const Object& o, const Projector& project, const std::function<double(const ON_3dPoint&)>& distance,
                 const std::function<bool(const ON_2dPoint&)>& inside)
{
    if (!distance) return true;
    std::vector<ON_3dPoint> pts;
    for (const auto& piece : wireframe(*o.geometry)) pts.insert(pts.end(), piece.begin(), piece.end());
    if (const auto* p = ON_Point::Cast(o.geometry.get())) pts.push_back(p->point);
    std::vector<ON_3dPoint> in;
    for (const ON_3dPoint& p : pts)
        if (const ON_2dPoint s = project(p); finite(s) && inside(s)) in.push_back(p);
    if (in.empty()) return true;  // reached only by its lines crossing: keep it
    const size_t step = std::max<size_t>(1, in.size() / 24);
    for (size_t i = 0; i < in.size(); i += step)
        if (!hidden(doc, project, distance, in[i])) return true;
    return false;
}

std::vector<ON_3dPoint> curveEnds(const ON_Curve& c) { return {c.PointAtStart(), c.PointAtEnd()}; }

// A brep's naked edges (or every edge of a single face: a surface's sides).
std::vector<const ON_Curve*> brepSides(const ON_Brep& b)
{
    std::vector<const ON_Curve*> out;
    for (int e = 0; e < b.m_E.Count(); ++e)
        if (b.m_E[e].m_ti.Count() == 1 && b.m_E[e].EdgeCurveOf()) out.push_back(&b.m_E[e]);
    return out;
}

bool onCurve(const ON_Curve& c, const ON_3dPoint& p, double tol)
{
    if (!c.BoundingBox().IsValid()) return false;
    return c.PointAt(closestParameter(c, p)).DistanceTo(p) <= tol;
}

// Two edges that lie on each other: both ends and the middle of the shorter on the longer.
bool sameSide(const ON_Curve& a, const ON_Curve& b, double tol)
{
    const ON_Curve& s = a.BoundingBox().Diagonal().Length() <= b.BoundingBox().Diagonal().Length() ? a : b;
    const ON_Curve& l = &s == &a ? b : a;
    const ON_Interval d = s.Domain();
    for (double f : {0.0, 0.5, 1.0})
        if (!onCurve(l, s.PointAt(d.ParameterAt(f)), tol)) return false;
    return true;
}

}  // namespace

bool insideLasso(const std::vector<ON_2dPoint>& loop, const ON_2dPoint& p)
{
    if (loop.size() < 3 || !finite(p)) return false;
    bool in = false;
    for (size_t i = 0, j = loop.size() - 1; i < loop.size(); j = i++) {
        const ON_2dPoint &a = loop[i], &b = loop[j];
        if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) in = !in;
    }
    return in;
}

bool nearStroke(const std::vector<ON_2dPoint>& stroke, double radius, const ON_2dPoint& p)
{
    if (stroke.empty() || !finite(p)) return false;
    if (stroke.size() == 1) return p.DistanceTo(stroke[0]) <= radius;
    for (size_t i = 1; i < stroke.size(); ++i)
        if (pointSegment(p, stroke[i - 1], stroke[i]) <= radius) return true;
    return false;
}

StrokePick strokePick(const Document& doc, const Projector& project, const StrokeRequest& r)
{
    StrokePick out;
    const bool lasso = r.shape == StrokeShape::Lasso;
    if (lasso ? r.path.size() < 3 : r.path.empty()) return out;
    std::function<bool(const ON_2dPoint&)> inside;
    std::function<bool(const ON_2dPoint&, const ON_2dPoint&)> crosses;
    if (lasso) {
        inside = [&](const ON_2dPoint& p) { return insideLasso(r.path, p); };
        crosses = [&](const ON_2dPoint& a, const ON_2dPoint& b) {
            if (!finite(a) || !finite(b)) return false;
            for (size_t i = 0, j = r.path.size() - 1; i < r.path.size(); j = i++)
                if (segmentsMeet(a, b, r.path[j], r.path[i])) return true;
            return false;
        };
    } else {
        inside = [&](const ON_2dPoint& p) { return nearStroke(r.path, r.radius, p); };
        crosses = [&](const ON_2dPoint& a, const ON_2dPoint& b) {
            if (!finite(a) || !finite(b)) return false;
            if (r.path.size() == 1) return pointSegment(r.path[0], a, b) <= r.radius;
            for (size_t i = 1; i < r.path.size(); ++i)
                if (segmentSegment(a, b, r.path[i - 1], r.path[i]) <= r.radius) return true;
            return false;
        };
    }
    // A lasso takes what is wholly inside its loop; a brush what it passes over.
    const bool crossing = !lasso;
    if (r.subdKinds) {
        for (const SubDPart& p : subdPartsInRegion(doc, project, inside, crosses, crossing, r.subdKinds)) {
            if (r.distance && p.kind == SubDPartVertex) {
                const Object* o = doc.find(p.id);
                bool hide = false;
                for (const auto& [id, at] : subdVertexPoints(doc, *o))
                    if (id == p.comp) hide = hidden(doc, project, r.distance, at);
                if (hide) continue;
            }
            out.parts.push_back(p);
        }
        return out;
    }
    if (r.points) {
        for (ObjectId id : doc.objectsWithPointsOn()) {
            const auto pts = controlPoints(*doc.find(id)->geometry);
            for (size_t i = 0; i < pts.size(); ++i) {
                if (doc.isPointHidden(id, int(i))) continue;
                if (!inside(project(pts[i]))) continue;
                if (hidden(doc, project, r.distance, pts[i])) continue;
                out.points.push_back({id, int(i)});
            }
        }
        return out;
    }
    for (ObjectId id : pickInRegion(doc, project, inside, crosses, crossing)) {
        const Object* o = doc.find(id);
        if (!o || !selectKindAllows(r.objectKinds, *o->geometry)) continue;
        if (!showsInside(doc, *o, project, r.distance, inside)) continue;
        out.objects.push_back(id);
    }
    return out;
}

bool Box3::contains(const ON_3dPoint& p) const
{
    const ON_3dVector v = p - frame.origin;
    const double eps = 1e-9 * (1 + x.Length() + y.Length() + z.Length());
    auto in = [eps](const ON_Interval& i, double t) { return t >= i.Min() - eps && t <= i.Max() + eps; };
    return in(x, v * frame.xaxis) && in(y, v * frame.yaxis) && in(z, v * frame.zaxis);
}

bool Box3::touches(const ON_3dPoint& a, const ON_3dPoint& b) const
{
    // Slabs: the part of the segment inside each pair of faces, narrowed axis by axis.
    double t0 = 0, t1 = 1;
    const ON_3dVector va = a - frame.origin, d = b - a;
    const ON_3dVector axes[3] = {frame.xaxis, frame.yaxis, frame.zaxis};
    const ON_Interval* spans[3] = {&x, &y, &z};
    for (int k = 0; k < 3; ++k) {
        const double p = va * axes[k], q = d * axes[k];
        const double lo = spans[k]->Min(), hi = spans[k]->Max();
        if (std::abs(q) < 1e-15) {
            if (p < lo || p > hi) return false;
            continue;
        }
        double s0 = (lo - p) / q, s1 = (hi - p) / q;
        if (s0 > s1) std::swap(s0, s1);
        t0 = std::max(t0, s0);
        t1 = std::min(t1, s1);
        if (t0 > t1) return false;
    }
    return true;
}

Box3 boxFromCorners(const ON_Plane& frame, const ON_3dPoint& a, const ON_3dPoint& b, double height)
{
    Box3 box;
    box.frame = frame;
    const ON_3dVector va = a - frame.origin, vb = b - frame.origin;
    box.x = ON_Interval(std::min(va * frame.xaxis, vb * frame.xaxis), std::max(va * frame.xaxis, vb * frame.xaxis));
    box.y = ON_Interval(std::min(va * frame.yaxis, vb * frame.yaxis), std::max(va * frame.yaxis, vb * frame.yaxis));
    const double z0 = va * frame.zaxis;
    box.z = ON_Interval(std::min(z0, z0 + height), std::max(z0, z0 + height));
    return box;
}

std::vector<ObjectId> pickInBox(const Document& doc, const Box3& box, bool crossing)
{
    std::vector<ObjectId> out;
    for (const Object& o : doc.objects()) {
        if (!doc.isSelectable(o)) continue;
        std::vector<std::vector<ON_3dPoint>> pieces;
        if (const auto* cloud = ON_PointCloud::Cast(o.geometry.get())) {
            for (int i = 0; i < cloud->m_P.Count(); ++i) pieces.push_back({cloud->m_P[i]});
        } else if (const auto* p = ON_Point::Cast(o.geometry.get())) {
            pieces.push_back({p->point});
        } else if (ON_Mesh::Cast(o.geometry.get())) {
            for (const auto& w : *cachedWire(o.geometry)) pieces.push_back(w.pts);
        } else {
            pieces = wireframe(*o.geometry);
        }
        bool any = false, all = true, seen = false;
        for (const auto& pts : pieces)
            for (size_t i = 0; i < pts.size(); ++i) {
                seen = true;
                const bool in = box.contains(pts[i]);
                any = any || in;
                all = all && in;
                if (i > 0 && !any && box.touches(pts[i - 1], pts[i])) any = true;
            }
        if (!seen) continue;
        if (crossing ? any : all) out.push_back(o.id);
    }
    return out;
}

std::vector<PointRef> controlPointsInBox(const Document& doc, const Box3& box)
{
    std::vector<PointRef> out;
    for (ObjectId id : doc.objectsWithPointsOn()) {
        const auto pts = controlPoints(*doc.find(id)->geometry);
        for (size_t i = 0; i < pts.size(); ++i)
            if (!doc.isPointHidden(id, int(i)) && box.contains(pts[i])) out.push_back({id, int(i)});
    }
    return out;
}

std::vector<ObjectId> connectedObjects(const Document& doc, ObjectId start, ConnectKind kind, double tolerance)
{
    if (!(tolerance > 0)) tolerance = 0.001;
    const bool curves = kind != ConnectKind::Surfaces, surfaces = kind != ConnectKind::Curves;
    struct Node {
        ObjectId id = 0;
        const ON_Curve* curve = nullptr;
        std::vector<const ON_Curve*> sides;  // a brep's naked edges
        ON_BoundingBox box;
    };
    std::vector<Node> nodes;
    for (const Object& o : doc.objects()) {
        if (o.id != start && !doc.isSelectable(o)) continue;
        Node n;
        n.id = o.id;
        if (const auto* c = ON_Curve::Cast(o.geometry.get()); c && curves) n.curve = c;
        else if (const auto* b = ON_Brep::Cast(o.geometry.get()); b && surfaces) n.sides = brepSides(*b);
        else if (o.id != start) continue;
        n.box = o.geometry->BoundingBox();
        n.box.m_min -= ON_3dVector(tolerance, tolerance, tolerance);
        n.box.m_max += ON_3dVector(tolerance, tolerance, tolerance);
        nodes.push_back(std::move(n));
    }
    auto joined = [&](const Node& a, const Node& b) {
        if (!a.box.IsValid() || !b.box.IsValid()) return false;
        if (a.box.m_min.x > b.box.m_max.x || b.box.m_min.x > a.box.m_max.x || a.box.m_min.y > b.box.m_max.y ||
            b.box.m_min.y > a.box.m_max.y || a.box.m_min.z > b.box.m_max.z || b.box.m_min.z > a.box.m_max.z)
            return false;
        if (a.curve && b.curve) {
            for (const ON_3dPoint& p : curveEnds(*a.curve))
                for (const ON_3dPoint& q : curveEnds(*b.curve))
                    if (p.DistanceTo(q) <= tolerance) return true;
            return false;
        }
        if (!a.sides.empty() && !b.sides.empty()) {
            for (const ON_Curve* s : a.sides)
                for (const ON_Curve* t : b.sides)
                    if (sameSide(*s, *t, tolerance)) return true;
            return false;
        }
        // A curve and a surface: one of the curve's ends lies on one of the surface's sides.
        const Node& c = a.curve ? a : b;
        const Node& s = a.curve ? b : a;
        if (!c.curve || s.sides.empty()) return false;
        for (const ON_3dPoint& p : curveEnds(*c.curve))
            for (const ON_Curve* side : s.sides)
                if (onCurve(*side, p, tolerance)) return true;
        return false;
    };
    std::vector<ObjectId> out;
    size_t first = nodes.size();
    for (size_t i = 0; i < nodes.size(); ++i)
        if (nodes[i].id == start) first = i;
    if (first == nodes.size()) return out;
    std::vector<char> taken(nodes.size(), 0);
    std::deque<size_t> ring{first};
    taken[first] = 1;
    while (!ring.empty()) {
        const size_t i = ring.front();
        ring.pop_front();
        out.push_back(nodes[i].id);
        for (size_t j = 0; j < nodes.size(); ++j)
            if (!taken[j] && joined(nodes[i], nodes[j])) {
                taken[j] = 1;
                ring.push_back(j);
            }
    }
    return out;
}

}  // namespace dn

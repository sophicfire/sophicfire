// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "AreaSelect.h"
#include "CurveMath.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace dn {

namespace {

bool finite(const ON_2dPoint& p) { return std::isfinite(p.x) && std::isfinite(p.y); }

double cross(const ON_2dPoint& o, const ON_2dPoint& a, const ON_2dPoint& b)
{
    return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
}

bool onSegment(const ON_2dPoint& p, const ON_2dPoint& a, const ON_2dPoint& b)
{
    return std::min(a.x, b.x) <= p.x && p.x <= std::max(a.x, b.x) && std::min(a.y, b.y) <= p.y && p.y <= std::max(a.y, b.y);
}

// Whether segments ab and cd meet (touching counts).
bool segmentsMeet(const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& c, const ON_2dPoint& d)
{
    const double d1 = cross(c, d, a), d2 = cross(c, d, b), d3 = cross(a, b, c), d4 = cross(a, b, d);
    if (((d1 > 0 && d2 < 0) || (d1 < 0 && d2 > 0)) && ((d3 > 0 && d4 < 0) || (d3 < 0 && d4 > 0))) return true;
    if (d1 == 0 && onSegment(a, c, d)) return true;
    if (d2 == 0 && onSegment(b, c, d)) return true;
    if (d3 == 0 && onSegment(c, a, b)) return true;
    if (d4 == 0 && onSegment(d, a, b)) return true;
    return false;
}

bool inPolygon(const std::vector<ON_2dPoint>& poly, const ON_2dPoint& p)
{
    bool in = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
        const ON_2dPoint &a = poly[i], &b = poly[j];
        if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) in = !in;
    }
    return in;
}

double segmentDistance(const ON_2dPoint& p, const ON_2dPoint& a, const ON_2dPoint& b)
{
    const ON_2dVector ab = b - a;
    const double len2 = ab.x * ab.x + ab.y * ab.y;
    double t = len2 > 0 ? ((p - a).x * ab.x + (p - a).y * ab.y) / len2 : 0;
    t = std::clamp(t, 0.0, 1.0);
    return p.DistanceTo(a + t * ab);
}

double segmentDistance3d(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b)
{
    const ON_3dVector ab = b - a;
    const double len2 = ab * ab;
    double t = len2 > 0 ? ((p - a) * ab) / len2 : 0;
    t = std::clamp(t, 0.0, 1.0);
    return p.DistanceTo(a + t * ab);
}

bool skipped(const std::vector<ObjectId>& skip, ObjectId id) { return std::find(skip.begin(), skip.end(), id) != skip.end(); }

}  // namespace

Projector viewProjector(const Make2DView& v)
{
    return [v](const ON_3dPoint& p) {
        const ON_3dVector q = p - v.eye;
        if (!v.perspective) return ON_2dPoint(q * v.right, q * v.up);
        const double z = q * v.forward;
        if (!(z > 1e-9)) return ON_2dPoint(std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::quiet_NaN());
        return ON_2dPoint(v.focal * (q * v.right) / z, v.focal * (q * v.up) / z);
    };
}

ON_3dPoint viewUnproject(const Make2DView& v, const ON_2dPoint& s, const ON_3dPoint& depth)
{
    const double z = (depth - v.eye) * v.forward;
    if (!v.perspective) return v.eye + s.x * v.right + s.y * v.up + z * v.forward;
    const double f = v.focal > 0 ? v.focal : 1;
    return v.eye + z * (v.forward + (s.x / f) * v.right + (s.y / f) * v.up);
}

std::vector<ObjectId> pickInRegion(const Document& doc, const Projector& project,
                                   const std::function<bool(const ON_2dPoint&)>& inside,
                                   const std::function<bool(const ON_2dPoint&, const ON_2dPoint&)>& crosses, bool crossing,
                                   const std::vector<ObjectId>& skip)
{
    std::vector<ObjectId> out;
    for (const Object& o : doc.objects()) {
        if (!doc.isSelectable(o) || skipped(skip, o.id)) continue;
        std::vector<std::vector<ON_2dPoint>> pieces;
        if (const auto* cloud = ON_PointCloud::Cast(o.geometry.get())) {
            for (int i = 0; i < cloud->m_P.Count(); ++i)
                if (const ON_2dPoint s = project(cloud->m_P[i]); finite(s)) pieces.push_back({s});
        } else {
            pieces = screenPiecesOf(doc, o, project);
        }
        bool any = false, all = true, seen = false;
        for (const auto& pts : pieces) {
            for (size_t i = 0; i < pts.size(); ++i) {
                seen = true;
                const bool in = inside(pts[i]);
                any = any || in;
                all = all && in;
                if (i > 0 && crosses(pts[i - 1], pts[i])) {
                    any = true;
                    all = false;
                }
            }
        }
        if (!seen) continue;
        if (crossing ? any : all) out.push_back(o.id);
    }
    return out;
}

std::vector<ObjectId> pickInPolygons(const Document& doc, const Projector& project,
                                     const std::vector<std::vector<ON_2dPoint>>& polygons, bool crossing,
                                     const std::vector<ObjectId>& skip)
{
    std::vector<std::vector<ON_2dPoint>> polys;
    for (const auto& p : polygons)
        if (p.size() >= 3) polys.push_back(p);
    if (polys.empty()) return {};
    auto inside = [&](const ON_2dPoint& s) {
        for (const auto& p : polys)
            if (inPolygon(p, s)) return true;
        return false;
    };
    auto crosses = [&](const ON_2dPoint& a, const ON_2dPoint& b) {
        for (const auto& p : polys)
            for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++)
                if (segmentsMeet(a, b, p[j], p[i])) {
                    // A segment only touching the outline at a point inside the region does not cross out of it:
                    // what decides is whether it reaches outside, so test its two halves round the meeting.
                    if (inside(a) && inside(b) && inside(ON_2dPoint(0.5 * (a.x + b.x), 0.5 * (a.y + b.y)))) continue;
                    return true;
                }
        return false;
    };
    return pickInRegion(doc, project, inside, crosses, crossing, skip);
}

std::vector<ObjectId> pickInCircle(const Document& doc, const Projector& project, const ON_2dPoint& center, double radius,
                                   bool crossing)
{
    if (!(radius > 0)) return {};
    auto inside = [&](const ON_2dPoint& s) { return s.DistanceTo(center) <= radius; };
    // A segment crosses the circle when it comes within the radius while one of its ends lies outside.
    auto crosses = [&](const ON_2dPoint& a, const ON_2dPoint& b) {
        return (!inside(a) || !inside(b)) && segmentDistance(center, a, b) <= radius;
    };
    return pickInRegion(doc, project, inside, crosses, crossing);
}

std::vector<ObjectId> pickByFence(const Document& doc, const Projector& project, const std::vector<ON_2dPoint>& fence)
{
    if (fence.size() < 2) return {};
    auto inside = [](const ON_2dPoint&) { return false; };
    auto crosses = [&](const ON_2dPoint& a, const ON_2dPoint& b) {
        for (size_t i = 1; i < fence.size(); ++i)
            if (segmentsMeet(a, b, fence[i - 1], fence[i])) return true;
        return false;
    };
    return pickInRegion(doc, project, inside, crosses, true);
}

std::vector<ObjectId> pickInSphere(const Document& doc, const ON_3dPoint& center, double radius, bool crossing)
{
    std::vector<ObjectId> out;
    if (!(radius > 0)) return out;
    for (const Object& o : doc.objects()) {
        if (!doc.isSelectable(o)) continue;
        std::vector<std::vector<ON_3dPoint>> pieces;
        if (const auto* cloud = ON_PointCloud::Cast(o.geometry.get())) {
            for (int i = 0; i < cloud->m_P.Count(); ++i) pieces.push_back({cloud->m_P[i]});
        } else if (const auto* m = ON_Mesh::Cast(o.geometry.get())) {
            for (const auto& w : *cachedWire(o.geometry)) pieces.push_back(w.pts);
            std::vector<ON_3dPoint> verts;
            for (int i = 0; i < m->VertexCount(); ++i) verts.push_back(m->Vertex(i));
            for (const auto& v : verts) pieces.push_back({v});
        } else {
            pieces = wireframe(*o.geometry);
        }
        bool any = false, all = true, seen = false;
        for (const auto& pts : pieces)
            for (size_t i = 0; i < pts.size(); ++i) {
                seen = true;
                const bool in = pts[i].DistanceTo(center) <= radius;
                any = any || in;
                all = all && in;
                if (i > 0 && !any && segmentDistance3d(center, pts[i - 1], pts[i]) <= radius) any = true;
            }
        if (!seen) continue;
        if (crossing ? any : all) out.push_back(o.id);
    }
    return out;
}

std::vector<ObjectId> pickInPipe(const Document& doc, const ON_Curve& axis, double radius, const std::vector<ObjectId>& skip)
{
    std::vector<ObjectId> out;
    if (!(radius > 0)) return out;
    auto inside = [&](const ON_3dPoint& p) {
        return axis.PointAt(closestParameter(axis, p)).DistanceTo(p) <= radius;
    };
    const ON_BoundingBox reach = [&] {
        ON_BoundingBox b = axis.BoundingBox();
        b.m_min -= ON_3dVector(radius, radius, radius);
        b.m_max += ON_3dVector(radius, radius, radius);
        return b;
    }();
    for (const Object& o : doc.objects()) {
        if (!doc.isSelectable(o) || std::find(skip.begin(), skip.end(), o.id) != skip.end()) continue;
        if (!reach.Includes(o.geometry->BoundingBox())) continue;  // some of it lies outside the pipe's box
        std::vector<std::vector<ON_3dPoint>> pieces;
        if (const auto* cloud = ON_PointCloud::Cast(o.geometry.get())) {
            for (int i = 0; i < cloud->m_P.Count(); ++i) pieces.push_back({cloud->m_P[i]});
        } else if (const auto* m = ON_Mesh::Cast(o.geometry.get())) {
            for (const auto& w : *cachedWire(o.geometry)) pieces.push_back(w.pts);
            for (int i = 0; i < m->VertexCount(); ++i) pieces.push_back({ON_3dPoint(m->Vertex(i))});
        } else {
            pieces = wireframe(*o.geometry);
        }
        bool all = true, seen = false;
        for (const auto& pts : pieces) {
            for (size_t i = 0; i < pts.size() && all; ++i) {
                seen = true;
                all = inside(pts[i]) && (i == 0 || inside(0.5 * (pts[i - 1] + pts[i])));
            }
            if (!all) break;
        }
        if (seen && all) out.push_back(o.id);
    }
    return out;
}

std::vector<ObjectId> curveChain(const Document& doc, ObjectId start, bool tangency, double tolerance)
{
    std::vector<ObjectId> out;
    const Object* first = doc.find(start);
    if (!first || !ON_Curve::Cast(first->geometry.get())) return out;
    if (!(tolerance > 0)) tolerance = 0.001;
    // An end to go on from: where it is and the way the chain leaves there.
    struct End {
        ON_3dPoint at;
        ON_3dVector dir;
    };
    std::set<ObjectId> taken{start};
    out.push_back(start);
    std::vector<End> open;
    auto addEnds = [&](const ON_Curve& c, int skipEnd) {  // skipEnd: 0 start, 1 end, -1 none
        if (skipEnd != 0) open.push_back({c.PointAtStart(), -c.TangentAt(c.Domain().Min())});
        if (skipEnd != 1) open.push_back({c.PointAtEnd(), c.TangentAt(c.Domain().Max())});
    };
    const auto* c0 = ON_Curve::Cast(first->geometry.get());
    if (c0->IsClosed()) return out;
    addEnds(*c0, -1);
    while (!open.empty()) {
        const End e = open.back();
        open.pop_back();
        struct Branch {
            const Object* o;
            int atEnd;              // which of its ends meets: 0 start, 1 end
            double smoothness;      // how straight on it goes: the cosine of the turn
        };
        std::vector<Branch> branches;
        for (const Object& o : doc.objects()) {
            if (taken.count(o.id) || !doc.isSelectable(o)) continue;
            const auto* c = ON_Curve::Cast(o.geometry.get());
            if (!c) continue;
            const bool s = c->PointAtStart().DistanceTo(e.at) <= tolerance;
            const bool f = c->PointAtEnd().DistanceTo(e.at) <= tolerance;
            if (!s && !f) continue;
            const int atEnd = s ? 0 : 1;
            const ON_3dVector into = atEnd == 0 ? c->TangentAt(c->Domain().Min()) : -c->TangentAt(c->Domain().Max());
            branches.push_back({&o, atEnd, e.dir * into});
        }
        if (branches.empty()) continue;
        if (tangency && branches.size() > 1) {
            const auto best = std::max_element(branches.begin(), branches.end(),
                                               [](const Branch& a, const Branch& b) { return a.smoothness < b.smoothness; });
            branches = {*best};
        }
        for (const Branch& b : branches) {
            if (!taken.insert(b.o->id).second) continue;
            out.push_back(b.o->id);
            const auto* c = ON_Curve::Cast(b.o->geometry.get());
            if (!c->IsClosed()) addEnds(*c, b.atEnd);
        }
    }
    return out;
}

}  // namespace dn

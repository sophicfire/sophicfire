// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card SDF-PP: the SDF surface under the cursor. Card SDF-CUE: the schematic frames of a face or part (SdfFaceCue.h).
#include "core/SdfFaceCue.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "core/VoxelField.h"

namespace dn {

namespace {
double xformScaleOf(const ON_Xform& x)
{
    return std::cbrt(std::abs(x.Determinant()));
}
}  // namespace

std::optional<SdfSurfaceHit> sdfSurfaceUnder(const Document& doc, const ON_Line& ray, ObjectId only)
{
    std::optional<SdfSurfaceHit> best;
    ON_3dVector dir = ray.Direction();
    if (!dir.Unitize()) return best;
    for (const Object& ob : doc.objects()) {
        if (only && ob.id != only) continue;
        if (!ob.geometry || !doc.isVisible(ob) || !doc.isSelectable(ob) || !isSdf(*ob.geometry)) continue;
        // Only objects whose box the ray passes through (a quick test before tracing the field).
        ON_BoundingBox bb = ob.geometry->BoundingBox();
        double diag = 1;
        if (bb.IsValid()) {
            diag = std::max(bb.Diagonal().Length(), 1e-9);
            const double grow = 0.02 * diag;
            bb.m_min -= ON_3dVector(grow, grow, grow), bb.m_max += ON_3dVector(grow, grow, grow);
            double t0 = -1e300, t1 = 1e300;
            bool miss = false;
            for (int a = 0; a < 3 && !miss; ++a) {
                if (std::abs(dir[a]) < 1e-15) {
                    miss = ray.from[a] < bb.m_min[a] || ray.from[a] > bb.m_max[a];
                    continue;
                }
                double ta = (bb.m_min[a] - ray.from[a]) / dir[a], tb = (bb.m_max[a] - ray.from[a]) / dir[a];
                if (ta > tb) std::swap(ta, tb);
                t0 = std::max(t0, ta), t1 = std::min(t1, tb);
            }
            if (miss || t0 > t1) continue;
        }
        auto o = sdfOf(*ob.geometry);
        if (!o) continue;
        ON_Line local = ray;
        local.Transform(o->toWorld.Inverse());
        const auto hit = sdfRayHit(o->tree, local);
        if (!hit) continue;
        const ON_3dPoint w = o->toWorld * hit->point;
        const double t = (w - ray.from) * dir;
        if (best && t >= best->t) continue;
        SdfSurfaceHit s;
        s.id = ob.id;
        s.hit = *hit;
        s.at = w;
        s.t = t;
        if (hit->face >= 0) {
            ON_3dVector n = (o->toWorld * sdfToTree(o->tree, hit->part)) * hit->normal;
            if (n.Unitize()) s.normal = n;
        } else {
            // The surface's own normal (from the field), for a cue that sits on it.
            const double e = 1e-4 * diag / std::max(xformScaleOf(o->toWorld), 1e-12);
            ON_3dVector g(sdfDistance(o->tree, hit->point + ON_3dVector(e, 0, 0)) - sdfDistance(o->tree, hit->point - ON_3dVector(e, 0, 0)),
                          sdfDistance(o->tree, hit->point + ON_3dVector(0, e, 0)) - sdfDistance(o->tree, hit->point - ON_3dVector(0, e, 0)),
                          sdfDistance(o->tree, hit->point + ON_3dVector(0, 0, e)) - sdfDistance(o->tree, hit->point - ON_3dVector(0, 0, e)));
            g = o->toWorld * g;
            if (g.Unitize()) s.normal = g;
        }
        s.obj = std::move(*o);
        best = std::move(s);
    }
    return best;
}

// ---------------------------------------------------------------- card SDF-CUE: frames from the primitives

namespace {

constexpr int kCircle = 96;  // segments of a whole circle (3.75 degrees each: smooth at any size on screen)
const double kInvSqrt2 = 1.0 / std::sqrt(2.0);

ON_3dVector unitOr(ON_3dVector v, const ON_3dVector& fallback)
{
    return v.Unitize() ? v : fallback;
}

// A unit vector across `v`.
ON_3dVector across(const ON_3dVector& v)
{
    ON_3dVector a = ON_CrossProduct(v, std::abs(v.z) < 0.9 ? ON_3dVector::ZAxis : ON_3dVector::XAxis);
    return unitOr(a, ON_3dVector::XAxis);
}

// An arc round `c` in the plane of the unit vectors u, v (u at angle 0), from angle a0 to a1, `n` steps.
PreviewPolyline arc(const ON_3dPoint& c, const ON_3dVector& u, const ON_3dVector& v, double r, double a0, double a1, int n)
{
    PreviewPolyline out;
    out.reserve(size_t(n) + 1);
    for (int i = 0; i <= n; ++i) {
        const double a = a0 + (a1 - a0) * i / n;
        out.push_back(c + r * (std::cos(a) * u + std::sin(a) * v));
    }
    return out;
}

PreviewPolyline circle(const ON_3dPoint& c, const ON_3dVector& u, const ON_3dVector& v, double r)
{
    PreviewPolyline out = arc(c, u, v, r, 0, 2 * ON_PI, kCircle);
    out.back() = out.front();  // exactly closed
    return out;
}

// A circle round axis `n` (unit) through `c`.
PreviewPolyline circleAbout(const ON_3dPoint& c, const ON_3dVector& n, double r)
{
    const ON_3dVector u = across(n);
    return circle(c, u, ON_CrossProduct(n, u), r);
}

// A rectangle round `c` in the plane of the unit vectors u, v: half sizes a and b, its corners rounded by `rr`; closed.
PreviewPolyline roundedRect(const ON_3dPoint& c, const ON_3dVector& u, const ON_3dVector& v, double a, double b, double rr)
{
    rr = std::clamp(rr, 0.0, std::min(a, b));
    PreviewPolyline out;
    const double su[4] = {1, -1, -1, 1}, sv[4] = {1, 1, -1, -1};
    for (int k = 0; k < 4; ++k) {
        const ON_3dPoint corner = c + su[k] * (a - rr) * u + sv[k] * (b - rr) * v;
        if (rr <= 1e-12 * std::max(a, b)) {
            out.push_back(corner);
            continue;
        }
        const PreviewPolyline q = arc(corner, u, v, rr, k * ON_PI / 2, (k + 1) * ON_PI / 2, 8);
        out.insert(out.end(), q.begin(), q.end());
    }
    out.push_back(out.front());
    return out;
}

// The twelve edges of a box (each its own line).
void boxEdges(const ON_BoundingBox& b, std::vector<PreviewPolyline>& out)
{
    ON_3dPoint c[8];
    for (int i = 0; i < 8; ++i) c[i] = b.Corner(i & 1, (i >> 1) & 1, (i >> 2) & 1);
    for (int i = 0; i < 8; ++i)
        for (int bit = 1; bit < 8; bit <<= 1)
            if (!(i & bit)) out.push_back({c[i], c[i | bit]});
}

// A closed outline of points (the last not repeated) as a closed polyline at height z.
PreviewPolyline loopAt(const std::vector<ON_2dPoint>& loop, double z)
{
    PreviewPolyline out;
    for (const ON_2dPoint& p : loop) out.emplace_back(p.x, p.y, z);
    if (!out.empty() && out.front().DistanceTo(out.back()) > 0) out.push_back(out.front());
    return out;
}

// The points of a closed outline where it turns by more than `degrees`.
std::vector<size_t> cornersOf(const std::vector<ON_2dPoint>& loop, double degrees)
{
    std::vector<size_t> out;
    size_t n = loop.size();
    if (n > 1 && loop.front().DistanceTo(loop.back()) < 1e-12) --n;
    if (n < 3) return out;
    const double c = std::cos(degrees * ON_PI / 180);
    for (size_t i = 0; i < n; ++i) {
        ON_2dVector a = loop[i] - loop[(i + n - 1) % n], b = loop[(i + 1) % n] - loop[i];
        if (!a.Unitize() || !b.Unitize()) continue;
        if (a * b < c) out.push_back(i);
    }
    return out;
}

// The places (own space -> the tree's) of a node's copies: its and its groups' transforms, with the copies their
// Repeat / RadialRepeat / Mirror make; at most 64.
std::vector<ON_Xform> placesOf(const SdfTree& t, const SdfPath& path)
{
    std::vector<ON_Xform> places{ON_Xform::IdentityTransformation};
    for (size_t depth = 0; depth <= path.size(); ++depth) {
        const SdfNode* n = sdfAt(t, SdfPath(path.begin(), path.begin() + long(depth)));
        if (!n) return {};
        std::vector<ON_Xform> next;
        for (const ON_Xform& p : places)
            for (const ON_Xform& c : sdfFoldCopies(*n)) {
                if (next.size() >= 64) break;
                next.push_back(p * n->xform * c);
            }
        places = std::move(next);
    }
    return places;
}

// The silhouette's way across a round part's axis (z), seen along `view` (own space); unset when it looks along the
// axis.
std::optional<ON_3dVector> sideAcross(const ON_3dVector& view)
{
    ON_3dVector s = ON_CrossProduct(ON_3dVector::ZAxis, view);
    if (!s.Unitize() || std::abs(view.z) > 0.999) return std::nullopt;
    return s;
}

// A round part's side between radius r0 at z0 and r1 at z1: its two silhouette lines, and the area between them.
void sideLines(double r0, double z0, double r1, double z1, const ON_3dVector& view, SdfFrame& f, bool fill)
{
    const auto s = sideAcross(view);
    if (!s) return;
    const ON_3dPoint a0 = ON_3dPoint(0, 0, z0) + r0 * *s, a1 = ON_3dPoint(0, 0, z1) + r1 * *s;
    const ON_3dPoint b0 = ON_3dPoint(0, 0, z0) - r0 * *s, b1 = ON_3dPoint(0, 0, z1) - r1 * *s;
    f.lines.push_back({a0, a1});
    f.lines.push_back({b0, b1});
    if (fill) f.fill.push_back({a0, a1, b1, b0, a0});
}

PreviewPolyline square(const ON_3dPoint& c, double half)
{
    return roundedRect(c, ON_3dVector::XAxis, ON_3dVector::YAxis, half, half, 0);
}

// A plane's square round `near` (own space): on the plane (z 0), `half` each way.
PreviewPolyline planeSquare(const ON_3dPoint& near, double half)
{
    const ON_3dPoint c = near.IsValid() ? ON_3dPoint(near.x, near.y, 0) : ON_3dPoint::Origin;
    return square(c, half);
}

struct Ctx {
    ON_3dVector view;  // towards the viewer, own space (unit)
    ON_3dPoint near;   // own space (may be unset)
    double planeHalf;  // own space
};

// Face `face` of node `n`, in its own space.
SdfFrame faceOwn(const SdfNode& n, int face, const Ctx& c)
{
    SdfFrame f;
    const ON_3dVector& s = n.size;
    auto both = [&](PreviewPolyline l) {
        f.fill.push_back(l);
        f.lines.push_back(std::move(l));
    };
    switch (n.shape) {
    case SdfShape::Box: {
        if (face < 0 || face > 5) break;
        const double h[3] = {std::abs(s.x) / 2, std::abs(s.y) / 2, std::abs(s.z) / 2};
        const double r = std::clamp(n.rounding, 0.0, std::min({h[0], h[1], h[2]}));
        const double k = r * (1 - kInvSqrt2);  // a rounded edge's middle (45 degrees round it) lies k in from the box
        const int a = face / 2, b = (a + 1) % 3, cc = (a + 2) % 3;
        ON_3dVector ea(0, 0, 0), eb(0, 0, 0), ec(0, 0, 0);
        ea[a] = face % 2 ? -1 : 1, eb[b] = 1, ec[cc] = 1;
        both(roundedRect(ON_3dPoint::Origin + (h[a] - k) * ea, eb, ec, h[b] - k, h[cc] - k, r * kInvSqrt2));
        break;
    }
    case SdfShape::Cylinder:
    case SdfShape::Cone: {
        const double h = std::abs(s.z) / 2;
        double r0 = std::abs(s.x), r1 = n.shape == SdfShape::Cone ? std::abs(s.y) : r0;
        double z0 = -h, z1 = h;
        if (n.shape == SdfShape::Cylinder) {
            const double k = std::clamp(n.rounding, 0.0, std::min(r0, h)) * (1 - kInvSqrt2);
            r0 -= k, r1 -= k, z0 += k, z1 -= k;
        }
        const PreviewPolyline bottom = circle(ON_3dPoint(0, 0, z0), ON_3dVector::XAxis, ON_3dVector::YAxis, r0);
        const PreviewPolyline top = circle(ON_3dPoint(0, 0, z1), ON_3dVector::XAxis, ON_3dVector::YAxis, r1);
        if (face == 5 && r0 > 1e-12) both(bottom);
        else if (face == 4 && r1 > 1e-12) both(top);
        else if (face == 6) {
            if (r0 > 1e-12) f.lines.push_back(bottom);
            if (r1 > 1e-12) f.lines.push_back(top);
            sideLines(r0, z0, r1, z1, c.view, f, true);
        }
        break;
    }
    case SdfShape::Capsule: {
        const double r = std::abs(s.x), half = std::max(std::abs(s.z) / 2 - r, 0.0);
        const auto side = sideAcross(c.view);
        if (face == 4 || face == 5) {
            const double z = face == 4 ? half : -half;
            f.lines.push_back(circle(ON_3dPoint(0, 0, z), ON_3dVector::XAxis, ON_3dVector::YAxis, r));
            if (side) {
                const ON_3dVector up(0, 0, face == 4 ? 1 : -1);
                PreviewPolyline dome = arc(ON_3dPoint(0, 0, z), *side, up, r, 0, ON_PI, kCircle / 2);
                f.lines.push_back(dome);
                dome.push_back(dome.front());
                f.fill.push_back(std::move(dome));
            }
        } else if (face == 6) {
            f.lines.push_back(circle(ON_3dPoint(0, 0, half), ON_3dVector::XAxis, ON_3dVector::YAxis, r));
            f.lines.push_back(circle(ON_3dPoint(0, 0, -half), ON_3dVector::XAxis, ON_3dVector::YAxis, r));
            sideLines(r, -half, r, half, c.view, f, true);
        }
        break;
    }
    case SdfShape::Sphere:
        if (face == 6) both(circleAbout(ON_3dPoint::Origin, c.view, std::abs(s.x)));
        break;
    case SdfShape::Torus: {
        if (face != 6) break;
        const double R = std::abs(s.x), a = std::abs(s.y);
        const PreviewPolyline outer = circle(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::YAxis, R + a);
        f.lines.push_back(outer);
        f.fill.push_back(outer);
        if (R - a > 1e-12) {
            const PreviewPolyline inner = circle(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::YAxis, R - a);
            f.lines.push_back(inner);
            f.fill.push_back(inner);
        }
        f.lines.push_back(circle(ON_3dPoint(0, 0, a), ON_3dVector::XAxis, ON_3dVector::YAxis, R));
        f.lines.push_back(circle(ON_3dPoint(0, 0, -a), ON_3dVector::XAxis, ON_3dVector::YAxis, R));
        break;
    }
    case SdfShape::Extrude: {
        if (face != 4 && face != 5) break;
        const double z = face == 4 ? std::abs(s.z) : 0;
        for (const auto& loop : n.loops)
            if (loop.size() >= 3) both(loopAt(loop, z));
        break;
    }
    case SdfShape::Plane:
        both(planeSquare(c.near, c.planeHalf));
        break;
    default:
        break;
    }
    return f;
}

// Node `n`'s wireframe in its own space (not a group).
SdfFrame partOwn(const SdfNode& n, const Ctx& c)
{
    SdfFrame f;
    const ON_3dVector& s = n.size;
    switch (n.shape) {
    case SdfShape::Box: {
        const double h[3] = {std::abs(s.x) / 2, std::abs(s.y) / 2, std::abs(s.z) / 2};
        if (n.rounding <= 1e-12) {
            boxEdges(ON_BoundingBox(ON_3dPoint(-h[0], -h[1], -h[2]), ON_3dPoint(h[0], h[1], h[2])), f.lines);
        } else {
            for (int face = 0; face < 6; ++face) {
                SdfFrame one = faceOwn(n, face, c);
                f.lines.insert(f.lines.end(), one.lines.begin(), one.lines.end());
            }
        }
        break;
    }
    case SdfShape::Cylinder:
    case SdfShape::Cone:
        f = faceOwn(n, 6, c);
        f.fill.clear();
        break;
    case SdfShape::Capsule: {
        const double r = std::abs(s.x), half = std::max(std::abs(s.z) / 2 - r, 0.0);
        f.lines.push_back(circle(ON_3dPoint(0, 0, half), ON_3dVector::XAxis, ON_3dVector::YAxis, r));
        f.lines.push_back(circle(ON_3dPoint(0, 0, -half), ON_3dVector::XAxis, ON_3dVector::YAxis, r));
        if (const auto side = sideAcross(c.view)) {
            // The outline round it: one side, the top's dome, the other side, the bottom's dome.
            PreviewPolyline out = arc(ON_3dPoint(0, 0, half), *side, ON_3dVector::ZAxis, r, 0, ON_PI, kCircle / 2);
            const PreviewPolyline low = arc(ON_3dPoint(0, 0, -half), *side, ON_3dVector::ZAxis, r, ON_PI, 2 * ON_PI, kCircle / 2);
            out.insert(out.end(), low.begin(), low.end());
            out.push_back(out.front());
            f.lines.push_back(std::move(out));
        }
        break;
    }
    case SdfShape::Sphere: {
        const double r = std::abs(s.x);
        f.lines.push_back(circleAbout(ON_3dPoint::Origin, c.view, r));
        f.lines.push_back(circle(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::YAxis, r));
        break;
    }
    case SdfShape::Torus:
        f = faceOwn(n, 6, c);
        f.fill.clear();
        break;
    case SdfShape::Extrude: {
        const double top = std::abs(s.z);
        size_t uprights = 0;
        for (const auto& loop : n.loops) {
            if (loop.size() < 3) continue;
            f.lines.push_back(loopAt(loop, 0));
            f.lines.push_back(loopAt(loop, top));
            for (size_t i : cornersOf(loop, 25))
                if (uprights++ < 64) f.lines.push_back({ON_3dPoint(loop[i].x, loop[i].y, 0), ON_3dPoint(loop[i].x, loop[i].y, top)});
        }
        break;
    }
    case SdfShape::Revolve: {
        for (int q = 0; q < 4; ++q) {
            const double a = q * ON_PI / 2, ca = std::cos(a), sa = std::sin(a);
            for (const auto& loop : n.loops) {
                if (loop.size() < 3) continue;
                PreviewPolyline l;
                for (const ON_2dPoint& p : loop) l.emplace_back(p.x * ca, p.x * sa, p.y);
                l.push_back(l.front());
                f.lines.push_back(std::move(l));
            }
        }
        size_t rings = 0;
        for (const auto& loop : n.loops)
            for (size_t i : cornersOf(loop, 25))
                if (loop[i].x > 1e-9 && rings++ < 12)
                    f.lines.push_back(circle(ON_3dPoint(0, 0, loop[i].y), ON_3dVector::XAxis, ON_3dVector::YAxis, loop[i].x));
        break;
    }
    case SdfShape::Field: {
        ON_BoundingBox b;
        if (n.source) b = n.source->BoundingBox();
        if (!b.IsValid() && n.field && n.field->count() > 0)
            b = ON_BoundingBox(n.field->origin, n.field->node(n.field->nx - 1, n.field->ny - 1, n.field->nz - 1));
        if (b.IsValid()) boxEdges(b, f.lines);
        break;
    }
    case SdfShape::Plane:
        f.lines.push_back(planeSquare(c.near, c.planeHalf));
        break;
    default:
        break;
    }
    return f;
}

void transformFrame(SdfFrame& f, const ON_Xform& x)
{
    for (auto* set : {&f.lines, &f.fill})
        for (auto& l : *set)
            for (auto& p : l) p = x * p;
}

Ctx ctxFor(const ON_Xform& place, const ON_3dVector& toViewer, const ON_3dPoint& near, double planeHalfTree)
{
    Ctx c;
    const ON_Xform inv = place.Inverse();
    c.view = unitOr(inv * toViewer, ON_3dVector::ZAxis);
    c.near = near.IsValid() ? inv * near : ON_3dPoint::UnsetPoint;
    c.planeHalf = planeHalfTree / std::max(xformScaleOf(place), 1e-12);
    return c;
}

// Half a plane's square: a sixth of the rest of the shape's size (the tree's space).
double planeHalfFor(const SdfTree& t)
{
    const ON_BoundingBox b = sdfBounds(t);
    return b.IsValid() ? std::max(b.Diagonal().Length() / 6, 1e-6) : 10.0;
}

bool shownPath(const SdfTree& t, const SdfPath& p)
{
    for (size_t i = 0; i <= p.size(); ++i) {
        const SdfNode* n = sdfAt(t, SdfPath(p.begin(), p.begin() + long(i)));
        if (!n || n->hidden) return false;
    }
    return true;
}

}  // namespace

SdfFrame sdfFaceFrame(const SdfTree& t, const SdfPath& part, int face, const ON_3dVector& toViewer, const ON_3dPoint& near)
{
    const SdfNode* n = sdfAt(t, part);
    if (!n || n->isGroup() || part.empty()) return {};
    const std::vector<ON_Xform> places = placesOf(t, part);
    if (places.empty()) return {};
    // The copy nearest the point under the cursor.
    size_t best = 0;
    if (near.IsValid() && places.size() > 1) {
        double d = 1e300;
        for (size_t i = 0; i < places.size(); ++i) {
            const double di = (places[i] * ON_3dPoint::Origin).DistanceTo(near);
            if (di < d) d = di, best = i;
        }
    }
    SdfFrame f = faceOwn(*n, face, ctxFor(places[best], toViewer, near, planeHalfFor(t)));
    transformFrame(f, places[best]);
    return f;
}

SdfFrame sdfPartFrame(const SdfTree& t, const SdfPath& part, const ON_3dVector& toViewer, const ON_3dPoint& near)
{
    const SdfNode* n = sdfAt(t, part);
    if (!n) return {};
    const double planeHalf = planeHalfFor(t);
    if (!n->isGroup()) {
        SdfFrame out;
        for (const ON_Xform& place : placesOf(t, part)) {
            SdfFrame f = partOwn(*n, ctxFor(place, toViewer, near, planeHalf));
            transformFrame(f, place);
            out.lines.insert(out.lines.end(), f.lines.begin(), f.lines.end());
            if (n->shape == SdfShape::Plane) break;  // one square
        }
        return out;
    }
    // A group: the box round its shown parts' wireframes, in the group's own space (it turns with the group).
    const ON_Xform toGroup = sdfToTree(t, part).Inverse();
    ON_BoundingBox box;
    for (const auto& [p, depth] : sdfPaths(t)) {
        if (p.size() <= part.size() || !std::equal(part.begin(), part.end(), p.begin())) continue;
        const SdfNode* k = sdfAt(t, p);
        if (!k || k->isGroup() || k->shape == SdfShape::Plane || !shownPath(t, p)) continue;
        for (const auto& l : sdfPartFrame(t, p, toViewer).lines)
            for (const auto& q : l) box.Set(toGroup * q, true);
    }
    SdfFrame out;
    if (!box.IsValid()) return out;
    boxEdges(box, out.lines);
    transformFrame(out, sdfToTree(t, part));
    return out;
}

namespace {

// A polyline cut so no step is longer than `step`.
PreviewPolyline densified(const PreviewPolyline& l, double step)
{
    PreviewPolyline out;
    if (l.empty()) return out;
    out.reserve(l.size());
    out.push_back(l.front());
    for (size_t i = 1; i < l.size(); ++i) {
        const double len = l[i - 1].DistanceTo(l[i]);
        const int n = std::clamp(int(std::ceil(len / step)), 1, 400);
        for (int k = 1; k <= n; ++k) out.push_back(l[i - 1] + (l[i] - l[i - 1]) * (double(k) / n));
    }
    return out;
}

}  // namespace

SdfCue sdfCueOf(const SdfObject& o, const SdfFrame& frame, const ON_3dVector& toViewer)
{
    SdfCue cue;
    if (frame.empty()) return cue;
    const ON_BoundingBox b = sdfBounds(o.tree);
    double step = 1;
    if (b.IsValid()) step = std::max(b.Diagonal().Length() / 90, 1e-9);
    std::vector<PreviewPolyline> lines;
    lines.reserve(frame.lines.size());
    std::vector<ON_3dPoint> pts;
    for (const auto& l : frame.lines) {
        lines.push_back(densified(l, step));
        pts.insert(pts.end(), lines.back().begin(), lines.back().end());
    }
    ON_3dVector view = toViewer;
    std::vector<char> seen(pts.size(), 1);
    if (view.Unitize()) seen = sdfSeenFrom(o.tree, pts, o.toWorld.Inverse() * view);
    size_t k = 0;
    for (const auto& l : lines) {
        // Runs of seen and hidden points, each ending (and the next starting) half way between the last of one kind and
        // the first of the other, so the frame stays whole.
        PreviewPolyline run;
        bool runSeen = seen[k] != 0;
        for (size_t i = 0; i < l.size(); ++i) {
            const bool s = seen[k + i] != 0;
            const ON_3dPoint p = o.toWorld * l[i];
            if (i > 0 && s != runSeen) {
                const ON_3dPoint mid = o.toWorld * (0.5 * (l[i - 1] + l[i]));
                run.push_back(mid);
                (runSeen ? cue.seen : cue.hidden).push_back(std::move(run));
                run = {mid};
                runSeen = s;
            }
            run.push_back(p);
        }
        if (run.size() > 1) (runSeen ? cue.seen : cue.hidden).push_back(std::move(run));
        k += l.size();
    }
    for (const auto& l : frame.fill) {
        PreviewPolyline w;
        w.reserve(l.size());
        for (const auto& p : l) w.push_back(o.toWorld * p);
        cue.fill.push_back(std::move(w));
    }
    return cue;
}

SdfCue movedCue(const SdfCue& cue, const ON_Xform& x)
{
    SdfCue out = cue;
    for (auto* set : {&out.seen, &out.hidden, &out.fill})
        for (auto& l : *set)
            for (auto& p : l) p = x * p;
    return out;
}

const SdfCue& SdfCueCache::get(const Document& doc, ObjectId id, const SdfObject& o, const SdfPath& part, int face,
                               const ON_3dPoint& at, const ON_3dVector& toViewer) const
{
    const Object* ob = doc.find(id);
    const std::shared_ptr<const ON_Geometry> geometry = ob ? ob->geometry : nullptr;
    ON_3dVector view = toViewer;
    if (!view.Unitize()) view = ON_3dVector::ZAxis;
    const double turn = std::cos(2.0 * ON_PI / 180.0);
    for (size_t i = m_entries.size(); i-- > 0;) {
        const Entry& e = m_entries[i];
        const bool same = geometry && !e.geometry.expired() && !e.geometry.owner_before(geometry) && !geometry.owner_before(e.geometry);
        if (e.id != id || !same || e.face != face || e.part != part || e.toViewer * view < turn) continue;
        if (e.nearMatters && (!at.IsValid() || !e.near.IsValid() || at.DistanceTo(e.near) > e.nearTol)) continue;
        if (i + 1 != m_entries.size()) {
            Entry keep = std::move(m_entries[i]);
            m_entries.erase(m_entries.begin() + long(i));
            m_entries.push_back(std::move(keep));
        }
        return m_entries.back().cue;
    }
    Entry e;
    e.id = id, e.geometry = geometry, e.part = part, e.face = face, e.toViewer = view, e.near = at;
    const ON_Xform toTree = o.toWorld.Inverse();
    const ON_3dVector viewTree = toTree * view;
    const ON_3dPoint nearTree = at.IsValid() ? toTree * at : ON_3dPoint::UnsetPoint;
    if (const SdfNode* n = sdfAt(o.tree, part)) {
        e.nearMatters = n->shape == SdfShape::Plane || (face != -2 && placesOf(o.tree, part).size() > 1);
        const ON_BoundingBox b = sdfBounds(o.tree);
        e.nearTol = (b.IsValid() ? b.Diagonal().Length() : 1.0) * xformScaleOf(o.toWorld) * 0.01;
    }
    const SdfFrame frame = face == -2 ? sdfPartFrame(o.tree, part, viewTree, nearTree) : sdfFaceFrame(o.tree, part, face, viewTree, nearTree);
    e.cue = sdfCueOf(o, frame, view);
    ++m_built;
    m_entries.push_back(std::move(e));
    if (m_entries.size() > 6) m_entries.erase(m_entries.begin());
    return m_entries.back().cue;
}

SdfCue SdfCueCache::face(const Document& doc, ObjectId id, const SdfObject& o, const SdfPath& part, int face,
                                const ON_3dPoint& at, const ON_3dVector& toViewer) const
{
    return get(doc, id, o, part, std::max(face, -1), at, toViewer);
}

SdfCue SdfCueCache::part(const Document& doc, ObjectId id, const SdfObject& o, const SdfPath& part, const ON_3dPoint& at,
                                const ON_3dVector& toViewer) const
{
    return get(doc, id, o, part, -2, at, toViewer);
}

void addSdfCue(Preview& pv, const SdfCue& cue, SdfCueLook look)
{
    if (cue.empty()) return;
    const bool hover = look == SdfCueLook::Hover;
    auto add = [&](const std::vector<PreviewPolyline>& lines, ON_Color color, float width, bool dashed) {
        if (lines.empty()) return;
        PreviewMarks m;
        m.color = color;
        m.width = width;
        m.dashed = dashed;
        for (const auto& l : lines) {
            ON_3dPointArray pts;
            for (const auto& p : l) pts.Append(p);
            m.curves.push_back(std::make_shared<const ON_PolylineCurve>(pts));
        }
        pv.marks.push_back(std::move(m));
    };
    // Hidden first, so the seen line is drawn over it where they meet.
    add(cue.hidden, hover ? ON_Color(125, 170, 240) : ON_Color(150, 180, 225), hover ? 1.2f : 1.0f, true);
    add(cue.seen, hover ? ON_Color(40, 130, 255) : ON_Color(80, 140, 220), hover ? 2.0f : 1.3f, false);
    if (hover && !cue.fill.empty()) pv.fills.push_back(cue.fill);
}

}  // namespace dn

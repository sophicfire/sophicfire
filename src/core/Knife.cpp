// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Knife.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <queue>
#include <set>

#include "core/MeshEditing.h"
#include "core/MeshWeld.h"

namespace dn {

namespace {

constexpr double kHuge = std::numeric_limits<double>::max();

int at(const std::vector<int>& F, int k)
{
    const int n = int(F.size());
    return F[size_t(((k % n) + n) % n)];
}
int placeIn(const std::vector<int>& F, int v)
{
    for (size_t i = 0; i < F.size(); ++i)
        if (F[i] == v) return int(i);
    return -1;
}
ON_3dVector unit(ON_3dVector v)
{
    v.Unitize();
    return v;
}

// Newell normal of a loop of points (unit; zero when it has no area).
ON_3dVector loopNormal(const std::vector<ON_3dPoint>& p)
{
    ON_3dVector n(0, 0, 0);
    for (size_t i = 0; i < p.size(); ++i) {
        const ON_3dPoint& a = p[i];
        const ON_3dPoint& b = p[(i + 1) % p.size()];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    n.Unitize();
    return n;
}
std::vector<ON_3dPoint> facePoints(const SubDNet& net, const std::vector<int>& F)
{
    std::vector<ON_3dPoint> p;
    p.reserve(F.size());
    for (int v : F) p.push_back(net.pts[size_t(v)]);
    return p;
}

// The loop laid flat across its normal: two directions.
void flatAxes(const ON_3dVector& n, ON_3dVector& x, ON_3dVector& y)
{
    x.PerpendicularTo(n);
    x.Unitize();
    y = ON_CrossProduct(n, x);
    y.Unitize();
}

// Whether q lies inside the loop, seen along the loop's normal.
bool insideLoop(const std::vector<ON_3dPoint>& p, const ON_3dPoint& q)
{
    const ON_3dVector n = loopNormal(p);
    if (n.IsZero()) return false;
    ON_3dVector X, Y;
    flatAxes(n, X, Y);
    const ON_3dPoint o = p[0];
    const double qx = (q - o) * X, qy = (q - o) * Y;
    bool in = false;
    for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++) {
        const double xi = (p[i] - o) * X, yi = (p[i] - o) * Y, xj = (p[j] - o) * X, yj = (p[j] - o) * Y;
        if ((yi > qy) != (yj > qy) && qx < (xj - xi) * (qy - yi) / (yj - yi) + xi) in = !in;
    }
    return in;
}

// Ray against triangle (Moller-Trumbore); t along the unit direction.
bool rayTriangle(const ON_3dPoint& o, const ON_3dVector& d, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, double& t)
{
    const ON_3dVector e1 = b - a, e2 = c - a;
    const ON_3dVector h = ON_CrossProduct(d, e2);
    const double det = e1 * h;
    if (std::abs(det) < 1e-20) return false;
    const double inv = 1.0 / det;
    const ON_3dVector s = o - a;
    const double u = inv * (s * h);
    if (u < -1e-9 || u > 1 + 1e-9) return false;
    const ON_3dVector q = ON_CrossProduct(s, e1);
    const double v = inv * (d * q);
    if (v < -1e-9 || u + v > 1 + 1e-9) return false;
    t = inv * (e2 * q);
    return t > 0;
}

// The point of triangle abc nearest p.
ON_3dPoint nearestOnTriangle(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c)
{
    const ON_3dVector ab = b - a, ac = c - a, ap = p - a;
    const double d1 = ab * ap, d2 = ac * ap;
    if (d1 <= 0 && d2 <= 0) return a;
    const ON_3dVector bp = p - b;
    const double d3 = ab * bp, d4 = ac * bp;
    if (d3 >= 0 && d4 <= d3) return b;
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + (d1 / (d1 - d3)) * ab;
    const ON_3dVector cp = p - c;
    const double d5 = ab * cp, d6 = ac * cp;
    if (d6 >= 0 && d5 <= d6) return c;
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + (d2 / (d2 - d6)) * ac;
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) return b + ((d4 - d3) / ((d4 - d3) + (d5 - d6))) * (c - b);
    const double den = 1.0 / (va + vb + vc);
    return a + ab * (vb * den) + ac * (vc * den);
}

// The parameter (0..1) of the point of segment a-b nearest p.
double segmentParam(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b)
{
    const ON_3dVector ab = b - a;
    const double l2 = ab * ab;
    if (l2 < 1e-30) return 0;
    return std::clamp(((p - a) * ab) / l2, 0.0, 1.0);
}

// Closest approach of the line o + s d (d unit) and the segment a-b: the segment's parameter and the distance.
double lineToSegment(const ON_3dPoint& o, const ON_3dVector& d, const ON_3dPoint& a, const ON_3dPoint& b, double& t)
{
    const ON_3dVector e = b - a, w = a - o;
    const double ee = e * e, de = d * e;
    const double den = ee - de * de;  // d unit
    if (ee < 1e-30) {
        t = 0;
    } else if (std::abs(den) < 1e-14 * ee) {
        t = 0.5;  // parallel: any; the middle
    } else {
        // minimise |w + t e - s d|: s = d.(w + t e); t = (de (d.w) - e.w) / (ee - de^2)
        t = (de * (d * w) - (e * w)) / den;
    }
    t = std::clamp(t, 0.0, 1.0);
    const ON_3dPoint q = a + t * e;
    const double s = (q - o) * d;
    return q.DistanceTo(o + s * d);
}

double distanceToLine(const ON_3dPoint& p, const ON_3dPoint& o, const ON_3dVector& d)
{
    const double s = (p - o) * d;
    return p.DistanceTo(o + s * d);
}

// The faces a spot lies on.
std::vector<int> facesOfSpot(const SubDNet& net, const KnifeSpot& s)
{
    std::vector<int> out;
    if (s.kind == KnifeSpot::Kind::Face) {
        out.push_back(s.f);
    } else if (s.kind == KnifeSpot::Kind::Edge) {
        for (const auto& [f, i] : net.facesOf(s.a, s.b)) out.push_back(f);
    } else if (s.kind == KnifeSpot::Kind::Vertex) {
        for (size_t f = 0; f < net.faces.size(); ++f)
            if (placeIn(net.faces[f], s.v) >= 0) out.push_back(int(f));
    }
    return out;
}
ON_3dVector spotNormal(const SubDNet& net, const KnifeSpot& s)
{
    ON_3dVector n(0, 0, 0);
    for (int f : facesOfSpot(net, s)) n += net.normal(f);
    n.Unitize();
    return n;
}

}  // namespace

// ---------------------------------------------------------------- views

ON_2dPoint KnifeView::screen(const ON_3dPoint& p) const
{
    const ON_3dVector w = p - eye;
    if (!perspective) return ON_2dPoint(w * right, w * up);
    const double z = std::max(w * forward, 1e-12);
    return ON_2dPoint(focal * (w * right) / z, focal * (w * up) / z);
}

ON_Line KnifeView::rayAt(const ON_2dPoint& s, const ON_Line& like) const
{
    const double len = std::max(like.Length(), 1.0);
    if (!perspective) {
        const double depth = (like.from - eye) * forward;
        const ON_3dPoint from = eye + s.x * right + s.y * up + depth * forward;
        return ON_Line(from, from + len * forward);
    }
    const ON_3dVector dir = unit(forward + (s.x / focal) * right + (s.y / focal) * up);
    return ON_Line(eye, eye + len * dir);
}

ON_3dVector KnifeView::lookAt(const ON_3dPoint& p) const
{
    if (!perspective) return forward;
    ON_3dVector d = p - eye;
    return d.Unitize() ? d : forward;
}

KnifeView KnifeView::transformed(const ON_Xform& x) const
{
    KnifeView v = *this;
    v.eye = x * eye;
    v.right = unit(x * right);
    v.up = unit(x * up);
    v.forward = unit(x * forward);
    return v;
}

KnifeView knifeView(const Make2DView& m)
{
    KnifeView v;
    v.set = true;
    v.perspective = m.perspective;
    v.eye = m.eye;
    v.right = unit(m.right);
    v.up = unit(m.up);
    v.forward = unit(m.forward);
    v.focal = m.focal > 0 ? m.focal : 1;
    return v;
}

KnifeView knifeViewAlong(const ON_3dVector& dir)
{
    KnifeView v;
    v.set = true;
    v.forward = unit(dir);
    v.right.PerpendicularTo(v.forward);
    v.right.Unitize();
    v.up = unit(ON_CrossProduct(v.forward, v.right) * -1.0);
    v.eye = ON_3dPoint::Origin;
    return v;
}

double knifeNetSize(const SubDNet& net)
{
    ON_BoundingBox box;
    for (const auto& p : net.pts) box.Set(p, box.IsValid());
    return box.IsValid() ? std::max(box.Diagonal().Length(), 1e-9) : 1.0;
}

// ---------------------------------------------------------------- picking

KnifeSpot knifeSideMiddle(const SubDNet& net, int f, int a, int b)
{
    KnifeSpot s;
    s.kind = KnifeSpot::Kind::Edge;
    s.a = a, s.b = b, s.t = 0.5, s.f = f;
    const ON_3dPoint A = net.pts[size_t(a)], B = net.pts[size_t(b)];
    s.at = 0.5 * (A + B);
    const auto& F = net.faces[size_t(f)];
    const int ia = placeIn(F, a), ib = placeIn(F, b);
    if (ia < 0 || ib < 0) return s;
    const int dir = at(F, ia + 1) == b ? 1 : at(F, ia - 1) == b ? -1 : 0;
    if (!dir) return s;
    const auto corners = faceCorners(net, f);
    auto corner = [&](int v) { return std::find(corners.begin(), corners.end(), v) != corners.end(); };
    const int n = int(F.size());
    int k = ia, steps = 0;
    while (!corner(at(F, k)) && steps++ < n) k -= dir;
    const int c0 = at(F, k);
    k = ib, steps = 0;
    while (!corner(at(F, k)) && steps++ < n) k += dir;
    const int c1 = at(F, k);
    if (c0 == a && c1 == b) return s;  // the edge is the whole side
    const ON_3dPoint M = 0.5 * (net.pts[size_t(c0)] + net.pts[size_t(c1)]);
    const double len = A.DistanceTo(B);
    const double near = 1e-6 * std::max(len, net.pts[size_t(c0)].DistanceTo(net.pts[size_t(c1)]));
    // A point of the side already at its middle (put there by an earlier cut): that point.
    for (int v : {a, b})
        if (net.pts[size_t(v)].DistanceTo(M) <= near) {
            s.kind = KnifeSpot::Kind::Vertex;
            s.v = v;
            s.at = net.pts[size_t(v)];
            return s;
        }
    const double t = ((M - A) * (B - A)) / std::max(len * len, 1e-30);
    if (t > 1e-9 && t < 1 - 1e-9 && M.DistanceTo(A + t * (B - A)) <= 1e-3 * len) {
        s.t = t;
        s.at = A + t * (B - A);
    }
    return s;
}

KnifeSpot knifeRayPick(const SubDNet& net, const ON_Line& ray, const std::function<double(const ON_3dPoint&)>& pixel,
                       const KnifePick& how, double* depth)
{
    KnifeSpot s;
    ON_3dVector d = ray.Direction();
    if (!d.Unitize()) return s;
    const ON_3dPoint o = ray.from;
    double best = kHuge;
    int face = -1;
    for (size_t f = 0; f < net.faces.size(); ++f) {
        const auto& F = net.faces[f];
        if (F.size() < 3) continue;
        const ON_3dPoint c = net.center(int(f));
        for (size_t i = 0; i < F.size(); ++i) {
            double t = 0;
            if (rayTriangle(o, d, c, net.pts[size_t(F[i])], net.pts[size_t(at(F, int(i) + 1))], t) && t < best) best = t, face = int(f);
        }
    }
    if (face < 0) return s;
    const ON_3dPoint X = o + best * d;
    if (depth) *depth = best;
    double px = pixel ? pixel(X) : 0;
    if (!(px > 0)) px = 0.002 * knifeNetSize(net);
    const auto& F = net.faces[size_t(face)];
    s.f = face;
    if (how.snapParts) {
        int bestV = -1;
        double dv = how.vertexPx * px;
        for (int v : F) {
            const double dist = distanceToLine(net.pts[size_t(v)], o, d);
            if (dist < dv) dv = dist, bestV = v;
        }
        if (bestV >= 0) {
            s.kind = KnifeSpot::Kind::Vertex;
            s.v = bestV;
            s.at = net.pts[size_t(bestV)];
            return s;
        }
        int ea = -1, eb = -1;
        double de = how.edgePx * px, et = 0;
        for (size_t i = 0; i < F.size(); ++i) {
            const int u = F[i], w = at(F, int(i) + 1);
            double t = 0;
            const double dist = lineToSegment(o, d, net.pts[size_t(u)], net.pts[size_t(w)], t);
            if (dist < de) de = dist, ea = u, eb = w, et = t;
        }
        if (ea >= 0) {
            const ON_3dPoint A = net.pts[size_t(ea)], B = net.pts[size_t(eb)];
            s.kind = KnifeSpot::Kind::Edge;
            s.a = ea, s.b = eb, s.t = et;
            s.at = A + et * (B - A);
            if (how.midpoint) {
                // The middle of the edge, or of the side it lies on (a point already there is used again): the nearer.
                KnifeSpot own = s;
                own.t = 0.5;
                own.at = 0.5 * (A + B);
                const KnifeSpot side = knifeSideMiddle(net, face, ea, eb);
                const KnifeSpot& m = side.at.DistanceTo(s.at) < own.at.DistanceTo(s.at) ? side : own;
                if (m.at.DistanceTo(s.at) <= how.midPx * px) return m;
            }
            // Very near an end: that end.
            if (s.at.DistanceTo(A) <= 1e-9 * knifeNetSize(net)) return knifeLocate(net, A, 1e-9);
            return s;
        }
    }
    s.kind = KnifeSpot::Kind::Face;
    s.at = X;
    return s;
}

KnifeSpot knifeLocate(const SubDNet& net, const ON_3dPoint& p, double tol, double* off)
{
    KnifeSpot s;
    double best = kHuge;
    int face = -1;
    ON_3dPoint X;
    for (size_t f = 0; f < net.faces.size(); ++f) {
        const auto& F = net.faces[f];
        if (F.size() < 3) continue;
        const ON_3dPoint c = net.center(int(f));
        for (size_t i = 0; i < F.size(); ++i) {
            const ON_3dPoint q = nearestOnTriangle(p, c, net.pts[size_t(F[i])], net.pts[size_t(at(F, int(i) + 1))]);
            const double dist = q.DistanceTo(p);
            if (dist < best - 1e-15) best = dist, face = int(f), X = q;
        }
    }
    if (face < 0) return s;
    if (off) *off = best;
    const auto& F = net.faces[size_t(face)];
    s.f = face;
    int bestV = -1;
    double dv = tol;
    for (int v : F) {
        const double dist = net.pts[size_t(v)].DistanceTo(X);
        if (dist <= dv) dv = dist, bestV = v;
    }
    if (bestV >= 0) {
        s.kind = KnifeSpot::Kind::Vertex;
        s.v = bestV;
        s.at = net.pts[size_t(bestV)];
        return s;
    }
    int ea = -1, eb = -1;
    double de = tol, et = 0;
    for (size_t i = 0; i < F.size(); ++i) {
        const int u = F[i], w = at(F, int(i) + 1);
        const double t = segmentParam(X, net.pts[size_t(u)], net.pts[size_t(w)]);
        const double dist = X.DistanceTo(net.pts[size_t(u)] + t * (net.pts[size_t(w)] - net.pts[size_t(u)]));
        if (dist <= de) de = dist, ea = u, eb = w, et = t;
    }
    if (ea >= 0) {
        s.kind = KnifeSpot::Kind::Edge;
        s.a = ea, s.b = eb, s.t = et;
        s.at = net.pts[size_t(ea)] + et * (net.pts[size_t(eb)] - net.pts[size_t(ea)]);
        return s;
    }
    s.kind = KnifeSpot::Kind::Face;
    s.at = X;
    return s;
}

ON_Line knifeAngleRay(const KnifeView& view, const ON_3dPoint& from, const ON_Line& ray, double stepDegrees)
{
    if (!view.set || !(stepDegrees > 0)) return ray;
    const ON_2dPoint s0 = view.screen(from);
    const ON_3dPoint q = ray.ClosestPointTo(from);
    const ON_2dPoint c = view.screen(q);
    const double dx = c.x - s0.x, dy = c.y - s0.y;
    const double len = std::hypot(dx, dy);
    if (len < 1e-12) return ray;
    const double step = stepDegrees * ON_PI / 180.0;
    const double ang = std::atan2(dy, dx);
    const double snapped = std::round(ang / step) * step;
    const double along = len * std::cos(ang - snapped);
    return view.rayAt(ON_2dPoint(s0.x + along * std::cos(snapped), s0.y + along * std::sin(snapped)), ray);
}

// ---------------------------------------------------------------- planning

namespace {

struct Piece {
    int a = -1, b = -1;  // graph nodes
    int face = -1;
    bool along = false;  // runs along an edge already there (nothing to cut)
};

// One piece of the path (from spot S to spot E) as a graph of the plane's pieces across the faces.
struct SegmentGraph {
    std::vector<KnifeNode> nodes;
    std::vector<Piece> pieces;
    std::map<int, int> vertexNode;
    std::map<std::pair<int, int>, int> edgeNode;
    int add(const KnifeNode& n)
    {
        nodes.push_back(n);
        return int(nodes.size()) - 1;
    }
};

KnifeNode spotNode(const KnifeSpot& s, int id)
{
    KnifeNode n;
    n.at = s.at;
    if (s.kind == KnifeSpot::Kind::Vertex) {
        n.kind = KnifeNode::Kind::Vertex;
        n.v = s.v;
    } else if (s.kind == KnifeSpot::Kind::Edge) {
        n.kind = KnifeNode::Kind::Edge;
        n.a = std::min(s.a, s.b);
        n.b = std::max(s.a, s.b);
        n.t = s.a < s.b ? s.t : 1 - s.t;
    } else {
        n.kind = KnifeNode::Kind::Inner;
        n.id = id;
    }
    return n;
}

bool boundaryNode(const KnifeNode& n) { return n.kind != KnifeNode::Kind::Inner; }

// Whether two nodes on face f lie on one side of it (both on one edge, or a corner and an edge from it, or two corners
// next to each other): the piece between them runs along the face's rim.
bool alongRim(const SubDNet& net, int f, const KnifeNode& p, const KnifeNode& q)
{
    const auto& F = net.faces[size_t(f)];
    auto edgesOf = [&](const KnifeNode& n) {
        std::set<int> e;  // face edge i: F[i] to F[i+1]
        if (n.kind == KnifeNode::Kind::Vertex) {
            const int i = placeIn(F, n.v);
            if (i >= 0) e.insert(i), e.insert((i + int(F.size()) - 1) % int(F.size()));
        } else if (n.kind == KnifeNode::Kind::Edge) {
            for (size_t i = 0; i < F.size(); ++i) {
                const int u = F[i], w = at(F, int(i) + 1);
                if (std::min(u, w) == n.a && std::max(u, w) == n.b) e.insert(int(i));
            }
        }
        return e;
    };
    const auto ep = edgesOf(p), eq = edgesOf(q);
    for (int i : ep)
        if (eq.count(i)) return true;
    return false;
}

struct SegmentResult {
    std::vector<KnifeNode> path;  // from S to E
    std::vector<int> faces;       // the face of each step (path[i] to path[i + 1])
    std::vector<bool> along;
    std::vector<KnifeChord> through;
    bool ok = false;
};

SegmentResult planSegment(const SubDNet& net, const KnifeSpot& S, const KnifeSpot& E, int sId, int eId, const KnifeView& view,
                          bool through, double size)
{
    SegmentResult out;
    const ON_3dPoint P = S.at, Q = E.at;
    const ON_3dVector pq = Q - P;
    if (pq.Length() <= 1e-12 * size) {
        out.ok = true;  // the same place: nothing between
        out.path = {spotNode(S, sId)};
        return out;
    }
    const ON_3dVector nS = spotNormal(net, S), nE = spotNormal(net, E);
    ON_3dVector D;
    if (view.set) D = view.lookAt(0.5 * (P + Q));
    else {
        D = -(nS + nE);
        if (D.Length() < 1e-6) D = -nS;
        D.Unitize();
    }
    ON_3dVector N = ON_CrossProduct(pq, D);
    if (!N.Unitize()) {
        N = ON_CrossProduct(pq, nS.IsZero() ? ON_3dVector::ZAxis : nS);
        if (!N.Unitize()) N.PerpendicularTo(pq), N.Unitize();
        D = unit(ON_CrossProduct(N, pq));
    }
    const double eps = 1e-9 * size;
    std::vector<double> dist(net.pts.size());
    for (size_t i = 0; i < net.pts.size(); ++i) dist[i] = N * (net.pts[i] - P);
    auto onPlane = [&](int v) { return std::abs(dist[size_t(v)]) <= eps; };

    SegmentGraph g;
    const int sNode = g.add(spotNode(S, sId));
    const int eNode = g.add(spotNode(E, eId));
    if (S.kind == KnifeSpot::Kind::Vertex) g.vertexNode[S.v] = sNode;
    if (E.kind == KnifeSpot::Kind::Vertex && !g.vertexNode.count(E.v)) g.vertexNode[E.v] = eNode;
    if (S.kind == KnifeSpot::Kind::Edge) g.edgeNode[SubDNet::key(S.a, S.b)] = sNode;
    if (E.kind == KnifeSpot::Kind::Edge && !g.edgeNode.count(SubDNet::key(E.a, E.b))) g.edgeNode[SubDNet::key(E.a, E.b)] = eNode;
    auto vertexNode = [&](int v) {
        const auto it = g.vertexNode.find(v);
        if (it != g.vertexNode.end()) return it->second;
        KnifeNode n;
        n.kind = KnifeNode::Kind::Vertex;
        n.v = v;
        n.at = net.pts[size_t(v)];
        return g.vertexNode[v] = g.add(n);
    };
    auto edgeNode = [&](int u, int w) {
        const auto k = SubDNet::key(u, w);
        const auto it = g.edgeNode.find(k);
        if (it != g.edgeNode.end()) return it->second;
        KnifeNode n;
        n.kind = KnifeNode::Kind::Edge;
        n.a = k.first, n.b = k.second;
        const double da = dist[size_t(n.a)], db = dist[size_t(n.b)];
        n.t = std::clamp(da / (da - db), 0.0, 1.0);
        n.at = net.pts[size_t(n.a)] + n.t * (net.pts[size_t(n.b)] - net.pts[size_t(n.a)]);
        return g.edgeNode[k] = g.add(n);
    };
    const auto forcedS = S.kind == KnifeSpot::Kind::Edge ? SubDNet::key(S.a, S.b) : std::make_pair(-1, -1);
    const auto forcedE = E.kind == KnifeSpot::Kind::Edge ? SubDNet::key(E.a, E.b) : std::make_pair(-1, -1);

    for (size_t f = 0; f < net.faces.size(); ++f) {
        const auto& F = net.faces[f];
        const int n = int(F.size());
        if (n < 3) continue;
        bool pos = false, neg = false, on = false;
        for (int v : F) {
            if (onPlane(v)) on = true;
            else if (dist[size_t(v)] > 0) pos = true;
            else neg = true;
        }
        bool hasForced = false;
        for (int i = 0; i < n; ++i) {
            const auto k = SubDNet::key(F[size_t(i)], at(F, i + 1));
            if (k == forcedS || k == forcedE) hasForced = true;
        }
        if (!(pos && neg) && !on && !hasForced) continue;
        std::vector<int> ids;
        std::vector<bool> touching;
        for (int i = 0; i < n; ++i) {
            const int u = F[size_t(i)], w = at(F, i + 1);
            if (onPlane(u)) {
                const double dp = dist[size_t(at(F, i - 1))], dn = dist[size_t(w)];
                ids.push_back(vertexNode(u));
                touching.push_back(!onPlane(at(F, i - 1)) && !onPlane(w) && dp * dn > 0);
            }
            const auto k = SubDNet::key(u, w);
            if (k == forcedS) {
                ids.push_back(sNode), touching.push_back(false);
            } else if (k == forcedE) {
                ids.push_back(eNode), touching.push_back(false);
            } else if (!onPlane(u) && !onPlane(w) && dist[size_t(u)] * dist[size_t(w)] < 0) {
                ids.push_back(edgeNode(u, w)), touching.push_back(false);
            }
        }
        // The same node twice in a row (a forced spot at an edge's end): once.
        std::vector<int> uniq;
        std::vector<bool> utouch;
        for (size_t i = 0; i < ids.size(); ++i)
            if (std::find(uniq.begin(), uniq.end(), ids[i]) == uniq.end()) uniq.push_back(ids[i]), utouch.push_back(touching[i]);
        if (uniq.size() > 2 && uniq.size() % 2) {
            std::vector<int> keep;
            for (size_t i = 0; i < uniq.size(); ++i)
                if (!utouch[i]) keep.push_back(uniq[i]);
            uniq = keep;
        }
        if (uniq.size() < 2) continue;
        const ON_3dVector L = ON_CrossProduct(N, net.normal(int(f)));
        std::sort(uniq.begin(), uniq.end(), [&](int x, int y) { return (g.nodes[size_t(x)].at - P) * L < (g.nodes[size_t(y)].at - P) * L; });
        for (size_t k = 0; k + 1 < uniq.size(); k += 2) {
            Piece pc;
            pc.a = uniq[k], pc.b = uniq[k + 1], pc.face = int(f);
            pc.along = alongRim(net, int(f), g.nodes[size_t(pc.a)], g.nodes[size_t(pc.b)]);
            g.pieces.push_back(pc);
        }
    }
    // A spot inside a face: on the piece of that face passing nearest it.
    auto placeInside = [&](const KnifeSpot& spot, int node) {
        if (spot.kind != KnifeSpot::Kind::Face) return;
        int bestPiece = -1;
        double bestD = kHuge;
        for (size_t i = 0; i < g.pieces.size(); ++i) {
            const Piece& pc = g.pieces[i];
            if (pc.face != spot.f || pc.a == node || pc.b == node) continue;
            const ON_3dPoint A = g.nodes[size_t(pc.a)].at, B = g.nodes[size_t(pc.b)].at;
            const double t = segmentParam(spot.at, A, B);
            const double dd = spot.at.DistanceTo(A + t * (B - A));
            if (dd < bestD) bestD = dd, bestPiece = int(i);
        }
        if (bestPiece < 0) return;
        Piece second = g.pieces[size_t(bestPiece)];
        g.pieces[size_t(bestPiece)].b = node;
        second.a = node;
        g.pieces.push_back(second);
    };
    placeInside(S, sNode);
    placeInside(E, eNode);
    // Both on one face: straight across it (when that stays inside the face).
    {
        const auto fs = facesOfSpot(net, S), fe = facesOfSpot(net, E);
        for (int f : fs) {
            if (std::find(fe.begin(), fe.end(), f) == fe.end()) continue;
            Piece pc;
            pc.a = sNode, pc.b = eNode, pc.face = f;
            pc.along = alongRim(net, f, g.nodes[size_t(sNode)], g.nodes[size_t(eNode)]);
            if (!pc.along && !insideLoop(facePoints(net, net.faces[size_t(f)]), 0.5 * (P + Q))) continue;
            g.pieces.push_back(pc);
        }
    }
    // The way along the pieces from S to E: shortest, faces turned away from the viewer costing more.
    std::vector<std::vector<std::pair<int, int>>> adj(g.nodes.size());  // (other node, piece)
    for (size_t i = 0; i < g.pieces.size(); ++i) {
        adj[size_t(g.pieces[i].a)].push_back({g.pieces[i].b, int(i)});
        adj[size_t(g.pieces[i].b)].push_back({g.pieces[i].a, int(i)});
    }
    std::vector<double> cost(g.nodes.size(), kHuge);
    std::vector<int> via(g.nodes.size(), -1);
    using Item = std::pair<double, int>;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
    cost[size_t(sNode)] = 0;
    open.push({0, sNode});
    while (!open.empty()) {
        const auto [c, x] = open.top();
        open.pop();
        if (c > cost[size_t(x)]) continue;
        if (x == eNode) break;
        for (const auto& [y, pi] : adj[size_t(x)]) {
            const Piece& pc = g.pieces[size_t(pi)];
            const ON_3dPoint A = g.nodes[size_t(x)].at, B = g.nodes[size_t(y)].at;
            const ON_3dVector look = view.set ? view.lookAt(0.5 * (A + B)) : D;
            const bool away = net.normal(pc.face) * look > 1e-9;
            const double w = A.DistanceTo(B) * (away ? 4.0 : 1.0) + 1e-12;
            if (c + w < cost[size_t(y)]) {
                cost[size_t(y)] = c + w;
                via[size_t(y)] = pi;
                open.push({c + w, y});
            }
        }
    }
    if (cost[size_t(eNode)] == kHuge) return out;
    std::vector<int> nodesBack{eNode}, piecesBack;
    for (int x = eNode; x != sNode;) {
        const Piece& pc = g.pieces[size_t(via[size_t(x)])];
        piecesBack.push_back(via[size_t(x)]);
        x = pc.a == x ? pc.b : pc.a;
        nodesBack.push_back(x);
    }
    std::reverse(nodesBack.begin(), nodesBack.end());
    std::reverse(piecesBack.begin(), piecesBack.end());
    std::set<int> used(piecesBack.begin(), piecesBack.end());
    for (int x : nodesBack) out.path.push_back(g.nodes[size_t(x)]);
    for (int pi : piecesBack) {
        out.faces.push_back(g.pieces[size_t(pi)].face);
        out.along.push_back(g.pieces[size_t(pi)].along);
    }
    out.ok = true;
    if (!through) return out;

    // Through: every other piece of the plane between the two sight lines (through S and through E).
    std::function<double(const ON_3dPoint&)> u;
    if (view.set) {
        const ON_2dPoint s0 = view.screen(P), s1 = view.screen(Q);
        const double l2 = (s1.x - s0.x) * (s1.x - s0.x) + (s1.y - s0.y) * (s1.y - s0.y);
        u = [=](const ON_3dPoint& X) {
            const ON_2dPoint s = view.screen(X);
            return l2 > 1e-30 ? ((s.x - s0.x) * (s1.x - s0.x) + (s.y - s0.y) * (s1.y - s0.y)) / l2 : 0.0;
        };
    } else {
        const ON_3dVector w = pq - (pq * D) * D;
        const double ww = w * w;
        u = [=](const ON_3dPoint& X) { return ww > 1e-30 ? ((X - P) * w) / ww : 0.0; };
    }
    const double eu = 1e-6;
    std::set<int> usedNodes(nodesBack.begin(), nodesBack.end());
    std::vector<int> edgeOn;  // pieces lying on a sight line: kept only when they join cut pieces (a ring round the object)
    for (size_t i = 0; i < g.pieces.size(); ++i) {
        const Piece& pc = g.pieces[i];
        if (used.count(int(i)) || pc.along) continue;
        const KnifeNode &A = g.nodes[size_t(pc.a)], &B = g.nodes[size_t(pc.b)];
        if (!boundaryNode(A) || !boundaryNode(B)) continue;
        const double ua = u(A.at), ub = u(B.at);
        // A piece reaching into the strip is cut whole (from edge to edge of its face): in a perspective view the far
        // side's edges seldom fall exactly between the two sight lines.
        if (std::max(ua, ub) < -eu || std::min(ua, ub) > 1 + eu) continue;
        if ((std::abs(ua) <= eu && std::abs(ub) <= eu) || (std::abs(ua - 1) <= eu && std::abs(ub - 1) <= eu)) {
            edgeOn.push_back(int(i));
            continue;
        }
        out.through.push_back({pc.face, {A, B}});
        usedNodes.insert(pc.a), usedNodes.insert(pc.b);
    }
    for (int i : edgeOn) {
        const Piece& pc = g.pieces[size_t(i)];
        if (usedNodes.count(pc.a) && usedNodes.count(pc.b)) out.through.push_back({pc.face, {g.nodes[size_t(pc.a)], g.nodes[size_t(pc.b)]}});
    }
    return out;
}

}  // namespace

std::vector<std::vector<ON_3dPoint>> KnifePlan::lines() const
{
    std::vector<std::vector<ON_3dPoint>> out;
    for (const auto& c : chords) {
        std::vector<ON_3dPoint> l;
        for (const auto& n : c.nodes) l.push_back(n.at);
        out.push_back(l);
    }
    for (const auto& [f, loop] : holes) {
        std::vector<ON_3dPoint> l;
        for (const auto& n : loop) l.push_back(n.at);
        if (!l.empty()) l.push_back(l.front());
        out.push_back(l);
    }
    return out;
}

std::vector<ON_3dPoint> KnifePlan::dots() const
{
    std::vector<ON_3dPoint> out;
    for (const auto& c : chords)
        for (const auto& n : c.nodes)
            if (n.kind != KnifeNode::Kind::Vertex) out.push_back(n.at);
    for (const auto& [f, loop] : holes)
        for (const auto& n : loop) out.push_back(n.at);
    return out;
}

KnifePlan planKnife(const SubDNet& net, const std::vector<KnifeSpot>& path, bool closed, const KnifeView& view,
                    const KnifeSettings& how)
{
    KnifePlan plan;
    const size_t n = path.size();
    if (n < 2) return plan;
    const double size = knifeNetSize(net);
    // The whole path as nodes, with the face of each step and whether it runs along an edge.
    std::vector<KnifeNode> nodes;
    std::vector<int> faces;
    std::vector<bool> along;
    const size_t segments = closed && n >= 3 ? n : n - 1;
    for (size_t k = 0; k < segments; ++k) {
        const size_t j = (k + 1) % n;
        SegmentResult r = planSegment(net, path[k], path[j], int(k), int(j), view, how.through, size);
        if (!r.ok || r.path.empty()) {
            ++plan.blocked;
            if (nodes.empty()) nodes.push_back(spotNode(path[k], int(k)));
            // Broken here: what came before stays a path of its own, the next piece starts again.
            nodes.push_back(spotNode(path[j], int(j)));
            faces.push_back(-1);
            along.push_back(true);
            continue;
        }
        if (nodes.empty()) nodes.push_back(r.path.front());
        for (size_t i = 1; i < r.path.size(); ++i) {
            nodes.push_back(r.path[i]);
            faces.push_back(r.faces[i - 1]);
            along.push_back(r.along[i - 1]);
        }
        for (auto& c : r.through) plan.chords.push_back(std::move(c));
    }
    if (nodes.empty()) return plan;
    if (closed && n >= 3) {
        // Start at a node on a face's rim; with none, the loop lies inside one face.
        size_t r = nodes.size();
        for (size_t i = 0; i + 1 < nodes.size(); ++i)
            if (boundaryNode(nodes[i])) {
                r = i;
                break;
            }
        if (r == nodes.size()) {
            std::set<int> fs(faces.begin(), faces.end());
            fs.erase(-1);
            if (fs.size() == 1 && plan.blocked == 0) {
                std::vector<KnifeNode> loop(nodes.begin(), nodes.end() - 1);  // the last is the first again
                if (loop.size() >= 3) plan.holes.push_back({*fs.begin(), loop});
            } else {
                ++plan.dropped;
            }
            return plan;
        }
        // nodes: n0 .. nm with nm == n0; turned to start at r.
        std::vector<KnifeNode> nn;
        std::vector<int> ff;
        std::vector<bool> aa;
        const size_t m = nodes.size() - 1;
        for (size_t i = 0; i <= m; ++i) nn.push_back(nodes[(r + i) % m]);
        for (size_t i = 0; i < m; ++i) ff.push_back(faces[(r + i) % m]), aa.push_back(along[(r + i) % m]);
        nodes = nn, faces = ff, along = aa;
    }
    // Chords: runs of steps in one face, through inner points, from rim to rim.
    const size_t m = faces.size();
    size_t i = 0;
    while (i < m) {
        if (along[i] || faces[i] < 0) {
            ++i;
            continue;
        }
        const int f = faces[i];
        size_t j = i + 1;  // the chord runs nodes[i] .. nodes[j]
        while (j < m && !boundaryNode(nodes[j]) && !along[j] && faces[j] == f) ++j;
        KnifeChord c;
        c.face = f;
        for (size_t k = i; k <= j; ++k) c.nodes.push_back(nodes[k]);
        if (boundaryNode(c.nodes.front()) && boundaryNode(c.nodes.back())) {
            if (!how.keepInner && c.nodes.size() > 2) c.nodes = {c.nodes.front(), c.nodes.back()};
            plan.chords.push_back(std::move(c));
        } else {
            ++plan.dropped;
        }
        i = j;
    }
    if (plan.empty() && plan.why.empty()) {
        if (plan.blocked) plan.why = "No way across the surface between the points.";
        else if (plan.dropped) plan.why = "The cut must reach a face's edge: a path ending inside a face leaves nothing to cut.";
        else plan.why = "The path runs only along edges already there.";
    }
    return plan;
}

// ---------------------------------------------------------------- making the cut

namespace {

// Face f cut along the chord idx (first and last on its rim, the others inside it). The first part stays f; gives
// the other.
int splitAlong(SubDNet& net, int f, const std::vector<int>& idx)
{
    const auto F = net.faces[size_t(f)];
    const int ia = placeIn(F, idx.front()), ib = placeIn(F, idx.back());
    std::vector<int> A, B;
    for (int k = ia;; ++k) {
        A.push_back(at(F, k));
        if (at(F, k) == idx.back()) break;
    }
    for (size_t k = idx.size() - 2; k >= 1; --k) A.push_back(idx[k]);
    for (int k = ib;; ++k) {
        B.push_back(at(F, k));
        if (at(F, k) == idx.front()) break;
    }
    for (size_t k = 1; k + 1 < idx.size(); ++k) B.push_back(idx[k]);
    net.faces[size_t(f)] = A;
    net.faces.push_back(B);
    return int(net.faces.size()) - 1;
}

bool edgeIn(const std::vector<int>& F, int a, int b)
{
    const int i = placeIn(F, a);
    return i >= 0 && (at(F, i + 1) == b || at(F, i - 1) == b);
}

}  // namespace

bool applyKnife(SubDNet& net, const KnifePlan& plan, double tol, KnifeMade& made, std::string& why)
{
    if (plan.empty()) {
        why = plan.why.empty() ? "Nothing to cut." : plan.why;
        return false;
    }
    const SubDNet before = net;
    const size_t oldPoints = net.pts.size();
    // Points on edges: each edge's in order along it; near ones are one, near an end the end itself.
    std::map<std::pair<int, int>, std::vector<double>> onEdge;
    auto collect = [&](const KnifeNode& n) {
        if (n.kind == KnifeNode::Kind::Edge) onEdge[{n.a, n.b}].push_back(n.t);
    };
    for (const auto& c : plan.chords)
        for (const auto& n : c.nodes) collect(n);
    std::map<std::pair<int, int>, std::vector<std::pair<double, int>>> stations;
    for (auto& [e, ts] : onEdge) {
        const auto [a, b] = e;
        const double len = net.pts[size_t(a)].DistanceTo(net.pts[size_t(b)]);
        const double near = len > 0 ? std::max(tol, 1e-3 * len) / len : 1;
        std::sort(ts.begin(), ts.end());
        auto& st = stations[e];
        st.push_back({0.0, a});
        int prev = a;
        double prevT = 0;
        for (double t : ts) {
            if (t <= near || t >= 1 - near) continue;
            if (t - prevT <= near) continue;
            const int p = splitEdge(net, prev, b, (t - prevT) / (1 - prevT));
            st.push_back({t, p});
            prev = p, prevT = t;
        }
        st.push_back({1.0, b});
    }
    auto edgePoint = [&](const KnifeNode& n) {
        const auto& st = stations[{n.a, n.b}];
        int best = n.a;
        double bd = kHuge;
        for (const auto& [t, p] : st)
            if (std::abs(t - n.t) < bd) bd = std::abs(t - n.t), best = p;
        return best;
    };
    std::map<int, int> inner;  // inner point id -> point
    auto innerPoint = [&](const KnifeNode& n) {
        const auto it = inner.find(n.id);
        if (it != inner.end()) return it->second;
        net.pts.push_back(n.at);
        return inner[n.id] = int(net.pts.size()) - 1;
    };
    auto pointOf = [&](const KnifeNode& n) {
        if (n.kind == KnifeNode::Kind::Vertex) return n.v;
        if (n.kind == KnifeNode::Kind::Edge) return edgePoint(n);
        return innerPoint(n);
    };
    // The faces round each point, kept up to date as faces are cut.
    std::vector<std::vector<int>> facesAt(net.pts.size());
    auto note = [&](int f) {
        for (int v : net.faces[size_t(f)]) {
            if (size_t(v) >= facesAt.size()) facesAt.resize(size_t(v) + 1);
            auto& l = facesAt[size_t(v)];
            if (std::find(l.begin(), l.end(), f) == l.end()) l.push_back(f);
        }
    };
    for (size_t f = 0; f < net.faces.size(); ++f) note(int(f));
    std::set<int> touched;
    for (const auto& c : plan.chords) {
        std::vector<int> idx;
        for (const auto& n : c.nodes) {
            const int p = pointOf(n);
            if (idx.empty() || idx.back() != p) idx.push_back(p);
        }
        if (idx.size() < 2 || idx.front() == idx.back()) {
            if (idx.size() >= 2) ++made.skipped;
            continue;
        }
        if (size_t(idx.back()) >= facesAt.size()) facesAt.resize(net.pts.size());
        // The face with both ends on its rim that the chord runs inside.
        int face = -1;
        const ON_3dPoint probe = idx.size() > 2 ? net.pts[size_t(idx[1])] : 0.5 * (net.pts[size_t(idx.front())] + net.pts[size_t(idx.back())]);
        bool alongEdge = false;
        if (size_t(idx.front()) < facesAt.size())
            for (int f : facesAt[size_t(idx.front())]) {
                const auto& F = net.faces[size_t(f)];
                if (placeIn(F, idx.front()) < 0 || placeIn(F, idx.back()) < 0) continue;
                if (idx.size() == 2 && edgeIn(F, idx.front(), idx.back())) {
                    alongEdge = true;
                    break;
                }
                if (!insideLoop(facePoints(net, F), probe)) continue;
                face = f;
                break;
            }
        if (alongEdge) continue;
        if (face < 0) {
            ++made.skipped;
            continue;
        }
        const int other = splitAlong(net, face, idx);
        // The old face's points lose it where it is no longer theirs.
        for (int v : net.faces[size_t(other)]) {
            if (size_t(v) >= facesAt.size()) facesAt.resize(size_t(v) + 1);
            auto& l = facesAt[size_t(v)];
            if (placeIn(net.faces[size_t(face)], v) < 0) l.erase(std::remove(l.begin(), l.end(), face), l.end());
        }
        note(face);
        note(other);
        touched.insert(face), touched.insert(other);
        for (size_t k = 0; k + 1 < idx.size(); ++k) made.edges.push_back(SubDNet::key(idx[k], idx[k + 1]));
    }
    // Loops inside one face: the loop a face of its own, the rest joined to the face's rim by two edges (two faces).
    for (const auto& [planFace, loopNodes] : plan.holes) {
        std::vector<ON_3dPoint> lp;
        for (const auto& n : loopNodes) lp.push_back(n.at);
        ON_3dPoint cen(0, 0, 0);
        for (const auto& p : lp) cen += p;
        cen /= double(lp.size());
        int face = -1;
        double bd = kHuge;
        for (size_t f = 0; f < net.faces.size(); ++f) {
            const auto fp = facePoints(net, net.faces[f]);
            if (!insideLoop(fp, cen)) continue;
            const double d = std::abs((cen - fp[0]) * loopNormal(fp));
            if (d < bd) bd = d, face = int(f);
        }
        if (face < 0) {
            ++made.skipped;
            continue;
        }
        std::vector<int> L;
        for (const auto& n : loopNodes) L.push_back(innerPoint(n));
        const ON_3dVector fn = net.normal(face);
        if (loopNormal(lp) * fn < 0) std::reverse(L.begin(), L.end());
        const auto F = net.faces[size_t(face)];
        const int k = int(L.size()), nf = int(F.size());
        // The nearest pair of a rim point and a loop point, then the loop point across and the rim point most in its way.
        int c0 = 0, l0 = 0;
        double best = kHuge;
        for (int i = 0; i < nf; ++i)
            for (int j = 0; j < k; ++j) {
                const double d = net.pts[size_t(F[size_t(i)])].DistanceTo(net.pts[size_t(L[size_t(j)])]);
                if (d < best) best = d, c0 = i, l0 = j;
            }
        const int l1 = (l0 + k / 2) % k;
        const ON_3dVector toL1 = unit(net.pts[size_t(L[size_t(l1)])] - cen);
        int c1 = -1;
        double bestDot = -kHuge;
        for (int i = 0; i < nf; ++i) {
            if (i == c0) continue;
            const double dd = unit(net.pts[size_t(F[size_t(i)])] - cen) * toL1;
            if (dd > bestDot) bestDot = dd, c1 = i;
        }
        if (c1 < 0 || l1 == l0) {
            ++made.skipped;
            continue;
        }
        std::vector<int> X, Y;
        for (int i = c0;; i = (i + 1) % nf) {
            X.push_back(F[size_t(i)]);
            if (i == c1) break;
        }
        for (int j = l1;; j = (j - 1 + k) % k) {
            X.push_back(L[size_t(j)]);
            if (j == l0) break;
        }
        for (int i = c1;; i = (i + 1) % nf) {
            Y.push_back(F[size_t(i)]);
            if (i == c0) break;
        }
        for (int j = l0;; j = (j - 1 + k) % k) {
            Y.push_back(L[size_t(j)]);
            if (j == l1) break;
        }
        net.faces[size_t(face)] = X;
        net.faces.push_back(Y);
        net.faces.push_back(L);
        touched.insert(face), touched.insert(int(net.faces.size()) - 2), touched.insert(int(net.faces.size()) - 1);
        for (int j = 0; j < k; ++j) made.edges.push_back(SubDNet::key(L[size_t(j)], L[size_t((j + 1) % k)]));
    }
    // Still one sheet: no edge with three faces, no face with fewer than three points.
    for (const auto& F : net.faces)
        if (F.size() < 3) {
            net = before;
            why = "The cut would leave a face with fewer than three points.";
            made = {};
            return false;
        }
    for (const auto& [e, count] : net.edges())
        if (count > 2) {
            net = before;
            why = "The cut would give an edge three faces (pieces of the path cross inside a face).";
            made = {};
            return false;
        }
    for (size_t p = oldPoints; p < net.pts.size(); ++p) made.points.push_back(int(p));
    made.faces.assign(touched.begin(), touched.end());
    if (made.faces.empty()) {
        net = before;
        why = made.skipped ? "The cut found no face to cut (its pieces cross each other or run along edges)." : "Nothing to cut.";
        made = {};
        return false;
    }
    return true;
}

bool knifeCut(SubDNet& net, const std::vector<KnifeSpot>& path, bool closed, const KnifeView& view, const KnifeSettings& how,
              const std::vector<ON_Xform>& copies, KnifeMade& made, std::string& report, std::string& why)
{
    const double size = knifeNetSize(net);
    const double tol = 1e-6 * size;
    KnifePlan plan = planKnife(net, path, closed, view, how);
    if (!applyKnife(net, plan, tol, made, why)) return false;
    int dropped = plan.dropped, blocked = plan.blocked, mirrored = 0;
    for (const ON_Xform& x : copies) {
        std::vector<KnifeSpot> other;
        bool same = true;
        for (const KnifeSpot& s : path) {
            const ON_3dPoint p = x * s.at;
            bool onPath = false;
            for (const KnifeSpot& q : path) onPath = onPath || q.at.DistanceTo(p) <= 1e-6 * size;
            same = same && onPath;
            const KnifeSpot o = knifeLocate(net, p, 1e-6 * size);
            if (o) other.push_back(o);
        }
        if (same || other.size() != path.size()) continue;
        KnifePlan p2 = planKnife(net, other, closed, view.set ? view.transformed(x) : view, how);
        KnifeMade m2;
        std::string w2;
        if (!applyKnife(net, p2, tol, m2, w2)) continue;
        ++mirrored;
        dropped += p2.dropped, blocked += p2.blocked;
        made.points.insert(made.points.end(), m2.points.begin(), m2.points.end());
        made.edges.insert(made.edges.end(), m2.edges.begin(), m2.edges.end());
        made.faces.insert(made.faces.end(), m2.faces.begin(), m2.faces.end());
        made.skipped += m2.skipped;
    }
    std::sort(made.faces.begin(), made.faces.end());
    made.faces.erase(std::unique(made.faces.begin(), made.faces.end()), made.faces.end());
    report = std::to_string(made.points.size()) + (made.points.size() == 1 ? " new point, " : " new points, ") +
             std::to_string(made.edges.size()) + (made.edges.size() == 1 ? " new edge" : " new edges");
    if (mirrored) report += " (the mirror side cut too)";
    report += ".";
    if (dropped) report += " " + std::to_string(dropped) + " end(s) inside a face left out (a cut must reach an edge).";
    if (blocked) report += " " + std::to_string(blocked) + " piece(s) found no way across the surface.";
    if (made.skipped) report += " " + std::to_string(made.skipped) + " piece(s) crossing another cut or running along an edge left out.";
    return true;
}

// ---------------------------------------------------------------- mesh

namespace {

// Triangles of a loop of points (ear cutting, laid flat across its normal).
std::vector<std::array<int, 3>> earTriangles(const SubDNet& net, const std::vector<int>& F)
{
    std::vector<std::array<int, 3>> out;
    const auto p3 = facePoints(net, F);
    const ON_3dVector n = loopNormal(p3);
    if (n.IsZero()) {
        for (size_t i = 1; i + 1 < F.size(); ++i) out.push_back({F[0], F[i], F[i + 1]});
        return out;
    }
    ON_3dVector X, Y;
    flatAxes(n, X, Y);
    std::vector<ON_2dPoint> p;
    for (const auto& q : p3) p.push_back(ON_2dPoint((q - p3[0]) * X, (q - p3[0]) * Y));
    std::vector<int> idx(F.size());
    for (size_t i = 0; i < F.size(); ++i) idx[i] = int(i);
    auto cross = [&](int a, int b, int c) {
        return (p[size_t(b)].x - p[size_t(a)].x) * (p[size_t(c)].y - p[size_t(a)].y) - (p[size_t(b)].y - p[size_t(a)].y) * (p[size_t(c)].x - p[size_t(a)].x);
    };
    auto inside = [&](int q, int a, int b, int c) { return cross(a, b, q) > 0 && cross(b, c, q) > 0 && cross(c, a, q) > 0; };
    int guard = 0;
    while (idx.size() > 3 && guard++ < 10000) {
        bool cut = false;
        const size_t m = idx.size();
        for (size_t i = 0; i < m; ++i) {
            const int a = idx[(i + m - 1) % m], b = idx[i], c = idx[(i + 1) % m];
            if (cross(a, b, c) <= 1e-14) continue;
            bool empty = true;
            for (int q : idx)
                if (q != a && q != b && q != c && inside(q, a, b, c)) {
                    empty = false;
                    break;
                }
            if (!empty) continue;
            out.push_back({F[size_t(a)], F[size_t(b)], F[size_t(c)]});
            idx.erase(idx.begin() + long(i));
            cut = true;
            break;
        }
        if (!cut) break;
    }
    if (idx.size() == 3) {
        out.push_back({F[size_t(idx[0])], F[size_t(idx[1])], F[size_t(idx[2])]});
    } else {
        for (size_t i = 1; i + 1 < idx.size(); ++i) out.push_back({F[size_t(idx[0])], F[size_t(idx[i])], F[size_t(idx[i + 1])]});
    }
    return out;
}

bool convexQuad(const SubDNet& net, const std::vector<int>& F)
{
    const auto p = facePoints(net, F);
    const ON_3dVector n = loopNormal(p);
    if (n.IsZero()) return false;
    for (size_t i = 0; i < 4; ++i) {
        const ON_3dVector c = ON_CrossProduct(p[(i + 1) % 4] - p[i], p[(i + 2) % 4] - p[(i + 1) % 4]);
        if (c * n <= 0) return false;
    }
    return true;
}

}  // namespace

namespace {

// ---- card 75B: a cut mesh's texture coordinates and colours from the mesh it was cut from

// The closest point of triangle abc to p, as barycentric weights (the usual region tests on the triangle's plane).
std::array<double, 3> closestOnTriangle(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c)
{
    const ON_3dVector ab = b - a, ac = c - a, ap = p - a;
    const double d1 = ab * ap, d2 = ac * ap;
    if (d1 <= 0 && d2 <= 0) return {1, 0, 0};
    const ON_3dVector bp = p - b;
    const double d3 = ab * bp, d4 = ac * bp;
    if (d3 >= 0 && d4 <= d3) return {0, 1, 0};
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) {
        const double v = d1 / (d1 - d3);
        return {1 - v, v, 0};
    }
    const ON_3dVector cp = p - c;
    const double d5 = ab * cp, d6 = ac * cp;
    if (d6 >= 0 && d5 <= d6) return {0, 0, 1};
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) {
        const double w = d2 / (d2 - d6);
        return {1 - w, 0, w};
    }
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) {
        const double w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        return {0, 1 - w, w};
    }
    const double den = va + vb + vc;
    if (!(std::fabs(den) > 0)) return {1, 0, 0};
    const double v = vb / den, w = vc / den;
    return {1 - v - w, v, w};
}

// The source mesh's triangles (a quad's two) in a grid of cells, for the nearest one to a point.
struct SourceTris {
    const ON_Mesh& m;
    std::vector<std::array<int, 4>> tris;  // vertex indices a, b, c, and the face
    std::vector<int> firstOfFace;          // per face: its first triangle (a quad's second follows it)
    ON_BoundingBox box;
    double cell = 1;
    int nx = 1, ny = 1, nz = 1;
    std::vector<std::vector<int>> grid;

    explicit SourceTris(const ON_Mesh& mesh) : m(mesh)
    {
        for (int f = 0; f < m.m_F.Count(); ++f) {
            const ON_MeshFace& F = m.m_F[f];
            firstOfFace.push_back(int(tris.size()));
            tris.push_back({F.vi[0], F.vi[1], F.vi[2], f});
            if (F.IsQuad()) tris.push_back({F.vi[0], F.vi[2], F.vi[3], f});
        }
        box = m.BoundingBox();
        const double d = std::max(box.Diagonal().Length(), 1e-12);
        const double n = std::max(1.0, std::cbrt(double(tris.size())));
        cell = d / std::max(4.0, 2 * n);
        const ON_3dVector pad(cell * 0.5, cell * 0.5, cell * 0.5);
        box.m_min = box.m_min - pad;
        box.m_max = box.m_max + pad;
        nx = std::max(1, int(std::ceil((box.m_max.x - box.m_min.x) / cell)));
        ny = std::max(1, int(std::ceil((box.m_max.y - box.m_min.y) / cell)));
        nz = std::max(1, int(std::ceil((box.m_max.z - box.m_min.z) / cell)));
        grid.assign(size_t(nx) * size_t(ny) * size_t(nz), {});
        for (size_t t = 0; t < tris.size(); ++t) {
            ON_BoundingBox tb;
            for (size_t k = 0; k < 3; ++k) tb.Set(ON_3dPoint(m.Vertex(tris[t][k])), true);
            int lo[3], hi[3];
            index(tb.m_min, lo), index(tb.m_max, hi);
            for (int i = lo[0]; i <= hi[0]; ++i)
                for (int j = lo[1]; j <= hi[1]; ++j)
                    for (int k = lo[2]; k <= hi[2]; ++k) grid[at(i, j, k)].push_back(int(t));
        }
    }
    void index(const ON_3dPoint& p, int out[3]) const
    {
        out[0] = std::clamp(int((p.x - box.m_min.x) / cell), 0, nx - 1);
        out[1] = std::clamp(int((p.y - box.m_min.y) / cell), 0, ny - 1);
        out[2] = std::clamp(int((p.z - box.m_min.z) / cell), 0, nz - 1);
    }
    size_t at(int i, int j, int k) const { return (size_t(k) * size_t(ny) + size_t(j)) * size_t(nx) + size_t(i); }
    double distance(int t, const ON_3dPoint& p, std::array<double, 3>* w = nullptr) const
    {
        const auto& T = tris[size_t(t)];
        const ON_3dPoint a = m.Vertex(T[0]), b = m.Vertex(T[1]), c = m.Vertex(T[2]);
        const auto bw = closestOnTriangle(p, a, b, c);
        if (w) *w = bw;
        return p.DistanceTo(ON_3dPoint(bw[0] * a.x + bw[1] * b.x + bw[2] * c.x, bw[0] * a.y + bw[1] * b.y + bw[2] * c.y,
                                       bw[0] * a.z + bw[1] * b.z + bw[2] * c.z));
    }
    // The triangle nearest p: rings of cells outward until one is found that no farther ring can beat.
    int nearest(const ON_3dPoint& p) const
    {
        int c[3];
        index(p, c);
        int best = -1;
        double bestD = std::numeric_limits<double>::infinity();
        const int most = std::max({nx, ny, nz});
        for (int r = 0; r <= most; ++r) {
            for (int i = c[0] - r; i <= c[0] + r; ++i)
                for (int j = c[1] - r; j <= c[1] + r; ++j)
                    for (int k = c[2] - r; k <= c[2] + r; ++k) {
                        if (std::max({std::abs(i - c[0]), std::abs(j - c[1]), std::abs(k - c[2])}) != r) continue;
                        if (i < 0 || j < 0 || k < 0 || i >= nx || j >= ny || k >= nz) continue;
                        for (int t : grid[at(i, j, k)]) {
                            const double d = distance(t, p);
                            if (d < bestD) bestD = d, best = t;
                        }
                    }
            if (best >= 0 && bestD <= r * cell) break;
        }
        return best;
    }
};

struct CornerData {
    ON_2fPoint t{0, 0};
    ON_2dPoint s{0, 0};
    ON_Color c = ON_Color::Black;
};

bool sameData(const CornerData& a, const CornerData& b, bool T, bool S, bool C)
{
    if (T && (std::fabs(a.t.x - b.t.x) > 1e-6f || std::fabs(a.t.y - b.t.y) > 1e-6f)) return false;
    if (S && (std::fabs(a.s.x - b.s.x) > 1e-9 * (1 + std::fabs(a.s.x)) || std::fabs(a.s.y - b.s.y) > 1e-9 * (1 + std::fabs(a.s.y)))) return false;
    if (C && unsigned(a.c) != unsigned(b.c)) return false;
    return true;
}

// `m`'s corners given the texture coordinates, surface parameters and colours of `src` where they lie.
void keepAttributes(const ON_Mesh& src, ON_Mesh& m)
{
    const int sv = src.VertexCount();
    const bool T = sv > 0 && src.m_T.Count() == sv, S = sv > 0 && src.m_S.Count() == sv, C = sv > 0 && src.m_C.Count() == sv;
    if (!(T || S || C) || src.m_F.Count() == 0 || m.m_F.Count() == 0) return;
    const SourceTris tris(src);
    const int nv0 = m.VertexCount();
    const bool N = m.HasVertexNormals();
    // In source face sf: the weights of p on its triangle nearest p, and what they give.
    auto corner = [&](int sf, const ON_3dPoint& p) {
        CornerData out;
        const int first = tris.firstOfFace[size_t(sf)];
        const int count = src.m_F[sf].IsQuad() ? 2 : 1;
        int bestT = -1;
        double bestD = std::numeric_limits<double>::infinity();
        std::array<double, 3> w{1, 0, 0}, bw{1, 0, 0};
        for (int t = first; t < first + count; ++t) {
            const double d = tris.distance(t, p, &w);
            if (d < bestD) bestD = d, bestT = t, bw = w;
        }
        if (bestT < 0) return out;
        const auto& tr = tris.tris[size_t(bestT)];
        double tx = 0, ty = 0, sx = 0, sy = 0, cr = 0, cg = 0, cb = 0, ca = 0;
        for (size_t k = 0; k < 3; ++k) {
            const int v = tr[k];
            const double wk = bw[k];
            if (T) tx += wk * src.m_T[v].x, ty += wk * src.m_T[v].y;
            if (S) sx += wk * src.m_S[v].x, sy += wk * src.m_S[v].y;
            if (C) {
                const ON_Color& c = src.m_C[v];
                cr += wk * c.Red(), cg += wk * c.Green(), cb += wk * c.Blue(), ca += wk * c.Alpha();
            }
        }
        out.t = ON_2fPoint(float(tx), float(ty));
        out.s = ON_2dPoint(sx, sy);
        auto byte = [](double v) { return std::clamp(int(std::lround(v)), 0, 255); };
        out.c = ON_Color(byte(cr), byte(cg), byte(cb), byte(ca));
        return out;
    };
    std::vector<ON_3dPoint> pts;
    for (int v = 0; v < nv0; ++v) pts.push_back(ON_3dPoint(m.Vertex(v)));
    std::vector<CornerData> data(static_cast<size_t>(nv0));
    std::vector<std::vector<int>> copies(static_cast<size_t>(nv0));  // per first vertex: it and the vertices split off it
    // Each face's source face (the one its middle lies on), then its corners; a vertex whose corners differ is split.
    for (int f = 0; f < m.m_F.Count(); ++f) {
        ON_MeshFace& F = m.m_F[f];
        const int n = F.IsQuad() ? 4 : 3;
        ON_3dPoint mid(0, 0, 0);
        for (int k = 0; k < n; ++k) mid = mid + pts[size_t(F.vi[k])];
        mid = mid / double(n);
        const int t = tris.nearest(mid);
        if (t < 0) continue;
        const int sf = tris.tris[size_t(t)][3];
        for (int k = 0; k < n; ++k) {
            const int v = F.vi[k];
            const CornerData d = corner(sf, pts[size_t(v)]);
            if (copies[size_t(v)].empty()) {
                copies[size_t(v)].push_back(v);
                data[size_t(v)] = d;
                continue;
            }
            int use = -1;
            for (int c : copies[size_t(v)])
                if (sameData(data[size_t(c)], d, T, S, C)) {
                    use = c;
                    break;
                }
            if (use < 0) {
                use = m.VertexCount();
                m.SetVertex(use, pts[size_t(v)]);
                if (N && m.m_N.Count() == use) m.m_N.Append(m.m_N[v]);
                data.push_back(d);
                copies[size_t(v)].push_back(use);
            }
            F.vi[k] = use;
        }
        if (n == 3) F.vi[3] = F.vi[2];
    }
    const int nv = m.VertexCount();
    if (T) {
        m.m_T.SetCount(0);
        m.m_T.Reserve(nv);
        for (int v = 0; v < nv; ++v) m.m_T.Append(data[size_t(v)].t);
        m.m_Ttag = src.m_Ttag;
        m.m_packed_tex_domain[0] = src.m_packed_tex_domain[0], m.m_packed_tex_domain[1] = src.m_packed_tex_domain[1];
        m.m_packed_tex_rotate = src.m_packed_tex_rotate;
    }
    if (S) {
        m.m_S.SetCount(0);
        m.m_S.Reserve(nv);
        for (int v = 0; v < nv; ++v) m.m_S.Append(data[size_t(v)].s);
        m.m_srf_domain[0] = src.m_srf_domain[0], m.m_srf_domain[1] = src.m_srf_domain[1];
        m.m_srf_scale[0] = src.m_srf_scale[0], m.m_srf_scale[1] = src.m_srf_scale[1];
    }
    if (C) {
        m.m_C.SetCount(0);
        m.m_C.Reserve(nv);
        for (int v = 0; v < nv; ++v) m.m_C.Append(data[size_t(v)].c);
    }
}

}  // namespace

ON_Mesh knifeMeshOfNet(const SubDNet& net, const ON_Mesh* source)
{
    ON_Mesh m;
    for (size_t i = 0; i < net.pts.size(); ++i) m.SetVertex(int(i), net.pts[i]);
    std::vector<std::vector<unsigned>> ngons;
    for (const auto& F : net.faces) {
        if (F.size() < 3) continue;
        if (F.size() == 3) {
            m.SetTriangle(m.m_F.Count(), F[0], F[1], F[2]);
            continue;
        }
        if (F.size() == 4 && convexQuad(net, F)) {
            m.SetQuad(m.m_F.Count(), F[0], F[1], F[2], F[3]);
            continue;
        }
        std::vector<unsigned> fi;
        for (const auto& t : earTriangles(net, F)) {
            fi.push_back(unsigned(m.m_F.Count()));
            m.SetTriangle(m.m_F.Count(), t[0], t[1], t[2]);
        }
        if (fi.size() > 1) ngons.push_back(fi);
    }
    // Sharp where faces meet at more than 60 degrees (as ExtrudeMesh shows its result), then the n-gons as groups of
    // their triangles (after: unwelding makes new vertices).
    unweldMesh(m, 60, true);
    if (source) keepAttributes(*source, m);
    for (const auto& fi : ngons) m.AddNgon(unsigned(fi.size()), fi.data());
    return m;
}

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/SoftTransform.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <queue>
#include <set>

#include "core/ControlPoints.h"
#include "core/Smooth.h"
#include "core/SubD.h"

namespace dn {

namespace {

SoftTransformState& stateRef()
{
    static SoftTransformState s;
    return s;
}
const SoftTransformState*& overrideRef()
{
    static const SoftTransformState* o = nullptr;
    return o;
}
double& strengthRef()
{
    static double s = 1.0;
    return s;
}

// The lines of an object's control net, as pairs of control point indices (as controlPoints).
std::vector<std::vector<int>> netNeighbours(const ON_Geometry& g, size_t count)
{
    std::vector<std::vector<int>> nb(count);
    if (const auto* s = ON_SubD::Cast(&g)) {
        for (const auto& [a, b] : subdNetEdges(*s))
            if (a >= 0 && b >= 0 && size_t(a) < count && size_t(b) < count) {
                nb[size_t(a)].push_back(b);
                nb[size_t(b)].push_back(a);
            }
        return nb;
    }
    PointNet net;
    if (pointNet(g, net) && net.neighbours.size() == count) return net.neighbours;
    return {};
}

// The faces of an object's control net as triangles (control point indices); a curve's polygon as segments.
void netPieces(const ON_Geometry& g, size_t count, std::vector<std::array<int, 3>>& tris, std::vector<std::pair<int, int>>& segs)
{
    auto ok = [count](int i) { return i >= 0 && size_t(i) < count; };
    auto quad = [&](int a, int b, int c, int d) {
        if (ok(a) && ok(b) && ok(c)) tris.push_back({a, b, c});
        if (ok(a) && ok(c) && ok(d)) tris.push_back({a, c, d});
    };
    if (const auto* s = ON_SubD::Cast(&g)) {
        std::vector<unsigned> ids;
        ON_SubDVertexIterator vit(*s);
        for (const ON_SubDVertex* v = vit.FirstVertex(); v; v = vit.NextVertex()) ids.push_back(v->m_id);
        std::sort(ids.begin(), ids.end());
        auto at = [&](unsigned id) {
            const auto it = std::lower_bound(ids.begin(), ids.end(), id);
            return it != ids.end() && *it == id ? int(it - ids.begin()) : -1;
        };
        ON_SubDFaceIterator fit(*s);
        for (const ON_SubDFace* f = fit.FirstFace(); f; f = fit.NextFace()) {
            const unsigned n = f->EdgeCount();
            if (n < 3) continue;
            const ON_SubDVertex* v0 = f->Vertex(0);
            for (unsigned k = 1; k + 1 < n; ++k) {
                const ON_SubDVertex* v1 = f->Vertex(k);
                const ON_SubDVertex* v2 = f->Vertex(k + 1);
                if (v0 && v1 && v2) {
                    const int a = at(v0->m_id), b = at(v1->m_id), c = at(v2->m_id);
                    if (ok(a) && ok(b) && ok(c)) tris.push_back({a, b, c});
                }
            }
        }
        return;
    }
    if (const auto* m = ON_Mesh::Cast(&g)) {
        const ON_MeshTopology& top = m->Topology();
        auto tv = [&](int vi) { return vi >= 0 && vi < top.m_topv_map.Count() ? top.m_topv_map[vi] : -1; };
        for (int f = 0; f < m->m_F.Count(); ++f) {
            const ON_MeshFace& F = m->m_F[f];
            if (F.IsQuad()) quad(tv(F.vi[0]), tv(F.vi[1]), tv(F.vi[2]), tv(F.vi[3]));
            else if (ok(tv(F.vi[0])) && ok(tv(F.vi[1])) && ok(tv(F.vi[2]))) tris.push_back({tv(F.vi[0]), tv(F.vi[1]), tv(F.vi[2])});
        }
        return;
    }
    int nu = 0, nv = 0;
    std::vector<int> index;
    if (controlPointGrid(g, nu, nv, index)) {
        for (int j = 0; j + 1 < nv; ++j)
            for (int i = 0; i + 1 < nu; ++i)
                quad(index[size_t(i + j * nu)], index[size_t(i + 1 + j * nu)], index[size_t(i + 1 + (j + 1) * nu)],
                     index[size_t(i + (j + 1) * nu)]);
        return;
    }
    if (ON_Curve::Cast(&g)) {
        PointNet net;
        if (!pointNet(g, net)) return;
        for (size_t a = 0; a < net.neighbours.size(); ++a)
            for (int b : net.neighbours[a])
                if (int(a) < b) segs.push_back({int(a), b});
    }
}

ON_3dPoint closestOnSegment(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b)
{
    const ON_3dVector ab = b - a;
    const double l2 = ab * ab;
    if (l2 <= 0) return a;
    return a + std::clamp(((p - a) * ab) / l2, 0.0, 1.0) * ab;
}

// The point of triangle abc nearest p (Ericson, Real-Time Collision Detection, 5.1.5).
ON_3dPoint closestOnTriangle(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c)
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
    const double denom = 1.0 / (va + vb + vc);
    return a + (vb * denom) * ab + (vc * denom) * ac;
}

// Spreads the moves of `groups` (picked points and the transform each group took) to the other points of `g`: each
// follows the group whose share is largest. `pts` already holds the picked points moved.
void spread(const ON_Geometry& g, const std::vector<ON_3dPoint>& before, std::vector<ON_3dPoint>& pts,
            const std::vector<std::pair<std::vector<int>, ON_Xform>>& groups, const SoftTransformState& s, double radius)
{
    if (!(radius > 0)) return;
    std::vector<char> picked(before.size(), 0);
    for (const auto& [idx, xf] : groups)
        for (int i : idx)
            if (i >= 0 && size_t(i) < picked.size()) picked[size_t(i)] = 1;
    std::vector<std::vector<double>> w;
    for (const auto& [idx, xf] : groups) w.push_back(softWeights(g, idx, radius, s.falloff, s.surface));
    for (size_t i = 0; i < before.size(); ++i) {
        if (picked[i]) continue;
        size_t best = 0;
        double bw = 0;
        for (size_t k = 0; k < w.size(); ++k)
            if (i < w[k].size() && w[k][i] > bw) {
                bw = w[k][i];
                best = k;
            }
        if (bw <= 0) continue;
        const ON_3dPoint to = groups[best].second * before[i];
        pts[i] = before[i] + bw * (to - before[i]);
    }
}

}  // namespace

const char* softFalloffName(SoftFalloff f)
{
    switch (f) {
    case SoftFalloff::Linear: return "Linear";
    case SoftFalloff::Sharp: return "Sharp";
    default: return "Smooth";
    }
}

const SoftTransformState& softTransform() { return stateRef(); }

void setSoftTransform(const SoftTransformState& s)
{
    SoftTransformState t = s;
    if (!(t.radius > 0)) t.radius = 0;
    if (t == stateRef()) return;
    stateRef() = t;
    if (softTransformChanged()) softTransformChanged()();
}

std::function<void()>& softTransformChanged()
{
    static std::function<void()> f;
    return f;
}

SoftOverride::SoftOverride(const SoftTransformState& s) : m_before(overrideRef()), m_state(s) { overrideRef() = &m_state; }
SoftOverride::~SoftOverride() { overrideRef() = m_before; }

const SoftTransformState& activeSoftTransform() { return overrideRef() ? *overrideRef() : stateRef(); }

double softFalloffWeight(double distance, double radius, SoftFalloff f)
{
    if (!(radius > 0) || !(distance < radius)) return 0;
    const double t = std::max(0.0, distance / radius);
    switch (f) {
    case SoftFalloff::Linear: return 1 - t;
    case SoftFalloff::Sharp: return (1 - t) * (1 - t) * (1 - t);
    default: {
        const double u = 1 - t * t;
        return u * u;
    }
    }
}

std::vector<double> softWeights(const ON_Geometry& g, const std::vector<int>& picked, double radius, SoftFalloff f,
                                bool surface)
{
    const std::vector<ON_3dPoint> pts = controlPoints(g);
    const size_t n = pts.size();
    std::vector<double> dist(n, std::numeric_limits<double>::infinity());
    std::vector<int> seeds;
    for (int i : picked)
        if (i >= 0 && size_t(i) < n) seeds.push_back(i);
    std::vector<double> w(n, 0.0);
    if (seeds.empty()) return w;
    std::vector<std::vector<int>> nb = surface ? netNeighbours(g, n) : std::vector<std::vector<int>>{};
    if (surface && !nb.empty()) {
        // Along the net's lines: the shortest way from any picked point (Dijkstra), stopping past the radius.
        using Item = std::pair<double, int>;
        std::priority_queue<Item, std::vector<Item>, std::greater<Item>> q;
        for (int i : seeds) {
            dist[size_t(i)] = 0;
            q.push({0, i});
        }
        while (!q.empty()) {
            const auto [d, i] = q.top();
            q.pop();
            if (d > dist[size_t(i)] || d > radius) continue;
            for (int j : nb[size_t(i)]) {
                const double dj = d + pts[size_t(i)].DistanceTo(pts[size_t(j)]);
                if (dj < dist[size_t(j)]) {
                    dist[size_t(j)] = dj;
                    q.push({dj, j});
                }
            }
        }
    } else {
        for (size_t i = 0; i < n; ++i)
            for (int s : seeds) dist[i] = std::min(dist[i], pts[i].DistanceTo(pts[size_t(s)]));
    }
    for (size_t i = 0; i < n; ++i) w[i] = softFalloffWeight(dist[i], radius, f);
    for (int i : seeds) w[size_t(i)] = 1;
    return w;
}

double estimatedSoftRadius(const Document& doc)
{
    ON_BoundingBox box;
    for (const auto& [id, idx] : doc.selectedPoints())
        if (const Object* o = doc.find(id)) box.Union(o->geometry->BoundingBox());
    if (!box.IsValid()) return 0;
    const double d = box.Diagonal().Length();
    return d > 0 ? 0.25 * d : 0;
}

double softRadius(const Document& doc, const SoftTransformState& s)
{
    if (doc.selectedPoints().empty()) return 0;
    return s.radius > 0 ? s.radius : estimatedSoftRadius(doc);
}

std::vector<ON_3dPoint> softMovedPoints(const std::vector<ON_3dPoint>& pts, const std::vector<double>& weights,
                                        const ON_Xform& xf)
{
    std::vector<ON_3dPoint> out = pts;
    for (size_t i = 0; i < pts.size() && i < weights.size(); ++i)
        if (weights[i] > 0) out[i] = pts[i] + weights[i] * (xf * pts[i] - pts[i]);
    return out;
}

std::unique_ptr<ON_Geometry> pointsTransformed(const Document& doc, const ON_Geometry& g, const std::vector<int>& picked,
                                               const ON_Xform& xf)
{
    const SoftTransformState& s = activeSoftTransform();
    if (!s.on) return withPointsTransformed(g, picked, xf, doc.absoluteTolerance());
    const std::vector<ON_3dPoint> before = controlPoints(g);
    std::vector<ON_3dPoint> pts = before;
    for (int i : picked)
        if (i >= 0 && size_t(i) < pts.size()) pts[size_t(i)] = xf * before[size_t(i)];
    spread(g, before, pts, {{picked, xf}}, s, softRadius(doc, s));
    return withControlPoints(g, pts, doc.absoluteTolerance());
}

void softSpreadGroups(const Document& doc, const ON_Geometry& g, const std::vector<ON_3dPoint>& before,
                      std::vector<ON_3dPoint>& pts, const std::vector<std::pair<std::vector<int>, ON_Xform>>& groups)
{
    const SoftTransformState& s = activeSoftTransform();
    if (!s.on) return;
    spread(g, before, pts, groups, s, softRadius(doc, s));
}

SoftInfluence softInfluence(const Document& doc)
{
    SoftInfluence out;
    const SoftTransformState& s = activeSoftTransform();
    if (!s.on) return out;
    out.radius = softRadius(doc, s);
    if (!(out.radius > 0)) return out;
    for (const auto& [id, idx] : doc.selectedPoints()) {
        const Object* o = doc.find(id);
        if (!o) continue;
        const auto pts = controlPoints(*o->geometry);
        const auto w = softWeights(*o->geometry, idx, out.radius, s.falloff, s.surface);
        std::set<int> picked(idx.begin(), idx.end());
        for (int i : idx)
            if (i >= 0 && size_t(i) < pts.size()) out.centres.push_back(pts[size_t(i)]);
        for (size_t i = 0; i < pts.size() && i < w.size(); ++i)
            if (w[i] > 0 && !picked.count(int(i))) out.weighted.push_back({pts[i], w[i]});
    }
    return out;
}

double dragStrength() { return strengthRef(); }

void setDragStrength(double share)
{
    const double s = std::clamp(share, 0.01, 1.0);
    if (s == strengthRef()) return;
    strengthRef() = s;
    if (dragStrengthChanged()) dragStrengthChanged()();
}

std::function<void()>& dragStrengthChanged()
{
    static std::function<void()> f;
    return f;
}

GumballDrag strengthenedDrag(const GumballShape& g, GumballPart part, const GumballDrag& d, double share)
{
    if (!d.ok || share >= 1) return d;
    GumballDrag out = d;
    if (isRotatePart(part) || isScalePart(part)) {
        out.value = isRotatePart(part) ? d.value * share : 1 + (d.value - 1) * share;
        if (const auto xf = gumballTyped(g.frame, part, out.value)) out.xf = *xf;
        return out;
    }
    out.move = share * d.move;
    out.value = d.value * share;
    out.xf = ON_Xform::TranslationTransformation(out.move);
    return out;
}

ON_3dPoint nearestOnControlNet(const ON_Geometry& g, const ON_3dPoint& p)
{
    const std::vector<ON_3dPoint> pts = controlPoints(g);
    std::vector<std::array<int, 3>> tris;
    std::vector<std::pair<int, int>> segs;
    netPieces(g, pts.size(), tris, segs);
    ON_3dPoint best = ON_3dPoint::UnsetPoint;
    double bd = std::numeric_limits<double>::infinity();
    auto take = [&](const ON_3dPoint& q) {
        const double d = q.DistanceTo(p);
        if (d < bd) {
            bd = d;
            best = q;
        }
    };
    for (const auto& t : tris) take(closestOnTriangle(p, pts[size_t(t[0])], pts[size_t(t[1])], pts[size_t(t[2])]));
    for (const auto& [a, b] : segs) take(closestOnSegment(p, pts[size_t(a)], pts[size_t(b)]));
    return best;
}

std::unique_ptr<ON_Geometry> slidPoints(const ON_Geometry& g, const std::vector<int>& picked, const ON_3dVector& move,
                                        double tol)
{
    std::vector<ON_3dPoint> pts = controlPoints(g);
    bool any = false;
    for (int i : picked) {
        if (i < 0 || size_t(i) >= pts.size()) continue;
        const ON_3dPoint to = nearestOnControlNet(g, pts[size_t(i)] + move);
        if (!to.IsValid()) continue;
        pts[size_t(i)] = to;
        any = true;
    }
    if (!any) return nullptr;
    return withControlPoints(g, pts, tol);
}

}  // namespace dn

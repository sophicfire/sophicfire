// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "KnifeSkin.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

#include "core/SubD.h"

namespace dn {

namespace {

constexpr double kFar = 1e300;

// Ray against triangle; the distance along the unit direction.
bool rayHits(const ON_3dPoint& o, const ON_3dVector& d, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, double& t)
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

bool rayMeetsBox(const ON_3dPoint& o, const ON_3dVector& d, const ON_BoundingBox& b, double grow, double farthest)
{
    double t0 = 0, t1 = farthest;
    for (int k = 0; k < 3; ++k) {
        const double lo = b.m_min[k] - grow, hi = b.m_max[k] + grow;
        if (std::abs(d[k]) < 1e-15) {
            if (o[k] < lo || o[k] > hi) return false;
            continue;
        }
        double a = (lo - o[k]) / d[k], c = (hi - o[k]) / d[k];
        if (a > c) std::swap(a, c);
        t0 = std::max(t0, a), t1 = std::min(t1, c);
        if (t0 > t1) return false;
    }
    return true;
}

// The nearest triangle a sight line meets: its distance (kFar: none) and its face.
double nearestHit(const KnifeSkin& k, const ON_3dPoint& o, const ON_3dVector& d, int* face = nullptr)
{
    double best = kFar;
    const double grow = 1e-6 * k.size;
    for (size_t f = 0; f + 1 < k.from.size(); ++f) {
        if (k.from[f] == k.from[f + 1] || !rayMeetsBox(o, d, k.boxes[f], grow, best)) continue;
        for (int i = k.from[f]; i < k.from[f + 1]; ++i) {
            const auto& T = k.triangles[size_t(i)];
            double t = 0;
            if (rayHits(o, d, k.pts[size_t(T[0])], k.pts[size_t(T[1])], k.pts[size_t(T[2])], t) && t < best) {
                best = t;
                if (face) *face = int(f);
            }
        }
    }
    return best;
}

// The place on segment a-b nearest the line o + s d (d unit): its parameter; `z` the distance along the line there.
double lineNearSegment(const ON_3dPoint& o, const ON_3dVector& d, const ON_3dPoint& a, const ON_3dPoint& b, double& t, double& z)
{
    const ON_3dVector e = b - a, w = a - o;
    const double ee = e * e, de = d * e;
    const double den = ee - de * de;
    t = ee < 1e-30 ? 0 : std::abs(den) < 1e-14 * ee ? 0.5 : (de * (d * w) - (e * w)) / den;
    t = std::clamp(t, 0.0, 1.0);
    const ON_3dPoint q = a + t * e;
    z = (q - o) * d;
    return q.DistanceTo(o + z * d);
}

double acrossLine(const ON_3dPoint& p, const ON_3dPoint& q, const ON_3dVector& d)
{
    const ON_3dVector v = q - p;
    return (v - (v * d) * d).Length();
}

// The point of triangle abc nearest p as weights of its corners.
std::array<double, 3> nearestWeights(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c)
{
    const ON_3dVector ab = b - a, ac = c - a, ap = p - a;
    const double d1 = ab * ap, d2 = ac * ap;
    if (d1 <= 0 && d2 <= 0) return {1, 0, 0};
    const ON_3dVector bp = p - b;
    const double d3 = ab * bp, d4 = ac * bp;
    if (d3 >= 0 && d4 <= d3) return {0, 1, 0};
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) {
        const double v = d1 - d3 > 0 ? d1 / (d1 - d3) : 0;
        return {1 - v, v, 0};
    }
    const ON_3dVector cp = p - c;
    const double d5 = ab * cp, d6 = ac * cp;
    if (d6 >= 0 && d5 <= d6) return {0, 0, 1};
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) {
        const double w = d2 - d6 > 0 ? d2 / (d2 - d6) : 0;
        return {1 - w, 0, w};
    }
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0) {
        const double den = (d4 - d3) + (d5 - d6), w = den > 0 ? (d4 - d3) / den : 0;
        return {0, 1 - w, w};
    }
    const double den = va + vb + vc;
    if (!(std::abs(den) > 0)) return {1, 0, 0};
    return {va / den, vb / den, vc / den};
}

// The point of one set of triangle corners nearest p, carried over to the other set.
ON_3dPoint carried(const FaceLimit& f, const std::vector<ON_3dPoint>& on, const std::vector<ON_3dPoint>& to, const ON_3dPoint& p)
{
    double best = kFar;
    ON_3dPoint out = p;
    for (const auto& T : f.triangles) {
        const auto w = nearestWeights(p, on[size_t(T[0])], on[size_t(T[1])], on[size_t(T[2])]);
        ON_3dPoint q(0, 0, 0), r(0, 0, 0);
        for (size_t k = 0; k < 3; ++k) q += w[k] * on[size_t(T[k])], r += w[k] * to[size_t(T[k])];
        const double dist = q.DistanceTo(p);
        if (dist < best) best = dist, out = r;
    }
    return out;
}

KnifeSpot nodeSpot(const SubDNet& net, int v, int face)
{
    KnifeSpot s;
    s.kind = KnifeSpot::Kind::Vertex;
    s.v = v;
    s.f = face;
    s.at = net.pts[size_t(v)];
    return s;
}
KnifeSpot lineSpot(const SubDNet& net, const KnifeSkin::Line& l, double t)
{
    if (t <= 1e-9) return nodeSpot(net, l.a, l.face);
    if (t >= 1 - 1e-9) return nodeSpot(net, l.b, l.face);
    KnifeSpot s;
    s.kind = KnifeSpot::Kind::Edge;
    s.a = l.a, s.b = l.b, s.t = t, s.f = l.face;
    s.at = net.pts[size_t(l.a)] + t * (net.pts[size_t(l.b)] - net.pts[size_t(l.a)]);
    return s;
}

}  // namespace

ON_3dPoint KnifeSkin::Line::at(double t) const
{
    if (pts.empty()) return ON_3dPoint::UnsetPoint;
    if (pts.size() == 1) return pts[0];
    const double u = std::clamp(t, 0.0, 1.0) * double(pts.size() - 1);
    const size_t i = std::min(size_t(u), pts.size() - 2);
    const double f = u - double(i);
    return (1 - f) * pts[i] + f * pts[i + 1];
}

const FaceLimit& KnifeSkin::faceOf(const SubDNet& net, int f) const
{
    const auto it = m_faces.find(f);
    return it != m_faces.end() ? it->second : m_faces[f] = faceLimit(net, f, std::max(levels, 2));
}

ON_3dPoint KnifeSkin::seen(const SubDNet& net, const KnifeSpot& s) const
{
    if (!smooth) return s.at;
    if (s.kind == KnifeSpot::Kind::Vertex && s.v >= 0 && size_t(s.v) < nodes.size()) return nodes[size_t(s.v)];
    if (s.kind == KnifeSpot::Kind::Edge) {
        const auto it = lineOf.find(SubDNet::key(s.a, s.b));
        if (it != lineOf.end()) return lines[size_t(it->second)].at(s.a < s.b ? s.t : 1 - s.t);
    }
    if (s.kind == KnifeSpot::Kind::Face) {
        const FaceLimit& f = faceOf(net, s.f);
        if (!f.triangles.empty()) return carried(f, f.flat, f.smooth, s.at);
    }
    return s.at;
}

ON_3dPoint KnifeSkin::onNet(const SubDNet& net, int f, const ON_3dPoint& p) const
{
    if (!smooth) return p;
    const FaceLimit& l = faceOf(net, f);
    return l.triangles.empty() ? net.center(f) : carried(l, l.smooth, l.flat, p);
}

KnifeSkin knifeSkin(const SubDNet& net, const std::shared_ptr<const ON_Geometry>& geometry, bool smooth)
{
    KnifeSkin k;
    const auto* s = geometry ? ON_SubD::Cast(geometry.get()) : nullptr;
    const auto shown = s && smooth ? cachedSubDShown(geometry) : nullptr;
    k.smooth = shown && shown->mesh.m_F.Count() > 0 && subdDrawnSmooth(*s);
    auto lineFor = [&](int u, int w, int face) -> KnifeSkin::Line& {
        const auto [it, fresh] = k.lineOf.emplace(SubDNet::key(u, w), int(k.lines.size()));
        if (fresh) {
            KnifeSkin::Line l;
            l.a = it->first.first, l.b = it->first.second, l.face = face;
            k.lines.push_back(std::move(l));
        }
        return k.lines[size_t(it->second)];
    };
    for (size_t f = 0; f < net.faces.size(); ++f) {
        const auto& F = net.faces[f];
        for (size_t i = 0; i < F.size(); ++i) lineFor(F[i], F[(i + 1) % F.size()], int(f));
    }
    k.nodes = net.pts;
    for (auto& l : k.lines) l.pts = {net.pts[size_t(l.a)], net.pts[size_t(l.b)]};
    std::vector<std::pair<int, std::array<int, 3>>> tris;  // (face, corners)
    if (k.smooth) {
        const SubDIndex ix = subdIndex(*s);
        std::unordered_map<unsigned, int> faceIx, pointIx;
        for (size_t i = 0; i < ix.faceIds.size(); ++i) faceIx[ix.faceIds[i]] = int(i);
        for (size_t i = 0; i < ix.vertexIds.size(); ++i) pointIx[ix.vertexIds[i]] = int(i);
        std::unordered_map<unsigned, std::pair<int, int>> ends;
        for (const auto& [id, ab] : ix.edges) ends[id] = ab;
        for (const auto& [id, p] : shown->vertices)
            if (const auto it = pointIx.find(id); it != pointIx.end() && size_t(it->second) < k.nodes.size()) k.nodes[size_t(it->second)] = p;
        size_t steps = 1;
        for (size_t w = 0; w < shown->wire.size() && w < shown->wireOwner.size(); ++w) {
            const auto e = ends.find(shown->wireOwner[w]);
            if (e == ends.end() || shown->wire[w].size() < 2) continue;
            const auto it = k.lineOf.find(SubDNet::key(e->second.first, e->second.second));
            if (it == k.lineOf.end()) continue;
            auto& l = k.lines[size_t(it->second)];
            l.pts = shown->wire[w];
            if (e->second.first != l.a) std::reverse(l.pts.begin(), l.pts.end());
            steps = std::max(steps, l.pts.size() - 1);
        }
        while ((size_t(1) << k.levels) < steps) ++k.levels;
        const ON_Mesh& m = shown->mesh;
        k.pts.reserve(size_t(m.m_V.Count()));
        for (int i = 0; i < m.m_V.Count(); ++i) k.pts.push_back(m.Vertex(i));
        for (int i = 0; i < m.m_F.Count() && size_t(i) < shown->faceOwner.size(); ++i) {
            const auto it = faceIx.find(shown->faceOwner[size_t(i)]);
            if (it == faceIx.end()) continue;
            const ON_MeshFace& F = m.m_F[i];
            tris.push_back({it->second, {F.vi[0], F.vi[1], F.vi[2]}});
            if (F.IsQuad()) tris.push_back({it->second, {F.vi[0], F.vi[2], F.vi[3]}});
        }
        std::stable_sort(tris.begin(), tris.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    } else {
        k.pts = net.pts;
        for (size_t f = 0; f < net.faces.size(); ++f) {
            const auto& F = net.faces[f];
            if (F.size() < 3) continue;
            if (F.size() == 3) {
                tris.push_back({int(f), {F[0], F[1], F[2]}});
                continue;
            }
            const int c = int(k.pts.size());  // a fan from its middle
            k.pts.push_back(net.center(int(f)));
            for (size_t i = 0; i < F.size(); ++i) tris.push_back({int(f), {c, F[i], F[(i + 1) % F.size()]}});
        }
    }
    for (auto& l : k.lines) {
        ON_BoundingBox b;
        for (const auto& p : l.pts) b.Set(p, b.IsValid());
        l.middle = b.Center();
        l.radius = 0.5 * b.Diagonal().Length();
    }
    k.from.assign(net.faces.size() + 1, 0);
    k.boxes.assign(net.faces.size(), ON_BoundingBox::EmptyBoundingBox);
    k.triangles.reserve(tris.size());
    for (const auto& [f, T] : tris) {
        ++k.from[size_t(f) + 1];
        k.triangles.push_back(T);
        for (int v : T) k.boxes[size_t(f)].Set(k.pts[size_t(v)], k.boxes[size_t(f)].IsValid());
    }
    for (size_t f = 0; f + 1 < k.from.size(); ++f) k.from[f + 1] += k.from[f];
    for (const auto& b : k.boxes)
        if (b.IsValid()) k.box.Union(b);
    k.size = k.box.IsValid() ? std::max(k.box.Diagonal().Length(), 1e-9) : 1.0;
    return k;
}

KnifeSpot knifeAim(const SubDNet& net, const KnifeSkin& skin, const KnifeView& view, const ON_Line& given,
                   const std::function<double(const ON_3dPoint&)>& pixel, const KnifeAim& how, double* depth, double* gapOut)
{
    if (depth) *depth = kFar;
    if (gapOut) *gapOut = kFar;
    ON_3dVector d = given.Direction();
    if (!d.Unitize() || !skin.box.IsValid()) return {};
    const ON_3dPoint middle = skin.box.Center();
    const bool eye = view.set && view.perspective;  // the sight lines start at the eye
    // A parallel view's sight line starts wherever its viewport's plane lies, often inside the object: from before it.
    auto startOf = [&](const ON_Line& r) {
        if (eye || !view.set) return r.from;
        return r.from + ((middle - r.from) * d - 2 * skin.size) * d;
    };
    const ON_3dPoint o = startOf(given);
    const double shift = (given.from - o) * d;
    int face = -1;
    const double hit = nearestHit(skin, o, d, &face);
    if (depth && hit < kFar) *depth = hit - shift;
    // The size of a pixel at a distance along the sight line: the same everywhere in a parallel view, growing with the
    // distance in a perspective one.
    const double z0 = hit < kFar ? hit : std::max((middle - o) * d, 1e-9);
    double px0 = pixel ? pixel(o + z0 * d) : 0;
    if (!(px0 > 0)) px0 = 0.002 * skin.size;
    auto px = [&](double z) { return eye ? px0 * std::max(z, 1e-9) / z0 : px0; };
    // Whether the surface hides a point.
    auto hidden = [&](const ON_3dPoint& p) {
        ON_3dPoint from = o;
        ON_3dVector dir = d;
        if (eye) {
            dir = p - o;
            if (!dir.Unitize()) return false;
        } else {
            from = p + ((o - p) * d) * d;
        }
        const double z = (p - from) * dir;
        return z <= 0 || nearestHit(skin, from, dir) < z - std::max(px(z), 1e-4 * skin.size);
    };
    struct Place {
        size_t line = 0;
        double t = 0, gap = kFar, z = 0;
    };
    auto order = [](std::vector<Place>& c) {
        std::sort(c.begin(), c.end(), [](const Place& a, const Place& b) {
            if (std::abs(a.gap - b.gap) > 1e-6) return a.gap < b.gap;
            return a.z < b.z;
        });
    };
    auto insideFace = [&](int f, const ON_3dPoint& p) {
        KnifeSpot s;
        s.kind = KnifeSpot::Kind::Face;
        s.f = f;
        s.at = skin.onNet(net, f, p);
        return s;
    };

    // ---- the angle constraint: where the direction's line on screen crosses a structure line, nearest the cursor.
    if (how.angle > 0 && view.set && how.last.IsValid()) {
        const ON_2dPoint s0 = view.screen(how.last);
        const ON_3dPoint under = o + z0 * d;
        const ON_2dPoint c = view.screen(under);
        const double len = std::hypot(c.x - s0.x, c.y - s0.y);
        const double perPx = view.screen(under + px0 * view.right).DistanceTo(c);  // the view's own units to a pixel
        if (len < 1e-12 || !(perPx > 0)) return {};
        const double step = how.angle * ON_PI / 180.0;
        const double turned = std::atan2(c.y - s0.y, c.x - s0.x);
        const double ang = std::round(turned / step) * step;
        const double ux = std::cos(ang), uy = std::sin(ang), along = len * std::cos(turned - ang);
        // Which side of that line a point shows on: linear along any straight piece (also in perspective).
        auto side = [&](const ON_3dPoint& p) {
            const ON_3dVector w = p - view.eye;
            const double z = view.perspective ? w * view.forward : 1.0, m = view.perspective ? view.focal : 1.0;
            return (m * (w * view.up) - s0.y * z) * ux - (m * (w * view.right) - s0.x * z) * uy;
        };
        std::vector<Place> places;
        // The turn to the step moves the crossing the farther the longer the piece is.
        const double limit = how.inFace ? how.linePx : std::max(2 * how.reachPx, 0.4 * along / perPx);
        for (size_t i = 0; i < skin.lines.size(); ++i) {
            const auto& P = skin.lines[i].pts;
            const double n = double(P.size() - 1);
            double g0 = side(P[0]);
            for (size_t j = 0; j + 1 < P.size(); ++j) {
                const double g1 = side(P[j + 1]), ga = g0;
                g0 = g1;
                if ((ga > 0) == (g1 > 0) && ga != 0) continue;
                const double t = ga == g1 ? 0.0 : ga / (ga - g1);
                const ON_3dPoint q = P[j] + t * (P[j + 1] - P[j]);
                if (view.perspective && (q - view.eye) * view.forward <= 0) continue;
                const ON_2dPoint s = view.screen(q);
                const double l = (s.x - s0.x) * ux + (s.y - s0.y) * uy;
                if (l < 3 * perPx) continue;  // the last point itself
                const double gap = std::abs(l - along) / perPx;
                if (gap <= limit) places.push_back({i, (double(j) + t) / n, gap, (q - o) * d});
            }
        }
        order(places);
        for (const Place& p : places)
            if (!hidden(skin.lines[p.line].at(p.t))) {
                if (gapOut) *gapOut = p.gap;
                return lineSpot(net, skin.lines[p.line], p.t);
            }
        if (!how.inFace) return {};
        const ON_Line bent = knifeAngleRay(view, how.last, ON_Line(under - d, under), how.angle);
        ON_3dVector bd = bent.Direction();
        bd.Unitize();
        d = bd;
        const ON_3dPoint bo = startOf(bent);
        int f = -1;
        const double z = nearestHit(skin, bo, bd, &f);
        if (f < 0) return {};
        if (gapOut) *gapOut = 0;
        return insideFace(f, bo + z * bd);
    }

    // ---- the nearest lines, then the nodes
    std::vector<Place> places;
    const double reach = how.inFace || face < 0 ? how.linePx : std::max(how.linePx, how.reachPx);
    auto ofFace = [&](const KnifeSkin::Line& l) {
        if (face < 0) return false;
        const auto& F = net.faces[size_t(face)];
        for (size_t i = 0; i < F.size(); ++i)
            if (SubDNet::key(F[i], F[(i + 1) % F.size()]) == std::make_pair(l.a, l.b)) return true;
        return false;
    };
    for (size_t i = 0; i < skin.lines.size(); ++i) {
        const auto& P = skin.lines[i].pts;
        const double deep = (skin.lines[i].middle - o) * d, r = skin.lines[i].radius;
        if (deep + r <= 0 || (skin.lines[i].middle - (o + deep * d)).Length() > r + reach * px(deep + r)) continue;
        Place best;
        best.line = i;
        for (size_t j = 0; j + 1 < P.size(); ++j) {
            double t = 0, z = 0;
            const double dist = lineNearSegment(o, d, P[j], P[j + 1], t, z);
            if (z <= 0) continue;
            const double gap = dist / px(z);
            if (gap < best.gap) best.gap = gap, best.t = (double(j) + t) / double(P.size() - 1), best.z = z;
        }
        if (best.gap <= how.linePx || (best.gap <= reach && ofFace(skin.lines[i]))) places.push_back(best);
    }
    order(places);
    const Place* onLine = nullptr;
    for (const Place& p : places)
        if (!hidden(skin.lines[p.line].at(p.t))) {
            onLine = &p;
            break;
        }
    // A short line on screen keeps room between its ends and its middle: their magnets shrink with it.
    double shownPx = kFar;
    if (onLine) {
        const auto& P = skin.lines[onLine->line].pts;
        shownPx = 0;
        for (size_t j = 0; j + 1 < P.size(); ++j) shownPx += acrossLine(P[j], P[j + 1], d) / px(onLine->z);
    }
    std::vector<Place> nodes;  // `line`: the node
    for (size_t v = 0; v < skin.nodes.size(); ++v) {
        const double z = (skin.nodes[v] - o) * d;
        if (z <= 0) continue;
        const double gap = skin.nodes[v].DistanceTo(o + z * d) / px(z);
        const bool end = onLine && (skin.lines[onLine->line].a == int(v) || skin.lines[onLine->line].b == int(v));
        if (gap <= (end ? std::min(how.nodePx, 0.3 * shownPx) : how.nodePx)) nodes.push_back({v, 0, gap, z});
    }
    order(nodes);
    for (const Place& n : nodes) {
        // Another line's node only when no line is nearer (a node is the end of the lines nearest to it).
        const bool end = onLine && (skin.lines[onLine->line].a == int(n.line) || skin.lines[onLine->line].b == int(n.line));
        if (onLine && !end && onLine->gap < n.gap) continue;
        if (hidden(skin.nodes[n.line])) continue;
        if (gapOut) *gapOut = n.gap;
        int f = face;
        if (f < 0 || std::find(net.faces[size_t(f)].begin(), net.faces[size_t(f)].end(), int(n.line)) == net.faces[size_t(f)].end()) {
            f = -1;
            for (size_t k = 0; k < net.faces.size() && f < 0; ++k)
                if (std::find(net.faces[k].begin(), net.faces[k].end(), int(n.line)) != net.faces[k].end()) f = int(k);
            if (f < 0) continue;  // a point no face uses
        }
        return nodeSpot(net, int(n.line), f);
    }
    if (onLine) {
        const auto& l = skin.lines[onLine->line];
        if (gapOut) *gapOut = onLine->gap;
        KnifeSpot s = lineSpot(net, l, onLine->t);
        if (how.midpoint) {
            // The middle of the edge, or of the side it lies on (a point already there is used again): the nearer.
            const double near = std::min(how.middlePx, 0.2 * shownPx) * px(onLine->z);
            const ON_3dPoint here = l.at(onLine->t);
            const KnifeSpot own = lineSpot(net, l, 0.5);
            const KnifeSpot side = knifeSideMiddle(net, face >= 0 && ofFace(l) ? face : l.face, l.a, l.b);
            const double dOwn = acrossLine(here, skin.seen(net, own), d), dSide = acrossLine(here, skin.seen(net, side), d);
            if (std::min(dOwn, dSide) <= near) s = dSide < dOwn ? side : own;
        }
        return s;
    }
    if (how.inFace && face >= 0) {
        if (gapOut) *gapOut = 0;
        return insideFace(face, o + hit * d);
    }
    return {};
}

KnifeLook knifeLook(const SubDNet& cut, const KnifeMade& made, const KnifeSkin& skin)
{
    KnifeLook out;
    if (!skin.smooth) {
        for (const auto& [a, b] : made.edges) out.lines.push_back({cut.pts[size_t(a)], cut.pts[size_t(b)]});
        for (int v : made.points) out.dots.push_back(cut.pts[size_t(v)]);
        return out;
    }
    const NetLimit l = netLimit(cut, made.edges, std::max(skin.levels, 2));
    for (const auto& line : l.lines)
        if (line.size() >= 2) out.lines.push_back(line);
    for (int v : made.points)
        if (const auto it = l.points.find(v); it != l.points.end()) out.dots.push_back(it->second);
    return out;
}

}  // namespace dn

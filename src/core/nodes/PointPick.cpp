// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card NPICK (docs/commands/node_point_pick.md): picks on a node's input. See PointPick.h.
#include "core/nodes/PointPick.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>

#include "core/CurveMath.h"
#include "core/Meshing.h"
#include "core/PointsFromObjects.h"
#include "core/SubD.h"
#include "core/SurfaceTools.h"
#include "core/nodes/Json.h"

namespace dn::nodes::pick {

namespace {

bool finite2(const ON_2dPoint& p) { return std::isfinite(p.x) && std::isfinite(p.y); }

const ON_Geometry* geometryOfValue(const Value& v)
{
    const auto* g = v.asGeometry();
    return g && *g ? g->get() : nullptr;
}

// A point item: a point value, or a point object.
std::optional<ON_3dPoint> pointItem(const Value& v)
{
    if (const ON_3dPoint* p = v.asPoint()) return *p;
    if (const auto* g = geometryOfValue(v))
        if (const auto* pt = ON_Point::Cast(g)) return pt->point;
    return std::nullopt;
}

// Geometry kept with what it was made from: a polysurface for a surface or an extrusion. Made once
// for each geometry while it lives (the pick mode asks on every click; a recompute once per pick).
struct Derived {
    std::weak_ptr<const ON_Geometry> source;
    std::shared_ptr<const ON_Geometry> made;
};
std::mutex g_cacheLock;
std::map<std::pair<const void*, int>, Derived>& derivedCache()
{
    static std::map<std::pair<const void*, int>, Derived> c;
    return c;
}
template <class Make>
std::shared_ptr<const ON_Geometry> derived(const std::shared_ptr<const ON_Geometry>& g, int what, Make make)
{
    std::lock_guard<std::mutex> lock(g_cacheLock);
    auto& c = derivedCache();
    const auto key = std::make_pair(static_cast<const void*>(g.get()), what);
    if (auto it = c.find(key); it != c.end() && it->second.source.lock() == g) return it->second.made;
    for (auto it = c.begin(); it != c.end();) it = it->second.source.expired() ? c.erase(it) : std::next(it);
    std::shared_ptr<const ON_Geometry> made(make());
    c[key] = {g, made};
    return made;
}

// A polysurface for a brep, an extrusion or a surface (null for anything else).
std::shared_ptr<const ON_Geometry> brepShared(const std::shared_ptr<const ON_Geometry>& g)
{
    if (!g) return nullptr;
    if (ON_Brep::Cast(g.get())) return g;
    if (!ON_Extrusion::Cast(g.get()) && !ON_Surface::Cast(g.get())) return nullptr;
    return derived(g, 1, [&]() -> ON_Geometry* {
        if (const auto* x = ON_Extrusion::Cast(g.get())) return x->BrepForm();
        const auto* s = ON_Surface::Cast(g.get());
        auto* b = new ON_Brep();
        ON_Surface* dup = s->DuplicateSurface();
        if (!b->Create(dup)) {
            delete b;
            return nullptr;
        }
        return b;
    });
}

// A mesh to pick faces on: a mesh as it is, a SubD's display mesh (made once for each SubD).
std::shared_ptr<const ON_Mesh> faceMesh(const std::shared_ptr<const ON_Geometry>& g)
{
    if (!g) return nullptr;
    if (const auto* m = ON_Mesh::Cast(g.get())) return std::shared_ptr<const ON_Mesh>(g, m);
    if (!ON_SubD::Cast(g.get())) return nullptr;
    return cachedSubDMesh(g);  // the mesh the SubD is drawn with
}

// Triangle `sub` of a mesh face: its three vertex indices.
bool triangleOf(const ON_Mesh& m, int face, int sub, int out[3])
{
    if (face < 0 || face >= m.m_F.Count()) return false;
    const ON_MeshFace& f = m.m_F[face];
    if (sub == 0) out[0] = f.vi[0], out[1] = f.vi[1], out[2] = f.vi[2];
    else if (sub == 1 && f.IsQuad()) out[0] = f.vi[0], out[1] = f.vi[2], out[2] = f.vi[3];
    else return false;
    for (int i = 0; i < 3; ++i)
        if (out[i] < 0 || out[i] >= m.m_V.Count()) return false;
    return true;
}

// The ray's parameter where it crosses triangle abc (Moller-Trumbore), with the corners' weights; false when it misses.
bool rayTriangle(const ON_Line& ray, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, double& t, double w[3])
{
    const ON_3dVector d = ray.to - ray.from;
    const ON_3dVector e1 = b - a, e2 = c - a;
    const ON_3dVector p = ON_CrossProduct(d, e2);
    const double det = e1 * p;
    if (std::abs(det) < 1e-18) return false;
    const double inv = 1.0 / det;
    const ON_3dVector s = ray.from - a;
    const double u = (s * p) * inv;
    if (u < -1e-9 || u > 1 + 1e-9) return false;
    const ON_3dVector q = ON_CrossProduct(s, e1);
    const double v = (d * q) * inv;
    if (v < -1e-9 || u + v > 1 + 1e-9) return false;
    t = (e2 * q) * inv;
    w[0] = 1 - u - v, w[1] = u, w[2] = v;
    return true;
}

// The weights of p's nearest point on triangle abc.
void weightsOf(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, double w[3])
{
    const ON_3dPoint q = closestOnTriangle(p, a, b, c);
    const ON_3dVector v0 = b - a, v1 = c - a, v2 = q - a;
    const double d00 = v0 * v0, d01 = v0 * v1, d11 = v1 * v1, d20 = v2 * v0, d21 = v2 * v1;
    const double den = d00 * d11 - d01 * d01;
    if (std::abs(den) < 1e-30) {
        w[0] = 1, w[1] = w[2] = 0;
        return;
    }
    const double v = (d11 * d20 - d01 * d21) / den, u = (d00 * d21 - d01 * d20) / den;
    w[0] = 1 - v - u, w[1] = v, w[2] = u;
}

// The nearest point to q on a mesh, as a pick on one of its triangles.
std::optional<Pick> nearestOnMesh(const ON_Mesh& m, const ON_3dPoint& q, double& dist)
{
    std::optional<Pick> best;
    dist = ON_DBL_MAX;
    for (int f = 0; f < m.m_F.Count(); ++f)
        for (int sub = 0; sub < 2; ++sub) {
            int v[3];
            if (!triangleOf(m, f, sub, v)) continue;
            const ON_3dPoint a = m.Vertex(v[0]), b = m.Vertex(v[1]), c = m.Vertex(v[2]);
            const ON_3dPoint n = closestOnTriangle(q, a, b, c);
            const double d = n.DistanceTo(q);
            if (d < dist) {
                dist = d;
                Pick p;
                p.on = On::MeshFace;
                p.index = f;
                p.sub = sub;
                double w[3];
                weightsOf(q, a, b, c, w);
                p.a = w[0], p.b = w[1], p.c = w[2];
                p.last = n;
                best = p;
            }
        }
    return best;
}

// The nearest point to q on a polysurface's faces (what is left of them when trimmed), as a pick on one.
std::optional<Pick> nearestOnBrep(const ON_Brep& b, const ON_3dPoint& q, double& dist)
{
    ON_3dPoint onIt = q;
    const bool trimmed = b.m_F.Count() > 1 || !b.IsSurface();
    if (trimmed) closestPointOn(b, q, onIt);
    std::optional<Pick> best;
    dist = ON_DBL_MAX;
    for (int i = 0; i < b.m_F.Count(); ++i) {
        const ON_BrepFace& f = b.m_F[i];
        double u = 0, v = 0;
        nearestOnSurface(f, onIt, u, v);
        const ON_3dPoint p = f.PointAt(u, v);
        const double d = p.DistanceTo(q);
        if (d < dist) {
            dist = d;
            Pick k;
            k.on = On::Face;
            k.index = i;
            k.a = f.Domain(0).NormalizedParameterAt(u);
            k.b = f.Domain(1).NormalizedParameterAt(v);
            k.last = p;
            best = k;
        }
    }
    return best;
}

std::optional<ON_3dPoint> curvePoint(const ON_Curve& c, double t)
{
    if (!std::isfinite(t)) return std::nullopt;
    return c.PointAt(c.Domain().ParameterAt(std::clamp(t, 0.0, 1.0)));
}

// Where a pick on geometry is on this item; nothing when the item is not what the pick was on (or the face is gone).
std::optional<ON_3dPoint> placeOn(const Pick& p, const std::shared_ptr<const ON_Geometry>& g)
{
    if (!g) return std::nullopt;
    switch (p.on) {
    case On::Curve:
        if (const auto* c = ON_Curve::Cast(g.get())) return curvePoint(*c, p.a);
        return std::nullopt;
    case On::Face: {
        const auto b = brepShared(g);
        const auto* brep = b ? ON_Brep::Cast(b.get()) : nullptr;
        if (!brep || p.index < 0 || p.index >= brep->m_F.Count()) return std::nullopt;
        const ON_BrepFace& f = brep->m_F[p.index];
        return f.PointAt(f.Domain(0).ParameterAt(std::clamp(p.a, 0.0, 1.0)), f.Domain(1).ParameterAt(std::clamp(p.b, 0.0, 1.0)));
    }
    case On::MeshFace: {
        const auto m = faceMesh(g);
        int v[3];
        if (!m || !triangleOf(*m, p.index, p.sub, v)) return std::nullopt;
        return p.a * ON_3dPoint(m->Vertex(v[0])) + p.b * ON_3dPoint(m->Vertex(v[1])) + p.c * ON_3dPoint(m->Vertex(v[2]));
    }
    default:
        return std::nullopt;
    }
}

const Value* itemAt(const Tree& t, const Path& path, int item)
{
    const Data* d = t.find(path);
    if (!d || item < 0 || item >= int(d->size())) return nullptr;
    return &(*d)[size_t(item)];
}

std::string pathOut(const Path& p) { return pathText(p); }

}  // namespace

const char* onName(On on)
{
    switch (on) {
    case On::Point: return "point";
    case On::Vertex: return "vertex";
    case On::Curve: return "curve";
    case On::Face: return "face";
    case On::MeshFace: return "meshface";
    }
    return "point";
}

std::string writePicks(const std::vector<Pick>& picks)
{
    json::Value list = json::Value::array();
    for (const Pick& p : picks) {
        json::Value o = json::Value::object();
        o.set("on", json::Value::string(onName(p.on)));
        o.set("path", json::Value::string(pathOut(p.path)));
        o.set("item", json::Value::number(p.item));
        if (p.on == On::Vertex || p.on == On::Face || p.on == On::MeshFace) o.set("index", json::Value::number(p.index));
        if (p.on == On::MeshFace) o.set("sub", json::Value::number(p.sub));
        if (p.on == On::Curve) o.set("t", json::Value::number(p.a));
        if (p.on == On::Face) o.set("u", json::Value::number(p.a)), o.set("v", json::Value::number(p.b));
        if (p.on == On::MeshFace) o.set("w", json::Value::array({json::Value::number(p.a), json::Value::number(p.b), json::Value::number(p.c)}));
        if (p.last.IsValid())
            o.set("at", json::Value::array({json::Value::number(p.last.x), json::Value::number(p.last.y), json::Value::number(p.last.z)}));
        list.push(std::move(o));
    }
    return json::write(list);
}

std::vector<Pick> readPicks(const std::string& text)
{
    std::vector<Pick> out;
    if (text.empty()) return out;
    const auto v = json::parse(text);
    if (!v || !v->isArray()) return out;
    for (const json::Value& o : v->items) {
        if (!o.isObject()) continue;
        Pick p;
        const std::string on = o.str("on", "point");
        p.on = on == "vertex" ? On::Vertex : on == "curve" ? On::Curve : on == "face" ? On::Face : on == "meshface" ? On::MeshFace : On::Point;
        if (auto path = readPath(o.str("path", "{0}"))) p.path = *path;
        p.item = int(o.num("item", 0));
        p.index = int(o.num("index", -1));
        p.sub = int(o.num("sub", 0));
        p.a = o.num(p.on == On::Curve ? "t" : "u", 0);
        p.b = o.num("v", 0);
        if (const json::Value* w = o.get("w"); w && w->isArray() && w->items.size() == 3) p.a = w->items[0].n, p.b = w->items[1].n, p.c = w->items[2].n;
        if (const json::Value* at = o.get("at"); at && at->isArray() && at->items.size() == 3)
            p.last = ON_3dPoint(at->items[0].n, at->items[1].n, at->items[2].n);
        out.push_back(p);
    }
    return out;
}

std::vector<ON_3dPoint> vertexPoints(const ON_Geometry& g)
{
    std::vector<ON_3dPoint> out;
    if (const auto* pc = ON_PointCloud::Cast(&g)) {
        for (int i = 0; i < pc->m_P.Count(); ++i) out.push_back(pc->m_P[i]);
    } else if (const auto* m = ON_Mesh::Cast(&g)) {
        const ON_MeshTopology& top = m->Topology();
        for (int i = 0; i < top.m_topv.Count(); ++i) out.push_back(m->Vertex(top.m_topv[i].m_vi[0]));
    } else if (const auto* s = ON_SubD::Cast(&g)) {
        std::vector<const ON_SubDVertex*> vs;
        ON_SubDVertexIterator vit(*s);
        for (const ON_SubDVertex* v = vit.FirstVertex(); v; v = vit.NextVertex()) vs.push_back(v);
        std::sort(vs.begin(), vs.end(), [](const ON_SubDVertex* a, const ON_SubDVertex* b) { return a->m_id < b->m_id; });
        for (const ON_SubDVertex* v : vs) out.push_back(v->SurfacePoint());
    } else if (const auto* c = ON_Curve::Cast(&g)) {
        // Its ends and its kinks (a polyline's corners).
        const ON_Interval d = c->Domain();
        out.push_back(c->PointAtStart());
        double t = d.Min();
        for (int guard = 0; guard < 100000; ++guard) {
            double next = 0;
            if (!c->GetNextDiscontinuity(ON::continuity::G1_locus_continuous, t, d.Max(), &next)) break;
            if (!(next > t) || next >= d.Max()) break;
            out.push_back(c->PointAt(next));
            t = next;
        }
        if (!c->IsClosed()) out.push_back(c->PointAtEnd());
    } else {
        std::shared_ptr<const ON_Geometry> keep;
        const ON_Brep* b = ON_Brep::Cast(&g);
        std::unique_ptr<ON_Geometry> holder;
        if (!b) {
            if (const auto* x = ON_Extrusion::Cast(&g)) holder.reset(x->BrepForm());
            else if (const auto* sf = ON_Surface::Cast(&g)) {
                auto* nb = new ON_Brep();
                ON_Surface* dup = sf->DuplicateSurface();
                if (nb->Create(dup)) holder.reset(nb);
                else delete nb;
            }
            b = holder ? ON_Brep::Cast(holder.get()) : nullptr;
        }
        if (b)
            for (int i = 0; i < b->m_V.Count(); ++i) out.push_back(b->m_V[i].point);
    }
    return out;
}

namespace {
// Every candidate, none merged.
std::vector<Candidate> allCandidates(const Tree& input)
{
    std::vector<Candidate> out;
    for (const Branch& br : input.branches)
        for (size_t i = 0; i < br.items.size(); ++i) {
            const Value& v = br.items[i];
            if (auto p = pointItem(v)) {
                out.push_back({br.path, int(i), -1, *p});
                continue;
            }
            if (const ON_Geometry* g = geometryOfValue(v)) {
                const auto vs = vertexPoints(*g);
                for (size_t k = 0; k < vs.size(); ++k) out.push_back({br.path, int(i), int(k), vs[k]});
            }
        }
    return out;
}

// For each of `all`, the index in the merged list of the candidate it is (itself, or the earlier one it lies on); the
// merged list's candidates in `kept`.
std::vector<int> mergeMap(const std::vector<Candidate>& all, double merge, std::vector<Candidate>* kept)
{
    std::vector<int> to(all.size(), -1);
    if (!(merge > 0)) {
        for (size_t i = 0; i < all.size(); ++i) to[i] = int(i);
        if (kept) *kept = all;
        return to;
    }
    const double cell = 2 * merge;
    auto cellOf = [&](const ON_3dPoint& p) {
        return std::array<long long, 3>{(long long)std::floor(p.x / cell), (long long)std::floor(p.y / cell), (long long)std::floor(p.z / cell)};
    };
    std::map<std::array<long long, 3>, std::vector<int>> grid;  // merged index by cell
    std::vector<ON_3dPoint> at;
    for (size_t i = 0; i < all.size(); ++i) {
        const ON_3dPoint& p = all[i].point;
        const auto c = cellOf(p);
        int found = -1;
        for (long long dx = -1; dx <= 1 && found < 0; ++dx)
            for (long long dy = -1; dy <= 1 && found < 0; ++dy)
                for (long long dz = -1; dz <= 1 && found < 0; ++dz) {
                    const auto it = grid.find({c[0] + dx, c[1] + dy, c[2] + dz});
                    if (it == grid.end()) continue;
                    for (int m : it->second)
                        if (at[size_t(m)].DistanceTo(p) <= merge) {
                            found = m;
                            break;
                        }
                }
        if (found < 0) {
            found = int(at.size());
            at.push_back(p);
            grid[c].push_back(found);
            if (kept) kept->push_back(all[i]);
        }
        to[i] = found;
    }
    return to;
}
}  // namespace

std::vector<Candidate> candidates(const Tree& input, double merge)
{
    const std::vector<Candidate> all = allCandidates(input);
    if (!(merge > 0)) return all;
    std::vector<Candidate> kept;
    mergeMap(all, merge, &kept);
    return kept;
}

double mergeDistance(const Graph& g, NodeId id, double modelTolerance)
{
    const Tree t = g.inputTree(id, kMergeInput);
    for (const Branch& br : t.branches)
        for (const Value& v : br.items)
            if (const bool* b = v.asBoolean()) return *b ? std::max(modelTolerance, 1e-9) : 0;
    return std::max(modelTolerance, 1e-9);  // not given: on
}

Pick pickOf(const Candidate& c)
{
    Pick p;
    p.on = c.index < 0 ? On::Point : On::Vertex;
    p.path = c.path;
    p.item = c.item;
    p.index = c.index;
    p.last = c.point;
    return p;
}

namespace {

// The candidate a pick is (its index), -1 when it is not one of them now.
int candidateIndex(const std::vector<Candidate>& cs, const Pick& p)
{
    for (size_t i = 0; i < cs.size(); ++i) {
        const Candidate& c = cs[i];
        if (c.path != p.path || c.item != p.item) continue;
        if ((p.on == On::Point && c.index < 0) || (p.on == On::Vertex && c.index == p.index)) return int(i);
    }
    return -1;
}

int nearestCandidate(const std::vector<Candidate>& cs, const ON_3dPoint& q)
{
    int best = -1;
    double bestD = ON_DBL_MAX;
    for (size_t i = 0; i < cs.size(); ++i) {
        const double d = cs[i].point.DistanceTo(q);
        if (d < bestD) bestD = d, best = int(i);
    }
    return best;
}

}  // namespace

Resolved resolve(const std::vector<Pick>& picks, const Tree& input, double merge)
{
    Resolved r;
    const std::vector<Candidate> all = allCandidates(input);
    std::vector<Candidate> cs;
    const std::vector<int> to = mergeMap(all, merge, &cs);
    std::vector<char> taken(cs.size(), 0);
    for (const Pick& p : picks) {
        std::optional<ON_3dPoint> at;
        int index = -1;
        if (p.onGeometry()) {
            if (const Value* v = itemAt(input, p.path, p.item))
                if (const auto* g = v->asGeometry()) at = placeOn(p, *g);
        } else {
            // A pick on a candidate merged into an earlier one is that one.
            index = candidateIndex(all, p);
            if (index >= 0) index = to[size_t(index)];
            if (index >= 0) at = cs[size_t(index)].point;
        }
        if (!at) {
            // Gone: the nearest candidate to where it was (a point on geometry: the nearest point of the geometry).
            const ON_3dPoint was = p.last.IsValid() ? p.last : ON_3dPoint::Origin;
            std::optional<Pick> again = p.onGeometry() ? pickOnNearest(input, was) : std::nullopt;
            if (again && again->onGeometry()) {
                at = again->last;
            } else {
                index = nearestCandidate(cs, was);
                if (index >= 0) at = cs[size_t(index)].point;
            }
            if (at) ++r.replaced;
        }
        if (!at) {
            ++r.lost;
            continue;
        }
        r.points.push_back(*at);
        r.indices.push_back(index);
        if (index >= 0) taken[size_t(index)] = 1;
    }
    for (size_t i = 0; i < cs.size(); ++i)
        if (!taken[i] && cs[i].index < 0) r.rest.push_back(cs[i].point);
    return r;
}

std::optional<Pick> pickNearestCandidate(const Tree& input, const ON_3dPoint& q, double merge)
{
    const auto cs = candidates(input, merge);
    const int i = nearestCandidate(cs, q);
    if (i < 0) return std::nullopt;
    return pickOf(cs[size_t(i)]);
}

std::optional<Pick> pickOnNearest(const Tree& input, const ON_3dPoint& q, double merge)
{
    std::optional<Pick> best;
    double bestD = ON_DBL_MAX;
    for (const Branch& br : input.branches)
        for (size_t i = 0; i < br.items.size(); ++i) {
            const auto* gp = br.items[i].asGeometry();
            if (!gp || !*gp || pointItem(br.items[i])) continue;
            const std::shared_ptr<const ON_Geometry>& g = *gp;
            std::optional<Pick> here;
            double d = ON_DBL_MAX;
            if (const auto* c = ON_Curve::Cast(g.get())) {
                const double t = closestParameter(*c, q);
                Pick p;
                p.on = On::Curve;
                p.a = c->Domain().NormalizedParameterAt(t);
                p.last = c->PointAt(t);
                d = p.last.DistanceTo(q);
                here = p;
            } else if (const auto m = faceMesh(g)) {
                here = nearestOnMesh(*m, q, d);
            } else if (const auto b = brepShared(g)) {
                here = nearestOnBrep(*ON_Brep::Cast(b.get()), q, d);
            }
            if (here && d < bestD) {
                bestD = d;
                here->path = br.path;
                here->item = int(i);
                best = here;
            }
        }
    if (best) return best;
    return pickNearestCandidate(input, q, merge);
}

std::optional<Pick> pickAt(const Tree& input, const ScreenPick& s, double merge)
{
    // 1. A candidate near the cursor on screen.
    const auto cs = candidates(input, merge);
    {
        int best = -1;
        double bestD = s.tolerance;
        for (size_t i = 0; i < cs.size(); ++i) {
            const ON_2dPoint q = s.project(cs[i].point);
            if (!finite2(q)) continue;
            const double d = q.DistanceTo(s.cursor);
            if (d <= bestD) bestD = d, best = int(i);
        }
        if (best >= 0) return pickOf(cs[size_t(best)]);
    }
    // 2. A point on a curve near the cursor on screen (its samples, the parameter between two of them).
    std::optional<Pick> onCurve;
    double curveD = s.tolerance;
    // 3. Where the ray first meets a face.
    std::optional<Pick> onFace;
    double faceT = ON_DBL_MAX;
    for (const Branch& br : input.branches)
        for (size_t i = 0; i < br.items.size(); ++i) {
            const auto* gp = br.items[i].asGeometry();
            if (!gp || !*gp || pointItem(br.items[i])) continue;
            const std::shared_ptr<const ON_Geometry>& g = *gp;
            if (const auto* c = ON_Curve::Cast(g.get())) {
                const ON_Interval dom = c->Domain();
                const int n = std::clamp(c->SpanCount() * 32, 64, 4096);
                ON_2dPoint prev;
                double prevT = 0;
                bool havePrev = false;
                for (int k = 0; k <= n; ++k) {
                    const double t = double(k) / n;
                    const ON_2dPoint q = s.project(c->PointAt(dom.ParameterAt(t)));
                    if (!finite2(q)) {
                        havePrev = false;
                        continue;
                    }
                    if (havePrev) {
                        const ON_2dVector seg = q - prev;
                        const double len2 = seg.x * seg.x + seg.y * seg.y;
                        double f = len2 > 0 ? ((s.cursor - prev) * seg) / len2 : 0;
                        f = std::clamp(f, 0.0, 1.0);
                        const ON_2dPoint on = prev + f * seg;
                        const double d = on.DistanceTo(s.cursor);
                        if (d <= curveD) {
                            curveD = d;
                            Pick p;
                            p.on = On::Curve;
                            p.path = br.path;
                            p.item = int(i);
                            p.a = prevT + f * (t - prevT);
                            p.last = c->PointAt(dom.ParameterAt(p.a));
                            onCurve = p;
                        }
                    }
                    prev = q, prevT = t, havePrev = true;
                }
                continue;
            }
            if (const auto m = faceMesh(g)) {
                for (int f = 0; f < m->m_F.Count(); ++f)
                    for (int sub = 0; sub < 2; ++sub) {
                        int v[3];
                        if (!triangleOf(*m, f, sub, v)) continue;
                        double t = 0, w[3];
                        if (!rayTriangle(s.ray, m->Vertex(v[0]), m->Vertex(v[1]), m->Vertex(v[2]), t, w) || t >= faceT) continue;
                        faceT = t;
                        Pick p;
                        p.on = On::MeshFace;
                        p.path = br.path;
                        p.item = int(i);
                        p.index = f;
                        p.sub = sub;
                        p.a = w[0], p.b = w[1], p.c = w[2];
                        p.last = s.ray.PointAt(t);
                        onFace = p;
                    }
                continue;
            }
            if (const auto b = brepShared(g)) {
                const auto meshes = cachedFaceMeshes(b);
                const auto* brep = ON_Brep::Cast(b.get());
                if (!meshes || !brep) continue;
                for (size_t f = 0; f < meshes->size() && int(f) < brep->m_F.Count(); ++f) {
                    const DisplayMesh& dm = (*meshes)[f];
                    for (const auto& q : dm.faces) {
                        for (int sub = 0; sub < (q[2] == q[3] ? 1 : 2); ++sub) {
                            const int i0 = q[0], i1 = sub ? q[2] : q[1], i2 = sub ? q[3] : q[2];
                            double t = 0, w[3];
                            if (!rayTriangle(s.ray, dm.vertices[size_t(i0)], dm.vertices[size_t(i1)], dm.vertices[size_t(i2)], t, w) || t >= faceT)
                                continue;
                            faceT = t;
                            const ON_3dPoint hit = s.ray.PointAt(t);
                            const ON_BrepFace& face = brep->m_F[int(f)];
                            double u = 0, v = 0;
                            nearestOnSurface(face, hit, u, v);
                            Pick p;
                            p.on = On::Face;
                            p.path = br.path;
                            p.item = int(i);
                            p.index = int(f);
                            p.a = face.Domain(0).NormalizedParameterAt(u);
                            p.b = face.Domain(1).NormalizedParameterAt(v);
                            p.last = face.PointAt(u, v);
                            onFace = p;
                        }
                    }
                }
            }
        }
    if (onCurve) return onCurve;
    return onFace;
}

std::vector<Pick> picksInRect(const Tree& input, const Projector& project, const ON_2dPoint& a, const ON_2dPoint& b, double merge)
{
    const double x0 = std::min(a.x, b.x), x1 = std::max(a.x, b.x), y0 = std::min(a.y, b.y), y1 = std::max(a.y, b.y);
    std::vector<Pick> out;
    for (const Candidate& c : candidates(input, merge)) {
        const ON_2dPoint q = project(c.point);
        if (finite2(q) && q.x >= x0 && q.x <= x1 && q.y >= y0 && q.y <= y1) out.push_back(pickOf(c));
    }
    return out;
}

bool samePlace(const Pick& x, const Pick& y)
{
    if (x.on != y.on || x.path != y.path || x.item != y.item) return false;
    switch (x.on) {
    case On::Point: return true;
    case On::Vertex: return x.index == y.index;
    case On::Curve: return std::abs(x.a - y.a) < 1e-9;
    case On::Face: return x.index == y.index && std::abs(x.a - y.a) < 1e-9 && std::abs(x.b - y.b) < 1e-9;
    case On::MeshFace:
        return x.index == y.index && x.sub == y.sub && std::abs(x.a - y.a) < 1e-9 && std::abs(x.b - y.b) < 1e-9;
    }
    return false;
}

bool addPick(std::vector<Pick>& picks, const Pick& p)
{
    for (const Pick& q : picks)
        if (samePlace(q, p)) return false;
    picks.push_back(p);
    return true;
}

std::vector<Pick> picksFromIndices(const Tree& input, const std::vector<long long>& indices, int* bad, double merge)
{
    const auto cs = candidates(input, merge);
    std::vector<Pick> out;
    int wrong = 0;
    for (long long i : indices) {
        if (i < 0 || i >= (long long)cs.size()) {
            ++wrong;
            continue;
        }
        addPick(out, pickOf(cs[size_t(i)]));
    }
    if (bad) *bad = wrong;
    return out;
}

// ---- Points by Region

const std::vector<std::string>& regionModes()
{
    static const std::vector<std::string> m = {"BelowZ", "InBox", "NearGeometry", "LowestN", "HighestN"};
    return m;
}

bool regionIndices(const std::vector<ON_3dPoint>& points, const Region& r, std::vector<int>& out, std::string& why)
{
    out.clear();
    const double tol = std::max(0.0, r.tolerance);
    if (r.mode == "BelowZ") {
        for (size_t i = 0; i < points.size(); ++i)
            if (points[i].z <= r.z + tol) out.push_back(int(i));
        return true;
    }
    if (r.mode == "InBox") {
        if (!r.box.IsValid()) return why = "InBox needs a box: Box, or Corner A and Corner B.", false;
        ON_BoundingBox b = r.box;
        b.m_min -= ON_3dVector(tol, tol, tol);
        b.m_max += ON_3dVector(tol, tol, tol);
        for (size_t i = 0; i < points.size(); ++i)
            if (b.IsPointIn(points[i])) out.push_back(int(i));
        return true;
    }
    if (r.mode == "NearGeometry") {
        if (r.near.empty() && !r.plane) return why = "NearGeometry needs Near (curves, surfaces, meshes) or a Plane.", false;
        const double reach = std::max(r.distance, 0.0) + tol;
        for (size_t i = 0; i < points.size(); ++i) {
            bool keep = r.plane && std::abs(r.plane->DistanceTo(points[i])) <= reach;
            for (const ON_Geometry* g : r.near) {
                if (keep) break;
                ON_3dPoint n;
                if (const auto* c = ON_Curve::Cast(g)) n = c->PointAt(closestParameter(*c, points[i]));
                else if (!closestPointOn(*g, points[i], n)) continue;
                keep = n.DistanceTo(points[i]) <= reach;
            }
            if (keep) out.push_back(int(i));
        }
        return true;
    }
    if (r.mode == "LowestN" || r.mode == "HighestN") {
        if (r.count < 0) return why = "Count must be 0 or more.", false;
        std::vector<int> order(points.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = int(i);
        const bool low = r.mode == "LowestN";
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return low ? points[size_t(a)].z < points[size_t(b)].z : points[size_t(a)].z > points[size_t(b)].z; });
        order.resize(std::min(order.size(), size_t(r.count)));
        out = order;
        return true;
    }
    why = "Mode is one of BelowZ, InBox, NearGeometry, LowestN, HighestN.";
    return false;
}

std::vector<ON_3dPoint> regionPoints(const Data& items, double tolerance)
{
    std::vector<ON_3dPoint> out;
    // One point where geometry items meet (lines of a network share their ends): looked for in the cells of a grid as
    // large as the tolerance (the point's cell and the ones round it).
    const double cell = std::max(tolerance, 1e-9);
    std::map<std::array<long long, 3>, std::vector<ON_3dPoint>> grid;
    auto key = [&](const ON_3dPoint& p) {
        return std::array<long long, 3>{(long long)std::floor(p.x / cell), (long long)std::floor(p.y / cell), (long long)std::floor(p.z / cell)};
    };
    for (const Value& v : items) {
        if (auto p = pointItem(v)) {
            out.push_back(*p);
            continue;
        }
        if (const ON_Geometry* g = geometryOfValue(v)) {
            for (const ON_3dPoint& q : vertexPoints(*g)) {
                const auto k = key(q);
                bool seen = false;
                for (long long dx = -1; dx <= 1 && !seen; ++dx)
                    for (long long dy = -1; dy <= 1 && !seen; ++dy)
                        for (long long dz = -1; dz <= 1 && !seen; ++dz)
                            if (auto it = grid.find({k[0] + dx, k[1] + dy, k[2] + dz}); it != grid.end())
                                for (const ON_3dPoint& s : it->second)
                                    if (s.DistanceTo(q) <= tolerance) {
                                        seen = true;
                                        break;
                                    }
                if (seen) continue;
                grid[k].push_back(q);
                out.push_back(q);
            }
        }
    }
    return out;
}

}  // namespace dn::nodes::pick

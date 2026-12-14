// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SubDPicking.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <set>

#include "core/SubD.h"
#include "core/CacheRegistry.h"  // card MEM1
#include "core/Picking.h"
#include "core/SubDNet.h"
#include "core/SubDView.h"

namespace dn {

namespace {

const ON_SubDEdge* edgeOf(const ON_SubD& s, unsigned id) { return s.EdgeFromId(id); }

double segDistance(const ON_2dPoint& p, const ON_2dPoint& a, const ON_2dPoint& b, double* t)
{
    const ON_2dVector d = b - a;
    const double len2 = d * d;
    double u = len2 > 0 ? ((p - a) * d) / len2 : 0;
    u = std::clamp(u, 0.0, 1.0);
    if (t) *t = u;
    return p.DistanceTo(a + u * d);
}

bool inRect(const ON_2dPoint& p, double x0, double y0, double x1, double y1) { return p.x >= x0 && p.x <= x1 && p.y >= y0 && p.y <= y1; }

// Whether segment a-b touches the rectangle.
bool segTouchesRect(const ON_2dPoint& a, const ON_2dPoint& b, double x0, double y0, double x1, double y1)
{
    if (inRect(a, x0, y0, x1, y1) || inRect(b, x0, y0, x1, y1)) return true;
    const ON_2dPoint c[4] = {ON_2dPoint(x0, y0), ON_2dPoint(x1, y0), ON_2dPoint(x1, y1), ON_2dPoint(x0, y1)};
    auto cross = [](const ON_2dPoint& p, const ON_2dPoint& q, const ON_2dPoint& r) { return (q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x); };
    for (int i = 0; i < 4; ++i) {
        const ON_2dPoint& p = c[i];
        const ON_2dPoint& q = c[(i + 1) % 4];
        const double d1 = cross(a, b, p), d2 = cross(a, b, q), d3 = cross(p, q, a), d4 = cross(p, q, b);
        if (((d1 > 0) != (d2 > 0)) && ((d3 > 0) != (d4 > 0))) return true;
    }
    return false;
}

// Where the cursor falls in triangle abc on screen (barycentric), if inside.
bool inTriangle(const ON_2dPoint& p, const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& c, double& u, double& v)
{
    const double den = (b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y);
    if (std::abs(den) < 1e-12) return false;
    u = ((b.y - c.y) * (p.x - c.x) + (c.x - b.x) * (p.y - c.y)) / den;
    v = ((c.y - a.y) * (p.x - c.x) + (a.x - c.x) * (p.y - c.y)) / den;
    return u >= 0 && v >= 0 && u + v <= 1;
}

double sizeOf(const ON_Mesh& m)
{
    ON_BoundingBox b = m.BoundingBox();
    return b.IsValid() ? b.Diagonal().Length() : 1.0;
}

std::shared_ptr<ON_PolylineCurve> polyline(const std::vector<ON_3dPoint>& pts)
{
    ON_Polyline pl;
    for (const ON_3dPoint& p : pts) pl.Append(p);
    return std::make_shared<ON_PolylineCurve>(pl);
}

}  // namespace

bool subdPartExists(const ON_SubD& s, const SubDPart& p)
{
    switch (p.kind) {
    case SubDPartVertex: return s.VertexFromId(p.comp) != nullptr;
    case SubDPartEdge: return s.EdgeFromId(p.comp) != nullptr;
    case SubDPartFace: return s.FaceFromId(p.comp) != nullptr;
    default: return false;
    }
}

std::vector<int> subdPartPoints(const ON_SubD& s, const std::vector<SubDPart>& parts)
{
    const SubDIndex x = subdIndex(s);
    std::vector<int> out;
    for (const SubDPart& p : parts) {
        if (p.kind == SubDPartVertex) {
            if (int i = x.point(p.comp); i >= 0) out.push_back(i);
        } else if (p.kind == SubDPartEdge) {
            if (const ON_SubDEdge* e = s.EdgeFromId(p.comp))
                for (int k = 0; k < 2; ++k)
                    if (e->Vertex(k)) out.push_back(x.point(e->Vertex(k)->m_id));
        } else if (const ON_SubDFace* f = s.FaceFromId(p.comp)) {
            for (unsigned k = 0; k < f->EdgeCount(); ++k)
                if (f->Vertex(k)) out.push_back(x.point(f->Vertex(k)->m_id));
        }
    }
    std::erase(out, -1);
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

bool subdNetShown(const Document& doc, const Object& o)
{
    const auto* s = ON_SubD::Cast(o.geometry.get());
    if (!s) return false;
    const SubDView& v = subdView();
    return doc.pointsOn(o.id) || !subdDrawnSmooth(*s) || v.showNet || !v.showSmooth;
}

std::vector<std::pair<unsigned, ON_3dPoint>> subdVertexPoints(const Document& doc, const Object& o)
{
    std::vector<std::pair<unsigned, ON_3dPoint>> out;
    const auto* s = ON_SubD::Cast(o.geometry.get());
    if (!s) return out;
    if (subdNetShown(doc, o)) {
        // The control points, as the net is drawn (docs/commands/subd_select.md, 修正: picked where they are seen).
        ON_SubDVertexIterator vit(*s);
        for (const ON_SubDVertex* v = vit.FirstVertex(); v; v = vit.NextVertex()) out.push_back({v->m_id, v->ControlNetPoint()});
        std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        return out;
    }
    if (const auto shown = cachedSubDShown(o.geometry)) out = shown->vertices;
    return out;
}

SubDPartPick pickSubDPart(const Document& doc, const Projector& project, const std::function<double(const ON_3dPoint&)>& distance,
                          const ON_2dPoint& cursor, unsigned kinds, double tolerance, double vertexTolerance, bool occlude)
{
    struct Hit {
        SubDPartPick pick;
        double depth = 1e300;
    };
    struct Shown {
        const Object* o = nullptr;
        std::shared_ptr<const SubDShown> shown;
        std::vector<ON_2dPoint> sp;  // its mesh's points on screen
    };
    std::vector<Shown> all;
    double margin = 0;
    for (const Object& o : doc.objects()) {
        if (!doc.isSelectable(o) || !ON_SubD::Cast(o.geometry.get())) continue;
        auto shown = cachedSubDShown(o.geometry);
        if (!shown) continue;
        margin = std::max(margin, 0.02 * sizeOf(shown->mesh));
        Shown e{&o, shown, {}};
        const ON_Mesh& m = shown->mesh;
        e.sp.resize(size_t(m.m_V.Count()));
        for (int i = 0; i < m.m_V.Count(); ++i) e.sp[size_t(i)] = project(ON_3dPoint(m.m_V[i]));
        all.push_back(std::move(e));
    }
    // The nearest face at a point on screen (it hides what lies behind it).
    auto faceAt = [&](const ON_2dPoint& at) {
        Hit face;
        if (!std::isfinite(at.x) || !std::isfinite(at.y)) return face;
        for (const Shown& e : all) {
            const ON_Mesh& m = e.shown->mesh;
            for (int fi = 0; fi < m.m_F.Count() && size_t(fi) < e.shown->faceOwner.size(); ++fi) {
                const ON_MeshFace& F = m.m_F[fi];
                const int tris[2][3] = {{F.vi[0], F.vi[1], F.vi[2]}, {F.vi[0], F.vi[2], F.vi[3]}};
                for (int t = 0; t < (F.IsQuad() ? 2 : 1); ++t) {
                    double u = 0, v = 0;
                    if (!inTriangle(at, e.sp[size_t(tris[t][0])], e.sp[size_t(tris[t][1])], e.sp[size_t(tris[t][2])], u, v)) continue;
                    const ON_3dPoint q = u * ON_3dPoint(m.m_V[tris[t][0]]) + v * ON_3dPoint(m.m_V[tris[t][1]]) +
                                         (1 - u - v) * ON_3dPoint(m.m_V[tris[t][2]]);
                    const double d = distance ? distance(q) : 0;
                    if (d < face.depth) face = {{{e.o->id, SubDPartFace, e.shown->faceOwner[size_t(fi)]}, q}, d};
                }
            }
        }
        return face;
    };
    // Hidden (Shaded views): a face lies in front of it. Vertices alone wanted (vertex mode, picked from farther off):
    // tested where the vertex shows on screen; otherwise, as before, against the face under the cursor.
    const bool vertexOnly = kinds == SubDPickVertices;
    const Hit underCursor = faceAt(cursor);
    auto hidden = [&](const ON_3dPoint& p, double depth) {
        if (!distance || !occlude) return false;
        const Hit f = vertexOnly ? faceAt(project(p)) : underCursor;
        return f.pick && depth > f.depth + margin;
    };
    struct Candidate {
        double gap, depth;
        SubDPartPick pick;
    };
    // The nearest on screen first; about as near (half a pixel): the nearer the viewer.
    auto order = [](std::vector<Candidate>& c) {
        std::sort(c.begin(), c.end(), [](const Candidate& a, const Candidate& b) {
            if (std::abs(a.gap - b.gap) > 0.5) return a.gap < b.gap;
            return a.depth < b.depth;
        });
    };
    constexpr size_t kChecked = 12;  // candidates tested for being hidden, nearest first
    if (kinds & SubDPickVertices) {
        // Vertices where they are seen (subdVertexPoints), the nearest within `vertexTolerance` pixels: easy to hit. With
        // edges or faces wanted too (Cmd+Shift in object mode) within `tolerance`, so edges and faces near a vertex can
        // still be had.
        const double reach = vertexOnly ? vertexTolerance : tolerance;
        std::vector<Candidate> c;
        for (const Shown& e : all)
            for (const auto& [id, p] : subdVertexPoints(doc, *e.o)) {
                const double g = project(p).DistanceTo(cursor);
                if (std::isfinite(g) && g <= reach) c.push_back({g, distance ? distance(p) : 0, {{e.o->id, SubDPartVertex, id}, p}});
            }
        order(c);
        for (size_t i = 0; i < c.size() && i < kChecked; ++i)
            if (!hidden(c[i].pick.at, c[i].depth)) return c[i].pick;
    }
    if (kinds & SubDPickEdges) {
        std::vector<Candidate> c;
        for (const Shown& e : all) {
            std::map<unsigned, Candidate> best;  // per edge, its nearest point
            for (size_t w = 0; w < e.shown->wire.size() && w < e.shown->wireOwner.size(); ++w) {
                const auto& pl = e.shown->wire[w];
                for (size_t i = 0; i + 1 < pl.size(); ++i) {
                    double t = 0;
                    const double g = segDistance(cursor, project(pl[i]), project(pl[i + 1]), &t);
                    if (!std::isfinite(g) || g > tolerance) continue;
                    const ON_3dPoint q = (1 - t) * pl[i] + t * pl[i + 1];
                    const unsigned id = e.shown->wireOwner[w];
                    auto it = best.find(id);
                    if (it == best.end() || g < it->second.gap)
                        best[id] = {g, distance ? distance(q) : 0, {{e.o->id, SubDPartEdge, id}, q}};
                }
            }
            for (const auto& [id, cand] : best) c.push_back(cand);
        }
        order(c);
        for (size_t i = 0; i < c.size() && i < kChecked; ++i)
            if (!hidden(c[i].pick.at, c[i].depth)) return c[i].pick;
    }
    if ((kinds & SubDPickFaces) && underCursor.pick) return underCursor.pick;
    return {};
}

std::shared_ptr<const std::vector<WireSamples>> cachedSubDNetWire(const std::shared_ptr<const ON_Geometry>& g)
{
    const auto* s = g ? ON_SubD::Cast(g.get()) : nullptr;
    if (!s) return std::make_shared<const std::vector<WireSamples>>();
    static std::mutex m;
    static std::map<const ON_Geometry*, std::pair<std::weak_ptr<const ON_Geometry>, std::shared_ptr<const std::vector<WireSamples>>>> cache;
    static const bool registered = registerCache([](bool s) { return sweepWeakMap("cachedSubDNetWire", m, cache, s, wireBytes); });  // card MEM1
    (void)registered;
    std::lock_guard<std::mutex> lock(m);
    auto it = cache.find(g.get());
    if (it != cache.end() && !it->second.first.expired() && it->second.first.lock() == g) return it->second.second;
    for (auto e = cache.begin(); e != cache.end();) e = e->second.first.expired() ? cache.erase(e) : std::next(e);
    auto ws = std::make_shared<std::vector<WireSamples>>();
    const auto pts = subdControlPoints(*s);
    for (const auto& [a, b] : subdNetEdges(*s)) {
        WireSamples w;
        w.pts = {pts[size_t(a)], pts[size_t(b)]};
        w.curve = std::make_shared<ON_LineCurve>(w.pts[0], w.pts[1]);
        w.exact = true;
        ws->push_back(std::move(w));
    }
    cache[g.get()] = {g, ws};
    return ws;
}

std::shared_ptr<const ON_Geometry> cachedSubDVertexCloud(const Document& doc, const Object& o)
{
    if (!ON_SubD::Cast(o.geometry.get())) return nullptr;
    struct Entry {
        std::weak_ptr<const ON_Geometry> g;
        unsigned generation = 0;
        std::shared_ptr<const ON_Geometry> cloud;
    };
    static std::mutex m;
    static std::map<std::pair<const ON_Geometry*, bool>, Entry> cache;
    const bool net = subdNetShown(doc, o);
    std::lock_guard<std::mutex> lock(m);
    const auto key = std::make_pair(o.geometry.get(), net);
    auto it = cache.find(key);
    if (it != cache.end() && it->second.g.lock() == o.geometry && it->second.generation == subdViewGeneration()) return it->second.cloud;
    for (auto e = cache.begin(); e != cache.end();) e = e->second.g.expired() ? cache.erase(e) : std::next(e);
    auto cloud = std::make_shared<ON_PointCloud>();
    for (const auto& [id, p] : subdVertexPoints(doc, o)) cloud->AppendPoint(p);
    cache[key] = {o.geometry, subdViewGeneration(), cloud};
    return cloud;
}

ON_Plane frameFromUpAndAlong(const ON_3dVector& up0, const ON_3dVector& along)
{
    ON_3dVector z = up0;
    if (!z.Unitize()) return ON_Plane::UnsetPlane;
    ON_3dVector x = along - (along * z) * z;
    if (!x.Unitize()) {
        // Along Z itself: any direction across it, from the world axes.
        const ON_3dVector w = std::abs(z.z) < 0.9 ? ON_3dVector::ZAxis : ON_3dVector::XAxis;
        x = w - (w * z) * z;
        if (!x.Unitize()) return ON_Plane::UnsetPlane;
    }
    const ON_3dVector y = ON_CrossProduct(z, x);
    return ON_Plane(ON_3dPoint::Origin, x, y);
}

namespace {

ON_3dVector controlFaceNormal(const ON_SubDFace* f)
{
    // Newell's normal of the control face (its points in order).
    ON_3dVector n(0, 0, 0);
    const unsigned c = f->EdgeCount();
    for (unsigned i = 0; i < c; ++i) {
        if (!f->Vertex(i) || !f->Vertex((i + 1) % c)) continue;
        const ON_3dPoint a = f->Vertex(i)->ControlNetPoint(), b = f->Vertex((i + 1) % c)->ControlNetPoint();
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    n.Unitize();
    return n;
}

}  // namespace

ON_Plane subdPartFrame(const Document& doc)
{
    const auto parts = doc.subdParts();
    if (parts.size() != 1 || parts[0].kind == SubDPartVertex) return ON_Plane::UnsetPlane;
    const Object* o = doc.find(parts[0].id);
    const auto* s = o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
    if (!s) return ON_Plane::UnsetPlane;
    if (parts[0].kind == SubDPartFace) {
        const ON_SubDFace* f = s->FaceFromId(parts[0].comp);
        if (!f || f->EdgeCount() < 3 || !f->Vertex(0) || !f->Vertex(1)) return ON_Plane::UnsetPlane;
        return frameFromUpAndAlong(controlFaceNormal(f), f->Vertex(1)->ControlNetPoint() - f->Vertex(0)->ControlNetPoint());
    }
    const ON_SubDEdge* e = s->EdgeFromId(parts[0].comp);
    if (!e || !e->Vertex(0) || !e->Vertex(1)) return ON_Plane::UnsetPlane;
    const ON_3dVector along = e->Vertex(1)->ControlNetPoint() - e->Vertex(0)->ControlNetPoint();
    ON_3dVector up(0, 0, 0);
    for (unsigned k = 0; k < e->FaceCount(); ++k)
        if (const ON_SubDFace* f = e->Face(k)) up += controlFaceNormal(f);
    if (up.Length() < 1e-12) {
        // No faces (or they cancel): Z across the edge, as near world Z as can be.
        ON_3dVector a = along;
        if (!a.Unitize()) return ON_Plane::UnsetPlane;
        up = ON_3dVector::ZAxis - (ON_3dVector::ZAxis * a) * a;
        if (up.Length() < 1e-9) up = ON_3dVector::YAxis - (ON_3dVector::YAxis * a) * a;
    }
    // X along the edge, Z the faces' normal made square to it.
    ON_3dVector x = along;
    if (!x.Unitize()) return ON_Plane::UnsetPlane;
    ON_3dVector z = up - (up * x) * x;
    if (!z.Unitize()) return ON_Plane::UnsetPlane;
    return ON_Plane(ON_3dPoint::Origin, x, ON_CrossProduct(z, x));
}

std::vector<SubDPart> subdPartsInRect(const Document& doc, const Projector& project, const ON_2dPoint& a, const ON_2dPoint& b,
                                      bool crossing, unsigned kinds)
{
    const double x0 = std::min(a.x, b.x), x1 = std::max(a.x, b.x), y0 = std::min(a.y, b.y), y1 = std::max(a.y, b.y);
    std::vector<SubDPart> out;
    for (const Object& o : doc.objects()) {
        if (!doc.isSelectable(o) || !ON_SubD::Cast(o.geometry.get())) continue;
        const auto shown = cachedSubDShown(o.geometry);
        if (!shown) continue;
        if (kinds & SubDPickVertices)
            for (const auto& [id, p] : subdVertexPoints(doc, o))
                if (inRect(project(p), x0, y0, x1, y1)) out.push_back({o.id, SubDPartVertex, id});
        if (kinds & SubDPickEdges) {
            std::map<unsigned, std::pair<bool, bool>> e;  // all inside, any touching
            for (size_t w = 0; w < shown->wire.size() && w < shown->wireOwner.size(); ++w) {
                auto& [all, any] = e.try_emplace(shown->wireOwner[w], true, false).first->second;
                const auto& pl = shown->wire[w];
                for (size_t i = 0; i < pl.size(); ++i) {
                    const ON_2dPoint p = project(pl[i]);
                    all = all && inRect(p, x0, y0, x1, y1);
                    if (i + 1 < pl.size() && segTouchesRect(p, project(pl[i + 1]), x0, y0, x1, y1)) any = true;
                }
            }
            for (const auto& [id, f] : e)
                if (crossing ? f.second : f.first) out.push_back({o.id, SubDPartEdge, id});
        }
        if (kinds & SubDPickFaces) {
            const ON_Mesh& m = shown->mesh;
            std::map<unsigned, std::pair<bool, bool>> fs;
            for (int fi = 0; fi < m.m_F.Count() && size_t(fi) < shown->faceOwner.size(); ++fi) {
                auto& [all, any] = fs.try_emplace(shown->faceOwner[size_t(fi)], true, false).first->second;
                const ON_MeshFace& F = m.m_F[fi];
                const int n = F.IsQuad() ? 4 : 3;
                for (int k = 0; k < n; ++k) {
                    const ON_2dPoint p = project(ON_3dPoint(m.m_V[F.vi[k]]));
                    const bool in = inRect(p, x0, y0, x1, y1);
                    all = all && in;
                    any = any || in;
                }
            }
            for (const auto& [id, f] : fs)
                if (crossing ? f.second : f.first) out.push_back({o.id, SubDPartFace, id});
        }
    }
    return out;
}

std::vector<SubDPart> subdPartsInRegion(const Document& doc, const Projector& project,
                                        const std::function<bool(const ON_2dPoint&)>& inside,
                                        const std::function<bool(const ON_2dPoint&, const ON_2dPoint&)>& crosses, bool crossing,
                                        unsigned kinds)
{
    std::vector<SubDPart> out;
    for (const Object& o : doc.objects()) {
        if (!doc.isSelectable(o) || !ON_SubD::Cast(o.geometry.get())) continue;
        const auto shown = cachedSubDShown(o.geometry);
        if (!shown) continue;
        if (kinds & SubDPickVertices)
            for (const auto& [id, p] : subdVertexPoints(doc, o))
                if (inside(project(p))) out.push_back({o.id, SubDPartVertex, id});
        if (kinds & SubDPickEdges) {
            std::map<unsigned, std::pair<bool, bool>> e;  // all inside, any touching
            for (size_t w = 0; w < shown->wire.size() && w < shown->wireOwner.size(); ++w) {
                auto& [all, any] = e.try_emplace(shown->wireOwner[w], true, false).first->second;
                const auto& pl = shown->wire[w];
                for (size_t i = 0; i < pl.size(); ++i) {
                    const ON_2dPoint p = project(pl[i]);
                    const bool in = inside(p);
                    all = all && in;
                    any = any || in;
                    if (i + 1 < pl.size() && crosses(p, project(pl[i + 1]))) {
                        any = true;
                        all = false;
                    }
                }
            }
            for (const auto& [id, f] : e)
                if (crossing ? f.second : f.first) out.push_back({o.id, SubDPartEdge, id});
        }
        if (kinds & SubDPickFaces) {
            const ON_Mesh& m = shown->mesh;
            std::map<unsigned, std::pair<bool, bool>> fs;
            for (int fi = 0; fi < m.m_F.Count() && size_t(fi) < shown->faceOwner.size(); ++fi) {
                auto& [all, any] = fs.try_emplace(shown->faceOwner[size_t(fi)], true, false).first->second;
                const ON_MeshFace& F = m.m_F[fi];
                const int n = F.IsQuad() ? 4 : 3;
                for (int k = 0; k < n; ++k) {
                    const bool in = inside(project(ON_3dPoint(m.m_V[F.vi[k]])));
                    all = all && in;
                    any = any || in;
                }
            }
            for (const auto& [id, f] : fs)
                if (crossing ? f.second : f.first) out.push_back({o.id, SubDPartFace, id});
        }
    }
    return out;
}

void subdPartShape(const std::shared_ptr<const ON_Geometry>& g, const SubDPart& part, std::vector<std::vector<ON_3dPoint>>& lines,
                   std::vector<ON_3dPoint>& dots)
{
    const auto* s = g ? ON_SubD::Cast(g.get()) : nullptr;
    const auto shown = cachedSubDShown(g);
    if (!s || !shown) return;
    if (part.kind == SubDPartVertex) {
        for (const auto& [id, p] : shown->vertices)
            if (id == part.comp) dots.push_back(p);
    } else if (part.kind == SubDPartEdge) {
        for (size_t w = 0; w < shown->wire.size() && w < shown->wireOwner.size(); ++w)
            if (shown->wireOwner[w] == part.comp) lines.push_back(shown->wire[w]);
    } else if (const ON_SubDFace* f = s->FaceFromId(part.comp)) {
        // Its outline, drawn a little inside it (so a face reads apart from its edges).
        std::vector<ON_3dPoint> outline;
        for (unsigned k = 0; k < f->EdgeCount(); ++k) {
            const ON_SubDEdge* e = f->Edge(k);
            if (!e) continue;
            const bool forward = f->EdgePtr(k).EdgeDirection() == 0;
            for (size_t w = 0; w < shown->wire.size() && w < shown->wireOwner.size(); ++w) {
                if (shown->wireOwner[w] != e->m_id) continue;
                std::vector<ON_3dPoint> pl = shown->wire[w];
                // The wire runs from the edge's first vertex to its second.
                if (!forward) std::reverse(pl.begin(), pl.end());
                outline.insert(outline.end(), pl.begin() + (outline.empty() ? 0 : 1), pl.end());
            }
        }
        if (outline.size() < 3) return;
        ON_3dPoint c(0, 0, 0);
        for (const auto& p : outline) c += p;
        c = c / double(outline.size());
        for (auto& p : outline) p = c + 0.88 * (p - c);
        outline.push_back(outline.front());
        lines.push_back(outline);
    }
}

std::vector<PreviewMarks> subdPartMarks(const Document& doc)
{
    std::vector<PreviewMarks> out;
    const auto parts = doc.subdParts();
    if (parts.empty()) return out;
    PreviewMarks m;
    m.color = ON_Color(255, 210, 0);
    m.width = 3.0f;
    for (const SubDPart& p : parts) {
        const Object* o = doc.find(p.id);
        if (!o) continue;
        if (p.kind == SubDPartVertex) {  // where it is picked (subdVertexPoints)
            for (const auto& [id, at] : subdVertexPoints(doc, *o))
                if (id == p.comp) m.dots.push_back(at);
            continue;
        }
        std::vector<std::vector<ON_3dPoint>> lines;
        subdPartShape(o->geometry, p, lines, m.dots);
        for (const auto& l : lines) m.curves.push_back(polyline(l));
    }
    out.push_back(std::move(m));
    return out;
}

PreviewMarks subdHoverMarks(const Document& doc, const SubDPart& part)
{
    PreviewMarks m;
    m.color = ON_Color(110, 180, 255);
    m.width = 3.0f;
    const Object* o = doc.find(part.id);
    if (!o) return m;
    if (part.kind == SubDPartVertex) {
        for (const auto& [id, at] : subdVertexPoints(doc, *o))
            if (id == part.comp) m.dots.push_back(at);
        return m;
    }
    std::vector<std::vector<ON_3dPoint>> lines;
    subdPartShape(o->geometry, part, lines, m.dots);
    for (const auto& l : lines) m.curves.push_back(polyline(l));
    return m;
}

// ---- loops and rings

std::vector<unsigned> subdEdgeLoop(const ON_SubD& s, unsigned edgeId)
{
    const SubDIndex x = subdIndex(s);
    const auto [a0, b0] = x.edge(edgeId);
    if (a0 < 0) return {};
    const SubDNet net = subdNet(s);
    std::set<unsigned> out{edgeId};
    auto walk = [&](int a, int b) {
        for (size_t guard = 0; guard < net.pts.size() + 2; ++guard) {
            bool closed = false;
            const auto n = neighboursInOrder(net, b, closed);
            const auto it = std::find(n.begin(), n.end(), a);
            if (it == n.end()) return;
            const size_t i = size_t(it - n.begin());
            int next = -1;
            if (closed && n.size() == 4) next = n[(i + 2) % 4];
            else if (!closed && n.size() >= 2 && (i == 0 || i + 1 == n.size()) && net.isBoundary(a, b))
                next = i == 0 ? n.back() : n.front();  // along the open edge
            if (next < 0) return;
            const unsigned id = x.edgeId(b, next);
            if (!id || !out.insert(id).second) return;
            a = b, b = next;
        }
    };
    walk(a0, b0);
    walk(b0, a0);
    return {out.begin(), out.end()};
}

std::vector<unsigned> subdEdgeRing(const ON_SubD& s, unsigned edgeId)
{
    const SubDIndex x = subdIndex(s);
    const auto [a0, b0] = x.edge(edgeId);
    if (a0 < 0) return {};
    const SubDNet net = subdNet(s);
    std::set<unsigned> out{edgeId};
    std::set<int> seenFaces;
    auto walk = [&](int a, int b, int f) {
        while (f >= 0 && seenFaces.insert(f).second) {
            const auto& F = net.faces[size_t(f)];
            if (F.size() != 4) return;
            const int i = int(std::find(F.begin(), F.end(), a) - F.begin());
            int na, nb;
            if (F[size_t((i + 1) % 4)] == b) na = F[size_t((i + 3) % 4)], nb = F[size_t((i + 2) % 4)];
            else na = F[size_t((i + 1) % 4)], nb = F[size_t((i + 2) % 4)];
            const unsigned id = x.edgeId(na, nb);
            if (!id || !out.insert(id).second) return;
            int next = -1;
            for (const auto& [g, p] : net.facesOf(na, nb))
                if (g != f) next = g;
            a = na, b = nb, f = next;
        }
    };
    for (const auto& [f, p] : net.facesOf(a0, b0)) walk(a0, b0, f);
    return {out.begin(), out.end()};
}

std::vector<unsigned> subdFaceLoop(const ON_SubD& s, unsigned face1, unsigned face2)
{
    const SubDIndex x = subdIndex(s);
    const int f1 = x.face(face1), f2 = x.face(face2);
    if (f1 < 0 || f2 < 0) return {};
    const SubDNet net = subdNet(s);
    // The edge they share.
    int a = -1, b = -1;
    const auto& F1 = net.faces[size_t(f1)];
    for (size_t i = 0; i < F1.size(); ++i) {
        const int u = F1[i], w = F1[(i + 1) % F1.size()];
        for (const auto& [g, p] : net.facesOf(u, w))
            if (g == f2) a = u, b = w;
    }
    if (a < 0) return {};
    std::set<int> faces{f1, f2};
    // From a face entered over edge a-b, on out over the opposite edge.
    auto walk = [&](int f, int u, int w) {
        while (true) {
            const auto& F = net.faces[size_t(f)];
            if (F.size() != 4) return;
            const int i = int(std::find(F.begin(), F.end(), u) - F.begin());
            int nu, nw;
            if (F[size_t((i + 1) % 4)] == w) nu = F[size_t((i + 3) % 4)], nw = F[size_t((i + 2) % 4)];
            else nu = F[size_t((i + 1) % 4)], nw = F[size_t((i + 2) % 4)];
            int next = -1;
            for (const auto& [g, p] : net.facesOf(nu, nw))
                if (g != f) next = g;
            if (next < 0 || !faces.insert(next).second) return;
            f = next, u = nu, w = nw;
        }
    };
    walk(f2, a, b);
    walk(f1, a, b);
    std::vector<unsigned> out;
    for (int f : faces) out.push_back(x.faceIds[size_t(f)]);
    return out;
}

std::vector<unsigned> subdEdgesOfType(const ON_SubD& s, int type)
{
    std::vector<unsigned> out;
    ON_SubDEdgeIterator eit(s);
    for (const ON_SubDEdge* e = eit.FirstEdge(); e; e = eit.NextEdge()) {
        const bool take = type == 0 || (type == 1 && e->FaceCount() == 1) || (type == 2 && e->FaceCount() == 2 && e->IsCrease());
        if (take) out.push_back(e->m_id);
    }
    std::sort(out.begin(), out.end());
    return out;
}

}  // namespace dn

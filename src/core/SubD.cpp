// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SubD.h"

#include "core/SubDModes.h"
#include "SubDNet.h"
#include "core/CacheRegistry.h"  // card MEM1


#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <functional>
#include <mutex>
#include <optional>
#include <set>

#include "core/Document.h"
#include "core/MeshPrimitives.h"
#include "core/Rebuild.h"
#include "core/SubDSymmetry.h"
#include "core/SubDFollow.h"
#include "core/SubDView.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

// The vertices of a level, in the order of their ids (the same in a copy).
std::vector<const ON_SubDVertex*> verticesById(const ON_SubD& s)
{
    std::vector<const ON_SubDVertex*> out;
    ON_SubDVertexIterator vit(s);
    for (const ON_SubDVertex* v = vit.FirstVertex(); v; v = vit.NextVertex()) out.push_back(v);
    std::sort(out.begin(), out.end(), [](const ON_SubDVertex* a, const ON_SubDVertex* b) { return a->m_id < b->m_id; });
    return out;
}

const ON_SubDEdge* edgeBetween(const ON_SubDVertex* a, const ON_SubDVertex* b)
{
    if (!a || !b) return nullptr;
    for (unsigned i = 0; i < a->EdgeCount(); ++i) {
        const ON_SubDEdge* e = a->Edge(i);
        if (e && ((e->Vertex(0) == a && e->Vertex(1) == b) || (e->Vertex(0) == b && e->Vertex(1) == a))) return e;
    }
    return nullptr;
}

bool faceHas(const ON_SubDFace* f, const ON_SubDVertex* v)
{
    for (unsigned i = 0; f && i < f->EdgeCount(); ++i)
        if (f->Vertex(i) == v) return true;
    return false;
}

// The face of the next level at corner `c` (a next-level vertex) that has the face point `fp`.
const ON_SubDFace* childFace(const ON_SubDVertex* c, const ON_SubDVertex* fp)
{
    for (unsigned i = 0; c && i < c->FaceCount(); ++i)
        if (faceHas(c->Face(i), fp)) return c->Face(i);
    return nullptr;
}

// A face's normal from its control points (Newell's way, so it holds for non-planar faces too).
ON_3dVector netNormal(const ON_SubDFace* f)
{
    ON_3dVector n(0, 0, 0);
    const unsigned c = f->EdgeCount();
    for (unsigned i = 0; i < c; ++i) {
        const ON_3dPoint a = f->Vertex(i)->ControlNetPoint(), b = f->Vertex((i + 1) % c)->ControlNetPoint();
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    n.Unitize();
    return n;
}

using SubDDisplay = SubDShown;

// The limit mesh and the limit curves under the level-zero edges, from one subdivision.
SubDDisplay smoothDisplay(const ON_SubD& src, int levels, bool wantWire)
{
    SubDDisplay out;
    ON_SubD s(src);
    std::vector<std::pair<const ON_SubDVertex*, const ON_SubDVertex*>> edges0;
    std::vector<unsigned> edgeIds0;
    if (wantWire) {
        ON_SubDEdgeIterator eit(s);
        for (const ON_SubDEdge* e = eit.FirstEdge(); e; e = eit.NextEdge()) {
            edges0.push_back({e->Vertex(0), e->Vertex(1)});
            edgeIds0.push_back(e->m_id);
        }
        // The level-zero vertices' limit points, for picking them (docs/commands/subd_select.md).
        for (const ON_SubDVertex* v : verticesById(s)) out.vertices.push_back({v->m_id, v->SurfacePoint()});
    }
    if (levels > 0 && !s.GlobalSubdivide(unsigned(levels))) levels = 0;
    // Each vertex once per side of a crease: the copies of a vertex and their normals.
    std::map<const ON_SubDVertex*, std::vector<int>> copies;
    ON_Mesh& m = out.mesh;
    auto vertexFor = [&](const ON_SubDVertex* v, const ON_SubDFace* f, const ON_3dVector& faceDir) {
        ON_3dVector n = v->SurfaceNormal(f, true);
        if (!n.IsValid() || n.IsZero()) n = faceDir;
        if (n * faceDir < 0) n = -n;
        auto& list = copies[v];
        for (int k : list)
            if (ON_3dVector(m.m_N[k]) * n > 0.9995) return k;
        const int k = m.m_V.Count();
        m.SetVertex(k, v->SurfacePoint());
        m.SetVertexNormal(k, n);
        list.push_back(k);
        return k;
    };
    ON_SubDFaceIterator fit(s);
    int fi = 0;
    for (const ON_SubDFace* f = fit.FirstFace(); f; f = fit.NextFace()) {
        const unsigned c = f->EdgeCount();
        if (c < 3) continue;
        const ON_3dVector dir = netNormal(f);
        std::vector<int> ix;
        for (unsigned i = 0; i < c; ++i) ix.push_back(vertexFor(f->Vertex(i), f, dir));
        const unsigned owner = levels > 0 ? f->m_level_zero_face_id : f->m_id;
        if (c == 4) m.SetQuad(fi++, ix[0], ix[1], ix[2], ix[3]), out.faceOwner.push_back(owner);
        else if (c == 3) m.SetTriangle(fi++, ix[0], ix[1], ix[2]), out.faceOwner.push_back(owner);
        else {
            // Only at level zero (a subdivided net is all quads): a fan from its middle.
            ON_3dPoint mid(0, 0, 0);
            for (unsigned i = 0; i < c; ++i) mid += f->Vertex(i)->SurfacePoint();
            mid = mid / double(c);
            const int k = m.m_V.Count();
            m.SetVertex(k, mid);
            m.SetVertexNormal(k, dir);
            for (unsigned i = 0; i < c; ++i) m.SetTriangle(fi++, ix[i], ix[(i + 1) % c], k), out.faceOwner.push_back(owner);
        }
    }
    m.ComputeFaceNormals();
    if (wantWire) {
        for (size_t ei = 0; ei < edges0.size(); ++ei) {
            const auto& [a, b] = edges0[ei];
            std::vector<const ON_SubDVertex*> chain{a, b};
            for (int l = 0; l < levels; ++l) {
                std::vector<const ON_SubDVertex*> next;
                for (size_t i = 0; i + 1 < chain.size(); ++i) {
                    const ON_SubDEdge* e = edgeBetween(chain[i], chain[i + 1]);
                    if (!e || !chain[i]->m_subd_point1 || !e->m_subd_point1) {
                        next.clear();
                        break;
                    }
                    next.push_back(chain[i]->m_subd_point1);
                    next.push_back(e->m_subd_point1);
                }
                if (next.empty() || !chain.back()->m_subd_point1) {
                    chain.clear();
                    break;
                }
                next.push_back(chain.back()->m_subd_point1);
                chain = std::move(next);
            }
            if (chain.size() < 2) continue;
            std::vector<ON_3dPoint> pts;
            for (const ON_SubDVertex* v : chain) pts.push_back(v->SurfacePoint());
            out.wire.push_back(std::move(pts));
            out.wireOwner.push_back(edgeIds0[ei]);
        }
    }
    return out;
}

SubDDisplay flatDisplay(const ON_SubD& s)
{
    SubDDisplay out;
    out.mesh = subdControlNetMesh(s, &out.faceOwner);
    const auto pts = subdControlPoints(s);
    for (const auto& [a, b] : subdNetEdges(s)) out.wire.push_back({pts[size_t(a)], pts[size_t(b)]});
    // Which control edge and vertex each piece belongs to (the same order the net's edges were made in).
    ON_SubDEdgeIterator eit(s);
    for (const ON_SubDEdge* e = eit.FirstEdge(); e; e = eit.NextEdge()) out.wireOwner.push_back(e->m_id);
    for (const ON_SubDVertex* v : verticesById(s)) out.vertices.push_back({v->m_id, v->ControlNetPoint()});
    return out;
}

// `seed`: what shows `g`, when it is known without making it. `look`: only what is there already.
std::shared_ptr<const SubDDisplay> cachedDisplay(const std::shared_ptr<const ON_Geometry>& g, std::shared_ptr<const SubDDisplay> seed = nullptr,
                                                 bool look = false)
{
    const auto* s = g ? ON_SubD::Cast(g.get()) : nullptr;
    if (!s) return nullptr;
    static std::mutex m;
    static std::map<const ON_Geometry*, std::pair<std::weak_ptr<const ON_Geometry>, std::shared_ptr<const SubDDisplay>>> cache;
    static const bool registered = registerCache([](bool sw) {  // card MEM1
        return sweepWeakMap("SubD shown", m, cache, sw, [](const std::shared_ptr<const SubDDisplay>& d) { return d ? size_t(d->mesh.SizeOf()) : size_t(0); }, false);
    });
    (void)registered;
    // Made again when the SubD panel's level changes (docs/commands/subd_panel_display.md).
    static unsigned madeAt = 0;
    std::lock_guard<std::mutex> lock(m);
    if (madeAt != subdViewGeneration()) cache.clear(), madeAt = subdViewGeneration();
    auto it = cache.find(g.get());
    if (it != cache.end() && !it->second.first.expired() && it->second.first.lock() == g) return it->second.second;
    if (look) return nullptr;
    for (auto e = cache.begin(); e != cache.end();) e = e->second.first.expired() ? cache.erase(e) : std::next(e);
    auto d = seed ? seed : std::make_shared<const SubDDisplay>(subdDrawnSmooth(*s) ? smoothDisplay(*s, subdDisplayLevels(*s), true) : flatDisplay(*s));
    cache[g.get()] = {g, d};
    return d;
}

// ---- making

// Edges of the net whose two faces turn by more than `degrees` made creases.
void creaseSharpEdges(ON_SubD& s, double degrees)
{
    const double c = std::cos(degrees * ON_PI / 180.0);
    ON_SimpleArray<ON_SubDComponentPtr> list;
    ON_SubDEdgeIterator eit(s);
    for (const ON_SubDEdge* e = eit.FirstEdge(); e; e = eit.NextEdge()) {
        if (e->FaceCount() != 2 || e->IsCrease()) continue;
        if (netNormal(e->Face(0)) * netNormal(e->Face(1)) < c) list.Append(ON_SubDComponentPtr::Create(e));
    }
    if (list.Count()) s.SetEdgeTags(list, ON_SubDEdgeTag::Crease);
    // Where three or more creases meet, a corner (the point stays where it is).
    ON_SimpleArray<ON_SubDComponentPtr> corners;
    ON_SubDVertexIterator vit(s);
    for (const ON_SubDVertex* v = vit.FirstVertex(); v; v = vit.NextVertex()) {
        unsigned creases = 0;
        for (unsigned i = 0; i < v->EdgeCount(); ++i) creases += v->Edge(i) && v->Edge(i)->IsCrease() ? 1 : 0;
        if (creases >= 3 && !v->IsCorner()) corners.Append(ON_SubDComponentPtr::Create(v));
    }
    if (corners.Count()) s.SetVertexTags(corners.Array(), size_t(corners.Count()), ON_SubDVertexTag::Corner);
    s.UpdateAllTagsAndSectorCoefficients(true);
}

// The corners of open edges (a point on one face only) kept as corners, so an open sheet's corners stay sharp whatever
// the Corners option (the user, 2026-11-15: a SubD made NURBS and back had its corners rounded off).
void keepOpenCorners(ON_SubD& s)
{
    ON_SimpleArray<ON_SubDComponentPtr> corners;
    ON_SubDVertexIterator vit(s);
    for (const ON_SubDVertex* v = vit.FirstVertex(); v; v = vit.NextVertex())
        if (v->FaceCount() == 1 && v->EdgeCount() == 2 && !v->IsCorner()) corners.Append(ON_SubDComponentPtr::Create(v));
    if (corners.Count()) s.SetVertexTags(corners.Array(), size_t(corners.Count()), ON_SubDVertexTag::Corner);
    s.UpdateAllTagsAndSectorCoefficients(true);
}

// Moves the control points so the smooth surface runs through each vertex's place as made (its "target"): a few
// rounds of moving every point by how far its limit point is from its target. The limit point is a weighted mean of
// the point and its neighbours with the point's own weight the largest, so the rounds settle quickly.
void fitToNet(ON_SubD& s, int rounds = 16)
{
    auto vs = verticesById(s);
    std::vector<ON_3dPoint> target;
    for (const ON_SubDVertex* v : vs) target.push_back(v->ControlNetPoint());
    for (int r = 0; r < rounds; ++r) {
        std::vector<ON_3dPoint> next;
        double worst = 0;
        for (size_t i = 0; i < vs.size(); ++i) {
            const ON_3dVector d = target[i] - vs[i]->SurfacePoint();
            worst = std::max(worst, d.Length());
            next.push_back(vs[i]->ControlNetPoint() + d);
        }
        for (size_t i = 0; i < vs.size(); ++i) const_cast<ON_SubDVertex*>(vs[i])->SetControlNetPoint(next[i], true);
        s.ClearEvaluationCache();
        if (worst < 1e-9) break;
    }
}

std::unique_ptr<ON_SubD> fromNet(const ON_Mesh& net, const ON_SubDFromMeshParameters& p)
{
    std::unique_ptr<ON_SubD> s(ON_SubD::CreateFromMesh(&net, &p, nullptr));
    if (!s || s->FaceCount() == 0) return nullptr;
    s->UpdateAllTagsAndSectorCoefficients(true);
    s->ClearEvaluationCache();
    return s;
}

// Card 39B2: the rims of a round shape's caps creased, and only they: the edges between a cap face (its net normal
// along the axis) and a face that is not one. Before, every edge sharper than 60 degrees was creased, so a 3- or
// 4-around side had creased upright edges too, and a 6-around one (its sides exactly 60 degrees apart) some of them
// by rounding: the fit then pulled the hexagon out of shape (list_faces gave a side face's normal at 41 degrees, not 30).
void creaseCapRims(ON_SubD& s, ON_3dVector axis)
{
    if (!axis.Unitize()) return;
    auto cap = [&](const ON_SubDFace* f) { return f && std::abs(netNormal(f) * axis) > 0.9999; };
    ON_SimpleArray<ON_SubDComponentPtr> list;
    ON_SubDEdgeIterator eit(s);
    for (const ON_SubDEdge* e = eit.FirstEdge(); e; e = eit.NextEdge()) {
        if (e->FaceCount() != 2 || e->IsCrease()) continue;
        if (cap(e->Face(0)) != cap(e->Face(1))) list.Append(ON_SubDComponentPtr::Create(e));
    }
    if (list.Count()) s.SetEdgeTags(list, ON_SubDEdgeTag::Crease);
    s.UpdateAllTagsAndSectorCoefficients(true);
}

std::unique_ptr<ON_SubD> roundShape(std::unique_ptr<ON_Mesh> net, double creaseDegrees, const ON_3dVector* capAxis = nullptr)
{
    if (!net) return nullptr;
    auto s = fromNet(*net, ON_SubDFromMeshParameters::Smooth);
    if (!s) return nullptr;
    if (capAxis) creaseCapRims(*s, *capAxis);
    else if (creaseDegrees > 0) creaseSharpEdges(*s, creaseDegrees);
    fitToNet(*s);
    return s;
}

// A cube's net (each side `n` x `n` faces) put on the unit sphere round the origin.
std::unique_ptr<ON_Mesh> quadSphereNet(int n)
{
    const double h = 1.0;
    std::array<ON_3dPoint, 8> c = {ON_3dPoint(-h, -h, -h), ON_3dPoint(h, -h, -h), ON_3dPoint(h, h, -h), ON_3dPoint(-h, h, -h),
                                   ON_3dPoint(-h, -h, h),  ON_3dPoint(h, -h, h),  ON_3dPoint(h, h, h),  ON_3dPoint(-h, h, h)};
    auto m = meshBox(c, n, n, n);
    if (!m) return nullptr;
    for (int i = 0; i < m->m_V.Count(); ++i) {
        ON_3dVector v(m->m_V[i]);
        v.Unitize();
        m->SetVertex(i, ON_3dPoint(v));
    }
    m->m_N.Destroy();
    m->m_FN.Destroy();
    m->CombineIdenticalVertices(true, true);
    return m;
}

}  // namespace

bool subdShownSmooth(const ON_SubD& s) { return s.SubDAppearance() != ON_SubDComponentLocation::ControlNet; }

bool subdDrawnSmooth(const ON_SubD& s) { return subdShownSmooth(s) && subdView().level != 0; }

std::unique_ptr<ON_SubD> subdWithAppearanceToggled(const ON_SubD& s)
{
    auto out = std::make_unique<ON_SubD>(s);
    out->SetSubDAppearance(subdShownSmooth(s) ? ON_SubDComponentLocation::ControlNet : ON_SubDComponentLocation::Surface);
    return out;
}

double subdControlQuads(const ON_SubD& s)
{
    unsigned quads = 0;
    ON_SubDFaceIterator fit(s);
    for (const ON_SubDFace* f = fit.FirstFace(); f; f = fit.NextFace()) quads += f->EdgeCount() == 4 ? 1 : f->EdgeCount();
    return double(quads);
}

int subdDisplayLevels(const ON_SubD& s)
{
    // 修正 2026-11-24 (the user: a SubD of 5152 faces from Rhino looked faceted, its lines polylines): 25,000 quads
    // allowed one level for any net past about 1,500 faces; now up to 400,000 (the GPU draws millions).
    // 修正 2026-12-23: and all the SubDs shown together within a total (subdBudget, core/SubDView.h): a level set in
    // the SubD panel as before while they fit.
    return subdLevelsFor(subdControlQuads(s));
}

bool updateSubDBudget(const Document& doc)
{
    // Worked out again only when the document or the panel's level changed (every frame asks).
    static const Document* lastDoc = nullptr;
    static unsigned long lastChanges = 0;
    static int lastLevel = -2;
    static std::map<const ON_Geometry*, std::pair<std::weak_ptr<const ON_Geometry>, double>> counted;  // a SubD's quads, counted once
    if (lastDoc == &doc && lastChanges == doc.changeCount() && lastLevel == subdView().level) return false;
    lastDoc = &doc, lastChanges = doc.changeCount(), lastLevel = subdView().level;
    std::vector<double> quads;
    std::map<const ON_Geometry*, std::pair<std::weak_ptr<const ON_Geometry>, double>> kept;
    for (const Object& o : doc.objects()) {
        const auto* s = ON_SubD::Cast(o.geometry.get());
        if (!s || !doc.isVisible(o) || !subdShownSmooth(*s)) continue;
        double q = 0;
        if (auto it = counted.find(o.geometry.get()); it != counted.end() && it->second.first.lock() == o.geometry) q = it->second.second;
        else q = subdControlQuads(*s);
        kept[o.geometry.get()] = {o.geometry, q};
        quads.push_back(q);
    }
    counted.swap(kept);
    return setSubDShownQuads(quads);
}

ON_Mesh subdSurfaceMesh(const ON_SubD& s, int levels)
{
    return smoothDisplay(s, levels < 0 ? subdDisplayLevels(s) : levels, false).mesh;
}

ON_Mesh subdControlNetMesh(const ON_SubD& s, std::vector<unsigned>* owners)
{
    ON_Mesh m;
    auto vs = verticesById(s);
    std::map<const ON_SubDVertex*, int> index;
    for (const ON_SubDVertex* v : vs) {
        index[v] = m.m_V.Count();
        m.SetVertex(m.m_V.Count(), v->ControlNetPoint());
    }
    // A closed SubD wound inside out (its faces' normals pointing in: shells offset before card CMDFIX2) has its
    // outside on the other side of its faces.
    double outside = 1;
    if (s.IsSolid()) {
        double volume = 0;
        ON_SubDFaceIterator vit(s);
        for (const ON_SubDFace* f = vit.FirstFace(); f; f = vit.NextFace())
            for (unsigned i = 1; i + 1 < f->EdgeCount(); ++i) {
                const ON_3dVector a = f->Vertex(0)->ControlNetPoint() - ON_3dPoint::Origin, b = f->Vertex(i)->ControlNetPoint() - ON_3dPoint::Origin,
                                  c = f->Vertex(i + 1)->ControlNetPoint() - ON_3dPoint::Origin;
                volume += a * ON_CrossProduct(b, c);
            }
        if (volume < 0) outside = -1;
    }
    ON_SubDFaceIterator fit(s);
    int fi = 0;
    unsigned last = 0;
    for (const ON_SubDFace* f = fit.FirstFace(); f; f = fit.NextFace()) {
        if (owners) owners->resize(size_t(fi), last);  // the pieces of the face before
        last = f->m_id;
        const unsigned c = f->EdgeCount();
        std::vector<int> ix;
        for (unsigned i = 0; i < c; ++i) ix.push_back(index[f->Vertex(i)]);
        // Corners that turn inwards: cut from corner to corner, or it would be drawn past its own edge there (the user,
        // 2026-12-13).
        if (c > 3) {
            std::vector<ON_3dPoint> loop;
            for (int i : ix) loop.push_back(m.Vertex(i));
            if (const auto parts = concaveParts(loop, true); !parts.empty()) {
                for (const auto& t : parts) m.SetTriangle(fi++, ix[size_t(t[0])], ix[size_t(t[1])], ix[size_t(t[2])]);
                continue;
            }
        }
        if (c == 4) {
            // Card CMDFIX2 (13): a twisted quad is drawn as two triangles folded on one diagonal (the renderer cuts a
            // quad from its first corner: 0-2). Each side of a thin shell picked its diagonal by its corners' order, so
            // the inner side folded out through the outer one (a 2 mm OffsetSubD shell showed its inside). The quad is
            // folded on the diagonal that lies farther out (along its own normal, turned when the SubD is inside out):
            // the triangles are the quad's outer side, so the two sides of a shell only move apart.
            const ON_3dPoint p0 = m.m_V[ix[0]], p1 = m.m_V[ix[1]], p2 = m.m_V[ix[2]], p3 = m.m_V[ix[3]];
            const ON_3dVector n = ON_CrossProduct(p2 - p0, p3 - p1);  // the quad's area direction (Newell, 4 corners)
            const double rise = ((p1 + p3) * 0.5 - (p0 + p2) * 0.5) * n * outside;
            if (rise > 0) m.SetQuad(fi++, ix[1], ix[2], ix[3], ix[0]);
            else m.SetQuad(fi++, ix[0], ix[1], ix[2], ix[3]);
        } else if (c == 3) m.SetTriangle(fi++, ix[0], ix[1], ix[2]);
        else if (c > 4) {
            const int k = m.m_V.Count();
            m.SetVertex(k, f->ControlNetCenterPoint());
            for (unsigned i = 0; i < c; ++i) m.SetTriangle(fi++, ix[i], ix[(i + 1) % c], k);
        }
    }
    if (owners) owners->resize(size_t(fi), last);
    m.ComputeFaceNormals();
    m.ComputeVertexNormals();
    // Flat: every face shaded on its own.
    ON_Mesh flat;
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        const int base = flat.m_V.Count();
        const int corners = F.IsQuad() ? 4 : 3;
        for (int i = 0; i < corners; ++i) {
            flat.SetVertex(base + i, ON_3dPoint(m.m_V[F.vi[i]]));
            flat.SetVertexNormal(base + i, ON_3dVector(m.m_FN[f]));
        }
        if (corners == 4) flat.SetQuad(f, base, base + 1, base + 2, base + 3);
        else flat.SetTriangle(f, base, base + 1, base + 2);
    }
    flat.ComputeFaceNormals();
    return flat;
}

ON_Mesh subdDisplayMesh(const ON_SubD& s) { return subdDrawnSmooth(s) ? subdSurfaceMesh(s) : subdControlNetMesh(s); }

std::vector<std::vector<ON_3dPoint>> subdWire(const ON_SubD& s)
{
    return subdDrawnSmooth(s) ? smoothDisplay(s, subdDisplayLevels(s), true).wire : flatDisplay(s).wire;
}

std::shared_ptr<const SubDShown> cachedSubDShown(const std::shared_ptr<const ON_Geometry>& g) { return cachedDisplay(g); }

void seedSubDShown(const std::shared_ptr<const ON_Geometry>& g, std::shared_ptr<const SubDShown> shown)
{
    if (g && shown) cachedDisplay(g, std::move(shown));
}

void carrySubDShown(const std::shared_ptr<const ON_Geometry>& from, const std::shared_ptr<const ON_Geometry>& to, const ON_Xform& xf)
{
    const auto* a = from ? ON_SubD::Cast(from.get()) : nullptr;
    const auto* b = to ? ON_SubD::Cast(to.get()) : nullptr;
    if (!a || !b || from == to || xf.IsRigid() != 1 || subdDrawnSmooth(*a) != subdDrawnSmooth(*b)) return;
    const auto had = cachedDisplay(from, nullptr, true);
    if (!had) return;
    // the same net, each vertex where the move puts it, with the same tags and sharpness
    ON_BoundingBox box;
    const double tol = a->GetBoundingBox(box) ? 1e-9 * (1 + box.Diagonal().Length() + (xf * box.Center()).MaximumCoordinate()) : 1e-9;
    ON_SubDVertexIterator va(*a), vb(*b);
    const ON_SubDVertex *p = va.FirstVertex(), *q = vb.FirstVertex();
    for (; p && q; p = va.NextVertex(), q = vb.NextVertex())
        if (p->m_id != q->m_id || p->m_vertex_tag != q->m_vertex_tag || (xf * p->ControlNetPoint()).DistanceTo(q->ControlNetPoint()) > tol) return;
    if (p || q) return;
    ON_SubDEdgeIterator ea(*a), eb(*b);
    const ON_SubDEdge *e = ea.FirstEdge(), *f = eb.FirstEdge();
    for (; e && f; e = ea.NextEdge(), f = eb.NextEdge())
        if (e->m_id != f->m_id || e->m_edge_tag != f->m_edge_tag || !(e->Sharpness(false) == f->Sharpness(false))) return;
    if (e || f || a->FaceCount() != b->FaceCount()) return;
    auto d = std::make_shared<SubDDisplay>(*had);
    if (!d->mesh.Transform(xf)) return;
    for (auto& run : d->wire)
        for (ON_3dPoint& pt : run) pt = xf * pt;
    for (auto& v : d->vertices) v.second = xf * v.second;
    cachedDisplay(to, d);
}

SubDShown subdSmoothShown(const ON_SubD& s, int levels) { return smoothDisplay(s, std::max(0, levels), true); }

std::shared_ptr<const ON_Mesh> cachedSubDMesh(const std::shared_ptr<const ON_Geometry>& g)
{
    auto d = cachedDisplay(g);
    if (!d) return nullptr;
    return std::shared_ptr<const ON_Mesh>(d, &d->mesh);
}

std::shared_ptr<const ON_Mesh> meshOfObject(const std::shared_ptr<const ON_Geometry>& g)
{
    if (!g) return nullptr;
    if (const auto* m = ON_Mesh::Cast(g.get())) return std::shared_ptr<const ON_Mesh>(g, m);
    const auto* s = ON_SubD::Cast(g.get());
    if (!s) return nullptr;
    // The smooth surface, whichever way it is shown (kept while the geometry exists, so a plain pointer to it stays good).
    if (subdDrawnSmooth(*s)) return cachedSubDMesh(g);
    static std::mutex m;
    static std::map<const ON_Geometry*, std::pair<std::weak_ptr<const ON_Geometry>, std::shared_ptr<const ON_Mesh>>> cache;
    static unsigned madeAt = 0;
    static const bool registered = registerCache([](bool sw) {  // card MEM1
        return sweepWeakMap("SubD flat meshes", m, cache, sw, [](const std::shared_ptr<const ON_Mesh>& x) { return x ? size_t(x->SizeOf()) : size_t(0); }, false);
    });
    (void)registered;
    std::lock_guard<std::mutex> lock(m);
    if (madeAt != subdViewGeneration()) cache.clear(), madeAt = subdViewGeneration();
    auto it = cache.find(g.get());
    if (it != cache.end() && !it->second.first.expired() && it->second.first.lock() == g) return it->second.second;
    for (auto e = cache.begin(); e != cache.end();) e = e->second.first.expired() ? cache.erase(e) : std::next(e);
    auto mesh = std::make_shared<const ON_Mesh>(subdSurfaceMesh(*s));
    cache[g.get()] = {g, mesh};
    return mesh;
}

void subdAfterTransform(ON_Geometry& g, const ON_Xform& xf)
{
    ON_SubD* s = ON_SubD::Cast(&g);
    if (!s || xf.IsSimilarity() != 0) return;
    if (!s->IsValid()) s->UpdateAllTagsAndSectorCoefficients(true);
}

std::vector<ON_3dPoint> subdControlPoints(const ON_SubD& s)
{
    std::vector<ON_3dPoint> out;
    for (const ON_SubDVertex* v : verticesById(s)) out.push_back(v->ControlNetPoint());
    return out;
}

std::vector<std::pair<int, int>> subdNetEdges(const ON_SubD& s)
{
    std::map<const ON_SubDVertex*, int> index;
    int i = 0;
    for (const ON_SubDVertex* v : verticesById(s)) index[v] = i++;
    std::vector<std::pair<int, int>> out;
    ON_SubDEdgeIterator eit(s);
    for (const ON_SubDEdge* e = eit.FirstEdge(); e; e = eit.NextEdge())
        if (index.count(e->Vertex(0)) && index.count(e->Vertex(1))) out.push_back({index[e->Vertex(0)], index[e->Vertex(1)]});
    return out;
}

std::unique_ptr<ON_SubD> subdWithControlPoints(const ON_SubD& s, const std::vector<ON_3dPoint>& given)
{
    auto out = std::make_unique<ON_SubD>(s);
    auto vs = verticesById(*out);
    if (vs.size() != given.size()) return nullptr;
    // A symmetric SubD (docs/commands/subd_select.md): the moved points' copies follow.
    const ON_Symmetry sym = subdSymmetry(s);
    const std::vector<ON_3dPoint> points = sym.IsSet() ? symmetricPoints(sym, subdControlPoints(s), given) : given;
    for (size_t i = 0; i < vs.size(); ++i)
        if (vs[i]->ControlNetPoint() != points[i]) const_cast<ON_SubDVertex*>(vs[i])->SetControlNetPoint(points[i], true);
    out->ClearEvaluationCache();
    return out;
}

std::unique_ptr<ON_SubD> subdForShape(const PrimitiveShape& sh, const SubDFaceCounts& n)
{
    using Kind = PrimitiveShape::Kind;
    switch (sh.kind) {
    case Kind::Box: {
        std::unique_ptr<ON_SubD> s(
            ON_SubD::CreateSubDBox(sh.corners.data(), ON_SubDEdgeTag::Smooth, unsigned(n.x), unsigned(n.y), unsigned(n.z), nullptr));
        return s && s->FaceCount() ? std::move(s) : nullptr;
    }
    case Kind::Plane: {
        auto net = meshPlane({sh.corners[0], sh.corners[1], sh.corners[2], sh.corners[3]}, n.x, n.y);
        if (!net) return nullptr;
        auto s = fromNet(*net, ON_SubDFromMeshParameters::ConvexCornersAndInteriorCreases);
        if (!s || n.sharpCorners) return s;
        SubDNet round = subdNet(*s);
        round.corners.clear();
        return subdOfNet(round, nullptr, nullptr);
    }
    case Kind::Sphere:
    case Kind::Ellipsoid: {
        ON_Plane frame = sh.frame;
        double a = sh.a, b = sh.b, c = sh.c;
        if (sh.kind == Kind::Sphere) {
            frame = sh.circle.plane;
            a = b = c = sh.circle.radius;
        }
        if (!(a > 0 && b > 0 && c > 0)) return nullptr;
        std::unique_ptr<ON_Mesh> net;
        if (n.quadSphere) {
            net = quadSphereNet(std::max(1, n.sphereFaces));
            if (!net) return nullptr;
            ON_Xform scale = ON_Xform::DiagonalTransformation(a, b, c);
            ON_Xform place;
            place.Rotation(ON_xy_plane, frame);
            net->Transform(place * scale);
        } else {
            net = meshEllipsoid(frame, a, b, c, std::max(2, n.vertical), std::max(3, n.around));
        }
        return roundShape(std::move(net), 0);
    }
    case Kind::Cylinder:
        return roundShape(meshRound(sh.circle, sh.height, sh.circle.radius, std::max(1, n.vertical), std::max(3, n.around),
                                    n.caps ? MeshCapStyle::Quads : MeshCapStyle::None),
                          60, &sh.circle.plane.zaxis);
    case Kind::Cone:
        return roundShape(meshRound(sh.circle, sh.height, 0, std::max(1, n.vertical), std::max(3, n.around),
                                    n.caps ? MeshCapStyle::Quads : MeshCapStyle::None),
                          60, &sh.circle.plane.zaxis);
    case Kind::TruncatedCone:
        return roundShape(meshRound(sh.circle, sh.height, sh.radius2, std::max(1, n.vertical), std::max(3, n.around),
                                    n.caps ? MeshCapStyle::Quads : MeshCapStyle::None),
                          60, &sh.circle.plane.zaxis);
    case Kind::Torus:
        return roundShape(meshTorus(sh.circle, sh.radius2, std::max(3, n.vertical), std::max(3, n.around)), 0);
    }
    return nullptr;
}

namespace {

// The polysurface's untrimmed faces each as a d x d grid of quads (the same d for every face, so shared edges meet
// point for point), made a SubD fitted through the grid points.
std::unique_ptr<ON_SubD> subdFromFaceGrids(const ON_Brep& b, int d, bool sharp, std::string* why)
{
    // The grid points on each face, and the closest two of them (for welding the shared edges).
    std::vector<std::vector<ON_3dPoint>> grids;
    double spacing = ON_DBL_MAX;
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        const ON_BrepFace& f = b.m_F[fi];
        const ON_Interval du = f.Domain(0), dv = f.Domain(1);
        std::vector<ON_3dPoint> g;
        for (int j = 0; j <= d; ++j)
            for (int i = 0; i <= d; ++i) g.push_back(f.PointAt(du.ParameterAt(double(i) / d), dv.ParameterAt(double(j) / d)));
        for (int j = 0; j <= d; ++j)
            for (int i = 0; i < d; ++i) {
                const double a = g[size_t(i + j * (d + 1))].DistanceTo(g[size_t(i + 1 + j * (d + 1))]);
                const double c = g[size_t(j + i * (d + 1))].DistanceTo(g[size_t(j + (i + 1) * (d + 1))]);
                if (a > 1e-12) spacing = std::min(spacing, a);
                if (c > 1e-12) spacing = std::min(spacing, c);
            }
        grids.push_back(std::move(g));
    }
    if (!(spacing < ON_DBL_MAX)) return nullptr;
    // Points closer than a quarter of the smallest spacing are one point (two faces' samples of their shared edge).
    const double tol = 0.25 * spacing;
    std::map<std::array<long long, 3>, std::vector<int>> cells;
    std::vector<ON_3dPoint> pts;
    auto keyOf = [&](const ON_3dPoint& p) {
        return std::array<long long, 3>{(long long)std::floor(p.x / tol), (long long)std::floor(p.y / tol), (long long)std::floor(p.z / tol)};
    };
    auto weld = [&](const ON_3dPoint& p) {
        const auto k = keyOf(p);
        for (long long dx = -1; dx <= 1; ++dx)
            for (long long dy = -1; dy <= 1; ++dy)
                for (long long dz = -1; dz <= 1; ++dz) {
                    auto it = cells.find({k[0] + dx, k[1] + dy, k[2] + dz});
                    if (it == cells.end()) continue;
                    for (int i : it->second)
                        if (pts[size_t(i)].DistanceTo(p) < tol) return i;
                }
        pts.push_back(p);
        cells[k].push_back(int(pts.size()) - 1);
        return int(pts.size()) - 1;
    };
    ON_Mesh net;
    std::vector<std::array<int, 4>> quads;
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        std::vector<int> idx;
        for (const ON_3dPoint& p : grids[size_t(fi)]) idx.push_back(weld(p));
        for (int j = 0; j < d; ++j)
            for (int i = 0; i < d; ++i) {
                std::array<int, 4> q = {idx[size_t(i + j * (d + 1))], idx[size_t(i + 1 + j * (d + 1))],
                                        idx[size_t(i + 1 + (j + 1) * (d + 1))], idx[size_t(i + (j + 1) * (d + 1))]};
                if (b.m_F[fi].m_bRev) std::swap(q[1], q[3]);
                quads.push_back(q);
            }
    }
    for (size_t i = 0; i < pts.size(); ++i) net.SetVertex(int(i), pts[i]);
    int f = 0;
    for (auto q : quads) {
        // A corner where two grid points met (a pole): the quad becomes a triangle; less than three points: dropped.
        std::vector<int> c;
        for (int k : q)
            if (std::find(c.begin(), c.end(), k) == c.end()) c.push_back(k);
        if (c.size() == 4) net.SetQuad(f++, c[0], c[1], c[2], c[3]);
        else if (c.size() == 3) net.SetTriangle(f++, c[0], c[1], c[2]);
    }
    if (f == 0) return nullptr;
    auto s = fromNet(net, sharp ? ON_SubDFromMeshParameters::ConvexAndConcaveCornersAndInteriorCreases : ON_SubDFromMeshParameters::Smooth);
    if (!s) {
        if (why) *why = "openNURBS could not make a SubD from this polysurface's faces.";
        return nullptr;
    }
    if (sharp) creaseSharpEdges(*s, 60);
    keepOpenCorners(*s);
    // The smooth surface through the sampled points, so the shape stays close.
    fitToNet(*s);
    if (!s->IsValid()) return nullptr;
    return s;
}

// The farthest any of the polysurface's sample points (3 x 3 inside each face) lies from the SubD's smooth surface.
double farthestFrom(const ON_Brep& b, const ON_SubD& s)
{
    const ON_Mesh m = subdSurfaceMesh(s, 3);
    std::vector<std::array<ON_3dPoint, 3>> tris;
    for (int fi = 0; fi < m.FaceCount(); ++fi) {
        const ON_MeshFace& f = m.m_F[fi];
        tris.push_back({ON_3dPoint(m.Vertex(f.vi[0])), ON_3dPoint(m.Vertex(f.vi[1])), ON_3dPoint(m.Vertex(f.vi[2]))});
        if (f.IsQuad()) tris.push_back({ON_3dPoint(m.Vertex(f.vi[0])), ON_3dPoint(m.Vertex(f.vi[2])), ON_3dPoint(m.Vertex(f.vi[3]))});
    }
    auto toTriangle = [](const ON_3dPoint& p, const std::array<ON_3dPoint, 3>& t) {
        // Closest point on the triangle by its plane, then its edges when outside.
        const ON_3dVector ab = t[1] - t[0], ac = t[2] - t[0];
        ON_3dVector n = ON_CrossProduct(ab, ac);
        double best = ON_DBL_MAX;
        if (n.Unitize()) {
            const ON_3dPoint q = p - ((p - t[0]) * n) * n;
            const double c0 = ON_CrossProduct(t[1] - t[0], q - t[0]) * n, c1 = ON_CrossProduct(t[2] - t[1], q - t[1]) * n,
                         c2 = ON_CrossProduct(t[0] - t[2], q - t[2]) * n;
            if (c0 >= 0 && c1 >= 0 && c2 >= 0) return p.DistanceTo(q);
        }
        for (int i = 0; i < 3; ++i) best = std::min(best, ON_Line(t[size_t(i)], t[size_t((i + 1) % 3)]).MinimumDistanceTo(p));
        return best;
    };
    double worst = 0;
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        const ON_BrepFace& f = b.m_F[fi];
        for (double u : {0.25, 0.5, 0.75})
            for (double v : {0.25, 0.5, 0.75}) {
                const ON_3dPoint p = f.PointAt(f.Domain(0).ParameterAt(u), f.Domain(1).ParameterAt(v));
                double best = ON_DBL_MAX;
                for (const auto& t : tris) best = std::min(best, toTriangle(p, t));
                worst = std::max(worst, best);
            }
    }
    return worst;
}

}  // namespace

std::unique_ptr<ON_SubD> subdFromBrep(const ON_Brep& b, bool sharp, std::string* why)
{
    if (b.m_F.Count() == 0) return nullptr;
    // The finest grid: as many squares as the face with the fewest spans has (at most 8).
    int most = 8;
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        const ON_Surface* srf = b.m_F[fi].SurfaceOf();
        if (!b.FaceIsSurface(fi) || !srf) return nullptr;
        most = std::min(most, std::max(srf->SpanCount(0), srf->SpanCount(1)));
    }
    most = std::max(most, 1);
    // From one square a face up: the first that keeps the shape within half a percent of its size (a polysurface made
    // from a SubD by ToNURBS comes back with the SubD's own net).
    const double size = b.BoundingBox().Diagonal().Length();
    std::unique_ptr<ON_SubD> made;
    for (int d = 1;; d *= 2) {
        const int here = std::min(d, most);
        made = subdFromFaceGrids(b, here, sharp, why);
        if (here == most) break;
        if (made && size > 0 && long(b.m_F.Count()) * here * here * 64 * 9 < 4'000'000 && farthestFrom(b, *made) < 0.005 * size) break;
        if (long(b.m_F.Count()) * here * here * 64 * 9 >= 4'000'000) {  // too many to measure: the finest
            made = subdFromFaceGrids(b, most, sharp, why);
            break;
        }
    }
    return made;
}

std::unique_ptr<ON_SubD> subdFromMesh(const ON_Mesh& mesh, bool sharp, std::string* why)
{
    if (mesh.FaceCount() == 0) {
        if (why) *why = "The mesh has no faces.";
        return nullptr;
    }
    ON_Mesh m(mesh);
    m.CullDegenerateFaces();
    // Points at one place joined first: the mesh's own creases (unwelded edges) are found by angle below.
    m.m_N.Destroy();
    m.m_T.Destroy();
    m.m_C.Destroy();
    m.CombineIdenticalVertices(true, true);
    auto s = fromNet(m, sharp ? ON_SubDFromMeshParameters::ConvexAndConcaveCornersAndInteriorCreases : ON_SubDFromMeshParameters::Smooth);
    if (!s) {
        if (why) *why = "openNURBS could not make a SubD from this mesh (faces that do not join edge to edge?).";
        return nullptr;
    }
    if (sharp) creaseSharpEdges(*s, 60);
    keepOpenCorners(*s);
    if (!s->IsValid()) {
        if (why) *why = "The SubD made from this mesh is not valid.";
        return nullptr;
    }
    return s;
}

// The (N+1) x (N+1) limit points over a quad of a SubD subdivided `depth` levels (N = 2^depth), by following each corner,
// edge and face down the levels; Q[i][j], i from corner 0 towards corner 1, j from corner 0 towards corner 3.
static bool limitGrid(const ON_SubDFace* face, std::array<const ON_SubDVertex*, 4> corners, int depth, int N,
               std::vector<std::vector<ON_3dPoint>>& Q)
{
    std::vector<std::vector<const ON_SubDVertex*>> grid(size_t(N + 1), std::vector<const ON_SubDVertex*>(size_t(N + 1), nullptr));
    bool ok = true;
    std::function<void(const ON_SubDFace*, std::array<const ON_SubDVertex*, 4>, std::array<std::pair<int, int>, 4>, int)> fill =
        [&](const ON_SubDFace* f, std::array<const ON_SubDVertex*, 4> c, std::array<std::pair<int, int>, 4> at, int d) {
            if (!ok) return;
            if (d == 0) {
                for (int i = 0; i < 4; ++i) grid[size_t(at[size_t(i)].first)][size_t(at[size_t(i)].second)] = c[size_t(i)];
                return;
            }
            const ON_SubDVertex* fp = f ? f->m_subd_point1 : nullptr;
            std::array<const ON_SubDVertex*, 4> cv{}, ev{};
            for (int i = 0; i < 4 && fp; ++i) {
                const ON_SubDEdge* e = edgeBetween(c[size_t(i)], c[size_t((i + 1) % 4)]);
                cv[size_t(i)] = c[size_t(i)]->m_subd_point1;
                ev[size_t(i)] = e ? e->m_subd_point1 : nullptr;
                if (!cv[size_t(i)] || !ev[size_t(i)]) fp = nullptr;
            }
            if (!fp) {
                ok = false;
                return;
            }
            auto mid = [](std::pair<int, int> a, std::pair<int, int> b) {
                return std::pair<int, int>{(a.first + b.first) / 2, (a.second + b.second) / 2};
            };
            const auto atF = mid(at[0], at[2]);
            for (int i = 0; i < 4; ++i) {
                const int j = (i + 3) % 4;
                const ON_SubDFace* child = childFace(cv[size_t(i)], fp);
                if (!child) {
                    ok = false;
                    return;
                }
                fill(child, {cv[size_t(i)], ev[size_t(i)], fp, ev[size_t(j)]},
                     {at[size_t(i)], mid(at[size_t(i)], at[size_t((i + 1) % 4)]), atF, mid(at[size_t(i)], at[size_t(j)])}, d - 1);
            }
        };
    fill(face, corners, {std::pair<int, int>{0, 0}, {N, 0}, {N, N}, {0, N}}, depth);
    if (!ok) return false;
    Q.assign(size_t(N + 1), std::vector<ON_3dPoint>(size_t(N + 1)));
    for (int i = 0; i <= N; ++i)
        for (int j = 0; j <= N; ++j) {
            if (!grid[size_t(i)][size_t(j)]) return false;
            Q[size_t(i)][size_t(j)] = grid[size_t(i)][size_t(j)]->SurfacePoint();
        }
    return true;
}

std::vector<SubDLimitQuad> subdLimitQuads(const ON_SubD& src, int depth)
{
    depth = std::clamp(depth, 1, 4);
    const int N = 1 << depth;
    std::unique_ptr<ON_SubD> net;
    {
        ON_SubDFaceIterator it(src);
        for (const ON_SubDFace* f = it.FirstFace(); f && !net; f = it.NextFace())
            if (f->EdgeCount() != 4) net = subdAppliedLevel(src, 1);
    }
    if (!net) net = std::make_unique<ON_SubD>(src);
    std::vector<const ON_SubDFace*> faces;
    ON_SubDFaceIterator it(*net);
    for (const ON_SubDFace* f = it.FirstFace(); f; f = it.NextFace())
        if (f->EdgeCount() == 4) faces.push_back(f);
    std::vector<SubDLimitQuad> out;
    if (faces.empty() || !net->GlobalSubdivide(unsigned(depth))) return out;
    for (const ON_SubDFace* f : faces) {
        SubDLimitQuad q;
        const std::array<const ON_SubDVertex*, 4> c = {f->Vertex(0), f->Vertex(1), f->Vertex(2), f->Vertex(3)};
        for (size_t k = 0; k < 4; ++k) {
            const ON_SubDEdge* e = edgeBetween(c[k], c[(k + 1) % 4]);
            q.vertex[k] = c[k]->m_id;
            q.corner[k] = c[k]->IsCorner();
            q.crease[k] = e && e->IsCrease();
        }
        if (limitGrid(f, c, depth, N, q.Q)) out.push_back(std::move(q));
    }
    return out;
}

// The faces of a SubD that is one open grid of quads (every inside point on four faces, the edge points on two, its
// four corners on one), row by row, each with its corners turned the same way: corner 0 to 1 along a row, 0 to 3 up
// the rows. Empty when it is not such a grid.
static std::vector<std::vector<std::pair<const ON_SubDFace*, std::array<const ON_SubDVertex*, 4>>>> quadGrid(
    const std::vector<const ON_SubDFace*>& faces)
{
    using Cell = std::pair<const ON_SubDFace*, std::array<const ON_SubDVertex*, 4>>;
    std::vector<std::vector<Cell>> rows;
    const ON_SubDFace* first = nullptr;
    int cornerAt = -1;
    for (const ON_SubDFace* f : faces) {
        if (f->EdgeCount() != 4) return {};
        for (int i = 0; i < 4 && !first; ++i)
            if (f->Vertex(unsigned(i))->EdgeCount() == 2) first = f, cornerAt = i;
    }
    if (!first) return {};
    // The face on the other side of the edge a-b of `f`, turned so its corner 0 is `a` and `b` is at `bAt` (1 or 3).
    auto across = [](const ON_SubDFace* f, const ON_SubDVertex* a, const ON_SubDVertex* b, int bAt) -> std::optional<Cell> {
        const ON_SubDEdge* e = edgeBetween(a, b);
        if (!e || e->FaceCount() != 2) return std::nullopt;
        const ON_SubDFace* g = e->Face(0) == f ? e->Face(1) : e->Face(0);
        if (!g || g->EdgeCount() != 4) return std::nullopt;
        int k = -1;
        for (int i = 0; i < 4; ++i)
            if (g->Vertex(unsigned(i)) == a) k = i;
        if (k < 0) return std::nullopt;
        const ON_SubDVertex* fwd = g->Vertex(unsigned((k + 1) % 4));
        const int step = (fwd == b) == (bAt == 1) ? 1 : -1;
        std::array<const ON_SubDVertex*, 4> c{};
        for (int i = 0; i < 4; ++i) c[size_t(i)] = g->Vertex(unsigned(((k + step * i) % 4 + 4) % 4));
        if (c[size_t(bAt)] != b) return std::nullopt;
        return Cell{g, c};
    };
    std::array<const ON_SubDVertex*, 4> c0{};
    for (int i = 0; i < 4; ++i) c0[size_t(i)] = first->Vertex(unsigned((cornerAt + i) % 4));
    std::optional<Cell> rowStart = Cell{first, c0};
    std::set<const ON_SubDFace*> seen;
    while (rowStart) {
        std::vector<Cell> row;
        std::optional<Cell> cell = rowStart;
        while (cell) {
            if (!seen.insert(cell->first).second) return {};
            row.push_back(*cell);
            // Along the row: the next face's corner 0 is this one's corner 1, its corner 3 this one's corner 2.
            cell = across(cell->first, cell->second[1], cell->second[2], 3);
        }
        if (!rows.empty() && row.size() != rows.front().size()) return {};
        rows.push_back(std::move(row));
        // Up: the next row's corner 0 is this row start's corner 3, its corner 1 this one's corner 2.
        rowStart = across(rowStart->first, rowStart->second[3], rowStart->second[2], 1);
    }
    if (seen.size() != faces.size()) return {};
    return rows;
}

// Batch 35 (34F issue 3): two fitted patches (7 x 7 points, four even spans each way) side by side were fitted each on
// its own, so across their common side the surface turned (up to 3 deg next to a point with 5 edges, after the corners
// were put in the tangent plane). Their common row is made one (the mean), and along it each pair of points across it
// (the row in from each side) is set symmetric about it: then the two patches are C1 there (the first spans either
// side are equally wide). Rows meeting at a corner share the point next to it, so a few rounds settle them. The
// corner rows' end points (in the tangent plane at an extraordinary point) are left as they are.
static void smoothFittedSeams(std::vector<std::unique_ptr<ON_NurbsSurface>>& S, const std::vector<char>& fitted, double tol)
{
    struct Side {
        size_t patch;
        int side;  // 0: v = 0, 1: u = end, 2: v = end, 3: u = 0
        ON_NurbsSurface* s;
        // The k-th point of the side and the k-th point one row in.
        std::pair<int, int> at(int k, int in) const
        {
            const int n = s->CVCount(0) - 1, m = s->CVCount(1) - 1;
            switch (side) {
            case 0: return {k, in};
            case 1: return {n - in, k};
            case 2: return {k, m - in};
            default: return {in, k};
            }
        }
        ON_3dPoint cv(int k, int in) const
        {
            ON_3dPoint q;
            const auto [i, j] = at(k, in);
            s->GetCV(i, j, q);
            return q;
        }
        void set(int k, int in, const ON_3dPoint& q) const
        {
            const auto [i, j] = at(k, in);
            s->SetCV(i, j, q);
        }
    };
    std::vector<Side> sides;
    for (size_t p = 0; p < S.size(); ++p)
        if (fitted[p] && S[p])  // 1: fitted, 2: exact (refined to the same knots; it stays)
            for (int k = 0; k < 4; ++k) sides.push_back({p, k, S[p].get()});
    struct Pair {
        Side a, b;
        bool reversed;
    };
    std::vector<Pair> pairs;
    const double reach = std::max(tol, 1e-12);
    for (size_t x = 0; x < sides.size(); ++x)
        for (size_t y = x + 1; y < sides.size(); ++y) {
            if (sides[x].patch == sides[y].patch) continue;
            if (fitted[sides[x].patch] == 2 && fitted[sides[y].patch] == 2) continue;  // two exact patches: already smooth
            const Side &A = sides[x], &B = sides[y];
            const ON_3dPoint a0 = A.cv(0, 0), a6 = A.cv(6, 0), a3 = A.cv(3, 0);
            if (a0.DistanceTo(B.cv(0, 0)) < 100 * reach && a6.DistanceTo(B.cv(6, 0)) < 100 * reach && a3.DistanceTo(B.cv(3, 0)) < 1e3 * reach)
                pairs.push_back({A, B, false});
            else if (a0.DistanceTo(B.cv(6, 0)) < 100 * reach && a6.DistanceTo(B.cv(0, 0)) < 100 * reach && a3.DistanceTo(B.cv(3, 0)) < 1e3 * reach)
                pairs.push_back({A, B, true});
        }
    // Only the sides that turn (those already smooth, often G2, are left alone).
    pairs.erase(std::remove_if(pairs.begin(), pairs.end(),
                               [](const Pair& pr) {
                                   double worst = 0;
                                   for (int k = 0; k <= 6; ++k) {
                                       const int kb = pr.reversed ? 6 - k : k;
                                       ON_3dVector u = pr.a.cv(k, 0) - pr.a.cv(k, 1), w = pr.b.cv(kb, 1) - pr.b.cv(kb, 0);
                                       if (!u.Unitize() || !w.Unitize()) continue;
                                       worst = std::max(worst, std::acos(std::clamp(u * w, -1.0, 1.0)));
                                   }
                                   return worst < 1e-3;
                               }),
                pairs.end());
    for (int round = 0; round < 40; ++round)
        for (const Pair& pr : pairs)
            for (int k = 1; k <= 5; ++k) {
                const int kb = pr.reversed ? 6 - k : k;
                const bool aFixed = fitted[pr.a.patch] == 2, bFixed = fitted[pr.b.patch] == 2;
                const ON_3dPoint mid = aFixed ? pr.a.cv(k, 0) : bFixed ? pr.b.cv(kb, 0) : 0.5 * (pr.a.cv(k, 0) + pr.b.cv(kb, 0));
                const ON_3dVector half = aFixed ? pr.a.cv(k, 1) - mid : bFixed ? mid - pr.b.cv(kb, 1) : 0.5 * (pr.a.cv(k, 1) - pr.b.cv(kb, 1));
                if (!aFixed) pr.a.set(k, 0, mid), pr.a.set(k, 1, mid + half);
                if (!bFixed) pr.b.set(kb, 0, mid), pr.b.set(kb, 1, mid - half);
            }

    // Card 39C2: next to a point with 3 or 5 edges the seams were G1 at the point and C1 from the first knot on, but in
    // between the two sides turned apart (an L cage: up to 2.7 deg a sixteenth along the seam from its point with 5
    // edges). Round each such point the patches' twist points (the second point in along both sides from the corner) are
    // moved together, a few Gauss-Newton steps, so the normals either side of every seam there agree along its first two
    // spans (a little pull back to where they were keeps the patches on the smooth surface). Kept only when the largest
    // angle there gets smaller.
    struct End {
        const Pair* pr;
        int e;  // 0: the seam's k = 0 end, 6: its k = 6 end
    };
    auto uvOn = [](const Side& sd, double t) {
        const ON_Interval du = sd.s->Domain(0), dv = sd.s->Domain(1);
        switch (sd.side) {
        case 0: return ON_2dPoint(du.ParameterAt(t), dv.Min());
        case 1: return ON_2dPoint(du.Max(), dv.ParameterAt(t));
        case 2: return ON_2dPoint(du.ParameterAt(t), dv.Max());
        default: return ON_2dPoint(du.Min(), dv.ParameterAt(t));
        }
    };
    // The angle across the seam at `f` (0..1) of the way from the end's corner.
    auto angleAt = [&](const End& en, double f) {
        const double ta = en.e == 0 ? f : 1 - f;
        const double tb = en.pr->reversed ? 1 - ta : ta;
        const ON_2dPoint pa = uvOn(en.pr->a, ta), pb = uvOn(en.pr->b, tb);
        ON_3dVector na = en.pr->a.s->NormalAt(pa.x, pa.y), nb = en.pr->b.s->NormalAt(pb.x, pb.y);
        if (na * nb < 0) nb = -nb;
        return na - nb;
    };
    static const double kSamples[] = {0.02, 0.05, 0.09, 0.13, 0.18, 0.23, 0.3, 0.38, 0.45};
    std::vector<End> ends;
    for (const Pair& pr : pairs)
        if (fitted[pr.a.patch] == 1 && fitted[pr.b.patch] == 1)
            for (int e : {0, 6}) ends.push_back({&pr, e});
    std::vector<char> done(ends.size(), 0);
    for (size_t first = 0; first < ends.size(); ++first) {
        if (done[first]) continue;
        // The ends meeting at this corner.
        const ON_3dPoint corner = ends[first].pr->a.cv(ends[first].e, 0);
        std::vector<End> group;
        for (size_t k = first; k < ends.size(); ++k)
            if (!done[k] && ends[k].pr->a.cv(ends[k].e, 0).DistanceTo(corner) < 100 * reach) group.push_back(ends[k]), done[k] = 1;
        auto worstOf = [&]() {
            double w = 0;
            for (const End& en : group)
                for (double f : kSamples) w = std::max(w, angleAt(en, f).Length());
            return w;
        };
        const double before = worstOf();
        if (before > 8 * ON_PI / 180) continue;  // a crease there (meant to turn), not a seam a little off G1
        if (before < 0.2 * ON_PI / 180) continue;  // smooth enough there (a point with 4 edges)
        // The twist points: (1, 1) in from the corner on each side's patch.
        struct Var {
            ON_NurbsSurface* s;
            int i, j;
        };
        std::vector<Var> vars;
        for (const End& en : group)
            for (const Side* sd : {&en.pr->a, &en.pr->b}) {
                const int k = (sd == &en.pr->a ? en.e : (en.pr->reversed ? 6 - en.e : en.e)) == 0 ? 1 : 5;
                const auto [i, j] = sd->at(k, 1);
                bool known = false;
                for (const Var& v : vars) known = known || (v.s == sd->s && v.i == i && v.j == j);
                if (!known) vars.push_back({sd->s, i, j});
            }
        const size_t nv = 3 * vars.size();
        std::vector<ON_3dPoint> x0(vars.size());
        double scale = 0;
        for (size_t v = 0; v < vars.size(); ++v) {
            vars[v].s->GetCV(vars[v].i, vars[v].j, x0[v]);
            scale = std::max(scale, x0[v].DistanceTo(corner));
        }
        if (!(scale > 0)) continue;
        const double pull = 0.02;  // radians of normal difference per scale of movement
        auto residuals = [&]() {
            std::vector<double> r;
            for (const End& en : group)
                for (double f : kSamples) {
                    const ON_3dVector d = angleAt(en, f);
                    r.push_back(d.x), r.push_back(d.y), r.push_back(d.z);
                }
            for (size_t v = 0; v < vars.size(); ++v) {
                ON_3dPoint q;
                vars[v].s->GetCV(vars[v].i, vars[v].j, q);
                const ON_3dVector d = (pull / scale) * (q - x0[v]);
                r.push_back(d.x), r.push_back(d.y), r.push_back(d.z);
            }
            return r;
        };
        auto setX = [&](const std::vector<double>& x) {
            for (size_t v = 0; v < vars.size(); ++v) vars[v].s->SetCV(vars[v].i, vars[v].j, ON_3dPoint(x[3 * v], x[3 * v + 1], x[3 * v + 2]));
        };
        std::vector<double> x(nv);
        for (size_t v = 0; v < vars.size(); ++v) x[3 * v] = x0[v].x, x[3 * v + 1] = x0[v].y, x[3 * v + 2] = x0[v].z;
        const std::vector<double> start = x;
        const double h = 1e-4 * scale;
        for (int it = 0; it < 8; ++it) {
            setX(x);
            const std::vector<double> r0 = residuals();
            const size_t nr = r0.size();
            std::vector<std::vector<double>> J(nr, std::vector<double>(nv, 0.0));
            for (size_t c = 0; c < nv; ++c) {
                std::vector<double> xh = x;
                xh[c] += h;
                setX(xh);
                const std::vector<double> r1 = residuals();
                for (size_t q = 0; q < nr; ++q) J[q][c] = (r1[q] - r0[q]) / h;
            }
            // (J^T J + small) dx = -J^T r, by Gaussian elimination with partial pivoting.
            std::vector<std::vector<double>> M(nv, std::vector<double>(nv + 1, 0.0));
            for (size_t i = 0; i < nv; ++i) {
                for (size_t j = 0; j < nv; ++j)
                    for (size_t q = 0; q < nr; ++q) M[i][j] += J[q][i] * J[q][j];
                for (size_t q = 0; q < nr; ++q) M[i][nv] -= J[q][i] * r0[q];
            }
            double diag = 0;
            for (size_t i = 0; i < nv; ++i) diag = std::max(diag, M[i][i]);
            for (size_t i = 0; i < nv; ++i) M[i][i] += 1e-9 * diag + 1e-30;
            bool ok = true;
            for (size_t c = 0; c < nv && ok; ++c) {
                size_t piv = c;
                for (size_t i = c + 1; i < nv; ++i)
                    if (std::abs(M[i][c]) > std::abs(M[piv][c])) piv = i;
                std::swap(M[c], M[piv]);
                if (!(std::abs(M[c][c]) > 0)) ok = false;
                for (size_t i = c + 1; i < nv && ok; ++i) {
                    const double f = M[i][c] / M[c][c];
                    for (size_t j = c; j <= nv; ++j) M[i][j] -= f * M[c][j];
                }
            }
            if (!ok) break;
            std::vector<double> dx(nv, 0.0);
            for (size_t c = nv; c-- > 0;) {
                double acc = M[c][nv];
                for (size_t j = c + 1; j < nv; ++j) acc -= M[c][j] * dx[j];
                dx[c] = acc / M[c][c];
            }
            for (size_t c = 0; c < nv; ++c) x[c] += dx[c];
        }
        setX(x);
        // Kept only when the angle drops and no twist point went far (a bulge, not a better fit).
        bool far = false;
        for (size_t v = 0; v < vars.size(); ++v)
            far = far || ON_3dPoint(x[3 * v], x[3 * v + 1], x[3 * v + 2]).DistanceTo(x0[v]) > 0.5 * scale;
        if (far || worstOf() >= before) setX(start);
    }
}


// Card FORMFIX: patch merging (subdToBrep's `merge`, ToNURBS Merge=Yes). Our own (no packed-face conversion in this
// openNURBS). Two passes, each growing rectangles of quads greedily from each quad not yet taken, a strip a side at a
// time while every new quad may be taken, the strip's quads lie side by side (every point inside the rectangle on four
// faces), no edge crossed is a crease, and the quads' points agree where they meet:
//   1. exact patches: a quad whose surroundings are regular has an exact bicubic patch, a span of the uniform cubic
//      B-spline whose points are the 4 x 4 limit-surface points GetQuadSurface gives; a rectangle of them whose points
//      agree where they overlap is one uniform B-spline, (C + 3) x (R + 3) points, the same surface exactly.
//   2. the rest (the fitted patches round an extraordinary point, and exact ones left over): each 7 x 7 points, four
//      even spans; two side by side share their common row and are C1 across it when that row is the middle of the rows
//      either side (the seams were made so). Joined, the common row dropped and the knot there kept double: the same
//      surface exactly, C1 at the old seam.
namespace {

using MergeCell = std::array<const ON_SubDVertex*, 4>;  // corners: 0 to 1 along u, 0 to 3 along v

// The corner of an (n+1) x (n+1) grid at a corner index (0 (0,0), 1 (n,0), 2 (n,n), 3 (0,n)).
std::pair<int, int> gridCorner(int q, int n)
{
    static const int c[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    return {c[q][0] * n, c[q][1] * n};
}

// The points of a surface's (n+1) x (n+1) grid turned to a cell: out[i * (n+1) + j], i from the cell's corner 0 towards
// 1, j from 0 towards 3. `at[k]`: the grid corner (0..3 as gridCorner) where the cell's corner k is.
bool turnedGrid(const ON_NurbsSurface& ns, int n, const int at[4], std::vector<ON_3dPoint>& out)
{
    const auto [x0, y0] = gridCorner(at[0], n);
    const auto [x1, y1] = gridCorner(at[1], n);
    const auto [x3, y3] = gridCorner(at[3], n);
    const int ux = (x1 - x0) / n, uy = (y1 - y0) / n, vx = (x3 - x0) / n, vy = (y3 - y0) / n;
    out.assign(size_t((n + 1) * (n + 1)), ON_3dPoint::Origin);
    for (int i = 0; i <= n; ++i)
        for (int j = 0; j <= n; ++j) {
            const int a = x0 + ux * i + vx * j, b = y0 + uy * i + vy * j;
            if (a < 0 || a > n || b < 0 || b > n) return false;
            ns.GetCV(a, b, out[size_t(i * (n + 1) + j)]);
        }
    return true;
}

// Which grid corner of `ns` each of the points P[k] is at (by its corners' points), within `close`.
bool cornersAt(const ON_NurbsSurface& ns, const ON_3dPoint P[4], double close, int at[4])
{
    const ON_Interval du = ns.Domain(0), dv = ns.Domain(1);
    const ON_3dPoint Q[4] = {ns.PointAt(du[0], dv[0]), ns.PointAt(du[1], dv[0]), ns.PointAt(du[1], dv[1]), ns.PointAt(du[0], dv[1])};
    for (int k = 0; k < 4; ++k) {
        at[k] = -1;
        double d = 0;
        for (int q = 0; q < 4; ++q)
            if (at[k] < 0 || P[k].DistanceTo(Q[q]) < d) at[k] = q, d = P[k].DistanceTo(Q[q]);
        if (d > close) return false;
    }
    return true;
}

// The quad across the edge a-b of `f` as a cell with `a` at corner pa and `b` at corner pb (pa, pb next to each other).
std::optional<std::pair<const ON_SubDFace*, MergeCell>> cellAcross(const ON_SubDFace* f, const ON_SubDVertex* a, const ON_SubDVertex* b, int pa, int pb)
{
    const ON_SubDEdge* e = edgeBetween(a, b);
    if (!e || e->FaceCount() != 2 || e->IsCrease()) return std::nullopt;
    const ON_SubDFace* g = e->Face(0) == f ? e->Face(1) : e->Face(0);
    if (!g || g == f || g->EdgeCount() != 4) return std::nullopt;
    int ka = -1, kb = -1;
    for (int k = 0; k < 4; ++k) {
        if (g->Vertex(unsigned(k)) == a) ka = k;
        if (g->Vertex(unsigned(k)) == b) kb = k;
    }
    if (ka < 0 || kb < 0) return std::nullopt;
    const int gdir = ((kb - ka) % 4 + 4) % 4 == 1 ? 1 : -1;
    const int cdir = ((pb - pa) % 4 + 4) % 4 == 1 ? 1 : -1;
    MergeCell c{};
    for (int t = 0; t < 4; ++t) c[size_t(((pa + cdir * t) % 4 + 4) % 4)] = g->Vertex(unsigned(((ka + gdir * t) % 4 + 4) % 4));
    if (c[size_t(pb)] != b) return std::nullopt;
    return std::make_pair(g, c);
}

// A grown rectangle: its cells by (i, j) (i0..i1, j0..j1) and the grid of points they make, by (i, j).
struct Grown {
    std::map<std::pair<int, int>, std::pair<const ON_SubDFace*, MergeCell>> cells;
    std::map<std::pair<int, int>, ON_3dPoint> pts;
    int i0 = 0, i1 = 0, j0 = 0, j1 = 0;
};

// Rectangles of the quads `may` allows (two or more each, none in `taken`), each quad's points an (n+1) x (n+1) grid
// (`pointsOf` turned to a cell; false: not this way) laid at (n i, n j), agreeing (within eps) where they overlap
// (`overlap`: n = 3, the exact patches' 4 x 4 overlap by three rows; otherwise they share one row).
std::vector<Grown> growRectangles(const std::vector<const ON_SubDFace*>& faces, const std::function<bool(const ON_SubDFace*)>& may,
                                  const std::function<bool(const ON_SubDFace*, const MergeCell&, std::vector<ON_3dPoint>&)>& pointsOf, int n,
                                  int stride, double eps, std::set<const ON_SubDFace*>& taken, double c1 = 0)
{
    std::vector<Grown> out;
    for (const ON_SubDFace* seed : faces) {
        if (!may(seed) || taken.count(seed)) continue;
        Grown g;
        std::set<const ON_SubDFace*> in;
        auto addPoints = [&](int ci, int cj, const ON_SubDFace* f, const MergeCell& c, bool commit) {
            std::vector<ON_3dPoint> P;
            if (!pointsOf(f, c, P)) return false;
            for (int a = 0; a <= n; ++a)
                for (int b = 0; b <= n; ++b) {
                    auto it = g.pts.find({stride * ci + a, stride * cj + b});
                    if (it != g.pts.end() && it->second.DistanceTo(P[size_t(a * (n + 1) + b)]) > eps) return false;
                }
            // `c1`: across each side shared with the region, the shared row the middle of the rows either side.
            if (c1 > 0) {
                auto at = [&](int a, int b) { return P[size_t(a * (n + 1) + b)]; };
                const int x = stride * ci, y = stride * cj;
                for (int k = 0; k <= n; ++k) {
                    if (auto o = g.pts.find({x - 1, y + k}); o != g.pts.end() && at(0, k).DistanceTo(0.5 * (o->second + at(1, k))) > c1) return false;
                    if (auto o = g.pts.find({x + n + 1, y + k}); o != g.pts.end() && at(n, k).DistanceTo(0.5 * (o->second + at(n - 1, k))) > c1) return false;
                    if (auto o = g.pts.find({x + k, y - 1}); o != g.pts.end() && at(k, 0).DistanceTo(0.5 * (o->second + at(k, 1))) > c1) return false;
                    if (auto o = g.pts.find({x + k, y + n + 1}); o != g.pts.end() && at(k, n).DistanceTo(0.5 * (o->second + at(k, n - 1))) > c1) return false;
                }
            }
            if (commit)
                for (int a = 0; a <= n; ++a)
                    for (int b = 0; b <= n; ++b) g.pts.emplace(std::make_pair(stride * ci + a, stride * cj + b), P[size_t(a * (n + 1) + b)]);
            return true;
        };
        const MergeCell c0{seed->Vertex(0), seed->Vertex(1), seed->Vertex(2), seed->Vertex(3)};
        if (!addPoints(0, 0, seed, c0, true)) continue;
        // A merged surface turns at most about 100 degrees: each quad's normal within 50 degrees of the seed's (a surface
        // wrapped nearly round a body, its two ends almost meeting, made the cuts and Booleans on it fail to close up).
        auto normalOf = [](const MergeCell& c) {
            ON_3dVector n = ON_CrossProduct(c[2]->SurfacePoint() - c[0]->SurfacePoint(), c[3]->SurfacePoint() - c[1]->SurfacePoint());
            return n.Unitize() ? n : ON_3dVector::ZeroVector;
        };
        const ON_3dVector seedNormal = normalOf(c0);
        const double kTurn = std::cos(50 * ON_PI / 180);
        g.cells[{0, 0}] = {seed, c0};
        in.insert(seed);
        bool open[4] = {true, true, true, true};  // east, north, west, south
        const int kMaxQuads = 48;  // along a side
        for (bool grew = true; grew;) {
            grew = false;
            for (int d = 0; d < 4; ++d) {
                if (!open[d]) continue;
                std::vector<std::pair<std::pair<int, int>, std::pair<const ON_SubDFace*, MergeCell>>> strip;
                bool ok = (d % 2 == 0 ? g.i1 - g.i0 + 1 : g.j1 - g.j0 + 1) < kMaxQuads;
                const int len = d % 2 == 0 ? g.j1 - g.j0 + 1 : g.i1 - g.i0 + 1;
                for (int k = 0; k < len && ok; ++k) {
                    const std::pair<int, int> from = d == 0 ? std::make_pair(g.i1, g.j0 + k)
                                                     : d == 1 ? std::make_pair(g.i0 + k, g.j1)
                                                     : d == 2 ? std::make_pair(g.i0, g.j0 + k)
                                                              : std::make_pair(g.i0 + k, g.j0);
                    const auto& [f, c] = g.cells.at(from);
                    std::optional<std::pair<const ON_SubDFace*, MergeCell>> nb;
                    if (d == 0) nb = cellAcross(f, c[1], c[2], 0, 3);
                    else if (d == 1) nb = cellAcross(f, c[3], c[2], 0, 1);
                    else if (d == 2) nb = cellAcross(f, c[0], c[3], 1, 2);
                    else nb = cellAcross(f, c[0], c[1], 3, 2);
                    if (!nb || !may(nb->first) || taken.count(nb->first) || in.count(nb->first) || normalOf(nb->second) * seedNormal < kTurn) {
                        ok = false;
                        break;
                    }
                    for (const auto& x : strip) ok = ok && x.second.first != nb->first;
                    const std::pair<int, int> to = d == 0 ? std::make_pair(g.i1 + 1, g.j0 + k)
                                                   : d == 1 ? std::make_pair(g.i0 + k, g.j1 + 1)
                                                   : d == 2 ? std::make_pair(g.i0 - 1, g.j0 + k)
                                                            : std::make_pair(g.i0 + k, g.j0 - 1);
                    if (ok && !strip.empty()) {  // side by side with the strip's previous quad
                        const MergeCell& pc = strip.back().second.second;
                        const MergeCell& nc = nb->second;
                        ok = d % 2 == 0 ? (pc[3] == nc[0] && pc[2] == nc[1]) : (pc[1] == nc[0] && pc[2] == nc[3]);
                    }
                    if (ok) strip.push_back({to, *nb});
                }
                if (ok)
                    for (const auto& [at, cell] : strip) ok = ok && addPoints(at.first, at.second, cell.first, cell.second, false);
                if (!ok) {
                    open[d] = false;
                    continue;
                }
                for (const auto& [at, cell] : strip) {
                    addPoints(at.first, at.second, cell.first, cell.second, true);
                    g.cells[at] = cell;
                    in.insert(cell.first);
                }
                if (d == 0) ++g.i1;
                else if (d == 1) ++g.j1;
                else if (d == 2) --g.i0;
                else --g.j0;
                grew = true;
            }
        }
        if (g.cells.size() < 2) continue;
        for (const auto& [at, cell] : g.cells) taken.insert(cell.first);
        out.push_back(std::move(g));
    }
    return out;
}

struct MergedRegion {
    std::vector<const ON_SubDFace*> faces;
    std::unique_ptr<ON_NurbsSurface> surface;
};

// Pass 1: the exact patches.
std::vector<MergedRegion> mergeExactQuads(const std::vector<const ON_SubDFace*>& faces, const std::set<const ON_SubDFace*>& exact, double size,
                                          std::set<const ON_SubDFace*>& taken)
{
    const double eps = 1e-8 * size + 1e-12;
    std::map<const ON_SubDFace*, ON_NurbsSurface> quads;  // GetQuadSurface's, once each
    auto quadOf = [&](const ON_SubDFace* f) -> const ON_NurbsSurface* {
        auto it = quads.find(f);
        if (it == quads.end()) {
            ON_NurbsSurface ns;
            if (!f->GetQuadSurface(ns) || ns.IsRational() || ns.CVCount(0) != 4 || ns.CVCount(1) != 4) return nullptr;
            it = quads.emplace(f, ns).first;
        }
        return &it->second;
    };
    auto pointsOf = [&](const ON_SubDFace* f, const MergeCell& c, std::vector<ON_3dPoint>& P) {
        const ON_NurbsSurface* ns = quadOf(f);
        if (!ns) return false;
        const ON_3dPoint corners[4] = {c[0]->SurfacePoint(), c[1]->SurfacePoint(), c[2]->SurfacePoint(), c[3]->SurfacePoint()};
        int at[4];
        return cornersAt(*ns, corners, 1e-6 * size, at) && turnedGrid(*ns, 3, at, P);
    };
    std::vector<Grown> grown = growRectangles(faces, [&](const ON_SubDFace* f) { return exact.count(f) > 0; }, pointsOf, 3, 1, eps, taken);
    std::vector<MergedRegion> out;
    for (Grown& g : grown) {
        const int C = g.i1 - g.i0 + 1, R = g.j1 - g.j0 + 1;
        auto ns = std::make_unique<ON_NurbsSurface>(3, false, 4, 4, C + 3, R + 3);
        bool ok = true;
        for (int a = 0; a < C + 3 && ok; ++a)
            for (int b = 0; b < R + 3 && ok; ++b) {
                auto it = g.pts.find({g.i0 + a, g.j0 + b});
                ok = it != g.pts.end() && ns->SetCV(a, b, it->second);
            }
        for (int k = 0; k < C + 5 && ok; ++k) ns->SetKnot(0, k, double(k - 2));
        for (int k = 0; k < R + 5 && ok; ++k) ns->SetKnot(1, k, double(k - 2));
        ok = ok && ns->ClampEnd(0, 2) && ns->ClampEnd(1, 2) && ns->IsValid();
        // The same surface as each quad's own patch (its middle and two corners), else the quads stay patches.
        for (const auto& [at, cell] : g.cells) {
            if (!ok) break;
            const ON_NurbsSurface* own = quadOf(cell.first);
            const double u = at.first - g.i0, v = at.second - g.j0;
            ok = own && ns->PointAt(u + 0.5, v + 0.5).DistanceTo(own->PointAt(own->Domain(0).Mid(), own->Domain(1).Mid())) <= 1e-6 * size &&
                 ns->PointAt(u, v).DistanceTo(cell.second[0]->SurfacePoint()) <= 1e-6 * size &&
                 ns->PointAt(u + 1, v + 1).DistanceTo(cell.second[2]->SurfacePoint()) <= 1e-6 * size;
        }
        if (!ok) {
            for (const auto& [at, cell] : g.cells) taken.erase(cell.first);
            continue;
        }
        MergedRegion m;
        for (const auto& [at, cell] : g.cells) m.faces.push_back(cell.first);
        m.surface = std::move(ns);
        out.push_back(std::move(m));
    }
    return out;
}

// Pass 2: the 7 x 7 patches left (clamped), joined C1 across their seams.
std::vector<MergedRegion> mergeSeamedPatches(const std::vector<const ON_SubDFace*>& faces, const std::map<const ON_SubDFace*, const ON_NurbsSurface*>& patch,
                                             double size, std::set<const ON_SubDFace*>& taken)
{
    const double eps = 1e-8 * size + 1e-12, c1 = 1e-7 * size + 1e-12;
    auto pointsOf = [&](const ON_SubDFace* f, const MergeCell& c, std::vector<ON_3dPoint>& P) {
        const ON_NurbsSurface* ns = patch.at(f);
        const ON_3dPoint corners[4] = {c[0]->SurfacePoint(), c[1]->SurfacePoint(), c[2]->SurfacePoint(), c[3]->SurfacePoint()};
        int at[4];
        return cornersAt(*ns, corners, 1e-6 * size, at) && turnedGrid(*ns, 6, at, P);
    };
    // C1 across a seam: checked as a strip is added (a quad whose seam with its neighbour is not C1 stops the growth that
    // way): the shared row the middle of the rows either side.
    std::vector<Grown> grown;
    {
        auto may = [&](const ON_SubDFace* f) { return patch.count(f) > 0; };
        grown = growRectangles(faces, may, pointsOf, 6, 6, eps, taken, c1);
    }
    std::vector<MergedRegion> out;
    for (Grown& g : grown) {
        // Every seam C1? A rectangle that is not is given back cell by cell (its quads stay patches of their own): the
        // growth above only checked that the shared rows agree.
        const int C = g.i1 - g.i0 + 1, R = g.j1 - g.j0 + 1;
        const int NU = 6 * C + 1, NV = 6 * R + 1;
        auto P = [&](int a, int b) { return g.pts.at({6 * g.i0 + a, 6 * g.j0 + b}); };
        bool ok = true;
        for (int s = 1; s < C && ok; ++s)
            for (int b = 0; b < NV && ok; ++b) ok = P(6 * s, b).DistanceTo(0.5 * (P(6 * s - 1, b) + P(6 * s + 1, b))) <= c1;
        for (int s = 1; s < R && ok; ++s)
            for (int a = 0; a < NU && ok; ++a) ok = P(a, 6 * s).DistanceTo(0.5 * (P(a, 6 * s - 1) + P(a, 6 * s + 1))) <= c1;
        std::unique_ptr<ON_NurbsSurface> ns;
        if (ok) {
            std::vector<int> keepU, keepV;  // the rows kept: all but the seams'
            for (int a = 0; a < NU; ++a)
                if (a % 6 != 0 || a == 0 || a == NU - 1) keepU.push_back(a);
            for (int b = 0; b < NV; ++b)
                if (b % 6 != 0 || b == 0 || b == NV - 1) keepV.push_back(b);
            ns = std::make_unique<ON_NurbsSurface>(3, false, 4, 4, int(keepU.size()), int(keepV.size()));
            for (size_t a = 0; a < keepU.size(); ++a)
                for (size_t b = 0; b < keepV.size(); ++b) ns->SetCV(int(a), int(b), P(keepU[a], keepV[b]));
            for (int dir = 0; dir < 2; ++dir) {
                const int n = dir == 0 ? C : R;
                std::vector<double> k = {0, 0, 0};
                for (int q = 0; q < n; ++q) {
                    for (double t : {0.25, 0.5, 0.75}) k.push_back(q + t);
                    if (q + 1 < n) k.push_back(q + 1), k.push_back(q + 1);
                }
                k.push_back(n), k.push_back(n), k.push_back(n);
                if (int(k.size()) != ns->KnotCount(dir)) ok = false;
                for (size_t q = 0; q < k.size() && ok; ++q) ns->SetKnot(dir, int(q), k[q]);
            }
            ok = ok && ns->IsValid();
            // The same surface as each patch (its middle and corners).
            for (const auto& [at, cell] : g.cells) {
                if (!ok) break;
                const ON_NurbsSurface* own = patch.at(cell.first);
                const double u = at.first - g.i0, v = at.second - g.j0;
                const ON_3dPoint corners[4] = {cell.second[0]->SurfacePoint(), cell.second[1]->SurfacePoint(), cell.second[2]->SurfacePoint(),
                                               cell.second[3]->SurfacePoint()};
                ok = ns->PointAt(u + 0.5, v + 0.5).DistanceTo(own->PointAt(own->Domain(0).Mid(), own->Domain(1).Mid())) <= 1e-6 * size &&
                     ns->PointAt(u, v).DistanceTo(corners[0]) <= 1e-5 * size && ns->PointAt(u + 1, v + 1).DistanceTo(corners[2]) <= 1e-5 * size;
            }
        }
        if (!ok) {
            for (const auto& [at, cell] : g.cells) taken.erase(cell.first);
            continue;
        }
        MergedRegion m;
        for (const auto& [at, cell] : g.cells) m.faces.push_back(cell.first);
        m.surface = std::move(ns);
        out.push_back(std::move(m));
    }
    return out;
}

}  // namespace

std::unique_ptr<ON_Brep> subdToBrep(const ON_SubD& src, double tol, int* fitted, std::string* why, bool merge, SubDToBrepStats* stats)
{
    constexpr int kLevels = 3;  // a fitted patch goes through (2^3 + 1)^2 limit points
    constexpr int N = 1 << kLevels;
    ON_SubD s(src);
    std::vector<const ON_SubDFace*> faces0;
    {
        ON_SubDFaceIterator fit(s);
        for (const ON_SubDFace* f = fit.FirstFace(); f; f = fit.NextFace()) faces0.push_back(f);
    }
    if (faces0.empty()) {
        if (why) *why = "The SubD has no faces.";
        return nullptr;
    }
    if (!s.GlobalSubdivide(kLevels + 1)) {
        if (why) *why = "The SubD could not be subdivided.";
        return nullptr;
    }
    // One open grid of quads: one NURBS surface for all of it (the user, 2026-11-15: a SubDSweep1 result became 48
    // joined surfaces), fitted through the limit points with a span per face (two when one is not close enough).
    // Otherwise, or when neither is close enough, a patch per face below.
    if (const auto rows = quadGrid(faces0); !rows.empty()) {
        const size_t R = rows.size(), C = rows.front().size();
        std::vector<std::vector<ON_3dPoint>> G(C * size_t(N) + 1, std::vector<ON_3dPoint>(R * size_t(N) + 1));
        bool ok = true;
        for (size_t j = 0; j < R && ok; ++j)
            for (size_t i = 0; i < C && ok; ++i) {
                std::vector<std::vector<ON_3dPoint>> Q;
                ok = limitGrid(rows[j][i].first, rows[j][i].second, kLevels, N, Q);
                for (int a = 0; a <= N && ok; ++a)
                    for (int b = 0; b <= N; ++b) G[i * size_t(N) + size_t(a)][j * size_t(N) + size_t(b)] = Q[size_t(a)][size_t(b)];
            }
        if (ok) {
            std::vector<double> gu(G.size()), gv(G.front().size());
            for (size_t k = 0; k < gu.size(); ++k) gu[k] = double(k) / N;
            for (size_t k = 0; k < gv.size(); ++k) gv[k] = double(k) / N;
            const ON_BoundingBox box = src.BoundingBox();
            const double allowed = std::max(tol, 1e-5 * box.Diagonal().Length());
            for (int per : {1, 2}) {
                std::vector<double> bu, bv;
                for (size_t k = 0; k <= C * size_t(per); ++k) bu.push_back(double(k) / per);
                for (size_t k = 0; k <= R * size_t(per); ++k) bv.push_back(double(k) / per);
                auto one = fitSurfaceToGridWithBreaks(gu, gv, G, bu, bv, 3, 3, true);
                if (!one) continue;
                double worst = 0;
                for (size_t a = 0; a < gu.size(); ++a)
                    for (size_t b = 0; b < gv.size(); ++b) worst = std::max(worst, one->PointAt(gu[a], gv[b]).DistanceTo(G[a][b]));
                if (worst > allowed) continue;
                auto brep = std::make_unique<ON_Brep>();
                ON_Surface* srf = one.release();
                if (!brep->Create(srf)) {
                    delete srf;
                    break;
                }
                if (!brep->IsValid()) break;
                if (fitted) *fitted = 0;
                if (stats) *stats = {int(R * C), 1, R * C > 1 ? 1 : 0, int(R * C)};
                return brep;
            }
        }
    }
    struct Patch {
        const ON_SubDFace* face;
        std::array<const ON_SubDVertex*, 4> corners;
        int depth;
    };
    std::vector<Patch> patches;
    for (const ON_SubDFace* f : faces0) {
        const unsigned c = f->EdgeCount();
        if (c == 4) {
            patches.push_back({f, {f->Vertex(0), f->Vertex(1), f->Vertex(2), f->Vertex(3)}, kLevels});
            continue;
        }
        // An n-gon: the n quads of its first subdivision.
        const ON_SubDVertex* fp = f->m_subd_point1;
        for (unsigned i = 0; i < c && fp; ++i) {
            const ON_SubDEdge* e0 = edgeBetween(f->Vertex(i), f->Vertex((i + 1) % c));
            const ON_SubDEdge* e1 = edgeBetween(f->Vertex((i + c - 1) % c), f->Vertex(i));
            if (!e0 || !e1) continue;
            const ON_SubDVertex* ci = f->Vertex(i)->m_subd_point1;
            const ON_SubDFace* child = childFace(ci, fp);
            if (child) patches.push_back({child, {ci, e0->m_subd_point1, fp, e1->m_subd_point1}, kLevels});
        }
    }
    int fits = 0;
    std::vector<std::unique_ptr<ON_Brep>> pieces;
    std::vector<double> us(N + 1);
    for (int i = 0; i <= N; ++i) us[size_t(i)] = double(i) / N;
    const std::vector<double> breaks = {0, 0.25, 0.5, 0.75, 1};
    std::vector<std::unique_ptr<ON_NurbsSurface>> surfaces;
    std::vector<char> isFitted;
    std::vector<const ON_SubDFace*> surfaceFace;  // card FORMFIX: the control-net quad a surface is (null: an n-gon's part)
    const std::set<const ON_SubDFace*> netFaces(faces0.begin(), faces0.end());
    for (const Patch& p : patches) {
        auto ns = std::make_unique<ON_NurbsSurface>();
        bool fittedHere = false;
        if (!p.face->GetQuadSurface(*ns)) {
            fittedHere = true;
            std::vector<std::vector<ON_3dPoint>> Q;
            if (!limitGrid(p.face, p.corners, p.depth, N, Q)) continue;
            ns = fitSurfaceToGridWithBreaks(us, us, Q, breaks, breaks, 3, 3, true);
            if (!ns) continue;
            ++fits;
            // Batch 35 (34F issue 3): at a smooth extraordinary point the fitted patches each had their own tangent
            // plane there (a SubDBox's corners: 6.7 deg between neighbours). The corner is put on the limit point and
            // the two points next to it along the patch's sides into the limit surface's tangent plane, so every
            // patch round the point shares it (G1 at the point).
            for (int c = 0; c < 4; ++c) {
                const ON_SubDVertex* v = p.corners[size_t(c)];
                if (!v || v->EdgeCount() == 4 || !v->IsSmooth()) continue;
                ON_3dVector N(0, 0, 0);
                for (unsigned k = 0; k < v->FaceCount(); ++k) {
                    ON_3dVector n = v->SurfaceNormal(v->Face(k), true);
                    if (n.IsValid() && n.Unitize()) N += n;
                }
                if (!N.Unitize()) continue;
                const ON_3dPoint P = v->SurfacePoint();
                const int nu = ns->CVCount(0), nv = ns->CVCount(1);
                const int i0 = (c == 1 || c == 2) ? nu - 1 : 0, j0 = (c == 2 || c == 3) ? nv - 1 : 0;
                const int di = i0 == 0 ? 1 : -1, dj = j0 == 0 ? 1 : -1;
                ns->SetCV(i0, j0, P);
                for (const auto [i, j] : {std::pair{i0 + di, j0}, std::pair{i0, j0 + dj}}) {
                    ON_3dPoint q;
                    ns->GetCV(i, j, q);
                    ns->SetCV(i, j, q - ((q - P) * N) * N);
                }
            }
        }
        if (!fittedHere && !ns->IsRational() && ns->CVCount(0) == 4 && ns->CVCount(1) == 4)
            for (int dir = 0; dir < 2; ++dir)  // the exact patch with the fitted ones' knots (the same surface), so they can be matched
                for (double t : {0.25, 0.5, 0.75}) ns->InsertKnot(dir, ns->Domain(dir).ParameterAt(t), 1);
        isFitted.push_back(ns->CVCount(0) == 7 && ns->CVCount(1) == 7 && !ns->IsRational() ? (fittedHere ? 1 : 2) : 0);
        surfaces.push_back(std::move(ns));
        surfaceFace.push_back(netFaces.count(p.face) ? p.face : nullptr);
    }
    smoothFittedSeams(surfaces, isFitted, 1e-6 * src.BoundingBox().Diagonal().Length());
    SubDToBrepStats st;
    st.patches = int(surfaces.size());
    if (merge) {
        // Card FORMFIX: rectangles of exact patches made one surface each, then rectangles of the patches left joined C1
        // across their seams.
        const double size = src.BoundingBox().Diagonal().Length();
        std::set<const ON_SubDFace*> exact, taken;
        std::map<const ON_SubDFace*, size_t> surfaceOf;
        for (size_t k = 0; k < surfaces.size(); ++k) {
            if (!surfaces[k] || !surfaceFace[k]) continue;
            surfaceOf[surfaceFace[k]] = k;
            if (isFitted[k] == 2) exact.insert(surfaceFace[k]);
        }
        std::vector<MergedRegion> regions = mergeExactQuads(faces0, exact, size, taken);
        // The rest: 7 x 7 non-rational patches, clamped (an exact one is not: its own knots run past its domain).
        std::map<const ON_SubDFace*, ON_NurbsSurface> clamped;
        std::map<const ON_SubDFace*, const ON_NurbsSurface*> rest;
        for (const auto& [f, k] : surfaceOf) {
            if (taken.count(f) || !surfaces[k] || isFitted[k] == 0) continue;
            ON_NurbsSurface c(*surfaces[k]);
            if (!c.ClampEnd(0, 2) || !c.ClampEnd(1, 2) || c.CVCount(0) != 7 || c.CVCount(1) != 7) continue;
            rest[f] = &clamped.emplace(f, c).first->second;
        }
        std::vector<MergedRegion> seamed = mergeSeamedPatches(faces0, rest, size, taken);
        for (auto& m : seamed) regions.push_back(std::move(m));
        for (MergedRegion& m : regions) {
            for (const ON_SubDFace* f : m.faces) surfaces[surfaceOf.at(f)].reset();
            st.merged += 1;
            st.largest = std::max(st.largest, int(m.faces.size()));
            surfaces.push_back(std::move(m.surface));
        }
    }
    for (auto& ns : surfaces) {
        if (!ns) continue;
        auto b = std::make_unique<ON_Brep>();
        ON_Surface* srf = ns.release();
        if (!b->Create(srf)) {
            delete srf;
            continue;
        }
        if (!b->IsValid()) continue;
        pieces.push_back(std::move(b));
    }
    if (fitted) *fitted = fits;
    st.faces = int(pieces.size());
    if (stats) *stats = st;
    if (pieces.empty()) {
        if (why) *why = "No NURBS patches could be made.";
        return nullptr;
    }
    if (pieces.size() == 1) return std::move(pieces.front());
    std::vector<const ON_Brep*> ptrs;
    for (auto& b : pieces) ptrs.push_back(b.get());
    ON_BoundingBox box = src.BoundingBox();
    const double joinTol = std::max(tol, 1e-6 * box.Diagonal().Length());
    JoinBrepsResult j = joinBreps(ptrs, joinTol);
    if (j.breps.size() == 1 && j.used.front().size() == pieces.size()) return std::move(j.breps.front());
    // Not everything joined: the pieces appended as they are, so nothing is lost.
    auto out = std::make_unique<ON_Brep>();
    std::vector<bool> taken(pieces.size(), false);
    for (size_t k = 0; k < j.breps.size(); ++k) {
        out->Append(*j.breps[k]);
        for (int u : j.used[k]) taken[size_t(u)] = true;
    }
    for (size_t k = 0; k < pieces.size(); ++k)
        if (!taken[k]) out->Append(*pieces[k]);
    if (why) *why = "Some patches did not join.";
    return out;
}

double meshFacesArea(const ON_Mesh& m)
{
    double a = 0;
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        const ON_3dPoint p0(m.m_V[F.vi[0]]), p1(m.m_V[F.vi[1]]), p2(m.m_V[F.vi[2]]), p3(m.m_V[F.vi[3]]);
        a += 0.5 * ON_CrossProduct(p1 - p0, p2 - p0).Length();
        if (F.IsQuad()) a += 0.5 * ON_CrossProduct(p2 - p0, p3 - p0).Length();
    }
    return a;
}

}  // namespace dn

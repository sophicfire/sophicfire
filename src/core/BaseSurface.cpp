// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card BASE-B (docs/commands/base_surface.md): base surface quality as numbers. See BaseSurface.h.

#include "core/BaseSurface.h"

#include <algorithm>
#include <array>
#include <functional>
#include <cmath>
#include <map>
#include <numeric>
#include <set>

#include "core/MirrorPlane.h"
#include "core/SubD.h"
#include "core/VoxelField.h"

namespace dn {

namespace {

struct Net {
    std::vector<const ON_SubDVertex*> V;
    std::vector<const ON_SubDEdge*> E;
    std::vector<const ON_SubDFace*> F;
    std::map<const ON_SubDVertex*, int> vix;
    std::map<const ON_SubDEdge*, int> eix;
    std::map<const ON_SubDFace*, int> fix;
    std::map<unsigned, int> eById;
};

Net netOf(const ON_SubD& s)
{
    Net n;
    ON_SubDVertexIterator vit(s);
    for (const ON_SubDVertex* v = vit.FirstVertex(); v; v = vit.NextVertex()) n.vix[v] = int(n.V.size()), n.V.push_back(v);
    ON_SubDEdgeIterator eit(s);
    for (const ON_SubDEdge* e = eit.FirstEdge(); e; e = eit.NextEdge()) {
        n.eix[e] = int(n.E.size());
        n.eById[e->m_id] = int(n.E.size());
        n.E.push_back(e);
    }
    ON_SubDFaceIterator fit(s);
    for (const ON_SubDFace* f = fit.FirstFace(); f; f = fit.NextFace()) n.fix[f] = int(n.F.size()), n.F.push_back(f);
    return n;
}

bool isBorder(const ON_SubDEdge* e) { return e && e->FaceCount() == 1; }
bool isCreased(const ON_SubDEdge* e) { return e && e->FaceCount() == 2 && e->IsCrease(); }
bool onBorder(const ON_SubDVertex* v)
{
    for (unsigned i = 0; i < v->EdgeCount(); ++i)
        if (isBorder(v->Edge(i))) return true;
    return false;
}
int creaseDegree(const ON_SubDVertex* v)
{
    int c = 0;
    for (unsigned i = 0; i < v->EdgeCount(); ++i) c += isCreased(v->Edge(i)) ? 1 : 0;
    return c;
}
const ON_SubDVertex* otherEnd(const ON_SubDEdge* e, const ON_SubDVertex* v) { return e->Vertex(0) == v ? e->Vertex(1) : e->Vertex(0); }
bool shareFace(const ON_SubDEdge* a, const ON_SubDEdge* b)
{
    for (unsigned i = 0; i < a->FaceCount(); ++i)
        for (unsigned j = 0; j < b->FaceCount(); ++j)
            if (a->Face(i) && a->Face(i) == b->Face(j)) return true;
    return false;
}

// The edge that carries an edge loop on through v: across a regular inner point (four edges, four faces) the one that
// shares no face with e; along a border through a regular border point (three edges) the other border edge.
const ON_SubDEdge* opposite(const ON_SubDVertex* v, const ON_SubDEdge* e)
{
    const unsigned ne = v->EdgeCount(), nf = v->FaceCount();
    if (ne == 4 && nf == 4) {
        const ON_SubDEdge* found = nullptr;
        for (unsigned i = 0; i < ne; ++i) {
            const ON_SubDEdge* x = v->Edge(i);
            if (!x || x == e || shareFace(x, e)) continue;
            if (found) return nullptr;
            found = x;
        }
        return found;
    }
    if (isBorder(e) && ne == 3 && nf == 2)
        for (unsigned i = 0; i < ne; ++i)
            if (v->Edge(i) != e && isBorder(v->Edge(i))) return v->Edge(i);
    return nullptr;
}

ON_3dVector newellNormal(const ON_SubDFace* f, double* area = nullptr)
{
    ON_3dVector n(0, 0, 0);
    const unsigned c = f->EdgeCount();
    for (unsigned i = 0; i < c; ++i) {
        const ON_3dPoint a = f->Vertex(i)->ControlNetPoint(), b = f->Vertex((i + 1) % c)->ControlNetPoint();
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    if (area) *area = 0.5 * n.Length();
    n.Unitize();
    return n;
}

double percentile(std::vector<double> v, double q)
{
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    const size_t i = std::min(v.size() - 1, size_t(std::floor(q * double(v.size() - 1) + 0.5)));
    return v[i];
}

// Sign changes along a sequence, values under `floor` counted as no sign; the first change's index (or -1).
int signChanges(const std::vector<double>& s, double floor, int& firstAt)
{
    int last = 0, n = 0;
    firstAt = -1;
    for (size_t i = 0; i < s.size(); ++i) {
        const int sg = s[i] > floor ? 1 : s[i] < -floor ? -1 : 0;
        if (!sg) continue;
        if (last && sg != last) {
            ++n;
            if (firstAt < 0) firstAt = int(i);
        }
        last = sg;
    }
    return n;
}

}  // namespace

BaseSurfaceReport analyzeBaseSurface(const ON_SubD& s, const BaseSurfaceLimits& lim)
{
    BaseSurfaceReport r;
    const Net n = netOf(s);
    if (n.F.empty()) return r.why = "the SubD has no faces", r;
    r.vertices = int(n.V.size());
    r.faces = int(n.F.size());
    r.edges = int(n.E.size());
    ON_BoundingBox box;
    for (const auto* v : n.V) box.Set(v->ControlNetPoint(), true);
    r.diagonal = box.Diagonal().Length();
    const double diag = std::max(r.diagonal, 1e-9);
    const double eps = 1e-4 * diag;

    // ---- the mirror plane: a half model (all on one side, open edges on the plane) or a whole one symmetric about it.
    // Card CAGE2: wherever the object stands (core/MirrorPlane.h): the world planes through 0 first, then through its
    // own middle, along the world axes and its own.
    if (lim.mirrorAxis != -1) {
        std::vector<ON_3dPoint> pts;
        for (const auto* v : n.V) pts.push_back(v->ControlNetPoint());
        MirrorSearch how;
        for (const auto* e : n.E)
            if (isBorder(e)) how.openEdges.push_back({e->Vertex(0)->ControlNetPoint(), e->Vertex(1)->ControlNetPoint()});
        how.onlyAxis = lim.mirrorAxis >= 0 && lim.mirrorAxis <= 2 ? lim.mirrorAxis : -1;
        MirrorPlane m = findMirrorPlane(pts, how);
        if (!m.found && how.onlyAxis >= 0) {
            // The axis given: its world plane through 0 all the same, measured.
            m = MirrorPlane();
            m.found = true, m.axis = how.onlyAxis;
            m.normal = ON_3dVector(0, 0, 0), m.normal[how.onlyAxis] = 1;
            m.error = pts.size() <= 4000 ? mirrorMiss(pts, m, 1e300) : 0;
        }
        if (m.found) {
            r.plane = m;
            r.mirrorAxis = m.axis >= 0 ? m.axis : 3;
            r.half = m.half;
            r.mirrorError = m.error;
            if (m.half) {
                for (const auto* e : n.E)
                    if (isBorder(e))
                        for (int k = 0; k < 2; ++k) {
                            const double d = std::abs(m.dist(e->Vertex(k)->ControlNetPoint()));
                            if (d <= 0.02 * diag) r.mirrorError = std::max(r.mirrorError, d);
                        }
            }
        }
    }
    auto onMirror = [&](const ON_SubDVertex* v) { return r.half && std::abs(r.plane.dist(v->ControlNetPoint())) <= std::max(eps, r.mirrorError * 1.01); };
    auto pole = [&](const ON_SubDVertex* v) {
        if (onBorder(v)) return false;
        return v->EdgeCount() != 4;
    };
    // A pole at a corner: touching a crease, a border or the mirror plane within one ring, or where the faces round it
    // turn sharply (a box's corner). Elsewhere it sits in the middle of a panel.
    auto cornerPole = [&](const ON_SubDVertex* v) {
        bool corner = creaseDegree(v) > 0;
        for (unsigned i = 0; i < v->EdgeCount() && !corner; ++i) {
            const ON_SubDVertex* w = otherEnd(v->Edge(i), v);
            corner = onBorder(w) || creaseDegree(w) > 0 || onMirror(w);
        }
        if (!corner) {
            std::vector<ON_3dVector> fn;
            for (unsigned i = 0; i < v->FaceCount(); ++i)
                if (v->Face(i)) fn.push_back(newellNormal(v->Face(i)));
            double minDot = 1;
            for (size_t a = 0; a < fn.size(); ++a)
                for (size_t b = a + 1; b < fn.size(); ++b) minDot = std::min(minDot, fn[a] * fn[b]);
            corner = minDot < std::cos(35.0 * ON_PI / 180.0);
        }
        if (!corner) {
            // Card 58A (CAGEFIX's leftover): a smooth round end rolling in over two rows or more puts its poles on the end
            // ring, where the surface turns over the end: the faces round the pole turn only about 22 degrees (less than
            // 35), but the faces within two rings of it turn by 60 degrees or more. That is a corner of the form too (the
            // shoulder of the end), not the middle of a panel. (The check has no stations, so "on the end ring" is read
            // from the turn.)
            std::vector<const ON_SubDFace*> ring;
            auto addFace = [&](const ON_SubDFace* f) {
                if (f && std::find(ring.begin(), ring.end(), f) == ring.end()) ring.push_back(f);
            };
            for (unsigned i = 0; i < v->FaceCount(); ++i) addFace(v->Face(i));
            const size_t first = ring.size();
            for (size_t a = 0; a < first; ++a)
                for (unsigned k = 0; k < ring[a]->EdgeCount(); ++k)
                    if (const ON_SubDVertex* w = ring[a]->Vertex(k))
                        for (unsigned j = 0; j < w->FaceCount(); ++j) addFace(w->Face(j));
            std::vector<ON_3dVector> fn;
            for (const auto* f : ring) fn.push_back(newellNormal(f));
            double minDot = 1;
            for (size_t a = 0; a < fn.size(); ++a)
                for (size_t b = a + 1; b < fn.size(); ++b) minDot = std::min(minDot, fn[a] * fn[b]);
            // Only where that turn is tight for the body (the two rings within 40 % of its diagonal; a tube's end ring
            // with stations far apart reaches 37 %): on a coarse ball every two rings turn that much, and its poles stay
            // mid-panel (a ball 6 or 8 faces a side turns 35 degrees or less over two rings).
            double reach = 0;
            for (const auto* f : ring)
                for (unsigned k = 0; k < f->EdgeCount(); ++k)
                    if (const ON_SubDVertex* w = f->Vertex(k)) reach = std::max(reach, w->ControlNetPoint().DistanceTo(v->ControlNetPoint()));
            corner = minDot < std::cos(60.0 * ON_PI / 180.0) && reach <= 0.4 * diag;
        }
        return corner;
    };
    auto endKind = [&](const ON_SubDVertex* v, bool creaseChain) -> std::string {
        if (onMirror(v)) return "mirror";
        if (onBorder(v)) return "border";
        if (creaseChain) return creaseDegree(v) >= 3 ? "junction" : pole(v) && cornerPole(v) ? "corner" : "dangling";
        if (creaseDegree(v) >= 1) return "crease";
        if (pole(v)) return cornerPole(v) ? "corner" : "pole";
        return "dangling";
    };

    // ---- openings: chains of open edges (not those lying on the mirror plane).
    {
        std::set<const ON_SubDEdge*> open;
        for (const auto* e : n.E)
            if (isBorder(e) && !(onMirror(e->Vertex(0)) && onMirror(e->Vertex(1)))) open.insert(e);
        std::set<const ON_SubDEdge*> used;
        auto nextOpen = [&](const ON_SubDVertex* v, const ON_SubDEdge* from) -> const ON_SubDEdge* {
            for (unsigned i = 0; i < v->EdgeCount(); ++i) {
                const ON_SubDEdge* x = v->Edge(i);
                if (x != from && open.count(x) && !used.count(x)) return x;
            }
            return nullptr;
        };
        // Chains that run to the mirror plane first (their ends have one open edge), then loops.
        std::vector<const ON_SubDEdge*> starts;
        for (const auto* e : open)
            for (int k = 0; k < 2; ++k) {
                const ON_SubDVertex* v = e->Vertex(k);
                int c = 0;
                for (unsigned i = 0; i < v->EdgeCount(); ++i) c += open.count(v->Edge(i)) ? 1 : 0;
                if (c == 1) starts.push_back(e);
            }
        for (const auto* e : open) starts.push_back(e);
        for (const ON_SubDEdge* e0 : starts) {
            if (used.count(e0)) continue;
            // walk from the end of e0 that has no other open edge (or either for a loop)
            const ON_SubDVertex* v = e0->Vertex(0);
            int c0 = 0;
            for (unsigned i = 0; i < v->EdgeCount(); ++i) c0 += open.count(v->Edge(i)) ? 1 : 0;
            const ON_SubDVertex* start = c0 == 1 ? e0->Vertex(0) : e0->Vertex(1);
            if (c0 != 1) {
                const ON_SubDVertex* w = e0->Vertex(1);
                int c1 = 0;
                for (unsigned i = 0; i < w->EdgeCount(); ++i) c1 += open.count(w->Edge(i)) ? 1 : 0;
                start = c1 == 1 ? e0->Vertex(1) : e0->Vertex(0);
            }
            BaseOpening o;
            ON_BoundingBox ob;
            const ON_SubDEdge* e = e0;
            const ON_SubDVertex* at = otherEnd(e0, start);
            ob.Set(start->ControlNetPoint(), true);
            while (e) {
                used.insert(e);
                ++o.edges;
                ob.Set(at->ControlNetPoint(), true);
                const ON_SubDEdge* nx = nextOpen(at, e);
                if (!nx) break;
                e = nx;
                at = otherEnd(e, at);
            }
            o.closed = at == start;
            o.size = ob.Diagonal().Length();
            o.centre = ob.Center();
            o.small = o.size < 0.05 * diag;
            r.openings.push_back(o);
        }
    }

    // ---- the smooth surface and the limit curves under each edge, and the normals at their points.
    int level = 2;
    while (level > 1 && double(n.F.size()) * std::pow(4.0, level) > 120000.0) --level;
    const SubDShown shown = subdSmoothShown(s, level);
    std::map<unsigned, int> wireOf;
    for (size_t i = 0; i < shown.wireOwner.size(); ++i) wireOf[shown.wireOwner[i]] = int(i);
    std::map<std::array<double, 3>, ON_3dVector> normalAt;
    for (int i = 0; i < shown.mesh.m_V.Count() && i < shown.mesh.m_N.Count(); ++i) {
        const ON_3dPoint p(shown.mesh.m_V[i]);
        normalAt[{p.x, p.y, p.z}] += ON_3dVector(shown.mesh.m_N[i]);
    }
    std::vector<Triangle3> tris;
    for (int f = 0; f < shown.mesh.m_F.Count(); ++f) {
        const ON_MeshFace& F = shown.mesh.m_F[f];
        tris.push_back({ON_3dPoint(shown.mesh.m_V[F.vi[0]]), ON_3dPoint(shown.mesh.m_V[F.vi[1]]), ON_3dPoint(shown.mesh.m_V[F.vi[2]])});
        if (F.IsQuad()) tris.push_back({ON_3dPoint(shown.mesh.m_V[F.vi[0]]), ON_3dPoint(shown.mesh.m_V[F.vi[2]]), ON_3dPoint(shown.mesh.m_V[F.vi[3]])});
    }
    const TriangleTree tree(std::move(tris));
    auto normalOf = [&](const ON_3dPoint& p) {
        auto it = normalAt.find({p.x, p.y, p.z});
        ON_3dVector v = it != normalAt.end() ? it->second : ON_3dVector::ZeroVector;
        if (!v.Unitize()) {
            const auto nn = tree.nearest(p);
            v = nn.triangle >= 0 ? tree.normal(nn.triangle) : ON_3dVector::ZAxis;
        }
        return v;
    };

    // A line's limit polyline from its edges in order, and its curvature measured along it.
    auto measure = [&](BaseLine& L, const std::vector<const ON_SubDEdge*>& es, const std::vector<const ON_SubDVertex*>& vs) {
        std::vector<ON_3dPoint> pts;
        for (size_t k = 0; k < es.size(); ++k) {
            auto it = wireOf.find(es[k]->m_id);
            if (it == wireOf.end()) continue;
            std::vector<ON_3dPoint> w = shown.wire[size_t(it->second)];
            // oriented from vs[k] to vs[k + 1]
            if (es[k]->Vertex(0) != vs[k]) std::reverse(w.begin(), w.end());
            for (size_t j = pts.empty() ? 0 : 1; j < w.size(); ++j) pts.push_back(w[j]);
        }
        for (size_t i = 1; i < pts.size(); ++i) L.length += pts[i].DistanceTo(pts[i - 1]);
        if (pts.size() < 5) return;
        std::vector<double> bump, side;
        std::vector<ON_3dPoint> where;
        for (size_t i = 1; i + 1 < pts.size(); ++i) {
            const ON_3dVector u = pts[i - 1] - pts[i], w = pts[i + 1] - pts[i];
            const ON_3dVector cr = ON_CrossProduct(u, w);
            const double c2 = cr * cr;
            ON_3dVector k(0, 0, 0);
            if (c2 > 1e-24 * std::pow(u.Length() * w.Length(), 2)) {
                const ON_3dVector off = ON_CrossProduct(u.LengthSquared() * w - w.LengthSquared() * u, cr) / (2 * c2);
                const double r2 = off.LengthSquared();
                if (r2 > 0) k = off / r2;  // towards the centre, 1 / radius long
            }
            ON_3dVector t = pts[i + 1] - pts[i - 1];
            t.Unitize();
            const ON_3dVector nn = normalOf(pts[i]);
            ON_3dVector sideDir = ON_CrossProduct(t, nn);
            sideDir.Unitize();
            // A component under a fifth of the whole curvature there is the normal's estimate, not the shape: dropped
            // (a loop round a rounded corner bends hard across the surface and only seems to bend sideways).
            const double kb = k * nn, ks = k * sideDir, km = k.Length();
            bump.push_back(std::abs(kb) < 0.2 * km ? 0.0 : kb);
            side.push_back(std::abs(ks) < 0.2 * km ? 0.0 : ks);
            where.push_back(pts[i]);
        }
        auto tally = [&](const std::vector<double>& v, int& changes, double& rough, int& firstAt) {
            double mx = 0;
            for (double x : v) mx = std::max(mx, std::abs(x));
            const double floor = std::max(0.12 * mx, 1.0 / (20.0 * diag));
            changes = signChanges(v, floor, firstAt);
            double tv = 0;
            for (size_t i = 1; i < v.size(); ++i) tv += std::abs(v[i] - v[i - 1]);
            rough = mx > floor ? std::max(0.0, tv / (2 * mx) - 1) : 0;
        };
        int fb = -1, fs = -1;
        double rb = 0, rs = 0;
        tally(bump, L.bumps, rb, fb);
        tally(side, L.wiggles, rs, fs);
        L.roughness = std::max(rb, rs);
        const int at = fb >= 0 ? fb : fs;
        if (at >= 0) L.worstAt = where[size_t(at)];
    };

    // ---- feature lines: the loops given, or the creased chains.
    auto chainLine = [&](const std::vector<const ON_SubDEdge*>& es, bool creaseChain) {
        BaseLine L;
        L.creased = creaseChain;
        std::vector<const ON_SubDVertex*> vs;
        if (es.empty()) return L;
        // the vertex order
        const ON_SubDVertex* first = es[0]->Vertex(0);
        if (es.size() > 1) {
            const ON_SubDEdge* e1 = es[1];
            if (es[0]->Vertex(0) == e1->Vertex(0) || es[0]->Vertex(0) == e1->Vertex(1)) first = es[0]->Vertex(1);
        }
        vs.push_back(first);
        bool connected = true;
        for (const auto* e : es) {
            if (e->Vertex(0) != vs.back() && e->Vertex(1) != vs.back()) {
                connected = false;
                break;
            }
            vs.push_back(otherEnd(e, vs.back()));
        }
        for (const auto* e : es) L.edges.push_back(e->m_id);
        if (!connected) {
            L.startEnd = L.endEnd = "broken";
            return L;
        }
        L.closed = vs.size() > 2 && vs.front() == vs.back();
        if (!L.closed) L.startEnd = endKind(vs.front(), creaseChain), L.endEnd = endKind(vs.back(), creaseChain);
        measure(L, es, vs);
        return L;
    };
    if (!lim.loops.empty()) {
        for (const auto& ids : lim.loops) {
            std::vector<const ON_SubDEdge*> es;
            for (unsigned id : ids)
                if (auto it = n.eById.find(id); it != n.eById.end()) es.push_back(n.E[size_t(it->second)]);
            BaseLine L = chainLine(es, false);
            if (es.size() != ids.size()) L.startEnd = L.endEnd = "missing edges";
            r.features.push_back(std::move(L));
        }
    } else {
        std::set<const ON_SubDEdge*> used;
        auto walk = [&](const ON_SubDEdge* e0, const ON_SubDVertex* from) {
            std::vector<const ON_SubDEdge*> es;
            const ON_SubDEdge* e = e0;
            const ON_SubDVertex* at = from;
            while (e && !used.count(e)) {
                used.insert(e);
                es.push_back(e);
                at = otherEnd(e, at);
                if (creaseDegree(at) != 2) break;
                const ON_SubDEdge* nx = nullptr;
                for (unsigned i = 0; i < at->EdgeCount(); ++i)
                    if (at->Edge(i) != e && isCreased(at->Edge(i))) nx = at->Edge(i);
                e = nx;
            }
            return es;
        };
        for (const auto* v : n.V) {
            if (creaseDegree(v) == 0 || creaseDegree(v) == 2) continue;
            for (unsigned i = 0; i < v->EdgeCount(); ++i)
                if (isCreased(v->Edge(i)) && !used.count(v->Edge(i))) r.features.push_back(chainLine(walk(v->Edge(i), v), true));
        }
        for (const auto* e : n.E)
            if (isCreased(e) && !used.count(e)) r.features.push_back(chainLine(walk(e, e->Vertex(0)), true));
    }

    // ---- structure lines: every edge loop through regular points.
    {
        std::set<const ON_SubDEdge*> used;
        for (const auto* e0 : n.E) {
            if (used.count(e0)) continue;
            std::vector<const ON_SubDEdge*> fwd{e0}, back;
            std::vector<const ON_SubDVertex*> fv{e0->Vertex(0), e0->Vertex(1)};
            used.insert(e0);
            bool closed = false;
            for (const ON_SubDEdge* e = e0; ;) {
                const ON_SubDEdge* nx = opposite(fv.back(), e);
                if (!nx) break;
                if (nx == e0) {
                    closed = true;
                    break;
                }
                if (used.count(nx)) break;
                used.insert(nx);
                fwd.push_back(nx);
                fv.push_back(otherEnd(nx, fv.back()));
                e = nx;
            }
            std::vector<const ON_SubDVertex*> bv{e0->Vertex(0)};
            if (!closed)
                for (const ON_SubDEdge* e = e0; ;) {
                    const ON_SubDEdge* nx = opposite(bv.back(), e);
                    if (!nx || used.count(nx)) break;
                    used.insert(nx);
                    back.push_back(nx);
                    bv.push_back(otherEnd(nx, bv.back()));
                    e = nx;
                }
            std::vector<const ON_SubDEdge*> es(back.rbegin(), back.rend());
            es.insert(es.end(), fwd.begin(), fwd.end());
            std::vector<const ON_SubDVertex*> vs(bv.rbegin(), bv.rend());
            vs.insert(vs.end(), fv.begin() + 1, fv.end());
            BaseLine L;
            for (const auto* e : es) L.edges.push_back(e->m_id);
            L.closed = closed;
            bool allCrease = true;
            for (const auto* e : es) allCrease = allCrease && isCreased(e);
            L.creased = allCrease;
            if (!closed) L.startEnd = endKind(vs.front(), false), L.endEnd = endKind(vs.back(), false);
            auto good = [](const std::string& k) { return k == "border" || k == "mirror" || k == "crease" || k == "junction" || k == "corner"; };
            if (closed || (good(L.startEnd) && good(L.endEnd))) ++r.linesThrough;
            if (es.size() >= 3) measure(L, es, vs);
            r.lines.push_back(std::move(L));
        }
    }

    // ---- poles.
    for (const auto* v : n.V) {
        if (!pole(v)) continue;
        BasePole p;
        p.vertex = v->m_id;
        p.valence = int(v->EdgeCount());
        p.at = v->ControlNetPoint();
        p.corner = cornerPole(v);
        r.poles.push_back(p);
    }

    // ---- panels: faces joined across edges that are neither creased nor open.
    {
        std::vector<int> parent(n.F.size());
        std::iota(parent.begin(), parent.end(), 0);
        std::function<int(int)> root = [&](int x) { return parent[size_t(x)] == x ? x : parent[size_t(x)] = root(parent[size_t(x)]); };
        std::vector<double> area(n.F.size());
        std::vector<ON_3dPoint> centre(n.F.size());
        for (size_t i = 0; i < n.F.size(); ++i) {
            newellNormal(n.F[i], &area[i]);
            ON_3dPoint c(0, 0, 0);
            for (unsigned k = 0; k < n.F[i]->EdgeCount(); ++k) c += n.F[i]->Vertex(k)->ControlNetPoint();
            centre[i] = c / double(std::max(1u, n.F[i]->EdgeCount()));
        }
        // Card CAGE2 (7): faces at a tight turn (the faces round them turn by more than 20 degrees), and the ones next to
        // them: loops grading denser into a turn are fine, so their size steps do not count as uneven spacing.
        std::vector<ON_3dVector> fnormal(n.F.size());
        for (size_t i = 0; i < n.F.size(); ++i) fnormal[i] = newellNormal(n.F[i]);
        std::vector<char> bends(n.F.size(), 0), nearTurn(n.F.size(), 0);
        std::vector<std::vector<int>> fnbr(n.F.size());
        for (const auto* e : n.E) {
            if (e->FaceCount() != 2 || !e->Face(0) || !e->Face(1)) continue;
            const int a = n.fix.at(e->Face(0)), b = n.fix.at(e->Face(1));
            fnbr[size_t(a)].push_back(b), fnbr[size_t(b)].push_back(a);
            if (fnormal[size_t(a)] * fnormal[size_t(b)] < std::cos(20.0 * ON_PI / 180.0)) bends[size_t(a)] = bends[size_t(b)] = 1;
        }
        for (size_t i = 0; i < n.F.size(); ++i) {
            nearTurn[i] = bends[i];
            for (int j : fnbr[i]) nearTurn[i] = nearTurn[i] || bends[size_t(j)];
        }
        std::vector<std::pair<int, int>> across;
        for (const auto* e : n.E) {
            if (e->FaceCount() != 2 || isCreased(e) || !e->Face(0) || !e->Face(1)) continue;
            const int a = n.fix.at(e->Face(0)), b = n.fix.at(e->Face(1));
            parent[size_t(root(a))] = root(b);
            across.push_back({a, b});
        }
        std::map<int, std::vector<int>> groups;
        for (size_t i = 0; i < n.F.size(); ++i) groups[root(int(i))].push_back(int(i));
        std::map<int, std::vector<double>> ratios;
        for (const auto& [a, b] : across) {
            const int smaller = area[size_t(a)] <= area[size_t(b)] ? a : b;
            if (nearTurn[size_t(smaller)]) continue;  // graded into a turn
            const double lo = std::max(1e-30, std::min(area[size_t(a)], area[size_t(b)]));
            ratios[root(a)].push_back(std::max(area[size_t(a)], area[size_t(b)]) / lo);
        }
        for (const auto& [g, fs] : groups) {
            BasePanel p;
            p.faces = int(fs.size());
            double mean = 0;
            int counted = 0;
            ON_3dPoint c(0, 0, 0);
            for (int f : fs) {
                c += centre[size_t(f)];
                if (!nearTurn[size_t(f)]) mean += area[size_t(f)], ++counted;
            }
            mean /= double(std::max(counted, 1));
            p.centre = c / double(fs.size());
            double var = 0;
            for (int f : fs)
                if (!nearTurn[size_t(f)]) var += (area[size_t(f)] - mean) * (area[size_t(f)] - mean);
            p.areaCv = mean > 0 && counted ? std::sqrt(var / double(counted)) / mean : 0;
            const auto& rs = ratios[g];
            p.neighbourP95 = rs.empty() ? 1 : percentile(rs, 0.95);
            p.neighbourMax = rs.empty() ? 1 : *std::max_element(rs.begin(), rs.end());
            r.panels.push_back(p);
        }
        std::sort(r.panels.begin(), r.panels.end(), [](const BasePanel& a, const BasePanel& b) { return a.faces > b.faces; });
    }
    r.ok = true;
    return r;
}

}  // namespace dn

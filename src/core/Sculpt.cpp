// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Sculpting (docs/commands/sculpt.md, batch 18). See Sculpt.h for how it is put together. The brushes' formulas follow
// the user's own DONG CLAY (its performStroke), written again in C++ for nets of meshes, SubDs and NURBS surfaces.
#include "core/Picking.h"
#include "core/Sculpt.h"

#include <algorithm>
#include <thread>
#include <cctype>
#include <cmath>
#include <iterator>
#include <map>
#include <mutex>
#include <numeric>
#include <unordered_map>

#include "core/ControlPoints.h"
#include "core/Meshing.h"
#include "core/PointsFromObjects.h"  // closestOnTriangle
#include "core/SurfaceTools.h"

namespace dn {

// ---------------------------------------------------------------- the mask's user data

namespace {

class DnSculptMaskData : public ON_UserData {
    ON_OBJECT_DECLARE(DnSculptMaskData);

public:
    DnSculptMaskData()
    {
        m_userdata_uuid = ON_CLASS_ID(DnSculptMaskData);
        m_application_uuid = ON_UuidFromString("6b0a3f6e-6a5d-4d43-9c2e-2f3f5e0d6b71");  // DNURBS
        m_userdata_copycount = 1;
    }
    std::vector<unsigned> ids;  // a SubD's vertex ids (empty for meshes and breps: by index)
    std::vector<float> values;

    bool GetDescription(ON_wString& description) override
    {
        description = L"Sophicfire sculpt mask";
        return true;
    }
    bool Archive() const override { return true; }
    bool Write(ON_BinaryArchive& a) const override
    {
        if (!a.BeginWrite3dmChunk(TCODE_ANONYMOUS_CHUNK, 1, 0)) return false;
        bool ok = a.WriteInt(int(ids.size())) && a.WriteInt(int(values.size()));
        for (unsigned id : ids) ok = ok && a.WriteInt(id);
        if (ok && !values.empty()) ok = a.WriteFloat(values.size(), values.data());
        return a.EndWrite3dmChunk() && ok;
    }
    bool Read(ON_BinaryArchive& a) override
    {
        int major = 0, minor = 0;
        if (!a.BeginRead3dmChunk(TCODE_ANONYMOUS_CHUNK, &major, &minor)) return false;
        int ni = 0, nv = 0;
        bool ok = major == 1 && a.ReadInt(&ni) && a.ReadInt(&nv) && ni >= 0 && nv >= 0;
        if (ok) {
            ids.resize(size_t(ni));
            for (auto& id : ids) ok = ok && a.ReadInt(&id);
            values.resize(size_t(nv));
            if (ok && nv) ok = a.ReadFloat(values.size(), values.data());
        }
        return a.EndRead3dmChunk() && ok;
    }
};

ON_OBJECT_IMPLEMENT(DnSculptMaskData, ON_UserData, "4d1f2b77-9a3c-4c1e-8f0b-5e6a2d9c7b13");

std::vector<const ON_SubDVertex*> verticesInIdOrder(const ON_SubD& s)
{
    std::vector<const ON_SubDVertex*> out;
    ON_SubDVertexIterator it(s);
    for (const ON_SubDVertex* v = it.FirstVertex(); v; v = it.NextVertex()) out.push_back(v);
    std::sort(out.begin(), out.end(), [](const ON_SubDVertex* a, const ON_SubDVertex* b) { return a->m_id < b->m_id; });
    return out;
}

// Each face's NURBS control point grid size (0 x 0 for a face without one).
std::vector<std::pair<int, int>> brepGrids(const ON_Brep& b)
{
    std::vector<std::pair<int, int>> out;
    for (int f = 0; f < b.m_F.Count(); ++f) {
        ON_NurbsSurface ns;
        if (b.m_F[f].GetNurbForm(ns)) out.push_back({ns.CVCount(0), ns.CVCount(1)});
        else out.push_back({0, 0});
    }
    return out;
}

}  // namespace

size_t sculptMaskSize(const ON_Geometry& g)
{
    if (const auto* m = ON_Mesh::Cast(&g)) return size_t(m->VertexCount());
    if (const auto* s = ON_SubD::Cast(&g)) return size_t(s->VertexCount());
    if (const auto* b = ON_Brep::Cast(&g)) {
        size_t n = 0;
        for (const auto& [nu, nv] : brepGrids(*b)) n += size_t(nu * nv);
        return n;
    }
    return 0;
}

std::vector<float> sculptMask(const ON_Geometry& g)
{
    const auto* d = DnSculptMaskData::Cast(g.GetUserData(ON_CLASS_ID(DnSculptMaskData)));
    if (!d) return {};
    if (const auto* s = ON_SubD::Cast(&g)) {
        if (d->ids.size() != d->values.size()) return {};
        std::unordered_map<unsigned, float> by;
        for (size_t k = 0; k < d->ids.size(); ++k) by[d->ids[k]] = d->values[k];
        std::vector<float> out;
        bool any = false;
        for (const ON_SubDVertex* v : verticesInIdOrder(*s)) {
            auto it = by.find(v->m_id);
            out.push_back(it == by.end() ? 0.f : it->second);
            any = any || out.back() > 0;
        }
        return any ? out : std::vector<float>{};
    }
    if (d->values.size() != sculptMaskSize(g)) return {};
    return d->values;
}

bool setSculptMask(ON_Geometry& g, const std::vector<float>& mask)
{
    const size_t n = sculptMaskSize(g);
    if (!mask.empty() && mask.size() != n) return false;
    auto* d = DnSculptMaskData::Cast(g.GetUserData(ON_CLASS_ID(DnSculptMaskData)));
    const bool any = std::any_of(mask.begin(), mask.end(), [](float v) { return v > 0; });
    if (!any) {
        if (d) {
            g.DetachUserData(d);
            delete d;
        }
        return true;
    }
    if (!d) {
        d = new DnSculptMaskData;
        if (!g.AttachUserData(d)) {
            delete d;
            return false;
        }
    }
    d->ids.clear();
    d->values.clear();
    if (const auto* s = ON_SubD::Cast(&g)) {
        const auto vs = verticesInIdOrder(*s);
        for (size_t k = 0; k < vs.size(); ++k)
            if (mask[k] > 0) d->ids.push_back(vs[k]->m_id), d->values.push_back(std::clamp(mask[k], 0.f, 1.f));
    } else {
        d->values.resize(n);
        for (size_t k = 0; k < n; ++k) d->values[k] = std::clamp(mask[k], 0.f, 1.f);
    }
    return true;
}

bool hasSculptMask(const ON_Geometry& g)
{
    const auto m = sculptMask(g);
    return std::any_of(m.begin(), m.end(), [](float v) { return v > 0; });
}

std::vector<ON_3dPoint> sculptMaskPoints(const ON_Geometry& g)
{
    std::vector<ON_3dPoint> out;
    if (const auto* m = ON_Mesh::Cast(&g)) {
        for (int i = 0; i < m->VertexCount(); ++i) out.push_back(m->Vertex(i));
    } else if (const auto* s = ON_SubD::Cast(&g)) {
        for (const ON_SubDVertex* v : verticesInIdOrder(*s)) out.push_back(v->SurfacePoint());
    } else if (const auto* b = ON_Brep::Cast(&g)) {
        for (int f = 0; f < b->m_F.Count(); ++f) {
            ON_NurbsSurface ns;
            if (!b->m_F[f].GetNurbForm(ns)) continue;
            for (int j = 0; j < ns.CVCount(1); ++j)
                for (int i = 0; i < ns.CVCount(0); ++i) out.push_back(ns.PointAt(ns.GrevilleAbcissa(0, i), ns.GrevilleAbcissa(1, j)));
        }
    }
    return out;
}

bool transferSculptMask(const std::vector<const ON_Geometry*>& from, ON_Geometry& to)
{
    std::vector<ON_3dPoint> P;
    std::vector<float> V;
    bool any = false;
    for (const ON_Geometry* g : from) {
        if (!g) continue;
        const auto pts = sculptMaskPoints(*g);
        auto m = sculptMask(*g);
        if (m.size() != pts.size()) m.assign(pts.size(), 0.f);
        any = any || std::any_of(m.begin(), m.end(), [](float v) { return v > 0; });
        P.insert(P.end(), pts.begin(), pts.end());
        V.insert(V.end(), m.begin(), m.end());
    }
    if (!any || P.empty()) return false;
    const auto targets = sculptMaskPoints(to);
    if (targets.size() != sculptMaskSize(to)) return false;
    // A grid of buckets about two points a bucket; each target's nearest source point found ring by ring.
    ON_BoundingBox box;
    for (const auto& p : P) box.Set(p, true);
    const ON_3dVector d = box.Diagonal();
    const double vol = std::max(d.x, 1e-9) * std::max(d.y, 1e-9) * std::max(d.z, 1e-9);
    double cell = std::cbrt(2.0 * vol / double(P.size()));
    cell = std::max(cell, 1e-6 * std::max(1e-9, d.Length()));
    const int nx = std::max(1, int(d.x / cell) + 1), ny = std::max(1, int(d.y / cell) + 1), nz = std::max(1, int(d.z / cell) + 1);
    auto key = [&](int i, int j, int k) { return (size_t(k) * size_t(ny) + size_t(j)) * size_t(nx) + size_t(i); };
    std::unordered_map<size_t, std::vector<int>> buckets;
    auto cellOf = [&](const ON_3dPoint& p, int& i, int& j, int& k) {
        i = std::clamp(int((p.x - box.m_min.x) / cell), 0, nx - 1);
        j = std::clamp(int((p.y - box.m_min.y) / cell), 0, ny - 1);
        k = std::clamp(int((p.z - box.m_min.z) / cell), 0, nz - 1);
    };
    for (size_t n = 0; n < P.size(); ++n) {
        int i, j, k;
        cellOf(P[n], i, j, k);
        buckets[key(i, j, k)].push_back(int(n));
    }
    const int maxRing = std::max({nx, ny, nz});
    std::vector<float> out(targets.size(), 0.f);
    for (size_t t = 0; t < targets.size(); ++t) {
        const ON_3dPoint& q = targets[t];
        int ci, cj, ck;
        cellOf(q, ci, cj, ck);
        double best = 1e300;
        int bestN = -1;
        for (int r = 0; r <= maxRing; ++r) {
            // Every point in a ring r or further out is at least (r - 1) cells away from q (q may lie outside the box:
            // clamped cells only make this bound smaller, never wrong).
            if (bestN >= 0 && double(r - 1) * cell > std::sqrt(best)) break;
            for (int k = ck - r; k <= ck + r; ++k)
                for (int j = cj - r; j <= cj + r; ++j)
                    for (int i = ci - r; i <= ci + r; ++i) {
                        if (std::max({std::abs(i - ci), std::abs(j - cj), std::abs(k - ck)}) != r) continue;
                        if (i < 0 || j < 0 || k < 0 || i >= nx || j >= ny || k >= nz) continue;
                        auto it = buckets.find(key(i, j, k));
                        if (it == buckets.end()) continue;
                        for (int n : it->second) {
                            const double dd = q.DistanceToSquared(P[size_t(n)]);
                            if (dd < best) best = dd, bestN = n;
                        }
                    }
        }
        if (bestN >= 0) out[t] = V[size_t(bestN)];
    }
    return setSculptMask(to, out) && hasSculptMask(to);
}

// ---------------------------------------------------------------- brush names

namespace {

std::string lowered(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}

const char* const kBrushNames[kSculptBrushCount] = {"Clay",   "Standard", "Inflate", "Crease",    "Flatten", "Move",
                                                    "Smooth", "Pinch",    "SnakeHook", "Twist", "Mask",
                                                    "Trim",   "Polish",   "Line",      "Planar"};
const char* const kFalloffNames[5] = {"Brush", "Smooth", "Linear", "Sharp", "Flat"};

template <class E, size_t N>
std::optional<E> named(const char* const (&names)[N], const std::string& name)
{
    const std::string t = lowered(name);
    if (t.size() < 2) return std::nullopt;
    for (size_t k = 0; k < N; ++k)
        if (lowered(names[k]) == t) return E(k);
    for (size_t k = 0; k < N; ++k)
        if (lowered(names[k]).rfind(t, 0) == 0) return E(k);
    return std::nullopt;
}

}  // namespace

const char* sculptBrushName(SculptBrush b) { return kBrushNames[int(b)]; }
std::optional<SculptBrush> sculptBrushNamed(const std::string& name)
{
    // DONG CLAY's own names too.
    const std::string t = lowered(name);
    if (t == "normal" || t == "push") return SculptBrush::Standard;
    if (t == "drag" || t == "grab") return SculptBrush::Move;
    if (t == "spiral") return SculptBrush::Twist;
    return named<SculptBrush>(kBrushNames, name);
}
const char* sculptFalloffName(SculptFalloff f) { return kFalloffNames[int(f)]; }
std::optional<SculptFalloff> sculptFalloffNamed(const std::string& name) { return named<SculptFalloff>(kFalloffNames, name); }

// ---------------------------------------------------------------- the bounding volume tree over the net's faces

struct SculptBvh {
    struct Node {
        float lo[3], hi[3];
        int left = -1, right = -1;  // children (-1: a leaf)
        int first = 0, count = 0;   // a leaf's faces: order[first .. first + count)
        int parent = -1;
    };
    std::vector<Node> nodes;
    std::vector<int> order;     // faces, leaf by leaf
    std::vector<int> leafOf;    // per face, its leaf (-1: a dead face, or one in `extra`)
    // Dynamic topology (2026-11-18): faces made since the tree was built, looked through one by one until there are
    // enough of them to build it again.
    std::vector<int> extra;
    mutable std::vector<unsigned> stamp;  // per point, for gathering without repeats
    mutable unsigned now = 0;
};

namespace {

void grow(float lo[3], float hi[3], const ON_3dPoint& p)
{
    for (int a = 0; a < 3; ++a) {
        lo[a] = std::min(lo[a], float(p[a]));
        hi[a] = std::max(hi[a], float(p[a]));
    }
}

void faceBox(const SculptNet& net, int f, float lo[3], float hi[3])
{
    for (int k = 0; k < 4; ++k) {
        const int p = net.faces[size_t(f)][size_t(k)];
        if (p >= 0) grow(lo, hi, net.S[size_t(p)]);
    }
}

void resetBox(float lo[3], float hi[3])
{
    for (int a = 0; a < 3; ++a) lo[a] = 1e30f, hi[a] = -1e30f;
}

// How many nodes the tree over `count` faces has. A stretch of faces is always cut exactly in half, so the answer hangs
// on the count alone; `sizes` keeps each count met (no more than two a level).
int bvhNodeCount(int count, std::unordered_map<int, int>& sizes)
{
    if (count <= 4) return 1;
    if (auto it = sizes.find(count); it != sizes.end()) return it->second;
    const int half = count / 2;
    const int n = 1 + bvhNodeCount(half, sizes) + bvhNodeCount(count - half, sizes);
    sizes[count] = n;
    return n;
}

// Node `me` and all below it. Roadmap 15 (entering Sculpt on millions of faces): the nodes are in a vector sized
// beforehand, a node's left child right after it and its right child after the whole left tree (the numbering they had
// when each was appended as it was made), so the two halves share nothing and the top `threads` levels build theirs on
// a thread each. The tree is the same node for node: each half's faces are sorted among themselves as before.
int buildNode(SculptBvh& t, const SculptNet& net, const std::vector<ON_3dPoint>& centre, int first, int count, int parent, int me,
              const std::unordered_map<int, int>& sizes, int threads)
{
    t.nodes[size_t(me)] = {};
    t.nodes[size_t(me)].parent = parent;
    resetBox(t.nodes[size_t(me)].lo, t.nodes[size_t(me)].hi);
    if (count <= 4) {
        SculptBvh::Node& n = t.nodes[size_t(me)];
        for (int k = first; k < first + count; ++k) faceBox(net, t.order[size_t(k)], n.lo, n.hi);
        n.first = first, n.count = count;
        for (int k = first; k < first + count; ++k) t.leafOf[size_t(t.order[size_t(k)])] = me;
        return me;
    }
    float clo[3] = {1e30f, 1e30f, 1e30f}, chi[3] = {-1e30f, -1e30f, -1e30f};
    for (int k = first; k < first + count; ++k) grow(clo, chi, centre[size_t(t.order[size_t(k)])]);
    int axis = 0;
    for (int a = 1; a < 3; ++a)
        if (chi[a] - clo[a] > chi[axis] - clo[axis]) axis = a;
    const int half = count / 2;
    std::nth_element(t.order.begin() + first, t.order.begin() + first + half, t.order.begin() + first + count,
                     [&](int a, int b) { return centre[size_t(a)][axis] < centre[size_t(b)][axis]; });
    const int l = me + 1, r = l + (half <= 4 ? 1 : sizes.at(half));
    if (threads > 0 && count > 100000) {
        std::thread other([&] { buildNode(t, net, centre, first, half, me, l, sizes, threads - 1); });
        buildNode(t, net, centre, first + half, count - half, me, r, sizes, threads - 1);
        other.join();
    } else {
        buildNode(t, net, centre, first, half, me, l, sizes, 0);
        buildNode(t, net, centre, first + half, count - half, me, r, sizes, 0);
    }
    SculptBvh::Node& n = t.nodes[size_t(me)];
    n.left = l;
    n.right = r;
    // The box from the children's (2026-11-18: not from every face again at every level).
    for (int c : {l, r})
        for (int a = 0; a < 3; ++a) {
            n.lo[a] = std::min(n.lo[a], t.nodes[size_t(c)].lo[a]);
            n.hi[a] = std::max(n.hi[a], t.nodes[size_t(c)].hi[a]);
        }
    return me;
}

std::shared_ptr<SculptBvh> buildBvh(const SculptNet& net)
{
    auto t = std::make_shared<SculptBvh>();
    const int all = int(net.faces.size());
    t->order.reserve(size_t(all));
    for (int f = 0; f < all; ++f)
        if (net.faces[size_t(f)][0] >= 0) t->order.push_back(f);  // a dead face (dynamic topology) left out
    const int nf = int(t->order.size());
    t->leafOf.assign(size_t(all), -1);
    t->stamp.assign(net.P.size(), 0);
    if (!nf) return t;
    std::vector<ON_3dPoint> centre(static_cast<size_t>(all));
    for (int f = 0; f < all; ++f) {
        ON_3dVector c(0, 0, 0);
        int n = 0;
        for (int p : net.faces[size_t(f)])
            if (p >= 0) c += ON_3dVector(net.S[size_t(p)]), ++n;
        centre[size_t(f)] = ON_3dPoint(c / std::max(1, n));
    }
    std::unordered_map<int, int> sizes;
    t->nodes.resize(size_t(bvhNodeCount(nf, sizes)));
    buildNode(*t, net, centre, 0, nf, -1, 0, sizes, 2);  // two levels of halves: four threads at the most
    return t;
}

double boxDistance2(const SculptBvh::Node& n, const ON_3dPoint& c)
{
    double d2 = 0;
    for (int a = 0; a < 3; ++a) {
        const double v = c[a] < n.lo[a] ? n.lo[a] - c[a] : c[a] > n.hi[a] ? c[a] - n.hi[a] : 0;
        d2 += v * v;
    }
    return d2;
}

bool rayBox(const SculptBvh::Node& n, const ON_3dPoint& o, const ON_3dVector& d, const ON_3dVector& inv, double tmax)
{
    double t0 = 0, t1 = tmax;
    for (int a = 0; a < 3; ++a) {
        if (d[a] == 0) {  // parallel to this pair of sides: inside them or never
            const double pad = 1e-6 * (std::abs(n.lo[a]) + std::abs(n.hi[a])) + 1e-12;
            if (o[a] < n.lo[a] - pad || o[a] > n.hi[a] + pad) return false;
            continue;
        }
        double ta = (n.lo[a] - o[a]) * inv[a], tb = (n.hi[a] - o[a]) * inv[a];
        if (ta > tb) std::swap(ta, tb);
        // A little slack: the box is in floats.
        const double pad = 1e-6 * (std::abs(ta) + std::abs(tb)) + 1e-12;
        t0 = std::max(t0, ta - pad);
        t1 = std::min(t1, tb + pad);
        if (t0 > t1) return false;
    }
    return true;
}

// Möller–Trumbore: the ray's parameter where it meets the triangle (nothing when it misses).
std::optional<double> rayTriangle(const ON_3dPoint& o, const ON_3dVector& d, const ON_3dPoint& a, const ON_3dPoint& b,
                                  const ON_3dPoint& c)
{
    const ON_3dVector e1 = b - a, e2 = c - a;
    const ON_3dVector p = ON_CrossProduct(d, e2);
    const double det = e1 * p;
    if (std::abs(det) < 1e-300) return std::nullopt;
    const double inv = 1 / det;
    const ON_3dVector s = o - a;
    const double u = (s * p) * inv;
    if (u < -1e-12 || u > 1 + 1e-12) return std::nullopt;
    const ON_3dVector q = ON_CrossProduct(s, e1);
    const double v = (d * q) * inv;
    if (v < -1e-12 || u + v > 1 + 1e-12) return std::nullopt;
    const double t = (e2 * q) * inv;
    if (t < 0) return std::nullopt;
    return t;
}

ON_3dVector faceNormalOf(const std::vector<ON_3dPoint>& X, const std::array<int, 4>& f)
{
    ON_3dVector n;
    if (f[3] < 0 || f[3] == f[2]) n = ON_CrossProduct(X[size_t(f[1])] - X[size_t(f[0])], X[size_t(f[2])] - X[size_t(f[0])]);
    else n = ON_CrossProduct(X[size_t(f[2])] - X[size_t(f[0])], X[size_t(f[3])] - X[size_t(f[1])]);
    return n;  // not unit: its length is about twice the face's area (area weighting)
}

// Point -> faces and point -> neighbours, from the faces. (2026-11-18: without a list per point, so dynamic topology
// can make it again after each move that changed the faces.)
void buildAdjacency(SculptNet& net)
{
    const size_t np = net.P.size();
    auto corners = [](const std::array<int, 4>& f) { return f[0] < 0 ? 0 : (f[3] < 0 || f[3] == f[2]) ? 3 : 4; };
    net.faceStart.assign(np + 1, 0);
    for (const auto& f : net.faces)
        for (int k = 0, n = corners(f); k < n; ++k) ++net.faceStart[size_t(f[size_t(k)]) + 1];
    for (size_t i = 0; i < np; ++i) net.faceStart[i + 1] += net.faceStart[i];
    net.faceOf.assign(size_t(net.faceStart[np]), 0);
    std::vector<int> fill(net.faceStart.begin(), net.faceStart.end() - 1);
    for (size_t fi = 0; fi < net.faces.size(); ++fi) {
        const auto& f = net.faces[fi];
        for (int k = 0, n = corners(f); k < n; ++k) net.faceOf[size_t(fill[size_t(f[size_t(k)])]++)] = int(fi);
    }
    // Neighbours: the points next to it round its faces.
    net.ringStart.assign(np + 1, 0);
    net.ring.clear();
    net.ring.reserve(net.faceOf.size() + np);
    std::vector<int> nb;
    for (size_t i = 0; i < np; ++i) {
        nb.clear();
        for (int k = net.faceStart[i]; k < net.faceStart[i + 1]; ++k) {  // (the ends are set below)
            const auto& f = net.faces[size_t(net.faceOf[size_t(k)])];
            const int n = corners(f);
            for (int c = 0; c < n; ++c)
                if (f[size_t(c)] == int(i)) {
                    const int a = f[size_t((c + 1) % n)], b = f[size_t((c + n - 1) % n)];
                    if (a != int(i)) nb.push_back(a);
                    if (b != int(i)) nb.push_back(b);
                }
        }
        std::sort(nb.begin(), nb.end());
        nb.erase(std::unique(nb.begin(), nb.end()), nb.end());
        net.ring.insert(net.ring.end(), nb.begin(), nb.end());
        net.ringStart[i + 1] = int(net.ring.size());
    }
    net.faceEnd.assign(net.faceStart.begin() + 1, net.faceStart.end());
    net.ringEnd.assign(net.ringStart.begin() + 1, net.ringStart.end());
    net.adjacencyWaste = 0;
}

void computeAllNormals(SculptNet& net)
{
    net.faceN.resize(net.faces.size());
    for (size_t f = 0; f < net.faces.size(); ++f)
        net.faceN[f] = net.faces[f][0] < 0 ? ON_3dVector::ZeroVector : faceNormalOf(net.S, net.faces[f]);
    net.N.assign(net.P.size(), ON_3dVector::ZeroVector);
    for (size_t i = 0; i < net.P.size(); ++i) {
        ON_3dVector n(0, 0, 0);
        for (int k = net.faceStart[i]; k < net.faceEnd[i]; ++k) n += net.faceN[size_t(net.faceOf[size_t(k)])];
        if (n.Unitize()) net.N[i] = n;
    }
}

double boxSize(const std::vector<ON_3dPoint>& pts)
{
    ON_BoundingBox b;
    for (const auto& p : pts) b.Set(p, true);
    return b.IsValid() ? std::max(b.Diagonal().Length(), 1e-9) : 1;
}

// A quantised key for points at one place (within `tol`).
struct PlaceKey {
    long long x, y, z;
    bool operator==(const PlaceKey&) const = default;
};
struct PlaceHash {
    size_t operator()(const PlaceKey& k) const
    {
        return size_t(k.x * 73856093LL) ^ size_t(k.y * 19349663LL) ^ size_t(k.z * 83492791LL);
    }
};
// Points at one place (within tol) joined: the joined index of each.
class Welder {
public:
    explicit Welder(double tol) : m_tol(tol) {}
    int add(const ON_3dPoint& p)
    {
        const long long x = std::llround(p.x / m_tol), y = std::llround(p.y / m_tol), z = std::llround(p.z / m_tol);
        for (long long dx = -1; dx <= 1; ++dx)
            for (long long dy = -1; dy <= 1; ++dy)
                for (long long dz = -1; dz <= 1; ++dz) {
                    auto it = m_map.find({x + dx, y + dy, z + dz});
                    if (it == m_map.end()) continue;
                    for (int k : it->second)
                        if (m_points[size_t(k)].DistanceTo(p) <= m_tol) return k;
                }
        const int k = int(m_points.size());
        m_points.push_back(p);
        m_map[{x, y, z}].push_back(k);
        return k;
    }
    int find(const ON_3dPoint& p) const
    {
        const long long x = std::llround(p.x / m_tol), y = std::llround(p.y / m_tol), z = std::llround(p.z / m_tol);
        for (long long dx = -1; dx <= 1; ++dx)
            for (long long dy = -1; dy <= 1; ++dy)
                for (long long dz = -1; dz <= 1; ++dz) {
                    auto it = m_map.find({x + dx, y + dy, z + dz});
                    if (it == m_map.end()) continue;
                    for (int k : it->second)
                        if (m_points[size_t(k)].DistanceTo(p) <= m_tol) return k;
                }
        return -1;
    }
    const std::vector<ON_3dPoint>& points() const { return m_points; }

private:
    double m_tol;
    std::vector<ON_3dPoint> m_points;
    std::unordered_map<PlaceKey, std::vector<int>, PlaceHash> m_map;
};

ON_3dPoint meshVertex(const ON_Mesh& m, int i)
{
    return m.HasDoublePrecisionVertices() ? m.m_dV[i] : ON_3dPoint(m.m_V[i]);
}

// ---- reading each kind

bool readMesh(const ON_Mesh& m, SculptNet& net)
{
    const int nv = m.VertexCount();
    if (nv < 3 || m.FaceCount() < 1) return false;
    net.kind = SculptNet::Kind::Mesh;
    // Vertices at one place joined (exactly, as ON_MeshTopology does): sorted by place.
    std::vector<int> order(static_cast<size_t>(nv));
    std::iota(order.begin(), order.end(), 0);
    std::vector<ON_3dPoint> X(static_cast<size_t>(nv));
    for (int i = 0; i < nv; ++i) X[size_t(i)] = meshVertex(m, i);
    const auto before = [&](int a, int b) {
        const ON_3dPoint &p = X[size_t(a)], &q = X[size_t(b)];
        return p.x != q.x ? p.x < q.x : p.y != q.y ? p.y < q.y : p.z != q.z ? p.z < q.z : a < b;
    };
    if (nv > 400000) {
        // Roadmap 15: four quarters sorted on a thread each, then merged. No two vertices are equal in this order (the
        // index decides), so there is one sorted order and this is it.
        const auto b0 = order.begin();
        const std::ptrdiff_t q = std::ptrdiff_t(order.size() / 4);
        {
            std::thread t1([&] { std::sort(b0, b0 + q, before); });
            std::thread t2([&] { std::sort(b0 + q, b0 + 2 * q, before); });
            std::thread t3([&] { std::sort(b0 + 2 * q, b0 + 3 * q, before); });
            std::sort(b0 + 3 * q, order.end(), before);
            t1.join(), t2.join(), t3.join();
        }
        {
            std::thread t1([&] { std::inplace_merge(b0, b0 + q, b0 + 2 * q, before); });
            std::inplace_merge(b0 + 2 * q, b0 + 3 * q, order.end(), before);
            t1.join();
        }
        std::inplace_merge(b0, b0 + 2 * q, order.end(), before);
    } else {
        std::sort(order.begin(), order.end(), before);
    }
    net.vertexPoint.assign(size_t(nv), -1);
    std::vector<int> first;  // each point's first vertex
    for (size_t k = 0; k < order.size(); ++k) {
        const int v = order[k];
        if (k > 0 && X[size_t(order[k - 1])] == X[size_t(v)]) net.vertexPoint[size_t(v)] = net.vertexPoint[size_t(order[k - 1])];
        else net.vertexPoint[size_t(v)] = int(first.size()), first.push_back(v);
    }
    // Points numbered in the order of their first vertex (so a mesh without duplicates keeps its numbering).
    std::vector<int> renumber(first.size());
    std::vector<int> byFirst(first.size());
    std::iota(byFirst.begin(), byFirst.end(), 0);
    std::sort(byFirst.begin(), byFirst.end(), [&](int a, int b) { return first[size_t(a)] < first[size_t(b)]; });
    for (size_t k = 0; k < byFirst.size(); ++k) renumber[size_t(byFirst[k])] = int(k);
    for (int& p : net.vertexPoint) p = renumber[size_t(p)];
    net.P.assign(first.size(), ON_3dPoint::Origin);
    for (int v = 0; v < nv; ++v) net.P[size_t(net.vertexPoint[size_t(v)])] = X[size_t(v)];
    net.S = net.P;
    net.faces.reserve(size_t(m.FaceCount()));
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& mf = m.m_F[f];
        if (!mf.IsValid(nv)) return false;  // the net's faces are the mesh's, one for one
        std::array<int, 4> q{};
        for (int k = 0; k < 4; ++k) q[size_t(k)] = net.vertexPoint[size_t(mf.vi[k])];
        if (mf.IsTriangle()) q[3] = -1;
        net.faces.push_back(q);
    }
    // The faces round each vertex of m_V (for its own normal): faces in the same numbering as m_F.
    net.vfStart.assign(size_t(nv) + 1, 0);
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& mf = m.m_F[f];
        for (int k = 0; k < (mf.IsTriangle() ? 3 : 4); ++k) ++net.vfStart[size_t(mf.vi[k]) + 1];
    }
    for (int i = 0; i < nv; ++i) net.vfStart[size_t(i) + 1] += net.vfStart[size_t(i)];
    net.vf.assign(size_t(net.vfStart.back()), 0);
    std::vector<int> fill(net.vfStart.begin(), net.vfStart.end() - 1);
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& mf = m.m_F[f];
        for (int k = 0; k < (mf.IsTriangle() ? 3 : 4); ++k) net.vf[size_t(fill[size_t(mf.vi[k])]++)] = f;
    }
    // The mask: a point's value is its vertices' largest.
    net.mask.assign(net.P.size(), 0.f);
    const auto mask = sculptMask(m);
    if (!mask.empty())
        for (int v = 0; v < nv; ++v) net.mask[size_t(net.vertexPoint[size_t(v)])] = std::max(net.mask[size_t(net.vertexPoint[size_t(v)])], mask[size_t(v)]);
    return true;
}

bool readSubD(const ON_SubD& s, SculptNet& net)
{
    net.kind = SculptNet::Kind::SubD;
    const auto vs = verticesInIdOrder(s);
    if (vs.size() < 3) return false;
    std::unordered_map<const ON_SubDVertex*, int> index;
    for (size_t k = 0; k < vs.size(); ++k) {
        index[vs[k]] = int(k);
        net.P.push_back(vs[k]->ControlNetPoint());
        net.S.push_back(vs[k]->SurfacePoint());
        net.subdIds.push_back(vs[k]->m_id);
    }
    ON_SubDFaceIterator fit(s);
    for (const ON_SubDFace* f = fit.FirstFace(); f; f = fit.NextFace()) {
        const unsigned c = f->EdgeCount();
        std::vector<int> ids;
        for (unsigned k = 0; k < c; ++k) {
            auto it = index.find(f->Vertex(k));
            if (it != index.end()) ids.push_back(it->second);
        }
        if (ids.size() == 4) net.faces.push_back({ids[0], ids[1], ids[2], ids[3]});
        else if (ids.size() == 3) net.faces.push_back({ids[0], ids[1], ids[2], -1});
        else
            for (size_t k = 1; k + 1 < ids.size(); ++k) net.faces.push_back({ids[0], ids[k], ids[k + 1], -1});
    }
    net.mask.assign(net.P.size(), 0.f);
    const auto mask = sculptMask(s);
    if (mask.size() == net.P.size()) net.mask = mask;
    return true;
}

bool readBrep(const ON_Brep& b, SculptNet& net)
{
    net.kind = SculptNet::Kind::Brep;
    ON_BoundingBox box = b.BoundingBox();
    const double tol = 1e-9 * (1 + (box.IsValid() ? box.Diagonal().Length() : 1));
    Welder weld(tol);
    const auto mask = sculptMask(b);
    size_t slot = 0;
    std::vector<ON_3dPoint> S;
    std::vector<float> pmask;
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        ON_NurbsSurface ns;
        if (!b.m_F[fi].GetNurbForm(ns)) return false;
        SculptNet::FaceGrid grid;
        grid.nu = ns.CVCount(0), grid.nv = ns.CVCount(1);
        grid.point.resize(size_t(grid.nu * grid.nv));
        const bool rev = b.m_F[fi].m_bRev;
        for (int j = 0; j < grid.nv; ++j)
            for (int i = 0; i < grid.nu; ++i) {
                ON_3dPoint cv;
                ns.GetCV(i, j, cv);
                const int p = weld.add(cv);
                grid.point[size_t(i + j * grid.nu)] = p;
                if (size_t(p) >= S.size()) {
                    S.resize(size_t(p) + 1);
                    pmask.resize(size_t(p) + 1, 0.f);
                    S[size_t(p)] = ns.PointAt(ns.GrevilleAbcissa(0, i), ns.GrevilleAbcissa(1, j));
                }
                if (!mask.empty()) pmask[size_t(p)] = std::max(pmask[size_t(p)], mask[slot]);
                ++slot;
            }
        for (int j = 0; j + 1 < grid.nv; ++j)
            for (int i = 0; i + 1 < grid.nu; ++i) {
                int a = grid.point[size_t(i + j * grid.nu)], bb = grid.point[size_t(i + 1 + j * grid.nu)],
                    c = grid.point[size_t(i + 1 + (j + 1) * grid.nu)], d = grid.point[size_t(i + (j + 1) * grid.nu)];
                if (rev) std::swap(bb, d);
                // Corners at one place (a pole) make a triangle; two make nothing.
                std::vector<int> q;
                for (int p : {a, bb, c, d})
                    if (std::find(q.begin(), q.end(), p) == q.end()) q.push_back(p);
                if (q.size() == 4) net.faces.push_back({q[0], q[1], q[2], q[3]});
                else if (q.size() == 3) net.faces.push_back({q[0], q[1], q[2], -1});
            }
        net.grids.push_back(std::move(grid));
    }
    net.P = weld.points();
    net.S = S;
    net.mask = pmask;
    return true;
}

}  // namespace

std::optional<SculptNet> sculptNetOf(const ON_Geometry& g, bool withTree)
{
    SculptNet net;
    bool ok = false;
    if (const auto* m = ON_Mesh::Cast(&g)) ok = readMesh(*m, net);
    else if (const auto* s = ON_SubD::Cast(&g)) ok = readSubD(*s, net);
    else if (const auto* b = ON_Brep::Cast(&g)) ok = readBrep(*b, net);
    if (!ok || net.P.empty() || net.faces.empty()) return std::nullopt;
    buildAdjacency(net);
    computeAllNormals(net);
    net.size = boxSize(net.S);
    if (withTree) net.bvh = buildBvh(net);
    return net;
}

void sculptBuildTree(SculptNet& net)
{
    net.bvh = buildBvh(net);
}

// ---------------------------------------------------------------- refresh, refit, queries

namespace {

// The faces round the moved points, and the points round those faces.
void around(const SculptNet& net, const std::vector<int>& moved, std::vector<int>& faces, std::vector<int>& points)
{
    std::vector<char> seenF(net.faces.size(), 0), seenP(net.P.size(), 0);
    for (int p : moved)
        for (int k = net.faceStart[size_t(p)]; k < net.faceEnd[size_t(p)]; ++k) {
            const int f = net.faceOf[size_t(k)];
            if (seenF[size_t(f)]) continue;
            seenF[size_t(f)] = 1;
            faces.push_back(f);
            for (int q : net.faces[size_t(f)])
                if (q >= 0 && !seenP[size_t(q)]) seenP[size_t(q)] = 1, points.push_back(q);
        }
}

}  // namespace

void sculptRefresh(SculptNet& net, const std::vector<int>* moved, const ON_Geometry* made)
{
    // Surface places.
    if (net.kind == SculptNet::Kind::Mesh) {
        if (moved)
            for (int p : *moved) net.S[size_t(p)] = net.P[size_t(p)];
        else net.S = net.P;
    } else if (net.kind == SculptNet::Kind::SubD) {
        if (const auto* s = made ? ON_SubD::Cast(made) : nullptr) {
            const auto vs = verticesInIdOrder(*s);
            if (vs.size() == net.P.size())
                for (size_t k = 0; k < vs.size(); ++k) net.S[k] = vs[k]->SurfacePoint();
        }
    } else if (const auto* b = made ? ON_Brep::Cast(made) : nullptr) {
        // Greville points of the made faces, matched to the net's points by their control points' places.
        const double tol = 1e-7 * net.size;
        Welder weld(tol);
        for (const auto& p : net.P) weld.add(p);
        for (int fi = 0; fi < b->m_F.Count(); ++fi) {
            ON_NurbsSurface ns;
            if (!b->m_F[fi].GetNurbForm(ns)) continue;
            for (int j = 0; j < ns.CVCount(1); ++j)
                for (int i = 0; i < ns.CVCount(0); ++i) {
                    ON_3dPoint cv;
                    ns.GetCV(i, j, cv);
                    const int p = weld.find(cv);
                    if (p >= 0 && size_t(p) < net.S.size()) net.S[size_t(p)] = ns.PointAt(ns.GrevilleAbcissa(0, i), ns.GrevilleAbcissa(1, j));
                }
        }
    }
    // Normals.
    if (!moved || net.kind != SculptNet::Kind::Mesh) {
        computeAllNormals(net);
        return;
    }
    std::vector<int> faces, points;
    around(net, *moved, faces, points);
    for (int f : faces) net.faceN[size_t(f)] = faceNormalOf(net.S, net.faces[size_t(f)]);
    for (int i : points) {
        ON_3dVector n(0, 0, 0);
        for (int k = net.faceStart[size_t(i)]; k < net.faceEnd[size_t(i)]; ++k) n += net.faceN[size_t(net.faceOf[size_t(k)])];
        if (n.Unitize()) net.N[size_t(i)] = n;
    }
}

void sculptRefit(SculptNet& net, const std::vector<int>* moved)
{
    if (!net.bvh) return;
    SculptBvh& t = *net.bvh;
    if (!moved || net.kind != SculptNet::Kind::Mesh) {
        // Every node again, children before parents (they come after them in the list).
        for (int k = int(t.nodes.size()) - 1; k >= 0; --k) {
            SculptBvh::Node& n = t.nodes[size_t(k)];
            resetBox(n.lo, n.hi);
            if (n.left < 0)
                for (int q = n.first; q < n.first + n.count; ++q) faceBox(net, t.order[size_t(q)], n.lo, n.hi);
            else
                for (int c : {n.left, n.right})
                    for (int a = 0; a < 3; ++a) {
                        n.lo[a] = std::min(n.lo[a], t.nodes[size_t(c)].lo[a]);
                        n.hi[a] = std::max(n.hi[a], t.nodes[size_t(c)].hi[a]);
                    }
        }
        return;
    }
    std::vector<int> faces, points;
    around(net, *moved, faces, points);
    std::vector<int> dirty;
    std::vector<char> mark(t.nodes.size(), 0);
    for (int f : faces)
        for (int n = t.leafOf[size_t(f)]; n >= 0 && !mark[size_t(n)]; n = t.nodes[size_t(n)].parent) mark[size_t(n)] = 1, dirty.push_back(n);
    std::sort(dirty.begin(), dirty.end(), std::greater<int>());
    for (int k : dirty) {
        SculptBvh::Node& n = t.nodes[size_t(k)];
        resetBox(n.lo, n.hi);
        if (n.left < 0)
            for (int q = n.first; q < n.first + n.count; ++q) faceBox(net, t.order[size_t(q)], n.lo, n.hi);
        else
            for (int c : {n.left, n.right})
                for (int a = 0; a < 3; ++a) {
                    n.lo[a] = std::min(n.lo[a], t.nodes[size_t(c)].lo[a]);
                    n.hi[a] = std::max(n.hi[a], t.nodes[size_t(c)].hi[a]);
                }
    }
}

std::optional<SculptHit> sculptRayHit(const SculptNet& net, const ON_Line& ray)
{
    if (!net.bvh || (net.bvh->nodes.empty() && net.bvh->extra.empty())) return std::nullopt;
    const ON_3dPoint o = ray.from;
    const ON_3dVector d = ray.to - ray.from;
    if (d.IsZero()) return std::nullopt;
    const ON_3dVector inv(d.x != 0 ? 1 / d.x : 1e300, d.y != 0 ? 1 / d.y : 1e300, d.z != 0 ? 1 / d.z : 1e300);
    double best = 1e300;
    int bestFace = -1;
    const SculptBvh& t = *net.bvh;
    std::vector<int> stack;
    if (!t.nodes.empty()) stack.push_back(0);
    auto face = [&](int f) {
        const auto& F = net.faces[size_t(f)];
        if (F[0] < 0) return;  // dead (dynamic topology)
        const auto& S = net.S;
        auto test = [&](int a, int b, int c) {
            if (const auto h = rayTriangle(o, d, S[size_t(a)], S[size_t(b)], S[size_t(c)]); h && *h < best) best = *h, bestFace = f;
        };
        test(F[0], F[1], F[2]);
        if (F[3] >= 0 && F[3] != F[2]) test(F[0], F[2], F[3]);
    };
    for (int f : t.extra) face(f);
    while (!stack.empty()) {
        const int k = stack.back();
        stack.pop_back();
        const SculptBvh::Node& n = t.nodes[size_t(k)];
        if (!rayBox(n, o, d, inv, best)) continue;
        if (n.left >= 0) {
            stack.push_back(n.left);
            stack.push_back(n.right);
            continue;
        }
        for (int q = n.first; q < n.first + n.count; ++q) face(t.order[size_t(q)]);
    }
    if (bestFace < 0) return std::nullopt;
    SculptHit h;
    h.t = best;
    h.point = o + best * d;
    ON_3dVector n = net.faceN[size_t(bestFace)];
    n.Unitize();
    h.normal = n;
    return h;
}

std::vector<int> sculptPointsNear(const SculptNet& net, const ON_3dPoint& c, double radius)
{
    std::vector<int> out;
    if (!net.bvh || (net.bvh->nodes.empty() && net.bvh->extra.empty())) return out;
    const SculptBvh& t = *net.bvh;
    if (t.stamp.size() != net.P.size()) t.stamp.assign(net.P.size(), 0);
    if (++t.now == 0) std::fill(t.stamp.begin(), t.stamp.end(), 0u), t.now = 1;
    const double r2 = radius * radius;
    auto face = [&](int f) {
        for (int p : net.faces[size_t(f)]) {
            if (p < 0 || t.stamp[size_t(p)] == t.now) continue;
            t.stamp[size_t(p)] = t.now;
            if (net.S[size_t(p)].DistanceToSquared(c) <= r2) out.push_back(p);
        }
    };
    for (int f : t.extra) face(f);
    std::vector<int> stack;
    if (!t.nodes.empty()) stack.push_back(0);
    while (!stack.empty()) {
        const int k = stack.back();
        stack.pop_back();
        const SculptBvh::Node& n = t.nodes[size_t(k)];
        if (boxDistance2(n, c) > r2 * (1 + 1e-9) + 1e-18) continue;
        if (n.left >= 0) {
            stack.push_back(n.left);
            stack.push_back(n.right);
            continue;
        }
        for (int q = n.first; q < n.first + n.count; ++q) face(t.order[size_t(q)]);
    }
    std::sort(out.begin(), out.end());  // the same order whichever way the tree was walked
    return out;
}

std::optional<SculptNearest> sculptClosest(const SculptNet& net, const ON_3dPoint& p)
{
    if (!net.bvh || (net.bvh->nodes.empty() && net.bvh->extra.empty())) return std::nullopt;
    const SculptBvh& t = *net.bvh;
    double best = 1e300;
    SculptNearest out;
    auto face = [&](int f) {
        const auto& F = net.faces[size_t(f)];
        if (F[0] < 0) return;  // dead (dynamic topology)
        auto test = [&](int a, int b, int c) {
            const ON_3dPoint q = closestOnTriangle(p, net.S[size_t(a)], net.S[size_t(b)], net.S[size_t(c)]);
            const double d2 = q.DistanceToSquared(p);
            if (d2 >= best) return;
            best = d2;
            out.point = q;
            out.face = f;
            out.corner = {a, b, c};
        };
        test(F[0], F[1], F[2]);
        if (F[3] >= 0 && F[3] != F[2]) test(F[0], F[2], F[3]);
    };
    for (int f : t.extra) face(f);
    std::vector<int> stack;
    if (!t.nodes.empty()) stack.push_back(0);
    while (!stack.empty()) {
        const int k = stack.back();
        stack.pop_back();
        const SculptBvh::Node& n = t.nodes[size_t(k)];
        // (A little slack: the boxes are in floats.)
        if (boxDistance2(n, p) > best * (1 + 1e-6) + 1e-12) continue;
        if (n.left >= 0) {
            // The nearer child last, so it is looked at first.
            const double dl = boxDistance2(t.nodes[size_t(n.left)], p), dr = boxDistance2(t.nodes[size_t(n.right)], p);
            stack.push_back(dl < dr ? n.right : n.left);
            stack.push_back(dl < dr ? n.left : n.right);
            continue;
        }
        for (int q = n.first; q < n.first + n.count; ++q) face(t.order[size_t(q)]);
    }
    if (out.face < 0) return std::nullopt;
    out.distance = std::sqrt(best);
    // Its weights on the triangle's corners (by areas; a triangle of no area: all on the nearest corner).
    const ON_3dPoint &A = net.S[size_t(out.corner[0])], &B = net.S[size_t(out.corner[1])], &C = net.S[size_t(out.corner[2])];
    const ON_3dVector n = ON_CrossProduct(B - A, C - A);
    const double area2 = n * n;
    if (area2 > 1e-300) {
        out.weight[1] = ON_CrossProduct(out.point - A, C - A) * n / area2;
        out.weight[2] = ON_CrossProduct(B - A, out.point - A) * n / area2;
        out.weight[1] = std::clamp(out.weight[1], 0.0, 1.0);
        out.weight[2] = std::clamp(out.weight[2], 0.0, 1.0 - out.weight[1]);
        out.weight[0] = 1 - out.weight[1] - out.weight[2];
    } else {
        int nearest = 0;
        for (int k = 1; k < 3; ++k)
            if (net.S[size_t(out.corner[size_t(k)])].DistanceToSquared(p) < net.S[size_t(out.corner[size_t(nearest)])].DistanceToSquared(p)) nearest = k;
        out.weight[size_t(nearest)] = 1;
    }
    ON_3dVector fn = net.faceN[size_t(out.face)];
    if (!fn.Unitize()) {
        fn = net.N[size_t(out.corner[0])] * out.weight[0] + net.N[size_t(out.corner[1])] * out.weight[1] + net.N[size_t(out.corner[2])] * out.weight[2];
        if (!fn.Unitize()) fn = ON_3dVector::ZAxis;
    }
    out.normal = fn;
    return out;
}

SculptNet sculptCopy(const SculptNet& net)
{
    SculptNet out = net;
    if (net.bvh) out.bvh = std::make_shared<SculptBvh>(*net.bvh);
    return out;
}

// ---------------------------------------------------------------- dabs

namespace {

double smoothstep01(double t) { return t * t * (3 - 2 * t); }
// The plateau DONG CLAY uses for Flatten and Drag: 1 across the inner 60 % of the radius, easing to 0 at the rim.
double plateau(double t)
{
    const double u = std::clamp((1 - t) / 0.6, 0.0, 1.0);
    return 1 - smoothstep01(u);
}
// The falloff on t (1 at the middle, 0 at the rim): the brush's own curve (`power`, or the plateau when power is 0),
// unless the settings put another on every brush.
double shaped(double t, SculptFalloff f, double power)
{
    switch (f) {
    case SculptFalloff::Smooth: return smoothstep01(t);
    case SculptFalloff::Linear: return t;
    case SculptFalloff::Sharp: return t * t * t * t;
    case SculptFalloff::Flat: return plateau(t);
    case SculptFalloff::Brush: break;
    }
    return power == 0 ? plateau(t) : std::pow(t, power);
}

}  // namespace

double sculptFalloffValue(double t, SculptFalloff f, double power) { return shaped(std::clamp(t, 0.0, 1.0), f, power); }

bool sculptRegionPlane(const SculptNet& net, const ON_3dPoint& centre, double radius, ON_3dPoint& at, ON_3dVector& normal)
{
    const auto idx = sculptPointsNear(net, centre, radius);
    if (idx.empty()) return false;
    ON_3dVector n(0, 0, 0), mid(0, 0, 0);
    for (int i : idx) n += net.N[size_t(i)], mid += ON_3dVector(net.S[size_t(i)]);
    if (!n.Unitize()) return false;
    at = ON_3dPoint(mid / double(idx.size()));
    normal = n;
    return true;
}

bool sculptPolishPlane(const SculptNet& net, const std::vector<ON_3dPoint>& centres, double radius, double degrees, const ON_3dVector* given,
                       ON_3dPoint& at, ON_3dVector& normal, double* spread)
{
    std::vector<int> idx;
    {
        std::vector<char> seen(net.P.size(), 0);
        for (const auto& c : centres)
            for (int i : sculptPointsNear(net, c, radius))
                if (!seen[size_t(i)]) seen[size_t(i)] = 1, idx.push_back(i);
    }
    if (idx.empty()) return false;
    ON_3dVector n0 = ON_3dVector::ZeroVector;
    if (given) n0 = *given;
    else {
        for (const auto& c : centres)
            for (int i : sculptPointsNear(net, c, 0.5 * radius)) n0 += net.N[size_t(i)];
        if (n0.IsZero())
            for (int i : idx) n0 += net.N[size_t(i)];
    }
    if (!n0.Unitize()) return false;
    const double angle = std::clamp(degrees, 1.0, 89.0) * ON_PI / 180.0;
    const double cosMove = std::cos(angle), cosFit = std::cos(std::min(angle, 15.0 * ON_PI / 180.0));
    std::vector<int> fit, all;
    for (int i : idx) {
        const double cs = net.N[size_t(i)] * n0;
        if (cs >= cosMove) all.push_back(i);
        if (cs >= cosFit) fit.push_back(i);
    }
    if (fit.size() < 6) fit = all;
    if (fit.empty()) return false;
    ON_3dVector mean(0, 0, 0);
    for (int i : fit) mean += ON_3dVector(net.S[size_t(i)]);
    mean /= double(fit.size());
    at = ON_3dPoint(mean);
    normal = n0;
    if (!given && fit.size() >= 3) {
        double xx = 0, yy = 0, zz = 0, xy = 0, yz = 0, xz = 0;
        for (int i : fit) {
            const ON_3dVector v = ON_3dVector(net.S[size_t(i)]) - mean;
            xx += v.x * v.x, yy += v.y * v.y, zz += v.z * v.z, xy += v.x * v.y, yz += v.y * v.z, xz += v.x * v.z;
        }
        double e1 = 0, e2 = 0, e3 = 0;
        ON_3dVector E1, E2, E3;
        if (ON_Sym3x3EigenSolver(xx, yy, zz, xy, yz, xz, &e1, E1, &e2, E2, &e3, E3)) {
            ON_3dVector least = std::abs(e1) <= std::abs(e2) && std::abs(e1) <= std::abs(e3) ? E1 : std::abs(e2) <= std::abs(e3) ? E2 : E3;
            // The flattest direction, when it is the face's own (a strip of points in a line fits any plane round it).
            if (least.Unitize() && std::abs(least * n0) >= cosMove) normal = least * n0 < 0 ? -least : least;
        }
    }
    if (spread) {
        *spread = 0;
        for (int i : all) *spread = std::max(*spread, std::abs((net.S[size_t(i)] - at) * normal));
    }
    return true;
}

namespace {

// Card SCULPT-AI-H, the Line brush: a V groove. The radius is its half width, and a point at the distance x across from
// the brush's middle is to lie depth x (1 - x / radius) below where the surface was when the stroke began, along the
// normal it had there. A point is only ever taken deeper, never back: the dabs along a stroke leave the groove their
// cones have in common, with a sharp bottom under the stroke's line and sharp rims half a width either side, however
// the dabs overlap. Inverted (or a negative depth): a ridge of the same section.
void lineDab(const SculptNet& net, const SculptSettings& s, bool invert, const SculptDab& dab, SculptStep& step, std::vector<int>& slot)
{
    const double r = s.radius;
    const double st = std::clamp(s.strength, 0.0, kSculptMaxStrength);
    double depth = dab.lineDepth != 0 ? dab.lineDepth : r * st / 50.0;
    if (invert) depth = -depth;
    if (depth == 0) return;
    // The points as they are now lie up to the depth below where they were: the reach is taken that much wider.
    const auto idx = sculptPointsNear(net, dab.centre, std::sqrt(r * r + depth * depth) * 1.001);
    if (idx.empty()) return;
    if (slot.size() != net.P.size()) slot.assign(net.P.size(), -1);
    for (int i : idx) {
        const size_t u = size_t(i);
        const double free = 1 - std::clamp(double(net.mask[u]), 0.0, 1.0);
        if (free <= 0) continue;
        const ON_3dPoint& S = net.S[u];
        const ON_3dPoint B = dab.base && u < dab.base->size() ? (*dab.base)[u] : S;
        ON_3dVector bn = dab.baseN && u < dab.baseN->size() ? (*dab.baseN)[u] : net.N[u];
        if (!bn.Unitize()) continue;
        const ON_3dVector off = B - dab.centre;
        const double x = (off - bn * (off * bn)).Length();  // across, whatever depth the brush's middle is at
        if (x >= r) continue;
        const double want = depth * (1 - x / r) * free;  // below where it was
        const double now = (B - S) * bn;
        if (depth > 0 ? want <= now : want >= now) continue;
        const ON_3dVector d = bn * (now - want);
        int& k = slot[u];
        if (k < 0) {
            k = int(step.points.size());
            step.points.push_back(i);
            step.delta.push_back(d);
            step.maskDelta.push_back(0.f);
        } else if (d.LengthSquared() > step.delta[size_t(k)].LengthSquared()) step.delta[size_t(k)] = d;  // two copies: the deeper, not both
    }
}

}  // namespace

void sculptDab(const SculptNet& net, const SculptSettings& s, SculptBrush brush, bool invert, const SculptDab& dab,
               SculptStep& step, std::vector<int>& slot)
{
    const double r = s.radius;
    if (!(r > 0)) return;
    const ON_3dPoint c = dab.centre;
    if (brush == SculptBrush::Line) {
        lineDab(net, s, invert, dab, step, slot);
        return;
    }
    const auto idx = sculptPointsNear(net, c, r);
    if (idx.empty()) return;
    if (slot.size() != net.P.size()) slot.assign(net.P.size(), -1);
    // The region's normal and middle (DONG CLAY: the sum of the normals under the brush, the average of the places).
    ON_3dVector n(0, 0, 0), mid(0, 0, 0);
    for (int i : idx) n += net.N[size_t(i)], mid += ON_3dVector(net.S[size_t(i)]);
    if (!n.Unitize()) return;
    const ON_3dPoint plane = ON_3dPoint(mid / double(idx.size()));
    const double sign = invert ? -1 : 1;
    // Strength 1 to 500 (the user, 2026-11-17: more range); the brushes that follow the mouse (Move, SnakeHook) stop at
    // 100, where the points already go twice as far as the mouse.
    const double st = std::clamp(s.strength, 0.0, kSculptMaxStrength);
    const double follow = std::min(st, 100.0);
    const double h = st * 0.001 * r;  // DONG CLAY's targetHeight (intensity x 0.0001 at a radius of 0.1)
    // Flatten: the plane 70 % of the way from the average towards the top of the region.
    double flatAt = 0;
    if (brush == SculptBrush::Flatten) {
        double hi = -1e300, avg = 0;
        for (int i : idx) {
            const double d = (net.S[size_t(i)] - plane) * n;
            hi = std::max(hi, d);
            avg += d;
        }
        avg /= double(idx.size());
        flatAt = avg + (hi - avg) * 0.7;
    }
    auto add = [&](int i, const ON_3dVector& d, float m) {
        int& k = slot[size_t(i)];
        if (k < 0) {
            k = int(step.points.size());
            step.points.push_back(i);
            step.delta.push_back(ON_3dVector::ZeroVector);
            step.maskDelta.push_back(0.f);
        }
        step.delta[size_t(k)] += d;
        step.maskDelta[size_t(k)] += m;
    };
    // Card SCULPT-AI-H: the brushes that work against a plane. They go all the way at once (strength 50 and over; less:
    // that share), and across the whole brush unless a falloff is chosen: a cut that fades out is not a flat face.
    const bool planeBrush = brush == SculptBrush::Trim || brush == SculptBrush::Planar || brush == SculptBrush::Polish;
    ON_3dPoint planeAt = plane;
    ON_3dVector planeN = n;
    const double planeRate = std::min(1.0, st / 50.0);
    std::vector<char> member;  // Polish: the points of the face being polished (by idx's order)
    const double polishCos = std::cos(std::clamp(s.polishAngle, 1.0, 89.0) * ON_PI / 180.0);
    if (brush == SculptBrush::Trim || brush == SculptBrush::Planar) {
        if (dab.hasPlane) planeAt = dab.planeAt, planeN = dab.planeNormal;
        else if (brush == SculptBrush::Trim) planeAt = plane - n * (sign * h);
    } else if (brush == SculptBrush::Polish) {
        // The face under the brush: its plane (the stroke's, or the one that fits it here) and its points, those whose
        // normals are near the plane's.
        if (dab.hasPlane) planeAt = dab.planeAt, planeN = dab.planeNormal;
        else if (!sculptPolishPlane(net, {c}, r, s.polishAngle, dab.hasNormal ? &dab.planeNormal : nullptr, planeAt, planeN)) return;
        // (A point is of the face when its normal is near the plane's, or when one of the faces it is a corner of lies
        // that way: the points along the face's border with another face belong to both.)
        member.assign(idx.size(), 0);
        for (size_t k = 0; k < idx.size(); ++k) {
            const size_t u = size_t(idx[k]);
            bool in = net.N[u] * planeN >= polishCos;
            for (int j = net.faceStart[u]; j < net.faceEnd[u] && !in; ++j) {
                const ON_3dVector& fn = net.faceN[size_t(net.faceOf[size_t(j)])];
                in = fn * planeN >= polishCos * fn.Length() && fn.LengthSquared() > 0;
            }
            member[k] = in ? 1 : 0;
        }
    }
    size_t at = 0;
    for (int i : idx) {
        const size_t order = at++;
        const ON_3dPoint& S = net.S[size_t(i)];
        const double t = 1 - S.DistanceTo(c) / r;
        if (t <= 0) continue;
        if (brush == SculptBrush::Mask) {
            const double w = shaped(t, s.falloff, 2);
            add(i, ON_3dVector::ZeroVector, float(sign * w * st * 0.03));
            continue;
        }
        const double free = 1 - std::clamp(double(net.mask[size_t(i)]), 0.0, 1.0);
        if (free <= 0) continue;
        ON_3dVector d(0, 0, 0);
        if (planeBrush) {
            const double above = (S - planeAt) * planeN;  // over the plane: positive
            const double w = planeRate * (s.falloff == SculptFalloff::Brush ? 1.0 : shaped(t, s.falloff, 0));
            bool moves = true;
            if (brush == SculptBrush::Trim) moves = invert ? above < 0 : above > 0;  // inverted it fills: what lies below is raised
            else if (brush == SculptBrush::Polish) moves = member[order] || above > 0;
            if (!moves || above == 0) continue;
            ON_3dVector go = planeN * -above;
            if (brush == SculptBrush::Polish) {
                // Polish keeps edges: a point that also belongs to another face (one of the polished face's points with
                // neighbours that are not; or a point of another face that stands above the plane) slides along that
                // other face onto the plane, not straight down, so it stays on both and the two meet in a line.
                ON_3dVector other(0, 0, 0);
                if (member[order]) {
                    // The other face: the faces round the point that do not lie the plane's way (by their areas).
                    for (int k = net.faceStart[size_t(i)]; k < net.faceEnd[size_t(i)]; ++k)
                        if (const ON_3dVector& fn = net.faceN[size_t(net.faceOf[size_t(k)])]; fn * planeN < polishCos * fn.Length()) other += fn;
                } else other = net.N[size_t(i)];
                if (other.Unitize()) {
                    const ON_3dVector along = planeN - other * (planeN * other);  // the way to the plane within the other face
                    const double gain = along * planeN;
                    if (gain > 0.15) {
                        go = along * (-above / gain);
                        // (Not past its neighbours: a point that slid further than half the way to the nearest of them
                        // could fold a face over. What is left to go, the next dab takes.)
                        double nearest = 1e300;
                        for (int k = net.ringStart[size_t(i)]; k < net.ringEnd[size_t(i)]; ++k) nearest = std::min(nearest, S.DistanceTo(net.S[size_t(net.ring[size_t(k)])]));
                        if (const double len = go.Length(); nearest < 1e300 && len > 0.5 * nearest) go = go * (0.5 * nearest / len);
                    }
                }
            }
            add(i, go * (w * free), 0.f);
            continue;
        }
        switch (brush) {
        case SculptBrush::Clay: {
            // Pushed out along the region's normal, with a little pressed towards its plane.
            const double w = shaped(t, s.falloff, 3);
            const double planeDist = (S - plane) * n;
            const double k = std::min(w * 4, 1.0);
            d = n * (sign * k * h - planeDist * k * 0.3);
            break;
        }
        case SculptBrush::Standard: d = n * (sign * shaped(t, s.falloff, 2) * h); break;
        case SculptBrush::Inflate: {
            const ON_3dVector own = net.N[size_t(i)].IsZero() ? n : net.N[size_t(i)];
            d = own * (sign * shaped(t, s.falloff, 2) * h * 1.2);
            break;
        }
        case SculptBrush::Crease: {
            const double w = shaped(t, s.falloff, 5);
            d = n * (-sign * w * h * 2) + (c - S) * (w * 0.15);
            break;
        }
        case SculptBrush::Flatten: {
            const double rate = std::min(1.0, st * 0.01) * shaped(t, s.falloff, 0);
            d = n * (-((S - plane) * n - flatAt) * rate);
            break;
        }
        case SculptBrush::Move: d = dab.drag * (shaped(t, s.falloff, 0) * follow / 50); break;
        case SculptBrush::SnakeHook: d = dab.drag * (shaped(t, s.falloff, 4) * follow / 50 * 1.5); break;
        case SculptBrush::Twist: {
            const double motion = dab.drag.Length();
            if (motion <= 1e-15) break;
            const double angle = sign * (dab.mirrored ? -1 : 1) * shaped(t, s.falloff, 2) * (motion / r) * st * 0.01;
            ON_Xform rot;
            rot.Rotation(angle, n, c);
            d = rot * S - S;
            break;
        }
        case SculptBrush::Pinch: d = (c - S) * (shaped(t, s.falloff, 2) * sign * std::min(st * 0.003, 0.5)); break;  // never past the middle
        case SculptBrush::Smooth: {
            // Each point towards the average of its neighbours (the control net's, for SubD and surfaces).
            const int a = net.ringStart[size_t(i)], b = net.ringEnd[size_t(i)];
            if (a == b) break;
            ON_3dVector avg(0, 0, 0);
            for (int k = a; k < b; ++k) avg += ON_3dVector(net.P[size_t(net.ring[size_t(k)])]);
            avg /= double(b - a);
            const double mix = std::min(shaped(t, s.falloff, 2) * st * 0.02, 0.8);
            d = (ON_3dPoint(avg) - net.P[size_t(i)]) * mix;
            break;
        }
        case SculptBrush::Mask:
        case SculptBrush::Trim:
        case SculptBrush::Polish:
        case SculptBrush::Line:
        case SculptBrush::Planar: break;
        }
        if (!d.IsZero()) add(i, d * free, 0.f);
    }
}

std::vector<int> sculptApply(SculptNet& net, const SculptStep& step)
{
    std::vector<int> moved;
    for (size_t k = 0; k < step.points.size(); ++k) {
        const int i = step.points[k];
        bool changed = false;
        if (!step.delta[k].IsZero()) {
            net.P[size_t(i)] += step.delta[k];
            if (net.kind != SculptNet::Kind::Mesh) net.S[size_t(i)] += step.delta[k];  // until read again from the surface
            else net.S[size_t(i)] = net.P[size_t(i)];
            changed = true;
        }
        if (step.maskDelta[k] != 0) {
            const float m = std::clamp(net.mask[size_t(i)] + step.maskDelta[k], 0.f, 1.f);
            if (m != net.mask[size_t(i)]) net.mask[size_t(i)] = m, changed = true;
        }
        if (changed) moved.push_back(i);
    }
    return moved;
}

ON_Plane sculptObjectFrame(const ON_Geometry& g, const ON_Plane& frame)
{
    ON_Plane out = frame.IsValid() ? frame : ON_xy_plane;
    const ON_BoundingBox box = g.BoundingBox();
    if (box.IsValid()) out.origin = box.Center();
    out.UpdateEquation();
    return out;
}

std::vector<SculptDab> sculptSymmetric(const SculptDab& dab, const SculptSettings& s, const ON_Plane& cplane, const ON_Plane& object)
{
    std::vector<SculptDab> out{dab};
    const ON_Plane frame = s.symFrame == SculptSettings::SymmetryFrame::CPlane   ? cplane
                           : s.symFrame == SculptSettings::SymmetryFrame::Object ? object
                                                                                 : ON_xy_plane;
    // Mirror planes: across the frame's x axis (YZ), y (XZ) and z (XY).
    const ON_3dVector normals[3] = {frame.xaxis, frame.yaxis, frame.zaxis};
    const bool on[3] = {s.symX, s.symY, s.symZ};
    for (int a = 0; a < 3; ++a) {
        if (!on[a]) continue;
        ON_Xform m;
        m.Mirror(frame.origin, normals[a]);
        const size_t n = out.size();
        for (size_t k = 0; k < n; ++k) {
            SculptDab d = out[k];
            d.centre = m * d.centre;
            d.drag = m * d.drag;
            d.mirrored = !d.mirrored;
            if (d.hasPlane) d.planeAt = m * d.planeAt;
            if (d.hasPlane || d.hasNormal) d.planeNormal = m * d.planeNormal;
            out.push_back(d);
        }
    }
    return out;
}

// ---------------------------------------------------------------- making the object again

namespace {

std::unique_ptr<ON_Geometry> rebuildMesh(const ON_Mesh& m, const SculptNet& net, const std::vector<int>* moved)
{
    auto out = std::make_unique<ON_Mesh>(m);
    const int nv = out->VertexCount();
    if (int(net.vertexPoint.size()) != nv) return nullptr;
    std::vector<int> verts;
    if (moved) verts = sculptMeshVertices(net, m, *moved);
    else {
        verts.resize(size_t(nv));
        std::iota(verts.begin(), verts.end(), 0);
    }
    sculptUpdateMesh(*out, net, verts, true);
    return out;
}

std::unique_ptr<ON_Geometry> rebuildSubD(const ON_SubD& s, const SculptNet& net)
{
    auto out = std::make_unique<ON_SubD>(s);
    const auto vs = verticesInIdOrder(*out);
    if (vs.size() != net.P.size()) return nullptr;
    for (size_t k = 0; k < vs.size(); ++k)
        if (vs[k]->ControlNetPoint() != net.P[k]) const_cast<ON_SubDVertex*>(vs[k])->SetControlNetPoint(net.P[k], true);
    out->ClearEvaluationCache();
    setSculptMask(*out, net.mask);
    return out;
}

std::unique_ptr<ON_Geometry> rebuildBrep(const ON_Brep& b, const SculptNet& net)
{
    if (int(net.grids.size()) != b.m_F.Count()) return nullptr;
    const double tol = std::max(1e-6, 1e-6 * net.size);
    std::vector<std::unique_ptr<ON_Brep>> faces;
    if (b.m_F.Count() == 1) faces.push_back(std::make_unique<ON_Brep>(b));
    else faces = explodeBrep(b);
    if (int(faces.size()) != b.m_F.Count()) return nullptr;
    std::vector<std::unique_ptr<ON_Brep>> made;
    for (size_t fi = 0; fi < faces.size(); ++fi) {
        const SculptNet::FaceGrid& grid = net.grids[fi];
        int nu = 0, nv = 0;
        std::vector<int> index;
        if (!controlPointGrid(*faces[fi], nu, nv, index) || nu != grid.nu || nv != grid.nv) return nullptr;
        std::vector<ON_3dPoint> pts = controlPoints(*faces[fi]);
        bool changed = false;
        for (int k = 0; k < nu * nv; ++k) {
            const ON_3dPoint& p = net.P[size_t(grid.point[size_t(k)])];
            ON_3dPoint& q = pts[size_t(index[size_t(k)])];
            if (q != p) q = p, changed = true;
        }
        if (!changed) {
            made.push_back(std::move(faces[fi]));
            continue;
        }
        auto g = withControlPoints(*faces[fi], pts, tol);
        auto* one = g ? ON_Brep::Cast(g.get()) : nullptr;
        if (!one) return nullptr;
        made.push_back(std::unique_ptr<ON_Brep>(static_cast<ON_Brep*>(g.release())));
    }
    std::unique_ptr<ON_Brep> out;
    if (made.size() == 1) out = std::move(made[0]);
    else {
        std::vector<const ON_Brep*> in;
        for (const auto& m : made) in.push_back(m.get());
        auto joined = joinBreps(in, tol);
        if (joined.breps.size() != 1 || joined.used[0].size() != made.size()) return nullptr;
        out = std::move(joined.breps[0]);
    }
    // The mask, per face control point of the made brep (matched by place).
    const auto grids = brepGrids(*out);
    std::vector<float> mask;
    bool any = std::any_of(net.mask.begin(), net.mask.end(), [](float v) { return v > 0; });
    if (any) {
        Welder weld(1e-7 * net.size);
        for (const auto& p : net.P) weld.add(p);
        for (int fi = 0; fi < out->m_F.Count(); ++fi) {
            ON_NurbsSurface ns;
            if (!out->m_F[fi].GetNurbForm(ns)) continue;
            for (int j = 0; j < ns.CVCount(1); ++j)
                for (int i = 0; i < ns.CVCount(0); ++i) {
                    ON_3dPoint cv;
                    ns.GetCV(i, j, cv);
                    const int p = weld.find(cv);
                    mask.push_back(p >= 0 && size_t(p) < net.mask.size() ? net.mask[size_t(p)] : 0.f);
                }
        }
    }
    setSculptMask(*out, mask);
    return out;
}

}  // namespace

std::vector<int> sculptMeshVertices(const SculptNet& net, const ON_Mesh& m, const std::vector<int>& moved)
{
    // A point's vertices and their neighbours (whose normals change), found through the faces round it.
    std::vector<int> verts;
    std::vector<char> seen(size_t(m.VertexCount()), 0);
    for (int p : moved)
        for (int k = net.faceStart[size_t(p)]; k < net.faceEnd[size_t(p)]; ++k) {
            const ON_MeshFace& f = m.m_F[net.faceOf[size_t(k)]];
            for (int q = 0; q < 4; ++q)
                if (!seen[size_t(f.vi[q])]) seen[size_t(f.vi[q])] = 1, verts.push_back(f.vi[q]);
        }
    return verts;
}

void sculptUpdateMesh(ON_Mesh& out, const SculptNet& net, const std::vector<int>& verts, bool mask)
{
    const int nv = out.VertexCount();
    if (int(net.vertexPoint.size()) != nv) return;
    const bool dbl = out.HasDoublePrecisionVertices();
    for (int v : verts) {
        const ON_3dPoint& p = net.P[size_t(net.vertexPoint[size_t(v)])];
        out.m_V[v] = ON_3fPoint(p);
        if (dbl) out.m_dV[v] = p;
    }
    // Each vertex's own normal from the faces round it (a crease stays a crease).
    if (out.HasVertexNormals()) {
        for (int v : verts) {
            ON_3dVector n(0, 0, 0);
            for (int k = net.vfStart[size_t(v)]; k < net.vfStart[size_t(v) + 1]; ++k) {
                const ON_MeshFace& f = out.m_F[net.vf[size_t(k)]];
                std::array<int, 4> q{net.vertexPoint[size_t(f.vi[0])], net.vertexPoint[size_t(f.vi[1])],
                                     net.vertexPoint[size_t(f.vi[2])], f.IsTriangle() ? -1 : net.vertexPoint[size_t(f.vi[3])]};
                n += faceNormalOf(net.P, q);
            }
            if (n.Unitize()) out.m_N[v] = ON_3fVector(n);
        }
    }
    if (out.HasFaceNormals())
        for (int v : verts)
            for (int k = net.vfStart[size_t(v)]; k < net.vfStart[size_t(v) + 1]; ++k) out.ComputeFaceNormal(net.vf[size_t(k)]);
    out.InvalidateBoundingBoxes();
    out.InvalidateCurvatureStats();
    out.DestroyTree();
    if (!mask) return;
    std::vector<float> values(size_t(nv), 0.f);
    bool any = false;
    for (int v = 0; v < nv; ++v) {
        values[size_t(v)] = net.mask[size_t(net.vertexPoint[size_t(v)])];
        any = any || values[size_t(v)] > 0;
    }
    setSculptMask(out, any ? values : std::vector<float>{});
}

bool SculptLiveMesh::GetBBox(double* boxmin, double* boxmax, bool bGrowBox) const
{
    if (!m_liveBox.IsNotEmpty()) return ON_Mesh::GetBBox(boxmin, boxmax, bGrowBox);
    ON_BoundingBox b = m_liveBox;
    if (bGrowBox && boxmin && boxmax) {
        const ON_BoundingBox given{ON_3dPoint(boxmin), ON_3dPoint(boxmax)};
        if (given.IsNotEmpty()) b.Union(given);
    }
    if (boxmin) boxmin[0] = b.m_min.x, boxmin[1] = b.m_min.y, boxmin[2] = b.m_min.z;
    if (boxmax) boxmax[0] = b.m_max.x, boxmax[1] = b.m_max.y, boxmax[2] = b.m_max.z;
    return true;
}

std::unique_ptr<ON_Geometry> sculptRebuild(const ON_Geometry& g, const SculptNet& net, const std::vector<int>* moved)
{
    if (const auto* m = ON_Mesh::Cast(&g); m && net.kind == SculptNet::Kind::Mesh) return rebuildMesh(*m, net, moved);
    if (const auto* s = ON_SubD::Cast(&g); s && net.kind == SculptNet::Kind::SubD) return rebuildSubD(*s, net);
    if (const auto* b = ON_Brep::Cast(&g); b && net.kind == SculptNet::Kind::Brep) return rebuildBrep(*b, net);
    return nullptr;
}

// ---------------------------------------------------------------- undo of a stroke

std::unique_ptr<ON_Geometry> SculptChange::apply(const ON_Geometry& g, bool forward) const
{
    const auto& to = forward ? after : before;
    const auto& from = forward ? before : after;
    const auto& maskTo = forward ? maskAfter : maskBefore;
    if (kind == SculptNet::Kind::Mesh) {
        const auto* m = ON_Mesh::Cast(&g);
        if (!m) return nullptr;
        auto out = std::make_unique<ON_Mesh>(*m);
        const int nv = out->VertexCount();
        const bool dbl = out->HasDoublePrecisionVertices(), normals = out->HasVertexNormals();
        const auto& nTo = forward ? normalAfter : normalBefore;
        std::vector<float> mask;
        if (!maskTo.empty()) {
            mask = sculptMask(*out);
            if (mask.size() != size_t(nv)) mask.assign(size_t(nv), 0.f);
        }
        const auto& to32 = forward ? after32 : before32;
        const bool floats = !to32.empty();
        if ((floats ? to32.size() : to.size()) != index.size()) return nullptr;
        for (size_t k = 0; k < index.size(); ++k) {
            const int v = index[k];
            if (v < 0 || v >= nv) return nullptr;
            out->m_V[v] = floats ? to32[k] : ON_3fPoint(to[k]);
            if (dbl) out->m_dV[v] = floats ? ON_3dPoint(to32[k]) : to[k];
            if (normals && k < nTo.size()) out->m_N[v] = nTo[k];
            if (!maskTo.empty()) mask[size_t(v)] = maskTo[k];
        }
        if (out->HasFaceNormals()) out->ComputeFaceNormals();
        out->InvalidateBoundingBoxes();
        out->InvalidateCurvatureStats();
        out->DestroyTree();
        if (!maskTo.empty()) setSculptMask(*out, mask);
        return out;
    }
    auto net = sculptNetOf(g);
    if (!net) return nullptr;
    if (kind == SculptNet::Kind::SubD) {
        // Points by vertex id (index holds the ids).
        std::unordered_map<unsigned, int> at;
        for (size_t k = 0; k < net->subdIds.size(); ++k) at[net->subdIds[k]] = int(k);
        for (size_t k = 0; k < index.size(); ++k) {
            auto it = at.find(unsigned(index[k]));
            if (it == at.end()) continue;
            net->P[size_t(it->second)] = to[k];
            if (!maskTo.empty()) net->mask[size_t(it->second)] = maskTo[k];
        }
    } else {
        // Points by place: each changed point is where `from` says it is now.
        Welder weld(1e-7 * net->size);
        for (const auto& p : net->P) weld.add(p);
        for (size_t k = 0; k < index.size(); ++k) {
            const int p = weld.find(from[k]);
            if (p < 0) continue;
            net->P[size_t(p)] = to[k];
            if (!maskTo.empty()) net->mask[size_t(p)] = maskTo[k];
        }
    }
    return sculptRebuild(g, *net);
}

size_t SculptChange::bytes() const
{
    return sizeof(*this) + index.capacity() * sizeof(int) + (before.capacity() + after.capacity()) * sizeof(ON_3dPoint) +
           (before32.capacity() + after32.capacity()) * sizeof(ON_3fPoint) +
           (normalBefore.capacity() + normalAfter.capacity()) * sizeof(ON_3fVector) +
           (maskBefore.capacity() + maskAfter.capacity()) * sizeof(float);
}

// ---------------------------------------------------------------- the mask drawn dark

std::vector<std::pair<ON_Color, std::shared_ptr<const ON_Geometry>>> sculptMaskPieces(const std::shared_ptr<const ON_Geometry>& g)
{
    using Pieces = std::vector<std::pair<ON_Color, std::shared_ptr<const ON_Geometry>>>;
    static std::mutex lock;
    static std::map<const ON_Geometry*, std::pair<std::weak_ptr<const ON_Geometry>, Pieces>> cache;
    if (!g || !g->GetUserData(ON_CLASS_ID(DnSculptMaskData))) return {};
    {
        std::lock_guard<std::mutex> l(lock);
        auto it = cache.find(g.get());
        if (it != cache.end() && it->second.first.lock() == g) return it->second.second;
        for (auto e = cache.begin(); e != cache.end();) e = e->second.first.expired() ? cache.erase(e) : std::next(e);
    }
    Pieces pieces;
    const auto mask = sculptMask(*g);
    const ON_Color dark(70, 70, 76);
    // A display mesh and a mask value per vertex of it.
    std::vector<ON_3dPoint> V;
    std::vector<ON_3dVector> Nn;
    std::vector<std::array<int, 4>> F;
    std::vector<float> vm;
    if (const auto* m = ON_Mesh::Cast(g.get()); m && !mask.empty()) {
        for (int i = 0; i < m->VertexCount(); ++i) {
            V.push_back(meshVertex(*m, i));
            Nn.push_back(m->HasVertexNormals() ? ON_3dVector(m->m_N[i]) : ON_3dVector::ZAxis);
        }
        for (int f = 0; f < m->FaceCount(); ++f) {
            const ON_MeshFace& mf = m->m_F[f];
            F.push_back({mf.vi[0], mf.vi[1], mf.vi[2], mf.vi[3]});
        }
        vm = mask;
    } else if (!mask.empty()) {
        const auto shown = cachedMesh(g);
        const auto net = sculptNetOf(*g);
        if (shown && net) {
            V = shown->vertices;
            Nn = shown->normals;
            for (const auto& f : shown->faces) F.push_back(f);
            // Each shown vertex takes the mask of the nearest control point's place on the surface (looked up in a grid of
            // cells about as many as the points).
            ON_BoundingBox box;
            for (const auto& p : net->S) box.Set(p, true);
            const double cell = std::max(1e-9, box.Diagonal().Length() / std::max(1.0, std::cbrt(double(net->S.size()))));
            auto key = [&](const ON_3dPoint& p) {
                return PlaceKey{(long long)std::floor((p.x - box.m_min.x) / cell), (long long)std::floor((p.y - box.m_min.y) / cell),
                                (long long)std::floor((p.z - box.m_min.z) / cell)};
            };
            std::unordered_map<PlaceKey, std::vector<int>, PlaceHash> cells;
            for (size_t p = 0; p < net->S.size(); ++p) cells[key(net->S[p])].push_back(int(p));
            vm.resize(V.size());
            for (size_t k = 0; k < V.size(); ++k) {
                const PlaceKey c = key(V[k]);
                double best = 1e300;
                float val = 0;
                for (long long ring = 0; ring < 64; ++ring) {
                    for (long long dx = -ring; dx <= ring; ++dx)
                        for (long long dy = -ring; dy <= ring; ++dy)
                            for (long long dz = -ring; dz <= ring; ++dz) {
                                if (std::max({std::llabs(dx), std::llabs(dy), std::llabs(dz)}) != ring) continue;
                                auto it = cells.find({c.x + dx, c.y + dy, c.z + dz});
                                if (it == cells.end()) continue;
                                for (int p : it->second) {
                                    const double d = net->S[size_t(p)].DistanceToSquared(V[k]);
                                    if (d < best) best = d, val = net->mask[size_t(p)];
                                }
                            }
                    // Anything in a farther ring is at least `ring` cells away.
                    if (best < 1e300 && std::sqrt(best) <= ring * cell) break;
                }
                vm[k] = val;
            }
        }
    }
    if (!F.empty()) {
        for (int dim = 0; dim < 2; ++dim) {
            auto piece = std::make_shared<ON_Mesh>();
            std::vector<int> remap(V.size(), -1);
            for (const auto& f : F) {
                const bool tri = f[2] == f[3];
                const int n = tri ? 3 : 4;
                double avg = 0;
                for (int k = 0; k < n; ++k) avg += vm[size_t(f[size_t(k)])];
                if ((avg / n > 0.5) != (dim == 1)) continue;
                ON_MeshFace nf;
                for (int k = 0; k < 4; ++k) {
                    int& r = remap[size_t(f[size_t(k)])];
                    if (r < 0) {
                        r = piece->m_V.Count();
                        piece->m_V.Append(ON_3fPoint(V[size_t(f[size_t(k)])]));
                        piece->m_N.Append(ON_3fVector(Nn[size_t(f[size_t(k)])]));
                    }
                    nf.vi[k] = r;
                }
                piece->m_F.Append(nf);
            }
            if (!piece->m_F.Count()) continue;
            // Drawn as it is (its normals are the object's): no corner analysis, which takes long on a big mesh.
            std::shared_ptr<const ON_Geometry> pg = std::move(piece);
            seedDisplayMesh(pg, std::make_shared<const DisplayMesh>(displayOf(*ON_Mesh::Cast(pg.get()))));
            pieces.emplace_back(dim ? dark : ON_Color::UnsetColor, std::move(pg));
        }
    }
    std::lock_guard<std::mutex> l(lock);
    cache[g.get()] = {g, pieces};
    return pieces;
}

// ---------------------------------------------------------------- dynamic topology (2026-11-18)

namespace {

int cornerCount(const std::array<int, 4>& f) { return f[0] < 0 ? 0 : (f[3] < 0 || f[3] == f[2]) ? 3 : 4; }

// The lists of the points whose faces changed made again, appended at the end (the old ones left as waste until there is
// as much waste as lists: then all are made again, compact). `changed`: the faces changed (sorted); `points`: their
// corners before and after.
void updateAdjacency(SculptNet& net, const std::vector<int>& changed, std::vector<int> points)
{
    const size_t np = net.P.size();
    if (net.faceEnd.size() != net.faceStart.size() - 1 || net.adjacencyWaste > net.faceOf.size() / 2 + 4096) {
        buildAdjacency(net);
        return;
    }
    const size_t had = net.faceEnd.size();
    net.faceStart.resize(np + 1, 0), net.faceEnd.resize(np, 0);
    net.ringStart.resize(np + 1, 0), net.ringEnd.resize(np, 0);
    for (size_t i = had; i < np; ++i) net.faceStart[i] = net.faceEnd[i] = net.ringStart[i] = net.ringEnd[i] = 0;
    std::sort(points.begin(), points.end());
    points.erase(std::unique(points.begin(), points.end()), points.end());
    auto has = [&](int f, int p) {
        const auto& F = net.faces[size_t(f)];
        for (int k = 0, n = cornerCount(F); k < n; ++k)
            if (F[size_t(k)] == p) return true;
        return false;
    };
    std::vector<std::pair<int, int>> owned;  // (corner, changed face)
    for (int f : changed) {
        const auto& F = net.faces[size_t(f)];
        for (int k = 0, n = cornerCount(F); k < n; ++k) owned.push_back({F[size_t(k)], f});
    }
    std::sort(owned.begin(), owned.end());
    owned.erase(std::unique(owned.begin(), owned.end()), owned.end());
    std::vector<int> fl, nb;
    for (int p : points) {
        fl.clear();
        // Its faces: those it had that still have it, and the changed ones that have it.
        for (int k = net.faceStart[size_t(p)]; k < net.faceEnd[size_t(p)]; ++k) {
            const int f = net.faceOf[size_t(k)];
            if (!std::binary_search(changed.begin(), changed.end(), f) && has(f, p)) fl.push_back(f);
        }
        for (auto it = std::lower_bound(owned.begin(), owned.end(), std::make_pair(p, -1)); it != owned.end() && it->first == p; ++it)
            fl.push_back(it->second);
        net.adjacencyWaste += size_t(net.faceEnd[size_t(p)] - net.faceStart[size_t(p)]);
        net.faceStart[size_t(p)] = int(net.faceOf.size());
        net.faceOf.insert(net.faceOf.end(), fl.begin(), fl.end());
        net.faceEnd[size_t(p)] = int(net.faceOf.size());
        nb.clear();
        for (int f : fl) {
            const auto& F = net.faces[size_t(f)];
            const int n = cornerCount(F);
            for (int c = 0; c < n; ++c)
                if (F[size_t(c)] == p) nb.push_back(F[size_t((c + 1) % n)]), nb.push_back(F[size_t((c + n - 1) % n)]);
        }
        std::sort(nb.begin(), nb.end());
        nb.erase(std::unique(nb.begin(), nb.end()), nb.end());
        net.ringStart[size_t(p)] = int(net.ring.size());
        net.ring.insert(net.ring.end(), nb.begin(), nb.end());
        net.ringEnd[size_t(p)] = int(net.ring.size());
    }
}

// The faces near the brush, worked on: each "complete" point's faces (all of them), kept up to date as faces change.
struct TopoEdit {
    SculptNet& net;
    double above = 0, below = 0;  // split above, collapse below
    std::unordered_map<int, std::vector<int>> pf;
    std::vector<int> changed;  // faces changed or added
    std::vector<int> added;    // faces added
    std::vector<int> points;   // corners of the changed faces, before and after (their lists change)
    std::vector<char> dragged;  // per point: the brush moved it in this move (it leads; nothing pulls it back)
    SculptTopoResult result;

    explicit TopoEdit(SculptNet& n) : net(n) {}
    bool complete(int p) const { return pf.count(p) != 0; }
    bool wasDragged(int p) const { return size_t(p) < dragged.size() && dragged[size_t(p)]; }
    void take(int p)
    {
        if (pf.count(p)) return;
        auto& v = pf[p];
        for (int k = net.faceStart[size_t(p)]; k < net.faceEnd[size_t(p)]; ++k) v.push_back(net.faceOf[size_t(k)]);
    }
    void link(int p, int f)
    {
        if (auto it = pf.find(p); it != pf.end()) it->second.push_back(f);
    }
    void unlink(int p, int f)
    {
        if (auto it = pf.find(p); it != pf.end()) {
            auto& v = it->second;
            if (auto j = std::find(v.begin(), v.end(), f); j != v.end()) *j = v.back(), v.pop_back();
        }
    }
    // Face slot f becomes `q` (all -1: dead).
    void setFace(int f, std::array<int, 4> q)
    {
        auto& F = net.faces[size_t(f)];
        for (int k = 0, n = cornerCount(F); k < n; ++k) unlink(F[size_t(k)], f), points.push_back(F[size_t(k)]);
        if (q[0] >= 0 && q[3] == q[2]) q[3] = -1;
        F = q;
        for (int k = 0, n = cornerCount(F); k < n; ++k) link(F[size_t(k)], f), points.push_back(F[size_t(k)]);
        changed.push_back(f);
    }
    int addFace(const std::array<int, 4>& q)
    {
        const int f = int(net.faces.size());
        net.faces.push_back({-1, -1, -1, -1});
        net.faceN.push_back(ON_3dVector::ZeroVector);
        added.push_back(f);
        setFace(f, q);
        return f;
    }
    int addPoint(const ON_3dPoint& p, const ON_3dVector& n, float mask)
    {
        const int i = int(net.P.size());
        net.P.push_back(p);
        net.S.push_back(p);
        net.N.push_back(n);
        net.mask.push_back(mask);
        pf[i];
        return i;
    }
    double len(int a, int b) const { return net.S[size_t(a)].DistanceTo(net.S[size_t(b)]); }
    // A quad cut into two triangles across its shorter diagonal.
    void triangulate(int f)
    {
        const auto F = net.faces[size_t(f)];
        if (cornerCount(F) != 4) return;
        if (len(F[0], F[2]) <= len(F[1], F[3])) {
            setFace(f, {F[0], F[1], F[2], -1});
            addFace({F[0], F[2], F[3], -1});
        } else {
            setFace(f, {F[0], F[1], F[3], -1});
            addFace({F[1], F[2], F[3], -1});
        }
        ++result.triangulated;
    }
    static bool hasEdge(const std::array<int, 4>& F, int a, int b)
    {
        const int n = cornerCount(F);
        for (int k = 0; k < n; ++k) {
            const int u = F[size_t(k)], v = F[size_t((k + 1) % n)];
            if ((u == a && v == b) || (u == b && v == a)) return true;
        }
        return false;
    }
    // The faces with side a-b (a complete).
    std::vector<int> edgeFaces(int a, int b) const
    {
        std::vector<int> out;
        for (int f : pf.at(a))
            if (hasEdge(net.faces[size_t(f)], a, b)) out.push_back(f);
        return out;
    }
    // The points next to a complete point.
    std::vector<int> ringOf(int p) const
    {
        std::vector<int> r;
        for (int f : pf.at(p)) {
            const auto& F = net.faces[size_t(f)];
            for (int k = 0, n = cornerCount(F); k < n; ++k)
                if (F[size_t(k)] == p) r.push_back(F[size_t((k + 1) % n)]), r.push_back(F[size_t((k + n - 1) % n)]);
        }
        std::sort(r.begin(), r.end());
        r.erase(std::unique(r.begin(), r.end()), r.end());
        return r;
    }
    // Whether a complete point lies on an open (or non-manifold) side.
    bool onOutline(int p) const
    {
        std::unordered_map<int, int> count;
        for (int f : pf.at(p)) {
            const auto& F = net.faces[size_t(f)];
            const int n = cornerCount(F);
            for (int k = 0; k < n; ++k)
                if (F[size_t(k)] == p) ++count[F[size_t((k + 1) % n)]], ++count[F[size_t((k + n - 1) % n)]];
        }
        for (const auto& [q, c] : count)
            if (c != 2) return true;
        return false;
    }
    bool split(int a, int b)
    {
        if (!complete(a)) std::swap(a, b);
        if (!complete(a)) return false;
        auto faces = edgeFaces(a, b);
        if (faces.empty()) return false;
        for (int f : faces) triangulate(f);
        faces = edgeFaces(a, b);
        ON_3dVector n = net.N[size_t(a)] + net.N[size_t(b)];
        if (!n.Unitize()) n = net.N[size_t(a)];
        const int m = addPoint(0.5 * (net.P[size_t(a)] + net.P[size_t(b)]), n, 0.5f * (net.mask[size_t(a)] + net.mask[size_t(b)]));
        net.S[size_t(m)] = 0.5 * (net.S[size_t(a)] + net.S[size_t(b)]);
        result.parents.push_back({a, b});
        for (int f : faces) {
            const auto F = net.faces[size_t(f)];
            for (int k = 0; k < 3; ++k) {
                const int u = F[size_t(k)], v = F[size_t((k + 1) % 3)], w = F[size_t((k + 2) % 3)];
                if ((u == a && v == b) || (u == b && v == a)) {
                    setFace(f, {u, m, w, -1});
                    addFace({m, v, w, -1});
                    break;
                }
            }
        }
        ++result.splits;
        return true;
    }
    // Longest side first (card SCULPT-AI-H). A side is cut only after any longer side of the two faces on it. Cut across
    // its shorter sides again and again, a face whose longest side is never cut (it lies outside the brush, both ends
    // out of reach) turns into a fan of slivers that never ends: its apex goes half way to one end, then half way to the
    // other, for ever. Where the longer side cannot be cut, this one is left as it is.
    bool splitLongestFirst(int a, int b, int depth)
    {
        for (int guard = 0; guard < 8; ++guard) {
            if (!complete(a)) std::swap(a, b);
            if (!complete(a)) return false;
            auto faces = edgeFaces(a, b);
            if (faces.empty()) return false;
            bool quad = false;
            for (int f : faces) quad = quad || cornerCount(net.faces[size_t(f)]) == 4;
            if (quad) {
                for (int f : faces) triangulate(f);
                faces = edgeFaces(a, b);
            }
            int x = -1, y = -1;
            double longest = len(a, b) * 1.0001;
            for (int f : faces) {
                const auto F = net.faces[size_t(f)];
                for (int k = 0; k < 3; ++k) {
                    const int u = F[size_t(k)], v = F[size_t((k + 1) % 3)];
                    if ((u == a && v == b) || (u == b && v == a)) continue;
                    if (const double d = len(u, v); d > longest) longest = d, x = u, y = v;
                }
            }
            if (x < 0) return split(a, b);
            if (depth <= 0 || !splitLongestFirst(x, y, depth - 1)) return false;
        }
        return false;
    }
    bool collapse(int a, int b)
    {
        if (!complete(a) || !complete(b) || a == b) return false;
        if (net.mask[size_t(b)] > net.mask[size_t(a)]) std::swap(a, b);  // the more masked one stays where it is
        else if (net.mask[size_t(b)] == net.mask[size_t(a)] && wasDragged(b) && !wasDragged(a)) std::swap(a, b);  // so does a leading one
        for (int p : {a, b})
            for (int f : pf.at(p))
                if (cornerCount(net.faces[size_t(f)]) == 4) return false;  // only among triangles
        if (onOutline(a) || onOutline(b)) return false;
        const auto both = edgeFaces(a, b);
        if (both.size() != 2) return false;
        // Link condition: the points next to both are only the far corners of the two faces on the side.
        const auto ra = ringOf(a), rb = ringOf(b);
        std::vector<int> common;
        std::set_intersection(ra.begin(), ra.end(), rb.begin(), rb.end(), std::back_inserter(common));
        if (common.size() != 2) return false;
        for (int f : both) {
            const auto& F = net.faces[size_t(f)];
            const int far = F[0] != a && F[0] != b ? F[0] : F[1] != a && F[1] != b ? F[1] : F[2];
            if (!std::binary_search(common.begin(), common.end(), far)) return false;
        }
        if (pf.at(a).size() + pf.at(b).size() < 8) return false;  // too few faces round it (a small closed corner)
        const bool keepA = net.mask[size_t(a)] > 0 || wasDragged(a) != wasDragged(b);
        const ON_3dPoint to = keepA ? net.P[size_t(a)] : 0.5 * (net.P[size_t(a)] + net.P[size_t(b)]);
        // No face folded over, no side too long again.
        for (int p : {a, b})
            for (int f : pf.at(p)) {
                const auto& F = net.faces[size_t(f)];
                if (hasEdge(F, a, b)) continue;
                ON_3dPoint X[3];
                for (int k = 0; k < 3; ++k) X[k] = (F[size_t(k)] == a || F[size_t(k)] == b) ? to : net.S[size_t(F[size_t(k)])];
                const ON_3dVector before = faceNormalOf(net.S, F);
                const ON_3dVector after = ON_CrossProduct(X[1] - X[0], X[2] - X[0]);
                if (after.Length() <= 1e-12 * before.Length() || before * after <= 0.2 * before.Length() * after.Length()) return false;
                for (int k = 0; k < 3; ++k)
                    if (F[size_t(k)] != a && F[size_t(k)] != b && to.DistanceTo(X[k]) > above) return false;
            }
        // Done: the two faces on the side die, b's faces take a.
        for (int f : both) setFace(f, {-1, -1, -1, -1});
        const std::vector<int> fb = pf.at(b);
        for (int f : fb) {
            auto q = net.faces[size_t(f)];
            for (int k = 0; k < 4; ++k)
                if (q[size_t(k)] == b) q[size_t(k)] = a;
            setFace(f, q);
        }
        pf.erase(b);
        net.P[size_t(a)] = net.S[size_t(a)] = to;
        if (!keepA) net.mask[size_t(a)] = 0.5f * (net.mask[size_t(a)] + net.mask[size_t(b)]);
        ++result.collapses;
        return true;
    }
};

}  // namespace

std::vector<int> sculptCompact(SculptNet& net)
{
    std::vector<int> index(net.P.size(), -1);
    for (const auto& F : net.faces)
        for (int k = 0, n = cornerCount(F); k < n; ++k) index[size_t(F[size_t(k)])] = 0;
    int np = 0;
    for (size_t i = 0; i < index.size(); ++i)
        if (index[i] == 0) {
            index[i] = np;
            net.P[size_t(np)] = net.P[i], net.S[size_t(np)] = net.S[i], net.N[size_t(np)] = net.N[i], net.mask[size_t(np)] = net.mask[i];
            ++np;
        }
    net.P.resize(size_t(np)), net.S.resize(size_t(np)), net.N.resize(size_t(np)), net.mask.resize(size_t(np));
    size_t nf = 0;
    std::vector<int> faceIndex(net.faces.size(), -1);
    for (size_t f = 0; f < net.faces.size(); ++f) {
        const auto F = net.faces[f];
        const int n = cornerCount(F);
        if (!n) continue;
        std::array<int, 4> q{-1, -1, -1, -1};
        for (int k = 0; k < n; ++k) q[size_t(k)] = index[size_t(F[size_t(k)])];
        faceIndex[f] = int(nf);
        net.faces[nf++] = q;
    }
    net.faces.resize(nf);
    buildAdjacency(net);
    computeAllNormals(net);
    // One mesh vertex per point: the faces round each vertex are the point's.
    net.vertexPoint.resize(size_t(np));
    std::iota(net.vertexPoint.begin(), net.vertexPoint.end(), 0);
    net.vfStart = net.faceStart;
    net.vf = net.faceOf;
    // The tree kept (building it again takes a third of a second on half a million faces): each leaf's faces renumbered,
    // dead ones left out; faces made since it was built stay in `extra`.
    if (!net.bvh) net.bvh = buildBvh(net);
    else {
        SculptBvh& t = *net.bvh;
        std::vector<int> order;
        order.reserve(nf);
        t.leafOf.assign(nf, -1);
        for (size_t k = 0; k < t.nodes.size(); ++k) {
            SculptBvh::Node& n = t.nodes[k];
            if (n.left >= 0) continue;
            const int first = int(order.size());
            for (int q = n.first; q < n.first + n.count; ++q)
                if (const int f = faceIndex[size_t(t.order[size_t(q)])]; f >= 0) order.push_back(f), t.leafOf[size_t(f)] = int(k);
            n.first = first, n.count = int(order.size()) - first;
        }
        t.order = std::move(order);
        std::vector<int> extra;
        for (int f : t.extra)
            if (faceIndex[size_t(f)] >= 0) extra.push_back(faceIndex[size_t(f)]);
        t.extra = std::move(extra);
        t.stamp.assign(net.P.size(), 0);
        t.now = 0;
    }
    return index;
}

namespace {

// Every edge once (lower point first): its ends, how many faces it has, and whether they turn by more than `creaseCos`.
struct NetEdge {
    int a, b, count;
    bool crease;
};
std::vector<NetEdge> netEdges(const SculptNet& net, double creaseCos)
{
    std::vector<NetEdge> edges;
    std::vector<std::pair<int, int>> tmp;  // (other point, face)
    for (size_t p = 0; p < net.P.size(); ++p) {
        tmp.clear();
        for (int k = net.faceStart[p]; k < net.faceEnd[p]; ++k) {
            const int f = net.faceOf[size_t(k)];
            const auto& F = net.faces[size_t(f)];
            const int n = cornerCount(F);
            for (int c = 0; c < n; ++c)
                if (F[size_t(c)] == int(p))
                    for (int q : {F[size_t((c + 1) % n)], F[size_t((c + n - 1) % n)]})
                        if (q > int(p)) tmp.push_back({q, f});
        }
        std::sort(tmp.begin(), tmp.end());
        tmp.erase(std::unique(tmp.begin(), tmp.end()), tmp.end());
        for (size_t k = 0; k < tmp.size();) {
            size_t j = k;
            while (j < tmp.size() && tmp[j].first == tmp[k].first) ++j;
            const int count = int(j - k);
            bool crease = count != 2;
            if (!crease && creaseCos > -1) {
                ON_3dVector n0 = net.faceN[size_t(tmp[k].second)], n1 = net.faceN[size_t(tmp[k + 1].second)];
                n0.Unitize(), n1.Unitize();
                crease = n0 * n1 < creaseCos;
            }
            edges.push_back({int(p), tmp[k].first, count, crease});
            k = j;
        }
    }
    return edges;
}

// The wanted edges joined into runs.
std::vector<std::vector<int>> chainEdges(const SculptNet& net, const std::vector<NetEdge>& all, const std::vector<int>& wanted)
{
    std::vector<std::vector<int>> at(net.P.size());
    for (int e : wanted) at[size_t(all[size_t(e)].a)].push_back(e), at[size_t(all[size_t(e)].b)].push_back(e);
    std::vector<char> used(all.size(), 0);
    auto nextEdge = [&](int v) {
        for (int e : at[size_t(v)])
            if (!used[size_t(e)]) return e;
        return -1;
    };
    std::vector<std::vector<int>> out;
    for (int e0 : wanted) {
        if (used[size_t(e0)]) continue;
        used[size_t(e0)] = 1;
        std::vector<int> fwd{all[size_t(e0)].a, all[size_t(e0)].b}, back;
        for (int dir = 0; dir < 2; ++dir) {
            std::vector<int>& run = dir == 0 ? fwd : back;
            int v = dir == 0 ? fwd.back() : fwd.front();
            for (int e; (e = nextEdge(v)) >= 0;) {
                used[size_t(e)] = 1;
                v = all[size_t(e)].a == v ? all[size_t(e)].b : all[size_t(e)].a;
                run.push_back(v);
            }
        }
        std::vector<int> run(back.rbegin(), back.rend());
        run.insert(run.end(), fwd.begin(), fwd.end());
        out.push_back(std::move(run));
    }
    return out;
}

}  // namespace

std::vector<std::vector<int>> sculptEdgeRuns(const SculptNet& net, bool openOnly, double creaseCos)
{
    const auto edges = netEdges(net, creaseCos);
    std::vector<int> wanted;
    for (size_t e = 0; e < edges.size(); ++e)
        if (creaseCos > -1 ? edges[e].crease : (!openOnly || edges[e].count == 1)) wanted.push_back(int(e));
    return chainEdges(net, edges, wanted);
}

SculptEdgeRunSets sculptEdgeRunSets(const SculptNet& net, double creaseCos)
{
    const auto edges = netEdges(net, creaseCos);
    std::vector<int> open, creased, all(edges.size());
    std::iota(all.begin(), all.end(), 0);
    for (size_t e = 0; e < edges.size(); ++e) {
        if (edges[e].count == 1) open.push_back(int(e));
        if (edges[e].crease) creased.push_back(int(e));
    }
    return {chainEdges(net, edges, open), chainEdges(net, edges, creased), chainEdges(net, edges, all)};
}

double sculptMeanEdgeLength(const SculptNet& net)
{
    double sum = 0;
    size_t n = 0;
    for (const auto& F : net.faces) {
        const int c = cornerCount(F);
        for (int k = 0; k < c; ++k) sum += net.S[size_t(F[size_t(k)])].DistanceTo(net.S[size_t(F[size_t((k + 1) % c)])]), ++n;
    }
    return n ? sum / double(n) : 0;
}

SculptTopoResult sculptDynamicTopology(SculptNet& net, const std::vector<ON_3dPoint>& centres, double radius, double detail,
                                       const std::vector<int>* moved, int maxSplits, bool splitOnly)
{
    SculptTopoResult none;
    none.firstNewPoint = int(net.P.size());
    if (net.kind != SculptNet::Kind::Mesh || !(detail > 0) || !(radius > 0) || centres.empty()) return none;
    TopoEdit e(net);
    e.above = kSculptSplitAbove * detail;
    e.below = kSculptCollapseBelow * detail;
    e.result.firstNewPoint = int(net.P.size());
    if (moved) {
        e.dragged.assign(net.P.size(), 0);
        for (int p : *moved)
            if (p >= 0 && size_t(p) < e.dragged.size()) e.dragged[size_t(p)] = 1;
    }
    // The points under the brush (core) and the points next to them: their faces taken.
    std::vector<int> core;
    {
        std::vector<char> in(net.P.size(), 0);
        for (const auto& c : centres)
            for (int p : sculptPointsNear(net, c, radius))
                if (!in[size_t(p)]) in[size_t(p)] = 1, core.push_back(p);
        if (moved)
            for (int p : *moved)
                if (p >= 0 && size_t(p) < in.size() && !in[size_t(p)]) in[size_t(p)] = 1, core.push_back(p);
        for (int p : core) {
            e.take(p);
            for (int k = net.ringStart[size_t(p)]; k < net.ringEnd[size_t(p)]; ++k) e.take(net.ring[size_t(k)]);
        }
    }
    if (core.empty()) return none;
    auto fullyMasked = [&](int p) { return net.mask[size_t(p)] >= 0.999f; };
    struct Edge {
        double length;
        int a, b;
    };
    // The core's sides, each once, that pass the test.
    auto sides = [&](auto test) {
        std::vector<Edge> out;
        std::unordered_map<long long, char> seen;
        for (int p : core) {
            auto it = e.pf.find(p);
            if (it == e.pf.end()) continue;
            for (int f : it->second) {
                const auto& F = net.faces[size_t(f)];
                const int n = cornerCount(F);
                for (int k = 0; k < n; ++k) {
                    const int u = F[size_t(k)], v = F[size_t((k + 1) % n)];
                    if (u != p && v != p) continue;
                    const long long key = (long long)std::min(u, v) << 32 | (unsigned)std::max(u, v);
                    if (!seen.emplace(key, 1).second) continue;
                    if (fullyMasked(u) || fullyMasked(v)) continue;
                    const double l = e.len(u, v);
                    if (test(l)) out.push_back({l, u, v});
                }
            }
        }
        return out;
    };
    // Splits, longest first, round after round until none is too long (new points join the core).
    for (int round = 0; round < 16 && e.result.splits < maxSplits; ++round) {
        auto todo = sides([&](double l) { return l > e.above; });
        if (todo.empty()) break;
        std::sort(todo.begin(), todo.end(), [](const Edge& x, const Edge& y) { return x.length > y.length; });
        const int before = int(net.P.size());
        for (const auto& s : todo) {
            if (e.result.splits >= maxSplits) break;
            if (!(e.len(s.a, s.b) > e.above)) continue;
            const int a = e.complete(s.a) ? s.a : s.b, b = a == s.a ? s.b : s.a;
            if (!e.complete(a) || e.edgeFaces(a, b).empty()) continue;  // gone already
            e.splitLongestFirst(a, b, 6);
        }
        // New points under the brush join the core (one cut just outside it would otherwise start cutting outwards).
        for (int p = before; p < int(net.P.size()); ++p)
            for (const auto& c : centres)
                if (net.S[size_t(p)].DistanceToSquared(c) <= radius * radius) {
                    core.push_back(p);
                    break;
                }
    }
    // Collapses, shortest first.
    if (!splitOnly) {
        auto todo = sides([&](double l) { return l < e.below; });
        std::sort(todo.begin(), todo.end(), [](const Edge& x, const Edge& y) { return x.length < y.length; });
        for (const auto& s : todo) {
            if (!e.complete(s.a) || !e.complete(s.b)) continue;
            if (!(e.len(s.a, s.b) < e.below)) continue;
            e.collapse(s.a, s.b);
        }
    }
    if (!e.result.changed()) return e.result;
    // The net's lists again: neighbours and faces round each point; normals of the changed faces and their points; the
    // tree's boxes (new faces looked through one by one, until there are many: then the tree is built again).
    std::sort(e.changed.begin(), e.changed.end());
    e.changed.erase(std::unique(e.changed.begin(), e.changed.end()), e.changed.end());
    updateAdjacency(net, e.changed, e.points);
    net.faceN.resize(net.faces.size(), ON_3dVector::ZeroVector);
    std::vector<int> pts;
    {
        std::vector<char> seen(net.P.size(), 0);
        for (int f : e.changed) {
            const auto& F = net.faces[size_t(f)];
            net.faceN[size_t(f)] = F[0] < 0 ? ON_3dVector::ZeroVector : faceNormalOf(net.S, F);
            for (int k = 0, n = cornerCount(F); k < n; ++k)
                if (!seen[size_t(F[size_t(k)])]) seen[size_t(F[size_t(k)])] = 1, pts.push_back(F[size_t(k)]);
        }
    }
    auto pointNormals = [&](const std::vector<int>& which) {
        for (int i : which) {
            ON_3dVector n(0, 0, 0);
            for (int k = net.faceStart[size_t(i)]; k < net.faceEnd[size_t(i)]; ++k) n += net.faceN[size_t(net.faceOf[size_t(k)])];
            if (n.Unitize()) net.N[size_t(i)] = n;
        }
    };
    pointNormals(pts);
    // A light relax of the points whose faces changed, inside the brush: each goes half way towards the middle of its
    // neighbours along the surface only (its normal part taken out, so nothing shrinks), less where masked; points on the
    // outline stay, and so do the points the brush itself moved in this move (they lead the pull: relaxed, they would be
    // drawn back along it and the pulled part would fall out of the brush). Without it the new faces come out as slivers
    // and a pulled horn as a thin folded blade.
    if (!splitOnly) {
        std::vector<int> relax;
        std::vector<ON_3dVector> by;
        for (int i : pts) {
            if (!e.complete(i) || e.wasDragged(i) || net.mask[size_t(i)] >= 0.999f || e.onOutline(i)) continue;
            bool inside = false;
            for (const auto& c : centres) inside = inside || net.S[size_t(i)].DistanceToSquared(c) <= radius * radius;
            if (!inside || net.ringEnd[size_t(i)] <= net.ringStart[size_t(i)]) continue;
            ON_3dVector mid(0, 0, 0);
            for (int k = net.ringStart[size_t(i)]; k < net.ringEnd[size_t(i)]; ++k) mid += ON_3dVector(net.S[size_t(net.ring[size_t(k)])]);
            ON_3dVector d = mid / double(net.ringEnd[size_t(i)] - net.ringStart[size_t(i)]) - ON_3dVector(net.S[size_t(i)]);
            d -= (d * net.N[size_t(i)]) * net.N[size_t(i)];
            relax.push_back(i);
            by.push_back(0.5 * (1 - double(net.mask[size_t(i)])) * d);
        }
        for (size_t k = 0; k < relax.size(); ++k) {
            const auto i = size_t(relax[k]);
            net.P[i] += by[k];
            net.S[i] = net.P[i];
        }
        // Their faces' normals (and the tree's boxes) again.
        std::vector<int> faces, corners;
        std::vector<char> seenF(net.faces.size(), 0), seenP(net.P.size(), 0);
        for (int i : relax)
            for (int k = net.faceStart[size_t(i)]; k < net.faceEnd[size_t(i)]; ++k) {
                const int f = net.faceOf[size_t(k)];
                if (seenF[size_t(f)]) continue;
                seenF[size_t(f)] = 1;
                faces.push_back(f);
                net.faceN[size_t(f)] = faceNormalOf(net.S, net.faces[size_t(f)]);
                for (int q = 0, n = cornerCount(net.faces[size_t(f)]); q < n; ++q)
                    if (const int c = net.faces[size_t(f)][size_t(q)]; !seenP[size_t(c)]) seenP[size_t(c)] = 1, corners.push_back(c);
            }
        pointNormals(corners);
        e.changed.insert(e.changed.end(), faces.begin(), faces.end());
        e.result.relaxed = int(relax.size());
    }
    if (net.bvh) {
        SculptBvh& t = *net.bvh;
        t.leafOf.resize(net.faces.size(), -1);
        t.stamp.resize(net.P.size(), 0);
        for (int f : e.added) t.extra.push_back(f);
        // (Looking through 30 000 faces one by one takes about as long as a frame's other work; building the tree again
        // takes longer than a frame on a big mesh, so it is done seldom.)
        if (t.extra.size() > std::max<size_t>(30000, t.order.size() / 4)) net.bvh = buildBvh(net);
        else {
            // The changed faces' leaves refitted (dead ones shrink away, reused slots grow).
            std::vector<int> dirty;
            std::vector<char> mark(t.nodes.size(), 0);
            for (int f : e.changed)
                for (int n = t.leafOf[size_t(f)]; n >= 0 && !mark[size_t(n)]; n = t.nodes[size_t(n)].parent) mark[size_t(n)] = 1, dirty.push_back(n);
            std::sort(dirty.begin(), dirty.end(), std::greater<int>());
            for (int k : dirty) {
                SculptBvh::Node& n = t.nodes[size_t(k)];
                resetBox(n.lo, n.hi);
                if (n.left < 0)
                    for (int q = n.first; q < n.first + n.count; ++q) faceBox(net, t.order[size_t(q)], n.lo, n.hi);
                else
                    for (int c : {n.left, n.right})
                        for (int a = 0; a < 3; ++a) {
                            n.lo[a] = std::min(n.lo[a], t.nodes[size_t(c)].lo[a]);
                            n.hi[a] = std::max(n.hi[a], t.nodes[size_t(c)].hi[a]);
                        }
            }
        }
    }
    // The mesh's own vertex lists no longer apply: one vertex per point from now on (sculptMeshFromNet).
    net.vertexPoint.resize(net.P.size());
    std::iota(net.vertexPoint.begin(), net.vertexPoint.end(), 0);
    net.vfStart.clear(), net.vf.clear();
    return e.result;
}

int sculptTriangulateAt(SculptNet& net, const std::vector<int>& points)
{
    if (net.kind != SculptNet::Kind::Mesh) return 0;
    int cut = 0;
    std::vector<char> seen(net.faces.size(), 0);
    const size_t np = net.P.size();
    for (int p : points) {
        if (p < 0 || size_t(p) >= np) continue;
        for (int k = net.faceStart[size_t(p)]; k < net.faceEnd[size_t(p)]; ++k) {
            const int f = net.faceOf[size_t(k)];
            if (seen[size_t(f)]) continue;
            seen[size_t(f)] = 1;
            const std::array<int, 4> F = net.faces[size_t(f)];
            if (cornerCount(F) != 4) continue;
            const bool first = net.S[size_t(F[0])].DistanceTo(net.S[size_t(F[2])]) <= net.S[size_t(F[1])].DistanceTo(net.S[size_t(F[3])]);
            net.faces[size_t(f)] = first ? std::array<int, 4>{F[0], F[1], F[2], -1} : std::array<int, 4>{F[0], F[1], F[3], -1};
            net.faces.push_back(first ? std::array<int, 4>{F[0], F[2], F[3], -1} : std::array<int, 4>{F[1], F[2], F[3], -1});
            ++cut;
        }
    }
    if (!cut) return 0;
    buildAdjacency(net);
    computeAllNormals(net);
    if (net.bvh) net.bvh = buildBvh(net);
    net.vertexPoint.resize(net.P.size());
    std::iota(net.vertexPoint.begin(), net.vertexPoint.end(), 0);
    net.vfStart.clear(), net.vf.clear();
    return cut;
}

std::vector<int> sculptCutEdges(SculptNet& net, const std::vector<SculptEdgeCut>& cuts)
{
    std::vector<int> made(cuts.size(), -1);
    if (net.kind != SculptNet::Kind::Mesh || cuts.empty()) return made;
    auto key = [](int a, int b) {
        if (a > b) std::swap(a, b);
        return (static_cast<long long>(a) << 32) | static_cast<unsigned int>(b);
    };
    const int np = int(net.P.size());
    std::unordered_map<long long, int> at;  // side -> its new point
    std::vector<int> work;                  // faces that may have a cut side
    std::vector<char> queued(net.faces.size(), 0);
    for (size_t i = 0; i < cuts.size(); ++i) {
        const SculptEdgeCut& c = cuts[i];
        if (c.a < 0 || c.b < 0 || c.a >= np || c.b >= np || c.a == c.b || !(c.t > 0 && c.t < 1)) continue;
        if (auto it = at.find(key(c.a, c.b)); it != at.end()) {
            made[i] = it->second;
            continue;
        }
        const size_t a = size_t(c.a), b = size_t(c.b);
        std::vector<int> on;
        for (int k = net.faceStart[a]; k < net.faceEnd[a]; ++k) {
            const int f = net.faceOf[size_t(k)];
            if (TopoEdit::hasEdge(net.faces[size_t(f)], c.a, c.b)) on.push_back(f);
        }
        if (on.empty()) continue;
        const int m = int(net.P.size());
        net.P.push_back(net.P[a] + (net.P[b] - net.P[a]) * c.t);
        net.S.push_back(net.S[a] + (net.S[b] - net.S[a]) * c.t);
        ON_3dVector n = net.N[a] * (1 - c.t) + net.N[b] * c.t;
        if (!n.Unitize()) n = net.N[a];
        net.N.push_back(n);
        net.mask.push_back(float(net.mask[a] * (1 - c.t) + net.mask[b] * c.t));
        at[key(c.a, c.b)] = m;
        made[i] = m;
        for (int f : on)
            if (!queued[size_t(f)]) queued[size_t(f)] = 1, work.push_back(f);
    }
    if (at.empty()) return made;
    auto add = [&](const std::array<int, 4>& q) {
        net.faces.push_back(q);
        work.push_back(int(net.faces.size()) - 1);
    };
    while (!work.empty()) {
        const int f = work.back();
        work.pop_back();
        const std::array<int, 4> F = net.faces[size_t(f)];
        const int n = cornerCount(F);
        int side = -1, m = -1;
        for (int k = 0; k < n && side < 0; ++k)
            if (auto it = at.find(key(F[size_t(k)], F[size_t((k + 1) % n)])); it != at.end()) side = k, m = it->second;
        if (side < 0) continue;
        if (n == 4) {  // across its shorter diagonal first
            const bool first = net.S[size_t(F[0])].DistanceTo(net.S[size_t(F[2])]) <= net.S[size_t(F[1])].DistanceTo(net.S[size_t(F[3])]);
            net.faces[size_t(f)] = first ? std::array<int, 4>{F[0], F[1], F[2], -1} : std::array<int, 4>{F[0], F[1], F[3], -1};
            work.push_back(f);
            add(first ? std::array<int, 4>{F[0], F[2], F[3], -1} : std::array<int, 4>{F[1], F[2], F[3], -1});
            continue;
        }
        const int u = F[size_t(side)], v = F[size_t((side + 1) % 3)], w = F[size_t((side + 2) % 3)];
        net.faces[size_t(f)] = {u, m, w, -1};
        work.push_back(f);
        add({m, v, w, -1});
    }
    buildAdjacency(net);
    computeAllNormals(net);
    if (net.bvh) net.bvh = buildBvh(net);
    net.vertexPoint.resize(net.P.size());
    std::iota(net.vertexPoint.begin(), net.vertexPoint.end(), 0);
    net.vfStart.clear(), net.vf.clear();
    return made;
}

std::unique_ptr<ON_Mesh> sculptMeshFromNet(const SculptNet& net, bool compact, bool doublePrecision)
{
    auto m = std::make_unique<ON_Mesh>();
    std::vector<int> index(net.P.size(), -1);
    int nv = 0;
    if (compact) {
        for (const auto& F : net.faces)
            for (int k = 0, n = cornerCount(F); k < n; ++k) index[size_t(F[size_t(k)])] = 0;
        for (int& i : index)
            if (i == 0) i = nv++;
    } else {
        std::iota(index.begin(), index.end(), 0);
        nv = int(index.size());
    }
    m->m_V.Reserve(nv);
    m->m_N.Reserve(nv);
    if (doublePrecision) m->m_dV.Reserve(nv);
    std::vector<float> mask(size_t(nv), 0.f);
    bool masked = false;
    for (size_t i = 0; i < net.P.size(); ++i) {
        if (index[i] < 0) continue;
        m->m_V.Append(ON_3fPoint(net.P[i]));
        if (doublePrecision) m->m_dV.Append(net.P[i]);
        m->m_N.Append(ON_3fVector(net.N[i]));
        mask[size_t(index[i])] = net.mask[i];
        masked = masked || net.mask[i] > 0;
    }
    m->m_F.Reserve(int(net.faces.size()));
    for (const auto& F : net.faces) {
        const int n = cornerCount(F);
        if (!n) continue;
        ON_MeshFace& f = m->m_F.AppendNew();
        for (int k = 0; k < 4; ++k) f.vi[k] = index[size_t(F[size_t(std::min(k, n - 1))])];
    }
    if (masked) setSculptMask(*m, mask);
    return m;
}

// ---------------------------------------------------------------- SculptSubdividePatch

namespace {

bool nearAny(const ON_3dPoint& p, const std::vector<ON_3dPoint>& centres, double r2)
{
    return std::any_of(centres.begin(), centres.end(), [&](const ON_3dPoint& c) { return p.DistanceToSquared(c) <= r2; });
}

std::unique_ptr<ON_Geometry> subdivideMeshPatch(const ON_Mesh& m, const std::vector<ON_3dPoint>& centres, double radius,
                                                double edgeLength, int& added)
{
    auto net = sculptNetOf(m);
    if (!net) return nullptr;
    const auto mask = sculptMask(m);
    const int nv = m.VertexCount();
    const double r2 = radius * radius, e2 = edgeLength * edgeLength;
    auto within = [&](int v) { return nearAny(meshVertex(m, v), centres, r2); };
    auto pointKey = [&](int a, int b) {
        int pa = net->vertexPoint[size_t(a)], pb = net->vertexPoint[size_t(b)];
        if (pa > pb) std::swap(pa, pb);
        return (std::uint64_t(unsigned(pa)) << 32) | unsigned(pb);
    };
    // Edges (by joined points) to cut: long ones of faces with a corner in the brush, not masked.
    std::unordered_map<std::uint64_t, char> cut;
    auto cornersOf = [&](const ON_MeshFace& f, int* q) {
        const int n = f.IsTriangle() ? 3 : 4;
        for (int k = 0; k < n; ++k) q[k] = f.vi[k];
        return n;
    };
    for (int fi = 0; fi < m.FaceCount(); ++fi) {
        const ON_MeshFace& f = m.m_F[fi];
        int q[4];
        const int n = cornersOf(f, q);
        bool in = false;
        for (int k = 0; k < n; ++k) in = in || within(q[k]);
        if (!in) continue;
        for (int k = 0; k < n; ++k) {
            const int a = q[k], b = q[(k + 1) % n];
            if (!mask.empty() && (mask[size_t(a)] > 0.5f || mask[size_t(b)] > 0.5f)) continue;
            if (meshVertex(m, a).DistanceToSquared(meshVertex(m, b)) > e2) cut[pointKey(a, b)] = 1;
        }
    }
    if (cut.empty()) return nullptr;
    auto out = std::make_unique<ON_Mesh>();
    const bool normals = m.HasVertexNormals(), colours = m.HasVertexColors(), tcs = m.HasTextureCoordinates();
    std::vector<ON_3dPoint> V;
    std::vector<ON_3dVector> N;
    std::vector<ON_Color> C;
    std::vector<ON_2fPoint> T;
    std::vector<float> M;
    for (int v = 0; v < nv; ++v) {
        V.push_back(meshVertex(m, v));
        if (normals) N.push_back(ON_3dVector(m.m_N[v]));
        if (colours) C.push_back(m.m_C[v]);
        if (tcs) T.push_back(m.m_T[v]);
        M.push_back(mask.empty() ? 0.f : mask[size_t(v)]);
    }
    // A middle vertex per side's pair of vertices (two sides of a seam get one each, at one place).
    std::map<std::pair<int, int>, int> mid;
    auto middle = [&](int a, int b) {
        const auto key = std::minmax(a, b);
        auto it = mid.find(key);
        if (it != mid.end()) return it->second;
        const int k = int(V.size());
        V.push_back(0.5 * (V[size_t(a)] + V[size_t(b)]));
        if (normals) {
            ON_3dVector n = N[size_t(a)] + N[size_t(b)];
            n.Unitize();
            N.push_back(n);
        }
        if (colours)
            C.push_back(ON_Color((C[size_t(a)].Red() + C[size_t(b)].Red()) / 2, (C[size_t(a)].Green() + C[size_t(b)].Green()) / 2,
                                 (C[size_t(a)].Blue() + C[size_t(b)].Blue()) / 2));
        if (tcs) T.push_back(ON_2fPoint(0.5f * (T[size_t(a)].x + T[size_t(b)].x), 0.5f * (T[size_t(a)].y + T[size_t(b)].y)));
        M.push_back(0.5f * (M[size_t(a)] + M[size_t(b)]));
        mid[key] = k;
        return k;
    };
    std::vector<std::array<int, 3>> tris;
    std::vector<std::array<int, 4>> quads;
    auto split = [&](int a, int b, int c) {
        const bool ab = cut.count(pointKey(a, b)), bc = cut.count(pointKey(b, c)), ca = cut.count(pointKey(c, a));
        const int n = int(ab) + int(bc) + int(ca);
        if (n == 0) return tris.push_back({a, b, c});
        if (n == 3) {
            const int x = middle(a, b), y = middle(b, c), z = middle(c, a);
            tris.push_back({a, x, z});
            tris.push_back({x, b, y});
            tris.push_back({z, y, c});
            tris.push_back({x, y, z});
            return;
        }
        // Turned so the cut edges come first.
        int p = a, q = b, r = c;
        bool e0 = ab, e1 = bc, e2b = ca;
        for (int k = 0; k < 3 && !(n == 1 ? e0 : (e0 && e1)); ++k) {
            std::tie(p, q, r) = std::make_tuple(q, r, p);
            std::tie(e0, e1, e2b) = std::make_tuple(e1, e2b, e0);
        }
        if (n == 1) {
            const int x = middle(p, q);
            tris.push_back({p, x, r});
            tris.push_back({x, q, r});
        } else {
            const int x = middle(p, q), y = middle(q, r);
            tris.push_back({x, q, y});
            tris.push_back({p, x, y});
            tris.push_back({p, y, r});
        }
    };
    for (int fi = 0; fi < m.FaceCount(); ++fi) {
        const ON_MeshFace& f = m.m_F[fi];
        if (f.IsTriangle()) {
            split(f.vi[0], f.vi[1], f.vi[2]);
            continue;
        }
        bool any = false;
        for (int k = 0; k < 4; ++k) any = any || cut.count(pointKey(f.vi[k], f.vi[(k + 1) % 4]));
        if (!any) {
            quads.push_back({f.vi[0], f.vi[1], f.vi[2], f.vi[3]});
            continue;
        }
        split(f.vi[0], f.vi[1], f.vi[2]);
        split(f.vi[0], f.vi[2], f.vi[3]);
    }
    added = int(V.size()) - nv;
    const bool dbl = m.HasDoublePrecisionVertices();
    for (const auto& p : V) {
        out->m_V.Append(ON_3fPoint(p));
        if (dbl) out->m_dV.Append(p);
    }
    for (const auto& n : N) out->m_N.Append(ON_3fVector(n));
    for (const auto& c : C) out->m_C.Append(c);
    for (const auto& t : T) out->m_T.Append(t);
    for (const auto& q : quads) {
        ON_MeshFace f;
        for (int k = 0; k < 4; ++k) f.vi[k] = q[size_t(k)];
        out->m_F.Append(f);
    }
    for (const auto& t : tris) {
        ON_MeshFace f;
        f.vi[0] = t[0], f.vi[1] = t[1], f.vi[2] = f.vi[3] = t[2];
        out->m_F.Append(f);
    }
    if (m.HasFaceNormals()) out->ComputeFaceNormals();
    if (!normals) out->ComputeVertexNormals();
    setSculptMask(*out, M);
    return out;
}

std::unique_ptr<ON_Geometry> subdivideSubDPatch(const ON_SubD& s, const std::vector<ON_3dPoint>& centres, double radius, int& added)
{
    auto out = std::make_unique<ON_SubD>(s);
    const double r2 = radius * radius;
    ON_SimpleArray<const ON_SubDFace*> faces;
    ON_SubDFaceIterator fit(*out);
    for (const ON_SubDFace* f = fit.FirstFace(); f; f = fit.NextFace()) {
        bool in = false;
        for (unsigned k = 0; k < f->EdgeCount() && !in; ++k)
            if (const ON_SubDVertex* v = f->Vertex(k)) in = nearAny(v->SurfacePoint(), centres, r2);
        if (in) faces.Append(f);
    }
    if (faces.Count() == 0) return nullptr;
    const unsigned before = out->VertexCount();
    // The mask by vertex id: kept for the old vertices, the new ones come free.
    const auto mask = sculptMask(s);
    std::vector<std::pair<unsigned, float>> kept;
    if (!mask.empty()) {
        const auto vs = verticesInIdOrder(s);
        for (size_t k = 0; k < vs.size(); ++k) kept.push_back({vs[k]->m_id, mask[k]});
    }
    if (!out->LocalSubdivide(faces)) return nullptr;
    out->ClearEvaluationCache();
    added = int(out->VertexCount()) - int(before);
    if (!kept.empty()) {
        std::unordered_map<unsigned, float> by(kept.begin(), kept.end());
        std::vector<float> m2;
        for (const ON_SubDVertex* v : verticesInIdOrder(*out)) {
            auto it = by.find(v->m_id);
            m2.push_back(it == by.end() ? 0.f : it->second);
        }
        setSculptMask(*out, m2);
    }
    return out;
}

}  // namespace

std::unique_ptr<ON_Geometry> sculptSubdividePatch(const ON_Geometry& g, const std::vector<ON_3dPoint>& centres, double radius,
                                                  double edgeLength, int& added, std::string& why)
{
    added = 0;
    if (const auto* m = ON_Mesh::Cast(&g)) {
        auto out = subdivideMeshPatch(*m, centres, radius, edgeLength > 0 ? edgeLength : radius / 6, added);
        if (!out) why = "No edges there are longer than the edge length.";
        return out;
    }
    if (const auto* s = ON_SubD::Cast(&g)) {
        auto out = subdivideSubDPatch(*s, centres, radius, added);
        if (!out) why = "No SubD faces there.";
        return out;
    }
    why = "Only meshes and SubDs are subdivided in patches (use InsertKnot or Rebuild on surfaces).";
    return nullptr;
}

// ---------------------------------------------------------------- live edges

int SculptLiveEdges::update(const SculptNet& net, const std::vector<int>& moved)
{
    const size_t np = net.P.size();
    std::vector<char> dirty(size_t(kSide * kSide * kSide), 0);
    // The lists made afresh (compacted): their places say nothing about what changed.
    if (m_pieceOf.empty() || np < m_pieceOf.size() || net.ring.size() < m_ringSize) {
        m_box = ON_BoundingBox();
        for (const auto& p : net.P) m_box.Set(p, m_box.IsValid());
        m_pieceOf.clear(), m_ringAt.clear();
        m_points.assign(dirty.size(), {});
        m_lines.assign(dirty.size(), nullptr);
        std::fill(dirty.begin(), dirty.end(), 1);
    }
    // A point keeps its piece wherever it is moved.
    for (size_t i = m_pieceOf.size(); i < np; ++i) {
        int cell = 0;
        for (int a = 0; a < 3; ++a) {
            const double side = m_box.m_max[a] - m_box.m_min[a];
            const double u = side > 0 ? (net.P[i][a] - m_box.m_min[a]) / side : 0;
            cell = cell * kSide + int(std::clamp(u, 0.0, 1.0 - 1e-9) * kSide);
        }
        m_pieceOf.push_back(cell);
        m_points[size_t(cell)].push_back(int(i));
        m_ringAt.push_back(-1);
    }
    // An edge is its lower point's: a moved point's edges are in its own piece and its neighbours'.
    for (int p : moved) {
        dirty[size_t(m_pieceOf[size_t(p)])] = 1;
        for (int k = net.ringStart[size_t(p)]; k < net.ringEnd[size_t(p)]; ++k) dirty[size_t(m_pieceOf[size_t(net.ring[size_t(k)])])] = 1;
    }
    for (size_t i = 0; i < np; ++i)
        if (m_ringAt[i] != net.ringStart[i]) m_ringAt[i] = net.ringStart[i], dirty[size_t(m_pieceOf[i])] = 1;
    m_ringSize = net.ring.size();
    int made = 0;
    for (size_t c = 0; c < dirty.size(); ++c) {
        if (!dirty[c] || m_points[c].empty()) continue;
        auto lines = std::make_shared<std::vector<WireSamples>>();
        lines->reserve(m_points[c].size() * 3);
        for (int p : m_points[c])
            for (int k = net.ringStart[size_t(p)]; k < net.ringEnd[size_t(p)]; ++k)
                if (const int q = net.ring[size_t(k)]; q > p) {
                    WireSamples& w = lines->emplace_back();
                    w.pts = {net.P[size_t(p)], net.P[size_t(q)]};
                    w.exact = true;
                }
        m_lines[c] = std::move(lines);
        ++made;
    }
    return made;
}

// ---------------------------------------------------------------- MaskByCavity

std::vector<float> sculptCavityMask(const ON_Geometry& g, double amount)
{
    const auto net = sculptNetOf(g);
    if (!net) return {};
    const size_t np = net->P.size();
    std::vector<float> pm(np, 0.f);
    for (size_t i = 0; i < np; ++i) {
        const int a = net->ringStart[i], b = net->ringEnd[i];
        if (a == b) continue;
        ON_3dVector avg(0, 0, 0);
        double edge = 0;
        for (int k = a; k < b; ++k) {
            const ON_3dPoint& q = net->S[size_t(net->ring[size_t(k)])];
            avg += ON_3dVector(q);
            edge += q.DistanceTo(net->S[i]);
        }
        avg /= double(b - a);
        edge /= double(b - a);
        if (edge <= 0) continue;
        // How far the point lies below its neighbours' middle, as a part of the edge length: 0.05 and deeper is masked
        // fully (a flat or bulging place stays free).
        const double depth = ((ON_3dPoint(avg) - net->S[i]) * net->N[i]) / edge;
        pm[i] = float(std::clamp(depth / 0.05 * amount, 0.0, 1.0));
    }
    // To the mask's layout.
    if (net->kind == SculptNet::Kind::Mesh) {
        std::vector<float> out(net->vertexPoint.size());
        for (size_t v = 0; v < out.size(); ++v) out[v] = pm[size_t(net->vertexPoint[v])];
        return out;
    }
    if (net->kind == SculptNet::Kind::SubD) return pm;
    std::vector<float> out;
    for (const auto& grid : net->grids)
        for (int p : grid.point) out.push_back(pm[size_t(p)]);
    return out;
}

}  // namespace dn

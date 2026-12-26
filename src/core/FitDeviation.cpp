// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card FIT-C (docs/commands/fit_to_reference.md): deviation for fitting. See FitDeviation.h.
#include "core/FitDeviation.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <unordered_map>

#include "core/QuadRemesh.h"
#include "core/VoxelField.h"

namespace dn {

namespace {

using P3 = ON_3dPoint;

// Triangles with the face each came from and the object.
struct Soup {
    std::vector<Triangle3> tris;
    std::vector<int> owner;
    std::vector<ObjectId> obj;
    void add(const P3& a, const P3& b, const P3& c, int o, ObjectId id)
    {
        tris.push_back({a, b, c});
        owner.push_back(o);
        obj.push_back(id);
    }
};

// A SubD's smooth surface as triangles, each knowing its level-zero face id: subdivided until it has about `want` faces.
void addSubD(Soup& s, const ON_SubD& src, ObjectId id, int want)
{
    ON_SubD d(src);
    const int f0 = std::max(1, int(src.FaceCount()));
    int levels = 1;
    while (levels < 4 && f0 * (1 << (2 * levels)) < want) ++levels;
    if (!d.GlobalSubdivide(unsigned(levels))) levels = 0;
    ON_SubDFaceIterator fit(d);
    for (const ON_SubDFace* f = fit.FirstFace(); f; f = fit.NextFace()) {
        const unsigned c = f->EdgeCount();
        if (c < 3) continue;
        const int owner = int(levels > 0 ? f->m_level_zero_face_id : f->m_id);
        std::vector<P3> p;
        for (unsigned i = 0; i < c; ++i) p.push_back(f->Vertex(i)->SurfacePoint());
        for (unsigned i = 1; i + 1 < c; ++i) s.add(p[0], p[i], p[i + 1], owner, id);
    }
}

void addMesh(Soup& s, const ON_Mesh& m, ObjectId id)
{
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        s.add(m.Vertex(F.vi[0]), m.Vertex(F.vi[1]), m.Vertex(F.vi[2]), f, id);
        if (F.IsQuad()) s.add(m.Vertex(F.vi[0]), m.Vertex(F.vi[2]), m.Vertex(F.vi[3]), f, id);
    }
}

Soup soupOf(const Document& doc, const std::vector<ObjectId>& ids, int want)
{
    Soup s;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o || !o->geometry) continue;
        if (const auto* sd = ON_SubD::Cast(o->geometry.get())) addSubD(s, *sd, id, want);
        else if (const auto* m = ON_Mesh::Cast(o->geometry.get())) addMesh(s, *m, id);
        else {
            const ON_Mesh m2 = meshForRemesh(*o->geometry);
            addMesh(s, m2, id);
        }
    }
    return s;
}

struct Sample {
    P3 p;
    double w = 0;  // area it stands for
    int tri = 0;
};

// Points spread over the triangles by area (about `n` in all, at least one a triangle).
std::vector<Sample> spread(const Soup& s, int n)
{
    std::vector<double> area(s.tris.size());
    double total = 0;
    for (size_t t = 0; t < s.tris.size(); ++t) {
        const auto& T = s.tris[t];
        area[t] = 0.5 * ON_CrossProduct(T[1] - T[0], T[2] - T[0]).Length();
        total += area[t];
    }
    std::vector<Sample> out;
    if (!(total > 0)) return out;
    // Barycentric places: the centre, then a finer even pattern for big triangles.
    for (size_t t = 0; t < s.tris.size(); ++t) {
        if (!(area[t] > 0)) continue;
        const auto& T = s.tris[t];
        const int k = std::max(1, int(std::lround(n * area[t] / total)));
        int m = 1;
        while (m * m < k) ++m;  // the centres of the m*m small triangles of an m-subdivision
        int made = 0;
        for (int i = 0; i < m; ++i)
            for (int j = 0; i + j < m; ++j) {  // the ones pointing the triangle's way
                const double u = (i + 1.0 / 3) / m, v = (j + 1.0 / 3) / m;
                out.push_back({T[0] + u * (T[1] - T[0]) + v * (T[2] - T[0]), 0, int(t)});
                ++made;
            }
        for (int i = 0; i < m; ++i)
            for (int j = 0; i + j + 1 < m; ++j) {  // and the ones turned over
                const double u = (i + 2.0 / 3) / m, v = (j + 2.0 / 3) / m;
                out.push_back({T[0] + u * (T[1] - T[0]) + v * (T[2] - T[0]), 0, int(t)});
                ++made;
            }
        const double w = area[t] / std::max(1, made);
        for (int q = 0; q < made; ++q) out[out.size() - 1 - size_t(q)].w = w;
    }
    return out;
}

struct Measured {
    P3 p, q;
    double d = 0, w = 0;
    int owner = -1;       // our face (ours to the reference: its own; the reference to ours: the one nearest)
    ObjectId obj = 0;
    int side = 0;         // card SCULPT-AI-D: +1 ours has too much there (it lies outside the reference), -1 too little, 0 on it
};

FitStats statsOf(std::vector<const Measured*> m, bool sided)
{
    FitStats s;
    if (m.empty()) return s;
    double W = 0, sum = 0;
    double wMore = 0, wLess = 0, sumMore = 0, sumLess = 0;
    for (const Measured* x : m) {
        W += x->w, sum += x->w * x->d;
        if (x->d > s.max || !s.maxAt.IsValid()) s.max = x->d, s.maxAt = x->p, s.nearest = x->q;
        if (x->side > 0) {
            wMore += x->w, sumMore += x->w * x->d;
            if (x->d > s.moreMax || !s.moreMaxAt.IsValid()) s.moreMax = x->d, s.moreMaxAt = x->p, s.moreNearest = x->q;
        } else if (x->side < 0) {
            wLess += x->w, sumLess += x->w * x->d;
            if (x->d > s.lessMax || !s.lessMaxAt.IsValid()) s.lessMax = x->d, s.lessMaxAt = x->p, s.lessNearest = x->q;
        }
    }
    if (sided && W > 0) {
        s.sided = true;
        s.signedMean = (sumMore - sumLess) / W;
        s.moreShare = wMore / W, s.lessShare = wLess / W;
        s.moreMean = wMore > 0 ? sumMore / wMore : 0;
        s.lessMean = wLess > 0 ? sumLess / wLess : 0;
    }
    std::sort(m.begin(), m.end(), [](const Measured* a, const Measured* b) { return a->d < b->d; });
    double acc = 0;
    s.p95 = m.back()->d;
    for (const Measured* x : m) {
        acc += x->w;
        if (acc >= 0.95 * W) {
            s.p95 = x->d;
            break;
        }
    }
    s.n = int(m.size());
    s.mean = W > 0 ? sum / W : 0;
    s.done = true;
    return s;
}

bool inRegion(const FitRegion& r, const Measured& m)
{
    if (r.box && !r.box->IsPointIn(m.p) && !r.box->IsPointIn(m.q)) return false;
    if (!r.faces.empty() && std::find(r.faces.begin(), r.faces.end(), m.owner) == r.faces.end()) return false;
    if (!r.ids.empty() && std::find(r.ids.begin(), r.ids.end(), m.obj) == r.ids.end()) return false;
    return true;
}

// Whether the triangles close up: their points taken as one where they lie within `tol`, every edge then between two
// triangles (a few in a thousand may not be: a scan's small holes are bridged by the winding number).
bool closesUp(const Soup& s, double tol)
{
    if (s.tris.empty() || !(tol > 0)) return false;
    struct Key {
        long long x, y, z;
        bool operator==(const Key& o) const { return x == o.x && y == o.y && z == o.z; }
    };
    struct KeyHash {
        size_t operator()(const Key& k) const
        {
            std::uint64_t h = std::uint64_t(k.x) * 0x9E3779B97F4A7C15ull;
            h ^= (std::uint64_t(k.y) + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2));
            h ^= (std::uint64_t(k.z) + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2));
            return size_t(h);
        }
    };
    std::unordered_map<Key, int, KeyHash> point;
    auto id = [&](const P3& p) {
        const Key k{std::llround(p.x / tol), std::llround(p.y / tol), std::llround(p.z / tol)};
        return point.emplace(k, int(point.size())).first->second;
    };
    std::unordered_map<std::uint64_t, int> edges;
    for (const auto& T : s.tris) {
        const int v[3] = {id(T[0]), id(T[1]), id(T[2])};
        if (v[0] == v[1] || v[1] == v[2] || v[0] == v[2]) continue;
        for (int k = 0; k < 3; ++k) {
            const std::uint64_t a = std::uint64_t(std::min(v[k], v[(k + 1) % 3])), b = std::uint64_t(std::max(v[k], v[(k + 1) % 3]));
            ++edges[(a << 32) | b];
        }
    }
    if (edges.empty()) return false;
    size_t open = 0;
    for (const auto& e : edges)
        if (e.second != 2) ++open;
    return double(open) <= 0.005 * double(edges.size());
}

struct Prepared {
    Soup ours, ref;
    std::shared_ptr<TriangleTree> oursTree, refTree;
    bool oursClosed = false, refClosed = false;  // card SCULPT-AI-D: the sides by the winding number where closed
    int axis = -1;
    double at = 0, side = 0, tol = 0;
    std::string why, half;
};

Prepared prepare(const Document& doc, const FitDeviationRequest& req)
{
    Prepared P;
    if (req.ours.empty() || req.reference.empty()) {
        P.why = "give the model (ids) and the reference (against)";
        return P;
    }
    P.ours = soupOf(doc, req.ours, std::max(500, req.samples));
    P.ref = soupOf(doc, req.reference, std::max(500, req.samples));
    if (P.ours.tris.empty() || P.ref.tris.empty()) {
        P.why = P.ours.tris.empty() ? "the model has no surface to measure" : "the reference has no surface to measure";
        return P;
    }
    P.oursTree = std::make_shared<TriangleTree>(P.ours.tris);
    P.refTree = std::make_shared<TriangleTree>(P.ref.tris);
    ON_BoundingBox ob = P.oursTree->box(), rb = P.refTree->box();
    P.tol = 1e-4 * rb.Diagonal().Length();
    P.oursClosed = closesUp(P.ours, 1e-7 * std::max(ob.Diagonal().Length(), 1e-9));
    P.refClosed = closesUp(P.ref, 1e-7 * std::max(rb.Diagonal().Length(), 1e-9));
    if (req.halfAxis >= 0 && req.halfAxis < 3) {
        P.axis = req.halfAxis, P.at = req.halfAt;
        P.side = req.halfSide != 0 ? double(req.halfSide) : (ob.Center()[P.axis] >= P.at ? 1.0 : -1.0);
        char b[64];
        std::snprintf(b, sizeof b, "%c %s %g", char('x' + P.axis), P.side > 0 ? ">=" : "<=", P.at);
        P.half = b;
    }
    return P;
}

bool keep(const Prepared& P, const P3& p) { return P.axis < 0 || (p[P.axis] - P.at) * P.side >= -P.tol; }

std::vector<Measured> measureWay(const Prepared& P, bool oursToRef, int n)
{
    const Soup& from = oursToRef ? P.ours : P.ref;
    const TriangleTree& to = oursToRef ? *P.refTree : *P.oursTree;
    std::vector<Measured> out;
    for (const Sample& s : spread(from, n)) {
        if (!keep(P, s.p)) continue;
        const auto q = to.nearest(s.p);
        if (q.triangle < 0) continue;
        Measured m;
        m.p = s.p, m.q = q.point, m.d = q.distance, m.w = s.w;
        if (oursToRef) m.owner = from.owner[size_t(s.tri)], m.obj = from.obj[size_t(s.tri)];
        else m.owner = P.ours.owner[size_t(q.triangle)], m.obj = P.ours.obj[size_t(q.triangle)];
        // Card SCULPT-AI-D: which side. The point is outside the other shape or inside it: by the winding number where
        // that shape closes up (either way round: inside is a winding beyond one half), else by the side its normal at
        // the nearest place points to. From ours, outside the reference is too much; from the reference, outside ours is
        // too little.
        if (m.d > P.tol) {
            bool outside;
            if (oursToRef ? P.refClosed : P.oursClosed) outside = std::abs(to.winding(s.p)) < 0.5;
            else outside = (s.p - q.point) * to.normal(q.triangle) > 0;
            m.side = oursToRef ? (outside ? 1 : -1) : (outside ? -1 : 1);
        }
        out.push_back(m);
    }
    return out;
}

FitWay wayOf(const std::vector<Measured>& ms, const std::vector<FitRegion>& regions, const std::string& sidesBy)
{
    FitWay w;
    w.sidesBy = sidesBy;
    std::vector<const Measured*> all;
    for (const auto& m : ms) all.push_back(&m);
    w.all = statsOf(all, !sidesBy.empty());
    for (const auto& r : regions) {
        std::vector<const Measured*> in;
        for (const auto& m : ms)
            if (inRegion(r, m)) in.push_back(&m);
        w.regions.push_back(statsOf(in, !sidesBy.empty()));
    }
    return w;
}

}  // namespace

FitDeviationResult measureFitDeviation(const Document& doc, const FitDeviationRequest& req)
{
    FitDeviationResult R;
    const Prepared P = prepare(doc, req);
    if (!P.why.empty()) {
        R.why = P.why;
        return R;
    }
    R.half = P.half;
    R.size = P.refTree->box().Diagonal().Length();
    const std::string w = req.way.empty() ? "both" : req.way;
    if (w == "to" || w == "both") R.to = wayOf(measureWay(P, true, req.samples), req.regions, P.refClosed ? "winding" : "normals");
    if (w == "from" || w == "both") R.from = wayOf(measureWay(P, false, req.samples), req.regions, P.oursClosed ? "winding" : "normals");
    return R;
}

VolumeDiffResult measureVolumeDiff(const Document& doc, const VolumeDiffRequest& req, const std::function<bool(double)>& progress)
{
    VolumeDiffResult R;
    if (req.ours.empty() || req.reference.empty()) {
        R.why = "give the model (ids) and the reference (against)";
        return R;
    }
    Soup ours = soupOf(doc, req.ours, 20000), ref = soupOf(doc, req.reference, 20000);
    if (ours.tris.empty() || ref.tris.empty()) {
        R.why = ours.tris.empty() ? "the model has no surface to measure" : "the reference has no surface to measure";
        return R;
    }
    ON_BoundingBox ob, rb;
    for (const auto& T : ours.tris)
        for (const P3& p : T) ob.Set(p, true);
    for (const auto& T : ref.tris)
        for (const P3& p : T) rb.Set(p, true);
    const bool oursClosed = closesUp(ours, 1e-7 * std::max(ob.Diagonal().Length(), 1e-9));
    const bool refClosed = closesUp(ref, 1e-7 * std::max(rb.Diagonal().Length(), 1e-9));
    if (!oursClosed) R.notes.push_back("the model is not one closed surface: its holes are bridged (inside is where it winds round more than half way), so its volume is an estimate");
    if (!refClosed) R.notes.push_back("the reference is not one closed surface: its holes are bridged (inside is where it winds round more than half way), so its volume is an estimate");
    ON_BoundingBox box = ob;
    box.Union(rb);
    const ON_3dVector size = box.Diagonal();
    const double longest = std::max({size.x, size.y, size.z});
    if (!(longest > 0)) {
        R.why = "the shapes have no size";
        return R;
    }
    double h = req.cell > 0 ? req.cell : longest / std::clamp(req.cells, 8, 400);
    // No more than about four million cells: larger cells then, and said.
    const double kMost = 4e6;
    auto countAt = [&](double step) { return (size.x / step + 2) * (size.y / step + 2) * (size.z / step + 2); };
    if (countAt(h) > kMost) {
        const double asked = h;
        while (countAt(h) > kMost) h *= 1.1;
        char b[160];
        std::snprintf(b, sizeof b, "cells of %.4g would be more than four million: cells of %.4g used", asked, h);
        R.notes.push_back(b);
    }
    R.cell = h;
    // Cell middles are the nodes of a grid moved half a step.
    ScalarGrid g;
    g.h = h;
    g.origin = box.Min() - ON_3dVector(h, h, h) + ON_3dVector(h / 2, h / 2, h / 2);
    g.nx = size_t(std::ceil(size.x / h)) + 2, g.ny = size_t(std::ceil(size.y / h)) + 2, g.nz = size_t(std::ceil(size.z / h)) + 2;
    R.cellsInGrid = g.count();
    const TriangleTree oursTree(ours.tris), refTree(ref.tris);  // inside either way round: solidInside takes the winding's size
    const std::vector<char> a = solidInside(oursTree, g, 0, progress ? [&](double f) { return progress(0.5 * f); } : std::function<bool(double)>());
    if (a.size() != g.count()) {
        R.why = "Cancelled.";
        return R;
    }
    const std::vector<char> b = solidInside(refTree, g, 0, progress ? [&](double f) { return progress(0.5 + 0.45 * f); } : std::function<bool(double)>());
    if (b.size() != g.count()) {
        R.why = "Cancelled.";
        return R;
    }
    const double cellVolume = h * h * h;
    size_t nOurs = 0, nRef = 0, nBoth = 0, nMore = 0, nLess = 0;
    std::vector<signed char> kind(g.count(), 0);  // +1 too much, -1 too little
    for (size_t i = 0; i < g.count(); ++i) {
        nOurs += a[i] ? 1 : 0, nRef += b[i] ? 1 : 0;
        if (a[i] && b[i]) ++nBoth;
        else if (a[i]) ++nMore, kind[i] = 1;
        else if (b[i]) ++nLess, kind[i] = -1;
    }
    R.ours = double(nOurs) * cellVolume, R.reference = double(nRef) * cellVolume, R.common = double(nBoth) * cellVolume;
    R.more = double(nMore) * cellVolume, R.less = double(nLess) * cellVolume;
    if (nOurs == 0 || nRef == 0) {
        R.why = std::string(nOurs == 0 ? "the model" : "the reference") + " encloses no volume at this cell size (an open surface, or thinner than a cell)";
        return R;
    }
    // The places: cells of one kind that touch (faces, edges or corners).
    struct Place {
        int kind = 0;
        std::vector<size_t> cells;
    };
    std::vector<Place> places;
    std::vector<char> seen(g.count(), 0);
    std::vector<size_t> stack;
    const long nx = long(g.nx), ny = long(g.ny), nz = long(g.nz);
    for (size_t s0 = 0; s0 < g.count(); ++s0) {
        if (!kind[s0] || seen[s0]) continue;
        Place pl;
        pl.kind = kind[s0];
        stack.assign(1, s0);
        seen[s0] = 1;
        while (!stack.empty()) {
            const size_t c = stack.back();
            stack.pop_back();
            pl.cells.push_back(c);
            const long ci = long(c % g.nx), cj = long((c / g.nx) % g.ny), ck = long(c / (g.nx * g.ny));
            for (long dk = -1; dk <= 1; ++dk)
                for (long dj = -1; dj <= 1; ++dj)
                    for (long di = -1; di <= 1; ++di) {
                        if (!di && !dj && !dk) continue;
                        const long i = ci + di, j = cj + dj, k = ck + dk;
                        if (i < 0 || j < 0 || k < 0 || i >= nx || j >= ny || k >= nz) continue;
                        const size_t n = g.at(size_t(i), size_t(j), size_t(k));
                        if (seen[n] || kind[n] != pl.kind) continue;
                        seen[n] = 1;
                        stack.push_back(n);
                    }
        }
        (pl.kind > 0 ? R.moreRegions : R.lessRegions) += 1;
        places.push_back(std::move(pl));
    }
    std::sort(places.begin(), places.end(), [](const Place& x, const Place& y) { return x.cells.size() > y.cells.size(); });
    for (size_t k = 0; k < places.size() && k < 8; ++k) {
        const Place& pl = places[k];
        VolumeDiffRegion r;
        r.more = pl.kind > 0;
        r.cells = int(pl.cells.size());
        r.volume = double(pl.cells.size()) * cellVolume;
        ON_BoundingBox bb;
        ON_3dVector sum = ON_3dVector::ZeroVector;
        for (size_t c : pl.cells) {
            const P3 p = g.node(c);
            bb.Set(p, true);
            sum += ON_3dVector(p);
        }
        r.centre = P3(sum / double(pl.cells.size()));
        r.size = bb.Diagonal() + ON_3dVector(h, h, h);
        // How thick: the cell furthest from the other shape's surface (too much: from the reference's; too little: from
        // ours), over at most 3000 of its cells evenly taken.
        const TriangleTree& other = r.more ? refTree : oursTree;
        const size_t stride = std::max<size_t>(1, pl.cells.size() / 3000);
        double deepest = -1;
        for (size_t q = 0; q < pl.cells.size(); q += stride) {
            const P3 p = g.node(pl.cells[q]);
            const double d = other.nearest(p).distance;
            if (d > deepest) deepest = d, r.deepestAt = p;
        }
        r.thick = std::max(0.0, deepest) + h / 2;
        R.regions.push_back(r);
    }
    if (progress) progress(1);
    return R;
}

std::vector<ObjectId> addDeviationMap(Document& doc, const FitDeviationRequest& req, double top, int bands, std::string* text)
{
    std::vector<ObjectId> made;
    const Prepared P = prepare(doc, req);
    if (!P.why.empty()) {
        if (text) *text = "no colour map: " + P.why;
        return made;
    }
    bands = std::clamp(bands, 2, 10);
    // Each of our triangles by the distance at its centre (and corners: the largest).
    std::vector<double> d(P.ours.tris.size(), 0);
    for (size_t t = 0; t < d.size(); ++t) {
        const auto& T = P.ours.tris[t];
        const P3 c = (T[0] + T[1] + T[2]) / 3.0;
        d[t] = P.refTree->nearest(c).distance;
    }
    if (!(top > 0)) {
        std::vector<double> s = d;
        std::sort(s.begin(), s.end());
        top = s.empty() ? 1 : s[size_t(0.95 * double(s.size() - 1))];
        top = std::max(top, 1e-4 * P.refTree->box().Diagonal().Length());  // a near-perfect fit: bands still readable
    }
    const int group = doc.newGroupId();
    std::string said;
    for (int b = 0; b < bands; ++b) {
        const double lo = top * b / bands, hi = b + 1 == bands ? 1e300 : top * (b + 1) / bands;
        ON_Mesh m;
        int faces = 0;
        for (size_t t = 0; t < d.size(); ++t) {
            if (d[t] < lo || d[t] >= hi) continue;
            const P3 c = (P.ours.tris[t][0] + P.ours.tris[t][1] + P.ours.tris[t][2]) / 3.0;
            if (!keep(P, c)) continue;
            const int v = m.m_V.Count();
            for (int k = 0; k < 3; ++k) m.SetVertex(v + k, P.ours.tris[t][size_t(k)]);
            m.SetTriangle(faces++, v, v + 1, v + 2);
        }
        if (!faces) continue;
        m.ComputeFaceNormals();
        m.ComputeVertexNormals();
        const ObjectId id = doc.add(m);
        if (!id) continue;
        // Green (near) through yellow to red (far).
        const double f = bands > 1 ? double(b) / (bands - 1) : 0;
        const int r = int(std::lround(f < 0.5 ? 60 + 2 * f * 180 : 240)), g = int(std::lround(f < 0.5 ? 190 : 190 - (f - 0.5) * 2 * 150));
        doc.setObjectColor(id, ON_Color(r, g, 50));
        doc.setObjectDisplayMode(id, "Rendered");
        char name[96];
        if (b + 1 == bands) std::snprintf(name, sizeof name, "deviation %.4g+", lo);
        else std::snprintf(name, sizeof name, "deviation %.4g-%.4g", lo, hi);
        doc.setObjectName(id, name);
        doc.setGroups(id, {GroupRef{group, "deviation map"}});
        made.push_back(id);
        said += std::string(said.empty() ? "" : "; ") + name + ": " + std::to_string(faces) + " triangles (id " + std::to_string(id) + ")";
    }
    if (text) *text = "colour map in " + std::to_string(made.size()) + " bands, green near to red far (group \"deviation map\"): " + said;
    return made;
}

}  // namespace dn

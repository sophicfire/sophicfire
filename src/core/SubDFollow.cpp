// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/SubDFollow.h"

#include <algorithm>
#include <array>

#include "core/SubDView.h"

namespace dn {

namespace {

std::vector<const ON_SubDVertex*> byId(const ON_SubD& s)
{
    std::vector<const ON_SubDVertex*> out;
    ON_SubDVertexIterator it(s);
    for (const ON_SubDVertex* v = it.FirstVertex(); v; v = it.NextVertex()) out.push_back(v);
    std::sort(out.begin(), out.end(), [](const ON_SubDVertex* a, const ON_SubDVertex* b) { return a->m_id < b->m_id; });
    return out;
}

// An index by component id.
struct Index {
    std::vector<int> at;
    explicit Index(const std::vector<const ON_SubDVertex*>& vs)
    {
        at.assign(vs.empty() ? 1 : size_t(vs.back()->m_id) + 1, -1);
        for (size_t k = 0; k < vs.size(); ++k) at[vs[k]->m_id] = int(k);
    }
    int operator[](const ON_SubDVertex* v) const { return v && v->m_id < at.size() ? at[v->m_id] : -1; }
};

// Weights gathered on a few points.
struct Sum {
    std::vector<std::pair<int, double>> terms;
    void add(int p, double w)
    {
        for (auto& [q, x] : terms)
            if (q == p) return void(x += w);
        terms.emplace_back(p, w);
    }
};

const ON_SubDEdge* edgeOf(const ON_SubDVertex* a, const ON_SubDVertex* b)
{
    for (unsigned i = 0; a && b && i < a->EdgeCount(); ++i)
        if (const ON_SubDEdge* e = a->Edge(i); e && e->OtherEndVertex(a) == b) return e;
    return nullptr;
}

bool creaseEnds(const ON_SubDVertex* v, const ON_SubDVertex*& a, const ON_SubDVertex*& b)
{
    a = b = nullptr;
    for (unsigned i = 0; i < v->EdgeCount(); ++i) {
        const ON_SubDEdge* e = v->Edge(i);
        if (!e || !e->IsCrease()) continue;
        if (!a) a = e->OtherEndVertex(v);
        else if (!b) b = e->OtherEndVertex(v);
        else return false;
    }
    return a && b;
}

// openNURBS's Catmull-Clark rules (ON_SubDFace, ON_SubDEdge, ON_SubDVertex::EvaluateCatmullClarkSubdivisionPoint) as
// weights; false for what they do not cover here.
bool faceRow(const ON_SubDFace* f, const Index& ix, Sum& s)
{
    const unsigned n = f->EdgeCount();
    if (n < 3) return false;
    for (unsigned i = 0; i < n; ++i) s.add(ix[f->Vertex(i)], 1.0 / n);
    return true;
}

bool edgeRow(const ON_SubDEdge* e, const Index& ix, Sum& s)
{
    const ON_SubDVertex* v[2] = {e->Vertex(0), e->Vertex(1)};
    if (!v[0] || !v[1] || e->IsSharp()) return false;
    if (e->IsCrease()) {
        s.add(ix[v[0]], 0.5), s.add(ix[v[1]], 0.5);
        return true;
    }
    if (e->FaceCount() != 2 || !e->Face(0) || !e->Face(1)) return false;
    double w[2] = {0.375, 0.375};
    const int tagged = !v[0]->IsSmooth() ? 0 : !v[1]->IsSmooth() ? 1 : -1;
    if (tagged >= 0 && e->m_sector_coefficient[tagged] != 0.5 && e->m_edge_tag != ON_SubDEdgeTag::SmoothX) {
        const double c = e->m_sector_coefficient[tagged];
        if (!v[1 - tagged]->IsSmooth() || !(c > 0 && c < 1)) return false;
        w[tagged] = 0.75 * c, w[1 - tagged] = 0.75 * (1 - c);
    }
    const double f0 = 4.0 * e->Face(0)->EdgeCount(), f1 = 4.0 * e->Face(1)->EdgeCount();
    const double x = 1 / f0 + 1 / f1 - 0.125;
    s.add(ix[v[0]], w[0] + x), s.add(ix[v[1]], w[1] + x);
    for (int k = 0; k < 2; ++k) {
        const ON_SubDFace* f = e->Face(unsigned(k));
        for (unsigned i = 0; i < f->EdgeCount(); ++i)
            if (const ON_SubDVertex* p = f->Vertex(i); p != v[0] && p != v[1]) s.add(ix[p], 1 / (k ? f1 : f0));
    }
    return true;
}

bool vertexRow(const ON_SubDVertex* v, const Index& ix, Sum& s)
{
    if (v->IsCorner()) {
        s.add(ix[v], 1);
        return true;
    }
    for (unsigned i = 0; i < v->EdgeCount(); ++i)
        if (!v->Edge(i) || v->Edge(i)->IsSharp()) return false;
    if (v->IsCrease()) {
        const ON_SubDVertex *a, *b;
        if (!creaseEnds(v, a, b)) return false;
        s.add(ix[v], 0.75), s.add(ix[a], 0.125), s.add(ix[b], 0.125);
        return true;
    }
    const unsigned n = v->EdgeCount();
    if (n < 2 || v->FaceCount() != n) return false;
    // (Q + 2 R + (n - 3) P) / n: Q the mean of the faces' middles, R of the edges'.
    s.add(ix[v], (double(n) - 3) / n + 1.0 / n);
    for (unsigned i = 0; i < n; ++i) s.add(ix[v->Edge(i)->OtherEndVertex(v)], 1.0 / (double(n) * n));
    for (unsigned i = 0; i < n; ++i) {
        const ON_SubDFace* f = v->Face(i);
        if (!f) return false;
        const double w = 1.0 / (double(n) * n * f->EdgeCount());
        for (unsigned k = 0; k < f->EdgeCount(); ++k) s.add(ix[f->Vertex(k)], w);
    }
    return true;
}

// The end of a crease (a dart): the net round it subdivided again and again, until its middle point stands still.
bool dartRow(const ON_SubDVertex* v, const Index& ix, Sum& s)
{
    const unsigned n = v->EdgeCount();
    if (n < 2 || v->FaceCount() != n) return false;
    // The ring: v, the other ends of its edges, the far corners of its faces; each as places in `ring`.
    std::vector<int> ring{ix[v]};
    for (unsigned i = 0; i < n; ++i) ring.push_back(ix[v->Edge(i)->OtherEndVertex(v)]);
    const size_t R = 2 * n + 1;
    std::vector<double> M(R * R, 0.0);
    std::vector<std::array<int, 2>> sides(n);  // each face's two edges round v
    for (unsigned i = 0; i < n; ++i) {
        const ON_SubDFace* f = v->Face(i);
        if (!f || f->EdgeCount() != 4) return false;
        int k = 0;
        for (unsigned j = 0; j < n; ++j)
            if (const ON_SubDEdge* e = v->Edge(j); e->Face(0) == f || e->Face(1) == f) {
                if (k == 2) return false;
                sides[i][size_t(k++)] = int(j);
            }
        if (k != 2) return false;
        for (unsigned c = 0; c < 4; ++c)
            if (f->Vertex(c) == v) ring.push_back(ix[f->Vertex((c + 2) % 4)]);
    }
    if (ring.size() != R) return false;
    auto at = [&](size_t row, size_t col) -> double& { return M[row * R + col]; };
    at(0, 0) = 1 - 1.75 / n;
    for (unsigned i = 0; i < n; ++i) at(0, 1 + i) = 1.5 / (double(n) * n), at(0, 1 + n + i) = 0.25 / (double(n) * n);
    for (unsigned i = 0; i < n; ++i) {
        const ON_SubDEdge* e = v->Edge(i);
        if (e->IsCrease()) {
            at(1 + i, 0) = at(1 + i, 1 + i) = 0.5;
            continue;
        }
        const double c = e->m_edge_tag == ON_SubDEdgeTag::SmoothX ? 0.5 : e->m_sector_coefficient[e->Vertex(0) == v ? 0 : 1];
        if (!(c > 0 && c < 1)) return false;
        at(1 + i, 0) = 0.75 * c, at(1 + i, 1 + i) = 0.75 * (1 - c);
        for (unsigned f = 0; f < n; ++f)
            for (int k = 0; k < 2; ++k)
                if (sides[f][size_t(k)] == int(i)) at(1 + i, 1 + size_t(sides[f][size_t(1 - k)])) += 1.0 / 16, at(1 + i, 1 + n + f) += 1.0 / 16;
    }
    for (unsigned f = 0; f < n; ++f) {
        at(1 + n + f, 0) = at(1 + n + f, 1 + n + f) = 0.25;
        for (int j : sides[f]) at(1 + n + f, 1 + size_t(j)) += 0.25;
    }
    // Squared again and again: 2^k steps at once.
    for (int step = 0; step < 8; ++step) {
        std::vector<double> next(R * R, 0.0);
        for (size_t i = 0; i < R; ++i)
            for (size_t k = 0; k < R; ++k)
                for (size_t j = 0; j < R; ++j) next[i * R + j] += M[i * R + k] * M[k * R + j];
        M = std::move(next);
    }
    for (size_t j = 0; j < R; ++j) s.add(ring[j], M[j]);
    return true;
}

// A vertex's point on the smooth surface, all faces round it quads.
bool surfaceRow(const ON_SubDVertex* v, const Index& ix, Sum& s)
{
    if (v->IsCorner()) {
        s.add(ix[v], 1);
        return true;
    }
    if (v->IsCrease()) {
        const ON_SubDVertex *a, *b;
        if (!creaseEnds(v, a, b)) return false;
        s.add(ix[v], 4.0 / 6), s.add(ix[a], 1.0 / 6), s.add(ix[b], 1.0 / 6);
        return true;
    }
    if (v->IsDart()) return dartRow(v, ix, s);
    const unsigned n = v->EdgeCount();
    if (n < 2 || v->FaceCount() != n) return false;
    const double d = 1.0 / (double(n) * (n + 5));
    // Beside the end of a crease the edge there has weights of its own: the rule holds from the next net on, whose points
    // round this one are written over these.
    bool own = false;
    for (unsigned i = 0; i < n; ++i) {
        const ON_SubDEdge* e = v->Edge(i);
        if (!e || !v->Face(i)) return false;
        const ON_SubDVertex* w = e->OtherEndVertex(v);
        own = own || (!w->IsSmooth() && e->m_edge_tag != ON_SubDEdgeTag::SmoothX && e->m_sector_coefficient[e->Vertex(0) == w ? 0 : 1] != 0.5);
    }
    if (own) {
        auto with = [&](double w, auto rule, const auto* part) {
            Sum one;
            if (!rule(part, ix, one)) return false;
            for (const auto& [p, x] : one.terms) s.add(p, w * x);
            return true;
        };
        if (!with(double(n) * n * d, vertexRow, v)) return false;
        for (unsigned i = 0; i < n; ++i)
            if (!with(4 * d, edgeRow, v->Edge(i)) || !with(d, faceRow, v->Face(i))) return false;
        return true;
    }
    s.add(ix[v], double(n) * n * d);
    for (unsigned i = 0; i < n; ++i) s.add(ix[v->Edge(i)->OtherEndVertex(v)], 4 * d);
    for (unsigned i = 0; i < n; ++i) {
        const ON_SubDFace* f = v->Face(i);
        if (!f || f->EdgeCount() != 4) return false;
        for (unsigned k = 0; k < 4; ++k)
            if (f->Vertex(k) == v) s.add(ix[f->Vertex((k + 2) % 4)], d);
    }
    return true;
}

}  // namespace

void SubDFollower::Rows::turnRound(int points)
{
    useStart.assign(size_t(points) + 1, 0);
    for (int p : from) ++useStart[size_t(p) + 1];
    for (int p = 0; p < points; ++p) useStart[size_t(p) + 1] += useStart[size_t(p)];
    use.resize(from.size());
    std::vector<int> next(useStart.begin(), useStart.end() - 1);
    for (int r = 0; r < count(); ++r)
        for (int k = start[size_t(r)]; k < start[size_t(r) + 1]; ++k) use[size_t(next[size_t(from[size_t(k)])]++)] = r;
}

ON_3dPoint SubDFollower::Rows::sum(int row, const std::vector<ON_3dPoint>& before) const
{
    double x = 0, y = 0, z = 0;
    for (int k = start[size_t(row)]; k < start[size_t(row) + 1]; ++k) {
        const ON_3dPoint& p = before[size_t(from[size_t(k)])];
        const double w = weight[size_t(k)];
        x += w * p.x, y += w * p.y, z += w * p.z;
    }
    return ON_3dPoint(x, y, z);
}

std::unique_ptr<SubDFollower> SubDFollower::make(const ON_SubD& src)
{
    if (!subdDrawnSmooth(src)) return nullptr;
    const int levels = subdDisplayLevels(src);
    if (levels < 1) return nullptr;
    std::unique_ptr<SubDFollower> out(new SubDFollower);
    out->m_generation = subdViewGeneration();
    ON_SubD s(src);
    std::vector<const ON_SubDVertex*> now = byId(s);
    const std::vector<const ON_SubDVertex*> first = now;
    std::vector<std::pair<const ON_SubDVertex*, const ON_SubDVertex*>> edges0;
    {
        ON_SubDEdgeIterator it(s);
        for (const ON_SubDEdge* e = it.FirstEdge(); e; e = it.NextEdge()) {
            edges0.push_back({e->Vertex(0), e->Vertex(1)});
            out->m_shown.wireOwner.push_back(e->m_id);
        }
    }
    out->m_points.emplace_back();
    for (const ON_SubDVertex* v : now) out->m_points[0].push_back(v->ControlNetPoint());
    auto put = [](Rows& r, const Sum& sum) {
        for (const auto& [p, w] : sum.terms) {
            if (p < 0) return false;
            r.add(p, w);
        }
        r.end();
        return true;
    };
    for (int l = 0; l < levels; ++l) {
        const Index ix(now);
        std::vector<const ON_SubDEdge*> edges;
        std::vector<const ON_SubDFace*> faces;
        ON_SubDEdgeIterator eit(s);
        for (const ON_SubDEdge* e = eit.FirstEdge(); e; e = eit.NextEdge()) edges.push_back(e);
        ON_SubDFaceIterator fit(s);
        for (const ON_SubDFace* f = fit.FirstFace(); f; f = fit.NextFace()) faces.push_back(f);
        if (!s.GlobalSubdivide(1u)) return nullptr;
        const auto next = byId(s);
        const Index nx(next);
        std::vector<Sum> sums(next.size());
        std::vector<char> given(next.size(), 0);
        auto row = [&](const ON_SubDVertex* made) -> Sum* {
            const int k = nx[made];
            if (k < 0 || given[size_t(k)]) return nullptr;
            given[size_t(k)] = 1;
            return &sums[size_t(k)];
        };
        for (const ON_SubDVertex* v : now)
            if (Sum* r = row(v->m_subd_point1); !r || !vertexRow(v, ix, *r)) return nullptr;
        for (const ON_SubDEdge* e : edges)
            if (Sum* r = row(e->m_subd_point1); !r || !edgeRow(e, ix, *r)) return nullptr;
        for (const ON_SubDFace* f : faces)
            if (Sum* r = row(f->m_subd_point1); !r || !faceRow(f, ix, *r)) return nullptr;
        Rows rows;
        for (size_t k = 0; k < next.size(); ++k)
            if (!given[k] || !put(rows, sums[k])) return nullptr;
        rows.turnRound(int(now.size()));
        std::vector<ON_3dPoint> pts(next.size());
        for (size_t k = 0; k < next.size(); ++k) pts[k] = rows.sum(int(k), out->m_points.back());
        out->m_rows.push_back(std::move(rows));
        out->m_points.push_back(std::move(pts));
        now = next;
    }
    // The points on the smooth surface, held against openNURBS's own.
    const Index ix(now);
    ON_BoundingBox box;
    for (const ON_3dPoint& p : out->m_points[0]) box.Set(p, 1);
    const double tol = 1e-7 * (1e-9 + box.Diagonal().Length());
    {
        Rows rows;
        for (const ON_SubDVertex* v : now) {
            Sum sum;
            if (!surfaceRow(v, ix, sum) || !put(rows, sum)) return nullptr;
        }
        rows.turnRound(int(now.size()));
        out->m_surface.resize(now.size());
        for (size_t k = 0; k < now.size(); ++k) {
            out->m_surface[k] = rows.sum(int(k), out->m_points.back());
            if (!(out->m_surface[k].DistanceTo(now[k]->SurfacePoint()) <= tol)) return nullptr;
        }
        out->m_rows.push_back(std::move(rows));
    }
    // The mesh: a vertex once per side of its creases, in the faces' order (as SubD.cpp's smoothDisplay).
    ON_Mesh& m = out->m_shown.mesh;
    DisplayMesh& d = out->m_display;
    std::vector<std::vector<std::pair<const ON_SubDFace*, int>>> sides(now.size());  // creased ones: each face's copy
    std::vector<int> plain(now.size(), -1);
    std::vector<int> pointOf;
    auto newVertex = [&](int p) {
        pointOf.push_back(p);
        d.vertices.push_back(out->m_surface[size_t(p)]);
        return int(pointOf.size()) - 1;
    };
    auto vertexFor = [&](const ON_SubDVertex* v, const ON_SubDFace* f) {
        const int p = ix[v];
        if (v->IsSmooth() || v->IsDart()) return plain[size_t(p)] >= 0 ? plain[size_t(p)] : plain[size_t(p)] = newVertex(p);
        auto& list = sides[size_t(p)];
        for (const auto& [face, k] : list)
            if (face == f) return k;
        // This side: every face reached from this one over edges that are not creases.
        const int k = newVertex(p);
        std::vector<const ON_SubDFace*> todo{f};
        list.push_back({f, k});
        while (!todo.empty()) {
            const ON_SubDFace* a = todo.back();
            todo.pop_back();
            for (unsigned i = 0; i < v->EdgeCount(); ++i) {
                const ON_SubDEdge* e = v->Edge(i);
                if (!e || e->IsCrease() || e->FaceCount() != 2 || (e->Face(0) != a && e->Face(1) != a)) continue;
                const ON_SubDFace* b = e->Face(0) == a ? e->Face(1) : e->Face(0);
                if (std::any_of(list.begin(), list.end(), [b](const auto& x) { return x.first == b; })) continue;
                list.push_back({b, k});
                todo.push_back(b);
            }
        }
        return k;
    };
    ON_SubDFaceIterator fit(s);
    for (const ON_SubDFace* f = fit.FirstFace(); f; f = fit.NextFace()) {
        if (f->EdgeCount() != 4) return nullptr;
        std::array<int, 4> q;
        for (unsigned i = 0; i < 4; ++i) q[i] = vertexFor(f->Vertex(i), f);
        d.faces.push_back(q);
        out->m_shown.faceOwner.push_back(f->m_level_zero_face_id);
    }
    const size_t nv = pointOf.size(), nf = d.faces.size();
    auto listed = [](const std::vector<int>& key, size_t keys, std::vector<int>& start, std::vector<int>& items) {
        start.assign(keys + 1, 0);
        for (int k : key) ++start[size_t(k) + 1];
        for (size_t k = 0; k < keys; ++k) start[k + 1] += start[k];
        items.resize(key.size());
        std::vector<int> next(start.begin(), start.end() - 1);
        for (size_t i = 0; i < key.size(); ++i) items[size_t(next[size_t(key[i])]++)] = int(i);
    };
    listed(pointOf, now.size(), out->m_copyStart, out->m_copies);
    std::vector<int> corner;
    corner.reserve(4 * nf);
    for (const auto& q : d.faces) corner.insert(corner.end(), q.begin(), q.end());
    listed(corner, nv, out->m_faceStart, out->m_faceOf);
    for (int& c : out->m_faceOf) c /= 4;
    out->m_faceDir.resize(nf);
    for (size_t f = 0; f < nf; ++f) {
        const auto& q = d.faces[f];
        out->m_faceDir[f] = ON_CrossProduct(d.vertices[size_t(q[2])] - d.vertices[size_t(q[0])], d.vertices[size_t(q[3])] - d.vertices[size_t(q[1])]);
    }
    d.normals.assign(nv, ON_3dVector::ZAxis);
    m.m_V.SetCapacity(int(nv)), m.m_V.SetCount(int(nv));
    m.m_N.SetCapacity(int(nv)), m.m_N.SetCount(int(nv));
    m.m_F.SetCapacity(int(nf)), m.m_F.SetCount(int(nf));
    for (size_t v = 0; v < nv; ++v) m.m_V[int(v)] = ON_3fPoint(d.vertices[v]);
    for (size_t f = 0; f < nf; ++f)
        for (int i = 0; i < 4; ++i) m.m_F[int(f)].vi[i] = d.faces[f][size_t(i)];
    for (size_t v = 0; v < nv; ++v) out->setNormal(int(v));
    m.ComputeFaceNormals();
    // The lines under the control net's edges, and the control vertices' own points.
    std::vector<int> wirePoint;
    for (const auto& [a, b] : edges0) {
        std::vector<const ON_SubDVertex*> chain{a, b};
        for (int l = 0; l < levels; ++l) {
            std::vector<const ON_SubDVertex*> next;
            for (size_t i = 0; i + 1 < chain.size(); ++i) {
                const ON_SubDEdge* e = edgeOf(chain[i], chain[i + 1]);
                if (!e) return nullptr;
                next.push_back(chain[i]->m_subd_point1);
                next.push_back(e->m_subd_point1);
            }
            next.push_back(chain.back()->m_subd_point1);
            chain = std::move(next);
        }
        std::vector<ON_3dPoint> pts;
        for (const ON_SubDVertex* v : chain) {
            const int p = ix[v];
            if (p < 0) return nullptr;
            out->m_wireAt.push_back({int(out->m_shown.wire.size()), int(pts.size())});
            wirePoint.push_back(p);
            pts.push_back(out->m_surface[size_t(p)]);
        }
        out->m_shown.wire.push_back(std::move(pts));
    }
    std::vector<int> order;
    listed(wirePoint, now.size(), out->m_wireStart, order);
    std::vector<std::pair<int, int>> sorted(order.size());
    for (size_t i = 0; i < order.size(); ++i) sorted[i] = out->m_wireAt[size_t(order[i])];
    out->m_wireAt = std::move(sorted);
    out->m_shownVertex.assign(now.size(), -1);
    for (const ON_SubDVertex* v : first) {
        const ON_SubDVertex* at = v;
        for (int l = 0; l < levels && at; ++l) at = at->m_subd_point1;
        const int p = ix[at];
        if (p < 0) return nullptr;
        out->m_shownVertex[size_t(p)] = int(out->m_shown.vertices.size());
        out->m_shown.vertices.push_back({v->m_id, out->m_surface[size_t(p)]});
    }
    return out;
}

bool SubDFollower::valid() const { return m_generation == subdViewGeneration(); }

void SubDFollower::setNormal(int v)
{
    ON_3dVector n(0, 0, 0);
    for (int k = m_faceStart[size_t(v)]; k < m_faceStart[size_t(v) + 1]; ++k) n += m_faceDir[size_t(m_faceOf[size_t(k)])];
    if (!n.Unitize()) return;
    m_display.normals[size_t(v)] = n;
    m_shown.mesh.m_N[v] = ON_3fVector(n);
}

void SubDFollower::carry(const Rows& rows, const std::vector<int>& changed, const std::vector<ON_3dPoint>& before, std::vector<ON_3dPoint>& after,
                         std::vector<int>& changedAfter)
{
    if (m_stamp.size() < after.size()) m_stamp.resize(after.size(), 0);
    ++m_now;
    for (int p : changed)
        for (int k = rows.useStart[size_t(p)]; k < rows.useStart[size_t(p) + 1]; ++k) {
            const int r = rows.use[size_t(k)];
            if (m_stamp[size_t(r)] == m_now) continue;
            m_stamp[size_t(r)] = m_now;
            after[size_t(r)] = rows.sum(r, before);
            changedAfter.push_back(r);
        }
}

bool SubDFollower::moveTo(const std::vector<ON_3dPoint>& control)
{
    if (control.size() != m_points[0].size()) return false;
    std::vector<int> changed;
    for (size_t k = 0; k < control.size(); ++k)
        if (m_points[0][k] != control[k]) m_points[0][k] = control[k], changed.push_back(int(k));
    if (changed.empty()) return true;
    for (size_t l = 0; l < m_rows.size(); ++l) {
        std::vector<int> next;
        carry(m_rows[l], changed, m_points[l], l + 1 < m_rows.size() ? m_points[l + 1] : m_surface, next);
        changed = std::move(next);
    }
    // The mesh's vertices there, the faces round them, and the normals of those faces' corners.
    std::vector<int> faces, corners;
    ON_Mesh& m = m_shown.mesh;
    for (int p : changed) {
        const ON_3dPoint& at = m_surface[size_t(p)];
        for (int k = m_copyStart[size_t(p)]; k < m_copyStart[size_t(p) + 1]; ++k) {
            const int v = m_copies[size_t(k)];
            m_display.vertices[size_t(v)] = at;
            m.m_V[v] = ON_3fPoint(at);
        }
        for (int k = m_wireStart[size_t(p)]; k < m_wireStart[size_t(p) + 1]; ++k)
            m_shown.wire[size_t(m_wireAt[size_t(k)].first)][size_t(m_wireAt[size_t(k)].second)] = at;
        if (const int v = m_shownVertex[size_t(p)]; v >= 0) m_shown.vertices[size_t(v)].second = at;
    }
    m_stamp.resize(std::max({m_stamp.size(), m_faceDir.size(), m_display.vertices.size()}), 0);
    ++m_now;
    for (int p : changed)
        for (int k = m_copyStart[size_t(p)]; k < m_copyStart[size_t(p) + 1]; ++k) {
            const int v = m_copies[size_t(k)];
            for (int j = m_faceStart[size_t(v)]; j < m_faceStart[size_t(v) + 1]; ++j) {
                const int f = m_faceOf[size_t(j)];
                if (m_stamp[size_t(f)] == m_now) continue;
                m_stamp[size_t(f)] = m_now;
                faces.push_back(f);
                const auto& q = m_display.faces[size_t(f)];
                const auto& P = m_display.vertices;
                m_faceDir[size_t(f)] = ON_CrossProduct(P[size_t(q[2])] - P[size_t(q[0])], P[size_t(q[3])] - P[size_t(q[1])]);
                ON_3dVector n = m_faceDir[size_t(f)];
                if (n.Unitize() && f < m.m_FN.Count()) m.m_FN[f] = ON_3fVector(n);
            }
        }
    ++m_now;
    for (int f : faces)
        for (int v : m_display.faces[size_t(f)])
            if (m_stamp[size_t(v)] != m_now) m_stamp[size_t(v)] = m_now, setNormal(v);
    m.InvalidateBoundingBoxes();
    return true;
}

}  // namespace dn

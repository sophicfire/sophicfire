// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ShowEdges.h"

#include <algorithm>
#include <set>

#include <algorithm>
#include <functional>

#include "core/CurveMath.h"

namespace dn {

namespace {

double lengthOf(const ON_Curve& c) { return arcLength(c, c.Domain().Min(), c.Domain().Max()); }

// Edges touching end to end (within tol) in one group each, longest group first.
std::vector<EdgeGroup> grouped(const std::vector<std::shared_ptr<const ON_Curve>>& edges, double tol)
{
    const size_t n = edges.size();
    std::vector<size_t> parent(n);
    for (size_t i = 0; i < n; ++i) parent[i] = i;
    std::function<size_t(size_t)> root = [&](size_t i) { return parent[i] == i ? i : parent[i] = root(parent[i]); };
    for (size_t i = 0; i < n; ++i)
        for (size_t j = i + 1; j < n; ++j) {
            const ON_3dPoint a[2] = {edges[i]->PointAtStart(), edges[i]->PointAtEnd()};
            const ON_3dPoint b[2] = {edges[j]->PointAtStart(), edges[j]->PointAtEnd()};
            bool touch = false;
            for (const auto& p : a)
                for (const auto& q : b) touch = touch || p.DistanceTo(q) <= tol;
            if (touch) parent[root(i)] = root(j);
        }
    std::vector<EdgeGroup> out;
    std::vector<int> index(n, -1);
    for (size_t i = 0; i < n; ++i) {
        const size_t r = root(i);
        if (index[r] < 0) index[r] = int(out.size()), out.emplace_back();
        EdgeGroup& g = out[size_t(index[r])];
        g.curves.push_back(edges[i]);
        g.length += lengthOf(*edges[i]);
        ON_BoundingBox bb;
        edges[i]->GetBoundingBox(bb);
        g.box.Union(bb);
    }
    std::sort(out.begin(), out.end(), [](const EdgeGroup& a, const EdgeGroup& b) { return a.length > b.length; });
    return out;
}

}  // namespace

EdgeReport findEdges(const std::vector<const ON_Geometry*>& objects, double tol)
{
    EdgeReport r;
    for (const ON_Geometry* g : objects) {
        bool naked = false;
        if (const auto* b = ON_Brep::Cast(g)) {
            for (int ei = 0; ei < b->m_E.Count(); ++ei) {
                const ON_BrepEdge& e = b->m_E[ei];
                std::shared_ptr<const ON_Curve> c(e.DuplicateCurve());
                if (!c) continue;
                const int faces = e.m_ti.Count();
                if (faces == 1) {
                    r.naked.push_back(c);
                    r.nakedEnds.push_back(c->PointAtStart());
                    r.nakedEnds.push_back(c->PointAtEnd());
                    r.nakedLength += lengthOf(*c);
                    naked = true;
                } else if (faces > 2) r.nonManifold.push_back(c);
                else r.other.push_back(c);
            }
        } else if (const auto* m = ON_Mesh::Cast(g)) {
            const ON_MeshTopology& top = m->Topology();
            for (int ei = 0; ei < top.m_tope.Count(); ++ei) {
                const ON_MeshTopologyEdge& e = top.m_tope[ei];
                const ON_3dPoint a(top.m_topv[e.m_topvi[0]].m_vi ? m->m_V[top.m_topv[e.m_topvi[0]].m_vi[0]] : ON_3fPoint());
                const ON_3dPoint z(top.m_topv[e.m_topvi[1]].m_vi ? m->m_V[top.m_topv[e.m_topvi[1]].m_vi[0]] : ON_3fPoint());
                auto c = std::make_shared<ON_LineCurve>(a, z);
                if (e.m_topf_count == 1) {
                    r.naked.push_back(c);
                    r.nakedEnds.push_back(a);
                    r.nakedEnds.push_back(z);
                    r.nakedLength += a.DistanceTo(z);
                    naked = true;
                } else if (e.m_topf_count > 2) r.nonManifold.push_back(c);
                else r.other.push_back(c);
            }
        }
        if (naked) ++r.objectsWithNaked;
    }
    r.nakedGroups = grouped(r.naked, tol);
    r.nonManifoldGroups = grouped(r.nonManifold, tol);
    return r;
}

CurveEndReport findCurveEnds(const std::vector<const ON_Curve*>& curves, double tol, double nearLimit)
{
    CurveEndReport r;
    std::vector<int> owner;
    for (size_t i = 0; i < curves.size(); ++i) {
        if (!curves[i] || curves[i]->IsClosed()) continue;
        r.ends.push_back(curves[i]->PointAtStart());
        r.ends.push_back(curves[i]->PointAtEnd());
        owner.push_back(int(i)), owner.push_back(int(i));
    }
    std::set<std::pair<size_t, size_t>> seen;
    for (size_t i = 0; i < r.ends.size(); ++i) {
        size_t best = i;
        double d = ON_DBL_MAX;
        for (size_t j = 0; j < r.ends.size(); ++j) {
            if (j == i) continue;
            const double dj = r.ends[i].DistanceTo(r.ends[j]);
            // A curve's own other end: only when it nearly closes (the gap small beside the curve).
            if (owner[j] == owner[i] && dj > 0.05 * curves[size_t(owner[i])]->BoundingBox().Diagonal().Length()) continue;
            if (dj < d) d = dj, best = j;
        }
        if (best == i || d <= tol || d >= nearLimit) continue;
        const auto key = std::minmax(i, best);
        if (!seen.insert(key).second) continue;
        r.gaps.push_back({r.ends[i], r.ends[best], d});
    }
    std::sort(r.gaps.begin(), r.gaps.end(), [](const auto& a, const auto& b) { return a.distance < b.distance; });
    return r;
}

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/Smooth.h"

#include <algorithm>

#include "core/ControlPoints.h"

namespace dn {

namespace {

void link(std::vector<std::vector<int>>& nb, int a, int b)
{
    if (a == b || a < 0 || b < 0) return;
    auto add = [](std::vector<int>& v, int x) {
        if (std::find(v.begin(), v.end(), x) == v.end()) v.push_back(x);
    };
    add(nb[size_t(a)], b);
    add(nb[size_t(b)], a);
}

}  // namespace

bool pointNet(const ON_Geometry& g, PointNet& net)
{
    net = {};
    if (const auto* m = ON_Mesh::Cast(&g)) {
        const ON_MeshTopology& top = m->Topology();
        net.points = controlPoints(g);
        const size_t n = net.points.size();
        net.neighbours.assign(n, {});
        net.boundary.assign(n, 0);
        for (int e = 0; e < top.m_tope.Count(); ++e) {
            const ON_MeshTopologyEdge& E = top.m_tope[e];
            link(net.neighbours, E.m_topvi[0], E.m_topvi[1]);
            if (E.m_topf_count != 2)
                for (int k = 0; k < 2; ++k)
                    if (E.m_topvi[k] >= 0 && size_t(E.m_topvi[k]) < n) net.boundary[size_t(E.m_topvi[k])] = 1;
        }
        return n > 0;
    }
    if (const auto* c = ON_Curve::Cast(&g)) {
        net.points = controlPoints(g);
        const int n = int(net.points.size());
        if (n < 2) return false;
        net.neighbours.assign(size_t(n), {});
        net.boundary.assign(size_t(n), 0);
        const bool closed = c->IsClosed() && n > 2;
        for (int i = 0; i + 1 < n; ++i) link(net.neighbours, i, i + 1);
        if (closed) link(net.neighbours, n - 1, 0);
        else net.boundary.front() = net.boundary.back() = 1;
        return true;
    }
    int nu = 0, nv = 0;
    std::vector<int> index;
    if (const auto* b = ON_Brep::Cast(&g); b && b->m_F.Count() == 1 && controlPointGrid(g, nu, nv, index)) {
        net.points = controlPoints(g);
        const size_t n = net.points.size();
        net.neighbours.assign(n, {});
        net.boundary.assign(n, 0);
        const ON_Surface* s = b->m_F[0].SurfaceOf();
        const bool closedU = s && s->IsClosed(0), closedV = s && s->IsClosed(1);
        auto at = [&](int i, int j) { return index[size_t(i + j * nu)]; };
        // Neighbours in the grid; the two sides of a seam are one point, so it gets the neighbours of both.
        for (int j = 0; j < nv; ++j)
            for (int i = 0; i < nu; ++i) {
                if (i + 1 < nu) link(net.neighbours, at(i, j), at(i + 1, j));
                if (j + 1 < nv) link(net.neighbours, at(i, j), at(i, j + 1));
                const bool edgeU = !closedU && (i == 0 || i == nu - 1), edgeV = !closedV && (j == 0 || j == nv - 1);
                if ((edgeU || edgeV) && at(i, j) >= 0 && size_t(at(i, j)) < n) net.boundary[size_t(at(i, j))] = 1;
            }
        return n > 0;
    }
    return false;
}

std::vector<ON_3dPoint> smoothPoints(const PointNet& net, const std::vector<int>& which, const SmoothSettings& s, const ON_Plane& frame)
{
    std::vector<ON_3dPoint> pts = net.points;
    std::vector<int> moving = which;
    if (moving.empty())
        for (int i = 0; i < int(pts.size()); ++i) moving.push_back(i);
    const ON_3dVector ax[3] = {s.cplane ? frame.xaxis : ON_3dVector::XAxis, s.cplane ? frame.yaxis : ON_3dVector::YAxis,
                               s.cplane ? frame.zaxis : ON_3dVector::ZAxis};
    const bool on[3] = {s.x, s.y, s.z};
    for (int step = 0; step < s.steps; ++step) {
        std::vector<ON_3dPoint> next = pts;
        for (int i : moving) {
            if (i < 0 || size_t(i) >= pts.size()) continue;
            if (s.fixBoundaries && net.boundary[size_t(i)]) continue;
            const auto& nb = net.neighbours[size_t(i)];
            if (nb.empty()) continue;
            ON_3dVector avg = ON_3dVector::ZeroVector;
            for (int j : nb) avg += ON_3dVector(pts[size_t(j)]);
            avg /= double(nb.size());
            const ON_3dVector d = s.factor * (ON_3dPoint(avg) - pts[size_t(i)]);
            ON_3dVector kept = ON_3dVector::ZeroVector;
            for (int k = 0; k < 3; ++k)
                if (on[k]) kept += (d * ax[k]) * ax[k];
            next[size_t(i)] = pts[size_t(i)] + kept;
        }
        pts = std::move(next);
    }
    return pts;
}

std::unique_ptr<ON_Geometry> smoothed(const ON_Geometry& g, const std::vector<int>& which, const SmoothSettings& s,
                                      const ON_Plane& frame, double tol)
{
    PointNet net;
    if (!pointNet(g, net)) return nullptr;
    return withControlPoints(g, smoothPoints(net, which, s, frame), tol);
}

double softMoveWeight(double distance, double radius)
{
    if (!(radius > 0) || distance >= radius) return 0;
    const double t = distance / radius;
    const double u = 1 - t * t;
    return u * u;
}

std::unique_ptr<ON_Geometry> softMoved(const ON_Geometry& g, const std::vector<int>& which, const ON_3dPoint& base,
                                       const ON_3dVector& move, double radius, double tol, int* moved)
{
    std::vector<ON_3dPoint> pts = controlPoints(g);
    std::vector<int> idx = which;
    if (idx.empty())
        for (int i = 0; i < int(pts.size()); ++i) idx.push_back(i);
    int count = 0;
    for (int i : idx) {
        if (i < 0 || size_t(i) >= pts.size()) continue;
        const double w = softMoveWeight(pts[size_t(i)].DistanceTo(base), radius);
        if (w <= 0) continue;
        pts[size_t(i)] += w * move;
        ++count;
    }
    if (moved) *moved = count;
    if (!count) return nullptr;
    return withControlPoints(g, pts, tol);
}

}  // namespace dn

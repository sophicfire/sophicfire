// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/SubDFieldSplit.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace dn {

namespace {

void fail(std::string* why, const std::string& w)
{
    if (why) *why = w;
}

int sgn(double v) { return v > 0 ? 1 : v < 0 ? -1 : 0; }

}  // namespace

SubDField planeField(const ON_Plane& plane)
{
    ON_Plane pl = plane;
    pl.UpdateEquation();
    return [pl](const ON_3dPoint& p) { return (p - pl.origin) * pl.zaxis; };
}

SubDField lineField(const ON_Plane& plane, const std::vector<ON_2dPoint>& ptsIn, bool closed)
{
    std::vector<ON_2dPoint> pts = ptsIn;
    if (closed && pts.size() >= 2 && pts.front().DistanceTo(pts.back()) < 1e-12) pts.pop_back();
    double flip = 1;
    if (closed && pts.size() >= 3) {
        double area = 0;
        for (size_t i = 0; i < pts.size(); ++i) {
            const ON_2dPoint &a = pts[i], &b = pts[(i + 1) % pts.size()];
            area += a.x * b.y - b.x * a.y;
        }
        if (area < 0) flip = -1;  // clockwise: its left is outside
    }
    return [plane, pts, closed, flip](const ON_3dPoint& p) {
        double x = 0, y = 0;
        plane.ClosestPointTo(p, &x, &y);
        const ON_2dPoint q(x, y);
        const size_t n = pts.size();
        if (n < 2) return 0.0;
        const size_t segs = closed ? n : n - 1;
        double best = 1e300, sign = 1;
        auto leftOf = [&](size_t i) {
            const ON_2dPoint &a = pts[i], &b = pts[(i + 1) % n];
            ON_2dVector d(b.x - a.x, b.y - a.y);
            d.Unitize();
            return ON_2dVector(-d.y, d.x);
        };
        for (size_t i = 0; i < segs; ++i) {
            const ON_2dPoint &a = pts[i], &b = pts[(i + 1) % n];
            const ON_2dVector d(b.x - a.x, b.y - a.y);
            const double L2 = d.x * d.x + d.y * d.y;
            if (!(L2 > 0)) continue;
            double t = ((q.x - a.x) * d.x + (q.y - a.y) * d.y) / L2;
            const double lo = (!closed && i == 0) ? -1e300 : 0.0, hi = (!closed && i + 1 == segs) ? 1e300 : 1.0;
            t = std::clamp(t, lo, hi);
            const ON_2dPoint c(a.x + d.x * t, a.y + d.y * t);
            const double dist = c.DistanceTo(q);
            if (dist >= best) continue;
            best = dist;
            ON_2dVector nrm = leftOf(i);
            // At a corner: the two sides' normals together decide which side the point is on.
            if (t <= 0 && (closed || i > 0)) {
                const ON_2dVector m = leftOf((i + segs - 1) % segs);
                nrm = ON_2dVector(nrm.x + m.x, nrm.y + m.y);
            } else if (t >= 1 && (closed || i + 1 < segs)) {
                const ON_2dVector m = leftOf((i + 1) % segs);
                nrm = ON_2dVector(nrm.x + m.x, nrm.y + m.y);
            }
            sign = ((q.x - c.x) * nrm.x + (q.y - c.y) * nrm.y) >= 0 ? 1 : -1;
        }
        return flip * sign * best;
    };
}

std::vector<SubDNet> subdSide(const SubDNet& in, const SubDField& field, double level, int sign, bool cap, bool sharpLips, std::string* why)
{
    SubDNet net = in;
    ON_BoundingBox bb;
    for (const auto& p : net.pts) bb.Set(p, bb.IsValid());
    const double size = bb.IsValid() ? bb.Diagonal().Length() : 1.0;
    const double eps = 1e-7 * std::max(size, 1e-9);
    auto valueAt = [&](const ON_3dPoint& p) {
        const double d = sign * (field(p) - level);
        return std::abs(d) < eps ? 0.0 : d;
    };
    std::vector<double> d;
    for (const auto& p : net.pts) d.push_back(valueAt(p));
    // Edges the level crosses: a point where it crosses (found along the edge: the field need not be straight).
    for (const auto& [e, n] : net.edges()) {
        const auto [a, b] = e;
        if (!(d[size_t(a)] * d[size_t(b)] < 0)) continue;
        double lo = 0, hi = 1;
        const ON_3dPoint A = net.pts[size_t(a)], B = net.pts[size_t(b)];
        const double da = d[size_t(a)];
        for (int it = 0; it < 40; ++it) {
            const double mid = 0.5 * (lo + hi);
            const double dm = sign * (field(A + (B - A) * mid) - level);
            if ((dm > 0) == (da > 0)) lo = mid;
            else hi = mid;
        }
        splitEdge(net, a, b, 0.5 * (lo + hi));
        d.push_back(0);
    }
    // Faces cut in two (or more) at their corners on the level; each part kept on its side.
    std::vector<std::vector<int>> kept;
    for (const auto& F : net.faces) {
        const size_t n = F.size();
        bool pos = false, neg = false;
        for (int v : F) pos = pos || d[size_t(v)] > 0, neg = neg || d[size_t(v)] < 0;
        if (!(pos && neg)) {
            if (pos || (!neg && !pos)) kept.push_back(F);
            continue;
        }
        // The corners on the level where the side changes.
        std::vector<size_t> cuts;
        for (size_t i = 0; i < n; ++i) {
            if (d[size_t(F[i])] != 0) continue;
            int before = 0, after = 0;
            for (size_t k = 1; k < n && !before; ++k) before = sgn(d[size_t(F[(i + n - k) % n])]);
            for (size_t k = 1; k < n && !after; ++k) after = sgn(d[size_t(F[(i + k) % n])]);
            if (before != after) cuts.push_back(i);
        }
        if (cuts.size() < 2) {
            // Crossing without points on the level (should not be left after the splits): kept by its majority.
            int s = 0;
            for (int v : F) s += sgn(d[size_t(v)]);
            if (s > 0) kept.push_back(F);
            continue;
        }
        for (size_t k = 0; k < cuts.size(); ++k) {
            const size_t from = cuts[k], to = cuts[(k + 1) % cuts.size()];
            std::vector<int> part;
            for (size_t i = from;; i = (i + 1) % n) {
                part.push_back(F[i]);
                if (i == to) break;
            }
            int s = 0;
            for (int v : part) s += sgn(d[size_t(v)]);
            if (part.size() >= 3 && s > 0) kept.push_back(part);
        }
    }
    if (kept.empty()) {
        fail(why, "Nothing of the SubD is on that side.");
        return {};
    }
    net.faces = kept;
    const std::vector<int> map = net.compact();
    std::vector<char> onLevel(net.pts.size(), 0);
    for (size_t i = 0; i < map.size(); ++i)
        if (map[i] >= 0 && i < d.size() && d[i] == 0) onLevel[size_t(map[i])] = 1;
    // Creases only on edges that are still there.
    {
        std::set<std::pair<int, int>> edges;
        for (const auto& [e, n] : net.edges()) edges.insert(e);
        std::erase_if(net.creases, [&](const std::pair<int, int>& e) { return !edges.count(e); });
    }
    // Apart: each group of faces joined edge to edge its own net.
    std::vector<int> all(net.faces.size());
    for (size_t i = 0; i < all.size(); ++i) all[i] = int(i);
    std::vector<SubDNet> out;
    for (const auto& group : faceRegions(net, all)) {
        SubDNet piece = net;
        piece.faces.clear();
        for (int f : group) piece.faces.push_back(net.faces[size_t(f)]);
        const std::vector<int> m2 = piece.compact();
        std::vector<char> lv(piece.pts.size(), 0);
        for (size_t i = 0; i < m2.size(); ++i)
            if (m2[i] >= 0 && onLevel[i]) lv[size_t(m2[i])] = 1;
        {
            std::set<std::pair<int, int>> edges;
            for (const auto& [e, n] : piece.edges()) edges.insert(e);
            std::erase_if(piece.creases, [&](const std::pair<int, int>& e) { return !edges.count(e); });
        }
        if (cap) {
            std::vector<std::pair<int, int>> border;
            for (const auto& [e, n] : piece.edges())
                if (n == 1 && lv[size_t(e.first)] && lv[size_t(e.second)]) border.push_back(e);
            std::string w;
            if (!border.empty()) {
                for (const EdgeChain& c : openEdgeChains(piece, border, &w)) {
                    if (!c.closed) continue;
                    const size_t before = piece.faces.size();
                    if (fillChain(piece, c, &w).empty()) continue;
                    (void)before;
                    std::vector<std::pair<int, int>> rim;
                    for (size_t i = 0; i < c.pts.size(); ++i) rim.push_back(SubDNet::key(c.pts[i], c.pts[(i + 1) % c.pts.size()]));
                    if (sharpLips) {
                        for (const auto& e : rim) piece.creases.insert(e);
                    } else {
                        expandEdges(piece, rim, 0.15, &w);
                    }
                }
            }
        } else if (sharpLips) {
            // An open cut: its border stays an open edge (always sharp).
        }
        out.push_back(std::move(piece));
    }
    return out;
}

}  // namespace dn

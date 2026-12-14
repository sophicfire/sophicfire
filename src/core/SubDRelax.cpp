// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SubDRelax.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <set>

namespace dn {

namespace {

void fail(std::string* why, const std::string& text)
{
    if (why) *why = text;
}

// Each point's neighbours (joined by an edge) and the faces it is in.
struct Around {
    std::vector<std::vector<int>> next, faces;
    std::set<int> open;  // points on open edges
};
Around aroundOf(const SubDNet& net)
{
    Around a;
    a.next.resize(net.pts.size());
    a.faces.resize(net.pts.size());
    for (const auto& [k, n] : net.edges()) {
        a.next[size_t(k.first)].push_back(k.second);
        a.next[size_t(k.second)].push_back(k.first);
        if (n == 1) a.open.insert(k.first), a.open.insert(k.second);
    }
    for (size_t f = 0; f < net.faces.size(); ++f)
        for (int v : net.faces[f]) a.faces[size_t(v)].push_back(int(f));
    return a;
}

ON_3dPoint middleOf(const SubDNet& net, const std::vector<int>& pts)
{
    ON_3dPoint c(0, 0, 0);
    for (int v : pts) c += net.pts[size_t(v)];
    return pts.empty() ? c : c / double(pts.size());
}

// Newell normal of a face from given positions (unit; zero when it has no area).
ON_3dVector normalAt(const std::vector<ON_3dPoint>& pts, const std::vector<int>& F)
{
    ON_3dVector n(0, 0, 0);
    for (size_t i = 0; i < F.size(); ++i) {
        const ON_3dPoint& p = pts[size_t(F[i])];
        const ON_3dPoint& q = pts[size_t(F[(i + 1) % F.size()])];
        n.x += (p.y - q.y) * (p.z + q.z);
        n.y += (p.z - q.z) * (p.x + q.x);
        n.z += (p.x - q.x) * (p.y + q.y);
    }
    if (n.Length() > 1e-300) n.Unitize();
    return n;
}

}  // namespace

std::map<int, int> ringDistances(const SubDNet& net, const std::vector<int>& seeds, int rings)
{
    std::map<int, int> out;
    std::vector<int> frontier;
    for (int v : seeds)
        if (v >= 0 && size_t(v) < net.pts.size() && out.emplace(v, 0).second) frontier.push_back(v);
    if (frontier.empty() || rings <= 0) return out;
    const Around a = aroundOf(net);
    for (int ring = 1; ring <= rings && !frontier.empty(); ++ring) {
        std::vector<int> next;
        for (int v : frontier)
            for (int w : a.next[size_t(v)])
                if (out.emplace(w, ring).second) next.push_back(w);
        frontier = std::move(next);
    }
    return out;
}

int relaxNet(SubDNet& net, const std::vector<int>& seeds, const RelaxOptions& o)
{
    const std::map<int, int> dist = ringDistances(net, seeds, std::max(0, o.rings));
    if (dist.empty() || o.iterations <= 0 || o.strength <= 0) return 0;
    const Around a = aroundOf(net);
    const double strength = std::min(1.0, o.strength);
    int moved = 0;
    for (int round = 0; round < o.iterations; ++round) {
        const std::vector<ON_3dPoint> before = net.pts;  // each round from the round before
        for (const auto& [v, ring] : dist) {
            if (o.preserveBoundary && a.open.count(v)) continue;
            const auto& nb = a.next[size_t(v)];
            if (nb.size() < 2) continue;
            ON_3dPoint mid(0, 0, 0);
            for (int w : nb) mid += before[size_t(w)];
            mid = mid / double(nb.size());
            ON_3dVector d = mid - before[size_t(v)];
            if (o.tangential) {
                ON_3dVector n(0, 0, 0);
                for (int f : a.faces[size_t(v)]) n += normalAt(before, net.faces[size_t(f)]);
                if (n.Length() > 1e-12) {
                    n.Unitize();
                    d = d - (d * n) * n;
                }
            }
            const double falloff = o.rings > 0 ? std::max(0.18, 1.0 - double(ring) / double(o.rings + 1)) : 1.0;
            if (d.Length() < 1e-7 * (1 + ON_3dVector(before[size_t(v)]).Length())) continue;
            net.pts[size_t(v)] = before[size_t(v)] + strength * falloff * d;
            ++moved;
        }
    }
    return moved;
}

std::vector<EdgeChain> edgeRuns(const SubDNet& net, const std::vector<std::pair<int, int>>& edgeList, std::string* why)
{
    std::set<std::pair<int, int>> edges;
    for (const auto& [a, b] : edgeList)
        if (a != b) edges.insert(SubDNet::key(a, b));
    std::map<int, std::vector<int>> next;
    for (const auto& [a, b] : edges) next[a].push_back(b), next[b].push_back(a);
    for (const auto& [v, n] : next)
        if (n.size() > 2) {
            fail(why, "The picked edges branch.");
            return {};
        }
    std::vector<EdgeChain> out;
    std::set<int> used;
    auto walk = [&](int start) {
        EdgeChain c;
        c.pts.push_back(start);
        used.insert(start);
        int prev = -1, cur = start;
        for (;;) {
            int w = -1;
            for (int x : next[cur])
                if (x != prev) {
                    w = x;
                    break;
                }
            if (w < 0) break;
            if (w == start) {
                c.closed = c.pts.size() > 2;
                break;
            }
            if (used.count(w)) break;
            c.pts.push_back(w);
            used.insert(w);
            prev = cur, cur = w;
        }
        out.push_back(std::move(c));
    };
    for (const auto& [v, n] : next)  // open runs from an end
        if (n.size() == 1 && !used.count(v)) walk(v);
    for (const auto& [v, n] : next)  // what is left goes round
        if (!used.count(v)) walk(v);
    (void)net;
    return out;
}

std::vector<int> facesFacing(const SubDNet& net, const EdgeChain& run, const ON_3dPoint& toward)
{
    std::set<int> out;
    const size_t n = run.closed ? run.pts.size() : run.pts.size() - 1;
    for (size_t i = 0; i < n && run.pts.size() > 1; ++i) {
        const int a = run.pts[i], b = run.pts[(i + 1) % run.pts.size()];
        const auto fs = net.facesOf(a, b);
        if (fs.size() < 2) continue;
        const ON_3dPoint mid = 0.5 * (net.pts[size_t(a)] + net.pts[size_t(b)]);
        int best = -1;
        double bestScore = 1e300;
        for (const auto& [f, place] : fs) {
            const ON_3dPoint c = net.center(f);
            ON_3dVector to = toward - c;
            const double d2 = to * to;
            double facing = 0;
            if (to.Length() > 1e-12) {
                to.Unitize();
                facing = (1 - std::clamp(net.normal(f) * to, -1.0, 1.0)) * 0.18;
            }
            const double score = d2 + facing + mid.DistanceTo(c) * mid.DistanceTo(c) * 0.04;
            if (score < bestScore) bestScore = score, best = f;
        }
        if (best >= 0) out.insert(best);
    }
    return {out.begin(), out.end()};
}

namespace {

double orderScore(const SubDNet& net, const std::vector<int>& A, bool closed, const std::vector<int>& B)
{
    double s = 0;
    for (size_t i = 0; i < A.size(); ++i) s += net.pts[size_t(A[i])].DistanceTo(net.pts[size_t(B[i])]) * net.pts[size_t(A[i])].DistanceTo(net.pts[size_t(B[i])]);
    const size_t segs = closed ? A.size() : A.size() - 1;
    for (size_t i = 0; i < segs; ++i) {
        const size_t j = (i + 1) % A.size();
        ON_3dVector da = net.pts[size_t(A[j])] - net.pts[size_t(A[i])];
        ON_3dVector db = net.pts[size_t(B[j])] - net.pts[size_t(B[i])];
        const double la = da.Length(), lb = db.Length();
        if (la > 1e-9 && lb > 1e-9) s += (1 - std::clamp((da / la) * (db / lb), -1.0, 1.0)) * 0.12 * (la + lb);
        s += std::abs(la - lb) * 0.18;
    }
    return s;
}

}  // namespace

std::vector<int> alignRuns(const SubDNet& net, const EdgeChain& a, const EdgeChain& b)
{
    if (a.closed != b.closed || a.pts.size() != b.pts.size() || a.pts.empty()) return {};
    std::vector<int> best;
    double bestScore = 1e300;
    for (int flip = 0; flip < 2; ++flip) {
        std::vector<int> q = b.pts;
        if (flip) std::reverse(q.begin(), q.end());
        const size_t starts = b.closed ? q.size() : 1;
        for (size_t s = 0; s < starts; ++s) {
            std::vector<int> r(q.begin() + long(s), q.end());
            r.insert(r.end(), q.begin(), q.begin() + long(s));
            const double score = orderScore(net, a.pts, a.closed, r);
            if (score < bestScore) bestScore = score, best = std::move(r);
        }
    }
    return best;
}

std::vector<int> weldPairs(SubDNet& net, const std::vector<std::pair<int, int>>& pairs, int iterations, double strength, int rings)
{
    std::vector<int> root(net.pts.size());
    std::iota(root.begin(), root.end(), 0);
    std::vector<int> count(net.pts.size(), 1);
    auto find = [&](int v) {
        while (root[size_t(v)] != v) v = root[size_t(v)] = root[size_t(root[size_t(v)])];
        return v;
    };
    for (const auto& [a, b] : pairs) {
        int ra = find(a), rb = find(b);
        if (ra == rb) continue;
        const int keep = std::min(ra, rb), drop = std::max(ra, rb);
        const double ck = count[size_t(keep)], cd = count[size_t(drop)];
        net.pts[size_t(keep)] = (ck * net.pts[size_t(keep)] + cd * net.pts[size_t(drop)]) / (ck + cd);
        count[size_t(keep)] += count[size_t(drop)];
        root[size_t(drop)] = keep;
        net.corners.erase(keep), net.corners.erase(drop);
    }
    std::vector<std::vector<int>> faces;
    for (auto F : net.faces) {
        for (int& v : F) v = find(v);
        std::vector<int> G;
        for (size_t i = 0; i < F.size(); ++i)
            if (F[i] != F[(i + 1) % F.size()]) G.push_back(F[i]);
        if (std::set<int>(G.begin(), G.end()).size() >= 3) faces.push_back(std::move(G));
    }
    net.faces = std::move(faces);
    std::set<std::pair<int, int>> creases;
    for (const auto& [a, b] : net.creases)
        if (find(a) != find(b)) creases.insert(SubDNet::key(find(a), find(b)));
    net.creases = std::move(creases);
    std::set<int> corners;
    for (int v : net.corners) corners.insert(find(v));
    net.corners = std::move(corners);
    std::vector<int> map = net.compact();
    std::vector<int> oldToNew(map.size());
    for (size_t i = 0; i < map.size(); ++i) oldToNew[i] = map[size_t(find(int(i)))];
    orientFaces(net);
    std::set<int> seam;
    for (const auto& [a, b] : pairs)
        if (const int v = oldToNew[size_t(a)]; v >= 0) seam.insert(v);
    if (iterations > 0 && !seam.empty()) {
        RelaxOptions o;
        o.iterations = iterations;
        o.strength = strength;
        o.rings = rings;
        o.preserveBoundary = false;
        o.tangential = false;
        relaxNet(net, {seam.begin(), seam.end()}, o);
    }
    return oldToNew;
}

bool stitchNet(SubDNet& net, const std::vector<std::pair<int, int>>& edges, const std::vector<int>& points, std::string& said,
               std::string* why)
{
    if (edges.empty()) {
        if (points.size() != 2) {
            fail(why, "Stitch two points, or two runs of edges.");
            return false;
        }
        if (points[0] == points[1]) {
            fail(why, "Pick two different points.");
            return false;
        }
        weldPairs(net, {{points[0], points[1]}}, 7, 0.2, 3);
        said = "The two points are welded into one.";
        return true;
    }
    std::vector<EdgeChain> runs = edgeRuns(net, edges, why);
    if (runs.empty()) return false;
    if (runs.size() != 2) {
        fail(why, "Pick two separate runs of edges (" + std::to_string(runs.size()) + " found).");
        return false;
    }
    if (runs[0].pts.size() != runs[1].pts.size() || runs[0].closed != runs[1].closed) {
        fail(why, "The two runs need the same number of edges, and both open or both closed.");
        return false;
    }
    // Faces facing the other run taken off where a run is not open yet (from both runs before anything is taken off).
    std::set<int> peel;
    for (int k = 0; k < 2; ++k) {
        const EdgeChain& r = runs[size_t(k)];
        const ON_3dPoint other = middleOf(net, runs[size_t(1 - k)].pts);
        for (int f : facesFacing(net, r, other)) peel.insert(f);
    }
    for (const EdgeChain& r : runs)
        for (size_t i = 0; i + (r.closed ? 0 : 1) < r.pts.size(); ++i) {
            const int a = r.pts[i], b = r.pts[(i + 1) % r.pts.size()];
            int left = 0;
            for (const auto& [f, place] : net.facesOf(a, b))
                if (!peel.count(f)) ++left;
            if (left != 1) {
                fail(why, "An edge of the runs would not be open after taking off the faces facing the other run.");
                return false;
            }
        }
    if (!peel.empty()) {
        std::vector<std::vector<int>> kept;  // points keep their numbers
        for (size_t f = 0; f < net.faces.size(); ++f)
            if (!peel.count(int(f))) kept.push_back(net.faces[f]);
        net.faces = std::move(kept);
    }
    const std::vector<int> b = alignRuns(net, runs[0], runs[1]);
    if (b.empty()) {
        fail(why, "The two runs do not match.");
        return false;
    }
    std::vector<std::pair<int, int>> pairs;
    for (size_t i = 0; i < b.size(); ++i) pairs.push_back({runs[0].pts[i], b[i]});
    const bool peeled = !peel.empty();
    weldPairs(net, pairs, peeled ? 10 : 6, peeled ? 0.24 : 0.17, peeled ? 4 : 3);
    said = peeled ? "Edges stitched; " + std::to_string(peel.size()) + (peel.size() == 1 ? " face" : " faces") +
                        " facing the other side taken off first."
                  : "Open edges stitched together.";
    return true;
}

}  // namespace dn

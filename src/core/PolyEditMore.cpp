// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 44B: bridge, split and repair of PolyEdit.h. Our own code.
#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <set>
#include <unordered_map>
#include <unordered_set>

#include "core/PolyEdit.h"

namespace dn {

namespace {

unsigned long long dkey(int a, int b) { return (unsigned long long)(unsigned)a << 32 | (unsigned)b; }
unsigned long long ukey(int a, int b) { return a < b ? dkey(a, b) : dkey(b, a); }
bool sel(const std::vector<unsigned char>& s, size_t f) { return f < s.size() && s[f]; }

std::unordered_map<unsigned long long, std::vector<int>> edgeFaces(const PolyMesh& pm)
{
    std::unordered_map<unsigned long long, std::vector<int>> m;
    m.reserve(pm.f.size() * 2);
    for (size_t f = 0; f < pm.f.size(); ++f) {
        const auto& F = pm.f[f];
        for (size_t i = 0; i < F.size(); ++i) {
            const int a = F[i], b = F[(i + 1) % F.size()];
            if (a == b) continue;
            auto& v = m[ukey(a, b)];
            if (v.empty() || v.back() != int(f)) v.push_back(int(f));
        }
    }
    return m;
}

struct Dsu {
    std::vector<int> p;
    explicit Dsu(size_t n) : p(n) { std::iota(p.begin(), p.end(), 0); }
    int find(int x)
    {
        while (p[size_t(x)] != x) x = p[size_t(x)] = p[size_t(p[size_t(x)])];
        return x;
    }
    void join(int a, int b) { p[size_t(find(a))] = find(b); }
};

std::vector<std::pair<int, int>> borderDirected(const PolyMesh& pm, const std::vector<unsigned char>& s,
                                                const std::unordered_map<unsigned long long, std::vector<int>>& ef, std::vector<int>* faceOf)
{
    std::vector<std::pair<int, int>> out;
    for (size_t f = 0; f < pm.f.size(); ++f) {
        if (!sel(s, f)) continue;
        const auto& F = pm.f[f];
        for (size_t i = 0; i < F.size(); ++i) {
            const int a = F[i], b = F[(i + 1) % F.size()];
            if (a == b) continue;
            bool inner = false;
            for (int g : ef.at(ukey(a, b)))
                if (g != int(f) && sel(s, size_t(g))) inner = true;
            if (!inner) {
                out.emplace_back(a, b);
                if (faceOf) faceOf->push_back(int(f));
            }
        }
    }
    return out;
}

// Directed edges chained into one loop (or one chain: `closed` false).
bool oneChain(const std::vector<std::pair<int, int>>& edges, std::vector<int>& pts, bool& closed, std::string& error)
{
    pts.clear();
    if (edges.empty()) {
        error = "there are no edges";
        return false;
    }
    std::unordered_map<int, int> next, inCount;
    for (const auto& [a, b] : edges) {
        if (next.count(a)) {
            error = "the edges branch at a point: give one loop or one chain";
            return false;
        }
        next[a] = b;
        ++inCount[b];
    }
    int start = edges.front().first;
    closed = true;
    for (const auto& [a, b] : edges)
        if (!inCount.count(a)) {
            start = a;
            closed = false;
            break;
        }
    int at = start;
    size_t steps = 0;
    pts.push_back(at);
    while (next.count(at) && steps <= edges.size()) {
        at = next[at];
        ++steps;
        if (at == start) break;
        pts.push_back(at);
    }
    if (steps != edges.size()) {
        error = "the edges make more than one loop or chain: give one each";
        return false;
    }
    return true;
}

bool bridgeLoops(PolyEdit& e, const std::vector<int>& A, bool closedA, std::vector<int> B, bool closedB, int parent, std::string& error)
{
    PolyMesh& pm = e.pm;
    if (closedA != closedB) {
        error = "one side is a closed loop and the other an open chain: give two of the same";
        return false;
    }
    if (A.size() != B.size()) {
        error = "the two sides have " + std::to_string(A.size()) + " and " + std::to_string(B.size()) + " points: they must have as many";
        return false;
    }
    // B runs the other way round from A when the two openings face each other (a tunnel, two boxes): it is reversed. When
    // the plain order is much nearer (two openings facing the same way), that is taken instead, so the band does not twist.
    const size_t n = A.size();
    auto bestOffset = [&](const std::vector<int>& b, double& bestD) {
        size_t best = 0;
        bestD = 1e300;
        const size_t tries = closedA ? n : 1;
        for (size_t k = 0; k < tries; ++k) {
            double d = 0;
            for (size_t i = 0; i < n; ++i) d += pm.v[size_t(A[i])].DistanceTo(pm.v[size_t(b[(i + k) % n])]);
            if (d < bestD - 1e-12) {
                bestD = d;
                best = k;
            }
        }
        return best;
    };
    std::vector<int> R(B.rbegin(), B.rend());
    double dR = 0, dF = 0;
    size_t best = bestOffset(R, dR);
    const size_t bestF = bestOffset(B, dF);
    if (dF < 0.5 * dR) best = bestF;
    else B = R;
    const size_t role = e.role("bridge");
    const size_t quads = closedA ? n : n - 1;
    for (size_t i = 0; i < quads; ++i) {
        const int a0 = A[i], a1 = A[(i + 1) % n], b0 = B[(i + best) % n], b1 = B[(i + 1 + best) % n];
        e.mark(role, e.addFace({a0, a1, b1, b0}, parent));
    }
    return true;
}

}  // namespace

// ---- bridge
bool bridgeFaceRegions(PolyEdit& e, const std::vector<unsigned char>& selA, const std::vector<unsigned char>& selB, std::string& error)
{
    PolyMesh& pm = e.pm;
    for (size_t f = 0; f < pm.f.size(); ++f)
        if (sel(selA, f) && sel(selB, f)) {
            error = "a face is in both groups: the two sides must not share faces";
            return false;
        }
    const auto ef = edgeFaces(pm);
    std::vector<int> fa, fb;
    const auto ba = borderDirected(pm, selA, ef, &fa), bb = borderDirected(pm, selB, ef, &fb);
    std::vector<int> la, lb;
    bool ca = false, cb = false;
    std::string why;
    if (!oneChain(ba, la, ca, why)) {
        error = "first side: " + why;
        return false;
    }
    if (!oneChain(bb, lb, cb, why)) {
        error = "second side: " + why;
        return false;
    }
    const int parent = fa.empty() ? 0 : pm.parent[size_t(fa[0])];
    std::vector<unsigned char> gone(pm.f.size(), 0);
    for (size_t f = 0; f < pm.f.size(); ++f) gone[f] = sel(selA, f) || sel(selB, f);
    e.removeFaces(gone);
    if (!bridgeLoops(e, la, ca, lb, cb, parent, error)) return false;
    e.compact();
    return true;
}

bool bridgeEdgeLoops(PolyEdit& e, const std::vector<EdgeKey>& edgesA, const std::vector<EdgeKey>& edgesB, std::string& error)
{
    PolyMesh& pm = e.pm;
    const auto ef = edgeFaces(pm);
    int parent = 0;
    auto directed = [&](const std::vector<EdgeKey>& keys, std::vector<std::pair<int, int>>& out) {
        for (const EdgeKey& k : keys) {
            const auto it = ef.find(ukey(k.first, k.second));
            if (it == ef.end() || it->second.size() != 1) {
                error = "an edge (points " + std::to_string(k.first) + " and " + std::to_string(k.second) + ") is not on the open border: an edge bridge takes open edges";
                return false;
            }
            const auto& F = pm.f[size_t(it->second[0])];
            parent = pm.parent[size_t(it->second[0])];
            bool ab = false;
            for (size_t i = 0; i < F.size(); ++i)
                if (F[i] == k.first && F[(i + 1) % F.size()] == k.second) ab = true;
            out.push_back(ab ? std::make_pair(k.second, k.first) : std::make_pair(k.first, k.second));  // against its face
        }
        return true;
    };
    std::vector<std::pair<int, int>> da, db;
    if (!directed(edgesA, da) || !directed(edgesB, db)) return false;
    std::vector<int> la, lb;
    bool ca = false, cb = false;
    std::string why;
    if (!oneChain(da, la, ca, why)) {
        error = "first side: " + why;
        return false;
    }
    if (!oneChain(db, lb, cb, why)) {
        error = "second side: " + why;
        return false;
    }
    return bridgeLoops(e, la, ca, lb, cb, parent, error);
}

// ---- split
void detachFaces(PolyEdit& e, const std::vector<unsigned char>& s, int* made)
{
    PolyMesh& pm = e.pm;
    std::vector<unsigned char> usedOut(pm.v.size(), 0);
    for (size_t f = 0; f < pm.f.size(); ++f)
        if (!sel(s, f))
            for (int c : pm.f[f]) usedOut[size_t(c)] = 1;
    std::unordered_map<int, int> copy;
    int n = 0;
    for (size_t f = 0; f < pm.f.size(); ++f) {
        if (!sel(s, f)) continue;
        for (int& c : pm.f[f]) {
            if (!usedOut[size_t(c)]) continue;
            auto it = copy.find(c);
            if (it == copy.end()) {
                it = copy.emplace(c, e.addPoint(pm.v[size_t(c)], e.ptSrc[size_t(c)])).first;
                ++n;
            }
            c = it->second;
        }
    }
    if (made) *made = n;
}

void cutAlongEdges(PolyEdit& e, const std::vector<EdgeKey>& edges, int* made)
{
    PolyMesh& pm = e.pm;
    std::unordered_set<unsigned long long> cut;
    std::set<int> pts;
    for (const EdgeKey& k : edges) {
        cut.insert(ukey(k.first, k.second));
        pts.insert(k.first);
        pts.insert(k.second);
    }
    std::unordered_map<int, std::vector<std::pair<int, int>>> cornersAt;  // point -> (face, corner)
    for (size_t f = 0; f < pm.f.size(); ++f)
        for (size_t i = 0; i < pm.f[f].size(); ++i)
            if (pts.count(pm.f[f][i])) cornersAt[pm.f[f][i]].push_back({int(f), int(i)});
    int n = 0;
    // The faces' corners as they were (a point copied for one fan must not change what the next point sees).
    const std::vector<std::vector<int>> orig = pm.f;
    for (int v : pts) {
        const auto& cs = cornersAt[v];
        if (cs.size() < 2) continue;
        Dsu d(cs.size());
        std::map<int, std::vector<size_t>> byOther;  // two faces at v stay together across an edge v-x not cut
        for (size_t k = 0; k < cs.size(); ++k) {
            const auto& F = orig[size_t(cs[k].first)];
            const size_t i = size_t(cs[k].second);
            for (int x : {F[(i + F.size() - 1) % F.size()], F[(i + 1) % F.size()]})
                if (!cut.count(ukey(v, x))) byOther[x].push_back(k);
        }
        for (const auto& [x, ks] : byOther)
            for (size_t j = 1; j < ks.size(); ++j) d.join(int(ks[0]), int(ks[j]));
        std::map<int, int> pointOfClass;
        for (size_t k = 0; k < cs.size(); ++k) {
            const int r = d.find(int(k));
            if (!pointOfClass.count(r)) {
                const int p = pointOfClass.empty() ? v : e.addPoint(pm.v[size_t(v)], e.ptSrc[size_t(v)]);
                pointOfClass[r] = p;
                if (p != v) ++n;
            }
            pm.f[size_t(cs[k].first)][size_t(cs[k].second)] = pointOfClass[r];
        }
    }
    if (made) *made = n;
}

int facePieces(const PolyMesh& pm, std::vector<int>& pieceOf)
{
    Dsu d(pm.f.size());
    const auto ef = edgeFaces(pm);
    for (const auto& [k, fs] : ef)
        for (size_t j = 1; j < fs.size(); ++j) d.join(fs[0], fs[j]);
    pieceOf.assign(pm.f.size(), -1);
    std::unordered_map<int, int> num;
    for (size_t f = 0; f < pm.f.size(); ++f) {
        const int r = d.find(int(f));
        auto it = num.find(r);
        if (it == num.end()) it = num.emplace(r, int(num.size())).first;
        pieceOf[f] = it->second;
    }
    return int(num.size());
}

// ---- repair
std::vector<std::string> RepairReport::lines() const
{
    std::vector<std::string> l;
    auto add = [&](int n, const char* one, const char* many) {
        if (n == 1) l.push_back(one);
        else if (n > 1) l.push_back(std::to_string(n) + many);
    };
    add(fused, "1 point fused with a point at the same place", " points fused with points at the same place");
    add(degenerate, "1 degenerate face removed (no area, or a point used twice)", " degenerate faces removed (no area, or a point used twice)");
    add(duplicates, "1 duplicate face removed", " duplicate faces removed");
    add(pieces, "1 small piece removed", " small pieces removed");
    add(flipped, "1 face turned to agree with its neighbours", " faces turned to agree with their neighbours");
    add(holes, "1 hole filled", " holes filled");
    add(holesLeft, "1 hole left open (more edges than Max Hole Edges)", " holes left open (more edges than Max Hole Edges)");
    add(nonManifold, "1 edge has more than two faces (left as it is)", " edges have more than two faces (left as they are)");
    if (l.empty()) l.push_back("nothing to fix");
    return l;
}

void repairMesh(PolyEdit& e, const RepairOptions& o, RepairReport& r)
{
    PolyMesh& pm = e.pm;
    // Fuse: a grid of cells the tolerance wide; each point joins the first earlier point within the tolerance.
    if (o.fuse && o.tolerance > 0) {
        const double t = o.tolerance;
        std::unordered_map<unsigned long long, std::vector<int>> grid;
        auto cell = [&](double x) { return (long long)std::floor(x / t); };
        auto ck = [](long long x, long long y, long long z) {
            return (unsigned long long)(x & 0x1fffff) << 42 | (unsigned long long)(y & 0x1fffff) << 21 | (unsigned long long)(z & 0x1fffff);
        };
        std::vector<int> to(pm.v.size());
        for (size_t i = 0; i < pm.v.size(); ++i) {
            const ON_3dPoint p = pm.v[i];
            const long long cx = cell(p.x), cy = cell(p.y), cz = cell(p.z);
            int found = -1;
            for (long long dx = -1; dx <= 1 && found < 0; ++dx)
                for (long long dy = -1; dy <= 1 && found < 0; ++dy)
                    for (long long dz = -1; dz <= 1 && found < 0; ++dz) {
                        const auto it = grid.find(ck(cx + dx, cy + dy, cz + dz));
                        if (it == grid.end()) continue;
                        for (int j : it->second)
                            if (pm.v[size_t(j)].DistanceTo(p) <= t) {
                                found = j;
                                break;
                            }
                    }
            if (found >= 0) {
                to[i] = found;
                ++r.fused;
            } else {
                to[i] = int(i);
                grid[ck(cx, cy, cz)].push_back(int(i));
            }
        }
        for (auto& F : pm.f)
            for (int& c : F) c = to[size_t(c)];
    }
    // Degenerate and duplicate faces.
    {
        std::vector<unsigned char> gone(pm.f.size(), 0);
        std::set<std::vector<int>> seen;
        const double tiny = std::max(1e-14, o.tolerance * o.tolerance * 1e-6);
        for (size_t f = 0; f < pm.f.size(); ++f) {
            auto& F = pm.f[f];
            std::vector<int> G;
            for (int c : F)
                if (G.empty() || G.back() != c) G.push_back(c);
            while (G.size() > 1 && G.front() == G.back()) G.pop_back();
            F = G;
            std::vector<int> sorted = G;
            std::sort(sorted.begin(), sorted.end());
            const bool repeats = std::adjacent_find(sorted.begin(), sorted.end()) != sorted.end();
            if (o.dropDegenerate && (G.size() < 3 || repeats || faceAreaOf(pm, int(f)) <= tiny)) {
                gone[f] = 1;
                ++r.degenerate;
                continue;
            }
            if (o.dropDuplicates && !seen.insert(sorted).second) {
                gone[f] = 1;
                ++r.duplicates;
            }
        }
        e.removeFaces(gone);
    }
    // Small pieces (never all of them: the largest stays).
    if (o.dropSmall && !pm.f.empty()) {
        std::vector<int> piece;
        const int n = facePieces(pm, piece);
        std::vector<int> faces(size_t(n), 0);
        std::vector<double> area(size_t(n), 0);
        double total = 0;
        for (size_t f = 0; f < pm.f.size(); ++f) {
            const double a = faceAreaOf(pm, int(f));
            ++faces[size_t(piece[f])];
            area[size_t(piece[f])] += a;
            total += a;
        }
        std::vector<unsigned char> small(size_t(n), 0);
        int dropped = 0;
        for (int p = 0; p < n; ++p)
            if (faces[size_t(p)] < o.minFaces || (o.minShare > 0 && area[size_t(p)] < o.minShare * total)) {
                small[size_t(p)] = 1;
                ++dropped;
            }
        if (dropped == n) {
            small[size_t(std::max_element(area.begin(), area.end()) - area.begin())] = 0;
            --dropped;
        }
        r.pieces = dropped;
        std::vector<unsigned char> gone(pm.f.size(), 0);
        for (size_t f = 0; f < pm.f.size(); ++f) gone[f] = small[size_t(piece[f])];
        e.removeFaces(gone);
    }
    // Normals: each piece's faces turned to agree with its first face, then a closed piece turned to face out (again after
    // the holes are filled, so a piece they close faces out too).
    auto unify = [&](bool first) {
        if (!o.unifyNormals || pm.f.empty()) return;
        const auto ef = edgeFaces(pm);
        if (first)
            for (const auto& [k, fs] : ef)
                if (fs.size() > 2) ++r.nonManifold;
        auto runs = [&](int f, int a, int b) {
            const auto& F = pm.f[size_t(f)];
            for (size_t i = 0; i < F.size(); ++i)
                if (F[i] == a && F[(i + 1) % F.size()] == b) return true;
            return false;
        };
        std::vector<char> done(pm.f.size(), 0);
        for (size_t s0 = 0; s0 < pm.f.size(); ++s0) {
            if (done[s0]) continue;
            std::vector<int> piece = {int(s0)}, stack = {int(s0)};
            done[s0] = 1;
            bool closed = true;
            while (!stack.empty()) {
                const int f = stack.back();
                stack.pop_back();
                const std::vector<int> F = pm.f[size_t(f)];
                for (size_t i = 0; i < F.size(); ++i) {
                    const int a = F[i], b = F[(i + 1) % F.size()];
                    const auto& fs = ef.at(ukey(a, b));
                    if (fs.size() == 1) closed = false;
                    if (fs.size() != 2) continue;
                    const int g = fs[0] == f ? fs[1] : fs[0];
                    if (done[size_t(g)]) continue;
                    done[size_t(g)] = 1;
                    if (runs(g, a, b)) {
                        std::reverse(pm.f[size_t(g)].begin(), pm.f[size_t(g)].end());
                        ++r.flipped;
                    }
                    piece.push_back(g);
                    stack.push_back(g);
                }
            }
            if (closed) {
                double vol = 0;
                for (int f : piece) {
                    const auto& F = pm.f[size_t(f)];
                    for (size_t i = 1; i + 1 < F.size(); ++i)
                        vol += ON_DotProduct(ON_3dVector(pm.v[size_t(F[0])]),
                                             ON_CrossProduct(ON_3dVector(pm.v[size_t(F[i])]), ON_3dVector(pm.v[size_t(F[i + 1])])));
                }
                if (vol < 0) {
                    for (int f : piece) std::reverse(pm.f[size_t(f)].begin(), pm.f[size_t(f)].end());
                    r.flipped += int(piece.size());
                }
            }
        }
    };
    unify(true);
    // Holes: the open edges, each the other way round from its face, chained into loops; each loop a face.
    if (o.fillHoles && !pm.f.empty()) {
        const auto ef = edgeFaces(pm);
        std::map<int, std::vector<int>> next;
        for (size_t f = 0; f < pm.f.size(); ++f) {
            const auto& F = pm.f[f];
            for (size_t i = 0; i < F.size(); ++i) {
                const int a = F[i], b = F[(i + 1) % F.size()];
                if (ef.at(ukey(a, b)).size() == 1) next[b].push_back(a);
            }
        }
        const size_t fill = e.role("fill");
        std::set<std::pair<int, int>> used;
        std::vector<std::pair<std::vector<int>, int>> made;
        for (auto& [start, outs] : next)
            for (int first : outs) {
                if (used.count({start, first})) continue;
                std::vector<int> loop = {start};
                used.insert({start, first});
                int at = first;
                bool ok = true;
                while (at != start) {
                    loop.push_back(at);
                    const auto it = next.find(at);
                    int to = -1;
                    if (it != next.end())
                        for (int c : it->second)
                            if (!used.count({at, c})) {
                                to = c;
                                break;
                            }
                    if (to < 0 || loop.size() > pm.v.size()) {
                        ok = false;
                        break;
                    }
                    used.insert({at, to});
                    at = to;
                }
                if (!ok || loop.size() < 3) continue;
                if (o.maxHoleEdges > 0 && int(loop.size()) > o.maxHoleEdges) {
                    ++r.holesLeft;
                    continue;
                }
                int parent = 0;
                if (const auto it = ef.find(ukey(loop[0], loop[1])); it != ef.end() && !it->second.empty()) parent = pm.parent[size_t(it->second[0])];
                made.push_back({loop, parent});
                ++r.holes;
            }
        for (auto& [F, parent] : made) e.mark(fill, e.addFace(std::move(F), parent));
        if (!made.empty()) unify(false);
    }
    e.compact();
}

}  // namespace dn

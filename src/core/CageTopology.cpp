// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 35L-B (docs/commands/ai_modeling_logic.md): a SubD cage's topology, extraordinary points in sharp places, and
// what to change when two openings to bridge differ in their point counts.
#include "core/CageTopology.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <set>

namespace dn {

namespace {

struct Groups {
    std::vector<int> up;
    explicit Groups(size_t n) : up(n) { std::iota(up.begin(), up.end(), 0); }
    int find(int x)
    {
        while (up[size_t(x)] != x) x = up[size_t(x)] = up[size_t(up[size_t(x)])];
        return x;
    }
    void join(int a, int b) { up[size_t(find(a))] = find(b); }
};

}  // namespace

std::string CageTopology::text() const
{
    std::string s = "V " + std::to_string(vertices) + ", E " + std::to_string(edges) + ", F " + std::to_string(faces) + ": chi " +
                    std::to_string(euler) + " = 2 - 2g - b";
    if (pieces > 1) s += " for each of its " + std::to_string(pieces) + " pieces (summed: 2 x " + std::to_string(pieces) + " - 2g - b)";
    s += ", so g " + std::to_string(genus) + (genus == 0 ? " (no hole through)" : genus == 1 ? " (one hole through)" : " (holes through)") +
         ", b " + std::to_string(openings) + (openings == 0 ? " (closed)" : openings == 1 ? " (one opening)" : " (openings)");
    if (!consistent) s += "; the numbers do not fit a plain surface: look for faces joined at one point or an edge shared by three faces";
    return s;
}

CageTopology cageTopology(const PartTopo& t)
{
    CageTopology r;
    const size_t nf = t.faces.size();
    r.faces = int(nf);
    r.edges = int(t.edges.size());
    std::vector<char> used(t.pts.size(), 0);
    for (const auto& F : t.faces)
        for (int v : F)
            if (v >= 0 && size_t(v) < used.size()) used[size_t(v)] = 1;
    r.vertices = int(std::count(used.begin(), used.end(), 1));
    r.euler = r.vertices - r.edges + r.faces;
    // Pieces: faces joined across shared edges.
    Groups g(nf);
    for (const auto& fs : t.edgeFaces)
        for (size_t k = 1; k < fs.size(); ++k) g.join(fs[0], fs[k]);
    std::map<int, int> pieceOf;  // root -> piece number
    std::vector<int> facePiece(nf, -1);
    for (size_t f = 0; f < nf; ++f) {
        const int root = g.find(int(f));
        auto it = pieceOf.find(root);
        if (it == pieceOf.end()) it = pieceOf.emplace(root, int(pieceOf.size())).first;
        facePiece[f] = it->second;
    }
    r.pieces = int(pieceOf.size());
    std::vector<int> V(size_t(r.pieces), 0), E(size_t(r.pieces), 0), F(size_t(r.pieces), 0), B(size_t(r.pieces), 0);
    for (size_t f = 0; f < nf; ++f) ++F[size_t(facePiece[f])];
    std::vector<int> vertexPiece(t.pts.size(), -1);
    for (size_t f = 0; f < nf; ++f)
        for (int v : t.faces[f])
            if (v >= 0 && size_t(v) < vertexPiece.size() && vertexPiece[size_t(v)] < 0) vertexPiece[size_t(v)] = facePiece[f], ++V[size_t(facePiece[f])];
    // Openings: open edges joined end to end.
    Groups rims(t.pts.size());
    std::set<int> rimPoints;
    for (size_t e = 0; e < t.edges.size(); ++e) {
        if (t.edgeFaces[e].empty()) continue;
        ++E[size_t(facePiece[size_t(t.edgeFaces[e][0])])];
        if (!t.open(int(e))) continue;
        rims.join(t.edges[e].first, t.edges[e].second);
        rimPoints.insert(t.edges[e].first);
    }
    std::set<int> loops;
    for (int v : rimPoints)
        if (loops.insert(rims.find(v)).second && vertexPiece[size_t(v)] >= 0) ++B[size_t(vertexPiece[size_t(v)])];
    for (int p = 0; p < r.pieces; ++p) {
        const int chi = V[size_t(p)] - E[size_t(p)] + F[size_t(p)];
        const int twoG = 2 - B[size_t(p)] - chi;
        if (twoG < 0 || twoG % 2) r.consistent = false;
        r.genus += std::max(0, twoG / 2);
        r.openings += B[size_t(p)];
    }
    return r;
}

std::vector<SharpExtraordinary> sharpExtraordinary(const PartTopo& t, const std::vector<int>& extraordinary, double* typical)
{
    std::vector<double> bend(t.pts.size(), 0);
    for (size_t e = 0; e < t.edges.size(); ++e) {
        const auto& fs = t.edgeFaces[e];
        if (fs.size() != 2 || (e < t.creased.size() && t.creased[e])) continue;
        ON_3dVector a = t.faceNormal[size_t(fs[0])], b = t.faceNormal[size_t(fs[1])];
        if (!a.Unitize() || !b.Unitize()) continue;
        const double deg = std::acos(std::clamp(a * b, -1.0, 1.0)) * 180.0 / ON_PI;
        for (int v : {t.edges[e].first, t.edges[e].second}) bend[size_t(v)] = std::max(bend[size_t(v)], deg);
    }
    std::vector<double> all;
    for (size_t v = 0; v < t.pts.size(); ++v)
        if (!t.vertexEdges[v].empty()) all.push_back(bend[v]);
    double median = 0;
    if (!all.empty()) {
        std::nth_element(all.begin(), all.begin() + long(all.size() / 2), all.end());
        median = all[all.size() / 2];
    }
    if (typical) *typical = median;
    std::vector<SharpExtraordinary> out;
    for (int v : extraordinary) {
        if (v < 0 || size_t(v) >= t.pts.size()) continue;
        if (bend[size_t(v)] > 25 && bend[size_t(v)] > 2 * median)
            out.push_back({v, int(t.vertexEdges[size_t(v)].size()), bend[size_t(v)], t.pts[size_t(v)]});
    }
    std::sort(out.begin(), out.end(), [](const SharpExtraordinary& a, const SharpExtraordinary& b) { return a.bendDegrees > b.bendDegrees; });
    return out;
}

std::string bridgeCountAdvice(int a, int b)
{
    if (a == b) return {};
    auto regions = [](int n) {
        std::string s;
        if (n < 4 || n % 2) return std::string("no region of four-sided faces has that many");
        const int half = n / 2;  // n + m
        for (int x = 1; x <= half / 2; ++x) s += (s.empty() ? "" : ", or ") + std::to_string(x) + " x " + std::to_string(half - x) + " faces";
        return s;
    };
    std::string s = "the openings have " + std::to_string(a) + " and " + std::to_string(b) +
                    " points round them; four-sided faces only join openings with the same number (a region of n x m faces leaves "
                    "2(n + m) points round it). Take out a region with " + std::to_string(b) + " points on the first side (" + regions(b) +
                    "), or one with " + std::to_string(a) + " on the second (" + regions(a) + ")";
    const int diff = std::abs(a - b);
    if (diff % 2 == 0)
        s += "; or make the smaller region " + std::to_string(diff / 2) + " face" + (diff / 2 == 1 ? "" : "s") + " longer along one side";
    return s;
}

}  // namespace dn

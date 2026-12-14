// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/FlatPanelFrame.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <set>

#include "core/Interrupt.h"
#include "core/Meshing.h"
#include "core/UrbanPlan.h"

namespace dn {

namespace {

// Faces with corners of their own (sharp edges); the mesh's topology still joins them, as the places are the same.
struct Faces {
    ON_Mesh m;
    int put(const ON_3dPoint& p)
    {
        m.SetVertex(m.VertexCount(), p);
        return m.VertexCount() - 1;
    }
    void quad(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, const ON_3dPoint& d)
    {
        const int i = put(a);
        put(b), put(c), put(d);
        m.SetQuad(m.FaceCount(), i, i + 1, i + 2, i + 3);
    }
    void triangle(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c)
    {
        const int i = put(a);
        put(b), put(c);
        m.SetTriangle(m.FaceCount(), i, i + 1, i + 2);
    }
    // low and high anticlockwise seen from the high side.
    void box(const std::array<ON_3dPoint, 4>& low, const std::array<ON_3dPoint, 4>& high)
    {
        quad(high[0], high[1], high[2], high[3]);
        quad(low[3], low[2], low[1], low[0]);
        for (size_t i = 0; i < 4; ++i) quad(low[i], low[(i + 1) % 4], high[(i + 1) % 4], high[i]);
    }
    std::shared_ptr<const ON_Mesh> done()
    {
        if (!m.FaceCount()) return nullptr;
        m.ComputeFaceNormals();
        m.ComputeVertexNormals();
        return std::make_shared<ON_Mesh>(m);
    }
};

// The step from a crossing that stands one unit off every plane meeting there (a fold's mitre): least squares, held a
// little to their mean so that a flat place has an answer too.
ON_3dVector mitre(const std::vector<ON_3dVector>& n)
{
    ON_3dVector mean(0, 0, 0);
    for (const auto& v : n) mean += v;
    if (!mean.Unitize()) return n.front();
    const double hold = 1e-3 * double(n.size());
    double a[3][4] = {};
    for (int i = 0; i < 3; ++i) {
        a[i][i] = hold, a[i][3] = hold * mean[i];
        for (const auto& v : n) {
            for (int j = 0; j < 3; ++j) a[i][j] += v[i] * v[j];
            a[i][3] += v[i];
        }
    }
    for (int i = 0; i < 3; ++i) {
        int best = i;
        for (int j = i + 1; j < 3; ++j)
            if (std::fabs(a[j][i]) > std::fabs(a[best][i])) best = j;
        for (int k = 0; k < 4; ++k) std::swap(a[i][k], a[best][k]);
        for (int j = 0; j < 3; ++j)
            if (j != i) {
                const double f = a[j][i] / a[i][i];
                for (int k = i; k < 4; ++k) a[j][k] -= f * a[i][k];
            }
    }
    ON_3dVector x(a[0][3] / a[0][0], a[1][3] / a[1][1], a[2][3] / a[2][2]);
    if (!x.IsValid() || x * mean <= 0) return mean;
    if (x.Length() > 2.5) x *= 2.5 / x.Length();  // a very sharp point
    return x;
}

// Where the line from p along -n meets the strip's top (two triangles), seen along n.
bool under(const ON_3dPoint& p, const ON_3dVector& n, const std::array<ON_3dPoint, 4>& q, ON_3dPoint& hit)
{
    for (int half = 0; half < 2; ++half) {
        const ON_3dPoint &a = q[0], &b = q[size_t(1 + half)], &c = q[size_t(2 + half)];
        const ON_3dVector z = ON_CrossProduct(b - a, c - a);
        const double den = z * n;
        if (std::fabs(den) <= 1e-12 * z.Length()) continue;
        const ON_3dPoint x = p - (((p - a) * z) / den) * n;
        bool in = true;
        const ON_3dPoint* t[3] = {&a, &b, &c};
        for (int i = 0; i < 3 && in; ++i) in = ON_CrossProduct(*t[(i + 1) % 3] - *t[i], x - *t[i]) * z >= -1e-9 * z.LengthSquared();
        if (!in || (p - x) * n <= 0) continue;
        hit = x;
        return true;
    }
    return false;
}

struct Side {
    ON_3dVector in;  // in its panel's plane, inwards
};

}  // namespace

FlatFrameResult flatFrame(const FlatPanelResult& r, const FlatPanelOptions& p, const FlatFrameOptions& o)
{
    FlatFrameResult f;
    const double s = r.size;
    if (!(s > 0) || r.panels.empty()) return f;
    const double lip = s / 60, foot = s / 30;  // how far the strips reach over a panel, and the frame under it
    f.standoff = o.standoff > 0 ? o.standoff : s / 26;
    f.frameDepth = o.frameDepth > 0 ? o.frameDepth : s / 9;
    f.coverDepth = s / 64;
    f.frameLeast = r.gap + 2 * foot, f.coverLeast = r.gap + 2 * lip;

    // The crossings: where the panels round them have gone, and the way off the surface there.
    const size_t N = r.nodes.size();
    std::vector<ON_3dPoint> node = r.nodes;
    std::vector<std::vector<ON_3dVector>> round(N);
    for (const FlatPanel& x : r.panels)
        for (size_t k = 0; k < 4; ++k) round[size_t(x.node[k])].push_back(x.normal);
    // Where a cut piece on another face comes up to a crossing on an open side, its plane counts too.
    {
        std::map<std::pair<int, int>, int> uses;
        for (const FlatPanel& x : r.panels)
            for (size_t k = 0; k < 4; ++k) ++uses[std::minmax(x.node[k], x.node[(k + 1) % 4])];
        std::set<int> open;
        for (const auto& [e, n] : uses)
            if (n == 1) open.insert({e.first, e.second});
        for (const FlatPanelEdgePiece& x : r.pieces) {
            std::vector<std::vector<ON_3dPoint>> loops;
            ON_BoundingBox box;
            for (const auto& l : x.cell) {
                loops.emplace_back();
                for (const auto& q : l) loops.back().push_back(x.plane.PointAt(q.x, q.y)), box.Set(loops.back().back(), true);
            }
            if (loops.empty()) continue;
            const double near = 0.03 * s;  // a round edge is drawn in short straight lines
            box.Expand(ON_3dVector(near, near, near));
            for (int i : open) {
                if (!box.IsPointIn(node[size_t(i)])) continue;
                bool at = false;
                for (const auto& l : loops)
                    for (size_t k = 0; k < l.size() && !at; ++k) at = ON_Line(l[k], l[(k + 1) % l.size()]).MinimumDistanceTo(node[size_t(i)]) < near;
                if (at) round[size_t(i)].push_back(x.plane.zaxis);
            }
        }
    }
    std::vector<ON_3dVector> off(N, ON_3dVector::ZeroVector);
    for (size_t i = 0; i < N; ++i)
        if (!round[i].empty()) off[i] = mitre(round[i]);

    // The panels on both sides of every edge, and the edges with nothing beyond them (a cut piece is something).
    std::map<std::pair<int, int>, std::vector<std::pair<size_t, size_t>>> edges;
    for (size_t i = 0; i < r.panels.size(); ++i)
        for (size_t k = 0; k < 4; ++k) edges[std::minmax(r.panels[i].node[k], r.panels[i].node[(k + 1) % 4])].push_back({i, k});
    // Whether `other` runs along the middle of `mine`, not only near it: past a corner is not beside.
    auto along = [&](const ON_Line& mine, const ON_Line& other) {
        const ON_3dPoint q = mine.PointAt(0.5);
        double t = 0;
        if (!other.ClosestPointTo(q, &t) || t < -1e-3 || t > 1 + 1e-3) return false;
        return other.PointAt(t).DistanceTo(q) < 0.03 * s && std::fabs(mine.Tangent() * other.Tangent()) > 0.9;
    };
    struct Rim {
        std::vector<ON_Line> lines;
        ON_BoundingBox box;
    };
    std::vector<Rim> rims;
    for (const FlatPanelEdgePiece& x : r.pieces) {
        rims.emplace_back();
        for (const auto& l : x.cell)
            for (size_t k = 0; k < l.size(); ++k) {
                const ON_2dPoint &a = l[k], &b = l[(k + 1) % l.size()];
                rims.back().lines.emplace_back(x.plane.PointAt(a.x, a.y), x.plane.PointAt(b.x, b.y));
                rims.back().box.Set(rims.back().lines.back().from, true), rims.back().box.Set(rims.back().lines.back().to, true);
            }
    }
    auto beside = [&](const ON_Line& mine, size_t but) {  // a piece other than `but` runs along it
        for (size_t k = 0; k < rims.size(); ++k)
            if (k != but && !rims[k].lines.empty() && rims[k].box.MinimumDistanceTo(mine.PointAt(0.5)) < 0.03 * s && std::any_of(rims[k].lines.begin(), rims[k].lines.end(), [&](const ON_Line& l) { return along(mine, l); })) return true;
        return false;
    };
    // How each edge is covered: flat across, level between its two panels; folded along it where they meet at a sharp
    // angle. Twice as far in from an edge with nothing beyond it, so that the border is as wide as the rest.
    struct Across {
        ON_3dVector up = ON_3dVector::ZeroVector;
        bool folded = false;
        double reach = 1;
    };
    std::vector<std::array<Across, 4>> across(r.panels.size());
    std::vector<char> sharp(N, 0);
    for (const auto& [e, at] : edges) {
        Across x;
        for (const auto& [i, k] : at) x.up += r.panels[i].normal;
        if (at.size() == 2) x.folded = r.panels[at[0].first].normal * r.panels[at[1].first].normal < 0.9;
        else if (!beside(ON_Line(node[size_t(e.first)], node[size_t(e.second)]), rims.size())) x.reach = 2;
        else
            x.folded = off[size_t(e.first)].Length() > 1.15;  // it meets a cut piece round a corner
        x.up.Unitize();
        if (x.folded) sharp[size_t(e.first)] = sharp[size_t(e.second)] = 1;
        for (const auto& [i, k] : at) across[i][k] = x;
    }

    // How far off the surface the strips and the frame run at each crossing: clear of every panel there, as flat panels
    // on a twisted surface stand a little above or below it; evened out between the crossings.
    std::vector<double> top(N, f.standoff), deep(N, p.thickness + f.standoff);
    std::vector<double> topNeeds = top, deepNeeds = deep;
    for (const FlatPanel& x : r.panels)
        for (size_t k = 0; k < 4; ++k) {
            const size_t i = size_t(x.node[k]);
            const double up = std::max(0.3, off[i] * x.normal), rise = (x.corner[k] - node[i]) * x.normal;
            topNeeds[i] = std::max(topNeeds[i], (f.standoff + rise) / up);
            deepNeeds[i] = std::max(deepNeeds[i], (f.standoff + p.thickness - rise) / up);
        }
    auto even = [&](std::vector<double>& h, const std::vector<double>& needs) {
        h = needs;
        for (int round_ = 0; round_ < 12; ++round_) {
            std::vector<double> sum(N, 0);
            std::vector<int> n(N, 0);
            for (const auto& [e, at] : edges) {
                const size_t a = size_t(e.first), b = size_t(e.second);
                sum[a] += h[b], sum[b] += h[a], ++n[a], ++n[b];
            }
            for (size_t i = 0; i < N; ++i)
                if (n[i]) h[i] = std::max(needs[i], 0.5 * h[i] + 0.5 * sum[i] / n[i]);
        }
    };
    even(top, topNeeds), even(deep, deepNeeds);
    // `level`: 0 the strips' underside, 1 their face, 2 the frame's top, 3 its back.
    auto height = [&](size_t i, int level) { return level == 0 ? top[i] : level == 1 ? top[i] + f.coverDepth : level == 2 ? -deep[i] : -deep[i] - f.frameDepth; };
    auto outer = [&](size_t i, size_t k, int level) {
        const size_t n = size_t(r.panels[i].node[k]);
        return node[n] + height(n, level) * off[n];
    };

    // Each panel's corners: the step from the crossing that moves the strips' sides in by one, square to the strips as
    // they run. 0: the strips, 1: the frame.
    std::vector<std::array<Side, 4>> side(r.panels.size());
    for (size_t i = 0; i < r.panels.size(); ++i)
        for (size_t k = 0; k < 4; ++k) {
            const FlatPanel& x = r.panels[i];
            side[i][k].in = ON_CrossProduct(x.normal, node[size_t(x.node[(k + 1) % 4])] - node[size_t(x.node[k])]);
            side[i][k].in.Unitize();
        }
    std::array<std::vector<std::array<ON_3dVector, 4>>, 2> way;
    auto steps = [&](int which) {
        auto& out = way[size_t(which)];
        out.resize(r.panels.size());
        const int level = which ? 2 : 1;
        for (size_t i = 0; i < r.panels.size(); ++i) {
            const FlatPanel& x = r.panels[i];
            std::array<ON_3dVector, 4> run, in;
            for (size_t k = 0; k < 4; ++k) {
                run[k] = outer(i, (k + 1) % 4, level) - outer(i, k, level);
                run[k].Unitize();
                in[k] = ON_CrossProduct(across[i][k].folded ? x.normal : across[i][k].up, run[k]);
                if (!in[k].Unitize() || in[k] * side[i][k].in <= 0) in[k] = side[i][k].in;
            }
            for (size_t k = 0; k < 4; ++k) {
                const size_t j = (k + 3) % 4;
                const bool fold = sharp[size_t(x.node[k])];
                ON_3dVector m = fold ? x.normal : off[size_t(x.node[k])];
                m.Unitize();
                // d: in[k] * d and in[j] * d as far as each side goes, m * d the rise of the two strips' middles there.
                const ON_3dVector a = in[k], b = in[j];
                const double det = ON_TripleProduct(a, b, m);
                if (std::fabs(det) < 0.1) {
                    out[i][k] = (a + b) / std::max(0.2, 1 + a * b);
                    continue;
                }
                const ON_3dVector bm = ON_CrossProduct(b, m) / det, ma = ON_CrossProduct(m, a) / det, ab = ON_CrossProduct(a, b) / det;
                ON_3dVector d = across[i][k].reach * bm + across[i][j].reach * ma;
                double ra = across[i][k].reach, rb = across[i][j].reach;
                const double rise = fold ? 0 : 0.5 * ((d * run[k]) * (run[k] * m) + (d * run[j]) * (run[j] * m));
                for (int n = 0; n < 6; ++n) {  // the sides lean a little too: until each is as far off its strip's middle as wanted
                    d = ra * bm + rb * ma + rise * ab;
                    ra *= across[i][k].reach / (d - (d * run[k]) * run[k]).Length();
                    rb *= across[i][j].reach / (d - (d * run[j]) * run[j]).Length();
                }
                out[i][k] = d;
            }
        }
    };
    auto inner = [&](size_t i, size_t k, int level, double w) { return outer(i, k, level) + 0.5 * w * way[level < 2 ? 0 : 1][i][k]; };

    // The widths, and the heights again: a flat strip's sides must clear the panels too where the surface is hollow.
    for (int turn = 0; turn < 5; ++turn) {
        steps(0), steps(1);
        double needCover = f.coverLeast, needFrame = f.frameLeast;
        for (size_t i = 0; i < r.panels.size(); ++i) {
            const FlatPanel& x = r.panels[i];
            for (size_t k = 0; k < 4; ++k)
                for (const ON_3dVector& in : {side[i][k].in, side[i][(k + 3) % 4].in}) {
                    needCover = std::max(needCover, 2 * (lip - (outer(i, k, 0) - x.corner[k]) * in) / std::max(0.05, way[0][i][k] * in));
                    needFrame = std::max(needFrame, 2 * (foot - (outer(i, k, 2) - x.corner[k]) * in) / std::max(0.05, way[1][i][k] * in));
                }
        }
        f.coverNeeds = std::min(needCover, 0.42 * s), f.frameNeeds = std::min(needFrame, 0.42 * s);
        f.coverWidth = o.coverWidth > 0 ? o.coverWidth : f.coverNeeds;
        f.frameWidth = o.frameWidth > 0 ? o.frameWidth : f.frameNeeds;
        bool raised = false;
        for (size_t i = 0; i < r.panels.size(); ++i) {
            const FlatPanel& x = r.panels[i];
            for (size_t k = 0; k < 4; ++k) {
                const size_t n = size_t(x.node[k]);
                const double up = std::max(0.3, off[n] * x.normal), clear = 0.3 * f.standoff;
                const double a = clear - (inner(i, k, 0, f.coverWidth) - x.corner[k]) * x.normal, b = clear + p.thickness + (inner(i, k, 2, f.frameWidth) - x.corner[k]) * x.normal;
                if (a > 1e-6 * s) topNeeds[n] = std::max(topNeeds[n], top[n] + a / up), raised = true;
                if (b > 1e-6 * s) deepNeeds[n] = std::max(deepNeeds[n], deep[n] + b / up), raised = true;
            }
        }
        if (!raised) break;
        even(top, topNeeds), even(deep, deepNeeds);
    }
    steps(0), steps(1);

    // A layer: round each panel a ring from the crossings' lines in to the strips' sides.
    auto fits = [&](size_t i, int h, double w) {
        for (size_t k = 0; k < 4; ++k)
            if ((inner(i, (k + 1) % 4, h, w) - inner(i, k, h, w)) * (node[size_t(r.panels[i].node[(k + 1) % 4])] - node[size_t(r.panels[i].node[k])]) <= 0) return false;
        return true;
    };
    // As made: each strip measured square to its run, at both ends and in the middle.
    auto measured = [&](int level, double w, double& thin, double& wide) {
        thin = 1e300, wide = 0;
        for (const auto& [e, at] : edges)
            for (double t : {0.0, 0.5, 1.0}) {
                double sum = 0;
                bool all = true;
                for (const auto& [i, k] : at) {
                    const size_t l = (k + 1) % 4;
                    all &= fits(i, level, w);
                    const ON_Line middle(outer(i, k, level), outer(i, l, level));
                    const ON_3dPoint q = (1 - t) * inner(i, k, level, w) + t * inner(i, l, level, w);
                    sum += q.DistanceTo(middle.PointAt(((q - middle.from) * middle.Direction()) / middle.Direction().LengthSquared()));
                }
                if (!all || (at.size() == 1 && across[at[0].first][at[0].second].reach < 2)) continue;  // the rest is on the cut piece
                thin = std::min(thin, sum), wide = std::max(wide, sum);
            }
        if (!(wide > 0)) thin = wide = w;
    };
    if (o.covers) measured(1, f.coverWidth, f.coverThin, f.coverWide);
    if (o.frame) measured(2, f.frameWidth, f.frameThin, f.frameWide);
    std::vector<char> hasFrame(r.panels.size(), 0), hasCover(r.panels.size(), 0);
    int leftFrame = 0, leftCover = 0;
    // The edges of a cut piece with nothing beyond them, and the way each runs.
    auto bareEdges = [&](size_t piece, const std::vector<ON_2dPoint>& l, std::vector<char>& bare, std::vector<ON_2dVector>& run) {
        const size_t m = l.size();
        bare.assign(m, 0), run.resize(m);
        for (size_t k = 0; k < m; ++k) {
            const ON_2dPoint &p0 = l[k], &p1 = l[(k + 1) % m];
            const ON_Line mine(r.pieces[piece].plane.PointAt(p0.x, p0.y), r.pieces[piece].plane.PointAt(p1.x, p1.y));
            bool panel = false;
            for (const auto& [ends, at] : edges) {
                if (at.size() != 1) continue;
                if (along(mine, ON_Line(node[size_t(ends.first)], node[size_t(ends.second)]))) panel = true;
            }
            bare[k] = !panel && !beside(mine, piece);
            run[k] = l[(k + 1) % m] - l[k];
            run[k].Unitize();
        }
    };
    // The border closed: a thin wall along every edge with nothing beyond it, its face even with the strips' side, from
    // inside the strip down to the frame (without one, to the panels' backs). Clear of the clips, which stand in the
    // middle of the room between the panels and the edge.
    auto closeEdge = [&](Faces& out, const std::vector<char>& has) {
        std::map<int, std::vector<ON_3dVector>> in;
        double room = 1e300, push = 0;  // how far flat panels stand out past a twisted edge: the wall goes round them, as far out everywhere
        for (const auto& [e, at] : edges) {
            const auto [i, k] = at[0];
            if (at.size() != 1 || across[i][k].reach < 2 || !has[i]) continue;
            const FlatPanel& x = r.panels[i];
            for (size_t c : {k, (k + 1) % 4}) {
                const size_t q = size_t(x.node[c]);
                ON_3dVector up = off[q], inward = side[i][k].in;
                up.Unitize();
                inward = inward - (inward * up) * up;
                if (!inward.Unitize()) inward = side[i][k].in;
                in[x.node[c]].push_back(inward);
                for (double h : {0.0, p.thickness}) push = std::max(push, -(x.corner[c] - h * x.normal - node[q]) * inward);
                room = std::min(room, (x.corner[c] - node[size_t(x.node[c])]) * side[i][k].in);
            }
        }
        if (room > 1e200) room = 0.5 * r.goal;
        const double thick = f.edgeThick = std::clamp(0.22 * room, 0.002 * s, f.coverDepth), into = push > 0 ? f.coverDepth : 0.3 * f.coverDepth;
        if (push > 0) push += 0.5 * thick;
        f.edgeOut = push;
        auto wall = [&](const std::array<ON_3dPoint, 4>& a, const std::array<ON_3dPoint, 4>& b, bool capA, bool capB) {  // sections: outer top, inner top, inner bottom, outer bottom
            for (size_t q = 0; q < 4; ++q) out.quad(a[q], b[q], b[(q + 1) % 4], a[(q + 1) % 4]);
            if (capA) out.quad(a[0], a[1], a[2], a[3]);
            if (capB) out.quad(b[3], b[2], b[1], b[0]);
        };
        auto section = [&](int n) {
            const auto& v = in[n];
            ON_3dVector d = v[0];
            if (v.size() > 1) d = (v[0] + v[1]) / std::max(0.2, 1 + v[0] * v[1]);
            const size_t q = size_t(n);
            const ON_3dPoint high = node[q] + (top[q] + into) * off[q], low = node[q] - (o.frame ? deep[q] : std::max(p.thickness, deep[q] - f.standoff)) * off[q];
            return std::array<ON_3dPoint, 4>{high - push * d, high + thick * d, low + thick * d, low - push * d};
        };
        for (const auto& [e, at] : edges) {
            const auto [i, k] = at[0];
            if (at.size() != 1 || across[i][k].reach < 2 || !has[i]) continue;
            const int a = r.panels[i].node[k], b = r.panels[i].node[(k + 1) % 4];
            wall(section(a), section(b), in[a].size() != 2, in[b].size() != 2);
        }
        for (size_t piece = 0; piece < r.pieces.size(); ++piece) {
            const FlatPanelEdgePiece& x = r.pieces[piece];
            for (size_t n = 0; n < x.cell.size(); ++n) {
                std::vector<ON_2dPoint> l = urban::simplify(x.cell[n], 1e-4 * s);
                if (l.size() < 3) continue;
                if ((urban::signedArea(l) < 0) == (n == 0)) std::reverse(l.begin(), l.end());
                std::vector<char> bare;
                std::vector<ON_2dVector> run;
                bareEdges(piece, l, bare, run);
                const size_t m = l.size();
                const double high = f.standoff + 0.3 * f.coverDepth, low = -(p.thickness + (o.frame ? f.standoff : 0));
                auto at = [&](size_t v) {  // at corner v, between edges v - 1 and v
                    const size_t u = (v + m - 1) % m;
                    const ON_2dVector a(-run[u].y, run[u].x), b(-run[v].y, run[v].x);
                    const ON_2dVector d = !bare[u] ? b : !bare[v] ? a : (a + b) / std::max(0.3, 1 + a * b);
                    const ON_3dPoint o0 = x.plane.PointAt(l[v].x, l[v].y), o1 = x.plane.PointAt(l[v].x + thick * d.x, l[v].y + thick * d.y);
                    return std::array<ON_3dPoint, 4>{o0 + high * x.plane.zaxis, o1 + high * x.plane.zaxis, o1 + low * x.plane.zaxis, o0 + low * x.plane.zaxis};
                };
                for (size_t k = 0; k < m; ++k)
                    if (bare[k]) wall(at(k), at((k + 1) % m), !bare[(k + m - 1) % m], !bare[(k + 1) % m]);
            }
        }
    };
    auto layer = [&](int high, int low, double w, std::vector<char>& has, int& left) {
        const bool lined = high == 1 && o.lining && w > 2.5 * f.coverDepth;
        Faces out;
        std::map<std::pair<int, int>, int> uses;
        for (size_t i = 0; i < r.panels.size(); ++i) {
            has[i] = fits(i, high, w) && fits(i, low, w);
            if (!has[i]) ++left;
            else
                for (size_t k = 0; k < 4; ++k) ++uses[std::minmax(r.panels[i].node[k], r.panels[i].node[(k + 1) % 4])];
        }
        // Twisted strips in four lengths, so that they turn evenly.
        int parts = 1;
        for (size_t i = 0; i < r.panels.size() && parts == 1; ++i)
            for (size_t k = 0; k < 4 && has[i]; ++k) {
                const ON_Plane level(outer(i, k, high), outer(i, (k + 1) % 4, high), inner(i, (k + 1) % 4, high, w));
                if (level.IsValid() && std::fabs(level.DistanceTo(inner(i, k, high, w))) > 1e-4 * s) parts = 4;
            }
        for (size_t i = 0; i < r.panels.size(); ++i) {
            if (!has[i]) continue;
            for (size_t k = 0; k < 4; ++k) {
                const size_t l = (k + 1) % 4;
                const ON_3dPoint x = outer(i, k, high), y = outer(i, l, high), u = inner(i, k, high, w), v = inner(i, l, high, w);
                const ON_3dPoint x0 = outer(i, k, low), y0 = outer(i, l, low), u0 = inner(i, k, low, w), v0 = inner(i, l, low, w);
                const bool border = uses[std::minmax(r.panels[i].node[k], r.panels[i].node[l])] < 2;
                ON_3dPoint q0, q1, q2, q3, u2, v2;  // the lining's back where it leaves the strip, its foot's back and front
                if (lined) {
                    const FlatPanel& p_ = r.panels[i];
                    auto foot_ = [&](const ON_3dPoint& q) { return q - std::max(0.02 * f.standoff, (q - p_.corner[0]) * p_.normal) * p_.normal; };
                    q0 = inner(i, k, low, w - 2 * f.coverDepth), q1 = inner(i, l, low, w - 2 * f.coverDepth);
                    u2 = foot_(u0), v2 = foot_(v0), q2 = foot_(q0), q3 = foot_(q1);
                }
                for (int part = 0; part < parts; ++part) {
                    const double t0 = double(part) / parts, t1 = double(part + 1) / parts;
                    auto on = [](const ON_3dPoint& a, const ON_3dPoint& b, double t) { return t <= 0 ? a : t >= 1 ? b : (1 - t) * a + t * b; };
                    auto mid = [&](const ON_3dPoint& a, const ON_3dPoint& b, double t) { return a.x < b.x || (a.x == b.x && (a.y < b.y || (a.y == b.y && a.z < b.z))) ? on(a, b, t) : on(b, a, 1 - t); };  // the same from both sides
                    const ON_3dPoint a = mid(x, y, t0), b = mid(x, y, t1), c = mid(u, v, t1), d = mid(u, v, t0);
                    const ON_3dPoint a0 = mid(x0, y0, t0), b0 = mid(x0, y0, t1), c0 = mid(u0, v0, t1), d0 = mid(u0, v0, t0);
                    out.quad(a, b, c, d);
                    if (lined) {  // an L: the strip, and its side turned down to the panel
                        const ON_3dPoint c1 = mid(q0, q1, t1), d1 = mid(q0, q1, t0), c2 = mid(u2, v2, t1), d2 = mid(u2, v2, t0), c3 = mid(q2, q3, t1), d3 = mid(q2, q3, t0);
                        out.quad(a0, d1, c1, b0);
                        out.quad(c1, d1, d3, c3);
                        out.quad(d3, d2, c2, c3);
                        out.quad(d, c, c2, d2);
                        if (border) out.quad(b, a, a0, b0);
                        continue;
                    }
                    out.quad(a0, d0, c0, b0);  // folded along the same diagonal, or the back would come through the front
                    out.quad(d, c, c0, d0);
                    if (border) out.quad(b, a, a0, b0);
                }
            }
        }
        auto flat = [&](int level) { return level == 0 ? f.standoff : level == 1 ? f.standoff + f.coverDepth : -(p.thickness + f.standoff) - (level == 3 ? f.frameDepth : 0); };
        const double face = flat(high), back = flat(low);
        // The cut pieces: a band along every edge they have, the trimmed ones too.
        const double eps = 1e-6 * s;
        for (size_t piece = 0; piece < r.pieces.size(); ++piece) {
            const FlatPanelEdgePiece& e = r.pieces[piece];
            if (e.cell.empty()) continue;
            urban::Region whole;
            whole.outer = e.cell[0];
            whole.holes.assign(e.cell.begin() + 1, e.cell.end());
            const std::vector<urban::Region> open = urban::inset(whole, w / 2, eps);
            std::vector<urban::Region> bands;
            if (open.empty()) bands = {whole};
            else {
                std::vector<urban::Seg> segs;
                urban::addSegments(whole.outer, segs);
                for (const auto& h : whole.holes) urban::addSegments(h, segs);
                auto inside = [](const urban::Region& g, const ON_2dPoint& q) {
                    if (!urban::inRing(g.outer, q)) return false;
                    for (const auto& h : g.holes)
                        if (urban::inRing(h, q)) return false;
                    return true;
                };
                for (const auto& g : open) {
                    urban::addSegments(g.outer, segs);
                    for (const auto& h : g.holes) urban::addSegments(h, segs);
                }
                // Along an edge with nothing beyond it the whole width lies on this side.
                std::vector<std::vector<ON_2dPoint>> whole2;
                for (size_t n = 0; n < e.cell.size(); ++n) {
                    std::vector<ON_2dPoint> l = e.cell[n];
                    if ((urban::signedArea(l) < 0) == (n == 0)) std::reverse(l.begin(), l.end());  // the piece on its left
                    const size_t m = l.size();
                    std::vector<char> bare;
                    std::vector<ON_2dVector> run;
                    bareEdges(piece, l, bare, run);
                    auto left = [](const ON_2dVector& v) { return ON_2dVector(-v.y, v.x); };
                    for (size_t k = 0; k < m; ++k) {
                        if (!bare[k]) continue;
                        auto end = [&](const ON_2dPoint& at, size_t other, double out_) {  // the mitre with the next bare edge, else straight on
                            const ON_2dVector a = left(run[k]), b = left(run[other]);
                            if (bare[other] && 1 + a * b > 0.3) return std::pair(at, at + (w / (1 + a * b)) * (a + b));
                            const ON_2dPoint far = at + out_ * w * run[k];
                            return std::pair(far, far + w * a);
                        };
                        const auto [a0, a1] = end(l[k], (k + m - 1) % m, -1);
                        const auto [b0, b1] = end(l[(k + 1) % m], (k + 1) % m, 1);
                        whole2.push_back({a0, b0, b1, a1});
                        if (urban::signedArea(whole2.back()) < 0) std::reverse(whole2.back().begin(), whole2.back().end());
                        urban::addSegments(whole2.back(), segs);
                    }
                }
                bands = urban::regionWhere(segs, eps, [&](const ON_2dPoint& q) {
                    return inside(whole, q) && (std::none_of(open.begin(), open.end(), [&](const auto& g) { return inside(g, q); }) ||
                                                std::any_of(whole2.begin(), whole2.end(), [&](const auto& g) { return urban::inRing(g, q); }));
                });
            }
            if (lined && !open.empty()) {  // the same round a cut piece's opening: a thin wall along its edge, up into the strip
                std::vector<urban::Seg> segs;
                for (const auto& g : bands) urban::addSegments(g, segs);
                for (const auto& l : e.cell) urban::addSegments(l, segs);
                const auto in = [](const urban::Region& g, const ON_2dPoint& q) { return urban::inRing(g.outer, q) && std::none_of(g.holes.begin(), g.holes.end(), [&](const auto& h) { return urban::inRing(h, q); }); };
                const auto openings = urban::regionWhere(segs, eps, [&](const ON_2dPoint& q) { return in(whole, q) && std::none_of(bands.begin(), bands.end(), [&](const auto& g) { return in(g, q); }); });
                const double up = back + 0.4 * f.coverDepth;
                for (const urban::Region& g : openings) {
                    if (g.area() < 1e-4 * s * s) continue;
                    std::vector<std::vector<ON_2dPoint>> loops = {g.outer};
                    loops.insert(loops.end(), g.holes.begin(), g.holes.end());
                    for (size_t n = 0; n < loops.size(); ++n) {
                        std::vector<ON_2dPoint> l = urban::simplify(loops[n], 1e-4 * s);
                        if (l.size() < 3) continue;
                        if ((urban::signedArea(l) < 0) == (n == 0)) std::reverse(l.begin(), l.end());  // the opening on its left
                        const size_t m = l.size();
                        std::vector<ON_2dPoint> o2(m);
                        for (size_t k = 0; k < m; ++k) {
                            ON_2dVector a = l[k] - l[(k + m - 1) % m], b = l[(k + 1) % m] - l[k];
                            a.Unitize(), b.Unitize();
                            const ON_2dVector x(a.y, -a.x), y(b.y, -b.x);
                            o2[k] = l[k] + (f.coverDepth / std::max(0.3, 1 + x * y)) * (x + y);
                        }
                        auto at = [&](const ON_2dPoint& q, double h) { return e.plane.PointAt(q.x, q.y) + h * e.plane.zaxis; };
                        for (size_t k = 0; k < m; ++k) {
                            const size_t j = (k + 1) % m;
                            out.quad(at(l[j], 0), at(l[k], 0), at(l[k], up), at(l[j], up));
                            out.quad(at(o2[k], 0), at(o2[j], 0), at(o2[j], up), at(o2[k], up));
                            out.quad(at(o2[k], up), at(o2[j], up), at(l[j], up), at(l[k], up));
                            out.quad(at(l[k], 0), at(l[j], 0), at(o2[j], 0), at(o2[k], 0));
                        }
                    }
                }
            }
            for (const urban::Region& g : bands) {
                if (g.area() < 1e-6 * s * s) continue;
                std::vector<ON_2dPoint> points;
                std::vector<ON_2dPoint> ring = urban::simplify(g.outer, 1e-5 * s);
                if (urban::signedArea(ring) < 0) std::reverse(ring.begin(), ring.end());
                std::vector<std::vector<ON_2dPoint>> holes;
                for (const auto& h : g.holes) {
                    holes.push_back(urban::simplify(h, 1e-5 * s));
                    if (urban::signedArea(holes.back()) > 0) std::reverse(holes.back().begin(), holes.back().end());
                }
                const auto tris = triangulatePolygon(ring, holes, points);
                auto at = [&](const ON_2dPoint& q, double h) { return e.plane.PointAt(q.x, q.y) + h * e.plane.zaxis; };
                for (const auto& t : tris) {
                    const ON_2dPoint &a = points[size_t(t[0])], &b = points[size_t(t[1])], &c = points[size_t(t[2])];
                    out.triangle(at(a, face), at(b, face), at(c, face));
                    out.triangle(at(c, back), at(b, back), at(a, back));
                }
                holes.push_back(ring);
                for (const auto& l : holes)
                    for (size_t i = 0; i < l.size(); ++i) {
                        const ON_2dPoint &a = l[i], &b = l[(i + 1) % l.size()];
                        out.quad(at(a, back), at(b, back), at(b, face), at(a, face));
                    }
            }
        }
        if (high == 1 && o.edge) closeEdge(out, has);
        return out.done();
    };
    if (o.frame) f.frame = layer(2, 3, f.frameWidth, hasFrame, leftFrame);
    if (o.covers) f.covers = layer(1, 0, f.coverWidth, hasCover, leftCover);
    f.leftOut = std::max(leftFrame, leftCover);

    // Panel sides with an edge in sight.
    {
        auto look = [&](int h, double w, std::vector<FlatFrameResult::PanelSide>& out) {
            for (size_t i = 0; i < r.panels.size(); ++i)
                for (size_t k = 0; k < 4; ++k) {
                    const ON_3dVector& in = side[i][k].in;
                    const double a = (inner(i, k, h, w) - r.panels[i].corner[k]) * in, b = (inner(i, (k + 1) % 4, h, w) - r.panels[i].corner[(k + 1) % 4]) * in;
                    if (std::min(a, b) < 1e-6 * s) out.push_back({int(i), int(k)});
                }
        };
        if (o.covers || !o.frame) look(0, f.coverWidth, f.coverBare);
        if (o.frame) look(2, f.frameWidth, f.frameBare);
        f.bare = int(o.covers || !o.frame ? f.coverBare.size() : f.frameBare.size());
    }
    if (!o.fixings || !o.frame) return f;

    // ---- fixings
    Faces fix;
    for (size_t i = 0; i < r.panels.size(); ++i) {
        const FlatPanel& x = r.panels[i];
        for (size_t k = 0; k < 4; ++k) {
            const size_t l = (k + 1) % 4;
            const std::array<ON_3dPoint, 4> strip = {outer(i, k, 2), outer(i, l, 2), inner(i, l, 2, f.frameWidth), inner(i, k, 2, f.frameWidth)};
            ON_3dVector t = x.corner[l] - x.corner[k];
            const double length = t.Length();
            if (!t.Unitize()) continue;
            const ON_3dVector in = ON_CrossProduct(x.normal, t);
            bool done = false;
            for (double along : {0.5, 0.35, 0.65, 0.2, 0.8}) {
                const ON_3dPoint at = x.corner[k] + along * length * t;
                // Between the panel's edge, or the frame's own side where a fold puts it farther in, and the frame's inner side.
                const double from = std::max(0.0, ((1 - along) * strip[0] + along * strip[1] - at) * in), to = ((1 - along) * strip[3] + along * strip[2] - at) * in;
                const double reach = to - from;
                if (!hasFrame[i] || reach < 0.004 * s) continue;
                const double half = std::min(0.3 * reach, 0.02 * s);  // its width across the frame; twice that along it
                std::array<ON_3dPoint, 4> high, low;
                bool good = true;
                const double us[4] = {-2, 2, 2, -2}, vs[4] = {-1, -1, 1, 1};
                for (size_t q = 0; q < 4 && good; ++q) {
                    high[q] = at + us[q] * half * t + (from + 0.5 * reach + vs[q] * half) * in - p.thickness * x.normal;
                    good = under(high[q], x.normal, strip, low[q]);
                }
                if (!good) continue;
                for (auto& q : low) q -= 0.1 * f.frameDepth * x.normal;  // the frame turns a little between its ends
                fix.box(low, high);
                ++f.pads;
                done = true;
                break;
            }
            if (!done) ++f.missing;
        }
    }
    for (const FlatPanelEdgePiece& e : r.pieces) {
        const double reach = 0.5 * (f.frameWidth - r.goal), half = std::min(0.3 * reach, 0.02 * s);
        if (half <= 0.001 * s) continue;
        for (const auto& l : e.loops)
            for (size_t i = 0; i < l.size(); ++i) {
                ON_2dVector t = l[(i + 1) % l.size()] - l[i];
                const double length = t.Length();
                if (length < 8 * half || length < 0.15 * s || !t.Unitize()) continue;
                const ON_2dVector in(-t.y, t.x);  // the outline runs anticlockwise, holes clockwise
                std::array<ON_3dPoint, 4> high, low;
                const double us[4] = {-2, 2, 2, -2}, vs[4] = {-1, -1, 1, 1};
                bool good = true;
                for (size_t q = 0; q < 4; ++q) {
                    const ON_2dPoint at = l[i] + (0.5 * length + us[q] * half) * t + (0.5 * reach + vs[q] * half) * in;
                    good &= urban::inRing(e.loops[0], at);
                    for (size_t h = 1; h < e.loops.size(); ++h) good &= !urban::inRing(e.loops[h], at);
                    high[q] = e.plane.PointAt(at.x, at.y) - p.thickness * e.plane.zaxis;
                    low[q] = high[q] - f.standoff * e.plane.zaxis;
                }
                if (good) fix.box(low, high), ++f.pads;
            }
    }
    if (o.covers) {
        for (const auto& [key, at] : edges) {
            const auto [i, k] = at[0];
            const FlatPanel& x = r.panels[i];
            const size_t l = (k + 1) % 4;
            const ON_3dPoint n0 = node[size_t(x.node[k])], n1 = node[size_t(x.node[l])];
            ON_3dVector t = n1 - n0, up = off[size_t(x.node[k])] + off[size_t(x.node[l])];
            if (!t.Unitize()) continue;
            up -= (up * t) * t;
            if (!up.Unitize()) continue;
            const ON_3dVector away = ON_CrossProduct(t, up);  // away from this panel
            const bool both = at.size() == 2;
            bool done = false;
            for (double along : {0.5, 0.33, 0.67, 0.2, 0.8}) {
                if (!hasFrame[i] || !hasCover[i] || (both && (!hasFrame[at[1].first] || !hasCover[at[1].first]))) break;
                // Room at the clip's place: from this panel's edge to the other's, or to the surface's edge. Measured over
                // the clip's length and at both faces of the panels.
                const double reach = 0.05;
                double from = -1e300, to = 1e300;
                const ON_3dPoint mid = (1 - along) * n0 + along * n1;
                for (double d : {-reach, reach})
                    for (double deep : {0.0, p.thickness}) {
                        from = std::max(from, ((1 - along - d) * x.corner[k] + (along + d) * x.corner[l] - deep * x.normal - mid) * away);
                        if (both) {
                            const FlatPanel& y = r.panels[at[1].first];
                            const size_t m = at[1].second, n = (m + 1) % 4;  // runs the other way
                            to = std::min(to, ((1 - along - d) * y.corner[n] + (along + d) * y.corner[m] - deep * y.normal - mid) * away);
                        } else
                            to = std::min(to, 0.0);
                    }
                const double room = to - from;
                if (room < 0.15 * r.gap || room < 1e-4 * s) continue;
                const double half = 0.25 * room, longer = 0.8 * reach * n0.DistanceTo(n1);
                const ON_3dPoint c = mid + (0.5 * (from + to)) * away;
                // Into both strips a little, so that it meets them where they lean.
                auto level = [&](double cover, double frame, bool up_) {
                    double h = 0;
                    for (const auto& [q, part] : {std::pair(size_t(x.node[k]), 1 - along), std::pair(size_t(x.node[l]), along)})
                        h += part * (off[q] * up) * (up_ ? top[q] + cover * f.coverDepth : -deep[q] - frame * f.frameDepth);
                    return h;
                };
                const double high = level(0.15, 0, true), low = level(0, 0.2, false);
                std::array<ON_3dPoint, 4> a, b;
                const double us[4] = {-1, 1, 1, -1}, vs[4] = {1, 1, -1, -1};
                for (size_t q = 0; q < 4; ++q) {
                    const ON_3dPoint e = c + us[q] * longer * t + vs[q] * half * away;
                    b[q] = e + high * up, a[q] = e + low * up;
                }
                // anticlockwise seen from above
                if (ON_CrossProduct(b[1] - b[0], b[3] - b[0]) * up < 0) std::reverse(a.begin(), a.end()), std::reverse(b.begin(), b.end());
                fix.box(a, b);
                ++f.clips;
                done = true;
                break;
            }
            if (!done) ++f.missing;
        }
    }
    f.fixings = fix.done();
    return f;
}

std::vector<FlatPanelPlan> flatPanelPlans(const FlatPanelBase& b, const FlatPanelOptions& p, double gap, const FlatFrameOptions& o, int* tried)
{
    const auto started = std::chrono::steady_clock::now();
    FlatPanelOptions now = p;
    now.gap = gap;
    const FlatPanelResult first = flatPanels(b, now);
    const double size = first.size > 0 ? first.size : flatPanelSize(b, p);
    std::vector<FlatPanelPlan> all;
    FlatFrameOptions plain;  // the widths alone are wanted
    plain.standoff = o.standoff, plain.frameDepth = o.frameDepth;
    for (double scale : {1.0, 0.8, 1.25}) {
        size_t most = 1000000;
        for (int types : {2, 4, 6, 8, 12, 16, 24, 32, 48, 64}) {
            if (interrupted()) return {};
            if (!all.empty() && std::chrono::steady_clock::now() - started > std::chrono::seconds(12)) break;
            if (size_t(types) >= most) break;
            FlatPanelOptions q = now;
            q.types = types, q.maxPanels = p.maxPanels;
            if (scale != 1) q.size = scale * size, q.u = q.v = 0;
            const FlatPanelResult r = flatPanels(b, q);
            if (!r.error.empty() || r.panels.empty()) break;
            most = r.panels.size();
            const FlatFrameResult f = flatFrame(r, q, plain);
            FlatPanelPlan x;
            x.types = int(r.types.size()), x.panels = int(r.panels.size()), x.tight = r.tight;
            x.size = r.size, x.gapMost = r.gapMost, x.frameWidth = f.frameNeeds, x.coverWidth = f.coverNeeds;
            x.passes = !r.tight && f.frameNeeds < 0.4199 * r.size && f.coverNeeds < 0.4199 * r.size && !r.leftOut;
            // Few types first: that is what the command is for.
            x.cost = 0.50 * std::log(std::max(1, x.types)) / std::log(64.0) + 0.15 * (f.frameNeeds / f.frameLeast - 1) + 0.15 * (f.coverNeeds / f.coverLeast - 1) +
                     0.20 * std::fabs(std::log(r.size / size));
            const bool same = std::any_of(all.begin(), all.end(), [&](const auto& y) { return y.types == x.types && y.panels == x.panels; });
            if (!same) all.push_back(x);
            if (x.types < types) break;  // more would change nothing
        }
    }
    if (tried) *tried = int(all.size());
    if (all.empty()) return {};
    std::vector<FlatPanelPlan> good;
    std::copy_if(all.begin(), all.end(), std::back_inserter(good), [](const auto& x) { return x.passes; });
    std::vector<FlatPanelPlan> out;
    auto take = [&](const char* name, const std::vector<FlatPanelPlan>& of, auto less) {
        out.push_back(*std::min_element(of.begin(), of.end(), less));
        out.back().name = name;
    };
    if (good.empty()) {  // none passes: the nearest to it
        take("Best", all, [](const auto& x, const auto& y) { return double(x.tight) / x.panels + 0.2 * x.cost < double(y.tight) / y.panels + 0.2 * y.cost; });
        return out;
    }
    auto cheaper = [](const auto& x, const auto& y) { return x.cost < y.cost; };
    take("Best", good, cheaper);
    take("FewestTypes", good, [&](const auto& x, const auto& y) { return x.types != y.types ? x.types < y.types : cheaper(x, y); });
    take("NarrowestStrips", good, [&](const auto& x, const auto& y) {
        const double a = x.frameWidth + x.coverWidth, c = y.frameWidth + y.coverWidth;
        return a != c ? a < c : cheaper(x, y);
    });
    return out;
}

}  // namespace dn

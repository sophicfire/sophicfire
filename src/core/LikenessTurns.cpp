// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card LIKE-G (docs/commands/likeness.md): where the form turns. On a mesh the candidate lines come from FIT-A's
// feature lines (core/FeatureLines.h: sharp edges, ridges and valleys, relative to the edges round them, so a faceted
// round shows only its two tangent lines). Each is then measured across: the section square to the line through its
// middle, and on it the shortest stretch that holds nine tenths of the turning; its length over the angle is the turn's
// radius (0: a crease). Lines that measure the same turn (a round's two tangent lines) are one turn. Ours is measured
// across the same place: no turn there (missing), a larger radius (softened), a smaller one (sharpened), or its middle
// elsewhere (misplaced); and ours' own turns the reference does not have.
#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <functional>
#include <memory>
#include <map>
#include <set>
#include <tuple>

#include "core/FeatureLines.h"
#include "core/Likeness.h"
#include "core/MeshSubDParts.h"
#include "core/SubDNet.h"

namespace dn {

namespace {

std::string num(double v)
{
    char b[48];
    const double a = std::abs(v);
    std::snprintf(b, sizeof b, a >= 100 ? "%.0f" : "%.3g", std::abs(v) < 1e-12 ? 0.0 : v);
    return b;
}

double diagOf(const TriSoup& s) { return s.box.IsValid() ? s.box.Diagonal().Length() : 1; }

ON_Mesh weldedMesh(const TriSoup& s)
{
    ON_Mesh m;
    const double q = std::max(diagOf(s) * 1e-6, 1e-12);
    std::map<std::tuple<long long, long long, long long>, int> at;
    auto vid = [&](const ON_3dPoint& p) {
        const auto k = std::make_tuple(std::llround(p.x / q), std::llround(p.y / q), std::llround(p.z / q));
        auto it = at.find(k);
        if (it != at.end()) return it->second;
        const int i = m.VertexCount();
        m.SetVertex(i, p);
        at[k] = i;
        return i;
    };
    for (const auto& t : s.tris) {
        const int a = vid(t[0]), b = vid(t[1]), c = vid(t[2]);
        if (a == b || b == c || a == c) continue;
        m.SetTriangle(m.FaceCount(), a, b, c);
    }
    m.ComputeFaceNormals();
    m.ComputeVertexNormals();
    return m;
}

}  // namespace

void indexTriSoup(TriSoup& s, int perSide)
{
    auto g = std::make_shared<TriSoupGrid>();
    if (!s.box.IsValid() || s.tris.empty()) {
        s.grid.reset();
        return;
    }
    const ON_3dVector d = s.box.Diagonal();
    const double longest = std::max({d.x, d.y, d.z, 1e-9});
    g->cell = longest / std::max(perSide, 1);
    g->origin = s.box.m_min;
    g->nx = std::max(1, int(std::ceil(d.x / g->cell)) + 1), g->ny = std::max(1, int(std::ceil(d.y / g->cell)) + 1), g->nz = std::max(1, int(std::ceil(d.z / g->cell)) + 1);
    g->cells.assign(size_t(g->nx) * size_t(g->ny) * size_t(g->nz), {});
    auto ix = [&](double v, double o, int n) { return std::clamp(int(std::floor((v - o) / g->cell)), 0, n - 1); };
    for (int t = 0; t < int(s.tris.size()); ++t) {
        const auto& T = s.tris[size_t(t)];
        double lo[3], hi[3];
        for (int k = 0; k < 3; ++k) lo[k] = std::min({T[0][k], T[1][k], T[2][k]}), hi[k] = std::max({T[0][k], T[1][k], T[2][k]});
        const int x0 = ix(lo[0], g->origin.x, g->nx), x1 = ix(hi[0], g->origin.x, g->nx), y0 = ix(lo[1], g->origin.y, g->ny), y1 = ix(hi[1], g->origin.y, g->ny),
                  z0 = ix(lo[2], g->origin.z, g->nz), z1 = ix(hi[2], g->origin.z, g->nz);
        for (int x = x0; x <= x1; ++x)
            for (int y = y0; y <= y1; ++y)
                for (int z = z0; z <= z1; ++z) g->cells[(size_t(z) * size_t(g->ny) + size_t(y)) * size_t(g->nx) + size_t(x)].push_back(t);
    }
    s.grid = std::move(g);
}

TriSoup withoutSmallParts(const TriSoup& s, double share, int* dropped)
{
    if (dropped) *dropped = 0;
    if (s.tris.empty() || share <= 0) return s;
    const double diag = diagOf(s);
    const double q = std::max(diag * 1e-6, 1e-12);
    using Key = std::tuple<long long, long long, long long>;
    std::map<Key, int> at;
    std::vector<int> parent;
    auto vid = [&](const ON_3dPoint& p) {
        const Key k(std::llround(p.x / q), std::llround(p.y / q), std::llround(p.z / q));
        auto it = at.find(k);
        if (it != at.end()) return it->second;
        const int i = int(parent.size());
        parent.push_back(i);
        at.emplace(k, i);
        return i;
    };
    std::function<int(int)> root = [&](int i) {
        while (parent[size_t(i)] != i) parent[size_t(i)] = parent[size_t(parent[size_t(i)])], i = parent[size_t(i)];
        return i;
    };
    std::vector<int> first(s.tris.size());
    for (size_t t = 0; t < s.tris.size(); ++t) {
        const int a = vid(s.tris[t][0]), b = vid(s.tris[t][1]), c = vid(s.tris[t][2]);
        const int ra = root(a), rb = root(b);
        if (ra != rb) parent[size_t(rb)] = ra;
        const int r2 = root(a), rc = root(c);
        if (r2 != rc) parent[size_t(rc)] = r2;
        first[t] = a;
    }
    std::map<int, ON_BoundingBox> boxes;
    for (size_t t = 0; t < s.tris.size(); ++t) {
        ON_BoundingBox& b = boxes[root(first[t])];
        for (const auto& p : s.tris[t]) b.Set(p, b.IsValid());
    }
    std::set<int> small;
    for (const auto& [r, b] : boxes) {
        const ON_3dVector d = b.Diagonal();
        double e[3] = {std::abs(d.x), std::abs(d.y), std::abs(d.z)};
        std::sort(e, e + 3);
        if (e[1] < share * diag && d.Length() < 4 * share * diag) small.insert(r);
    }
    if (small.empty() || small.size() == boxes.size()) return s;
    TriSoup out;
    for (size_t t = 0; t < s.tris.size(); ++t)
        if (!small.count(root(first[t]))) out.tris.push_back(s.tris[t]);
    for (const auto& tr : out.tris)
        for (const auto& p : tr) out.box.Set(p, out.box.IsValid());
    if (dropped) *dropped = int(small.size());
    return out;
}

TurnSection turnAcross(const TriSoup& s, const ON_3dPoint& p, const ON_3dVector& t0, double window)
{
    TurnSection out;
    ON_3dVector t = t0;
    if (!t.Unitize() || s.tris.empty() || window <= 0) return out;
    const double q = std::max(diagOf(s) * 1e-6, 1e-12);
    using Key = std::tuple<long long, long long, long long>;
    auto key = [&](const ON_3dPoint& x) { return Key(std::llround(x.x / q), std::llround(x.y / q), std::llround(x.z / q)); };
    std::vector<std::pair<ON_3dPoint, ON_3dPoint>> segs;
    auto edgeCut = [&](const ON_3dPoint& A0, const ON_3dPoint& B0) {
        ON_3dPoint A = A0, B = B0;
        if (std::tie(B.x, B.y, B.z) < std::tie(A.x, A.y, A.z)) std::swap(A, B);
        const double da = (A - p) * t, db = (B - p) * t;
        const double f = da / (da - db);
        return A + f * (B - A);
    };
    const double reach = 1.6 * window;
    // Card CAGE3: with the soup's grid, only the triangles in the cells within reach of p (each once).
    std::vector<int> nearTris;
    const TriSoupGrid* g = s.grid.get();
    if (g) {
        auto ix = [&](double v, double o, int n) { return std::clamp(int(std::floor((v - o) / g->cell)), 0, n - 1); };
        const int x0 = ix(p.x - reach, g->origin.x, g->nx), x1 = ix(p.x + reach, g->origin.x, g->nx), y0 = ix(p.y - reach, g->origin.y, g->ny),
                  y1 = ix(p.y + reach, g->origin.y, g->ny), z0 = ix(p.z - reach, g->origin.z, g->nz), z1 = ix(p.z + reach, g->origin.z, g->nz);
        for (int x = x0; x <= x1; ++x)
            for (int y = y0; y <= y1; ++y)
                for (int z = z0; z <= z1; ++z) {
                    // only cells the section's plane passes through
                    const ON_3dPoint c0(g->origin.x + x * g->cell, g->origin.y + y * g->cell, g->origin.z + z * g->cell);
                    const double mid = (c0 + 0.5 * g->cell * ON_3dVector(1, 1, 1) - p) * t;
                    const double half = 0.5 * g->cell * (std::abs(t.x) + std::abs(t.y) + std::abs(t.z));
                    if (std::abs(mid) > half) continue;
                    const auto& cell = g->cells[(size_t(z) * size_t(g->ny) + size_t(y)) * size_t(g->nx) + size_t(x)];
                    nearTris.insert(nearTris.end(), cell.begin(), cell.end());
                }
        std::sort(nearTris.begin(), nearTris.end());
        nearTris.erase(std::unique(nearTris.begin(), nearTris.end()), nearTris.end());
    }
    const size_t count = g ? nearTris.size() : s.tris.size();
    for (size_t ti = 0; ti < count; ++ti) {
        const auto& tr = s.tris[g ? size_t(nearTris[ti]) : ti];
        const double d[3] = {(tr[0] - p) * t, (tr[1] - p) * t, (tr[2] - p) * t};
        const bool pos = d[0] > 0 || d[1] > 0 || d[2] > 0, neg = d[0] < 0 || d[1] < 0 || d[2] < 0;
        if (!pos || !neg) continue;
        std::vector<ON_3dPoint> c;
        for (int i = 0; i < 3; ++i) {
            const int j = (i + 1) % 3;
            if ((d[i] < 0 && d[j] >= 0) || (d[i] >= 0 && d[j] < 0)) c.push_back(edgeCut(tr[size_t(i)], tr[size_t(j)]));
        }
        if (c.size() != 2) continue;
        // only segments near p
        const ON_Line l(c[0], c[1]);
        double u = 0;
        l.ClosestPointTo(p, &u);
        if (l.PointAt(std::clamp(u, 0.0, 1.0)).DistanceTo(p) > reach) continue;
        segs.emplace_back(c[0], c[1]);
    }
    if (segs.empty()) return out;
    // chains
    std::map<Key, std::vector<int>> ends;
    for (int i = 0; i < int(segs.size()); ++i) ends[key(segs[size_t(i)].first)].push_back(i), ends[key(segs[size_t(i)].second)].push_back(i);
    std::vector<bool> used(segs.size(), false);
    std::vector<std::vector<ON_3dPoint>> chains;
    for (int s0 = 0; s0 < int(segs.size()); ++s0) {
        if (used[size_t(s0)]) continue;
        used[size_t(s0)] = true;
        std::vector<ON_3dPoint> ch{segs[size_t(s0)].first, segs[size_t(s0)].second};
        for (int dir = 0; dir < 2; ++dir) {
            for (;;) {
                const ON_3dPoint tip = dir == 0 ? ch.back() : ch.front();
                int next = -1;
                for (int k : ends[key(tip)])
                    if (!used[size_t(k)]) {
                        next = k;
                        break;
                    }
                if (next < 0) break;
                used[size_t(next)] = true;
                const auto& sg = segs[size_t(next)];
                const ON_3dPoint other = key(sg.first) == key(tip) ? sg.second : sg.first;
                if (dir == 0) ch.push_back(other);
                else ch.insert(ch.begin(), other);
            }
        }
        chains.push_back(std::move(ch));
    }
    // the chain nearest p, and its point nearest p
    size_t bc = 0;
    double bd = 1e300, bs = 0;
    for (size_t c = 0; c < chains.size(); ++c) {
        double s = 0;
        for (size_t i = 1; i < chains[c].size(); ++i) {
            const ON_Line l(chains[c][i - 1], chains[c][i]);
            double u = 0;
            l.ClosestPointTo(p, &u);
            u = std::clamp(u, 0.0, 1.0);
            const double d = l.PointAt(u).DistanceTo(p);
            if (d < bd) bd = d, bc = c, bs = s + u * l.Length();
            s += l.Length();
        }
    }
    std::vector<ON_3dPoint> ch0 = chains[bc];
    if (ch0.size() > 3 && key(ch0.front()) == key(ch0.back())) {  // a ring: twice round, the nearest point in the middle
        double total = 0;
        for (size_t i = 1; i < ch0.size(); ++i) total += ch0[i].DistanceTo(ch0[i - 1]);
        const std::vector<ON_3dPoint> once = ch0;
        ch0.insert(ch0.end(), once.begin() + 1, once.end());
        if (bs < 0.5 * total) bs += total;
    }
    out.distance = bd;
    // clipped to the window round the nearest point, in the plane's 2D frame, without tiny segments
    ON_3dVector e1 = ON_CrossProduct(t, std::abs(t.z) < 0.9 ? ON_3dVector(0, 0, 1) : ON_3dVector(1, 0, 0));
    e1.Unitize();
    const ON_3dVector e2 = ON_CrossProduct(t, e1);
    std::vector<ON_3dPoint> P;
    {
        double sa = -bs;
        for (size_t i = 1; i < ch0.size(); ++i) {
            const double segL = ch0[i].DistanceTo(ch0[i - 1]);
            const double sb = sa + segL;
            if (segL > 0 && sb >= -window && sa <= window) {
                const double f0 = std::clamp((-window - sa) / segL, 0.0, 1.0), f1 = std::clamp((window - sa) / segL, 0.0, 1.0);
                if (P.empty()) P.push_back(ch0[i - 1] + f0 * (ch0[i] - ch0[i - 1]));
                P.push_back(ch0[i - 1] + f1 * (ch0[i] - ch0[i - 1]));
            }
            sa = sb;
        }
    }
    std::vector<ON_3dPoint> Q;
    const double tiny = 1e-6 * std::max(window, 1e-9);
    for (const auto& x : P)
        if (Q.empty() || Q.back().DistanceTo(x) > tiny) Q.push_back(x);
    if (Q.size() < 3) return out;
    const int n = int(Q.size());
    std::vector<double> turn(size_t(n), 0), cum(size_t(n), 0);
    for (int i = 1; i + 1 < n; ++i) {
        const ON_3dVector a = Q[size_t(i)] - Q[size_t(i - 1)], b = Q[size_t(i + 1)] - Q[size_t(i)];
        const double ax = a * e1, ay = a * e2, bx = b * e1, by = b * e2;
        turn[size_t(i)] = std::atan2(ax * by - ay * bx, ax * bx + ay * by);
    }
    for (int i = 1; i < n; ++i) cum[size_t(i)] = cum[size_t(i - 1)] + Q[size_t(i)].DistanceTo(Q[size_t(i - 1)]);
    double total = 0;
    for (double x : turn) total += x;
    out.ok = true;
    out.angle = std::abs(total);
    const double sgn = total >= 0 ? 1 : -1;
    if (out.angle < 1e-3) {
        out.radius = 1e300;
        out.centre = Q[size_t(n / 2)];
        return out;
    }
    // the shortest run of corners holding 90 % of the turn
    int ba = 1, bb = n - 2;
    double bestLen = 1e300;
    for (int a = 1; a + 1 < n; ++a) {
        double sum = 0;
        for (int b = a; b + 1 < n; ++b) {
            sum += sgn * turn[size_t(b)];
            if (sum >= 0.9 * out.angle) {
                const double len = cum[size_t(b)] - cum[size_t(a)];
                if (len < bestLen - 1e-12) bestLen = len, ba = a, bb = b;
                break;
            }
        }
    }
    double held = 0;
    for (int i = ba; i <= bb; ++i) held += sgn * turn[size_t(i)];
    // a run of one corner is a crease; else the run's length over its turn (a faceted round's corners lie on its arc,
    // its tangent corners turning half a facet each)
    out.radius = bb > ba && held > 1e-6 ? (cum[size_t(bb)] - cum[size_t(ba)]) / held : 0;
    // the middle: where half of the run's turn is reached
    double acc = 0;
    out.centre = Q[size_t(ba)];
    for (int i = ba; i <= bb; ++i) {
        acc += sgn * turn[size_t(i)];
        if (acc >= 0.5 * held) {
            out.centre = Q[size_t(i)];
            if (i > ba) {
                // between corner i-1 and i in proportion
                const double prev = acc - sgn * turn[size_t(i)];
                const double f = (0.5 * held - prev) / std::max(sgn * turn[size_t(i)], 1e-12);
                out.centre = Q[size_t(i - 1)] + std::clamp(f + 0.0, 0.0, 1.0) * (Q[size_t(i)] - Q[size_t(i - 1)]);
                if (f >= 0.5) out.centre = Q[size_t(i)];
            }
            break;
        }
    }
    const ON_3dVector din = Q[size_t(ba)] - Q[size_t(ba - 1)], dout = Q[size_t(bb + 1)] - Q[size_t(bb)];
    ON_3dVector mid = din / std::max(din.Length(), 1e-12) + dout / std::max(dout.Length(), 1e-12);
    ON_3dVector nrm = ON_CrossProduct(t, mid);
    if (nrm.Unitize()) out.normal = nrm;
    // the window too small: the run reaches its end
    if (ba <= 1 || bb >= n - 2) out.distance = -std::abs(out.distance) - 1e-12;  // flagged: caller may widen
    return out;
}

namespace {

TurnSection measured(const TriSoup& s, const ON_3dPoint& p, const ON_3dVector& t, double& window, double maxWindow)
{
    TurnSection r = turnAcross(s, p, t, window);
    while (r.ok && r.distance < 0 && window * 2 <= maxWindow) {
        // a wider window that turns past a half turn has wrapped round a thin part or a small ring: keep the narrower
        const TurnSection wider = turnAcross(s, p, t, window * 2);
        if (wider.ok && wider.angle > 1.05 * ON_PI) break;
        window *= 2;
        r = wider;
    }
    if (r.distance < 0) r.distance = -r.distance;
    return r;
}

std::string viewOf(const ON_3dVector& t, const ON_3dVector& n, int L)
{
    const int A = L == 0 ? 1 : 0;
    // card CAGEFIX (1): a tall subject's side looks along y, its front along x
    const std::pair<const char*, int> views[3] = {{"side", L == 2 ? 1 : A}, {"top", 2}, {"front", L == 2 ? 0 : L}};
    double best = -1;
    std::string name = "side";
    for (const auto& [nm, ax] : views) {
        ON_3dVector d(0, 0, 0);
        d[ax] = 1;
        const double sc = (1 - std::abs(t * d)) * (0.3 + std::abs(n * d));
        if (sc > best) best = sc, name = nm;
    }
    return name;
}

}  // namespace

std::vector<TurnInfo> findTurns(const TriSoup& s0, int maxTurns, double seconds, int* unmeasured)
{
    std::vector<TurnInfo> out;
    if (unmeasured) *unmeasured = 0;
    if (s0.tris.empty()) return out;
    const auto t0 = std::chrono::steady_clock::now();
    auto late = [&] { return seconds > 0 && std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() > seconds; };
    // Card CAGE3: the sections read the triangles near them only (a grid), not all of them each time.
    TriSoup indexed;
    const TriSoup* sp = &s0;
    if (!s0.grid) {
        indexed = s0;
        indexTriSoup(indexed);
        sp = &indexed;
    }
    const TriSoup& s = *sp;
    const double diag = diagOf(s);
    const ON_Mesh m = weldedMesh(s);
    FeatureLineSettings fs;
    fs.angle = 25, fs.contrast = 1.0, fs.ridges = true, fs.ridgeAngle = 5, fs.minLength = 0.04 * diag, fs.smooth = 2;
    const FeatureLineResult fl = extractFeatureLines(m, fs);
    std::vector<TurnInfo> cands;
    // the longest lines first, so a time limit leaves only the short ones unmeasured
    std::vector<size_t> order(fl.lines.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return fl.lines[a].length > fl.lines[b].length; });
    for (size_t oi = 0; oi < order.size(); ++oi) {
        const auto& line = fl.lines[order[oi]];
        if (line.points.size() < 2) continue;
        if (late()) {
            if (unmeasured) *unmeasured = int(order.size() - oi);
            break;
        }
        // its middle by length, and the direction there
        double total = 0;
        for (size_t i = 1; i < line.points.size(); ++i) total += line.points[i].DistanceTo(line.points[i - 1]);
        double acc = 0;
        size_t k = 1;
        for (; k < line.points.size(); ++k) {
            const double l = line.points[k].DistanceTo(line.points[k - 1]);
            if (acc + l >= 0.5 * total) break;
            acc += l;
        }
        k = std::min(k, line.points.size() - 1);
        const ON_3dPoint mid = line.points[k - 1] + 0.5 * (line.points[k] - line.points[k - 1]);
        const size_t a = k >= 3 ? k - 3 : 0, b = std::min(line.points.size() - 1, k + 2);
        ON_3dVector t = line.points[b] - line.points[a];
        if (!t.Unitize()) continue;
        double w = 0.04 * diag;
        const TurnSection sec = measured(s, mid, t, w, 0.25 * diag);
        // under 8 deg: no turn; past 150 deg: round a thin part (a plate's edge, a small ring), not a turn of the form
        if (!sec.ok || sec.angle * 180 / ON_PI < 8 || sec.angle * 180 / ON_PI > 150) continue;
        TurnInfo ti;
        ti.points = line.points;
        ti.centre = sec.centre;
        ti.tangent = t;
        ti.length = line.length > 0 ? line.length : total;
        ti.angle = sec.angle * 180 / ON_PI;
        ti.radius = sec.radius < 0.002 * diag ? 0 : sec.radius;
        ti.kind = ti.radius == 0 ? "crease" : line.kind == FeatureKind::Valley ? "valley (round)" : "round";
        if (ti.radius == 0 && line.kind == FeatureKind::Valley) ti.kind = "crease (valley)";
        ti.sharpness = ti.angle / 90.0 * (0.01 * diag) / std::max(ti.radius, 0.002 * diag);
        cands.push_back(ti);
        cands.back().view = "";  // set below
        cands.back().tangent = t;
        // keep the section's normal in the name field for now: the view is chosen when kept
        cands.back().view = std::to_string(sec.normal.x) + "," + std::to_string(sec.normal.y) + "," + std::to_string(sec.normal.z);
    }
    std::sort(cands.begin(), cands.end(), [](const TurnInfo& a, const TurnInfo& b) { return a.sharpness * a.length > b.sharpness * b.length; });
    for (auto& c : cands) {
        bool same = false;
        for (auto& k : out) {
            const ON_3dVector d = c.centre - k.centre;
            const ON_3dVector across = d - (d * k.tangent) * k.tangent;
            const double near = std::max({2 * (c.radius + k.radius), 0.03 * diag});
            if (std::abs(c.tangent * k.tangent) > 0.7 && across.Length() < near) {
                same = true;
                if (c.length > k.length) k.points = c.points, k.length = c.length;
                break;
            }
        }
        if (!same) out.push_back(c);
        if (int(out.size()) >= maxTurns) break;
    }
    // the view each is clearest in (x the length; the caller renames by the length axis)
    for (size_t i = 0; i < out.size(); ++i) {
        double nx = 0, ny = 0, nz = 0;
        std::sscanf(out[i].view.c_str(), "%lf,%lf,%lf", &nx, &ny, &nz);
        out[i].view = viewOf(out[i].tangent, ON_3dVector(nx, ny, nz), 0);
        out[i].name = "turn." + std::to_string(i + 1);
    }
    return out;
}

namespace {

// What line ours has near a turn: a crease, a named loop, a tight pair of loops along it.
std::string oursLineAt(const Document& doc, const LikenessRequest& req, const ON_3dPoint& c, const ON_3dVector& t, double reach)
{
    for (ObjectId id : req.ours) {
        const Object* o = doc.find(id);
        const auto* sd = o && o->geometry ? ON_SubD::Cast(o->geometry.get()) : nullptr;
        if (!sd) continue;
        const SubDNumbering num = subdNumbering(*sd);
        auto alongNear = [&](int a, int b, double& dist) {
            const ON_3dPoint A = num.net.pts[size_t(a)], B = num.net.pts[size_t(b)];
            ON_3dVector d = B - A;
            const double len = d.Length();
            if (len <= 0 || std::abs((d / len) * t) < 0.7) return false;
            const ON_3dPoint mid = 0.5 * (A + B);
            const ON_3dVector off = mid - c;
            dist = (off - (off * t) * t).Length();
            return dist < reach;
        };
        double dist = 0;
        for (const auto& cr : num.net.creases)
            if (alongNear(cr.first, cr.second, dist)) return "crease (#" + std::to_string(id) + ")";
        // named loops
        for (const auto& [k, v] : o->userStrings) {
            if (k.rfind("cage.loop.", 0) != 0) continue;
            std::string cur;
            for (char ch : v + ",") {
                if (ch == ',') {
                    if (!cur.empty()) {
                        const int e = std::atoi(cur.c_str());
                        if (e >= 0 && e < int(num.edges.size()) && alongNear(num.edges[size_t(e)].first, num.edges[size_t(e)].second, dist))
                            return "named loop " + k.substr(10) + " (#" + std::to_string(id) + ")";
                    }
                    cur.clear();
                } else {
                    cur += ch;
                }
            }
        }
        // a tight pair: two edges along it much closer together than the net's usual edge
        std::vector<double> lens, near;
        for (const auto& [e, cnt] : num.net.edges()) {
            lens.push_back(num.net.pts[size_t(e.first)].DistanceTo(num.net.pts[size_t(e.second)]));
            if (alongNear(e.first, e.second, dist)) near.push_back(dist);
        }
        if (!lens.empty() && near.size() >= 2) {
            std::nth_element(lens.begin(), lens.begin() + lens.size() / 2, lens.end());
            const double med = lens[lens.size() / 2];
            std::sort(near.begin(), near.end());
            for (size_t i = 1; i < near.size(); ++i)
                if (near[i] - near[i - 1] > 1e-9 && near[i] - near[i - 1] < 0.35 * med) return "tight loop pair (#" + std::to_string(id) + ")";
        }
        return "surface only (no crease, named loop or tight pair there)";
    }
    return "surface only";
}

}  // namespace

void likenessTurns(const Document& doc, const LikenessRequest& req, const TriSoup& ours, const TriSoup& ref0, LikenessResult& R)
{
    // Card CAGE3: a time limit over all of it (the reference's turns, ours, the matching); what it leaves is listed.
    const auto t0 = std::chrono::steady_clock::now();
    auto used = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); };
    const double limit = req.turnsSeconds > 0 ? req.turnsSeconds : 1e9;
    // The reference's small separate parts (a badge, a lens, a plate) have no turns of the form.
    TriSoup ref = withoutSmallParts(ref0, req.smallParts, &R.smallPartsDropped);
    if (R.smallPartsDropped)
        R.notes.push_back("turns: " + std::to_string(R.smallPartsDropped) + " small separate part(s) of the reference left out (under " + num(100 * req.smallParts) +
                          " % of its size; likeness.small_parts sets the share, 0 keeps them)");
    indexTriSoup(ref);
    const double diag = diagOf(ref);
    const int L = R.lengthAxis;
    auto rename = [&](std::vector<TurnInfo>& v) {
        for (auto& t : v) {
            // findTurns named views for x along the length; swap when the length is y
            if (L == 1 && t.view == "side") t.view = "front";
            else if (L == 1 && t.view == "front") t.view = "side";
        }
    };
    int leftRef = 0, leftOurs = 0;
    R.refTurns = findTurns(ref, req.maxTurns, 0.45 * limit, &leftRef);
    rename(R.refTurns);
    if (leftRef) R.turnsNotMeasured.push_back(std::to_string(leftRef) + " of the reference's shorter feature lines (the time limit)");
    // ours: a half mirrored for the comparison (the reference's turns on the other side)
    TriSoup oursAll = ours;
    if (R.halfAxis >= 0) {
        for (const auto& tr : ours.tris) {
            std::array<ON_3dPoint, 3> m = tr;
            for (auto& p : m) p[R.halfAxis] = -p[R.halfAxis];
            oursAll.tris.push_back(m);
        }
        for (const auto& tr : oursAll.tris)
            for (const auto& p : tr) oursAll.box.Set(p, 1);
    }
    indexTriSoup(oursAll);
    R.oursTurns = findTurns(oursAll, 2 * req.maxTurns, std::max(0.5, 0.8 * limit - used()), &leftOurs);
    rename(R.oursTurns);
    if (leftOurs) R.turnsNotMeasured.push_back(std::to_string(leftOurs) + " of ours' shorter feature lines (the time limit): turns only ours has may be missed");
    for (const auto& rt : R.refTurns) {
        if (used() > limit) {
            R.turnsNotMeasured.push_back(rt.name + " (" + rt.kind + ", " + num(rt.angle) + " deg, seen best " + rt.view + "): not compared with ours (the time limit)");
            continue;
        }
        TurnMatch m;
        m.ref = rt;
        double w = std::max(3 * rt.radius, 0.04 * diag);
        const TurnSection s = measured(oursAll, rt.centre, rt.tangent, w, 0.25 * diag);
        const double oursAngle = s.ok ? std::min(s.angle, ON_PI) * 180 / ON_PI : 0;
        m.oursAngle = oursAngle;
        m.oursRadius = s.ok && s.radius < 1e299 ? (s.radius < 0.002 * diag ? 0 : s.radius) : -1;
        const double reach = std::max(0.05 * diag, 2 * rt.radius);
        m.oursLine = oursLineAt(doc, req, rt.centre, rt.tangent, reach);
        if (!s.ok || s.distance > 0.15 * diag) {
            m.status = "missing";
            m.text = rt.name + " (" + rt.kind + ", " + num(rt.angle) + " deg" + (rt.radius > 0 ? ", r " + num(rt.radius) : "") + ", seen best " + rt.view +
                     "): ours has no surface near it";
            m.severity = rt.angle / 90;
        } else if (oursAngle < 0.4 * rt.angle) {
            m.status = "missing";
            m.oursCentre = s.centre;
            m.text = rt.name + " (" + rt.kind + ", " + num(rt.angle) + " deg" + (rt.radius > 0 ? ", r " + num(rt.radius) : "") + ", seen best " + rt.view +
                     "): missing: ours turns only " + num(oursAngle) + " deg there; ours has " + m.oursLine;
            m.severity = rt.angle / 90 * (1 - oursAngle / std::max(rt.angle, 1e-9));
        } else {
            m.oursCentre = s.centre;
            const ON_3dVector d = s.centre - rt.centre;
            m.offset = (d - (d * rt.tangent) * rt.tangent).Length();
            const double dr = std::abs(m.oursRadius - rt.radius);
            const double expected = dr * (1 / std::max(std::cos(0.5 * rt.angle * ON_PI / 180), 0.2) - 1);
            m.offsetShare = m.offset / diag;
            const bool misplaced = m.offset - expected > std::max(0.02 * diag, 0.5 * rt.radius);
            const double slack = 0.003 * diag;
            const bool softer = m.oursRadius > 1.5 * rt.radius + slack, sharper = m.oursRadius < rt.radius / 1.5 - slack;
            m.status = misplaced ? "misplaced" : softer ? "softened" : sharper ? "sharpened" : "matched";
            std::string t = rt.name + " (" + rt.kind + ", " + num(rt.angle) + " deg, seen best " + rt.view + "): " + m.status;
            t += ": radius ours " + num(m.oursRadius) + " / reference " + num(rt.radius);
            if (misplaced || m.offset > slack) t += ", ours' turn " + num(m.offset) + " off (" + num(100 * m.offsetShare) + " % of the size)";
            if (misplaced && (softer || sharper)) t += std::string(", and ") + (softer ? "softened" : "sharpened");
            t += "; ours has " + m.oursLine;
            m.text = t;
            if (misplaced) m.severity = rt.angle / 90 * std::min(1.0, m.offset / (0.05 * diag));
            else if (softer || sharper) m.severity = rt.angle / 90 * std::min(1.0, dr / (0.05 * diag)) * 0.8;
        }
        R.turnMatches.push_back(m);
    }
    std::stable_sort(R.turnMatches.begin(), R.turnMatches.end(), [](const TurnMatch& a, const TurnMatch& b) { return a.severity > b.severity; });
    // ours' turns the reference does not have
    for (const auto& ot : R.oursTurns) {
        bool known = false;
        for (const auto& rt : R.refTurns) {
            const ON_3dVector d = ot.centre - rt.centre;
            if (std::abs(ot.tangent * rt.tangent) > 0.7 && (d - (d * rt.tangent) * rt.tangent).Length() < std::max(0.04 * diag, 2 * (rt.radius + ot.radius)))
                known = true;
        }
        if (known) continue;
        double w = std::max(3 * ot.radius, 0.04 * diag);
        if (used() > limit) {
            R.turnsNotMeasured.push_back("ours' turn near (" + num(ot.centre.x) + ", " + num(ot.centre.y) + ", " + num(ot.centre.z) + "): not looked for on the reference (the time limit)");
            continue;
        }
        const TurnSection s = measured(ref, ot.centre, ot.tangent, w, 0.25 * diag);
        if (s.ok && s.distance < 0.15 * diag && s.angle * 180 / ON_PI >= 0.4 * ot.angle) continue;
        // a half model's own edge on the mirror plane is no turn
        if (R.halfAxis >= 0 && std::abs(ot.centre[R.halfAxis]) < 0.01 * diag && std::abs(ot.tangent[R.halfAxis]) < 0.3) continue;
        R.extraTurns.push_back(ot);
    }
    R.turnsSeconds = used();
}

}  // namespace dn

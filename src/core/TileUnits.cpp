// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The built-in tile units (card TILE-LIB; docs/commands/subd_nodes_tiles.md): low-poly quad cages made in code, our
// own designs from general textile, chain-mail and structural knowledge. Each is made to the seamless rule in
// TileFaces.h: its cuts on the box's four sides match, so tiles weld into one surface that is then smoothed as one.
//
// The makers:
//  - Cage::port: a rectangle on a side, centred at (t, w), the same on whichever side it is made (side coordinates as in
//    TileFaces.h), so the same port on two sides is the same cut.
//  - Cage::tube: a strand along a path whose ends are given ports (or a hub's face) or closed; its rings are carried
//    along the path, the end rings are the ports' points themselves.
//  - Cage::hub: a box whose faces strands start from.
//  - Cage::heightfield: a slab whose top and bottom are functions of (u, v); its cuts are the two edge lines.
//  - Cage::ringPlate: a plate between an outer loop (on the sides, with corner cut-outs) and a hole.
// Every unit is oriented (faces outward) and its points on the sides snapped exactly onto them at the end.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <deque>
#include <functional>
#include <map>
#include <mutex>

#include "core/SubDNet.h"
#include "core/TileFaces.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn {

namespace {

using Loop = std::vector<int>;
using Fn2 = std::function<double(double, double)>;
constexpr double kPi = 3.14159265358979323846;

ON_3dPoint P(double x, double y, double z) { return ON_3dPoint(x, y, z); }
ON_2dPoint Q(double x, double y) { return ON_2dPoint(x, y); }

// A point on side s at (t, w), `depth` in from it.
ON_3dPoint sidePoint(int s, double t, double w, double depth = 0)
{
    switch (s & 3) {
    case 0: return P(t, depth, w);
    case 1: return P(1 - depth, t, w);
    case 2: return P(1 - t, 1 - depth, w);
    default: return P(depth, 1 - t, w);
    }
}
// Into the box from side s; along its t.
ON_3dVector sideIn(int s)
{
    static const ON_3dVector d[] = {ON_3dVector(0, 1, 0), ON_3dVector(-1, 0, 0), ON_3dVector(0, -1, 0), ON_3dVector(1, 0, 0)};
    return d[s & 3];
}
ON_3dVector sideAlong(int s)
{
    static const ON_3dVector d[] = {ON_3dVector(1, 0, 0), ON_3dVector(0, 1, 0), ON_3dVector(-1, 0, 0), ON_3dVector(0, -1, 0)};
    return d[s & 3];
}

struct Cage {
    ON_Mesh m;
    bool keepOrientation = false;  // faces made the right way round already (orient() would get open sheets wrong)

    int v(const ON_3dPoint& p)
    {
        m.m_V.Append(ON_3fPoint(p));
        return m.m_V.Count() - 1;
    }
    ON_3dPoint at(int i) const { return ON_3dPoint(m.m_V[i]); }
    void quad(int a, int b, int c, int d)
    {
        ON_MeshFace f;
        f.vi[0] = a, f.vi[1] = b, f.vi[2] = c, f.vi[3] = d;
        m.m_F.Append(f);
    }
    void tri(int a, int b, int c) { quad(a, b, c, c); }
    // A loop closed by quads (an even count, paired from its two ends) or a fan.
    void closeLoop(const Loop& L)
    {
        const size_t n = L.size();
        if (n == 3) return tri(L[0], L[1], L[2]);
        if (n == 4) return quad(L[0], L[1], L[2], L[3]);
        if (n % 2 == 0) {
            // A rectangle's loop: bottom row 0..h-1, top row back: quads across.
            const size_t h = n / 2;
            for (size_t i = 0; i + 1 < h; ++i) quad(L[i], L[i + 1], L[n - 2 - i], L[n - 1 - i]);
            return;
        }
        ON_3dPoint c(0, 0, 0);
        for (int i : L) c += at(i);
        const int ci = v(c / double(n));
        for (size_t i = 0; i < n; ++i) tri(L[i], L[(i + 1) % n], ci);
    }

    // A rectangle on side s: t in tc +- ht, w in wc +- hw, `nt` spans along t (the loop: bottom left to right, top
    // right to left).
    Loop port(int s, double tc, double wc, double ht, double hw, int nt = 1, double depth = 0)
    {
        Loop L;
        for (int i = 0; i <= nt; ++i) L.push_back(v(sidePoint(s, tc - ht + 2 * ht * i / nt, wc - hw, depth)));
        for (int i = nt; i >= 0; --i) L.push_back(v(sidePoint(s, tc - ht + 2 * ht * i / nt, wc + hw, depth)));
        return L;
    }

    // A strand along `path` with a rectangular section (half width hw across, half height hh up, `nt` spans across);
    // its ends are the loops `a` and `b` (the same count of points as the section) or closed when empty.
    void tube(const std::vector<ON_3dPoint>& path, double hw, double hh, int nt, const Loop& a, const Loop& b, bool closedPath = false)
    {
        const size_t n = path.size();
        if (n < 2) return;
        std::vector<ON_2dPoint> sec;
        for (int i = 0; i <= nt; ++i) sec.emplace_back(-hw + 2 * hw * i / nt, -hh);
        for (int i = nt; i >= 0; --i) sec.emplace_back(-hw + 2 * hw * i / nt, hh);
        const size_t ns = sec.size();
        // Frames: across = up x tangent (up: z, or x for a strand standing up), carried along without turning.
        std::vector<ON_3dVector> T(n), N(n), B(n);
        for (size_t i = 0; i < n; ++i) {
            ON_3dVector t;
            if (closedPath) t = path[(i + 1) % n] - path[(i + n - 1) % n];
            else if (i == 0) t = path[1] - path[0];
            else if (i == n - 1) t = path[n - 1] - path[n - 2];
            else t = path[i + 1] - path[i - 1];
            t.Unitize();
            T[i] = t;
        }
        {
            const ON_3dVector up = std::fabs(T[0].z) < 0.8 ? ON_3dVector::ZAxis : ON_3dVector::XAxis;
            N[0] = ON_CrossProduct(up, T[0]);
            N[0].Unitize();
            for (size_t i = 1; i < n; ++i) {
                ON_3dVector x = N[i - 1] - (N[i - 1] * T[i]) * T[i];
                if (!x.Unitize()) x = N[i - 1];
                N[i] = x;
            }
            if (closedPath) {
                ON_3dVector last = N[n - 1] - (N[n - 1] * T[0]) * T[0];
                last.Unitize();
                const ON_3dVector b0 = ON_CrossProduct(T[0], N[0]);
                const double twist = std::atan2(last * b0, last * N[0]);
                for (size_t i = 0; i < n; ++i) {
                    const double ang = -twist * double(i) / double(n);
                    const ON_3dVector bb = ON_CrossProduct(T[i], N[i]);
                    N[i] = std::cos(ang) * N[i] + std::sin(ang) * bb;
                }
            }
            for (size_t i = 0; i < n; ++i) B[i] = ON_CrossProduct(T[i], N[i]);
        }
        std::vector<Loop> rings(n);
        for (size_t i = 0; i < n; ++i) {
            const Loop* given = closedPath ? nullptr : (i == 0 && !a.empty() ? &a : (i == n - 1 && !b.empty() ? &b : nullptr));
            std::vector<ON_3dPoint> want;
            for (const auto& q : sec) want.push_back(path[i] + q.x * N[i] + q.y * B[i]);
            if (given && given->size() == ns) {
                rings[i] = matched(*given, want);
            } else {
                for (const auto& p : want) rings[i].push_back(v(p));
            }
        }
        const size_t segs = closedPath ? n : n - 1;
        for (size_t i = 0; i < segs; ++i) {
            const size_t i2 = (i + 1) % n;
            for (size_t j = 0; j < ns; ++j) {
                const size_t j2 = (j + 1) % ns;
                quad(rings[i][j], rings[i][j2], rings[i2][j2], rings[i2][j]);
            }
        }
        if (!closedPath) {
            if (a.empty()) closeLoop(rings[0]);
            if (b.empty()) closeLoop(rings[n - 1]);
        }
    }
    // The given loop's points in the order that best follows `want` (a turn round the loop, either way).
    Loop matched(const Loop& given, const std::vector<ON_3dPoint>& want) const
    {
        const size_t n = given.size();
        double best = 1e300;
        Loop out = given;
        const int ni = int(n);
        for (int dir : {1, -1})
            for (int k = 0; k < ni; ++k) {
                auto idx = [&](int j) { return size_t(((k + dir * j) % ni + ni) % ni); };
                double cost = 0;
                for (int j = 0; j < ni; ++j) cost += at(given[idx(j)]).DistanceTo(want[size_t(j)]);
                if (cost < best) {
                    best = cost;
                    for (int j = 0; j < ni; ++j) out[size_t(j)] = given[idx(j)];
                }
            }
        return out;
    }

    // A box centred at c, half sizes (hx, hy, hz), turned `turn` radians about z; faces 0..3 its sides (towards +x,
    // +y, -x, -y before turning), 4 top, 5 bottom. Faces listed in `open` are left out (strands start from their
    // loops). Each loop runs anticlockwise seen from outside, its first point lower left.
    std::array<Loop, 6> hub(const ON_3dPoint& c, double hx, double hy, double hz, std::initializer_list<int> open, double turn = 0)
    {
        const double ca = std::cos(turn), sa = std::sin(turn);
        int p[8];
        for (int k = 0; k < 8; ++k) {
            const double x = (k & 1 ? hx : -hx), y = (k & 2 ? hy : -hy), z = (k & 4 ? hz : -hz);
            p[k] = v(P(c.x + x * ca - y * sa, c.y + x * sa + y * ca, c.z + z));
        }
        std::array<Loop, 6> L = {Loop{p[1], p[3], p[7], p[5]}, Loop{p[3], p[2], p[6], p[7]}, Loop{p[2], p[0], p[4], p[6]},
                                 Loop{p[0], p[1], p[5], p[4]}, Loop{p[4], p[5], p[7], p[6]}, Loop{p[0], p[2], p[3], p[1]}};
        for (int f = 0; f < 6; ++f)
            if (std::find(open.begin(), open.end(), f) == open.end()) quad(L[size_t(f)][0], L[size_t(f)][1], L[size_t(f)][2], L[size_t(f)][3]);
        return L;
    }

    // A slab over the whole face: top and bottom heights as functions of (u, v), on a grid with the given lines (the
    // same across u and v, symmetric about 0.5, so the cuts match on every side).
    void heightfield(const std::vector<double>& lines, const Fn2& top, const Fn2& bottom)
    {
        keepOrientation = true;
        const size_t n = lines.size();
        std::vector<int> T(n * n), Bt(n * n);
        for (size_t j = 0; j < n; ++j)
            for (size_t i = 0; i < n; ++i) {
                const double u = lines[i], w = lines[j];
                T[j * n + i] = v(P(u, w, top(u, w)));
                Bt[j * n + i] = v(P(u, w, bottom(u, w)));
            }
        for (size_t j = 0; j + 1 < n; ++j)
            for (size_t i = 0; i + 1 < n; ++i) {
                const size_t a = j * n + i, b = a + 1, c = a + n + 1, d = a + n;
                quad(T[a], T[b], T[c], T[d]);
                quad(Bt[a], Bt[d], Bt[c], Bt[b]);
            }
    }

    // A plate from zb to zt between an outer loop and a hole (the same count of points, anticlockwise seen from above).
    // The outer loop's edges along a side are the cut (no wall); its other edges get a wall. `rim` (0..1) puts a
    // support loop that far from the outer loop towards the hole, so the hole's edge stays crisp when smoothed.
    // `seamY` (when 0..1) is a line y = seamY across the face where two rows of plate are joined: no wall there either.
    void ringPlate(const std::vector<ON_2dPoint>& outer, const std::vector<ON_2dPoint>& hole, double zb, double zt, double rim = 0.8, double seamY = -1)
    {
        const size_t n = outer.size();
        const double e = std::min(0.04, (zt - zb) * 0.15);
        // The profile from the top outer loop over the hole's edge, down its wall and back under: (s, z).
        const std::vector<ON_2dPoint> prof = {ON_2dPoint(0, zt),     ON_2dPoint(rim, zt), ON_2dPoint(1, zt),   ON_2dPoint(1, zt - e),
                                              ON_2dPoint(1, zb + e), ON_2dPoint(1, zb),   ON_2dPoint(rim, zb), ON_2dPoint(0, zb)};
        std::vector<Loop> rings;
        for (const auto& pr : prof) {
            Loop L;
            for (size_t k = 0; k < n; ++k) {
                const ON_2dPoint q = outer[k] + pr.x * (hole[k] - outer[k]);
                L.push_back(v(P(q.x, q.y, pr.y)));
            }
            rings.push_back(L);
        }
        for (size_t r = 0; r + 1 < rings.size(); ++r)
            for (size_t k = 0; k < n; ++k) {
                const size_t k2 = (k + 1) % n;
                quad(rings[r][k], rings[r + 1][k], rings[r + 1][k2], rings[r][k2]);
            }
        // Walls along the outer loop where it leaves the sides (corner cut-outs).
        const Loop& top = rings.front();
        const Loop& bot = rings.back();
        auto onSameSide = [&](const ON_2dPoint& a, const ON_2dPoint& b) {
            const double t = 1e-9;
            return (std::fabs(a.y - seamY) < t && std::fabs(b.y - seamY) < t) || (std::fabs(a.y) < t && std::fabs(b.y) < t) || (std::fabs(a.x - 1) < t && std::fabs(b.x - 1) < t) ||
                   (std::fabs(a.y - 1) < t && std::fabs(b.y - 1) < t) || (std::fabs(a.x) < t && std::fabs(b.x) < t);
        };
        for (size_t k = 0; k < n; ++k) {
            const size_t k2 = (k + 1) % n;
            if (onSameSide(outer[k], outer[k2])) continue;
            quad(top[k], top[k2], bot[k2], bot[k]);
        }
    }

    // Done: points on the sides snapped exactly onto them, faces turned one way round each piece and outward.
    ON_Mesh finish()
    {
        weldMeshPoints(m, 1e-9);
        for (int i = 0; i < m.m_V.Count(); ++i) {
            ON_3fPoint& p = m.m_V[i];
            for (float* c : {&p.x, &p.y, &p.z}) {
                if (std::fabs(*c) < 1e-5f) *c = 0.0f;
                if (std::fabs(*c - 1.0f) < 1e-5f) *c = 1.0f;
            }
        }
        if (!keepOrientation) orient();
        m.ComputeVertexNormals();
        m.Compact();
        return m;
    }

    // Faces made to run the same way round across each piece's edges, then each piece turned outward (the faces
    // round its point furthest along a slanted direction face that way).
    void orient()
    {
        const int nf = m.m_F.Count();
        std::map<std::pair<int, int>, std::vector<int>> byEdge;
        auto loopOf = [&](int f) {
            const ON_MeshFace& F = m.m_F[f];
            return F.IsQuad() ? std::vector<int>{F.vi[0], F.vi[1], F.vi[2], F.vi[3]} : std::vector<int>{F.vi[0], F.vi[1], F.vi[2]};
        };
        for (int f = 0; f < nf; ++f) {
            const auto L = loopOf(f);
            for (size_t k = 0; k < L.size(); ++k) byEdge[SubDNet::key(L[k], L[(k + 1) % L.size()])].push_back(f);
        }
        auto runs = [&](int f, int a, int b) {
            const auto L = loopOf(f);
            for (size_t k = 0; k < L.size(); ++k)
                if (L[k] == a && L[(k + 1) % L.size()] == b) return true;
            return false;
        };
        auto flip = [&](int f) {
            ON_MeshFace& F = m.m_F[f];
            if (F.IsQuad()) std::swap(F.vi[1], F.vi[3]);
            else std::swap(F.vi[1], F.vi[2]), F.vi[3] = F.vi[2];
        };
        std::vector<int> piece(size_t(nf), -1);
        int pieces = 0;
        for (int s = 0; s < nf; ++s) {
            if (piece[size_t(s)] >= 0) continue;
            piece[size_t(s)] = pieces;
            std::deque<int> q{s};
            while (!q.empty()) {
                const int f = q.front();
                q.pop_front();
                const auto L = loopOf(f);
                for (size_t k = 0; k < L.size(); ++k) {
                    const int a = L[k], b = L[(k + 1) % L.size()];
                    const auto& fs = byEdge[SubDNet::key(a, b)];
                    if (fs.size() != 2) continue;
                    const int g = fs[0] == f ? fs[1] : fs[0];
                    if (piece[size_t(g)] >= 0) continue;
                    piece[size_t(g)] = pieces;
                    if (runs(g, a, b)) flip(g);  // a neighbour runs the shared edge the other way
                    q.push_back(g);
                }
            }
            ++pieces;
        }
        const ON_3dVector dir(0.31, 0.27, 0.91);
        for (int pc = 0; pc < pieces; ++pc) {
            int far = -1;
            double best = -1e300;
            for (int f = 0; f < nf; ++f)
                if (piece[size_t(f)] == pc)
                    for (int i : loopOf(f))
                        if (const double d = ON_3dVector(at(i)) * dir; d > best) best = d, far = i;
            ON_3dVector sum(0, 0, 0);
            for (int f = 0; f < nf; ++f) {
                if (piece[size_t(f)] != pc) continue;
                const auto L = loopOf(f);
                if (std::find(L.begin(), L.end(), far) == L.end()) continue;
                ON_3dVector nn(0, 0, 0);
                for (size_t k = 0; k < L.size(); ++k) {
                    const ON_3dPoint a = at(L[k]), b = at(L[(k + 1) % L.size()]);
                    nn.x += (a.y - b.y) * (a.z + b.z), nn.y += (a.z - b.z) * (a.x + b.x), nn.z += (a.x - b.x) * (a.y + b.y);
                }
                sum += nn;
            }
            if (sum * dir < 0)
                for (int f = 0; f < nf; ++f)
                    if (piece[size_t(f)] == pc) flip(f);
        }
    }
};

std::vector<double> evenLines(int n)
{
    std::vector<double> l;
    for (int i = 0; i <= n; ++i) l.push_back(double(i) / n);
    return l;
}
double smooth01(double x) { return x <= 0 ? 0 : x >= 1 ? 1 : x * x * (3 - 2 * x); }
// Distance to the nearest side.
double toSide(double u, double v) { return std::min(std::min(u, 1 - u), std::min(v, 1 - v)); }

// ---- weaves: strands from a port on one side to the port on the opposite side

struct Strand {
    int fromSide;    // 3: along u (from x = 0 to x = 1); 0: along v (from y = 0 to y = 1)
    double at;       // its v (along u) or u (along v)
    std::function<double(double)> z;  // its height along its run (0..1)
};
void weave(Cage& c, const std::vector<Strand>& strands, double hw, double hh, int nt, int samples = 24)
{
    for (const Strand& s : strands) {
        std::vector<ON_3dPoint> path;
        for (int i = 0; i <= samples; ++i) {
            const double r = double(i) / samples;
            path.push_back(s.fromSide == 3 ? P(r, s.at, s.z(r)) : P(s.at, r, s.z(r)));
        }
        // Side 3's t runs down y, side 0's along x; the far sides the other way.
        const Loop a = s.fromSide == 3 ? c.port(3, 1 - s.at, s.z(0), hw, hh, nt) : c.port(0, s.at, s.z(0), hw, hh, nt);
        const Loop b = s.fromSide == 3 ? c.port(1, s.at, s.z(1), hw, hh, nt) : c.port(2, 1 - s.at, s.z(1), hw, hh, nt);
        c.tube(path, hw, hh, nt, a, b);
    }
}

// The two-by-two plain weave in one face: over and under at four crossings, every strand at mid-height at the sides.
void plainWeave(Cage& c, double hw, double hh, double amp, int nt, std::vector<double> u1 = {0.25}, std::vector<double> u2 = {0.75})
{
    std::vector<Strand> s;
    const auto up = [amp](double r) { return 0.5 + amp * std::sin(2 * kPi * r); };
    const auto down = [amp](double r) { return 0.5 - amp * std::sin(2 * kPi * r); };
    for (double a : u1) {
        s.push_back({3, a, up});
        s.push_back({0, a, down});
    }
    for (double a : u2) {
        s.push_back({3, a, down});
        s.push_back({0, a, up});
    }
    weave(c, s, hw, hh, nt, 16);
}

// A quarter path round a corner of the face, from the middle of one side to the middle of the next.
std::vector<ON_3dPoint> cornerArc(double cx, double cy, double a0, double r, double z, int n)
{
    std::vector<ON_3dPoint> p;
    for (int i = 0; i <= n; ++i) {
        const double a = a0 + kPi / 2 * i / n;
        p.push_back(P(cx + r * std::cos(a), cy + r * std::sin(a), z));
    }
    return p;
}
// A cubic Bezier sampled.
std::vector<ON_3dPoint> bezier(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, const ON_3dPoint& d, int n)
{
    std::vector<ON_3dPoint> p;
    for (int i = 0; i <= n; ++i) {
        const double t = double(i) / n, s = 1 - t;
        p.push_back(s * s * s * a + 3 * s * s * t * b + 3 * s * t * t * c + t * t * t * d);
    }
    return p;
}
ON_3dPoint loopCentre(const Cage& c, const Loop& L)
{
    ON_3dPoint m(0, 0, 0);
    for (int i : L) m += c.at(i);
    return m / double(L.size());
}

// A diamond of strands round the four corners between half-hubs in the middles of the sides (expanded mesh, octet
// chords). Gives the half-hubs' inner faces (towards the middle of the face).
std::array<Loop, 4> sideHubDiamond(Cage& c, double hs, double hz, double z, double handle, bool innerOpen)
{
    std::array<Loop, 4> inner;
    std::array<std::array<Loop, 6>, 4> hubs;
    for (int s = 0; s < 4; ++s) {
        // A half-hub: from the side (its port) in to depth 2 hs.
        const ON_3dPoint centre = sidePoint(s, 0.5, z, hs);
        const double turn = std::atan2(sideIn(s).y, sideIn(s).x);  // its +x face looks into the box
        // (Two calls: a list kept in a variable points at numbers already gone. Found by the Linux tests, 2026-12-31.)
        hubs[size_t(s)] = innerOpen ? c.hub(centre, hs, hs, hz, {0, 1, 2, 3}, turn) : c.hub(centre, hs, hs, hz, {1, 2, 3}, turn);
        inner[size_t(s)] = hubs[size_t(s)][0];
        // Its outer face (towards the side) is the port: left open; its points lie on the side.
    }
    for (int s = 0; s < 4; ++s) {
        // From side s's face towards its t = 1 end round the corner to side s + 1's face towards its t = 0 end.
        // A hub's face 3 looks along its side's t, face 1 back (the hub is turned so its face 0 looks in).
        const int s2 = (s + 1) & 3;
        const Loop& la = hubs[size_t(s)][3];
        const Loop& lb = hubs[size_t(s2)][1];
        const ON_3dPoint a = loopCentre(c, la), d = loopCentre(c, lb);
        c.tube(bezier(a, a + handle * sideAlong(s), d - handle * sideAlong(s2), d, 10), hs, hz, 1, la, lb);
    }
    return inner;
}

// ---- plates with holes

// The square's outline with `k` points on each side (corners first), anticlockwise from (0, 0).
std::vector<ON_2dPoint> squareLoop(int k)
{
    std::vector<ON_2dPoint> o;
    for (int s = 0; s < 4; ++s)
        for (int i = 0; i < k; ++i) {
            const ON_3dPoint p = sidePoint(s, double(i) / k, 0);
            o.emplace_back(p.x, p.y);
        }
    return o;
}
// A hole's outline: `shape(angle)` its radius in that direction, sampled at the angles of `outer`'s points seen from
// the middle (so the plate's quads run straight in).
std::vector<ON_2dPoint> holeAt(const std::vector<ON_2dPoint>& outer, const std::function<ON_2dPoint(double)>& shape)
{
    std::vector<ON_2dPoint> h;
    for (const auto& o : outer) h.push_back(shape(std::atan2(o.y - 0.5, o.x - 0.5)));
    return h;
}
std::function<ON_2dPoint(double)> circleHole(double r, double rx = 0)
{
    return [r, rx](double a) { return ON_2dPoint(0.5 + (rx > 0 ? rx : r) * std::cos(a), 0.5 + r * std::sin(a)); };
}
// A convex polygon hole (its corners round the middle): where the ray at angle a leaves it.
std::function<ON_2dPoint(double)> polygonHole(std::vector<ON_2dPoint> corners)
{
    return [corners](double a) {
        const ON_2dPoint d(std::cos(a), std::sin(a));
        double best = 1e300;
        for (size_t k = 0; k < corners.size(); ++k) {
            const ON_2dPoint p = corners[k] - ON_2dPoint(0.5, 0.5), q = corners[(k + 1) % corners.size()] - ON_2dPoint(0.5, 0.5);
            // Solve s d = p + t (q - p).
            const double ex = q.x - p.x, ey = q.y - p.y;
            const double den = d.x * ey - d.y * ex;
            if (std::fabs(den) < 1e-12) continue;
            const double s = (p.x * ey - p.y * ex) / den;
            const double t = (p.x * d.y - p.y * d.x) / den;
            if (s > 0 && t >= -1e-9 && t <= 1 + 1e-9) best = std::min(best, s);
        }
        return ON_2dPoint(0.5 + best * d.x, 0.5 + best * d.y);
    };
}
// A star-shaped hole given by a radius per angle.
std::function<ON_2dPoint(double)> radialHole(std::function<double(double)> r)
{
    return [r](double a) { return ON_2dPoint(0.5 + r(a) * std::cos(a), 0.5 + r(a) * std::sin(a)); };
}

// A polygon's outline moved in by d (its corners where the moved sides meet); anticlockwise.
std::vector<ON_2dPoint> inset(const std::vector<ON_2dPoint>& p, double d)
{
    const size_t n = p.size();
    std::vector<ON_2dPoint> out;
    for (size_t k = 0; k < n; ++k) {
        const ON_2dPoint a = p[(k + n - 1) % n], b = p[k], c = p[(k + 1) % n];
        auto normalIn = [](const ON_2dPoint& x, const ON_2dPoint& y) {
            ON_2dVector t(y.x - x.x, y.y - x.y);
            t.Unitize();
            return ON_2dVector(-t.y, t.x);
        };
        const ON_2dVector n1 = normalIn(a, b), n2 = normalIn(b, c);
        // The point d in from both sides: b + d (n1 + n2) / (1 + n1.n2).
        const double k2 = 1 + n1 * n2;
        out.push_back(b + (d / std::max(k2, 1e-6)) * (n1 + n2));
    }
    return out;
}

// ---- the units

ON_Mesh makeUnit(const std::string& name)
{
    Cage c;
    const auto flat = [](double z) { return [z](double, double) { return z; }; };
    if (name == "weave_plain") {
        plainWeave(c, 0.18, 0.06, 0.2, 2);
    } else if (name == "weave_basket") {
        plainWeave(c, 0.085, 0.05, 0.2, 1, {0.15, 0.35}, {0.65, 0.85});
    } else if (name == "weave_twill") {
        // Two over, two under, each strand one crossing on from the last: four strands each way.
        const double amp = 0.17;
        std::vector<Strand> s;
        for (int i = 0; i < 4; ++i) {
            const double at = (2 * i + 1) / 8.0;
            s.push_back({3, at, [amp, i](double r) { return 0.5 + amp * std::sin(2 * kPi * r - i * kPi / 2); }});
            s.push_back({0, at, [amp, at](double r) { return 0.5 - amp * std::sin(2 * kPi * at - 2 * kPi * r + kPi / 4); }});
        }
        weave(c, s, 0.095, 0.045, 1, 20);
    } else if (name == "woven") {
        // One crossing: over along u, under along v, both at mid-height at the sides. With RotateAlternate the next
        // face's strand goes under: a plain weave across the cage.
        const double amp = 0.22;
        weave(c, {{3, 0.5, [amp](double r) { return 0.5 + amp * std::sin(kPi * r); }},
                  {0, 0.5, [amp](double r) { return 0.5 - amp * std::sin(kPi * r); }}},
              0.3, 0.07, 3, 16);
    } else if (name == "wire_square") {
        plainWeave(c, 0.05, 0.05, 0.12, 1);
    } else if (name == "rope" || name == "cable_twist") {
        // Strands twisted once round each other along u.
        const int k = name == "rope" ? 3 : 2;
        const double R = name == "rope" ? 0.13 : 0.11, h = name == "rope" ? 0.07 : 0.09;
        for (int j = 0; j < k; ++j) {
            const double ph = 2 * kPi * j / k;
            std::vector<ON_3dPoint> path;
            const int n = 24;
            for (int i = 0; i <= n; ++i) {
                const double u = double(i) / n, a = 2 * kPi * u + ph;
                path.push_back(P(u, 0.5 + R * std::cos(a), 0.5 + R * std::sin(a)));
            }
            const Loop a = c.port(3, 1 - path.front().y, path.front().z, h, h);
            const Loop b = c.port(1, path.back().y, path.back().z, h, h);
            c.tube(path, h, h, 1, a, b);
        }
    } else if (name == "knit_stockinette") {
        // One course of knit stitches, one stitch a face: from the sinker loop between stitches the yarn climbs the left
        // leg, wraps the head loop high into the face above and comes down the right leg. The legs pass from behind
        // to in front through the head of the course below (that head lies across the bottom of this face), so the
        // courses interlock; along u the yarn runs on into the next stitch.
        const double sv = 0.82;  // the course's height in faces
        const std::vector<ON_3dPoint> ctrl = {P(0.0, 0.06, 0.3),  P(0.24, 0.08, 0.26), P(0.33, 0.3, 0.7),  P(0.35, 0.75, 0.68),
                                              P(0.08, 1.3, 0.4),  P(0.5, 1.55, 0.36),  P(0.92, 1.3, 0.4),  P(0.65, 0.75, 0.68),
                                              P(0.67, 0.3, 0.7),  P(0.76, 0.08, 0.26), P(1.0, 0.06, 0.3)};
        // Catmull-Rom through the points, carried on periodically at both ends.
        auto at = [&](int i) {
            const int n = int(ctrl.size()) - 1;  // the last point is the first one face on
            const int k = ((i % n) + n) % n;
            const double shift = std::floor(double(i) / n);
            const ON_3dPoint q = ctrl[size_t(k)];
            return P(q.x + shift, q.y * sv, q.z);
        };
        std::vector<ON_3dPoint> path;
        const int seg = int(ctrl.size()) - 1, per = 5;
        for (int i = 0; i < seg; ++i)
            for (int j = 0; j < per || (i == seg - 1 && j == per); ++j) {
                const double t = double(j) / per;
                const ON_3dPoint p0 = at(i - 1), p1 = at(i), p2 = at(i + 1), p3 = at(i + 2);
                const double t2 = t * t, t3 = t2 * t;
                const ON_3dVector v0(p0), v1(p1), v2(p2), v3(p3);
                const ON_3dVector q = 0.5 * ((2 * v1) + (v2 - v0) * t + (2 * v0 - 5 * v1 + 4 * v2 - v3) * t2 + (3 * v1 - v0 - 3 * v2 + v3) * t3);
                path.push_back(ON_3dPoint(q));
            }
        const double h = 0.045;
        const Loop a = c.port(3, 1 - path.front().y, path.front().z, h, h);
        const Loop b = c.port(1, path.back().y, path.back().z, h, h);
        c.tube(path, h, h, 1, a, b);
    } else if (name == "chainmail_4in1") {
        // European 4-in-1: four rings a face in two rows; each row's rings lean the same way, like coins fallen on one
        // another, the next row the other way. Each ring runs through two rings of the row above and two of the row
        // below, across the faces' sides too (linking numbers +-1 with those four, 0 with the rest; the wires' centre
        // lines at least 0.135 face widths apart). Closed loops, each its own piece.
        const double R = 0.34, stretch = 1.1, lean = 30 * kPi / 180, h = 0.04;
        const double centres[4][3] = {{0.125, 0.25, 1}, {0.625, 0.25, 1}, {0.375, 0.75, -1}, {0.875, 0.75, -1}};
        for (const auto& ce : centres) {
            std::vector<ON_3dPoint> ring;
            const double th = lean * ce[2];
            for (int i = 0; i < 20; ++i) {
                const double a = 2 * kPi * i / 20;
                const double x = R * stretch * std::cos(a), y = R * std::sin(a);
                ring.push_back(P(ce[0] + x * std::cos(th), ce[1] + y, 0.5 + x * std::sin(th)));
            }
            c.tube(ring, h, h, 1, {}, {}, true);
        }
    } else if (name == "chain_link") {
        // Two zigzag wires along v whose bends hook past each other's (and the next face's) with a little lift.
        for (int k = 0; k < 2; ++k) {
            const double sgn = k == 0 ? 1 : -1, base = k == 0 ? 0.25 : 0.75;
            std::vector<ON_3dPoint> path;
            const int n = 32;
            for (int i = 0; i <= n; ++i) {
                const double r = double(i) / n;
                // A zigzag with rounded bends.
                const double tri = std::asin(std::clamp(0.985 * std::sin(2 * kPi * r), -1.0, 1.0)) / (kPi / 2);
                path.push_back(P(base + sgn * 0.265 * tri, r, 0.5 + sgn * 0.11 * std::sin(2 * kPi * r)));
            }
            const double h = 0.04;
            const Loop a = c.port(0, path.front().x, path.front().z, h, h);
            const Loop b = c.port(2, 1 - path.back().x, path.back().z, h, h);
            c.tube(path, h, h, 1, a, b);
        }
    } else if (name == "chainmail") {
        // A ring tipped about u: rings side by side lean into each other (a standalone piece in each face).
        std::vector<ON_3dPoint> ring;
        const double tilt = 25 * kPi / 180;
        for (int i = 0; i < 16; ++i) {
            const double a = 2 * kPi * i / 16;
            const double x = 0.36 * std::cos(a), y = 0.36 * std::sin(a);
            ring.push_back(P(0.5 + x, 0.5 + y * std::cos(tilt), 0.5 + y * std::sin(tilt)));
        }
        c.tube(ring, 0.06, 0.06, 1, {}, {}, true);
    } else if (name == "lattice_cubic" || name == "lattice_minimal") {
        // A node in the middle with arms to the four sides' middles, and up and down.
        const bool fat = name == "lattice_minimal";
        const double hs = fat ? 0.27 : 0.13, arm = fat ? 0.2 : 0.075, hz = fat ? 0.2 : 0.13;
        const auto H = c.hub(P(0.5, 0.5, 0.5), hs, hs, hz, {0, 1, 2, 3, 4, 5});
        // Hub faces 0..3 look to +x, +y, -x, -y: sides 1, 2, 3, 0.
        const int sideOfFace[4] = {1, 2, 3, 0};
        for (int f = 0; f < 4; ++f) {
            const int s = sideOfFace[f];
            const Loop port = c.port(s, 0.5, 0.5, arm, fat ? arm * 0.9 : arm);
            const ON_3dPoint a = loopCentre(c, H[size_t(f)]), b = loopCentre(c, port);
            c.tube({a, (a + b) / 2, b}, arm, fat ? arm * 0.9 : arm, 1, H[size_t(f)], port);
        }
        for (int f : {4, 5}) {
            const ON_3dPoint a = loopCentre(c, H[size_t(f)]);
            const ON_3dPoint b = P(0.5, 0.5, f == 4 ? 1.0 : 0.0);
            c.tube({a, (a + b) / 2, b}, fat ? 0.17 : arm, fat ? 0.17 : arm, 1, H[size_t(f)], {});
        }
    } else if (name == "lattice_pyramid" || name == "lattice_octet") {
        // A node high in the middle with struts down to the sides' middles: pyramids side by side (a truss core).
        // Octet: the low points joined round the corners too.
        const bool octet = name == "lattice_octet";
        const double hs = 0.09, zt = 0.82, zb = 0.2;
        const auto H = c.hub(P(0.5, 0.5, zt), hs, hs, hs, {0, 1, 2, 3});
        const int sideOfFace[4] = {1, 2, 3, 0};
        std::array<Loop, 4> lows;
        if (octet) lows = sideHubDiamond(c, 0.07, 0.07, zb, 0.18, true);
        for (int f = 0; f < 4; ++f) {
            const int s = sideOfFace[f];
            const Loop end = octet ? lows[size_t(s)] : c.port(s, 0.5, zb, 0.07, 0.07);
            const ON_3dPoint a = loopCentre(c, H[size_t(f)]), b = loopCentre(c, end);
            const ON_3dVector dir = sideIn(s) * -1.0;  // out towards the side
            c.tube(bezier(a, a + 0.12 * dir, b - 0.12 * dir, b, 8), 0.07, 0.07, 1, H[size_t(f)], end);
        }
    } else if (name == "lattice_bcc") {
        // A body-centred node: struts from the middle up to the four top corners and down to the four bottom ones;
        // at each corner a small ring round the corner post joins the faces that meet there.
        // Two stacked hubs turned to the corners: the upper one's four sides take the struts up, the lower one's down.
        const double a = 0.06;
        const auto U = c.hub(P(0.5, 0.5, 0.6), 0.1, 0.1, 0.07, {0, 1, 2, 3, 5}, kPi / 4);
        const auto Dn = c.hub(P(0.5, 0.5, 0.4), 0.1, 0.1, 0.07, {0, 1, 2, 3, 4}, kPi / 4);
        c.tube({loopCentre(c, U[5]), loopCentre(c, Dn[4])}, 0.1, 0.1, 1, U[5], Dn[4]);
        // Corner joints: for corner k (between side k-1 and side k), an arc from side k-1's port near its t = 1 end to
        // side k's port near its t = 0 end, with a stub from its middle that the strut meets.
        const double pt = 0.13;
        for (int level = 0; level < 2; ++level) {
            const double z = level == 0 ? 0.86 : 0.14;
            const auto& hubFaces = level == 0 ? U : Dn;
            for (int k = 0; k < 4; ++k) {
                const int sa = (k + 3) & 3, sb = k;
                const Loop pa = c.port(sa, 1 - pt, z, a, a), pb = c.port(sb, pt, z, a, a);
                // A small hub at the corner's joint.
                const ON_3dPoint corner = sidePoint(sb, 0, z);
                const ON_3dVector diag = sideIn(sa) + sideIn(sb);
                const ON_3dPoint jc = corner + 0.17 * diag;
                // J's face 0 looks into the face (to the strut), 2 to the corner (closed); arcs start at 1 and 3.
                const auto J = c.hub(jc, a, a, a, {0, 1, 3}, std::atan2(diag.y, diag.x));
                const ON_3dPoint pac = loopCentre(c, pa), pbc = loopCentre(c, pb);
                // Which of J's sides faces side sa's port.
                const int fa = (loopCentre(c, J[1]).DistanceTo(pac) < loopCentre(c, J[3]).DistanceTo(pac)) ? 1 : 3;
                const int fb = 4 - fa;
                const ON_3dPoint ja = loopCentre(c, J[size_t(fa)]), jb = loopCentre(c, J[size_t(fb)]);
                c.tube(bezier(pac, pac + 0.06 * sideIn(sa), ja + 0.06 * (ja - jc) / (ja - jc).Length(), ja, 6), a, a, 1, pa, J[size_t(fa)]);
                c.tube(bezier(pbc, pbc + 0.06 * sideIn(sb), jb + 0.06 * (jb - jc) / (jb - jc).Length(), jb, 6), a, a, 1, pb, J[size_t(fb)]);
                // The strut from the middle hub's side looking at this corner.
                int best = 0;
                double bd = 1e300;
                for (int f = 0; f < 4; ++f)
                    if (const double d = loopCentre(c, hubFaces[size_t(f)]).DistanceTo(jc); d < bd) bd = d, best = f;
                const ON_3dPoint s0 = loopCentre(c, hubFaces[size_t(best)]), s1 = loopCentre(c, J[0]);
                c.tube(bezier(s0, s0 + 0.08 * (s0 - P(0.5, 0.5, s0.z)) / (s0 - P(0.5, 0.5, s0.z)).Length(), s1 + 0.08 * (s1 - jc) / (s1 - jc).Length(), s1, 8),
                       0.065, 0.065, 1, hubFaces[size_t(best)], J[0]);
            }
        }
    } else if (name == "lattice_diamond") {
        // A four-armed node: two arms down to the y sides, two up to the x sides (a diamond lattice's zigzag).
        const auto H = c.hub(P(0.5, 0.5, 0.5), 0.1, 0.1, 0.1, {0, 1, 2, 3});
        const int sideOfFace[4] = {1, 2, 3, 0};
        for (int f = 0; f < 4; ++f) {
            const int s = sideOfFace[f];
            const double z = (s == 1 || s == 3) ? 0.72 : 0.28;
            const Loop port = c.port(s, 0.5, z, 0.08, 0.08);
            const ON_3dPoint a = loopCentre(c, H[size_t(f)]), b = loopCentre(c, port);
            c.tube(bezier(a, a - 0.15 * sideIn(s), b + 0.15 * sideIn(s), b, 8), 0.08, 0.08, 1, H[size_t(f)], port);
        }
    } else if (name == "wire_expanded") {
        // Expanded metal: one thin sheet cut into long diamond openings (twice as long along u as across), two rows a
        // face, each row a whole opening in the middle and halves at the x sides; the strands between them twisted the
        // same way across the sheet. Both rows are one sheet (welded along y = 0.5).
        const double e = 0.045 * std::sqrt(2.0);  // half a strand's width, along the openings' axes (before squashing)
        const double xw = 0.5 - e;                // where a corner opening crosses a side
        std::vector<ON_2dPoint> outer;
        for (int s = 0; s < 4; ++s) {
            // Along side s between the corner openings, then the next corner opening's edge (with its middle).
            const ON_3dPoint a0 = sidePoint(s, xw, 0), a1 = sidePoint(s, 0.5, 0), a2 = sidePoint(s, 1 - xw, 0);
            const ON_3dPoint b2 = sidePoint((s + 1) & 3, xw, 0);
            outer.push_back(Q(a0.x, a0.y));
            outer.push_back(Q(a1.x, a1.y));
            outer.push_back(Q(a2.x, a2.y));
            outer.push_back(Q((a2.x + b2.x) / 2, (a2.y + b2.y) / 2));
        }
        const std::vector<ON_2dPoint> diamond = {Q(0.5, 0.5 - xw), Q(0.5 + xw, 0.5), Q(0.5, 0.5 + xw), Q(0.5 - xw, 0.5)};
        const std::vector<ON_2dPoint> hole = holeAt(outer, polygonHole(diamond));
        for (int row = 0; row < 2; ++row) {
            std::vector<ON_2dPoint> o2, h2;
            for (const auto& q : outer) o2.push_back(Q(q.x, 0.5 * q.y + 0.5 * row));
            for (const auto& q : hole) h2.push_back(Q(q.x, 0.5 * q.y + 0.5 * row));
            c.ringPlate(o2, h2, 0.42, 0.58, 0.7, 0.5);  // y = 0.5: where the rows join, no wall
        }
        // The twist: each point raised or lowered by where it lies across the strands running one way.
        for (int i = 0; i < c.m.m_V.Count(); ++i) {
            ON_3fPoint& q = c.m.m_V[i];
            q.z += float(0.1 * std::sin(2 * kPi * (double(q.x) + 2 * double(q.y))));
        }
    } else if (name == "truchet_arcs") {
        // Two quarter arcs joining the sides' middles round two opposite corners; turned at random they make the
        // familiar winding paths, always joined.
        const double h = 0.1;
        for (int k = 0; k < 2; ++k) {
            const int sa = k == 0 ? 0 : 2, sb = k == 0 ? 3 : 1;
            const auto path = k == 0 ? cornerArc(0, 0, 0, 0.5, 0.5, 10) : cornerArc(1, 1, kPi, 0.5, 0.5, 10);
            const Loop a = c.port(sa, 0.5, 0.5, h, h), b = c.port(sb, 0.5, 0.5, h, h);
            c.tube(path, h, h, 1, a, b);
        }
    } else if (name.rfind("perf_", 0) == 0 || name == "frame") {
        const std::vector<ON_2dPoint> outer = squareLoop(3);
        std::vector<ON_2dPoint> hole;
        double zb = 0.35, zt = 0.65;
        if (name == "perf_round") hole = holeAt(outer, circleHole(0.35));
        else if (name == "perf_hex") {
            std::vector<ON_2dPoint> hx;
            for (int k = 0; k < 6; ++k) hx.emplace_back(0.5 + 0.37 * std::cos(kPi / 3 * k), 0.5 + 0.37 * std::sin(kPi / 3 * k));
            hole = holeAt(outer, polygonHole(hx));
        } else if (name == "perf_slot") {
            // A stadium along u.
            hole = holeAt(outer, radialHole([](double a) {
                const double hl = 0.22, r = 0.14;  // half the straight part, the round ends' radius
                const double dx = std::cos(a), dy = std::sin(a);
                // Distance along (dx, dy) to the stadium's edge: solve for the round ends or the straight sides.
                double best = 1e300;
                if (std::fabs(dy) > 1e-9) {
                    const double s = r / std::fabs(dy);
                    if (std::fabs(s * dx) <= hl) best = s;
                }
                for (double cx : {hl, -hl}) {
                    // |s d - (cx, 0)| = r
                    const double b = -2 * cx * dx, cc = cx * cx - r * r;
                    const double disc = b * b - 4 * cc;
                    if (disc >= 0) {
                        const double s = (-b + std::sqrt(disc)) / 2;
                        if (s > 0 && std::fabs(s * dx) >= hl - 1e-9) best = std::min(best, s);
                    }
                }
                return best;
            }));
        } else if (name == "perf_cross") {
            const double w = 0.12, l = 0.36;
            hole = holeAt(outer, radialHole([w, l](double a) {
                const double dx = std::fabs(std::cos(a)), dy = std::fabs(std::sin(a));
                // The plus: |x| <= w with |y| <= l, or |y| <= w with |x| <= l.
                const double s1 = std::min(dx > 1e-9 ? w / dx : 1e300, dy > 1e-9 ? l / dy : 1e300);
                const double s2 = std::min(dy > 1e-9 ? w / dy : 1e300, dx > 1e-9 ? l / dx : 1e300);
                return std::max(s1, s2);
            }));
        } else if (name == "frame") {
            hole = holeAt(outer, polygonHole({Q(0.18, 0.18), Q(0.82, 0.18), Q(0.82, 0.82), Q(0.18, 0.82)}));
            zb = 0, zt = 1;
        } else if (name == "perf_staggered") {
            // A round hole in the middle and a quarter of one at each corner: staggered rows across the faces.
            const double r = 0.24;
            std::vector<ON_2dPoint> o;
            for (int s = 0; s < 4; ++s) {
                for (double t : {r, 0.5, 1 - r}) {
                    const ON_3dPoint p = sidePoint(s, t, 0);
                    o.emplace_back(p.x, p.y);
                }
                // The corner's quarter circle (corner at the end of side s), inside the face.
                const ON_3dPoint cp = sidePoint(s, 1, 0);
                const double a0 = std::atan2(sideAlong(s).y, sideAlong(s).x) + kPi;  // back along side s
                for (int i = 1; i <= 2; ++i) {
                    const double a = a0 - kPi / 2 * i / 3;
                    o.emplace_back(cp.x + r * std::cos(a), cp.y + r * std::sin(a));
                }
            }
            hole = holeAt(o, circleHole(r));
            c.ringPlate(o, hole, zb, zt);
            return c.finish();
        }
        c.ringPlate(outer, hole, zb, zt);
    } else if (name == "honeycomb") {
        // Squat hexagonal cells in offset rows: a whole cell in the middle, a quarter of one at each corner; walls the
        // full thickness.
        const double d = 0.07;
        std::vector<ON_2dPoint> hexRel = {Q(0, 1.0 / 3), Q(-0.5, 1.0 / 6), Q(-0.5, -1.0 / 6), Q(0, -1.0 / 3), Q(0.5, -1.0 / 6), Q(0.5, 1.0 / 6)};
        std::vector<ON_2dPoint> mid;  // anticlockwise
        for (const auto& q : hexRel) mid.emplace_back(0.5 + q.x, 0.5 + q.y);
        const std::vector<ON_2dPoint> hole6 = inset(mid, d / 2);
        // The corner cells' holes (the cell round each corner moved in by d / 2), cut by the sides.
        const double xw = 0.5 - d / 2;                      // where a corner hole crosses its y side
        const std::vector<ON_2dPoint> c0 = [&] {
            std::vector<ON_2dPoint> h;
            for (const auto& q : hexRel) h.emplace_back(q.x, q.y);
            return inset(h, d / 2);
        }();
        // c0: the corner cell at (0, 0) moved in; its corner at the top (0, h1') and upper right (x', h2').
        double h1 = 0, x2 = 0, h2 = 0;
        for (const auto& q : c0) {
            if (std::fabs(q.x) < 1e-6 && q.y > 0) h1 = q.y;
            if (q.x > 0 && q.y > 0) x2 = q.x, h2 = q.y;
        }
        const std::vector<ON_2dPoint> outer = {Q(xw, 0), Q(1 - xw, 0), Q(1 - x2, h2), Q(1, h1), Q(1, 1 - h1), Q(1 - x2, 1 - h2),
                                               Q(1 - xw, 1), Q(xw, 1), Q(x2, 1 - h2), Q(0, 1 - h1), Q(0, h1), Q(x2, h2)};
        // The middle hole with twelve points at the angles of the outer ones.
        const std::vector<ON_2dPoint> hole = holeAt(outer, polygonHole(hole6));
        c.ringPlate(outer, hole, 0, 1, 0.75);
    } else if (name == "quilt_pillow") {
        c.heightfield(evenLines(8), [](double u, double v) { return 0.5 + 0.38 * std::pow(std::sin(kPi * u) * std::sin(kPi * v), 0.6); }, flat(0.1));
    } else if (name == "quilt_tufted") {
        c.heightfield(evenLines(8), [](double u, double v) {
            double f = 0.62 + 0.2 * std::cos(2 * kPi * u) * std::cos(2 * kPi * v);
            // Buttons pulled in at the sides' middles (the diamond's corners).
            for (const auto& b : {ON_2dPoint(0.5, 0), ON_2dPoint(1, 0.5), ON_2dPoint(0.5, 1), ON_2dPoint(0, 0.5)})
                f -= 0.1 * std::exp(-((u - b.x) * (u - b.x) + (v - b.y) * (v - b.y)) / 0.006);
            return f;
        }, flat(0.1));
    } else if (name == "quilt_bumps") {
        c.heightfield(evenLines(8), [](double u, double v) { return 0.45 + 0.42 * std::pow(std::fabs(std::sin(2 * kPi * u) * std::sin(2 * kPi * v)), 0.7); },
                      flat(0.1));
    } else if (name == "quilt_channel") {
        c.heightfield(evenLines(8), [](double, double v) { return 0.45 + 0.42 * std::pow(std::fabs(std::sin(2 * kPi * v)), 0.6); }, flat(0.1));
    } else if (name == "armour_plate") {
        // A plate bevelled down to its edges, a rivet near each corner.
        const std::vector<double> lines = {0, 0.06, 0.13, 0.2, 0.27, 0.38, 0.5, 0.62, 0.73, 0.8, 0.87, 0.94, 1};
        c.heightfield(lines, [](double u, double v) {
            double f = 0.45 + 0.3 * smooth01(toSide(u, v) / 0.13);
            for (double cu : {0.2, 0.8})
                for (double cv : {0.2, 0.8}) {
                    const double r2 = (u - cu) * (u - cu) + (v - cv) * (v - cv);
                    f += 0.16 * std::exp(-r2 / 0.0025);
                }
            return f;
        }, flat(0.15));
    } else if (name == "armour_tread") {
        // Tread plate: raised lens-shaped bars, two crossing ways.
        c.heightfield(evenLines(12), [](double u, double v) {
            auto lens = [](double x, double y, double cx, double cy, double ang) {
                const double ca = std::cos(ang), sa = std::sin(ang);
                const double a = (x - cx) * ca + (y - cy) * sa, b = -(x - cx) * sa + (y - cy) * ca;
                const double q = (a * a) / (0.2 * 0.2) + (b * b) / (0.06 * 0.06);
                return q < 1 ? std::sqrt(1 - q) : 0.0;
            };
            const double f = std::max(lens(u, v, 0.27, 0.27, kPi / 4), lens(u, v, 0.73, 0.73, kPi / 4));
            const double g = std::max(lens(u, v, 0.73, 0.27, -kPi / 4), lens(u, v, 0.27, 0.73, -kPi / 4));
            return 0.5 + 0.3 * std::max(f, g);
        }, flat(0.2));
    } else if (name == "egg_crate") {
        c.heightfield(evenLines(8), [](double u, double v) { return 0.5 + 0.34 * std::sin(2 * kPi * u) * std::sin(2 * kPi * v); }, flat(0.0));
    } else if (name == "waffle") {
        const std::vector<double> lines = {0, 0.07, 0.14, 0.3, 0.5, 0.7, 0.86, 0.93, 1};
        c.heightfield(lines, [](double u, double v) { return 0.35 + 0.55 * (1 - smooth01((toSide(u, v) - 0.07) / 0.07)); }, flat(0.05));
    } else if (name == "knurl") {
        c.heightfield(evenLines(8), [](double u, double v) {
            auto tri = [](double x) { return 1 - std::fabs(4 * std::fmod(x, 0.5) - 1); };  // 0 at 0, 1 at 0.25, 0 at 0.5
            return 0.4 + 0.45 * std::min(tri(u), tri(v));
        }, flat(0.1));
    } else if (name == "pyramid") {
        c.heightfield({0, 0.25, 0.5, 0.75, 1}, [](double u, double v) { return 0.1 + 0.9 * (1 - std::max(std::fabs(2 * u - 1), std::fabs(2 * v - 1))); },
                      flat(0.0));
    } else if (name == "wavefin") {
        // A thin fin along u whose top edge waves, open at both ends where the next fin goes on.
        const int n = 16;
        const double v0 = 0.45, v1 = 0.55;
        std::vector<int> fb, ft, bb, bt;
        for (int i = 0; i <= n; ++i) {
            const double u = double(i) / n, z = 0.55 + 0.4 * std::sin(2 * kPi * u);
            fb.push_back(c.v(P(u, v0, 0)));
            ft.push_back(c.v(P(u, v0, z)));
            bb.push_back(c.v(P(u, v1, 0)));
            bt.push_back(c.v(P(u, v1, z)));
        }
        for (int i = 0; i < n; ++i) {
            const size_t a = size_t(i), b = size_t(i + 1);
            c.quad(fb[a], fb[b], ft[b], ft[a]);
            c.quad(bb[b], bb[a], bt[a], bt[b]);
            c.quad(ft[a], ft[b], bt[b], bt[a]);
            c.quad(fb[a], bb[a], bb[b], fb[b]);
        }
    } else if (name == "scales_fish" || name == "scales_shingle") {
        // One thin scale per face, rooted along its y = 0 side and lying over the next row (a piece of its own).
        const bool fish = name == "scales_fish";
        const int na = 8, nr = 5;
        auto outline = [fish](double a, double r) {
            // a: across (0..1), r: root to tip (0..1). Fish: a rounded tip; shingle: square with rounded corners.
            const double x = 2 * a - 1;
            const double reach = fish ? 0.12 + 1.12 * std::sqrt(std::max(0.0, 1 - x * x)) : 1.2 - 0.12 * std::pow(std::fabs(x), 6);
            return ON_2dPoint(0.5 + 0.49 * x, 0.04 + r * reach);
        };
        auto height = [](const ON_2dPoint& q, double a) {
            const double x = 2 * a - 1;
            return 0.2 + 0.32 * q.y + 0.1 * (1 - x * x);
        };
        const double th = 0.05;
        std::vector<std::vector<int>> top(size_t(na + 1)), bot(size_t(na + 1));
        for (int i = 0; i <= na; ++i)
            for (int j = 0; j <= nr; ++j) {
                const double a = double(i) / na, r = double(j) / nr;
                const ON_2dPoint q = outline(a, r);
                const double z = height(q, a);
                top[size_t(i)].push_back(c.v(P(q.x, q.y, z + th)));
                bot[size_t(i)].push_back(c.v(P(q.x, q.y, z - th)));
            }
        for (int i = 0; i < na; ++i)
            for (int j = 0; j < nr; ++j) {
                const size_t a = size_t(i), b = size_t(i + 1), p = size_t(j), q = size_t(j + 1);
                c.quad(top[a][p], top[b][p], top[b][q], top[a][q]);
                c.quad(bot[a][p], bot[a][q], bot[b][q], bot[b][p]);
            }
        // The rim all round.
        for (int i = 0; i < na; ++i) {
            const size_t a = size_t(i), b = size_t(i + 1);
            c.quad(top[a][0], bot[a][0], bot[b][0], top[b][0]);
            c.quad(top[a][size_t(nr)], top[b][size_t(nr)], bot[b][size_t(nr)], bot[a][size_t(nr)]);
        }
        for (int j = 0; j < nr; ++j) {
            const size_t p = size_t(j), q = size_t(j + 1), e = size_t(na);
            c.quad(top[0][p], top[0][q], bot[0][q], bot[0][p]);
            c.quad(top[e][p], bot[e][p], bot[e][q], top[e][q]);
        }
    } else if (name == "stud") {
        // A round stud with a domed top (a piece of its own).
        const int sides = 8;
        std::vector<ON_2dPoint> prof{Q(0.36, 0), Q(0.4, 0.05), Q(0.4, 0.4), Q(0.34, 0.75), Q(0.18, 0.95)};
        std::vector<Loop> rings;
        for (const auto& q : prof) {
            Loop L;
            for (int j = 0; j < sides; ++j) {
                const double a = 2 * kPi * j / sides;
                L.push_back(c.v(P(0.5 + q.x * std::cos(a), 0.5 + q.x * std::sin(a), q.y)));
            }
            rings.push_back(L);
        }
        for (size_t i = 0; i + 1 < rings.size(); ++i)
            for (int j = 0; j < sides; ++j) {
                const size_t j2 = size_t((j + 1) % sides);
                c.quad(rings[i][size_t(j)], rings[i][j2], rings[i + 1][j2], rings[i + 1][size_t(j)]);
            }
        c.closeLoop(rings.front());
        c.closeLoop(rings.back());
    } else if (name == "brace") {
        // Two bars corner to corner, the full thickness high (a piece of its own).
        const auto H = c.hub(P(0.5, 0.5, 0.5), 0.07, 0.07, 0.42, {0, 1, 2, 3}, kPi / 4);
        for (int f = 0; f < 4; ++f) {
            const ON_3dPoint a = loopCentre(c, H[size_t(f)]);
            const ON_3dPoint b(a.x < 0.5 ? 0.07 : 0.93, a.y < 0.5 ? 0.07 : 0.93, 0.5);
            c.tube({a, a + (b - a) / 3, a + 2 * (b - a) / 3, b}, 0.07, 0.42, 1, H[size_t(f)], {});
        }
    } else if (name == "knot") {
        std::vector<ON_3dPoint> path;
        for (int i = 0; i < 48; ++i) {
            const double t = 2 * kPi * i / 48;
            path.emplace_back(0.5 + 0.13 * (std::sin(t) + 2 * std::sin(2 * t)), 0.5 + 0.13 * (std::cos(t) - 2 * std::cos(2 * t)),
                              0.5 - 0.25 * std::sin(3 * t));
        }
        c.tube(path, 0.06, 0.06, 1, {}, {}, true);
    } else {
        return {};
    }
    return c.finish();
}

}  // namespace

// ---------------------------------------------------------------- the library's list

const std::vector<TileUnitInfo>& tileBuiltInInfo()
{
    // Titles, categories and notes in English (the window translates them).
    static const std::vector<TileUnitInfo> list = {
        {"weave_plain", QT_TRANSLATE_NOOP("DNURBS", "Plain Weave"), QT_TRANSLATE_NOOP("DNURBS", "Weave"), QT_TRANSLATE_NOOP("DNURBS", "Two by two crossings in a face; joins any way round."), false, false},
        {"weave_basket", QT_TRANSLATE_NOOP("DNURBS", "Basket Weave"), QT_TRANSLATE_NOOP("DNURBS", "Weave"), QT_TRANSLATE_NOOP("DNURBS", "Pairs of strands over and under; joins any way round."), false, false},
        {"weave_twill", QT_TRANSLATE_NOOP("DNURBS", "Twill"), QT_TRANSLATE_NOOP("DNURBS", "Weave"), QT_TRANSLATE_NOOP("DNURBS", "Two over, two under, stepping on: diagonal ribs; joins where the faces run one way."), false, false},
        {"woven", QT_TRANSLATE_NOOP("DNURBS", "Woven Strip"), QT_TRANSLATE_NOOP("DNURBS", "Weave"), QT_TRANSLATE_NOOP("DNURBS", "One wide crossing a face; with RotateAlternate the strips go over and under."), true, false},
        {"knit_stockinette", QT_TRANSLATE_NOOP("DNURBS", "Stockinette Knit"), QT_TRANSLATE_NOOP("DNURBS", "Knit"), QT_TRANSLATE_NOOP("DNURBS", "A row of knit stitches looping into the row above; joins along u."), false, false},
        {"chainmail_4in1", QT_TRANSLATE_NOOP("DNURBS", "Chain Mail 4-in-1"), QT_TRANSLATE_NOOP("DNURBS", "Chain"), QT_TRANSLATE_NOOP("DNURBS", "Four rings a face, each through four others; rings are separate loops."), false, false},
        {"chain_link", QT_TRANSLATE_NOOP("DNURBS", "Chain Link"), QT_TRANSLATE_NOOP("DNURBS", "Chain"), QT_TRANSLATE_NOOP("DNURBS", "Zigzag wires hooking past each other: a diamond fence; joins along v."), false, false},
        {"chainmail", QT_TRANSLATE_NOOP("DNURBS", "Chain-Mail Ring"), QT_TRANSLATE_NOOP("DNURBS", "Chain"), QT_TRANSLATE_NOOP("DNURBS", "One tipped ring a face, a piece of its own."), false, false},
        {"lattice_cubic", QT_TRANSLATE_NOOP("DNURBS", "Cubic Lattice"), QT_TRANSLATE_NOOP("DNURBS", "Lattice"), QT_TRANSLATE_NOOP("DNURBS", "A node with six arms; joins any way round."), false, false},
        {"lattice_bcc", QT_TRANSLATE_NOOP("DNURBS", "Body-Centred Lattice"), QT_TRANSLATE_NOOP("DNURBS", "Lattice"), QT_TRANSLATE_NOOP("DNURBS", "Struts from the middle to the corners, joined round each corner; joins any way round."), false, false},
        {"lattice_pyramid", QT_TRANSLATE_NOOP("DNURBS", "Pyramid Truss"), QT_TRANSLATE_NOOP("DNURBS", "Lattice"), QT_TRANSLATE_NOOP("DNURBS", "Four struts down from a high node; joins any way round."), false, false},
        {"lattice_octet", QT_TRANSLATE_NOOP("DNURBS", "Octet Truss"), QT_TRANSLATE_NOOP("DNURBS", "Lattice"), QT_TRANSLATE_NOOP("DNURBS", "The pyramid truss with its low points joined round the corners; joins any way round."), false, false},
        {"lattice_diamond", QT_TRANSLATE_NOOP("DNURBS", "Diamond Lattice"), QT_TRANSLATE_NOOP("DNURBS", "Lattice"), QT_TRANSLATE_NOOP("DNURBS", "A four-armed node, two arms up and two down; joins where the faces run one way."), false, false},
        {"lattice_minimal", QT_TRANSLATE_NOOP("DNURBS", "Minimal Surface Cell"), QT_TRANSLATE_NOOP("DNURBS", "Lattice"), QT_TRANSLATE_NOOP("DNURBS", "Fat smooth tubes in six directions, like a periodic minimal surface; joins any way round."), false, false},
        {"perf_round", QT_TRANSLATE_NOOP("DNURBS", "Round Holes"), QT_TRANSLATE_NOOP("DNURBS", "Perforated"), QT_TRANSLATE_NOOP("DNURBS", "A plate with a round hole; joins any way round."), false, false},
        {"perf_staggered", QT_TRANSLATE_NOOP("DNURBS", "Staggered Holes"), QT_TRANSLATE_NOOP("DNURBS", "Perforated"), QT_TRANSLATE_NOOP("DNURBS", "Round holes in offset rows (quarter holes at the corners); joins any way round."), false, false},
        {"perf_hex", QT_TRANSLATE_NOOP("DNURBS", "Hex Holes"), QT_TRANSLATE_NOOP("DNURBS", "Perforated"), QT_TRANSLATE_NOOP("DNURBS", "A plate with a hexagonal hole; joins any way round."), false, false},
        {"perf_slot", QT_TRANSLATE_NOOP("DNURBS", "Slot Holes"), QT_TRANSLATE_NOOP("DNURBS", "Perforated"), QT_TRANSLATE_NOOP("DNURBS", "A plate with a long slot; joins any way round."), false, false},
        {"perf_cross", QT_TRANSLATE_NOOP("DNURBS", "Cross Holes"), QT_TRANSLATE_NOOP("DNURBS", "Perforated"), QT_TRANSLATE_NOOP("DNURBS", "A plate with a cross-shaped hole; joins any way round."), false, false},
        {"frame", QT_TRANSLATE_NOOP("DNURBS", "Hollow Frame"), QT_TRANSLATE_NOOP("DNURBS", "Perforated"), QT_TRANSLATE_NOOP("DNURBS", "A square frame the full thickness; joins any way round."), false, false},
        {"honeycomb", QT_TRANSLATE_NOOP("DNURBS", "Honeycomb"), QT_TRANSLATE_NOOP("DNURBS", "Perforated"), QT_TRANSLATE_NOOP("DNURBS", "Hexagonal cells in offset rows, walls the full thickness; joins where the faces run one way."), false, false},
        {"scales_fish", QT_TRANSLATE_NOOP("DNURBS", "Fish Scales"), QT_TRANSLATE_NOOP("DNURBS", "Scales"), QT_TRANSLATE_NOOP("DNURBS", "A rounded scale lying over the next row, a piece of its own."), false, false},
        {"scales_shingle", QT_TRANSLATE_NOOP("DNURBS", "Shingles"), QT_TRANSLATE_NOOP("DNURBS", "Scales"), QT_TRANSLATE_NOOP("DNURBS", "A square shingle lying over the next row, a piece of its own."), false, false},
        {"quilt_pillow", QT_TRANSLATE_NOOP("DNURBS", "Pillow Quilt"), QT_TRANSLATE_NOOP("DNURBS", "Quilting"), QT_TRANSLATE_NOOP("DNURBS", "A soft pillow, stitched down at the sides; joins any way round."), false, false},
        {"quilt_tufted", QT_TRANSLATE_NOOP("DNURBS", "Tufted"), QT_TRANSLATE_NOOP("DNURBS", "Quilting"), QT_TRANSLATE_NOOP("DNURBS", "Diamond tufting with buttons pulled in; joins any way round."), false, false},
        {"quilt_bumps", QT_TRANSLATE_NOOP("DNURBS", "Quilted Bumps"), QT_TRANSLATE_NOOP("DNURBS", "Quilting"), QT_TRANSLATE_NOOP("DNURBS", "Four small pillows a face; joins any way round."), false, false},
        {"quilt_channel", QT_TRANSLATE_NOOP("DNURBS", "Channel Quilt"), QT_TRANSLATE_NOOP("DNURBS", "Quilting"), QT_TRANSLATE_NOOP("DNURBS", "Padded channels along u; joins where the faces run one way."), false, false},
        {"armour_plate", QT_TRANSLATE_NOOP("DNURBS", "Riveted Plate"), QT_TRANSLATE_NOOP("DNURBS", "Armour"), QT_TRANSLATE_NOOP("DNURBS", "A bevelled plate with four rivets; joins any way round."), false, false},
        {"armour_tread", QT_TRANSLATE_NOOP("DNURBS", "Tread Plate"), QT_TRANSLATE_NOOP("DNURBS", "Armour"), QT_TRANSLATE_NOOP("DNURBS", "Raised lens bars two ways, like a floor plate; joins any way round."), false, false},
        {"rope", QT_TRANSLATE_NOOP("DNURBS", "Rope"), QT_TRANSLATE_NOOP("DNURBS", "Cable"), QT_TRANSLATE_NOOP("DNURBS", "Three strands twisted along u; joins along u."), false, false},
        {"cable_twist", QT_TRANSLATE_NOOP("DNURBS", "Twisted Cable"), QT_TRANSLATE_NOOP("DNURBS", "Cable"), QT_TRANSLATE_NOOP("DNURBS", "Two strands twisted along u; joins along u."), false, false},
        {"wire_square", QT_TRANSLATE_NOOP("DNURBS", "Square Wire Mesh"), QT_TRANSLATE_NOOP("DNURBS", "Wire Mesh"), QT_TRANSLATE_NOOP("DNURBS", "Fine round wires woven two by two; joins any way round."), false, false},
        {"wire_expanded", QT_TRANSLATE_NOOP("DNURBS", "Expanded Mesh"), QT_TRANSLATE_NOOP("DNURBS", "Wire Mesh"), QT_TRANSLATE_NOOP("DNURBS", "A sheet cut into long diamond openings, its strands twisted; joins where the faces run one way."), false, false},
        {"truchet_arcs", QT_TRANSLATE_NOOP("DNURBS", "Truchet Arcs"), QT_TRANSLATE_NOOP("DNURBS", "Truchet"), QT_TRANSLATE_NOOP("DNURBS", "Two quarter arcs; with RandomRotate they wind at random and stay joined."), false, true},
        {"egg_crate", QT_TRANSLATE_NOOP("DNURBS", "Egg Crate"), QT_TRANSLATE_NOOP("DNURBS", "Relief"), QT_TRANSLATE_NOOP("DNURBS", "Bumps and dips in turn; joins any way round."), false, false},
        {"waffle", QT_TRANSLATE_NOOP("DNURBS", "Waffle"), QT_TRANSLATE_NOOP("DNURBS", "Relief"), QT_TRANSLATE_NOOP("DNURBS", "A raised grid with pockets; joins any way round."), false, false},
        {"knurl", QT_TRANSLATE_NOOP("DNURBS", "Knurl"), QT_TRANSLATE_NOOP("DNURBS", "Relief"), QT_TRANSLATE_NOOP("DNURBS", "Small pyramids, four a face; joins any way round."), false, false},
        {"pyramid", QT_TRANSLATE_NOOP("DNURBS", "Pyramid"), QT_TRANSLATE_NOOP("DNURBS", "Relief"), QT_TRANSLATE_NOOP("DNURBS", "One pyramid on a slab; joins any way round."), false, false},
        {"wavefin", QT_TRANSLATE_NOOP("DNURBS", "Wave Fin"), QT_TRANSLATE_NOOP("DNURBS", "Relief"), QT_TRANSLATE_NOOP("DNURBS", "A thin fin along u with a waving top; joins along u."), false, false},
        {"stud", QT_TRANSLATE_NOOP("DNURBS", "Stud"), QT_TRANSLATE_NOOP("DNURBS", "Standalone"), QT_TRANSLATE_NOOP("DNURBS", "A domed stud, a piece of its own."), false, false},
        {"brace", QT_TRANSLATE_NOOP("DNURBS", "Cross Brace"), QT_TRANSLATE_NOOP("DNURBS", "Standalone"), QT_TRANSLATE_NOOP("DNURBS", "Two crossing bars, a piece of its own."), false, false},
        {"knot", QT_TRANSLATE_NOOP("DNURBS", "Knot"), QT_TRANSLATE_NOOP("DNURBS", "Standalone"), QT_TRANSLATE_NOOP("DNURBS", "A trefoil knot, a piece of its own."), false, false},
    };
    return list;
}

const TileUnitInfo* tileBuiltInInfoOf(const std::string& name)
{
    std::string key = name;
    for (char& ch : key) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    for (const auto& i : tileBuiltInInfo())
        if (i.name == key) return &i;
    return nullptr;
}

const std::vector<std::string>& tileCategories()
{
    static const std::vector<std::string> c = {
        QT_TRANSLATE_NOOP("DNURBS", "Weave"),    QT_TRANSLATE_NOOP("DNURBS", "Knit"),      QT_TRANSLATE_NOOP("DNURBS", "Chain"),
        QT_TRANSLATE_NOOP("DNURBS", "Lattice"),  QT_TRANSLATE_NOOP("DNURBS", "Perforated"), QT_TRANSLATE_NOOP("DNURBS", "Scales"),
        QT_TRANSLATE_NOOP("DNURBS", "Quilting"), QT_TRANSLATE_NOOP("DNURBS", "Armour"),    QT_TRANSLATE_NOOP("DNURBS", "Cable"),
        QT_TRANSLATE_NOOP("DNURBS", "Wire Mesh"), QT_TRANSLATE_NOOP("DNURBS", "Truchet"),  QT_TRANSLATE_NOOP("DNURBS", "Relief"),
        QT_TRANSLATE_NOOP("DNURBS", "Standalone")};
    return c;
}

const std::vector<std::string>& tileBuiltInNames()
{
    static const std::vector<std::string> n = [] {
        std::vector<std::string> v;
        for (const auto& i : tileBuiltInInfo()) v.push_back(i.name);
        return v;
    }();
    return n;
}

std::string tileBuiltInTitle(const std::string& name)
{
    const TileUnitInfo* i = tileBuiltInInfoOf(name);
    return i ? i->title : name;
}

std::optional<ON_Mesh> tileBuiltIn(const std::string& name)
{
    static std::mutex m;
    static std::map<std::string, ON_Mesh> made;
    // "lattice" (the first library's corner struts, which did not join) is now the body-centred lattice.
    std::string key = name;
    for (char& ch : key) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    const TileUnitInfo* info = tileBuiltInInfoOf(key == "lattice" ? std::string("lattice_bcc") : key);
    if (!info) return std::nullopt;
    std::lock_guard<std::mutex> lock(m);
    if (auto it = made.find(info->name); it != made.end()) return it->second;
    ON_Mesh u = makeUnit(info->name);
    made[info->name] = u;
    return u;
}

}  // namespace dn

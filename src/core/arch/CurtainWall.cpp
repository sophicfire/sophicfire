// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 59F: a curtain wall on one storey of one facade (core/arch/CurtainWall.h). Our own code.
#include "core/arch/CurtainWall.h"

#include <algorithm>
#include <cmath>

#include "core/Panelize.h"
#include "core/StructureQuick.h"

namespace dn::arch::building::curtain {

namespace {

double bearingOf(const ON_3dVector& v)
{
    if (std::fabs(v.z) > 0.999 * v.Length() || !(std::hypot(v.x, v.y) > 1e-12)) return -1;
    double b = std::atan2(v.x, v.y) * 180 / ON_PI;
    if (b < 0) b += 360;
    return b;
}

double wrap(double u, double L)
{
    if (!(L > 0)) return u;
    u = std::fmod(u, L);
    return u < 0 ? u + L : u;
}

// The band's nodes: row r, line k at [r * K + k].
struct Grid {
    int R = 0, K = 0, C = 0;  // rows, lines, columns of cells
    std::vector<ON_3dPoint> P;
    std::vector<ON_3dVector> N, T;  // outward normal, along the facade
    const ON_3dPoint& p(int r, int k) const { return P[size_t(r * K + (k % K))]; }
    const ON_3dVector& n(int r, int k) const { return N[size_t(r * K + (k % K))]; }
    const ON_3dVector& t(int r, int k) const { return T[size_t(r * K + (k % K))]; }
    std::array<ON_3dPoint, 4> cell(int r, int k) const { return {p(r, k), p(r, k + 1), p(r + 1, k + 1), p(r + 1, k)}; }
};

Grid nodes(const Band& b, const Params& prm, double* moved)
{
    Grid g;
    g.R = int(b.rows.size());
    g.K = int(std::min(b.u0.size(), b.u1.size()));
    if (g.R < 2 || g.K < 2) return g;
    g.C = b.closed ? g.K : g.K - 1;
    const double z0 = b.rows.front(), z1 = b.rows.back(), H = z1 - z0;
    const double h = std::max(0.05 * prm.module * prm.m, 1e-6 * prm.m);
    g.P.resize(size_t(g.R * g.K)), g.N.resize(g.P.size()), g.T.resize(g.P.size());
    for (int r = 0; r < g.R; ++r)
        for (int k = 0; k < g.K; ++k) {
            const double z = b.rows[size_t(r)], t = H > 0 ? (z - z0) / H : 0;
            double u = b.u0[size_t(k)] + (b.u1[size_t(k)] - b.u0[size_t(k)]) * t;
            if (b.closed) u = wrap(u, b.L);
            const size_t i = size_t(r * g.K + k);
            g.P[i] = b.at(u, z);
            g.N[i] = b.normal(u, z);
            ON_3dVector T = b.at(u + h, z) - b.at(u - h, z);
            T.z = 0;
            if (!T.Unitize()) T = ON_CrossProduct(ON_3dVector(0, 0, 1), g.N[i]);
            g.T[i] = T;
        }
    if (prm.planarize) {
        // 59B's planarize: the least move of the nodes along the surface's normal that makes every panel flat.
        PanelMesh mesh;
        mesh.points = g.P;
        for (int r = 0; r + 1 < g.R; ++r)
            for (int k = 0; k < g.C; ++k) {
                const int a = r * g.K + k, bb = r * g.K + (k + 1) % g.K, c = (r + 1) * g.K + (k + 1) % g.K, d = (r + 1) * g.K + k;
                // counterclockwise seen from outside
                const ON_3dVector nn = ON_CrossProduct(g.P[size_t(bb)] - g.P[size_t(a)], g.P[size_t(d)] - g.P[size_t(a)]);
                if (nn * g.N[size_t(a)] >= 0) mesh.faces.push_back({a, bb, c, d});
                else mesh.faces.push_back({a, d, c, bb});
            }
        const double mv = planarizePanels(mesh, 0.0005 * prm.m);
        if (moved) *moved = std::max(*moved, mv);
        if (mesh.points.size() == g.P.size()) g.P = mesh.points;
    }
    return g;
}

double quadArea(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, const ON_3dPoint& d)
{
    return 0.5 * ON_CrossProduct(c - a, d - b).Length();
}

// A straight member from A to B: its face out (at `out` along the normal) and its two sides (from `in` to `out`), `half`
// either side of the line along s.
void member(Quads& q, const ON_3dPoint& A, const ON_3dPoint& B, ON_3dVector s, const ON_3dVector& nA, const ON_3dVector& nB, double half, double out, double in, int bay,
            bool faceOut = true)
{
    ON_3dVector ax = B - A;
    if (!ax.Unitize()) return;
    // One normal for the whole member (square to its line): every face exactly flat, one display quad each.
    ON_3dVector n = nA + nB;
    n = n - ax * (n * ax);
    if (!n.Unitize()) return;
    s = ON_CrossProduct(n, ax) * (ON_CrossProduct(n, ax) * s < 0 ? -1.0 : 1.0);
    if (!s.Unitize()) return;
    const ON_3dPoint AoL = A - s * half + n * out, AoR = A + s * half + n * out, BoL = B - s * half + n * out, BoR = B + s * half + n * out;
    const ON_3dPoint AiL = A - s * half + n * in, AiR = A + s * half + n * in, BiL = B - s * half + n * in, BiR = B + s * half + n * in;
    if (faceOut) q.add(AoL, AoR, BoR, BoL, n, bay);
    q.add(AiR, BiR, BoR, AoR, s, bay);
    q.add(AoL, BoL, BiL, AiL, -s, bay);
}

void classify(const Grid& g, const Band& b, const Params& p, const dn::structure::Flatness& f, int kinds[3], std::vector<int>* each, double* maxWarp, double* maxShare)
{
    const double mpu = 1.0 / p.m;
    for (int r = 0; r + 1 < g.R; ++r)
        for (int k = 0; k < g.C; ++k) {
            const auto c = g.cell(r, k);
            double diag = 0;
            const double w = dn::structure::panelWarp({c[0], c[1], c[2], c[3]}, diag);
            const int kind = dn::structure::panelKind(w, diag, mpu, f);
            ++kinds[kind];
            if (each) each->push_back(kind);
            if (maxWarp && w > *maxWarp) *maxWarp = w;
            if (maxShare && diag > 0 && w / diag > *maxShare) *maxShare = w / diag;
        }
    (void)b;
}

}  // namespace

void Quads::add(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, const ON_3dPoint& d, const ON_3dVector& want, int bayNo)
{
    const ON_3dVector n = ON_CrossProduct(c - a, d - b);
    if (!(n.Length() > 0)) return;
    const int i = int(pts.size());
    pts.push_back(a), pts.push_back(b), pts.push_back(c), pts.push_back(d);
    if (n * want >= 0) quads.push_back({i, i + 1, i + 2, i + 3});
    else quads.push_back({i, i + 3, i + 2, i + 1});
    bay.push_back(bayNo);
    bearing.push_back(bearingOf(want));
    area += 0.5 * n.Length();
}

std::vector<double> divide(double L, double module, bool closed, double start)
{
    std::vector<double> u;
    if (!(L > 0) || !(module > 0)) return u;
    if (closed) {
        const int K = std::max(3, int(std::lround(L / module)));
        for (int k = 0; k < K; ++k) u.push_back(wrap(start + k * L / K, L));
        return u;
    }
    const int n = std::max(1, int(std::lround(L / module)));
    for (int k = 0; k <= n; ++k) u.push_back(k * L / n);
    return u;
}

double principalSlope(const SurfaceAt& at, const NormalAt& normal, double u, double z, double hu, double hz, double most)
{
    if (!(hu > 0) || !(hz > 0)) return 0;
    const ON_3dPoint S = at(u, z);
    const ON_3dVector Su = (at(u + hu, z) - at(u - hu, z)) / (2 * hu), Sz = (at(u, z + hz) - at(u, z - hz)) / (2 * hz);
    const ON_3dVector Suu = (at(u + hu, z) - 2 * S + at(u - hu, z)) / (hu * hu), Szz = (at(u, z + hz) - 2 * S + at(u, z - hz)) / (hz * hz);
    const ON_3dVector Suz = (at(u + hu, z + hz) - at(u + hu, z - hz) - at(u - hu, z + hz) + at(u - hu, z - hz)) / (4 * hu * hz);
    ON_3dVector n = ON_CrossProduct(Su, Sz);
    if (!n.Unitize()) return 0;
    if (n * normal(u, z) < 0) n = -n;
    const double E = Su * Su, F = Su * Sz, G = Sz * Sz, Lc = Suu * n, M = Suz * n, N = Szz * n;
    const double W = E * G - F * F;
    if (!(W > 1e-12)) return 0;
    // Principal directions (du : dz): (E M - F L) du^2 + (E N - G L) du dz + (F N - G M) dz^2 = 0.
    const double A = E * M - F * Lc, B = E * N - G * Lc, C = F * N - G * M;
    // Umbilic or flat: the two curvatures (nearly) the same.
    const double H = (E * N - 2 * F * M + G * Lc) / (2 * W), K = (Lc * N - M * M) / W;
    const double disc = H * H - K;
    if (!(disc > 1e-10) || std::sqrt(std::max(0.0, disc)) < 0.02 * std::max(std::fabs(H), 1e-3)) return 0;
    double du = 0;
    if (std::fabs(A) < 1e-12) {
        if (std::fabs(B) < 1e-12) return 0;
        du = -C / B;  // the other direction is level (dz = 0)
    } else {
        const double q = B * B - 4 * A * C;
        if (q < 0) return 0;
        const double r1 = (-B + std::sqrt(q)) / (2 * A), r2 = (-B - std::sqrt(q)) / (2 * A);
        du = std::fabs(r1) < std::fabs(r2) ? r1 : r2;
    }
    if (!std::isfinite(du)) return 0;
    return std::clamp(du, -most, most);
}

void measure(const Band& b, const Params& p, const dn::structure::Flatness& f, int kinds[3])
{
    const Grid g = nodes(b, p, nullptr);
    if (g.C <= 0) return;
    classify(g, b, p, f, kinds, nullptr, nullptr, nullptr);
}

void build(const Band& b, const Params& p, const dn::structure::Flatness& f, Out& o)
{
    const Grid g = nodes(b, p, &o.planarMove);
    if (g.C <= 0) return;
    const double m = p.m;
    std::vector<int> kindOf;
    classify(g, b, p, f, o.kinds, &kindOf, &o.maxWarp, &o.maxWarpShare);
    o.columns += g.C;
    const double gOut = 0.02 * m;  // the glass just outside the surface (it covers the slab's edge)
    auto at = [&](int r, int k, double off) { return g.p(r, k) + g.n(r, k) * off; };
    auto wantOf = [&](int r, int k) { return g.n(r, k) + g.n(r + 1, k) + g.n(r, k + 1) + g.n(r + 1, k + 1); };
    // The panels: one face each (simple detail: the vision rows of a column one face, a straight facade's columns one).
    for (int r = 0; r + 1 < g.R; ++r)
        for (int k = 0; k < g.C; ++k) {
            const bool sp = size_t(r) < b.spandrel.size() && b.spandrel[size_t(r)];
            const int kind = kindOf[size_t(r * g.C + k)];
            const double a = quadArea(g.p(r, k), g.p(r, k + 1), g.p(r + 1, k + 1), g.p(r + 1, k));
            if (sp) ++o.spandrels, o.spandrelArea += a;
            else ++o.vision, o.glassArea += a;
            if (!p.detailed) continue;
            Quads& q = sp ? o.spandrel : o.glass[kind];
            q.add(at(r, k, gOut), at(r, k + 1, gOut), at(r + 1, k + 1, gOut), at(r + 1, k, gOut), wantOf(r, k), k);
        }
    if (!p.detailed) {
        // Rows of the same sort together; a straight facade's columns together.
        int r = 0;
        while (r + 1 < g.R) {
            const bool sp = size_t(r) < b.spandrel.size() && b.spandrel[size_t(r)];
            int r1 = r + 1;
            while (r1 + 1 < g.R && (size_t(r1) < b.spandrel.size() && b.spandrel[size_t(r1)]) == sp) ++r1;
            Quads& q = sp ? o.spandrel : o.glass[0];
            if (b.straight && !b.closed) {
                q.add(at(r, 0, gOut), at(r, g.K - 1, gOut), at(r1, g.K - 1, gOut), at(r1, 0, gOut), wantOf(r, 0), -1);
            } else {
                for (int k = 0; k < g.C; ++k) q.add(at(r, k, gOut), at(r, k + 1, gOut), at(r1, k + 1, gOut), at(r1, k, gOut), wantOf(r, k), k);
            }
            r = r1;
        }
        return;
    }
    // Mullions: each line from row to row; stick: strong caps standing out, unitized: slim.
    const double mHalf = (p.mullion > 0 ? 0.5 * p.mullion : p.stick ? 0.0325 : 0.0275) * m, mOut = gOut + (p.mullionDepth > 0 ? p.mullionDepth : p.stick ? 0.09 : 0.05) * m, mIn = gOut - 0.10 * m;
    // (the transoms stay inside the mullions, however little those stand out)
    const double tHalf = (p.transom > 0 ? 0.5 * p.transom : 0.0275) * m, tOut = gOut + std::min(p.stick ? 0.012 : 0.04, p.mullionDepth > 0 ? 0.8 * p.mullionDepth : 1.0) * m, tIn = gOut - 0.08 * m;
    // (an open facade's last line is the next facade's first: a ring's facades share their corners)
    const int lines = b.closed || b.last ? g.K : g.K - 1;
    for (int k = 0; k < lines; ++k) {
        const bool strong = size_t(k) < b.strong.size() && b.strong[size_t(k)];
        const double h = strong ? 2.2 * mHalf : mHalf, out = strong ? mOut + 0.12 * m : mOut;
        for (int r = 0; r + 1 < g.R; ++r) member(o.frame, g.p(r, k), g.p(r + 1, k), g.t(r, k), g.n(r, k), g.n(r + 1, k), h, out, mIn, k);
    }
    // Transoms along each row (the head row only on the facade's top band: the band above has it as its foot).
    for (int r = 0; r < g.R; ++r) {
        if (r == g.R - 1 && !b.head) continue;
        for (int k = 0; k < g.C; ++k) {
            const ON_3dPoint A = g.p(r, k), B = g.p(r, k + 1);
            ON_3dVector ax = B - A;
            if (!ax.Unitize()) continue;
            ON_3dVector up = ON_CrossProduct(g.n(r, k), ax);
            if (up.z < 0) up = -up;
            member(o.frame, A, B, up, g.n(r, k), g.n(r, k + 1), tHalf, tOut, tIn, k);
        }
    }
    // Fins: thin plates out from the mullions (every line; every other one when the module is under 1.2 m).
    if (p.fins > 0) {
        const int every = p.module < 1.2 ? 2 : 1;
        const double fo = std::clamp(p.fins, 0.1, 2.0) * m;
        for (int k = 0; k < lines; k += every)
            for (int r = 0; r + 1 < g.R; ++r) member(o.fins, g.p(r, k), g.p(r + 1, k), g.t(r, k), g.n(r, k), g.n(r + 1, k), 0.02 * m, mOut + fo, mOut - 0.01 * m, k);
    }
    // Double skin (49B's double-skin): a second glass skin out by its gap, one pane a column the storey high, slim
    // mullions, a walkway grating at the slab.
    if (p.doubleSkin) {
        const double gap = std::clamp(p.skinGap, 0.3, 3.0) * m;
        const int R1 = g.R - 1;
        for (int k = 0; k < g.C; ++k) {
            o.skin.add(at(0, k, gap), at(0, k + 1, gap), at(R1, k + 1, gap), at(R1, k, gap), wantOf(0, k), k);
            const ON_3dVector up(0, 0, 1);
            o.walkway.add(at(0, k, mOut + 0.05 * m), at(0, k, gap - 0.05 * m), at(0, k + 1, gap - 0.05 * m), at(0, k + 1, mOut + 0.05 * m), up, k);
        }
        for (int k = 0; k < lines; ++k)
            member(o.skinFrame, at(0, k, 0), at(R1, k, 0), g.t(0, k), g.n(0, k), g.n(R1, k), 0.02 * m, gap + 0.04 * m, gap - 0.04 * m, k);
    }
}

}  // namespace dn::arch::building::curtain

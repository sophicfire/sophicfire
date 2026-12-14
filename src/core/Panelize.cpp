// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/Panelize.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace dn {

namespace {

// The gap between a quad's diagonals along their common normal: zero exactly when the quad is flat.
double diagonalGap(const ON_3dVector& a, const ON_3dVector& b, const ON_3dVector& c, const ON_3dVector& d)
{
    const ON_3dVector n = ON_CrossProduct(c - a, d - b);
    const double len = n.Length();
    if (len < 1e-30) return 0.0;
    return (n * (b - a)) / len;
}

// Conjugate gradients for A x = b, A symmetric positive definite and given as a function.
template <class Apply>
void conjugateGradients(const Apply& apply, const std::vector<double>& b, std::vector<double>& x, int maxIter, double relTol)
{
    const size_t n = b.size();
    x.assign(n, 0.0);
    std::vector<double> r = b, p = b, Ap(n);
    double rr = 0;
    for (double t : r) rr += t * t;
    const double stop = relTol * relTol * std::max(rr, 1e-300);
    for (int k = 0; k < maxIter && rr > stop; ++k) {
        apply(p, Ap);
        double pAp = 0;
        for (size_t i = 0; i < n; ++i) pAp += p[i] * Ap[i];
        if (!(pAp > 0)) break;
        const double a = rr / pAp;
        double rn = 0;
        for (size_t i = 0; i < n; ++i) {
            x[i] += a * p[i];
            r[i] -= a * Ap[i];
            rn += r[i] * r[i];
        }
        const double beta = rn / rr;
        rr = rn;
        for (size_t i = 0; i < n; ++i) p[i] = r[i] + beta * p[i];
    }
}

}  // namespace

double planarizePanels(PanelMesh& mesh, double tol)
{
    // Flat quads by the smallest move (the user, 2026-11-15: clean u/v lines, every quad really flat): each point moves only
    // along its surface normal (so the grid's lines stay as clean as they were: nothing slides along the surface), by
    // amounts t; among all t that make every quad flat, the one with the least total move. Each step solves
    //     min |t + dt|^2  with  J dt = -r
    // (r: the quads' gaps between diagonals, J: their change with t) through (J J^T) lambda = J t - r, dt = J^T lambda - t.
    // A twisted surface (saddle-like, its u lines straight) cannot have flat quads along u and v without moving about a
    // quarter of its twist times its width, however fine the grid; the move is reported, never hidden.
    const size_t nv = mesh.points.size();
    std::vector<std::array<int, 4>> quads;
    for (const auto& f : mesh.faces)
        if (f.size() == 4) quads.push_back({f[0], f[1], f[2], f[3]});
    if (quads.empty() || nv == 0) return 0;
    // The directions each point may move in: one per smooth fan of faces round it (an inside point: its normal; on a crease
    // two, one for each side; where three or more meet, any way).
    std::vector<std::vector<ON_3dVector>> fans(nv);
    for (const auto& f : mesh.faces) {
        ON_3dVector n(0, 0, 0);
        for (size_t k = 0; k < f.size(); ++k) {
            const ON_3dPoint &p = mesh.points[size_t(f[k])], &q = mesh.points[size_t(f[(k + 1) % f.size()])];
            n += ON_3dVector((p.y - q.y) * (p.z + q.z), (p.z - q.z) * (p.x + q.x), (p.x - q.x) * (p.y + q.y));
        }
        if (!n.Unitize()) continue;
        for (int v : f) {
            auto& fan = fans[size_t(v)];
            bool joined = false;
            for (auto& c : fan) {
                ON_3dVector u = c;
                if (u.Unitize() && u * n >= std::cos(25.0 * ON_PI / 180.0)) {
                    c += n;
                    joined = true;
                    break;
                }
            }
            if (!joined) fan.push_back(n);
        }
    }
    std::vector<size_t> first(nv + 1, 0);  // point i's amounts are t[first[i] .. first[i+1])
    std::vector<ON_3dVector> dir;
    for (size_t i = 0; i < nv; ++i) {
        first[i] = dir.size();
        // The normal; on a crease one per side (two), where three or more sides meet any way.
        auto& fan = fans[i];
        if (fan.size() >= 3) {
            dir.push_back(ON_3dVector(1, 0, 0));
            dir.push_back(ON_3dVector(0, 1, 0));
            dir.push_back(ON_3dVector(0, 0, 1));
        } else {
            for (auto c : fan)
                if (c.Unitize()) dir.push_back(c);
        }
    }
    first[nv] = dir.size();
    const size_t nd = dir.size(), m = quads.size();
    std::vector<ON_3dVector> x0(nv);
    for (size_t i = 0; i < nv; ++i) x0[i] = ON_3dVector(mesh.points[i]);
    std::vector<double> t(nd, 0.0);
    auto place = [&](const std::vector<double>& amount) {
        std::vector<ON_3dVector> x = x0;
        for (size_t i = 0; i < nv; ++i)
            for (size_t k = first[i]; k < first[i + 1]; ++k) x[i] += amount[k] * dir[k];
        return x;
    };
    auto gaps = [&](const std::vector<ON_3dVector>& x, std::vector<double>& r) {
        r.resize(m);
        double worst = 0;
        for (size_t q = 0; q < m; ++q) {
            r[q] = diagonalGap(x[size_t(quads[q][0])], x[size_t(quads[q][1])], x[size_t(quads[q][2])], x[size_t(quads[q][3])]);
            worst = std::max(worst, std::abs(r[q]));
        }
        return worst;
    };
    std::vector<ON_3dVector> x = x0;
    std::vector<double> r;
    double worst = gaps(x, r);
    if (worst <= 0.1 * tol) return 0;
    // Damped: minimise |r|^2 + mu |t|^2 by Gauss-Newton steps, mu going down (each mu's answer the start of the next), so
    // the moves grow only as far as flatness needs (a closed twisted tower untwists a good deal; a big jump at once would
    // leave the straight-line model of the gaps far behind).
    struct Entry {
        size_t k;
        double d;
    };
    auto jacobian = [&](const std::vector<ON_3dVector>& at, const std::vector<double>& rr) {
        std::vector<std::vector<Entry>> J(m);
        for (size_t q = 0; q < m; ++q) {
            ON_3dVector v[4] = {at[size_t(quads[q][0])], at[size_t(quads[q][1])], at[size_t(quads[q][2])], at[size_t(quads[q][3])]};
            const double h = 1e-7 * std::max(1.0, (v[2] - v[0]).Length());
            for (int c = 0; c < 4; ++c) {
                const size_t i = size_t(quads[q][size_t(c)]);
                for (size_t k = first[i]; k < first[i + 1]; ++k) {
                    ON_3dVector u[4] = {v[0], v[1], v[2], v[3]};
                    u[c] += h * dir[k];
                    J[q].push_back({k, (diagonalGap(u[0], u[1], u[2], u[3]) - rr[q]) / h});
                }
            }
        }
        return J;
    };
    auto energyOf = [&](const std::vector<double>& rr, const std::vector<double>& tt, double mu) {
        double e = 0;
        for (double v : rr) e += v * v;
        for (double v : tt) e += mu * v * v;
        return e;
    };
    for (double mu = 1.0; mu >= 1e-12 && worst > 0.1 * tol; mu *= 0.1) {
        double lambda = 0;  // extra damping when a step goes too far
        for (int iter = 0; iter < 25 && worst > 0.1 * tol; ++iter) {
            const auto J = jacobian(x, r);
            std::vector<double> g(nd, 0.0);
            for (size_t q = 0; q < m; ++q)
                for (const auto& e : J[q]) g[e.k] += e.d * r[q];
            for (size_t k = 0; k < nd; ++k) g[k] += mu * t[k];
            const double E = energyOf(r, t, mu);
            bool stepped = false;
            for (int tries = 0; tries < 10 && !stepped; ++tries) {
                auto apply = [&](const std::vector<double>& vin, std::vector<double>& out) {
                    out.assign(nd, 0.0);
                    for (size_t q = 0; q < m; ++q) {
                        double dot = 0;
                        for (const auto& e : J[q]) dot += e.d * vin[e.k];
                        for (const auto& e : J[q]) out[e.k] += e.d * dot;
                    }
                    for (size_t k = 0; k < nd; ++k) out[k] += (mu + lambda) * vin[k];
                };
                std::vector<double> rhs(nd), dt;
                for (size_t k = 0; k < nd; ++k) rhs[k] = -g[k];
                conjugateGradients(apply, rhs, dt, 2000, 1e-10);
                std::vector<double> tt = t;
                for (size_t k = 0; k < nd; ++k) tt[k] += dt[k];
                const std::vector<ON_3dVector> xt = place(tt);
                std::vector<double> rt;
                const double wt = gaps(xt, rt);
                if (energyOf(rt, tt, mu) < E) {
                    const bool small = E - energyOf(rt, tt, mu) < 1e-14 * E;
                    t.swap(tt);
                    x = xt;
                    r.swap(rt);
                    worst = wt;
                    stepped = true;
                    lambda *= 0.3;
                    if (small) iter = 1000;
                } else {
                    lambda = std::max(1e-9, lambda * 10);
                }
            }
            if (!stepped) break;
        }
    }
    double moved = 0;
    for (size_t i = 0; i < nv; ++i) {
        moved = std::max(moved, (x[i] - x0[i]).Length());
        mesh.points[i] = ON_3dPoint(x[i]);
    }
    return moved;
}

}  // namespace dn

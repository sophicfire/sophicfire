// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Squish.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <utility>
#include <vector>

#include "core/CurveTools.h"
#include "core/SquishBack.h"
#include "core/Measure.h"
#include "core/Rebuild.h"
#include "core/SplitIso.h"
#include "core/SurfaceTools.h"
#include "core/Unroll.h"

namespace dn {

namespace {

// ---- the solver: pieces (triangles, or a grid's cells) each kept as near its own shape as the whole allows

// A piece: a few vertices and their shape at rest (as on the surface, laid in its own plane), anticlockwise.
struct Piece {
    std::array<int, 4> v{};
    int n = 3;
    std::array<ON_2dPoint, 4> rest{};
};

// The shape of 3D points a..d in their own plane (normal from the diagonals for four), anticlockwise seen from that
// normal; points in a line are laid along it.
Piece pieceOf(const std::vector<ON_3dPoint>& P, std::array<int, 4> v, int n)
{
    Piece pc;
    pc.v = v, pc.n = n;
    const ON_3dPoint& a = P[size_t(v[0])];
    ON_3dVector normal = n == 3 ? ON_CrossProduct(P[size_t(v[1])] - a, P[size_t(v[2])] - a)
                                : ON_CrossProduct(P[size_t(v[2])] - a, P[size_t(v[3])] - P[size_t(v[1])]);
    ON_3dVector e1(0, 0, 0);
    double longest = 0;
    for (int k = 1; k < n; ++k)
        if (const ON_3dVector d = P[size_t(v[k])] - a; d.Length() > longest) longest = d.Length(), e1 = d;
    if (longest < 1e-300) return pc;  // all at one point: rest all at the origin
    e1.Unitize();
    ON_3dVector e2 = ON_CrossProduct(normal, e1);
    if (!e2.Unitize()) e2 = ON_3dVector::ZeroVector;  // in a line
    for (int k = 0; k < n; ++k) {
        const ON_3dVector d = P[size_t(v[k])] - a;
        pc.rest[size_t(k)] = ON_2dPoint(d * e1, d * e2);
    }
    return pc;
}

struct Sparse {  // symmetric, rows of (column, value)
    std::vector<std::vector<std::pair<int, double>>> rows;
    std::vector<double> diag;
    void build(int n, const std::vector<Piece>& pieces, const std::vector<double>& weight, int pin)
    {
        rows.assign(size_t(n), {});
        auto add = [&](int i, int j, double w) { rows[size_t(i)].emplace_back(j, w); };
        for (size_t p = 0; p < pieces.size(); ++p) {
            const Piece& pc = pieces[p];
            for (int k = 0; k < pc.n; ++k) {
                const int a = pc.v[size_t(k)], b = pc.v[size_t((k + 1) % pc.n)];
                const double w = weight[4 * p + size_t(k)];
                add(a, a, w), add(b, b, w), add(a, b, -w), add(b, a, -w);
            }
        }
        add(pin, pin, 1);
        diag.assign(size_t(n), 1);
        for (int i = 0; i < n; ++i) {
            auto& r = rows[size_t(i)];
            if (r.empty()) r.emplace_back(i, 1.0);  // a point no piece has: stays
            std::sort(r.begin(), r.end());
            std::vector<std::pair<int, double>> merged;
            for (const auto& e : r)
                if (!merged.empty() && merged.back().first == e.first) merged.back().second += e.second;
                else merged.push_back(e);
            r = std::move(merged);
            for (const auto& e : r)
                if (e.first == i && e.second > 0) diag[size_t(i)] = e.second;
        }
    }
    void times(const std::vector<double>& x, std::vector<double>& y) const
    {
        y.assign(x.size(), 0);
        for (size_t i = 0; i < rows.size(); ++i) {
            double s = 0;
            for (const auto& e : rows[i]) s += e.second * x[size_t(e.first)];
            y[i] = s;
        }
    }
};

// Conjugate gradients (scaled by the diagonal), from x as it is.
void solveCg(const Sparse& A, const std::vector<double>& b, std::vector<double>& x, double relTol)
{
    const size_t n = b.size();
    std::vector<double> r(n), z(n), p(n), Ap(n);
    A.times(x, Ap);
    double bb = 0;
    for (size_t i = 0; i < n; ++i) r[i] = b[i] - Ap[i], bb += b[i] * b[i];
    const double stop = relTol * relTol * std::max(bb, 1e-300);
    double rz = 0;
    for (size_t i = 0; i < n; ++i) z[i] = r[i] / A.diag[i], p[i] = z[i], rz += r[i] * z[i];
    for (size_t it = 0; it < 4 * n + 20; ++it) {
        double rr = 0;
        for (size_t i = 0; i < n; ++i) rr += r[i] * r[i];
        if (rr <= stop) break;
        A.times(p, Ap);
        double pAp = 0;
        for (size_t i = 0; i < n; ++i) pAp += p[i] * Ap[i];
        if (pAp <= 0) break;
        const double alpha = rz / pAp;
        double rzNew = 0;
        for (size_t i = 0; i < n; ++i) {
            x[i] += alpha * p[i], r[i] -= alpha * Ap[i];
            z[i] = r[i] / A.diag[i], rzNew += r[i] * z[i];
        }
        const double beta = rzNew / rz;
        rz = rzNew;
        for (size_t i = 0; i < n; ++i) p[i] = z[i] + beta * p[i];
    }
}

// A symmetric positive matrix nonzero only within `w` of its diagonal, factored once (Cholesky) and solved many times:
// a grid numbered row by row has all its neighbours within a row and one of each other.
struct Banded {
    int n = 0, w = 0;
    std::vector<double> L;  // row i, column j (i - w <= j <= i) at i * (w + 1) + j - i + w
    Banded(int n_, int w_) : n(n_), w(w_), L(size_t(n_) * size_t(w_ + 1), 0.0) {}
    double& at(int i, int j) { return L[size_t(i) * size_t(w + 1) + size_t(j - i + w)]; }
    void add(int i, int j, double v)
    {
        if (j > i) std::swap(i, j);
        if (i - j <= w) at(i, j) += v;
    }
    bool factor()
    {
        for (int i = 0; i < n; ++i)
            for (int j = std::max(0, i - w); j <= i; ++j) {
                double s = at(i, j);
                for (int k = std::max(std::max(0, i - w), j - w); k < j; ++k) s -= at(i, k) * at(j, k);
                if (i == j) {
                    if (s <= 0) return false;
                    at(i, i) = std::sqrt(s);
                } else
                    at(i, j) = s / at(j, j);
            }
        return true;
    }
    void solve(std::vector<double>& x)
    {
        for (int i = 0; i < n; ++i) {
            double s = x[size_t(i)];
            for (int k = std::max(0, i - w); k < i; ++k) s -= at(i, k) * x[size_t(k)];
            x[size_t(i)] = s / at(i, i);
        }
        for (int i = n - 1; i >= 0; --i) {
            double s = x[size_t(i)];
            for (int k = i + 1; k <= std::min(n - 1, i + w); ++k) s -= at(k, i) * x[size_t(k)];
            x[size_t(i)] = s / at(i, i);
        }
    }
};

// The layout keeping angles best (each triangle's shape kept up to its size), by least squares: two vertices held
// (a at the origin, b on +x at its distance on the surface), the rest found. `w` is how far apart (in numbering) two
// vertices of a triangle can be. False when it cannot be solved.
bool anglesKept(const std::vector<Piece>& tris, int n, int w, int a, int b, double ab, std::vector<ON_2dPoint>& Q)
{
    Banded M(2 * n, 2 * w + 1);
    std::vector<double> rhs(size_t(2 * n), 0.0);
    double big = 0;
    for (const Piece& t : tris) {
        const ON_2dVector e0 = t.rest[2] - t.rest[1], e1 = t.rest[0] - t.rest[2], e2 = t.rest[1] - t.rest[0];
        const double A2 = e2.x * (-e1.y) - e2.y * (-e1.x);  // twice the area
        if (A2 <= 1e-14 * (e0.LengthSquared() + e1.LengthSquared() + e2.LengthSquared())) continue;
        // The gradient of a value linear over the triangle: sum of value_k * g_k; turned a quarter: r_k.
        const ON_2dVector e[3] = {e0, e1, e2};
        double g[3][2], r[3][2];
        for (int k = 0; k < 3; ++k) {
            g[k][0] = -e[k].y / A2, g[k][1] = e[k].x / A2;
            r[k][0] = -g[k][1], r[k][1] = g[k][0];
        }
        const double s = std::sqrt(0.5 * A2);
        // Angles kept: the gradient of v is the gradient of u turned a quarter. Two rows (x and y parts).
        for (int c = 0; c < 2; ++c) {
            int idx[6];
            double val[6];
            for (int k = 0; k < 3; ++k) {
                idx[2 * k] = 2 * t.v[size_t(k)], val[2 * k] = s * r[k][c];
                idx[2 * k + 1] = 2 * t.v[size_t(k)] + 1, val[2 * k + 1] = -s * g[k][c];
            }
            // The matrix keeps one half (each pair of unknowns once): each pair added once.
            for (int p = 0; p < 6; ++p)
                for (int q = p; q < 6; ++q) M.add(idx[p], idx[q], val[p] * val[q]);
        }
        big = std::max(big, s * s / (A2 * A2) * (e0.LengthSquared() + e1.LengthSquared() + e2.LengthSquared()));
    }
    big = 1e6 * std::max(big, 1.0);
    const int held[4] = {2 * a, 2 * a + 1, 2 * b, 2 * b + 1};
    const double to[4] = {0, 0, ab, 0};
    for (int k = 0; k < 4; ++k) M.add(held[k], held[k], big), rhs[size_t(held[k])] += big * to[k];
    // A vertex no triangle reaches (all its triangles a point): kept where it is.
    for (int i = 0; i < 2 * n; ++i)
        if (M.at(i, i) <= 0) M.at(i, i) = 1, rhs[size_t(i)] = 0;
    if (!M.factor()) return false;
    M.solve(rhs);
    Q.resize(size_t(n));
    for (int i = 0; i < n; ++i) Q[size_t(i)] = ON_2dPoint(rhs[size_t(2 * i)], rhs[size_t(2 * i + 1)]);
    return true;
}

// How many pieces lie turned over (a triangle, or either half of a four-sided piece, the other way round from its
// shape on the surface).
int turnedOver(const std::vector<Piece>& pieces, const std::vector<double>& x, const std::vector<double>& y)
{
    int count = 0;
    auto turn = [](double ax, double ay, double bx, double by, double cx, double cy) {
        return (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
    };
    for (const Piece& pc : pieces)
        for (int h = 0; h < pc.n - 2; ++h) {
            const int k1 = h + 1, k2 = h + 2;
            const ON_2dPoint &r0 = pc.rest[0], &r1 = pc.rest[size_t(k1)], &r2 = pc.rest[size_t(k2)];
            const double rest = turn(r0.x, r0.y, r1.x, r1.y, r2.x, r2.y);
            const double size = (r1 - r0).LengthSquared() + (r2 - r0).LengthSquared();
            if (rest <= 1e-9 * size) continue;  // a sliver or a point: no way round
            const int a = pc.v[0], b = pc.v[size_t(k1)], c = pc.v[size_t(k2)];
            if (turn(x[size_t(a)], y[size_t(a)], x[size_t(b)], y[size_t(b)], x[size_t(c)], y[size_t(c)]) <= 0) ++count;
        }
    return count;
}

// Over and over: each piece turned to sit best on where its vertices are (keeping its shape), then all the vertices
// placed where the pieces so turned want them together; until nothing moves more than `settle` (or `rounds` done).
void relax(const std::vector<Piece>& pieces, std::vector<ON_2dPoint>& Q, int rounds, double settle, int w = -1)
{
    const int n = int(Q.size()), pin = pieces.empty() ? 0 : pieces[0].v[0];
    // Each side weighted by one over its length squared (a hair more, so a side shrunk to a point is not without
    // end): a side out by a tenth counts the same small or large, so the small pieces at a pole are kept in shape too.
    double mean = 0;
    int count = 0;
    for (const Piece& pc : pieces)
        for (int k = 0; k < pc.n; ++k)
            if (const double l = pc.rest[size_t(k)].DistanceTo(pc.rest[size_t((k + 1) % pc.n)]); l > 0) mean += l, ++count;
    const double hair = 0.25 * (count ? mean / count : 1);
    std::vector<double> weight(4 * pieces.size(), 0.0);
    for (size_t p = 0; p < pieces.size(); ++p)
        for (int k = 0; k < pieces[p].n; ++k) {
            const double l = pieces[p].rest[size_t(k)].DistanceTo(pieces[p].rest[size_t((k + 1) % pieces[p].n)]);
            weight[4 * p + size_t(k)] = 1 / (l * l + hair * hair);
        }
    const double pinWeight = 1 / (hair * hair);
    Sparse A;
    std::unique_ptr<Banded> B;
    if (w >= 0 && double(w) * w * n < 2e9) {
        B = std::make_unique<Banded>(n, w);
        for (size_t p = 0; p < pieces.size(); ++p)
            for (int k = 0; k < pieces[p].n; ++k) {
                const int a = pieces[p].v[size_t(k)], b = pieces[p].v[size_t((k + 1) % pieces[p].n)];
                const double wt = weight[4 * p + size_t(k)];
                B->add(a, a, wt), B->add(b, b, wt), B->add(a, b, -wt);
            }
        B->add(pin, pin, pinWeight);
        for (int i = 0; i < n; ++i)
            if (B->at(i, i) <= 0) B->at(i, i) = 1;
        if (!B->factor()) B.reset();
    }
    if (!B) {
        A.build(n, pieces, weight, pin);
        for (auto& e : A.rows[size_t(pin)])
            if (e.first == pin) e.second += pinWeight - 1, A.diag[size_t(pin)] = e.second;
    }
    const ON_2dPoint held = Q[size_t(pin)];
    std::vector<double> x(static_cast<size_t>(n)), y(static_cast<size_t>(n)), bx(static_cast<size_t>(n)), by(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) x[size_t(i)] = Q[size_t(i)].x, y[size_t(i)] = Q[size_t(i)].y;
    // A round may turn pieces over on the way; the last layout with no more turned over than at the start is kept.
    const int before = turnedOver(pieces, x, y);
    std::vector<double> keptX = x, keptY = y;
    for (int round = 0; round < rounds; ++round) {
        std::fill(bx.begin(), bx.end(), 0.0), std::fill(by.begin(), by.end(), 0.0);
        bx[size_t(pin)] += pinWeight * held.x, by[size_t(pin)] += pinWeight * held.y;
        for (size_t p = 0; p < pieces.size(); ++p) {
            const Piece& pc = pieces[p];
            double s00 = 0, s01 = 0, s10 = 0, s11 = 0;
            for (int k = 0; k < pc.n; ++k) {
                const int a = pc.v[size_t(k)], b = pc.v[size_t((k + 1) % pc.n)];
                const double wt = weight[4 * p + size_t(k)];
                const double fx = x[size_t(a)] - x[size_t(b)], fy = y[size_t(a)] - y[size_t(b)];
                const ON_2dVector e = pc.rest[size_t(k)] - pc.rest[size_t((k + 1) % pc.n)];
                s00 += wt * fx * e.x, s01 += wt * fx * e.y, s10 += wt * fy * e.x, s11 += wt * fy * e.y;
            }
            const double t = std::atan2(s10 - s01, s00 + s11), c = std::cos(t), s = std::sin(t);
            for (int k = 0; k < pc.n; ++k) {
                const int a = pc.v[size_t(k)], b = pc.v[size_t((k + 1) % pc.n)];
                const double wt = weight[4 * p + size_t(k)];
                const ON_2dVector e = pc.rest[size_t(k)] - pc.rest[size_t((k + 1) % pc.n)];
                const double dx = wt * (c * e.x - s * e.y), dy = wt * (s * e.x + c * e.y);
                bx[size_t(a)] += dx, by[size_t(a)] += dy, bx[size_t(b)] -= dx, by[size_t(b)] -= dy;
            }
        }
        const std::vector<double> x0 = x, y0 = y;
        if (B) {
            x = bx, y = by;
            B->solve(x), B->solve(y);
        } else {
            solveCg(A, bx, x, 1e-10);
            solveCg(A, by, y, 1e-10);
        }
        if (turnedOver(pieces, x, y) <= before) keptX = x, keptY = y;
        double moved = 0;
        for (int i = 0; i < n; ++i) moved = std::max(moved, std::hypot(x[size_t(i)] - x0[size_t(i)], y[size_t(i)] - y0[size_t(i)]));
        if (moved <= settle) break;
    }
    for (int i = 0; i < n; ++i) Q[size_t(i)] = ON_2dPoint(keptX[size_t(i)], keptY[size_t(i)]);
}

struct Stats {
    double longer = 0, shorter = 0, average = 0;
    int folded = 0;
};

// How the triangles' sides changed length; how many triangles turned over.
Stats measure(const std::vector<ON_3dPoint>& P, const std::vector<ON_2dPoint>& Q, const std::vector<std::array<int, 3>>& tris)
{
    Stats st;
    double sum = 0;
    int count = 0;
    double scale = 0;
    for (const auto& t : tris) scale = std::max(scale, P[size_t(t[0])].DistanceTo(P[size_t(t[1])]));
    for (const auto& t : tris) {
        for (int k = 0; k < 3; ++k) {
            const int a = t[size_t(k)], b = t[size_t((k + 1) % 3)];
            const double l3 = P[size_t(a)].DistanceTo(P[size_t(b)]);
            if (l3 <= 1e-9 * scale) continue;
            const double r = Q[size_t(a)].DistanceTo(Q[size_t(b)]) / l3 - 1;
            st.longer = std::max(st.longer, r), st.shorter = std::max(st.shorter, -r);
            sum += std::abs(r), ++count;
        }
        const ON_2dVector u = Q[size_t(t[1])] - Q[size_t(t[0])], w = Q[size_t(t[2])] - Q[size_t(t[0])];
        const double area3 = ON_CrossProduct(P[size_t(t[1])] - P[size_t(t[0])], P[size_t(t[2])] - P[size_t(t[0])]).Length();
        if (area3 > 1e-9 * scale * scale && u.x * w.y - u.y * w.x <= 0) ++st.folded;
    }
    st.average = count ? sum / count : 0;
    return st;
}

// ---- a face on a grid

struct FaceGrid {
    int nu = 0, nv = 0;
    bool byV = false;  // numbered along u first (so a row at one v, a pole there, is numbered together)
    std::vector<double> us, vs;
    std::vector<ON_3dPoint> P;
    std::vector<ON_2dPoint> Q;
    std::vector<int> rep;  // the point standing for each (a side shrunk to a point is one point: its first)
    int at(int i, int j) const { return byV ? j * (nu + 1) + i : i * (nv + 1) + j; }
};

FaceGrid gridOver(const ON_Surface& s, int nu, int nv)
{
    FaceGrid g;
    g.nu = nu, g.nv = nv;
    for (int i = 0; i <= nu; ++i) g.us.push_back(s.Domain(0).ParameterAt(double(i) / nu));
    for (int j = 0; j <= nv; ++j) g.vs.push_back(s.Domain(1).ParameterAt(double(j) / nv));
    g.byV = s.IsSingular(0) || s.IsSingular(2);
    g.P.resize(size_t((nu + 1) * (nv + 1)));
    g.rep.resize(g.P.size());
    for (int i = 0; i <= nu; ++i)
        for (int j = 0; j <= nv; ++j) {
            g.P[size_t(g.at(i, j))] = s.PointAt(g.us[size_t(i)], g.vs[size_t(j)]);
            g.rep[size_t(g.at(i, j))] = g.at(i, j);
        }
    for (int m = 0; m <= nu; ++m) {
        if (s.IsSingular(0)) g.rep[size_t(g.at(m, 0))] = g.at(0, 0);
        if (s.IsSingular(2)) g.rep[size_t(g.at(m, nv))] = g.at(0, nv);
    }
    for (int m = 0; m <= nv; ++m) {
        if (s.IsSingular(3)) g.rep[size_t(g.at(0, m))] = g.rep[size_t(g.at(0, 0))];
        if (s.IsSingular(1)) g.rep[size_t(g.at(nu, m))] = g.rep[size_t(g.at(nu, 0))];
    }
    return g;
}

std::vector<std::array<int, 3>> trianglesOf(const FaceGrid& g)
{
    std::vector<std::array<int, 3>> t;
    auto r = [&](int i, int j) { return g.rep[size_t(g.at(i, j))]; };
    auto add = [&](int a, int b, int c) {
        if (a != b && b != c && c != a) t.push_back({a, b, c});
    };
    for (int i = 0; i < g.nu; ++i)
        for (int j = 0; j < g.nv; ++j) {
            add(r(i, j), r(i + 1, j), r(i + 1, j + 1));
            add(r(i, j), r(i + 1, j + 1), r(i, j + 1));
        }
    return t;
}

// To start from: the grid as a rectangle, each column and row as wide as it is long on the surface on average.
void rectangleStart(FaceGrid& g)
{
    std::vector<double> X(size_t(g.nu + 1), 0), Y(size_t(g.nv + 1), 0);
    for (int i = 0; i < g.nu; ++i) {
        double s = 0;
        for (int j = 0; j <= g.nv; ++j) s += g.P[size_t(g.at(i + 1, j))].DistanceTo(g.P[size_t(g.at(i, j))]);
        X[size_t(i + 1)] = X[size_t(i)] + s / (g.nv + 1);
    }
    for (int j = 0; j < g.nv; ++j) {
        double s = 0;
        for (int i = 0; i <= g.nu; ++i) s += g.P[size_t(g.at(i, j + 1))].DistanceTo(g.P[size_t(g.at(i, j))]);
        Y[size_t(j + 1)] = Y[size_t(j)] + s / (g.nu + 1);
    }
    g.Q.resize(g.P.size());
    for (int i = 0; i <= g.nu; ++i)
        for (int j = 0; j <= g.nv; ++j) g.Q[size_t(g.at(i, j))] = ON_2dPoint(X[size_t(i)], Y[size_t(j)]);
}

// A finer grid started from a coarser one's layout (every other point as it was, those between halfway).
void startFrom(FaceGrid& fine, const FaceGrid& coarse)
{
    fine.Q.resize(fine.P.size());
    for (int i = 0; i <= fine.nu; ++i)
        for (int j = 0; j <= fine.nv; ++j) {
            const int i0 = i / 2, j0 = j / 2, i1 = std::min(i0 + i % 2, coarse.nu), j1 = std::min(j0 + j % 2, coarse.nv);
            const ON_2dPoint a = coarse.Q[size_t(coarse.at(i0, j0))], b = coarse.Q[size_t(coarse.at(i1, j0))],
                             c = coarse.Q[size_t(coarse.at(i0, j1))], d = coarse.Q[size_t(coarse.at(i1, j1))];
            fine.Q[size_t(fine.at(i, j))] = ON_2dPoint(0.25 * (a.x + b.x + c.x + d.x), 0.25 * (a.y + b.y + c.y + d.y));
        }
}

// How far apart (in numbering) the points of one piece are at most: the width of the band the solver works in.
int bandOf(const std::vector<Piece>& pieces)
{
    int w = 0;
    for (const Piece& pc : pieces) {
        const auto [lo, hi] = std::minmax_element(pc.v.begin(), pc.v.begin() + pc.n);
        w = std::max(w, *hi - *lo);
    }
    return w;
}

// Every point the same as the one standing for it.
void shareRep(FaceGrid& g)
{
    for (size_t i = 0; i < g.Q.size(); ++i) g.Q[i] = g.Q[size_t(g.rep[i])];
}

void layOut(FaceGrid& g, SquishMode mode, int rounds, double settle)
{
    std::vector<Piece> pieces;
    if (mode == SquishMode::Squish)
        for (const auto& t : trianglesOf(g)) pieces.push_back(pieceOf(g.P, {t[0], t[1], t[2], 0}, 3));
    else
        for (int i = 0; i < g.nu; ++i)
            for (int j = 0; j < g.nv; ++j) {
                // A cell at a pole has three corners.
                std::array<int, 4> v{};
                int n = 0;
                for (const int k : {g.at(i, j), g.at(i + 1, j), g.at(i + 1, j + 1), g.at(i, j + 1)})
                    if (std::find(v.begin(), v.begin() + n, g.rep[size_t(k)]) == v.begin() + n) v[size_t(n++)] = g.rep[size_t(k)];
                if (n >= 3) pieces.push_back(pieceOf(g.P, v, n));
            }
    relax(pieces, g.Q, rounds, settle, bandOf(pieces));
    shareRep(g);
}

// To start from: the layout keeping angles best (no turned-over triangles, the shape about right); the rectangle if
// that cannot be solved.
void angleStart(FaceGrid& g)
{
    std::vector<Piece> tris;
    for (const auto& t : trianglesOf(g)) tris.push_back(pieceOf(g.P, {t[0], t[1], t[2], 0}, 3));
    const int a = g.rep[0];
    int b = a;
    for (int i = 0; i < int(g.P.size()); ++i)
        if (g.rep[size_t(i)] == i && g.P[size_t(i)].DistanceTo(g.P[size_t(a)]) > g.P[size_t(b)].DistanceTo(g.P[size_t(a)])) b = i;
    if (b == a || !anglesKept(tris, int(g.P.size()), bandOf(tris), a, b, g.P[size_t(b)].DistanceTo(g.P[size_t(a)]), g.Q))
        rectangleStart(g);
    shareRep(g);
}

// The farthest a point of the coarse layout lies from the same point of the finer one, the two laid on each other.
double settledBetween(const FaceGrid& coarse, const FaceGrid& fine)
{
    std::vector<ON_2dPoint> a, b;
    for (int i = 0; i <= coarse.nu; i += std::max(1, coarse.nu / 8))
        for (int j = 0; j <= coarse.nv; j += std::max(1, coarse.nv / 8))
            a.push_back(coarse.Q[size_t(coarse.at(i, j))]), b.push_back(fine.Q[size_t(fine.at(2 * i, 2 * j))]);
    ON_2dVector ca(0, 0), cb(0, 0);
    for (size_t k = 0; k < a.size(); ++k) ca += ON_2dVector(a[k]), cb += ON_2dVector(b[k]);
    ca = ca / double(a.size()), cb = cb / double(b.size());
    double s00 = 0, s01 = 0, s10 = 0, s11 = 0;
    for (size_t k = 0; k < a.size(); ++k) {
        const ON_2dVector f = ON_2dVector(a[k]) - ca, e = ON_2dVector(b[k]) - cb;
        s00 += f.x * e.x, s01 += f.x * e.y, s10 += f.y * e.x, s11 += f.y * e.y;
    }
    const double t = std::atan2(s10 - s01, s00 + s11), c = std::cos(t), s = std::sin(t);
    double worst = 0;
    for (size_t k = 0; k < a.size(); ++k) {
        const ON_2dVector e = ON_2dVector(b[k]) - cb;
        const ON_2dVector r(c * e.x - s * e.y + ca.x, s * e.x + c * e.y + ca.y);
        worst = std::max(worst, ON_2dPoint(r).DistanceTo(a[k]));
    }
    return worst;
}

struct FlatFace {
    std::unique_ptr<ON_Brep> brep;
    Stats stats;
    double before = 0, after = 0;
    std::string why;
};

FlatFace squishFace(const ON_Brep& b, int face, SquishMode mode, double tol)
{
    FlatFace r;
    std::unique_ptr<ON_Brep> one(b.DuplicateFace(face, false));
    const ON_Surface* s = one ? one->m_F[0].SurfaceOf() : nullptr;
    if (!s) {
        r.why = "That face could not be read.";
        return r;
    }
    // Squish: finer until the layout settles (to within tol); Smash: one coarse grid, few rounds.
    // Two starts on the coarse grid, each relaxed, the one stretched less on average kept: the layout keeping angles
    // (best for a surface closed round a pole, such as a sphere or an ellipsoid), and lengths along the two
    // directions laid out as a rectangle (best where angles kept would press one side to almost nothing, such as a
    // torus's inner side).
    const double settle = 0.01 * tol;
    const int firstRounds = mode == SquishMode::Squish ? 300 : 100;
    FaceGrid g = gridOver(*s, 32, 32);
    FaceGrid rect = g;
    angleStart(g);
    layOut(g, mode, firstRounds, settle);
    rectangleStart(rect);
    shareRep(rect);
    layOut(rect, mode, firstRounds, settle);
    const Stats byAngles = measure(g.P, g.Q, trianglesOf(g)), byRectangle = measure(rect.P, rect.Q, trianglesOf(rect));
    if (byRectangle.folded < byAngles.folded || (byRectangle.folded == byAngles.folded && byRectangle.average < byAngles.average))
        g = std::move(rect);
    if (mode == SquishMode::Squish) {
        for (int n = 64; n <= 128; n *= 2) {
            FaceGrid h = gridOver(*s, n, n);
            startFrom(h, g);
            layOut(h, mode, 100, settle);
            const double moved = settledBetween(g, h);
            g = std::move(h);
            if (moved <= tol) break;
        }
    }
    r.stats = measure(g.P, g.Q, trianglesOf(g));
    // Seen from the side the face's normal points to; its first or last row (the longer) along +x.
    if (one->m_F[0].m_bRev)
        for (auto& q : g.Q) q.x = -q.x;
    const ON_2dVector d0 = g.Q[size_t(g.at(g.nu, 0))] - g.Q[size_t(g.at(0, 0))],
                      d1 = g.Q[size_t(g.at(g.nu, g.nv))] - g.Q[size_t(g.at(0, g.nv))];
    const ON_2dVector d = d0.Length() >= d1.Length() ? d0 : d1;
    const double t = -std::atan2(d.y, d.x), c = std::cos(t), sn = std::sin(t);
    std::vector<std::vector<ON_3dPoint>> Q(size_t(g.nu + 1), std::vector<ON_3dPoint>(size_t(g.nv + 1)));
    for (int i = 0; i <= g.nu; ++i)
        for (int j = 0; j <= g.nv; ++j) {
            const ON_2dPoint q = g.Q[size_t(g.at(i, j))];
            Q[size_t(i)][size_t(j)] = ON_3dPoint(c * q.x - sn * q.y, sn * q.x + c * q.y, 0);
        }
    r.brep = flatFaceThrough(one->m_F[0], g.us, g.vs, Q, tol);
    if (!r.brep) {
        r.why = "The flat surface could not take the face's trims.";
        return r;
    }
    markSquished(*r.brep, 0, *s);  // for SquishBack
    r.before = brepAreaProperties(*one).size;
    r.after = brepAreaProperties(*r.brep).size;
    return r;
}

}  // namespace

SquishResult squishBrep(const ON_Brep& b, const std::vector<const ON_Curve*>& curves, const std::vector<ON_3dPoint>& points,
                        SquishMode mode, double tol)
{
    SquishResult r;
    const int nf = b.m_F.Count();
    // Each face flat, then in a row from the origin.
    std::vector<int> faceOf;  // r.faces[k] is face faceOf[k]
    std::vector<ON_Xform> placed;
    double x = 0, gap = 0;
    std::vector<FlatFace> made;
    for (int f = 0; f < nf; ++f) {
        FlatFace ff = squishFace(b, f, mode, tol);
        if (!ff.brep) {
            r.why = ff.why;
            continue;
        }
        const ON_BoundingBox bb = ff.brep->BoundingBox();
        gap = std::max(gap, 0.05 * std::max(bb.m_max.x - bb.m_min.x, bb.m_max.y - bb.m_min.y));
        made.push_back(std::move(ff));
        faceOf.push_back(f);
    }
    for (FlatFace& ff : made) {
        const ON_BoundingBox bb = ff.brep->BoundingBox();
        const ON_Xform move = ON_Xform::TranslationTransformation(x - bb.m_min.x, -bb.m_min.y, 0);
        ff.brep->Transform(move);
        placed.push_back(move);
        x += bb.m_max.x - bb.m_min.x + gap;
        r.areaBefore += ff.before, r.areaAfter += ff.after;
        r.longer = std::max(r.longer, ff.stats.longer), r.shorter = std::max(r.shorter, ff.stats.shorter);
        r.average += ff.stats.average / double(made.size());
        r.folded += ff.stats.folded;
        r.faces.push_back(std::move(ff.brep));
    }
    if (r.faces.empty()) return r;
    // Where a point on the surface goes: on every face it lies on (inside the trims), that face's flat place.
    auto flatPlaces = [&](const ON_3dPoint& p) {
        std::vector<std::pair<int, ON_3dPoint>> here;  // index into r.faces, flat point
        for (size_t k = 0; k < r.faces.size(); ++k) {
            const ON_BrepFace& face = b.m_F[faceOf[k]];
            const ON_Surface* s = face.SurfaceOf();
            double u = 0, v = 0;
            nearestOnSurface(*s, p, u, v);
            if (nearestOnSurfaceSeeded(*s, p, u, v) > 10 * tol || !insideTrims(face, u, v)) continue;
            here.emplace_back(int(k), r.faces[k]->m_F[0].SurfaceOf()->PointAt(u, v));  // the face is in its place already
        }
        return here;
    };
    for (const ON_3dPoint& p : points) {
        const auto here = flatPlaces(p);
        if (here.empty()) ++r.pointsSkipped;
        else r.points.push_back(here.front().second);
    }
    for (const ON_Curve* c : curves) {
        const int n = 200;
        std::vector<std::vector<std::pair<int, ON_3dPoint>>> cands;
        bool off = false;
        for (int i = 0; i <= n && !off; ++i) {
            cands.push_back(flatPlaces(c->PointAt(c->Domain().ParameterAt(double(i) / n))));
            off = cands.back().empty();
        }
        if (off) {
            ++r.curvesSkipped;
            continue;
        }
        // Staying on one face as long as it can; a new run on each face it goes on to, the point where it crosses
        // over in both runs.
        std::vector<std::vector<ON_3dPoint>> runs;
        int face = cands[0].front().first;
        for (size_t i = 0; i < cands.size(); ++i) {
            const auto same = std::find_if(cands[i].begin(), cands[i].end(), [&](const auto& e) { return e.first == face; });
            if (i == 0 || same == cands[i].end()) {
                if (i > 0) face = cands[i].front().first;
                runs.emplace_back();
                if (i > 0)
                    for (const auto& e : cands[i - 1])
                        if (e.first == face) runs.back().push_back(e.second);
                runs.back().push_back(std::find_if(cands[i].begin(), cands[i].end(), [&](const auto& e) { return e.first == face; })->second);
                continue;
            }
            runs.back().push_back(same->second);
        }
        for (const auto& run : runs)
            if (run.size() >= 2)
                if (auto k = curveThroughPoints(run, run.size() >= 4 ? 3 : 1, false))
                    r.curves.push_back(std::move(k));
    }
    return r;
}

SquishResult squishMesh(const ON_Mesh& m, double tol)
{
    SquishResult r;
    const int nv = m.VertexCount();
    std::vector<ON_3dPoint> P;
    for (int i = 0; i < nv; ++i) P.push_back(m.Vertex(i));
    std::vector<std::array<int, 3>> tris;
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& mf = m.m_F[f];
        tris.push_back({mf.vi[0], mf.vi[1], mf.vi[2]});
        if (mf.IsQuad()) tris.push_back({mf.vi[0], mf.vi[2], mf.vi[3]});
    }
    if (nv < 3 || tris.empty()) {
        r.why = "That mesh has no faces.";
        return r;
    }
    // To start from: the mesh seen square on along its average normal.
    ON_3dVector normal(0, 0, 0);
    ON_3dPoint mid(0, 0, 0);
    for (const auto& t : tris) normal += ON_CrossProduct(P[size_t(t[1])] - P[size_t(t[0])], P[size_t(t[2])] - P[size_t(t[0])]);
    for (const auto& p : P) mid += p / double(nv);
    if (!normal.Unitize()) normal = ON_3dVector::ZAxis;
    ON_Plane plane(mid, normal);
    std::vector<ON_2dPoint> Q;
    for (const auto& p : P) {
        double x = 0, y = 0;
        plane.ClosestPointTo(p, &x, &y);
        Q.emplace_back(x, y);
    }
    std::vector<Piece> pieces;
    for (const auto& t : tris) pieces.push_back(pieceOf(P, {t[0], t[1], t[2], 0}, 3));
    relax(pieces, Q, 300, 0.01 * tol);
    const Stats st = measure(P, Q, tris);
    r.longer = st.longer, r.shorter = st.shorter, r.average = st.average, r.folded = st.folded;
    r.mesh = std::make_unique<ON_Mesh>(m);
    ON_BoundingBox bb;
    for (const auto& q : Q) bb.Set(ON_3dPoint(q.x, q.y, 0), true);
    for (int i = 0; i < nv; ++i) r.mesh->SetVertex(i, ON_3dPoint(Q[size_t(i)].x - bb.m_min.x, Q[size_t(i)].y - bb.m_min.y, 0));
    r.mesh->m_N.Destroy();
    r.mesh->m_FN.Destroy();
    r.mesh->ComputeFaceNormals();
    r.mesh->ComputeVertexNormals();
    r.mesh->InvalidateBoundingBoxes();
    r.areaBefore = meshArea(m);
    r.areaAfter = meshArea(*r.mesh);
    markSquished(*r.mesh, m);  // for SquishBack
    return r;
}

}  // namespace dn

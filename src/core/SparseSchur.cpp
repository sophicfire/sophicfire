// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/SparseSchur.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

namespace dn {

// ---- the order of elimination: nested dissection of the graph of the unknowns that are eliminated
//
// A piece of the graph is cut between two far ends (found by going breadth first twice): an unknown is on one side when
// it is nearer the first end than the second by less than a number chosen so the two sides are about the same size.
// The unknowns of one side that touch the other are the separator; they are eliminated after both sides, so the two
// sides fill in apart. Pieces that fall apart are taken one by one; a small piece is ordered as breadth first reaches
// it, turned round.
void SparseSchurSolver::order(const std::vector<size_t>& gStart, const std::vector<int>& gCol, const std::vector<char>& late)
{
    const size_t n = m_n;
    const size_t leaf = 32;
    m_perm.clear();
    m_perm.reserve(n);
    std::vector<int> set(n, 0);  // the piece each unknown is in now; -1: late, or already given its place
    for (size_t i = 0; i < n; ++i)
        if (late[i]) set[i] = -1;
    int nextSet = 1;
    std::vector<int> d1(n, 0), d2(n, 0), seen(n, 0);
    int stamp = 0;
    // Breadth first from `from` within its piece: distances into `d`, the order into `out`.
    auto bfs = [&](int from, int id, std::vector<int>& d, std::vector<int>& out) {
        ++stamp;
        out.clear();
        out.push_back(from);
        seen[size_t(from)] = stamp;
        d[size_t(from)] = 0;
        for (size_t h = 0; h < out.size(); ++h) {
            const int v = out[h];
            for (size_t p = gStart[size_t(v)]; p < gStart[size_t(v) + 1]; ++p) {
                const int w = gCol[p];
                if (set[size_t(w)] != id || seen[size_t(w)] == stamp) continue;
                seen[size_t(w)] = stamp;
                d[size_t(w)] = d[size_t(v)] + 1;
                out.push_back(w);
            }
        }
    };
    struct Job {
        std::vector<int> verts;
        int id = 0;
        bool connected = false;
        bool written = false;  // a separator: takes its place as it is
    };
    std::vector<Job> stack;
    {
        Job all;
        for (size_t i = 0; i < n; ++i)
            if (!late[i]) all.verts.push_back(int(i));
        stack.push_back(std::move(all));
    }
    std::vector<int> a, b, c;
    auto asLeaf = [&](const std::vector<int>& inOrder) {
        for (size_t i = inOrder.size(); i-- > 0;) {
            m_perm.push_back(inOrder[i]);
            set[size_t(inOrder[i])] = -1;
        }
    };
    while (!stack.empty()) {
        Job job = std::move(stack.back());
        stack.pop_back();
        if (job.written) {
            for (int v : job.verts) m_perm.push_back(v);
            continue;
        }
        if (job.verts.empty()) continue;
        if (!job.connected) {
            // Its connected pieces, each on its own.
            std::vector<Job> parts;
            for (int v : job.verts) {
                if (set[size_t(v)] != job.id) continue;  // already in a piece found here
                bfs(v, job.id, d1, a);
                Job part;
                part.verts = a;
                part.connected = true;
                part.id = nextSet++;
                for (int w : a) set[size_t(w)] = part.id;
                parts.push_back(std::move(part));
            }
            for (auto& part : parts) stack.push_back(std::move(part));
            continue;
        }
        bfs(job.verts[0], job.id, d1, a);
        bfs(a.back(), job.id, d1, b);
        if (job.verts.size() <= leaf) {
            asLeaf(b);
            continue;
        }
        bfs(b.back(), job.id, d2, c);
        int lo = 1 << 30, hi = -(1 << 30);
        for (int v : job.verts) {
            const int key = d1[size_t(v)] - d2[size_t(v)];
            lo = std::min(lo, key);
            hi = std::max(hi, key);
        }
        std::vector<size_t> hist(size_t(hi - lo + 1), 0);
        for (int v : job.verts) ++hist[size_t(d1[size_t(v)] - d2[size_t(v)] - lo)];
        const size_t half = job.verts.size() / 2;
        size_t below = 0, bestOff = job.verts.size(), best = 0;
        int cut = lo;
        for (int key = lo; key <= hi; ++key) {
            // One side: the keys below `key`.
            const size_t off = below > half ? below - half : half - below;
            if (key > lo && off < bestOff) {
                bestOff = off;
                cut = key;
                best = below;
            }
            below += hist[size_t(key - lo)];
        }
        if (cut == lo || best == 0 || best == job.verts.size()) {
            asLeaf(b);  // cannot be cut (every unknown as far from both ends)
            continue;
        }
        auto sideOf = [&](int v) { return d1[size_t(v)] - d2[size_t(v)] < cut ? 0 : 1; };
        std::vector<int> touchA, touchB;
        for (int v : job.verts) {
            const int s = sideOf(v);
            bool touches = false;
            for (size_t p = gStart[size_t(v)]; p < gStart[size_t(v) + 1] && !touches; ++p) {
                const int w = gCol[p];
                if (set[size_t(w)] == job.id && sideOf(w) != s) touches = true;
            }
            if (touches) (s == 0 ? touchA : touchB).push_back(v);
        }
        Job sep, sideA, sideB;
        sep.verts = touchA.size() <= touchB.size() ? std::move(touchA) : std::move(touchB);
        sep.written = true;
        sideA.id = nextSet++;
        sideB.id = nextSet++;
        std::vector<char> side(job.verts.size());
        for (size_t i = 0; i < job.verts.size(); ++i) side[i] = char(sideOf(job.verts[i]));
        for (int v : sep.verts) set[size_t(v)] = -1;
        for (size_t i = 0; i < job.verts.size(); ++i) {
            const int v = job.verts[i];
            if (set[size_t(v)] == -1) continue;
            Job& to = side[i] == 0 ? sideA : sideB;
            to.verts.push_back(v);
            set[size_t(v)] = to.id;
        }
        // The separator takes its place after both sides: pushed first.
        stack.push_back(std::move(sep));
        stack.push_back(std::move(sideB));
        stack.push_back(std::move(sideA));
    }
    m_nr = m_perm.size();
    for (size_t i = 0; i < n; ++i)
        if (late[i]) m_perm.push_back(int(i));
    m_k = n - m_nr;
    m_inv.assign(n, 0);
    for (size_t i = 0; i < n; ++i) m_inv[size_t(m_perm[i])] = int(i);
}

size_t SparseSchurSolver::factorBytes() const
{
    return m_Li.size() * (sizeof(int) + sizeof(double)) + m_S.size() * sizeof(double) + m_Lp.size() * sizeof(size_t) + m_diag.size() * sizeof(double);
}

SparseSchurSolver::Result SparseSchurSolver::factor(size_t n, const size_t* start, const int* col, const double* val, const std::vector<char>& late, size_t maxBytes,
                                                     const std::function<bool()>& go)
{
    using clock = std::chrono::steady_clock;
    m_n = n;
    m_Lp.clear();
    m_Li.clear();
    m_Lx.clear();
    m_diag.clear();
    m_S.clear();
    m_z.clear();
    {
        // The graph of the unknowns that are eliminated: who meets whom with a number that is not 0.
        std::vector<size_t> gStart(n + 1, 0);
        for (size_t i = 0; i < n; ++i) {
            size_t cnt = 0;
            if (!late[i])
                for (size_t p = start[i]; p < start[i + 1]; ++p)
                    if (size_t(col[p]) != i && val[p] != 0 && !late[size_t(col[p])]) ++cnt;
            gStart[i + 1] = gStart[i] + cnt;
        }
        std::vector<int> gCol(gStart[n]);
        for (size_t i = 0; i < n; ++i) {
            if (late[i]) continue;
            size_t w = gStart[i];
            for (size_t p = start[i]; p < start[i + 1]; ++p)
                if (size_t(col[p]) != i && val[p] != 0 && !late[size_t(col[p])]) gCol[w++] = col[p];
        }
        order(gStart, gCol, late);
    }
    if (go && !go()) return Result::Stopped;
    const size_t nr = m_nr, k = m_k;

    // The lower triangle in the new order, row by row.
    std::vector<size_t> Rp(n + 1, 0);
    for (size_t i = 0; i < n; ++i) {
        const size_t old = size_t(m_perm[i]);
        size_t cnt = 0;
        for (size_t p = start[old]; p < start[old + 1]; ++p) {
            const size_t j = size_t(m_inv[size_t(col[p])]);
            if (j == i || (j < i && val[p] != 0)) ++cnt;
        }
        Rp[i + 1] = Rp[i] + cnt;
    }
    std::vector<int> Rj(Rp[n]);
    std::vector<double> Rx(Rp[n]);
    for (size_t i = 0; i < n; ++i) {
        const size_t old = size_t(m_perm[i]);
        size_t w = Rp[i];
        for (size_t p = start[old]; p < start[old + 1]; ++p) {
            const size_t j = size_t(m_inv[size_t(col[p])]);
            if (j == i || (j < i && val[p] != 0)) {
                Rj[w] = int(j);
                Rx[w++] = val[p];
            }
        }
    }

    // The elimination tree of the eliminated block: an unknown's parent is the first later one its column reaches.
    std::vector<int> parent(nr, -1);
    {
        std::vector<int> anc(nr, -1);
        for (size_t r = 0; r < nr; ++r)
            for (size_t p = Rp[r]; p < Rp[r + 1]; ++p)
                for (int i = Rj[p]; i != -1 && size_t(i) < r;) {
                    const int next = anc[size_t(i)];
                    anc[size_t(i)] = int(r);
                    if (next == -1) parent[size_t(i)] = int(r);
                    i = next;
                }
    }
    // How long each column of the factor is: row r has an entry in every column on the tree's paths up from the
    // columns its own entries are in.
    std::vector<int> flag(nr, -1);
    std::vector<size_t> count(nr, 0);
    for (size_t r = 0; r < n; ++r) {
        if (r < nr) flag[r] = int(r);
        for (size_t p = Rp[r]; p < Rp[r + 1]; ++p) {
            if (size_t(Rj[p]) >= nr || size_t(Rj[p]) == r) continue;
            for (int i = Rj[p]; i != -1 && flag[size_t(i)] != int(r); i = parent[size_t(i)]) {
                ++count[size_t(i)];
                flag[size_t(i)] = int(r);
            }
        }
    }
    m_Lp.assign(nr + 1, 0);
    for (size_t j = 0; j < nr; ++j) m_Lp[j + 1] = m_Lp[j] + count[j];
    if (maxBytes > 0 && m_Lp[nr] * (sizeof(int) + sizeof(double)) + k * k * sizeof(double) > maxBytes) {
        m_Lp.clear();
        return Result::TooLarge;
    }
    if (go && !go()) return Result::Stopped;
    m_Li.assign(m_Lp[nr], 0);
    m_Lx.assign(m_Lp[nr], 0);
    m_diag.assign(nr, 0);
    m_S.assign(k * k, 0);

    // The numbers, row by row: row r of the factor is the solution of a triangular system with the rows before it,
    // met in the order the tree gives.
    std::vector<size_t> fill(m_Lp.begin(), m_Lp.end() - 1);
    std::vector<double> x(n, 0);
    std::vector<int> pattern(nr), path(nr);
    std::fill(flag.begin(), flag.end(), -1);
    auto asked = clock::now();
    int* const Li = m_Li.data();
    double* const Lx = m_Lx.data();
    for (size_t r = 0; r < n; ++r) {
        if (go && (r & 255) == 0)
            if (const auto now = clock::now(); now - asked > std::chrono::milliseconds(100)) {
                asked = now;
                if (!go()) return Result::Stopped;
            }
        size_t top = nr;
        double d = 0;
        if (r < nr) flag[r] = int(r);
        for (size_t p = Rp[r]; p < Rp[r + 1]; ++p) {
            const size_t j = size_t(Rj[p]);
            if (j == r) {
                d += Rx[p];
                continue;
            }
            x[j] += Rx[p];
            if (j >= nr) continue;
            size_t len = 0;
            for (int i = int(j); i != -1 && flag[size_t(i)] != int(r); i = parent[size_t(i)]) {
                path[len++] = i;
                flag[size_t(i)] = int(r);
            }
            while (len > 0) pattern[--top] = path[--len];
        }
        for (; top < nr; ++top) {
            const size_t j = size_t(pattern[top]);
            const double l = x[j] / m_diag[j];
            x[j] = 0;
            const size_t e = fill[j];
            for (size_t p = m_Lp[j]; p < e; ++p) x[size_t(Li[p])] -= Lx[p] * l;
            d -= l * l;
            Li[e] = int(r);
            Lx[e] = l;
            fill[j] = e + 1;
        }
        if (r < nr) {
            if (!(d > 0) || !std::isfinite(d)) return Result::NotPositive;
            m_diag[r] = std::sqrt(d);
        } else {
            // A late unknown is not eliminated: what the eliminated ones leave of its row with the late ones before it.
            const size_t a2 = r - nr;
            double* row = &m_S[a2 * k];
            for (size_t c2 = 0; c2 < a2; ++c2) {
                row[c2] = x[nr + c2];
                x[nr + c2] = 0;
            }
            row[a2] = d;
        }
    }
    return Result::Ok;
}

void SparseSchurSolver::reduce(const std::vector<double>& b)
{
    m_z.assign(m_n, 0);
    for (size_t i = 0; i < m_n; ++i) m_z[i] = b[size_t(m_perm[i])];
    for (size_t j = 0; j < m_nr; ++j) {
        const double v = m_z[j] / m_diag[j];
        m_z[j] = v;
        for (size_t p = m_Lp[j]; p < m_Lp[j + 1]; ++p) m_z[size_t(m_Li[p])] -= m_Lx[p] * v;
    }
}

bool SparseSchurSolver::solveLate(const std::vector<char>& lateHeld, std::vector<double>& lateValue) const
{
    const size_t k = m_k;
    std::vector<int> P;
    for (size_t i = 0; i < k; ++i)
        if (!lateHeld[i]) P.push_back(int(i));
    const size_t m = P.size();
    if (m == 0) return true;
    std::vector<double> M(m * m), g(m);
    for (size_t a = 0; a < m; ++a) {
        const size_t i = size_t(P[a]);
        double v = m_z[m_nr + i];
        const double* row = &m_S[i * k];
        for (size_t j = 0; j < i; ++j)
            if (lateHeld[j]) v -= row[j] * lateValue[j];
        for (size_t j = i + 1; j < k; ++j)
            if (lateHeld[j]) v -= m_S[j * k + i] * lateValue[j];
        g[a] = v;
        for (size_t b = 0; b <= a; ++b) M[a * m + b] = row[size_t(P[b])];
    }
    // Dense Cholesky row by row; the sums in four parts so they run side by side.
    for (size_t i = 0; i < m; ++i) {
        double* ri = &M[i * m];
        for (size_t j = 0; j <= i; ++j) {
            const double* rj = &M[j * m];
            double s0 = 0, s1 = 0, s2 = 0, s3 = 0;
            size_t c = 0;
            for (; c + 4 <= j; c += 4) {
                s0 += ri[c] * rj[c];
                s1 += ri[c + 1] * rj[c + 1];
                s2 += ri[c + 2] * rj[c + 2];
                s3 += ri[c + 3] * rj[c + 3];
            }
            for (; c < j; ++c) s0 += ri[c] * rj[c];
            const double v = ri[j] - ((s0 + s1) + (s2 + s3));
            if (j == i) {
                if (!(v > 0) || !std::isfinite(v)) return false;
                ri[j] = std::sqrt(v);
            } else {
                ri[j] = v / rj[j];
            }
        }
    }
    for (size_t i = 0; i < m; ++i) {
        double v = g[i];
        const double* ri = &M[i * m];
        for (size_t j = 0; j < i; ++j) v -= ri[j] * g[j];
        g[i] = v / ri[i];
    }
    for (size_t i = m; i-- > 0;) {
        double v = g[i];
        for (size_t j = i + 1; j < m; ++j) v -= M[j * m + i] * g[j];
        g[i] = v / M[i * m + i];
    }
    for (size_t a = 0; a < m; ++a) lateValue[size_t(P[a])] = g[a];
    return true;
}

void SparseSchurSolver::expand(const std::vector<double>& lateValue, std::vector<double>& x) const
{
    std::vector<double> y(m_n);
    for (size_t i = 0; i < m_k; ++i) y[m_nr + i] = lateValue[i];
    for (size_t j = m_nr; j-- > 0;) {
        double v = m_z[j];
        for (size_t p = m_Lp[j]; p < m_Lp[j + 1]; ++p) v -= m_Lx[p] * y[size_t(m_Li[p])];
        y[j] = v / m_diag[j];
    }
    x.assign(m_n, 0);
    for (size_t i = 0; i < m_n; ++i) x[size_t(m_perm[i])] = y[i];
}

}  // namespace dn

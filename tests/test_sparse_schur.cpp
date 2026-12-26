// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The direct solver of QuadRemesh's whole-surface grid (core/SparseSchur.h, docs/commands/quadremesh_speed.md,
// 2026-12-24): a sparse positive definite system factored once with some unknowns kept out, then solved with more and
// more of those held at values.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "core/SparseSchur.h"
#include "testing.h"

namespace {

// A grid of w x h unknowns, each tied to its four neighbours (a plate held softly everywhere), as rows.
struct Grid {
    size_t n = 0;
    std::vector<size_t> start;
    std::vector<int> col;
    std::vector<double> val;
};
Grid grid(int w, int h, bool storedZeros = false)
{
    Grid g;
    g.n = size_t(w) * size_t(h);
    g.start.push_back(0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int i = y * w + x;
            std::vector<std::pair<int, double>> row;
            double d = 0.01 + 0.001 * ((x * 7 + y * 3) % 5);
            for (auto [dx, dy] : {std::pair{-1, 0}, {1, 0}, {0, -1}, {0, 1}}) {
                const int X = x + dx, Y = y + dy;
                if (X < 0 || Y < 0 || X >= w || Y >= h) continue;
                const double wgt = 1 + 0.1 * ((x + X + 2 * (y + Y)) % 3);
                row.push_back({Y * w + X, -wgt});
                d += wgt;
            }
            if (storedZeros && x + 2 < w) row.push_back({i + 2, 0.0});  // an entry stored but 0
            if (storedZeros && x >= 2) row.push_back({i - 2, 0.0});
            row.push_back({i, d});
            std::sort(row.begin(), row.end());
            for (const auto& [c, v] : row) {
                g.col.push_back(c);
                g.val.push_back(v);
            }
            g.start.push_back(g.col.size());
        }
    return g;
}
double residual(const Grid& g, const std::vector<double>& x, const std::vector<double>& b, const std::vector<char>& held)
{
    double r = 0, bn = 0;
    for (size_t i = 0; i < g.n; ++i) {
        if (held[i]) continue;
        double q = 0;
        for (size_t p = g.start[i]; p < g.start[i + 1]; ++p) q += g.val[p] * x[size_t(g.col[p])];
        r += (b[i] - q) * (b[i] - q);
        bn += b[i] * b[i];
    }
    return std::sqrt(r / std::max(bn, 1e-300));
}

}  // namespace

TEST(sparse_schur_solves_with_unknowns_held_one_after_another)
{
    for (const bool zeros : {false, true}) {
        const int w = 61, h = 47;
        const Grid g = grid(w, h, zeros);
        std::vector<double> b(g.n);
        for (size_t i = 0; i < g.n; ++i) b[i] = std::sin(0.37 * double(i)) + 0.2 * std::cos(0.011 * double(i) * double(i));
        // Every 41st unknown is kept out, and so are two that are side by side.
        std::vector<char> late(g.n, 0);
        for (size_t i = 5; i < g.n; i += 41) late[i] = 1;
        late[1000] = late[1001] = 1;
        dn::SparseSchurSolver s;
        CHECK(s.factor(g.n, g.start.data(), g.col.data(), g.val.data(), late) == dn::SparseSchurSolver::Result::Ok);
        const size_t k = s.lateCount();
        size_t wantLate = 0;
        for (char c : late) wantLate += c ? 1 : 0;
        CHECK(k == wantLate);
        for (size_t i = 0; i + 1 < k; ++i) CHECK(s.lateUnknown(i) < s.lateUnknown(i + 1));
        s.reduce(b);
        // None held: the whole system's solution.
        std::vector<char> held(k, 0), heldAll(g.n, 0);
        std::vector<double> lv(k, 0), x;
        CHECK(s.solveLate(held, lv));
        s.expand(lv, x);
        CHECK(residual(g, x, b, heldAll) < 1e-10);
        // More and more held at whole numbers: the others' rows still hold, the held ones keep their values.
        for (int round = 0; round < 4; ++round) {
            for (size_t i = size_t(round); i < k; i += 4) {
                if (held[i]) continue;
                held[i] = 1;
                lv[i] = std::round(lv[i] * 3) + double(round);
                heldAll[size_t(s.lateUnknown(i))] = 1;
            }
            CHECK(s.solveLate(held, lv));
            s.expand(lv, x);
            CHECK(residual(g, x, b, heldAll) < 1e-10);
            for (size_t i = 0; i < k; ++i)
                if (held[i]) CHECK(x[size_t(s.lateUnknown(i))] == lv[i]);
        }
        size_t heldCount = 0;
        for (char c : held) heldCount += c ? 1 : 0;
        CHECK(heldCount == k);
    }
}

TEST(sparse_schur_none_kept_out_and_pieces_apart)
{
    // Two grids with nothing between them, no unknown kept out.
    const Grid a = grid(23, 19), c = grid(9, 31);
    Grid g;
    g.n = a.n + c.n;
    g.start = a.start;
    g.col = a.col;
    g.val = a.val;
    for (size_t i = 0; i < c.n; ++i) {
        for (size_t p = c.start[i]; p < c.start[i + 1]; ++p) {
            g.col.push_back(c.col[p] + int(a.n));
            g.val.push_back(c.val[p]);
        }
        g.start.push_back(g.col.size());
    }
    std::vector<double> b(g.n);
    for (size_t i = 0; i < g.n; ++i) b[i] = double(int(i % 13) - 6);
    dn::SparseSchurSolver s;
    CHECK(s.factor(g.n, g.start.data(), g.col.data(), g.val.data(), std::vector<char>(g.n, 0)) == dn::SparseSchurSolver::Result::Ok);
    CHECK(s.lateCount() == 0);
    s.reduce(b);
    std::vector<char> held;
    std::vector<double> lv, x;
    CHECK(s.solveLate(held, lv));
    s.expand(lv, x);
    CHECK(residual(g, x, b, std::vector<char>(g.n, 0)) < 1e-10);
}

TEST(sparse_schur_says_what_it_cannot_do)
{
    Grid g = grid(30, 30);
    const std::vector<char> none(g.n, 0);
    dn::SparseSchurSolver s;
    // A factor larger than allowed.
    CHECK(s.factor(g.n, g.start.data(), g.col.data(), g.val.data(), none, 1000) == dn::SparseSchurSolver::Result::TooLarge);
    // Stopped.
    CHECK(s.factor(g.n, g.start.data(), g.col.data(), g.val.data(), none, 0, [] { return false; }) == dn::SparseSchurSolver::Result::Stopped);
    // Not positive definite: one unknown's own number negative.
    for (size_t p = g.start[444]; p < g.start[445]; ++p)
        if (g.col[p] == 444) g.val[p] = -1;
    CHECK(s.factor(g.n, g.start.data(), g.col.data(), g.val.data(), none) == dn::SparseSchurSolver::Result::NotPositive);
    // ... and in the kept-out block: the dense solve says so.
    std::vector<char> late(g.n, 0);
    late[444] = late[10] = 1;
    CHECK(s.factor(g.n, g.start.data(), g.col.data(), g.val.data(), late) == dn::SparseSchurSolver::Result::Ok);
    s.reduce(std::vector<double>(g.n, 1.0));
    std::vector<char> held(2, 0);
    std::vector<double> lv(2, 0);
    CHECK(!s.solveLate(held, lv));
}

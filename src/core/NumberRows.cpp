// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66N-2: rows of numbers for layouts (NumberRows.h). Our own code.
#include "core/NumberRows.h"
#include "SameRandom.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <numeric>
#include <random>

namespace dn::numbers {

namespace {

constexpr double kPi = 3.14159265358979323846;

std::string lowered(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// The shape's height (0..1) at t in 0..1.
std::vector<double> unitRow(RowShape s, int n, double shape, int seed)
{
    std::vector<double> v(size_t(n), 0);
    shape = std::clamp(shape, 0.0, 1.0);
    auto t = [n](int i) { return n == 1 ? 0.5 : double(i) / (n - 1); };
    switch (s) {
    case RowShape::Gaussian: {
        const double sigma = 0.08 + 0.32 * shape;
        auto g = [sigma](double x) { return std::exp(-0.5 * std::pow((x - 0.5) / sigma, 2)); };
        const double g0 = g(0);
        for (int i = 0; i < n; ++i) v[size_t(i)] = (g(t(i)) - g0) / (1 - g0);
        break;
    }
    case RowShape::SCurve: {
        const double k = 4 + 16 * shape;
        auto f = [k](double x) { return 1 / (1 + std::exp(-k * (x - 0.5))); };
        const double f0 = f(0), f1 = f(1);
        for (int i = 0; i < n; ++i) v[size_t(i)] = (f(t(i)) - f0) / (f1 - f0);
        break;
    }
    case RowShape::Arc:
        for (int i = 0; i < n; ++i) v[size_t(i)] = std::sqrt(std::max(0.0, 1 - std::pow(2 * t(i) - 1, 2)));
        break;
    case RowShape::Sine: {
        const double waves = 1 + std::round(shape * 3);
        for (int i = 0; i < n; ++i) v[size_t(i)] = 0.5 - 0.5 * std::cos(2 * kPi * waves * t(i));
        break;
    }
    case RowShape::Linear:
        for (int i = 0; i < n; ++i) v[size_t(i)] = t(i);
        break;
    case RowShape::Midpoint: {
        // 2^k + 1 points, ends 0, every middle the mean of its ends plus a random amount that halves (roughness: less)
        int k = 1;
        while ((1 << k) + 1 < n) ++k;
        const int m = (1 << k) + 1;
        std::vector<double> h(size_t(m), 0);
        std::mt19937 rng(unsigned(seed) * 2654435761u + 1u);
        dn::UniformReal u(-1, 1);
        double amp = 1;
        const double keep = std::pow(2.0, -(0.3 + 1.4 * (1 - shape)));
        for (int step = m - 1; step > 1; step /= 2) {
            for (int a = 0; a + step < m; a += step) h[size_t(a + step / 2)] = 0.5 * (h[size_t(a)] + h[size_t(a + step)]) + amp * u(rng);
            amp *= keep;
        }
        const auto [lo, hi] = std::minmax_element(h.begin(), h.end());
        const double span = *hi - *lo;
        for (int i = 0; i < n; ++i) {
            const double x = t(i) * (m - 1);
            const int a = std::min(m - 2, int(std::floor(x)));
            const double f = x - a, y = h[size_t(a)] * (1 - f) + h[size_t(a + 1)] * f;
            v[size_t(i)] = span > 0 ? (y - *lo) / span : 0;
        }
        break;
    }
    }
    return v;
}

}  // namespace

const std::vector<std::string>& rowShapeNames()
{
    static const std::vector<std::string> n = {"Gaussian", "SCurve", "Arc", "Sine", "Midpoint", "Linear"};
    return n;
}

bool rowShapeNamed(const std::string& text, RowShape& out)
{
    const std::string t = lowered(text);
    const auto& n = rowShapeNames();
    for (size_t i = 0; i < n.size(); ++i)
        if (lowered(n[i]) == t || (t == "s" && i == 1) || (t == "s-curve" && i == 1) || (t == "gauss" && i == 0) || (t == "random" && i == 4)) {
            out = RowShape(int(i));
            return true;
        }
    return false;
}

std::vector<double> distribute(RowShape s, int count, double from, double to, double shape, int seed)
{
    if (count < 1) return {};
    std::vector<double> v = unitRow(s, count, shape, seed);
    for (double& x : v) x = from + (to - from) * x;
    return v;
}

bool fitSum(std::vector<double>& row, double sum)
{
    const double total = std::accumulate(row.begin(), row.end(), 0.0);
    if (std::abs(total) < 1e-300 || !std::isfinite(total)) return false;
    for (double& x : row) x *= sum / total;
    return true;
}

SnapResult snap(const std::vector<double>& row, std::vector<double> allowed, SnapMode mode, double keepSum)
{
    SnapResult r;
    std::sort(allowed.begin(), allowed.end());
    allowed.erase(std::unique(allowed.begin(), allowed.end()), allowed.end());
    if (allowed.empty()) return r;
    std::vector<int> at;
    for (double x : row) {
        const auto it = std::lower_bound(allowed.begin(), allowed.end(), x);
        int i = int(it - allowed.begin());
        if (mode == SnapMode::Up) i = std::min(i, int(allowed.size()) - 1);
        else if (mode == SnapMode::Down) i = (it != allowed.end() && *it == x) ? i : std::max(0, i - 1);
        else {
            if (i >= int(allowed.size())) i = int(allowed.size()) - 1;
            else if (i > 0 && std::abs(allowed[size_t(i - 1)] - x) <= std::abs(allowed[size_t(i)] - x)) i = i - 1;
        }
        at.push_back(i);
    }
    auto total = [&] {
        double t = 0;
        for (int i : at) t += allowed[size_t(i)];
        return t;
    };
    if (keepSum > 0) {
        // one allowed step at a time, the value whose move costs least (relative to what was asked for it) first
        for (int guard = 0; guard < int(row.size()) * int(allowed.size()) + 10; ++guard) {
            const double off = total() - keepSum;
            if (std::abs(off) < 1e-12) break;
            const int dir = off > 0 ? -1 : 1;
            int best = -1;
            double bestCost = 1e300, bestOff = std::abs(off);
            for (size_t k = 0; k < at.size(); ++k) {
                const int j = at[k] + dir;
                if (j < 0 || j >= int(allowed.size())) continue;
                const double nOff = std::abs(off + allowed[size_t(j)] - allowed[size_t(at[k])]);
                if (nOff >= bestOff - 1e-12) continue;
                const double cost = std::abs(allowed[size_t(j)] - row[k]) / std::max(1e-12, std::abs(row[k]));
                if (cost < bestCost) bestCost = cost, best = int(k);
            }
            if (best < 0) break;
            at[size_t(best)] += dir;
        }
    }
    for (int i : at) r.values.push_back(allowed[size_t(i)]);
    r.total = total();
    r.off = keepSum > 0 ? r.total - keepSum : 0;
    return r;
}

std::vector<double> symmetric(const std::vector<double>& row, bool sharedMiddle)
{
    std::vector<double> v = row;
    for (size_t i = row.size(); i-- > 0;) {
        if (sharedMiddle && i + 1 == row.size()) continue;
        v.push_back(row[i]);
    }
    return v;
}

}  // namespace dn::numbers

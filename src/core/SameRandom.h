// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once

// Random numbers that are the same on every system. The standard fixes what std::mt19937 gives, but not what the
// distributions and std::shuffle make of it: the same seed gave another pattern on Windows than on a Mac.

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <random>
#include <utility>

namespace dn {

// a <= x < b.
class UniformReal {
public:
    explicit UniformReal(double a = 0, double b = 1) : m_a(a), m_b(b) {}
    double operator()(std::mt19937& g) const
    {
        const double low = double(g());
        const double high = double(g()) * 4294967296.0;
        return (m_b - m_a) * ((low + high) / 18446744073709551616.0) + m_a;
    }

private:
    double m_a, m_b;
};

// a <= x <= b, at most 2^32 values. G: std::mt19937 or std::mt19937_64.
class UniformInt {
public:
    UniformInt(long long a, long long b) : m_a(a), m_b(b) {}
    template <class G> long long operator()(G& g) const
    {
        const std::uint64_t count = std::uint64_t(m_b - m_a) + 1;
        if (count <= 1) return m_a;
        std::uint64_t mask = 1;
        while (mask < count) mask <<= 1;
        --mask;
        for (;;)
            if (const std::uint64_t x = g() & mask; x < count) return m_a + static_cast<long long>(x);
    }

private:
    long long m_a, m_b;
};

template <class It, class G> void sameShuffle(It first, It last, G& g)
{
    std::ptrdiff_t d = std::distance(first, last);
    if (d <= 1) return;
    for (--last, --d; first < last; ++first, --d)
        if (const auto i = UniformInt(0, d)(g)) std::swap(*first, *(first + std::ptrdiff_t(i)));
}

}  // namespace dn

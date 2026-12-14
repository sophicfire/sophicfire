// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Ray casting against triangles for the Environment node pack (card 40D): a bounding volume hierarchy (median split
// on the longest axis) and the Moller-Trumbore ray-triangle test. Own code.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace sfenv {

struct V3 {
    double x = 0, y = 0, z = 0;
};
inline V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator*(V3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
inline double dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline double length(V3 a) { return std::sqrt(dot(a, a)); }
inline V3 unit(V3 a)
{
    const double l = length(a);
    return l > 0 ? a * (1.0 / l) : V3{};
}

struct Tri {
    V3 a, b, c;
};

class Bvh {
public:
    explicit Bvh(std::vector<Tri> tris) : m_tris(std::move(tris))
    {
        m_index.resize(m_tris.size());
        for (size_t i = 0; i < m_index.size(); ++i) m_index[i] = uint32_t(i);
        if (!m_tris.empty()) build(0, uint32_t(m_tris.size()));
    }
    bool empty() const { return m_tris.empty(); }
    size_t size() const { return m_tris.size(); }

    // Whether anything is hit along origin + t * dir for t in (tmin, tmax) (dir need not be unit; t in its units).
    bool occluded(V3 o, V3 d, double tmin, double tmax) const
    {
        if (m_nodes.empty()) return false;
        const V3 inv{1.0 / d.x, 1.0 / d.y, 1.0 / d.z};
        uint32_t stack[128];
        int sp = 0;
        stack[sp++] = 0;
        while (sp) {
            const Node& n = m_nodes[stack[--sp]];
            if (!boxHit(n, o, inv, tmin, tmax)) continue;
            if (n.count) {
                for (uint32_t i = n.first; i < n.first + n.count; ++i)
                    if (hit(m_tris[m_index[i]], o, d, tmin, tmax)) return true;
            } else if (sp < 126) {
                stack[sp++] = n.left;
                stack[sp++] = n.right;
            }
        }
        return false;
    }

private:
    struct Node {
        double lo[3], hi[3];
        uint32_t left = 0, right = 0, first = 0, count = 0;
    };
    std::vector<Tri> m_tris;
    std::vector<uint32_t> m_index;
    std::vector<Node> m_nodes;

    static double comp(const V3& v, int axis) { return axis == 0 ? v.x : axis == 1 ? v.y : v.z; }

    uint32_t build(uint32_t first, uint32_t count, int depth = 0)
    {
        const uint32_t at = uint32_t(m_nodes.size());
        m_nodes.push_back({});
        Node n;
        for (int k = 0; k < 3; ++k) n.lo[k] = 1e300, n.hi[k] = -1e300;
        for (uint32_t i = first; i < first + count; ++i) {
            const Tri& t = m_tris[m_index[i]];
            for (const V3& p : {t.a, t.b, t.c})
                for (int k = 0; k < 3; ++k) n.lo[k] = std::min(n.lo[k], comp(p, k)), n.hi[k] = std::max(n.hi[k], comp(p, k));
        }
        if (count <= 4 || depth > 60) {
            n.first = first, n.count = count;
            m_nodes[at] = n;
            return at;
        }
        int axis = 0;
        for (int k = 1; k < 3; ++k)
            if (n.hi[k] - n.lo[k] > n.hi[axis] - n.lo[axis]) axis = k;
        auto centre = [&](uint32_t i) {
            const Tri& t = m_tris[i];
            return comp(t.a, axis) + comp(t.b, axis) + comp(t.c, axis);
        };
        const uint32_t mid = first + count / 2;
        std::nth_element(m_index.begin() + first, m_index.begin() + mid, m_index.begin() + first + count,
                         [&](uint32_t a, uint32_t b) { return centre(a) < centre(b); });
        n.left = build(first, mid - first, depth + 1);
        n.right = build(mid, first + count - mid, depth + 1);
        m_nodes[at] = n;
        return at;
    }

    static bool boxHit(const Node& n, const V3& o, const V3& inv, double tmin, double tmax)
    {
        const double os[3] = {o.x, o.y, o.z}, is[3] = {inv.x, inv.y, inv.z};
        for (int k = 0; k < 3; ++k) {
            double t0 = (n.lo[k] - os[k]) * is[k], t1 = (n.hi[k] - os[k]) * is[k];
            if (std::isnan(t0) || std::isnan(t1)) {  // a zero direction on this axis: inside the slab or not
                if (os[k] < n.lo[k] || os[k] > n.hi[k]) return false;
                continue;
            }
            if (t0 > t1) std::swap(t0, t1);
            tmin = std::max(tmin, t0), tmax = std::min(tmax, t1);
            if (tmax < tmin) return false;
        }
        return true;
    }

    static bool hit(const Tri& t, const V3& o, const V3& d, double tmin, double tmax)
    {
        const V3 e1 = t.b - t.a, e2 = t.c - t.a;
        const V3 p = cross(d, e2);
        const double det = dot(e1, p);
        const double scale = length(e1) * length(e2) * length(d);
        if (std::fabs(det) <= 1e-14 * scale) return false;
        const double invDet = 1.0 / det;
        const V3 s = o - t.a;
        const double u = dot(s, p) * invDet;
        if (u < 0 || u > 1) return false;
        const V3 q = cross(s, e1);
        const double v = dot(d, q) * invDet;
        if (v < 0 || u + v > 1) return false;
        const double tt = dot(e2, q) * invDet;
        return tt > tmin && tt < tmax;
    }
};

}  // namespace sfenv

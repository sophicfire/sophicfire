// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 45F: a small mesh builder for the recipe nodes (tiles, trees, people): boxes and extruded convex outlines with a
// colour on their points (each face its own points, so faces stay flat and colours do not bleed), and a face attribute
// naming the part each face belongs to.
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "opennurbs.h"

namespace dn::nodes::recipe {

// A point given as three numbers ({x, y, z}) or as an ON_3dPoint.
struct P3 {
    double x = 0, y = 0, z = 0;
    P3(double a, double b, double c) : x(a), y(b), z(c) {}
    P3(const ON_3dPoint& p) : x(p.x), y(p.y), z(p.z) {}  // NOLINT: converting on purpose
};

struct MeshBuilder {
    ON_Mesh mesh;
    std::vector<std::string> part;  // per face
    std::string current = "part";

    void quad(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, const ON_3dPoint& d, const ON_Color& col)
    {
        const int i = mesh.m_V.Count();
        for (const ON_3dPoint* p : {&a, &b, &c, &d}) {
            mesh.m_V.Append(ON_3fPoint(*p));
            mesh.m_C.Append(col);
        }
        ON_MeshFace f;
        f.vi[0] = i, f.vi[1] = i + 1, f.vi[2] = i + 2, f.vi[3] = i + 3;
        mesh.m_F.Append(f);
        part.push_back(current);
    }
    void tri(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, const ON_Color& col)
    {
        const int i = mesh.m_V.Count();
        for (const ON_3dPoint* p : {&a, &b, &c}) {
            mesh.m_V.Append(ON_3fPoint(*p));
            mesh.m_C.Append(col);
        }
        ON_MeshFace f;
        f.vi[0] = i, f.vi[1] = i + 1, f.vi[2] = i + 2, f.vi[3] = i + 2;
        mesh.m_F.Append(f);
        part.push_back(current);
    }
    // An axis-aligned box in the frame `x` (local corners lo, hi).
    void box(const ON_Xform& x, P3 lo, P3 hi, const ON_Color& col)
    {
        if (lo.x > hi.x) std::swap(lo.x, hi.x);
        if (lo.y > hi.y) std::swap(lo.y, hi.y);
        if (lo.z > hi.z) std::swap(lo.z, hi.z);
        ON_3dPoint p[8];
        for (int k = 0; k < 8; ++k) p[k] = x * ON_3dPoint(k & 1 ? hi.x : lo.x, k & 2 ? hi.y : lo.y, k & 4 ? hi.z : lo.z);
        quad(p[0], p[2], p[3], p[1], col);  // bottom
        quad(p[4], p[5], p[7], p[6], col);  // top
        quad(p[0], p[1], p[5], p[4], col);  // -y
        quad(p[2], p[6], p[7], p[3], col);  // +y
        quad(p[0], p[4], p[6], p[2], col);  // -x
        quad(p[1], p[3], p[7], p[5], col);  // +x
    }
    // A convex outline (anticlockwise, local xy) raised from z0 to z1.
    void prism(const ON_Xform& x, const std::vector<ON_2dPoint>& o, double z0, double z1, const ON_Color& col, bool sides = true)
    {
        const size_t n = o.size();
        if (n < 3) return;
        auto P = [&](size_t k, double z) { return x * ON_3dPoint(o[k % n].x, o[k % n].y, z); };
        for (size_t k = 1; k + 1 < n; ++k) tri(P(0, z1), P(k, z1), P(k + 1, z1), col);
        if (sides)
            for (size_t k = 0; k < n; ++k) quad(P(k, z0), P(k + 1, z0), P(k + 1, z1), P(k, z1), col);
    }
    // A low round solid (a canopy, a head): a ring of `n` sides, from a point below through rings to a point above.
    void blob(const ON_Xform& x, const ON_3dPoint& c, double rx, double rz, int n, const ON_Color& col)
    {
        const int rings = 4;
        auto at = [&](int r, int k) {
            const double v = ON_PI * double(r) / rings - ON_PI / 2, u = 2 * ON_PI * double(k) / n;
            return x * ON_3dPoint(c.x + rx * std::cos(v) * std::cos(u), c.y + rx * std::cos(v) * std::sin(u), c.z + rz * std::sin(v));
        };
        for (int r = 0; r < rings; ++r)
            for (int k = 0; k < n; ++k) {
                if (r == 0) tri(at(0, 0), at(1, k + 1), at(1, k), col);
                else if (r == rings - 1) tri(at(r, k), at(r, k + 1), at(rings, 0), col);
                else quad(at(r, k), at(r, k + 1), at(r + 1, k + 1), at(r + 1, k), col);
            }
    }
    // An upright n-sided cylinder (a trunk, a mast) from (cx, cy, z0) to z1.
    void post(const ON_Xform& x, double cx, double cy, double r, double z0, double z1, int n, const ON_Color& col)
    {
        std::vector<ON_2dPoint> o;
        for (int k = 0; k < n; ++k) o.emplace_back(cx + r * std::cos(2 * ON_PI * k / n), cy + r * std::sin(2 * ON_PI * k / n));
        prism(x, o, z0, z1, col);
    }
    // Card 46C: smooth parts (crowns, heads, limbs): their points shared between faces, so the vertex normals are smooth
    // and a few dozen faces read as a round volume, not a faceted ball.
    // An ellipsoid of radii rx, ry, rz about c (local), `seg` round, `rings` from pole to pole.
    void ellipsoid(const ON_Xform& x, const ON_3dPoint& c, double rx, double ry, double rz, int seg, int rings, const ON_Color& col)
    {
        const int base = mesh.m_V.Count();
        auto add = [&](const ON_3dPoint& p) {
            mesh.m_V.Append(ON_3fPoint(x * p));
            mesh.m_C.Append(col);
        };
        add(ON_3dPoint(c.x, c.y, c.z - rz));  // 0: the bottom pole
        for (int r = 1; r < rings; ++r) {
            const double v = ON_PI * double(r) / rings - ON_PI / 2;
            for (int k = 0; k < seg; ++k) {
                const double u = 2 * ON_PI * double(k) / seg;
                add(ON_3dPoint(c.x + rx * std::cos(v) * std::cos(u), c.y + ry * std::cos(v) * std::sin(u), c.z + rz * std::sin(v)));
            }
        }
        add(ON_3dPoint(c.x, c.y, c.z + rz));  // the top pole
        const int top = mesh.m_V.Count() - 1;
        auto at = [&](int r, int k) { return base + 1 + (r - 1) * seg + ((k % seg) + seg) % seg; };
        auto face = [&](int a, int b, int cc, int d) {
            ON_MeshFace f;
            f.vi[0] = a, f.vi[1] = b, f.vi[2] = cc, f.vi[3] = d;
            mesh.m_F.Append(f);
            part.push_back(current);
        };
        for (int k = 0; k < seg; ++k) face(base, at(1, k + 1), at(1, k), at(1, k));
        for (int r = 1; r + 1 < rings; ++r)
            for (int k = 0; k < seg; ++k) face(at(r, k), at(r, k + 1), at(r + 1, k + 1), at(r + 1, k));
        for (int k = 0; k < seg; ++k) face(at(rings - 1, k), at(rings - 1, k + 1), top, top);
    }
    // A tapered round limb (a trunk, a leg, an arm; a cone when rb is 0) from a (radius ra) to b (radius rb), local
    // points; smooth round, flat ends.
    void limb(const ON_Xform& x, const ON_3dPoint& a, const ON_3dPoint& b, double ra, double rb, int n, const ON_Color& col)
    {
        ON_3dVector axis = b - a;
        if (!axis.Unitize()) return;
        ON_3dVector u = std::abs(axis.z) < 0.9 ? ON_CrossProduct(axis, ON_3dVector::ZAxis) : ON_CrossProduct(axis, ON_3dVector::XAxis);
        u.Unitize();
        const ON_3dVector w = ON_CrossProduct(axis, u);
        auto ring = [&](int end, double r) {
            const int c0 = mesh.m_V.Count();
            for (int k = 0; k < n; ++k) {
                const double t = 2 * ON_PI * double(k) / n;
                mesh.m_V.Append(ON_3fPoint(x * ((end ? b : a) + u * (r * std::cos(t)) + w * (r * std::sin(t)))));
                mesh.m_C.Append(col);
            }
            return c0;
        };
        auto face = [&](int p, int q, int s, int t) {
            ON_MeshFace f;
            f.vi[0] = p, f.vi[1] = q, f.vi[2] = s, f.vi[3] = t;
            mesh.m_F.Append(f);
            part.push_back(current);
        };
        const int r0 = ring(0, ra);
        if (rb > 0) {
            const int r1 = ring(1, rb);
            for (int k = 0; k < n; ++k) {
                const int k1 = (k + 1) % n;
                face(r0 + k, r0 + k1, r1 + k1, r1 + k);
            }
        } else {  // a cone: one point at its tip (no faces of no size)
            const int tip = mesh.m_V.Count();
            mesh.m_V.Append(ON_3fPoint(x * b));
            mesh.m_C.Append(col);
            for (int k = 0; k < n; ++k) face(r0 + k, r0 + (k + 1) % n, tip, tip);
        }
        // flat ends, points of their own (a crisp rim)
        if (ra > 0) {
            const int c0 = ring(0, ra);
            for (int k = 1; k + 1 < n; ++k) face(c0, c0 + k + 1, c0 + k, c0 + k);
        }
        if (rb > 0) {
            const int c0 = ring(1, rb);
            for (int k = 1; k + 1 < n; ++k) face(c0, c0 + k, c0 + k + 1, c0 + k + 1);
        }
    }
    void finish()
    {
        mesh.ComputeFaceNormals();
        mesh.ComputeVertexNormals();
    }
};

// Card 46C: a low-poly tree that reads well (45G: the old ones were coarse polyhedra, "like a game"): a tapered trunk
// and a crown of a few smooth volumes, by species: 0 broadleaf (a main crown and three lobes), 1 conifer (three stacked
// cones), 2 columnar (a tall narrow crown). `s` is one metre in the model's units; about 7 m tall at s = 1. Its foot at
// the frame's origin; `seed` turns and varies it.
inline void tree3d(MeshBuilder& m, const ON_Xform& f, double s, int species, std::uint64_t seed)
{
    auto unit = [&](int k) { return double((seed >> (k * 7)) % 97) / 96.0; };
    const ON_Color trunk(96, 80, 64);
    ON_Xform spin;
    spin.Rotation(2 * ON_PI * unit(0), ON_3dVector::ZAxis, ON_3dPoint::Origin);
    const ON_Xform x = f * spin;
    const double k = 0.92 + 0.08 * unit(1);  // the crown reaches at most 1.95 s from the trunk
    if (species == 1) {
        const ON_Color leaf(64, 104, 74);
        m.current = "trunk";
        m.limb(x, ON_3dPoint(0, 0, 0), ON_3dPoint(0, 0, 1.6 * s * k), 0.13 * s, 0.09 * s, 7, trunk);
        m.current = "canopy";
        const double z[3] = {1.1, 2.7, 4.2}, h[3] = {2.6, 2.5, 2.6}, r[3] = {1.7, 1.35, 0.95};
        for (int i = 0; i < 3; ++i)
            m.limb(x, ON_3dPoint(0, 0, z[i] * s * k), ON_3dPoint(0, 0, (z[i] + h[i]) * s * k), r[i] * s * k, 0, 10, leaf);
        return;
    }
    if (species == 2) {
        const ON_Color leaf(118, 148, 88);
        m.current = "trunk";
        m.limb(x, ON_3dPoint(0, 0, 0), ON_3dPoint(0, 0, 1.8 * s * k), 0.12 * s, 0.09 * s, 7, trunk);
        m.current = "canopy";
        m.ellipsoid(x, ON_3dPoint(0, 0, 4.6 * s * k), 1.05 * s * k, 1.0 * s * k, 3.1 * s * k, 10, 7, leaf);
        return;
    }
    const int tone = int(unit(2) * 3) % 3;
    const ON_Color leaf = tone == 0 ? ON_Color(92, 132, 74) : tone == 1 ? ON_Color(106, 144, 80) : ON_Color(124, 152, 90);
    m.current = "trunk";
    m.limb(x, ON_3dPoint(0, 0, 0), ON_3dPoint(0, 0, 3.0 * s * k), 0.16 * s, 0.1 * s, 7, trunk);
    m.limb(x, ON_3dPoint(0, 0, 2.4 * s * k), ON_3dPoint(0.7 * s * k, 0.2 * s * k, 3.6 * s * k), 0.07 * s, 0.04 * s, 5, trunk);  // a bough
    m.current = "canopy";
    m.ellipsoid(x, ON_3dPoint(0, 0, 4.6 * s * k), 1.75 * s * k, 1.65 * s * k, 1.6 * s * k, 10, 6, leaf);
    for (int i = 0; i < 3; ++i) {
        const double a = 2 * ON_PI * (i / 3.0 + 0.15 * unit(3 + i));
        const double d = 0.85 * s * k, rr = (0.95 + 0.1 * unit(6 + i)) * s * k;
        m.ellipsoid(x, ON_3dPoint(d * std::cos(a), d * std::sin(a), (3.9 + 0.9 * unit(4 + i)) * s * k), rr, rr, 0.85 * rr, 10, 6, leaf);
    }
}

// Card 46C: a person standing (a simple figure at true size, not a stack of boxes): legs, a body, arms hanging, a head.
// `height` in the model's units (a person 1.62-1.82 m); feet at the frame's origin.
inline void person3d(MeshBuilder& m, const ON_Xform& f, double height, const ON_Color& clothes)
{
    const double s = height / 1.75;
    const ON_Color legs(54, 56, 62), skin(214, 186, 160);
    m.current = "person";
    for (double side : {-1.0, 1.0}) {
        m.limb(f, ON_3dPoint(side * 0.07 * s, 0, 0), ON_3dPoint(side * 0.085 * s, 0, 0.9 * s), 0.05 * s, 0.085 * s, 7, legs);
        m.limb(f, ON_3dPoint(side * 0.2 * s, 0, 1.42 * s), ON_3dPoint(side * 0.225 * s, 0.02 * s, 0.84 * s), 0.048 * s, 0.038 * s, 6, clothes);
    }
    m.limb(f, ON_3dPoint(0, 0, 0.86 * s), ON_3dPoint(0, 0, 1.38 * s), 0.15 * s, 0.17 * s, 10, clothes);  // the body
    m.ellipsoid(f, ON_3dPoint(0, 0, 1.38 * s), 0.235 * s, 0.13 * s, 0.075 * s, 10, 4, clothes);  // the shoulders
    m.limb(f, ON_3dPoint(0, 0, 1.44 * s), ON_3dPoint(0, 0, 1.53 * s), 0.05 * s, 0.05 * s, 6, skin);  // the neck
    m.ellipsoid(f, ON_3dPoint(0, 0.01 * s, 1.63 * s), 0.095 * s, 0.105 * s, 0.12 * s, 10, 6, skin);
}

}  // namespace dn::nodes::recipe

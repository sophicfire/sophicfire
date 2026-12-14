// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Hydrostatics (docs/commands/analysis_annotation.md).
//
// For the volume V under water, bounded by the wet surface S (outward normals) and the water plane W (z = h, normal up):
//   V            = ∫S (z-h) n_z dA            (the field (0,0,z-h) vanishes on W)
//   ∫V x dV      = ∫S x (z-h) n_z dA,  ∫V y dV likewise,  ∫V (z-h) dV = ∫S (z-h)²/2 n_z dA
//   area of W    = -∫S n_z dA                (∮ n_z dA = 0 over the closed boundary)
//   ∫W x dA      = -∫S x n_z dA,  ∫W x² dA = -∫S x² n_z dA, and so on
//   midship area = -∫S' n_x dA over the wet surface on the near side of the section (x ≤ xm)
// On a flat triangle n dA is its area vector; the integrands are at most quadratic, so the mean over the three edge
// midpoints is exact.
#include "core/Hydrostatics.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace dn {

namespace {

using Poly = std::vector<ON_3dPoint>;

// The part of a polygon where f(p) <= 0 (f linear).
template <class F>
Poly clip(const Poly& in, F f)
{
    Poly out;
    for (size_t i = 0; i < in.size(); ++i) {
        const ON_3dPoint& a = in[i];
        const ON_3dPoint& b = in[(i + 1) % in.size()];
        const double fa = f(a), fb = f(b);
        if (fa <= 0) out.push_back(a);
        if ((fa < 0 && fb > 0) || (fa > 0 && fb < 0)) out.push_back(a + (fa / (fa - fb)) * (b - a));
    }
    return out;
}

template <class F>
double meanQuadratic(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, F f)
{
    return (f(0.5 * (a + b)) + f(0.5 * (b + c)) + f(0.5 * (c + a))) / 3.0;
}

// Calls `tri` for each triangle of each mesh with its orientation sign (+1 / -1: the mesh's own volume positive).
template <class T>
void forEachTriangle(const std::vector<ON_Mesh>& hulls, T tri)
{
    for (const ON_Mesh& m : hulls) {
        double vol = 0;
        auto each = [&](auto f) {
            for (int i = 0; i < m.FaceCount(); ++i) {
                const ON_MeshFace& face = m.m_F[i];
                f(ON_3dPoint(m.Vertex(face.vi[0])), ON_3dPoint(m.Vertex(face.vi[1])), ON_3dPoint(m.Vertex(face.vi[2])));
                if (face.IsQuad()) f(ON_3dPoint(m.Vertex(face.vi[0])), ON_3dPoint(m.Vertex(face.vi[2])), ON_3dPoint(m.Vertex(face.vi[3])));
            }
        };
        each([&](const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c) {
            vol += ON_CrossProduct(b - a, c - a).z * 0.5 * (a.z + b.z + c.z) / 3.0;
        });
        const double sign = vol < 0 ? -1.0 : 1.0;
        each([&](const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c) { tri(a, b, c, sign); });
    }
}

std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.6g", std::abs(v) < 1e-12 ? 0.0 : v);
    return b;
}

}  // namespace

HydrostaticsResult hydrostatics(const std::vector<ON_Mesh>& hulls, double h)
{
    HydrostaticsResult r;
    double v = 0, mx = 0, my = 0, mz = 0, awp = 0, wx = 0, wy = 0, wxx = 0, wyy = 0, wet = 0;
    double keel = ON_DBL_MAX, top = -ON_DBL_MAX;
    ON_BoundingBox wl;
    forEachTriangle(hulls, [&](const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, double s) {
        keel = std::min({keel, a.z, b.z, c.z});
        top = std::max({top, a.z, b.z, c.z});
        // Where the triangle crosses the water: one segment.
        const ON_3dPoint p[3] = {a, b, c};
        std::vector<ON_3dPoint> cut;
        for (int i = 0; i < 3; ++i) {
            const ON_3dPoint &u = p[i], &w = p[(i + 1) % 3];
            const double fu = u.z - h, fw = w.z - h;
            if ((fu < 0 && fw >= 0) || (fu >= 0 && fw < 0)) cut.push_back(u + (fu / (fu - fw)) * (w - u));
        }
        if (cut.size() == 2 && cut[0].DistanceTo(cut[1]) > 0) {
            r.waterline.push_back(cut);
            wl.Set(cut[0], true);
            wl.Set(cut[1], true);
        }
        const Poly wetPart = clip(Poly{a, b, c}, [h](const ON_3dPoint& q) { return q.z - h; });
        for (size_t i = 1; i + 1 < wetPart.size(); ++i) {
            const ON_3dPoint &q0 = wetPart[0], &q1 = wetPart[i], &q2 = wetPart[i + 1];
            const ON_3dVector area = 0.5 * ON_CrossProduct(q1 - q0, q2 - q0);
            const double az = s * area.z;
            wet += area.Length();
            v += az * meanQuadratic(q0, q1, q2, [h](const ON_3dPoint& q) { return q.z - h; });
            mx += az * meanQuadratic(q0, q1, q2, [h](const ON_3dPoint& q) { return q.x * (q.z - h); });
            my += az * meanQuadratic(q0, q1, q2, [h](const ON_3dPoint& q) { return q.y * (q.z - h); });
            mz += az * meanQuadratic(q0, q1, q2, [h](const ON_3dPoint& q) { return 0.5 * (q.z - h) * (q.z - h); });
            awp -= az;
            wx -= az * meanQuadratic(q0, q1, q2, [](const ON_3dPoint& q) { return q.x; });
            wy -= az * meanQuadratic(q0, q1, q2, [](const ON_3dPoint& q) { return q.y; });
            wxx -= az * meanQuadratic(q0, q1, q2, [](const ON_3dPoint& q) { return q.x * q.x; });
            wyy -= az * meanQuadratic(q0, q1, q2, [](const ON_3dPoint& q) { return q.y * q.y; });
        }
    });
    if (keel == ON_DBL_MAX) {
        r.why = "nothing to measure";
        return r;
    }
    const double scale = std::max(1.0, top - keel);
    if (keel >= h || v <= 1e-12 * scale * scale * scale) {
        r.why = "the hull lies above the water";
        return r;
    }
    if (top <= h || !wl.IsValid() || awp <= 1e-12 * scale * scale) {
        r.why = "the hull is all under water: there is no waterline";
        return r;
    }
    r.ok = true;
    r.volume = v;
    r.buoyancy = ON_3dPoint(mx / v, my / v, h + mz / v);
    r.wettedArea = wet;
    r.waterplaneArea = awp;
    r.flotation = ON_3dPoint(wx / awp, wy / awp, h);
    r.length = wl.m_max.x - wl.m_min.x;
    r.beam = wl.m_max.y - wl.m_min.y;
    r.keel = keel;
    r.draft = h - keel;
    r.inertiaTransverse = wyy - awp * r.flotation.y * r.flotation.y;
    r.inertiaLongitudinal = wxx - awp * r.flotation.x * r.flotation.x;
    r.kb = r.buoyancy.z - keel;
    r.bmTransverse = r.inertiaTransverse / v;
    r.bmLongitudinal = r.inertiaLongitudinal / v;
    r.kmTransverse = r.kb + r.bmTransverse;
    r.kmLongitudinal = r.kb + r.bmLongitudinal;

    // The midship section: the wet surface on the near side of x = xm.
    const double xm = 0.5 * (wl.m_min.x + wl.m_max.x);
    double am = 0;
    forEachTriangle(hulls, [&](const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, double s) {
        Poly part = clip(Poly{a, b, c}, [h](const ON_3dPoint& q) { return q.z - h; });
        if (part.size() < 3) return;
        part = clip(part, [xm](const ON_3dPoint& q) { return q.x - xm; });
        for (size_t i = 1; i + 1 < part.size(); ++i) am -= s * 0.5 * ON_CrossProduct(part[i] - part[0], part[i + 1] - part[0]).x;
    });
    r.midshipArea = am;
    const double box = r.length * r.beam * r.draft;
    if (box > 0) r.cb = v / box;
    if (r.length * r.beam > 0) r.cw = awp / (r.length * r.beam);
    if (r.beam * r.draft > 0) r.cm = am / (r.beam * r.draft);
    if (am * r.length > 0) r.cp = v / (am * r.length);
    return r;
}

std::string hydrostaticsText(const HydrostaticsResult& r, const std::string& unit)
{
    if (!r.ok) return "Hydrostatics: " + r.why + ".";
    const std::string u = " " + unit, u2 = " " + unit + "²", u3 = " " + unit + "³", u4 = " " + unit + "⁴";
    auto pt = [](const ON_3dPoint& p) { return num(p.x) + ", " + num(p.y) + ", " + num(p.z); };
    std::string t = "Hydrostatics (water at z = " + num(r.flotation.z) + "; length along X, beam along Y)\n";
    t += "Volume displacement: " + num(r.volume) + u3 + "\n";
    t += "Centre of buoyancy: " + pt(r.buoyancy) + "\n";
    t += "Wetted surface area: " + num(r.wettedArea) + u2 + "\n";
    t += "Waterplane area: " + num(r.waterplaneArea) + u2 + "\n";
    t += "Centre of flotation: " + pt(r.flotation) + "\n";
    t += "Waterline length: " + num(r.length) + u + "\n";
    t += "Waterline beam: " + num(r.beam) + u + "\n";
    t += "Draft (from the lowest point, z = " + num(r.keel) + "): " + num(r.draft) + u + "\n";
    t += "Waterplane moment of inertia, transverse: " + num(r.inertiaTransverse) + u4 + "\n";
    t += "Waterplane moment of inertia, longitudinal: " + num(r.inertiaLongitudinal) + u4 + "\n";
    t += "KB: " + num(r.kb) + u + "\n";
    t += "BM transverse: " + num(r.bmTransverse) + u + ", longitudinal: " + num(r.bmLongitudinal) + u + "\n";
    t += "KM transverse: " + num(r.kmTransverse) + u + ", longitudinal: " + num(r.kmLongitudinal) + u + "\n";
    t += "Midship section area: " + num(r.midshipArea) + u2 + "\n";
    t += "Block coefficient Cb: " + num(r.cb) + "\n";
    t += "Waterplane coefficient Cw: " + num(r.cw) + "\n";
    t += "Midship coefficient Cm: " + num(r.cm) + "\n";
    t += "Prismatic coefficient Cp: " + num(r.cp);
    return t;
}

}  // namespace dn

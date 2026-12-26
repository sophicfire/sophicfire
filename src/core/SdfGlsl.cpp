// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/SdfGlsl.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <mutex>
#include <sstream>

#include "core/VoxelField.h"

namespace dn {

namespace {

constexpr double kDeg = ON_PI / 180.0;
constexpr int kMaxOutlinePoints = 6000;  // read per pixel at each step: more is too slow to draw (the mesh is used)
// 修正 2026-12-22 (user: an object of 76 parts is very slow, turning the view too): every pixel works out every part at
// each step of its ray, so the frame time grows with the parts: 16 ms a frame at 16 blended spheres, 52 at 24, 146 at
// 48, 600 at 76 (a 2x window, measured with the control channel's bench). Past this many the mesh is drawn instead.
constexpr int kMaxMarchedParts = 16;

// The same as core/Sdf.cpp's: the uniform part of a transform's scale.
double xformScale(const ON_Xform& x)
{
    const double det = x.m_xform[0][0] * (x.m_xform[1][1] * x.m_xform[2][2] - x.m_xform[1][2] * x.m_xform[2][1]) -
                       x.m_xform[0][1] * (x.m_xform[1][0] * x.m_xform[2][2] - x.m_xform[1][2] * x.m_xform[2][0]) +
                       x.m_xform[0][2] * (x.m_xform[1][0] * x.m_xform[2][1] - x.m_xform[1][1] * x.m_xform[2][0]);
    const double s = std::cbrt(std::abs(det));
    return s > 1e-12 ? s : 1.0;
}

// The helpers every tree's code uses: the parameter fetch, the seams (as sdfSmin, sdfChamferMin, sdfStairsMin), the
// shapes' distances and the noise (as core/Sdf.cpp).
const char* const kHelpers = R"(
#define SDF_FAR 1.0e20
#define P(i) texelFetch(sdfParams, ivec2((i) % 1024, (i) / 1024), 0)
float sdfRound(float x) { return sign(x) * floor(abs(x) + 0.5); }
// Card SDF-DISP: a sampled part's value. Trilinear (as ScalarGrid::sample) while marching; a cubic B-spline (eight
// linear fetches) while the normal is worked out, so the light runs smoothly over the grid's cells (trilinear has a
// kink at every cell side: the surface looked dimpled). Outside the grid never more than the true distance (as
// core/Sdf.cpp: the surface lies inside the box, so at least sqrt(way out^2 + the side's value^2)).
bool sdfSmoothFetch = false;
float sdfFieldValue(sampler3D s, vec3 q, vec3 lo, vec3 hi, vec4 g) {
    vec3 c = clamp(q, lo, hi);
    vec3 x = (c - lo) / g.w;  // in nodes
    float v;
    if (sdfSmoothFetch) {
        vec3 i = floor(x), f = x - i, e = 1.0 - f;
        vec3 w0 = e * e * e / 6.0, w1 = 2.0 / 3.0 - 0.5 * f * f * (2.0 - f), w2 = 2.0 / 3.0 - 0.5 * e * e * (1.0 + f),
             w3 = f * f * f / 6.0;
        vec3 g0 = w0 + w1, g1 = w2 + w3;
        vec3 h0 = (i - 1.0 + w1 / g0 + 0.5) / g.xyz, h1 = (i + 1.0 + w3 / g1 + 0.5) / g.xyz;
        float a = mix(texture(s, vec3(h1.x, h0.y, h0.z)).r, texture(s, vec3(h0.x, h0.y, h0.z)).r, g0.x);
        float b = mix(texture(s, vec3(h1.x, h1.y, h0.z)).r, texture(s, vec3(h0.x, h1.y, h0.z)).r, g0.x);
        float lo0 = mix(b, a, g0.y);
        a = mix(texture(s, vec3(h1.x, h0.y, h1.z)).r, texture(s, vec3(h0.x, h0.y, h1.z)).r, g0.x);
        b = mix(texture(s, vec3(h1.x, h1.y, h1.z)).r, texture(s, vec3(h0.x, h1.y, h1.z)).r, g0.x);
        v = mix(mix(b, a, g0.y), lo0, g0.z);
    } else {
        v = texture(s, (x + 0.5) / g.xyz).r;
    }
    float o = distance(q, c);
    return o > 0.0 ? (v > 0.0 ? sqrt(o * o + v * v) : o) : v;
}
float sdfSminR(float a, float b, float k) {
    if (k <= 0.0) return min(a, b);
    float h = max(k - abs(a - b), 0.0) / k;
    return min(a, b) - h * h * k * 0.25;
}
float sdfSmaxR(float a, float b, float k) { return -sdfSminR(-a, -b, k); }
float sdfSminC(float a, float b, float k) {
    if (k <= 0.0) return min(a, b);
    return min(min(a, b), (a + b - k) * sqrt(0.5));
}
float sdfSmaxC(float a, float b, float k) { return -sdfSminC(-a, -b, k); }
float sdfSminS(float a, float b, float k, float steps) {
    if (k <= 0.0 || steps < 1.0) return min(a, b);
    float s = k / floor(steps), u = b - k, w = u - a + s;
    float saw = w - 2.0 * s * floor(w / (2.0 * s));
    return min(min(a, b), 0.5 * (u + a + abs(saw - s)));
}
float sdfSmaxS(float a, float b, float k, float steps) { return -sdfSminS(-a, -b, k, steps); }
float sdfBox(vec3 q, vec3 hs, float r) {
    r = clamp(r, 0.0, min(hs.x, min(hs.y, hs.z)));
    vec3 a = abs(q) - (hs - r);
    return length(max(a, 0.0)) + min(max(a.x, max(a.y, a.z)), 0.0) - r;
}
float sdfCapped(float u, float w, float r) {
    float uu = u + r, ww = w + r;
    return min(max(uu, ww), 0.0) + length(vec2(max(uu, 0.0), max(ww, 0.0))) - r;
}
float sdfSeg2(vec2 p, vec2 a, vec2 b) {
    vec2 e = b - a, w = p - a;
    float ee = dot(e, e);
    float t = ee > 0.0 ? clamp(dot(w, e) / ee, 0.0, 1.0) : 0.0;
    vec2 d = w - e * t;
    return dot(d, d);
}
bool sdfCrosses(vec2 p, vec2 a, vec2 b) {
    if ((a.y > p.y) == (b.y > p.y)) return false;
    return a.x + (p.y - a.y) * (b.x - a.x) / (b.y - a.y) > p.x;
}
// A cone's outline in (r, z): (0,-h) (r0,-h) (r1,h) (0,h), the axis no surface.
float sdfCone(vec2 p, float r0, float r1, float h) {
    p.x = max(p.x, 1.0e-12);
    vec2 a = vec2(0.0, -h), b = vec2(r0, -h), c = vec2(r1, h), e = vec2(0.0, h);
    bool inside = false;
    if (sdfCrosses(p, e, a)) inside = !inside;
    if (sdfCrosses(p, a, b)) inside = !inside;
    if (sdfCrosses(p, b, c)) inside = !inside;
    if (sdfCrosses(p, c, e)) inside = !inside;
    float best = min(sdfSeg2(p, a, b), min(sdfSeg2(p, b, c), sdfSeg2(p, c, e)));
    float d = sqrt(best);
    return inside ? -d : d;
}
vec2 sdfLoopPoint(int base, int i) {
    vec4 v = P(base + i / 2);
    return (i % 2) == 0 ? v.xy : v.zw;
}
// Closed outlines (even-odd) from slot h: (loops, points), the outlines' box, then each loop's count and its points two
// a slot. Outside the box: the distance to the box (never more than the true one, so the march stays safe).
float sdfLoops(vec2 p, int h, bool skipAxis) {
    if (skipAxis) p.x = max(p.x, 1.0e-12);
    vec4 bb = P(h + 1);
    vec2 o = max(max(bb.xy - p, p - bb.zw), vec2(0.0));
    float outside = length(o);
    if (outside > 0.0) return outside;
    int loops = int(P(h).x);
    int s = h + 2;
    float best = 3.0e38;
    bool inside = false;
    for (int l = 0; l < loops; ++l) {
        int n = int(P(s).x);
        int base = s + 1;
        vec2 a = sdfLoopPoint(base, n - 1);
        for (int i = 0; i < n; ++i) {
            vec2 b = sdfLoopPoint(base, i);
            if (sdfCrosses(p, a, b)) inside = !inside;
            if (!(skipAxis && abs(a.x) < 1.0e-12 && abs(b.x) < 1.0e-12)) best = min(best, sdfSeg2(p, a, b));
            a = b;
        }
        s = base + (n + 1) / 2;
    }
    if (best >= 1.0e38) return SDF_FAR;
    float d = sqrt(best);
    return inside ? -d : d;
}
float sdfFade(float t) { return t * t * t * (t * (t * 6.0 - 15.0) + 10.0); }
uint sdfHash(int x, int y, int z) {
    uint h = uint(x) * 0x8da6b343u ^ uint(y) * 0xd8163841u ^ uint(z) * 0xcb1ab31fu;
    h ^= h >> 13;
    h *= 0x5bd1e995u;
    h ^= h >> 15;
    return h;
}
const vec3 sdfGrad[12] = vec3[12](vec3(1, 1, 0), vec3(-1, 1, 0), vec3(1, -1, 0), vec3(-1, -1, 0), vec3(1, 0, 1), vec3(-1, 0, 1),
                                  vec3(1, 0, -1), vec3(-1, 0, -1), vec3(0, 1, 1), vec3(0, -1, 1), vec3(0, 1, -1), vec3(0, -1, -1));
float sdfCorner(int x, int y, int z, vec3 f) { return dot(sdfGrad[int(sdfHash(x, y, z) % 12u)], f); }
float sdfNoise(vec3 p) {
    ivec3 c = ivec3(floor(p));
    vec3 f = p - vec3(c);
    float u = sdfFade(f.x), v = sdfFade(f.y), w = sdfFade(f.z);
    float x00 = mix(sdfCorner(c.x, c.y, c.z, f), sdfCorner(c.x + 1, c.y, c.z, f - vec3(1, 0, 0)), u);
    float x10 = mix(sdfCorner(c.x, c.y + 1, c.z, f - vec3(0, 1, 0)), sdfCorner(c.x + 1, c.y + 1, c.z, f - vec3(1, 1, 0)), u);
    float x01 = mix(sdfCorner(c.x, c.y, c.z + 1, f - vec3(0, 0, 1)), sdfCorner(c.x + 1, c.y, c.z + 1, f - vec3(1, 0, 1)), u);
    float x11 = mix(sdfCorner(c.x, c.y + 1, c.z + 1, f - vec3(0, 1, 1)), sdfCorner(c.x + 1, c.y + 1, c.z + 1, f - vec3(1, 1, 1)), u);
    return mix(mix(x00, x10, v), mix(x01, x11, v), w);
}
)";

struct Gen {
    std::ostringstream funcs;
    std::vector<float> P;
    std::vector<std::shared_ptr<const ScalarGrid>> fields;
    int count = 0;
    int outline = 0;
    double radius = 1;     // the tree's size, for how far the twist and bend may carry a point
    double step = 1;
    std::string why;

    int slot(double a, double b = 0, double c = 0, double d = 0)
    {
        const int i = int(P.size() / 4);
        P.insert(P.end(), {float(a), float(b), float(c), float(d)});
        return i;
    }
    static const char* axis(int a) { return a == 1 ? "y" : a == 2 ? "z" : "x"; }

    // Outlines from slot: (loops, points), box, then each loop.
    int loops(const std::vector<std::vector<ON_2dPoint>>& ls)
    {
        int n = 0, pts = 0;
        ON_BoundingBox box;
        for (const auto& l : ls)
            if (l.size() >= 3) {
                ++n, pts += int(l.size());
                for (const auto& p : l) box.Set(ON_3dPoint(p.x, p.y, 0), box.IsValid());
            }
        outline += pts;
        const int h = slot(n, pts);
        if (box.IsValid()) slot(box.m_min.x, box.m_min.y, box.m_max.x, box.m_max.y);
        else slot(0, 0, -1, -1);  // empty: everything is outside (then no loops)
        for (const auto& l : ls) {
            if (l.size() < 3) continue;
            slot(double(l.size()));
            for (size_t i = 0; i < l.size(); i += 2) {
                const ON_2dPoint& a = l[i];
                const ON_2dPoint& b = i + 1 < l.size() ? l[i + 1] : l[i];
                slot(a.x, a.y, b.x, b.y);
            }
        }
        return h;
    }

    // The code combining `dk` (a child's distance) into d by the child's operation and seam.
    static std::string combine(const SdfNode& k, int base)
    {
        std::ostringstream c;
        const std::string pr = "P(" + std::to_string(base + 3) + ")";
        auto seam = [&](bool max, const std::string& a, const std::string& b) {
            const char* mm = max ? "Smax" : "Smin";
            switch (k.blendStyle) {
            case SdfBlendStyle::Chamfer: return std::string("sdf") + mm + "C(" + a + ", " + b + ", kk)";
            case SdfBlendStyle::Stairs: return std::string("sdf") + mm + "S(" + a + ", " + b + ", kk, c.w)";
            default: return std::string("sdf") + mm + "R(" + a + ", " + b + ", kk)";
            }
        };
        c << "{ vec4 c = " << pr << "; float kk = max(c.y, 0.0); ";
        switch (k.op) {
        case SdfOp::Union: c << "d = " << seam(false, "d", "dk") << ";"; break;
        case SdfOp::Subtract: c << "d = " << seam(true, "d", "-dk") << ";"; break;
        case SdfOp::Intersect: c << "d = " << seam(true, "d", "dk") << ";"; break;
        case SdfOp::Push:
            c << "float t = sdfSmaxR(-dk, 0.0, kk); if (c.z > 0.0) t = sdfSminR(t, c.z, kk); d = d + max(t, 0.0);";
            break;
        case SdfOp::Emboss: c << "d = sdfSminR(d, max(dk, d - max(c.z, 0.0)), kk);"; break;
        case SdfOp::Deboss: c << "d = sdfSmaxR(d, -max(dk, -d - max(c.z, 0.0)), kk);"; break;
        }
        c << " }";
        return c.str();
    }

    // The node's function (its children's first); its name and its first slot.
    std::pair<std::string, int> node(const SdfNode& n)
    {
        std::vector<std::pair<std::pair<std::string, int>, const SdfNode*>> kids;
        if (n.isGroup())
            for (const SdfNode& k : n.children)
                if (!k.hidden) kids.push_back({node(k), &k});
        if (!why.empty()) return {};
        const ON_Xform inv = n.xform.Inverse();
        const int b = slot(inv.m_xform[0][0], inv.m_xform[0][1], inv.m_xform[0][2], inv.m_xform[0][3]);
        slot(inv.m_xform[1][0], inv.m_xform[1][1], inv.m_xform[1][2], inv.m_xform[1][3]);
        slot(inv.m_xform[2][0], inv.m_xform[2][1], inv.m_xform[2][2], inv.m_xform[2][3]);
        slot(xformScale(n.xform), n.blend, n.depth, n.steps);
        slot(n.size.x, n.size.y, n.size.z, n.rounding);
        const std::string name = "sdfN" + std::to_string(count++);
        std::ostringstream f;
        f << "float " << name << "(vec3 pp) {\n";
        f << "    vec4 r0 = P(" << b << "), r1 = P(" << b + 1 << "), r2 = P(" << b + 2 << ");\n";
        f << "    vec3 q = vec3(dot(r0.xyz, pp) + r0.w, dot(r1.xyz, pp) + r1.w, dot(r2.xyz, pp) + r2.w);\n";
        f << "    float f = 1.0;\n";
        // Domain modifiers in order, then (after the shape) the distance ones, as evalC.
        std::vector<std::pair<const SdfModifier*, int>> distanceMods;
        for (const SdfModifier& m : n.mods) {
            const int s = slot(m.a, m.b, m.count, m.axis);
            const std::string M = "P(" + std::to_string(s) + ")";
            const char* ax = axis(std::clamp(m.axis, 0, 2));
            switch (m.kind) {
            case SdfModKind::Twist:
                f << "    { float a = -" << M << ".x * " << kDeg << " * q.z; float cs = cos(a), sn = sin(a); "
                     "q = vec3(cs * q.x - sn * q.y, sn * q.x + cs * q.y, q.z); }\n";
                step = std::min(step, 1.0 / std::sqrt(1.0 + std::pow(m.a * kDeg * radius, 2)));
                break;
            case SdfModKind::Bend:
                f << "    { float a = " << M << ".x * " << kDeg << " * q.x; float cs = cos(a), sn = sin(a); "
                     "q = vec3(cs * q.x - sn * q.z, q.y, sn * q.x + cs * q.z); }\n";
                step = std::min(step, 1.0 / std::sqrt(1.0 + std::pow(m.a * kDeg * radius, 2)));
                break;
            case SdfModKind::Taper:
                f << "    { float s = max(1.0 + " << M << ".x * q.z, 0.05); q.xy /= s; f *= min(s, 1.0); }\n";
                step = std::min(step, 1.0 / (1.0 + std::abs(m.a) * radius));
                break;
            case SdfModKind::Repeat:
                f << "    { vec4 m = " << M << "; if (abs(m.x) > 1.0e-12 && m.z > 1.5) { float k = clamp(sdfRound(q." << ax
                  << " / m.x), 0.0, m.z - 1.0); q." << ax << " -= m.x * k; } }\n";
                break;
            case SdfModKind::RadialRepeat:
                f << "    { float cnt = " << M << ".z; if (cnt > 1.5) { float sector = 6.283185307179586 / cnt; "
                     "float k = sdfRound(atan(q.y, q.x) / sector); float a = -k * sector; float cs = cos(a), sn = sin(a); "
                     "q = vec3(cs * q.x - sn * q.y, sn * q.x + cs * q.y, q.z); } }\n";
                break;
            case SdfModKind::Mirror:
                f << "    q." << ax << " = abs(q." << ax << ");\n";
                break;
            default:
                distanceMods.push_back({&m, s});
                break;
            }
        }
        f << "    float d = SDF_FAR;\n";
        const std::string S = "P(" + std::to_string(b + 4) + ")";
        if (n.isGroup()) {
            bool first = true;
            for (const auto& [kid, k] : kids) {
                if (first) f << "    d = " << kid.first << "(q);\n";
                else f << "    { float dk = " << kid.first << "(q); " << combine(*k, kid.second) << " }\n";
                first = false;
            }
        } else {
            switch (n.shape) {
            case SdfShape::Sphere: f << "    d = length(q) - abs(" << S << ".x);\n"; break;
            case SdfShape::Box: f << "    { vec4 s = " << S << "; d = sdfBox(q, abs(s.xyz) * 0.5, s.w); }\n"; break;
            case SdfShape::Cylinder:
                f << "    { vec4 s = " << S << "; float r = abs(s.x), h = abs(s.z) * 0.5; float ro = clamp(s.w, 0.0, min(r, h)); "
                     "d = sdfCapped(length(q.xy) - r, abs(q.z) - h, ro); }\n";
                break;
            case SdfShape::Capsule:
                f << "    { vec4 s = " << S << "; float r = abs(s.x), hf = max(abs(s.z) * 0.5 - r, 0.0); "
                     "d = length(vec3(q.xy, q.z - clamp(q.z, -hf, hf))) - r; }\n";
                break;
            case SdfShape::Cone:
                f << "    { vec4 s = " << S << "; d = sdfCone(vec2(length(q.xy), q.z), abs(s.x), abs(s.y), abs(s.z) * 0.5); }\n";
                break;
            case SdfShape::Torus:
                f << "    { vec4 s = " << S << "; d = length(vec2(length(q.xy) - abs(s.x), q.z)) - abs(s.y); }\n";
                break;
            case SdfShape::Plane: f << "    d = q.z;\n"; break;
            case SdfShape::Extrude: {
                const int h = loops(n.loops);
                f << "    { vec4 s = " << S << "; float h = abs(s.z) * 0.5; float ro = clamp(s.w, 0.0, h); "
                     "float d2 = sdfLoops(q.xy, " << h << ", false); d = d2 >= SDF_FAR ? SDF_FAR : sdfCapped(d2, abs(q.z - h) - h, ro); }\n";
                break;
            }
            case SdfShape::Revolve: {
                const int h = loops(n.loops);
                f << "    d = sdfLoops(vec2(length(q.xy), q.z), " << h << ", true);\n";
                break;
            }
            case SdfShape::Field: {
                if (!n.field || n.field->count() == 0) break;
                if (int(fields.size()) >= kSdfGlslFields) {
                    why = "more than " + std::to_string(kSdfGlslFields) + " sampled parts";
                    return {};
                }
                const int i = int(fields.size());
                fields.push_back(n.field);
                const ScalarGrid& g = *n.field;
                const ON_3dPoint lo = g.origin, hi = g.node(g.nx - 1, g.ny - 1, g.nz - 1);
                const int fs = slot(lo.x, lo.y, lo.z);
                slot(hi.x, hi.y, hi.z);
                slot(double(g.nx), double(g.ny), double(g.nz), g.h);
                f << "    d = sdfFieldValue(sdfField" << i << ", q, P(" << fs << ").xyz, P(" << fs + 1 << ").xyz, P(" << fs + 2
                  << "));\n";
                break;
            }
            case SdfShape::Group: break;
            }
        }
        f << "    if (d >= SDF_FAR) return SDF_FAR;\n";
        for (const auto& [m, s] : distanceMods) {
            const std::string M = "P(" + std::to_string(s) + ")";
            switch (m->kind) {
            case SdfModKind::Round: f << "    d -= " << M << ".x;\n"; break;
            case SdfModKind::Shell: f << "    d = abs(d) - abs(" << M << ".x) * 0.5;\n"; break;
            case SdfModKind::Noise:
                f << "    { vec4 m = " << M << "; float bb = abs(m.y) > 1.0e-9 ? abs(m.y) : 1.0; d += m.x * sdfNoise(q / bb); }\n";
                step = std::min(step, 1.0 / (1.0 + 2.0 * std::abs(m->a) / (std::abs(m->b) > 1e-9 ? std::abs(m->b) : 1.0)));
                break;
            default: break;
            }
        }
        f << "    return d * f * P(" << b + 3 << ").x;\n}\n";
        for (const auto& [kid, k] : kids)
            if (k->op == SdfOp::Push || k->op == SdfOp::Emboss || k->op == SdfOp::Deboss) step = std::min(step, 0.6);
        funcs << f.str();
        return {name, b};
    }
};

}  // namespace

std::optional<SdfGlsl> sdfGlsl(const SdfTree& t, std::string* why)
{
    auto fail = [&](const std::string& w) -> std::optional<SdfGlsl> {
        if (why) *why = w;
        return std::nullopt;
    };
    if (t.root.hidden || sdfPartCount(t) == 0) return fail("no visible part");
    if (const int parts = sdfPartCount(t); parts > kMaxMarchedParts)
        return fail(std::to_string(parts) + " parts (more than " + std::to_string(kMaxMarchedParts) + ")");
    Gen g;
    const ON_BoundingBox box = sdfBounds(t);
    if (box.IsValid()) g.radius = 0.5 * box.Diagonal().Length();
    const auto [root, base] = g.node(t.root);
    if (!g.why.empty()) return fail(g.why);
    if (g.outline > kMaxOutlinePoints) return fail("outlines of " + std::to_string(g.outline) + " points (more than " +
                                                    std::to_string(kMaxOutlinePoints) + ")");
    SdfGlsl out;
    std::ostringstream c;
    c << kHelpers;
    c << g.funcs.str();
    c << "float sdfMap(vec3 p) { return " << root << "(p); }\n";
    out.code = c.str();
    out.params = std::move(g.P);
    out.fields = std::move(g.fields);
    out.stepScale = std::clamp(g.step, 0.15, 1.0);
    out.outlinePoints = g.outline;
    return out;
}

bool& sdfGpuDisplay()
{
    static bool on = [] {
        const char* e = std::getenv("DNURBS_SDF_GPU");
        return !(e && std::string(e) == "0");
    }();
    return on;
}

bool& sdfGpuWorks()
{
    static bool works = true;
    return works;
}

long& sdfGpuDrawn()
{
    static long n = 0;
    return n;
}

std::shared_ptr<const SdfGpu> cachedSdfGpu(const std::shared_ptr<const ON_Geometry>& g)
{
    if (!g || !ON_Mesh::Cast(g.get())) return nullptr;
    static std::mutex m;
    static std::map<const ON_Geometry*, std::pair<std::weak_ptr<const ON_Geometry>, std::shared_ptr<const SdfGpu>>> cache;
    std::lock_guard<std::mutex> lock(m);
    auto it = cache.find(g.get());
    if (it != cache.end() && !it->second.first.expired() && it->second.first.lock() == g) return it->second.second;
    for (auto e = cache.begin(); e != cache.end();) e = e->second.first.expired() ? cache.erase(e) : std::next(e);
    std::shared_ptr<SdfGpu> made;
    if (const auto o = sdfOf(*g)) {
        ON_BoundingBox box = sdfBounds(o->tree);
        if (box.IsValid()) {
            if (auto code = sdfGlsl(o->tree)) {
                made = std::make_shared<SdfGpu>();
                made->glsl = std::move(*code);
                made->toWorld = o->toWorld;
                const double grow = std::max(0.02 * box.Diagonal().Length(), 1e-6);
                box.m_min -= ON_3dVector(grow, grow, grow);
                box.m_max += ON_3dVector(grow, grow, grow);
                made->box = box;
            }
        }
    }
    cache[g.get()] = {g, made};
    return made;
}

std::string sdfDisplayOf(const ON_Geometry& g)
{
    const auto o = sdfOf(g);
    if (!o) return {};
    if (!sdfGpuDisplay()) return "mesh (GPU display turned off: DNURBS_SDF_GPU=0)";
    if (!sdfGpuWorks()) return "mesh (the ray-marching program could not be made on this graphics card)";
    std::string why;
    if (!sdfBounds(o->tree).IsValid()) return "mesh (no bounded shape)";
    if (!sdfGlsl(o->tree, &why)) return "mesh (" + why + ")";
    return "gpu ray-marched";
}

}  // namespace dn

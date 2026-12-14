// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74C9: footbridges (Bridge.h). The deck and the side girders are swept along the path (one smooth face along it,
// so a drawing shows a girder's top as one line); trusses, slats, fins, piers and cables are prisms of planar faces;
// rings are solids of revolution. Every piece is closed. Lengths in model units inside, metres in the parameters.
#include "core/arch/Bridge.h"

#include <algorithm>
#include <array>
#include <functional>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <sstream>

#include "core/JewelNodes.h"
#include "core/Jewelry.h"
#include "core/RoundSolids.h"
#include "core/UrbanPlan.h"
#include "core/arch/ArchFit.h"
#include "core/arch/StyleMovesImpl.h"

namespace dn::arch::bridge {

namespace {

using Pt = bld::Pt;

double len2(const ON_2dVector& v) { return std::sqrt(v.x * v.x + v.y * v.y); }
ON_2dVector unit2(const ON_2dVector& v, const ON_2dVector& fallback = ON_2dVector(1, 0))
{
    const double l = len2(v);
    return l > 1e-12 ? v / l : fallback;
}
ON_2dVector left(const ON_2dVector& v) { return ON_2dVector(-v.y, v.x); }
ON_3dPoint at3(const Pt& p, double z) { return ON_3dPoint(p.x, p.y, z); }
ON_3dVector v3(const ON_2dVector& v, double z = 0) { return ON_3dVector(v.x, v.y, z); }

std::string lowerOf(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string num(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.2f", v);
    std::string s = b;
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s == "-0" ? "0" : s;
}

// ---------------------------------------------------------------- solids

// A prism: the planar polygon `poly` pushed along `e` (any direction off its plane). Closed, normals out.
std::unique_ptr<ON_Brep> prism(std::vector<ON_3dPoint> poly, const ON_3dVector& e, double tol)
{
    const size_t n = poly.size();
    if (n < 3 || e.Length() <= tol) return nullptr;
    ON_3dVector nn(0, 0, 0);
    for (size_t i = 0; i < n; ++i) {
        const ON_3dPoint& p = poly[i];
        const ON_3dPoint& q = poly[(i + 1) % n];
        nn.x += (p.y - q.y) * (p.z + q.z), nn.y += (p.z - q.z) * (p.x + q.x), nn.z += (p.x - q.x) * (p.y + q.y);
    }
    if (nn * e < 0) std::reverse(poly.begin(), poly.end());
    // A planar face's surface is the box of its loop in a frame along the loop's first edge: start at a corner whose two
    // edges run along the world's axes (a stair's tread and riser), so the caps' boxes are the solid's own.
    auto along = [](const ON_3dVector& v) {
        const double l = v.Length();
        return l > 0 ? std::max({std::fabs(v.x), std::fabs(v.y), std::fabs(v.z)}) / l : 0.0;
    };
    size_t best = 0;
    double bestScore = -1;
    for (size_t i = 0; i < n; ++i) {
        const double sc = along(poly[i] - poly[(i + n - 1) % n]) + along(poly[(i + 1) % n] - poly[i]);
        if (sc > bestScore + 1e-9) bestScore = sc, best = i;
    }
    std::rotate(poly.begin(), poly.begin() + long(best), poly.end());
    std::vector<ON_3dPoint> pts = poly;
    for (const ON_3dPoint& p : poly) pts.push_back(p + e);
    std::vector<std::vector<int>> faces;
    std::vector<int> bottom{0}, top;
    for (size_t i = 1; i < n; ++i) bottom.push_back(int(n - i));
    for (size_t i = 0; i < n; ++i) top.push_back(int(n + i));
    faces.push_back(bottom), faces.push_back(top);
    for (size_t i = 0; i < n; ++i) {
        const int j = int((i + 1) % n);
        faces.push_back({int(i), j, int(n) + j, int(n + i)});
    }
    double scale = 0;
    for (const auto& p : pts) scale = std::max({scale, std::fabs(p.x), std::fabs(p.y), std::fabs(p.z)});
    return dn::polyhedronBrep(pts, faces, std::max(tol, scale * 1e-9));
}

// A bar from a to b, `across` wide along `hint` (made square to the bar) and `other` the third way: a box.
std::unique_ptr<ON_Brep> bar(const ON_3dPoint& a, const ON_3dPoint& b, double across, double other, ON_3dVector hint, double tol)
{
    ON_3dVector u = b - a;
    if (u.Length() <= tol) return nullptr;
    ON_3dVector un = u;
    un.Unitize();
    hint = hint - (hint * un) * un;
    if (!hint.Unitize()) {
        hint.PerpendicularTo(un);
        hint.Unitize();
    }
    ON_3dVector w = ON_CrossProduct(un, hint);
    w.Unitize();
    const ON_3dVector v = hint * (across / 2), ww = w * (other / 2);
    return prism({a - v - ww, a + v - ww, a + v + ww, a - v + ww}, u, tol);
}

// An upright round post (16 sides) from z0 to z1.
std::unique_ptr<ON_Brep> post(const Pt& c, double z0, double z1, double r, double tol)
{
    std::vector<ON_3dPoint> poly;
    for (int i = 0; i < 16; ++i) {
        const double a = 2 * ON_PI * i / 16;
        poly.push_back(ON_3dPoint(c.x + r * std::cos(a), c.y + r * std::sin(a), z0));
    }
    return prism(poly, ON_3dVector(0, 0, z1 - z0), tol);
}

// A level box in plan: centre c, axis u (unit), half sides hu along u and hv across, from z0 to z1.
std::unique_ptr<ON_Brep> levelBox(const Pt& c, const ON_2dVector& u, double hu, double hv, double z0, double z1, double tol)
{
    const ON_2dVector v = left(u);
    const Pt p0 = c - u * hu - v * hv, p1 = c + u * hu - v * hv, p2 = c + u * hu + v * hv, p3 = c - u * hu + v * hv;
    return prism({at3(p0, z0), at3(p1, z0), at3(p2, z0), at3(p3, z0)}, ON_3dVector(0, 0, z1 - z0), tol);
}

// Several closed solids as one piece (each its own shell).
void append(std::unique_ptr<ON_Brep>& into, std::unique_ptr<ON_Brep> b)
{
    if (!b) return;
    if (!into) into = std::move(b);
    else into->Append(*b);
}

// ---------------------------------------------------------------- the path

struct St {
    Pt p;
    ON_2dVector t, n;  // along, left
    double s = 0, z = 0;  // plan length from the start, the deck's top
};

struct Path {
    std::vector<St> st;
    double length = 0;
    // The station at plan length s (interpolated).
    St at(double s) const
    {
        if (st.empty()) return {};
        if (s <= st.front().s) return st.front();
        if (s >= st.back().s) return st.back();
        size_t i = size_t(std::upper_bound(st.begin(), st.end(), s, [](double v, const St& x) { return v < x.s; }) - st.begin());
        const St& A = st[i - 1];
        const St& B = st[i];
        const double f = (s - A.s) / std::max(1e-12, B.s - A.s);
        St r;
        r.p = A.p + (B.p - A.p) * f, r.z = A.z + (B.z - A.z) * f, r.s = s;
        r.t = unit2(A.t * (1 - f) + B.t * f, A.t), r.n = left(r.t);
        return r;
    }
};

// Catmull-Rom through the points, `per` samples a span.
std::vector<Pt> smoothThrough(const std::vector<Pt>& p, int per)
{
    std::vector<Pt> out;
    const size_t n = p.size();
    if (n < 3) return p;
    for (size_t i = 0; i + 1 < n; ++i) {
        const Pt p0 = i == 0 ? p[0] - (p[1] - p[0]) : p[i - 1];
        const Pt p1 = p[i], p2 = p[i + 1];
        const Pt p3 = i + 2 < n ? p[i + 2] : p2 + (p2 - p1);
        for (int k = 0; k < per; ++k) {
            const double t = double(k) / per, t2 = t * t, t3 = t2 * t;
            const ON_2dVector q = ON_2dVector(p1) * 2 + (p2 - p0) * t + (ON_2dVector(p0) * 2 - ON_2dVector(p1) * 5 + ON_2dVector(p2) * 4 - ON_2dVector(p3)) * t2 +
                                  (ON_2dVector(p1) * 3 - ON_2dVector(p0) - ON_2dVector(p2) * 3 + ON_2dVector(p3)) * t3;
            out.push_back(Pt(q.x / 2, q.y / 2));
        }
    }
    out.push_back(p.back());
    return out;
}

// The deck's top along the path: the ends at foot + height, rising `rise` at mid-span (a parabola).
double deckZ(const Spec& s, double u) { return s.foot + s.height + s.rise * 4 * u * (1 - u); }
double swellAt(const Spec& s, double u) { return s.top == "arch" ? s.swell * 4 * u * (1 - u) : 0; }

Path pathOf(const Spec& s)
{
    std::vector<Pt> raw;
    const ON_2dVector U = unit2(s.b - s.a), V = left(U);
    const double chord = len2(s.b - s.a);
    if (s.path.size() >= 2) raw = s.path.size() == 2 ? s.path : smoothThrough(s.path, 24);
    else if (s.shape == "s_curve") {
        // an S between the landings, level with the chord at both ends: y = amp sin(2t) sin(t)^2 / 0.6495 (t = pi x / L)
        const int k = 160;
        for (int i = 0; i <= k; ++i) {
            const double x = chord * i / k, t = ON_PI * x / chord;
            raw.push_back(s.a + U * x + V * (s.amplitude * std::sin(2 * t) * std::sin(t) * std::sin(t) / 0.649519));
        }
    } else raw = {s.a, s.b};
    // resample by plan length
    std::vector<double> cum{0};
    for (size_t i = 1; i < raw.size(); ++i) cum.push_back(cum.back() + len2(raw[i] - raw[i - 1]));
    Path P;
    P.length = cum.back();
    const int N = std::clamp(int(std::ceil(P.length / (1.0 * s.m))), 16, 120);
    size_t j = 1;
    for (int i = 0; i <= N; ++i) {
        const double sv = P.length * i / N;
        while (j + 1 < raw.size() && cum[j] < sv) ++j;
        const double f = std::clamp((sv - cum[j - 1]) / std::max(1e-12, cum[j] - cum[j - 1]), 0.0, 1.0);
        St x;
        x.p = raw[j - 1] + (raw[j] - raw[j - 1]) * f, x.s = sv;
        x.z = deckZ(s, sv / P.length);
        P.st.push_back(x);
    }
    for (size_t i = 0; i < P.st.size(); ++i) {
        const Pt a = P.st[i == 0 ? 0 : i - 1].p, b = P.st[std::min(P.st.size() - 1, i + 1)].p;
        P.st[i].t = unit2(b - a, U), P.st[i].n = left(P.st[i].t);
    }
    return P;
}

// A solid swept along the path: at each station the section between lateral d0..d1 and heights z0..z1 (functions of
// the station). One smooth face along it, planar ends.
std::unique_ptr<ON_Brep> sweep(const Path& P, double sFrom, double sTo, const std::function<void(const St&, double& d0, double& d1, double& z0, double& z1)>& sec,
                               double tol)
{
    std::vector<std::vector<ON_3dPoint>> rows;
    std::vector<double> ss{sFrom};
    for (const St& x : P.st)
        if (x.s > sFrom + 1e-9 && x.s < sTo - 1e-9) ss.push_back(x.s);
    ss.push_back(sTo);
    for (double sv : ss) {
        const St x = P.at(sv);
        double d0 = 0, d1 = 0, z0 = 0, z1 = 0;
        sec(x, d0, d1, z0, z1);
        rows.push_back({at3(x.p + x.n * d0, z0), at3(x.p + x.n * d1, z0), at3(x.p + x.n * d1, z1), at3(x.p + x.n * d0, z1)});
    }
    if (rows.size() < 2) return nullptr;
    if (rows.size() == 2) {  // a straight piece: a box
        const auto& r = rows;
        return prism({r[0][0], r[0][1], r[0][2], r[0][3]}, r[1][0] - r[0][0], tol);
    }
    return dn::jewelnodes::loftRows(rows, false, false, tol);
}

// ---------------------------------------------------------------- colours

struct Palette {
    std::string deck, parapet, web, support, landing;
};
Palette paletteOf(const std::string& material)
{
    if (material == "white") return {"#d8d5ce", "#f3f2ee", "#ecebe6", "#e6e4de", "#cfccc4"};
    if (material == "timber") return {"#a3896a", "#c49a6c", "#b08559", "#a19d96", "#b9b4aa"};
    if (material == "weathering") return {"#6e6a64", "#8b4a2b", "#7a3f24", "#8b4a2b", "#9b978f"};
    if (material == "concrete") return {"#a9a6a0", "#c3c0b9", "#b5b2ab", "#bdbab3", "#b5b2ab"};
    if (material == "green") return {"#c6c3ba", "#b9d0ab", "#a9c49b", "#c2bfb7", "#c6c3ba"};
    return {};
}
std::string withColour(const std::string& kind, const std::string& hex) { return hex.empty() ? kind : kind + hex; }

bool hexOf(const std::string& h, double rgb[3])
{
    unsigned v = 0;
    if (h.size() != 7 || h[0] != '#' || std::sscanf(h.c_str() + 1, "%6x", &v) != 1) return false;
    rgb[0] = (v >> 16) & 255, rgb[1] = (v >> 8) & 255, rgb[2] = v & 255;
    return true;
}
std::string hexAt(const std::vector<std::string>& cs, double u)
{
    if (cs.empty()) return {};
    if (cs.size() == 1) return cs[0];
    const double f = std::clamp(u, 0.0, 1.0) * double(cs.size() - 1);
    const size_t i = std::min(cs.size() - 2, size_t(f));
    double a[3], b[3];
    if (!hexOf(cs[i], a) || !hexOf(cs[i + 1], b)) return cs[i];
    const double t = f - double(i);
    char out[8];
    std::snprintf(out, sizeof out, "#%02x%02x%02x", int(std::lround(a[0] + (b[0] - a[0]) * t)), int(std::lround(a[1] + (b[1] - a[1]) * t)), int(std::lround(a[2] + (b[2] - a[2]) * t)));
    return out;
}

// ---------------------------------------------------------------- the parts

struct Ctx {
    const Spec& s;
    Made& out;
    Palette pal;
    double zg = 0;  // the ground under the span
    void add(bld::Part part, const std::string& kind, std::unique_ptr<ON_Brep> b)
    {
        if (b && b->m_F.Count() > 0) out.pieces.push_back({part, kind, std::move(b)});
    }
};

// The water, the banks and what lies under the span (in the chord's frame from a to b, `reach` across each side).
void ground(Ctx& c, double reach)
{
    const Spec& s = c.s;
    const double m = s.m;
    const ON_2dVector U = unit2(s.b - s.a);
    const double chord = len2(s.b - s.a);
    const Pt mid = s.a + U * (chord / 2);
    const double bank = std::max(12 * m, 0.3 * chord);
    if (s.over == "road") {
        const double road = std::min(0.5 * chord, 14 * m);
        c.add(bld::Part::Site, "site_road#55575b", levelBox(mid, U, road / 2, reach, s.foot - 0.1 * m, s.foot, s.tol));
        // a centre line
        c.add(bld::Part::Site, "site_road line#e8e4d8", levelBox(mid, U, 0.08 * m, reach, s.foot, s.foot + 0.01 * m, s.tol));
        return;
    }
    if ((s.over != "river" && s.over != "valley") || s.depth <= 0 || !s.water) return;
    const double top = s.foot - (s.height < 0.3 * m ? 0.03 * m : 0);
    const std::string earth = s.over == "valley" ? "site_bank#b3ab97" : "site_bank#a9b38f";
    c.add(bld::Part::Site, earth, levelBox(s.a - U * (bank / 2), U, bank / 2, reach, c.zg - 0.6 * m, top, s.tol));
    c.add(bld::Part::Site, earth, levelBox(s.b + U * (bank / 2), U, bank / 2, reach, c.zg - 0.6 * m, top, s.tol));
    if (s.over == "river") c.add(bld::Part::Site, "site_water", levelBox(mid, U, chord / 2, reach, c.zg, c.zg + 0.45 * s.depth, s.tol));
    else c.add(bld::Part::Site, "site_bank#9f977f", levelBox(mid, U, chord / 2, reach, c.zg - 0.6 * m, c.zg, s.tol));
}

// The landings at the two ends (`ends` the deck's end stations, outward directions, their deck tops) and what carries
// them down to the ground: a block under them, a stair or a ramp.
void landings(Ctx& c, const std::array<Pt, 2>& ends, const std::array<ON_2dVector, 2>& outward, const std::array<double, 2>& tops, double halfWidth)
{
    const Spec& s = c.s;
    const double m = s.m, t = s.thickness;
    const double lp = std::max(2.5 * m, 0.6 * s.width);
    for (int e = 0; e < 2; ++e) {
        const ON_2dVector o = outward[size_t(e)], n = left(o);
        const Pt E = ends[size_t(e)];
        const double zt = tops[size_t(e)];
        c.add(bld::Part::Slab, withColour("bridge landing", c.pal.landing), levelBox(E + o * (lp / 2), o, lp / 2, halfWidth, zt - t, zt, s.tol));
        // the abutment: under the landing down to the ground (the river's bed, a valley's floor), its face 15 cm proud
        const double low = s.depth > 0 ? c.zg - 0.3 * m : s.foot - 0.6 * m;
        if (zt - t > low + 0.05 * m) {
            const double from = -0.15 * m, to = s.height > 0.3 * m ? lp : std::min(lp, 1.6 * m);
            c.add(bld::Part::Wall, withColour("bridge abutment", c.pal.support),
                  levelBox(E + o * ((from + to) / 2), o, (to - from) / 2, halfWidth + 0.25 * m, low, zt - t, s.tol));
        }
        const double H = zt - s.foot;
        if (H < 0.3 * m || s.landing == "level") continue;
        const Pt F = E + o * lp;  // the landing's far edge
        const double W = s.width;
        auto inPlane = [&](double x, double z) { return at3(F + o * x - n * (W / 2), s.foot + z); };
        if (s.landing == "ramp") {
            const double Lr = H * 12;  // 1:12
            c.add(bld::Part::Slab, withColour("bridge ramp", c.pal.landing), prism({inPlane(0, H), inPlane(Lr, 0), inPlane(0, 0)}, v3(n * W), s.tol));
            continue;
        }
        const int k = std::max(2, int(std::ceil(H / (0.16 * m))));
        // tread i at H - i r from i g to (i + 1) g, its riser down at (i + 1) g; the soffit parallel to the pitch, `waist`
        // under the inner corners, meeting the ground short of the foot
        const double r = H / k, g = 0.3 * m, waist = std::min(0.2 * m, 0.5 * H);
        std::vector<ON_3dPoint> poly;
        for (int i = 0; i < k; ++i) poly.push_back(inPlane(i * g, H - i * r)), poly.push_back(inPlane((i + 1) * g, H - i * r));
        poly.push_back(inPlane(k * g, 0));
        poly.push_back(inPlane(std::max(0.0, (H - waist) * g / r), 0));
        poly.push_back(inPlane(0, H - waist));
        c.add(bld::Part::Stair, withColour("bridge stair", c.pal.landing), prism(poly, v3(n * W), s.tol));
    }
}

// The supports between the ends of a path's deck.
void supports(Ctx& c, const Path& P, double halfOut)
{
    const Spec& s = c.s;
    const double m = s.m, L = P.length;
    if (s.support == "abutments" || s.support == "none") return;
    if (s.support == "cable") {
        const int pylons = s.count > 0 ? std::min(2, s.count) : (L > 50 * m ? 2 : 1);
        const double Hm = std::clamp(0.32 * L / pylons, 8 * m, 40 * m);
        std::unique_ptr<ON_Brep> cables;
        for (int k = 0; k < pylons; ++k) {
            const St E = k == 0 ? P.st.front() : P.st.back();
            const ON_2dVector o = k == 0 ? -E.t : E.t;
            const double zt = E.z;
            const ON_3dPoint apex = at3(E.p + o * (0.08 * Hm), zt + Hm);
            const double off = halfOut + 0.6 * m;
            std::unique_ptr<ON_Brep> pylon;
            for (double sg : {-1.0, 1.0}) append(pylon, bar(at3(E.p + E.n * (sg * off), s.foot - 0.5 * m), apex + v3(E.n * (sg * 0.25 * m)), 0.55 * m, 0.55 * m, v3(E.n), s.tol));
            append(pylon, bar(apex - ON_3dVector(0, 0, 1.2 * m) - v3(E.n * (off * 0.25)), apex - ON_3dVector(0, 0, 1.2 * m) + v3(E.n * (off * 0.25)), 0.4 * m, 0.4 * m,
                              ON_3dVector(0, 0, 1), s.tol));  // a tie under the head
            c.add(bld::Part::Wall, withColour("bridge support pylon", c.pal.support), std::move(pylon));
            ++c.out.supports;
            // cables to both girders' outer top edges over its share of the span, two back stays
            const int nc = std::clamp(int(std::lround(L / pylons / (6 * m))), 3, 10);
            for (int j = 1; j <= nc; ++j) {
                const double frac = 0.15 + 0.8 * j / nc;  // of its share
                const double sv = k == 0 ? frac * L / pylons : L - frac * L / pylons;
                const St x = P.at(sv);
                const double u = sv / L, zt2 = x.z + s.parapet + swellAt(s, u);
                for (double sg : {-1.0, 1.0}) append(cables, bar(apex, at3(x.p + x.n * (sg * halfOut), zt2), 0.07 * m, 0.07 * m, ON_3dVector(0, 0, 1), s.tol));
            }
            for (double sg : {-1.0, 1.0})
                append(cables, bar(apex, at3(E.p + o * (0.6 * Hm) + E.n * (sg * off), s.foot), 0.08 * m, 0.08 * m, ON_3dVector(0, 0, 1), s.tol));
        }
        c.add(bld::Part::Frame, withColour("bridge cable", c.pal.web.empty() ? std::string("#d9d9d6") : c.pal.web), std::move(cables));
        return;
    }
    const bool raked = s.support == "raked_piers";
    const int n = s.count > 0 ? s.count : raked ? (L <= 50 * m ? 1 : 2) : std::max(1, int(std::ceil(L / (s.spacing))) - 1);
    for (int k = 1; k <= n; ++k) {
        const double sv = L * k / (n + 1);
        const St x = P.at(sv);
        const double soffit = x.z - s.thickness;
        std::unique_ptr<ON_Brep> b;
        if (!raked) {
            const double th = std::clamp(0.06 * (soffit - c.zg), 0.5 * m, 1.2 * m);
            const Pt q0 = x.p - x.t * (th / 2), q1 = x.p + x.t * (th / 2);
            const double hw = 0.3 * s.width;
            std::vector<ON_3dPoint> poly{at3(q0 - x.n * hw, c.zg - 0.3 * m), at3(q1 - x.n * hw, c.zg - 0.3 * m), at3(q1 + x.n * hw, c.zg - 0.3 * m), at3(q0 + x.n * hw, c.zg - 0.3 * m)};
            b = prism(poly, ON_3dVector(0, 0, soffit + 0.05 * m - (c.zg - 0.3 * m)), s.tol);
        } else {
            const double h = soffit - c.zg;
            const double spread = std::min(h * std::tan(s.tilt * ON_PI / 180), 0.45 * L / (n + 1));
            const double th = std::clamp(0.05 * h, 0.3 * m, 0.8 * m);
            for (double sg : {-1.0, 1.0}) {
                const St y = P.at(sv + sg * spread);
                append(b, bar(at3(x.p, c.zg), at3(y.p, y.z - 0.6 * s.thickness), 0.5 * s.width, th, v3(x.n), s.tol));
            }
            append(b, levelBox(x.p, x.t, std::max(0.8 * m, 1.2 * th), 0.3 * s.width + 0.2 * m, c.zg - 0.6 * m, c.zg + 0.05 * m, s.tol));  // the footing
        }
        c.add(bld::Part::Wall, withColour(raked ? "bridge support raked" : "bridge support pier", c.pal.support), std::move(b));
        ++c.out.supports;
    }
}

// The deck, the side girders (their web solid, a truss or slats), the fins and the light line along a path.
void alongPath(Ctx& c, const Path& P)
{
    const Spec& s = c.s;
    const double m = s.m, L = P.length, W = s.width, t = s.thickness, tol = s.tol;
    c.add(bld::Part::Slab, withColour("bridge deck", c.pal.deck),
          sweep(P, 0, L, [&](const St& x, double& d0, double& d1, double& z0, double& z1) { d0 = -W / 2, d1 = W / 2, z0 = x.z - t, z1 = x.z; }, tol));
    auto topAt = [&](const St& x) { return x.z + s.parapet + swellAt(s, x.s / L); };
    const double ch = s.web == "truss" ? std::clamp(0.12 * s.parapet, 0.15 * m, 0.3 * m) : 0.12 * m;
    for (double sg : {-1.0, 1.0}) {
        auto lat = [&](double& d0, double& d1) {
            d0 = sg * W / 2, d1 = sg * (W / 2 + s.wall);
            if (d0 > d1) std::swap(d0, d1);
        };
        if (s.web == "solid") {
            c.add(bld::Part::Wall, withColour("bridge parapet", c.pal.parapet), sweep(P, 0, L, [&](const St& x, double& d0, double& d1, double& z0, double& z1) {
                      lat(d0, d1), z0 = x.z - t - s.below, z1 = topAt(x);
                  }, tol));
            continue;
        }
        // chords: the top rail and the edge beam at the deck
        c.add(bld::Part::Wall, withColour("bridge parapet chord", c.pal.parapet), sweep(P, 0, L, [&](const St& x, double& d0, double& d1, double& z0, double& z1) {
                  lat(d0, d1), z0 = topAt(x) - ch, z1 = topAt(x);
              }, tol));
        c.add(bld::Part::Wall, withColour("bridge parapet beam", c.pal.parapet), sweep(P, 0, L, [&](const St& x, double& d0, double& d1, double& z0, double& z1) {
                  lat(d0, d1), z0 = x.z - t - s.below, z1 = x.z + 0.1 * m;
              }, tol));
        std::unique_ptr<ON_Brep> web;
        const double dm = sg * (W / 2 + s.wall / 2), wt = 0.8 * s.wall;
        if (s.web == "truss") {
            // a Warren truss: panels about as long as the girder is deep
            const int panels = std::max(2, int(std::lround(L / std::clamp(s.parapet + 0.5 * s.swell, 1.2 * m, 3.5 * m))));
            const double p = L / panels;
            for (int i = 0; i < panels; ++i)
                for (int h = 0; h < 2; ++h) {
                    const St a = P.at(p * (i + 0.5 * h)), b = P.at(p * (i + 0.5 * (h + 1)));
                    const ON_3dPoint low = at3((h == 0 ? a : b).p + (h == 0 ? a : b).n * dm, (h == 0 ? a : b).z + 0.05 * m);
                    const St& up = h == 0 ? b : a;
                    const ON_3dPoint high = at3(up.p + up.n * dm, topAt(up) - ch / 2);
                    append(web, bar(low, high, wt, 0.14 * m, v3(a.n), tol));
                }
        } else {  // slats
            const double sp = 0.35 * m;
            for (double sv = sp / 2; sv < L; sv += sp) {
                const St x = P.at(sv);
                append(web, bar(at3(x.p + x.n * dm, x.z), at3(x.p + x.n * dm, topAt(x) - ch / 2), wt, 0.08 * m, v3(x.n), tol));
            }
        }
        c.add(bld::Part::Frame, withColour("bridge web", c.pal.web), std::move(web));
    }
    // the light line along the parapets' inner face
    if (s.light)
        for (double sg : {-1.0, 1.0})
            c.add(bld::Part::Frame, "bridge light#ffe6a0", sweep(P, 0, L, [&](const St& x, double& d0, double& d1, double& z0, double& z1) {
                      d0 = sg * (W / 2 - 0.04 * m), d1 = sg * W / 2;
                      if (d0 > d1) std::swap(d0, d1);
                      z0 = x.z + 0.82 * m, z1 = x.z + 0.88 * m;
                  }, tol));
    // fins along both sides, a colour band a piece
    if (s.fins.on) {
        const auto& f = s.fins;
        const int count = std::max(1, int(std::floor(L / f.spacing)));
        const double first = (L - (count - 1) * f.spacing) / 2;
        const int bands = std::clamp(count, 1, 24);
        std::vector<std::unique_ptr<ON_Brep>> byBand(static_cast<size_t>(bands) + 0);
        for (int k = 0; k < count; ++k) {
            const double sv = first + k * f.spacing;
            const St x = P.at(sv);
            const double u = sv / L;
            const int band = std::min(bands - 1, int(u * bands));
            const ON_3dVector T = v3(x.t) * f.thick;
            const double z0 = x.z, R = W / 2 + s.wall;
            const double hs = s.parapet + swellAt(s, u) + 0.3 * m;  // where an over fin starts to bend
            for (double sg : {-1.0, 1.0}) {
                std::vector<std::pair<double, double>> dz;  // lateral (positive out), height over the deck
                if (f.over && f.height > hs + f.depth + 0.2 * m) {
                    const double ao = R + f.depth - f.gap / 2, ai = R - f.gap / 2, bo = f.height - hs, bi = f.height - hs - f.depth;
                    dz.push_back({R + f.depth, -t});
                    for (int i = 0; i <= 12; ++i) {
                        const double a = ON_PI / 2 * i / 12;
                        dz.push_back({f.gap / 2 + ao * std::cos(a), hs + bo * std::sin(a)});
                    }
                    for (int i = 12; i >= 0; --i) {
                        const double a = ON_PI / 2 * i / 12;
                        dz.push_back({f.gap / 2 + ai * std::cos(a), hs + bi * std::sin(a)});
                    }
                    dz.push_back({R, -t});
                } else {
                    const double c0 = W / 2 + s.wall / 2;
                    dz = {{c0 - f.depth / 2, -t}, {c0 + f.depth / 2, -t}, {c0 + f.depth / 2, s.parapet + swellAt(s, u) + f.height}, {c0 - f.depth / 2, s.parapet + swellAt(s, u) + f.height}};
                }
                std::vector<ON_3dPoint> poly;
                for (const auto& [d, z] : dz) poly.push_back(at3(x.p + x.n * (sg * d), z0 + z) - T * 0.5);
                append(byBand[size_t(band)], prism(poly, T, tol));
            }
        }
        for (int b = 0; b < bands; ++b) {
            const std::string hex = f.colours.empty() ? c.pal.parapet : hexAt(f.colours, (b + 0.5) / bands);
            c.add(bld::Part::Frame, withColour("bridge fin", hex), std::move(byBand[size_t(b)]));
        }
    }
}

// A wall on a ring from angle a0 to a1 (radians), between radii r0..r1 and heights z0..z1.
std::unique_ptr<ON_Brep> arcWall(const Pt& c, double r0, double r1, double a0, double a1, double z0, double z1, double tol)
{
    const int k = std::max(3, int(std::ceil(std::fabs(a1 - a0) / (5 * ON_PI / 180))));
    std::vector<std::vector<ON_3dPoint>> rows;
    for (int i = 0; i <= k; ++i) {
        const double a = a0 + (a1 - a0) * i / k;
        const ON_2dVector d(std::cos(a), std::sin(a));
        rows.push_back({at3(c + d * r0, z0), at3(c + d * r1, z0), at3(c + d * r1, z1), at3(c + d * r0, z1)});
    }
    return dn::jewelnodes::loftRows(rows, false, false, tol);
}

void ringChain(Ctx& c)
{
    const Spec& s = c.s;
    const double m = s.m, W = s.width, t = s.thickness, tol = s.tol;
    const ON_2dVector U = unit2(s.b - s.a), V = left(U);
    const double chord = len2(s.b - s.a);
    const double z = s.foot + s.height, zb = z - t - s.below, zt = z + s.parapet;
    const double minR = W + s.wall + 2.5 * m;
    int n = s.count > 0 ? s.count : std::clamp(int(std::lround(chord / ((s.radius > 0 ? 1.72 * s.radius : 28 * m)))), 2, 8);
    // radii alternate big and small (1 : 0.72), scaled to fill the chord
    std::vector<double> rel;
    for (int k = 0; k < n; ++k) rel.push_back(k % 2 == 0 ? 1.0 : 0.72);
    double sum = 0;
    for (double r : rel) sum += 2 * r;
    double scale = chord / sum;
    if (scale < minR) {
        n = std::max(1, int(std::floor(chord / (2 * minR * 0.86))));
        rel.assign(size_t(n), 1.0);
        for (int k = 0; k < n; ++k) rel[size_t(k)] = k % 2 == 0 ? 1.0 : 0.72;
        sum = 0;
        for (double r : rel) sum += 2 * r;
        scale = chord / sum;
        c.out.notes.push_back("rings: " + std::to_string(n) + " (a ring needs " + num(minR / m) + " m of radius for its walk and its planting)");
    }
    double x = 0;
    std::unique_ptr<ON_Brep> parapets, inner, planters, decks, trunks, crowns;
    std::vector<double> R(static_cast<size_t>(n) + 0);
    std::vector<Pt> C(static_cast<size_t>(n) + 0);
    for (int k = 0; k < n; ++k) {
        R[size_t(k)] = std::max(minR * 0.8, rel[size_t(k)] * scale);
        C[size_t(k)] = s.a + U * (x + R[size_t(k)]);
        x += 2 * R[size_t(k)];
    }
    const double reach = *std::max_element(R.begin(), R.end());
    for (int k = 0; k < n; ++k) {
        const Pt Ck = C[size_t(k)];
        const double Rk = R[size_t(k)];
        const ON_Circle deckBase(ON_Plane(at3(Ck, z - t), ON_3dVector(0, 0, 1)), Rk);
        append(decks, dn::tubeSolid(deckBase, Rk - W, t, tol));
        // the outer wall, open toward both ends of the chain (the walk passes from ring to ring)
        const double th = std::asin(std::min(0.95, (W / 2) / Rk));
        const double base = std::atan2(U.y, U.x);
        append(parapets, arcWall(Ck, Rk, Rk + s.wall, base + th, base + ON_PI - th, zb, zt, tol));
        append(parapets, arcWall(Ck, Rk, Rk + s.wall, base + ON_PI + th, base + 2 * ON_PI - th, zb, zt, tol));
        // the inner wall round the planting, and the planting raised in it
        const double rp = Rk - W - s.wall;
        const ON_Circle innerBase(ON_Plane(at3(Ck, z - t), ON_3dVector(0, 0, 1)), Rk - W);
        append(inner, dn::tubeSolid(innerBase, rp, zt - 0.4 * m - (z - t), tol));
        append(planters, dn::truncatedConeSolid(ON_Circle(ON_Plane(at3(Ck, z - t), ON_3dVector(0, 0, 1)), rp), t + 0.45 * m, rp, tol));
        const int trees = std::clamp(int(std::lround(ON_PI * rp * rp / (45 * m * m))), 1, 7);
        for (int i = 0; i < trees; ++i) {
            const double ang = i * 2.39996 + k, rr = trees == 1 ? 0 : rp * 0.55 * std::sqrt((i + 0.5) / trees);
            const Pt p = Ck + ON_2dVector(std::cos(ang), std::sin(ang)) * rr;
            const double hTree = (2.4 + 0.5 * ((i + k) % 3)) * m, crown = std::min(1.8 * m, 0.4 * rp);
            append(trunks, post(p, z + 0.4 * m, z + 0.45 * m + hTree, 0.14 * m, tol));
            append(crowns, dn::ellipsoidSolid(ON_Plane(at3(p, z + 0.45 * m + hTree + 0.5 * crown), ON_3dVector(0, 0, 1)), crown, crown, 0.8 * crown, tol));
        }
    }
    // the necks: from ring to ring (and from the end rings to the landings) through the openings
    std::unique_ptr<ON_Brep> necks, neckWalls;
    for (int k = 0; k <= n; ++k) {
        const double xJ = k == 0 ? 0 : k == n ? x : (len2(C[size_t(k - 1)] - s.a) + R[size_t(k - 1)]);
        const double back = k == 0 ? 0 : R[size_t(k - 1)] * (1 - std::cos(std::asin(std::min(0.95, (W / 2) / R[size_t(k - 1)])))) + 0.3 * m;
        const double fwd = k == n ? 0 : R[size_t(k)] * (1 - std::cos(std::asin(std::min(0.95, (W / 2) / R[size_t(k)])))) + 0.3 * m;
        const Pt J = s.a + U * xJ, mid = J + U * ((fwd - back) / 2);
        const double half = (fwd + back) / 2;
        if (half <= 0.01 * m) continue;
        append(necks, levelBox(mid, U, half, W / 2, z - t, z, tol));
        for (double sg : {-1.0, 1.0}) append(neckWalls, levelBox(mid + V * (sg * (W / 2 + s.wall / 2)), U, std::max(0.05 * m, half - 0.3 * m), s.wall / 2, zb, zt, tol));
    }
    c.add(bld::Part::Slab, withColour("bridge deck ring", c.pal.deck), std::move(decks));
    c.add(bld::Part::Slab, withColour("bridge deck neck", c.pal.deck), std::move(necks));
    c.add(bld::Part::Wall, withColour("bridge parapet ring", c.pal.parapet), std::move(parapets));
    c.add(bld::Part::Wall, withColour("bridge parapet neck", c.pal.parapet), std::move(neckWalls));
    c.add(bld::Part::Wall, withColour("bridge planter wall", c.pal.parapet), std::move(inner));
    c.add(bld::Part::Balcony, "plant", std::move(planters));
    c.add(bld::Part::Frame, "bridge trunk#6e5a46", std::move(trunks));
    c.add(bld::Part::Balcony, "plant", std::move(crowns));
    // supports: one under each ring (a column, or a Y of two raked arms)
    if (s.support == "piers" || s.support == "raked_piers") {
        for (int k = 0; k < n; ++k) {
            std::unique_ptr<ON_Brep> b;
            const Pt Ck = C[size_t(k)];
            const double soffit = z - t, h = soffit - c.zg;
            if (h < 0.5 * m) break;
            if (s.support == "piers") append(b, post(Ck, c.zg - 0.3 * m, soffit + 0.05 * m, std::clamp(0.05 * h, 0.4 * m, 1.2 * m), tol));
            else {
                const double arm = std::min(0.55 * h, R[size_t(k)] - W / 2);
                const double zy = soffit - arm;
                append(b, post(Ck, c.zg - 0.3 * m, zy + 0.2 * m, std::clamp(0.05 * h, 0.4 * m, 1.0 * m), tol));
                for (double sg : {-1.0, 1.0})
                    append(b, bar(at3(Ck, zy), at3(Ck + V * (sg * (R[size_t(k)] - W / 2)), soffit + 0.4 * t), 0.7 * m, 0.6 * m, v3(U), tol));
            }
            c.add(bld::Part::Wall, withColour(s.support == "piers" ? "bridge support pier" : "bridge support raked", c.pal.support), std::move(b));
            ++c.out.supports;
        }
    }
    landings(c, {s.a, s.b}, {-U, U}, {z, z}, W / 2 + s.wall);
    ground(c, std::max(reach * 1.4, std::max(3 * W, 12 * m)));
    c.out.span = chord, c.out.rise = 0, c.out.parapet = s.parapet;
    c.out.summary = std::to_string(n) + " rings " + num(2 * R[0] / m) + (n > 1 ? "/" + num(2 * R[std::min<size_t>(1, R.size() - 1)] / m) : std::string()) +
                    " m across, linked, each a walk " + num(W / m) + " m wide round a planted island";
}

}  // namespace

std::vector<std::string> palette(const std::string& name)
{
    const std::string n = lowerOf(name);
    if (n == "rainbow" || n == "gradient") return {"#f2a3b6", "#f5a25a", "#efe5d0", "#62b9b4"};
    if (n == "sunset") return {"#f6d365", "#f39a5b", "#e8616b", "#9b5d9e"};
    if (n == "sea") return {"#e8f3f1", "#9fd3cf", "#4ea3b2", "#2c5f86"};
    if (n == "forest") return {"#d8e2b0", "#9cbf6e", "#5e8f4f", "#2f5d3a"};
    if (n == "white" || n == "mono") return {"#f3f2ee"};
    if (n == "red") return {"#c0392b"};
    // "#aaaaaa/#bbbbbb/..." or "aaaaaa-bbbbbb"
    std::vector<std::string> out;
    std::string cur;
    for (char ch : name + "/") {
        if (ch == '/' || ch == '-' || ch == ',' || ch == ' ') {
            if (!cur.empty()) {
                if (cur[0] != '#') cur = "#" + cur;
                double rgb[3];
                if (!hexOf(cur, rgb)) return {};
                out.push_back(lowerOf(cur));
            }
            cur.clear();
        } else cur += ch;
    }
    return out;
}

bool specFrom(const Json& mv, const bld::Region& footprint, double foot, double m, double tol, Spec& s, std::vector<std::string>& notes, std::string& why)
{
    using dn::arch::moves::impl::metres;
    using dn::arch::moves::impl::value;
    using dn::arch::moves::impl::word;
    s = Spec{};
    s.m = m, s.tol = tol, s.foot = foot;
    if (footprint.outer.size() < 3) return why = "the mass has no plan", false;
    dn::urban::Obb box = dn::urban::orientedBox(footprint.outer);
    if (box.hv > box.hu) box.u = left(box.u), std::swap(box.hu, box.hv);
    // the shape
    s.shape = word(mv, "shape", "straight");
    if (s.shape == "s" || s.shape == "s-curve" || s.shape == "scurve" || s.shape == "s_shape" || s.shape == "snake") s.shape = "s_curve";
    if (s.shape == "arched") s.shape = "arch";
    if (s.shape == "rings" || s.shape == "ring" || s.shape == "chain") s.shape = "ring_chain";
    if (s.shape != "straight" && s.shape != "arch" && s.shape != "s_curve" && s.shape != "ring_chain")
        return why = "shape is straight, arch, s_curve or ring_chain (not " + s.shape + ")", false;
    // where it runs: a path of plan points, else the mass's long axis
    if (const Json* p = mv.get("path"); p && p->isArray()) {
        for (const Json& q : p->items)
            if (q.isArray() && q.items.size() >= 2 && q.items[0].isNumber() && q.items[1].isNumber()) s.path.push_back(Pt(q.items[0].n * m, q.items[1].n * m));
        if (s.path.size() < 2) return why = "path is a list of at least two plan points [[x, y], ...] in metres", false;
        s.a = s.path.front(), s.b = s.path.back();
        if (s.shape == "ring_chain") s.path.clear();  // rings go along the chord
    } else {
        const double L = metres(mv, "length", 2 * box.hu / m, 3, 150, m);
        s.a = box.c - box.u * (L / 2), s.b = box.c + box.u * (L / 2);
        if (mv.get("length")) notes.push_back("span " + num(L / m) + " m (length), centred on the mass");
    }
    const double chord = len2(s.b - s.a);
    if (chord < 3 * m) return why = "the span is under 3 m", false;
    s.width = metres(mv, "width", std::clamp(2 * box.hv / m, 1.5, 12.0), 1.2, 30, m);
    if (!mv.get("width") && 2 * box.hv > 12.5 * m) notes.push_back("width 12 m (the mass is " + num(2 * box.hv / m) + " m wide: a deck as wide reads as a plaza, say width=)");
    s.thickness = metres(mv, "thickness", 0.3, 0.1, 2, m);
    // what it crosses
    s.over = word(mv, "over", mv.get("height") && value(mv, "height", 0, 0, 30) > 0.5 ? "road" : "river");
    if (s.over == "street" || s.over == "highway" || s.over == "rail" || s.over == "railway" || s.over == "tracks") s.over = "road";
    if (s.over == "canal" || s.over == "stream" || s.over == "water" || s.over == "lake") s.over = "river";
    if (s.over == "ravine" || s.over == "gorge") s.over = "valley";
    if (s.over != "river" && s.over != "road" && s.over != "valley" && s.over != "ground")
        return why = "over is river, road, valley or ground (not " + s.over + ")", false;
    s.height = metres(mv, "height", s.over == "road" ? 5.5 : 0, 0, 30, m);
    s.depth = metres(mv, "depth", s.over == "river" ? 3 : s.over == "valley" ? 10 : 0, 0, 60, m);
    if (const Json* w = mv.get("water"); w && w->isBool()) s.water = w->b;
    // the path's rise
    const double L = chord;
    s.rise = metres(mv, "rise", s.shape == "arch" ? std::clamp(L / m / 30, 0.3, 4.0) : s.shape == "ring_chain" ? 0 : std::clamp(L / m / 150, 0.05, 0.6), 0, 20, m);
    if (s.shape == "ring_chain") s.rise = 0;
    if (s.rise > L / 12) notes.push_back("rise " + num(s.rise / m) + " m: the deck is steeper than 1:6 at its ends (a stepped arch; walkable at about L/40)");
    s.amplitude = metres(mv, "amplitude", s.shape == "s_curve" ? std::clamp(0.12 * L / m, 2.0, 25.0) : 0, 0, 60, m);
    s.radius = metres(mv, "radius", 0, 0, 80, m);
    if (mv.get("radius") && s.radius < 3 * m) s.radius = 3 * m;
    // the side girders
    s.web = word(mv, "web", "solid");
    if (s.web == "perforated" || s.web == "slat" || s.web == "boards" || s.web == "battens") s.web = "slats";
    if (s.web == "warren" || s.web == "lattice") s.web = "truss";
    if (s.web != "solid" && s.web != "truss" && s.web != "slats") return why = "web is solid, truss or slats (not " + s.web + ")", false;
    s.top = word(mv, "top", s.shape == "arch" ? "arch" : "flat");
    if (s.top == "swell" || s.top == "arched") s.top = "arch";
    if (s.top != "flat" && s.top != "arch") return why = "top is flat or arch (not " + s.top + ")", false;
    s.parapet = metres(mv, "parapet", s.web == "truss" ? 1.4 : 1.2, 0.6, 6, m);
    if (s.parapet < 1.1 * m) notes.push_back("parapet " + num(s.parapet / m) + " m: under the 1.1 m a footbridge's rail needs");
    s.swell = s.top == "arch" ? metres(mv, "swell", std::clamp(L / m / 30, 0.4, 3.0), 0, 10, m) : 0;
    s.wall = metres(mv, "wall", s.web == "solid" ? 0.3 : 0.2, 0.05, 1.5, m);
    s.below = metres(mv, "below", s.web == "solid" ? 0.4 : 0.25, 0, 4, m);
    // supports
    s.support = word(mv, "support", s.shape == "ring_chain" ? "raked_piers" : L > 45 * m ? "piers" : "abutments");
    if (s.support == "pier") s.support = "piers";
    if (s.support == "raked" || s.support == "v" || s.support == "y" || s.support == "struts") s.support = "raked_piers";
    if (s.support == "cables" || s.support == "cable_stayed" || s.support == "pylon") s.support = "cable";
    if (s.support == "abutment" || s.support == "ends") s.support = "abutments";
    if (s.support != "abutments" && s.support != "piers" && s.support != "raked_piers" && s.support != "cable" && s.support != "none")
        return why = "support is abutments, piers, raked_piers, cable or none (not " + s.support + ")", false;
    s.count = int(std::lround(value(mv, "count", 0, 0, 12)));
    s.spacing = metres(mv, "spacing", 25, 5, 60, m);
    s.tilt = value(mv, "tilt", 25, 0, 45);
    if (s.support == "abutments" && L > 60 * m && s.depth > 0) notes.push_back("span " + num(L / m) + " m on its abutments alone: a deep girder; piers or raked_piers carry it lighter");
    // landings
    const double H = s.height;
    s.landing = word(mv, "landing", H > 1.5 * m ? "stair" : H > 0.3 * m ? "ramp" : "level");
    if (s.landing == "stairs" || s.landing == "steps") s.landing = "stair";
    if (s.landing != "level" && s.landing != "stair" && s.landing != "ramp") return why = "landing is level, stair or ramp (not " + s.landing + ")", false;
    s.material = word(mv, "material", "style");
    if (s.material == "wood" || s.material == "larch") s.material = "timber";
    if (s.material == "corten" || s.material == "rust" || s.material == "steel") s.material = "weathering";
    if (s.material == "precast") s.material = "green";
    if (s.material != "style" && paletteOf(s.material).deck.empty())
        return why = "material is style, white, timber, weathering, concrete or green (not " + s.material + ")", false;
    if (const Json* l = mv.get("light"); l && l->isBool()) s.light = l->b;
    // the accent: fins
    if (const Json* f = mv.get("fins")) {
        if (f->isBool()) s.fins.on = f->b;
        else if (f->isString()) s.fins.on = true, s.fins.colours = palette(f->s);
        else if (f->isObject()) {
            s.fins.on = true;
            s.fins.over = f->get("over") && f->get("over")->isBool() && f->get("over")->b;
            s.fins.spacing = metres(*f, "spacing", 0.9, 0.2, 5, m);
            s.fins.height = metres(*f, "height", s.fins.over ? std::max(3.2, (s.parapet + s.swell) / m + 1.6) : 1.5, 0.3, 8, m);
            s.fins.depth = metres(*f, "depth", 0.25, 0.05, 1, m);
            s.fins.thick = metres(*f, "thickness", 0.06, 0.02, 0.3, m);
            s.fins.gap = metres(*f, "gap", 0.8, 0, 6, m);
            if (const Json* cs = f->get("colours") ? f->get("colours") : f->get("gradient")) {
                if (cs->isString()) s.fins.colours = palette(cs->s);
                else if (cs->isArray())
                    for (const Json& x : cs->items)
                        if (x.isString())
                            for (const std::string& h : palette(x.s)) s.fins.colours.push_back(h);
                if (s.fins.colours.empty()) return why = "fins.colours is a palette (rainbow, sunset, sea, forest, white) or \"#rrggbb\" colours", false;
            }
        } else return why = "fins is true, a palette's name or {spacing, height, over, gap, depth, thickness, colours}", false;
        if (s.fins.on && s.shape == "ring_chain") notes.push_back("fins: not on a ring chain (its walls curve round the planting)"), s.fins.on = false;
    }
    return true;
}

bool build(const Spec& s, Made& out, std::string& why)
{
    out = Made{};
    Ctx c{s, out, paletteOf(s.material)};
    c.zg = s.foot - s.depth;
    const double m = s.m;
    if (s.shape == "ring_chain") {
        ringChain(c);
    } else {
        const Path P = pathOf(s);
        if (P.st.size() < 2 || P.length < 3 * m) return why = "the path is under 3 m", false;
        alongPath(c, P);
        const double halfOut = s.width / 2 + s.wall;
        supports(c, P, halfOut);
        landings(c, {P.st.front().p, P.st.back().p}, {-P.st.front().t, P.st.back().t}, {P.st.front().z, P.st.back().z}, halfOut);
        ground(c, std::max({3 * s.width, 0.3 * len2(s.b - s.a), 12 * m}) + s.amplitude);
        out.span = len2(s.b - s.a), out.rise = s.rise, out.parapet = s.parapet + (s.top == "arch" ? s.swell : 0);
        std::string shape = s.shape == "arch" ? "an arched deck" : s.shape == "s_curve" ? "an S-shaped deck" : s.path.size() >= 2 ? "a deck along the path" : "a straight deck";
        out.summary = shape + " " + num(P.length / m) + " m long, " + num(s.width / m) + " m wide" + (s.rise > 0.05 * m ? ", rising " + num(s.rise / m) + " m" : "") +
                      "; side girders as parapets (" + s.web + ", " + num(s.parapet / m) + " m over the deck" + (s.top == "arch" ? ", " + num(s.swell / m) + " m more at mid-span" : "") + ")";
        if (s.fins.on) out.summary += "; " + std::string(s.fins.over ? "fins bent over the deck" : "upright fins") + " every " + num(s.fins.spacing / m) + " m" +
                                      (s.fins.colours.size() > 1 ? " in a colour gradient" : "");
        if (s.light) out.summary += "; a light line along the parapets";
    }
    out.summary += "; " + (s.support == "abutments" ? std::string("on its abutments") : s.support == "none" ? std::string("no supports") :
                           std::to_string(out.supports) + " " + (s.support == "cable" ? "pylon(s) with cables" : s.support == "raked_piers" ? "raked pier(s)" : "pier(s)"));
    if (s.height > 0.3 * m) out.summary += "; deck " + num(s.height / m) + " m over the ground, " + s.landing + "s at both ends";
    if (s.over == "river" && s.depth > 0 && s.water) out.summary += "; over a river " + num(s.depth / m) + " m below the banks";
    for (auto& p : out.pieces)
        if (p.brep && p.brep->IsSolid() && p.brep->SolidOrientation() < 0) p.brep->Flip();
    if (out.pieces.empty()) return why = "nothing could be made", false;
    return true;
}

// ---------------------------------------------------------------- the words

bool saysBridge(const std::string& say)
{
    const std::string t = lowerOf(say);
    for (const char* w : {"步行桥", "人行桥", "天桥", "廊桥", "桥", "footbridge", "pedestrian bridge", "foot bridge", "bridge"})
        if (t.find(w) != std::string::npos) return true;
    return false;
}

std::string paramsFromWords(const std::string& say, int seed, std::vector<std::string>* said)
{
    const std::string t = lowerOf(say);
    auto has = [&](std::initializer_list<const char*> ws, const char** hit = nullptr) {
        for (const char* w : ws)
            if (t.find(w) != std::string::npos) {
                if (hit) *hit = w;
                return true;
            }
        return false;
    };
    auto heard = [&](const char* w, const std::string& what) {
        if (said) said->push_back(std::string(w) + " -> " + what);
    };
    std::vector<std::pair<std::string, std::string>> kv;  // key, value (JSON text)
    const char* w = nullptr;
    // what it crosses
    std::string over = "river";
    if (has({"马路", "道路", "公路", "过街", "天桥", "铁路", "高速", "road", "street", "highway", "railway", "tracks", "overpass"}, &w)) over = "road", heard(w, "over road (deck 5.5 m up, stairs)");
    else if (has({"峡谷", "山谷", "溪谷", "沟", "ravine", "valley", "gorge"}, &w)) over = "valley", heard(w, "over valley");
    else if (has({"河", "江", "运河", "溪", "湖", "水", "river", "canal", "stream", "creek", "lake", "water"}, &w)) heard(w, "over river");
    kv.push_back({"over", over});
    // the path and the accent: the words, else the seed's
    std::string shape, web, material, support, fins;
    if (has({"s形", "s 形", "s型", "蜿蜒", "曲线", "弯曲", "s-shaped", "s shaped", "s-curve", "winding", "curving", "serpentine"}, &w)) shape = "s_curve", heard(w, "shape s_curve");
    else if (has({"圆环", "环形", "荷叶", "一串圆", "ring", "rings", "lily"}, &w)) shape = "ring_chain", heard(w, "shape ring_chain");
    else if (has({"拱", "arched", "arch", "弓"}, &w)) shape = "arch", heard(w, "shape arch");
    else if (has({"直", "straight"}, &w)) shape = "straight", heard(w, "shape straight");
    if (has({"桁架", "truss"}, &w)) web = "truss", heard(w, "web truss");
    else if (has({"木条", "格栅", "镂空", "slat", "battens", "perforated"}, &w)) web = "slats", heard(w, "web slats");
    if (has({"耐候钢", "锈", "corten", "weathering", "rusty"}, &w)) material = "weathering";
    else if (has({"木", "timber", "wood"}, &w)) material = "timber";
    else if (has({"混凝土", "清水", "concrete"}, &w)) material = "concrete";
    else if (has({"浅绿", "绿", "green"}, &w)) material = "green";
    else if (has({"白", "white"}, &w)) material = "white";
    if (!material.empty()) heard(w, "material " + material);
    if (has({"斜拉", "悬索", "cable", "suspension"}, &w)) support = "cable", heard(w, "support cable");
    else if (has({"斜撑", "斜墩", "v形", "v 形", "y形", "y 形", "raked", "v-shaped", "y-shaped"}, &w)) support = "raked_piers", heard(w, "support raked_piers");
    else if (has({"桥墩", "piers"}, &w)) support = "piers", heard(w, "support piers");
    const bool rainbow = has({"彩虹", "渐变", "rainbow", "gradient", "colourful", "colorful", "多彩"}, &w);
    if (rainbow) heard(w, "fins in a colour gradient");
    const bool finWords = has({"肋片", "雨棚", "遮阳", "fins", "ribs", "canopy", "shade"}, &w);
    if (finWords && !rainbow) heard(w, "fins over the deck");
    const bool light = has({"夜景", "灯", "night", "lit ", "lights", "lighting"}, &w);
    if (light) heard(w, "a light line");
    // the seed's design when the words name no shape and no accent
    const int pick = ((std::max(1, seed) - 1) % 4) + 1;
    if (shape.empty() && web.empty() && !rainbow && !finWords) {
        if (pick == 1) shape = "arch", web = "truss", material = material.empty() ? "white" : material;
        if (pick == 2) shape = "arch", web = "slats", material = material.empty() ? "timber" : material;
        if (pick == 3) shape = "s_curve", fins = "rainbow";
        if (pick == 4) shape = "ring_chain", material = material.empty() ? "white" : material;
        if (said)
            said->push_back(std::string("(no shape or accent in the words) seed ") + std::to_string(seed) + " -> " +
                            (pick == 1 ? "an arched deck between white trusses swelling at mid-span" : pick == 2 ? "an arched timber box, slatted sides"
                             : pick == 3 ? "an S-shaped deck under fins bent over it in a colour gradient" : "a chain of planted rings"));
    }
    if (rainbow || finWords) fins = rainbow ? "rainbow" : "white";
    if (shape.empty()) shape = fins.empty() ? "arch" : "s_curve";
    if (material.empty()) material = "white";
    if (web.empty()) web = "solid";
    kv.push_back({"shape", shape});
    if (shape != "ring_chain") kv.push_back({"web", web});
    kv.push_back({"material", material});
    if (!support.empty()) kv.push_back({"support", support});
    // sizes said: "60米", "60 m", "宽5米"
    auto numberBefore = [&](const std::string& unitWord, double& v) {
        for (size_t p = t.find(unitWord); p != std::string::npos; p = t.find(unitWord, p + 1)) {
            size_t e = p;
            while (e > 0 && t[e - 1] == ' ') --e;
            size_t b = e;
            while (b > 0 && (std::isdigit(static_cast<unsigned char>(t[b - 1])) || t[b - 1] == '.')) --b;
            if (b < e) {
                v = std::atof(t.substr(b, e - b).c_str());
                if (v > 0) return int(b);
            }
        }
        return -1;
    };
    double v = 0;
    int at = numberBefore("米", v);
    if (at < 0) at = numberBefore("m ", v);
    if (at < 0 && t.size() > 1 && t.back() == 'm') at = numberBefore("m", v);
    if (at >= 0) {
        const bool isWidth = (at >= 3 && t.compare(size_t(at) - 3, 3, "宽") == 0) || t.find("wide") != std::string::npos;
        if (isWidth && v <= 30) kv.push_back({"width", num(v)}), heard("width", num(v) + " m");
        else if (v >= 3 && v <= 150) kv.push_back({"length", num(v)}), heard("span", num(v) + " m");
    }
    std::string out = "{";
    for (size_t i = 0; i < kv.size(); ++i) {
        const bool numeric = !kv[i].second.empty() && (std::isdigit(static_cast<unsigned char>(kv[i].second[0])) || kv[i].second[0] == '-');
        out += (i ? "," : "") + std::string("\"") + kv[i].first + "\":" + (numeric ? kv[i].second : "\"" + kv[i].second + "\"");
    }
    if (!fins.empty()) out += std::string(",\"fins\":{\"over\":true,\"spacing\":0.6,\"colours\":\"") + fins + "\"}";
    if (light) out += ",\"light\":true";
    return out + "}";
}

// ---------------------------------------------------------------- measures

namespace {

namespace fit = dn::arch::fit;

bool kindIs(const fit::Part& p, const char* prefix) { return p.kind.rfind(prefix, 0) == 0; }
const ON_Brep* brepOf(const fit::Part& p) { return p.geometry ? ON_Brep::Cast(p.geometry.get()) : nullptr; }
ON_BoundingBox tight(const ON_Geometry& g)
{
    ON_BoundingBox bb;
    if (!g.GetTightBoundingBox(bb)) bb = g.BoundingBox();
    return bb;
}
bool isDeck(const fit::Part& p) { return kindIs(p, "bridge deck"); }

std::once_flag g_measures;

}  // namespace

void registerMeasures()
{
    std::call_once(g_measures, [] {
        fit::addPartsMeasure("span", "card 74C9: a bridge's span: the deck's length from landing to landing in plan (its plan box's long side; metres)", "m",
                             [](const fit::Building& b, double& v, std::string& why) {
                                 std::vector<Pt> pts;
                                 for (const fit::Part& p : b.parts) {
                                     if (!isDeck(p) || !p.geometry) continue;
                                     if (const ON_Brep* br = brepOf(p))
                                         for (int i = 0; i < br->m_V.Count(); ++i) pts.push_back(Pt(br->m_V[i].point.x, br->m_V[i].point.y));
                                     ON_BoundingBox bb = tight(*p.geometry);
                                     for (int i = 0; i < 4; ++i) pts.push_back(Pt(i % 2 ? bb.m_max.x : bb.m_min.x, i / 2 ? bb.m_max.y : bb.m_min.y));
                                 }
                                 if (pts.size() < 3) return why = "no bridge deck (the bridge move)", false;
                                 dn::urban::Obb o = dn::urban::orientedBox(pts);
                                 v = 2 * std::max(o.hu, o.hv) / b.metre;
                                 return true;
                             });
        fit::addPartsMeasure("deck_rise", "card 74C9: how far a bridge's deck rises from its ends to its highest point (metres; an arch's rise, a camber)", "m",
                             [](const fit::Building& b, double& v, std::string& why) {
                                 double hi = -1e300, ends = -1e300;
                                 bool any = false;
                                 for (const fit::Part& p : b.parts) {
                                     const ON_Brep* br = isDeck(p) ? brepOf(p) : nullptr;
                                     if (!br) continue;
                                     any = true;
                                     hi = std::max(hi, tight(*br).m_max.z);
                                     // the deck's ends are its planar faces (a swept deck's caps; a ring's or a neck's
                                     // faces are level or upright, at the deck's height)
                                     for (int fi = 0; fi < br->m_F.Count(); ++fi) {
                                         const ON_BrepFace& f = br->m_F[fi];
                                         if (!f.IsPlanar()) continue;
                                         ON_BoundingBox fb;
                                         if (f.GetTightBoundingBox(fb)) ends = std::max(ends, fb.m_max.z);
                                     }
                                 }
                                 if (!any) return why = "no bridge deck (the bridge move)", false;
                                 if (ends < -1e299) ends = hi;
                                 v = std::max(0.0, hi - ends) / b.metre;
                                 return true;
                             });
        fit::addPartsMeasure("parapet_height", "card 74C9: a bridge's side girders (its parapets) at their highest over the deck's highest (metres; a swelling top line counts at mid-span)", "m",
                             [](const fit::Building& b, double& v, std::string& why) {
                                 double deck = -1e300, par = -1e300;
                                 for (const fit::Part& p : b.parts) {
                                     if (!p.geometry) continue;
                                     if (isDeck(p)) deck = std::max(deck, tight(*p.geometry).m_max.z);
                                     if (kindIs(p, "bridge parapet")) par = std::max(par, tight(*p.geometry).m_max.z);
                                 }
                                 if (deck < -1e299 || par < -1e299) return why = "no bridge deck and parapets (the bridge move)", false;
                                 v = (par - deck) / b.metre;
                                 return true;
                             });
        fit::addPartsMeasure("support_count", "card 74C9: a bridge's supports between its ends (piers, raked pairs, pylons; the abutments not counted)", "count",
                             [](const fit::Building& b, double& v, std::string& why) {
                                 bool deck = false;
                                 v = 0;
                                 for (const fit::Part& p : b.parts) {
                                     deck = deck || isDeck(p);
                                     if (kindIs(p, "bridge support")) v += 1;
                                 }
                                 return deck ? true : (why = "no bridge deck (the bridge move)", false);
                             });
    });
}

}  // namespace dn::arch::bridge

namespace {
// The measures in the shared table when the program starts (as BelowGrade.cpp's and RepeatUnit.cpp's), so a list of the
// measures read before any style is loaded has them too.
[[maybe_unused]] const bool kBridgeMeasuresRegistered = (dn::arch::bridge::registerMeasures(), true);
}  // namespace

// ---------------------------------------------------------------- the style move

namespace dn::arch::moves::impl {

namespace {

namespace br = dn::arch::bridge;

Did bridgeMove(const dn::form::MoveContext& c, Work& w, std::vector<std::string>& notes)
{
    if (!w.in) return {{}, {}, "no mass"};
    br::Spec s;
    std::string why;
    if (!br::specFrom(*c.move, w.in->footprint, footOf(w), w.m, w.tol, s, notes, why)) return {{}, {}, why};
    br::Made made;
    if (!br::build(s, made, why)) return {{}, {}, why};
    // the bridge is the building: what Building Rules made on the mass goes (site elements of other moves stay)
    std::vector<std::shared_ptr<const bld::Piece>> kept;
    int taken = 0;
    for (const auto& p : w.pieces) {
        if (p && p->part == bld::Part::Site && p->kind.rfind("site_bank", 0) != 0 && p->kind.rfind("site_road", 0) != 0 && p->kind != "site_water") kept.push_back(p);
        else ++taken;
    }
    w.pieces = std::move(kept);
    for (auto& p : made.pieces) add(w, p.part, 0, p.kind, p.brep.release());
    for (const std::string& n : made.notes) notes.push_back(n);
    if (taken) notes.push_back("the building on the mass (" + std::to_string(taken) + " pieces) taken away: the bridge is the building");
    return {made.summary, {}, {}};
}

}  // namespace

void addBridgeMoves(std::vector<dn::form::MoveKind>& v)
{
    auto what = [](const char* op) { return info(op) ? info(op)->what.c_str() : ""; };
    auto zh = [](const char* op) { return info(op) ? info(op)->whatZh.c_str() : ""; };
    v.push_back(buildingMove("bridge", what("bridge"), zh("bridge"), bridgeMove));
    dn::arch::bridge::registerMeasures();
}

}  // namespace dn::arch::moves::impl

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 49D: modern components placed on a building (StyleModern.h).
#include "core/arch/StyleModern.h"

#include <algorithm>
#include <cmath>

#include "core/arch/ComponentBuild.h"
#include "core/arch/MassOps.h"

namespace dn::arch::building::styled {

namespace comp = dn::component;
using comp::TypePtr;

namespace {

double len2(const ON_2dVector& v) { return std::sqrt(v.x * v.x + v.y * v.y); }
ON_3dPoint P3(const Pt& p, double z) { return ON_3dPoint(p.x, p.y, z); }

double def(const TypePtr& t, const char* key, double fallback)
{
    const comp::Param* p = t ? t->param(key) : nullptr;
    return p ? p->def : fallback;
}

// A type built at `place` with sizes over its defaults; the module is a decimetre in model units (so sizes are given
// in decimetres: metres * 10).
void put(kit::Kit& k, const Modern& s, const TypePtr& t, const kit::Place& place, comp::Values over)
{
    if (!t) return;
    const kit::Place keep = k.place;
    k.place = place;
    over.num["module"] = 0.1 * s.m;
    comp::buildStyle(*t, over, [&s](double v) { return v / 1000 * s.m; }, s.full, k);
    k.place = keep;
}

// A frame at p (height z): x along u, y out (the right of u), z up.
kit::Place frameAt(const Pt& p, const ON_2dVector& u, double z)
{
    kit::Place f;
    f.o = P3(p, z);
    f.x = ON_3dVector(u.x, u.y, 0);
    f.y = ON_3dVector(u.y, -u.x, 0);
    f.z = ON_3dVector(0, 0, 1);
    return f;
}

}  // namespace

Modern resolveModern(const std::vector<std::string>& names, const std::function<TypePtr(const std::string&)>& types, double m, bool full)
{
    Modern s;
    s.m = m, s.full = full;
    for (const std::string& name : names) {
        const std::string id = comp::typeIdFor(nullptr, name);
        TypePtr t = id.empty() ? nullptr : (types ? types(id) : nullptr);
        if (!t && !id.empty()) t = comp::library(id);
        if (!t && types) t = types(name);
        if (!t || !comp::isStyleType(*t)) continue;
        const std::string& b = t->builder;
        auto take = [&](TypePtr& slot) {
            if (!slot) slot = t;
        };
        if (b == "style.sun_breaker") take(s.shade);
        else if (b == "style.battens" || b == "style.perforated") take(s.screen);
        else if (b == "style.double_skin") take(s.skin);
        else if (b == "style.cantilever") take(s.ledge);
        else if (b == "style.green_balcony") take(s.green);
        else if (b == "style.space_truss") take(s.truss);
        else if (b == "style.membrane") take(s.membrane);
    }
    return s;
}

void facadeDress(kit::Kit& k, const Modern& s, const Pt& a, const Pt& b, double zb, double h, double slab, int storey, int storeys, double bearing, double bay,
                 double door)
{
    const double m = s.m;
    const ON_2dVector d = b - a;
    const double L = len2(d);
    if (!(L > 1.5 * m) || !(h > 1.0 * m)) return;
    const ON_2dVector u = d / L;
    const ON_3dVector N(u.y, -u.x, 0);
    auto dm = [&](double v) { return v / (0.1 * m); };  // model units to decimetres
    const bool sunny = !(bearing < 45 || bearing > 315);
    const double z0 = zb - slab, H = h + slab;
    // coarser on big buildings and in simple detail (whole districts stay light)
    const double coarse = (s.light ? 2.5 : 1.0) * (s.full ? 1.0 : 1.6);
    if (storey == 0) {
        // the entrance canopy: a saddle of fabric on masts in front of the door
        if (s.membrane && door >= 0) {
            const double S = std::clamp(0.45 * L, 3.0 * m, 7.0 * m);
            const Pt c = a + u * std::clamp(door, S / 2, L - S / 2);
            kit::Place f = frameAt(c, u, z0);
            f.o = f.o + N * (S / 2 + 0.4 * m);
            comp::Values o;
            o.num["span"] = dm(S), o.num["high"] = dm(std::max(3.0 * m, H + 0.4 * m)), o.num["low"] = dm(std::max(2.4 * m, 0.62 * H));
            put(k, s, s.membrane, f, o);
        }
        return;  // the ground storey stays clear (entrances, shops, pilotis)
    }
    const kit::Place mid = frameAt(a + u * (L / 2), u, z0);
    if (s.skin) {
        comp::Values o;
        const int panes = std::max(1, int(std::lround(bay / (1.5 * m * coarse))));
        o.num["width"] = dm(L), o.num["height"] = dm(H), o.num["storey"] = dm(H), o.num["pane"] = dm(bay / panes);
        put(k, s, s.skin, mid, o);
    } else if (s.screen) {
        // Screens stand in front of some bays, not all (a whole facade of battens hides its windows): battens on
        // alternate bays, staggered storey to storey (a checker of timber and glass); a perforated skin in a gradient,
        // few bays near the ground, most near the top.
        const int nb = std::max(1, int(std::lround(L / std::max(bay, 0.5 * m))));
        const double bw = L / nb;
        const bool battens = s.screen->builder == "style.battens";
        const double share = storeys > 1 ? double(storey) / (storeys - 1) : 1.0;
        for (int j = 0; j < nb; ++j) {
            const bool on = battens ? (j + storey) % 2 == 0 : double((j * 7 + storey * 3) % 10) / 10.0 < 0.15 + 0.75 * share;
            if (!on) continue;
            comp::Values o;
            kit::Place f = frameAt(a + u * (bw * (j + 0.5)), u, z0);
            f.o = f.o + N * (0.08 * m);
            o.num["width"] = dm(bw - 0.06 * m), o.num["height"] = dm(H - 0.05 * m);
            if (battens) {
                o.num["batten"] = def(s.screen, "batten", 0.5) * coarse, o.num["gap"] = def(s.screen, "gap", 0.5) * coarse;
                o.num["depth"] = def(s.screen, "depth", 0.8) * std::sqrt(coarse);
            } else {
                // holes no closer than about 40 to a panel (a whole facade of tiny holes is millions of faces)
                const double sp = std::max(dm(def(s.screen, "spacing", 1.6) * 0.1 * m * coarse), dm(std::sqrt(bw * H / 40)));
                o.num["spacing"] = sp, o.num["hole"] = 0.55 * sp;
            }
            put(k, s, s.screen, f, o);
        }
    }
    if (s.shade && sunny) {
        comp::Values o;
        o.num["width"] = dm(L - 0.05 * m), o.num["height"] = dm(H);
        o.num["spacing_x"] = dm(s.light ? bay : bay / 2), o.num["spacing_z"] = dm(s.light ? H : H / 2);
        // at a building's scale the fins read heavier than the catalogue's: at least 0.2 m thick and 0.8 m deep
        o.num["thickness"] = std::max(def(s.shade, "thickness", 1.2), 2.0), o.num["depth"] = std::max(def(s.shade, "depth", 6), 8.0);
        put(k, s, s.shade, mid, o);
    }
    if (s.green && sunny && bay > 1.5 * m) {
        const int nb = std::max(1, int(std::lround(L / bay)));
        const double bw = L / nb;
        for (int j = 0; j < nb; ++j) {
            if ((j + storey) % 2 != 0) continue;
            if (s.light && (j + storey) % 4 != 0) continue;
            comp::Values o;
            o.num["width"] = dm(0.82 * bw);
            put(k, s, s.green, frameAt(a + u * (bw * (j + 0.5)), u, zb), o);
        }
    }
}

bool ledgeRing(kit::Kit& k, const Modern& s, const Region& plan, double z, double thick, double wall)
{
    if (!s.ledge) return false;
    // half the type's reach (its default 2.4 m is a terrace; a band at every floor wants about 1.2 m)
    const double reach = std::clamp(0.5 * def(s.ledge, "depth", 24) * 0.1 * s.m, 0.3 * s.m, 3.0 * s.m);
    const double t = std::max(thick, 0.12 * s.m);
    const kit::Ring2 sec{{-0.8 * wall, 0}, {reach, 0.45 * t}, {reach, t}, {-0.8 * wall, t}};
    const std::string keep = k.group;
    k.group = "slab";
    auto ring = [&](const Ring& r) {
        if (r.size() < 3) return;
        std::vector<ON_3dPoint> path;
        for (const Pt& p : r) path.push_back(P3(p, z));
        k.sweep(path, true, sec, ON_3dVector(0, 0, 1), true);
    };
    ring(plan.outer);
    for (const Ring& hole : plan.holes) ring(hole);
    k.group = keep;
    return true;
}

void roofPlate(kit::Kit& k, const Region& plan, double z, double thick, double reach, double wall)
{
    if (!(reach > 0) || !(thick > 0)) return;
    const kit::Ring2 sec{{-0.8 * wall, 0}, {reach, 0}, {reach, thick}, {-0.8 * wall, thick}};
    const std::string keep = k.group;
    k.group = "roof";
    auto ring = [&](const Ring& r) {
        if (r.size() < 3) return;
        std::vector<ON_3dPoint> path;
        for (const Pt& p : r) path.push_back(P3(p, z));
        k.sweep(path, true, sec, ON_3dVector(0, 0, 1), true);
    };
    ring(plan.outer);
    for (const Ring& hole : plan.holes) ring(hole);
    k.group = keep;
}

void roofTruss(kit::Kit& k, const Modern& s, const Region& plan, double z, double parapet)
{
    if (!s.truss || plan.outer.size() < 3) return;
    const double m = s.m;
    // along the longest side of the outer ring
    ON_2dVector u(1, 0);
    double best = 0;
    for (size_t i = 0; i < plan.outer.size(); ++i) {
        const ON_2dVector d = plan.outer[(i + 1) % plan.outer.size()] - plan.outer[i];
        if (len2(d) > best) best = len2(d), u = d / len2(d);
    }
    const ON_2dVector v(-u.y, u.x);
    double u0 = 1e300, u1 = -1e300, v0 = 1e300, v1 = -1e300;
    for (const Pt& p : plan.outer) {
        const double pu = p.x * u.x + p.y * u.y, pv = p.x * v.x + p.y * v.y;
        u0 = std::min(u0, pu), u1 = std::max(u1, pu), v0 = std::min(v0, pv), v1 = std::max(v1, pv);
    }
    const double span = v1 - v0, length = u1 - u0;
    if (!(span > 3 * m) || !(length > 3 * m)) return;
    const double D = std::clamp(def(s.truss, "depth", 12) * 0.1 * m, 0.6 * m, 2.5 * m);
    const int count = std::clamp(int(std::lround(span / (10 * m))), 1, 6);
    const double over = std::min(2.0 * m, 0.08 * length), L = length + 2 * over;
    const double zt = z + std::max(parapet, 0.0) + 0.6 * m;
    const double post = std::max(0.12 * m, def(s.truss, "chord", 0.6) * 0.1 * m * 1.6);
    const std::string keep = k.group;
    for (int i = 0; i < count; ++i) {
        const double pv = v0 + span * (i + 0.5) / count;
        const double pu = (u0 + u1) / 2;
        const Pt c(u.x * pu + v.x * pv, u.y * pu + v.y * pv);
        kit::Place f;
        f.o = P3(c, zt), f.x = ON_3dVector(u.x, u.y, 0), f.y = ON_3dVector(v.x, v.y, 0), f.z = ON_3dVector(0, 0, 1);
        comp::Values o;
        o.num["length"] = L / (0.1 * m), o.num["depth"] = D / (0.1 * m);
        o.num["bays"] = std::clamp(std::round(L / (3.0 * m)), 2.0, 60.0);
        put(k, s, s.truss, f, o);
        // posts down to the roof under the bottom chord, near the ends and in the middle
        k.group = "metal";
        for (double t : {0.0, 0.5, 1.0}) {
            const double at = u0 + 0.6 * m + t * (length - 1.2 * m);
            const Pt p(u.x * at + v.x * pv, u.y * at + v.y * pv);
            k.tube(P3(p, z), P3(p, zt), post, s.full ? 10 : 6);
        }
    }
    k.group = keep;
}

}  // namespace dn::arch::building::styled

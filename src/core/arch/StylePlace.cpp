// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 49B: style components placed on a building (StylePlace.h).
#include "core/arch/StylePlace.h"

#include <algorithm>
#include <cmath>

#include "core/arch/ComponentBuild.h"
#include "core/arch/MassOps.h"
#include "core/arch/StyleParts.h"

namespace dn::arch::building::styled {

namespace comp = dn::component;
using kit::V2;
namespace parts = dn::arch::parts;

namespace {

double len2(const ON_2dVector& v) { return std::sqrt(v.x * v.x + v.y * v.y); }
ON_3dPoint P3(const Pt& p, double z) { return ON_3dPoint(p.x, p.y, z); }

// A frame on a plan line: origin at p (height z), x along u, y out (the right of u), z up.
kit::Place frameOn(const Pt& p, const ON_2dVector& u, double z)
{
    kit::Place f;
    f.o = P3(p, z);
    f.x = ON_3dVector(u.x, u.y, 0);
    f.y = ON_3dVector(u.y, -u.x, 0);
    f.z = ON_3dVector(0, 0, 1);
    return f;
}

std::string param(const TypePtr& t, const char* key, const std::string& fallback)
{
    if (!t) return fallback;
    const comp::Param* p = t->param(key);
    return p ? p->choiceText() : fallback;
}
double paramNum(const TypePtr& t, const char* key, double fallback)
{
    if (!t) return fallback;
    const comp::Param* p = t->param(key);
    return p ? p->def : fallback;
}

// A type built at the kit's place with values over its defaults (the module in model units).
parts::Made put(kit::Kit& k, const Set& s, const TypePtr& t, comp::Values over)
{
    if (!t) return {};
    return comp::buildStyle(*t, over, [&s](double v) { return s.mm(v); }, s.full, k);
}

}  // namespace

Set resolve(const std::vector<std::string>& names, const std::function<TypePtr(const std::string&)>& types, double m, bool full)
{
    Set s;
    s.m = m, s.full = full;
    auto get = [&](const std::string& id) -> TypePtr {
        TypePtr t = types ? types(id) : nullptr;
        return t ? t : comp::library(id);
    };
    for (const std::string& name : names) {
        std::string id = comp::typeIdFor(nullptr, name);
        TypePtr t = id.empty() ? nullptr : get(id);
        if (!t && types) t = types(name), id = name;
        if (!t || !comp::isStyleType(*t)) {
            s.unknown.push_back(name);
            continue;
        }
        s.used.push_back(t->id);
        const std::string& b = t->builder;
        auto take = [&](TypePtr& slot) {
            if (!slot) slot = t;
        };
        if (b == "style.order") take(paramNum(t, "pilaster", 0) != 0 ? s.pilaster : s.order);
        else if (b == "style.entablature") take(s.entablature);
        else if (b == "style.cornice") take(s.cornice);
        else if (b == "style.pediment") take(s.pediment);
        else if (b == "style.balustrade") take(s.balustrade);
        else if (b == "style.window_surround") take(param(t, "arch", "none") == "none" ? s.surround : s.arched);
        else if (b == "style.quoins") take(s.quoins);
        else if (b == "style.platform") take(s.platform);
        else if (b == "style.bracket_set") take(s.bracket);
        else if (b == "style.eave_column") take(s.eaveColumn);
        else if (b == "style.beam") take(s.beam);
        else if (b == "style.queti") take(s.queti);
        else if (b == "style.tile_roof") take(s.tiles);
        else if (b == "style.flying_corner") take(s.corner);
        else if (b == "style.post") take(s.post);
        // card 49C
        else if (b == "style.buttress") take(s.buttress);
        else if (b == "style.pinnacle") take(s.pinnacle);
        else if (b == "style.rose_window") take(s.rose);
        else if (b == "style.gable_wall") take(s.gableWall);
        else if (b == "style.dome") take(s.dome);
        else if (b == "style.iwan") take(s.iwan);
        else if (b == "style.deco_fins") take(s.fins);
        else if (b == "style.deco_spire") take(s.spire);
    }
    // An order listed alone still gives the portico its entablature and pediment (they belong to it).
    if (s.order && !s.entablature) s.entablature = comp::library("entablature-classical");
    return s;
}

// ---------------------------------------------------------------- classical

namespace {

struct OrderFit {
    const parts::Order* o = nullptr;
    double D = 0, heightD = 0, Hc = 0, E = 0;
};
// The order's column and entablature in a height h: the entablature a quarter of the column (when there is one).
bool fitOrder(const Set& s, double h, OrderFit& f)
{
    if (!s.order) return false;
    f.o = &parts::order(param(s.order, "order", "tuscan"));
    const double hd = paramNum(s.order, "height", 0) > 0 ? paramNum(s.order, "height", 0) : f.o->height;
    f.Hc = s.entablature ? h / (1 + f.o->entablature / f.o->height) : h;
    f.D = std::clamp(f.Hc / hd, 0.2 * s.m, 3.0 * s.m);
    f.heightD = f.Hc / f.D;
    f.E = s.entablature ? h - f.Hc : 0;
    return f.Hc > 2 * s.m;
}

}  // namespace

bool portico(kit::Kit& k, const Set& s, const Pt& a, const Pt& b, double from, double to, double depth, double z, double h, bool pediment)
{
    OrderFit f;
    if (!fitOrder(s, h, f)) return false;
    const ON_2dVector d = b - a;
    const double L = len2(d);
    if (!(L > 0) || to - from < 3 * f.D) return false;
    const ON_2dVector u = d / L;
    const kit::Place keep = k.place;
    const kit::Place frame = frameOn(a + u * from, u, z);
    const double W = to - from, rt = f.D / 2 * f.o->entasis;
    const double x0 = 0.75 * f.D, x1 = W - 0.75 * f.D;
    // Columns about three and a quarter diameters apart (eustyle), an even number: a gap on the axis for the door.
    int n = std::max(4, int(std::lround((x1 - x0) / (3.25 * f.D))) + 1);
    if (n % 2 == 1) n += 1;
    std::vector<ON_3dPoint> axes;
    for (int i = 0; i < n; ++i) {
        const double x = x0 + (x1 - x0) * i / (n - 1);
        k.place = frame.moved(ON_3dPoint(x, depth, 0));
        parts::column(k, *f.o, f.D, f.heightD, param(s.order, "base", "auto"), false, s.full, s.full ? -1 : 0);
        axes.push_back(ON_3dPoint(x, depth, f.Hc));
    }
    k.place = frame;
    if (s.entablature && f.E > 0) {
        const std::vector<ON_3dPoint> path = {ON_3dPoint(x0 - rt, 0, f.Hc), ON_3dPoint(x0 - rt, depth + rt, f.Hc), ON_3dPoint(x1 + rt, depth + rt, f.Hc),
                                              ON_3dPoint(x1 + rt, 0, f.Hc)};
        const parts::Made e = parts::entablature(k, *f.o, f.D, path, false, false, 2 * rt, s.full, axes, f.E / f.D);
        // the portico's ceiling and roof inside the entablature
        k.group = "trim";
        k.box(ON_3dPoint(x0 - rt + 0.01 * f.D, 0, f.Hc + 0.3 * f.E), ON_3dPoint(x1 + rt - 0.01 * f.D, depth + rt - 0.01 * f.D, f.Hc + 0.92 * f.E));
        double proj = e.dims.count("projection") ? e.dims.at("projection") : 0.5 * f.D;
        if (pediment) {
            k.place = frame.inside(ON_3dPoint((x0 + x1) / 2, depth + rt, f.Hc + f.E), ON_3dVector(1, 0, 0), ON_3dVector(0, 1, 0), ON_3dVector(0, 0, 1));
            parts::pediment(k, *f.o, f.D, (x1 - x0) + 2 * rt + 2 * proj, paramNum(s.pediment, "pitch", 15), depth + rt, s.full);
        }
    } else {
        k.group = "trim";
        k.box(ON_3dPoint(x0 - rt, 0, f.Hc), ON_3dPoint(x1 + rt, depth + rt, f.Hc + 0.3 * s.m));
    }
    k.place = keep;
    return true;
}

bool peristyle(kit::Kit& k, const Set& s, const Ring& ring, const std::vector<Pt>& cols, double z, double h)
{
    OrderFit f;
    if (!fitOrder(s, h, f) || ring.size() < 3) return false;
    const kit::Place keep = k.place;
    std::vector<ON_3dPoint> axes;
    for (const Pt& c : cols) {
        k.place = keep.moved(P3(c, z));
        parts::column(k, *f.o, f.D, f.heightD, param(s.order, "base", "auto"), false, s.full, s.full ? -1 : 0);
        axes.push_back(P3(c, z + f.Hc));
    }
    k.place = keep;
    const double rt = f.D / 2 * f.o->entasis;
    Region grown;
    if (s.entablature && f.E > 0 && offsetRegion(Region{ring, {}}, rt, grown)) {
        std::vector<ON_3dPoint> path;
        for (const Pt& p : grown.outer) path.push_back(P3(p, z + f.Hc));
        parts::entablature(k, *f.o, f.D, path, true, true, 2 * rt, s.full, axes, f.E / f.D);
    }
    return true;
}

void surround(kit::Kit& k, const Set& s, const ON_3dPoint& A, const ON_3dVector& U, const ON_3dVector& N, double u0, double u1, double v0, double v1,
              const std::string& head)
{
    // (arched windows need arched openings: only the straight surround on a building; the arched one stands alone)
    const TypePtr& t = s.surround;
    if (!t) return;
    const double W = u1 - u0, H = v1 - v0;
    if (!(W > 0.4 * s.m) || !(H > 0.6 * s.m)) return;
    const double band = std::clamp(W / 6, 0.1 * s.m, 0.35 * s.m);
    const kit::Place keep = k.place;
    k.place.o = A + U * ((u0 + u1) / 2) + ON_3dVector(0, 0, v0);
    k.place.x = U, k.place.y = N, k.place.z = ON_3dVector(0, 0, 1);
    comp::Values over;
    over.num["module"] = band;
    over.num["width"] = W / band, over.num["height"] = H / band;
    over.text["head"] = head;
    if (s.light && head == "cornice") over.text["head"] = "none";
    comp::buildStyle(*t, over, [&s](double v) { return s.mm(v); }, s.full && !s.light, k);
    k.place = keep;
}

void quoins(kit::Kit& k, const Set& s, const Pt& c, const ON_2dVector& uIn, double z0, double z1)
{
    if (!s.quoins || !(z1 - z0 > 0.5 * s.m)) return;
    const double H = z1 - z0;
    const int n = std::max(1, int(std::lround(H / (0.45 * s.m))));
    const double course = H / n;
    const kit::Place keep = k.place;
    k.place = frameOn(c, uIn, z0);
    comp::Values over;
    over.num["module"] = course;
    over.num["height"] = H / course + 0.01;
    put(k, s, s.quoins, over);
    k.place = keep;
}

void pilaster(kit::Kit& k, const Set& s, const ON_3dPoint& A, const ON_3dVector& U, const ON_3dVector& N, double u, double z0, double z1, double width)
{
    if (!s.pilaster || !(z1 - z0 > 2 * s.m)) return;
    const kit::Place keep = k.place;
    k.place.o = A + U * u + ON_3dVector(0, 0, z0);
    k.place.x = U, k.place.y = N, k.place.z = ON_3dVector(0, 0, 1);
    const parts::Order& o = parts::order(param(s.pilaster, "order", "ionic"));
    const double D = std::min(width, (z1 - z0) / o.height * 1.2);
    parts::column(k, o, D, (z1 - z0) / D, "auto", true, s.full, s.full ? -1 : 0);
    k.place = keep;
}

void corniceRing(kit::Kit& k, const Set& s, const Region& plan, double top, double height, double proj, double wall)
{
    const parts::Order& o = parts::order(param(s.cornice ? s.cornice : s.entablature, "order", "tuscan"));
    std::vector<V2> f = parts::corniceProfile(o, height);
    double p0 = 0;
    for (const V2& q : f) p0 = std::max(p0, q.x);
    if (!(p0 > 0)) return;
    kit::Ring2 sec{{-0.8 * wall, 0}};
    for (const V2& q : f) sec.push_back({q.x * proj / p0, q.y});
    sec.push_back({-0.8 * wall, f.back().y});
    const std::string keep = k.group;
    k.group = "trim";
    auto ring = [&](const Ring& r) {
        std::vector<ON_3dPoint> path;
        for (const Pt& p : r) path.push_back(P3(p, top - height));
        k.sweep(path, true, sec, ON_3dVector(0, 0, 1), true);
    };
    ring(plan.outer);
    for (const Ring& h : plan.holes) ring(h);
    k.group = keep;
}

void balustradeRing(kit::Kit& k, const Set& s, const Region& plan, double z, double height, double inset, double pedestal)
{
    const kit::Place keep = k.place;
    auto ring = [&](const Ring& r) {
        for (size_t i = 0; i < r.size(); ++i) {
            const Pt& a = r[i];
            const Pt& b = r[(i + 1) % r.size()];
            const ON_2dVector d = b - a;
            const double L = len2(d);
            if (!(L > 0.5 * s.m)) continue;
            const ON_2dVector u = d / L;
            k.place = frameOn(a, u, z);
            k.place.o = k.place.o - k.place.y * inset;
            parts::balustrade(k, L, height, pedestal, s.full, s.light);
        }
    };
    ring(plan.outer);
    for (const Ring& h : plan.holes) ring(h);
    k.place = keep;
}

void platform(kit::Kit& k, const Set& s, const Region& g, double z0, double h, bool steps, const Pt& a, const Pt& b, const Pt& at, double width)
{
    const std::string keep = k.group;
    k.group = "stone";
    // the base course (土衬) a little wider, the coping (阶条石) on top
    Region low, top;
    if (offsetRegion(g, 0.06 * s.m, low)) {
        std::vector<kit::Ring2> holes;
        for (const Ring& hr : low.holes) {
            kit::Ring2 q;
            for (const Pt& p : hr) q.push_back({p.x, p.y});
            holes.push_back(q);
        }
        kit::Ring2 out;
        for (const Pt& p : low.outer) out.push_back({p.x, p.y});
        k.extrude(ON_3dPoint(0, 0, z0), ON_3dVector(1, 0, 0), ON_3dVector(0, 1, 0), out, holes, ON_3dVector(0, 0, std::min(0.12 * h, 0.15 * s.m)));
    }
    if (offsetRegion(g, 0.03 * s.m, top)) {
        std::vector<kit::Ring2> holes;
        for (const Ring& hr : top.holes) {
            kit::Ring2 q;
            for (const Pt& p : hr) q.push_back({p.x, p.y});
            holes.push_back(q);
        }
        kit::Ring2 out;
        for (const Pt& p : top.outer) out.push_back({p.x, p.y});
        const double c = std::min(0.2 * h, 0.16 * s.m);
        k.extrude(ON_3dPoint(0, 0, z0 + h - c), ON_3dVector(1, 0, 0), ON_3dVector(0, 1, 0), out, holes, ON_3dVector(0, 0, c));
    }
    if (steps && h > 0.1 * s.m) {
        // Steps out from the platform's edge a -> b at `at`, and sloping side stones.
        const ON_2dVector d = b - a;
        const double L = len2(d);
        if (L > 0) {
            const ON_2dVector u = d / L;
            const kit::Place keepPlace = k.place;
            k.place = frameOn(at, u, z0);
            const int n = std::max(1, int(std::lround(h / (0.15 * s.m))));
            const double r = h / n, tread = 0.32 * s.m;
            for (int i = 0; i < n; ++i) k.box(ON_3dPoint(-width / 2, -0.05 * s.m, i * r), ON_3dPoint(width / 2, (n - i) * tread, (i + 1) * r));
            for (int sx : {-1, 1}) {
                const double x0 = sx < 0 ? -width / 2 - 0.3 * s.m : width / 2, x1 = x0 + 0.3 * s.m;
                k.extrude(ON_3dPoint(x0, 0, 0), ON_3dVector(0, 1, 0), ON_3dVector(0, 0, 1), {{-0.05 * s.m, 0}, {n * tread + 0.1 * s.m, 0}, {-0.05 * s.m, h + 0.02 * s.m}}, {},
                          ON_3dVector(x1 - x0, 0, 0));
            }
            k.place = keepPlace;
        }
    }
    k.group = keep;
}

void post(kit::Kit& k, const Set& s, const Pt& c, double z, double h, double d)
{
    if (!s.post) return;
    const kit::Place keep = k.place;
    k.place = keep.moved(P3(c, z));
    comp::Values over;
    const double M = s.mm(paramNum(s.post, "module", 100));
    over.num["size"] = d / M, over.num["height"] = h / M;
    put(k, s, s.post, over);
    k.place = keep;
}

// ---------------------------------------------------------------- chinese

Gallery gallery(kit::Kit& k, const Set& s, const Ring& ring, const std::vector<Pt>& cols, double z, double h, double columnM)
{
    Gallery g;
    if (!(s.eaveColumn || s.bracket) || ring.size() < 3) return g;
    g.grade = parts::gradeForColumn(columnM);
    const double F = parts::fenMetres(g.grade) * s.m;
    g.fen = F;
    int J = int(paramNum(s.bracket, "jumps", 1));
    double hb = s.bracket ? parts::bracketHeightFen(J) * F : 0;
    const double beam = 30 * F, plate = 15 * F;
    double Hcol = h - hb - plate;
    if (Hcol < 2.2 * s.m && J > 1) J = 1, hb = parts::bracketHeightFen(1) * F, Hcol = h - hb - plate;
    if (Hcol < 2.0 * s.m) return g;
    const kit::Place keep = k.place;
    // columns
    for (const Pt& c : cols) {
        k.place = keep.moved(P3(c, z));
        if (s.eaveColumn) {
            comp::Values over;
            over.num["grade"] = g.grade, over.num["height"] = Hcol / F;
            put(k, s, s.eaveColumn, over);
        } else {
            k.group = "column";
            k.lathe(ON_3dPoint(0, 0, 0), {{18 * F, 0}, {17 * F, Hcol}}, s.full ? 20 : 10);
        }
    }
    k.place = keep;
    // beam and plate round the ring
    auto band = [&](double a0, double a1, double b0, double b1, const char* group, double off) {
        Region r;
        Ring rr = ring;
        if (off != 0 && offsetRegion(Region{ring, {}}, off, r)) rr = r.outer;
        std::vector<ON_3dPoint> path;
        for (const Pt& p : rr) path.push_back(P3(p, z));
        k.group = group;
        k.sweep(path, true, {{a0, b0}, {a1, b0}, {a1, b1}, {a0, b1}}, ON_3dVector(0, 0, 1), true);
    };
    band(-10 * F, 10 * F, Hcol - beam, Hcol, "trim", 0);
    band(-15 * F, 15 * F, Hcol, Hcol + plate, "trim", 0);
    // que-ti on the columns between the corners, either side along the ring
    const size_t n = ring.size();
    if (s.queti && s.full && !s.light)
        for (size_t e = 0; e < n; ++e) {
            const Pt& p = ring[e];
            const Pt& q = ring[(e + 1) % n];
            const ON_2dVector d = q - p;
            const double L = len2(d);
            if (!(L > 0)) continue;
            const ON_2dVector u = d / L;
            std::vector<double> at;
            for (const Pt& c : cols) {
                const ON_2dVector w = c - p;
                const double s0 = w.x * u.x + w.y * u.y, off = std::abs(w.x * u.y - w.y * u.x);
                if (off < 0.05 * s.m && s0 > -0.05 * s.m && s0 < L + 0.05 * s.m) at.push_back(s0);
            }
            std::sort(at.begin(), at.end());
            double clear = L;
            for (size_t i = 0; i + 1 < at.size(); ++i) clear = std::min(clear, at[i + 1] - at[i]);
            for (double s0 : at) {
                if (s0 < 0.1 * s.m || s0 > L - 0.1 * s.m) continue;  // corners: no room either side along one face
                k.place = frameOn(p + u * s0, u, z + Hcol - beam);
                comp::Values over;
                over.num["grade"] = g.grade, over.num["length"] = std::min(90.0, clear / 4 / F);
                put(k, s, s.queti, over);
            }
        }
    // bracket sets on the columns (corner sets on the corners) and one between each pair
    if (s.bracket) {
        const double zs = z + Hcol + plate;
        for (size_t e = 0; e < n; ++e) {
            const Pt& p = ring[e];
            const Pt& q = ring[(e + 1) % n];
            const ON_2dVector d = q - p;
            const double L = len2(d);
            if (!(L > 0)) continue;
            const ON_2dVector u = d / L;
            std::vector<double> at;
            for (const Pt& c : cols) {
                const ON_2dVector w = c - p;
                const double s0 = w.x * u.x + w.y * u.y, off = std::abs(w.x * u.y - w.y * u.x);
                if (off < 0.05 * s.m && s0 > -0.05 * s.m && s0 < L - 0.05 * s.m) at.push_back(s0);
            }
            at.push_back(L);
            std::sort(at.begin(), at.end());
            for (size_t i = 0; i + 1 < at.size(); ++i) {
                const bool corner = at[i] < 0.05 * s.m;
                comp::Values over;
                over.num["grade"] = g.grade, over.num["jumps"] = J;
                over.text["kind"] = corner ? "corner" : "column";
                if (corner) {
                    // the corner set: its frame on the incoming face
                    const Pt& pr = ring[(e + n - 1) % n];
                    const ON_2dVector din = p - pr;
                    const double li = len2(din);
                    if (li > 0) k.place = frameOn(p, din / li, zs);
                } else {
                    k.place = frameOn(p + u * at[i], u, zs);
                }
                put(k, s, s.bracket, over);
                // between: one in the middle of the span
                const double mid = (at[i] + at[i + 1]) / 2;
                if (!s.light && at[i + 1] - at[i] > 70 * F) {
                    k.place = frameOn(p + u * mid, u, zs);
                    over.text["kind"] = "between";
                    put(k, s, s.bracket, over);
                }
            }
        }
        k.place = keep;
        // the eave purlin, out at the sets' reach
        const double reach = parts::bracketReachFen(J) * F;
        band(-5 * F, 5 * F, Hcol + plate + hb - 30 * F, Hcol + plate + hb, "bracket", reach);
        g.reach = reach;
    }
    k.place = keep;
    g.top = z + Hcol + plate + hb;
    g.ok = true;
    return g;
}

double bracketRing(kit::Kit& k, const Set& s, const Region& plan, double z, double bay, double F, double wall)
{
    if (!s.bracket || !(F > 0)) return 0;
    const int J = int(paramNum(s.bracket, "jumps", 1));
    const double hb = parts::bracketHeightFen(J) * F, plate = 15 * F, reach = parts::bracketReachFen(J) * F;
    const kit::Place keep = k.place;
    auto ring = [&](const Ring& r, bool outer) {
        const size_t n = r.size();
        k.place = keep;  // card 49C: the plate, the wall and the purlin are in model coordinates, not in the last set's frame
        std::vector<ON_3dPoint> path;
        for (const Pt& p : r) path.push_back(P3(p, z));
        // the plate on the wall, the wall carried up between the sets (栱眼壁)
        k.group = "trim";
        k.sweep(path, true, {{-wall, 0}, {12 * F, 0}, {12 * F, plate}, {-wall, plate}}, ON_3dVector(0, 0, 1), true);
        k.group = "plaster";
        k.sweep(path, true, {{-wall, plate}, {-0.3 * wall, plate}, {-0.3 * wall, plate + hb - 30 * F}, {-wall, plate + hb - 30 * F}}, ON_3dVector(0, 0, 1), true);
        if (!outer) return;
        for (size_t e = 0; e < n; ++e) {
            const Pt& p = r[e];
            const Pt& q = r[(e + 1) % n];
            const ON_2dVector d = q - p;
            const double L = len2(d);
            if (!(L > 0)) continue;
            const ON_2dVector u = d / L;
            const Pt& pr = r[(e + n - 1) % n];
            ON_2dVector din = p - pr;
            const double li = len2(din);
            const bool convex = li > 0 && (din.x * u.y - din.y * u.x) > 0;
            comp::Values over;
            over.num["jumps"] = J, over.num["grade"] = parts::gradeForColumn(36 * F / s.m);
            if (convex) {
                k.place = frameOn(p, din / li, z + plate);
                over.text["kind"] = "corner";
                put(k, s, s.bracket, over);
            }
            const int nb = std::max(1, int(std::lround(L / bay)));
            for (int j = convex ? 1 : 0; j < 2 * nb; j += s.light ? 2 : 1) {
                const double s0 = L * j / (2 * nb);
                if (s0 < 50 * F || s0 > L - 50 * F) continue;
                k.place = frameOn(p + u * s0, u, z + plate);
                over.text["kind"] = j % 2 == 0 ? "column" : "between";
                put(k, s, s.bracket, over);
            }
        }
        // the eave purlin
        k.place = keep;
        Region g;
        if (offsetRegion(Region{r, {}}, reach, g)) {
            std::vector<ON_3dPoint> pp;
            for (const Pt& p : g.outer) pp.push_back(P3(p, z));
            k.group = "bracket";
            k.sweep(pp, true, {{-5 * F, plate + hb - 30 * F}, {5 * F, plate + hb - 30 * F}, {5 * F, plate + hb}, {-5 * F, plate + hb}}, ON_3dVector(0, 0, 1), true);
        }
    };
    ring(plan.outer, true);
    for (const Ring& h : plan.holes) ring(h, false);
    k.place = keep;
    return plate + hb;
}

void roofDress(kit::Kit& k, const Set& s, const roof::Result& rr, double F, double pitch, double fascia, bool corners)
{
    if (!rr.ok) return;
    if (!(F > 0)) F = 0.012 * s.m;
    const std::string keep = k.group;
    k.group = "tile";
    if (s.tiles && s.full) {
        const double pr = std::max(0.24 * s.m, 20 * F) * (s.light ? 1.6 : 1.0), r = 0.28 * pr / (s.light ? 1.6 : 1.0);
        for (const roof::Face& f : rr.faces)
            if (f.kind == roof::FaceKind::Slope && f.holes.empty()) parts::tileRolls(k, f.outer, f.normal, f.downhill, pr, r, rr.liftedCorners > 0);
    }
    if (s.tiles) {
        const double w = std::max(0.32 * s.m, 24 * F);
        for (const ON_Line& l : rr.ridges) parts::ridge(k, l.from, l.to, w, 1.3 * w, "main", s.full);
        for (const ON_Line& l : rr.hips) {
            const ON_3dPoint lo = l.from.z < l.to.z ? l.from : l.to, hi = l.from.z < l.to.z ? l.to : l.from;
            parts::ridge(k, lo, hi, 0.7 * w, 0.8 * w, "hip", s.full);
        }
        // the gables' rakes (歇山 and gable roofs)
        for (const roof::Face& f : rr.faces) {
            if (f.kind != roof::FaceKind::Gable) continue;
            const size_t n = f.outer.size();
            for (size_t i = 0; i < n; ++i) {
                const ON_3dPoint& a = f.outer[i];
                const ON_3dPoint& b = f.outer[(i + 1) % n];
                if (std::abs(a.z - b.z) < 0.05 * s.m || std::min(a.z, b.z) < rr.eaveZ + 0.1 * s.m) continue;
                parts::ridge(k, a.z < b.z ? a : b, a.z < b.z ? b : a, 0.6 * w, 0.7 * w, "hip", s.full);
            }
        }
    }
    if (corners && (s.corner || s.tiles)) {
        // upturned corners at every hip's foot that is an eave corner
        for (const ON_Line& l : rr.hips) {
            const ON_3dPoint P = l.from.z < l.to.z ? l.from : l.to;
            std::vector<ON_3dPoint> others;
            for (const ON_Line& e : rr.eaves) {
                if (e.from.DistanceTo(P) < 1e-3 * s.m) others.push_back(e.to);
                else if (e.to.DistanceTo(P) < 1e-3 * s.m) others.push_back(e.from);
            }
            if (others.size() != 2) continue;
            ON_3dVector d1 = P - others[0], d2 = P - others[1];
            const double l1 = d1.Length(), l2 = d2.Length();
            if (!(l1 > 0) || !(l2 > 0)) continue;
            const double reach = std::min({0.3 * std::min(l1, l2), 3.2 * s.m, std::max(1.2 * s.m, 260 * F)});
            const double lift = 0.17 * reach, push = 0.12 * reach;
            // The roof turned up by itself (cornerLift): only the corner beam's end, a small upturn past the corner.
            if (rr.liftedCorners > 0) parts::flyingCorner(k, P, d1, d2, reach, 0.25 * lift, push, std::max(fascia, 0.12 * s.m), pitch, s.full, false);
            else parts::flyingCorner(k, P, d1, d2, reach, lift, push, std::max(fascia, 0.12 * s.m), pitch, s.full);
        }
    }
    k.group = keep;
}

void cornerLift(const Set& s, roof::Params& p, double F)
{
    if (!(s.corner || s.tiles)) return;
    if (!(F > 0)) F = 0.012 * s.m;
    // Along each eave from the corner (the type's eaves lift over about the last bay), up about a sixth of that and out
    // a tenth (the user saw the corner as a flat plate laid over a straight roof corner, 2026-12-16).
    p.cornerReach = std::min(4.2 * s.m, std::max(2.0 * s.m, 320 * F));
    p.cornerLift = 0.16 * p.cornerReach;
    p.cornerPush = 0.1 * p.cornerReach;
}

// ---------------------------------------------------------------- card 49C: extras

bool hasExtras(const Set& s) { return s.buttress || s.pinnacle || s.rose || s.gableWall || s.dome || s.iwan || s.fins || s.spire; }

namespace {

ON_2dVector leftOf(const ON_2dVector& u) { return ON_2dVector(-u.y, u.x); }

double segDistance(const Pt& p, const Pt& a, const Pt& b)
{
    const ON_2dVector d = b - a;
    const double l2 = d.x * d.x + d.y * d.y;
    const ON_2dVector pa = p - a;
    const double t = l2 > 0 ? std::clamp((pa.x * d.x + pa.y * d.y) / l2, 0.0, 1.0) : 0.0;
    return len2(p - (a + d * t));
}

// The middle of a ring's bounding box and its smaller side.
Pt middleOf(const Ring& r, double& small)
{
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    for (const Pt& p : r) x0 = std::min(x0, p.x), y0 = std::min(y0, p.y), x1 = std::max(x1, p.x), y1 = std::max(y1, p.y);
    small = std::min(x1 - x0, y1 - y0);
    return Pt((x0 + x1) / 2, (y0 + y1) / 2);
}

}  // namespace

void extras(kit::Kit& k, const Set& s, const Extras& e)
{
    const kit::Place keep = k.place;
    const std::string keepGroup = k.group;
    const double m = s.m;
    const size_t nb = e.base.size();
    // Buttresses and fins at the bay lines of every facade of the ground storey.
    if ((s.buttress || s.fins) && nb >= 3) {
        for (size_t i = 0; i < nb; ++i) {
            const double top = i < e.edgeTop.size() ? e.edgeTop[i] : e.wallTop;
            const bool toRoof = top >= e.wallTop - 1e-6 * m;
            const double Hw = top - e.z0;
            const Pt& a = e.base[i];
            const ON_2dVector d = e.base[(i + 1) % nb] - a;
            const double L = len2(d);
            if (!(L > 3 * m)) continue;
            const ON_2dVector u = d / L;
            const int n = std::max(1, e.bays ? e.bays(L) : int(std::lround(L / (4 * m))));
            if (s.buttress && Hw > 2 * m) {
                const double M = s.mm(paramNum(s.buttress, "module", 300));
                const double w = std::clamp(0.13 * L / n, 0.45 * m, 1.0 * m), dep = std::clamp(0.1 * Hw, 0.7 * m, 2.0 * m);
                for (int j = 1; j < n; ++j) {
                    k.place = frameOn(a + u * (L * j / n), u, e.z0);
                    comp::Values over;
                    over.num["height"] = 0.9 * Hw / M, over.num["width"] = w / M, over.num["depth"] = dep / M;
                    over.num["stages"] = Hw > 9 * m ? 3 : 2;
                    over.num["pinnacle"] = s.pinnacle || paramNum(s.buttress, "pinnacle", 1) != 0 ? 1 : 0;
                    put(k, s, s.buttress, over);
                }
            }
            if (s.fins && top - e.zBody > 2 * m) {
                // Art Deco piers: a fin on every bay line (and the ends), rising past the parapet, higher towards the middle.
                k.group = "trim";
                const double fw = 0.42 * m, fd = 0.4 * m, finTop = top + (e.flat || !toRoof ? e.parapet : 0) + 0.25 * m;
                for (int j = 0; j <= n; ++j) {
                    k.place = frameOn(a + u * (L * j / n), u, e.zBody);
                    const int fromMid = std::abs(2 * j - n);
                    const double rise = std::max(0, 2 - fromMid / 2) * 0.6 * m;
                    const double x0 = j == 0 ? 0 : j == n ? -fw : -fw / 2;
                    k.box(ON_3dPoint(x0, 0, 0), ON_3dPoint(x0 + fw, fd, finTop + rise - e.zBody));
                }
            }
        }
    }
    const Ring& tr = e.top.outer;
    const size_t nt = tr.size();
    // On a flat roof: pinnacles on the corners, a dome or a spire.
    if (e.flat && nt >= 3) {
        if (s.pinnacle && !s.buttress) {
            const double M = s.mm(paramNum(s.pinnacle, "module", 300));
            for (size_t i = 0; i < nt; ++i) {
                const ON_2dVector a = tr[i] - tr[(i + nt - 1) % nt], b = tr[(i + 1) % nt] - tr[i];
                const double la = len2(a), lb = len2(b);
                if (!(la > 0) || !(lb > 0) || a.x * b.y - a.y * b.x <= 0) continue;
                ON_2dVector in = leftOf(a / la) + leftOf(b / lb);
                in = in / std::max(1e-9, len2(in));
                k.place = keep.moved(P3(tr[i] + in * (0.45 * m), e.roofZ + e.parapet));
                comp::Values over;
                over.num["width"] = 0.7 * m / M, over.num["height"] = 3.2 * m / M;
                put(k, s, s.pinnacle, over);
            }
        }
        if (s.dome || s.spire) {
            double small = 0;
            Pt c = middleOf(tr, small);
            double room = small;
            const std::vector<Ring>& holes = e.top.holes.empty() ? e.baseHoles : e.top.holes;
            if (!holes.empty() && nb >= 3) {
                // a ring building: over the middle of its entrance wing
                const size_t ei = e.entrance >= 0 && size_t(e.entrance) < nb ? size_t(e.entrance) : 0;
                const Pt a = e.base[ei];
                const ON_2dVector d = e.base[(ei + 1) % nb] - a;
                const double L = len2(d);
                const Pt mid = a + d * 0.5;
                double depth = 1e300;
                for (const Ring& h : holes)
                    for (size_t j = 0; j < h.size(); ++j) depth = std::min(depth, segDistance(mid, h[j], h[(j + 1) % h.size()]));
                if (!(depth < 1e299) || !(L > 0)) depth = 0;
                c = mid + leftOf(d / std::max(L, 1e-9)) * (depth / 2);
                room = depth;
            }
            if (room > 3 * m && s.dome) {
                const double M = s.mm(paramNum(s.dome, "module", 300));
                const double R = std::clamp(0.34 * room, 1.5 * m, 14 * m);
                k.place = keep.moved(P3(c, e.roofZ));
                comp::Values over;
                over.num["radius"] = R / M, over.num["drum"] = 0.45 * R / M;
                put(k, s, s.dome, over);
            } else if (room > 3 * m && s.spire) {
                const double M = s.mm(paramNum(s.spire, "module", 100));
                const double B = std::clamp(0.36 * room, 2.5 * m, 16 * m);
                k.place = keep.moved(P3(c, e.roofZ));
                comp::Values over;
                over.num["base"] = B / M, over.num["height"] = 2.6 * B / M;
                put(k, s, s.spire, over);
            }
        }
    }
    // Over the gables: stepped gable walls, rose windows.
    if (!e.flat && nt >= 3 && (s.gableWall || s.rose)) {
        const double tp = std::tan(std::clamp(e.pitch, 5.0, 75.0) * ON_PI / 180);
        for (int gi : e.gables) {
            if (gi < 0 || size_t(gi) >= nt) continue;
            const Pt& a = tr[size_t(gi)];
            const ON_2dVector d = tr[(size_t(gi) + 1) % nt] - a;
            const double L = len2(d);
            if (!(L > 2 * m)) continue;
            const ON_2dVector u = d / L, out(u.y, -u.x);
            const Pt mid = a + d * 0.5;
            const double hg = (L / 2 + e.overhang) * tp;  // the gable's height over the eaves
            if (s.gableWall && e.eaveZ - e.z0 > 1 * m) {
                const double M = s.mm(paramNum(s.gableWall, "module", 100));
                const double t = paramNum(s.gableWall, "thickness", 3.6) * M;
                k.place = frameOn(mid + out * std::max(t / 2, e.overhang - t / 2), u, e.z0);
                comp::Values over;
                over.num["length"] = (L + 2 * e.overhang + 0.2 * m) / M, over.num["height"] = (e.eaveZ - e.z0) / M;
                over.num["pitch"] = std::clamp(e.pitch, 10.0, 45.0);
                put(k, s, s.gableWall, over);
            }
            if (s.rose) {
                const double M = s.mm(paramNum(s.rose, "module", 300));
                // the gable triangle's inscribed circle; the window's square stone panel kept inside it
                const double b = L + 2 * e.overhang, rin = b * hg / (b + 2 * std::sqrt(b * b / 4 + hg * hg));
                const double R = rin / 1.45 - 1.2 * M;
                if (R > 0.6 * m) {
                    const double zc = e.eaveZ + rin;
                    k.place = frameOn(mid + out * (e.overhang + 0.12 * m), u, zc - R - 0.6 * M);
                    comp::Values over;
                    over.num["radius"] = R / M;
                    put(k, s, s.rose, over);
                }
            }
        }
    }
    // An iwan portal at the entrance, rising over the roof line.
    if (s.iwan && nb >= 3 && e.entrance >= 0 && size_t(e.entrance) < nb) {
        const Pt& a = e.base[size_t(e.entrance)];
        const ON_2dVector d = e.base[(size_t(e.entrance) + 1) % nb] - a;
        const double L = len2(d);
        const double Hw = e.wallTop - e.z0;
        const double W = std::min(0.34 * L, 14 * m);
        if (W > 2.5 * m && Hw > 2 * m) {
            const double M = s.mm(paramNum(s.iwan, "module", 300));
            const ON_2dVector u = d / L;
            const double H = std::clamp(Hw + (e.flat ? e.parapet : 0) + 1.5 * m, 1.2 * W, 2.0 * W);
            k.place = frameOn(a + d * 0.5 + ON_2dVector(u.y, -u.x) * (0.05 * m), u, e.z0);
            comp::Values over;
            over.num["width"] = W / M, over.num["height"] = H / M, over.num["depth"] = 0.45 * W / M, over.num["frame"] = 0.13 * W / M;
            put(k, s, s.iwan, over);
        }
    }
    k.place = keep;
    k.group = keepGroup;
}

}  // namespace dn::arch::building::styled

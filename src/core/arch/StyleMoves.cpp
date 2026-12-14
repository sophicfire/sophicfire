// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 65B: an architectural style's signature moves (StyleMoves.h): the library, the mass and plan moves, the shared
// helpers and the run round Building Rules (Rules::moves). Our own methods, written from the general way each move is
// made, never from a work's shape or dimensions.
#include "core/arch/StyleMoves.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <mutex>
#include <sstream>

#include "core/FormStyle.h"
#include "core/Interrupt.h"
#include "core/arch/DesignMoves.h"  // card 74B: a design move named in the moves layer
#include "core/arch/MassForm.h"
#include "core/arch/MassOps.h"
#include "core/arch/StyleMovesImpl.h"
#include "core/arch/StyleMovesRegion.h"

namespace dn::arch::moves {

const char* const kArchPrefix = "arch:";

namespace impl {

namespace urban = dn::urban;
using dn::form::MoveContext;
using dn::form::MoveExpansion;
using dn::form::MoveKind;

std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.6g", std::fabs(v) < 1e-12 ? 0.0 : v);
    return b;
}

std::string metresText(double v, double m) { return num(std::round(v / (m > 0 ? m : 1) * 100) / 100) + " m"; }

namespace {

std::string lower(std::string s)
{
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

std::vector<std::string> tokens(std::string s)
{
    for (char& c : s)
        if (c == ',' || c == ';' || c == '/' || c == '+') c = ' ';
    std::istringstream is(s);
    std::vector<std::string> out;
    for (std::string w; is >> w;) out.push_back(w);
    return out;
}

double len(const ON_2dVector& v) { return std::sqrt(v.x * v.x + v.y * v.y); }
double cross(const ON_2dVector& a, const ON_2dVector& b) { return a.x * b.y - a.y * b.x; }

}  // namespace

const Work* workOf(const MoveContext& c) { return dynamic_cast<const Work*>(c.carried.get()); }

std::shared_ptr<Work> edit(const MoveContext& c)
{
    const Work* w = workOf(c);
    return w ? std::make_shared<Work>(*w) : std::make_shared<Work>();
}

double value(const Json& mv, const char* key, double fallback, double lo, double hi)
{
    const Json* v = mv.get(key);
    const double x = v && v->isNumber() ? v->n : fallback;
    return std::clamp(x, lo, hi);
}

double metres(const Json& mv, const char* key, double fallback, double lo, double hi, double m) { return value(mv, key, fallback, lo, hi) * m; }

std::string word(const Json& mv, const char* key, const std::string& fallback)
{
    const Json* v = mv.get(key);
    return v && v->isString() && !v->s.empty() ? lower(v->s) : fallback;
}

urban::Obb boxOf(const Region& plan) { return urban::orientedBox(plan.outer); }

std::vector<Facade> facadesOf(const Region& plan, double m)
{
    std::vector<Facade> out;
    std::vector<Ring> rings{plan.outer};
    for (const Ring& h : plan.holes) rings.push_back(h);
    for (size_t ri = 0; ri < rings.size(); ++ri) {
        Ring r = urban::simplify(rings[ri], 0.002 * m);
        const size_t k = r.size();
        if (k < 3) continue;
        // Start at a sharp corner (a smooth ring at its first point), then gather edges while they keep to the run's way.
        size_t start = 0;
        for (size_t i = 0; i < k; ++i) {
            ON_2dVector e0 = r[i] - r[(i + k - 1) % k], e1 = r[(i + 1) % k] - r[i];
            const double l0 = len(e0), l1 = len(e1);
            if (l0 <= 0 || l1 <= 0) continue;
            if (std::fabs(std::asin(std::clamp(cross(e0, e1) / (l0 * l1), -1.0, 1.0))) > 0.35 || e0 * e1 < 0) {
                start = i;
                break;
            }
        }
        std::vector<std::pair<size_t, size_t>> runs;  // vertex indices (from, to) round the ring
        size_t i = 0;
        while (i < k) {
            const size_t a = (start + i) % k;
            size_t j = i + 1;
            const Pt pa = r[a];
            ON_2dVector d0 = r[(start + j) % k] - pa;
            while (j < k) {
                const Pt pn = r[(start + j + 1) % k];
                ON_2dVector chord = pn - pa, e = pn - r[(start + j) % k];
                const double lc = len(chord), le = len(e);
                if (lc <= 0 || le <= 0) break;
                // the next edge turns little against this run's direction and the chord stays near the first edge's way
                const double turn = std::fabs(std::asin(std::clamp(cross(d0, e) / (len(d0) * le), -1.0, 1.0)));
                if (turn > 0.17 || d0 * e < 0) break;
                // the points stay close to the chord (a run's sag at most 2 % of it and 0.4 m)
                double sag = 0;
                for (size_t q = i + 1; q <= j; ++q) sag = std::max(sag, urban::distToSegment(r[(start + q) % k], pa, pn));
                if (sag > std::min(0.02 * lc, 0.4 * m)) break;
                ++j;
            }
            runs.push_back({a, (start + j) % k});
            i = j;
        }
        std::vector<Facade> fs;
        for (const auto& [ia, ib] : runs) {
            Facade f;
            f.a = r[ia], f.b = r[ib];
            ON_2dVector e = f.b - f.a;
            f.length = len(e);
            if (f.length < 0.05 * m) continue;
            f.x = e / f.length;
            f.n = ON_2dVector(f.x.y, -f.x.x);
            f.bearing = bld::bearing(f.n);
            f.ring = int(ri);
            fs.push_back(f);
        }
        for (size_t q = 0; q < fs.size(); ++q) {
            const Facade& prev = fs[(q + fs.size() - 1) % fs.size()];
            const Facade& next = fs[(q + 1) % fs.size()];
            fs[q].convexStart = cross(prev.x, fs[q].x) > 1e-9;
            fs[q].convexEnd = cross(fs[q].x, next.x) > 1e-9;
            fs[q].index = int(out.size() + q);
        }
        out.insert(out.end(), fs.begin(), fs.end());
    }
    return out;
}

bool facadeOn(const Facade& f, const std::string& on, const Region& plan, const ON_2dVector& facing)
{
    const std::vector<std::string> ws = tokens(on.empty() ? "all" : on);
    const urban::Obb b = boxOf(plan);
    const bool alongLong = std::fabs(f.x * b.u) > 0.7;
    const bool elongated = b.hu > 1.08 * b.hv;
    ON_2dVector front = facing;
    if (!(len(front) > 0)) front = ON_2dVector(0, -1);  // the south
    else front = front / len(front);
    for (const std::string& w0 : ws) {
        const std::string w = lower(w0);
        if (w == "all") return true;
        if (w == "court" && f.ring > 0) return true;
        if (w == "street" && f.ring == 0) return true;
        if (w == "long" && f.ring == 0 && (alongLong || !elongated)) return true;
        if ((w == "short" || w == "ends") && f.ring == 0 && (!alongLong || !elongated)) return true;
        if (w == "front" && f.ring == 0 && f.n * front > 0.6) return true;
        if (w == "back" && f.ring == 0 && f.n * front < -0.6) return true;
        if (w == "sides" && f.ring == 0 && std::fabs(f.n * front) <= 0.6) return true;
        static const std::set<std::string> compass{"n", "ne", "e", "se", "s", "sw", "w", "nw"};
        if (compass.count(w) && f.ring == 0 && bld::onSides(w, f.bearing)) return true;
    }
    return false;
}

std::vector<Facade> facadesOn(const Region& plan, const std::string& on, const ON_2dVector& facing, double m)
{
    std::vector<Facade> out;
    for (const Facade& f : facadesOf(plan, m))
        if (facadeOn(f, on, plan, facing)) out.push_back(f);
    return out;
}

std::vector<int> levelsOf(const std::string& levels, int n)
{
    std::vector<int> out;
    if (n <= 0) return out;
    const std::string l = lower(levels.empty() ? "all" : levels);
    auto range = [&](int a, int b) {
        for (int i = std::max(0, a); i <= std::min(n - 1, b); ++i) out.push_back(i);
    };
    if (l == "all") range(0, n - 1);
    else if (l == "ground") range(0, 0);
    else if (l == "top") range(n - 1, n - 1);
    else if (l == "upper") range(n > 1 ? 1 : 0, n - 1);
    else if (l == "lower") range(0, std::max(0, std::min(1, n - 2)));
    else if (l == "middle") range(n / 3, std::max(n / 3, (2 * n) / 3 - (n > 2 ? 1 : 0)));
    else if (l == "below_top") range(0, std::max(0, n - 2));
    else {
        const size_t dash = l.find('-');
        const int a = std::atoi(l.substr(0, dash).c_str());
        const int b = dash == std::string::npos ? a : std::atoi(l.substr(dash + 1).c_str());
        if (a >= 1) range(a - 1, (b >= a ? b : a) - 1);
        if (out.empty()) range(0, n - 1);
    }
    return out;
}

std::shared_ptr<bld::Piece> piece(bld::Part part, int storey, const std::string& kind, ON_Brep* brep, const std::string& fn)
{
    auto p = std::make_shared<bld::Piece>();
    p->part = part, p->storey = storey, p->kind = kind, p->function = fn;
    p->brep.reset(brep);
    if (brep) p->faces = bld::facesByNormals(*brep);
    return p;
}

std::string functionOf(const Work& w, int storey)
{
    if (!w.base) return {};
    if (storey >= 0 && size_t(storey) < w.base->storeys.size()) return w.base->storeys[size_t(storey)].function;
    return w.base->function;
}

void add(Work& w, bld::Part part, int storey, const std::string& kind, ON_Brep* brep)
{
    if (!brep) return;
    if (brep->m_F.Count() == 0) {
        delete brep;
        return;
    }
    w.pieces.push_back(piece(part, storey, kind, brep, functionOf(w, storey)));
}

int strip(Work& w, int storey, const std::vector<Facade>& fs, double band, bool walls, const std::function<bool(const ON_BoundingBox&, bool wall)>& take)
{
    int taken = 0;
    std::vector<std::shared_ptr<const bld::Piece>> kept;
    for (const auto& p : w.pieces) {
        // card 74D: columns stay (a roof slab's or the pilotis' columns standing near a facade are no part of its wall:
        // a facade rebuilt beside them took them away and left the slab floating)
        const bool candidate = p && p->brep && p->storey == storey &&
                               ((walls && p->part == bld::Part::Wall && p->kind != "column") || p->part == bld::Part::Glass || p->part == bld::Part::Frame ||
                                p->part == bld::Part::Balcony);
        if (!candidate) {
            kept.push_back(p);
            continue;
        }
        const double out = p->part == bld::Part::Balcony ? band + 2.2 * w.m : band;
        // The brep's pieces (faces joined by shared edges): a closed piece standing on a facade goes whole, so what is
        // left stays closed; a piece reaching round several facades loses only its faces on them.
        const ON_Brep& br = *p->brep;
        const int nf = br.m_F.Count();
        std::vector<int> comp(static_cast<size_t>(nf));
        for (int fi = 0; fi < nf; ++fi) comp[size_t(fi)] = fi;
        std::function<int(int)> root = [&](int x) { return comp[size_t(x)] == x ? x : comp[size_t(x)] = root(comp[size_t(x)]); };
        for (int ei = 0; ei < br.m_E.Count(); ++ei) {
            const ON_BrepEdge& e = br.m_E[ei];
            int first = -1;
            for (int k = 0; k < e.m_ti.Count(); ++k) {
                const int f = br.m_T[e.m_ti[k]].FaceIndexOf();
                if (f < 0) continue;
                if (first < 0) first = f;
                else comp[size_t(root(f))] = root(first);
            }
        }
        std::map<int, ON_BoundingBox> boxes;
        std::vector<ON_BoundingBox> fbox(static_cast<size_t>(nf));
        for (int fi = 0; fi < nf; ++fi) fbox[size_t(fi)] = br.m_F[fi].BoundingBox(), boxes[root(fi)].Union(fbox[size_t(fi)]);
        // Within the band, its edge included to a millionth of a metre: a face exactly `band` off the facade (a window's
        // side 1 m from the next facade with a 1 m band) is on it in metres and millimetres alike.
        const double eps = 1e-6 * w.m;
        auto onFacade = [&](const ON_3dPoint& c) {
            for (const Facade& f : fs) {
                const ON_2dVector v(c.x - f.a.x, c.y - f.a.y);
                const double s = v * f.x, d = v * f.n;
                if (s > -band - eps && s < f.length + band + eps && d > -band - eps && d < out + eps) return true;
            }
            return false;
        };
        // A piece reaching round several facades (a base, a ring of walls) goes whole when most of its faces stand on the
        // named facades, else stays whole: never cut open.
        std::map<int, std::pair<int, int>> share;  // component: faces on the facades, faces
        for (int fi = 0; fi < nf; ++fi) {
            auto& sh = share[root(fi)];
            sh.first += onFacade(fbox[size_t(fi)].Center()), ++sh.second;
        }
        std::vector<int> keep;
        for (int fi = 0; fi < nf; ++fi) {
            const int r = root(fi);
            const ON_BoundingBox& cb = boxes[r];
            // card 74C2: a facade region's pieces only where `take` says (the rest kept)
            const bool on = (onFacade(cb.Center()) || 2 * share[r].first > share[r].second) && (!take || take(cb, p->part == bld::Part::Wall));
            if (!on) keep.push_back(fi);
        }
        const int removed = p->brep->m_F.Count() - int(keep.size());
        if (removed == 0) {
            kept.push_back(p);
            continue;
        }
        taken += removed;
        if (keep.empty()) continue;
        ON_Brep* nb = p->brep->DuplicateFaces(int(keep.size()), keep.data(), false);
        if (!nb) continue;
        auto q = std::make_shared<bld::Piece>();
        q->part = p->part, q->storey = p->storey, q->function = p->function, q->kind = p->kind, q->area = p->area, q->unit = p->unit;
        q->record = p->record;
        q->brep.reset(nb);
        for (int fi : keep)
            if (size_t(fi) < p->faces.size()) q->faces.push_back(p->faces[size_t(fi)]);
        if (q->faces.size() != size_t(nb->m_F.Count())) q->faces = bld::facesByNormals(*nb);
        kept.push_back(q);
    }
    w.pieces = std::move(kept);
    return taken;
}

int stripRoof(Work& w, const std::set<std::string>& kinds)
{
    int n = 0;
    std::vector<std::shared_ptr<const bld::Piece>> kept;
    for (const auto& p : w.pieces) {
        if (p && p->part == bld::Part::Roof && (kinds.empty() || kinds.count(p->kind))) {
            ++n;
            continue;
        }
        kept.push_back(p);
    }
    w.pieces = std::move(kept);
    return n;
}

double topOf(const Work& w)
{
    if (!w.base || w.base->storeys.empty()) return 0;
    const bld::Storey& s = w.base->storeys.back();
    return s.z + s.height;
}

double footOf(const Work& w) { return w.base && !w.base->storeys.empty() ? w.base->storeys.front().z : 0; }

Ring rectRing(double s0, double s1, double z0, double z1) { return {Pt(s0, z0), Pt(s1, z0), Pt(s1, z1), Pt(s0, z1)}; }

Ring roundRing(double cs, double cz, double r, int k)
{
    Ring out;
    for (int i = 0; i < k; ++i) {
        const double a = 2 * ON_PI * i / k;
        out.push_back(Pt(cs + r * std::cos(a), cz + r * std::sin(a)));
    }
    return out;
}

Ring archRing(double s0, double s1, double z0, double springing, int k)
{
    Ring out{Pt(s0, z0), Pt(s1, z0), Pt(s1, springing)};
    const double r = (s1 - s0) / 2, c = (s0 + s1) / 2;
    for (int i = 1; i < k; ++i) {
        const double a = ON_PI * i / k;
        out.push_back(Pt(c + r * std::cos(a), springing + r * std::sin(a)));
    }
    out.push_back(Pt(s0, springing));
    return out;
}

namespace {
ON_Plane facadePlane(const Facade& f, double z0, double d = 0)
{
    const ON_3dPoint o = f.at(0, z0, d);
    ON_Plane pl(o, ON_3dVector(f.x.x, f.x.y, 0), ON_3dVector::ZAxis);
    return pl;
}
}  // namespace

void wallWithOpenings(Work& w, int storey, const Facade& f, double z0, double h, double t, const std::vector<Opening>& ops, double reveal, const std::string& kind)
{
    const double s0 = 0, s1 = f.length - (f.convexEnd ? t : 0);
    if (s1 - s0 < 0.05 * w.m || h <= 0) return;
    std::vector<Ring> holes;
    for (const Opening& o : ops) {
        if (o.poly.size() < 3) continue;
        bool inside = true;
        for (const Pt& p : o.poly) inside = inside && p.x > s0 + 0.01 * w.m && p.x < s1 - 0.01 * w.m && p.y > 0.01 * w.m && p.y < h - 0.01 * w.m;
        if (inside) holes.push_back(o.poly);
    }
    auto* wall = ON_Brep::New();
    bld::appendPrism(*wall, facadePlane(f, z0), rectRing(s0, s1, 0, h), holes, ON_3dVector(-f.n.x * t, -f.n.y * t, 0));
    add(w, bld::Part::Wall, storey, kind, wall);
    auto* glass = ON_Brep::New();
    const double gt = 0.03 * w.m;
    for (const Opening& o : ops) {
        if (!o.glass || o.poly.size() < 3) continue;
        bool inside = true;
        for (const Pt& p : o.poly) inside = inside && p.x > s0 + 0.01 * w.m && p.x < s1 - 0.01 * w.m && p.y > 0.01 * w.m && p.y < h - 0.01 * w.m;
        if (!inside) continue;
        const double r = std::clamp(o.reveal >= 0 ? o.reveal : reveal, 0.0, std::max(0.0, t - gt));
        bld::appendPrism(*glass, facadePlane(f, z0, -r), o.poly, {}, ON_3dVector(-f.n.x * gt, -f.n.y * gt, 0));
    }
    add(w, bld::Part::Glass, storey, "glass", glass);
}

std::vector<std::array<double, 4>> glassOn(const Work& w, int storey, const Facade& f, double z0, double h)
{
    std::vector<std::array<double, 4>> out;
    const double band = 0.9 * w.m;
    for (const auto& p : w.pieces) {
        if (!p || !p->brep || p->part != bld::Part::Glass || p->storey != storey) continue;
        for (int fi = 0; fi < p->brep->m_F.Count(); ++fi) {
            const ON_BoundingBox bb = p->brep->m_F[fi].BoundingBox();
            const ON_3dPoint c = bb.Center();
            const ON_2dVector v(c.x - f.a.x, c.y - f.a.y);
            const double d = v * f.n, s = v * f.x;
            if (d < -band || d > band || s < -band || s > f.length + band) continue;
            double lo = 1e300, hi = -1e300;
            for (int k = 0; k < 8; ++k) {
                const ON_3dPoint q = bb.Corner(k & 1, (k >> 1) & 1, (k >> 2) & 1);
                const double sq = ON_2dVector(q.x - f.a.x, q.y - f.a.y) * f.x;
                lo = std::min(lo, sq), hi = std::max(hi, sq);
            }
            if (hi - lo < 0.05 * w.m && bb.m_max.z - bb.m_min.z < 0.05 * w.m) continue;
            out.push_back({lo, hi, std::max(0.0, bb.m_min.z - z0), std::min(h, bb.m_max.z - z0)});
        }
    }
    return out;
}

std::vector<std::pair<double, double>> without(double L, std::vector<std::pair<double, double>> cut)
{
    std::sort(cut.begin(), cut.end());
    std::vector<std::pair<double, double>> out;
    double at = 0;
    for (const auto& [a, b] : cut) {
        if (b <= at) continue;
        if (a > at) out.push_back({at, std::min(a, L)});
        at = std::max(at, b);
        if (at >= L) break;
    }
    if (at < L) out.push_back({at, L});
    return out;
}

void boxOn(ON_Brep& b, const Facade& f, double s0, double s1, double z0, double z1, double d0, double d1)
{
    if (s1 - s0 <= 0 || z1 - z0 <= 0 || std::fabs(d1 - d0) <= 0) return;
    bld::appendBox(b, f.at(s0, z0, d0), ON_3dVector(f.x.x, f.x.y, 0) * (s1 - s0), ON_3dVector(0, 0, z1 - z0), ON_3dVector(f.n.x, f.n.y, 0) * (d1 - d0));
}

void ledgeOn(ON_Brep& b, const Facade& f, double s0, double s1, double z, double out)
{
    // thin closed plates and marks (the building's pieces stay closed solids), as thick as 0.4 of how far they stand out
    boxOn(b, f, s0, s1, z - out * 0.4, z, 0, out);
}

void finOn(ON_Brep& b, const Facade& f, double s, double z0, double z1, double out) { boxOn(b, f, s, s + out * 0.4, z0, z1, 0, out); }

void dotOn(ON_Brep& b, const Facade& f, double cs, double cz, double size, double d)
{
    const double h = size / 2;
    boxOn(b, f, cs - h, cs + h, cz - h, cz + h, 0, std::max(d, 0.1 * size));
}

ON_Brep* slab(const Region& g, double z, double h)
{
    ON_Plane pl = ON_Plane::World_xy;
    pl.origin = ON_3dPoint(0, 0, z);
    pl.UpdateEquation();
    auto* b = ON_Brep::New();
    if (bld::appendPrism(*b, pl, g.outer, g.holes, ON_3dVector(0, 0, h)) == 0) {
        delete b;
        return nullptr;
    }
    return b;
}

ON_Brep* prismUp(const Ring& r, double z, double h) { return slab(Region{r, {}}, z, h); }

namespace {

MoveKind kindFrom(const char* op, const char* what, const char* zh, Body body, bool onBuilding)
{
    MoveKind k;
    k.op = op, k.what = what, k.whatZh = zh, k.arch = true;
    k.translate = [body, onBuilding, op = std::string(op)](const MoveContext& c) {
        MoveExpansion e;
        const Work* w0 = workOf(c);
        if (!w0) {
            e.gap = "an architectural style move runs on a building (Building Rules runs it; ArchStyle, ArchMove, arch.building)";
            return e;
        }
        if (onBuilding && !w0->base) {
            e.gap = "no building yet (a move on the building runs after Building Rules made it)";
            return e;
        }
        auto w = std::make_shared<Work>(*w0);
        std::vector<std::string> notes;
        const Did d = body(c, *w, notes);
        e.notes = notes;
        if (!d.gap.empty()) return e.gap = d.gap, e;
        if (!d.skip.empty()) return e.skip = d.skip, e;
        e.summary = d.summary;
        e.carriedAfter = w;
        return e;
    };
    return k;
}

}  // namespace

MoveKind buildingMove(const char* op, const char* what, const char* zh, Body body) { return kindFrom(op, what, zh, std::move(body), true); }
MoveKind massMove(const char* op, const char* what, const char* zh, Body body) { return kindFrom(op, what, zh, std::move(body), false); }

namespace {

// ---- the mass and plan moves: Building Rules' massing ops (metres), made when the building is

using Op = bld::Rules::MassOp;

// The storeys from .. to (0-based; -1 the top) a move's levels name, on n storeys.
std::pair<int, int> fromTo(const Json& mv, int n, const std::string& fallback)
{
    const auto ls = levelsOf(word(mv, "levels", fallback), std::max(1, n));
    if (ls.empty()) return {0, -1};
    return {ls.front(), ls.back() >= n - 1 ? -1 : ls.back()};
}

dn::urban::Obb footprintBox(const Work& w)
{
    return w.in ? boxOf(w.in->footprint) : dn::urban::Obb{};
}

// The footprint's axis-aligned sides (carve works on them), metres.
std::pair<double, double> footprintSides(const Work& w)
{
    ON_BoundingBox bb;
    if (w.in)
        for (const Pt& p : w.in->footprint.outer) bb.Set(ON_3dPoint(p.x, p.y, 0), true);
    if (!bb.IsValid()) return {10, 10};
    return {(bb.m_max.x - bb.m_min.x) / w.m, (bb.m_max.y - bb.m_min.y) / w.m};
}

std::string compassOfFront(const Work& w)
{
    if (!w.in || !(len(w.in->facing) > 0)) return "S";
    return bld::compass(bld::bearing(w.in->facing));
}

std::string sidesWord(const Work& w, const std::string& on)
{
    std::string out;
    for (const std::string& t : tokens(on)) {
        const std::string l = lower(t);
        std::string c = l == "front" ? compassOfFront(w) : l == "back" ? bld::compass(std::fmod(bld::bearing(w.in && len(w.in->facing) > 0 ? w.in->facing : ON_2dVector(0, -1)) + 180, 360)) : t;
        if (l == "all") c = "all";
        out += (out.empty() ? "" : " ") + c;
    }
    return out.empty() ? "all" : out;
}

Did stackedCantilevers(const MoveContext& c, Work& w, std::vector<std::string>& notes)
{
    const Json& mv = *c.move;
    const int n = w.storeysGuess;
    if (n < 2) return {{}, "the mass has one storey: there is nothing to stack (the move steps down to the mass as it is)", {}};
    const std::string mode = word(mv, "mode", "shift");
    const int every = int(std::lround(value(mv, "every", std::max(1, n / 3), 1, 20)));
    const dn::urban::Obb b = footprintBox(w);
    Op o;
    if (mode == "turn") {
        o.op = "stack";
        o.count = std::clamp(n / every, 2, 8);
        o.angle = value(mv, "angle", 10, 1, 45);
        o.storeys = every;
        o.shift = value(mv, "shift", 0, 0, 30);
        if (o.count * every > n) notes.push_back("fewer boxes on a low mass: " + std::to_string(o.count) + " of " + std::to_string(every) + " storeys");
    } else {
        o.op = "stagger";
        o.every = every;
        const double across = mode == "cross";
        const double side = across ? 2 * b.hv / w.m : 2 * b.hu / w.m;
        o.shift = value(mv, "shift", (across ? 0.22 : 0.15) * side, 0, 0.6 * side);
        if (across) o.toward = "across";
    }
    w.rules.massing.push_back(o);
    return {mode + ": blocks of " + std::to_string(every) + " storeys" + (o.op == "stack" ? " turned " + num(o.angle) + " deg" : " slid " + num(o.shift) + " m" + (mode == "cross" ? " across" : " along")), {}, {}};
}

Did cutCorner(const MoveContext& c, Work& w, std::vector<std::string>&)
{
    const Json& mv = *c.move;
    const auto [sx, sy] = footprintSides(w);
    const double share = value(mv, "size", 0.3, 0.05, 0.45);
    std::string corners = word(mv, "corner", "se");
    if (corners == "all") corners = "ne nw se sw";
    const auto [from, to] = fromTo(mv, w.storeysGuess, "all");
    int made = 0;
    std::string said;
    for (const std::string& k : tokens(corners)) {
        std::string u = k;
        for (char& ch : u) ch = char(std::toupper(static_cast<unsigned char>(ch)));
        if (u != "NE" && u != "NW" && u != "SE" && u != "SW") continue;
        Op o;
        o.op = "carve";
        o.corner = u;
        o.width = share * sx, o.depth = share * sy;
        o.from = from, o.to = to;
        w.rules.massing.push_back(o);
        said += (said.empty() ? "" : " ") + u;
        ++made;
    }
    if (!made) return {{}, {}, "corner names no corner (NE, NW, SE, SW or all; not \"" + corners + "\")"};
    return {"corners " + said + " cut " + num(std::round(share * sx * 10) / 10) + " x " + num(std::round(share * sy * 10) / 10) + " m", {}, {}};
}

Did piercedVoid(const MoveContext& c, Work& w, std::vector<std::string>& notes)
{
    const Json& mv = *c.move;
    const int n = w.storeysGuess;
    if (n < 3) return {{}, "the mass has " + std::to_string(n) + " storeys: a void through it needs one under it and one over it (3 or more)", {}};
    Op o;
    o.op = "void";
    o.share = value(mv, "width", 0.3, 0.05, 0.7);
    o.amplitude = value(mv, "position", 0, -0.8, 0.8);
    o.scale = value(mv, "back", 0.15, 0.08, 0.9);
    const std::string lv = word(mv, "levels", "middle");
    auto [from, to] = fromTo(mv, n, lv);
    if (to < 0) to = n - 2;  // something always stays over it
    from = std::clamp(from, 1, n - 2), to = std::clamp(to, from, n - 2);
    o.from = from, o.to = to;
    w.rules.massing.push_back(o);
    notes.push_back("a storey's plan stays one piece: " + num(o.scale * 100) + " % of the depth is left at the back");
    return {"a void " + num(o.share * 100) + " % of the length wide through storeys " + std::to_string(from + 1) + "-" + std::to_string(to + 1), {}, {}};
}

Did pilotis(const MoveContext& c, Work& w, std::vector<std::string>&)
{
    const Json& mv = *c.move;
    if (w.storeysGuess < 2) return {{}, "the mass has one storey: lifting it on columns would leave nothing above them", {}};
    Op o;
    o.op = "pilotis";
    o.storeys = int(std::lround(value(mv, "storeys", 1, 1, 3)));
    o.storeys = std::min(o.storeys, w.storeysGuess - 1);
    o.depth = value(mv, "depth", 2.5, 0.5, 8);
    w.rules.massing.push_back(o);
    return {"lifted " + std::to_string(o.storeys) + " storey(s) on columns, the glass line " + num(o.depth) + " m in", {}, {}};
}

Did terraces(const MoveContext& c, Work& w, std::vector<std::string>&)
{
    const Json& mv = *c.move;
    if (w.storeysGuess < 2) return {{}, "the mass has one storey: there is no storey above to step back", {}};
    Op o;
    o.op = "terrace";
    o.every = int(std::lround(value(mv, "every", std::max(1, w.storeysGuess / 4), 1, 20)));
    o.count = int(value(mv, "count", 5, 1, 12));
    // a tall mass steps in a few big terraces, not one a storey up its whole height
    if (w.storeysGuess / o.every > o.count) o.every = std::max(o.every, w.storeysGuess / (o.count + 1));
    o.depth = value(mv, "depth", 2.5, 0.5, 12);
    o.sides = sidesWord(w, word(mv, "on", "front"));
    w.rules.massing.push_back(o);
    return {"terraces every " + std::to_string(o.every) + " storey(s), " + num(o.depth) + " m back on " + o.sides, {}, {}};
}

Did twistMove(const MoveContext& c, Work& w, std::vector<std::string>&)
{
    const Json& mv = *c.move;
    Op o;
    o.op = "twist";
    o.angle = value(mv, "angle", 30, -180, 180);
    o.per = word(mv, "per", "total");
    o.mode = word(mv, "mode", "true");
    w.rules.massing.push_back(o);
    return {"twisted " + num(o.angle) + " deg (" + o.per + ", 59A's twist)", {}, {}};
}

Did composition(const MoveContext& c, Work& w, std::vector<std::string>& notes)
{
    const Json& mv = *c.move;
    std::string mode = word(mv, "mode", "major_minor");
    if (mode != "major_minor" && mode != "juxtaposed" && mode != "interlocking" && mode != "centre_wings")
        return {{}, {}, "mode is major_minor, juxtaposed, interlocking or centre_wings (not \"" + mode + "\")"};
    const int n = w.storeysGuess;
    if ((mode == "interlocking" || mode == "centre_wings") && n < 2) {
        notes.push_back("one storey: " + mode + " steps down to juxtaposed");
        mode = "juxtaposed";
    }
    Op o;
    o.op = "compose";
    o.rule = mode;
    o.share = value(mv, "share", 0.35, 0.1, 0.8);
    o.storeys = int(std::lround(value(mv, "storeys", std::max(1, n / 2), 1, 200)));
    o.shift = value(mv, "shift", 0, -30, 30);
    o.depth = value(mv, "depth", 0, 0, 30);
    w.rules.massing.push_back(o);
    return {mode + ": the minor part " + num(o.share * 100) + " %, " + std::to_string(std::min(o.storeys, n)) + " storey(s)", {}, {}};
}

Did fanPlan(const MoveContext& c, Work& w, std::vector<std::string>&)
{
    const Json& mv = *c.move;
    Op o;
    o.op = "fan";
    o.angle = value(mv, "angle", 70, 20, 150);
    o.scale = value(mv, "inner", 0.35, 0.1, 0.9);
    o.toward = word(mv, "toward", "n");
    for (char& ch : o.toward) ch = char(std::toupper(static_cast<unsigned char>(ch)));
    const auto [from, to] = fromTo(mv, w.storeysGuess, "all");
    o.from = from, o.to = to;
    w.rules.massing.push_back(o);
    return {"a fan of " + num(o.angle) + " deg opening " + o.toward, {}, {}};
}

Did court(const MoveContext& c, Work& w, std::vector<std::string>&, int fromFloor, const char* what)
{
    const Json& mv = *c.move;
    const dn::urban::Obb b = footprintBox(w);
    // a court needs a ring of rooms round it and room for the cores along the plan's middle line beside it: 11 m across
    // and 20 m long or more
    if (2 * b.hv < 11 * w.m || 2 * b.hu < 20 * w.m)
        return {{}, "the plan is " + metresText(2 * b.hu, w.m) + " x " + metresText(2 * b.hv, w.m) + ": too small for " + what +
                        " with rooms and a core beside it (11 m across and 20 m long or more)", {}};
    Op o;
    o.op = "court";
    o.share = value(mv, "size", 0.4, 0, 0.85);
    o.depth = value(mv, "ring", 0, 0, 30);
    if (o.depth > 0) o.share = 0;
    const auto [from, to] = fromTo(mv, w.storeysGuess, "all");
    o.from = std::max(from, std::min(fromFloor, w.storeysGuess - 1)), o.to = to;
    w.rules.massing.push_back(o);
    return {std::string(what) + (o.share > 0 ? " " + num(o.share * 100) + " % of the plan's sides" : " inside a ring " + num(o.depth) + " m deep"), {}, {}};
}

}  // namespace

// The library: name, group, stage, what it does, where it acts, its parameters.
const std::vector<Info>& libraryImpl()
{
    static const std::vector<Info> L = {
        // mass
        {"stacked_cantilevers", "mass", "Stacks the storeys in blocks slid along (shift) or across (cross) the plan, or turned (turn: 59A's stack), each block cantilevering over the one below.", "体块错叠悬挑", "mass", "levels: -", "mode shift|cross|turn; every 1-20 storeys a block; shift 0-30 m; angle 1-45 deg"},
        {"cut_corner", "mass", "Cuts corners out of the mass over some storeys.", "切角", "mass", "corner: NE NW SE SW or all; levels", "size 0.05-0.45 of the plan's sides"},
        {"pierced_void", "mass", "Cuts a large void through the building's depth over some storeys (the plan keeps a strip at the back to stay one piece).", "挖洞贯通", "mass", "levels (default middle third)", "width 0.05-0.7 of the length; position -0.8..0.8 along it; back 0.08-0.9 of the depth left"},
        {"pilotis", "mass", "Lifts the building on columns: the lower storeys open, their glass line set in.", "抬起架空", "mass", "-", "storeys 1-3; depth 0.5-8 m (glass line in)"},
        {"terraces", "mass", "Steps the storeys back in terraces on some sides.", "退台", "mass", "on: sides", "every 1-20 storeys; depth 0.5-12 m a step; count 1-12 steps at most"},
        {"twist", "mass", "Twists the mass about its axis (59A's twist).", "扭转", "mass", "-", "angle -180..180 deg; per total|storey; mode true|stepped"},
        {"composition", "mass", "Makes the mass two volumes: a major and a minor one (major_minor), two slid side by side (juxtaposed), a bar crossing another above (interlocking), or a central block rising over two lower wings (centre_wings).", "体块组合", "mass", "-", "mode major_minor|juxtaposed|interlocking|centre_wings; share 0.1-0.8; storeys; shift -30..30 m; depth 0-30 m"},
        // Card 74C9: a footbridge as the building (Bridge.h, Bridge.cpp)
        {"bridge", "mass",
         "Makes the mass a footbridge: a deck along its long side (straight, arched, an S, or a chain of planted rings), its side girders standing up as the parapets (solid, a truss or slats, their top line flat or swelling at mid-span), landings at both ends (stairs or ramps down from an overpass), supports (the abutments alone, piers, raked piers, pylons with cables) and one accent (fins along it in a colour gradient, upright or bent over the deck; a light line). The building on the mass goes: the bridge is the building; water and banks (or a road) drawn under it.",
         "步行桥（桥面沿路径，两侧梁就是栏板，点缀肋片或圆环）", "building", "the mass's long side is the span, its short side the deck's width; or path [[x, y], ...] in metres",
         "shape straight|arch|s_curve|ring_chain; path [[x, y], ...] m; length 3-150 m (the span; else the mass's); width 1.2-30 m; thickness 0.1-2 m; rise 0-20 m (arch L/30, else a camber); "
         "over river|road|valley|ground; height 0-30 m (the deck's ends over the ground: road 5.5); depth 0-60 m (the ground under the span: river 3, valley 10); water true|false; "
         "parapet 0.6-6 m (the girders' top over the deck, 1.2; truss 1.4); wall 0.05-1.5 m (their thickness); below 0-4 m (under the deck); web solid|truss|slats; top flat|arch; swell 0-10 m (arch: more at mid-span); "
         "support abutments|piers|raked_piers|cable|none; count 0-12; spacing 5-60 m (piers); tilt 0-45 deg (raked); landing level|stair|ramp; material style|white|timber|weathering|concrete|green; "
         "radius 3-80 m (ring_chain); amplitude 0-60 m (s_curve); fins true | a palette | {spacing 0.2-5, height 0.3-8, over true|false, gap 0-6, depth 0.05-1, thickness 0.02-0.3, colours rainbow|sunset|sea|forest|white or #rrggbb list}; light true|false",
         "a footbridge whose side girders are its parapets; a deck arching or snaking across; white trusses swelling at mid-span; a timber box; fins in a rainbow over the walk; rings of planted platforms across a river / 两侧的梁就是栏板的步行桥；拱起或 S 形的桥面；跨中拱起的白色桁架；木箱桥；头顶一排彩虹渐变肋片；河上一串种树的圆环平台",
         "a footbridge or cycle bridge over a river, a canal, a road or a valley; a park; a city's waterfront / 河、运河、马路、山谷上的步行桥或自行车桥；公园；城市滨水",
         "keep the deck thin and the clearance free; the structure is the look; one memorable accent / 桥面要薄、桥下要净空；结构就是造型；一个让人记住的点缀"},
        // plan
        {"fan_plan", "plan", "Makes the plan a fan (an annular sector) fitted into the mass's footprint.", "扇形平面", "mass", "levels; toward N S E W", "angle 20-150 deg; inner 0.1-0.9 (inner radius against the outer)"},
        {"courtyard", "plan", "Opens a court (a light well when small) through the storeys.", "院子 / 天井", "mass", "levels", "size 0-0.85 of the plan's sides, or ring 0-30 m (the building's depth round it)"},
        {"atrium", "plan", "Opens an atrium through the upper storeys under a glass roof.", "中庭", "mass", "levels (from the first floor)", "size 0.1-0.85"},
        {"cloister", "plan", "Opens a court ringed by a covered gallery on columns.", "回廊", "mass", "-", "size 0.2-0.85; gallery 1.5-5 m; spacing 2-8 m"},
        {"arcade", "plan", "Sets the ground storey back behind an arcade of piers and arches on the street sides (the floors above run out over it).", "骑楼 / 拱廊", "mass", "on: sides (front)", "depth 1.5-6 m; spacing 2.5-8 m; arch true|false"},
        {"service_towers", "plan", "Stands solid service towers apart from the served spaces, at the ends, corners or sides, rising over the roof.", "服务塔和被服务空间分开", "building", "on: sides; placement corners|ends|sides", "count 1-8; size 2-8 m; rise 0-15 m over the roof"},
        // wall
        {"wall_plates", "wall", "Stands wall plates that run on past the mass (extend: along its facades past the corners) or stand free in front of it (freestanding).", "墙片伸出", "building", "on: sides", "mode extend|freestanding; beyond 1-15 m; height 0.3-1.5 of the building's; thickness 0.15-1 m; count 1-6; offset 1-12 m"},
        {"light_slits", "wall", "Makes the walls solid with narrow slits of light: upright, level, at the corners, or slashing at an angle.", "光缝", "building", "on; levels", "mode vertical|horizontal|corner|slash; width 0.05-0.6 m; count 1-12 a facade; wall 0.2-1.2 m; angle 10-60 deg (slash)"},
        {"deep_openings", "wall", "Makes the walls thick, their few windows deep in them.", "厚墙深洞", "building", "on; levels", "wall 0.4-1.5 m; shape tall|square|wide; size 0.6-4 m; spacing 2-12 m; reveal 0-1 of the wall"},
        {"big_holes", "wall", "Stands a screen wall in front of the facade cut with large round or square holes.", "大圆洞 / 方洞", "building", "on; levels", "shape round|square|mixed; size 1.5-12 m; offset 1-6 m; thickness 0.3-1.2 m"},
        {"undulating_wall", "wall", "Makes a facade a wall waving in plan, glazed over it at each storey.", "起伏墙", "building", "on; levels", "amplitude 0.3-4 m; waves 1-8; wall 0.2-0.6 m"},
        {"long_window", "wall", "Makes the walls solid but for one long window at one level.", "整面实墙加一条长窗", "building", "on; levels (the window's storey, default the middle one)", "width 0.3-0.95 of the facade; height 0.3-2.5 m; reveal 0-1 m"},
        {"scattered_openings", "wall", "Cuts openings of many sizes, scattered off any grid.", "大小不一的洞口", "building", "on; levels", "density 0.5-8 a 100 m2; sizes [0.4, 3.5] m; seed; wall 0.2-1 m"},
        {"recess_loggia", "wall", "Cuts a loggia into a facade's middle: the wall opened a bay wide, a glazed back wall set in, its cheeks, a slim steel rail; the mass's outline kept.",
         "立面中段凹阳台", "building", "on (default front); levels (default 2)", "width 1.2-20 m (default the bay); depth 0.6-4 m (default 1.4); position -1..1 along the facade",
         "a loggia cut into a blank box, a slim steel rail; the outline unbroken / 实心方盒子上挖进去一个凹口阳台，配细钢栏杆，外轮廓不变",
         "thick-walled houses, strong sun / 厚墙住宅、强日照",
         "outdoor space without breaking the box, and shade / 想要室外空间，又不想破坏盒子的完整，还要遮阳"},
        {"gable_walls", "wall", "Raises the end walls over the roof: stepped, curved or in a tall rounded hump.", "封火山墙（马头墙、锅耳墙）", "building", "on: ends (default)", "shape stepped|curved|wok; rise 0.5-4 m; thickness 0.2-0.8 m"},
        // skin
        {"stick_lattice", "skin", "Wraps the facades in a screen of fine sticks: upright, level, crossed or random.", "细杆格栅", "building", "on; levels; roof true", "orientation vertical|horizontal|crossed|random; spacing 0.1-1.5 m; size 0.03-0.3 m; offset 0.1-2 m; shutters {width 0.4-4 m, open_share 0-1, angle [lo, hi] deg, or states \"shut=0:0.7 open=60-90:0.3\"; hinge left|right|random; seed} (vertical: leaves residents swing open, each open one leaving its place empty); in materials.timber when the style names it",
         "a full-width timber slat screen, some leaves swung open, every day different / 整面竖向木百叶屏，有的门扇翻开、有的关着，每天不同",
         "a street or west-facing facade in a hot climate; a villa or townhouse / 炎热气候临街或西晒的立面；别墅、联排",
         "screen the street and the sun without sealing the house; let residents open it / 临街要私密遮阳，又不想做成封闭的盒子；让住户自己开合"},
        {"louvres", "skin", "Hangs louvres in front of the facades: level blades, upright fins or an egg-crate of both.", "百叶", "building", "on; levels", "orientation horizontal|vertical|eggcrate; count 1-8 a storey or spacing 0.3-4 m; depth 0.1-2 m; offset 0-1.5 m"},
        {"perforated_panels", "skin", "Hangs panels pierced with a grid of holes in front of the facades.", "穿孔板", "building", "on; levels", "hole 0.1-1 m; spacing 0.2-2 m; shape round|square; panel 1-6 m; offset 0.1-1.5 m"},
        {"double_skin", "skin", "Stands a second glass skin out from the facades, posts at a module and walkways at the floors.", "双层皮", "building", "on; levels", "offset 0.4-2 m; module 0.9-4 m; walkways true|false"},
        {"brick_bond", "skin", "Shows the brick's bond on the solid walls: stretcher courses, header grid, or a decorative screen with every other brick left out.", "砖的砌法（顺砌、丁砌、花砌）", "building", "on; levels", "bond stretcher|header|decorative; course 0.2-1 m; cell 0.2-1 m (decorative)"},
        {"tile_wall", "skin", "Lays patches of recycled tiles on the solid walls: thin courses in irregular patches.", "瓦爿墙", "building", "on; levels", "density 0.5-6 patches a 100 m2; sizes [1, 4] m; spacing 0.06-0.3 m; seed"},
        {"vertical_ribs", "skin", "Stands upright ribs on the facades at a rhythm: slim fins, or deep stepped buttresses.", "竖向肋", "building", "on; levels", "mode fins|buttress; spacing 0.6-8 m; depth 0.1-3 m; width 0.05-1.2 m"},
        {"layered_courses", "skin", "Lays the solid walls in thin stacked courses of uneven height, like layered stone.", "叠层（层层叠起的石材）", "building", "on; levels", "spacings [0.08, 0.5] m; depth 0.01-0.1 m; seed"},
        {"formwork_grid", "skin", "Marks the concrete walls with their formwork panels' joints and tie holes.", "清水混凝土模板分格和孔", "building", "on; levels", "panel_size [0.6-4, 0.6-4] m; joints true|false; ties true|false; count 1-6 tie holes a panel"},
        {"floor_ledges", "skin", "Runs each floor slab out as a thin ledge round the facades (horizontal layers); with a rail, continuous balconies.", "楼板挑檐（横向层叠，加栏板即通长阳台）", "building", "on; levels",
         "depth 0.3-4 m; thickness 0.1-0.6 m; ends run|flush (stopped at the facades' ends, closed by end plates); rail none|solid|bars; rail_height 0.6-1.6 m",
         "long facades in white horizontal bands, held at the ends by blank walls / 长立面一层一层的白色水平带，两端被实墙收住",
         "slab blocks, long east or west facades / 板式住宅、朝东或朝西的长立面",
         "every home wants outdoor space; a clear horizontal order / 每户都要室外空间；立面要有清楚的水平秩序"},
        {"awnings", "skin", "Hangs retractable awnings home by home (bay by bay) at the balconies' or ledges' edge, each panel in a colour of the building's palette and drawn down its own share of the opening: most homes' panels alike, a few not.",
         "住户可调的彩色遮阳篷", "building", "on (default long); levels (default upper)",
         "colours \"#a/#b/...\" or palette NAME|auto (materials.palettes, one a building); by unit|bay|random; drop up=0.05:0.3 mid=0.4-0.6:0.5 down=0.8:0.2 "
         "(share of the opening over the rail : share of the awnings); panels 1-6 a bay; pair_sync 0-1; tilt 0-40 deg; depth 0.3-4 m (default the floor_ledges' depth); "
         "rail_height 0-1.6 m (the opening is measured from its top); width 1.5-15 m a home (default the bay); seed",
         "colourful awnings pulled down to different heights, cell by cell; identical blocks each in its own colour family / 立面上一格一格的彩色遮阳篷，高高低低、每天不同；几栋相同的楼各用一个色系，远看像色卡",
         "renovating slab blocks and housing towers; long east or west facades needing shade; a group of identical blocks that should be told apart / 老旧板式住宅、社区高层改造；朝东或朝西的长立面需要遮阳；一组相同的楼需要可识别性",
         "a uniform facade feels dead; let residents change it within one order; a low budget, no structure touched / 统一的立面单调没生气；想让住户参与立面，又不失整体秩序；低预算，不动结构"},
        // roof
        {"folded_roof", "roof", "Makes the roof folded plates rising and falling across the building.", "折面屋顶", "building", "roof", "folds 2-12; rise 0.5-8 m; axis long|short; overhang 0-3 m; skew 0-0.8"},
        {"deep_eaves", "roof", "Runs thin eaves far out round the roof, or at every storey.", "深出檐", "building", "levels (roof by default; at=storeys every storey)", "depth 0.5-6 m; thickness 0.08-0.6 m; at roof|storeys"},
        {"thin_roof_slab", "roof", "Floats a thin flat slab over the building on slender columns standing round it.", "薄平板屋顶加细柱", "building", "roof", "overhang 0.5-8 m; thickness 0.1-0.6 m; spacing 2-12 m; column 0.08-0.5 m; lift 0-3 m"},
        // card 74C7: a forest of columns of one kind (ColumnKinds.h, StyleMovesColumns.cpp)
        {"column_forest", "roof", "Stands one column of a kind on a grid under the roof, the forest carrying it: straight, flared (a mushroom or trumpet head), umbrella (each carrying its own canopy, the canopies the roof), branching (arms up to the roof) or arched (arches between the columns).",
         "柱林（柱子张开：蘑菇、喇叭、伞、分叉、拱）", "building", "the ground plan's box (cores kept clear); levels all (to the roof) or ground (to the first floor)",
         "kind straight|flared|umbrella|branching|arched (default the style's column.kind, else flared); bay 3-40 m (or grid {bay, rows, cols}); rows 1-20, cols 1-40 (0: from the bay); "
         "shaft 0.15-2 m; shape round|square (the head); capital 0.1-1 of the bay (the head's width); capital_depth (or rise) 0.3-15 m; thickness 0.05-1 m (plate, canopy, the arches' crown); "
         "gap 0-4 m (umbrella: light between the canopies); branches 3-6; rib 0.1-2 m (arched); pointed true|false; overhang 0-10 m (an eave plate; not umbrella); levels all|ground; floors drop|keep (levels all: the floors between go, one tall hall)",
         "columns opening out like trees or umbrellas; a forest of columns under one big roof; a row of arches along the eave / 柱子顶上张开像蘑菇或伞；一片柱林撑着大屋顶；檐口一排拱",
         "an airport, a station or metro hall, a coach station; a prayer hall, a market; a raised ground floor on mushroom columns / 航站楼、火车站、地铁枢纽、长途汽车站；清真寺礼拜厅、市场；蘑菇柱架空的首层",
         "a wide span with few columns; the structure should be the look / 大跨少柱；柱子本身就是样子"},
        // Card 74C6: the roof as a shape of its own (StyleMovesRoofShape.cpp)
        {"roof_plane", "roof",
         "Makes the roof one piece of its own over the mass: a shed plane turned off it, rising to one end and cantilevered there, its edge thinned to a blade; or sagging, dished, flared up (from a spine, or a brim round the walls' top) or a butterfly; on the walls carried up to it (a band of glass under it when lifted), on posts, on one centre column or on posts round its edge (floating over the building's flat roof when lifted).",
         "独立屋面（斜转单坡、下垂、下凹圆盘、外翻、蝴蝶顶）", "building", "roof; toward N S E W or front (the high end)",
         "profile flat|sag|dish|flare|butterfly; turn -60-60 deg; rise 0-15 m; toward; cantilever 0-15 m; overhang 0-8 m; thickness 0.05-1.5 m; taper 0-0.9; "
         "sag 0-6 m (sag, dish); pitch 2-30 deg (butterfly); upturn 0-10 m, from spine|edge (flare); lift 0-6 m; support walls|posts|centre_column|edge; spacing 2-15 m; column 0.08-1.5 m; axis long|short",
         "one big roof plane turned off the boxes under it, a blade lifting at the entrance; a roof lower in the middle; a brim flaring up / 一块斜屋面斜转在体块上、入口端翘起挑出成刀口；中间低的下垂或下凹屋面；外翻的帽檐",
         "park shelters, stations and terminals, chapels, a roof deck of a small hotel / 公园亭、车站和航站楼、礼拜堂、小酒店的屋顶露台",
         "a landmark without fuss; the roof itself is the sign / 要标志又不夸张；屋顶本身就是标志"},
        {"wavy_roof", "roof",
         "Makes the roof rise and fall along one direction: a thin roof in waves (troughs on the walls or posts), a row of barrel vaults whose section shows at the sides, or a free shell in waves landing at its corners.",
         "波浪屋面（整片波浪、一排筒拱、四角落地的壳）", "building", "roof; direction long|short|N S E W (the way the waves run)",
         "profile wave|arch; count 0-40 (0: from wavelength); wavelength 1.5-60 m (a wave or a vault's width); amplitude 0.1-20 m (crest over trough; an arch's rise); direction long|short; edge closed|exposed; kind roof|shell; "
         "overhang 0-12 m; thickness 0.05-1.5 m; lift 0-20 m (shell: over the building); height (shell crown); support walls|columns; column 0.08-1.2 m",
         "a thin roof rippling like cloth; a row of vaults along a park pavilion; a station under a shell like dunes / 薄屋面像布一样一波一波；公园亭上一排筒拱；车站上沙丘般的起伏壳",
         "park pavilions, markets, metro and rail stations, schools, mosques in the tropics / 公园亭、市场、地铁和火车站、学校、热带清真寺",
         "a long roof that feels dead; a flat roof too hard and a pitched one too old / 长条屋面单调；平屋顶太硬、坡屋顶太老"},
        {"sawtooth_roof", "roof", "Makes the roof a row of sawtooth skylights glazed to one side.", "锯齿天窗", "building", "roof; toward N S E W (the glass)", "teeth 2-20 or spacing 2-12 m; rise 0.8-5 m"},
        // card 74C5: light from above the roof line (StyleMovesLight.cpp, RoofLight.h)
        {"roof_lantern", "roof", "Raises lanterns out of the roof over the rooms under it: one or several glazed boxes (all round, on one or two sides, or louvred as a vent; a flat or shed top, solar panels on it), or a strip of the roof along the ridge lifted on a slot of glass; each cuts its light well through the roof (and the floors under it when asked).",
         "屋顶采光塔、屋脊天光", "building", "roof; at centre|ridge|scattered (place [x, y] off the middle)",
         "form box|raised; count 1-8; size 0.01-0.6 of the top floor (all of them) or width / depth 0.6-40 m; rise 0.8-8 m (box, over the roof under it; default 2.5 flat, 2 pitched) or 0.15-1.5 m (raised: the slot); vary 0-0.6 (several of different heights); glazing all|one_side|two_sides|vent|open; toward N S E W; face glass|louvre|pv; top flat|shed; slope 0-35 deg; length 0.05-1 of the ridge (raised); width (raised: across the ridge); well 0-3 storeys; seed",
         "a glazed lantern rising over the central hall; a raised vented ridge; light boxes of different heights on a flat roof / 屋顶中间升起一个高侧窗塔；屋脊一段抬起留缝透光或通风；平屋顶上几个高低不同的采光盒",
         "a kindergarten round a central play hall, a small chapel, a tropical hip-roofed pavilion, a deep-plan creche / 幼儿园中央游戏厅、小礼拜堂、热带四坡亭子、深进深的托儿所",
         "the middle of a deep plan is dark; hot air has to leave by the ridge / 进深大的中间要天光；湿热地区热空气要从屋脊走"},
        {"clerestory", "roof", "Sets a band of glass where the roof meets the light: the roof lifted off the walls on it (eave), at the foot of an upper part's walls where they rise over a lower roof (step), or a crown round the roof's middle (crown: a wide lantern in from the walls; on a pitched roof the ridge raised).",
         "高侧窗（屋顶抬起、错层、屋顶一圈）", "building", "at eave (on: facades)|step|crown",
         "height 0.2-5 m (default eave 0.8, step 1.2, crown 2.2 flat / 0.5 pitched); share 0.1-1 of each line glazed (centred); mullions 0.5-6 m; inset 0.3-20 m (crown); overhang 0-3 m (crown's top); face glass|louvre",
         "a ring of clerestory windows round the top of a blank box; a roof floating on a band of glass; glass where two roof heights meet / 实盒子顶上一圈高侧窗；屋顶浮在一条玻璃带上；两块屋面高低交接处的高侧窗",
         "studios and galleries with walls for hanging, libraries and halls under one roof, long low public buildings with stepped roofs / 要挂画的画室和画廊、一把大屋顶下的图书馆和大厅、屋面错落的长条公建",
         "even daylight from high up without windows in the walls / 墙面不开窗，又要均匀的高处天光"},
        {"roof_garden", "roof", "Plants the roof: raised beds, a pergola, and free curved screen walls.", "屋顶花园", "building", "roof", "share 0.1-0.8 planted; screen true|false; height 1-4 m"},
        {"dome", "roof", "Raises a dome on a drum over the middle of the roof.", "穹顶", "building", "roof", "size 0.2-0.9 of the short side; drum 0-8 m; lantern true|false"},
        {"pediment", "roof", "Sets a pediment (a low gable: triangular or segmental) over the front's middle bays.", "山花", "building", "on: front (default)", "shape triangle|segmental; width 0.2-1 of the facade; pitch 8-35 deg; depth 0.3-3 m"},
        {"tall_parapet", "roof", "Raises the walls well over the roof to enclose a roof terrace, a few square openings in them.", "高女儿墙（屋顶院墙）", "building", "on", "height 1-5 m; openings 0-6 a side; thickness 0.15-0.8 m"},
        {"ramp", "plan", "Runs a ramp up along a facade to the first floor.", "坡道", "building", "on: a side (default the front)", "width 1.2-5 m; slope 0.04-0.12; to 1-3 (storey)"},
        // site (card 74C4): on the ground round the building, inside the plot (the mass's box grown by plot metres)
        {"reflecting_pool", "site", "Lays a sheet of still shallow water by the building, in its court or on its flat roof, its edge a low kerb or flush with the ground.", "一片浅水（倒影池）", "building",
         "where: front (default), back, side, left, end, N S E W ..., roof, centre (the court); offset -1..1 along the side",
         "size [along, across] or length / width 2-200 m (default 0.8 of the side, 0.4 of the room); depth 0.1-0.5 m; edge wall|flush; gap 0-40 m; plot 5-150 m",
         "a still shallow pool reflecting the sky; a pool at the end of the hall / 一片倒映天空的浅水；展厅尽端一池水",
         "memorial parks and halls, chapels; a fire or flood remembered with water / 纪念园、纪念馆、祈祷堂；火灾、水灾的纪念",
         "quiet and distance without a wall / 要安静、要隔开、又不用墙"},
        {"procession_path", "site", "Runs a long straight path with low walls toward the building (or into a sunken ring, or to a pool), going down as it nears.", "一条引向中心的长路", "building",
         "where: a side (aim mass); aim mass|ring|pool (the ring or pool made before it); offset -1..1",
         "length 6-150 m; width 1.2-8 m; low_walls 0-2.5 m (their top over the ground); descend 0-4 m (aimed at a ring: down to its floor); gap 0-40 m; plot 5-150 m",
         "a long walled ramp leading down to the centre / 两侧矮墙的长坡道，慢慢引下去",
         "a memorial or a chapel approach / 纪念园、宗教场所的前导",
         "people need a walk to fall quiet / 人要走一段路才安静下来"},
        {"name_wall", "site", "Stands a long plain low wall with a band for names (no text) beyond the pool, or off a side of the building.", "刻名字的长矮墙", "building",
         "where: pool (default when a pool was made: beyond it), front, back, side, end, N S E W ...; offset -1..1",
         "length 3-100 m (default the pool's or 0.8 of the side); height 0.6-4 m; thickness 0.2-1.5 m; gap 0-60 m; plot 5-150 m",
         "a long dark wall of names across the water / 水对面一道深色名字墙",
         "disaster and war memorials / 灾难、战争纪念地",
         "the names of the dead, read from a distance / 要写下逝者的名字，又隔着一段距离"},
        {"post_field", "site", "Sets a square field of slim posts off a side of the building (one post for each of the dead), or under its roof as its structure.", "立杆方阵", "building",
         "where: a side (default front); under_roof true: on a grid inside the plan, floor to roof, clear of the cores",
         "rows 1-40, cols 1-40 (0: as many as fit, 12 at most standing free); spacing 0.5-8 m; height 1-12 m; diameter 0.03-0.5 m; jitter 0-0.5 of the spacing; seed; under_roof true|false; gap 0-60 m; plot 5-150 m",
         "a grove of thin dark rods; dozens of slim posts holding a roof / 一片细黑立杆像森林；几十根细杆撑一片屋面",
         "burial grounds, memorial parks; a park shelter in a hot climate / 墓地、纪念园；热带公园遮棚",
         "mark hundreds of unnamed graves; no walls under the roof / 标出几百个无名的墓；屋面下不要墙"},
        {"sunken_ring", "site", "Sinks a round floor off a side of the building inside a ring wall that is a bench, one opening (with steps) toward the path or the building.", "下沉的圆环", "building",
         "where: a side (default front); toward away (default)|mass|a side: the opening; offset -1..1",
         "diameter 8-80 m; sink 0.3-3 m; bench 0-1.5 m (the wall's top over the ground); wall 0.3-1.5 m; opening 1.2-10 m; gap 0-60 m; plot 5-150 m",
         "a great ring in a field, its floor sunk / 田野里一个巨大的圆环，环内地面下沉",
         "a memorial or burial ground; an open-air gathering place / 纪念园、墓地、露天集会场",
         "mark a sacred ground without building on it / 圈出一块地又不在上面建造"},
        {"arc_enclosure", "site", "Bends a long one-storey gallery of piers under a thin eave round a garden in front of the building.", "弧形长廊围住纪念园", "building",
         "where: a side (default front)",
         "radius 6-60 m; sweep 90-300 deg; depth 1.5-8 m; height 2.2-6 m; spacing 1.5-8 m; pier 0.3-1.5 m; gap 0-40 m; plot 5-150 m",
         "a long arc wrapping a memorial garden / 一条长弧形廊围住中间的园子",
         "a memorial to a person, a mausoleum garden / 人物纪念馆、陵园",
         "a slow walk round a quiet centre / 一条慢慢走的路线围出安静的中心"},
        // below grade (card 74C8, BelowGrade.cpp): the ground, what goes down into it, the cover over the way down
        {"ground_plane", "site", "Lays a thin paving slab round the building over the ground its site elements use, open where something goes down (made by itself when anything is cut into the ground).", "地面（铺地板）", "building",
         "round the building and what stands by it",
         "margin 0-40 m past what stands on it (5); thickness 0.1-1 m (0.3); plot 5-150 m",
         "the ground read as ground, holes and sunken things cut into it / 地面是地面，坑和下沉的东西切进去",
         "any site with things below the ground: a metro entrance, a sunken court, a memorial ring / 有地下部分的场地：地铁口、下沉庭院、纪念环",
         "things below z=0 hang in the air with no ground to read them against / 地面以下的东西没有地面衬着就像悬空"},
        {"below_grade", "site", "Goes below the ground: a hall or platform level under a deck, stair holes cut through the ground with stairs and escalators down to it, a sunken court with stairs or a ramp, lightwells over the hall, or the building itself set down.", "地下（下行口、地下厅、下沉庭院）", "building",
         "stair_hole.where: mass (default: the hole takes the building's place, the building above the ground taken off), or a side (front, back, side, end, N S E W ...; going down toward the building); sunken_court.where: a side (front)",
         "storeys 0-4 under the ground (1; 0 or hall none: no hall, the stair's walls go all the way down); level_height 3-12 m (5.5); depth 2-40 m (the first level's floor; level_height); hall auto|none; hall_size [along, across] m; "
         "stair_hole {where, toward (the side people come from: front), width 2.4-20 m, length 3-60 m (at least what leaves headroom under the deck), steps 6-200, escalator true|false, escalators 1-3 (2), count 1-4 (beside the building), spacing 3-60 m, gap 0-60 m, offset -1..1} or true; "
         "sunken_court {where, length / width 3-80 m or size, depth 1-15 m, access stairs|ramp, gap, offset}; lightwells 0-12, lightwell_size 1-6 m; sink 0-15 m (the building set down; its whole height: the roof a plaza), moat 0-10 m; plot 5-150 m; margin 0-40 m",
         "a metro entrance that is mostly a hole going down; a sunken court lighting a hall below; a hall set into the ground, its roof a plaza / 地铁口主要是一个往下走的口；下沉庭院给地下厅采光；半埋的厅，屋顶是广场",
         "metro and underground station entrances, underground halls and malls, memorial halls set into the ground / 地铁站出入口、地下厅和地下商场、埋进地里的纪念馆",
         "the ground cannot carry a big building; light has to reach far down; a building that should not stand up / 地面不能放大体量；光要引到很深的地下；建筑不该冒出地面"},
        {"entrance_cover", "site", "Sets the one cover a metro entrance is known by over each stair hole: a canopy (on posts or a row of umbrella columns), a disc, a shell landing on its corners, crossing vaults, a wavy wall with no roof, or planted terraces round the hole; open or glazed.", "下行口的标志罩子", "building",
         "over each stair hole below_grade cut (hole 1-4: one of them)",
         "kind canopy|disc|shell|vault|wavy_wall|terraces (umbrella: a canopy on umbrella columns); overhang 0-8 m (1.5); height 2.4-15 m; thickness 0.05-1.5 m; support posts|umbrella (canopy); column 0.08-1.5 m; spacing 2-15 m; enclosure open|glass (canopy, disc); "
         "pointed, cross true|false (vault: crossing vaults on their corners, else one barrel); waves 1-12, amplitude 0.2-4 m (wavy_wall; height its mean); tiers 1-6 (4), rise 0.3-3 m (0.6), tread 1-8 m (2), planted true|false (terraces)",
         "a disc canopy over a stair going down; two crossing brick vaults over the stair; a wall whose top rises and falls round the escalators; planted terraces you walk up / 下行楼梯上一个圆盘雨棚；交叉砖拱罩住楼梯；墙顶起伏的围墙围住扶梯口；可以走上去的种植台地",
         "metro entrances on a square, a street corner or in a park / 广场、街角、公园里的地铁口",
         "metro entrances all look like glass boxes; the way down should be known from afar / 地铁口都是玻璃盒子认不出；远远就要认出往下的口"},
    };
    return L;
}

}  // namespace impl

using namespace impl;

const std::vector<Info>& library() { return libraryImpl(); }

const Info* info(const std::string& op)
{
    for (const Info& i : library())
        if (i.op == op) return &i;
    return nullptr;
}

void ensureRegistered()
{
    static std::once_flag once;
    std::call_once(once, [] {
        std::vector<dn::form::MoveKind> v;
        auto what = [](const char* op) { return info(op) ? info(op)->what.c_str() : ""; };
        auto zh = [](const char* op) { return info(op) ? info(op)->whatZh.c_str() : ""; };
        v.push_back(massMove("stacked_cantilevers", what("stacked_cantilevers"), zh("stacked_cantilevers"), stackedCantilevers));
        v.push_back(massMove("cut_corner", what("cut_corner"), zh("cut_corner"), cutCorner));
        v.push_back(massMove("pierced_void", what("pierced_void"), zh("pierced_void"), piercedVoid));
        v.push_back(massMove("pilotis", what("pilotis"), zh("pilotis"), pilotis));
        v.push_back(massMove("terraces", what("terraces"), zh("terraces"), terraces));
        v.push_back(massMove("twist", what("twist"), zh("twist"), twistMove));
        v.push_back(massMove("composition", what("composition"), zh("composition"), composition));
        v.push_back(massMove("fan_plan", what("fan_plan"), zh("fan_plan"), fanPlan));
        v.push_back(massMove("courtyard", what("courtyard"), zh("courtyard"),
                             [](const dn::form::MoveContext& c, Work& w, std::vector<std::string>& n) { return court(c, w, n, 0, "a court"); }));
        v.push_back(massMove("atrium", what("atrium"), zh("atrium"), [](const dn::form::MoveContext& c, Work& w, std::vector<std::string>& n) {
            Did d = court(c, w, n, 1, "an atrium");
            if (d.summary.empty()) return d;
            Json f = Json::object();
            f.set("op", Json::string("atrium_roof"));
            f.set("name", Json::string("atrium's glass roof"));
            w.later.push_back(f);
            d.summary += " (its glass roof made on the building)";
            return d;
        }));
        v.push_back(massMove("cloister", what("cloister"), zh("cloister"), [](const dn::form::MoveContext& c, Work& w, std::vector<std::string>& n) {
            Json mv = *c.move;
            if (!mv.get("size")) mv.set("size", Json::number(0.5));
            dn::form::MoveContext c2 = c;
            c2.move = &mv;
            Did d = court(c2, w, n, 0, "a cloister's court");
            if (d.summary.empty()) return d;
            Json f = Json::object();
            f.set("op", Json::string("cloister_gallery"));
            f.set("name", Json::string("cloister's gallery"));
            for (const char* k : {"gallery", "spacing", "column"})
                if (const Json* x = c.move->get(k)) f.set(k, *x);
            w.later.push_back(f);
            d.summary += " (its gallery made on the building)";
            return d;
        }));
        v.push_back(massMove("arcade", what("arcade"), zh("arcade"), [](const dn::form::MoveContext& c, Work& w, std::vector<std::string>&) -> Did {
            const Json& mv = *c.move;
            const std::string on = word(mv, "on", "front");
            Op o;
            o.op = "cantilever";
            o.storeys = 1;
            o.depth = value(mv, "depth", 3, 1.5, 6);
            o.sides = sidesWord(w, on);
            if (w.storeysGuess < 2) return {{}, "the mass has one storey: there is nothing over the ground storey to carry over an arcade", {}};
            w.rules.massing.push_back(o);
            Json f = Json::object();
            f.set("op", Json::string("arcade_front"));
            f.set("name", Json::string("arcade's piers and arches"));
            f.set("on", Json::string(on));
            f.set("depth", Json::number(o.depth));
            for (const char* k : {"spacing", "arch"})
                if (const Json* x = mv.get(k)) f.set(k, *x);
            w.later.push_back(f);
            return {"the ground storey set " + num(o.depth) + " m back on " + o.sides + " (piers and arches made on the building)", {}, {}};
        }));
        addWallMoves(v);
        addRoofMoves(v);
        addSiteMoves(v);  // card 74C4
        addColumnMoves(v);  // card 74C7
        addLightMoves(v);         // card 74C5
        registerLightMeasures();  // card 74C5: lantern_count, lantern_share, clerestory_length
        addRoofShapeMoves(v);  // card 74C6
        addBelowMoves(v);      // card 74C8: ground_plane, below_grade, entrance_cover
        addBridgeMoves(v);     // card 74C9 (Bridge.cpp)
        for (auto& k : v) {
            k.arch = true;
            k.op = kArchPrefix + k.op;  // its own names on the shared table (a form language's twist stays its own)
            dn::form::registerMove(std::move(k));
        }
    });
}

std::string movesText()
{
    ensureRegistered();
    std::ostringstream o;
    o << "Signature moves an architectural style's moves.ops may use (card 65B; lengths in metres, shares 0..1). Each move: "
         "{\"op\", \"name\", \"on\", \"levels\", \"corner\", \"after\", \"optional\", its parameters}. Mass and plan moves shape the plan before "
         "the building is made; the rest work on the building's pieces, keeping their storeys and parts. A move that cannot be made is "
         "listed in _gaps with why.\n";
    // Card 74C2: the facade region.
    o << "A facade move marked [region] may act on part of a facade only: region {\"x\": [from, to], \"y\": [from, to]} as shares of the facade "
         "(x along it from its left end seen from outside, y up the storeys levels names), and/or bays: every | alternate | a pattern \"A B B\" "
         "(the bays marked mark, else the first letter) | [1, 3, -1] (bay numbers, negative from the far end), widths 6 or [6, 3] (metres; else "
         "the building's bay); region.on names the facades. Outside it the facade stays as the style made it; undulating_wall's span [a, b] "
         "is region.x. Checks: region_share, bay_alternation.\n";
    std::string group;
    for (const Info& i : library()) {
        if (i.group != group) o << "\n" << (group = i.group) << ":\n";
        o << "- " << i.op << " (" << i.whatZh << "): " << i.what << " Where: " << i.where << (takesRegion(i.op) ? " [region]" : "") << ". Parameters: " << i.params << ".\n";
        // Card 73A: how people ask for it.
        if (!i.effect.empty()) o << "    Effect: " << i.effect << ".\n";
        if (!i.situation.empty()) o << "    Situation: " << i.situation << ".\n";
        if (!i.problem.empty()) o << "    Problem: " << i.problem << ".\n";
    }
    return o.str();
}

bool movesOf(const Json& style, Json& ops, std::string& why)
{
    ops = Json::array();
    // Card 74C4: the style's site elements (site.elements: [{"op": "reflecting_pool", ...}]) run after its moves, in the
    // order written.
    std::vector<Json> site;
    if (const Json* sl = dn::style::layerOf(style, "site"))
        if (const Json* el = sl->get("elements")) {
            if (!el->isArray()) return why = "site.elements: a list of site elements [{\"op\": \"reflecting_pool\", ...}, ...]", false;
            for (size_t i = 0; i < el->items.size(); ++i) {
                const Json& x = el->items[i];
                const Info* in = info(x.str("op"));
                if (!x.isObject() || !in || in->group != "site") {
                    why = "site.elements[" + std::to_string(i) + "]: \"" + x.str("op") + "\" is no site element (reflecting_pool, procession_path, name_wall, post_field, sunken_ring, arc_enclosure, ground_plane, below_grade, entrance_cover)";
                    return false;
                }
                site.push_back(x);
            }
        }
    // Card 74C7: the style's column layer (column.kind not straight) stands a column forest after the moves, unless the
    // moves stand one themselves.
    Json forest;
    if (const Json* cl = dn::style::layerOf(style, "column"); cl && cl->isObject() && !cl->str("kind").empty() && cl->str("kind") != "straight") {
        forest = Json::object();
        forest.set("op", Json::string("column_forest"));
    }
    const Json* l = dn::style::layerOf(style, "moves");
    const Json* list = l ? l->get("ops") : nullptr;
    if (!list) {
        if (forest.isObject()) ops.push(forest);
        for (Json& x : site) ops.push(x);
        return true;
    }
    if (!list->isArray()) return why = "moves.ops: a list of moves [{\"op\": \"light_slits\", ...}, ...]", false;
    // Card 74B: a design move named in the list ({"move": "resident-awnings", ...}) runs as its steps (a style resolved
    // has them already; this is for one handed over unresolved). Its style fields are only set when it is resolved.
    Json expanded;
    if (dn::arch::design_moves::hasRefs(style)) {
        expanded = style;
        if (!dn::arch::design_moves::expandRefs(expanded, why)) return false;
        if (const Json* el = dn::style::layerOf(expanded, "moves")) list = el->get("ops");
    }
    std::vector<Json> mass, rest;
    for (size_t i = 0; i < list->items.size(); ++i) {
        const Json& m = list->items[i];
        const std::string op = m.str("op");
        const Info* in = info(op);
        if (!m.isObject() || !in) {
            why = "moves.ops[" + std::to_string(i) + "]: \"" + op + "\" is no move (describe_style name=moves lists them)";
            return false;
        }
        (in->stage == "mass" ? mass : rest).push_back(m);
    }
    // `after`: a move written before the one it must follow goes right after it.
    for (size_t guard = 0; guard < rest.size() * rest.size() + 1; ++guard) {
        bool moved = false;
        for (size_t i = 0; i < rest.size() && !moved; ++i) {
            const std::string after = rest[i].str("after");
            if (after.empty()) continue;
            auto named = [&](const Json& x) { return x.str("name") == after || x.str("op") == after; };
            if (std::any_of(mass.begin(), mass.end(), named)) continue;
            size_t j = rest.size();
            for (size_t k = 0; k < rest.size(); ++k)
                if (k != i && named(rest[k])) j = k;
            if (j == rest.size()) {
                why = "moves: \"" + rest[i].str("op") + "\" is to come after \"" + after + "\", which names no move of the style";
                return false;
            }
            if (j > i) {
                Json x = rest[i];
                rest.erase(rest.begin() + long(i));
                rest.insert(rest.begin() + long(j), x);
                moved = true;
            }
        }
        if (!moved) break;
    }
    for (Json& m : mass) ops.push(m);
    for (Json& m : rest) ops.push(m);
    if (forest.isObject() && std::none_of(rest.begin(), rest.end(), [](const Json& x) { return x.str("op") == "column_forest"; })) ops.push(forest);
    for (Json& m : site) ops.push(m);
    return true;
}

namespace {

// A style move as the shared table names it ("arch:twist").
Json onTable(const Json& m)
{
    Json out = m;
    out.set("op", Json::string(kArchPrefix + m.str("op")));
    return out;
}

std::shared_ptr<const ON_Geometry> shapeOf(const bld::Input& in, const bld::Rules& rules)
{
    if (!in.masses.empty() && in.masses.front()) return in.masses.front();
    if (in.footprint.outer.size() < 3) return nullptr;
    const double m = rules.unit > 0 ? rules.unit : 1;
    const double h = in.height > 0 ? in.height : 3.3 * m * std::max(1, in.storeys);
    ON_Brep* b = slab(in.footprint, in.z0, h);
    return std::shared_ptr<const ON_Geometry>(b);
}

int storeysGuess(const bld::Input& in, const bld::Rules& r)
{
    if (r.storeys > 0) return r.storeys;
    if (in.storeys > 0) return in.storeys;
    const double m = r.unit > 0 ? r.unit : 1;
    double h = in.height;
    if (!(h > 0) && !in.masses.empty() && in.masses.front()) {
        const ON_BoundingBox bb = in.masses.front()->BoundingBox();
        h = bb.m_max.z - bb.m_min.z;
    }
    if (!(h > 0)) return 6;
    const double typ = (r.typicalHeight > 0 ? r.typicalHeight : 3.3) * m, ground = (r.groundHeight > 0 ? r.groundHeight : 3.6) * m;
    if (h < ground + 1.8 * m) return 1;
    return std::max(1, 1 + roundCount((h - ground) / typ));
}

bld::Piece takePiece(const std::shared_ptr<const bld::Piece>& sp)
{
    bld::Piece p;
    p.part = sp->part, p.storey = sp->storey, p.function = sp->function, p.kind = sp->kind, p.faces = sp->faces, p.area = sp->area, p.unit = sp->unit;
    p.component = sp->component, p.record = sp->record;
    if (sp.use_count() == 1) p.brep = std::move(const_cast<bld::Piece&>(*sp).brep);
    else if (sp->brep) p.brep.reset(sp->brep->Duplicate());
    return p;
}

void reportSteps(const dn::form::MovesRun& r, const std::vector<int>& index, bld::Building& B)
{
    for (const auto& s : r.steps) {
        const int k = s.index - 1;
        const int shown = k >= 0 && size_t(k) < index.size() ? index[size_t(k)] : s.index;
        const std::string op = s.op.rfind(kArchPrefix, 0) == 0 ? s.op.substr(std::string(kArchPrefix).size()) : s.op;
        std::string line = (shown > 0 ? std::to_string(shown) : std::string("+")) + ". " + op + (s.name.empty() ? "" : " (" + s.name + ")") + ": " + s.status;
        if (!s.summary.empty()) line += " - " + s.summary;
        if (!s.why.empty()) line += (s.status == "done" ? " - " : ": ") + s.why;
        for (const std::string& n : s.notes) line += " [" + n + "]";
        if (std::vector<std::string>* log = reportLog()) log->push_back(line);  // card 74B
        B.moves.push_back(line);
        if (s.status == "gap" || s.status == "failed") {
            const std::string g = "move " + (shown > 0 ? std::to_string(shown) : std::string("+")) + " " + op + ": " + (s.status == "failed" ? "failed: " : "") + s.why;
            B.moveGaps.push_back(g);
            B.warnings.push_back(g);
        }  // a move stepped down (skipped, with why) is in B.moves only: it is no warning
    }
}

bld::Building runAll(const Json& style, const Json& ops, const bld::Input& in, const bld::Rules& rules, double tol,
                     const std::function<bld::Building(const bld::Input&, const bld::Rules&)>& make)
{
    ensureRegistered();
    const double m = rules.unit > 0 ? rules.unit : 1;
    Json massOps = Json::array(), restOps = Json::array();
    std::vector<int> massIdx, restIdx;
    std::vector<std::string> leftOut;
    for (size_t i = 0; i < ops.items.size(); ++i) {
        const Info* f = info(ops.items[i].str("op"));
        if (f && f->stage == "mass" && !rules.massMoves) leftOut.push_back(std::to_string(i + 1) + ". " + f->op);
        else if (f && f->stage == "mass") massOps.push(onTable(ops.items[i])), massIdx.push_back(int(i) + 1);
        else restOps.push(onTable(ops.items[i])), restIdx.push_back(int(i) + 1);
    }
    const auto shape = shapeOf(in, rules);
    if (!shape) {
        bld::Building B = make(in, rules);
        B.warnings.push_back("moves: no mass to run them on (not made)");
        return B;
    }
    dn::form::RunOptions ro;
    ro.tol = tol;
    ro.units = m > 500 ? ON::LengthUnitSystem::Millimeters : m > 50 ? ON::LengthUnitSystem::Centimeters : ON::LengthUnitSystem::Meters;
    ro.stepSeconds = 20, ro.totalSeconds = 60;
    // Card 75C: DNURBS_MOVE_TIMES=1 writes each move's seconds and the process's memory to stderr (for measuring the
    // heavy styles; nothing else reads it).
    using Clock = std::chrono::steady_clock;
    const char* timesEnv = std::getenv("DNURBS_MOVE_TIMES");
    auto mark = std::make_shared<std::pair<Clock::time_point, std::string>>(Clock::now(), "");
    auto said = [mark, on = timesEnv && *timesEnv && *timesEnv != '0'](const std::string& next) {
        if (!on) return;
        const auto now = Clock::now();
        if (!mark->second.empty())
            std::fprintf(stderr, "move-time %-22s %6.2f s %6.0f MB\n", mark->second.c_str(), std::chrono::duration<double>(now - mark->first).count(),
                         dn::processMemoryMB());
        *mark = {now, next};
    };
    ro.progress = [said](int, int, const std::string& op) { said(op); };
    auto w0 = std::make_shared<Work>();
    w0->rules = rules, w0->in = &in, w0->m = m, w0->tol = tol;
    w0->storeysGuess = storeysGuess(in, rules);
    ro.carried = w0;
    bld::Rules made = rules;
    std::vector<Json> later;
    dn::form::MovesRun r1;
    if (!massOps.items.empty()) {
        r1 = dn::form::runMoves(*shape, massOps, style, ro);
        said("(building)");
        if (const Work* w1 = dynamic_cast<const Work*>(r1.carried.get())) made = w1->rules, later = w1->later;
    }
    if (massOps.items.empty()) said("(building)");
    bld::Building B = make(in, made);
    said("");
    if (!B.ok && !massOps.items.empty()) {
        bld::Building B2 = make(in, rules);
        if (B2.ok) {
            B2.warnings.push_back("moves: the mass and plan moves left no building (" + B.why + "); made without them");
            B2.moveGaps.push_back("the mass and plan moves together: " + B.why);
            B = std::move(B2);
            later.clear();
        }
    }
    reportSteps(r1, massIdx, B);
    for (const std::string& l : leftOut) B.moves.push_back(l + ": skipped - the mass is given as it is (BuildingFromMass keeps it)");
    if (!B.ok) return B;
    auto w2 = std::make_shared<Work>();
    w2->rules = made, w2->in = &in, w2->m = m, w2->tol = tol;
    w2->storeysGuess = int(B.storeys.size());
    auto base = std::make_shared<bld::Building>();
    base->ok = true;
    base->storeys = B.storeys, base->height = B.height, base->function = B.function, base->onMass = B.onMass, base->roofSlope = B.roofSlope;
    w2->base = base;
    for (bld::Piece& p : B.pieces) w2->pieces.push_back(std::make_shared<bld::Piece>(std::move(p)));
    B.pieces.clear();
    for (const Json& l : later) restOps.push(onTable(l)), restIdx.push_back(0);
    ro.carried = w2;
    const dn::form::MovesRun r2 = restOps.items.empty() ? dn::form::MovesRun{} : dn::form::runMoves(*shape, restOps, style, ro);
    said("");
    std::shared_ptr<const dn::form::Carried> last = r2.carried ? r2.carried : std::shared_ptr<const dn::form::Carried>(w2);
    ro.carried.reset();
    w2.reset();
    const Work* wf = dynamic_cast<const Work*>(last.get());
    if (wf)
        for (const auto& sp : wf->pieces)
            if (sp) B.pieces.push_back(takePiece(sp));
    reportSteps(r2, restIdx, B);
    return B;
}

}  // namespace

std::function<bld::Building(const bld::Input&, const bld::Rules&, double, const std::function<bld::Building(const bld::Input&, const bld::Rules&)>&)>
hookFor(const Json& style)
{
    const Json* l = dn::style::layerOf(style, "moves");
    const Json* sl = dn::style::layerOf(style, "site");  // card 74C4: site.elements alone run too
    const Json* cl = dn::style::layerOf(style, "column");  // card 74C7: so does a column layer of a kind
    const bool forest = cl && cl->isObject() && !cl->str("kind").empty() && cl->str("kind") != "straight";
    if (!l && !(sl && sl->get("elements")) && !forest) return nullptr;
    Json ops;
    std::string why;
    if (!movesOf(style, ops, why)) {
        return [why](const bld::Input& in, const bld::Rules& r, double, const std::function<bld::Building(const bld::Input&, const bld::Rules&)>& make) {
            bld::Building B = make(in, r);
            B.warnings.push_back("moves not run: " + why);
            B.moveGaps.push_back(why);
            return B;
        };
    }
    if (ops.items.empty()) return nullptr;
    auto st = std::make_shared<Json>(style);
    auto os = std::make_shared<Json>(ops);
    return [st, os](const bld::Input& in, const bld::Rules& r, double tol, const std::function<bld::Building(const bld::Input&, const bld::Rules&)>& make) {
        return runAll(*st, *os, in, r, tol, make);
    };
}

bool withMove(const Json& style, const Json& move, Json& out, std::string& why)
{
    if (!move.isObject() || !info(move.str("op"))) return why = "\"" + move.str("op") + "\" is no move (ArchMove List names them)", false;
    out = style.isObject() ? style : Json::object();
    Json layer = Json::object();
    if (const Json* l = out.get("moves"); l && l->isObject()) layer = *l;
    Json list = Json::array();
    if (const Json* o = layer.get("ops"); o && o->isArray()) list = *o;
    list.push(move);
    layer.set("ops", list);
    out.set("moves", layer);
    Json check;
    return movesOf(out, check, why);
}

std::vector<std::string>*& reportLog()
{
    static thread_local std::vector<std::string>* log = nullptr;
    return log;
}

}  // namespace dn::arch::moves

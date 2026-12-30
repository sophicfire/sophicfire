// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 65B: the style moves on the building's walls and skins (StyleMoves.h). Each works on the storeys' plans as
// Building Rules left them: a facade is a straight run of a storey's plan (a curved plan's chords), and what a move
// makes goes onto that storey with Building Rules' parts and kinds, so the pieces' names and levels stay.
#include <algorithm>
#include "core/SameRandom.h"
#include <cmath>
#include <map>
#include <random>
#include <set>
#include <sstream>

#include "core/FormStyle.h"
#include "core/arch/StateDraw.h"
#include "core/arch/StyleMovesImpl.h"
#include "core/arch/StyleMovesRegion.h"

namespace dn::arch::moves::impl {

namespace {

using dn::form::MoveContext;
using dn::form::MoveKind;

std::mt19937 rngFor(int seed, int a, int b = 0) { return std::mt19937(unsigned(seed) * 7919u + unsigned(a) * 104729u + unsigned(b) * 1299709u + 17u); }
double uniform(std::mt19937& g, double lo, double hi) { return lo + (hi - lo) * dn::UniformReal(0, 1)(g); }

ON_2dVector facingOf(const Work& w) { return w.in ? w.in->facing : ON_2dVector(0, 0); }

const bld::Storey& storeyAt(const Work& w, int i) { return w.base->storeys[size_t(i)]; }
int storeyCount(const Work& w) { return w.base ? int(w.base->storeys.size()) : 0; }

// The least spacing of lines on a facade that still reads in a drawing of the whole building: a 65th of its height
// (a tall building's textures drawn coarser, so a tower is not a black block; the move says so).
double legible(const Work& w) { return std::max(0.0, topOf(w) - footOf(w)) / 65; }
double atLeast(double v, double least, std::vector<std::string>& notes, const char* what, const Work& w)
{
    if (v >= least || least <= 0) return v;
    notes.push_back(std::string(what) + " drawn " + metresText(least, w.m) + " apart (asked " + metresText(v, w.m) + "): legible on a building this tall");
    return least;
}

// The usable stretch of a wall on facade f, t thick: off the corners where the next wall covers them.
std::pair<double, double> usable(const Facade& f, double t, double margin)
{
    return {(f.convexStart ? t : 0) + margin, f.length - (f.convexEnd ? t : 0) - margin};
}

// The storeys a move names and their facades on `on`: runs `each` on every storey's facade; false when none.
// Card 74C2: with a region (StyleMovesRegion.h) each place is one stretch of a facade: `f` cut down to it, `whole` the
// facade it is on, [lo, hi] its heights over the storey's foot (else the storey's whole height: hi < 0).
struct Place {
    int storey = 0;
    Facade f;
    double lo = 0, hi = -1;
    Facade whole;
    FacadeRect rect;
};
double hiOf(const Place& p, const bld::Storey& s) { return p.hi < 0 ? s.height : p.hi; }

// The facades `on` names (the region's own on first).
std::string onOf(const Json& mv, const std::string& onDefault, const FacadeRegion* reg)
{
    return reg && reg->given && !reg->on.empty() ? reg->on : word(mv, "on", onDefault);
}

// The heights y's shares are of: from the lowest named storey's foot to the highest one's top.
std::pair<double, double> heightOf(const Work& w, const std::vector<int>& lv)
{
    if (lv.empty()) return {0, 0};
    return {storeyAt(w, lv.front()).z, storeyAt(w, lv.back()).z + storeyAt(w, lv.back()).height};
}

std::vector<Place> placesOf(const Work& w, const Json& mv, const std::string& onDefault, const std::string& levelsDefault, const FacadeRegion* reg = nullptr)
{
    std::vector<Place> out;
    const int n = storeyCount(w);
    const auto lv = levelsOf(word(mv, "levels", levelsDefault), n);
    const auto [zLo, zHi] = heightOf(w, lv);
    for (int i : lv) {
        const bld::Storey& s = storeyAt(w, i);
        for (const Facade& f : facadesOn(s.plan, onOf(mv, onDefault, reg), facingOf(w), w.m)) {
            if (!reg || !reg->given) {
                Place p;
                p.storey = i, p.f = f, p.whole = f, p.rect = {0, f.length, s.z, s.z + s.height, 0};
                out.push_back(p);
                continue;
            }
            for (const FacadeRect& r : rectsOn(*reg, f, zLo, zHi, w.m)) {
                const double lo = std::max(r.z0, s.z) - s.z, hi = std::min(r.z1, s.z + s.height) - s.z;
                if (hi - lo < 0.05 * w.m) continue;
                Place p;
                p.storey = i, p.f = subFacade(f, r.s0, r.s1), p.lo = lo, p.hi = hi, p.whole = f, p.rect = r;
                out.push_back(p);
            }
        }
    }
    return out;
}

// The move's region read, else the gap saying how it is written wrong.
bool regionOf(const Json& mv, const Work& w, FacadeRegion& reg, Did& gap)
{
    std::string why;
    if (readRegion(mv, w, reg, why)) return true;
    gap = {{}, {}, why};
    return false;
}
std::string inRegion(const FacadeRegion& reg) { return reg.given ? " in a region (" + regionText(reg) + ")" : std::string(); }

std::string where(const Json& mv, const std::string& onDefault, const std::string& levelsDefault)
{
    return "on " + word(mv, "on", onDefault) + ", storeys " + word(mv, "levels", levelsDefault);
}

Did nothingThere(const Json& mv, const std::string& onDefault, const std::string& levelsDefault)
{
    return {{}, "no facade " + where(mv, onDefault, levelsDefault), {}};
}
Did nothingIn(const Json& mv, const FacadeRegion& reg, const std::string& onDefault, const std::string& levelsDefault)
{
    if (!reg.given) return nothingThere(mv, onDefault, levelsDefault);
    return {{}, "no stretch of facade in the region (" + regionText(reg) + ") " + where(mv, onDefault, levelsDefault), {}};
}

// ---- card 74C2: a facade's wall rebuilt inside a region only

// The openings already in a facade's wall at a storey (its glass and frames, overlapping ones joined), as s/z boxes
// [s0, s1, z0, z1] over the storey's foot.
std::vector<std::array<double, 4>> openingsOn(const Work& w, int storey, const Facade& f, double z0, double h, double band)
{
    std::vector<std::array<double, 4>> out;
    const double m = w.m;
    for (const auto& p : w.pieces) {
        if (!p || !p->brep || p->storey != storey || (p->part != bld::Part::Glass && p->part != bld::Part::Frame)) continue;
        for (int fi = 0; fi < p->brep->m_F.Count(); ++fi) {
            const ON_BoundingBox bb = p->brep->m_F[fi].BoundingBox();
            const ON_3dPoint c = bb.Center();
            const ON_2dVector v(c.x - f.a.x, c.y - f.a.y);
            const double d = v * f.n, s = v * f.x;
            if (d < -band || d > band || s < 0 || s > f.length || c.z < z0 || c.z > z0 + h) continue;
            double lo = 1e300, hi = -1e300;
            for (int k = 0; k < 8; ++k) {
                const ON_3dPoint q = bb.Corner(k & 1, (k >> 1) & 1, (k >> 2) & 1);
                const double sq = ON_2dVector(q.x - f.a.x, q.y - f.a.y) * f.x;
                lo = std::min(lo, sq), hi = std::max(hi, sq);
            }
            out.push_back({lo, hi, bb.m_min.z - z0, bb.m_max.z - z0});
        }
    }
    // join the boxes that touch (a window's panes and its frame's bars make one opening)
    const double tol = 0.02 * m;
    for (bool joined = true; joined;) {
        joined = false;
        for (size_t i = 0; i < out.size() && !joined; ++i)
            for (size_t j = i + 1; j < out.size() && !joined; ++j) {
                const auto& a = out[i];
                const auto& b = out[j];
                if (a[0] < b[1] + tol && b[0] < a[1] + tol && a[2] < b[3] + tol && b[2] < a[3] + tol) {
                    out[i] = {std::min(a[0], b[0]), std::max(a[1], b[1]), std::min(a[2], b[2]), std::max(a[3], b[3])};
                    out.erase(out.begin() + long(j));
                    joined = true;
                }
            }
    }
    return out;
}

// The facade `f`'s wall at storey i rebuilt in stretches: along the region's places (`ps`, all on f) `inside` makes
// the wall (given the stretch, its kept openings in the stretch's own coordinates and the places in it); elsewhere a
// plain wall the style's thickness with the openings that were there, their glass and frames kept. An opening the
// region overlaps is taken off with its glass (the move makes the region's own); a stretch widens to take in an
// opening it would cut. The walls made.
using Inside = std::function<void(const Facade& seg, double segS0, const std::vector<Opening>& kept, const std::vector<const Place*>& ps)>;
int rebuildStretches(Work& w, int i, const Facade& f, const std::vector<const Place*>& ps, double t, const Inside& inside)
{
    const double m = w.m;
    const bld::Storey& s = storeyAt(w, i);
    const double band = std::max(t, w.rules.wall * m) + 0.5 * m;
    const auto boxes = openingsOn(w, i, f, s.z, s.height, band);
    auto overlapsRegion = [&](const std::array<double, 4>& b) {
        for (const Place* p : ps)
            if (b[0] < p->rect.s1 && p->rect.s0 < b[1] && b[2] < hiOf(*p, s) && p->lo < b[3]) return true;
        return false;
    };
    std::vector<bool> taken(boxes.size());
    for (size_t k = 0; k < boxes.size(); ++k) taken[k] = overlapsRegion(boxes[k]);
    // the stretches along the facade: the places' runs joined, widened over the kept openings they would cut
    std::vector<std::pair<double, double>> runs;
    for (const Place* p : ps) runs.push_back({p->rect.s0, p->rect.s1});
    std::sort(runs.begin(), runs.end());
    for (bool changed = true; changed;) {
        changed = false;
        std::vector<std::pair<double, double>> merged;
        for (const auto& r : runs) {
            if (!merged.empty() && r.first <= merged.back().second + 1e-9 * m) merged.back().second = std::max(merged.back().second, r.second);
            else merged.push_back(r);
        }
        for (auto& r : merged)
            for (size_t k = 0; k < boxes.size(); ++k) {
                if (taken[k]) continue;
                const auto& b = boxes[k];
                if (b[0] < r.first && b[1] > r.first) r.first = std::max(0.0, b[0] - 0.05 * m), changed = true;
                if (b[0] < r.second && b[1] > r.second) r.second = std::min(f.length, b[1] + 0.05 * m), changed = true;
            }
        changed = changed || merged.size() != runs.size();
        runs = merged;
    }
    // the glass and frames of the openings taken go; the walls all go (rebuilt below)
    auto take = [&](const ON_BoundingBox& bb, bool wall) {
        const ON_3dPoint c = bb.Center();
        const double sc = ON_2dVector(c.x - f.a.x, c.y - f.a.y) * f.x, zc = c.z - s.z;
        const double tol = 0.05 * m;
        if (wall) {
            // the walls go, but not what an earlier move stood out of the facade (ribs, a lattice, panels) outside the
            // region's stretches
            double dmin = 1e300;
            for (int k = 0; k < 8; ++k) {
                const ON_3dPoint q = bb.Corner(k & 1, (k >> 1) & 1, (k >> 2) & 1);
                dmin = std::min(dmin, ON_2dVector(q.x - f.a.x, q.y - f.a.y) * f.n);
            }
            if (dmin < -0.01 * m) return true;
            for (const auto& [a, b] : runs)
                if (sc > a && sc < b) return true;
            return false;
        }
        for (size_t k = 0; k < boxes.size(); ++k)
            if (sc > boxes[k][0] - tol && sc < boxes[k][1] + tol && zc > boxes[k][2] - tol && zc < boxes[k][3] + tol) return bool(taken[k]);
        for (const Place* p : ps)
            if (sc > p->rect.s0 && sc < p->rect.s1 && zc > p->lo && zc < hiOf(*p, s)) return true;
        return false;
    };
    strip(w, i, {f}, band, true, take);
    // the kept openings in [a, b], as holes (their glass stays) in the stretch's own coordinates
    auto keptIn = [&](double a, double b, double tt, const Facade& seg) {
        std::vector<Opening> out;
        const double e = 0.02 * m, end = seg.length - (seg.convexEnd ? tt : 0) - e, start = e;
        for (size_t k = 0; k < boxes.size(); ++k) {
            if (taken[k]) continue;
            const auto& bx = boxes[k];
            const double sc = (bx[0] + bx[1]) / 2;
            if (sc < a || sc > b) continue;
            const double s0 = std::max(bx[0] - a, start), s1 = std::min(bx[1] - a, end), z0 = std::max(bx[2], e), z1 = std::min(bx[3], s.height - e);
            if (s1 - s0 < e || z1 - z0 < e) continue;
            Opening o;
            o.poly = rectRing(s0, s1, z0, z1), o.glass = false;
            out.push_back(o);
        }
        return out;
    };
    int walls = 0;
    const double tPlain = w.rules.wall * m;
    double at = 0;
    auto plain = [&](double a, double b) {
        if (b - a < 0.05 * m) return;
        const Facade seg = subFacade(f, a, b);
        wallWithOpenings(w, i, seg, s.z, s.height, tPlain, keptIn(a, b, tPlain, seg), 0.1 * m, "wall");
        ++walls;
    };
    for (const auto& [a, b] : runs) {
        plain(at, a);
        const Facade seg = subFacade(f, a, b);
        std::vector<const Place*> in;
        for (const Place* p : ps)
            if (p->rect.s0 >= a - 1e-9 * m && p->rect.s1 <= b + 1e-9 * m) in.push_back(p);
        inside(seg, a, keptIn(a, b, t, seg), in);
        ++walls;
        at = b;
    }
    plain(at, f.length);
    return walls;
}

// Does an opening's box overlap any of these (with a margin)?
bool overlapsAny(const Ring& poly, const std::vector<Opening>& others, double margin)
{
    double s0 = 1e300, s1 = -1e300, z0 = 1e300, z1 = -1e300;
    for (const Pt& q : poly) s0 = std::min(s0, q.x), s1 = std::max(s1, q.x), z0 = std::min(z0, q.y), z1 = std::max(z1, q.y);
    for (const Opening& o : others) {
        double a0 = 1e300, a1 = -1e300, b0 = 1e300, b1 = -1e300;
        for (const Pt& q : o.poly) a0 = std::min(a0, q.x), a1 = std::max(a1, q.x), b0 = std::min(b0, q.y), b1 = std::max(b1, q.y);
        if (s0 < a1 + margin && a0 < s1 + margin && z0 < b1 + margin && b0 < z1 + margin) return true;
    }
    return false;
}

// The walls of the named facades and storeys rebuilt: the old walls, glass and frames there taken off and a new wall
// made with the openings `gen` gives.
using Gen = std::function<std::vector<Opening>(const Place& p, double h, double t, std::mt19937& g)>;
Did rebuild(Work& w, const Json& mv, const std::string& onDefault, const std::string& levelsDefault, double t, double reveal, const std::string& kind,
            const Gen& gen, const std::string& said)
{
    // Card 74C2: in a region, only its stretches rebuilt with the move's openings (each stretch's openings drawn in it,
    // from its own foot and height); the rest of the facade keeps its openings.
    FacadeRegion reg;
    if (Did gap; !regionOf(mv, w, reg, gap)) return gap;
    if (reg.given) {
        const auto places = placesOf(w, mv, onDefault, levelsDefault, &reg);
        if (places.empty()) return nothingIn(mv, reg, onDefault, levelsDefault);
        std::map<std::pair<int, int>, std::vector<const Place*>> byFacade;
        for (const Place& p : places) byFacade[{p.storey, p.whole.index}].push_back(&p);
        const int seed = int(value(mv, "seed", 1, 0, 1e6));
        int openings = 0, walls = 0;
        for (const auto& [key, ps] : byFacade) {
            const int i = key.first;
            walls += rebuildStretches(w, i, ps.front()->whole, ps, t, [&](const Facade& seg, double segS0, const std::vector<Opening>& kept, const std::vector<const Place*>& in) {
                std::vector<Opening> ops = kept;
                for (const Place* p : in) {
                    auto g = rngFor(seed, p->f.index * 97 + p->rect.bay, p->storey);
                    const double h = hiOf(*p, storeyAt(w, i)) - p->lo;
                    for (Opening o : gen(*p, h, t, g)) {
                        for (Pt& q : o.poly) q.x += p->rect.s0 - segS0, q.y += p->lo;
                        if (overlapsAny(o.poly, kept, 0.1 * w.m)) continue;
                        ops.push_back(o);
                        ++openings;
                    }
                }
                wallWithOpenings(w, i, seg, storeyAt(w, i).z, storeyAt(w, i).height, t, ops, reveal, kind);
            });
        }
        return {said + inRegion(reg) + ": " + std::to_string(places.size()) + " stretches of wall " + metresText(t, w.m) + " thick, " + std::to_string(openings) +
                    " openings (" + where(mv, onDefault, levelsDefault) + "; " + std::to_string(walls) + " walls)",
                {}, {}};
    }
    const auto places = placesOf(w, mv, onDefault, levelsDefault);
    if (places.empty()) return nothingThere(mv, onDefault, levelsDefault);
    const double band = std::max(t, w.rules.wall * w.m) + 0.5 * w.m;
    std::map<int, std::vector<Facade>> byStorey;
    for (const Place& p : places) byStorey[p.storey].push_back(p.f);
    for (const auto& [i, fs] : byStorey) strip(w, i, fs, band);
    const int seed = int(value(mv, "seed", 1, 0, 1e6));
    int openings = 0;
    for (const Place& p : places) {
        const bld::Storey& s = storeyAt(w, p.storey);
        auto g = rngFor(seed, p.f.index, p.storey);
        const auto ops = gen(p, s.height, t, g);
        openings += int(ops.size());
        wallWithOpenings(w, p.storey, p.f, s.z, s.height, t, ops, reveal, kind);
    }
    return {said + ": " + std::to_string(places.size()) + " walls " + metresText(t, w.m) + " thick, " + std::to_string(openings) + " openings (" +
                where(mv, onDefault, levelsDefault) + ")",
            {}, {}};
}

// ---- walls

Did lightSlits(const MoveContext& c, Work& w, std::vector<std::string>&)
{
    const Json& mv = *c.move;
    const double m = w.m;
    const std::string mode = word(mv, "mode", "vertical");
    if (mode != "vertical" && mode != "horizontal" && mode != "corner" && mode != "slash") return {{}, {}, "mode is vertical, horizontal, corner or slash (not \"" + mode + "\")"};
    const double t = metres(mv, "wall", 0.35, 0.2, 1.2, m), wd = metres(mv, "width", 0.22, 0.05, 0.6, m);
    const int countAsked = int(value(mv, "count", 0, 0, 12));
    const double angle = value(mv, "angle", 32, 10, 60) * ON_PI / 180;
    const double foot = footOf(w);
    if (mode == "slash") {
        // Slashes cut across the skin the building already has (its walls kept: a broken, leaning form stays as it
        // is): each a strip of glass laid on the facade, running across the whole height, each storey its piece.
        FacadeRegion reg;
        if (Did gap; !regionOf(mv, w, reg, gap)) return gap;
        const auto places = placesOf(w, mv, "all", "all", &reg);  // card 74C2: a region's stretches only (their whole storeys)
        if (places.empty()) return nothingIn(mv, reg, "all", "all");
        int strips = 0;
        for (const Place& p : places) {
            const bld::Storey& s = storeyAt(w, p.storey);
            const auto [lo, hi] = usable(p.f, 0, 0.4 * m);
            if (hi - lo < 2 * m) continue;
            const int k = countAsked > 0 ? countAsked : std::clamp(roundCount((hi - lo) / (7 * m)), 1, 6);
            auto gf = rngFor(int(value(mv, "seed", 1, 0, 1e6)), p.f.index, 999);
            auto* b = ON_Brep::New();
            for (int j = 0; j < k; ++j) {
                const double a = (uniform(gf, 0, 1) < 0.5 ? -1 : 1) * uniform(gf, 0.6, 1.0) * angle;
                const double sAt = uniform(gf, lo, hi), sl = std::tan(a);
                const double z0 = 0.15 * m, z1 = s.height - 0.15 * m;
                const double s0 = sAt + (s.z + z0 - foot) * sl, s1 = sAt + (s.z + z1 - foot) * sl, half = wd / 2 / std::cos(a);
                if (std::min(s0, s1) - half < lo || std::max(s0, s1) + half > hi) continue;
                ON_Plane pl(p.f.at(0, s.z, 0.08 * m), ON_3dVector(p.f.x.x, p.f.x.y, 0), ON_3dVector::ZAxis);
                bld::appendPrism(*b, pl, Ring{Pt(s0 - half, z0), Pt(s0 + half, z0), Pt(s1 + half, z1), Pt(s1 - half, z1)}, {},
                                 ON_3dVector(-p.f.n.x, -p.f.n.y, 0) * (0.06 * m));
                ++strips;
            }
            add(w, bld::Part::Glass, p.storey, "slash", b);
        }
        if (!strips) return {{}, "the facades are too short for slashes " + metresText(wd, m) + " wide at this angle", {}};
        return {std::to_string(strips) + " slashes of glass across the facades (the walls kept as they are)", {}, {}};
    }
    return rebuild(w, mv, "all", "all", t, metres(mv, "reveal", 0.08, 0, 1, m), "wall", [&](const Place& p, double h, double tt, std::mt19937& g) {
        std::vector<Opening> ops;
        const auto [lo, hi] = usable(p.f, tt, 0.35 * m);
        if (hi - lo < 1.0 * m) return ops;
        const double z0 = 0.18 * m, z1 = h - 0.18 * m;
        if (mode == "vertical") {
            const int k = countAsked > 0 ? countAsked : std::clamp(roundCount((hi - lo) / (5.5 * m)), 1, 8);
            for (int j = 0; j < k; ++j) {
                const double cs = lo + (hi - lo) * (j + 0.5) / k;
                ops.push_back({rectRing(cs - wd / 2, cs + wd / 2, z0, z1)});
            }
        } else if (mode == "horizontal") {
            const int k = countAsked > 0 ? std::min(countAsked, 3) : 1;
            for (int j = 0; j < k; ++j) {
                const double cz = h * (0.72 - 0.25 * j);
                if (cz - wd / 2 < z0) break;
                ops.push_back({rectRing(lo, hi, cz - wd / 2, cz + wd / 2)});
            }
        } else if (mode == "corner") {
            ops.push_back({rectRing(lo, lo + wd, z0, z1)});
            ops.push_back({rectRing(hi - wd, hi, z0, z1)});
        }
        (void)g;
        return ops;
    }, "light slits (" + mode + ")");
}

Did deepOpenings(const MoveContext& c, Work& w, std::vector<std::string>&)
{
    const Json& mv = *c.move;
    const double m = w.m;
    const double t = metres(mv, "wall", 0.8, 0.4, 1.5, m);
    const std::string shape = word(mv, "shape", "tall");
    const double size = metres(mv, "size", 1.8, 0.6, 4, m), spacing = metres(mv, "spacing", 4.5, 2, 12, m);
    const double reveal = value(mv, "reveal", 0.8, 0, 1) * t;
    const bool jitter = word(mv, "rhythm", "regular") == "random";
    const std::string arch = w.rules.comp.windowArch == "none" ? std::string() : w.rules.comp.windowArch;  // card 74G
    return rebuild(w, mv, "all", "all", t, reveal, "wall", [&](const Place& p, double h, double tt, std::mt19937& g) {
        std::vector<Opening> ops;
        const auto [lo, hi] = usable(p.f, tt, 0.5 * m);
        double ow = shape == "wide" ? size * 1.6 : shape == "square" ? size : size * 0.45, oh = shape == "wide" ? size * 0.55 : size;
        oh = std::min(oh, h - 0.7 * m), ow = std::min(ow, hi - lo);
        if (oh < 0.3 * m || ow < 0.25 * m) return ops;
        const int k = std::max(1, floorCount((hi - lo) / spacing));
        for (int j = 0; j < k; ++j) {
            double cs = lo + (hi - lo) * (j + 0.5) / k;
            if (jitter) cs += uniform(g, -0.25, 0.25) * spacing;
            const double cz = shape == "wide" ? h * 0.62 : std::max(0.95 * m + oh / 2, h * 0.5);
            // An opening clamped to the usable stretch (ow = hi - lo) fits it exactly: compared within a millionth of a
            // metre, so rounding (which differs in metres and millimetres) does not decide whether it is made.
            const double eps = 1e-6 * m;
            if (cs - ow / 2 < lo - eps || cs + ow / 2 > hi + eps || cz + oh / 2 > h - 0.3 * m + eps) continue;
            // Card 74G: under the style's arched heads (round cave fronts, pointed windows) when it has them.
            if (shape != "wide" && !arch.empty()) ops.push_back({bld::archedOpening(arch, cs - ow / 2, cs + ow / 2, cz - oh / 2, cz + oh / 2)});
            else ops.push_back({rectRing(cs - ow / 2, cs + ow / 2, cz - oh / 2, cz + oh / 2)});
        }
        return ops;
    }, "thick walls, deep openings (" + shape + ")");
}

Did longWindow(const MoveContext& c, Work& w, std::vector<std::string>&)
{
    const Json& mv = *c.move;
    const double m = w.m;
    const int n = storeyCount(w);
    const double t = metres(mv, "wall", 0.4, 0.2, 1.2, m);
    const double share = value(mv, "width", 0.8, 0.3, 0.95), wh = metres(mv, "height", 0.9, 0.3, 2.5, m);
    const std::string at = word(mv, "at", "middle");
    const bool stagger = mv.flag("stagger", false);
    auto storeyFor = [&](int facadeIndex) {
        if (stagger) return n > 0 ? (facadeIndex * 2 + 1) % n : 0;
        if (at == "top") return n - 1;
        if (at == "ground") return 0;
        if (at == "middle") return n / 2;
        const int k = std::atoi(at.c_str());
        return std::clamp(k > 0 ? k - 1 : n / 2, 0, std::max(0, n - 1));
    };
    return rebuild(w, mv, "all", "all", t, metres(mv, "reveal", 0.06, 0, 1, m), "wall", [&](const Place& p, double h, double tt, std::mt19937&) {
        std::vector<Opening> ops;
        if (p.storey != storeyFor(p.f.index)) return ops;
        const auto [lo, hi] = usable(p.f, tt, 0.5 * m);
        const double L = (hi - lo) * share, hh = std::min(wh, h - 0.8 * m);
        if (L < 0.8 * m || hh < 0.2 * m) return ops;
        const double cs = (lo + hi) / 2, cz = std::min(h * 0.55, h - 0.4 * m - hh / 2);
        ops.push_back({rectRing(cs - L / 2, cs + L / 2, cz - hh / 2, cz + hh / 2)});
        return ops;
    }, "solid walls, one long window");
}

Did scatteredOpenings(const MoveContext& c, Work& w, std::vector<std::string>&)
{
    const Json& mv = *c.move;
    const double m = w.m;
    const double t = metres(mv, "wall", 0.45, 0.2, 1, m);
    const double density = value(mv, "density", 2.2, 0.5, 8);
    double smin = 0.5 * m, smax = 3.0 * m;
    if (const Json* r = mv.get("sizes"); r && r->isArray() && r->items.size() == 2 && r->items[0].isNumber() && r->items[1].isNumber())
        smin = std::clamp(r->items[0].n, 0.3, 4.0) * m, smax = std::clamp(r->items[1].n, r->items[0].n, 5.0) * m;
    return rebuild(w, mv, "all", "all", t, metres(mv, "reveal", 0.18, 0, 1, m), "wall", [&](const Place& p, double h, double tt, std::mt19937& g) {
        std::vector<Opening> ops;
        const auto [lo, hi] = usable(p.f, tt, 0.3 * m);
        if (hi - lo < 1 * m) return ops;
        const int want = std::max(1, int(std::lround(density * (hi - lo) * h / (100 * m * m) + uniform(g, -0.4, 0.4))));
        std::vector<std::array<double, 4>> boxes;
        for (int tries = 0; tries < want * 25 && int(boxes.size()) < want; ++tries) {
            const double sz = uniform(g, smin, smax), aspect = std::exp(uniform(g, -0.9, 0.9));
            const double ow = std::min(sz * std::sqrt(aspect), hi - lo), oh = std::min(sz / std::sqrt(aspect), h - 0.5 * m);
            if (ow < 0.25 * m || oh < 0.25 * m) continue;
            const double s0 = uniform(g, lo, hi - ow), z0 = uniform(g, 0.25 * m, h - 0.25 * m - oh);
            const std::array<double, 4> b{s0, s0 + ow, z0, z0 + oh};
            bool clear = true;
            for (const auto& o : boxes)
                if (b[0] < o[1] + 0.35 * m && o[0] < b[1] + 0.35 * m && b[2] < o[3] + 0.35 * m && o[2] < b[3] + 0.35 * m) clear = false;
            if (!clear) continue;
            boxes.push_back(b);
            ops.push_back({rectRing(b[0], b[1], b[2], b[3]), uniform(g, 0, 1) < 0.5 ? 0.05 * m : -1});
        }
        return ops;
    }, "scattered openings of many sizes");
}

Did undulatingWall(const MoveContext& c, Work& w, std::vector<std::string>&)
{
    const Json& mv = *c.move;
    const double m = w.m;
    const double amp = metres(mv, "amplitude", 1.2, 0.3, 4, m), t = metres(mv, "wall", 0.3, 0.2, 0.6, m);
    const double waves = value(mv, "waves", 3, 1, 8);
    // The wave on facade f at storey i: out of the facade line by amp/2 (1 - cos), meeting it at the ends; the wall t
    // thick behind, 0.7 of the storey high, glazed over it on the facade's line to the next floor.
    auto waveOn = [&](int i, const Facade& f) {
        const bld::Storey& s = storeyAt(w, i);
        const auto [lo, hi] = usable(f, t, 0.0);
        Ring outer, inner;
        const int k = std::max(24, int(waves * 16));
        for (int j = 0; j <= k; ++j) {
            const double sS = lo + (hi - lo) * j / k;
            const double d = amp / 2 * (1 - std::cos(2 * ON_PI * waves * (sS - lo) / std::max(hi - lo, 1e-9)));
            outer.push_back(Pt(f.a.x + f.x.x * sS + f.n.x * d, f.a.y + f.x.y * sS + f.n.y * d));
            inner.push_back(Pt(f.a.x + f.x.x * sS + f.n.x * (d - t), f.a.y + f.x.y * sS + f.n.y * (d - t)));
        }
        Ring ring = outer;
        ring.insert(ring.end(), inner.rbegin(), inner.rend());
        if (dn::urban::signedArea(ring) < 0) std::reverse(ring.begin(), ring.end());
        const double hw = s.height * 0.7;
        add(w, bld::Part::Wall, i, "wall", prismUp(ring, s.z, hw));
        auto* gl = ON_Brep::New();
        bld::appendBox(*gl, f.at(lo, s.z + hw, -t / 2), ON_3dVector(f.x.x, f.x.y, 0) * (hi - lo), ON_3dVector(0, 0, s.height - hw), ON_3dVector(f.n.x, f.n.y, 0) * (0.03 * m));
        add(w, bld::Part::Glass, i, "glass", gl);
    };
    // Card 74C2: `span` (or a region, its bays) waves only those stretches; the rest of the facade keeps its wall and
    // windows. A storey the region covers less than half of keeps its wall there.
    FacadeRegion reg;
    if (Did gap; !regionOf(mv, w, reg, gap)) return gap;
    if (reg.given) {
        auto places = placesOf(w, mv, "long", "all", &reg);
        std::map<std::pair<int, int>, std::vector<const Place*>> byFacade;
        for (Place& p : places) {
            const double h = storeyAt(w, p.storey).height;
            if (hiOf(p, storeyAt(w, p.storey)) - p.lo < 0.5 * h) continue;
            p.lo = 0, p.hi = h;
            byFacade[{p.storey, p.whole.index}].push_back(&p);
        }
        if (byFacade.empty()) return nothingIn(mv, reg, "long", "all");
        int stretches = 0;
        for (const auto& [key, ps] : byFacade) {
            const int i = key.first;
            rebuildStretches(w, i, ps.front()->whole, ps, t, [&](const Facade& seg, double, const std::vector<Opening>&, const std::vector<const Place*>&) {
                waveOn(i, seg);
                ++stretches;
            });
        }
        return {"waving walls" + inRegion(reg) + " (" + num(waves) + " waves a stretch, " + metresText(amp, m) + " deep) on " + std::to_string(stretches) +
                    " stretches of " + std::to_string(byFacade.size()) + " facades",
                {}, {}};
    }
    const auto places = placesOf(w, mv, "long", "all");
    if (places.empty()) return nothingThere(mv, "long", "all");
    std::map<int, std::vector<Facade>> byStorey;
    for (const Place& p : places) byStorey[p.storey].push_back(p.f);
    for (const auto& [i, fs] : byStorey) strip(w, i, fs, std::max(t, w.rules.wall * m) + 0.5 * m);
    int made = 0;
    for (const Place& p : places) {
        waveOn(p.storey, p.f);
        ++made;
    }
    return {"waving walls (" + num(waves) + " waves, " + metresText(amp, m) + " deep) on " + std::to_string(made) + " facades", {}, {}};
}

Did bigHoles(const MoveContext& c, Work& w, std::vector<std::string>&)
{
    const Json& mv = *c.move;
    const double m = w.m;
    const int n = storeyCount(w);
    const auto lv = levelsOf(word(mv, "levels", "all"), n);
    if (lv.empty()) return {{}, "no storeys", {}};
    const bld::Storey& s0 = storeyAt(w, lv.front());
    const bld::Storey& s1 = storeyAt(w, lv.back());
    const double z0 = s0.z, z1 = s1.z + s1.height, H = z1 - z0;
    const std::string shape = word(mv, "shape", "round");
    const double off = metres(mv, "offset", 2.4, 1, 6, m), t = metres(mv, "thickness", 0.5, 0.3, 1.2, m);
    double size = metres(mv, "size", 5.5, 1.5, 12, m);
    size = std::min(size, 0.8 * H);
    const auto fs = facadesOn(s0.plan, word(mv, "on", "all"), facingOf(w), m);
    if (fs.empty()) return nothingThere(mv, "all", "all");
    int holes = 0, screens = 0;
    for (const Facade& f0 : fs) {
        if (f0.length < size + 2 * m) continue;
        // the screen stands `off` out, as long as the facade and its corners' reach
        Facade f = f0;
        const double ext0 = f.convexStart ? off : 0, ext1 = f.convexEnd ? off - t : 0;
        f.a = Pt(f0.a.x - f0.x.x * ext0 + f0.n.x * off, f0.a.y - f0.x.y * ext0 + f0.n.y * off);
        f.length = f0.length + ext0 + ext1;
        f.b = Pt(f.a.x + f.x.x * f.length, f.a.y + f.x.y * f.length);
        f.convexEnd = false, f.convexStart = false;
        const int cols = std::max(1, floorCount(f.length / (size * 1.3))), rows = std::max(1, floorCount(H / (size * 1.2)));
        std::vector<Ring> hs;
        for (int r = 0; r < rows; ++r)
            for (int k = 0; k < cols; ++k) {
                const double cs = f.length * (k + 0.5) / cols, cz = H * (r + 0.5) / rows;
                const bool round = shape == "round" || (shape == "mixed" && (r + k) % 2 == 0);
                hs.push_back(round ? roundRing(cs, cz, size / 2, 28) : rectRing(cs - size / 2, cs + size / 2, cz - size / 2, cz + size / 2));
                ++holes;
            }
        auto* b = ON_Brep::New();
        ON_Plane pl(f.at(0, z0), ON_3dVector(f.x.x, f.x.y, 0), ON_3dVector::ZAxis);
        bld::appendPrism(*b, pl, rectRing(0, f.length, 0, H), hs, ON_3dVector(-f.n.x * t, -f.n.y * t, 0));
        add(w, bld::Part::Wall, lv.front(), "screen", b);
        ++screens;
    }
    if (!screens) return {{}, "the facades are shorter than a hole of " + metresText(size, m) + " and its margins", {}};
    return {std::to_string(screens) + " screen walls " + metresText(off, m) + " out, " + std::to_string(holes) + " " + shape + " holes of " + metresText(size, m), {}, {}};
}

Did wallPlates(const MoveContext& c, Work& w, std::vector<std::string>&)
{
    const Json& mv = *c.move;
    const double m = w.m;
    const std::string mode = word(mv, "mode", "extend");
    const double t = metres(mv, "thickness", 0.35, 0.15, 1, m), beyond = metres(mv, "beyond", 4, 1, 15, m);
    const double foot = footOf(w), top = topOf(w) + w.rules.slab * m;
    const double H = (top - foot) * value(mv, "height", 1.0, 0.3, 1.5);
    const int count = int(value(mv, "count", 2, 1, 6));
    const auto fs = facadesOn(storeyAt(w, 0).plan, word(mv, "on", mode == "extend" ? "long" : "front"), facingOf(w), m);
    if (fs.empty()) return nothingThere(mv, "long", "all");
    auto* b = ON_Brep::New();
    int made = 0;
    if (mode == "extend") {
        // the facades' planes run on past the corners (one end, then the other), and fins stand out of the facade
        for (size_t k = 0; k < fs.size() && made < count; ++k) {
            const Facade& f = fs[k];
            const bool startEnd = (k % 2) == 0;
            const double s0 = startEnd ? -beyond : f.length - t, s1 = startEnd ? t : f.length + beyond;
            bld::appendBox(*b, f.at(s0, foot, 0), ON_3dVector(f.x.x, f.x.y, 0) * (s1 - s0), ON_3dVector(0, 0, H), ON_3dVector(-f.n.x, -f.n.y, 0) * t);
            ++made;
            if (made < count && f.length > 8 * m) {
                // a fin square to the facade, a third along, standing out `beyond`
                const double sf = f.length * (startEnd ? 0.66 : 0.33);
                bld::appendBox(*b, f.at(sf, foot, -t / 2), ON_3dVector(f.x.x, f.x.y, 0) * t, ON_3dVector(0, 0, H * 0.82), ON_3dVector(f.n.x, f.n.y, 0) * (beyond + t / 2));
                ++made;
            }
        }
    } else {
        const double off = metres(mv, "offset", 4, 1, 12, m);
        for (size_t k = 0; k < fs.size() && made < count; ++k) {
            const Facade& f = fs[k];
            const int per = std::max(1, count / int(fs.size()));
            for (int j = 0; j < per && made < count; ++j) {
                const double len = std::min(f.length * 0.55, std::max(4 * m, f.length * 0.45));
                const double s0 = f.length * (j % 2 ? 0.48 : -0.08) + (j / 2) * 1.5 * m;
                const double d0 = off * (1 + 0.5 * j);
                const double hh = H * (j % 2 ? 0.75 : 1.08);
                bld::appendBox(*b, f.at(s0, foot, d0), ON_3dVector(f.x.x, f.x.y, 0) * len, ON_3dVector(0, 0, hh), ON_3dVector(f.n.x, f.n.y, 0) * t);
                ++made;
            }
        }
    }
    add(w, bld::Part::Wall, 0, "plate", b);
    return {std::to_string(made) + " wall plates (" + mode + "), " + metresText(H, m) + " high, " + metresText(t, m) + " thick", {}, {}};
}

Did gableWalls(const MoveContext& c, Work& w, std::vector<std::string>&)
{
    const Json& mv = *c.move;
    const double m = w.m;
    const int n = storeyCount(w);
    const std::string shape = word(mv, "shape", "stepped");
    const double rise = metres(mv, "rise", 1.4, 0.5, 4, m), t = metres(mv, "thickness", 0.4, 0.2, 0.8, m);
    const bld::Storey& top = storeyAt(w, n - 1);
    const double eave = top.z + top.height;
    const double ridge = std::max(footOf(w) + w.base->height, eave + 0.6 * m);
    const auto fs = facadesOn(top.plan, word(mv, "on", "ends"), facingOf(w), m);
    if (fs.empty()) return nothingThere(mv, "ends", "top");
    auto* b = ON_Brep::New();
    // Card 74G: each stepped tier's top capped by a dark tile coping wider than the wall, its outer end turned up in a
    // small "horse head": white walls under dark caps (a bare stepped outline read as a saw's teeth).
    auto* caps = ON_Brep::New();
    for (const Facade& f : fs) {
        const double L = f.length, zb = eave - 0.6 * m - top.z;
        std::vector<std::array<double, 4>> runs;  // u0, u1, z (from the storey's foot), outward end (-1 left, +1 right, 0 none)
        const double peak = ridge + rise - top.z, low = eave + 0.5 * rise - top.z;
        Ring r;
        r.push_back(Pt(0, zb));
        r.push_back(Pt(L, zb));
        if (shape == "stepped") {
            const int steps = 3;
            for (int k = 0; k < steps; ++k) {  // up from the right end
                const double s0 = L - L * k / (2 * steps + 1), s1 = L - L * (k + 1) / (2 * steps + 1), z = low + (peak - low) * k / steps;
                r.push_back(Pt(s0, z)), r.push_back(Pt(s1, z));
                runs.push_back({s1, s0, z, 1.0});
                runs.push_back({L - s0, L - s1, z, -1.0});
            }
            runs.push_back({L * steps / (2 * steps + 1), L * (steps + 1.0) / (2 * steps + 1), peak, 0.0});
            const double zt = peak;
            r.push_back(Pt(L * (steps + 0.0) / (2 * steps + 1), zt)), r.push_back(Pt(L * (steps + 1.0) / (2 * steps + 1), zt));
            r.erase(r.end() - 2, r.end());
            r.push_back(Pt(L - L * steps / (2 * steps + 1), peak)), r.push_back(Pt(L * steps / (2 * steps + 1), peak));
            for (int k = steps - 1; k >= 0; --k) {
                const double s1 = L * (k + 1) / (2 * steps + 1), s0 = L * k / (2 * steps + 1), z = low + (peak - low) * k / steps;
                r.push_back(Pt(s1, z)), r.push_back(Pt(s0, z));
            }
        } else if (shape == "wok") {
            // a tall rounded hump: straight up near the ends, a half round over the middle
            const double inset = L * 0.18, rad = (L - 2 * inset) / 2, spring = peak - rad;
            r.push_back(Pt(L - inset * 0.6, low));
            r.push_back(Pt(L - inset, std::max(low, spring)));
            for (int k = 1; k < 16; ++k) {
                const double a = ON_PI * k / 16;
                r.push_back(Pt(L / 2 + rad * std::cos(a), std::max(low, spring) + rad * std::sin(a)));
            }
            r.push_back(Pt(inset, std::max(low, spring)));
            r.push_back(Pt(inset * 0.6, low));
        } else {
            // curved: a soft arc from the eaves to over the ridge
            for (int k = 0; k <= 16; ++k) {
                const double u = double(k) / 16, s = L * (1 - u);
                r.push_back(Pt(s, low + (peak - low) * std::sin(ON_PI * u)));
            }
        }
        if (r.size() < 3) continue;
        // drop repeated points
        Ring q;
        for (const Pt& p : r)
            if (q.empty() || p.DistanceTo(q.back()) > 1e-6 * m) q.push_back(p);
        if (q.size() > 2 && q.front().DistanceTo(q.back()) < 1e-6 * m) q.pop_back();
        if (dn::urban::signedArea(q) < 0) std::reverse(q.begin(), q.end());
        ON_Plane pl(f.at(0, top.z), ON_3dVector(f.x.x, f.x.y, 0), ON_3dVector::ZAxis);
        bld::appendPrism(*b, pl, q, {}, ON_3dVector(-f.n.x * t, -f.n.y * t, 0));
        const double over = 0.14 * m, capH = std::clamp(0.18 * rise, 0.18 * m, 0.4 * m), head = 0.45 * m;
        ON_Plane cp(f.at(0, top.z) + ON_3dVector(f.n.x, f.n.y, 0) * over, ON_3dVector(f.x.x, f.x.y, 0), ON_3dVector::ZAxis);
        const ON_3dVector through(-f.n.x * (t + 2 * over), -f.n.y * (t + 2 * over), 0);
        for (const auto& rn : runs) {
            const double u0 = rn[0] - (rn[3] < 0 ? over : 0), u1 = rn[1] + (rn[3] > 0 ? over : 0), z = rn[2];
            if (!(u1 - u0 > 0.2 * m)) continue;
            bld::appendPrism(*caps, cp, {Pt(u0, z), Pt(u1, z), Pt(u1, z + capH), Pt(u0, z + capH)}, {}, through);
            if (rn[3] != 0) {
                // The horse head: the cap's outer end raised and carried out a little.
                const double e = rn[3] > 0 ? u1 : u0, d = rn[3] > 0 ? 1.0 : -1.0;
                const double a = e - d * head, bb = e + d * 0.12 * m;
                bld::appendPrism(*caps, cp, {Pt(std::min(a, bb), z + capH), Pt(std::max(a, bb), z + capH), Pt(std::max(a, bb), z + 2.2 * capH),
                                             Pt(std::min(a, bb), z + 2.2 * capH)}, {}, through);
            }
        }
    }
    add(w, bld::Part::Wall, n - 1, "gable", b);
    if (caps->m_F.Count() > 0) add(w, bld::Part::Wall, n - 1, "cap", caps);  // part of the wall, in the roof's material
    else delete caps;
    return {std::to_string(fs.size()) + " " + shape + " gable walls rising " + metresText(rise, m) + " over the roof", {}, {}};
}

// ---- skins: each facade over the whole height of the storeys named (one piece, on the lowest of them)

struct Span {
    Facade f;
    int storey = 0;
    double z0 = 0, z1 = 0;
};
// Card 74C2: with a region, each span is one stretch of a facade (cut down to it, its heights clipped to the region's;
// its storey the lowest it reaches).
std::vector<Span> spansOf(const Work& w, const Json& mv, const std::string& onDefault, const std::string& levelsDefault, const FacadeRegion* reg = nullptr)
{
    std::vector<Span> out;
    const int n = storeyCount(w);
    const auto lv = levelsOf(word(mv, "levels", levelsDefault), n);
    if (lv.empty()) return out;
    if (reg && reg->given) {
        Json plain = mv;
        plain.set("on", Json::string(onOf(mv, onDefault, reg)));
        const auto [zLo, zHi] = heightOf(w, lv);
        for (const Span& sp : spansOf(w, plain, onDefault, levelsDefault))
            for (const FacadeRect& r : rectsOn(*reg, sp.f, zLo, zHi, w.m)) {
                const double z0 = std::max(sp.z0, r.z0), z1 = std::min(sp.z1, r.z1);
                if (z1 - z0 < 0.05 * w.m) continue;
                int st = sp.storey;
                while (st + 1 < n && storeyAt(w, st + 1).z <= z0 + 1e-9 * w.m) ++st;
                out.push_back({subFacade(sp.f, r.s0, r.s1), st, z0, z1});
            }
        return out;
    }
    // runs of storeys one over the other with the same plan's facade (the lowest storey's facades)
    size_t i = 0;
    while (i < lv.size()) {
        size_t j = i;
        while (j + 1 < lv.size() && lv[j + 1] == lv[j] + 1 && storeyAt(w, lv[j + 1]).plan.outer.size() == storeyAt(w, lv[i]).plan.outer.size() &&
               std::fabs(storeyAt(w, lv[j + 1]).plan.area() - storeyAt(w, lv[i]).plan.area()) < 0.01 * storeyAt(w, lv[i]).plan.area())
            ++j;
        const bld::Storey& a = storeyAt(w, lv[i]);
        const bld::Storey& b = storeyAt(w, lv[j]);
        for (const Facade& f : facadesOn(a.plan, word(mv, "on", onDefault), facingOf(w), w.m)) out.push_back({f, lv[i], a.z, b.z + b.height});
        i = j + 1;
    }
    return out;
}

Did stickLattice(const MoveContext& c, Work& w, std::vector<std::string>& notes)
{
    const Json& mv = *c.move;
    const double m = w.m;
    const std::string ori = word(mv, "orientation", "vertical");
    const double sz = metres(mv, "size", 0.08, 0.03, 0.3, m), off = metres(mv, "offset", 0.45, 0.1, 2, m);
    const double sp = atLeast(metres(mv, "spacing", 0.35, 0.1, 1.5, m), legible(w) * 0.6, notes, "sticks", w);
    const double dep = metres(mv, "depth", 0.12, 0.03, 0.6, m);
    FacadeRegion reg;
    if (Did gap; !regionOf(mv, w, reg, gap)) return gap;
    const auto spans = spansOf(w, mv, "all", "all", &reg);
    if (spans.empty()) return nothingIn(mv, reg, "all", "all");
    const int seed = int(value(mv, "seed", 1, 0, 1e6));
    // Card 73A: the screen in leaves residents swing open (StateDraw.h): each leaf `width` wide and a storey high, its
    // angle drawn from the states ("shut=0:0.7 open=60-90:0.3"; or open_share and angle [lo, hi]); an open leaf leaves
    // its place in the screen empty and stands turned out on its hinge.
    namespace sd = dn::arch::states;
    const Json* sh = mv.get("shutters");
    const bool leaves = sh && sh->isObject() && ori == "vertical";
    if (sh && sh->isObject() && ori != "vertical") notes.push_back("shutters only on a vertical lattice: left out");
    sd::Distribution leafStates;
    double leafW = 1.2 * m;
    std::string hinge = "random";
    if (leaves) {
        leafW = metres(*sh, "width", 1.2, 0.4, 4, m);
        hinge = word(*sh, "hinge", "random");
        if (hinge != "left" && hinge != "right" && hinge != "random") return {{}, {}, "shutters.hinge is left, right or random, not \"" + hinge + "\""};
        std::string why;
        if (const std::string st = sh->str("states"); !st.empty()) {
            if (!sd::readTiers(st, leafStates, why, 0, 180)) return {{}, {}, "shutters.states: " + why};
        } else {
            const double share = value(*sh, "open_share", 0.3, 0, 1);
            double lo = 60, hi = 90;
            if (const Json* a = sh->get("angle"); a && a->isArray() && a->items.size() == 2) lo = a->items[0].n, hi = a->items[1].n;
            lo = std::clamp(lo, 0.0, 180.0), hi = std::clamp(hi, lo, 180.0);
            if (share < 1) leafStates.tiers.push_back({"shut", 0, 0, 1 - share});
            if (share > 0) leafStates.tiers.push_back({"open", lo, hi, share});
        }
        leafStates.seed = int(value(*sh, "seed", value(mv, "seed", 1, 0, 1e6), 0, 1e6));
    }
    long sticks = 0;
    int leafCount = 0, opened = 0;
    for (const Span& sp0 : spans) {
        auto* b = ON_Brep::New();
        const Facade& f = sp0.f;
        const double e0 = f.convexStart ? -off : 0, e1 = f.length + (f.convexEnd ? off : 0);
        const double H = sp0.z1 - sp0.z0;
        auto g = rngFor(seed, f.index, sp0.storey);
        // the open leaves of this span: [s0, s1] along it, z range, angle, hinge at s0 (true) or s1
        struct Leaf {
            double s0, s1, z0, z1, angle;
            bool hingeStart;
        };
        std::vector<Leaf> open;
        if (leaves) {
            const int nl = std::max(1, roundCount((e1 - e0) / leafW));
            const double lw = (e1 - e0) / nl;
            for (int st = sp0.storey; st < storeyCount(w) && storeyAt(w, st).z < sp0.z1 - 0.01 * m; ++st) {
                const double za = std::max(sp0.z0, storeyAt(w, st).z), zb = std::min(sp0.z1, storeyAt(w, st).z + storeyAt(w, st).height);
                for (int k = 0; k < nl; ++k) {
                    auto gl = sd::unitStream(leafStates.seed, f.index * 1000 + k, st + 1);
                    const auto d = sd::drawUnit(leafStates, gl, 1);
                    sd::recordUnit("stick_lattice", f.index, k, st + 1, leafStates, d);  // card 74B: apply_move's answer
                    ++leafCount;
                    const double s0 = e0 + k * lw, s1 = s0 + lw;
                    // the leaf's frame: top and bottom rails (shut or open)
                    Leaf L{s0, s1, za, zb, d.empty() ? 0.0 : d[0].value, true};
                    L.hingeStart = hinge == "left" ? true : hinge == "right" ? false : dn::UniformInt(0, 1)(gl) == 0;
                    if (L.angle > 1) {
                        open.push_back(L);
                        ++opened;
                    } else {
                        boxOn(*b, f, s0 + 0.01 * m, s1 - 0.01 * m, za, za + sz, off, off + dep);
                        boxOn(*b, f, s0 + 0.01 * m, s1 - 0.01 * m, zb - sz, zb, off, off + dep);
                    }
                }
            }
        }
        auto inOpen = [&](double s, double za, double zb) {
            for (const Leaf& L : open)
                if (s + sz > L.s0 && s < L.s1 && za < L.z1 - 1e-6 && zb > L.z0 + 1e-6) return &L;
            return static_cast<const Leaf*>(nullptr);
        };
        if (ori == "vertical" || ori == "crossed" || ori == "random") {
            const double step = ori == "random" ? sp * 0.8 : sp;
            for (double s = e0 + step / 2; s < e1 - sz; s += step * (ori == "random" ? uniform(g, 0.6, 1.6) : 1)) {
                if (!open.empty()) {  // card 73A: the stick in pieces between the open leaves' heights
                    std::vector<std::pair<double, double>> cut;
                    for (const Leaf& L : open)
                        if (s + sz > L.s0 && s < L.s1) cut.push_back({L.z0 - sp0.z0, L.z1 - sp0.z0});
                    if (!cut.empty()) {
                        for (const auto& [a, c] : without(H, cut))
                            if (c - a > 0.05 * m) boxOn(*b, f, s, s + sz, sp0.z0 + a, sp0.z0 + c, off, off + dep), ++sticks;
                        continue;
                    }
                }
                double za = 0, zb = H;
                if (ori == "random") {
                    if (uniform(g, 0, 1) < 0.22) za = uniform(g, 0, 0.35) * H;
                    if (uniform(g, 0, 1) < 0.22) zb = H * uniform(g, 0.65, 1.0);
                }
                const double dd = ori == "random" ? off + uniform(g, -0.4, 0.4) * dep : off;
                boxOn(*b, f, s, s + sz, sp0.z0 + za, sp0.z0 + zb, dd, dd + dep);
                ++sticks;
            }
        }
        if (ori == "horizontal" || ori == "crossed") {
            const double step = ori == "crossed" ? sp * 2.2 : sp;
            const double d0 = ori == "crossed" ? off + dep : off;
            for (double z = step / 2; z < H - sz; z += step) {
                boxOn(*b, f, e0, e1, sp0.z0 + z, sp0.z0 + z + sz, d0, d0 + dep);
                ++sticks;
            }
        }
        // card 73A: each open leaf, its sticks and rails turned out about the hinge (a piece of their own)
        ON_Brep* turned = open.empty() ? nullptr : ON_Brep::New();
        for (const Leaf& L : open) {
            auto* lb = ON_Brep::New();
            for (double s = e0 + sp / 2 + std::ceil((L.s0 - e0 - sp / 2) / sp - 1e-9) * sp; s < L.s1 - sz; s += sp) boxOn(*lb, f, s, s + sz, L.z0, L.z1, off, off + dep), ++sticks;
            boxOn(*lb, f, L.s0 + 0.01 * m, L.s1 - 0.01 * m, L.z0, L.z0 + sz, off, off + dep);
            boxOn(*lb, f, L.s0 + 0.01 * m, L.s1 - 0.01 * m, L.z1 - sz, L.z1, off, off + dep);
            const ON_3dPoint pivot = f.at(L.hingeStart ? L.s0 : L.s1, 0, off + dep / 2);
            // out from the wall: the far edge swings toward the facade's normal
            const double a = (L.hingeStart ? -1 : 1) * L.angle * ON_PI / 180;
            ON_Xform rot;
            rot.Rotation(a, ON_3dVector::ZAxis, pivot);
            lb->Transform(rot);
            turned->Append(*lb);
            delete lb;
        }
        // card 74C2: a stretch of lattice framed (rails top and bottom, posts at its ends), so it reads as a panel set in
        // the facade, not a screen cut off
        if (reg.given && mv.flag("frame", true)) {
            auto* fr = ON_Brep::New();  // a piece of its own, its rails and posts meeting without overlapping
            const double fw = 1.5 * sz;
            boxOn(*fr, f, e0, e1, sp0.z0, sp0.z0 + fw, off, off + dep);
            boxOn(*fr, f, e0, e1, sp0.z1 - fw, sp0.z1, off, off + dep);
            boxOn(*fr, f, e0, e0 + fw, sp0.z0 + fw, sp0.z1 - fw, off, off + dep);
            boxOn(*fr, f, e1 - fw, e1, sp0.z0 + fw, sp0.z1 - fw, off, off + dep);
            add(w, bld::Part::Wall, sp0.storey, "lattice frame", fr);
        }
        add(w, bld::Part::Wall, sp0.storey, "lattice", b);
        if (turned) add(w, bld::Part::Wall, sp0.storey, "lattice", turned);
    }
    // over the roof too: sticks across the top plan's box
    if (mv.flag("roof", false)) {
        const bld::Storey& top = storeyAt(w, storeyCount(w) - 1);
        const dn::urban::Obb bx = boxOf(top.plan);
        const ON_2dVector v(-bx.u.y, bx.u.x);
        const double z = top.z + top.height + w.rules.slab * m + 0.6 * m;
        auto* b = ON_Brep::New();
        for (double t = -bx.hu + sp; t < bx.hu - sp / 2; t += sp * 1.2) {
            const Pt p = bx.c + bx.u * t - v * (bx.hv + off);
            bld::appendBox(*b, ON_3dPoint(p.x, p.y, z), ON_3dVector(bx.u.x, bx.u.y, 0) * sz, ON_3dVector(v.x, v.y, 0) * (2 * (bx.hv + off)), ON_3dVector(0, 0, dep));
            ++sticks;
        }
        add(w, bld::Part::Roof, storeyCount(w), "lattice", b);
    }
    return {std::to_string(sticks) + " sticks (" + ori + ", " + metresText(sp, m) + " apart, " + metresText(off, m) + " out)" + inRegion(reg) +
                (leaves ? "; " + std::to_string(leafCount) + " leaves " + metresText(leafW, m) + " wide, " + std::to_string(opened) + " swung open" : std::string()),
            {}, {}};
}

Did louvres(const MoveContext& c, Work& w, std::vector<std::string>& notes)
{
    const Json& mv = *c.move;
    const double m = w.m;
    const std::string ori = word(mv, "orientation", "horizontal");
    const double dep = metres(mv, "depth", 0.5, 0.1, 2, m), off = metres(mv, "offset", 0.25, 0, 1.5, m), th = metres(mv, "thickness", 0.06, 0.02, 0.4, m);
    int count = int(value(mv, "count", 3, 1, 8));
    const double sp = atLeast(metres(mv, "spacing", 1.2, 0.3, 4, m), legible(w), notes, "fins", w);
    if (storeyCount(w) > 8 && count > 1) {
        notes.push_back("one blade a storey on a building this tall (asked " + std::to_string(count) + ")");
        count = 1;
    }
    FacadeRegion reg;
    if (Did gap; !regionOf(mv, w, reg, gap)) return gap;
    const auto spans = spansOf(w, mv, "all", "all", &reg);
    if (spans.empty()) return nothingIn(mv, reg, "all", "all");
    long blades = 0;
    for (const Span& s : spans) {
        auto* b = ON_Brep::New();
        const Facade& f = s.f;
        if (ori == "horizontal" || ori == "eggcrate") {
            for (int i = s.storey; i < storeyCount(w); ++i) {
                const bld::Storey& st = storeyAt(w, i);
                if (st.z >= s.z1 - 1e-6) break;
                const int k = ori == "eggcrate" ? 1 : count;
                for (int j = 0; j < k; ++j) {
                    const double z = ori == "eggcrate" ? st.z + st.height - th : st.z + st.height * (j + 0.5) / k;
                    if (z < s.z0 - 1e-9 * m || z + th > s.z1 + 1e-9 * m) continue;  // card 74C2: within the region's heights
                    boxOn(*b, f, 0, f.length, z, z + th, off, off + dep);
                    ++blades;
                }
            }
        }
        if (ori == "vertical" || ori == "eggcrate") {
            for (double sS = sp / 2; sS < f.length - th; sS += sp) {
                boxOn(*b, f, sS, sS + th, s.z0, s.z1, off, off + dep);
                ++blades;
            }
        }
        add(w, bld::Part::Wall, s.storey, "louvre", b);
    }
    return {std::to_string(blades) + " louvres (" + ori + ", " + metresText(dep, m) + " deep)" + inRegion(reg), {}, {}};
}

Did perforated(const MoveContext& c, Work& w, std::vector<std::string>& notes)
{
    const Json& mv = *c.move;
    const double m = w.m;
    double hole = metres(mv, "hole", 0.35, 0.1, 1, m), sp = metres(mv, "spacing", 0.85, 0.2, 2, m);
    if (sp < legible(w)) {
        const double k = legible(w) / sp;
        hole *= k, sp *= k;
        notes.push_back("the holes drawn " + num(std::round(k * 10) / 10) + " times larger: legible on a building this tall");
    }
    const double pw = metres(mv, "panel", 3, 1, 6, m);
    const double off = metres(mv, "offset", 0.3, 0.1, 1.5, m), th = metres(mv, "thickness", 0.05, 0.02, 0.2, m);
    const bool round = word(mv, "shape", "square") == "round";
    const int seed = int(value(mv, "seed", 1, 0, 1e6));
    const double vary = value(mv, "vary", 0, 0, 1);
    FacadeRegion reg;
    if (Did gap; !regionOf(mv, w, reg, gap)) return gap;
    const auto places = placesOf(w, mv, "all", "all", &reg);
    if (places.empty()) return nothingIn(mv, reg, "all", "all");
    std::vector<std::string>& said = notes;
    {
        // the building kept light: at most about 3000 square holes (1500 round ones, each 8 sides), the grid coarsened (said) when more
        double est = 0;
        for (const Place& p : places) est += p.f.length * (hiOf(p, storeyAt(w, p.storey)) - p.lo) / (sp * sp);
        const double most = round ? 1500 : 3000;
        if (est > most) {
            const double k = std::sqrt(est / most);
            sp *= k, hole *= k;
            said.push_back("the hole grid coarsened " + num(std::round(k * 10) / 10) + " times to keep the building light (" + num(std::round(est)) + " holes asked)");
        }
    }
    long panels = 0, holes = 0;
    for (const Place& p : places) {
        const bld::Storey& s = storeyAt(w, p.storey);
        auto* b = ON_Brep::New();
        const Facade& f = p.f;
        const int np = std::max(1, roundCount(f.length / pw));
        const double w1 = f.length / np, gap = 0.04 * m;
        auto g = rngFor(seed, f.index, p.storey);
        for (int k = 0; k < np; ++k) {
            const double s0 = k * w1 + gap / 2, s1 = (k + 1) * w1 - gap / 2, z0 = p.lo + 0.05 * m, z1 = hiOf(p, s) - 0.05 * m;
            std::vector<Ring> hs;
            const int nc = std::max(1, floorCount((s1 - s0) / sp)), nr = std::max(1, floorCount((z1 - z0) / sp));
            for (int r = 0; r < nr; ++r)
                for (int q = 0; q < nc; ++q) {
                    const double cs = s0 + (s1 - s0) * (q + 0.5) / nc, cz = z0 + (z1 - z0) * (r + 0.5) / nr;
                    const double hh = hole * (vary > 0 ? uniform(g, 1 - vary, 1) : 1);
                    if (hh < 0.04 * m) continue;
                    hs.push_back(round ? roundRing(cs, cz, hh / 2, 8) : rectRing(cs - hh / 2, cs + hh / 2, cz - hh / 2, cz + hh / 2));
                }
            holes += long(hs.size());
            ON_Plane pl(f.at(0, s.z, off + th), ON_3dVector(f.x.x, f.x.y, 0), ON_3dVector::ZAxis);
            bld::appendPrism(*b, pl, rectRing(s0, s1, z0, z1), hs, ON_3dVector(-f.n.x * th, -f.n.y * th, 0));
            ++panels;
        }
        add(w, bld::Part::Wall, p.storey, "panel", b);
    }
    return {std::to_string(panels) + " perforated panels, " + std::to_string(holes) + " holes" + inRegion(reg), {}, {}};
}

Did doubleSkin(const MoveContext& c, Work& w, std::vector<std::string>&)
{
    const Json& mv = *c.move;
    const double m = w.m;
    const double off = metres(mv, "offset", 0.9, 0.4, 2, m), mod = metres(mv, "module", 1.5, 0.9, 4, m);
    const bool walk = mv.flag("walkways", true);
    FacadeRegion reg;
    if (Did gap; !regionOf(mv, w, reg, gap)) return gap;
    const auto spans = spansOf(w, mv, "all", "all", &reg);
    if (spans.empty()) return nothingIn(mv, reg, "all", "all");
    for (const Span& s : spans) {
        const Facade& f = s.f;
        const double e0 = f.convexStart ? -off : 0, e1 = f.length + (f.convexEnd ? off : 0);
        auto* gl = ON_Brep::New();
        boxOn(*gl, f, e0, e1, s.z0, s.z1, off, off + 0.03 * m);
        add(w, bld::Part::Glass, s.storey, "skin", gl);
        auto* posts = ON_Brep::New();
        for (double sS = e0; sS <= e1 + 1e-6; sS += mod) boxOn(*posts, f, sS - 0.03 * m, sS + 0.03 * m, s.z0, s.z1, off - 0.12 * m, off);
        add(w, bld::Part::Frame, s.storey, "skin", posts);
        if (walk) {
            auto* wk = ON_Brep::New();
            for (int i = s.storey; i < storeyCount(w); ++i) {
                const bld::Storey& st = storeyAt(w, i);
                if (st.z >= s.z1 - 1e-6) break;
                if (i > 0 && st.z > s.z0 + 1e-9 * m) boxOn(*wk, f, 0, f.length, st.z - 0.05 * m, st.z, 0, off - 0.12 * m);
            }
            add(w, bld::Part::Slab, s.storey, "walkway", wk);
        }
    }
    return {std::to_string(spans.size()) + " facades double-skinned " + metresText(off, m) + " out" + inRegion(reg), {}, {}};
}

// Lines across the solid parts of a facade at the given heights (from the storey's foot), as thin plates standing out.
int coursesOn(ON_Brep& b, const Work& w, const Place& p, const std::vector<double>& zs, double out, double th)
{
    const bld::Storey& s = storeyAt(w, p.storey);
    const auto glass = glassOn(w, p.storey, p.f, s.z, s.height);
    int n = 0;
    // A course at a window's sill or head less its margin (a course height dividing the storey's) is a tie: decided
    // within a millionth of a metre, so metres and millimetres decide alike.
    const double eps = 1e-6 * w.m;
    for (double z : zs) {
        if (z < p.lo - eps || z > hiOf(p, s) + eps) continue;  // card 74C2: within the region's heights
        std::vector<std::pair<double, double>> cut;
        for (const auto& g : glass)
            if (z > g[2] - 0.05 * w.m - eps && z < g[3] + 0.05 * w.m + eps) cut.push_back({g[0] - 0.05 * w.m, g[1] + 0.05 * w.m});
        for (const auto& [a, e] : without(p.f.length, cut)) {
            if (e - a < 0.2 * w.m - eps) continue;
            ledgeOn(b, p.f, a, e, s.z + z, out);
            ++n;
        }
        (void)th;
    }
    return n;
}

Did brickBond(const MoveContext& c, Work& w, std::vector<std::string>& notes)
{
    const Json& mv = *c.move;
    const double m = w.m;
    const std::string bond = word(mv, "bond", "stretcher");
    FacadeRegion reg;
    if (Did gap; !regionOf(mv, w, reg, gap)) return gap;
    const auto places = placesOf(w, mv, "all", "all", &reg);
    if (places.empty()) return nothingIn(mv, reg, "all", "all");
    long n = 0;
    if (bond == "decorative") {
        // a screen of bricks in front of the facade, every other one left out (a hit-and-miss wall)
        double cell = atLeast(metres(mv, "cell", 0.6, 0.2, 1, m), 2 * legible(w), notes, "bricks", w);
        const double off = metres(mv, "offset", 0.35, 0.1, 1.5, m);
        double est = 0;
        for (const Place& p : places) est += p.f.length * (hiOf(p, storeyAt(w, p.storey)) - p.lo) / (cell * cell);
        if (est > 4000) {
            const double k = std::sqrt(est / 4000);
            cell *= k;
            notes.push_back("the bricks drawn " + num(std::round(k * 10) / 10) + " times larger to keep the building light");
        }
        for (const Place& p : places) {
            const bld::Storey& s = storeyAt(w, p.storey);
            auto* b = ON_Brep::New();
            const double bh = cell * 0.5, eps = 1e-6 * m;
            // rows and bricks counted, not summed (a sum of 0.3s drifts from a sum of 300s): the same in any unit
            for (int row = 0;; ++row) {
                const double z = p.lo + 0.1 * m + row * bh;
                if (z + bh > hiOf(p, s) - 0.05 * m + eps) break;
                for (int k = 0;; ++k) {
                    const double sS = (row % 2) * cell + 2 * k * cell;
                    if (sS + cell > p.f.length + eps) break;
                    boxOn(*b, p.f, sS, sS + cell, s.z + z, s.z + z + bh * 0.96, off, off + 0.2 * m);
                    ++n;
                }
            }
            add(w, bld::Part::Wall, p.storey, "brick screen", b);
        }
        return {std::to_string(n) + " bricks in a hit-and-miss screen" + inRegion(reg), {}, {}};
    }
    const double course = atLeast(metres(mv, "course", bond == "header" ? 0.6 : 0.45, 0.2, 1, m), legible(w), notes, "courses", w);
    for (const Place& p : places) {
        const bld::Storey& s = storeyAt(w, p.storey);
        auto* b = ON_Brep::New();
        // Courses counted, not summed (0.3 added up ten times is not 3, 300 added up is 3000), and the ties at the
        // storey's top and the windows' edges decided within a millionth of a metre: the same in any unit.
        const double eps = 1e-6 * m;
        std::vector<double> zs;
        for (int i = 1; i * course < s.height - 0.05 * m - eps; ++i) zs.push_back(i * course);
        n += coursesOn(*b, w, p, zs, 0.04 * m, 0.04 * m);
        if (bond == "header") {
            // upright joints, staggered course by course
            const auto glass = glassOn(w, p.storey, p.f, s.z, s.height);
            for (int row = 0; (row + 1) * course <= s.height + eps; ++row) {
                const double z = row * course;
                if (z < p.lo - eps || z + course > hiOf(p, s) + eps) continue;  // card 74C2: within the region's heights
                for (int k = 0;; ++k) {
                    const double sS = (row % 2 ? course : course / 2 + course) + 2 * k * course;
                    if (sS >= p.f.length - 0.1 * m - eps) break;
                    bool inGlass = false;
                    for (const auto& g : glass)
                        inGlass = inGlass || (sS > g[0] - 0.1 * m - eps && sS < g[1] + 0.1 * m + eps && z + course > g[2] + eps && z < g[3] - eps);
                    if (inGlass) continue;
                    finOn(*b, p.f, sS, s.z + z, s.z + z + course, 0.04 * m);
                    ++n;
                }
            }
        }
        add(w, bld::Part::Wall, p.storey, "brick", b);
    }
    return {std::to_string(n) + " brick courses (" + bond + ")" + inRegion(reg), {}, {}};
}

Did tileWall(const MoveContext& c, Work& w, std::vector<std::string>& notes)
{
    const Json& mv = *c.move;
    const double m = w.m;
    const double density = value(mv, "density", 2.5, 0.5, 6);
    const double sp = atLeast(metres(mv, "spacing", 0.14, 0.06, 0.3, m), legible(w) * 0.5, notes, "tile courses", w);
    double pmin = 1 * m, pmax = 3.2 * m;
    if (const Json* r = mv.get("sizes"); r && r->isArray() && r->items.size() == 2 && r->items[0].isNumber() && r->items[1].isNumber())
        pmin = std::clamp(r->items[0].n, 0.5, 4.0) * m, pmax = std::clamp(r->items[1].n, r->items[0].n, 6.0) * m;
    const int seed = int(value(mv, "seed", 1, 0, 1e6));
    FacadeRegion reg;
    if (Did gap; !regionOf(mv, w, reg, gap)) return gap;
    const auto places = placesOf(w, mv, "all", "all", &reg);
    if (places.empty()) return nothingIn(mv, reg, "all", "all");
    long slats = 0, patches = 0;
    for (const Place& p : places) {
        const bld::Storey& s = storeyAt(w, p.storey);
        const double lo = p.lo, hh = hiOf(p, s) - p.lo;  // card 74C2: the region's heights in the storey
        const auto glass = glassOn(w, p.storey, p.f, s.z, s.height);
        auto g = rngFor(seed, p.f.index, p.storey);
        auto* b = ON_Brep::New();
        const int want = std::max(1, roundCount(density * p.f.length * hh / (100 * m * m)));
        for (int k = 0, tries = 0; k < want && tries < want * 20; ++tries) {
            // card 74D: when the big ones find no wall between the windows, smaller ones are tried (some seeds left a
            // house with large windows bare)
            const double shrink = tries < want * 10 ? 1.0 : 0.5;
            const double pw = std::min(uniform(g, pmin, pmax) * shrink, p.f.length * 0.8), ph = std::min(uniform(g, pmin * 0.6, pmax * 0.7) * shrink, hh - 0.2 * m);
            if (pw < 0.4 * m || ph < 0.3 * m) break;
            const double s0 = uniform(g, 0.1 * m, p.f.length - pw - 0.1 * m), z0 = lo + uniform(g, 0.1 * m, hh - ph - 0.1 * m);
            bool clear = true;
            for (const auto& gl : glass) clear = clear && !(s0 < gl[1] && gl[0] < s0 + pw && z0 < gl[3] && gl[2] < z0 + ph);
            if (!clear) continue;
            ++k, ++patches;
            const bool tilt = uniform(g, 0, 1) < 0.5;  // the courses of a patch lean one way or the other
            for (double z = z0; z < z0 + ph; z += sp) {
                const double d = tilt ? 0.07 * m : 0.04 * m;
                ledgeOn(*b, p.f, s0, s0 + pw, s.z + z, d);
                ++slats;
            }
        }
        add(w, bld::Part::Wall, p.storey, "tiles", b);
    }
    return {std::to_string(patches) + " patches of recycled tiles (" + std::to_string(slats) + " courses)" + inRegion(reg), {}, {}};
}

Did verticalRibs(const MoveContext& c, Work& w, std::vector<std::string>& notes)
{
    const Json& mv = *c.move;
    const double m = w.m;
    const std::string mode = word(mv, "mode", "fins");
    const bool buttress = mode == "buttress";
    const double sp = atLeast(metres(mv, "spacing", buttress ? 6 : 1.5, 0.6, 8, m), legible(w), notes, "ribs", w);
    const double dep = metres(mv, "depth", buttress ? 1.4 : 0.3, 0.1, 3, m);
    const double wd = metres(mv, "width", buttress ? 0.7 : 0.1, 0.05, 1.2, m);
    FacadeRegion reg;
    if (Did gap; !regionOf(mv, w, reg, gap)) return gap;
    const auto spans = spansOf(w, mv, "all", "all", &reg);
    if (spans.empty()) return nothingIn(mv, reg, "all", "all");
    // card 74C2: fins in a region are framed (a rail at each floor and at the stretch's top and foot, a post at each
    // end: storey-high frames filled with fins, a bookcase); `frame` false leaves them bare, true frames them anywhere
    const bool framed = !buttress && mv.flag("frame", reg.given);
    long ribs = 0;
    for (const Span& s : spans) {
        auto* b = ON_Brep::New();
        const Facade& f = s.f;
        const int k = std::max(1, floorCount(f.length / sp));
        const double H = s.z1 - s.z0;
        for (int j = 0; j <= k; ++j) {
            const double sS = f.length * j / k;
            const double s0 = std::clamp(sS - wd / 2, 0.0, f.length - wd);
            if (buttress) {
                boxOn(*b, f, s0, s0 + wd, s.z0, s.z0 + 0.6 * H, 0, dep);
                boxOn(*b, f, s0 + wd * 0.1, s0 + wd * 0.9, s.z0 + 0.6 * H, s.z0 + 0.92 * H, 0, dep * 0.55);
            } else {
                boxOn(*b, f, s0, s0 + wd, s.z0, s.z1, 0, dep);
            }
            ++ribs;
        }
        add(w, bld::Part::Wall, s.storey, buttress ? "buttress" : "rib", b);
        if (framed) {
            // the frame a piece of its own (its rails and posts meet without overlapping: a drawing of overlapping
            // closed boxes in one piece loses its lines)
            auto* fr = ON_Brep::New();
            const double rail = std::max(2 * wd, 0.2 * m), fd = dep * 1.15;
            std::vector<double> zs{s.z0};
            for (int i = s.storey + 1; i < storeyCount(w); ++i) {
                const double z = storeyAt(w, i).z;
                if (z >= s.z1 - 2 * rail) break;
                if (z > s.z0 + 2 * rail) zs.push_back(z - rail / 2);
            }
            zs.push_back(s.z1 - rail);
            for (size_t q = 0; q < zs.size(); ++q) {
                boxOn(*fr, f, 0, f.length, zs[q], zs[q] + rail, 0, fd);
                if (q + 1 < zs.size()) {
                    boxOn(*fr, f, 0, rail, zs[q] + rail, zs[q + 1], 0, fd);
                    boxOn(*fr, f, f.length - rail, f.length, zs[q] + rail, zs[q + 1], 0, fd);
                }
            }
            add(w, bld::Part::Wall, s.storey, "rib frame", fr);
        }
    }
    return {std::to_string(ribs) + " upright " + (buttress ? std::string("buttresses") : std::string("ribs")) + " " + metresText(sp, m) + " apart" +
                (framed ? std::string(", framed storey by storey") : std::string()) + inRegion(reg),
            {}, {}};
}

Did layeredCourses(const MoveContext& c, Work& w, std::vector<std::string>& notes)
{
    const Json& mv = *c.move;
    const double m = w.m;
    double lo = 0.12 * m, hi = 0.36 * m;
    if (const Json* r = mv.get("spacings"); r && r->isArray() && r->items.size() == 2 && r->items[0].isNumber() && r->items[1].isNumber())
        lo = std::clamp(r->items[0].n, 0.08, 0.5) * m, hi = std::clamp(r->items[1].n, r->items[0].n, 0.8) * m;
    const double dep = metres(mv, "depth", 0.04, 0.01, 0.1, m);
    if (lo < legible(w)) {
        const double k = legible(w) / lo;
        lo *= k, hi *= k;
        notes.push_back("the courses drawn " + num(std::round(k * 10) / 10) + " times further apart: legible on a building this tall");
    }
    const int seed = int(value(mv, "seed", 1, 0, 1e6));
    FacadeRegion reg;
    if (Did gap; !regionOf(mv, w, reg, gap)) return gap;
    const auto places = placesOf(w, mv, "all", "all", &reg);
    if (places.empty()) return nothingIn(mv, reg, "all", "all");
    long n = 0;
    for (const Place& p : places) {
        const bld::Storey& s = storeyAt(w, p.storey);
        auto g = rngFor(seed, 0, p.storey);  // the same courses round the building (in a region, coursesOn keeps its heights)
        std::vector<double> zs;
        for (double z = uniform(g, lo, hi); z < s.height - 0.03 * m; z += uniform(g, lo, hi)) zs.push_back(z);
        auto* b = ON_Brep::New();
        n += coursesOn(*b, w, p, zs, dep, 0.03 * m);
        add(w, bld::Part::Wall, p.storey, "courses", b);
    }
    return {std::to_string(n) + " stacked courses" + inRegion(reg), {}, {}};
}

Did formworkGrid(const MoveContext& c, Work& w, std::vector<std::string>& notes)
{
    const Json& mv = *c.move;
    const double m = w.m;
    double pw = 1.8 * m, ph = 0.9 * m;
    if (const Json* r = mv.get("panel_size"); r && r->isArray() && r->items.size() == 2 && r->items[0].isNumber() && r->items[1].isNumber())
        pw = std::clamp(r->items[0].n, 0.6, 4.0) * m, ph = std::clamp(r->items[1].n, 0.6, 4.0) * m;
    if (ph < 1.5 * legible(w)) {
        const double k = 1.5 * legible(w) / ph;
        pw *= k, ph *= k;
        notes.push_back("the formwork panels drawn " + num(std::round(k * 10) / 10) + " times larger: legible on a building this tall");
    }
    const bool ties = mv.flag("ties", true), jointsToo = mv.flag("joints", true);
    // tie holes a panel: 6 (3 x 2), 4 (2 x 2), 2 (2 x 1) or 1
    const int perPanel = int(value(mv, "count", 6, 1, 6));
    const int tieCols = perPanel >= 6 ? 3 : perPanel >= 2 ? 2 : 1, tieRows = perPanel >= 4 ? 2 : 1;
    const auto places = placesOf(w, mv, "all", "all");
    if (places.empty()) return nothingThere(mv, "all", "all");
    long joints = 0, holes = 0;
    bool tiesNoted = false;
    const double j = 0.02 * m, tie = 0.09 * m;
    for (const Place& p : places) {
        const bld::Storey& s = storeyAt(w, p.storey);
        const auto glass = glassOn(w, p.storey, p.f, s.z, s.height);
        auto* b = ON_Brep::New();
        // Panels counted, not summed, and ties at the windows' edges decided within a millionth of a metre: the same in
        // any unit (0.9 added up is not 300 * 0.9 / 300 added up).
        const double eps = 1e-6 * m;
        std::vector<double> zs;
        for (int i = 1; i * ph < s.height - 0.05 * m - eps; ++i) zs.push_back(i * ph);
        if (jointsToo) joints += coursesOn(*b, w, p, zs, j, j);
        auto inGlass = [&](double sS, double z0, double z1) {
            for (const auto& g : glass)
                if (sS > g[0] - 0.05 * m - eps && sS < g[1] + 0.05 * m + eps && z1 > g[2] + eps && z0 < g[3] - eps) return true;
            return false;
        };
        for (int i = 1; jointsToo && i * pw < p.f.length - 0.1 * m - eps; ++i)
            for (int r = 0; r * ph < s.height - eps; ++r) {
                const double sS = i * pw, z = r * ph;
                if (!inGlass(sS, z, z + ph)) finOn(*b, p.f, sS, s.z + z, s.z + std::min(z + ph, s.height), j), ++joints;
            }
        if (ties && p.storey >= 8 && !tiesNoted) {
            notes.push_back("tie holes on the lowest 8 storeys only (the building kept light)");
            tiesNoted = true;
        }
        if (ties && p.storey < 8)
            for (int i = 0; (i + 1) * pw <= p.f.length + eps; ++i)
                for (int k = 0; (k + 1) * ph <= s.height + eps; ++k)
                    for (int a = 0; a < tieCols; ++a)
                        for (int r = 0; r < tieRows; ++r) {
                            const double s0 = i * pw, z0 = k * ph;
                            const double cs = s0 + pw * (a + 0.5) / tieCols, cz = z0 + ph * (r + 0.5) / tieRows;
                            if (inGlass(cs, cz - tie, cz + tie)) continue;
                            dotOn(*b, p.f, cs, s.z + cz, tie, 0.006 * m);
                            ++holes;
                        }
        add(w, bld::Part::Wall, p.storey, "formwork", b);
    }
    return {std::to_string(joints) + " formwork joints, " + std::to_string(holes) + " tie holes", {}, {}};
}

// Card 73A: `ends: flush` stops the ledges at the facades' ends (closed there by an end plate under a rail); `rail`
// stands a solid balustrade or a bar railing along each ledge's outer edge (the ledges a storey stands on, not the
// roof's edge).
Did floorLedges(const MoveContext& c, Work& w, std::vector<std::string>&)
{
    const Json& mv = *c.move;
    const double m = w.m;
    const double dep = metres(mv, "depth", 1.4, 0.3, 4, m), th = metres(mv, "thickness", 0.25, 0.1, 0.6, m);
    const std::string ends = word(mv, "ends", "run"), rail = word(mv, "rail", "none");
    if (ends != "run" && ends != "flush") return {{}, {}, "ends is run (past the corners) or flush (stopped at the facades' ends), not \"" + ends + "\""};
    if (rail != "none" && rail != "solid" && rail != "bars") return {{}, {}, "rail is none, solid or bars, not \"" + rail + "\""};
    const double railH = metres(mv, "rail_height", 1.0, 0.6, 1.6, m), railT = 0.12 * m;
    const int n = storeyCount(w);
    const auto lv = levelsOf(word(mv, "levels", "all"), n);
    int ledges = 0, rails = 0;
    for (int i : lv) {
        // the slab under storey i (none under the ground storey), and the roof's edge over the top one
        struct At {
            const bld::Storey* st;
            double z;
            bool floor;  // a storey stands on it (a rail along it)
        };
        std::vector<At> at;
        if (i > 0) at.push_back({&storeyAt(w, i), storeyAt(w, i).z, true});
        if (i == n - 1) at.push_back({&storeyAt(w, i), storeyAt(w, i).z + storeyAt(w, i).height + w.rules.slab * m, false});
        for (const At& a : at) {
            auto* b = ON_Brep::New();
            auto* r = rail != "none" && a.floor ? ON_Brep::New() : nullptr;
            for (const Facade& f : facadesOn(a.st->plan, word(mv, "on", "all"), facingOf(w), m)) {
                const bool flush = ends == "flush";
                const double s0 = !flush && f.convexStart ? -dep : 0, s1 = f.length + (!flush && f.convexEnd ? dep : 0);
                boxOn(*b, f, s0, s1, a.z - th, a.z, 0, dep);
                if (!r) continue;
                if (rail == "solid") {
                    boxOn(*r, f, s0, s1, a.z, a.z + railH, dep - railT, dep);
                } else {  // bars: a handrail on posts about 1.2 m apart
                    const double post = 0.05 * m;
                    boxOn(*r, f, s0, s1, a.z + railH - post, a.z + railH, dep - post, dep);
                    const int k = std::max(1, ceilCount((s1 - s0) / (1.2 * m)));
                    for (int q = 0; q <= k; ++q) {
                        const double sq = std::clamp(s0 + (s1 - s0) * q / k - post / 2, s0, s1 - post);
                        boxOn(*r, f, sq, sq + post, a.z, a.z + railH - post, dep - post, dep);
                    }
                }
                if (flush) {  // the ends closed: a plate from the wall out to the rail at each end
                    const double t = rail == "solid" ? railT : 0.05 * m;
                    boxOn(*r, f, 0, t, a.z, a.z + railH, 0, dep - railT);
                    boxOn(*r, f, f.length - t, f.length, a.z, a.z + railH, 0, dep - railT);
                }
                ++rails;
            }
            add(w, bld::Part::Slab, i, "ledge", b);
            if (r) add(w, bld::Part::Balcony, i, "rail", r);
            ++ledges;
        }
    }
    if (!ledges) return nothingThere(mv, "all", "all");
    return {std::to_string(ledges) + " floor ledges " + metresText(dep, m) + " out" + (ends == "flush" ? ", stopped at the facades' ends" : "") +
                (rails ? ", " + std::to_string(rails) + " " + rail + " rails " + metresText(railH, m) + " high" : std::string()),
            {}, {}};
}

// ---- card 73D: a loggia cut into the facade's middle

Did recessLoggia(const MoveContext& c, Work& w, std::vector<std::string>&)
{
    const Json& mv = *c.move;
    const double m = w.m;
    const double want = metres(mv, "width", w.rules.bayWidth > 0 ? w.rules.bayWidth : 3.6, 1.2, 20, m), depth = metres(mv, "depth", 1.4, 0.6, 4, m);
    const double pos = value(mv, "position", 0, -1, 1);
    const double t = std::max(0.1, w.rules.wall) * m, slabT = w.rules.slab * m;
    const auto places = placesOf(w, mv, "front", "2");
    if (places.empty()) return nothingThere(mv, "front", "2");
    int made = 0;
    for (const Place& p : places) {
        const bld::Storey& s = storeyAt(w, p.storey);
        const Facade& f = p.f;
        const double room = f.length - 2 * (t + 0.6 * m);
        if (room < 1.2 * m || s.height < 2.2 * m) continue;
        const double wd = std::min(want, room);
        const double sc = f.length / 2 + pos * (room - wd) / 2, s0 = sc - wd / 2, s1 = sc + wd / 2;
        // the facade's windows away from the loggia kept (each glass's largest box once)
        auto boxes = glassOn(w, p.storey, f, s.z, s.height);
        std::sort(boxes.begin(), boxes.end(), [](const auto& a, const auto& b) { return (a[1] - a[0]) * (a[3] - a[2]) > (b[1] - b[0]) * (b[3] - b[2]); });
        std::vector<Opening> ops;
        std::vector<std::array<double, 4>> kept;
        for (const auto& bx : boxes) {
            if (bx[1] - bx[0] < 0.3 * m || bx[3] - bx[2] < 0.3 * m) continue;
            if (bx[1] > s0 - 0.3 * m && bx[0] < s1 + 0.3 * m) continue;  // where the loggia is
            const bool inside = std::any_of(kept.begin(), kept.end(), [&](const auto& k) {
                return bx[0] >= k[0] - 0.02 * m && bx[1] <= k[1] + 0.02 * m && bx[2] >= k[2] - 0.02 * m && bx[3] <= k[3] + 0.02 * m;
            });
            if (inside) continue;
            kept.push_back(bx);
            Opening o;
            o.poly = rectRing(bx[0], bx[1], bx[2], bx[3]);
            ops.push_back(o);
        }
        const double head = std::min(0.35 * m, 0.15 * s.height);
        Opening hole;
        hole.poly = rectRing(s0, s1, slabT, s.height - head);
        hole.glass = false;
        ops.push_back(hole);
        strip(w, p.storey, {f}, t + 0.5 * m);
        wallWithOpenings(w, p.storey, f, s.z, s.height, t, ops, 0.12 * m, "wall");
        // the back wall, `depth` in, with a door of glass across most of it
        Facade back = f;
        back.a = Pt(f.a.x + f.x.x * s0 - f.n.x * depth, f.a.y + f.x.y * s0 - f.n.y * depth);
        back.b = Pt(back.a.x + f.x.x * wd, back.a.y + f.x.y * wd);
        back.length = wd, back.convexStart = back.convexEnd = false;
        Opening door;
        door.poly = rectRing(0.3 * m, wd - 0.3 * m, slabT, s.height - head - 0.1 * m);
        wallWithOpenings(w, p.storey, back, s.z, s.height, t, {door}, 0.1 * m, "wall");
        // its two cheeks, and the ceiling's edge stays the slab above
        auto* b = ON_Brep::New();
        boxOn(*b, f, s0 - t, s0, s.z + slabT, s.z + s.height, -depth - t, -t);
        boxOn(*b, f, s1, s1 + t, s.z + slabT, s.z + s.height, -depth - t, -t);
        add(w, bld::Part::Wall, p.storey, "wall", b);
        // a slim steel rail at the front
        auto* r = ON_Brep::New();
        const double bar = 0.04 * m, rh = 1.0 * m, z = s.z + slabT;
        boxOn(*r, f, s0, s1, z + rh - bar, z + rh, -0.12 * m - bar, -0.12 * m);
        for (double q = s0 + 0.12 * m; q < s1 - 0.05 * m; q += 0.12 * m) boxOn(*r, f, q, q + 0.015 * m, z, z + rh - bar, -0.12 * m - 0.02 * m, -0.12 * m - 0.005 * m);
        add(w, bld::Part::Frame, p.storey, "metal", r);
        ++made;
    }
    if (!made) return {{}, "no facade " + where(mv, "front", "2") + " has room for a loggia (" + metresText(want, m) + " wide, the ends kept)", {}};
    return {std::to_string(made) + " loggias " + metresText(want, m) + " wide, " + metresText(depth, m) + " deep (" + where(mv, "front", "2") + ")", {}, {}};
}

// ---- card 73A: awnings hung household by household

bool isHex(const std::string& c)
{
    if (c.size() != 7 || c[0] != '#') return false;
    for (size_t i = 1; i < 7; ++i)
        if (!std::isxdigit(static_cast<unsigned char>(c[i]))) return false;
    return true;
}

// "#a/#b,#c" or a list -> colours (lower case).
std::vector<std::string> coloursOf(const Json* v)
{
    std::vector<std::string> out;
    auto take = [&](std::string t) {
        for (char& ch : t)
            if (ch == ',' || ch == ';' || ch == '/') ch = ' ';
        std::istringstream ss(t);
        for (std::string c; ss >> c;) {
            for (char& ch : c) ch = char(std::tolower(static_cast<unsigned char>(ch)));
            if (isHex(c)) out.push_back(c);
        }
    };
    if (!v) return out;
    if (v->isString()) take(v->s);
    else if (v->isArray())
        for (const Json& x : v->items)
            if (x.isString()) take(x.s);
    return out;
}

// The awnings' colours: the move's own, else the style's palette (named, or one chosen by the building), else warm ones.
std::vector<std::string> awningColours(const MoveContext& c, const Work& w, std::string& from)
{
    const Json& mv = *c.move;
    if (auto own = coloursOf(mv.get("colours")); !own.empty()) return from = "its own colours", own;
    const std::string want = word(mv, "palette", "auto");
    const Json* mat = c.style ? dn::style::layerOf(*c.style, "materials") : nullptr;
    const Json* pals = mat ? mat->get("palettes") : nullptr;
    if (pals && pals->isArray() && !pals->items.empty()) {
        std::vector<const Json*> ok;
        for (const Json& p : pals->items)
            if (p.isObject() && !coloursOf(p.get("colours")).empty()) ok.push_back(&p);
        const Json* pick = nullptr;
        for (const Json* p : ok)
            if (want != "auto" && p->str("name") == want) pick = p;
        if (!pick && !ok.empty()) {
            // each building its own: by where its footprint stands (whole metres), so a row of the same blocks differs
            size_t h = 0;
            if (w.in && w.in->footprint.outer.size() >= 3) {
                const Pt q = dn::urban::centroid(w.in->footprint.outer);
                h = size_t(std::llround(q.x / w.m) * 1000003LL + std::llround(q.y / w.m));
            }
            h += size_t(std::max(0.0, value(mv, "seed", 1, 0, 1e6))) * 7919;
            // splitmix: nearby buildings far apart in the list
            uint64_t z = uint64_t(h) + 0x9e3779b97f4a7c15ULL;
            z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
            z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
            h = size_t(z ^ (z >> 31));
            pick = ok[h % ok.size()];
        }
        if (pick) {
            from = "the style's palette \"" + pick->str("name", "?") + "\"" + (want != "auto" && pick->str("name") != want ? " (no palette \"" + want + "\")" : "");
            return coloursOf(pick->get("colours"));
        }
    }
    from = "warm colours (no palette in the style)";
    return {"#c0392b", "#e67e22", "#f1c40f", "#d35400", "#e74c3c", "#f39c12"};
}

// A number of the style's own move `op` (its first), else the fallback.
double styleMoveNumber(const MoveContext& c, const char* op, const char* key, double fallback)
{
    const Json* l = c.style ? dn::style::layerOf(*c.style, "moves") : nullptr;
    const Json* ops = l ? l->get("ops") : nullptr;
    if (ops && ops->isArray())
        for (const Json& o : ops->items)
            if (o.str("op") == op && o.get(key) && o.get(key)->isNumber()) return o.get(key)->n;
    return fallback;
}

Did awnings(const MoveContext& c, Work& w, std::vector<std::string>& notes)
{
    const Json& mv = *c.move;
    const double m = w.m;
    // card 73A: the residents' states (StateDraw.h): how far each is drawn down, a home's panels mostly alike
    namespace sd = dn::arch::states;
    sd::Distribution dist;
    std::string why;
    if (!sd::readTiers(word(mv, "drop", "up=0.05:0.3 mid=0.4-0.6:0.5 down=0.8:0.2"), dist, why)) return {{}, {}, "drop: " + why};
    dist.sync = value(mv, "pair_sync", 0.8, 0, 1);
    dist.seed = int(value(mv, "seed", 1, 0, 1e6));
    const auto& tiers = dist.tiers;
    const std::string by = word(mv, "by", "unit");
    if (by != "unit" && by != "bay" && by != "random") return {{}, {}, "by is unit (each home its colour), bay (each bay up the facade) or random (each panel), not \"" + by + "\""};
    std::string from;
    const std::vector<std::string> colours = awningColours(c, w, from);
    const int panels = int(std::lround(value(mv, "panels", 2, 1, 6)));
    const double tilt = value(mv, "tilt", 17, 0, 40) * ON_PI / 180;
    // hung at the ledges' edge when the style runs its floors out as ledges, else as deep as a balcony
    const double depth = metres(mv, "depth", styleMoveNumber(c, "floor_ledges", "depth", 1.4), 0.3, 4, m);
    const double ledgeT = styleMoveNumber(c, "floor_ledges", "thickness", -1);
    const double railH = metres(mv, "rail_height", styleMoveNumber(c, "floor_ledges", "rail_height", 1.0), 0, 1.6, m);
    const double bay = metres(mv, "width", w.rules.bayWidth > 0 ? w.rules.bayWidth : 3.6, 1.5, 15, m);
    const int seed = dist.seed;
    const int n = storeyCount(w);
    const std::string on = word(mv, "on", "long"), levels = word(mv, "levels", "upper");
    const double box = 0.14 * m, fabric = 0.025 * m, gap = 0.04 * m;
    std::vector<int> count(tiers.size(), 0);
    std::set<std::string> used;
    int made = 0, facades = 0, units = 0, split = 0;
    for (int i : levelsOf(levels, n)) {
        const bld::Storey& s = storeyAt(w, i);
        // under the slab (or the ledge) over this storey; from the rail's top
        const double zCeil = (i + 1 < n ? storeyAt(w, i + 1).z : s.z + s.height + w.rules.slab * m) - (ledgeT > 0 ? ledgeT * m : w.rules.slab * m);
        const double zRail = s.z + railH;
        const double H = zCeil - zRail;
        if (H < 0.6 * m) continue;
        std::map<std::string, ON_Brep*> byColour;
        ON_Brep* boxes = ON_Brep::New();
        for (const Facade& f : facadesOn(s.plan, on, facingOf(w), m)) {
            const int nu = std::max(1, roundCount(f.length / bay));
            const double uw = f.length / nu, pw = uw / panels;
            if (pw < 0.5 * m) continue;
            ++facades;
            for (int j = 0; j < nu; ++j, ++units) {
                auto gu = rngFor(seed, f.index * 1000 + j, i + 1);
                auto gb = rngFor(seed, f.index * 1000 + j, 0);
                const std::string unitColour = colours[size_t(dn::UniformInt(0, int(colours.size()) - 1)(by == "bay" ? gb : gu))];
                const auto drawn = sd::drawUnit(dist, gu, panels);
                sd::recordUnit("awnings", f.index, j, i + 1, dist, drawn, by == "random" ? std::string() : unitColour);  // card 74B
                bool alike = true;
                for (int k = 0; k < panels; ++k) {
                    const size_t tk = drawn[size_t(k)].tier;
                    if (tk != drawn[0].tier) alike = false;
                    ++count[tk];
                    const double share = drawn[size_t(k)].value;
                    const std::string colour = by == "random" ? colours[size_t(dn::UniformInt(0, int(colours.size()) - 1)(gu))] : unitColour;
                    used.insert(colour);
                    const double s0 = j * uw + k * pw + gap / 2, s1 = s0 + pw - gap;
                    // the box the fabric rolls into, at the ledge's edge
                    boxOn(*boxes, f, s0, s1, zCeil - box, zCeil, depth - box - 0.05 * m, depth - 0.05 * m);
                    const double drop = share * H - box;
                    if (drop > 0.05 * m) {
                        // the fabric: from under the box down `drop`, its foot `tilt` out
                        ON_Brep*& b = byColour[colour];
                        if (!b) b = ON_Brep::New();
                        const double out = drop * std::tan(tilt);
                        const ON_Plane pl(f.at(s0, zCeil - box, depth - 0.05 * m - fabric), ON_3dVector(f.n.x, f.n.y, 0), ON_3dVector::ZAxis);
                        bld::appendPrism(*b, pl, {Pt(0, 0), Pt(fabric, 0), Pt(fabric + out, -drop), Pt(out, -drop)}, {}, ON_3dVector(f.x.x, f.x.y, 0) * (s1 - s0));
                    }
                    ++made;
                }
                if (!alike) ++split;
            }
        }
        for (auto& [colour, b] : byColour) add(w, bld::Part::Canopy, i, "awning" + colour, b);
        add(w, bld::Part::Frame, i, "awning-box", boxes);
    }
    if (!made) return nothingThere(mv, "long", "upper");
    std::string mix;
    for (size_t k = 0; k < tiers.size(); ++k) mix += (k ? ", " : "") + tiers[k].name + " " + num(std::round(100.0 * count[k] / made)) + " %";
    notes.push_back("colours: " + from);
    return {std::to_string(made) + " awnings on " + std::to_string(units) + " homes (" + std::to_string(panels) + " a bay, " + std::to_string(used.size()) + " colours by " +
                by + "; drawn " + mix + "; " + std::to_string(split) + " homes with panels drawn unlike) " + metresText(depth, m) + " out, " +
                num(std::round(tilt * 180 / ON_PI)) + " deg out at the foot",
            {}, {}};
}

}  // namespace

void addWallMoves(std::vector<MoveKind>& v)
{
    auto what = [](const char* op) { return info(op) ? info(op)->what.c_str() : ""; };
    auto zh = [](const char* op) { return info(op) ? info(op)->whatZh.c_str() : ""; };
    v.push_back(buildingMove("wall_plates", what("wall_plates"), zh("wall_plates"), wallPlates));
    v.push_back(buildingMove("light_slits", what("light_slits"), zh("light_slits"), lightSlits));
    v.push_back(buildingMove("deep_openings", what("deep_openings"), zh("deep_openings"), deepOpenings));
    v.push_back(buildingMove("big_holes", what("big_holes"), zh("big_holes"), bigHoles));
    v.push_back(buildingMove("undulating_wall", what("undulating_wall"), zh("undulating_wall"), undulatingWall));
    v.push_back(buildingMove("long_window", what("long_window"), zh("long_window"), longWindow));
    v.push_back(buildingMove("scattered_openings", what("scattered_openings"), zh("scattered_openings"), scatteredOpenings));
    v.push_back(buildingMove("gable_walls", what("gable_walls"), zh("gable_walls"), gableWalls));
    v.push_back(buildingMove("stick_lattice", what("stick_lattice"), zh("stick_lattice"), stickLattice));
    v.push_back(buildingMove("louvres", what("louvres"), zh("louvres"), louvres));
    v.push_back(buildingMove("perforated_panels", what("perforated_panels"), zh("perforated_panels"), perforated));
    v.push_back(buildingMove("double_skin", what("double_skin"), zh("double_skin"), doubleSkin));
    v.push_back(buildingMove("brick_bond", what("brick_bond"), zh("brick_bond"), brickBond));
    v.push_back(buildingMove("tile_wall", what("tile_wall"), zh("tile_wall"), tileWall));
    v.push_back(buildingMove("vertical_ribs", what("vertical_ribs"), zh("vertical_ribs"), verticalRibs));
    v.push_back(buildingMove("layered_courses", what("layered_courses"), zh("layered_courses"), layeredCourses));
    v.push_back(buildingMove("formwork_grid", what("formwork_grid"), zh("formwork_grid"), formworkGrid));
    v.push_back(buildingMove("floor_ledges", what("floor_ledges"), zh("floor_ledges"), floorLedges));
    v.push_back(buildingMove("awnings", what("awnings"), zh("awnings"), awnings));  // card 73A
    v.push_back(buildingMove("recess_loggia", what("recess_loggia"), zh("recess_loggia"), recessLoggia));  // card 73D
}

}  // namespace dn::arch::moves::impl

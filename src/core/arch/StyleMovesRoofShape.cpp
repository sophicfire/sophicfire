// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74C6 (docs/commands/batch74_design_moves_library.md, "74C6 完成"): the roof as a shape of its own, not the top of
// the mass. Two style moves (StyleMoves.h), run on the building Building Rules made:
//   - roof_plane: one roof piece over the mass, turned off it, rising to one end and cantilevered there, its edge thinned
//     to a blade; flat (a shed plane), sagging (a catenary), dished (a disc lower in the middle), flared (wings turned up
//     from a spine, or a brim turned up round the walls' top) or a butterfly; on the walls (carried up to its underside,
//     a band of glass under it when lifted), on posts, on one centre column or on posts round its edge (floating over the
//     building's own flat roof when lifted).
//   - wavy_roof: a roof rising and falling along one direction: waves or a row of barrel vaults, their section shown at
//     the sides (closed by the walls carried up, or exposed over glass), or a free shell in waves landing at its corners.
// The solids (Roof.h) are closed and smooth where curved; the walls stop at their underside. Lengths in metres.
#include <algorithm>
#include <cmath>
#include <functional>

#include "core/arch/Roof.h"
#include "core/arch/RoofLight.h"
#include "core/arch/StyleMovesImpl.h"

namespace dn::arch::moves::impl {

namespace {

using dn::form::MoveContext;
using dn::form::MoveKind;
namespace rf = dn::arch::roof;

int storeyCount(const Work& w) { return w.base ? int(w.base->storeys.size()) : 0; }
const bld::Storey& storeyAt(const Work& w, int i) { return w.base->storeys[size_t(i)]; }
ON_3dVector v3(const ON_2dVector& v) { return ON_3dVector(v.x, v.y, 0); }
ON_2dVector left(const ON_2dVector& v) { return ON_2dVector(-v.y, v.x); }
double dot2(const ON_2dVector& a, const ON_2dVector& b) { return a.x * b.x + a.y * b.y; }

bool pitchedRoof(const Work& w) { return !w.rules.roof.empty() && w.rules.roof != "flat"; }

// The roof pieces Building Rules (and a form) made taken off, what the style moves made on the roof kept; a lift
// overrun that would stand through the new roof goes too. How many pieces went.
int takeRoof(Work& w, bool overruns)
{
    // (deep_eaves' ring and thin_roof_slab's plate go too: the new roof is the roof's edge)
    static const std::set<std::string> mine{"lattice", "folded", "sawtooth", "garden", "pergola", "dome", "pediment", "skylight", "gallery"};
    int n = 0;
    std::vector<std::shared_ptr<const bld::Piece>> kept;
    for (const auto& p : w.pieces) {
        const bool roof = p && p->part == bld::Part::Roof && !mine.count(p->kind) && p->kind.rfind("form ", 0) != 0 && p->kind.rfind("roof plane", 0) != 0 &&
                          p->kind.rfind("wavy roof", 0) != 0;
        const bool overrun = overruns && p && p->part == bld::Part::Core && p->kind == "overrun";
        // a roof plane or wavy roof made before by these moves goes too (the last one asked wins)
        const bool shapedBefore = p && ((p->part == bld::Part::Roof && (p->kind.rfind("roof plane", 0) == 0 || p->kind.rfind("wavy roof", 0) == 0)) ||
                                        p->kind == "roof infill" || p->kind == "clerestory" || p->kind == "roof post");
        if (roof || overrun || shapedBefore) {
            ++n;
            continue;
        }
        kept.push_back(p);
    }
    w.pieces = std::move(kept);
    return n;
}

// What these moves made before (a roof plane or wavy roof, its infill, glass and posts) taken off, and a lift overrun
// reaching above `below` (the new roof's underside), the building's own roof kept (a roof floating over its deck).
void takeShaped(Work& w, double below)
{
    std::vector<std::shared_ptr<const bld::Piece>> kept;
    for (const auto& p : w.pieces) {
        if (p && ((p->part == bld::Part::Roof && (p->kind.rfind("roof plane", 0) == 0 || p->kind.rfind("wavy roof", 0) == 0)) || p->kind == "roof infill" ||
                  p->kind == "clerestory" || p->kind == "roof post"))
            continue;
        if (p && p->part == bld::Part::Core && p->kind == "overrun" && p->brep) {
            ON_BoundingBox bb;
            if (p->brep->GetTightBoundingBox(bb) && bb.m_max.z > below) continue;
        }
        kept.push_back(p);
    }
    w.pieces = std::move(kept);
}

// Pieces standing up through where the new roof goes (a pergola, raised beds or a screen on the old roof, a dome) taken
// off: anything but the roof's own pieces reaching above `below`. Said in the notes.
void dropAbove(Work& w, double below, std::vector<std::string>& notes)
{
    std::vector<std::shared_ptr<const bld::Piece>> kept;
    std::set<std::string> gone;
    for (const auto& p : w.pieces) {
        if (p && p->brep && p->kind != "roof infill" && p->kind != "clerestory" && p->kind != "roof post" && p->kind.rfind("roof plane", 0) != 0 &&
            p->kind.rfind("wavy roof", 0) != 0) {
            ON_BoundingBox bb;
            if (p->brep->GetTightBoundingBox(bb) && bb.m_max.z > below + 1e-6 * std::max(1.0, std::abs(below))) {
                gone.insert(p->kind.empty() ? bld::partName(p->part) : p->kind);
                continue;
            }
        }
        kept.push_back(p);
    }
    w.pieces = std::move(kept);
    if (!gone.empty()) {
        std::string list;
        for (const auto& g : gone) list += (list.empty() ? "" : ", ") + g;
        notes.push_back("taken off under the new roof (they stood up through it): " + list);
    }
}

// The top of the parapets and rails on the building's flat roof (or the slab's top when none), model units.
double deckRim(const Work& w, double slabTop)
{
    double top = slabTop;
    for (const auto& p : w.pieces)
        if (p && p->part == bld::Part::Roof && (p->kind == "parapet" || p->kind == "railing" || p->kind == "cornice") && p->brep) {
            ON_BoundingBox bb;
            if (p->brep->GetTightBoundingBox(bb)) top = std::max(top, bb.m_max.z);
        }
    return top;
}

// The highest point of the building (model units): what a free shell clears.
double buildingTop(const Work& w)
{
    double top = topOf(w);
    for (const auto& p : w.pieces)
        if (p && p->brep) {
            ON_BoundingBox bb;
            if (p->brep->GetTightBoundingBox(bb)) top = std::max(top, bb.m_max.z);
        }
    return top;
}

// A compass word, front / back (the entrance's side) as a level unit vector; zero when none.
ON_2dVector towardOf(const std::string& t, const ON_2dVector& facing)
{
    if (t == "front" || t == "entrance") return facing;
    if (t == "back") return -facing;
    static const std::vector<std::pair<const char*, double>> C = {{"n", 0}, {"ne", 45}, {"e", 90}, {"se", 135}, {"s", 180}, {"sw", 225}, {"w", 270}, {"nw", 315},
                                                                  {"north", 0}, {"east", 90}, {"south", 180}, {"west", 270}};
    for (const auto& [k, b] : C)
        if (t == k) return ON_2dVector(std::sin(b * ON_PI / 180), std::cos(b * ON_PI / 180));
    return ON_2dVector(0, 0);
}

// Where the roof lies: its section runs along S (from the plan's centre c), across T = left of S; the plan's extents on
// each (ps, pt) and the roof's (s0..s1, t0..t1).
struct Frame {
    Pt c;
    ON_2dVector S, T;
    double ps0 = 0, ps1 = 0, pt0 = 0, pt1 = 0;
    double s0 = 0, s1 = 0, t0 = 0, t1 = 0;
    double s(const Pt& p) const { return dot2(p - c, S); }
    double t(const Pt& p) const { return dot2(p - c, T); }
    Pt at(double s, double t) const { return c + S * s + T * t; }
};

// The frame over the top plan: the plan's long axis turned `turn` degrees; the section along it (`alongLong`) or across,
// pointing `toward` when one is given (the axis nearest it).
Frame frameOf(const Region& plan, double turn, bool alongLong, const ON_2dVector& toward)
{
    Frame F;
    const dn::urban::Obb b = boxOf(plan);
    ON_2dVector u = b.u;
    if (b.hv > b.hu) u = left(u);  // the long side
    const double a = turn * ON_PI / 180;
    const ON_2dVector U(u.x * std::cos(a) - u.y * std::sin(a), u.x * std::sin(a) + u.y * std::cos(a)), V = left(U);
    ON_2dVector S = alongLong ? U : V;
    if (toward.Length() > 0.5) {
        S = std::abs(dot2(toward, U)) >= std::abs(dot2(toward, V)) ? U : V;
        if (dot2(S, toward) < 0) S = -S;
    }
    F.c = b.c, F.S = S, F.T = left(S);
    F.ps0 = F.pt0 = 1e300, F.ps1 = F.pt1 = -1e300;
    for (const Pt& p : plan.outer) {
        F.ps0 = std::min(F.ps0, F.s(p)), F.ps1 = std::max(F.ps1, F.s(p));
        F.pt0 = std::min(F.pt0, F.t(p)), F.pt1 = std::max(F.pt1, F.t(p));
    }
    return F;
}

// Polygons between lo(s) and hi(s) over samples (s rising), where hi - lo > eps: each run of samples a polygon
// (counterclockwise in (s, z)); the ends of a run cut where the gap closes.
std::vector<Ring> bands(const std::vector<double>& s, const std::vector<double>& lo, const std::vector<double>& hi, double eps)
{
    std::vector<Ring> out;
    const size_t n = s.size();
    size_t i = 0;
    while (i < n) {
        while (i < n && hi[i] - lo[i] <= eps) ++i;
        if (i >= n) break;
        size_t j = i;
        while (j + 1 < n && hi[j + 1] - lo[j + 1] > eps) ++j;
        Ring bottom, top;
        // where the gap opens before i and closes after j (linear)
        auto cut = [&](size_t a, size_t b) {
            const double ga = hi[a] - lo[a], gb = hi[b] - lo[b];
            const double f = std::clamp((eps - ga) / (gb - ga), 0.0, 1.0);
            const double ss = s[a] + (s[b] - s[a]) * f, z = lo[a] + (lo[b] - lo[a]) * f;
            return Pt(ss, z);
        };
        if (i > 0) bottom.push_back(cut(i - 1, i));
        for (size_t k = i; k <= j; ++k) bottom.push_back(Pt(s[k], lo[k])), top.push_back(Pt(s[k], hi[k]));
        if (j + 1 < n) bottom.push_back(cut(j + 1, j));
        Ring ring = bottom;
        for (auto it = top.rbegin(); it != top.rend(); ++it) ring.push_back(*it);
        // repeated and straight-through points out
        Ring clean;
        for (const Pt& p : ring)
            if (clean.empty() || clean.back().DistanceTo(p) > eps * 0.1) clean.push_back(p);
        if (clean.size() > 1 && clean.front().DistanceTo(clean.back()) <= eps * 0.1) clean.pop_back();
        if (clean.size() >= 3 && std::abs(dn::urban::signedArea(clean)) > eps * eps) {
            if (dn::urban::signedArea(clean) < 0) std::reverse(clean.begin(), clean.end());
            out.push_back(clean);
        }
        i = j + 1;
    }
    return out;
}

// The walls carried up under the roof: along each edge of the top plan, from the wall top `zw` to `band` under the
// underside (solid, the wall's thickness), and the band itself in glass with a mullion about every 3 m (a clerestory).
// Pieces: Wall "roof infill", Glass "clerestory", Frame "clerestory". Where the underside runs straight along an edge
// (a shed plane), the band is card 74C5's (rooflight::band: its glass level at the foot, up to the roof, mullions about
// every 3 m, its end walls), the solid wall under it level; under a curved roof the band follows the curve here.
void carryWallsUp(Work& w, const Region& plan, double zw, double band, const std::function<bool(const ON_2dVector&)>& glassEdge,
                  const std::function<double(const Pt&)>& under, int& walls, int& panes)
{
    const double m = w.m, t = std::max(0.2 * m, w.rules.wall * m), eps = 0.01 * m;
    const int n = storeyCount(w);
    auto* solid = ON_Brep::New();
    auto* glass = ON_Brep::New();
    auto* frames = ON_Brep::New();
    std::vector<const Ring*> rings{&plan.outer};
    for (const Ring& h : plan.holes) rings.push_back(&h);
    for (const Ring* rp : rings) {
        const Ring& r = *rp;
        for (size_t k = 0; k < r.size(); ++k) {
            const Pt a = r[k], b = r[(k + 1) % r.size()];
            const double L = a.DistanceTo(b);
            if (!(L > 0.05 * m)) continue;
            const ON_2dVector e = (b - a) / L, in = left(e);  // the building on the left of each ring's edges
            const bool glassAll = glassEdge && glassEdge(e);
            const int N = std::clamp(int(std::ceil(L / (0.4 * m))), 2, 160);
            std::vector<double> s, z0, zb, zt;
            for (int i = 0; i <= N; ++i) {
                const double ss = L * i / N;
                const double h = std::max(0.0, under(a + e * ss + in * (t / 2)) - zw);
                s.push_back(ss), z0.push_back(0), zt.push_back(h), zb.push_back(glassAll ? 0.0 : std::max(0.0, h - band));
            }
            // a straight underside along the edge: 74C5's band over a level wall
            bool straight = band > eps && !glassAll;
            double hMin = 1e300;
            for (int i = 0; i <= N && straight; ++i) {
                const double lin = zt.front() + (zt.back() - zt.front()) * i / N;
                straight = std::abs(zt[size_t(i)] - lin) < 0.01 * m;
                hMin = std::min(hMin, zt[size_t(i)]);
            }
            if (straight && hMin > band + eps) {
                const double z0b = hMin - band;
                for (size_t i = 0; i < zb.size(); ++i) zb[i] = z0b;
                dn::arch::rooflight::Band bd;
                bd.a = a, bd.b = b, bd.z0 = zw + z0b, bd.topA = zw + zt.front(), bd.topB = zw + zt.back();
                bd.inset = t / 2 - 0.03 * m, bd.thick = 0.06 * m, bd.wall = std::min(t, 0.3 * m), bd.mullions = 3.0 * m, bd.m = m;
                dn::arch::rooflight::Made mk;
                dn::arch::rooflight::band(bd, mk);
                if (!mk.glass.empty()) {
                    for (auto& x : mk.walls) frames->Append(*x);
                    for (auto& x : mk.glass) glass->Append(*x), ++panes;
                    for (auto& x : mk.frames) frames->Append(*x);
                    const ON_Plane pl(ON_3dPoint(a.x, a.y, zw), v3(e), ON_3dVector::ZAxis);
                    for (const Ring& poly : bands(s, z0, zb, eps))
                        if (bld::appendPrism(*solid, pl, poly, {}, v3(in) * t) > 0) ++walls;
                    continue;
                }
                straight = false;
            }
            const ON_Plane pl(ON_3dPoint(a.x, a.y, zw), v3(e), ON_3dVector::ZAxis);
            for (const Ring& poly : bands(s, z0, zb, eps))
                if (bld::appendPrism(*solid, pl, poly, {}, v3(in) * t) > 0) ++walls;
            if (band > eps || glassAll) {
                // the glass in the wall's middle, 6 cm thick; mullions through the wall's thickness
                const ON_Plane gp(ON_3dPoint(a.x + in.x * (t / 2 - 0.03 * m), a.y + in.y * (t / 2 - 0.03 * m), zw), v3(e), ON_3dVector::ZAxis);
                for (const Ring& poly : bands(s, zb, zt, eps))
                    if (bld::appendPrism(*glass, gp, poly, {}, v3(in) * (0.06 * m)) > 0) ++panes;
                const int nm = std::max(1, roundCount(L / (3.0 * m)));
                for (int i = 0; i <= nm; ++i) {
                    const double ss = std::clamp(L * i / nm, 0.04 * m, L - 0.04 * m);
                    const Pt p = a + e * ss;
                    const double h = std::max(0.0, under(p + in * (t / 2)) - zw), lo = glassAll ? 0.0 : std::max(0.0, h - band);
                    if (h - lo <= eps) continue;
                    bld::appendBox(*frames, ON_3dPoint(p.x - e.x * 0.04 * m, p.y - e.y * 0.04 * m, zw + lo), v3(e) * (0.08 * m), v3(in) * t, ON_3dVector(0, 0, h - lo));
                }
            }
        }
    }
    add(w, bld::Part::Wall, n - 1, "roof infill", solid);
    add(w, bld::Part::Glass, n - 1, "clerestory", glass);
    add(w, bld::Part::Frame, n - 1, "clerestory", frames);
}

// A round post from z0 up to z1 at p.
void post(ON_Brep& b, const Pt& p, double z0, double z1, double d)
{
    if (!(z1 - z0 > 1e-6)) return;
    ON_Cylinder cy(ON_Circle(ON_Plane(ON_3dPoint(p.x, p.y, z0), ON_3dVector::ZAxis), d / 2), z1 - z0);
    if (ON_Brep* cb = ON_BrepCylinder(cy, true, true)) b.Append(*cb), delete cb;
}

// The roof's top and thickness along its section (s from the plan's centre): `f` the shape (relative heights), the
// thickness `th` thinning by `taper` toward each free end over the part beyond the plan (at least a fifth of the length).
struct Shape {
    std::function<double(double)> f;  // relative top
    double th = 0, taper = 0, zero = 0;
    double s0 = 0, s1 = 0, ps0 = 0, ps1 = 0, blade = 0;
    bool taperLow = true;  // a dish thins at its rim only
    double thick(double s) const
    {
        if (taper <= 0) return th;
        const double L = s1 - s0;
        const double zHi = std::max(s1 - ps1, 0.2 * L), zLo = std::max(ps0 - s0, 0.2 * L);
        double fr = 0;
        if (s > s1 - zHi) fr = std::max(fr, (s - (s1 - zHi)) / zHi);
        if (taperLow && s < s0 + zLo) fr = std::max(fr, ((s0 + zLo) - s) / zLo);
        return std::max(blade, th * (1 - taper * std::clamp(fr, 0.0, 1.0)));
    }
    double top(double s) const { return zero + f(s); }
    double bottom(double s) const { return top(s) - thick(s); }
};

// The section's sides as runs: smooth (a cubic through samples) or straight (corners at the taper's ends and `kinks`).
void runsOf(const Shape& sh, bool smooth, const std::vector<double>& kinks, rf::Run& top, rf::Run& bot, int samples)
{
    std::vector<double> ss;
    if (smooth) {
        for (int i = 0; i <= samples; ++i) ss.push_back(sh.s0 + (sh.s1 - sh.s0) * i / samples);
    } else {
        ss = {sh.s0, sh.s1};
        for (double k : kinks)
            if (k > sh.s0 && k < sh.s1) ss.push_back(k);
        if (sh.taper > 0) {
            const double L = sh.s1 - sh.s0;
            ss.push_back(sh.s1 - std::max(sh.s1 - sh.ps1, 0.2 * L));
            if (sh.taperLow) ss.push_back(sh.s0 + std::max(sh.ps0 - sh.s0, 0.2 * L));
        }
        std::sort(ss.begin(), ss.end());
        ss.erase(std::unique(ss.begin(), ss.end(), [](double a, double b) { return std::abs(a - b) < 1e-9; }), ss.end());
    }
    top.kind = bot.kind = smooth ? rf::Run::Kind::Smooth : rf::Run::Kind::Polyline;
    top.pts.clear(), bot.pts.clear();
    // a smooth top over a straight-thinned bottom still runs smooth: the bottom then follows the same samples
    for (double s : ss) top.pts.push_back(ON_2dPoint(s, sh.top(s))), bot.pts.push_back(ON_2dPoint(s, sh.bottom(s)));
}

// Posts on a grid of about `sp` over the roof's frame rectangle (inset), those `keep` takes, from `foot(p)` to the underside.
int postsUnder(ON_Brep& b, const Frame& F, double sp, double col, double m, const std::function<bool(const Pt&)>& keep, const std::function<double(const Pt&)>& foot,
               const std::function<double(const Pt&)>& under)
{
    int n = 0;
    const double in = col / 2 + 0.3 * m;
    const double ls = F.s1 - F.s0 - 2 * in, lt = F.t1 - F.t0 - 2 * in;
    if (!(ls > 0 && lt > 0)) return 0;
    const int ns = std::max(1, ceilCount(ls / sp)), nt = std::max(1, ceilCount(lt / sp));
    for (int i = 0; i <= ns; ++i)
        for (int j = 0; j <= nt; ++j) {
            const Pt p = F.at(F.s0 + in + ls * i / ns, F.t0 + in + lt * j / nt);
            if (!keep(p)) continue;
            const double z0 = foot(p), z1 = under(p);
            if (!(z1 - z0 > 0.3 * col)) continue;
            post(b, p, z0, z1, col), ++n;
        }
    return n;
}

// Posts round the frame rectangle's edge, about `sp` apart, inset `in` from it.
int postsRound(ON_Brep& b, const Frame& F, double sp, double col, double in, const std::function<double(const Pt&)>& foot, const std::function<double(const Pt&)>& under)
{
    int n = 0;
    const Pt c[4] = {F.at(F.s0 + in, F.t0 + in), F.at(F.s1 - in, F.t0 + in), F.at(F.s1 - in, F.t1 - in), F.at(F.s0 + in, F.t1 - in)};
    for (int k = 0; k < 4; ++k) {
        const Pt a = c[k], e = c[(k + 1) % 4];
        const double L = a.DistanceTo(e);
        const int cnt = std::max(1, ceilCount(L / sp));
        for (int i = 0; i < cnt; ++i) {
            const Pt p = a + (e - a) * (double(i) / cnt);
            const double z0 = foot(p), z1 = under(p);
            if (!(z1 - z0 > 0.3 * col)) continue;
            post(b, p, z0, z1, col), ++n;
        }
    }
    return n;
}

bool insidePlan(const Region& plan, const Pt& p)
{
    if (!dn::urban::inRing(plan.outer, p)) return false;
    for (const Ring& h : plan.holes)
        if (dn::urban::inRing(h, p)) return false;
    return true;
}

// The building's own roof made a flat slab (a pitched one taken off) when a roof floats over it; its top.
double keepFlatRoof(Work& w, const Region& plan, std::vector<std::string>& notes)
{
    const double m = w.m, z = topOf(w);
    if (pitchedRoof(w)) {
        takeRoof(w, false);
        add(w, bld::Part::Roof, storeyCount(w), "roof", slab(Region{plan.outer, plan.holes}, z, w.rules.slab * m));
        notes.push_back("the " + w.rules.roof + " roof made a flat roof deck under the floating roof");
    }
    return z + w.rules.slab * m;
}

Did roofPlane(const MoveContext& c, Work& w, std::vector<std::string>& notes)
{
    const Json& mv = *c.move;
    const double m = w.m;
    const int n = storeyCount(w);
    if (n == 0) return {{}, "no storeys", {}};
    const Region& plan = storeyAt(w, n - 1).plan;
    if (plan.outer.size() < 3) return {{}, "the top storey has no plan", {}};
    std::string profile = word(mv, "profile", "flat");
    if (profile == "tilt" || profile == "shed" || profile == "plane") profile = "flat";
    if (profile == "catenary" || profile == "hang") profile = "sag";
    if (profile == "disc" || profile == "bowl") profile = "dish";
    if (profile != "flat" && profile != "sag" && profile != "dish" && profile != "flare" && profile != "butterfly")
        return {{}, {}, "profile is flat, sag, dish, flare or butterfly (not " + profile + ")"};
    std::string support = word(mv, "support", profile == "dish" ? "centre_column" : "walls");
    if (support == "center_column" || support == "column" || support == "centre") support = "centre_column";
    if (support == "perimeter") support = "edge";
    if (support != "walls" && support != "posts" && support != "centre_column" && support != "edge")
        return {{}, {}, "support is walls, posts, centre_column or edge (not " + support + ")"};
    const std::string from = word(mv, "from", "spine");
    const double turn = value(mv, "turn", 0, -60, 60), rise = metres(mv, "rise", 0, 0, 15, m), cant = metres(mv, "cantilever", 0, 0, 15, m);
    const double ov = metres(mv, "overhang", profile == "flare" && from == "edge" ? 1.5 : 0.6, 0, 8, m), th = metres(mv, "thickness", 0.3, 0.05, 1.5, m);
    const double taper = value(mv, "taper", 0, 0, 0.9), lift = metres(mv, "lift", 0, 0, 6, m);
    const double sag = metres(mv, "sag", profile == "dish" ? 0.6 : 0.8, 0, 6, m), pitch = value(mv, "pitch", 10, 2, 30);
    const double upturn = metres(mv, "upturn", profile == "flare" && from == "edge" ? 1.0 : 2.5, 0, 10, m);
    const double sp = metres(mv, "spacing", 6, 2, 15, m), col = metres(mv, "column", support == "centre_column" ? 0.6 : 0.25, 0.08, 1.5, m);
    const std::string axisWord = word(mv, "axis", "");
    const ON_2dVector toward = towardOf(word(mv, "toward", ""), w.in ? w.in->facing : ON_2dVector(0, 0));
    const double ztop = topOf(w), foot = footOf(w);

    // a brim turned up round the walls' top: the building keeps its own flat roof, the parapet goes
    if (profile == "flare" && from == "edge") {
        const double deck = keepFlatRoof(w, plan, notes);
        std::vector<std::shared_ptr<const bld::Piece>> kept;
        for (const auto& p : w.pieces)
            if (!(p && p->part == bld::Part::Roof && (p->kind == "parapet" || p->kind == "railing"))) kept.push_back(p);
        w.pieces = std::move(kept);
        std::string why;
        auto b = rf::brimSolid(plan.outer, deck, std::max(ov, 0.3 * m), upturn, th, 8, w.tol, why);
        if (!b) return {{}, {}, "no brim: " + why};
        add(w, bld::Part::Roof, n, "roof plane brim", b.release());
        return {"a brim " + metresText(std::max(ov, 0.3 * m), m) + " out round the walls' top, turned up " + metresText(upturn, m), {}, {}};
    }

    const bool floating = (support == "posts" || support == "edge") && lift > 0;
    const bool onWalls = !floating;
    const bool alongLong = axisWord == "long" ? true : axisWord == "short" ? false : (profile == "flat");
    Frame F = frameOf(plan, turn, alongLong, toward);
    if (profile == "flat" && toward.Length() < 0.5 && axisWord.empty()) {
        // a shed rises toward the entrance when the entrance faces along the section
        const ON_2dVector fc = w.in ? w.in->facing : ON_2dVector(0, 0);
        if (fc.Length() > 0.5 && std::abs(dot2(fc, F.S)) > 0.5) F = frameOf(plan, turn, alongLong, fc);
    }
    F.s0 = F.ps0 - ov, F.s1 = F.ps1 + ov + cant, F.t0 = F.pt0 - ov, F.t1 = F.pt1 + ov;
    double zb = ztop + lift, deckTop = ztop;
    if (floating) {
        const double deck = keepFlatRoof(w, plan, notes);
        deckTop = deck;
        zb = std::max(deck + lift, deckRim(w, deck) + 0.2 * m);
    }

    Shape sh;
    sh.th = th, sh.taper = taper, sh.blade = std::min(th, 0.04 * m);
    sh.s0 = F.s0, sh.s1 = F.s1, sh.ps0 = F.ps0, sh.ps1 = F.ps1;
    const double L = F.s1 - F.s0, mid = 0.5 * (F.ps0 + F.ps1), half = std::max(0.5 * (F.ps1 - F.ps0), 0.1 * m);
    const double halfAll = 0.5 * L, midAll = 0.5 * (F.s0 + F.s1);
    auto tilt = [=](double s) { return rise * (s - F.s0) / L; };
    std::vector<double> kinks;
    bool smooth = false;
    if (profile == "flat") {
        sh.f = tilt;
    } else if (profile == "sag") {
        const double k = 1.2, ck = std::cosh(k);
        sh.f = [=](double s) { return tilt(s) + sag * (std::cosh(k * (s - mid) / half) - ck) / (ck - 1); };
        smooth = true;
    } else if (profile == "butterfly") {
        const double tg = std::tan(pitch * ON_PI / 180);
        sh.f = [=](double s) { return tilt(s) + std::abs(s - midAll) * tg; };
        kinks.push_back(midAll);
    } else if (profile == "flare") {
        sh.f = [=](double s) {
            const double x = (s - midAll) / halfAll;
            return tilt(s) + upturn * x * x;
        };
        smooth = true;
    }

    std::unique_ptr<ON_Brep> roofSolid;
    std::function<double(const Pt&)> under;
    std::string why;
    Pt centre = F.c;
    if (profile == "dish") {
        // a disc round the plan's middle, lower in the middle: sag at its rim over the middle
        double Rp = 0;
        for (const Pt& p : plan.outer) Rp = std::max(Rp, p.DistanceTo(centre));
        const double R = Rp + ov + cant, r0 = support == "centre_column" ? col / 2 : 0.03 * m;  // a pin hole without a column
        auto fr = [=](double r) { return sag * (r * r) / (R * R); };
        Shape dsh;
        dsh.taperLow = false;
        dsh.th = th, dsh.taper = taper, dsh.blade = sh.blade, dsh.s0 = r0, dsh.s1 = R, dsh.ps0 = r0, dsh.ps1 = Rp;
        dsh.f = fr;
        dsh.zero = zb + th - fr(r0);
        rf::Run top, bot;
        runsOf(dsh, true, {}, top, bot, 24);
        roofSolid = rf::revolvedSolid(ON_3dPoint(centre.x, centre.y, 0), top, bot, w.tol, why);
        under = [=](const Pt& p) { return dsh.bottom(std::clamp(p.DistanceTo(centre), r0, R)); };
        F.s0 = -R, F.s1 = R, F.t0 = -R, F.t1 = R, F.ps0 = F.pt0 = -Rp, F.ps1 = F.pt1 = Rp;
        F.S = ON_2dVector(1, 0), F.T = ON_2dVector(0, 1);
    } else {
        // the lowest underside over the plan sits at zb
        double low = 1e300;
        for (int i = 0; i <= 64; ++i) {
            const double s = F.ps0 + (F.ps1 - F.ps0) * i / 64;
            low = std::min(low, sh.f(s) - sh.thick(s));
        }
        sh.zero = zb - low;
        rf::Run top, bot;
        runsOf(sh, smooth, kinks, top, bot, 40);
        const Pt o = F.at(0, F.t1);
        const ON_Plane pl(ON_3dPoint(o.x, o.y, 0), v3(F.S), ON_3dVector::ZAxis);  // its normal is -T: pushed across to t0
        roofSolid = rf::sectionSolid(pl, top, bot, F.t1 - F.t0, w.tol, why);
        under = [sh, F](const Pt& p) { return sh.bottom(std::clamp(F.s(p), F.s0, F.s1)); };
    }
    if (!roofSolid) return {{}, {}, "the roof plane could not be made: " + why};

    if (floating) {
        // the building keeps its flat roof (the deck) under it; a lift overrun reaching the underside goes
        takeShaped(w, zb);
        dropAbove(w, zb, notes);
    } else {
        takeRoof(w, true);
        dropAbove(w, zb, notes);
    }
    add(w, bld::Part::Roof, n, "roof plane", roofSolid.release());

    int walls = 0, panes = 0, posts = 0;
    if (onWalls) carryWallsUp(w, plan, ztop, support == "walls" || support == "centre_column" ? lift : 0, {}, under, walls, panes);
    auto* pb = ON_Brep::New();
    if (support == "posts") {
        posts = postsUnder(*pb, F, sp, col, m, [&](const Pt& p) { return floating || !insidePlan(plan, p); },
                           [&](const Pt& p) { return floating && insidePlan(plan, p) ? deckTop : foot; }, under);
    } else if (support == "edge") {
        posts = postsRound(*pb, F, sp, col, col / 2 + 0.3 * m, [&](const Pt& p) { return floating && insidePlan(plan, p) ? deckTop : foot; }, under);
    } else if (support == "centre_column") {
        const double zt = profile == "dish" ? under(centre) + th : under(centre);
        post(*pb, centre, foot, zt, col);
        posts = 1;
    }
    add(w, bld::Part::Wall, 0, "roof post", pb);

    std::string say = profile == "flat" ? "a roof plane" : profile == "sag" ? "a sagging roof" : profile == "dish" ? "a dished roof" : profile == "flare" ? "a flared roof" : "a butterfly roof";
    if (std::abs(turn) > 0.5) say += " turned " + num(std::round(turn)) + " deg off the mass";
    if (rise > 0.01 * m) say += ", rising " + metresText(rise, m);
    if (cant > 0.01 * m) say += ", " + metresText(cant, m) + " cantilevered at the high end";
    if (taper > 0) say += ", its edge thinned to " + metresText(sh.blade + (th - sh.blade) * (1 - taper), m);
    if (support == "walls") say += lift > 0 ? ", over a " + metresText(lift, m) + " band of glass on the walls" : ", on the walls carried up to it";
    else if (support == "centre_column") say += ", on one column " + metresText(col, m) + " across" + (lift > 0 ? ", a " + metresText(lift, m) + " band of glass under it" : "");
    else say += ", on " + std::to_string(posts) + " posts" + (floating ? " " + metresText(lift, m) + " over the roof deck" : "");
    (void)walls, (void)panes;
    return {say, {}, {}};
}

Did wavyRoof(const MoveContext& c, Work& w, std::vector<std::string>& notes)
{
    const Json& mv = *c.move;
    const double m = w.m;
    const int n = storeyCount(w);
    if (n == 0) return {{}, "no storeys", {}};
    const Region& plan = storeyAt(w, n - 1).plan;
    if (plan.outer.size() < 3) return {{}, "the top storey has no plan", {}};
    std::string profile = word(mv, "profile", "wave");
    if (profile == "sine" || profile == "waves") profile = "wave";
    if (profile == "arches" || profile == "vault" || profile == "vaults" || profile == "barrel") profile = "arch";
    if (profile != "wave" && profile != "arch") return {{}, {}, "profile is wave or arch (not " + profile + ")"};
    const std::string kind = word(mv, "kind", "roof");
    if (kind != "roof" && kind != "shell") return {{}, {}, "kind is roof or shell (not " + kind + ")"};
    const std::string edge = word(mv, "edge", profile == "arch" ? "exposed" : "closed");
    const std::string support = word(mv, "support", "walls");
    const std::string dir = word(mv, "direction", "long");
    const bool shell = kind == "shell";
    const double amp = metres(mv, "amplitude", shell ? 6 : profile == "arch" ? 1.2 : 0.8, 0.1, 20, m);
    const double span = metres(mv, "wavelength", profile == "arch" ? 3.6 : 4, 1.5, 60, m);
    const int countAsked = int(value(mv, "count", 0, 0, 40));
    const double ov = metres(mv, "overhang", shell ? 4 : 0.6, 0, 12, m), th = metres(mv, "thickness", shell ? 0.4 : profile == "arch" ? 0.25 : 0.15, 0.05, 1.5, m);
    const double lift = metres(mv, "lift", shell ? 2 : 0, 0, 20, m), col = metres(mv, "column", 0.25, 0.08, 1.2, m);
    const ON_2dVector toward = towardOf(dir, w.in ? w.in->facing : ON_2dVector(0, 0));
    Frame F = frameOf(plan, value(mv, "turn", 0, -60, 60), dir != "short", toward);
    const double ztop = topOf(w), foot = footOf(w);

    if (shell) {
        // a free shell over the building in waves along S, landing at its four corners
        const double top = buildingTop(w);
        F.s0 = F.ps0 - ov, F.s1 = F.ps1 + ov, F.t0 = F.pt0 - ov, F.t1 = F.pt1 + ov;
        const double lu = F.s1 - F.s0, lv = F.t1 - F.t0;
        const int cnt = countAsked > 0 ? countAsked : std::clamp(roundCount(lu / span), 1, 12);
        auto g = [=](double a, double b) { return 1 - (1 - std::sin(ON_PI * a / lu)) * (1 - std::sin(ON_PI * b / lv)); };
        auto wv = [=](double a) { return 0.5 * (1 - std::cos(2 * ON_PI * cnt * a / lu)); };
        // the crown high enough that the underside clears the building by `lift` over its plan
        double H = metres(mv, "height", 0, 0, 80, m);
        const double need = top + lift - foot;
        for (int i = 0; i <= 12; ++i)
            for (int j = 0; j <= 12; ++j) {
                const double a = (F.ps0 - F.s0) + (F.ps1 - F.ps0) * i / 12, b = (F.pt0 - F.t0) + (F.pt1 - F.pt0) * j / 12;
                const double gg = std::max(g(a, b), 1e-3);
                H = std::max(H, need / gg + amp - amp * wv(a));
            }
        const Pt o = F.at(F.s0, F.t0);
        auto ztopF = [=](double a, double b) { return foot + th + g(a, b) * (H - amp + amp * wv(a)); };
        std::string why;
        const int na = std::clamp(cnt * 8 + 9, 17, 121), nb = 17;
        auto b = rf::fieldSolid(ON_3dPoint(o.x, o.y, 0), v3(F.S), v3(F.T), lu, lv, ztopF, th, na, nb, w.tol, why);
        if (!b) return {{}, {}, "no shell: " + why};
        add(w, bld::Part::Roof, n, "wavy roof shell", b.release());
        notes.push_back("the shell's crown " + metresText(H, m) + " high, clearing the building by " + metresText(lift, m));
        return {"a shell " + metresText(lu, m) + " x " + metresText(lv, m) + " in " + std::to_string(cnt) + " waves landing at its corners", {}, {}};
    }

    // on the building: the plan's length along S in whole waves (troughs at the end walls)
    double len = F.ps1 - F.ps0;
    if (profile == "arch") len += 2 * ov;
    const int cnt = countAsked > 0 ? countAsked : std::clamp(roundCount(len / span), 1, 40);
    const double lam = len / cnt;
    const double a = profile == "arch" ? std::min(amp, 0.45 * lam) : amp;
    if (a < amp - 1e-9) notes.push_back("the vaults' rise held to " + metresText(a, m) + " (under half their span)");
    F.s0 = F.ps0 - ov, F.s1 = F.ps1 + ov, F.t0 = F.pt0 - ov, F.t1 = F.pt1 + ov;
    const double first = profile == "arch" ? F.s0 : F.ps0;  // where the first trough is
    rf::Run top, bot;
    std::function<double(double)> underS;
    double zero = 0;
    if (profile == "wave") {
        auto f = [=](double s) { return 0.5 * a * (1 - std::cos(2 * ON_PI * (s - first) / lam)); };
        zero = ztop + lift + th;  // the troughs' underside on the walls' top
        top.kind = bot.kind = rf::Run::Kind::Smooth;
        const int N = std::clamp(cnt * 16, 32, 480);
        for (int i = 0; i <= N; ++i) {
            const double s = F.s0 + (F.s1 - F.s0) * i / N;
            top.pts.push_back(ON_2dPoint(s, zero + f(s))), bot.pts.push_back(ON_2dPoint(s, zero + f(s) - th));
        }
        underS = [=](double s) { return zero + f(std::clamp(s, F.s0, F.s1)) - th; };
    } else {
        // a row of segmental vaults, each lam wide and `a` high; the underside an arc `th` inside, the valleys between
        // flat at -th where the arcs do not meet above it
        const double h2 = 0.5 * lam, R = (a * a + h2 * h2) / (2 * a), cy = a - R, r2 = R - th;
        const double dz = -th - cy;  // the flat valley's height over the centre
        const double dx = r2 > std::abs(dz) ? std::sqrt(r2 * r2 - dz * dz) : 0;
        const bool meet = dx >= h2 - 1e-9;  // the inner arcs cross above the valley
        const double zv = meet ? cy + std::sqrt(std::max(0.0, r2 * r2 - h2 * h2)) : -th;
        zero = ztop + lift - zv;
        top.kind = bot.kind = rf::Run::Kind::Arcs;
        for (int k = 0; k < cnt; ++k) {
            const double s = first + k * lam;
            if (k == 0) top.pts.push_back(ON_2dPoint(s, zero));
            top.pts.push_back(ON_2dPoint(s + h2, zero + a)), top.pts.push_back(ON_2dPoint(s + lam, zero));
        }
        auto inner = [=](double ds) {  // the inner arc's height at ds from a bay's middle (meet: to the valley)
            return cy + std::sqrt(std::max(0.0, r2 * r2 - ds * ds));
        };
        for (int k = 0; k < cnt; ++k) {
            const double sm = first + k * lam + h2;
            if (meet) {
                if (k == 0) bot.pts.push_back(ON_2dPoint(sm - h2, zero + zv));
                bot.pts.push_back(ON_2dPoint(sm, zero + a - th)), bot.pts.push_back(ON_2dPoint(sm + h2, zero + zv));
            } else {
                if (k == 0) bot.pts.push_back(ON_2dPoint(sm - h2, zero - th));
                // the flat run to the arc's foot, then the arc
                const ON_2dPoint f0(sm - dx, zero - th), f1(sm + dx, zero - th);
                bot.pts.push_back(ON_2dPoint(0.5 * (bot.pts.back().x + f0.x), zero - th)), bot.pts.push_back(f0);
                bot.pts.push_back(ON_2dPoint(sm, zero + a - th)), bot.pts.push_back(f1);
                bot.pts.push_back(ON_2dPoint(0.5 * (f1.x + sm + h2), zero - th)), bot.pts.push_back(ON_2dPoint(sm + h2, zero - th));
            }
        }
        underS = [=](double s) {
            s = std::clamp(s, F.s0, F.s1);
            const double k = std::clamp(std::floor((s - first) / lam), 0.0, double(cnt - 1));
            const double ds = std::abs(s - (first + k * lam + h2));
            if (meet) return zero + inner(ds);
            return ds <= dx ? zero + inner(ds) : zero - th;
        };
    }
    const Pt o = F.at(0, F.t1);
    const ON_Plane pl(ON_3dPoint(o.x, o.y, 0), v3(F.S), ON_3dVector::ZAxis);
    std::string why;
    auto b = rf::sectionSolid(pl, top, bot, F.t1 - F.t0, w.tol, why);
    if (!b) return {{}, {}, "no wavy roof: " + why};
    takeRoof(w, true);
    dropAbove(w, ztop + lift, notes);
    add(w, bld::Part::Roof, n, "wavy roof", b.release());
    auto under = [underS, F](const Pt& p) { return underS(F.s(p)); };
    int walls = 0, panes = 0;
    // the walls under the waves' section (the edges along S) closed solid, or glass when exposed (the section shows over
    // it); the ends (across S) carried up solid
    const bool exposed = edge == "exposed";
    const ON_2dVector S = F.S;
    carryWallsUp(w, plan, ztop, 0, exposed ? std::function<bool(const ON_2dVector&)>([S](const ON_2dVector& e) { return std::abs(dot2(e, S)) > 0.7; }) : nullptr, under,
                 walls, panes);
    int posts = 0;
    if (support == "columns" || support == "posts") {
        // a post under each trough along both sides, just outside the walls
        auto* pb = ON_Brep::New();
        const double off = std::min(ov * 0.6, std::max(0.3 * m, ov - 0.3 * m));
        for (int k = 0; k <= cnt; ++k) {
            const double s = first + k * lam;
            if (s < F.s0 + col || s > F.s1 - col) continue;
            for (double tt : {F.pt0 - off, F.pt1 + off}) {
                const Pt p = F.at(s, tt);
                post(*pb, p, foot, under(p), col), ++posts;
            }
        }
        add(w, bld::Part::Wall, 0, "roof post", pb);
    }
    std::string say = std::to_string(cnt) + (profile == "arch" ? " barrel vaults " : " waves ") + metresText(lam, m) + " wide, " + metresText(a, m) +
                      (profile == "arch" ? " high" : " from trough to crest") + ", along the " + (dir == "short" ? "short side" : dir == "long" ? "long side" : dir);
    say += exposed ? ", their section shown over glass" : ", the walls carried up under them";
    if (posts) say += ", " + std::to_string(posts) + " posts at the troughs";
    return {say, {}, {}};
}

}  // namespace

void addRoofShapeMoves(std::vector<MoveKind>& v)
{
    auto what = [](const char* op) { return info(op) ? info(op)->what.c_str() : ""; };
    auto zh = [](const char* op) { return info(op) ? info(op)->whatZh.c_str() : ""; };
    v.push_back(buildingMove("roof_plane", what("roof_plane"), zh("roof_plane"), roofPlane));
    v.push_back(buildingMove("wavy_roof", what("wavy_roof"), zh("wavy_roof"), wavyRoof));
}

}  // namespace dn::arch::moves::impl

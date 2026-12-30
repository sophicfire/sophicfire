// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66D (docs/commands/batch66_jewelry_language.md, "66D"): the moves the jewelry style library's periods, regions and
// designers need beyond card 66C's (each one a style's signature that no earlier move could make): closed-back collets
// with rose cuts, foil-bedded flat stones, star-set stones, garland festoons, enamel cells, off-centre planes, one
// sculpted mass, a starburst of rods, layered cut-out sheet, sweeping strips, hammered wire spirals, rough shards, a rough
// crystal in a nest of twigs, chased low relief on a punched ring ground, broad cloud-scroll inlay, wood-grain bands,
// pushed-up dots, cast thread spirals on a boss, single lines of granules and drops hung along the bottom. Each works on
// the panel (core/JewelryCraft.h: u, v on the decorated face, z out of it, millimetres) and is registered through card
// 66C's hook (addCraftMoves, then addStyleMoves here) on the shared executor as "jewelry:<name>". None is tied to a maker or
// a piece: they are general methods in our own words. Plain C++ and openNURBS, no Qt.
#include <algorithm>
#include "SameRandom.h"
#include <cmath>
#include <functional>
#include <map>
#include <random>
#include <set>
#include <tuple>

#include "core/CurveMath.h"
#include "core/Jewelry.h"
#include "core/JewelryCraft.h"
#include "core/JewelryMoves.h"
#include "core/JewelryPave.h"
#include "core/Pipe.h"

namespace dn::jewelry::craft {

namespace {

using P3 = ON_3dPoint;

// ---------------------------------------------------------------- helpers

// Adds a part and gives it a colour (an enamel's) or a second metal and a finish; null when it could not be made.
Part* put(Ctx& c, std::unique_ptr<ON_Brep> b, const std::string& role, bool inFrame = true, const std::string& colour = {},
          const std::string& metal = {}, const std::string& finish = {})
{
    const size_t n = c.out->parts.size();
    c.add(std::move(b), role, inFrame);
    if (c.out->parts.size() == n) return nullptr;
    Part& p = c.out->parts.back();
    p.colour = colour;
    p.metal = metal;
    p.finish = finish;
    return &p;
}

// A wire through these panel points (an open or closed smooth curve), radius r (tapering to r1 when given).
Part* wireIn(Ctx& c, const std::vector<P3>& pts, double r, const std::string& role, bool closed = false, double r1 = -1)
{
    // Card 66E-2: never under what casting takes (66E: a wire 0.5 across; anything else, a stem, a 0.6 wall).
    static const std::set<std::string> wires = {"wire", "scroll", "twisted", "rope", "link", "filigree", "tendril", "loop", "chain"};
    // Card 66G: on a hand-made piece (filigree, sheet work) the wire as drawn, down to 0.1 (a 0.2 mm wire).
    const double least = wires.count(role) ? c.least(0.275, 0.1) : (role == "stem" || role == "twig") ? c.least(0.32, 0.1) : 0.0;  // relief lines: chasing on a face
    r = std::max(r, least);
    if (r1 > 0) r1 = std::max(r1, least);
    auto cv = closed ? smoothClosed(pts) : smoothOpen(pts);
    if (!cv) {
        ++c.failed;
        return nullptr;
    }
    cv->Transform(c.toPiece());
    if (r1 > 0 && !closed) {
        PipeResult pr = makePipe(*cv, {{cv->PointAtStart(), r}, {cv->PointAtEnd(), r1}}, PipeCap::Round, 0.001);
        return put(c, std::move(pr.brep), role, false);
    }
    return put(c, pipeAlong(*cv, r), role, false);
}

// A flat plate in the panel with this outline (smooth through the points), from z0 to z1.
Part* slab(Ctx& c, const std::vector<P3>& outline, double z0, double z1, const std::string& role, bool smooth = true,
           const std::vector<std::vector<P3>>& holes = {})
{
    auto cv = smooth ? smoothClosed(outline) : polyClosed(outline);
    if (!cv) {
        ++c.failed;
        return nullptr;
    }
    std::vector<std::unique_ptr<ON_Curve>> hs;
    std::vector<const ON_Curve*> hp;
    for (const auto& h : holes)
        if (auto hc = smooth ? smoothClosed(h) : polyClosed(h)) hs.push_back(std::move(hc)), hp.push_back(hs.back().get());
    auto b = plateBrep(*cv, hp, z0, z1);
    if (!b && !hp.empty()) b = plateBrep(*cv, {}, z0, z1);
    return put(c, std::move(b), role);
}

// A free biomorphic outline: a wobbling ellipse (half sizes a, b) turned by `rot`, centred at (cu, cv).
std::vector<P3> blob(double cu, double cv, double a, double b, double rot, std::mt19937& rng, double wobble = 0.16, int n = 72)
{
    dn::UniformReal U(0, 2 * kPi), W(0.4, 1.0);
    const double p2 = U(rng), p3 = U(rng), p4 = U(rng), w2 = W(rng), w3 = W(rng), w4 = W(rng);
    std::vector<P3> out;
    for (int i = 0; i < n; ++i) {
        const double t = 2 * kPi * i / n;
        const double r = 1 + wobble * (w2 * std::cos(2 * t + p2) + 0.7 * w3 * std::cos(3 * t + p3) + 0.4 * w4 * std::cos(4 * t + p4));
        const double x = a * r * std::cos(t), y = b * r * std::sin(t);
        out.push_back(P3(cu + x * std::cos(rot) - y * std::sin(rot), cv + x * std::sin(rot) + y * std::cos(rot), 0));
    }
    return out;
}

// A leaf: length 2a along `rot`, width up to 2b, centred at (cu, cv).
std::vector<P3> leaf(double cu, double cv, double a, double b, double rot, int n = 40)
{
    std::vector<P3> out;
    for (int i = 0; i < n; ++i) {
        const double t = 2 * kPi * i / n;
        const double x = a * std::cos(t), y = b * std::sin(t) * (1 - 0.3 * std::cos(t));
        out.push_back(P3(cu + x * std::cos(rot) - y * std::sin(rot), cv + x * std::sin(rot) + y * std::cos(rot), 0));
    }
    return out;
}

// A strip's outline round a centre line (panel points), `w(t)` wide at t (0..1 along it).
std::vector<P3> stripOutline(const std::vector<P3>& line, const std::function<double(double)>& w)
{
    std::vector<P3> left, right;
    const size_t n = line.size();
    for (size_t i = 0; i < n; ++i) {
        const P3& a = line[i > 0 ? i - 1 : 0];
        const P3& b = line[i + 1 < n ? i + 1 : n - 1];
        ON_3dVector T = b - a;
        T.z = 0;
        T.Unitize();
        const ON_3dVector N(-T.y, T.x, 0);
        const double h = 0.5 * w(n > 1 ? double(i) / double(n - 1) : 0);
        left.push_back(line[i] + N * h);
        right.push_back(line[i] - N * h);
    }
    std::vector<P3> out = left;
    for (size_t i = right.size(); i-- > 0;) out.push_back(right[i]);
    return out;
}

// Gems cut for the old settings: a rose cut (a domed crown of small facets, almost no pavilion) and a flat slice (a broad
// table, a thin crown and pavilion: kundan's flat stones and polki's uncut diamonds).
GemSpec roseCut(GemCut cut, double w, double len = 0)
{
    GemSpec g = standardGem(cut, w, len);
    g.table = 0.12;
    g.crown = 0.3;
    g.girdle = 0.02;
    g.pavilion = 0.08;
    return g;
}
GemSpec flatCut(GemCut cut, double w, double len = 0)
{
    GemSpec g = standardGem(cut, w, len);
    g.table = 0.84;
    g.crown = 0.06;
    g.girdle = 0.03;
    g.pavilion = 0.1;
    return g;
}

GemCut cutNamed(const std::string& s, GemCut fallback)
{
    if (auto g = gemCutNamed(s)) return *g;
    return fallback;
}

// A gem's frame in the piece: at (u, v) on the panel, girdle at z, turned `rot` about the face's normal.
ON_Plane gemFrame(Ctx& c, double u, double v, double z, double rot = 0)
{
    ON_Plane fr = c.frameAt(u, v, z);
    if (rot != 0) fr.Rotate(rot, fr.zaxis);
    return fr;
}

// The outline of a gem grown by `grow` mm (radially), points in its own plane (z 0), turned and placed at (u, v).
std::vector<P3> grownOutline(const GemSpec& g, double grow, double u, double v, double rot, double crimp = 0)
{
    std::vector<P3> out;
    const std::vector<ON_2dPoint> o = gemOutline(g);
    const int n = int(o.size());
    // Teeth: a crimped rim's scallops about 0.8 mm apart.
    double per = 0;
    for (int i = 0; i < n; ++i) per += (o[size_t((i + 1) % n)] - o[size_t(i)]).Length();
    const int teeth = std::max(6, int(std::lround((per + 2 * kPi * grow) / 0.8)));
    for (int i = 0; i < n; ++i) {
        const ON_2dPoint p = o[size_t(i)];
        const double r = std::max(1e-6, std::hypot(p.x, p.y));
        double gr = grow;
        if (crimp > 0) gr += crimp * std::cos(teeth * std::atan2(p.y, p.x));
        const double x = p.x * (1 + gr / r), y = p.y * (1 + gr / r);
        out.push_back(P3(u + x * std::cos(rot) - y * std::sin(rot), v + x * std::sin(rot) + y * std::cos(rot), 0));
    }
    return out;
}

// One stone in a closed-back cup on the support at `base` (panel z): the cup's floor under the stone, its wall rising round
// the girdle (crimped into small teeth when `crimp`), the stone set in it. Returns the girdle's z.
double collet(Ctx& c, const GemSpec& g, double u, double v, double base, double rim, double crimp, double rot = 0, double raise = 0.25)
{
    const double pav = g.pavilion * g.width, crown = g.crown * g.width;
    const double zg = base + pav + 0.22;
    c.addGem(g, gemFrame(c, u, v, zg, rot));
    // The wall: the outline grown by the rim, round the girdle up over the crown's foot.
    const double wall = std::max(rim, c.least(0.5, 0.15));  // card 66E-2: the cup 0.5 at least (casting); where the stones go is unchanged
    auto outer = grownOutline(g, wall, u, v, rot, crimp);
    auto inner = grownOutline(g, 0.02, u, v, rot);
    // Card 66E-2: the wall reaches 0.45 down past the girdle, into the cup (0.1 deep, the ring read as a 0.2 mm wall).
    slab(c, outer, zg - 0.45, zg + raise * crown + 0.05, "bezel", true, {inner});
    // The closed back: a cup floor from the support up to the wall.
    if (zg - 0.05 - (base - 0.15) > 0.05) slab(c, grownOutline(g, 0.85 * wall, u, v, rot), base - 0.15, zg - 0.04, "head");
    c.reach = std::max(c.reach, std::hypot(u, v) + 0.5 * std::max(g.width, g.length) + wall);
    return zg;
}

double baseOf(const Ctx& c, double u) { return c.hasPlate ? c.top : c.baseZ(u); }

// ---------------------------------------------------------------- stones and settings

// ---- collets: stones in closed-back crimped cups: a cluster, a flower spray on stems, a border or a row.
void mCollets(Ctx& c, const Json& op)
{
    const Outline& o = c.outline;
    const double m = std::min(o.a, o.b);
    const std::string pattern = str(op, "pattern", "cluster");
    const std::string cutName = str(op, "cut", "rose");
    const bool rose = cutName == "rose";
    const GemCut cut = rose ? GemCut::Round : cutNamed(cutName, GemCut::Cushion);
    const std::string stone = str(op, "stone", "Diamond");
    const double rim = std::clamp(num(op, "rim", 0.35), 0.15, 1.2), crimp = num(op, "crimp", 1) > 0 ? 0.09 : 0.0;  // laid out as drawn; collet() casts it 0.5
    auto gem = [&](double w) {
        GemSpec g = rose ? roseCut(cut, w) : standardGem(cut, w);
        g.material = stone;
        return g;
    };
    const double size = num(op, "size", 0) > 0 ? num(op, "size", 0) : num(op, "share", 0.36) * 2 * m;
    const double ratio = num(op, "ratio", 0.6);
    if (pattern == "cluster") {
        const GemSpec g0 = gem(size);
        const double base = baseOf(c, 0);
        collet(c, g0, 0, 0, base, rim, crimp);
        c.hasCentre = true;
        c.centre = g0;
        c.centreGirdle = base + g0.pavilion * g0.width + 0.22;
        const GemSpec g1 = gem(ratio * size);
        const double R = 0.5 * size + rim + 0.5 * g1.width + 0.55 * rim;
        int n = int(num(op, "count", 0));
        if (n <= 0) n = std::max(6, int(std::floor(2 * kPi * R / (g1.width + 2 * rim - 0.05))));
        for (int i = 0; i < n; ++i) {
            const double th = 2 * kPi * i / n + kPi / 2;
            collet(c, g1, R * std::cos(th), R * std::sin(th), baseOf(c, R * std::cos(th)), rim, crimp);
        }
    } else if (pattern == "spray") {
        // A flower spray: stems from the lower left, a full flower at the top end, a smaller one and a bud on side
        // branches, single stones along the stems and flat leaves; the whole leans, never mirror symmetric.
        const double A = 0.92 * o.a, B = 0.92 * o.b;
        auto S = [&](double x, double y) { return P3(x * A, y * B, 0); };
        const std::vector<std::vector<P3>> stems = {
            {S(-0.98, 0.15), S(-0.55, -0.05), S(-0.05, 0.08), S(0.35, 0.02), S(0.62, 0.05)},
            {S(-0.45, -0.03), S(-0.25, -0.38), S(0.05, -0.62), S(0.2, -0.68)},
            {S(-0.1, 0.06), S(0.0, 0.38), S(0.2, 0.62), S(0.32, 0.7)},
        };
        const double rs = std::clamp(0.03 * m + 0.12, 0.18, 0.35);  // fine stems: 0.4-0.7 mm
        const double zStem = baseOf(c, 0) + 0.15;
        for (const auto& s : stems) {
            std::vector<P3> pts = s;
            for (auto& p : pts) p.z = zStem;
            wireIn(c, pts, rs, "stem", false, 0.7 * rs);
        }
        // Leaves on the stems.
        for (const auto& [x, y, rot] : std::vector<std::tuple<double, double, double>>{{-0.72, 0.28, 2.3}, {-0.3, -0.25, -2.0}, {0.12, 0.3, 1.9}, {-0.62, -0.22, -2.6}})
            if (auto* p = slab(c, leaf(x * A, y * B, 0.2 * m, 0.085 * m, rot), zStem - 0.25, zStem + 0.15, "leaf")) (void)p;
        // Flowers: a centre and a ring of petals at the top end, a smaller one on the lower branch, a bud above.
        auto flower = [&](double x, double y, double w, int petals) {
            const GemSpec gc = gem(w);
            const double u = x * A, v = y * B;
            const double base = std::max(zStem, baseOf(c, u));
            collet(c, gc, u, v, base, rim, crimp);
            if (petals <= 0) return;
            const GemSpec gp = gem(0.62 * w);
            const double R = 0.5 * w + rim + 0.5 * gp.width + 0.5 * rim;
            for (int i = 0; i < petals; ++i) {
                const double th = 2 * kPi * i / petals + 0.3;
                collet(c, gp, u + R * std::cos(th), v + R * std::sin(th), base, rim, crimp);
            }
        };
        const double w0 = std::clamp(0.24 * m, 1.2, 4.5);
        flower(0.6, 0.06, w0, 6);
        flower(0.16, -0.66, 0.8 * w0, 5);
        flower(0.32, 0.7, 0.75 * w0, 0);
        // Single stones along the stems.
        for (const auto& [x, y] : std::vector<std::pair<double, double>>{{-0.8, 0.08}, {-0.3, 0.02}, {0.08, 0.32}, {-0.15, -0.48}})
            collet(c, gem(0.55 * w0), x * A, y * B, std::max(zStem, baseOf(c, x * A)), rim, crimp);
        c.reach = std::max(c.reach, std::max(o.a, o.b) + 0.5);
    } else {
        // A border (round the outline) or a row (along the panel's long axis) of near-equal stones.
        const GemSpec g = gem(std::clamp(size, 1.0, 6.0));
        const double pitch = g.width + 2 * rim + 0.05;
        if (pattern == "row") {
            const int n = std::max(1, int(std::floor(2 * o.a / pitch)));
            for (int i = 0; i < n; ++i) {
                const double u = (i - 0.5 * (n - 1)) * pitch;
                collet(c, g, u, 0, baseOf(c, u), rim, crimp);
            }
        } else if (auto cv = o.curve(1, 0.5 * g.width + rim + 0.1)) {
            for (const P3& p : evenPoints(*cv, pitch, 6)) collet(c, g, p.x, p.y, baseOf(c, p.x), rim, crimp);
        }
    }
    c.top = std::max(c.top, baseOf(c, 0) + 0.6);
}

// ---- foil_set: flat stones bedded edge to edge in gold, each held by a rim of pressed foil level with it (kundan), or a
// few large irregular slices each in a broad raised collar (polki).
void mFoilSet(Ctx& c, const Json& op)
{
    const Outline& o = c.outline;
    const double m = std::min(o.a, o.b);
    const std::string pattern = str(op, "pattern", "lotus");
    const double rim = std::clamp(num(op, "rim", 0.45), 0.2, 1.4);  // where the stones go (as before)
    const double wall = std::max(c.least(0.5, 0.2), rim);  // card 66E-2: the gold round each stone 0.5 at least (casting); the layout unchanged
    const double raised = num(op, "raised", 0.05);  // how far the rim stands over the stone's table (mm)
    const std::string stone = str(op, "stone", "Diamond"), stone2 = str(op, "stone2", stone), stone3 = str(op, "stone3", stone);
    const double z = c.top + 0.06;  // the stones' girdles just over the bed
    auto setStone = [&](GemSpec g, double u, double v, double rot) {
        const double crown = g.crown * g.width;
        c.addGem(g, gemFrame(c, u, v, z, rot));
        auto outer = grownOutline(g, wall, u, v, rot), inner = grownOutline(g, 0.02, u, v, rot);
        slab(c, outer, c.top - 0.1, z + crown + raised, "bezel", true, {inner});
        c.reach = std::max(c.reach, std::hypot(u, v) + 0.5 * std::max(g.width, g.length) + rim);
    };
    auto flat = [&](GemCut cut, double w, double len, const std::string& mat) {
        GemSpec g = flatCut(cut, w, len);
        g.material = mat;
        return g;
    };
    if (pattern == "lotus" || pattern == "rosette") {
        // A centre, a ring of petal stones pointing out, an outer ring of small stones; a lotus has long petals.
        const double w0 = std::clamp(num(op, "size", 0.34 * m), 1.2, 8.0);
        setStone(flat(cutNamed(str(op, "cut", "Cushion"), GemCut::Cushion), w0, 0, stone), 0, 0, kPi / 4);
        const int n = std::clamp(int(num(op, "count", 8)), 5, 16);
        const double R1 = 0.5 * w0 + 1.0 * rim;
        const double pl = std::max(1.0, (pattern == "lotus" ? 0.42 : 0.3) * m);  // petal length
        const double pw = std::min(0.75 * pl, 2 * kPi * (R1 + 0.5 * pl) / n - 2 * rim - 0.05);
        for (int i = 0; i < n; ++i) {
            const double th = 2 * kPi * i / n;
            const double r = R1 + 0.5 * pl;
            setStone(flat(pattern == "lotus" ? GemCut::Pear : GemCut::Marquise, std::max(0.6, pw), pl, stone2), r * std::cos(th) * o.a / m,
                     r * std::sin(th) * o.b / m, th - kPi / 2);
        }
        const double R2 = R1 + pl + 1.1 * rim;
        const double sw = std::clamp(0.13 * m, 0.8, 2.2);
        const int n2 = int(std::floor(2 * kPi * (R2 + 0.5 * sw) / (sw + 2 * rim - 0.05)));
        for (int i = 0; i < n2; ++i) {
            const double th = 2 * kPi * (i + 0.5) / n2;
            const double r = R2 + 0.5 * sw;
            const double u = r * std::cos(th) * o.a / m, v = r * std::sin(th) * o.b / m;
            if (!o.inside(u, v, 1, 0.5 * sw + rim)) continue;
            setStone(flat(GemCut::Princess, sw, 0, stone3), u, v, th);
        }
    } else if (pattern == "slices") {
        // A large centre slice and a ring of lesser ones, each its own irregular outline (a mix of shapes, each turned).
        std::mt19937 rng(static_cast<unsigned>(num(op, "seed", 9)) + unsigned(c.unit) * 131u);
        dn::UniformReal U(0, 1);
        const GemCut cuts[] = {GemCut::Cushion, GemCut::Pear, GemCut::Oval, GemCut::Emerald, GemCut::Heart, GemCut::Trillion, GemCut::Marquise};
        const double w0 = std::clamp(num(op, "size", 0.5 * m), 1.5, 14.0);
        setStone(flat(GemCut::Cushion, w0, w0 * 1.12, stone), 0, 0, 0.35);
        c.hasCentre = true;
        c.centre = flat(GemCut::Cushion, w0, w0 * 1.12, stone);
        c.centreGirdle = z;
        const int n = std::clamp(int(num(op, "count", 6)), 0, 12);
        const double w1 = num(op, "ratio", 0.42) * w0;
        const double R = 0.5 * w0 * 1.12 + 2 * rim + 0.5 * w1 + 0.1;
        for (int i = 0; i < n; ++i) {
            const double th = 2 * kPi * i / n + 0.4;
            const GemCut cut = cuts[i % 7];
            GemSpec g = flat(cut, w1 * (0.85 + 0.25 * U(rng)), 0, stone);
            setStone(g, R * std::cos(th) * o.a / m, R * std::sin(th) * o.b / m, th + U(rng) * 1.2);
        }
    } else {
        // A grid: rows of small flat squares edge to edge over the field.
        const double sw = std::clamp(num(op, "size", 0.16 * m), 0.8, 3.0);
        const double pitch = sw + 2 * rim - 0.05;
        for (int j = -20; j <= 20; ++j)
            for (int i = -20; i <= 20; ++i) {
                const double u = i * pitch, v = j * pitch;
                if (!o.inside(u, v, 1, 0.5 * sw + rim + 0.2)) continue;
                setStone(flat(GemCut::Princess, sw, 0, (i + j) % 2 ? stone2 : stone), u, v, 0);
            }
    }
    c.top = z + 0.2;
}

// ---- star_set: small stones sunk level in the metal, an engraved star of rays round each (gypsy setting).
void mStarSet(Ctx& c, const Json& op)
{
    const Outline& o = c.outline;
    const double m = std::min(o.a, o.b);
    const double s = std::clamp(num(op, "size", 1.3), 0.6, 4.0);
    const int rays = std::clamp(int(num(op, "rays", 6)), 0, 12);  // 0: a plain flush stone, no star
    const std::string where = str(op, "where", "ring");
    const double domeH = num(op, "height", 0);  // stones on card 66A's single dome (its height): their z follows the swell
    std::vector<std::pair<double, double>> at;
    if (where == "ring") {
        const int n = std::clamp(int(num(op, "count", 6)), 1, 24);
        const double R = num(op, "radius", 0.82) * m;
        for (int i = 0; i < n; ++i) {
            const double th = 2 * kPi * (i + 0.5) / n + kPi / 2;
            at.push_back({R * std::cos(th) * o.a / m, R * std::sin(th) * o.b / m});
        }
    } else if (where == "row") {
        const int n = std::clamp(int(num(op, "count", 5)), 1, 24);
        for (int i = 0; i < n; ++i) at.push_back({(i - 0.5 * (n - 1)) * (2.6 * s), 0});
    } else {
        // Scattered: spread over the face as stars in a night sky, kept apart.
        std::mt19937 rng(static_cast<unsigned>(num(op, "seed", 3)) + unsigned(c.unit) * 17u);
        dn::UniformReal U(-1, 1);
        const int n = std::clamp(int(num(op, "count", 7)), 1, 30);
        const double keep = c.hasCentre ? 0.5 * std::max(c.centre.width, c.centre.length) + 0.8 * s : 0;
        for (int tries = 0; int(at.size()) < n && tries < 600; ++tries) {
            const double u = U(rng) * o.a, v = U(rng) * o.b;
            if (!o.inside(u, v, 1, 1.6 * s) || std::hypot(u, v) < keep) continue;
            bool clear = true;
            for (const auto& [a, b] : at) clear = clear && std::hypot(a - u, b - v) > 3.0 * s;
            if (clear) at.push_back({u, v});
        }
    }
    for (const auto& [u, v] : at) {
        double zf = c.hasPlate ? 0 : c.baseZ(u);
        if (domeH > 0) {
            const double q = 1 - std::pow(u / (0.72 * o.a), 2) - std::pow(v / (0.72 * o.b), 2);
            zf = -0.15 + domeH * std::sqrt(std::max(0.0, q));
        } else if (c.hasPlate) {
            zf = c.top;
        }
        GemSpec g = standardGem(GemCut::Round, s);
        g.material = str(op, "stone", "Diamond");
        const double crown = g.crown * g.width;
        const double zg = zf - 0.6 * crown;  // the girdle sunk: only the crown shows
        c.addGem(g, gemFrame(c, u, v, zg));
        // The metal burnished over the girdle: a thin rim at the face.
        std::vector<P3> outer, inner;
        for (int i = 0; i < 40; ++i) {
            const double t = 2 * kPi * i / 40;
            outer.push_back(P3(u + (0.5 * s + 0.52) * std::cos(t), v + (0.5 * s + 0.52) * std::sin(t), 0));
            inner.push_back(P3(u + 0.5 * s * 0.92 * std::cos(t), v + 0.5 * s * 0.92 * std::sin(t), 0));
        }
        slab(c, outer, zf - 0.5, zf + 0.06, "bezel", true, {inner});  // card 66E-2: 0.5 wide, sunk 0.5 (it was a 0.16 sliver)
        // The star: thin engraved rays (cut lines read as fine slivers at the face).
        for (int k = 0; k < rays; ++k) {
            const double th = 2 * kPi * k / rays + 0.25;
            const double r0 = 0.5 * s + 0.3, r1 = 0.5 * s + 1.15 * s;
            const ON_2dVector d(std::cos(th), std::sin(th)), n(-std::sin(th), std::cos(th));
            const double hw = 0.13;
            std::vector<P3> tri = {P3(u + d.x * r0 + n.x * hw, v + d.y * r0 + n.y * hw, 0), P3(u + d.x * r1, v + d.y * r1, 0),
                                   P3(u + d.x * r0 - n.x * hw, v + d.y * r0 - n.y * hw, 0)};
            double ze = zf;
            if (domeH > 0) {
                const double uu = u + d.x * 0.5 * (r0 + r1), vv = v + d.y * 0.5 * (r0 + r1);
                const double q = 1 - std::pow(uu / (0.72 * o.a), 2) - std::pow(vv / (0.72 * o.b), 2);
                ze = -0.15 + domeH * std::sqrt(std::max(0.0, q));
            }
            slab(c, tri, ze - 0.12, ze + 0.04, "engraved", false);
        }
    }
}

// ---- festoon: garland swags of fine wire looping between hanging points round the middle, a line of small stones along
// each and a little bow with a drop where two meet.
void mFestoon(Ctx& c, const Json& op)
{
    const Outline& o = c.outline;
    const double m = std::min(o.a, o.b);
    const int n = std::clamp(int(num(op, "count", 6)), 3, 16);
    const double rw = 0.5 * std::clamp(num(op, "wire", 0.4), c.least(0.55, 0.2), 0.8);  // card 66E-2: over the casting minimum (66E: wire 0.5, bead 0.4)
    const double R = num(op, "radius", 0.62) * m;  // the hanging points' ring
    const double sag = num(op, "sag", 0.3) * m;
    const double stoneW = num(op, "bead", 0.9);  // the small stones' width (0: none)
    const double z = c.top + 0.25;
    for (int i = 0; i < n; ++i) {
        const double t0 = 2 * kPi * i / n + kPi / 2, t1 = 2 * kPi * (i + 1) / n + kPi / 2;
        const P3 a(R * std::cos(t0) * o.a / m, R * std::sin(t0) * o.b / m, z), b(R * std::cos(t1) * o.a / m, R * std::sin(t1) * o.b / m, z);
        // The swag sags outward from the middle, like a garland hung round a wreath.
        const double tm = 0.5 * (t0 + t1);
        std::vector<P3> pts;
        for (int k = 0; k <= 16; ++k) {
            const double t = double(k) / 16;
            const double s = 4 * t * (1 - t);  // 0 at the ends, 1 in the middle
            const P3 p = a + (b - a) * t;
            pts.push_back(P3(p.x + sag * s * std::cos(tm) * o.a / m, p.y + sag * s * std::sin(tm) * o.b / m, z));
        }
        wireIn(c, pts, rw, "wire");
        // Small stones along the swag, on its outer side, held by beads.
        if (stoneW > 0)
            if (auto cv = smoothOpen(pts)) {
                const auto at = evenPoints(*cv, stoneW + 0.35, 3);
                for (size_t k = 1; k + 1 < at.size(); ++k) {
                    GemSpec g = standardGem(GemCut::Round, stoneW);
                    // Card 66E-2: the stone higher, its culet ending in the bead under it (at z + 0.1 it poked out
                    // through the back of the wire).
                    const double zg = z + std::max(0.1, -gemCuletBottom(g) - 0.15);
                    c.addGem(g, gemFrame(c, at[k].x, at[k].y, zg));
                    c.add(sphereBrep(c.at(at[k].x, at[k].y, zg + gemCuletBottom(g) + 0.1), std::max(0.25, 0.36 * stoneW)), "bead", false);
                }
            }
        // A bow at the hanging point: two little loops and a drop below it.
        ON_Plane lp(c.at(a.x, a.y, z + 0.15), c.face.xaxis, c.face.zaxis);
        for (int side : {-1, 1}) {
            ON_Plane p2 = c.frameAt(a.x + side * 0.55 * rw * 3, a.y, z + 0.2);
            p2.Rotate(side * 0.5, p2.zaxis);
            c.add(torusBrep(p2, 0.55, c.least(0.28, 0.16)), "wire", false);  // card 66E-2: a 0.56 wire (casting; 66G: by hand 0.32)
        }
        c.add(sphereBrep(c.at(a.x, a.y, z + 0.25), 0.3), "bead", false);
        (void)lp;
    }
    c.top = std::max(c.top, z + 0.4);
}

// ---------------------------------------------------------------- colour

// ---- enamel: fields of coloured enamel: cloisonne (cells drawn in wire on the ground), plique (windows of translucent enamel
// in an open frame), champleve (sunk level into the metal), or a tint over parts already made (an enamelled swell).
void mEnamel(Ctx& c, const Json& op)
{
    const Outline& o = c.outline;
    const double m = std::min(o.a, o.b);
    const std::string mode = str(op, "mode", "cloisonne"), pattern = str(op, "pattern", "petals");
    const std::string colour = str(op, "colour", "#1f5fa8"), colour2 = str(op, "colour2", colour);
    const double rw = 0.5 * std::clamp(num(op, "wire", 0.35), c.least(0.55, 0.15), 0.8);  // card 66E-2: over the casting minimum (66E: wire 0.5, bead 0.4)
    if (mode == "tint") {
        const std::string parts = str(op, "parts", "relief");
        int n = 0;
        for (Part& p : c.out->parts)
            if (p.unit == c.unit && p.role == parts) p.colour = colour, ++n;
        if (n == 0) c.note("enamel: no \"" + parts + "\" parts to colour");
        return;
    }
    const bool champ = mode == "champleve";
    const double zt = champ ? c.top + 0.02 : c.top + 0.3;
    const double th = champ ? 0.3 : 0.32;
    std::vector<std::vector<P3>> cells;
    std::vector<int> tone;
    const double keep = c.hasCentre ? 0.5 * std::max(c.centre.width, c.centre.length) + 0.5 : 0;
    std::mt19937 rng(static_cast<unsigned>(num(op, "seed", 5)) + unsigned(c.unit) * 7u);
    if (pattern == "petals") {
        const int n = std::clamp(int(num(op, "count", 6)), 3, 16);
        const double r0 = std::max(keep, 0.16 * m);
        const double len = 0.5 * (0.9 * m - r0);
        for (int i = 0; i < n; ++i) {
            const double t = 2 * kPi * i / n + kPi / 2;
            const double r = r0 + len;
            cells.push_back(leaf(r * std::cos(t) * o.a / m, r * std::sin(t) * o.b / m, len, std::min(0.62 * len, 0.42 * 2 * kPi * r / n), t));
            tone.push_back(0);
        }
        if (keep <= 0) {
            std::vector<P3> disc;
            for (int i = 0; i < 32; ++i) disc.push_back(P3(0.16 * m * std::cos(2 * kPi * i / 32), 0.16 * m * std::sin(2 * kPi * i / 32), 0));
            cells.push_back(disc);
            tone.push_back(1);
        }
        // Small leaves between the petals near the edge.
        for (int i = 0; i < n; ++i) {
            const double t = 2 * kPi * (i + 0.5) / n + kPi / 2;
            const double r = 0.86 * m;
            if (o.inside(r * std::cos(t) * o.a / m, r * std::sin(t) * o.b / m, 1, 0.12 * m)) {
                cells.push_back(leaf(r * std::cos(t) * o.a / m, r * std::sin(t) * o.b / m, 0.12 * m, 0.06 * m, t));
                tone.push_back(1);
            }
        }
    } else if (pattern == "lobes") {
        // Large free windows filling the frame, divided by flowing veins (no two alike).
        const int n = std::clamp(int(num(op, "count", 3)), 2, 6);
        for (int i = 0; i < n; ++i) {
            const double t = 2 * kPi * i / n + 0.6;
            const double r = 0.48 * m;
            cells.push_back(blob(r * std::cos(t) * o.a / m, r * std::sin(t) * o.b / m, 0.42 * m * (1 + 0.15 * (i % 2)), 0.3 * m, t + 0.3, rng, 0.12));
            tone.push_back(i % 2);
        }
    } else if (pattern == "bars") {
        // Bars of colour at the two ends of the long axis (a geometric accent).
        for (int s : {-1, 1}) {
            const double u0 = s * 0.9 * o.a, u1 = s * 0.66 * o.a;
            cells.push_back({P3(std::min(u0, u1), -0.32 * o.b, 0), P3(std::max(u0, u1), -0.32 * o.b, 0), P3(std::max(u0, u1), 0.32 * o.b, 0),
                             P3(std::min(u0, u1), 0.32 * o.b, 0)});
            tone.push_back(0);
        }
    } else {
        // One panel: the field inside the outline.
        cells.push_back(o.points(1, 96, 0.9));
        tone.push_back(0);
    }
    const bool smooth = pattern != "bars";
    for (size_t k = 0; k < cells.size(); ++k) {
        // The enamel: the cell less its wire.
        std::vector<P3> in;
        P3 cen(0, 0, 0);
        for (const P3& p : cells[k]) cen += p;
        cen = cen / double(cells[k].size());
        for (const P3& p : cells[k]) {
            ON_3dVector d = p - cen;
            const double L = d.Length();
            in.push_back(L > rw ? cen + d * ((L - (champ ? 0 : rw)) / L) : p);
        }
        if (Part* p = slab(c, in, zt - th, zt, "enamel", smooth)) p->colour = tone[k] ? colour2 : colour;
        if (!champ) {
            std::vector<P3> w = cells[k];
            for (auto& p : w) p.z = zt - 0.1;
            wireIn(c, w, rw, "wire", true);
        }
    }
    if (pattern == "lobes" && !champ) {
        // Veins across each window: one flowing line from its root.
        for (const auto& cell : cells) {
            P3 cen(0, 0, 0);
            for (const P3& p : cell) cen += p;
            cen = cen / double(cell.size());
            const P3 far = cell[cell.size() / 3];
            std::vector<P3> vein = {cen + (cen - far) * 0.6, cen, cen + (far - cen) * 0.55, cen + (far - cen) * 0.85 + ON_3dVector(0.2, 0.3, 0)};
            for (auto& p : vein) p.z = zt - 0.05;
            wireIn(c, vein, 0.75 * rw, "wire", false, 0.4 * rw);
        }
    }
    c.top = std::max(c.top, zt);
}

// ---------------------------------------------------------------- form

// ---- planes: flat rectangular planes overlapping off-centre at different heights, one or more in black, a single line of
// small stones along an edge (machine-age modernism).
void mPlanes(Ctx& c, const Json& op)
{
    const Outline& o = c.outline;
    const double h = std::clamp(num(op, "height", 0.7), 0.3, 1.5);
    const std::string black = str(op, "colour", "#16161a");
    const int nBlack = int(num(op, "black", 1));
    const double z0 = c.hasPlate ? c.top : c.baseZ(0) - 0.3;
    struct Rect {
        double u0, v0, u1, v1;
    };
    // In shares of the panel: a long plane across, a tall one overlapping it off to one side, a small square low down.
    const std::vector<Rect> rs = {{-0.95, -0.15, 0.55, 0.62}, {0.12, -0.92, 0.92, 0.38}, {-0.78, -0.82, -0.18, -0.28}, {-0.4, 0.2, 0.05, 0.85}};
    const int n = std::clamp(int(num(op, "count", 3)), 2, 4);
    for (int k = 0; k < n; ++k) {
        const Rect& r = rs[size_t(k)];
        const std::vector<P3> q = {P3(r.u0 * o.a, r.v0 * o.b, 0), P3(r.u1 * o.a, r.v0 * o.b, 0), P3(r.u1 * o.a, r.v1 * o.b, 0), P3(r.u0 * o.a, r.v1 * o.b, 0)};
        const double za = z0 + k * h, zb = z0 + (k + 1) * h;
        Part* p = slab(c, q, za - 0.02, zb, k == 0 ? "plate" : "step", false);
        if (p && k >= n - nBlack) p->colour = black;
    }
    // The line of stones: small round stones in a channel along the second plane's left edge, level with its top.
    const double s = std::clamp(num(op, "size", 1.1), 0.7, 2.5);
    const Rect& r = rs[1];
    const double u = r.u0 * o.a + 0.5 * s + 0.35, zTop = z0 + 2 * h;
    const int count = std::max(2, int(std::floor((r.v1 - r.v0) * o.b / (s + 0.12))) - 1);
    for (int i = 0; i < count; ++i) {
        const double v = r.v0 * o.b + 0.6 * s + i * (s + 0.12);
        GemSpec g = standardGem(GemCut::Round, s);
        c.addGem(g, gemFrame(c, u, v, zTop - 0.1 * s));
    }
    for (double side : {-1.0, 1.0})
        // Card 66E-2: the channel's walls 0.5 wide and down into the plane (0.25 wide and 0.23 high did not cast).
        slab(c, {P3(u + side * (0.5 * s + 0.05), r.v0 * o.b + 0.1, 0), P3(u + side * (0.5 * s + 0.55), r.v0 * o.b + 0.1, 0),
                 P3(u + side * (0.5 * s + 0.55), r.v1 * o.b - 0.1, 0), P3(u + side * (0.5 * s + 0.05), r.v1 * o.b - 0.1, 0)},
             zTop - 0.45, zTop + 0.18, "rim", false);
    c.hasPlate = true;
    c.top = z0 + n * h;
    c.reach = std::max(c.reach, std::max(o.a, o.b));
}

// The surface z over (u, v) of an ellipsoid dome centred at (cu, cv) (radii a, b, height h, foot at z0), and whether it is
// over the dome.
bool onDome(double u, double v, double cu, double cv, double a, double b, double h, double z0, double& z, ON_3dVector& n)
{
    const double x = u - cu, y = v - cv;
    const double q = 1 - (x * x) / (a * a) - (y * y) / (b * b);
    if (q <= 0.02) return false;
    const double s = std::sqrt(q);
    z = z0 + h * s;
    n = ON_3dVector(x / (a * a), y / (b * b), s / h);
    n.Unitize();
    return true;
}

// An ellipsoid whose control points are moved by f (a smooth swelling made asymmetric).
std::unique_ptr<ON_Brep> warpedEllipsoid(const ON_Plane& frame, double a, double b, double h, const std::function<P3(const P3&)>& f)
{
    ON_NurbsSurface ns;
    if (!ON_Sphere(ON_3dPoint::Origin, 1.0).GetNurbForm(ns)) return nullptr;
    ns.Transform(ON_Xform::DiagonalTransformation(a, b, h));
    for (int i = 0; i < ns.CVCount(0); ++i)
        for (int j = 0; j < ns.CVCount(1); ++j) {
            ON_4dPoint q;
            ns.GetCV(i, j, q);
            const double w = q.w;
            const P3 e = f(P3(q.x / w, q.y / w, q.z / w));
            ns.SetCV(i, j, ON_4dPoint(e.x * w, e.y * w, e.z * w, w));
        }
    ON_Xform toFrame;
    toFrame.ChangeBasis(frame, ON_Plane::World_xy);
    ns.Transform(toFrame);
    auto br = std::make_unique<ON_Brep>();
    ON_NurbsSurface* dup = ns.Duplicate();
    if (!br->Create(dup)) {
        delete dup;
        return nullptr;
    }
    return br;
}

// ---- mass: one sculpted volume carries the piece: a swelling pebble (with stones sunk flush in it when asked), a twin
// swell, or a smooth loop with an opening.
void mMass(Ctx& c, const Json& op)
{
    const Outline& o = c.outline;
    const double m = std::min(o.a, o.b);
    const std::string shape = str(op, "shape", "pebble");
    const double h = std::clamp(num(op, "height", 2.5), 0.6, 8.0);
    const double size = std::clamp(num(op, "size", 0.92), 0.4, 1.3);
    // Card 66G: on a band the swell sits 0.1 of its height higher, so less of its lower half is flattened out of the finger
    // (66E-2) and it keeps its depth (Belperron's ring 2.34 mm deep, its style asks 2.4); off a band as before.
    const bool onBand = c.bandRadius > 0 && c.innerRadius > 0;
    const double z0 = (c.hasPlate ? c.top : c.baseZ(0)) - (onBand ? 0.25 : 0.35) * h;
    const double a = size * o.a, b = size * o.b;
    if (shape == "loop") {
        // A smooth closed loop thick on one side and thinning on the other, its opening off-centre.
        ON_NurbsSurface ns;
        const double R = 0.62 * m, r = 0.36 * m;
        if (!ON_Torus(ON_Plane::World_xy, R, r).GetNurbForm(ns)) return c.note("mass: the loop could not be made");
        for (int i = 0; i < ns.CVCount(0); ++i)
            for (int j = 0; j < ns.CVCount(1); ++j) {
                ON_4dPoint q;
                ns.GetCV(i, j, q);
                const double w = q.w;
                P3 e(q.x / w, q.y / w, q.z / w);
                const double ang = std::atan2(e.y, e.x);
                const double fat = 1.0 + 0.45 * std::cos(ang - 0.7);  // thick on one side
                const ON_3dVector rad(std::cos(ang), std::sin(ang), 0);
                const double rr = std::hypot(e.x, e.y);
                const P3 core = P3(0, 0, 0) + rad * R;
                ON_3dVector d = e - core;
                d = ON_3dVector(d.x * fat, d.y * fat, d.z * fat * h / (2 * r) * 1.0);
                (void)rr;
                e = core + d;
                e.x *= a / (R + r) * 1.05, e.y *= b / (R + r) * 1.05;
                e.x += 0.12 * m * std::sin(1.3 * e.y / m);
                ns.SetCV(i, j, ON_4dPoint(e.x * w, e.y * w, e.z * w, w));
            }
        ON_Xform toFrame;
        toFrame.ChangeBasis(c.frameAt(0, 0, (c.hasPlate ? c.top : c.baseZ(0)) + 0.35 * h), ON_Plane::World_xy);
        ns.Transform(toFrame);
        auto br = std::make_unique<ON_Brep>();
        ON_NurbsSurface* dup = ns.Duplicate();
        if (!br->Create(dup)) {
            delete dup;
            return c.note("mass: the loop could not be made");
        }
        c.add(std::move(br), "mass", false);
        c.top = (c.hasPlate ? c.top : c.baseZ(0)) + h;
        c.reach = std::max(c.reach, std::max(a, b) * 1.1);
        return;
    }
    // The pebble: an ellipsoid pushed up towards one side and swollen there, a second smaller swell beside it (twin).
    auto swell = [&](double s) {
        return [s, a, b](const P3& p) {
            P3 q = p;
            const double x = p.x / a, y = p.y / b;
            q.z = p.z > 0 ? p.z * (1 + s * 0.35 * x - 0.15 * y * y) : p.z;
            q.x = p.x * (1 + 0.08 * y);
            return q;
        };
    };
    // Card 66E-2: on a band, the swell's hidden lower half flattened so it stays 0.15 out of the finger (it reached
    // 2.3 mm in); what shows above the band is unchanged.
    const double floorZ = c.bandRadius > 0 && c.innerRadius > 0 ? -(c.bandRadius - c.innerRadius) + 0.15 : -1e300;
    auto keepOut = [&](double hh, const std::function<P3(const P3&)>& f) {
        const double k = floorZ > -1e299 ? std::clamp((z0 - floorZ) / hh, 0.05, 1.0) : 1.0;
        return std::function<P3(const P3&)>([f, k](const P3& q) {
            P3 e = f(q);
            if (e.z < 0) e.z *= k;
            return e;
        });
    };
    c.add(warpedEllipsoid(c.frameAt(0, 0, z0), a, b, h, keepOut(h, swell(1))), "mass", false);
    const bool twin = shape == "twin";
    if (twin) c.add(warpedEllipsoid(c.frameAt(-0.42 * a, -0.38 * b, z0), 0.55 * a, 0.55 * b, 0.82 * h, keepOut(0.82 * h, swell(-1))), "mass", false);
    // Stones sunk flush in the swell, scattered and kept apart, each with a burnished rim.
    const int n = std::clamp(int(num(op, "stones", 0)), 0, 30);
    const double s = std::clamp(num(op, "stone_size", 1.6), 0.8, 6.0);
    std::mt19937 rng(static_cast<unsigned>(num(op, "seed", 4)) + unsigned(c.unit) * 31u);
    dn::UniformReal U(-1, 1);
    std::vector<std::pair<double, double>> at;
    for (int tries = 0; int(at.size()) < n && tries < 800; ++tries) {
        const double u = U(rng) * 0.8 * a, v = U(rng) * 0.8 * b;
        double z;
        ON_3dVector nn;
        if (!onDome(u, v, 0, 0, a, b, h, z0, z, nn) || nn.z < 0.55) continue;
        bool clear = true;
        for (const auto& [x, y] : at) clear = clear && std::hypot(x - u, y - v) > 2.1 * s;
        if (!clear) continue;
        at.push_back({u, v});
        // Its normal from the warped surface: the plain dome's, near enough for a small stone.
        const P3 sp = swell(1)(P3(u, v, z - z0));
        const double zs = z0 + sp.z;
        ON_3dVector zx = nn;
        ON_3dVector xx = ON_CrossProduct(ON_3dVector(0, 1, 0), zx);
        xx.Unitize();
        const ON_3dVector yy = ON_CrossProduct(zx, xx);
        GemSpec g = standardGem(cutNamed(str(op, "cut", "Round"), GemCut::Round), s);
        g.material = str(op, "stone", "Sapphire");
        ON_Plane pf(P3(u, v, zs) - zx * (0.55 * g.crown * g.width), xx, yy);
        pf.Transform(c.toPiece());
        c.addGem(g, pf);
        ON_Plane rp(P3(u, v, zs) - zx * 0.05, xx, yy);
        c.add(torusBrep(rp, 0.5 * s + 0.2, 0.25), "bezel", true);  // card 66E-2: a 0.5 rim (0.26 did not cast)
    }
    c.top = z0 + 1.15 * h;
    c.reach = std::max(c.reach, std::max(a, b));
}

// ---- starburst: straight rods radiating from an off-centre hub, of unequal lengths over more than half a turn, a bead or a
// small stone on each tip, a clump of stones at the hub.
void mStarburst(Ctx& c, const Json& op)
{
    const Outline& o = c.outline;
    const double m = std::min(o.a, o.b), M = std::max(o.a, o.b);
    const int n = std::clamp(int(num(op, "count", 11)), 5, 24);
    const double rr = 0.5 * std::clamp(num(op, "wire", 0.7), 0.55, 1.6);  // card 66E-2: over the casting minimum (66E: wire 0.5, bead 0.4)
    const double spread = num(op, "spread", 250) * kPi / 180;
    const double hu = 0.12 * o.a, hv = -0.08 * o.b;
    const double z = (c.hasPlate ? c.top : c.baseZ(hu)) + 0.5;
    std::mt19937 rng(static_cast<unsigned>(num(op, "seed", 8)) + unsigned(c.unit) * 3u);
    dn::UniformReal U(0, 1);
    const double start = 0.9 + 0.3 * U(rng);
    const double tipStone = num(op, "tip", 1.2);
    for (int i = 0; i < n; ++i) {
        const double th = start + spread * (i + 0.15 * U(rng)) / (n - 1);
        const double L = M * (0.55 + 0.65 * U(rng)) * (i % 3 == 0 ? 1.15 : 1.0);
        const ON_2dVector d(std::cos(th), std::sin(th) * o.b / o.a * 1.15);
        const double len = L;
        const P3 p0(hu + d.x * 0.18 * m, hv + d.y * 0.18 * m, z), p1(hu + d.x * len, hv + d.y * len, z + 0.15 * U(rng));
        c.add(cylinderBrep(p0, p1 - p0, rr * (i % 2 ? 0.75 : 1.0), (p1 - p0).Length()), "rod");
        if (i % 2 == 0 && tipStone > 0) {
            GemSpec g = standardGem(GemCut::Round, tipStone);
            g.material = str(op, "stone", "Diamond");
            const ON_Plane fr = gemFrame(c, p1.x, p1.y, p1.z + 0.35 * tipStone);
            c.addGem(g, fr);
            GemInfo gi{g, fr, 1};
            BezelSettings bs;
            bs.thickness = 0.5;  // card 66E-2: 0.5 (casting)
            bs.height = g.width * (g.pavilion + 0.05);
            if (auto b = bezelSolid(gi, bs)) c.add(std::move(b), "bezel", false);
        } else {
            c.add(sphereBrep(P3(p1.x, p1.y, p1.z), 1.6 * rr), "bead");
        }
        c.reach = std::max(c.reach, std::hypot(p1.x, p1.y) + 1.5);
    }
    // The hub: a small dome with a clump of stones.
    c.add(ellipsoidBrep(c.frameAt(hu, hv, z - 0.2), 0.26 * m, 0.26 * m, 0.9), "head", false);
    const double s = std::clamp(num(op, "size", 0.14 * m), 0.8, 3.0);
    for (int k = 0; k < 6; ++k) {
        const double th = 2 * kPi * k / 6 + 0.3;
        const double r = k == 0 ? 0 : 1.125 * s + 0.12;  // card 66E-2: the ring 0.12 clear of the middle stone (they overlapped)
        GemSpec g = standardGem(GemCut::Round, k == 0 ? 1.25 * s : s);
        g.material = str(op, "hub_stone", "Ruby");
        c.addGem(g, gemFrame(c, hu + r * std::cos(th), hv + r * std::sin(th), z + 0.75 + 0.3 * s));
        if (k == 0) {
            c.hasCentre = true;
            c.centre = g;
            c.centreGirdle = z + 0.75 + 0.3 * s;
        }
    }
    c.top = z + 0.9;
}

// ---- cutouts: free shapes cut from flat sheet, two or three layered on short spacers off one another, holes pierced
// through them; the lower layers darkened.
void mCutouts(Ctx& c, const Json& op)
{
    const Outline& o = c.outline;
    const double m = std::min(o.a, o.b);
    const int n = std::clamp(int(num(op, "count", 3)), 1, 4);
    const double t = std::clamp(num(op, "thickness", 0.9), 0.4, 2.0);
    const double gap = std::clamp(num(op, "gap", 1.0), 0.3, 3.0);
    const std::string dark = str(op, "dark", "oxidised");
    std::mt19937 rng(static_cast<unsigned>(num(op, "seed", 12)) + unsigned(c.unit) * 5u);
    dn::UniformReal U(-1, 1);
    const double z0 = c.hasPlate ? c.top : c.baseZ(0) - 0.4;
    struct L {
        double cu, cv, a, b, rot;
    };
    const std::vector<L> layers = {{-0.08, 0.06, 0.98, 0.9, 0.2}, {0.28, -0.22, 0.62, 0.5, -0.6}, {-0.32, 0.3, 0.38, 0.3, 1.1}, {0.4, 0.42, 0.22, 0.2, 0.0}};
    for (int k = 0; k < n; ++k) {
        const L& l = layers[size_t(k)];
        const double cu = l.cu * o.a, cv = l.cv * o.b, a = l.a * o.a, b = l.b * o.b;
        const auto out = blob(cu, cv, a, b, l.rot, rng, 0.2);
        std::vector<std::vector<P3>> holes;
        if (k < 2) {
            // One or two holes off-centre, kept inside.
            const auto h1 = blob(cu + 0.38 * a * std::cos(l.rot + 2.2), cv + 0.38 * b * std::sin(l.rot + 2.2), 0.22 * std::min(a, b), 0.15 * std::min(a, b),
                                 l.rot + 0.8, rng, 0.1, 40);
            holes.push_back(h1);
            if (k == 0) {
                std::vector<P3> h2;
                const double hx = cu - 0.5 * a * std::cos(l.rot), hy = cv - 0.5 * b * std::sin(l.rot), hr = 0.09 * m;
                for (int i = 0; i < 32; ++i) h2.push_back(P3(hx + hr * std::cos(2 * kPi * i / 32), hy + hr * std::sin(2 * kPi * i / 32), 0));
                holes.push_back(h2);
            }
        }
        const double za = z0 + k * (t + gap);
        Part* p = slab(c, out, za, za + t, "sheet", true, holes);
        if (p && k + 1 < n && !dark.empty() && dark != "none") p->finish = dark;
        if (k > 0) {
            // Spacers down to the layer below: two short posts inside this layer.
            for (double f : {-0.4, 0.35}) {
                const double su = cu + f * a * std::cos(l.rot), sv = cv + f * b * std::sin(l.rot);
                c.add(cylinderBrep(P3(su, sv, za - gap - 0.05), ON_3dVector(0, 0, 1), 0.45, gap + 0.1), "spacer");
            }
        }
    }
    c.hasPlate = true;
    c.top = z0 + n * (t + gap) - gap;
    c.reach = std::max(c.reach, 1.1 * std::max(o.a, o.b));
}

// ---- sweep: broad flat strips sweeping out in big curves well past the base, one a closed free loop, crossing at
// different heights; a second metal on one of them.
void mSweep(Ctx& c, const Json& op)
{
    const Outline& o = c.outline;
    const double w = std::clamp(num(op, "width", 0.28 * std::min(o.a, o.b)), 1.2, 9.0);
    const double t = std::clamp(num(op, "thickness", 1.0), 0.5, 2.0);
    const double out = std::clamp(num(op, "reach", 1.35), 1.0, 1.8);
    const std::string metal2 = str(op, "metal", "Ag925");
    const double z0 = c.hasPlate ? c.top : c.baseZ(0) - 0.4;
    std::mt19937 rng(static_cast<unsigned>(num(op, "seed", 21)) + unsigned(c.unit) * 9u);
    // A closed free loop round the middle: a wide ring of sheet.
    {
        const auto outer = blob(0.05 * o.a, 0, 0.9 * o.a, 0.82 * o.b, 0.15, rng, 0.14);
        std::vector<P3> inner;
        P3 cen(0, 0, 0);
        for (const P3& p : outer) cen += p;
        cen = cen / double(outer.size());
        for (const P3& p : outer) {
            ON_3dVector d = p - cen;
            const double L = d.Length();
            // Wider on one side: the hole sits off-centre.
            const double ang = std::atan2(d.y, d.x);
            const double ww = w * (0.6 + 0.55 * (0.5 + 0.5 * std::cos(ang - 2.4)));
            inner.push_back(cen + d * std::max(0.2, (L - ww) / L));
        }
        slab(c, outer, z0, z0 + t, "sheet", true, {inner});
    }
    // An S-curve strip sweeping out past both ends, over the loop.
    {
        std::vector<P3> line;
        for (int i = 0; i <= 40; ++i) {
            const double s = -1 + 2.0 * i / 40;
            line.push_back(P3(out * o.a * s, 0.55 * o.b * std::sin(2.6 * s + 0.4) - 0.2 * o.b * s, 0));
        }
        const auto outl = stripOutline(line, [&](double q) { return std::max(0.7, w * (0.25 + 0.85 * std::sin(kPi * q))); });  // card 66E-2: ends 0.7 wide at least
        if (Part* p = slab(c, outl, z0 + t - 0.05, z0 + 2 * t, "sheet")) p->metal = findDensity(metalDensities(), metal2) ? metal2 : std::string();
    }
    // A short crescent tail curling off the other way.
    {
        std::vector<P3> line;
        for (int i = 0; i <= 24; ++i) {
            const double s = double(i) / 24;
            const double a0 = -2.2 + 1.9 * s;
            line.push_back(P3(-0.35 * o.a + 0.95 * o.a * std::cos(a0) * (0.7 + 0.5 * s), -0.15 * o.b + 0.95 * o.b * std::sin(a0) * 1.1, 0));
        }
        const auto outl = stripOutline(line, [&](double q) { return std::max(0.7, 0.6 * w * (0.2 + 0.9 * std::sin(kPi * q))); });  // card 66E-2: ends 0.7 wide at least
        slab(c, outl, z0 + t - 0.05, z0 + 2 * t - 0.1, "sheet");
    }
    c.hasPlate = true;
    c.top = z0 + 2 * t;
    c.reach = std::max(c.reach, out * std::max(o.a, o.b) + 0.5);
}

// ---- spirals: one round wire drawn in space: open spirals coiled at each end and a long link between them, the wire's
// ends and the link hammered out flat, little bindings of wire where it crosses.
void mSpirals(Ctx& c, const Json& op)
{
    const Outline& o = c.outline;
    const double m = std::min(o.a, o.b);
    const double rw = 0.5 * std::clamp(num(op, "wire", 1.3), 0.5, 2.5);
    const int count = std::clamp(int(num(op, "count", 2)), 1, 4);
    const double z = (c.hasPlate ? c.top : c.baseZ(0)) + rw;
    // The spirals' centres and sizes (shares of the panel), turning opposite ways.
    struct Sp {
        double cu, cv, R, turns;
        int dir;
    };
    const std::vector<Sp> sp = {{-0.48, 0.12, 0.5, 2.3, 1}, {0.5, -0.16, 0.44, 2.0, -1}, {0.1, 0.62, 0.24, 1.5, 1}, {-0.2, -0.66, 0.22, 1.4, -1}};
    std::vector<std::vector<P3>> coils;
    for (int k = 0; k < count; ++k) {
        const Sp& s = sp[size_t(k)];
        const double R = s.R * m;
        // Turns spaced so the coils clear each other: at least 2.5 wire widths apart.
        const double r0 = 1.5 * rw;
        const double turns = std::clamp((R - r0) / (5.0 * rw), 0.6, s.turns);
        auto pts = spiral(s.cu * o.a, s.cv * o.b, r0, std::max(R, r0 + 2 * rw), turns, 0.4 + k, s.dir, z);
        coils.push_back(pts);
        wireIn(c, pts, rw, "wire");
        // The inner end hammered into a small flat paddle.
        const P3 e0 = pts.front(), e1 = pts[std::min<size_t>(3, pts.size() - 1)];
        ON_3dVector d = e0 - e1;
        d.z = 0;
        d.Unitize();
        slab(c, leaf(e0.x + d.x * 0.8 * rw, e0.y + d.y * 0.8 * rw, 1.6 * rw, 1.05 * rw, std::atan2(d.y, d.x)), z - 0.45 * rw, z + 0.3 * rw, "wire");
    }
    // The link: from the first coil's outer end to the second's, hammered flat in the middle; a binding where it leaves each.
    for (int k = 0; k + 1 < count; ++k) {
        const P3 a = coils[size_t(k)].back(), b = coils[size_t(k + 1)].back();
        const P3 mid = 0.5 * (a + b) + ON_3dVector(0, 0.35 * m * (k % 2 ? -1 : 1), 0);
        std::vector<P3> link = {a, 0.7 * a + 0.3 * mid, mid, 0.3 * mid + 0.7 * b, b};
        for (auto& p : link) p.z = z;
        wireIn(c, link, rw, "wire");
        // The flat: a hammered stretch over the middle of the link.
        auto cv = smoothOpen(link);
        if (cv) {
            const auto pts = evenPoints(*cv, 0.4, 8);
            std::vector<P3> mids(pts.begin() + long(pts.size() * 3 / 10), pts.begin() + long(pts.size() * 7 / 10));
            for (P3& p : mids) p.z = 0;  // the outline in the face; the slab is raised to the wire's height
            if (mids.size() >= 4) slab(c, stripOutline(mids, [&](double q) { return rw * (2.0 + 1.6 * std::sin(kPi * q)); }), z - 0.5 * rw, z + 0.35 * rw, "wire");
            // Bindings: three turns of fine wire round the link near each end.
            for (double f : {0.12, 0.88}) {
                const P3 at = pts[std::min(pts.size() - 1, size_t(f * double(pts.size())))];
                const P3 nx = pts[std::min(pts.size() - 1, size_t(f * double(pts.size())) + 1)];
                ON_3dVector T = nx - at;
                T.Unitize();
                for (int turn = -1; turn <= 1; ++turn) {
                    ON_Plane bp(at + T * (turn * 0.45), T);
                    bp.Transform(c.toPiece());
                    c.add(torusBrep(bp, rw + 0.25, 0.3), "binding", false);  // card 66E-2: a 0.6 binding (0.4 did not cast)
                }
            }
        }
    }
    c.top = z + rw;
    c.reach = std::max(c.reach, 1.05 * std::max(o.a, o.b));
}

// ---- shards: angular slabs of cast metal stacked at odd angles, edges broken, a few fused drips; rough and dark.
void mShards(Ctx& c, const Json& op)
{
    const Outline& o = c.outline;
    const double m = std::min(o.a, o.b);
    const int n = std::clamp(int(num(op, "count", 7)), 3, 14);
    const double t = std::clamp(num(op, "thickness", 1.6), 0.6, 3.5);
    const std::string finish = str(op, "finish", "oxidised");
    std::mt19937 rng(static_cast<unsigned>(num(op, "seed", 17)) + unsigned(c.unit) * 11u);
    dn::UniformReal U(0, 1);
    const double z0 = c.hasPlate ? c.top : c.baseZ(0) - 0.6;
    int placed = 0;
    for (int tries = 0; placed < n && tries < 300; ++tries) {
        const double size = (0.32 + 0.3 * U(rng)) * m;
        const double cu = (2 * U(rng) - 1) * 0.62 * o.a, cv = (2 * U(rng) - 1) * 0.6 * o.b;
        if (!o.inside(cu, cv, 1, 0.4 * size)) continue;
        // A broken convex outline: 4-6 corners at uneven angles and distances.
        const int k = 4 + int(U(rng) * 3);
        std::vector<double> ang;
        for (int i = 0; i < k; ++i) ang.push_back(2 * kPi * (i + 0.6 * U(rng)) / k);
        std::sort(ang.begin(), ang.end());
        std::vector<P3> q;
        for (double a : ang) {
            const double r = size * (0.6 + 0.45 * U(rng));
            q.push_back(P3(r * std::cos(a) * (1.0 + 0.4 * U(rng)), r * std::sin(a), 0));
        }
        auto cvx = polyClosed(q);
        const double th = t * (0.7 + 0.6 * U(rng));
        auto b = plateBrep(*cvx, {}, 0, th);
        if (!b) continue;
        // Tipped at an odd angle, turned, set down overlapping the ones before.
        ON_Xform tilt;
        // (one random number a line: which argument of a call is worked out first differs between systems)
        const double tiltMuch = (8 + 16 * U(rng)) * kPi / 180, tiltWay = U(rng) < 0.5 ? -1 : 1;
        const double tiltBy = tiltMuch * tiltWay;
        const ON_3dVector tiltAxis{std::cos(5 * U(rng)), std::sin(5 * U(rng)), 0};
        tilt.Rotation(tiltBy, tiltAxis, P3(0, 0, 0));
        b->Transform(tilt);
        ON_Xform spin;
        spin.Rotation(2 * kPi * U(rng), ON_3dVector(0, 0, 1), P3(0, 0, 0));
        b->Transform(spin);
        ON_Xform move;
        move = ON_Xform::TranslationTransformation(cu, cv, z0 + 0.35 * placed * t / n * 2.2);
        b->Transform(move);
        if (Part* p = put(c, std::move(b), "shard")) p->finish = finish;
        ++placed;
    }
    // Fused drips between them.
    for (int k = 0; k < n / 2; ++k) {
        const double u = (2 * U(rng) - 1) * 0.7 * o.a, v = (2 * U(rng) - 1) * 0.7 * o.b;
        if (!o.inside(u, v, 1, 0.6)) continue;
        const double up = z0 + t * (0.8 + U(rng));
        const double rx = std::max(0.32, (0.07 + 0.06 * U(rng)) * m);
        const double ry = std::max(0.32, (0.05 + 0.05 * U(rng)) * m);
        const double rz = 0.62 + 0.5 * U(rng);
        if (Part* p = put(c, ellipsoidBrep(c.frameAt(u, v, up), rx, ry, rz), "cast", false))
            p->finish = finish;
    }
    c.hasPlate = true;
    c.top = z0 + 1.9 * t;
    c.reach = std::max(c.reach, std::max(o.a, o.b));
}

// ---- crystal: one big rough crystal (or slice) tipped as found, held by a nest of short textured gold twigs that crawl
// over its edges, more twigs reaching out across the face.
void mCrystal(Ctx& c, const Json& op)
{
    const Outline& o = c.outline;
    const double m = std::min(o.a, o.b);
    const double w = std::clamp(num(op, "size", 0.62 * m), 2.0, 20.0);
    const double len = num(op, "length", 1.45) * w;
    const int nTwigs = std::clamp(int(num(op, "twigs", 22)), 6, 60);
    const double rt = 0.5 * std::clamp(num(op, "wire", 0.75), 0.55, 1.6);  // card 66E-2: over the casting minimum (66E: wire 0.5, bead 0.4)
    std::mt19937 rng(static_cast<unsigned>(num(op, "seed", 2)) + unsigned(c.unit) * 23u);
    dn::UniformReal U(0, 1);
    const double base = c.hasPlate ? c.top : c.baseZ(0);
    // The crystal: a long step cut with a small table and a tall crown, tipped and turned as it was found.
    GemSpec g = standardGem(GemCut::Emerald, w, len);
    g.table = 0.3;
    g.crown = 0.32;
    g.pavilion = 0.3;
    g.material = str(op, "stone", "Tourmaline");
    const double zg = base + 0.55 * g.pavilion * w + 0.4;
    ON_Plane fr = c.frameAt(0, 0, zg);
    fr.Rotate(0.35, fr.zaxis);
    fr.Rotate(0.16, fr.xaxis);
    c.addGem(g, fr);
    c.hasCentre = true;
    c.centre = g;
    c.centreGirdle = zg;
    // Twigs round the girdle: each starts outside the stone low down and ends over its edge.
    const auto outline = gemOutline(g);
    for (int i = 0; i < nTwigs; ++i) {
        const ON_2dPoint q = outline[size_t((i * 7919) % outline.size())];
        ON_3dPoint onRim(q.x, q.y, 0);
        onRim.Transform([&] {
            ON_Xform x;
            x.ChangeBasis(fr, ON_Plane::World_xy);
            return x;
        }());
        // Back to the panel frame.
        ON_Xform toPanel;
        toPanel.ChangeBasis(ON_Plane::World_xy, c.face);
        P3 rimP = toPanel * onRim;
        ON_3dVector out(rimP.x, rimP.y, 0);
        out.Unitize();
        const bool reach = i % 3 == 0;  // every third twig reaches out across the face
        const double L = reach ? (0.2 + 0.18 * U(rng)) * m : (0.08 + 0.08 * U(rng)) * m;
        // Card 66G: each twig's tip stops at the crown's foot just outside the stone (reaching 0.37 in over the crown it
        // pressed on it 0.4: the stone keeps its face, and its share of the front); the collar below joins them all.
        auto rooted = [](P3 q) { return q; };
        const P3 p0 = rooted(rimP + out * L + ON_3dVector(0, 0, -(rimP.z - base) * 0.85));
        const P3 p2 = rimP + out * (0.5 * rt + 0.05) + ON_3dVector(0, 0, 0.12 * g.crown * w);
        const P3 p1 = 0.5 * (p0 + p2) + ON_3dVector{(U(rng) - 0.5) * 0.6, (U(rng) - 0.5) * 0.6, 0.25 * (rimP.z - base)};
        std::vector<P3> pts = reach ? std::vector<P3>{p0, p1, rimP + out * (0.5 * rt + 0.2)} : std::vector<P3>{p0, p1, p2};
        if (reach) pts.insert(pts.begin(), rooted(p0 + out * (0.2 * L) + ON_3dVector{(U(rng) - 0.5) * 0.8, (U(rng) - 0.5) * 0.8, 0}));
        if (Part* p = wireIn(c, pts, rt * (0.75 + 0.5 * U(rng)), "twig", false, rt * 0.55)) p->finish = "hammered";
        // A small knot of metal where twigs fuse.
        if (i % 4 == 1) c.add(sphereBrep(c.at(p1.x, p1.y, p1.z), rt * 1.25), "twig", false);
    }
    // Card 66G: a hammered collar under the girdle, behind the stone, that every twig's tip meets: the nest is one piece
    // and the stone sits on it (hidden behind the stone from the front).
    {
        ON_Xform toPanel;
        toPanel.ChangeBasis(ON_Plane::World_xy, c.face);
        std::vector<P3> ring;
        const double grow = 0.5 * rt + 0.05;
        for (const ON_2dPoint& q : outline) {
            const double r = std::hypot(q.x, q.y);
            const double k = r > 1e-9 ? (r + grow - 0.6 * rt) / r : 1.0;
            ring.push_back(toPanel * fr.PointAt(q.x * k, q.y * k, -0.35));
        }
        if (Part* p = wireIn(c, ring, rt, "twig", true)) p->finish = "hammered";
    }
    c.top = zg + g.crown * w;
    c.reach = std::max(c.reach, 0.6 * len + 0.45 * m);
}

// ---------------------------------------------------------------- surfaces

// ---- chased: low relief chased from the front on a ground of tiny punched rings (fish-roe ground): a flower of low
// petals at the middle and cloud scrolls round it, every motif outlined by a chased line, a raised rim at the edge.
void mChased(Ctx& c, const Json& op)
{
    const Outline& o = c.outline;
    const double m = std::min(o.a, o.b);
    const double h = std::clamp(num(op, "height", 0.4), 0.15, 0.8);
    const double pitch = std::clamp(num(op, "pitch", 0.62), 0.4, 1.2);
    const int petals = std::clamp(int(num(op, "count", 8)), 4, 14);
    const double z0 = c.top - 0.1;
    struct Foot {
        double u, v, a, b, rot;
    };
    std::vector<Foot> feet;
    auto lowDome = [&](double u, double v, double a, double b, double rot, double hh) {
        ON_Plane fr = c.frameAt(u, v, z0);
        fr.Rotate(rot, fr.zaxis);
        c.add(ellipsoidBrep(fr, a, b, hh), "relief", false);
        feet.push_back({u, v, a + 0.15, b + 0.15, rot});
        // The chased outline round its foot.
        std::vector<P3> ring;
        for (int i = 0; i < 48; ++i) {
            const double t = 2 * kPi * i / 48;
            const double x = (a + 0.06) * std::cos(t), y = (b + 0.06) * std::sin(t);
            ring.push_back(P3(u + x * std::cos(rot) - y * std::sin(rot), v + x * std::sin(rot) + y * std::cos(rot), z0 + 0.02));
        }
        wireIn(c, ring, 0.07, "relief", true);
    };
    const double keep = c.hasCentre ? 0.5 * std::max(c.centre.width, c.centre.length) + 0.3 : 0;
    // The flower: petals round a boss.
    const double r0 = std::max(keep, 0.12 * m), plen = 0.16 * m;  // low, small motifs: the ground carries the picture
    if (keep <= 0) lowDome(0, 0, 0.12 * m, 0.12 * m, 0, 1.2 * h);
    for (int i = 0; i < petals; ++i) {
        const double t = 2 * kPi * i / petals;
        const double r = r0 + plen;
        lowDome(r * std::cos(t), r * std::sin(t), plen, std::min(0.48 * plen, 0.4 * 2 * kPi * r / petals), t, h);
    }
    // Cloud scrolls: pairs of curls in the corners, chased as raised lines.
    const int clouds = o.a > 8 ? 4 : 2;
    for (int i = 0; i < clouds; ++i) {
        const double t = 2 * kPi * (i + 0.5) / clouds + kPi / 2;
        const double R = 0.72 * m;
        const double cu = R * std::cos(t) * o.a / m, cv = R * std::sin(t) * o.b / m;
        auto s1 = spiral(cu, cv, 0.1, 0.16 * m, 1.3, t, 1, z0 + 0.12);
        auto s2 = spiral(cu + 0.2 * m * std::cos(t + 1.7), cv + 0.2 * m * std::sin(t + 1.7), 0.1, 0.11 * m, 1.2, t + kPi, -1, z0 + 0.12);
        wireIn(c, s1, 0.13, "relief");
        wireIn(c, s2, 0.12, "relief");
        feet.push_back({cu, cv, 0.2 * m, 0.2 * m, 0});
        feet.push_back({cu + 0.2 * m * std::cos(t + 1.7), cv + 0.2 * m * std::sin(t + 1.7), 0.14 * m, 0.14 * m, 0});
    }
    // The raised rim.
    if (auto cv = o.curve(1, 0.35)) {
        cv->Translate(ON_3dVector(0, 0, z0 + 0.1));
        cv->Transform(c.toPiece());
        c.add(pipeAlong(*cv, 0.2), "relief", false);
    }
    // The fish-roe ground: a punched ring at every point of a close hexagonal grid not under a motif.
    auto under = [&](double u, double v) {
        for (const Foot& f : feet) {
            const double x = (u - f.u) * std::cos(-f.rot) - (v - f.v) * std::sin(-f.rot), y = (u - f.u) * std::sin(-f.rot) + (v - f.v) * std::cos(-f.rot);
            if ((x * x) / (f.a * f.a) + (y * y) / (f.b * f.b) <= 1) return true;
        }
        return keep > 0 && std::hypot(u, v) < keep + 0.2;
    };
    int rings = 0;
    for (int j = -80; j <= 80; ++j)
        for (int i = -80; i <= 80; ++i) {
            const double u = (i + 0.5 * (j & 1)) * pitch, v = j * pitch * 0.866;
            if (std::fabs(u) > o.a || std::fabs(v) > o.b || !o.inside(u, v, 1, 0.75) || under(u, v)) continue;
            // A ring standing just proud of the face (the punch raises a burr round its cup).
            c.add(torusBrep(c.frameAt(u, v, z0 + 0.1 + 0.05 * pitch), 0.32 * pitch, 0.075 * pitch), "punch", false);
            ++rings;
        }
    if (rings == 0) c.note("chased: no room for the ring-punched ground");
    c.top = z0 + h;
}

// ---- cloud_inlay: broad scrolls of gold that swell and taper and end in hooked curls, with fine lines of a second metal
// beside them, all inlaid level in the face (two mirrored pairs).
void mCloudInlay(Ctx& c, const Json& op)
{
    const Outline& o = c.outline;
    const double m = std::min(o.a, o.b);
    const double w = std::clamp(num(op, "width", 0.065 * m), 0.3, 3.5);
    const std::string metal = str(op, "metal", "24K"), metal2 = str(op, "metal2", "Ag999");
    const double z1 = c.top + 0.02, z0 = c.top - 0.3;
    const std::string m1 = findDensity(metalDensities(), metal) ? metal : std::string();
    const std::string m2 = findDensity(metalDensities(), metal2) ? metal2 : std::string();
    // One scroll's centre line (in shares of the panel): it leaves the middle, sweeps round and curls into a hook.
    auto scroll = [&](double sx, double sy) {
        std::vector<P3> pts;
        const int N = 60;
        for (int i = 0; i <= N; ++i) {
            const double t = double(i) / N;
            // It leaves the middle as a long easy sweep and winds into a tight hooked curl in its own quarter of the face:
            // a spiral round the curl's centre whose radius shrinks fast towards the end.
            const double ang = -0.15 * kPi + 2.3 * kPi * t;
            const double r = 0.5 * std::pow(1 - t, 1.3) + 0.06;
            const double cu = 0.42, cv = 0.36;
            pts.push_back(P3(sx * (cu + r * std::cos(ang + kPi)) * o.a, sy * (cv + 0.85 * r * std::sin(ang + kPi)) * o.b, 0));
        }
        return pts;
    };
    for (int sx : {1, -1})
        for (int sy : {1, -1}) {
            const auto line = scroll(sx, sy);
            const auto outl = stripOutline(line, [&](double q) { return w * std::max(0.18, std::sin(kPi * std::min(1.0, 0.25 + 1.05 * q)) * (1.15 - 0.6 * q)); });
            if (Part* p = slab(c, outl, z0, z1, "inlay")) p->metal = m1;
            // The fine line of the second metal running beside it, offset outward.
            std::vector<P3> fine;
            for (size_t i = 0; i + 1 < line.size(); i += 2) {
                ON_3dVector T = line[i + 1] - line[i];
                T.Unitize();
                const ON_3dVector N(-T.y, T.x, 0);
                fine.push_back(line[i] - N * (0.5 * w + 0.45) * (sx * sy) + ON_3dVector(0, 0, z1 - 0.16));
            }
            if (fine.size() > 6) {
                fine.resize(fine.size() * 3 / 4);
                if (Part* p = wireIn(c, fine, 0.14, "inlay")) p->metal = m2;
            }
        }
    // A gold border just inside the edge.
    if (auto cv = o.curve(1, 0.6)) {
        cv->Translate(ON_3dVector(0, 0, z1 - 0.2));
        cv->Transform(c.toPiece());
        if (Part* p = put(c, pipeAlong(*cv, 0.22), "inlay", false)) p->metal = m1;
    }
}

// ---- grain: wood-grain bands over the whole face: the contour lines of a smooth bumpy field drawn in alternate metals,
// level with the face (laminated metals carved and forged flat).
void mGrain(Ctx& c, const Json& op)
{
    const Outline& o = c.outline;
    const double m = std::min(o.a, o.b);
    const double pitch = std::clamp(num(op, "pitch", 0.75), 0.35, 2.0);
    const double rw = 0.5 * std::clamp(num(op, "width", 0.32), 0.15, 0.8);
    const std::string metalA = str(op, "metal", "18KR"), metalB = str(op, "metal2", "Ag925");
    const std::string darkB = str(op, "finish2", "oxidised");
    std::mt19937 rng(static_cast<unsigned>(num(op, "seed", 6)) + unsigned(c.unit) * 13u);
    dn::UniformReal U(-1, 1), P(0.5, 1);
    // The field: a few bumps (eyes) and a slope.
    struct Bump {
        double u, v, s, a;
    };
    std::vector<Bump> bumps;
    for (int k = 0; k < 4; ++k) bumps.push_back({U(rng) * 0.7 * o.a, U(rng) * 0.7 * o.b, P(rng) * 0.45 * m, (k % 2 ? -1 : 1) * P(rng)});
    auto f = [&](double u, double v) {
        double s = 0.35 * u / o.a + 0.18 * std::sin(1.9 * v / o.b + 0.6);
        for (const Bump& b : bumps) s += b.a * std::exp(-((u - b.u) * (u - b.u) + 0.7 * (v - b.v) * (v - b.v)) / (b.s * b.s));
        return s;
    };
    // Sample a grid; the levels spaced so bands come about `pitch` apart on average.
    const double hcell = std::clamp(0.06 * m, 0.08, 0.3);
    const int nu = int(std::ceil(2 * o.a / hcell)) + 1, nv = int(std::ceil(2 * o.b / hcell)) + 1;
    std::vector<double> F(size_t(nu) * size_t(nv));
    std::vector<char> in(size_t(nu) * size_t(nv));
    double fmin = 1e9, fmax = -1e9, grad = 0;
    long gn = 0;
    for (int j = 0; j < nv; ++j)
        for (int i = 0; i < nu; ++i) {
            const double u = -o.a + i * hcell, v = -o.b + j * hcell;
            const size_t ix = size_t(j) * size_t(nu) + size_t(i);
            F[ix] = f(u, v);
            in[ix] = o.inside(u, v, 1, 0.7) ? 1 : 0;
            if (in[ix]) fmin = std::min(fmin, F[ix]), fmax = std::max(fmax, F[ix]);
            if (in[ix] && i > 0 && j > 0) grad += std::hypot(F[ix] - F[ix - 1], F[ix] - F[ix - size_t(nu)]) / hcell, ++gn;
        }
    if (gn == 0 || !(fmax > fmin)) return c.note("grain: no room on the face");
    const double step = pitch * grad / double(gn);
    const double z = c.top - 0.6 * rw;
    int level = 0, lines = 0;
    for (double L = fmin + 0.5 * step; L < fmax; L += step, ++level) {
        // Marching squares: segments where the field crosses L, then chained into lines.
        std::map<long long, std::vector<std::pair<long long, P3>>> adj;
        std::map<long long, P3> where;
        auto edgeKey = [&](int i, int j, int d) { return (static_cast<long long>(j) * nu + i) * 2 + d; };  // d 0: along u, 1: along v
        auto cross = [&](int i0, int j0, int i1, int j1) {
            const double a = F[size_t(j0) * size_t(nu) + size_t(i0)] - L, b = F[size_t(j1) * size_t(nu) + size_t(i1)] - L;
            const double t = a / (a - b);
            return P3(-o.a + (i0 + t * (i1 - i0)) * hcell, -o.b + (j0 + t * (j1 - j0)) * hcell, z);
        };
        for (int j = 0; j + 1 < nv; ++j)
            for (int i = 0; i + 1 < nu; ++i) {
                const size_t a = size_t(j) * size_t(nu) + size_t(i);
                if (!in[a] || !in[a + 1] || !in[a + size_t(nu)] || !in[a + size_t(nu) + 1]) continue;
                std::vector<long long> ks;
                auto test = [&](int i0, int j0, int i1, int j1, long long key) {
                    const double fa = F[size_t(j0) * size_t(nu) + size_t(i0)] - L, fb = F[size_t(j1) * size_t(nu) + size_t(i1)] - L;
                    if ((fa < 0) != (fb < 0)) {
                        ks.push_back(key);
                        where[key] = cross(i0, j0, i1, j1);
                    }
                };
                test(i, j, i + 1, j, edgeKey(i, j, 0));
                test(i, j + 1, i + 1, j + 1, edgeKey(i, j + 1, 0));
                test(i, j, i, j + 1, edgeKey(i, j, 1));
                test(i + 1, j, i + 1, j + 1, edgeKey(i + 1, j, 1));
                if (ks.size() == 2) {
                    adj[ks[0]].push_back({ks[1], where[ks[1]]});
                    adj[ks[1]].push_back({ks[0], where[ks[0]]});
                }
            }
        std::set<long long> used;
        for (const auto& [start, nb] : adj) {
            if (used.count(start)) continue;
            // Walk to one end (or round a loop), then collect.
            long long cur = start, prev = -1;
            for (int guard = 0; guard < 100000; ++guard) {
                const auto& v = adj[cur];
                long long next = -1;
                for (const auto& [k, p] : v)
                    if (k != prev) next = k;
                if (v.size() < 2 || next == start) break;
                prev = cur, cur = next;
            }
            std::vector<P3> chain;
            long long a = cur, b = -1;
            bool closed = false;
            for (int guard = 0; guard < 100000; ++guard) {
                used.insert(a);
                chain.push_back(where[a]);
                long long next = -1;
                for (const auto& [k, p] : adj[a])
                    if (k != b && !used.count(k)) next = k;
                if (next < 0) {
                    for (const auto& [k, p] : adj[a])
                        if (k != b && k == cur && chain.size() > 3) closed = true;
                    break;
                }
                b = a, a = next;
            }
            // Thin out to a point every ~0.35 mm and draw it.
            std::vector<P3> pts;
            for (const P3& p : chain)
                if (pts.empty() || p.DistanceTo(pts.back()) > 0.35) pts.push_back(p);
            if (pts.size() < 4) continue;
            if (Part* p = wireIn(c, pts, rw, "inlay", closed && pts.size() > 5)) {
                if (level % 2 == 0) p->metal = findDensity(metalDensities(), metalA) ? metalA : std::string();
                else {
                    p->metal = findDensity(metalDensities(), metalB) ? metalB : std::string();
                    p->finish = darkB;
                }
                ++lines;
            }
        }
    }
    if (lines == 0) c.note("grain: no bands drawn");
}

// ---- dots: rows of small dots pushed up from behind: along the edge and in rings round the middle.
void mDots(Ctx& c, const Json& op)
{
    const Outline& o = c.outline;
    const double m = std::min(o.a, o.b);
    const double d = std::clamp(num(op, "size", 0.8), 0.3, 2.0);
    const double h = std::clamp(num(op, "height", 0.35), 0.1, 1.0);
    const int rows = std::clamp(int(num(op, "rows", 2)), 1, 4);
    const double z0 = c.top - 0.08;
    auto dot = [&](double u, double v, double s) { c.add(ellipsoidBrep(c.frameAt(u, v, z0), 0.5 * s, 0.5 * s, h * s / d), "relief", false); };
    for (int r = 0; r < rows; ++r)
        if (auto cv = o.curve(1, 0.7 * d + r * 1.35 * d))
            for (const P3& p : evenPoints(*cv, 1.3 * d, 8)) dot(p.x, p.y, d);
    // Rings round the middle, and a boss.
    const double keep = c.hasCentre ? 0.5 * std::max(c.centre.width, c.centre.length) + 0.5 : 0;
    for (double R : {0.52 * m, 0.34 * m}) {
        if (R < keep + d) continue;
        std::vector<P3> ring;
        for (int i = 0; i < 64; ++i) ring.push_back(P3(R * std::cos(2 * kPi * i / 64) * o.a / m, R * std::sin(2 * kPi * i / 64) * o.b / m, 0));
        if (auto cv = smoothClosed(ring))
            for (const P3& p : evenPoints(*cv, 1.3 * 0.8 * d, 8)) dot(p.x, p.y, 0.8 * d);
    }
    if (keep <= 0) dot(0, 0, std::min(0.3 * m, 4.0));
    c.top += 0.5 * h;
}

// ---- threads: a solid boss covered in thick cast threads: a spiral at the top, a ring of small spirals round it,
// concentric rings and a rope of short slanting threads round the foot.
void mThreads(Ctx& c, const Json& op)
{
    const Outline& o = c.outline;
    const double m = std::min(o.a, o.b);
    const double rw = 0.5 * std::clamp(num(op, "wire", 0.9), 0.55, 1.6);  // card 66E-2: over the casting minimum (66E: wire 0.5, bead 0.4)
    const double h = std::clamp(num(op, "height", 0.3 * m), 0.6, 6.0);
    const double ra = 0.9 * o.a, rb = 0.9 * o.b;
    const double z0 = c.top - 0.2;
    c.add(ellipsoidBrep(c.frameAt(0, 0, z0), ra, rb, h), "relief", false);
    auto on = [&](double u, double v) {
        double z;
        ON_3dVector n;
        if (!onDome(u, v, 0, 0, ra, rb, h, z0, z, n)) z = z0;
        return P3(u, v, z + 0.8 * rw);  // card 66E-2: sitting on the boss (sunk 45 % the thread read as a 0.28 wire)
    };
    auto lay = [&](const std::vector<P3>& flat, bool closed) {
        std::vector<P3> pts;
        for (const P3& p : flat) pts.push_back(on(p.x, p.y));
        wireIn(c, pts, rw, "wire", closed);
    };
    // The top spiral.
    // Card 66E-2: the coil opens 1.6 wires out and its turns stay a wire and a bit apart (on a small piece fewer turns): tighter,
    // its turns ran into each other and read as a 0.3 mm wire.
    // Card 66G: turns 2 wires apart (2.3 left the threads under the wire share Akan work is known by; a wire's width of gap
    // still casts apart).
    auto turnsFor = [&](double r0, double r1, double most) { return std::clamp((r1 - r0) / (2.0 * 2 * rw), 0.6, most); };
    lay(spiral(0, 0, 1.6 * rw, 0.3 * m, turnsFor(1.6 * rw, 0.3 * m, 2.2), 0, 1, 0), false);
    // Small spirals round it.
    const int n = std::clamp(int(num(op, "count", 7)), 3, 14);
    for (int i = 0; i < n; ++i) {
        const double t = 2 * kPi * i / n;
        const double R = 0.58 * m;
        lay(spiral(R * std::cos(t) * o.a / m, R * std::sin(t) * o.b / m, 1.6 * rw, std::max(0.17 * m, 3.2 * rw), turnsFor(1.6 * rw, std::max(0.17 * m, 3.2 * rw), 1.6), t, (i % 2) ? 1 : -1, 0), false);
    }
    // Rings: one between the spirals' bands and one at the foot.
    for (double R : {0.38 * m, 0.8 * m}) {
        std::vector<P3> ring;
        for (int i = 0; i < 96; ++i) ring.push_back(P3(R * std::cos(2 * kPi * i / 96) * o.a / m, R * std::sin(2 * kPi * i / 96) * o.b / m, 0));
        lay(ring, true);
    }
    // A rope round the foot: short slanting threads side by side.
    const double Rf = 0.9 * m;
    const int k = std::max(12, int(2 * kPi * Rf / (2.4 * rw)));
    for (int i = 0; i < k; ++i) {
        const double t = 2 * kPi * i / k;
        const double t1 = t + 1.6 * rw / Rf;
        std::vector<P3> s = {on(0.86 * m * std::cos(t) * o.a / m, 0.86 * m * std::sin(t) * o.b / m), on(0.95 * m * std::cos(t1) * o.a / m, 0.95 * m * std::sin(t1) * o.b / m)};
        s.insert(s.begin() + 1, 0.5 * (s[0] + s[1]) + ON_3dVector(0, 0, 0.2 * rw));
        wireIn(c, s, 0.85 * rw, "wire");
    }
    c.top = z0 + h + rw;
}

// ---- grain_lines: granules laid in single lines: along the edge, in rings round the middle, as a zigzag band or as spokes.
void mGrainLines(Ctx& c, const Json& op)
{
    const Outline& o = c.outline;
    const double m = std::min(o.a, o.b);
    const double d = std::clamp(num(op, "bead", 0.45), 0.2, 1.2);  // card 66E-2: laid out as drawn; beads floored where made
    const std::string pattern = str(op, "pattern", "edge");
    // Card 66G: by hand the granules are laid down among the wire scrolls (their middles at the wires' middle height),
    // fused to the wires and the sheet under them; over the wire tops half of them stood free and needed a bar each.
    // Without wires, on the sheet the granules before were laid on (Etruscan revival's lines stood on the first granules'
    // tops, 200 and more of them on bars).
    const double z = c.hand && c.wireTop > 0 ? c.top - c.wireTop - 0.18 * d : c.hand && c.granulesOn > -1e299 ? c.granulesOn : c.top;
    const double keep = c.hasCentre ? 0.5 * std::max(c.centre.width, c.centre.length) + 0.5 : 0;
    auto ringAt = [&](double s) {
        if (auto cv = o.curve(s, 0.6 * d)) beadsAlong(c, *cv, d, z, "bead", 1.06);
    };
    if (pattern == "edge" || pattern == "both") ringAt(1);
    if (pattern == "rope") {
        // A rope border: short slanting lengths of wire side by side round the edge, two rows twisting opposite ways
        // (reads as two twisted wires laid together; quick to make).
        const double w = std::clamp(num(op, "wire", 0.5), 0.25, 1.2);
        for (int row = 0; row < 2; ++row) {
            auto cv = o.curve(1, 0.6 * w + row * 1.05 * w);
            if (!cv) continue;
            const auto pts = evenPoints(*cv, 0.85 * w, 12);
            for (size_t i = 0; i < pts.size(); ++i) {
                ON_3dVector T = pts[(i + 1) % pts.size()] - pts[i];
                T.z = 0;
                T.Unitize();
                const ON_3dVector N(-T.y, T.x, 0);
                const double s = row == 0 ? 1 : -1;
                const P3 a = pts[i] - T * (0.55 * w) - N * (s * 0.42 * w), b = pts[i] + T * (0.55 * w) + N * (s * 0.42 * w);
                // Each twist a short slanting rod with round ends (rods are quick; a pipe a twist is not).
                const P3 a3(a.x, a.y, z + 0.4 * w), b3(b.x, b.y, z + 0.4 * w);
                c.add(cylinderBrep(a3, b3 - a3, std::max(0.4 * w, c.least(0.28, 0.1)), (b3 - a3).Length()), "wire");  // card 66E-2: rods 0.56 across at least
            }
        }
        c.top += w;
        return;
    }
    if ((pattern == "rings" || pattern == "both") && c.hand && c.wireTop > 0 && (c.frameInset > 0 || !c.wireRings.empty())) {
        // Card 66G: by hand the rings of granules run along the wires they are fused to: the inner frame wire and the
        // scroll field's plain ring wires (at 0.72 and 0.42 of the field most of them hung over the open work).
        if (c.frameInset > 0)
            if (auto cv = o.curve(1, c.frameInset)) beadsAlong(c, *cv, d, z, "bead", 1.06);
        for (double R : c.wireRings) {
            if (R < keep + d) continue;
            std::vector<P3> pts;
            for (int i = 0; i < 64; ++i) {
                const double th = 2 * kPi * i / 64;
                pts.push_back(P3(R * std::cos(th) * o.a / m, R * std::sin(th) * o.b / m, 0));
            }
            if (auto cv = smoothClosed(pts)) beadsAlong(c, *cv, d, z, "bead", 1.06);
        }
        // A granule in the eye of every scroll, touching its first turn.
        for (const auto& [u, v] : c.scrollCentres) c.add(sphereBrep(c.at(u, v, z + 0.18 * d), 0.5 * d), "bead", false);
    } else if (pattern == "rings" || pattern == "both") {
        for (double s : {0.72, 0.42})
            if (s * m > keep + d) ringAt(s);
    }
    if (pattern == "zigzag") {
        // A band of triangles drawn in single lines of granules between two rings.
        const double R0 = std::max(keep + d, 0.45 * m), R1 = 0.8 * m;
        const int n = std::max(6, int(2 * kPi * R0 / (2.2 * (R1 - R0))));
        std::vector<P3> zig;
        for (int i = 0; i <= 2 * n; ++i) {
            const double t = kPi * i / n;
            const double R = i % 2 ? R1 : R0;
            zig.push_back(P3(R * std::cos(t) * o.a / m, R * std::sin(t) * o.b / m, 0));
        }
        for (size_t i = 0; i + 1 < zig.size(); ++i) {
            const ON_3dVector dd = zig[i + 1] - zig[i];
            const int k = std::max(1, int(dd.Length() / (1.06 * d)));
            for (int j = 0; j < k; ++j) {
                const P3 p = zig[i] + dd * (double(j) / k);
                c.add(sphereBrep(c.at(p.x, p.y, z + 0.18 * d), std::max(0.5 * d, c.least(0.225, 0.1))), "bead", false);
            }
        }
        ringAt(0.45 * m > keep + d ? 0.45 : 0.9);
    }
    if (c.hand && (c.wireTop > 0 || c.granulesOn > -1e299)) c.top = std::max(c.top, z + 0.68 * d);  // card 66G: laid down among the work
    else c.top += 0.6 * d;
}

// ---- fringe: drops hung along the bottom on little rings: pearls, flat spangles that move, or small amphora-shaped
// drops.
void mFringe(Ctx& c, const Json& op)
{
    if (c.piece == "ring") return c.note("fringe: nothing hangs from a ring (pendant, earrings, bangle)");
    const Outline& o = c.outline;
    const std::string kind = str(op, "hang", "pearl");
    const double s = std::clamp(num(op, "size", 1.6), 0.6, 6.0);
    const int n = std::clamp(int(num(op, "count", 7)), 1, 30);
    const double span = num(op, "across", 0.7);  // the share of the lower half of the outline the fringe runs along
    const double z = c.hasPlate ? c.plateBottom * 0.5 : c.top - 0.2;
    for (int i = 0; i < n; ++i) {
        // Along the bottom (down the face's u axis is down when the piece hangs).
        const double t = kPi + (n == 1 ? 0 : span * kPi * (double(i) / (n - 1) - 0.5));
        P3 e(o.a * std::cos(t), o.b * std::sin(t), 0);
        // Out to the outline exactly (the outline's own shape), by stepping out from the middle.
        for (double k = 0.6; k < 1.4; k += 0.01)
            if (!o.inside(e.x * k, e.y * k)) {
                e = P3(e.x * (k - 0.01), e.y * (k - 0.01), 0);
                break;
            }
        // The ring through the edge, standing across it.
        const double ringR = 0.55 + 0.1 * s;
        ON_Plane rp(c.at(e.x - 0.3, e.y, z), c.face.yaxis, c.face.zaxis);
        c.add(torusBrep(rp, ringR, c.least(0.28, 0.16)), "loop", false);  // card 66E-2: a 0.56 wire (casting; 66G: by hand 0.32)
        const double drop = (i % 2 ? 1.0 : 0.82) * s;
        const double hu = e.x - 0.3 - ringR - 0.5 * drop - 0.1;
        if (kind == "pearl") {
            if (Part* p = put(c, sphereBrep(c.at(hu, e.y, z), 0.5 * drop), "pearl", false)) p->colour = "#efe9df";
            c.add(ellipsoidBrep(c.frameAt(hu + 0.45 * drop, e.y, z), 0.12 * drop + 0.2, 0.2 * drop, 0.2 * drop), "cap", false);
        } else if (kind == "disc") {
            ON_Plane dp = c.frameAt(hu - 0.1 * drop, e.y, z - 0.1);
            c.add(cylinderBrep(dp.origin, dp.zaxis, 0.5 * drop * 1.15, c.least(0.62, 0.25)), "spangle", false);  // card 66E-2: 0.62 thick (0.25 did not cast)
        } else {
            // An amphora: a body, a narrow neck under the ring, a knob at the bottom.
            c.add(ellipsoidBrep(c.frameAt(hu - 0.15 * drop, e.y, z), 0.62 * drop, 0.36 * drop, 0.36 * drop), "drop", false);
            c.add(cylinderBrep(c.at(hu + 0.25 * drop, e.y, z), c.face.xaxis, std::max(0.32, 0.14 * drop), 0.35 * drop), "drop", false);  // card 66E-2: a neck 0.64 at least
            c.add(sphereBrep(c.at(hu - 0.82 * drop, e.y, z), 0.13 * drop + 0.1), "bead", false);
        }
        c.reach = std::max(c.reach, std::hypot(hu - drop, e.y) + 0.5);
    }
}

}  // namespace

void addStyleMoves(std::vector<std::pair<std::string, MoveFn>>& t)
{
    auto reg = [&](const std::string& name, MoveFn fn) {
        for (auto& e : t)
            if (e.first == name) {
                e.second = fn;
                return;
            }
        t.push_back({name, fn});
    };
    reg("collets", mCollets);
    reg("foil_set", mFoilSet);
    reg("star_set", mStarSet);
    reg("festoon", mFestoon);
    reg("enamel", mEnamel);
    reg("planes", mPlanes);
    reg("mass", mMass);
    reg("starburst", mStarburst);
    reg("cutouts", mCutouts);
    reg("sweep", mSweep);
    reg("spirals", mSpirals);
    reg("shards", mShards);
    reg("crystal", mCrystal);
    reg("chased", mChased);
    reg("cloud_inlay", mCloudInlay);
    reg("grain", mGrain);
    reg("dots", mDots);
    reg("threads", mThreads);
    reg("grain_lines", mGrainLines);
    reg("fringe", mFringe);
}

}  // namespace dn::jewelry::craft

namespace dn::jewelry::moves {

void addStyleMoveInfo(std::vector<Info>& v)
{
    auto add = [&](const char* name, const char* group, const char* what, const char* whatZh, const char* params, const char* where = "all four") {
        Info i;
        i.name = name, i.group = group, i.what = what, i.whatZh = whatZh, i.params = params, i.where = where, i.craft = true;
        v.push_back(std::move(i));
    };
    add("collets", "setting", "Stones in closed-back cups with crimped rims, as a cluster, a flower spray on stems, a border or a row; rose cuts by default.",
        "背面封闭、杯口压齿的杯镶：一簇、一枝花（带枝和叶）、一圈或一排；默认玫瑰切。",
        "pattern cluster|spray|border|row, cut rose|Cushion|Round|Oval..., size 1-6 mm or share 0.2-0.5, ratio 0.4-0.8 (ring stones), rim 0.2-0.6 mm, crimp 0|1, stone");
    add("foil_set", "setting", "Flat stones bedded in gold, each held by a rim of pressed foil level with it: a lotus or rosette mosaic, a grid, or a few large irregular slices in raised collars.",
        "平石埋在金里，每颗由压紧的金箔边齐平固定：莲花或团花马赛克、方格，或几块大的不规则片石坐在凸起的金领里。",
        "pattern lotus|rosette|grid|slices, size 1-14 mm, count 5-16, ratio 0.3-0.6 (slices), rim 0.3-1.2 mm, raised 0-0.6 mm, stone, stone2, stone3");
    add("star_set", "setting", "Small stones sunk level in the metal, a star of engraved rays round each (gypsy setting).", "星镶：小石平嵌在金属里，每颗周围刻一圈星芒。",
        "size 0.8-3 mm, rays 4-12, where ring|row|scatter, count 1-30, radius 0.5-0.95, height (on a single dome of that height)");
    add("festoon", "setting", "Garland swags of fine wire looping between points round the middle, small stones along each, a bow at each point.",
        "花环垂饰：细丝在中间一圈的挂点之间垂成弧，弧上一排小石，挂点上一个小蝴蝶结。", "count 3-16, wire 0.3-0.6 mm, radius 0.5-0.8, sag 0.15-0.45, bead 0-1.4 mm (the small stones; 0 none)");
    add("enamel", "surface", "Fields of coloured enamel: cloisonne cells drawn in wire, plique windows in an open frame, champleve sunk level, or a tint over parts made.",
        "珐琅色面：掐丝格（内填）、空窗珐琅、錾胎（平嵌），或给已做的零件上色。",
        "mode cloisonne|plique|champleve|tint, pattern petals|lobes|bars|panel, colour #rrggbb, colour2, count, wire 0.2-0.6 mm, parts (tint)");
    add("planes", "form", "Flat rectangular planes overlapping off-centre at different heights, one or more in black, a single line of small stones along an edge.",
        "平面：长方的平面偏心交叠、高低不同，一块或几块是黑色，一道小石沿一边排成线。", "count 2-4, height 0.4-1.2 mm, black 0-2, colour, size 0.8-2 mm (the line's stones)");
    add("mass", "form", "One sculpted volume carries the piece: a swelling pebble (stones sunk flush in it when asked), a twin swell, or a smooth loop with an opening.",
        "体积：一个雕塑般的体积撑起整件：鼓起的卵石（可平嵌石头）、双鼓，或带开口的光滑圈。",
        "shape pebble|twin|loop, height 1-8 mm, size 0.6-1.2, stones 0-30, stone_size 0.8-4 mm, stone, cut");
    add("starburst", "form", "Straight rods radiating from an off-centre hub, unequal and over more than half a turn, a stone or a bead on each tip, a clump of stones at the hub.",
        "星爆：从偏心的中心放射出长短不一的直杆，超过半圈，杆头一颗石或一颗珠，中心一簇石。",
        "count 5-24, wire 0.5-1.4 mm, spread 180-330 deg, tip 0-2 mm, size 0.8-3 mm (hub stones), stone, hub_stone");
    add("cutouts", "form", "Free shapes cut from flat sheet, layered on short spacers off one another, pierced through; the lower layers darkened.",
        "剪片：平片剪出的自由形，用短垫柱错开叠起，开洞；下层发黑。", "count 1-4, thickness 0.6-1.5 mm, gap 0.5-2 mm, dark oxidised|none");
    add("sweep", "form", "Broad flat strips sweeping in big curves well past the base, one a free closed loop, crossing at different heights, one in a second metal.",
        "扫带：宽平的金属带扫成大弧、远伸出底面，一条是自由的闭合圈，在不同高度交叉，一条换另一种金属。", "width 2-8 mm, thickness 0.6-1.5 mm, reach 1.1-1.7, metal");
    add("spirals", "form", "One round wire drawn in space: open spirals at each end and a link between them, the ends and the link hammered flat, bound with fine wire.",
        "螺旋丝：一根圆丝在空间里画线：两头绕成开口螺旋，中间相连，丝头和连接处捶扁，用细丝缠住。", "count 1-4, wire 0.8-2 mm");
    add("shards", "form", "Angular slabs of cast metal stacked at odd angles, edges broken, a few fused drips; rough and dark.",
        "碎片：铸造的有棱角的厚片乱角度叠起，边是断的，几滴熔接的金属；粗糙发暗。", "count 4-12, thickness 1-3 mm, finish oxidised|sandblast|matte, seed");
    add("crystal", "stones", "One big rough crystal tipped as found, held by a nest of short textured gold twigs crawling over its edges, more twigs reaching out.",
        "原晶：一大块原晶照原样斜放，被一窝有肌理的短金枝托住，金枝爬过它的边，还有枝伸向四周。", "size 3-16 mm, length 1-2 (of the width), twigs 8-40, wire 0.6-1.4 mm, stone");
    add("chased", "surface", "Low relief chased from the front on a ground of tiny punched rings (fish-roe ground): a flower of low petals and cloud curls, each outlined, a raised rim.",
        "錾花：从正面錾出的浅浮雕，底是一粒粒錾出的小圈（鱼子地）：低的花瓣和云纹，都有勾线，边上一道凸边。", "height 0.2-0.6 mm, pitch 0.5-1 mm (the rings), count 5-12 (petals)");
    add("cloud_inlay", "surface", "Broad scrolls of gold that swell and taper and end in hooked curls, fine lines of a second metal beside them, all inlaid level (two mirrored pairs).",
        "云气纹嵌：宽而由粗到细、收成钩卷的金卷云，旁边一道另一种金属的细线，全部平嵌（两对镜像）。", "width 0.6-3 mm, metal (the scrolls), metal2 (the fine lines)");
    add("grain", "surface", "Wood-grain bands over the whole face: contour lines of a bumpy field in alternate metals, level with the face (laminated metals carved and forged).",
        "木纹：整个面上的木纹带：起伏场的等高线用交替的金属做，和面齐平（叠层金属雕后锻平）。", "pitch 0.4-1.5 mm, width 0.2-0.6 mm, metal, metal2, finish2, seed");
    add("dots", "surface", "Rows of small dots pushed up from behind along the edge and in rings, a boss in the middle.", "顶点：背面顶起的小点沿边成排、成圈，中间一个鼓包。",
        "size 0.4-1.5 mm, height 0.15-0.6 mm, rows 1-3");
    add("threads", "surface", "A solid boss covered in thick cast threads: a spiral at the top, small spirals round it, rings and a rope of slanting threads at the foot.",
        "铸线：实心圆鼓上布满粗的铸线：顶上一个螺旋，周围一圈小螺旋，同心圈，底部一圈斜线组成的绳纹。", "wire 0.6-1.4 mm, height 1-5 mm, count 4-10 (small spirals)");
    add("grain_lines", "surface", "Granules laid in single lines: along the edge, in rings round the middle, or as a zigzag band; or a rope border of twisted wire.", "单行金珠：沿边、绕中间成圈，或成锯齿带。",
        "bead 0.3-0.8 mm, pattern edge|rings|both|zigzag|rope, wire 0.3-1 mm (rope)");
    add("fringe", "piece", "Drops hung along the bottom on little rings: pearls, flat spangles that move, or small amphora-shaped drops.",
        "流苏：底边用小圈挂一排坠：珍珠、会动的亮片，或小双耳瓶形的坠。", "hang pearl|disc|amphora, size 0.8-5 mm, count 1-20, across 0.3-1", "pendant, earrings, bangle");
}

}  // namespace dn::jewelry::moves

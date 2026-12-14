// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 65B: the style moves on the roof, and the pieces standing with the building (service towers, a ramp) and the
// steps the plan moves leave for the building (an atrium's glass roof, a cloister's gallery, an arcade's piers and
// arches) (StyleMoves.h). Roof pieces go on the roof's storey (the storey count), as Building Rules puts its own.
#include <algorithm>
#include <cmath>

#include "core/arch/MassOps.h"
#include "core/arch/StyleMovesImpl.h"

namespace dn::arch::moves::impl {

namespace {

using dn::form::MoveContext;
using dn::form::MoveKind;

int storeyCount(const Work& w) { return w.base ? int(w.base->storeys.size()) : 0; }
const bld::Storey& storeyAt(const Work& w, int i) { return w.base->storeys[size_t(i)]; }
ON_2dVector facingOf(const Work& w) { return w.in ? w.in->facing : ON_2dVector(0, 0); }

// The roof slab's top (flat roofs), the eaves' height (the top storey's wall top).
double roofTop(const Work& w) { return topOf(w) + w.rules.slab * w.m; }
bool pitched(const Work& w)
{
    const std::string r = w.rules.roof;
    return !r.empty() && r != "flat";
}

// The roof's own pieces (Building Rules': the roof skin, parapets, railings, cornices, eaves, tiles, a form's) taken off,
// what the style moves made on the roof kept.
int clearRoof(Work& w)
{
    static const std::set<std::string> mine{"lattice", "eave", "folded", "sawtooth", "roof slab", "garden", "pergola", "dome", "pediment", "skylight", "gallery"};
    int n = 0;
    std::vector<std::shared_ptr<const bld::Piece>> kept;
    for (const auto& p : w.pieces) {
        if (p && p->part == bld::Part::Roof && !mine.count(p->kind) && p->kind.rfind("form ", 0) != 0) {  // a form's own skins stay
            ++n;
            continue;
        }
        kept.push_back(p);
    }
    w.pieces = std::move(kept);
    return n;
}

dn::urban::Obb topBox(const Work& w) { return boxOf(storeyAt(w, storeyCount(w) - 1).plan); }
ON_2dVector across(const dn::urban::Obb& b) { return ON_2dVector(-b.u.y, b.u.x); }
ON_3dVector v3(const ON_2dVector& v) { return ON_3dVector(v.x, v.y, 0); }

// A profile in the vertical plane along `dir` through `origin` (2D: along dir, up) pushed `width` along `side`.
void profileAlong(ON_Brep& b, const ON_3dPoint& origin, const ON_2dVector& dir, const Ring& prof, const ON_2dVector& side, double width)
{
    ON_Plane pl(origin, v3(dir), ON_3dVector::ZAxis);
    Ring q = prof;
    if (dn::urban::signedArea(q) < 0) std::reverse(q.begin(), q.end());
    bld::appendPrism(b, pl, q, {}, v3(side) * width);
}

Did foldedRoof(const MoveContext& c, Work& w, std::vector<std::string>& notes)
{
    const Json& mv = *c.move;
    const double m = w.m;
    const int folds = int(value(mv, "folds", 4, 2, 12));
    const double rise = metres(mv, "rise", 2.4, 0.5, 8, m), ov = metres(mv, "overhang", 0.6, 0, 3, m), th = metres(mv, "thickness", 0.3, 0.1, 0.8, m);
    const double skew = value(mv, "skew", 0.25, 0, 0.8);
    const bool alongLong = word(mv, "axis", "long") == "long";
    clearRoof(w);
    dn::urban::Obb b = topBox(w);
    if (storeyAt(w, storeyCount(w) - 1).plan.outer.size() > 8) notes.push_back("made over the top plan's box (the plan is not a rectangle)");
    ON_2dVector dir = alongLong ? b.u : across(b), side = alongLong ? across(b) : b.u;
    const double half = (alongLong ? b.hu : b.hv) + ov, depth = (alongLong ? b.hv : b.hu) + ov;
    const double z0 = topOf(w);
    // the zigzag along dir: low and high points alternate, the highs pushed off the middle by skew
    Ring top;
    const int pts = 2 * folds + 1;
    for (int k = 0; k <= pts - 1; ++k) {
        double u = -half + 2 * half * k / (pts - 1);
        if (k % 2 == 1) u += skew * (2 * half / (pts - 1)) * ((k / 2) % 2 ? -0.6 : 0.6);
        const double z = (k % 2 == 1) ? rise : rise * 0.12 * ((k / 2) % 3);
        top.push_back(Pt(u + half, z));
    }
    Ring prof = top;
    for (auto it = top.rbegin(); it != top.rend(); ++it) prof.push_back(Pt(it->x, it->y - th));
    for (Pt& p : prof) p.y += w.rules.slab * m;
    const Pt o2 = b.c - dir * half - side * depth;
    auto* roof = ON_Brep::New();
    profileAlong(*roof, ON_3dPoint(o2.x, o2.y, z0), dir, prof, side, 2 * depth);
    add(w, bld::Part::Roof, storeyCount(w), "folded", roof);
    // the ends closed under the folds: walls in the plan's end lines
    auto* ends = ON_Brep::New();
    const double hd = alongLong ? b.hv : b.hu, hh = alongLong ? b.hu : b.hv;
    for (int sgn : {-1, 1}) {
        Ring fill;
        for (const Pt& p : top) {
            const double u = p.x - half;
            if (u < -hh || u > hh) continue;
            fill.push_back(Pt(u + hh, p.y + w.rules.slab * m - th));
        }
        if (fill.size() < 2) continue;
        fill.push_back(Pt(fill.back().x, 0));
        fill.push_back(Pt(fill.front().x, 0));
        const double t = std::max(0.2 * m, w.rules.wall * m);
        const Pt o = b.c - dir * hh + side * (sgn * hd - (sgn > 0 ? t : 0));
        profileAlong(*ends, ON_3dPoint(o.x, o.y, z0), dir, fill, side, t);
    }
    add(w, bld::Part::Wall, storeyCount(w) - 1, "gable", ends);
    return {std::to_string(folds) + " folds rising " + metresText(rise, m) + " along the " + (alongLong ? std::string("length") : std::string("depth")), {}, {}};
}

Did deepEaves(const MoveContext& c, Work& w, std::vector<std::string>&)
{
    const Json& mv = *c.move;
    const double m = w.m;
    const double d = metres(mv, "depth", 1.8, 0.5, 6, m), th = metres(mv, "thickness", 0.2, 0.08, 0.6, m);
    const std::string at = word(mv, "at", "roof");
    const int n = storeyCount(w);
    int made = 0;
    auto ring = [&](int i, double z) {
        const Region& pl = storeyAt(w, i).plan;
        Region grown;
        if (!bld::offsetRegion(Region{pl.outer, {}}, d, grown)) return;
        Region r{grown.outer, {}};
        Ring hole = pl.outer;
        std::reverse(hole.begin(), hole.end());
        r.holes.push_back(hole);
        add(w, bld::Part::Roof, i == n - 1 && at == "roof" ? n : i, "eave", slab(r, z, th));
        ++made;
    };
    if (at == "storeys") {
        for (int i : levelsOf(word(mv, "levels", "all"), n)) ring(i, storeyAt(w, i).z + storeyAt(w, i).height - th * 0.5);
    }
    if (pitched(w)) ring(n - 1, topOf(w) - th);
    else if (at == "roof" || at == "storeys") {
        // a flat roof: the parapet goes, a thin plate runs out over the walls
        std::vector<std::shared_ptr<const bld::Piece>> kept;
        for (const auto& p : w.pieces)
            if (!(p && p->part == bld::Part::Roof && (p->kind == "parapet" || p->kind == "railing"))) kept.push_back(p);
        w.pieces = std::move(kept);
        Region grown;
        if (bld::offsetRegion(Region{storeyAt(w, n - 1).plan.outer, {}}, d, grown)) {
            add(w, bld::Part::Roof, n, "eave", slab(Region{grown.outer, {}}, roofTop(w), th));
            ++made;
        }
    }
    if (!made) return {{}, "the plan could not be grown by " + metresText(d, m), {}};
    return {std::to_string(made) + " eaves " + metresText(d, m) + " deep" + (at == "storeys" ? " at every storey" : ""), {}, {}};
}

Did thinRoofSlab(const MoveContext& c, Work& w, std::vector<std::string>&)
{
    const Json& mv = *c.move;
    const double m = w.m;
    const double ov = metres(mv, "overhang", 2.5, 0.5, 8, m), th = metres(mv, "thickness", 0.25, 0.1, 0.6, m);
    const double sp = metres(mv, "spacing", 5, 2, 12, m), col = metres(mv, "column", 0.2, 0.08, 0.5, m), lift = metres(mv, "lift", 0, 0, 3, m);
    clearRoof(w);
    const int n = storeyCount(w);
    // the largest storey's plan grown by the overhang
    int big = 0;
    for (int i = 0; i < n; ++i)
        if (storeyAt(w, i).plan.area() > storeyAt(w, big).plan.area()) big = i;
    Region grown;
    if (!bld::offsetRegion(Region{storeyAt(w, big).plan.outer, {}}, ov, grown)) return {{}, "the plan could not be grown by " + metresText(ov, m), {}};
    const double z = roofTop(w) + lift;
    add(w, bld::Part::Roof, n, "roof slab", slab(Region{grown.outer, {}}, z, th));
    // slender columns round it, under its edge
    Region line;
    int cols = 0;
    if (bld::offsetRegion(Region{storeyAt(w, big).plan.outer, {}}, std::max(ov - 0.5 * m, ov * 0.6), line)) {
        auto* b = ON_Brep::New();
        const Ring& r = line.outer;
        double carry = 0;
        for (size_t k = 0; k < r.size(); ++k) {
            const Pt a = r[k], e = r[(k + 1) % r.size()];
            const double L = a.DistanceTo(e);
            for (double s = carry; s < L; s += sp) {
                const Pt p = a + (e - a) * (s / L);
                ON_Cylinder cy(ON_Circle(ON_Plane(ON_3dPoint(p.x, p.y, footOf(w)), ON_3dVector::ZAxis), col / 2), z - footOf(w));
                if (ON_Brep* cb = ON_BrepCylinder(cy, true, true)) b->Append(*cb), delete cb;
                ++cols;
            }
            carry = std::fmod(carry - L, sp);
            if (carry < 0) carry += sp;
        }
        add(w, bld::Part::Wall, 0, "column", b);
    }
    return {"a slab " + metresText(th, m) + " thick out " + metresText(ov, m) + " on " + std::to_string(cols) + " slender columns", {}, {}};
}

Did sawtooth(const MoveContext& c, Work& w, std::vector<std::string>&)
{
    const Json& mv = *c.move;
    const double m = w.m;
    clearRoof(w);
    dn::urban::Obb b = topBox(w);
    ON_2dVector v = across(b);
    // the glass looks `toward` (north by default): teeth step across the long side
    const std::string to = word(mv, "toward", "n");
    const double brg = to == "s" ? 180 : to == "e" ? 90 : to == "w" ? 270 : 0;
    const ON_2dVector look(std::sin(brg * ON_PI / 180), std::cos(brg * ON_PI / 180));
    if (v * look < 0) v = -v;
    const double rise = metres(mv, "rise", 1.8, 0.8, 5, m);
    int teeth = int(value(mv, "teeth", 0, 0, 20));
    if (teeth <= 0) teeth = std::clamp(roundCount(2 * b.hv / metres(mv, "spacing", 5, 2, 12, m)), 2, 20);
    const double step = 2 * b.hv / teeth, z0 = roofTop(w);
    auto* roof = ON_Brep::New();
    auto* glass = ON_Brep::New();
    for (int k = 0; k < teeth; ++k) {
        // along v: low at the back, high at the front where the glass stands upright
        const double t0 = -b.hv + k * step;
        Ring prof{Pt(0, 0), Pt(step, 0), Pt(step, rise), Pt(step - 0.25 * m, rise)};
        const Pt o = b.c + v * t0 - b.u * b.hu;
        ON_Plane pl(ON_3dPoint(o.x, o.y, z0), v3(v), ON_3dVector::ZAxis);
        Ring solid{Pt(0, 0), Pt(step - 0.06 * m, rise * 0.06), Pt(step - 0.06 * m, rise), Pt(step - 0.35 * m, rise)};
        solid = {Pt(0, 0), Pt(0.2 * m, 0), Pt(step - 0.02 * m, rise - 0.02 * m), Pt(step - 0.02 * m, rise), Pt(step - 0.3 * m, rise)};
        if (dn::urban::signedArea(solid) < 0) std::reverse(solid.begin(), solid.end());
        bld::appendPrism(*roof, pl, solid, {}, v3(b.u) * (2 * b.hu));
        const Pt g = b.c + v * (t0 + step) - b.u * b.hu;
        bld::appendBox(*glass, ON_3dPoint(g.x, g.y, z0), v3(b.u) * (2 * b.hu), ON_3dVector(0, 0, rise), v3(v) * (0.03 * m));
        (void)prof;
    }
    add(w, bld::Part::Roof, storeyCount(w), "sawtooth", roof);
    add(w, bld::Part::Glass, storeyCount(w), "skylight", glass);
    return {std::to_string(teeth) + " sawtooth skylights " + metresText(rise, m) + " high, glazed " + to, {}, {}};
}

Did roofGarden(const MoveContext& c, Work& w, std::vector<std::string>&)
{
    const Json& mv = *c.move;
    const double m = w.m;
    const double share = value(mv, "share", 0.4, 0.1, 0.8), hgt = metres(mv, "height", 2.4, 1, 4, m);
    const bool screen = mv.flag("screen", true);
    if (pitched(w) || (w.base->roofSlope >= 0 && w.base->roofSlope > 0.02)) return {{}, "the roof slopes: a garden is planted on a flat roof", {}};
    dn::urban::Obb b = topBox(w);
    const ON_2dVector v = across(b);
    const double z = roofTop(w);
    const double iu = std::max(0.0, b.hu - 1.2 * m), iv = std::max(0.0, b.hv - 1.2 * m);
    if (iu < 1.5 * m || iv < 1.5 * m) return {{}, "the roof is too small for a garden", {}};
    auto* beds = ON_Brep::New();
    const int nb = std::max(1, int(std::lround(share * 6)));
    for (int k = 0; k < nb; ++k) {
        const double u0 = -iu + 2 * iu * k / nb, u1 = u0 + 2 * iu / nb * 0.72;
        const double v0 = (k % 2 ? 0.1 : -1) * iv, v1 = v0 + iv * 0.9;
        const Pt p = b.c + b.u * u0 + v * v0;
        bld::appendBox(*beds, ON_3dPoint(p.x, p.y, z), v3(b.u) * (u1 - u0), v3(v) * (v1 - v0), ON_3dVector(0, 0, 0.6 * m));
    }
    add(w, bld::Part::Roof, storeyCount(w), "garden", beds);
    // a pergola over part of it
    auto* per = ON_Brep::New();
    const double pu0 = iu * 0.15, pu1 = iu * 0.95, pv0 = -iv * 0.9, pv1 = -iv * 0.1;
    for (double u = pu0; u <= pu1 + 1e-6; u += (pu1 - pu0) / 3)
        for (double vv : {pv0, pv1}) {
            const Pt p = b.c + b.u * u + v * vv;
            bld::appendBox(*per, ON_3dPoint(p.x, p.y, z), v3(b.u) * (0.15 * m), v3(v) * (0.15 * m), ON_3dVector(0, 0, hgt));
        }
    for (double u = pu0; u <= pu1 + 1e-6; u += 0.6 * m) {
        const Pt p = b.c + b.u * u + v * (pv0 - 0.3 * m);
        bld::appendBox(*per, ON_3dPoint(p.x, p.y, z + hgt), v3(b.u) * (0.08 * m), v3(v) * (pv1 - pv0 + 0.6 * m), ON_3dVector(0, 0, 0.2 * m));
    }
    add(w, bld::Part::Roof, storeyCount(w), "pergola", per);
    if (screen) {
        // free curved screen walls: an S in plan, standing on the roof
        Ring out, in;
        const double t = 0.2 * m, r0 = std::min(iu, iv) * 0.55;
        const Pt cc = b.c - b.u * (iu * 0.45) + v * (iv * 0.2);
        for (int k = 0; k <= 24; ++k) {
            const double a = -ON_PI * 0.15 + ON_PI * 1.1 * k / 24;
            const Pt p = cc + b.u * (r0 * std::cos(a)) + v * (r0 * 0.7 * std::sin(a));
            ON_2dVector nrm = b.u * std::cos(a) + v * (0.7 * std::sin(a));
            nrm.Unitize();
            out.push_back(p), in.push_back(p - nrm * t);
        }
        Ring ring = out;
        ring.insert(ring.end(), in.rbegin(), in.rend());
        if (dn::urban::signedArea(ring) < 0) std::reverse(ring.begin(), ring.end());
        add(w, bld::Part::Wall, storeyCount(w) - 1, "roof screen", prismUp(ring, z, hgt * 1.1));
    }
    return {"a roof garden: " + std::to_string(nb) + " raised beds, a pergola" + std::string(screen ? ", a curved screen wall" : ""), {}, {}};
}

Did dome(const MoveContext& c, Work& w, std::vector<std::string>&)
{
    const Json& mv = *c.move;
    const double m = w.m;
    dn::urban::Obb b = topBox(w);
    const double R = value(mv, "size", 0.55, 0.2, 0.9) * b.hv, drum = metres(mv, "drum", 2.5, 0, 8, m);
    const double z = pitched(w) ? footOf(w) + w.base->height : roofTop(w);
    const ON_3dPoint c0(b.c.x, b.c.y, z);
    auto* bb = ON_Brep::New();
    if (drum > 0) {
        ON_Cylinder cy(ON_Circle(ON_Plane(c0, ON_3dVector::ZAxis), R), drum);
        if (ON_Brep* x = ON_BrepCylinder(cy, true, true)) bb->Append(*x), delete x;
    }
    // the dome: a sphere on the drum's top (its lower half inside the drum, so the piece stays a closed solid)
    if (ON_Brep* x = ON_BrepSphere(ON_Sphere(c0 + ON_3dVector(0, 0, drum), R * 0.98))) bb->Append(*x), delete x;
    if (mv.flag("lantern", true)) {
        ON_Cylinder cy(ON_Circle(ON_Plane(c0 + ON_3dVector(0, 0, drum + R * 0.9), ON_3dVector::ZAxis), R * 0.15), R * 0.35);
        if (ON_Brep* x = ON_BrepCylinder(cy, true, true)) bb->Append(*x), delete x;
    }
    add(w, bld::Part::Roof, storeyCount(w), "dome", bb);
    return {"a dome " + metresText(2 * R, m) + " across on a drum " + metresText(drum, m) + " high", {}, {}};
}

Did pediment(const MoveContext& c, Work& w, std::vector<std::string>&)
{
    const Json& mv = *c.move;
    const double m = w.m;
    const int n = storeyCount(w);
    const std::string shape = word(mv, "shape", "triangle");
    const double share = value(mv, "width", 0.5, 0.2, 1), pitch = value(mv, "pitch", 16, 8, 35) * ON_PI / 180;
    const double dep = metres(mv, "depth", std::max(1.0, w.rules.colonnadeDepth + 0.3), 0.3, 4, m);
    const bld::Storey& top = storeyAt(w, n - 1);
    const auto fs = facadesOn(top.plan, word(mv, "on", "front"), facingOf(w), m);
    if (fs.empty()) return {{}, "no facade on " + word(mv, "on", "front") + " at the top", {}};
    auto* b = ON_Brep::New();
    const double zEave = top.z + top.height + w.rules.slab * m;
    for (const Facade& f : fs) {
        const double W = f.length * share, s0 = (f.length - W) / 2, eh = 0.7 * m, H = W / 2 * std::tan(pitch);
        // the entablature band, then the gable over it
        boxOn(*b, f, s0 - 0.2 * m, s0 + W + 0.2 * m, zEave - eh, zEave, -0.3 * m, dep + 0.15 * m);
        Ring prof;
        if (shape == "segmental") {
            const double half = W / 2, rr = (half * half + H * H) / (2 * H);
            prof.push_back(Pt(s0, 0));
            prof.push_back(Pt(s0 + W, 0));
            for (int k = 1; k < 16; ++k) {
                const double x = half - W * k / 16;
                prof.push_back(Pt(s0 + half + x, std::sqrt(std::max(0.0, rr * rr - x * x)) - (rr - H)));
            }
        } else {
            prof = {Pt(s0, 0), Pt(s0 + W, 0), Pt(s0 + W / 2, H)};
        }
        ON_Plane pl(f.at(0, zEave, dep), ON_3dVector(f.x.x, f.x.y, 0), ON_3dVector::ZAxis);
        if (dn::urban::signedArea(prof) < 0) std::reverse(prof.begin(), prof.end());
        bld::appendPrism(*b, pl, prof, {}, ON_3dVector(-f.n.x, -f.n.y, 0) * (dep + 0.3 * m));
    }
    add(w, bld::Part::Roof, n, "pediment", b);
    return {std::to_string(fs.size()) + " " + shape + " pediment(s) over " + num(share * 100) + " % of the front", {}, {}};
}

Did tallParapet(const MoveContext& c, Work& w, std::vector<std::string>&)
{
    const Json& mv = *c.move;
    const double m = w.m;
    const int n = storeyCount(w);
    const double hgt = metres(mv, "height", 2.6, 1, 5, m), t = metres(mv, "thickness", 0.3, 0.15, 0.8, m);
    const int openings = int(value(mv, "openings", 1, 0, 6));
    const auto fs = facadesOn(storeyAt(w, n - 1).plan, word(mv, "on", "all"), facingOf(w), m);
    if (fs.empty()) return {{}, "no facade on " + word(mv, "on", "all") + " at the top", {}};
    std::vector<std::shared_ptr<const bld::Piece>> kept;
    for (const auto& p : w.pieces)
        if (!(p && p->part == bld::Part::Roof && (p->kind == "parapet" || p->kind == "railing"))) kept.push_back(p);
    w.pieces = std::move(kept);
    const double z0 = topOf(w), h = w.rules.slab * m + hgt;
    for (const Facade& f : fs) {
        std::vector<Opening> ops;
        const double sz = std::min(1.4 * m, hgt * 0.5);
        for (int k = 0; k < openings; ++k) {
            const double cs = f.length * (k + 1) / (openings + 1);
            if (cs - sz / 2 < t + 0.4 * m || cs + sz / 2 > f.length - t - 0.4 * m) continue;
            ops.push_back({rectRing(cs - sz / 2, cs + sz / 2, h - hgt * 0.45 - sz / 2, h - hgt * 0.45 + sz / 2), -1, false});
        }
        wallWithOpenings(w, n - 1, f, z0, h, t, ops, 0, "parapet wall");
    }
    return {std::to_string(fs.size()) + " walls rising " + metresText(hgt, m) + " over the roof", {}, {}};
}

Did serviceTowers(const MoveContext& c, Work& w, std::vector<std::string>&)
{
    const Json& mv = *c.move;
    const double m = w.m;
    const std::string place = word(mv, "placement", "ends");
    const int count = int(value(mv, "count", place == "corners" ? 4 : 2, 1, 8));
    const double sz = metres(mv, "size", 4.2, 2, 8, m), rise = metres(mv, "rise", 4, 0, 15, m);
    const bld::Storey& g = storeyAt(w, 0);
    const dn::urban::Obb b = boxOf(g.plan);
    const ON_2dVector v = across(b);
    const double z0 = footOf(w), z1 = roofTop(w) + rise;
    std::vector<Pt> at;
    if (place == "corners") {
        for (int su : {-1, 1})
            for (int sv : {-1, 1}) at.push_back(b.c + b.u * (su * (b.hu + sz * 0.15)) + v * (sv * (b.hv + sz * 0.15)));
    } else if (place == "sides") {
        const int per = std::max(1, count / 2);
        for (int sv : {-1, 1})
            for (int k = 0; k < per; ++k) at.push_back(b.c + b.u * (b.hu * (2.0 * (k + 1) / (per + 1) - 1)) + v * (sv * (b.hv + sz * 0.5)));
    } else {
        for (int su : {-1, 1}) at.push_back(b.c + b.u * (su * (b.hu + sz * 0.5)));
        for (int k = 0; k + 2 < count; ++k) at.push_back(b.c + b.u * (b.hu * (2.0 * (k + 1) / (count - 1) - 1)) + v * (b.hv + sz * 0.5));
    }
    if (int(at.size()) > count) at.resize(size_t(count));
    auto* bb = ON_Brep::New();
    for (const Pt& p : at) {
        const Pt o = p - b.u * (sz / 2) - v * (sz / 2);
        bld::appendBox(*bb, ON_3dPoint(o.x, o.y, z0), v3(b.u) * sz, v3(v) * sz, ON_3dVector(0, 0, z1 - z0));
    }
    add(w, bld::Part::Wall, 0, "tower", bb);
    return {std::to_string(at.size()) + " service towers " + metresText(sz, m) + " square at the " + place + ", " + metresText(rise, m) + " over the roof", {}, {}};
}

Did ramp(const MoveContext& c, Work& w, std::vector<std::string>&)
{
    const Json& mv = *c.move;
    const double m = w.m;
    const int n = storeyCount(w);
    if (n < 2) return {{}, "the building has one storey: there is no floor above to ramp up to", {}};
    const int to = std::clamp(int(value(mv, "to", 1, 1, 3)), 1, n - 1);
    const double W = metres(mv, "width", 2.4, 1.2, 5, m), slope = value(mv, "slope", 0.1, 0.04, 0.12), th = 0.3 * m;
    const auto fs = facadesOn(storeyAt(w, to).plan, word(mv, "on", "front"), facingOf(w), m);
    if (fs.empty()) return {{}, "no facade on " + word(mv, "on", "front"), {}};
    const Facade& f = *std::max_element(fs.begin(), fs.end(), [](const Facade& a, const Facade& b) { return a.length < b.length; });
    const double rise = storeyAt(w, to).z - footOf(w);
    double run = rise / slope;
    const double gap = 0.6 * m;
    auto* b = ON_Brep::New();
    auto* rail = ON_Brep::New();
    // flights along the facade, turning at a landing when one is longer than the facade (card 74D: up to four, each
    // beside the one before: a gentle ramp on a short front no longer fails for some seeds)
    const double L = f.length * 0.9;
    if (run > 4 * L) return {{}, "the front is " + metresText(f.length, m) + " long: a ramp at " + num(slope) + " up " + metresText(rise, m) + " needs " + metresText(run, m) + " (more than four flights along it)", {}};
    const int flights = std::max(1, ceilCount(run / L));
    const double per = run / flights, risePer = rise / flights;
    for (int k = 0; k < flights; ++k) {
        const double d0 = gap + W * k, z0 = footOf(w) + risePer * k;
        const bool fwd = k % 2 == 0;
        const double sa = fwd ? (f.length - per) / 2 : (f.length + per) / 2, sb = fwd ? sa + per : sa - per;
        Ring prof{Pt(0, 0), Pt(per, risePer), Pt(per, risePer + th), Pt(0, th)};
        const ON_3dPoint o = f.at(std::min(sa, sb), z0 - th, d0);
        if (!fwd) prof = {Pt(0, risePer), Pt(per, 0), Pt(per, th), Pt(0, risePer + th)};
        ON_Plane pl(o, ON_3dVector(f.x.x, f.x.y, 0), ON_3dVector::ZAxis);
        Ring q = prof;
        if (dn::urban::signedArea(q) < 0) std::reverse(q.begin(), q.end());
        bld::appendPrism(*b, pl, q, {}, ON_3dVector(f.n.x, f.n.y, 0) * W);
        // the outer railing wall
        Ring rp{Pt(0, prof[0].y + th), Pt(per, prof[1].y + th), Pt(per, prof[1].y + th + 1.0 * m), Pt(0, prof[0].y + th + 1.0 * m)};
        if (dn::urban::signedArea(rp) < 0) std::reverse(rp.begin(), rp.end());
        ON_Plane pr(f.at(std::min(sa, sb), z0 - th, d0 + W - 0.15 * m), ON_3dVector(f.x.x, f.x.y, 0), ON_3dVector::ZAxis);
        bld::appendPrism(*rail, pr, rp, {}, ON_3dVector(f.n.x, f.n.y, 0) * (0.15 * m));
    }
    add(w, bld::Part::Slab, 0, "ramp", b);
    add(w, bld::Part::Wall, 0, "ramp parapet", rail);
    return {"a ramp " + metresText(W, m) + " wide up " + metresText(rise, m) + " to storey " + std::to_string(to + 1) + " in " + std::to_string(flights) + " flight(s)", {}, {}};
}

// ---- the follow-ups of the plan moves

Did atriumRoof(const MoveContext&, Work& w, std::vector<std::string>&)
{
    const int n = storeyCount(w);
    const Region& top = storeyAt(w, n - 1).plan;
    if (top.holes.empty()) return {{}, "the top storey has no atrium to cover (the plan was too small for it)", {}};
    auto* g = ON_Brep::New();
    auto* frame = ON_Brep::New();
    const double m = w.m, z = roofTop(w);
    for (const Ring& h : top.holes) {
        Ring r = h;
        std::reverse(r.begin(), r.end());
        const dn::urban::Obb b = boxOf(Region{r, {}});
        const double rise = std::min(b.hv, 2.5 * m);
        // a glass ridge over it: two sloped panes and the gable ends
        const ON_2dVector v = across(b);
        const Pt o = b.c - b.u * b.hu - v * b.hv;
        Ring prof{Pt(0, 0), Pt(2 * b.hv, 0), Pt(b.hv, rise)};
        ON_Plane pl(ON_3dPoint(o.x, o.y, z), v3(v), ON_3dVector::ZAxis);
        bld::appendPrism(*g, pl, prof, {}, v3(b.u) * (2 * b.hu));
        for (double u = 0; u <= 2 * b.hu + 1e-6; u += std::max(1.5 * m, 2 * b.hu / 8)) {
            const Pt p = o + b.u * u;
            Ring fr{Pt(0, 0), Pt(2 * b.hv, 0), Pt(b.hv, rise + 0.05 * m)};
            ON_Plane pf(ON_3dPoint(p.x, p.y, z + 0.01 * m), v3(v), ON_3dVector::ZAxis);
            Ring ring = fr;
            bld::appendPrism(*frame, pf, ring, {Ring{Pt(0.15 * m, 0.05 * m), Pt(b.hv, rise - 0.1 * m), Pt(2 * b.hv - 0.15 * m, 0.05 * m)}}, v3(b.u) * (0.08 * m));
        }
    }
    add(w, bld::Part::Glass, n, "skylight", g);
    add(w, bld::Part::Roof, n, "skylight", frame);
    return {"a glass roof over the atrium", {}, {}};
}

Did cloisterGallery(const MoveContext& c, Work& w, std::vector<std::string>&)
{
    const Json& mv = *c.move;
    const double m = w.m;
    const bld::Storey& g = storeyAt(w, 0);
    if (g.plan.holes.empty()) return {{}, "the ground storey has no court for a gallery (the plan was too small for it)", {}};
    const double dep = metres(mv, "gallery", 2.4, 1.5, 5, m), sp = metres(mv, "spacing", 3, 2, 8, m), col = metres(mv, "column", 0.3, 0.15, 0.8, m);
    auto* cols = ON_Brep::New();
    auto* roof = ON_Brep::New();
    int nc = 0;
    for (const Ring& h : g.plan.holes) {
        Ring r = h;
        std::reverse(r.begin(), r.end());
        Region court{r, {}}, inner;
        if (!bld::offsetRegion(court, -dep, inner) || inner.area() < 4 * m * m) continue;
        const double zr = g.z + g.height * 0.82;
        Region ringR{court.outer, {}};
        Ring ih = inner.outer;
        std::reverse(ih.begin(), ih.end());
        ringR.holes.push_back(ih);
        if (ON_Brep* s = slab(ringR, zr, 0.25 * m)) roof->Append(*s), delete s;
        const Ring& line = inner.outer;
        for (size_t k = 0; k < line.size(); ++k) {
            const Pt a = line[k], e = line[(k + 1) % line.size()];
            const double L = a.DistanceTo(e);
            const int cnt = std::max(1, roundCount(L / sp));
            for (int j = 0; j < cnt; ++j) {
                const Pt p = a + (e - a) * (double(j) / cnt);
                bld::appendBox(*cols, ON_3dPoint(p.x - col / 2, p.y - col / 2, g.z), ON_3dVector(col, 0, 0), ON_3dVector(0, col, 0), ON_3dVector(0, 0, zr - g.z));
                ++nc;
            }
        }
    }
    add(w, bld::Part::Wall, 0, "column", cols);
    add(w, bld::Part::Roof, 0, "gallery", roof);
    if (!nc) return {{}, "the court is too small for a gallery " + metresText(dep, m) + " deep", {}};
    return {"a gallery " + metresText(dep, m) + " deep round the court on " + std::to_string(nc) + " columns", {}, {}};
}

Did arcadeFront(const MoveContext& c, Work& w, std::vector<std::string>&)
{
    const Json& mv = *c.move;
    const double m = w.m;
    const int n = storeyCount(w);
    if (n < 2) return {{}, "one storey: nothing over the arcade", {}};
    const bld::Storey& up = storeyAt(w, 1);
    const double sp = metres(mv, "spacing", 3.6, 2.5, 8, m), pier = 0.6 * m, t = 0.5 * m;
    const bool arch = mv.flag("arch", true);
    const auto fs = facadesOn(up.plan, word(mv, "on", "front"), facingOf(w), m);
    if (fs.empty()) return {{}, "no facade on " + word(mv, "on", "front") + " over the ground storey", {}};
    const double z0 = footOf(w), h = up.z - z0;
    for (const Facade& f : fs) {
        std::vector<Opening> ops;
        const int k = std::max(1, floorCount(f.length / sp));
        const double bay = f.length / k;
        for (int j = 0; j < k; ++j) {
            const double s0 = j * bay + pier / 2 + (j == 0 && f.convexStart ? t : 0), s1 = (j + 1) * bay - pier / 2 - (j == k - 1 && f.convexEnd ? t : 0);
            if (s1 - s0 < 0.8 * m) continue;
            const double top = h - 0.5 * m;
            ops.push_back({arch ? archRing(s0, s1, -1e-3 * m, std::max(0.0, top - (s1 - s0) / 2)) : rectRing(s0, s1, -1e-3 * m, top), -1, false});
        }
        // openings reach the foot: cut them with a hair of wall left under them (the prism needs closed holes)
        for (Opening& o : ops)
            for (Pt& p : o.poly) p.y = std::max(p.y, 0.02 * m);
        wallWithOpenings(w, 0, f, z0, h, t, ops, 0, "arcade");
    }
    return {std::to_string(fs.size()) + " arcade front(s), " + (arch ? std::string("arched") : std::string("square")) + " bays " + metresText(sp, m), {}, {}};
}

}  // namespace

void addRoofMoves(std::vector<MoveKind>& v)
{
    auto what = [](const char* op) { return info(op) ? info(op)->what.c_str() : ""; };
    auto zh = [](const char* op) { return info(op) ? info(op)->whatZh.c_str() : ""; };
    v.push_back(buildingMove("folded_roof", what("folded_roof"), zh("folded_roof"), foldedRoof));
    v.push_back(buildingMove("deep_eaves", what("deep_eaves"), zh("deep_eaves"), deepEaves));
    v.push_back(buildingMove("thin_roof_slab", what("thin_roof_slab"), zh("thin_roof_slab"), thinRoofSlab));
    v.push_back(buildingMove("sawtooth_roof", what("sawtooth_roof"), zh("sawtooth_roof"), sawtooth));
    v.push_back(buildingMove("roof_garden", what("roof_garden"), zh("roof_garden"), roofGarden));
    v.push_back(buildingMove("dome", what("dome"), zh("dome"), dome));
    v.push_back(buildingMove("pediment", what("pediment"), zh("pediment"), pediment));
    v.push_back(buildingMove("tall_parapet", what("tall_parapet"), zh("tall_parapet"), tallParapet));
    v.push_back(buildingMove("service_towers", what("service_towers"), zh("service_towers"), serviceTowers));
    v.push_back(buildingMove("ramp", what("ramp"), zh("ramp"), ramp));
    v.push_back(buildingMove("atrium_roof", "The atrium's glass roof (made by the atrium move).", "中庭的玻璃顶", atriumRoof));
    v.push_back(buildingMove("cloister_gallery", "The cloister's gallery on columns (made by the cloister move).", "回廊的廊子", cloisterGallery));
    v.push_back(buildingMove("arcade_front", "The arcade's piers and arches (made by the arcade move).", "骑楼的柱和拱", arcadeFront));
}

}  // namespace dn::arch::moves::impl

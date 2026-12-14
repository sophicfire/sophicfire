// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74C8 (docs/commands/batch74_design_moves_library.md "74C8 完成"): the ground plane and what goes below it
// (BelowGrade.h): ground_plane, below_grade (a hall under a deck, stair holes with stairs and escalators down to it, a
// sunken court, lightwells, the building set down), the measures below_grade_depth, stair_hole_count and
// ground_open_share. The covers over the holes are in BelowGradeCover.cpp. Our own methods, from the general way a
// metro entrance, a sunken court and a sunken hall are laid out (docs/案例笔记/手法索引.md 47, 101-103), never from a
// work.
#include "core/arch/BelowGrade.h"

#include <algorithm>
#include <cmath>
#include <mutex>

#include "core/arch/ArchFit.h"
#include "core/arch/BelowGradeImpl.h"
#include "core/arch/MassOps.h"

namespace dn::arch::belowgrade {

const char* materialOf(const std::string& kind)
{
    if (kind == "site_ground") return "paving";
    if (kind == "below_stairs" || kind == "below_floor") return "paving";
    if (kind == "below_escalator") return "metal";
    if (kind.rfind("below_", 0) == 0) return "stone";
    if (kind == "cover_vault") return "brick";
    if (kind == "cover_planting") return "planting";
    if (kind == "cover_disc") return "metal";
    if (kind.rfind("cover_", 0) == 0) return "cover";  // no style names it: the cover keeps its own white
    return nullptr;
}

bool colourOf(const std::string& kind, ON_Color& out)
{
    if (kind == "site_ground") out = ON_Color(218, 214, 206);
    else if (kind == "below_stairs" || kind == "below_floor") out = ON_Color(190, 186, 178);
    else if (kind == "below_escalator") out = ON_Color(112, 116, 122);
    else if (kind == "below_roof") out = ON_Color(150, 146, 140);
    else if (kind == "below_hole" || kind == "below_court") out = ON_Color(206, 202, 194);
    else if (kind.rfind("below_", 0) == 0) out = ON_Color(168, 164, 158);
    else if (kind == "cover_vault") out = ON_Color(196, 150, 108);
    else if (kind == "cover_planting") out = ON_Color(118, 148, 88);
    else if (kind == "cover_disc") out = ON_Color(198, 200, 202);
    else if (kind == "cover_wall") out = ON_Color(222, 176, 164);
    else if (kind == "cover_column") out = ON_Color(226, 226, 222);
    else if (kind.rfind("cover_", 0) == 0) out = ON_Color(240, 239, 234);
    else return false;
    return true;
}

bool underground(const std::string& kind) { return kind == "site_ground" || kind.rfind("below_", 0) == 0; }

}  // namespace dn::arch::belowgrade

namespace dn::arch::moves::impl {

namespace below {

Ring rectAt(const Pt& c, const ON_2dVector& t, const ON_2dVector& n, double ht, double hn)
{
    return {c - t * ht - n * hn, c + t * ht - n * hn, c + t * ht + n * hn, c - t * ht + n * hn};
}

ON_Brep* uprightPrism(const Pt& origin, double z, const ON_2dVector& along, const Ring& prof, double width)
{
    if (prof.size() < 3 || !(width > 0)) return nullptr;
    auto* b = ON_Brep::New();
    ON_Plane pl(ON_3dPoint(origin.x, origin.y, z), v3(along), ON_3dVector::ZAxis);
    if (bld::appendPrism(*b, pl, prof, {}, v3(perp(along)) * width) == 0) {
        delete b;
        return nullptr;
    }
    return b;
}

void append(ON_Brep*& into, ON_Brep* b)
{
    if (!b) return;
    if (!into) {
        into = b;
        return;
    }
    into->Append(*b);
    delete b;
}

bool closedBrep(const ON_Brep& b)
{
    if (!b.IsValid() || b.m_F.Count() == 0) return false;
    for (int e = 0; e < b.m_E.Count(); ++e)
        if (b.m_E[e].m_ti.Count() != 2) return false;
    return true;
}

double groundZ(const Work& w) { return w.in ? w.in->z0 : footOf(w) + w.sunk; }
double groundThickness(const Work& w) { return (w.groundThick > 0 ? w.groundThick : 0.3) * w.m; }

std::vector<Hole> holesOf(const Work& w)
{
    std::vector<Hole> out;
    const double z0 = groundZ(w);
    for (const auto& k : w.site) {
        if (k.kind != "stair_hole") continue;
        Hole h;
        h.c = k.c, h.d = k.n, h.s = perp(k.n), h.hl = k.hu, h.hw = k.hv, h.depth = z0 - k.z, h.z0 = z0;
        out.push_back(h);
    }
    return out;
}

int takeKinds(Work& w, const std::vector<std::string>& kinds, const std::function<bool(const ON_BoundingBox&)>& where)
{
    int n = 0;
    std::vector<std::shared_ptr<const bld::Piece>> kept;
    for (const auto& p : w.pieces) {
        if (p && p->brep && std::find(kinds.begin(), kinds.end(), p->kind) != kinds.end() && (!where || where(p->brep->BoundingBox()))) {
            ++n;
            continue;
        }
        kept.push_back(p);
    }
    w.pieces = std::move(kept);
    return n;
}

}  // namespace below

using namespace below;

namespace {

using dn::form::MoveContext;
using dn::form::MoveKind;
namespace fit = dn::arch::fit;

// The plan inside `outer`, outside `inner` and outside every ring of `minus` (a wall round a hole, less a channel).
std::vector<Region> band(const Ring& outer, const Ring& inner, const std::vector<Ring>& minus, double eps)
{
    std::vector<dn::urban::Seg> segs;
    dn::urban::addSegments(outer, segs);
    if (inner.size() >= 3) dn::urban::addSegments(inner, segs);
    for (const Ring& r : minus) dn::urban::addSegments(r, segs);
    return dn::urban::regionWhere(segs, eps, [&](const Pt& p) {
        if (!dn::urban::inRing(outer, p) || (inner.size() >= 3 && dn::urban::inRing(inner, p))) return false;
        for (const Ring& r : minus)
            if (dn::urban::inRing(r, p)) return false;
        return true;
    });
}

void addBand(Work& w, bld::Part part, const std::string& kind, const std::vector<Region>& rs, double z, double h)
{
    ON_Brep* b = nullptr;
    for (const Region& r : rs) append(b, slab(r, z, h));
    add(w, part, 0, kind, b);
}

constexpr double kDeck = 0.8;     // the hall's roof under the ground slab (metres)
constexpr double kWall = 0.4;     // the hall's and the holes' walls
constexpr double kParapet = 1.1;  // round a hole
constexpr double kHead = 2.4;     // headroom over a stair under the deck

// The building's frame: its ground plan, the plan's box, across it, the street side, the ground's height.
struct Frame {
    Region plan;
    dn::urban::Obb box;
    ON_2dVector v{0, 1}, front{0, -1};
    double z0 = 0, m = 1;
    double along(const Pt& p) const { return (p - box.c) * box.u; }
    double across(const Pt& p) const { return (p - box.c) * v; }
};

bool frameOf(const Work& w, Frame& f, std::string& why)
{
    if (!w.base || w.base->storeys.empty()) return why = "no building yet", false;
    f.m = w.m;
    f.plan = w.base->storeys.front().plan;
    if (f.plan.outer.size() < 3) return why = "the building has no ground plan", false;
    f.box = boxOf(f.plan);
    f.v = perp(f.box.u);
    f.z0 = groundZ(w);
    if (w.in && lenOf(w.in->facing) > 0) f.front = unit(w.in->facing);
    return true;
}

// front (the street side; south when unknown), back, side / right, left, end, or a compass word.
bool wayOf(const Frame& f, const std::string& w, ON_2dVector& d)
{
    const ON_2dVector rightOf(-f.front.y, f.front.x);
    if (w == "front" || w.empty()) d = f.front;
    else if (w == "back") d = -f.front;
    else if (w == "side" || w == "right") d = rightOf;
    else if (w == "left") d = -rightOf;
    else if (w == "end") d = f.box.u * rightOf >= 0 ? f.box.u : -f.box.u;
    else if (w == "n") d = ON_2dVector(0, 1);
    else if (w == "s") d = ON_2dVector(0, -1);
    else if (w == "e") d = ON_2dVector(1, 0);
    else if (w == "w") d = ON_2dVector(-1, 0);
    else if (w == "ne" || w == "nw" || w == "se" || w == "sw") d = unit(ON_2dVector(w[1] == 'e' ? 1 : -1, w[0] == 'n' ? 1 : -1));
    else return false;
    return true;
}

// The side of the box facing d: its outward normal, its middle and half its length.
void sideToward(const Frame& f, const ON_2dVector& d, ON_2dVector& n, Pt& mid, double& half)
{
    const ON_2dVector c[4] = {f.box.u, -f.box.u, f.v, -f.v};
    int best = 0;
    for (int k = 1; k < 4; ++k)
        if (c[k] * d > c[best] * d) best = k;
    n = c[best];
    mid = f.box.c + n * (best < 2 ? f.box.hu : f.box.hv);
    half = best < 2 ? f.box.hv : f.box.hu;
}

bool truthy(const Json* v, bool fallback)
{
    if (!v) return fallback;
    if (v->isBool()) return v->b;
    if (v->isNumber()) return v->n != 0;
    if (v->isString()) return v->s == "true" || v->s == "yes" || v->s == "1";
    return fallback;
}

// ---- the ground plane

void lower(Work& w, double dz)
{
    ON_Xform x = ON_Xform::TranslationTransformation(0, 0, -dz);
    std::vector<std::shared_ptr<const bld::Piece>> out;
    for (const auto& p : w.pieces) {
        if (!p || p->part == bld::Part::Site) {
            out.push_back(p);
            continue;
        }
        auto q = std::make_shared<bld::Piece>();
        q->part = p->part, q->storey = p->storey, q->function = p->function, q->kind = p->kind;
        if (p->brep) {
            q->brep.reset(new ON_Brep(*p->brep));
            q->brep->Transform(x);
        }
        q->faces = p->faces, q->area = p->area, q->unit = p->unit, q->record = p->record;
        if (p->component) {
            q->component = p->component;
            q->component->frame.Transform(x);
        }
        out.push_back(q);
    }
    w.pieces = std::move(out);
}

}  // namespace

void refreshGround(Work& w, bool need, double plot)
{
    if (plot > 0) w.groundPlot = std::max(w.groundPlot, plot);
    if (!need && !w.groundMade) return;
    Frame f;
    std::string why;
    if (!frameOf(w, f, why)) return;
    const double m = w.m, t = groundThickness(w);
    const double margin = (w.groundMargin >= 0 ? w.groundMargin : 5) * m;
    plot = (w.groundPlot > 0 ? w.groundPlot : 40) * m;
    takeKinds(w, {"site_ground"});
    double a0 = -f.box.hu, a1 = f.box.hu, b0 = -f.box.hv, b1 = f.box.hv;
    auto take = [&](const Pt& p) {
        a0 = std::min(a0, f.along(p)), a1 = std::max(a1, f.along(p));
        b0 = std::min(b0, f.across(p)), b1 = std::max(b1, f.across(p));
    };
    for (const auto& p : w.pieces) {
        if (!p || !p->brep || !(p->part == bld::Part::Site || p->kind.rfind("cover_", 0) == 0 || p->kind.rfind("below_", 0) == 0)) continue;
        const ON_BoundingBox bb = p->brep->BoundingBox();
        for (int k = 0; k < 4; ++k) take(Pt(k & 1 ? bb.m_max.x : bb.m_min.x, k & 2 ? bb.m_max.y : bb.m_min.y));
    }
    for (const Ring& h : w.groundHoles)
        for (const Pt& p : h) take(p);
    a0 = std::max(a0 - margin, -f.box.hu - plot), a1 = std::min(a1 + margin, f.box.hu + plot);
    b0 = std::max(b0 - margin, -f.box.hv - plot), b1 = std::min(b1 + margin, f.box.hv + plot);
    const Ring outer = {f.box.c + f.box.u * a0 + f.v * b0, f.box.c + f.box.u * a1 + f.v * b0, f.box.c + f.box.u * a1 + f.v * b1, f.box.c + f.box.u * a0 + f.v * b1};
    std::vector<dn::urban::Seg> segs;
    dn::urban::addSegments(outer, segs);
    for (const Ring& h : w.groundHoles) dn::urban::addSegments(h, segs);
    const auto regions = dn::urban::regionWhere(segs, 1e-5 * m, [&](const Pt& p) {
        if (!dn::urban::inRing(outer, p)) return false;
        for (const Ring& h : w.groundHoles)
            if (dn::urban::inRing(h, p)) return false;
        return true;
    });
    ON_Brep* b = nullptr;
    for (const Region& r : regions) append(b, slab(r, f.z0 - t, t));
    add(w, bld::Part::Site, 0, "site_ground", b);
    w.groundMade = true;
}

namespace {

// ---- stairs and escalators (x along the way down from the hole's entry end, y up from the ground)

// A stair from the ground down D: a landing at the top, flights of risers (a landing every 16), a landing at the foot;
// filled down to the floor. Its run (to the foot landing's end) in `run`.
Ring stairProfile(double D, int risers, double m, double& run)
{
    const double r = D / risers, tread = 0.3 * m;
    Ring p{Pt(0, 0)};
    double x = 1.0 * m;
    p.push_back(Pt(x, 0));
    for (int i = 0; i < risers; ++i) {
        const double y = -(i + 1) * r;
        p.push_back(Pt(x, y));
        x += i + 1 == risers ? 1.2 * m : (i + 1) % 16 == 0 ? 1.5 * m : tread;
        p.push_back(Pt(x, y));
    }
    p.push_back(Pt(0, -D));
    run = x;
    return p;
}

// How far along the stair its tread is `below` under the ground.
double stairReach(double D, int risers, double m, double below)
{
    if (below >= D) return 1e300;
    const double r = D / risers;
    double x = 1.0 * m;
    for (int i = 0; i < risers; ++i) {
        if ((i + 1) * r >= below) return x;
        x += (i + 1) % 16 == 0 ? 1.5 * m : 0.3 * m;
    }
    return x;
}

constexpr double kEscFlat = 2.4;  // an escalator's flat ends (metres)
const double kEscSlope = std::tan(30.0 * ON_PI / 180);

// An escalator's walking line from the ground down D at 30 degrees, its flat ends; run in `run`.
Ring escalatorLine(double D, double m, double& run)
{
    const double f = kEscFlat * m, inc = D / kEscSlope;
    run = 2 * f + inc;
    return {Pt(0, 0), Pt(f, 0), Pt(f + inc, -D + 0.05 * m), Pt(2 * f + inc, -D + 0.05 * m)};
}

struct StairPlan {
    int risers = 0, escalators = 0;
    double D = 0, stairWidth = 0, run = 0;  // run: the longest of the stair and the escalators
    bool stair = true;
};

StairPlan planStairs(double D, double W, int steps, bool escalator, int nEsc, double m, std::vector<std::string>& notes)
{
    StairPlan s;
    s.D = D;
    int n = steps > 0 ? steps : ceilCount(D / (0.165 * m));
    if (D / n > 0.19 * m) {
        const int k = ceilCount(D / (0.19 * m));
        if (steps > 0) notes.push_back(std::to_string(steps) + " steps is too steep for " + metresText(D, m) + ": " + std::to_string(k));
        n = k;
    }
    if (D / n < 0.12 * m) {
        const int k = std::max(1, floorCount(D / (0.12 * m)));
        if (steps > 0) notes.push_back(std::to_string(steps) + " steps is too shallow for " + metresText(D, m) + ": " + std::to_string(k));
        n = k;
    }
    s.risers = n;
    s.escalators = escalator ? nEsc : 0;
    // escalators 1.6 m a band; the stair takes the rest (1.2 m at least), else fewer escalators
    while (s.escalators > 0 && W - 0.2 * m - s.escalators * 1.6 * m < 1.2 * m) --s.escalators;
    if (escalator && s.escalators < nEsc) notes.push_back("the hole fits " + std::to_string(s.escalators) + " escalator(s) beside the stair");
    s.stairWidth = W - 0.2 * m - s.escalators * 1.6 * m;
    double sr = 0, er = 0;
    stairProfile(D, n, m, sr);
    if (s.escalators) escalatorLine(D, m, er);
    s.run = std::max(sr, er);
    return s;
}

// The length of the hole that leaves headroom (kHead) over the stair and escalators where they go on under a deck
// `deck` thick (the ground's included).
double headroomLength(const StairPlan& s, double deck, double m)
{
    const double below = deck + kHead * m;
    double x = stairReach(s.D, s.risers, m, below);
    if (s.escalators) x = std::max(x, kEscFlat * m + std::max(0.0, below) / kEscSlope);
    return std::min(x, s.run);
}

// The stair, the escalators and the parapet in hole h; lining walls and a floor when there is no hall.
void makeStairs(Work& w, const Hole& h, const StairPlan& s, bool hall)
{
    const double m = w.m, z0 = h.z0, W = 2 * h.hw;
    const Pt E = h.entry();
    double run = 0;
    if (s.stairWidth > 0.5 * m) add(w, bld::Part::Site, 0, "below_stairs", uprightPrism(E + h.s * (-h.hw + 0.1 * m), z0, h.d, stairProfile(s.D, s.risers, m, run), s.stairWidth));
    ON_Brep *esc = nullptr, *glass = nullptr;
    for (int k = 0; k < s.escalators; ++k) {
        const double y0 = -h.hw + 0.1 * m + s.stairWidth + k * 1.6 * m;
        const Ring line = escalatorLine(s.D, m, run);
        // the truss under the walking line, 1 m deep, down to the floor at its foot
        const double f = kEscFlat * m;
        Ring body = line;
        body.push_back(Pt(line.back().x, -s.D));
        body.push_back(Pt(f + std::max(0.0, s.D - 1.0 * m) / kEscSlope, -s.D));
        body.push_back(Pt(f, -1.0 * m));
        body.push_back(Pt(0, -1.0 * m));
        append(esc, uprightPrism(E + h.s * y0, z0, h.d, body, 1.6 * m));
        // glass balustrades on its two edges, 0.95 m over the walking line
        Ring bal = line;
        for (auto it = line.rbegin(); it != line.rend(); ++it) bal.push_back(Pt(it->x, it->y + 0.95 * m));
        for (const double e : {0.12, 1.44}) append(glass, uprightPrism(E + h.s * (y0 + e * m), z0, h.d, bal, 0.04 * m));
    }
    add(w, bld::Part::Site, 0, "below_escalator", esc);
    add(w, bld::Part::Glass, 0, "below_balustrade", glass);
    // the parapet round the three sides people do not come in by
    const double pt = 0.25 * m, L = 2 * h.hl;
    auto at = [&](double x, double y) { return E + h.d * x + h.s * y; };
    const Ring u = {at(0, h.hw + pt), at(0, h.hw), at(L, h.hw), at(L, -h.hw), at(0, -h.hw), at(0, -h.hw - pt), at(L + pt, -h.hw - pt), at(L + pt, h.hw + pt)};
    add(w, bld::Part::Site, 0, "below_hole", prismUp(u, z0, kParapet * m));
    if (!hall) {
        Ring outer = h.ring(kWall * m), inner = h.ring();
        std::reverse(inner.begin(), inner.end());
        add(w, bld::Part::Site, 0, "below_hole_wall", slab(Region{outer, {inner}}, z0 - s.D - 0.4 * m, s.D + 0.4 * m));
        add(w, bld::Part::Site, 0, "below_floor", prismUp(h.ring(), z0 - s.D - 0.4 * m, 0.4 * m));
    }
    (void)W;
}

// A flight down D along d from E (a court's): the stair's own profile, `width` wide to the left of d.
void courtStair(Work& w, const Pt& E, const ON_2dVector& d, double D, double width, double z0)
{
    double run = 0;
    add(w, bld::Part::Site, 0, "below_stairs", uprightPrism(E, z0, d, stairProfile(D, ceilCount(D / (0.165 * w.m)), w.m, run), width));
}

double stairRun(double D, double m)
{
    double run = 0;
    stairProfile(D, ceilCount(D / (0.165 * m)), m, run);
    return run;
}

// ---- below_grade

Did belowGrade(const MoveContext& c, Work& w, std::vector<std::string>& notes)
{
    const Json& mv = *c.move;
    const double m = w.m;
    Frame f;
    std::string why;
    if (!frameOf(w, f, why)) return {{}, {}, why};
    if (mv.get("plot")) w.groundPlot = value(mv, "plot", 40, 5, 150);
    if (mv.get("margin")) w.groundMargin = value(mv, "margin", 5, 0, 40);
    const double z0 = f.z0, t = groundThickness(w), deck = t + kDeck * m;
    const int levels = int(value(mv, "storeys", 1, 0, 4));  // storeys under the ground
    const double levelH = metres(mv, "level_height", 5.5, 3, 12, m);
    double D = metres(mv, "depth", levelH / m, 2, 40, m);
    const std::string hallWord = word(mv, "hall", "auto");
    if (hallWord != "auto" && hallWord != "none") return {{}, {}, "hall is auto or none (not \"" + hallWord + "\")"};
    const Json* sh = mv.get("stair_hole");
    const Json* sc = mv.get("sunken_court");
    const double sinkAsk = mv.get("sink") ? metres(mv, "sink", 0, 0, 15, m) : 0;
    const int nWells = int(value(mv, "lightwells", 0, 0, 12));
    const bool wantStairs = sh ? truthy(sh, true) || sh->isObject() : !sc && !(sinkAsk > 0) && nWells == 0;
    const bool wantCourt = sc && (truthy(sc, true) || sc->isObject());
    // a hall under the ground where stairs or lightwells go down to it, or when asked for (storeys, hall, hall_size)
    const bool hall = levels > 0 && hallWord != "none" && (wantStairs || nWells > 0 || mv.get("storeys") || mv.get("hall") || mv.get("hall_size"));
    if (hall && D < deck + kHead * m + 0.5 * m) {
        D = deck + kHead * m + 0.5 * m;
        notes.push_back("the hall's floor set " + metresText(D, m) + " down to leave headroom under the deck");
    }
    static const Json kEmpty = Json::object();
    const Json& S = sh && sh->isObject() ? *sh : kEmpty;
    const Json& C = sc && sc->isObject() ? *sc : kEmpty;
    std::vector<std::string> said;

    // the building set down (a sunken hall; its roof a plaza when it goes down its whole height)
    if (sinkAsk > 0) {
        const double H = topOf(w) + w.rules.slab * m - z0;
        double sink = sinkAsk;
        if (sink > H) sink = H, notes.push_back("set down its whole height " + metresText(H, m) + ", no more");
        const bool plaza = sink >= H - 0.05 * m;
        lower(w, sink);
        w.sunk += sink;
        const double moat = metres(mv, "moat", plaza ? 0 : 2, 0, 10, m);
        Region grown, wallR;
        if (moat > 0 && bld::offsetRegion(Region{f.plan.outer, {}}, moat, grown) && grown.outer.size() >= 3 && bld::offsetRegion(Region{grown.outer, {}}, 0.3 * m, wallR)) {
            // steps down across the moat on the front: a flight in a channel of its own, toward the building
            ON_2dVector n;
            Pt mid;
            double half = 0;
            sideToward(f, f.front, n, mid, half);
            const double run = stairRun(sink, m), sw = std::min(3.0 * m, 2 * half);
            const Pt E = mid + n * (moat + run);  // its foot at the moat's edge, through the wall
            const Hole ch{mid + n * (moat + 0.3 * m + run / 2), -n, perp(-n), run / 2 + 0.3 * m, sw / 2, sink, z0};
            w.groundHoles.push_back(wallR.outer);
            w.groundHoles.push_back(ch.ring(0.3 * m));
            // the moat's wall and parapet (1 m over the ground) but where the channel comes through
            addBand(w, bld::Part::Site, "below_court", band(wallR.outer, grown.outer, {ch.ring()}, 1e-5 * m), z0 - sink - 0.4 * m, sink + 0.4 * m + 1.0 * m);
            addBand(w, bld::Part::Site, "below_floor", band(grown.outer, f.plan.outer, {}, 1e-5 * m), z0 - sink - 0.3 * m, 0.3 * m);
            courtStair(w, E + perp(-n) * (-sw / 2), -n, sink, sw, z0);
            // the channel's walls, up to the ground, not into the moat
            addBand(w, bld::Part::Site, "below_court", band(ch.ring(0.3 * m), ch.ring(), {wallR.outer}, 1e-5 * m), z0 - sink - 0.4 * m, sink + 0.4 * m);
            said.push_back("the building set " + metresText(sink, m) + " down in a court " + metresText(moat, m) + " wide, steps down on the " +
                           bld::compass(bld::bearing(n)));
        } else {
            w.groundHoles.push_back(f.plan.outer);
            said.push_back(plaza ? "the building set down its whole height " + metresText(sink, m) + ": its roof a plaza level with the ground"
                                 : "the building set " + metresText(sink, m) + " into the ground");
        }
        for (const Ring& court : f.plan.holes) w.groundHoles.push_back(court);
    }

    // stair holes
    std::vector<Hole> holes;
    StairPlan plan;
    bool tookBuilding = false;
    if (wantStairs) {
        const std::string where = word(S, "where", "mass"), toward = word(S, "toward", "front");
        ON_2dVector e;
        if (!wayOf(f, toward, e)) return {{}, {}, "stair_hole.toward \"" + toward + "\" is no side (front, back, side, left, end, N S E W ...)"};
        const bool atMass = where == "mass" || where == "centre" || where == "center";
        ON_2dVector sideN;
        Pt sideMid;
        double sideHalf = 0;
        if (!atMass) {
            ON_2dVector d;
            if (!wayOf(f, where, d)) return {{}, {}, "stair_hole.where \"" + where + "\" is no place (mass, front, back, side, left, end, N S E W ...)"};
            sideToward(f, d, sideN, sideMid, sideHalf);
        }
        double W = S.get("width") ? metres(S, "width", 5, 2.4, 20, m) : atMass ? std::clamp(2 * f.box.hv, 2.4 * m, 20 * m) : 5.0 * m;
        plan = planStairs(D, W, int(value(S, "steps", 0, 0, 200)), truthy(S.get("escalator"), false), int(value(S, "escalators", 2, 1, 3)), m, notes);
        const double Lmin = hall ? headroomLength(plan, deck, m) : plan.run;
        double L = S.get("length") ? metres(S, "length", 12, 3, 60, m) : atMass ? 2 * f.box.hu : std::clamp(plan.run, 3.0 * m, 40.0 * m);
        if (!hall && L > plan.run) L = plan.run;
        if (L < Lmin - 1e-9 * m) {
            if (S.get("length")) notes.push_back("the stair hole made " + metresText(Lmin, m) + " long: " + (hall ? "headroom over the stair under the deck" : "no hall: the whole stair is open"));
            L = Lmin;
        }
        int count = int(value(S, "count", 1, 1, 4));
        if (atMass && count > 1) notes.push_back("one stair hole in the building's place (count is for holes beside it)"), count = 1;
        for (int i = 0; i < count; ++i) {
            Hole h;
            h.z0 = z0, h.depth = D, h.hl = L / 2, h.hw = W / 2;
            if (atMass) {
                // along the building's long side, entered from the end nearer `toward`
                const ON_2dVector a = f.box.u * e >= 0 ? f.box.u : -f.box.u;
                h.d = -a;
                h.c = f.box.c;
            } else {
                // off the side, going down toward the building, entered from the far end
                h.d = -sideN;
                const ON_2dVector tt = perp(sideN);
                const double gap = metres(S, "gap", 3, 0, 60, m), sp = S.get("spacing") ? metres(S, "spacing", 10, 3, 60, m) : W + 4 * m;
                const double off = value(S, "offset", 0, -1, 1) * std::max(0.0, sideHalf - W / 2) + (i - (count - 1) / 2.0) * sp;
                h.c = sideMid + sideN * (gap + L / 2) + tt * off;
            }
            h.s = perp(h.d);
            holes.push_back(h);
        }
        if (atMass) {
            // the entrance's mass is its hole: what stood above the ground goes
            std::vector<std::shared_ptr<const bld::Piece>> kept;
            for (const auto& p : w.pieces)
                if (p && p->part == bld::Part::Site) kept.push_back(p);
            tookBuilding = kept.size() != w.pieces.size();
            w.pieces = std::move(kept);
        }
    }

    // lightwells over the hall (decided before the deck is cut)
    // the hall: under the building and the stairs' feet, 3 m round, unless hall_size says
    double ha0 = -f.box.hu, ha1 = f.box.hu, hb0 = -f.box.hv, hb1 = f.box.hv;
    for (const Hole& h : holes) {
        const Pt E = h.entry();
        for (const Pt& p : {E + h.s * h.hw, E - h.s * h.hw, E + h.d * plan.run + h.s * h.hw, E + h.d * plan.run - h.s * h.hw}) {
            ha0 = std::min(ha0, f.along(p)), ha1 = std::max(ha1, f.along(p));
            hb0 = std::min(hb0, f.across(p)), hb1 = std::max(hb1, f.across(p));
        }
    }
    ha0 -= 3 * m, ha1 += 3 * m, hb0 -= 3 * m, hb1 += 3 * m;
    if (const Json* hs = mv.get("hall_size"); hs && hs->isArray() && hs->items.size() >= 2 && hs->items[0].isNumber() && hs->items[1].isNumber()) {
        const double ca = (ha0 + ha1) / 2, cb = (hb0 + hb1) / 2;
        const double la = std::clamp(hs->items[0].n, 4.0, 300.0) * m / 2, lb = std::clamp(hs->items[1].n, 4.0, 300.0) * m / 2;
        ha0 = ca - la, ha1 = ca + la, hb0 = cb - lb, hb1 = cb + lb;
    }
    const Pt hc = f.box.c + f.box.u * ((ha0 + ha1) / 2) + f.v * ((hb0 + hb1) / 2);
    const double hhu = (ha1 - ha0) / 2, hhv = (hb1 - hb0) / 2;
    std::vector<Ring> wells;
    if (nWells > 0) {
        if (!hall) notes.push_back("no hall under the ground: no lightwells");
        else {
            const double size = metres(mv, "lightwell_size", 2, 1, 6, m);
            const double sp = (2 * hhu - 2 * m) / nWells;
            for (int i = 0; i < nWells; ++i) {
                const Pt p = hc + f.box.u * (-hhu + 1 * m + sp * (i + 0.5));
                bool clash = sp < size + 0.6 * m;
                // not under a building that stays (its floor would cover it)
                if (!tookBuilding && std::any_of(w.pieces.begin(), w.pieces.end(), [](const auto& q) { return q && q->part != bld::Part::Site; }) &&
                    dn::urban::inRing(f.plan.outer, p))
                    clash = true;
                for (const Hole& h : holes) {
                    const Pt q = p - h.c;
                    if (std::fabs(q * h.d) < h.hl + size / 2 + 1 * m && std::fabs(q * h.s) < h.hw + size / 2 + 1 * m) clash = true;
                }
                if (!clash) wells.push_back(rectAt(p, f.box.u, f.v, size / 2 + 0.25 * m, size / 2 + 0.25 * m));
            }
            if (int(wells.size()) < nWells)
                notes.push_back(std::to_string(wells.size()) + " of " + std::to_string(nWells) + " lightwells fit clear of the stair holes and the building");
        }
    }

    // the sunken court
    Ring courtRing;
    if (wantCourt) {
        const std::string where = word(C, "where", "front");
        ON_2dVector d;
        if (!wayOf(f, where, d)) return {{}, {}, "sunken_court.where \"" + where + "\" is no side (front, back, side, left, end, N S E W ...)"};
        ON_2dVector n;
        Pt mid;
        double half = 0;
        sideToward(f, d, n, mid, half);
        const double cd = metres(C, "depth", std::min(D / m, 4.5), 1, 15, m);
        double cl = 12 * m, cw = 8 * m;
        if (const Json* sz = C.get("size")) {
            if (sz->isNumber()) cl = cw = std::clamp(sz->n, 3.0, 80.0) * m;
            else if (sz->isArray() && sz->items.size() >= 2 && sz->items[0].isNumber() && sz->items[1].isNumber())
                cl = std::clamp(sz->items[0].n, 3.0, 80.0) * m, cw = std::clamp(sz->items[1].n, 3.0, 80.0) * m;
        }
        if (C.get("length")) cl = metres(C, "length", 12, 3, 80, m);
        if (C.get("width")) cw = metres(C, "width", 8, 3, 80, m);
        const std::string access = word(C, "access", "stairs");
        if (access != "stairs" && access != "ramp") return {{}, {}, "sunken_court.access is stairs or ramp (not \"" + access + "\")"};
        const double stairW = 1.8 * m;
        double run = access == "ramp" ? cd * 12 + 1.5 * m : stairRun(cd, m);
        std::string how = access;
        if (access == "ramp" && run > 40 * m) {
            notes.push_back("a ramp down " + metresText(cd, m) + " would run " + metresText(run, m) + ": stairs instead");
            run = stairRun(cd, m), how = "stairs";
        }
        if (cl < run + 2 * m) {
            cl = run + 2 * m;
            notes.push_back("the court made " + metresText(cl, m) + " long to take its " + how);
        }
        if (cw < stairW + 2 * m) cw = stairW + 2 * m;
        const ON_2dVector tt = perp(n);
        const double gap = metres(C, "gap", 4, 0, 60, m);
        const Pt cc = mid + n * (gap + cw / 2) + tt * (value(C, "offset", 0, -1, 1) * std::max(0.0, half - cl / 2));
        const Ring inner = rectAt(cc, tt, n, cl / 2, cw / 2);
        Ring o = rectAt(cc, tt, n, cl / 2 + 0.3 * m, cw / 2 + 0.3 * m), in = inner;
        courtRing = o;
        w.groundHoles.push_back(o);
        std::reverse(in.begin(), in.end());
        add(w, bld::Part::Site, 0, "below_court", slab(Region{o, {in}}, z0 - cd - 0.4 * m, cd + 0.4 * m));
        add(w, bld::Part::Site, 0, "below_floor", prismUp(inner, z0 - cd - 0.4 * m, 0.4 * m));
        // the way down along the far long side, from its left end (seen from the building); a parapet round the rest
        const Pt E = cc - tt * (cl / 2) + n * (cw / 2);
        if (how == "ramp") {
            const Ring prof = {Pt(0, 0), Pt(run - 1.5 * m, -cd), Pt(run, -cd), Pt(run, -cd - 0.3 * m), Pt(0, -0.3 * m)};
            add(w, bld::Part::Site, 0, "below_stairs", uprightPrism(E - n * stairW, z0, tt, prof, stairW));
        } else {
            courtStair(w, E - n * stairW, tt, cd, stairW, z0);
        }
        // the parapet: round the court but the stair's top (its first 1.2 m on the far side)
        auto at = [&](double x, double y) { return cc + tt * x + n * y; };
        const double pt = 0.25 * m, hl = cl / 2, hw = cw / 2;
        const Ring par = {at(-hl + 1.2 * m, hw + pt), at(-hl + 1.2 * m, hw), at(hl, hw), at(hl, -hw), at(-hl, -hw), at(-hl, hw - stairW), at(-hl - pt, hw - stairW),
                          at(-hl - pt, -hw - pt), at(hl + pt, -hw - pt), at(hl + pt, hw + pt)};
        add(w, bld::Part::Site, 0, "below_court", prismUp(par, z0, 1.0 * m));
        w.site.push_back({"court", cc, n, 0, cl / 2, cw / 2, z0 - cd});
        said.push_back("a sunken court " + metresText(cl, m) + " x " + metresText(cw, m) + ", " + metresText(cd, m) + " down, " + how + " on its far side, " +
                       metresText(gap, m) + " off the " + bld::compass(bld::bearing(n)) + " side");
    }

    // the hall: a deck under the ground, walls and a floor each level
    if (hall) {
        Ring outerR = rectAt(hc, f.box.u, f.v, hhu + kWall * m, hhv + kWall * m), innerR = rectAt(hc, f.box.u, f.v, hhu, hhv);
        std::vector<Ring> cuts;
        for (const Hole& h : holes) cuts.push_back(h.ring());
        for (const Ring& r : wells) cuts.push_back(r);
        if (courtRing.size() >= 3) cuts.push_back(courtRing);
        std::vector<dn::urban::Seg> segs;
        dn::urban::addSegments(outerR, segs);
        for (const Ring& r : cuts) dn::urban::addSegments(r, segs);
        const auto deckR = dn::urban::regionWhere(segs, 1e-5 * m, [&](const Pt& p) {
            if (!dn::urban::inRing(outerR, p)) return false;
            for (const Ring& r : cuts)
                if (dn::urban::inRing(r, p)) return false;
            return true;
        });
        ON_Brep* dk = nullptr;
        for (const Region& r : deckR) append(dk, slab(r, z0 - deck, kDeck * m));
        add(w, bld::Part::Site, 0, "below_roof", dk);
        Ring in = innerR;
        std::reverse(in.begin(), in.end());
        double ceiling = z0 - deck;
        for (int k = 0; k < levels; ++k) {
            const double zf = z0 - D - k * levelH;
            add(w, bld::Part::Site, 0, "below_wall", slab(Region{outerR, {in}}, zf, ceiling - zf));
            add(w, bld::Part::Site, 0, "below_floor", prismUp(outerR, zf - 0.4 * m, 0.4 * m));
            ceiling = zf - 0.4 * m;
        }
        said.push_back("a hall " + metresText(2 * hhu, m) + " x " + metresText(2 * hhv, m) + ", " + std::to_string(levels) + (levels == 1 ? " level" : " levels") +
                       ", its floor " + metresText(D, m) + " under the ground");
        // the lightwells: a kerb through the deck, a glass lid 0.3 m over the ground
        ON_Brep *kerb = nullptr, *lid = nullptr;
        for (const Ring& r : wells) {
            Region in;
            if (!bld::offsetRegion(Region{r, {}}, -0.25 * m, in) || in.outer.size() < 3) continue;
            Ring rr = in.outer;
            std::reverse(rr.begin(), rr.end());
            append(kerb, slab(Region{r, {rr}}, z0 - deck, deck + 0.3 * m));
            append(lid, prismUp(r, z0 + 0.3 * m, 0.04 * m));
            w.groundHoles.push_back(r);
        }
        add(w, bld::Part::Site, 0, "below_kerb", kerb);
        add(w, bld::Part::Glass, 0, "below_lightwell", lid);
        if (!wells.empty()) said.push_back(std::to_string(wells.size()) + " lightwells over it");
    }

    for (const Hole& h : holes) {
        makeStairs(w, h, plan, hall);
        w.groundHoles.push_back(h.ring(hall ? 0 : kWall * m));
        w.site.push_back({"stair_hole", h.c, h.d, 0, h.hl, h.hw, z0 - D});
    }
    if (!holes.empty()) {
        const Hole& h = holes.front();
        said.insert(said.begin(), std::string(holes.size() > 1 ? std::to_string(holes.size()) + " stair holes " : "a stair hole ") + metresText(2 * h.hl, m) + " x " +
                                      metresText(2 * h.hw, m) + " down " + metresText(D, m) + " (" + std::to_string(plan.risers) + " steps" +
                                      (plan.escalators ? ", " + std::to_string(plan.escalators) + (plan.escalators == 1 ? " escalator" : " escalators") : std::string()) +
                                      "), entered from the " + bld::compass(bld::bearing(-h.d)) +
                                      (tookBuilding ? "; the building above the ground taken off: the entrance is its hole" : std::string()));
    }
    if (said.empty()) return {{}, "nothing asked below the ground (stair_hole, sunken_court, sink, lightwells)", {}};
    refreshGround(w, true);
    std::string out;
    for (const auto& s : said) out += (out.empty() ? "" : "; ") + s;
    return {out, {}, {}};
}

// ---- ground_plane

Did groundPlane(const MoveContext& c, Work& w, std::vector<std::string>&)
{
    const Json& mv = *c.move;
    Frame f;
    std::string why;
    if (!frameOf(w, f, why)) return {{}, {}, why};
    w.groundMargin = value(mv, "margin", 5, 0, 40);
    w.groundPlot = value(mv, "plot", 40, 5, 150);
    w.groundThick = value(mv, "thickness", 0.3, 0.1, 1);
    refreshGround(w, true);
    return {"a ground plane " + num(w.groundMargin) + " m past what stands on it, " + metresText(groundThickness(w), w.m) + " thick" +
                (w.groundHoles.empty() ? std::string() : ", open in " + std::to_string(w.groundHoles.size()) + (w.groundHoles.size() == 1 ? " place" : " places")),
            {}, {}};
}

// ---- measures

std::once_flag g_measures;

double groundTop(const fit::Building& b, bool& has)
{
    has = false;
    double z = 0;
    for (const auto& p : b.parts)
        if (p.part == "site" && p.kind == "site_ground" && p.geometry) {
            ON_BoundingBox bb = p.geometry->BoundingBox();
            z = has ? std::max(z, bb.m_max.z) : bb.m_max.z, has = true;
        }
    if (!has)
        for (const auto& g : b.masses)
            if (g) {
                const ON_BoundingBox bb = g->BoundingBox();
                z = has ? std::min(z, bb.m_min.z) : bb.m_min.z, has = true;
            }
    return z;
}

double loopArea(const ON_Brep& b, const ON_BrepLoop& l)
{
    std::vector<ON_3dPoint> pts;
    for (int k = 0; k < l.m_ti.Count(); ++k) {
        const ON_BrepTrim& t = b.m_T[l.m_ti[k]];
        if (t.m_vi[0] >= 0) pts.push_back(b.m_V[t.m_vi[0]].point);
    }
    double a = 0;
    for (size_t i = 0; i < pts.size(); ++i) {
        const ON_3dPoint &p = pts[i], &q = pts[(i + 1) % pts.size()];
        a += p.x * q.y - q.x * p.y;
    }
    return std::fabs(a) / 2;
}

}  // namespace

Did defaultHole(const MoveContext& c, Work& w, std::vector<std::string>& notes)
{
    static const Json kNone = Json::object();
    MoveContext c2 = c;
    c2.move = &kNone;
    return belowGrade(c2, w, notes);
}

void addBelowMoves(std::vector<MoveKind>& v)
{
    auto what = [](const char* op) { return info(op) ? info(op)->what.c_str() : ""; };
    auto zh = [](const char* op) { return info(op) ? info(op)->whatZh.c_str() : ""; };
    v.push_back(buildingMove("ground_plane", what("ground_plane"), zh("ground_plane"), groundPlane));
    v.push_back(buildingMove("below_grade", what("below_grade"), zh("below_grade"), belowGrade));
    addCoverMove(v);
}

void registerBelowMeasures()
{
    std::call_once(g_measures, [] {
        fit::addPartsMeasure("below_grade_depth", "card 74C8: how far under the ground the deepest level below it is (its floor's top; metres)", "m",
                             [](const fit::Building& b, double& v, std::string& why) {
                                 bool has = false;
                                 const double zg = groundTop(b, has);
                                 double floor = 0, any = 0;
                                 bool hasFloor = false, hasAny = false;
                                 for (const auto& p : b.parts) {
                                     if (!p.geometry || p.kind.rfind("below_", 0) != 0) continue;
                                     const ON_BoundingBox bb = p.geometry->BoundingBox();
                                     if (p.kind == "below_floor") floor = hasFloor ? std::min(floor, bb.m_max.z) : bb.m_max.z, hasFloor = true;
                                     any = hasAny ? std::min(any, bb.m_min.z) : bb.m_min.z, hasAny = true;
                                 }
                                 if (!hasAny) return why = "nothing below the ground", false;
                                 v = std::max(0.0, (zg - (hasFloor ? floor : any)) / (b.metre > 0 ? b.metre : 1));
                                 return true;
                             });
        fit::addPartsMeasure("stair_hole_count", "card 74C8: the stair holes cut down through the ground (each with its parapet)", "count",
                             [](const fit::Building& b, double& v, std::string&) {
                                 v = 0;
                                 for (const auto& p : b.parts)
                                     if (p.kind == "below_hole") ++v;
                                 return true;
                             });
        fit::addPartsMeasure("ground_open_share", "card 74C8: the share of the ground plane left open where something goes down (holes, courts, sunken rings, pools)",
                             "share", [](const fit::Building& b, double& v, std::string& why) {
                                 double outer = 0, open = 0;
                                 for (const auto& p : b.parts) {
                                     if (p.kind != "site_ground") continue;
                                     const ON_Brep* br = ON_Brep::Cast(p.geometry.get());
                                     if (!br) continue;
                                     const double top = br->BoundingBox().m_max.z, eps = 1e-6 * std::max(1.0, std::fabs(top));
                                     for (int fi = 0; fi < br->m_F.Count(); ++fi) {
                                         const ON_BrepFace& fc = br->m_F[fi];
                                         const ON_BrepLoop* ol = fc.OuterLoop();
                                         if (!ol || ol->m_ti.Count() == 0) continue;
                                         const int vi = br->m_T[ol->m_ti[0]].m_vi[0];
                                         if (vi < 0 || std::fabs(br->m_V[vi].point.z - top) > eps * 100) continue;
                                         // a level face at the top (an upright face has its loop's points at two heights)
                                         bool level = true;
                                         for (int k = 0; k < ol->m_ti.Count() && level; ++k) {
                                             const int vk = br->m_T[ol->m_ti[k]].m_vi[0];
                                             if (vk >= 0 && std::fabs(br->m_V[vk].point.z - top) > eps * 100) level = false;
                                         }
                                         if (!level) continue;
                                         outer += loopArea(*br, *ol);
                                         for (int li = 0; li < fc.m_li.Count(); ++li) {
                                             const ON_BrepLoop& l = br->m_L[fc.m_li[li]];
                                             if (l.m_type == ON_BrepLoop::inner) open += loopArea(*br, l);
                                         }
                                     }
                                 }
                                 if (!(outer > 0)) return why = "no ground plane", false;
                                 v = open / outer;
                                 return true;
                             });
    });
}

}  // namespace dn::arch::moves::impl

namespace dn::arch::belowgrade {
void registerMeasures() { dn::arch::moves::impl::registerBelowMeasures(); }
}  // namespace dn::arch::belowgrade

namespace {
// The measures in the shared table when the program starts (as RepeatUnit.cpp's).
[[maybe_unused]] const bool kRegistered = (dn::arch::belowgrade::registerMeasures(), true);
}  // namespace

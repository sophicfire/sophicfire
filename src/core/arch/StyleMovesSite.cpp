// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74C4 (docs/commands/batch74_design_moves_library.md "74C4"): the site elements a style or a move puts round the
// building (StyleMoves.h): a reflecting pool, a procession path, a name wall, a field of posts, a sunken ring and an arc
// enclosure. Each stands relative to the mass (on the side `where` names: front, back, end, side, a compass word; a pool
// on the roof or in the court; a path aimed at a ring, a name wall beyond a pool) and inside the plot (the mass's box
// grown by `plot` metres on every side: an element too big for it is made smaller, and says so). Pieces are Building
// Rules' part Site, each of its own kind (site_pool, site_water, site_path, site_wall, site_name_wall, site_names,
// site_post, site_ring, site_floor, site_steps, site_pier, site_eave), on the layer Building::Site, in water, paving,
// stone and metal. Posts under the roof are the building's columns (part Wall, kind column). Our own methods, written
// from the general way each element is laid out (docs/案例笔记/手法索引.md 49, 50, 51, 86, 87, 88), never from a work.
#include <algorithm>
#include "core/SameRandom.h"
#include <cmath>
#include <random>

#include "core/arch/MassOps.h"
#include "core/arch/StyleMovesImpl.h"

namespace dn::arch::moves::impl {

namespace {

using dn::form::MoveContext;
using dn::form::MoveKind;
using Mark = Work::SiteMark;

ON_3dVector v3(const ON_2dVector& v) { return ON_3dVector(v.x, v.y, 0); }
ON_2dVector perp(const ON_2dVector& v) { return ON_2dVector(-v.y, v.x); }  // a quarter turn left
double lenOf(const ON_2dVector& v) { return std::sqrt(v.x * v.x + v.y * v.y); }
ON_2dVector unit(const ON_2dVector& v) { return lenOf(v) > 0 ? v / lenOf(v) : ON_2dVector(0, -1); }

// The ground the elements stand on: the mass's ground plan, its box, the plot round it.
struct Ground {
    Region plan;
    dn::urban::Obb box;
    ON_2dVector v{0, 1};  // across the box
    ON_2dVector front{0, -1};
    double z0 = 0, m = 1, margin = 0;
    double along(const Pt& p) const { return (p - box.c) * box.u; }
    double across(const Pt& p) const { return (p - box.c) * v; }
    bool inPlot(const Pt& p, double tol) const { return std::fabs(along(p)) <= box.hu + margin + tol && std::fabs(across(p)) <= box.hv + margin + tol; }
    // How far a ray from p along d runs before it leaves the plot.
    double toEdge(const Pt& p, const ON_2dVector& d) const
    {
        double s = 1e300;
        const double a0 = along(p), c0 = across(p), da = d * box.u, dc = d * v;
        const double A = box.hu + margin, C = box.hv + margin;
        if (da > 1e-9) s = std::min(s, (A - a0) / da);
        if (da < -1e-9) s = std::min(s, (-A - a0) / da);
        if (dc > 1e-9) s = std::min(s, (C - c0) / dc);
        if (dc < -1e-9) s = std::min(s, (-C - c0) / dc);
        return std::max(0.0, s);
    }
};

bool groundOf(const Json& mv, const Work& w, Ground& g, std::string& why)
{
    if (!w.base || w.base->storeys.empty()) return why = "no building yet", false;
    g.m = w.m;
    g.plan = w.base->storeys.front().plan;
    if (g.plan.outer.size() < 3) return why = "the building has no ground plan", false;
    g.box = boxOf(g.plan);
    g.v = perp(g.box.u);
    g.z0 = w.in ? w.in->z0 : footOf(w);
    g.margin = metres(mv, "plot", 40, 5, 150, w.m);
    if (w.in && lenOf(w.in->facing) > 0) g.front = unit(w.in->facing);
    return true;
}

// A side of the box: its outward normal, the way along it (a quarter turn left of n), its middle, half its length, how
// far the plot reaches past it and half the plot's width along it.
struct Side {
    ON_2dVector n, t;
    Pt mid;
    double half = 0, reach = 0, spread = 0;
    std::string name;
};

// The way a word points: front (the street side; south when unknown), back, side (to the right seen from the front),
// left, end (the long axis' end on the right), or a compass word.
bool wayOf(const Ground& g, const std::string& w, ON_2dVector& d)
{
    const ON_2dVector rightOf(-g.front.y, g.front.x);  // seen from the front (looking along -front), the right: -front turned clockwise
    if (w == "front" || w.empty()) d = g.front;
    else if (w == "back") d = -g.front;
    else if (w == "side" || w == "right") d = rightOf;
    else if (w == "left") d = -rightOf;
    else if (w == "end") d = g.box.u * rightOf >= 0 ? g.box.u : -g.box.u;
    else if (w == "n") d = ON_2dVector(0, 1);
    else if (w == "s") d = ON_2dVector(0, -1);
    else if (w == "e") d = ON_2dVector(1, 0);
    else if (w == "w") d = ON_2dVector(-1, 0);
    else if (w == "ne" || w == "nw" || w == "se" || w == "sw") d = unit(ON_2dVector(w[1] == 'e' ? 1 : -1, w[0] == 'n' ? 1 : -1));
    else return false;
    return true;
}

Side sideToward(const Ground& g, const ON_2dVector& dir)
{
    const ON_2dVector c[4] = {g.box.u, -g.box.u, g.v, -g.v};
    int best = 0;
    double bd = -2;
    for (int k = 0; k < 4; ++k)
        if (c[k] * dir > bd) bd = c[k] * dir, best = k;
    Side s;
    s.n = c[best];
    s.t = perp(s.n);
    const bool alongU = best < 2;
    s.mid = g.box.c + s.n * (alongU ? g.box.hu : g.box.hv);
    s.half = alongU ? g.box.hv : g.box.hu;
    s.reach = g.margin;
    s.spread = s.half + g.margin;
    s.name = bld::compass(bld::bearing(s.n));
    return s;
}

// Where an element stands: `where` (or `at`), checked; false with why when it is no place.
bool sideOf(const Json& mv, const Ground& g, const std::string& fallback, Side& s, std::string& why)
{
    const std::string w = word(mv, "where", word(mv, "at", fallback));
    ON_2dVector d;
    if (!wayOf(g, w, d)) return why = "where \"" + w + "\" is no side (front, back, side, left, end, N S E W NE ...)", false;
    s = sideToward(g, d);
    return true;
}

// A rectangle round c, half sides ht along t and hn along n.
Ring rect(const Pt& c, const ON_2dVector& t, const ON_2dVector& n, double ht, double hn)
{
    return {c - t * ht - n * hn, c + t * ht - n * hn, c + t * ht + n * hn, c - t * ht + n * hn};
}

// An arc's points round c from angle a0 to a1 (radians from +x), k segments.
Ring arcPts(const Pt& c, double r, double a0, double a1, int k)
{
    Ring out;
    for (int i = 0; i <= k; ++i) {
        const double a = a0 + (a1 - a0) * i / k;
        out.push_back(c + ON_2dVector(std::cos(a), std::sin(a)) * r);
    }
    return out;
}

int segmentsFor(double r, double sweep, double m) { return std::clamp(int(std::ceil(r * sweep / (1.2 * m))), 12, 96); }

const Mark* lastMark(const Work& w, const std::string& kind)
{
    for (auto it = w.site.rbegin(); it != w.site.rend(); ++it)
        if (it->kind == kind) return &*it;
    return nullptr;
}

// The size asked for: size [along, across] or a number (both), else length / width; -1 where not given (metres).
void sizeOf(const Json& mv, double& L, double& W)
{
    L = W = -1;
    if (const Json* s = mv.get("size")) {
        if (s->isNumber()) L = W = s->n;
        else if (s->isArray() && s->items.size() >= 2 && s->items[0].isNumber() && s->items[1].isNumber()) L = s->items[0].n, W = s->items[1].n;
    }
    if (const Json* x = mv.get("length"); x && x->isNumber()) L = x->n;
    if (const Json* x = mv.get("width"); x && x->isNumber()) W = x->n;
}

bool truthy(const Json& mv, const char* key, bool fallback)
{
    const Json* v = mv.get(key);
    if (!v) return fallback;
    if (v->isBool()) return v->b;
    if (v->isNumber()) return v->n != 0;
    if (v->isString()) return v->s == "true" || v->s == "yes" || v->s == "1";
    return fallback;
}

double roofTopOf(const Work& w) { return topOf(w) + w.rules.slab * w.m; }

// ---- a reflecting pool

Did reflectingPool(const MoveContext& c, Work& w, std::vector<std::string>& notes)
{
    const Json& mv = *c.move;
    const double m = w.m;
    Ground g;
    std::string why;
    if (!groundOf(mv, w, g, why)) return {{}, {}, why};
    const double depth = metres(mv, "depth", 0.3, 0.1, 0.5, m);
    const std::string edge = word(mv, "edge", "wall");
    if (edge != "wall" && edge != "flush") return {{}, {}, "edge is wall or flush (not \"" + edge + "\")"};
    double L0, W0;
    sizeOf(mv, L0, W0);
    std::string where = word(mv, "where", word(mv, "at", "front"));
    const double cope = 0.4 * m;
    // on the roof: inside the top plan's edge by 1.2 m, its kerb standing on the roof slab
    if (where == "roof") {
        const std::string roof = w.rules.roof;
        if (!roof.empty() && roof != "flat") return {{}, "a pool on the roof needs a flat roof (this one is " + roof + ")", {}};
        const bld::Storey& top = w.base->storeys.back();
        const dn::urban::Obb tb = boxOf(top.plan);
        Region outer;
        if (L0 > 0 || W0 > 0) {
            const double hu = std::min(L0 > 0 ? L0 * m / 2 : tb.hu, tb.hu - 1.2 * m), hv = std::min(W0 > 0 ? W0 * m / 2 : tb.hv, tb.hv - 1.2 * m);
            if (hu < 1 * m || hv < 1 * m) return {{}, "the roof is too small for a pool", {}};
            outer.outer = rect(tb.c, tb.u, perp(tb.u), hu, hv);
        } else if (!bld::offsetRegion(Region{top.plan.outer, {}}, -1.2 * m, outer) || outer.outer.size() < 3) {
            return {{}, "the roof is too small for a pool", {}};
        }
        Region inner;
        if (!bld::offsetRegion(Region{outer.outer, {}}, -0.3 * m, inner) || inner.outer.size() < 3) return {{}, "the roof is too small for a pool", {}};
        const double z = roofTopOf(w);
        Region kerb{outer.outer, {}};
        Ring hole = inner.outer;
        std::reverse(hole.begin(), hole.end());
        kerb.holes.push_back(hole);
        const int n = int(w.base->storeys.size());
        add(w, bld::Part::Site, n, "site_pool", slab(kerb, z, depth + 0.12 * m));
        add(w, bld::Part::Site, n, "site_water", slab(Region{inner.outer, {}}, z, depth));
        const dn::urban::Obb pb = boxOf(outer);
        w.site.push_back({"pool", pb.c, perp(pb.u), 0, pb.hu, pb.hv, z + depth});
        return {"a pool on the roof " + metresText(2 * pb.hu, m) + " x " + metresText(2 * pb.hv, m) + ", " + metresText(depth, m) + " deep", {}, {}};
    }
    // in the court: the largest court's plan less 1 m
    if (where == "centre" || where == "center" || where == "court") {
        const Ring* court = nullptr;
        double best = 0;
        for (const Ring& h : g.plan.holes)
            if (std::fabs(dn::urban::signedArea(h)) > best) best = std::fabs(dn::urban::signedArea(h)), court = &h;
        if (court) {
            Ring r = *court;
            if (dn::urban::signedArea(r) < 0) std::reverse(r.begin(), r.end());
            Region in1, in2;
            if (!bld::offsetRegion(Region{r, {}}, -1.0 * m, in1) || in1.outer.size() < 3 || !bld::offsetRegion(Region{in1.outer, {}}, -cope, in2) || in2.outer.size() < 3)
                return {{}, "the court is too small for a pool", {}};
            const double wt = edge == "wall" ? g.z0 + 0.35 * m : g.z0 - 0.03 * m, wb = wt - depth;
            Region kerb{in1.outer, {}};
            Ring hole = in2.outer;
            std::reverse(hole.begin(), hole.end());
            kerb.holes.push_back(hole);
            auto* basin = slab(kerb, wb - 0.2 * m, (edge == "wall" ? g.z0 + 0.45 * m : g.z0) - (wb - 0.2 * m));
            if (ON_Brep* f = slab(Region{in2.outer, {}}, wb - 0.2 * m, 0.2 * m)) basin->Append(*f), delete f;
            add(w, bld::Part::Site, 0, "site_pool", basin);
            add(w, bld::Part::Site, 0, "site_water", slab(Region{in2.outer, {}}, wb, depth));
            const dn::urban::Obb pb = boxOf(in1);
            w.site.push_back({"pool", pb.c, perp(pb.u), 0, pb.hu, pb.hv, wt});
            w.groundHoles.push_back(in1.outer);  // card 74C8: the basin sits in the ground
            refreshGround(w, true, g.margin / m);
            return {"a pool filling the court, " + metresText(depth, m) + " deep, edge " + edge, {}, {}};
        }
        notes.push_back("no court for the pool: it stands in front");
        where = "front";
    }
    ON_2dVector d;
    if (!wayOf(g, where, d)) return {{}, {}, "where \"" + where + "\" is no place for a pool (front, back, side, end, N S E W ..., roof, centre)"};
    const Side s = sideToward(g, d);
    const double gap = metres(mv, "gap", 3, 0, 40, m);
    double W = W0 > 0 ? std::clamp(W0, 2.0, 200.0) * m : std::clamp(0.4 * (s.reach - gap), 2.0 * m, 12.0 * m);
    double L = L0 > 0 ? std::clamp(L0, 2.0, 200.0) * m : std::clamp(1.6 * s.half, 4.0 * m, 60.0 * m);
    bool smaller = false;
    if (W > s.reach - gap - 0.5 * m) W = s.reach - gap - 0.5 * m, smaller = true;
    if (L > 2 * s.spread - 1 * m) L = 2 * s.spread - 1 * m, smaller = true;
    if (W < 1.5 * m || L < 2 * m) return {{}, "no room for a pool " + metresText(gap, m) + " off the " + s.name + " side inside the plot (plot " + metresText(g.margin, m) + ")", {}};
    if (smaller) notes.push_back("the pool made smaller to fit the plot");
    const double off = value(mv, "offset", 0, -1, 1) * std::max(0.0, s.spread - L / 2 - 0.5 * m);
    const Pt cc = s.mid + s.n * (gap + W / 2) + s.t * off;
    const double wt = edge == "wall" ? g.z0 + 0.35 * m : g.z0 - 0.03 * m, wb = wt - depth;
    Region kerb{rect(cc, s.t, s.n, L / 2, W / 2), {}};
    Ring hole = rect(cc, s.t, s.n, L / 2 - cope, W / 2 - cope);
    std::reverse(hole.begin(), hole.end());
    kerb.holes.push_back(hole);
    auto* basin = slab(kerb, wb - 0.2 * m, (edge == "wall" ? g.z0 + 0.45 * m : g.z0) - (wb - 0.2 * m));
    if (ON_Brep* f = prismUp(rect(cc, s.t, s.n, L / 2 - cope, W / 2 - cope), wb - 0.2 * m, 0.2 * m)) basin->Append(*f), delete f;
    add(w, bld::Part::Site, 0, "site_pool", basin);
    add(w, bld::Part::Site, 0, "site_water", prismUp(rect(cc, s.t, s.n, L / 2 - cope, W / 2 - cope), wb, depth));
    // Card 74K: a memorial's water stands off the building on its approach: a paved forecourt between the facade and the
    // pool (as long as the pool), and a causeway across the pool's middle on the approach axis, the paving a hand above
    // the ground (74J: a bare rectangle of water hugging the hall read as a villa's swimming pool)
    std::string more;
    const double pave = 0.06 * m;
    if (truthy(mv, "forecourt", false) && gap > 1.0 * m) {
        const Pt fc = s.mid + s.n * (gap / 2) + s.t * off;
        add(w, bld::Part::Site, 0, "site_path", prismUp(rect(fc, s.t, s.n, L / 2, gap / 2), g.z0 - 0.2 * m, 0.2 * m + pave));
        more += ", a paved forecourt " + metresText(gap, m) + " deep before it";
    }
    if (truthy(mv, "causeway", false) && L > 6 * m) {
        const double cw = std::clamp(0.12 * L, 2.4 * m, 4.0 * m), out = std::min(4.0 * m, std::max(0.0, s.reach - gap - W - 0.2 * m));
        const Pt c2 = s.mid + s.n * (gap + (W + out) / 2) + s.t * off;
        add(w, bld::Part::Site, 0, "site_path", prismUp(rect(c2, s.t, s.n, cw / 2, (W + out) / 2), wb - 0.2 * m, (g.z0 + pave) - (wb - 0.2 * m)));
        more += ", a causeway " + metresText(cw, m) + " wide across it on the approach";
    }
    w.site.push_back({"pool", cc, s.n, 0, L / 2, W / 2, wt});
    w.groundHoles.push_back(rect(cc, s.t, s.n, L / 2, W / 2));  // card 74C8: the basin sits in the ground
    refreshGround(w, true, g.margin / m);
    return {"a reflecting pool " + metresText(L, m) + " x " + metresText(W, m) + ", " + metresText(depth, m) + " deep, edge " + edge + ", " + metresText(gap, m) +
                " off the " + s.name + " side" + more,
            {}, {}};
}

// ---- a procession path

Did processionPath(const MoveContext& c, Work& w, std::vector<std::string>& notes)
{
    const Json& mv = *c.move;
    const double m = w.m;
    Ground g;
    std::string why;
    if (!groundOf(mv, w, g, why)) return {{}, {}, why};
    const double width = metres(mv, "width", 3, 1.2, 8, m), wallH = metres(mv, "low_walls", 1.0, 0, 2.5, m), wt = 0.3 * m;
    double L = metres(mv, "length", 50, 6, 150, m);
    std::string aim = word(mv, "aim", "mass");
    if (aim != "mass" && aim != "ring" && aim != "pool") return {{}, {}, "aim is mass, ring or pool (not \"" + aim + "\")"};
    const Mark* target = aim == "mass" ? nullptr : lastMark(w, aim);
    if (aim != "mass" && !target) {
        notes.push_back("no " + aim + " to aim at (make it before the path): aimed at the building");
        aim = "mass";
    }
    Pt E;
    ON_2dVector n;
    double descend = 0;
    std::string where;
    if (target) {
        // it comes in through the ring's opening (or to the pool's far side), down to its floor
        n = target->n;
        E = aim == "ring" ? target->c + n * target->r : target->c + n * (target->hv + 1.0 * m);
        descend = mv.get("descend") ? metres(mv, "descend", 0, 0, 4, m) : std::max(0.0, g.z0 - target->z);
        where = "to the " + aim;
    } else {
        Side s;
        if (!sideOf(mv, g, "front", s, why)) return {{}, {}, why};
        n = s.n;
        const double off = value(mv, "offset", 0, -1, 1) * std::max(0.0, s.half - width);
        E = s.mid + s.t * off + n * metres(mv, "gap", 1.5, 0, 40, m);
        descend = metres(mv, "descend", 0, 0, 4, m);
        where = "to the " + s.name + " side";
    }
    const double room = g.toEdge(E, n) - 0.5 * m;
    if (L > room) {
        if (room < 6 * m) return {{}, "no room for a path " + where + " inside the plot (plot " + metresText(g.margin, m) + ")", {}};
        L = room;
        notes.push_back("the path shortened to " + metresText(L, m) + " to fit the plot");
    }
    // Its floor along it (x from the near end out), relative to the ground: down to `descend` at the near end when it
    // aims at a ring or a pool; aimed at the building, down to its lowest a quarter of the way in and back up to the door.
    std::vector<Pt> top;
    if (target || descend <= 0) top = {Pt(0, -descend), Pt(L, 0)};
    else top = {Pt(0, 0), Pt(0.25 * L, -descend), Pt(L, 0)};
    const ON_2dVector t = perp(n);
    const double th = 0.3 * m;
    Ring floor;
    for (const Pt& p : top) floor.push_back(p);
    for (auto it = top.rbegin(); it != top.rend(); ++it) floor.push_back(Pt(it->x, it->y - th));
    auto prism = [&](const Pt& origin, const Ring& prof, double across) {
        auto* b = ON_Brep::New();
        ON_Plane pl(ON_3dPoint(origin.x, origin.y, g.z0), v3(n), ON_3dVector::ZAxis);
        bld::appendPrism(*b, pl, prof, {}, v3(t) * across);
        return b;
    };
    add(w, bld::Part::Site, 0, "site_path", prism(E - t * (width / 2), floor, width));
    if (wallH > 0) {
        // the walls' top level, wallH over the ground: low walls on the level, deeper toward the low end
        Ring wall;
        for (auto it = top.rbegin(); it != top.rend(); ++it) wall.push_back(Pt(it->x, it->y - th));
        std::reverse(wall.begin(), wall.end());
        wall.push_back(Pt(L, wallH));
        wall.push_back(Pt(0, wallH));
        auto* walls = prism(E - t * (width / 2 + wt), wall, wt);
        if (ON_Brep* r = prism(E + t * (width / 2), wall, wt)) walls->Append(*r), delete r;
        add(w, bld::Part::Site, 0, "site_wall", walls);
    }
    // a ring's steps in its opening give way to the path coming down into it
    if (aim == "ring" && descend > 0.05 * m) {
        std::vector<std::shared_ptr<const bld::Piece>> kept;
        for (const auto& p : w.pieces) {
            if (p && p->part == bld::Part::Site && p->kind == "site_steps" && p->brep) {
                const ON_3dPoint q = p->brep->BoundingBox().Center();
                if (lenOf(Pt(q.x, q.y) - target->c) <= target->r + 1 * m) continue;
            }
            kept.push_back(p);
        }
        w.pieces = std::move(kept);
    }
    w.site.push_back({"path", E + n * (L / 2), n, 0, L / 2, width / 2, g.z0 - descend});
    // card 74C8: the path and its walls are cut into the ground (a descending path goes down into it)
    w.groundHoles.push_back(rect(E + n * (L / 2), t, n, width / 2 + (wallH > 0 ? wt : 0), L / 2));
    refreshGround(w, descend > 0, g.margin / m);
    return {"a path " + metresText(L, m) + " long, " + metresText(width, m) + " wide " + where + (wallH > 0 ? ", low walls " + metresText(wallH, m) : std::string()) +
                (descend > 0 ? ", going down " + metresText(descend, m) : std::string()),
            {}, {}};
}

// ---- a name wall

Did nameWall(const MoveContext& c, Work& w, std::vector<std::string>& notes)
{
    const Json& mv = *c.move;
    const double m = w.m;
    Ground g;
    std::string why;
    if (!groundOf(mv, w, g, why)) return {{}, {}, why};
    const double h = metres(mv, "height", 2, 0.6, 4, m), th = metres(mv, "thickness", 0.6, 0.2, 1.5, m);
    const Mark* pool = lastMark(w, "pool");
    std::string where = word(mv, "where", word(mv, "at", pool ? "pool" : "front"));
    Pt cc;
    ON_2dVector n, t;
    double L = mv.get("length") ? metres(mv, "length", 30, 3, 100, m) : -1;
    std::string said;
    if (where == "pool" && pool && pool->r <= 0) {
        // beyond the pool, read across the water
        n = pool->n, t = perp(n);
        if (L < 0) L = std::clamp(2 * pool->hu, 3 * m, 100 * m);
        cc = pool->c + n * (pool->hv + 1.0 * m + th / 2);
        said = "beyond the pool";
    } else {
        if (where == "pool") {
            notes.push_back("no pool to stand beyond: in front");
            where = "front";
        }
        ON_2dVector d;
        if (!wayOf(g, where, d)) return {{}, {}, "where \"" + where + "\" is no place for a name wall (front, back, side, end, N S E W ..., pool)"};
        const Side s = sideToward(g, d);
        n = s.n, t = s.t;
        if (L < 0) L = std::clamp(1.6 * s.half, 3 * m, 30 * m);
        double gap = metres(mv, "gap", 6, 0, 60, m);
        if (gap + th > s.reach - 0.5 * m) gap = std::max(0.0, s.reach - 0.5 * m - th), notes.push_back("the name wall moved nearer to fit the plot");
        cc = s.mid + n * (gap + th / 2) + t * (value(mv, "offset", 0, -1, 1) * std::max(0.0, s.spread - L / 2));
        said = metresText(gap, m) + " off the " + s.name + " side";
    }
    // along it the plot's width at most
    const double a = g.toEdge(cc, t), b = g.toEdge(cc, -t);
    if (L / 2 > std::min(a, b) - 0.5 * m) {
        L = 2 * (std::min(a, b) - 0.5 * m);
        notes.push_back("the name wall shortened to fit the plot");
    }
    if (L < 2 * m || !g.inPlot(cc + n * (th / 2), 1e-6 * m)) return {{}, "no room for a name wall " + said + " inside the plot", {}};
    add(w, bld::Part::Site, 0, "site_name_wall", prismUp(rect(cc, t, n, L / 2, th / 2), g.z0, h));
    // the band for the names on the face toward the building (no text): a plate set 15 mm out of it
    const double inset = std::min(0.5 * m, 0.1 * L);
    add(w, bld::Part::Site, 0, "site_names", prismUp(rect(cc - n * (th / 2 + 0.0075 * m), t, n, L / 2 - inset, 0.0075 * m), g.z0 + 0.35 * h, 0.5 * h));
    w.site.push_back({"name_wall", cc, n, 0, L / 2, th / 2, g.z0});
    refreshGround(w, false, g.margin / m);  // card 74C8: a ground made before reaches under it
    return {"a name wall " + metresText(L, m) + " long, " + metresText(h, m) + " high " + said + ", a band for the names on it", {}, {}};
}

// ---- a field of posts

bool insidePlan(const Region& r, const Pt& p)
{
    auto in = [&](const Ring& ring) {
        bool c = false;
        for (size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++)
            if ((ring[i].y > p.y) != (ring[j].y > p.y) && p.x < (ring[j].x - ring[i].x) * (p.y - ring[i].y) / (ring[j].y - ring[i].y) + ring[i].x) c = !c;
        return c;
    };
    if (!in(r.outer)) return false;
    for (const Ring& h : r.holes)
        if (in(h)) return false;
    return true;
}

Did postField(const MoveContext& c, Work& w, std::vector<std::string>& notes)
{
    const Json& mv = *c.move;
    const double m = w.m;
    Ground g;
    std::string why;
    if (!groundOf(mv, w, g, why)) return {{}, {}, why};
    const bool underRoof = truthy(mv, "under_roof", false);
    const double sp = metres(mv, "spacing", underRoof ? 2.7 : 1.5, 0.5, 8, m);
    const double dia = metres(mv, "diameter", underRoof ? 0.12 : 0.08, 0.03, 0.5, m);
    const double jitter = value(mv, "jitter", 0, 0, 0.5) * sp;
    int rows = int(value(mv, "rows", 0, 0, 40)), cols = int(value(mv, "cols", 0, 0, 40));
    std::mt19937 rng(unsigned(value(mv, "seed", 1, 0, 1e6)));
    dn::UniformReal J(-1, 1);
    auto post = [&](ON_Brep& b, const Pt& p, double z0, double z1) {
        ON_Cylinder cy(ON_Circle(ON_Plane(ON_3dPoint(p.x, p.y, z0), ON_3dVector::ZAxis), dia / 2), z1 - z0);
        if (ON_Brep* cb = ON_BrepCylinder(cy, true, true)) b.Append(*cb), delete cb;
    };
    if (underRoof) {
        // a grid over the ground plan, inside it, clear of the cores; each storey floor to ceiling (the top one to the
        // roof slab's underside: a lifted thin roof's own)
        const dn::urban::Obb& bx = g.box;
        const double hu = bx.hu - 0.6 * m, hv = bx.hv - 0.6 * m;
        if (hu <= 0 || hv <= 0) return {{}, "the plan is too small for posts under the roof", {}};
        if (cols <= 0) cols = std::clamp(floorCount(2 * hu / sp) + 1, 2, 40);
        if (rows <= 0) rows = std::clamp(floorCount(2 * hv / sp) + 1, 2, 40);
        std::vector<ON_BoundingBox> cores;
        double roofUnder = topOf(w);
        for (const auto& p : w.pieces) {
            if (!p || !p->brep) continue;
            if (p->part == bld::Part::Core) cores.push_back(p->brep->BoundingBox());
            if (p->part == bld::Part::Roof && p->kind == "roof slab") roofUnder = std::max(roofUnder, p->brep->BoundingBox().m_min.z);
        }
        const int n = int(w.base->storeys.size());
        int made = 0;
        for (int i = 0; i < n; ++i) {
            const bld::Storey& s = w.base->storeys[size_t(i)];
            const double z0 = s.z + w.rules.slab * m, z1 = i == n - 1 ? roofUnder : s.z + s.height;
            auto* b = ON_Brep::New();
            for (int r = 0; r < rows; ++r)
                for (int k = 0; k < cols; ++k) {
                    const double a = cols > 1 ? -hu + 2 * hu * k / (cols - 1) : 0, v = rows > 1 ? -hv + 2 * hv * r / (rows - 1) : 0;
                    const double pu = a + jitter * J(rng), pv = v + jitter * J(rng);  // in this order on every system
                    Pt p = bx.c + bx.u * pu + g.v * pv;
                    if (!insidePlan(s.plan, p)) continue;
                    bool inCore = false;
                    for (const ON_BoundingBox& cb : cores)
                        if (p.x > cb.m_min.x - 0.3 * m && p.x < cb.m_max.x + 0.3 * m && p.y > cb.m_min.y - 0.3 * m && p.y < cb.m_max.y + 0.3 * m) inCore = true;
                    if (inCore) continue;
                    post(*b, p, z0, z1);
                    ++made;
                }
            add(w, bld::Part::Wall, i, "column", b);
        }
        if (!made) return {{}, "no room for posts under the roof", {}};
        w.site.push_back({"posts", bx.c, g.front, 0, hu, hv, g.z0});
        refreshGround(w, false, g.margin / m);
        return {std::to_string(made) + " slim posts " + metresText(dia, m) + " across, " + metresText(sp, m) + " apart, under the roof", {}, {}};
    }
    Side s;
    if (!sideOf(mv, g, "front", s, why)) return {{}, {}, why};
    const double height = metres(mv, "height", 4, 1, 12, m), gap = metres(mv, "gap", 3, 0, 60, m);
    const int maxCols = floorCount((2 * s.spread - 1 * m) / sp) + 1, maxRows = floorCount((s.reach - gap - 0.5 * m - 2 * jitter) / sp) + 1;
    if (cols <= 0) cols = std::min(12, maxCols);
    if (rows <= 0) rows = std::min(12, maxRows);
    if (cols > maxCols || rows > maxRows) {
        cols = std::min(cols, maxCols), rows = std::min(rows, maxRows);
        notes.push_back("the field made smaller to fit the plot");
    }
    if (cols < 1 || rows < 1) return {{}, "no room for posts " + metresText(gap, m) + " off the " + s.name + " side inside the plot", {}};
    const double wide = (cols - 1) * sp, deep = (rows - 1) * sp;
    const double off = value(mv, "offset", 0, -1, 1) * std::max(0.0, s.spread - wide / 2 - 0.5 * m);
    const Pt o = s.mid + s.n * (gap + jitter) + s.t * (off - wide / 2);
    auto* b = ON_Brep::New();
    for (int r = 0; r < rows; ++r)
        for (int k = 0; k < cols; ++k) {
            const double along = k * sp + jitter * J(rng), out = r * sp + jitter * J(rng);  // in this order on every system
            post(*b, o + s.t * along + s.n * out, g.z0, g.z0 + height);
        }
    add(w, bld::Part::Site, 0, "site_post", b);
    w.site.push_back({"posts", o + s.t * (wide / 2) + s.n * (deep / 2), s.n, 0, wide / 2, deep / 2, g.z0});
    refreshGround(w, false, g.margin / m);
    return {std::to_string(rows * cols) + " posts (" + std::to_string(rows) + " x " + std::to_string(cols) + ") " + metresText(height, m) + " high, " + metresText(sp, m) +
                " apart, off the " + s.name + " side",
            {}, {}};
}

// ---- a sunken ring

Did sunkenRing(const MoveContext& c, Work& w, std::vector<std::string>& notes)
{
    const Json& mv = *c.move;
    const double m = w.m;
    Ground g;
    std::string why;
    Side s;
    if (!groundOf(mv, w, g, why) || !sideOf(mv, g, "front", s, why)) return {{}, {}, why};
    double R = metres(mv, "diameter", 24, 8, 80, m) / 2;
    const double sink = metres(mv, "sink", 1, 0.3, 3, m), bench = metres(mv, "bench", 0.45, 0, 1.5, m), wall = metres(mv, "wall", 0.6, 0.3, 1.5, m);
    const double opening = metres(mv, "opening", 3, 1.2, 10, m), gap = metres(mv, "gap", 4, 0, 60, m);
    const double room = std::min((s.reach - gap - 0.5 * m) / 2, s.spread - 0.5 * m);
    if (R > room) {
        R = room;
        notes.push_back("the ring made smaller to fit the plot (" + metresText(2 * R, m) + " across)");
    }
    if (R < 3 * m) return {{}, "no room for a sunken ring " + metresText(gap, m) + " off the " + s.name + " side inside the plot", {}};
    const Pt C = s.mid + s.n * (gap + R) + s.t * (value(mv, "offset", 0, -1, 1) * std::max(0.0, s.spread - R - 0.5 * m));
    const std::string to = word(mv, "toward", "away");
    ON_2dVector o = s.n;
    if (to == "mass") o = -s.n;
    else if (to != "away" && !wayOf(g, to, o)) return {{}, {}, "toward \"" + to + "\" is away, mass or a side"};
    const double a0 = std::atan2(o.y, o.x), half = std::min(ON_PI * 0.45, (opening / 2) / std::max(R - wall / 2, 1e-9));
    const int k = segmentsFor(R, 2 * ON_PI, m);
    // the wall: a ring with its opening, from the sunk floor up to a bench over the ground
    Ring ring = arcPts(C, R, a0 + half, a0 + 2 * ON_PI - half, k);
    Ring in = arcPts(C, R - wall, a0 + half * R / (R - wall), a0 + 2 * ON_PI - half * R / (R - wall), k);
    ring.insert(ring.end(), in.rbegin(), in.rend());
    add(w, bld::Part::Site, 0, "site_ring", prismUp(ring, g.z0 - sink - 0.3 * m, sink + 0.3 * m + bench));
    Ring disc = arcPts(C, R - wall, 0, 2 * ON_PI, k);
    disc.pop_back();
    add(w, bld::Part::Site, 0, "site_floor", prismUp(disc, g.z0 - sink - 0.3 * m, 0.3 * m));
    // steps down in the opening (a path coming in takes their place)
    const int nSteps = std::max(2, ceilCount(sink / (0.16 * m)));
    const double tread = 0.35 * m;
    auto* steps = ON_Brep::New();
    for (int j = 0; j < nSteps; ++j) {
        const Pt sc = C + o * (R - (j + 0.5) * tread);
        if (ON_Brep* st = prismUp(rect(sc, perp(o), o, opening / 2, tread / 2), g.z0 - sink - 0.3 * m, 0.3 * m + sink * (nSteps - 1 - j) / nSteps)) steps->Append(*st), delete st;
    }
    add(w, bld::Part::Site, 0, "site_steps", steps);
    w.site.push_back({"ring", C, o, R, 0, 0, g.z0 - sink});
    // card 74C8: the ring's floor sunk into the ground
    Ring outerC = arcPts(C, R, 0, 2 * ON_PI, k);
    outerC.pop_back();
    w.groundHoles.push_back(outerC);
    refreshGround(w, true, g.margin / m);
    return {"a sunken ring " + metresText(2 * R, m) + " across, its floor " + metresText(sink, m) + " down, a bench wall " + metresText(bench, m) +
                " over the ground, opening " + metresText(opening, m) + " " + (to == "away" ? std::string("away from the building") : to == "mass" ? std::string("to the building") : "to the " + to),
            {}, {}};
}

// ---- an arc enclosure

Did arcEnclosure(const MoveContext& c, Work& w, std::vector<std::string>& notes)
{
    const Json& mv = *c.move;
    const double m = w.m;
    Ground g;
    std::string why;
    Side s;
    if (!groundOf(mv, w, g, why) || !sideOf(mv, g, "front", s, why)) return {{}, {}, why};
    const double depth = metres(mv, "depth", 3, 1.5, 8, m), h = metres(mv, "height", 3, 2.2, 6, m);
    const double sp = metres(mv, "spacing", 3.2, 1.5, 8, m), pier = metres(mv, "pier", 0.7, 0.3, 1.5, m), gap = metres(mv, "gap", 4, 0, 40, m);
    const double sweep = value(mv, "sweep", 180, 90, 300) * ON_PI / 180;
    double R = mv.get("radius") ? metres(mv, "radius", 16, 6, 60, m) : std::clamp(1.2 * s.half, 8 * m, 40 * m);
    const double room = std::min(s.reach - gap - depth - 0.5 * m, s.spread - depth - 0.5 * m);
    if (R > room) {
        R = room;
        notes.push_back("the arc made smaller to fit the plot (radius " + metresText(R, m) + ")");
    }
    if (R < 4 * m) return {{}, "no room for an arc " + metresText(gap, m) + " off the " + s.name + " side inside the plot", {}};
    // its centre in front of the side, the garden between the building and the arc
    const Pt C = s.mid + s.n * gap;
    const double a0 = std::atan2(s.n.y, s.n.x) - sweep / 2, a1 = a0 + sweep;
    const int k = segmentsFor(R + depth, sweep, m);
    Ring eave = arcPts(C, R + depth, a0, a1, k);
    Ring inner = arcPts(C, R, a0, a1, k);
    eave.insert(eave.end(), inner.rbegin(), inner.rend());
    add(w, bld::Part::Site, 0, "site_eave", prismUp(eave, g.z0 + h - 0.25 * m, 0.25 * m));
    auto* piers = ON_Brep::New();
    int count = 0;
    for (const double r : {R + 0.25 * m, R + depth - 0.25 * m}) {
        const int np = std::max(2, roundCount(r * sweep / sp) + 1);
        for (int j = 0; j < np; ++j) {
            const double a = a0 + (sweep * j) / (np - 1);
            const ON_2dVector rad(std::cos(a), std::sin(a));
            const Pt pc = C + rad * r;
            if (ON_Brep* pb = prismUp(rect(pc, perp(rad), rad, pier / 2, 0.2 * m), g.z0, h - 0.25 * m)) piers->Append(*pb), delete pb;
            ++count;
        }
    }
    add(w, bld::Part::Site, 0, "site_pier", piers);
    w.site.push_back({"arc", C, s.n, R, 0, 0, g.z0});
    refreshGround(w, false, g.margin / m);
    return {"an arc gallery " + num(std::round(sweep * 180 / ON_PI)) + " deg round a garden off the " + s.name + " side, radius " + metresText(R, m) + ", " +
                metresText(depth, m) + " deep on " + std::to_string(count) + " piers",
            {}, {}};
}

}  // namespace

void addSiteMoves(std::vector<MoveKind>& v)
{
    auto what = [](const char* op) { return info(op) ? info(op)->what.c_str() : ""; };
    auto zh = [](const char* op) { return info(op) ? info(op)->whatZh.c_str() : ""; };
    v.push_back(buildingMove("reflecting_pool", what("reflecting_pool"), zh("reflecting_pool"), reflectingPool));
    v.push_back(buildingMove("procession_path", what("procession_path"), zh("procession_path"), processionPath));
    v.push_back(buildingMove("name_wall", what("name_wall"), zh("name_wall"), nameWall));
    v.push_back(buildingMove("post_field", what("post_field"), zh("post_field"), postField));
    v.push_back(buildingMove("sunken_ring", what("sunken_ring"), zh("sunken_ring"), sunkenRing));
    v.push_back(buildingMove("arc_enclosure", what("arc_enclosure"), zh("arc_enclosure"), arcEnclosure));
}

}  // namespace dn::arch::moves::impl

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74C7: the column forest (docs/commands/batch74_design_moves_library.md "74C7"): one column of a kind
// (ColumnKinds.h: straight, flared, umbrella, branching, arched) repeated on a grid over the building's plan, from the
// ground floor up to the roof (or the first floor: levels ground, a raised hall on mushroom columns). It takes the place
// of the columns the building had (open sides', a thin roof's, posts'); an umbrella forest's canopies are the roof; the
// others carry the building's roof, an eave plate run out `overhang` past the plan when asked. Style moves (StyleMoves.h):
// op column_forest, or the style's column layer (column.kind not straight) run after the moves.
#include <algorithm>
#include <cmath>

#include "core/arch/ColumnKinds.h"
#include "core/arch/MassOps.h"
#include "core/arch/StyleMovesImpl.h"
#include "core/FormStyle.h"

namespace dn::arch::moves::impl {

namespace {

using dn::form::MoveContext;
using dn::form::MoveKind;
namespace col = dn::arch::columns;

bool inside(const Region& r, const Pt& p)
{
    auto in = [&](const Ring& ring) {
        bool c = false;
        for (size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++)
            if ((ring[i].y > p.y) != (ring[j].y > p.y) && p.x < (ring[j].x - ring[i].x) * (p.y - ring[i].y) / (ring[j].y - ring[i].y) + ring[i].x) c = !c;
        return c;
    };
    if (r.outer.size() < 3 || !in(r.outer)) return false;
    for (const Ring& h : r.holes)
        if (in(h)) return false;
    return true;
}

// The move's own values over the style's column layer (column.kind, column.bay ...): the move wins.
Json merged(const MoveContext& c)
{
    Json out = Json::object();
    if (c.style)
        if (const Json* l = dn::style::layerOf(*c.style, "column"); l && l->isObject())
            for (const auto& [k, v] : l->fields)
                if (!k.empty() && k[0] != '_') out.set(k, v);
    for (const auto& [k, v] : c.move->fields) out.set(k, v);
    // grid {bay, rows, cols} reads as the keys themselves
    if (const Json* g = out.get("grid"); g && g->isObject())
        for (const char* k : {"bay", "rows", "cols"})
            if (const Json* x = g->get(k); x && !out.get(k)) out.set(k, *x);
    return out;
}

// Card 74C6 hook: the roof's underside over a plan point. Flat roofs only for now (the top storey's ceiling); a shaped
// roof (74C6's Roof.*) would answer its own height here so each column meets it.
double undersideAt(const Work& w, const Pt&, double flat)
{
    (void)w;
    return flat;
}

Did columnForest(const MoveContext& c, Work& w, std::vector<std::string>& notes)
{
    const Json mv = merged(c);
    const double m = w.m;
    if (!w.base || w.base->storeys.empty()) return {{}, {}, "no building to stand columns in"};
    col::Kind kind = col::Kind::Flared;
    if (const std::string k = word(mv, "kind", ""); !k.empty() && !col::readKind(k, kind))
        return {{}, {}, "kind is " + std::string(col::kindWords()) + ", not \"" + k + "\""};
    const int n = int(w.base->storeys.size());
    const std::string levels = word(mv, "levels", "all");
    if (levels != "all" && levels != "ground") return {{}, {}, "levels is all (to the roof) or ground (to the first floor), not \"" + levels + "\""};
    const bool ground = levels == "ground" && n > 1;
    if (levels == "ground" && n == 1) notes.push_back("one storey: the columns go up to the roof");
    const bld::Storey& s0 = w.base->storeys.front();
    const Region& plan = s0.plan;
    const dn::urban::Obb bx = boxOf(plan);
    if (!(bx.hu > 0) || !(bx.hv > 0)) return {{}, "the plan has no area", {}};
    const ON_2dVector U = bx.u, V(-bx.u.y, bx.u.x);
    const double z0 = s0.z + w.rules.slab * m;
    const double zTop = ground ? w.base->storeys[1].z : topOf(w);
    const double H = zTop - z0;
    if (!(H > 1.5 * m)) return {{}, "the storey is too low for a column forest", {}};
    // the grid: about `bay` metres each way (rows and cols, when given, win)
    const double defBay = kind == col::Kind::Umbrella ? 12 : kind == col::Kind::Arched ? 12 : kind == col::Kind::Branching ? 10 : 8;
    const double bay = metres(mv, "bay", defBay, 3, 40, m);
    const bool onLines = kind == col::Kind::Arched;  // arches span column to column: the outer row stands on the plan's edge
    const double shaft = metres(mv, "shaft", kind == col::Kind::Umbrella ? 0.6 : 0.5, 0.15, 2, m);
    const double inset = onLines ? shaft / 2 + 0.05 * m : 0;
    int cols = int(value(mv, "cols", 0, 0, 40)), rows = int(value(mv, "rows", 0, 0, 20));
    if (cols <= 0) cols = std::max(1, roundCount(2 * (bx.hu - inset) / bay));
    if (rows <= 0) rows = std::max(1, roundCount(2 * (bx.hv - inset) / bay));
    const double bu = 2 * (bx.hu - inset) / cols, bv = 2 * (bx.hv - inset) / rows;
    if (bu > 40.5 * m || bv > 40.5 * m) notes.push_back("bays over 40 m: " + metresText(std::max(bu, bv), m));
    // the column
    col::Spec sp;
    sp.kind = kind;
    sp.shaft = shaft;
    const std::string shape = word(mv, "shape", kind == col::Kind::Umbrella ? "square" : "round");
    if (shape != "round" && shape != "square") return {{}, {}, "shape is round or square, not \"" + shape + "\""};
    sp.square = shape == "square";
    const double gap = metres(mv, "gap", 0, 0, 4, m);
    const double share = value(mv, "capital", kind == col::Kind::Umbrella ? 1.0 : kind == col::Kind::Branching ? 0.7 : 0.4, 0.1, 1);
    sp.spanU = kind == col::Kind::Umbrella ? std::max(shaft, std::min(share * bu, bu - gap)) : std::max(shaft, share * bu);
    sp.spanV = kind == col::Kind::Umbrella ? std::max(shaft, std::min(share * bv, bv - gap)) : std::max(shaft, share * bv);
    if (!sp.square) sp.spanU = sp.spanV = std::min(sp.spanU, sp.spanV);
    const double defDepth = kind == col::Kind::Flared ? std::min(0.35 * H, 0.5 * std::min(sp.spanU, sp.spanV) + 0.3 * m)
                            : kind == col::Kind::Umbrella ? std::min(0.35 * H, 0.18 * std::max(sp.spanU, sp.spanV))
                            : kind == col::Kind::Branching ? 0.4 * H
                                                           : std::min(0.45 * H, 0.3 * std::max(bu, bv));
    double depth = metres(mv, "capital_depth", defDepth / m, 0.3, 15, m);
    if (mv.get("rise")) depth = metres(mv, "rise", depth / m, 0.3, 15, m);
    if (depth > 0.85 * H) {
        notes.push_back("the head made " + metresText(0.85 * H, m) + " deep to leave a shaft");
        depth = 0.85 * H;
    }
    depth = std::round(depth / m * 100) / 100 * m;  // to the centimetre: the same in any unit
    sp.depth = depth;
    sp.plate = metres(mv, "thickness", kind == col::Kind::Umbrella ? 0.25 : kind == col::Kind::Arched ? 0.35 : 0.2, 0.05, 1, m);
    sp.branches = int(value(mv, "branches", 4, 3, 6));
    sp.rib = metres(mv, "rib", shaft / m * 0.8, 0.1, 2, m);
    sp.pointed = mv.flag("pointed", true);
    const double ov = metres(mv, "overhang", kind == col::Kind::Arched ? 0.3 : kind == col::Kind::Umbrella ? 0 : 1.5, 0, 10, m);
    // where the cores stand (columns keep clear), the roof's underside
    std::vector<ON_BoundingBox> cores;
    for (const auto& p : w.pieces)
        if (p && p->brep && p->part == bld::Part::Core) cores.push_back(p->brep->BoundingBox());
    // the columns the building had go: the forest carries the roof
    int was = 0;
    {
        std::vector<std::shared_ptr<const bld::Piece>> kept;
        for (const auto& p : w.pieces) {
            if (p && p->part == bld::Part::Wall && (p->kind == "column" || p->kind == "capital" || p->kind == "arch")) {
                ++was;
                continue;
            }
            kept.push_back(p);
        }
        w.pieces = std::move(kept);
    }
    // a forest to the roof stands in one tall hall: the floors between (slabs, floors, rails, balconies, stairs, inner
    // walls and flats above the ground storey) go, unless floors keep
    const std::string floors = word(mv, "floors", "drop");
    if (floors != "drop" && floors != "keep") return {{}, {}, "floors is drop (one tall hall) or keep, not \"" + floors + "\""};
    if (!ground && n > 1 && floors == "drop") {
        int gone = 0;
        std::vector<std::shared_ptr<const bld::Piece>> kept;
        const double zMid0 = z0 + 0.5 * m, zMid1 = topOf(w) - 0.05 * m;
        for (const auto& p : w.pieces) {
            if (!p) continue;
            bool drop = false;
            if ((p->part == bld::Part::Slab || p->part == bld::Part::Floor) && p->brep) {
                const double zb = p->brep->BoundingBox().m_min.z;
                drop = zb > zMid0 && zb < zMid1;
            } else if (p->storey >= 1 && p->storey < n)
                drop = p->part == bld::Part::Partition || p->part == bld::Part::Stair || p->part == bld::Part::Unit || p->part == bld::Part::Balcony ||
                       (p->part == bld::Part::Frame && p->kind == "rail");
            if (drop) {
                ++gone;
                continue;
            }
            kept.push_back(p);
        }
        w.pieces = std::move(kept);
        if (gone) notes.push_back("one tall hall: the " + std::to_string(n - 1) + (n == 2 ? " floor" : " floors") + " between taken out");
    }
    if (!ground && (n == 1 || floors == "drop")) {
        const double zMid0 = z0 + 0.5 * m;
        // an open hall (no glass, no walls: window open all round) keeps no cores either: a solid box in the middle of
        // an open hall reads as its walls (74C4 does so for a one-storey hall)
        const bool enclosed = std::any_of(w.pieces.begin(), w.pieces.end(), [n](const std::shared_ptr<const bld::Piece>& p) {  // the storeys' (a roof's skylights do not enclose)
            return p && p->storey < n && (p->part == bld::Part::Glass || (p->part == bld::Part::Wall && p->kind != "column" && p->kind != "capital" && p->kind != "arch"));
        });
        if (!enclosed && !cores.empty()) {
            std::vector<std::shared_ptr<const bld::Piece>> keep;
            for (const auto& p : w.pieces) {
                if (!p || p->part == bld::Part::Core || p->part == bld::Part::Stair) continue;
                // the ground slab had the cores' holes: laid again whole
                if (p->part == bld::Part::Slab && p->brep && p->brep->BoundingBox().m_min.z < zMid0) {
                    const ON_BoundingBox sb = p->brep->BoundingBox();
                    if (ON_Brep* whole = slab(Region{plan.outer, {}}, sb.m_min.z, sb.m_max.z - sb.m_min.z)) {
                        keep.push_back(piece(p->part, p->storey, p->kind, whole, p->function));
                        continue;
                    }
                }
                keep.push_back(p);
            }
            w.pieces = std::move(keep);
            cores.clear();
            notes.push_back("an open hall: no cores");
        }
    }
    const bool umbrella = kind == col::Kind::Umbrella && !ground;
    const double roofTop = topOf(w) + w.rules.slab * m;
    if (umbrella) {
        // the canopies are the roof: the roof's own pieces, a thin roof's slab and the roof slab over the top storey go
        std::vector<std::shared_ptr<const bld::Piece>> kept;
        for (const auto& p : w.pieces) {
            if (!p) continue;
            if (p->part == bld::Part::Roof) continue;
            if (p->part == bld::Part::Slab && p->brep && p->brep->BoundingBox().m_min.z >= topOf(w) - 0.05 * m) continue;
            kept.push_back(p);
        }
        w.pieces = std::move(kept);
    }
    // the grid's points: cell middles (a head over each cell), or the lines' crossings (arches between them)
    std::vector<std::vector<int>> at(size_t(rows + 1), std::vector<int>(size_t(cols + 1), -1));
    std::vector<Pt> pts;
    const int iu = onLines ? cols + 1 : cols, iv = onLines ? rows + 1 : rows;
    for (int r = 0; r < iv; ++r)
        for (int k = 0; k < iu; ++k) {
            const double a = -bx.hu + inset + bu * (k + (onLines ? 0 : 0.5)), b = -bx.hv + inset + bv * (r + (onLines ? 0 : 0.5));
            const Pt p = bx.c + U * a + V * b;
            const Pt probe = onLines ? bx.c + U * (a * (1 - 1e-6)) + V * (b * (1 - 1e-6)) : p;
            if (!inside(plan, probe)) continue;
            bool inCore = false;
            const double cl = std::max(0.3 * m, 0.5 * shaft);
            for (const ON_BoundingBox& cb : cores)
                if (p.x > cb.m_min.x - cl && p.x < cb.m_max.x + cl && p.y > cb.m_min.y - cl && p.y < cb.m_max.y + cl) inCore = true;
            if (inCore) continue;
            at[size_t(r)][size_t(k)] = int(pts.size());
            pts.push_back(p);
        }
    if (pts.empty()) return {{}, "no grid point inside the plan clear of the cores", {}};
    auto* shafts = ON_Brep::New();
    auto* heads = ON_Brep::New();
    std::string why;
    int made = 0;
    for (const Pt& p : pts) {
        const double z1 = umbrella ? roofTop : undersideAt(w, p, zTop);
        if (!col::column(sp, p, z0, z1, U, *shafts, *heads, why)) {
            delete shafts;
            delete heads;
            return {{}, {}, why};
        }
        ++made;
    }
    int arches = 0;
    if (kind == col::Kind::Arched) {
        for (int r = 0; r < iv; ++r)
            for (int k = 0; k < iu; ++k) {
                const int a = at[size_t(r)][size_t(k)];
                if (a < 0) continue;
                if (k + 1 < iu && at[size_t(r)][size_t(k + 1)] >= 0) col::rib(sp, pts[size_t(a)], pts[size_t(at[size_t(r)][size_t(k + 1)])], zTop, *heads), ++arches;
                if (r + 1 < iv && at[size_t(r + 1)][size_t(k)] >= 0) col::rib(sp, pts[size_t(a)], pts[size_t(at[size_t(r + 1)][size_t(k)])], zTop, *heads), ++arches;
            }
    }
    add(w, bld::Part::Wall, 0, "column", shafts);
    if (umbrella) add(w, bld::Part::Roof, n, "umbrella", heads);
    else add(w, bld::Part::Wall, ground ? 0 : n - 1, kind == col::Kind::Arched ? "arch" : "capital", heads);
    // an eave plate out past the plan over the forest (not over umbrellas: their rims are the eave)
    bool eave = false;
    if (!umbrella && !ground && ov > 0) {
        bool hasSlab = false;
        for (const auto& p : w.pieces)
            if (p && p->part == bld::Part::Roof && p->kind == "roof slab") hasSlab = true;
        if (!hasSlab) {
            std::vector<std::shared_ptr<const bld::Piece>> kept;
            for (const auto& p : w.pieces)
                if (!(p && p->part == bld::Part::Roof && (p->kind == "parapet" || p->kind == "railing"))) kept.push_back(p);
            w.pieces = std::move(kept);
            Region grown;
            if (bld::offsetRegion(Region{w.base->storeys.back().plan.outer, {}}, ov, grown)) {
                add(w, bld::Part::Roof, n, "roof slab", slab(Region{grown.outer, {}}, roofTop, sp.plate > 0 ? std::min(sp.plate, 0.4 * m) : 0.25 * m));
                eave = true;
            }
        }
    }
    if (was) notes.push_back(std::to_string(was) + " pieces of the columns it had taken off");
    if (n > 1 && !ground && floors == "keep") notes.push_back("the columns stand through " + std::to_string(n - 1) + (n == 2 ? " floor" : " floors"));
    std::string what = std::to_string(made) + " " + col::kindName(kind) + " columns (" + std::to_string(iv) + " x " + std::to_string(iu) + ") on a " + metresText(bu, m) +
                       " x " + metresText(bv, m) + " grid";
    switch (kind) {
    case col::Kind::Straight: break;
    case col::Kind::Flared: what += ", heads " + metresText(sp.spanU, m) + (sp.square ? " square" : " across") + ", " + metresText(depth, m) + " deep"; break;
    case col::Kind::Umbrella: what += ", canopies " + metresText(sp.spanU, m) + (sp.square ? " square" : " across") + (gap > 0 ? ", " + metresText(gap, m) + " apart" : ", touching"); break;
    case col::Kind::Branching: what += ", " + std::to_string(sp.branches) + " arms from " + metresText(depth, m) + " under the roof"; break;
    case col::Kind::Arched: what += ", " + std::to_string(arches) + (sp.pointed ? " pointed" : " round") + " arches rising " + metresText(depth - std::min(sp.plate, 0.5 * depth), m); break;
    }
    what += ground ? ", under the first floor" : umbrella ? ", their canopies the roof" : ", under the roof";
    if (eave) what += ", the roof out " + metresText(ov, m);
    return {what, {}, {}};
}

}  // namespace

void addColumnMoves(std::vector<MoveKind>& v)
{
    auto what = [](const char* op) { return info(op) ? info(op)->what.c_str() : ""; };
    auto zh = [](const char* op) { return info(op) ? info(op)->whatZh.c_str() : ""; };
    v.push_back(buildingMove("column_forest", what("column_forest"), zh("column_forest"), columnForest));
}

}  // namespace dn::arch::moves::impl

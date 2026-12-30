// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74C5 (docs/commands/batch74_design_moves_library.md "74C5"): the style moves bringing light in from above the roof
// line, on the building Building Rules made (StyleMoves.h), their solids from RoofLight.h:
//   - roof_lantern: one or several boxes rising out of the roof (centre, along the ridge, scattered; glazed all round,
//     on one or two sides, or louvred as a vent; a flat or shed top, solar panels on it), or a strip of the roof along
//     the ridge (the top of a hip) raised on a slot of glass or louvres; each cuts its light well through the roof (and,
//     `well` storeys deep, through the floors under it). Flat, pitched (45A), 74G's curved and vaulted roofs.
//   - clerestory: a band of glass where the roof meets the walls lifted off them (eave), where an upper part rises
//     over a lower roof (step), or round a crown on the roof (crown: a wide lantern inset from the walls, or the whole
//     ridge raised on a pitched roof).
// Pieces: walls, glass, frames and the roof's lantern pieces of kind "lantern" (the clerestory's glass "clerestory"),
// on the roof's storey; the measures lantern_count, lantern_share and clerestory_length read them.
#include <algorithm>
#include "core/SameRandom.h"
#include <cmath>
#include <map>
#include <mutex>
#include <random>

#include "core/arch/ArchFit.h"
#include "core/arch/RoofLight.h"
#include "core/arch/StyleMovesImpl.h"

namespace dn::arch::moves::impl {

namespace {

namespace rl = dn::arch::rooflight;
using dn::form::MoveContext;

int storeyCount(const Work& w) { return w.base ? int(w.base->storeys.size()) : 0; }
const bld::Storey& storeyAt(const Work& w, int i) { return w.base->storeys[size_t(i)]; }
double lenOf(const ON_2dVector& v) { return std::sqrt(v.x * v.x + v.y * v.y); }

bool isRoofSkin(const bld::Piece& p) { return p.part == bld::Part::Roof && p.brep && p.kind == "roof"; }
bool notRoofSurface(const std::string& k)
{
    return k == "parapet" || k == "railing" || k == "lantern" || k == "eave" || k == "ledge" || k == "cornice" || k == "garden" || k == "pergola";
}

// The roof's own solids: Building Rules' roof skin (kind "roof"), else what the roof moves made on it.
std::vector<size_t> roofIndices(const Work& w)
{
    std::vector<size_t> out;
    for (size_t i = 0; i < w.pieces.size(); ++i)
        if (w.pieces[i] && isRoofSkin(*w.pieces[i])) out.push_back(i);
    if (out.empty())
        for (size_t i = 0; i < w.pieces.size(); ++i)
            if (w.pieces[i] && w.pieces[i]->part == bld::Part::Roof && w.pieces[i]->brep && !notRoofSurface(w.pieces[i]->kind)) out.push_back(i);
    return out;
}

std::unique_ptr<rl::Surface> surfaceOf(const Work& w, const std::vector<size_t>& idx)
{
    std::vector<const ON_Brep*> b;
    for (size_t i : idx) b.push_back(w.pieces[i]->brep.get());
    return std::make_unique<rl::Surface>(b, std::max(w.tol, 1e-4 * w.m));
}

// A piece like p with another brep.
std::shared_ptr<const bld::Piece> withBrep(const bld::Piece& p, std::unique_ptr<ON_Brep> b)
{
    auto q = std::make_shared<bld::Piece>();
    q->part = p.part, q->storey = p.storey, q->function = p.function, q->kind = p.kind, q->area = p.area, q->unit = p.unit, q->record = p.record;
    q->component = p.component;
    q->faces = bld::facesByNormals(*b);
    q->brep = std::move(b);
    return q;
}

// The light well cut through the piece (a closed solid by a Boolean; anything else by leaving out its faces over the
// outline). True when it changed.
bool cutPiece(Work& w, size_t i, const Ring& outline, double z0, double z1, std::vector<std::string>& notes)
{
    const bld::Piece& p = *w.pieces[i];
    if (!p.brep) return false;
    const double tol = std::max(w.tol, 1e-5 * w.m);
    if (p.brep->IsSolid() && p.brep->m_F.Count() <= 600) {
        std::string why;
        auto cut = rl::cutWell(*p.brep, outline, z0, z1, tol, why);
        if (cut && cut->m_F.Count() > 0) {
            w.pieces[i] = withBrep(p, std::move(cut));
            return true;
        }
        if (!why.empty()) notes.push_back("the light well was not cut through the " + p.kind + " (" + why + ")");
        return false;
    }
    std::vector<int> keepF;
    for (int f = 0; f < p.brep->m_F.Count(); ++f) {
        const ON_3dPoint c = p.brep->m_F[f].BoundingBox().Center();
        if (!(dn::urban::inRing(outline, Pt(c.x, c.y)) && c.z > z0 && c.z < z1)) keepF.push_back(f);
    }
    if (int(keepF.size()) == p.brep->m_F.Count()) return false;
    if (keepF.empty()) {
        w.pieces.erase(w.pieces.begin() + long(i));
        return true;
    }
    std::unique_ptr<ON_Brep> nb(p.brep->DuplicateFaces(int(keepF.size()), keepF.data(), false));
    if (nb) w.pieces[i] = withBrep(p, std::move(nb));
    return true;
}

// The light well: the roof's solids (all its pieces but parapets) and, `well` storeys deep, the floors under it.
void lightWell(Work& w, const Ring& outline, double zLo, double zHi, int well, std::vector<std::string>& notes)
{
    const int n = storeyCount(w);
    for (size_t i = 0; i < w.pieces.size(); ++i) {
        const auto& p = w.pieces[i];
        if (!p || !p->brep || p->part != bld::Part::Roof || p->kind == "lantern" || p->kind == "parapet" || p->kind == "railing") continue;
        const size_t before = w.pieces.size();
        cutPiece(w, i, outline, zLo, zHi, notes);
        if (w.pieces.size() < before) --i;
    }
    for (int k = 0; k < well && n - 1 - k >= 1; ++k) {
        const int st = n - 1 - k;
        const double z = storeyAt(w, st).z;
        for (size_t i = 0; i < w.pieces.size(); ++i) {
            const auto& p = w.pieces[i];
            if (!p || !p->brep || p->part != bld::Part::Slab || p->storey != st) continue;
            const size_t before = w.pieces.size();
            cutPiece(w, i, outline, z - 2 * w.m, z + 2 * w.m, notes);
            if (w.pieces.size() < before) --i;
        }
    }
}

// The ridge: the roof's highest points, along the plan box's axis they spread on (one point: a hip's apex).
struct Ridge {
    Pt a, b;
    double z = 0;
    bool found = false;
};
Ridge ridgeOf(const Work& w, const std::vector<size_t>& idx, const dn::urban::Obb& box)
{
    Ridge r;
    double zmax = -1e300;
    for (size_t i : idx)
        for (int v = 0; v < w.pieces[i]->brep->m_V.Count(); ++v) zmax = std::max(zmax, w.pieces[i]->brep->m_V[v].point.z);
    if (zmax < -1e299) return r;
    std::vector<Pt> top;
    for (size_t i : idx)
        for (int v = 0; v < w.pieces[i]->brep->m_V.Count(); ++v) {
            const ON_3dPoint& p = w.pieces[i]->brep->m_V[v].point;
            if (p.z >= zmax - 0.02 * w.m) top.push_back(Pt(p.x, p.y));
        }
    if (top.empty()) return r;
    const ON_2dVector u = box.u, v(-box.u.y, box.u.x);
    double u0 = 1e300, u1 = -1e300, v0 = 1e300, v1 = -1e300, vs = 0, us = 0;
    for (const Pt& p : top) {
        const ON_2dVector d = p - box.c;
        u0 = std::min(u0, d * u), u1 = std::max(u1, d * u), v0 = std::min(v0, d * v), v1 = std::max(v1, d * v);
        vs += d * v, us += d * u;
    }
    const double nTop = double(top.size());
    if (u1 - u0 >= v1 - v0) r.a = box.c + u * u0 + v * (vs / nTop), r.b = box.c + u * u1 + v * (vs / nTop);
    else r.a = box.c + v * v0 + u * (us / nTop), r.b = box.c + v * v1 + u * (us / nTop);
    r.z = zmax, r.found = true;
    return r;
}

bool fitsIn(const Region& plan, const rl::Rect& r, double margin)
{
    for (const Pt& p : r.ring())
        if (!plan.contains(p) || dn::urban::distToRing(plan.outer, p) < margin) return false;
    for (const Ring& h : plan.holes)
        for (const Pt& p : r.ring())
            if (dn::urban::distToRing(h, p) < margin) return false;
    return plan.contains(r.c);
}

ON_2dVector towardOf(const std::string& t)
{
    static const std::map<std::string, double> words{{"n", 0}, {"ne", 45}, {"e", 90}, {"se", 135}, {"s", 180}, {"sw", 225}, {"w", 270}, {"nw", 315}};
    double brg = 0;
    if (auto it = words.find(t); it != words.end()) brg = it->second;
    else {
        char* end = nullptr;
        const double x = std::strtod(t.c_str(), &end);
        if (end && end != t.c_str()) brg = x;
    }
    return ON_2dVector(std::sin(brg * ON_PI / 180), std::cos(brg * ON_PI / 180));
}

// What a lantern move asks (roof_lantern, clerestory at crown).
struct Ask {
    std::string at = "centre";    // centre, ridge, scattered
    std::string form = "box";     // box, raised
    int count = 1;
    double share = 0.1;           // of the top plan's area, all the boxes together
    double width = 0, depth = 0;  // metres (model units) when given
    double inset = -1;            // crown: in from the walls (model units)
    double rise = 0;              // model units
    double vary = 0.2;
    std::string glazing = "all", face = "glass", cap = "flat", toward = "n";
    double slope = 12;
    double length = 1.0 / 3;      // raised: share of the ridge
    double capOver = -1;          // model units (-1: the lantern's own)
    int well = 0;
    double place[2] = {0, 0};
    int seed = 1;
    const char* what = "lantern";
};

struct Placed {
    std::vector<rl::Rect> rects;
    std::vector<double> rises;
};

Did makeLanterns(Work& w, const Ask& q, std::vector<std::string>& notes)
{
    const double m = w.m;
    const int n = storeyCount(w);
    if (n == 0) return {{}, {}, "no building to put a " + std::string(q.what) + " on"};
    const Region& plan = storeyAt(w, n - 1).plan;
    const double ztop = topOf(w);
    std::vector<size_t> idx = roofIndices(w);
    if (idx.empty()) return {{}, "the building has no roof to rise from", {}};
    const auto surf = surfaceOf(w, idx);
    if (surf->empty()) return {{}, "the roof has no top surface to stand on", {}};
    const bool pitched = surf->maxZ() - surf->minZ() > 0.6 * m;
    const dn::urban::Obb box = boxOf(plan);
    const double area = plan.area();
    const Ridge ridge = pitched ? ridgeOf(w, idx, box) : Ridge();
    const std::string at = q.at == "ridge" && !ridge.found ? std::string("centre") : q.at;
    if (q.at == "ridge" && !ridge.found) notes.push_back("the roof has no ridge (it is flat): the " + std::string(q.what) + " stands in the middle");
    const std::string form = q.form == "raised" && !pitched ? std::string("box") : q.form;
    if (q.form == "raised" && !pitched) notes.push_back("a flat roof has no ridge to raise: a box instead");
    const int count = std::clamp(q.count, 1, 8);
    const double margin = std::min(1.2 * m, 0.2 * box.hv);
    std::vector<std::string> said;
    Placed pl;
    std::mt19937 rng(static_cast<unsigned>(q.seed * 7919 + 13));
    // ---- the footprints
    if (form == "raised") {
        // along the ridge (a hip's apex: a square round it)
        rl::Rect r;
        const ON_2dVector d = ridge.b - ridge.a;
        const double L = lenOf(d);
        const double span = 2 * box.hv;
        double wd = q.width > 0 ? q.width : std::clamp(0.2 * span, 0.8 * m, 3 * m);
        r.c = ridge.a + d * 0.5;
        if (L > wd) {
            r.u = d / L;
            r.hu = std::max(0.5 * wd, 0.5 * std::clamp(q.length, 0.05, 1.0) * L);
            r.hv = 0.5 * wd;
        } else {
            if (q.width <= 0) wd = std::clamp(0.3 * span, 1.0 * m, 4 * m);
            r.u = box.u, r.hu = r.hv = 0.5 * wd;
        }
        pl.rects.push_back(r);
        pl.rises.push_back(q.rise);
    } else {
        double hu = 0, hv = 0;
        if (q.inset >= 0) {
            hu = box.hu - q.inset, hv = box.hv - q.inset;
            if (hu < 0.5 * m || hv < 0.5 * m) return {{}, "the plan is too small for a crown " + metresText(q.inset, m) + " in from the walls", {}};
        } else if (q.width > 0) {
            hu = 0.5 * q.width, hv = 0.5 * (q.depth > 0 ? q.depth : q.width);
        } else {
            const double each = std::clamp(q.share, 0.005, 0.6) * area / count;
            const double aspect = at == "scattered" ? 1.0 : std::clamp(box.hu / std::max(box.hv, 1e-9), 1.0, 2.0);
            hu = 0.5 * std::sqrt(each * aspect), hv = 0.5 * std::sqrt(each / aspect);
        }
        hu = std::max(hu, 0.3 * m), hv = std::max(hv, 0.3 * m);
        auto shrinkToFit = [&](rl::Rect r) {
            // first slid toward the plan's middle (a shed's ridge is its high eave), then made smaller
            const double mg = q.inset >= 0 ? 0.0 : margin;
            const Pt c0 = r.c;
            for (int k = 1; k <= 10 && !fitsIn(plan, r, mg); ++k) r.c = c0 + (box.c - c0) * (0.1 * k);
            if (!fitsIn(plan, r, mg)) r.c = c0;
            for (int k = 0; k < 8 && !fitsIn(plan, r, q.inset >= 0 ? 0.0 : margin); ++k) r.hu *= 0.85, r.hv *= 0.85;
            return fitsIn(plan, r, q.inset >= 0 ? 0.0 : margin) ? r : rl::Rect{r.c, r.u, 0, 0};
        };
        std::vector<Pt> centres;
        ON_2dVector axis = box.u;
        if (at == "ridge") {
            const ON_2dVector d = ridge.b - ridge.a;
            const double L = lenOf(d);
            axis = L > 1e-9 * m ? d / L : box.u;
            if (L < 1e-9 * m) {
                centres.assign(1, ridge.a);
            } else {
                for (int k = 0; k < count; ++k) centres.push_back(ridge.a + d * ((k + 0.5) / count));
            }
            if (count > 1 && L < 1e-9 * m) said.push_back("one apex: one " + std::string(q.what));
        } else if (at == "scattered" && count > 1) {
            // far apart from each other, inside the plan clear of the walls
            dn::UniformReal U(-1, 1);
            std::vector<Pt> cand;
            for (int t = 0; t < 400 && cand.size() < 120; ++t) {
                const double du = U(rng) * box.hu, dv = U(rng) * box.hv;  // in this order on every system
                const Pt p = box.c + box.u * du + ON_2dVector(-box.u.y, box.u.x) * dv;
                rl::Rect r{p, box.u, hu, hv};
                if (fitsIn(plan, r, margin)) cand.push_back(p);
            }
            if (cand.empty()) return {{}, "the plan has no room for " + std::to_string(count) + " " + q.what + "s", {}};
            centres.push_back(cand[0]);
            while (int(centres.size()) < count) {
                double best = -1;
                size_t bi = 0;
                for (size_t i = 0; i < cand.size(); ++i) {
                    double dmin = 1e300;
                    for (const Pt& c : centres) dmin = std::min(dmin, lenOf(cand[i] - c));
                    if (dmin > best) best = dmin, bi = i;
                }
                if (best < 2 * std::max(hu, hv) + 1.0 * m) break;
                centres.push_back(cand[bi]);
            }
            if (int(centres.size()) < count) said.push_back(std::to_string(centres.size()) + " of " + std::to_string(count) + " " + q.what + "s found room");
        } else {
            const Pt c0 = box.c + box.u * (std::clamp(q.place[0], -1.0, 1.0) * box.hu) + ON_2dVector(-box.u.y, box.u.x) * (std::clamp(q.place[1], -1.0, 1.0) * box.hv);
            const double spacing = count > 1 ? std::max(2 * hu + 1.0 * m, (2 * box.hu - 2 * margin) / count) : 0;
            for (int k = 0; k < count; ++k) centres.push_back(c0 + box.u * ((k - 0.5 * (count - 1)) * spacing));
        }
        for (const Pt& c : centres) {
            rl::Rect r = shrinkToFit(rl::Rect{c, axis, hu, hv});
            if (r.hu <= 0) {
                said.push_back("a " + std::string(q.what) + " left out: no room for it on the roof there");
                continue;
            }
            if (std::any_of(pl.rects.begin(), pl.rects.end(), [&](const rl::Rect& o) {
                    return std::fabs((o.c - r.c) * o.u) < o.hu + r.hu + 0.5 * m && std::fabs((o.c - r.c) * o.v()) < o.hv + r.hv + 0.5 * m;
                })) {
                said.push_back("a " + std::string(q.what) + " left out: it would run into another");
                continue;
            }
            pl.rects.push_back(r);
        }
        // several: of different heights (shuffled)
        std::vector<double> f;
        const int k = int(pl.rects.size());
        for (int i = 0; i < k; ++i) f.push_back(k > 1 ? 1 - q.vary + 2 * q.vary * i / (k - 1) : 1.0);
        dn::sameShuffle(f.begin(), f.end(), rng);
        for (int i = 0; i < k; ++i) pl.rises.push_back(q.rise * f[size_t(i)]);
    }
    if (pl.rects.empty()) return {{}, "no " + std::string(q.what) + " found room on the roof", {}};
    // ---- the solids
    int made = 0;
    double glassArea = 0;
    std::string first;
    const double tol = std::max(w.tol, 1e-5 * m);
    const double wallT = std::clamp(0.6 * w.rules.wall, 0.12, 0.3) * m;
    for (size_t i = 0; i < pl.rects.size(); ++i) {
        const rl::Rect& r = pl.rects[i];
        rl::Made mk;
        std::string why;
        if (form == "raised") {
            // the crown out of the roof skin under it (the piece with most of its area there)
            size_t best = idx.front();
            for (size_t j : idx) {
                const ON_BoundingBox bb = w.pieces[j]->brep->BoundingBox();
                if (bb.m_min.x <= r.c.x && bb.m_max.x >= r.c.x && bb.m_min.y <= r.c.y && bb.m_max.y >= r.c.y) best = j;
            }
            if (!w.pieces[best]->brep->IsSolid()) {
                said.push_back("the roof is not a closed solid: no raised crown");
                continue;
            }
            rl::Crown cr;
            cr.at = r, cr.rise = pl.rises[i], cr.m = m;
            cr.thick = std::clamp(0.3 * m, 0.15 * m, 0.4 * m);
            cr.glazing = q.glazing == "vent" || q.face == "louvre" ? "vent" : q.glazing == "open" ? "open" : "all";
            std::unique_ptr<ON_Brep> rest;
            if (!rl::raisedCrown(*w.pieces[best]->brep, *surf, cr, tol, mk, rest, why)) {
                said.push_back("the crown was not raised: " + why);
                continue;
            }
            w.pieces[best] = withBrep(*w.pieces[best], std::move(rest));
            // the other roof pieces (a cover, a second skin) and the floors under it
            std::vector<std::string> wn;
            for (size_t j = 0; j < w.pieces.size(); ++j)
                if (j != best && w.pieces[j] && w.pieces[j]->part == bld::Part::Roof && !notRoofSurface(w.pieces[j]->kind) && w.pieces[j]->kind != "roof") cutPiece(w, j, r.ring(), surf->minZ() - m, surf->maxZ() + m, wn);
            if (q.well > 0) lightWell(w, r.ring(), surf->maxZ() + 1e6 * m, surf->maxZ() + 2e6 * m, q.well, wn);  // the floors only
        } else {
            double under = -1e300;
            for (const Pt& p : r.ring()) under = std::max(under, surf->topNear(p, r.c, surf->maxZ()));
            double zc = 0;
            if (surf->topAt(r.c.x, r.c.y, zc)) under = std::max(under, zc);
            rl::Lantern l;
            l.at = r, l.m = m;
            l.top = under + pl.rises[i];
            l.glazing = q.glazing, l.face = q.face, l.cap = q.cap, l.slope = q.slope;
            l.toward = towardOf(q.toward);
            l.wall = wallT;
            if (q.capOver >= 0) l.capOver = q.capOver;
            // a small lantern's parts in proportion
            const double side = 2 * std::min(r.hu, r.hv);
            l.upstand = std::min(0.35 * m, 0.12 * pl.rises[i] + 0.1 * m);
            l.head = std::min(0.3 * m, std::max(0.12 * m, 0.08 * pl.rises[i]));
            l.capThick = std::clamp(0.05 * side, 0.12 * m, 0.3 * m);
            if (q.capOver < 0) l.capOver = std::clamp(0.06 * side, 0.1 * m, 0.6 * m);
            if (!rl::boxLantern(*surf, l, mk, why)) {
                said.push_back("a " + std::string(q.what) + " was not made: " + why);
                continue;
            }
            std::vector<std::string> wn;
            lightWell(w, r.ring(), std::min(surf->minZ(), ztop) - 1 * m, under + 0.01 * m, q.well, wn);
            for (const std::string& s : wn) said.push_back(s);
        }
        const int roofStorey = n;
        for (auto& b : mk.walls) add(w, bld::Part::Wall, roofStorey, "lantern", b.release());
        for (auto& b : mk.glass) add(w, bld::Part::Glass, roofStorey, "lantern", b.release());
        for (auto& b : mk.frames) add(w, bld::Part::Frame, roofStorey, "lantern", b.release());
        for (auto& b : mk.panels) add(w, bld::Part::Glass, roofStorey, "lantern pv", b.release());
        for (auto& b : mk.roofs) add(w, bld::Part::Roof, roofStorey, "lantern", b.release());
        glassArea += mk.glassArea;
        if (first.empty())
            first = metresText(2 * r.hu, m) + " x " + metresText(2 * r.hv, m) + (form == "raised" ? " raised " + metresText(pl.rises[i], m) : " rising " + metresText(pl.rises[i], m));
        ++made;
    }
    for (const std::string& s : said) notes.push_back(s);
    if (made == 0) return {{}, said.empty() ? "no " + std::string(q.what) + " was made" : said.front(), {}};
    const double share = area > 0 ? glassArea / area : 0;
    std::string glz = form == "raised" ? (q.glazing == "vent" || q.face == "louvre" ? "a louvred vent" : q.glazing == "open" ? "an open slot" : "a glass slot")
                                       : (q.glazing == "vent" || q.face == "louvre" ? "louvred" : q.glazing == "all" ? "glazed all round" : "glazed " + q.glazing);
    std::string s = std::to_string(made) + " " + (form == "raised" ? std::string("raised ridge") + (made > 1 ? "s" : "") : std::string(q.what) + (made > 1 ? "s" : "")) +
                    (at == "ridge" ? " on the ridge" : at == "scattered" ? " scattered" : " in the middle") + " (" + first + (made > 1 ? ", heights varied" : "") + "), " + glz +
                    "; glass " + num(std::round(share * 1000) / 10) + "% of the top floor" + (q.well > 0 ? "; the well open " + std::to_string(q.well) + " storey(s) down" : "");
    return {s, {}, {}};
}

Ask askOf(const Json& mv, double m, bool crown)
{
    Ask q;
    q.at = word(mv, "at", crown ? "centre" : "centre");
    if (q.at == "center" || q.at == "middle") q.at = "centre";
    if (q.at == "crown") q.at = "centre";
    q.form = word(mv, "form", "");
    q.count = int(value(mv, "count", q.at == "scattered" ? 3 : 1, 1, 8));
    q.share = value(mv, "size", crown ? 0.5 : 0.1, 0.01, 0.6);
    q.width = metres(mv, "width", 0, 0, 40, m);
    q.depth = metres(mv, "depth", 0, 0, 40, m);
    q.vary = value(mv, "vary", 0.2, 0, 0.6);
    q.glazing = word(mv, "glazing", "all");
    if (q.glazing == "one" || q.glazing == "one side") q.glazing = "one_side";
    if (q.glazing == "two" || q.glazing == "two sides") q.glazing = "two_sides";
    q.face = word(mv, "face", "glass");
    if (q.face == "louver" || q.face == "louvres" || q.face == "louvers") q.face = "louvre";
    q.toward = word(mv, "toward", "n");
    q.cap = word(mv, "top", q.glazing == "one_side" ? "shed" : "flat");
    q.slope = value(mv, "slope", 12, 0, 35);
    q.length = value(mv, "length", 1.0 / 3, 0.05, 1);
    q.well = int(value(mv, "well", 0, 0, 3));
    q.seed = int(value(mv, "seed", 1, 0, 1e6));
    if (const Json* p = mv.get("place"); p && p->isArray() && p->items.size() >= 2 && p->items[0].isNumber() && p->items[1].isNumber())
        q.place[0] = p->items[0].n, q.place[1] = p->items[1].n;
    return q;
}

Did roofLantern(const MoveContext& c, Work& w, std::vector<std::string>& notes)
{
    const Json& mv = *c.move;
    const double m = w.m;
    Ask q = askOf(mv, m, false);
    const bool pitchedRule = !w.rules.roof.empty() && w.rules.roof != "flat";
    // along the ridge of a pitched roof a raised strip unless a box is asked for (a flat roof: a box in the middle)
    if (q.form.empty()) q.form = q.at == "ridge" && pitchedRule ? "raised" : "box";
    if (q.form == "ridge" || q.form == "strip") q.form = "raised";
    // the rise over the roof: a box 2.5 m (over a flat roof) or 2 m (over the ridge); a raised ridge's slot 0.4 m
    const double defRise = q.form == "raised" ? 0.4 : pitchedRule ? 2.0 : 2.5;
    q.rise = q.form == "raised" ? metres(mv, "rise", defRise, 0.15, 1.5, m) : metres(mv, "rise", defRise, 0.8, 8, m);
    if (q.form == "raised") q.width = metres(mv, "width", 0, 0, 8, m);
    q.what = "lantern";
    return makeLanterns(w, q, notes);
}

// ---- clerestory

// Pieces lifted by `dz` (copies).
void lift(Work& w, const std::function<bool(const bld::Piece&)>& which, double dz)
{
    for (auto& p : w.pieces) {
        if (!p || !p->brep || !which(*p)) continue;
        auto b = std::make_unique<ON_Brep>(*p->brep);
        b->Translate(ON_3dVector(0, 0, dz));
        auto q = std::make_shared<bld::Piece>();
        q->part = p->part, q->storey = p->storey, q->function = p->function, q->kind = p->kind, q->area = p->area, q->unit = p->unit, q->record = p->record;
        q->component = p->component;
        q->faces = p->faces;
        q->brep = std::move(b);
        p = q;
    }
}

void addBand(Work& w, int storey, rl::Made& mk)
{
    for (auto& b : mk.walls) add(w, bld::Part::Wall, storey, "clerestory", b.release());
    for (auto& b : mk.glass) add(w, bld::Part::Glass, storey, "clerestory", b.release());
    for (auto& b : mk.frames) add(w, bld::Part::Frame, storey, "clerestory", b.release());
}

Did clerestory(const MoveContext& c, Work& w, std::vector<std::string>& notes)
{
    const Json& mv = *c.move;
    const double m = w.m;
    const int n = storeyCount(w);
    if (n == 0) return {{}, {}, "no building for a clerestory"};
    std::string at = word(mv, "at", "eave");
    if (at == "eaves" || at == "lifted" || at == "lift") at = "eave";
    if (at == "seam") at = "step";
    const double wall = std::max(0.15, w.rules.wall) * m;
    const double share = value(mv, "share", at == "step" ? 0.9 : 1.0, 0.1, 1);
    const bool louvre = word(mv, "face", "glass") == "louvre" || word(mv, "glazing", "all") == "vent";
    if (at == "crown") {
        Ask q = askOf(mv, m, true);
        const bool pitchedRule = !w.rules.roof.empty() && w.rules.roof != "flat";
        const double h = metres(mv, "height", pitchedRule ? 0.5 : 2.2, 0.2, 5, m);
        if (pitchedRule) {
            q.form = "raised", q.at = "ridge";
            q.length = share;
            q.rise = std::min(h, 1.5 * m);
            q.width = metres(mv, "width", 0, 0, 8, m);
        } else {
            q.form = "box", q.at = "centre", q.count = 1;
            const dn::urban::Obb b = boxOf(storeyAt(w, n - 1).plan);
            q.inset = mv.get("inset") ? metres(mv, "inset", 2, 0.3, 20, m) : std::max(1.5 * m, 0.18 * 2 * b.hv);
            q.rise = h + std::min(0.35 * m, 0.12 * h + 0.1 * m) + std::min(0.3 * m, std::max(0.12 * m, 0.08 * h)) + 0.05 * m;
            q.capOver = metres(mv, "overhang", 0.6, 0, 3, m);
        }
        q.glazing = louvre ? "vent" : "all";
        q.what = "clerestory crown";
        Did d = makeLanterns(w, q, notes);
        if (!d.summary.empty()) d.summary = "a clerestory crown: " + d.summary;
        return d;
    }
    rl::Made total;
    int bands = 0;
    if (at == "eave") {
        // the roof lifted off the walls on a band of glass
        const double h = metres(mv, "height", 0.8, 0.2, 4, m);
        const double ztop = topOf(w);
        double soffit = 1e300;
        for (const auto& p : w.pieces)
            if (p && isRoofSkin(*p)) soffit = std::min(soffit, p->brep->BoundingBox().m_min.z);
        if (soffit > 1e299) return {{}, "the building has no roof to lift", {}};
        const double dz = h + std::max(0.0, ztop - soffit);
        lift(w, [&](const bld::Piece& p) { return (p.storey >= n && p.part != bld::Part::Core) || p.part == bld::Part::Roof || p.kind == "gable"; }, dz);
        const Region& plan = storeyAt(w, n - 1).plan;
        const std::string on = word(mv, "on", "all");
        const auto fs = facadesOn(plan, on, w.in ? w.in->facing : ON_2dVector(0, 0), m);
        // every facade of the top plan gets glass (named ones) or wall (the rest): nothing open under the roof
        for (const Facade& f : facadesOf(plan, m)) {
            const bool named = std::any_of(fs.begin(), fs.end(), [&](const Facade& g) { return lenOf(g.a - f.a) < 1e-6 * m && lenOf(g.b - f.b) < 1e-6 * m; });
            if (!named) {
                // a facade not named: the band solid (nothing open under the roof)
                const ON_2dVector d = f.b - f.a;
                const double L = lenOf(d);
                if (!(L > 0)) continue;
                const ON_2dVector x = d / L, left(-x.y, x.x);
                auto* solid = ON_Brep::New();
                bld::appendBox(*solid, ON_3dPoint(f.a.x, f.a.y, ztop), ON_3dVector(x.x, x.y, 0) * L, ON_3dVector(left.x, left.y, 0) * wall, ON_3dVector(0, 0, h));
                add(w, bld::Part::Wall, n - 1, "clerestory", solid);
                continue;
            }
            rl::Band b;
            b.a = f.a, b.b = f.b, b.z0 = ztop, b.topA = b.topB = ztop + h, b.m = m;
            b.share = share;
            b.wall = wall, b.inset = 0.5 * wall - 0.02 * m, b.thick = 0.04 * m, b.louvre = louvre;
            b.mullions = metres(mv, "mullions", 1.5, 0.5, 6, m);
            rl::Made mk;
            rl::band(b, mk);
            total.bandLength += mk.bandLength, total.glassArea += mk.glassArea;
            ++bands;
            addBand(w, n - 1, mk);
        }
        if (bands == 0) return {{}, "no facade named by on=" + on + " for the clerestory", {}};
        notes.push_back("the roof lifted " + metresText(dz, m));
        return {"the roof lifted off the walls on a clerestory " + metresText(h, m) + " high, " + metresText(total.bandLength, m) + " of it on " + std::to_string(bands) +
                    " facade(s)" + (louvre ? " (louvred)" : ""),
                {}, {}};
    }
    if (at == "step") {
        // where an upper part rises over a lower roof: the foot of its wall glazed
        const double hAsk = metres(mv, "height", 1.2, 0.3, 4, m);
        for (int i = 1; i < n; ++i) {
            const bld::Storey& lo = storeyAt(w, i - 1);
            const bld::Storey& up = storeyAt(w, i);
            for (const Facade& f : facadesOf(up.plan, m)) {
                if (f.ring != 0 || f.length < 2 * m) continue;
                const Pt mid = f.a + f.x * (0.5 * f.length);
                const Pt out = mid + f.n * (0.6 * m);
                if (!lo.plan.contains(out) || dn::urban::distToRing(lo.plan.outer, mid) < 0.5 * m) continue;  // the walls run on down: no step
                const double slabT = w.rules.slab * m;
                const double z0 = up.z + slabT + 0.3 * m;
                const double h = std::min(hAsk, up.height - slabT - 0.3 * m - 0.3 * m);
                if (h < 0.3 * m) continue;
                // the windows above the band kept, the wall rebuilt round them and the band
                std::vector<std::array<double, 4>> g = glassOn(w, i, f, up.z, up.height);
                const double t = wall;
                strip(w, i, {f}, 0.6 * m);
                std::vector<Opening> ops;
                const double bandS0 = 0.5 * (1 - share) * f.length + 0.3 * m, bandS1 = f.length - bandS0;
                Opening bo;
                bo.poly = rectRing(bandS0, bandS1, z0 - up.z, z0 - up.z + h);
                bo.glass = false;
                ops.push_back(bo);
                std::vector<std::array<double, 4>> merged;
                for (const auto& q : g) {
                    if (q[2] < z0 - up.z + h + 0.2 * m) continue;  // in the band
                    bool dup = false;
                    for (auto& x : merged)
                        if (q[0] < x[1] && q[1] > x[0] && q[2] < x[3] && q[3] > x[2]) {
                            x = {std::min(x[0], q[0]), std::max(x[1], q[1]), std::min(x[2], q[2]), std::max(x[3], q[3])};
                            dup = true;
                        }
                    if (!dup) merged.push_back(q);
                }
                for (const auto& q : merged) {
                    Opening o;
                    o.poly = rectRing(q[0], q[1], q[2], q[3]);
                    ops.push_back(o);
                }
                wallWithOpenings(w, i, f, up.z, up.height, t, ops, 0.12 * m, "wall");
                rl::Band b;
                b.a = f.at(bandS0, 0), b.b = f.at(bandS1, 0);
                b.a = Pt(f.a.x + f.x.x * bandS0, f.a.y + f.x.y * bandS0), b.b = Pt(f.a.x + f.x.x * bandS1, f.a.y + f.x.y * bandS1);
                b.z0 = z0, b.topA = b.topB = z0 + h, b.m = m, b.share = 1;
                b.wall = t, b.inset = 0.5 * t - 0.02 * m, b.louvre = louvre;
                rl::Made mk;
                rl::band(b, mk);
                total.bandLength += mk.bandLength, total.glassArea += mk.glassArea;
                ++bands;
                addBand(w, i, mk);
            }
        }
        if (bands == 0) return {{}, "the building has no step where an upper part rises over a lower roof (a setback, a lower wing): no clerestory there", {}};
        return {"a clerestory " + metresText(hAsk, m) + " high at " + std::to_string(bands) + " step(s) in the roof, " + metresText(total.bandLength, m) + " long" +
                    (louvre ? " (louvred)" : ""),
                {}, {}};
    }
    return {{}, {}, "clerestory at: crown, step or eave (not \"" + at + "\")"};
}

// ---- the measures

// A planar face's area from its loops (their edges are lines: Building Rules' and the moves' solids).
double planarArea(const ON_BrepFace& F)
{
    const ON_Brep* b = F.Brep();
    if (!b) return 0;
    double a = 0;
    for (int li = 0; li < F.LoopCount(); ++li) {
        const ON_BrepLoop* L = F.Loop(li);
        if (!L) continue;
        std::vector<ON_3dPoint> p;
        for (int ti = 0; ti < L->TrimCount(); ++ti) {
            const ON_BrepTrim* t = L->Trim(ti);
            const ON_BrepEdge* e = t ? t->Edge() : nullptr;
            if (!e) continue;
            p.push_back(t->m_bRev3d ? e->PointAtEnd() : e->PointAtStart());
        }
        ON_3dVector n(0, 0, 0);
        for (size_t i = 0; i < p.size(); ++i) {
            const ON_3dPoint& u = p[i];
            const ON_3dPoint& v = p[(i + 1) % p.size()];
            n.x += (u.y - v.y) * (u.z + v.z), n.y += (u.z - v.z) * (u.x + v.x), n.z += (u.x - v.x) * (u.y + v.y);
        }
        const double la = 0.5 * n.Length();
        a += L->m_type == ON_BrepLoop::outer ? la : -la;
    }
    return std::max(0.0, a);
}

double uprightArea(const ON_Brep& b, double minRun, double* run)
{
    double a = 0;
    for (int f = 0; f < b.m_F.Count(); ++f) {
        const ON_BrepFace& F = b.m_F[f];
        ON_Plane pl;
        if (!F.IsPlanar(&pl, 1e-6)) continue;
        if (std::fabs(pl.zaxis.z) > 0.05) continue;
        const double fa = planarArea(F);
        if (!(fa > 0)) continue;
        const ON_BoundingBox bb = F.BoundingBox();
        const double h = bb.m_max.z - bb.m_min.z;
        if (h <= 0) continue;
        const double r = fa / h;
        if (r < minRun) continue;
        a += fa;
        if (run) *run += r;
    }
    return a;
}

double topFloorArea(const dn::arch::fit::Building& b)
{
    int top = -1;
    for (const auto& p : b.parts)
        if (p.part == "slab" && p.storey >= 0) top = std::max(top, p.storey);
    double a = 0;
    for (const auto& p : b.parts) {
        if (p.part != "slab" || p.storey != top) continue;
        const ON_Brep* br = ON_Brep::Cast(p.geometry.get());
        if (!br) continue;
        for (int f = 0; f < br->m_F.Count(); ++f) {
            ON_Plane pl;
            if (!br->m_F[f].IsPlanar(&pl, 1e-6)) continue;
            const ON_3dVector nrm = br->m_F[f].NormalAt(br->m_F[f].Domain(0).Mid(), br->m_F[f].Domain(1).Mid());
            if (nrm.z < 0.99) continue;
            a += planarArea(br->m_F[f]);
        }
    }
    return a;
}

std::once_flag g_measures;

}  // namespace

void addLightMoves(std::vector<dn::form::MoveKind>& v)
{
    auto what = [](const char* op) { return info(op) ? info(op)->what.c_str() : ""; };
    auto zh = [](const char* op) { return info(op) ? info(op)->whatZh.c_str() : ""; };
    v.push_back(buildingMove("roof_lantern", what("roof_lantern"), zh("roof_lantern"), roofLantern));
    v.push_back(buildingMove("clerestory", what("clerestory"), zh("clerestory"), clerestory));
}

void registerLightMeasures()
{
    std::call_once(g_measures, [] {
        namespace fit = dn::arch::fit;
        fit::addPartsMeasure("lantern_count", "card 74C5: lanterns and raised ridges on the roof (their tops, roof pieces of kind lantern)", "count",
                             [](const fit::Building& b, double& v, std::string&) {
                                 v = 0;
                                 for (const auto& p : b.parts)
                                     if (p.part == "roof" && p.kind == "lantern") ++v;
                                 return true;
                             });
        fit::addPartsMeasure("lantern_share", "card 74C5: the lanterns' glass above the roof (one side) over the top floor's area", "share",
                             [](const fit::Building& b, double& v, std::string& why) {
                                 const double fa = topFloorArea(b);
                                 if (!(fa > 0)) return why = "no floor slab to measure against", false;
                                 double g = 0;
                                 for (const auto& p : b.parts)
                                     if (p.part == "glass" && p.kind == "lantern")
                                         if (const ON_Brep* br = ON_Brep::Cast(p.geometry.get())) g += 0.5 * uprightArea(*br, 0.1 * b.metre, nullptr);
                                 v = g / fa;
                                 return true;
                             });
        fit::addPartsMeasure("clerestory_length", "card 74C5: clerestory bands' glass along their lines (metres)", "m",
                             [](const fit::Building& b, double& v, std::string&) {
                                 double run = 0;
                                 for (const auto& p : b.parts)
                                     if (p.part == "glass" && p.kind == "clerestory")
                                         if (const ON_Brep* br = ON_Brep::Cast(p.geometry.get())) uprightArea(*br, 0.2 * b.metre, &run);
                                 v = 0.5 * run / (b.metre > 0 ? b.metre : 1);
                                 return true;
                             });
    });
}

}  // namespace dn::arch::moves::impl

namespace dn::arch::rooflight {
void registerMeasures() { dn::arch::moves::impl::registerLightMeasures(); }
}  // namespace dn::arch::rooflight

namespace {
// The measures in the shared table when the program starts (as RepeatUnit.cpp's): check style_fit lists them before any style is read.
[[maybe_unused]] const bool kRegistered = (dn::arch::rooflight::registerMeasures(), true);
}  // namespace

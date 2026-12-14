// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74C2 (docs/commands/batch74_design_moves_library.md "74C2"): a facade region the facade moves share. Each move
// with a region changes only the region (its pieces closed and valid, the rest of the facade as it was); bays every,
// alternate, a pattern or a list, their widths; a region crossing windows; metres and millimetres alike; the measures
// region_share and bay_alternation; the design-moves library's checks and resolve of region, bays, widths.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <string>

#include "core/arch/ArchStyle.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/DesignMoves.h"
#include "core/arch/StyleMoves.h"
#include "core/arch/StyleMovesRegion.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace bld = dn::arch::building;
namespace mv = dn::arch::moves;
namespace st = dn::arch::style;
namespace dm = dn::arch::design_moves;
namespace im = dn::arch::moves::impl;
using Json = dn::json::Value;

namespace {

// A 30 x 18 m slab 12 m high, in metres (unit 1) or millimetres (unit 1000): its south facade is y = 0, x 0 to 30.
bld::Input slabInput(double unit = 1)
{
    bld::Input in;
    in.footprint.outer = {bld::Pt(0, 0), bld::Pt(30 * unit, 0), bld::Pt(30 * unit, 18 * unit), bld::Pt(0, 18 * unit)};
    in.height = 12 * unit;
    return in;
}

Json arr(std::initializer_list<double> v)
{
    Json a = Json::array();
    for (double x : v) a.push(Json::number(x));
    return a;
}

Json moveOf(const std::string& op, std::initializer_list<std::pair<const char*, Json>> fields = {})
{
    Json m = Json::object();
    m.set("op", Json::string(op));
    for (const auto& [k, v] : fields) m.set(k, v);
    return m;
}

Json regionX(double a, double b, const char* on = "S")
{
    Json r = Json::object();
    r.set("x", arr({a, b}));
    r.set("on", Json::string(on));
    return r;
}

// The neutral building with these moves (none: the plain building), in metres or millimetres.
bld::Building buildWith(const std::vector<Json>& moves, double unit = 1)
{
    Json style, withIt;
    std::string why;
    CHECK(st::resolve("neutral", style, why));
    for (const Json& m : moves) {
        CHECK(mv::withMove(style, m, withIt, why));
        style = withIt;
    }
    bld::Rules r;
    r.unit = unit;
    r.detail = "simple";
    r.units = "off";
    st::toRules(style, r, [](const std::string&) { return false; });
    if (moves.empty()) r.moves = nullptr;
    return bld::build(slabInput(unit), r, 1e-6 * unit);
}

bool said(const std::vector<std::string>& lines, const std::string& part)
{
    return std::any_of(lines.begin(), lines.end(), [&](const std::string& l) { return l.find(part) != std::string::npos; });
}

void dump(const bld::Building& B)
{
    for (const auto& l : B.moves) std::printf("    %s\n", l.c_str());
    for (const auto& l : B.moveGaps) std::printf("    gap: %s\n", l.c_str());
}

// The glass faces' boxes on the south facade (y < 0.6 m) whose centres lie outside x in [a, b].
std::multiset<std::string> southGlassOutside(const bld::Building& B, double a, double b, double unit = 1)
{
    std::multiset<std::string> out;
    for (const auto& p : B.pieces) {
        if (p.part != bld::Part::Glass || !p.brep) continue;
        for (int f = 0; f < p.brep->m_F.Count(); ++f) {
            const ON_BoundingBox bb = p.brep->m_F[f].BoundingBox();
            const ON_3dPoint c = bb.Center();
            if (c.y > 0.6 * unit || (c.x > a * unit && c.x < b * unit)) continue;
            char k[160];
            std::snprintf(k, sizeof k, "%d %.3f %.3f %.3f %.3f %.3f %.3f", p.storey, bb.m_min.x / unit, bb.m_min.y / unit, bb.m_min.z / unit, bb.m_max.x / unit,
                          bb.m_max.y / unit, bb.m_max.z / unit);
            out.insert(k);
        }
    }
    return out;
}

// Faces of every piece but those of these kinds off the south facade (what the move did not touch on the other facades).
long facesBut(const bld::Building& B, const std::set<std::string>& kinds, double ySouth = 1e300)
{
    long n = 0;
    for (const auto& p : B.pieces) {
        if (!p.brep || kinds.count(p.kind)) continue;
        // faces standing off the south facade (the region's) only: a storey's ring of walls loses its south faces
        for (int f = 0; f < p.brep->m_F.Count(); ++f) n += p.brep->m_F[f].BoundingBox().Center().y >= ySouth ? 1 : 0;
    }
    return n;
}

bool allValid(const bld::Building& B, const std::set<std::string>& kinds)
{
    bool ok = true;
    for (const auto& p : B.pieces)
        if (kinds.count(p.kind) && p.brep) {
            const bool good = p.brep->IsValid() && p.brep->IsSolid();
            if (!good) std::printf("    %s piece on storey %d: valid %d solid %d\n", p.kind.c_str(), p.storey, int(p.brep->IsValid()), int(p.brep->IsSolid()));
            ok = ok && good;
        }
    return ok;
}

// The x extent of the pieces of these kinds standing out of the south facade.
std::pair<double, double> southExtent(const bld::Building& B, const std::set<std::string>& kinds, int& count)
{
    double lo = 1e300, hi = -1e300;
    count = 0;
    for (const auto& p : B.pieces) {
        if (!p.brep || !kinds.count(p.kind)) continue;
        const ON_BoundingBox bb = p.brep->BoundingBox();
        if (bb.m_max.y > 1.0) continue;
        lo = std::min(lo, bb.m_min.x), hi = std::max(hi, bb.m_max.x);
        ++count;
    }
    return {lo, hi};
}

std::shared_ptr<const ON_Geometry> slabBox()
{
    ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0),  ON_3dPoint(30, 0, 0),  ON_3dPoint(30, 18, 0),  ON_3dPoint(0, 18, 0),
                       ON_3dPoint(0, 0, 12), ON_3dPoint(30, 0, 12), ON_3dPoint(30, 18, 12), ON_3dPoint(0, 18, 12)};
    return std::shared_ptr<const ON_Geometry>(ON_BrepBox(c));
}

// region_share and bay_alternation of one kind's pieces.
std::pair<double, double> coverOf(const bld::Building& B, const std::string& kind)
{
    Json e = Json::object(), ck = Json::array();
    for (const char* m : {"region_share", "bay_alternation"}) {
        Json c = Json::object();
        c.set("measure", Json::string(m));
        c.set("kind", Json::string(kind));
        c.set("min", Json::number(0));
        ck.push(c);
    }
    e.set("check", ck);
    const auto r = dm::checks(e, B, {slabBox()}, 1);
    if (r.size() != 2 || !r[0].measured || !r[1].measured) return {-1, -1};
    return {r[0].value, r[1].value};
}

}  // namespace

TEST(arch74c2_bays_and_rects)
{
    im::FacadeRegion r;
    r.given = true;
    r.bays = "alternate";
    r.widths = {3.75};
    im::Facade f;
    f.a = bld::Pt(0, 0), f.b = bld::Pt(30, 0), f.length = 30, f.x = ON_2dVector(1, 0), f.n = ON_2dVector(0, -1);
    auto rs = im::rectsOn(r, f, 0, 12, 1);
    CHECK(rs.size() == 4);  // bays 1 3 5 7 of 8
    if (rs.size() == 4) CHECK(std::fabs(rs[0].s0) < 1e-9 && std::fabs(rs[0].s1 - 3.75) < 1e-9 && rs[1].bay == 3 && std::fabs(rs[3].s0 - 22.5) < 1e-9);
    // a pattern: "A B B" (the As), widths cycled and stretched to the facade
    r.bays = "pattern", r.mark = "abb:a", r.widths = {6, 3};
    const auto bs = im::baysOf(r, 30, 1);
    CHECK(bs.size() == 6 && std::fabs(bs.back().second - 30) < 1e-9);  // 6 3 6 3 6 3 = 27 stretched to 30 (33 is as far off)
    if (bs.size() == 6) CHECK(std::fabs(bs[0].second - 6 * 30.0 / 27) < 1e-9);
    rs = im::rectsOn(r, f, 0, 12, 1);
    CHECK(rs.size() == 2);  // bays 1, 4
    if (rs.size() == 2) CHECK(rs[0].bay == 1 && rs[1].bay == 4);
    // a list, negative from the far end; clipped by x and y
    r.bays = "list", r.list = {1, -1}, r.widths = {5};
    r.x0 = 0.1, r.x1 = 1, r.y0 = 0.5, r.y1 = 1;
    rs = im::rectsOn(r, f, 0, 12, 1);
    CHECK(rs.size() == 2);
    if (rs.size() == 2) CHECK(std::fabs(rs[0].s0 - 3) < 1e-9 && std::fabs(rs[0].s1 - 5) < 1e-9 && std::fabs(rs[1].s0 - 25) < 1e-9 && std::fabs(rs[0].z0 - 6) < 1e-9);
    // a stretch of the facade: its ends convex only at the facade's own
    f.convexStart = f.convexEnd = true;
    const im::Facade g = im::subFacade(f, 0, 12), h = im::subFacade(f, 10, 20);
    CHECK(g.convexStart && !g.convexEnd && std::fabs(g.length - 12) < 1e-9);
    CHECK(!h.convexStart && !h.convexEnd && std::fabs(h.a.x - 10) < 1e-9);
    CHECK(im::takesRegion("stick_lattice") && im::takesRegion("undulating_wall") && !im::takesRegion("awnings"));
}

TEST(arch74c2_region_written_wrong_is_a_gap)
{
    Json bad = Json::object();
    bad.set("x", arr({0.8, 0.2}));
    for (const Json& m : {moveOf("stick_lattice", {{"region", bad}}), moveOf("vertical_ribs", {{"bays", Json::string("A1 B")}}),
                          moveOf("long_window", {{"widths", Json::number(0.1)}, {"bays", Json::string("alternate")}}), moveOf("perforated_panels", {{"region", Json::string("left")}})}) {
        const bld::Building B = buildWith({m});
        CHECK(B.ok && !B.moveGaps.empty());
        if (B.moveGaps.empty()) dump(B);
    }
}

TEST(arch74c2_skins_only_in_the_region)
{
    // Each skin on the middle half of the south facade: its pieces there only (valid closed solids), the north, east
    // and west facades' pieces as they were, and the south facade's glass as it was.
    const bld::Building B0 = buildWith({});
    CHECK(B0.ok);
    struct Case {
        Json move;
        std::set<std::string> kinds;
    };
    const std::vector<Case> cases = {
        {moveOf("stick_lattice", {{"region", regionX(0.25, 0.75)}}), {"lattice"}},
        {moveOf("louvres", {{"region", regionX(0.25, 0.75)}, {"orientation", Json::string("vertical")}}), {"louvre"}},
        {moveOf("perforated_panels", {{"region", regionX(0.25, 0.75)}}), {"panel"}},
        {moveOf("double_skin", {{"region", regionX(0.25, 0.75)}}), {"skin", "walkway"}},
        {moveOf("brick_bond", {{"region", regionX(0.25, 0.75)}}), {"brick"}},
        {moveOf("brick_bond", {{"region", regionX(0.25, 0.75)}, {"bond", Json::string("decorative")}}), {"brick screen"}},
        {moveOf("tile_wall", {{"region", regionX(0.25, 0.75)}}), {"tiles"}},
        {moveOf("vertical_ribs", {{"region", regionX(0.25, 0.75)}}), {"rib"}},
        {moveOf("layered_courses", {{"region", regionX(0.25, 0.75)}}), {"courses"}},
    };
    for (const Case& c : cases) {
        const bld::Building B = buildWith({c.move});
        CHECK(B.ok && B.moveGaps.empty() && said(B.moves, "in a region"));
        int n = 0;
        const auto [lo, hi] = southExtent(B, c.kinds, n);
        const bool inside = n > 0 && lo > 7.5 - 0.7 && hi < 22.5 + 0.7;
        CHECK(inside);
        CHECK(allValid(B, c.kinds));
        // nothing of the kind elsewhere, the other facades as they were, the south glass as it was
        int all = 0;
        for (const auto& p : B.pieces) all += (c.kinds.count(p.kind) && p.brep) ? 1 : 0;
        CHECK(all == n);
        CHECK(facesBut(B, c.kinds, 1.0) == facesBut(B0, c.kinds, 1.0));
        CHECK(southGlassOutside(B, -1, -1) == southGlassOutside(B0, -1, -1) || c.kinds.count("skin"));
        if (!inside || all != n) {
            std::printf("  %s: %d pieces from x %.2f to %.2f (%d in all)\n", c.move.str("op").c_str(), n, lo, hi, all);
            dump(B);
        }
    }
}

TEST(arch74c2_walls_rebuilt_only_in_the_region)
{
    // The wall moves rebuild the region's stretch only: the south glass outside it as it was (the same panes), the
    // other facades untouched, every wall a valid closed solid; the move's openings in the region.
    const bld::Building B0 = buildWith({});
    const auto before = southGlassOutside(B0, 7.5, 22.5);
    CHECK(!before.empty());
    for (const Json& m : {moveOf("light_slits", {{"region", regionX(0.25, 0.75)}, {"count", Json::number(3)}}), moveOf("deep_openings", {{"region", regionX(0.25, 0.75)}}),
                          moveOf("long_window", {{"region", regionX(0.25, 0.75)}, {"at", Json::string("2")}}),
                          moveOf("scattered_openings", {{"region", regionX(0.25, 0.75)}})}) {
        const bld::Building B = buildWith({m});
        CHECK(B.ok && B.moveGaps.empty() && said(B.moves, "in a region"));
        const auto after = southGlassOutside(B, 7.5 - 0.05, 22.5 + 0.05);
        // panes whose centres lie outside the region stay where they were (those it overlaps go with their window)
        size_t kept = 0;
        for (const auto& k : after) kept += before.count(k) ? 1 : 0;
        CHECK(kept == after.size() && after.size() + 8 >= before.size());
        CHECK(allValid(B, {"wall"}));
        CHECK(facesBut(B, {}, 1.0) == facesBut(B0, {}, 1.0));
        if (facesBut(B, {}, 1.0) != facesBut(B0, {}, 1.0)) {
            std::map<std::string, long> d;
            for (int s = 0; s < 2; ++s)
                for (const auto& p : (s ? B : B0).pieces) {
                    if (!p.brep || p.brep->BoundingBox().m_max.y < 1.0) continue;
                    const ON_BoundingBox bb = p.brep->BoundingBox();
                    char k[200];
                    std::snprintf(k, sizeof k, "%s/%s/%d %.2f,%.2f,%.2f..%.2f,%.2f,%.2f", bld::partName(p.part), p.kind.c_str(), p.storey, bb.m_min.x, bb.m_min.y,
                                  bb.m_min.z, bb.m_max.x, bb.m_max.y, bb.m_max.z);
                    d[k] += (s ? 1 : -1) * p.brep->m_F.Count();
                }
            for (const auto& [k, v] : d)
                if (v) std::printf("    %s: %+ld faces\n", k.c_str(), v);
        }
        // new glass inside the region
        long inRegion = 0;
        for (const auto& p : B.pieces)
            if (p.part == bld::Part::Glass && p.brep) {
                const ON_3dPoint c = p.brep->BoundingBox().Center();
                inRegion += (c.y < 1.2 && c.x > 7.5 && c.x < 22.5) ? 1 : 0;
            }
        CHECK(inRegion > 0);
        if (kept != after.size() || inRegion == 0) {
            std::printf("  %s: %zu of %zu panes kept, %ld glass in the region\n", m.str("op").c_str(), kept, after.size(), inRegion);
            dump(B);
        }
    }
}

TEST(arch74c2_region_crossing_openings)
{
    // x 0.3-0.7 cuts through the windows at 9 m and 21 m: those windows go with the region (the move draws its own),
    // the walls stay valid closed solids and the stretches meet the kept walls.
    for (const Json& m : {moveOf("deep_openings", {{"region", regionX(0.3, 0.7)}}), moveOf("long_window", {{"region", regionX(0.31, 0.69)}}),
                          moveOf("light_slits", {{"region", regionX(0.33, 0.52)}, {"mode", Json::string("horizontal")}})}) {
        const bld::Building B = buildWith({m});
        CHECK(B.ok && B.moveGaps.empty());
        CHECK(allValid(B, {"wall"}));
        // the south walls still run the whole facade at every storey: their faces' extents cover x 0..30 at y = 0
        for (size_t i = 0; i < B.storeys.size(); ++i) {
            double lo = 1e300, hi = -1e300;
            for (const auto& p : B.pieces)
                if (p.part == bld::Part::Wall && p.kind == "wall" && p.storey == int(i) && p.brep && p.brep->BoundingBox().m_max.y < 1.0)
                    lo = std::min(lo, p.brep->BoundingBox().m_min.x), hi = std::max(hi, p.brep->BoundingBox().m_max.x);
            CHECK(lo < 0.5 && hi > 29.5);
        }
        // a region given with y: only its storeys
        Json r = regionX(0.3, 0.7);
        r.set("y", arr({0.5, 1}));
        const bld::Building C = buildWith({moveOf("deep_openings", {{"region", r}})});
        CHECK(C.ok && C.moveGaps.empty() && allValid(C, {"wall"}));
    }
}

TEST(arch74c2_alternate_bays_and_measures)
{
    // a lattice on alternate bays of the south facade (8 bays of 3.75 m): 4 stretches, half the facade
    Json m = moveOf("stick_lattice", {{"on", Json::string("S")}, {"bays", Json::string("alternate")}, {"widths", Json::number(3.75)}});
    const bld::Building B = buildWith({m});
    CHECK(B.ok && B.moveGaps.empty() && said(B.moves, "alternate bays"));
    const auto [share, runs] = coverOf(B, "lattice");
    CHECK(share > 0.4 && share < 0.6);
    CHECK(runs == 4);
    if (runs != 4 || !(share > 0.4 && share < 0.6)) std::printf("  alternate: share %.3f, %g stretches\n", share, runs);
    // the whole facade: one stretch, all of it
    const bld::Building W = buildWith({moveOf("stick_lattice", {{"on", Json::string("S")}})});
    const auto [ws, wr] = coverOf(W, "lattice");
    CHECK(ws > 0.95 && wr == 1);
    // a pattern "A B B" and a list of bays
    const bld::Building P = buildWith({moveOf("vertical_ribs", {{"on", Json::string("S")}, {"bays", Json::string("A B B")}, {"widths", Json::number(3.75)}})});
    CHECK(P.ok && P.moveGaps.empty() && coverOf(P, "rib").second == 3);  // bays 1, 4, 7
    const bld::Building L = buildWith({moveOf("perforated_panels", {{"on", Json::string("S")}, {"bays", arr({1, -1})}, {"widths", Json::number(5)}})});
    CHECK(L.ok && L.moveGaps.empty() && coverOf(L, "panel").second == 2);
    // a patch: a third of the width, the top quarter
    Json r = regionX(1.0 / 3, 2.0 / 3);
    r.set("y", arr({0.7, 0.95}));
    const bld::Building Q = buildWith({moveOf("brick_bond", {{"region", r}, {"bond", Json::string("decorative")}})});
    const auto [qs, qr] = coverOf(Q, "brick screen");
    CHECK(qs > 0.05 && qs < 0.12 && qr == 1);
    if (!(qs > 0.05 && qs < 0.12)) std::printf("  patch share %.3f\n", qs);
    // the measures are the library's
    std::set<std::string> ms;
    for (const auto& [n, w] : dm::measures()) ms.insert(n);
    CHECK(ms.count("region_share") && ms.count("bay_alternation"));
}

TEST(arch74c2_undulating_span)
{
    // the wave only over the span; the rest of the facade keeps its walls and windows
    const bld::Building B0 = buildWith({});
    const bld::Building B = buildWith({moveOf("undulating_wall", {{"on", Json::string("S")}, {"span", arr({0.3, 0.7})}, {"waves", Json::number(2)}})});
    CHECK(B.ok && B.moveGaps.empty() && said(B.moves, "in a region"));
    double lo = 1e300, hi = -1e300;
    for (const auto& p : B.pieces)
        if (p.part == bld::Part::Wall && p.brep) {
            const ON_BoundingBox bb = p.brep->BoundingBox();
            if (bb.m_min.y < -0.3) lo = std::min(lo, bb.m_min.x), hi = std::max(hi, bb.m_max.x);  // out of the facade line: the wave
        }
    CHECK(lo > 9 - 0.1 && hi < 21 + 0.1);
    CHECK(allValid(B, {"wall"}));
    const auto before = southGlassOutside(B0, 8.9, 21.1), after = southGlassOutside(B, 8.9, 21.1);
    size_t kept = 0;
    for (const auto& k : after) kept += before.count(k) ? 1 : 0;
    CHECK(!after.empty() && kept == after.size());
    // bays: a wave in each of the alternate bays
    const bld::Building C = buildWith({moveOf("undulating_wall", {{"on", Json::string("S")}, {"bays", Json::string("alternate")}, {"widths", Json::number(6)}, {"waves", Json::number(1)}})});
    CHECK(C.ok && C.moveGaps.empty() && said(C.moves, "alternate bays"));
    CHECK(allValid(C, {"wall"}));
}

TEST(arch74c2_metres_and_millimetres)
{
    // the same moves in metres and millimetres: the same pieces and faces
    Json r = regionX(0.25, 0.75);
    r.set("y", arr({0.2, 0.9}));
    for (const Json& m : {moveOf("stick_lattice", {{"region", r}}), moveOf("vertical_ribs", {{"on", Json::string("S")}, {"bays", Json::string("alternate")}, {"widths", Json::number(3.75)}}),
                          moveOf("perforated_panels", {{"region", r}}), moveOf("brick_bond", {{"region", r}, {"bond", Json::string("header")}}),
                          moveOf("long_window", {{"region", regionX(0.3, 0.7)}}), moveOf("deep_openings", {{"region", r}}),
                          moveOf("undulating_wall", {{"on", Json::string("S")}, {"span", arr({0.3, 0.7})}}), moveOf("louvres", {{"region", r}})}) {
        const bld::Building A = buildWith({m}, 1), B = buildWith({m}, 1000);
        auto faces = [](const bld::Building& X) {
            long n = 0;
            for (const auto& p : X.pieces) n += p.brep ? p.brep->m_F.Count() : 0;
            return n;
        };
        const bool same = A.ok && B.ok && A.pieces.size() == B.pieces.size() && faces(A) == faces(B) && A.moveGaps.empty() && B.moveGaps.empty();
        CHECK(same);
        if (!same) std::printf("  %s: %zu / %zu pieces, %ld / %ld faces\n", m.str("op").c_str(), A.pieces.size(), B.pieces.size(), faces(A), faces(B));
    }
}

TEST(design74c2_entries_take_a_region)
{
    // the library's checks know region, bays, widths, mark (and span, frame) on the facade ops; resolve passes them on
    const Json* e0 = dm::entry("fine-stick-screen");
    CHECK(e0 != nullptr);
    if (!e0) return;
    Json e = *e0;
    auto step0 = [](Json& x) -> Json& {
        for (auto& [k, v] : x.fields)
            if (k == "steps") return v.items[0];
        return x;
    };
    Json reg = Json::object();
    reg.set("x", arr({0.2, 0.8}));
    reg.set("bays", Json::string("A B B"));
    step0(e).set("region", reg);
    step0(e).set("widths", arr({6, 3}));
    step0(e).set("frame", Json::boolean(true));
    for (const auto& x : dm::validate(e)) std::printf("  region entry: %s\n", x.c_str());
    CHECK(dm::validate(e).empty());
    const dm::Resolved r = dm::resolve(e, 1);
    CHECK(r.ok);
    if (r.ok) {
        const Json& op = r.ops.items[0];
        CHECK(op.get("region") && op.get("region")->get("x") && op.get("region")->get("x")->items.size() == 2 && op.get("region")->str("bays") == "A B B");
        CHECK(op.get("widths") && op.get("widths")->isArray() && op.get("widths")->items.size() == 2);
    }
    // written wrong: said why
    auto reports = [](const std::vector<std::string>& v, const std::string& part) {
        return std::any_of(v.begin(), v.end(), [&](const std::string& l) { return l.find(part) != std::string::npos; });
    };
    Json b1 = e;
    Json bad = Json::object();
    bad.set("x", arr({0.8, 0.2}));
    step0(b1).set("region", bad);
    CHECK(reports(dm::validate(b1), "least first"));
    Json b2 = e;
    Json bz = Json::object();
    bz.set("z", arr({0, 1}));
    step0(b2).set("region", bz);
    CHECK(reports(dm::validate(b2), "region has no z"));
    Json b3 = e;
    step0(b3).set("bays", Json::string("A1"));
    CHECK(reports(dm::validate(b3), "pattern of letters"));
    Json b4 = e;
    step0(b4).set("widths", Json::number(50));
    CHECK(reports(dm::validate(b4), "each bay"));
}

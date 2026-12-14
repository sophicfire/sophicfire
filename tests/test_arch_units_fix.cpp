// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// A style builds the same building in a metre model and a millimetre model (Rules::unit, model units per metre): the
// same solid pieces, the same faces, the same notes. 49E's comparison found Michael Graves' house 52 / 53 pieces and his
// block 81 / 83 in m / mm, and 65E-1 found 65B's brick_bond's faces changing with the unit at 0.4 and 0.3 m courses.
// The causes were ties that rounding decided differently in each unit, not lengths left unscaled:
// - counts floored or rounded from a ratio of lengths that is a whole number (13.2 m / 2.2 m is 5.9999999999999991, but
//   13200 mm / 2200 mm is 6): deep_openings, vertical_ribs, big_holes, perforated_panels, sawtooth_roof, ramp ... and
//   65F's crown fins and arcade columns;
// - an opening clamped to the usable stretch of a wall (ow = hi - lo) then checked against it exactly (deep_openings);
// - courses and panels summed (0.3 added up ten times is not 3) and checked at windows' edges exactly (brick_bond,
//   formwork_grid);
// - a face exactly a band's width off a facade (strip, under every wall move); a recess just 0.4 of the plan deep (65F);
// - the plan's middle lines (the cores stand at steps along them) coming in an order rounding decided.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "core/arch/ArchStyle.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/StyleMoves.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace bld = dn::arch::building;
namespace st = dn::arch::style;
using Json = dn::json::Value;

namespace {

bld::Region rectU(double x0, double y0, double x1, double y1) { return bld::Region{{bld::Pt(x0, y0), bld::Pt(x1, y0), bld::Pt(x1, y1), bld::Pt(x0, y1)}, {}}; }

// 49C's comparison masses (the house and the block of test_arch_styles_49e), a slab and a taller block.
struct Mass {
    const char* name;
    bld::Region plan;
    int storeys;
};
const std::vector<Mass>& massesU()
{
    static const std::vector<Mass> v{{"house", rectU(0, 0, 16, 11), 2}, {"block", rectU(22, 0, 56, 28), 4}, {"slab", rectU(0, 0, 30, 18), 4},
                                     {"tall", rectU(0, 0, 24, 15), 9}};
    return v;
}

// As test_arch_styles_49e builds it: the plan in model units, full detail, no unit plans.
bld::Building buildU(const Json& style, const Mass& ms, double unit)
{
    bld::Rules r;
    r.unit = unit;
    r.function = "residential", r.units = "off", r.detail = "full";
    st::toRules(style, r, [](const std::string&) { return false; });
    bld::Input in;
    in.footprint = ms.plan;
    for (auto& p : in.footprint.outer) p.x *= unit, p.y *= unit;
    in.storeys = ms.storeys;
    return bld::build(in, r, 1e-6 * unit);
}

// Solid pieces (49E's count: a curtain wall's glass is a piece per panel kind) and faces.
size_t solidPieces(const bld::Building& X)
{
    size_t k = 0;
    for (const auto& p : X.pieces) k += p.kind.rfind("curtain-", 0) == 0 ? 0 : 1;
    return k;
}
int facesOf(const bld::Building& B)
{
    int n = 0;
    for (const auto& x : B.pieces) n += x.brep ? x.brep->m_F.Count() : 0;
    return n;
}

// The style in metres and in millimetres: the same pieces, faces, notes and warnings.
bool sameInMm(const Json& style, const Mass& ms, const std::string& what)
{
    const bld::Building A = buildU(style, ms, 1), B = buildU(style, ms, 1000);
    const bool same = A.ok && B.ok && solidPieces(A) == solidPieces(B) && facesOf(A) == facesOf(B) && A.notes.size() == B.notes.size() &&
                      A.warnings.size() == B.warnings.size() && std::fabs(B.height - 1000 * A.height) < 1e-6 * B.height;
    if (!same)
        std::printf("    %s on the %s: %zu / %zu pieces, %d / %d faces, %zu / %zu notes, %zu / %zu warnings in m / mm\n", what.c_str(), ms.name, solidPieces(A),
                    solidPieces(B), facesOf(A), facesOf(B), A.notes.size(), B.notes.size(), A.warnings.size(), B.warnings.size());
    return same;
}

Json styleOf(const std::string& id)
{
    Json s;
    std::string why;
    CHECK(st::resolve(id, s, why));
    return s;
}

Json withMove(const Json& style, const char* move)
{
    Json out;
    std::string why;
    const auto mv = dn::json::parse(move);
    CHECK(mv.has_value());
    CHECK(dn::arch::moves::withMove(style, *mv, out, why));
    return out;
}

// The style with some fields of its layers set ({"massing": {"top": "crown"}}).
Json withLayers(Json style, const char* layers)
{
    const auto j = dn::json::parse(layers);
    CHECK(j.has_value());
    for (const auto& [k, v] : j->fields) {
        Json layer = style.get(k) ? *style.get(k) : Json::object();
        for (const auto& [k2, v2] : v.fields) layer.set(k2, v2);
        style.set(k, layer);
    }
    return style;
}

}  // namespace

// The bug: Michael Graves (65F's crown; composition tripartite, cornice, piers; 65B's deep_openings square, vertical_ribs
// fins, tall_parapet) built 52 / 53 pieces in the house and 81 / 83 in the block: a square window clamped to a 2.4 m
// return wall's usable metre fitted it exactly in millimetres and missed by a rounding in metres.
TEST(arch_units_fix_graves)
{
    const Json graves = styleOf("michael-graves");
    for (const Mass& ms : massesU()) CHECK(sameInMm(graves, ms, "michael-graves"));
    // and with each of its works' overrides (Portland Building: windows 1.8 m apart, pilasters 8 m apart)
    const auto* works = graves.get("about") ? graves.get("about")->get("works") : nullptr;
    CHECK(works != nullptr);
    if (!works) return;
    for (const auto& w : works->items) {
        if (!w.get("overrides")) continue;
        Json s = graves;
        std::string names;
        CHECK(st::applyWork(s, w.str("name"), names));
        for (const Mass& ms : massesU())
            if (ms.storeys <= 4) CHECK(sameInMm(s, ms, "michael-graves, " + w.str("name")));
    }
}

// 65E-1's leftover: brick_bond at 0.4 and 0.3 m courses (a storey's height a whole number of courses: the top course
// and the courses at a window's sill and head were ties) gave faces differing by more than 5 % in m and mm.
TEST(arch_units_fix_brick_bond)
{
    for (const std::string base : {"neutral", "michael-graves"}) {
        const Json style = styleOf(base);
        for (const char* bond : {"stretcher", "header"})
            for (const double course : {0.4, 0.3}) {
                char mv[160];
                std::snprintf(mv, sizeof mv, R"({"op":"brick_bond","bond":"%s","course":%g})", bond, course);
                const Json s = withMove(style, mv);
                for (const Mass& ms : massesU()) CHECK(sameInMm(s, ms, base + " + " + mv));
            }
        // the hit-and-miss screen
        const Json s = withMove(style, R"({"op":"brick_bond","bond":"decorative","cell":0.5})");
        for (const Mass& ms : massesU()) CHECK(sameInMm(s, ms, base + " + brick_bond decorative"));
    }
}

// The moves fixed (and the moves that only showed a difference on another style's walls), on Graves' walls and on the
// neutral style's: deep_openings counted on a facade a whole number of spacings long (15 m less margins over 2.2 m);
// formwork_grid's panels; undulating_wall (strip's band); pilotis (the recessed entrance on the narrowed ground storey);
// cut_corner and fan_plan (the cores along the middle lines); vertical_ribs, big_holes, perforated_panels,
// sawtooth_roof, ramp (their counts).
TEST(arch_units_fix_moves)
{
    const char* moves[] = {R"({"op":"deep_openings","shape":"square","size":1.0,"spacing":2.2,"wall":0.4})",
                           R"({"op":"deep_openings"})",
                           R"({"op":"deep_openings","shape":"wide"})",
                           R"({"op":"formwork_grid"})",
                           R"({"op":"undulating_wall"})",
                           R"({"op":"pilotis"})",
                           R"({"op":"cut_corner"})",
                           R"({"op":"fan_plan"})",
                           R"({"op":"vertical_ribs","spacing":2,"width":0.4})",
                           R"({"op":"vertical_ribs","mode":"buttress"})",
                           R"({"op":"big_holes"})",
                           R"({"op":"perforated_panels"})",
                           R"({"op":"sawtooth_roof"})",
                           R"({"op":"ramp"})",
                           R"({"op":"light_slits"})",
                           R"({"op":"layered_courses"})",
                           R"({"op":"tile_wall"})",
                           R"({"op":"tall_parapet","openings":4})"};
    for (const std::string base : {"neutral", "michael-graves"}) {
        const Json style = styleOf(base);
        for (const char* m : moves) {
            const Json s = withMove(style, m);
            for (const Mass& ms : massesU()) CHECK(sameInMm(s, ms, base + " + " + m));
        }
    }
}

// 65F's building moves on Graves' walls: the crown's fins (a count rounded from the edge over 2 m), the arcade's columns,
// the recessed entrance (just 0.4 of the plan deep), the ground set in, the top stepped back or reaching out.
TEST(arch_units_fix_shape_rules)
{
    const char* layers[] = {R"({"massing":{"top":"crown"}})",
                            R"({"massing":{"top":"crown","top_depth":3}})",
                            R"({"massing":{"top":"setback"}})",
                            R"({"massing":{"top":"overhang"}})",
                            R"({"massing":{"ground":"recess"}})",
                            R"({"massing":{"ground":"arcade"}})",
                            R"({"composition":{"entry":"canopy recess double"}})",
                            R"({"massing":{"section":"atrium"}})",
                            R"({"roof":{"edge":"coping"}})"};
    for (const std::string base : {"neutral", "michael-graves"}) {
        const Json style = styleOf(base);
        for (const char* l : layers) {
            const Json s = withLayers(style, l);
            for (const Mass& ms : massesU()) CHECK(sameInMm(s, ms, base + " + " + l));
        }
        // the narrowed ground storey of pilotis with Graves' entrance recessed into it
        const Json p = withLayers(withMove(style, R"({"op":"pilotis"})"), R"({"composition":{"entry":"recess"}})");
        for (const Mass& ms : massesU()) CHECK(sameInMm(p, ms, base + " + pilotis + entry recess"));
    }
}

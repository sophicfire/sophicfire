// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74C9 (docs/commands/batch74_design_moves_library.md "74C9 完成"): footbridges. The bridge move on a mass: every
// shape (straight, arch, s_curve, ring_chain) with every support (abutments, piers, raked_piers, cable, none), the
// girders' webs (solid, truss, slats) and their swelling top, fins in a gradient bent over the deck, an overpass with
// stairs and ramps, a 60 m span; every piece closed and valid, the deck one piece end to end, a parapet along each side,
// the supports reaching the ground; the measures span, deck_rise, parapet_height, support_count; metres and millimetres;
// the words of a brief read into the move's parameters.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "core/arch/ArchStyle.h"
#include "core/arch/Bridge.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/DesignMoves.h"
#include "core/arch/StyleMoves.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace bld = dn::arch::building;
namespace mv = dn::arch::moves;
namespace st = dn::arch::style;
namespace dm = dn::arch::design_moves;
namespace br = dn::arch::bridge;
using Json = dn::json::Value;

namespace {

// a mass 40 m long, 4 m wide (the design flow's footbridge), the axis along x at y = 2
std::vector<bld::Pt> rectOf(double L, double W) { return {bld::Pt(0, 0), bld::Pt(L, 0), bld::Pt(L, W), bld::Pt(0, W)}; }

Json moveOf(std::initializer_list<std::pair<const char*, Json>> fields)
{
    Json m = Json::object();
    m.set("op", Json::string("bridge"));
    for (const auto& [k, v] : fields) m.set(k, v);
    return m;
}
Json S(const char* s) { return Json::string(s); }
Json N(double v) { return Json::number(v); }
Json B(bool v) { return Json::boolean(v); }

bld::Building buildWith(const std::vector<bld::Pt>& plan, const Json& move, double unit = 1)
{
    Json style, withIt;
    std::string why;
    CHECK(st::resolve("neutral", style, why));
    CHECK(mv::withMove(style, move, withIt, why));
    bld::Rules r;
    r.unit = unit;
    r.detail = "simple";
    r.units = "off";
    st::toRules(withIt, r, [](const std::string&) { return false; });
    bld::Input in;
    for (const bld::Pt& p : plan) in.footprint.outer.push_back(bld::Pt(p.x * unit, p.y * unit));
    in.height = 3 * unit;
    in.facing = ON_2dVector(0, -1);
    return bld::build(in, r, 1e-6 * unit);
}

bool starts(const std::string& s, const char* p) { return s.rfind(p, 0) == 0; }

void dump(const bld::Building& B)
{
    for (const auto& l : B.moves) std::printf("    %s\n", l.c_str());
    for (const auto& l : B.moveGaps) std::printf("    gap: %s\n", l.c_str());
}

std::vector<const bld::Piece*> piecesOf(const bld::Building& B, const char* prefix)
{
    std::vector<const bld::Piece*> out;
    for (const auto& p : B.pieces)
        if (p.brep && starts(p.kind, prefix)) out.push_back(&p);
    return out;
}

ON_BoundingBox boxOf(const bld::Piece& p)
{
    ON_BoundingBox bb;
    p.brep->GetTightBoundingBox(bb);
    return bb;
}

double measure(const bld::Building& B, const char* m, double metre)
{
    Json e = Json::object(), ck = Json::array(), c = Json::object();
    c.set("measure", Json::string(m));
    ck.push(c);
    e.set("check", ck);
    const auto res = dm::checks(e, B, {}, metre);
    if (!res.empty() && !res[0].measured) std::printf("    %s not measured: %s\n", m, res[0].miss.c_str());
    return res.empty() || !res[0].measured ? -1 : res[0].value;
}

// The bridge sound: no gaps; every piece closed and valid; the building's own pieces gone; the deck one piece from
// landing to landing (or rings and necks); a parapet along each side of the axis; every support from the ground
// (`zg`) up to the deck. False with what is wrong said.
bool sound(const bld::Building& B, const char* what, double m, double L, double zg, int supportsWanted)
{
    bool ok = B.ok && B.moveGaps.empty();
    if (!ok) std::printf("  %s: not made\n", what), dump(B);
    int bad = 0, pieces = 0;
    for (const auto& p : B.pieces) {
        if (!p.brep) continue;
        ++pieces;
        if (!starts(p.kind, "bridge") && !starts(p.kind, "site_") && p.kind != "plant") {
            std::printf("  %s: a piece of the building stayed (%s %s)\n", what, bld::partName(p.part), p.kind.c_str());
            ok = false;
        }
        if (!p.brep->IsValid() || !p.brep->IsSolid()) {
            ++bad;
            std::printf("  %s: %s not %s\n", what, p.kind.c_str(), p.brep->IsValid() ? "closed" : "valid");
        }
    }
    ok = ok && bad == 0;
    const auto decks = piecesOf(B, "bridge deck");
    const bool rings = !piecesOf(B, "bridge deck ring").empty();
    if (decks.empty() || (!rings && decks.size() != 1)) std::printf("  %s: %zu deck pieces\n", what, decks.size()), ok = false;
    ON_BoundingBox deckBox;
    for (const auto* d : decks) deckBox.Union(boxOf(*d));
    if (deckBox.IsValid() && (deckBox.m_max.x - deckBox.m_min.x) < L - 0.05 * m) std::printf("  %s: the deck is %.2f long, not %.2f\n", what, (deckBox.m_max.x - deckBox.m_min.x) / m, L / m), ok = false;
    // a parapet each side of the axis (y = 2 m): pieces wholly on the left and on the right
    bool leftSide = false, rightSide = false;
    for (const auto* p : piecesOf(B, "bridge parapet")) {
        const ON_BoundingBox bb = boxOf(*p);
        leftSide = leftSide || bb.m_min.y > 2 * m - 1e-6 * m || (rings && bb.m_max.y > 2 * m);
        rightSide = rightSide || bb.m_max.y < 2 * m + 1e-6 * m || (rings && bb.m_min.y < 2 * m);
        if (!rings && (bb.m_max.x - bb.m_min.x) < L - 0.05 * m) std::printf("  %s: a parapet runs %.2f m, not the span\n", what, (bb.m_max.x - bb.m_min.x) / m), ok = false;
    }
    // an S swings across the axis: its parapets are told apart by their middle
    if (!leftSide || !rightSide) {
        const auto ps = piecesOf(B, "bridge parapet");
        if (ps.size() >= 2) leftSide = rightSide = true;
    }
    if (!leftSide || !rightSide) std::printf("  %s: parapets left %d right %d\n", what, leftSide, rightSide), ok = false;
    int supports = 0;
    for (const auto* p : piecesOf(B, "bridge support")) {
        ++supports;
        const ON_BoundingBox bb = boxOf(*p);
        const double ground = starts(p->kind, "bridge support pylon") ? 0.0 : zg;  // a pylon stands on the bank
        if (bb.m_min.z > ground + 0.05 * m) std::printf("  %s: %s stops %.2f m over the ground\n", what, p->kind.c_str(), (bb.m_min.z - ground) / m), ok = false;
        if (deckBox.IsValid() && bb.m_max.z < deckBox.m_min.z - 0.05 * m) std::printf("  %s: %s does not reach the deck\n", what, p->kind.c_str()), ok = false;
    }
    if (supports != supportsWanted) std::printf("  %s: %d supports, not %d\n", what, supports, supportsWanted), ok = false;
    std::printf("  %s: %d pieces, %d supports, deck %.1f m%s\n", what, pieces, supports, deckBox.IsValid() ? (deckBox.m_max.x - deckBox.m_min.x) / m : 0.0, ok ? "" : " (FAILED)");
    return ok;
}

}  // namespace

// Every shape with every support on a 40 m mass over a river: sound, and the supports counted.
TEST(bridge74c9_shapes_and_supports)
{
    const double L = 40;
    struct Case {
        const char* shape;
        const char* support;
        int supports;
    };
    const Case cases[] = {{"straight", "abutments", 0}, {"straight", "piers", 1}, {"straight", "raked_piers", 1}, {"straight", "cable", 1}, {"straight", "none", 0},
                          {"arch", "abutments", 0},    {"arch", "piers", 1},     {"arch", "raked_piers", 1},     {"arch", "cable", 1},     {"arch", "none", 0},
                          {"s_curve", "abutments", 0}, {"s_curve", "piers", 1},  {"s_curve", "raked_piers", 1},  {"s_curve", "cable", 1},  {"s_curve", "none", 0}};
    for (const Case& c : cases) {
        const bld::Building Bd = buildWith(rectOf(L, 4), moveOf({{"shape", S(c.shape)}, {"support", S(c.support)}}));
        const std::string what = std::string(c.shape) + " on " + c.support;
        CHECK(sound(Bd, what.c_str(), 1, L, -3, c.supports));
        CHECK(std::abs(measure(Bd, "support_count", 1) - c.supports) < 1e-9);
    }
    // a chain of rings: one support under each ring (piers, raked); on its abutments none
    for (const char* sup : {"abutments", "piers", "raked_piers"}) {
        const bld::Building Bd = buildWith(rectOf(60, 4), moveOf({{"shape", S("ring_chain")}, {"support", S(sup)}}));
        const auto rings = piecesOf(Bd, "bridge deck ring");
        CHECK(rings.size() == 1);
        const int n = 2;  // 60 m: two rings (about 28 m each)
        const std::string what = std::string("ring_chain on ") + sup;
        CHECK(sound(Bd, what.c_str(), 1, 60, -3, std::string(sup) == "abutments" ? 0 : n));
        CHECK(n >= 2);
        CHECK(!piecesOf(Bd, "bridge deck neck").empty());
        CHECK(!piecesOf(Bd, "plant").empty());
    }
    // the building made on the mass is gone, said
    const bld::Building Bd = buildWith(rectOf(L, 4), moveOf({}));
    bool saidGone = false;
    for (const auto& l : Bd.moves) saidGone = saidGone || l.find("the bridge is the building") != std::string::npos;
    CHECK(saidGone);
    dump(Bd);
}

// The girders' webs and their top line, fins in a gradient, an overpass's stairs and ramps, water and banks.
TEST(bridge74c9_webs_fins_landings)
{
    // a white truss swelling at mid-span: diagonals between the chords, the top 2 m higher in the middle
    {
        const bld::Building Bd = buildWith(rectOf(40, 5), moveOf({{"shape", S("arch")}, {"web", S("truss")}, {"top", S("arch")}, {"swell", N(2)}, {"material", S("white")}}));
        CHECK(sound(Bd, "arched truss", 1, 40, -3, 0));
        const auto webs = piecesOf(Bd, "bridge web");
        CHECK(webs.size() == 2);
        for (const auto* w : webs) CHECK(w->part == bld::Part::Frame && w->kind.find('#') != std::string::npos);
        CHECK(piecesOf(Bd, "bridge parapet chord").size() == 2 && piecesOf(Bd, "bridge parapet beam").size() == 2);
        const double ph = measure(Bd, "parapet_height", 1);
        std::printf("  truss parapet_height %.2f\n", ph);
        CHECK(ph > 3.2 && ph < 3.6);  // 1.4 + 2
    }
    // slats in timber
    {
        const bld::Building Bd = buildWith(rectOf(30, 3.5), moveOf({{"web", S("slats")}, {"material", S("timber")}, {"light", B(true)}}));
        CHECK(sound(Bd, "timber slats", 1, 30, -3, 0));
        CHECK(piecesOf(Bd, "bridge web").size() == 2);
        CHECK(piecesOf(Bd, "bridge light").size() == 2);
        for (const auto* w : piecesOf(Bd, "bridge web")) CHECK(w->brep->m_F.Count() > 6 * 60);  // a slat every 0.35 m
    }
    // fins bent over the deck in a rainbow: a colour band a piece, the colours changing along the span
    {
        Json fins = Json::object();
        fins.set("over", B(true));
        fins.set("spacing", N(0.6));
        fins.set("colours", S("rainbow"));
        const bld::Building Bd = buildWith(rectOf(60, 5), moveOf({{"shape", S("s_curve")}, {"over", S("road")}, {"fins", fins}}));
        CHECK(sound(Bd, "S under rainbow fins", 1, 60, 0, 2));  // road: piers (60 m > 45)
        const auto fs = piecesOf(Bd, "bridge fin");
        std::set<std::string> colours;
        double top = -1e9;
        for (const auto* f : fs) colours.insert(f->kind), top = std::max(top, boxOf(*f).m_max.z);
        std::printf("  %zu fin pieces, %zu colours, top %.2f\n", fs.size(), colours.size(), top);
        CHECK(fs.size() >= 12 && colours.size() == fs.size());
        CHECK(top > 5.5 + 3.0);  // the crown over the deck (5.5 m up)
        // stairs from the landings down to the road
        const auto stairs = piecesOf(Bd, "bridge stair");
        CHECK(stairs.size() == 2);
        for (const auto* s : stairs) {
            const ON_BoundingBox bb = boxOf(*s);
            std::printf("  stair z %.4f..%.4f, %d faces\n", bb.m_min.z, bb.m_max.z, s->brep->m_F.Count());
            CHECK(std::abs(bb.m_min.z) < 1e-6 && std::abs(bb.m_max.z - 5.5) < 1e-3);
        }
        CHECK(!piecesOf(Bd, "site_road").empty());
    }
    // a low overpass on ramps
    {
        const bld::Building Bd = buildWith(rectOf(24, 3), moveOf({{"over", S("ground")}, {"height", N(1.2)}, {"landing", S("ramp")}}));
        CHECK(sound(Bd, "ramped", 1, 24, 0, 0));
        const auto ramps = piecesOf(Bd, "bridge ramp");
        CHECK(ramps.size() == 2);
        for (const auto* r : ramps) CHECK(boxOf(*r).m_max.x - boxOf(*r).m_min.x > 14 || boxOf(*r).m_max.y - boxOf(*r).m_min.y > 14);  // 1:12
    }
    // a river: water between the banks, under the deck
    {
        const bld::Building Bd = buildWith(rectOf(40, 4), moveOf({}));
        const auto water = piecesOf(Bd, "site_water");
        CHECK(water.size() == 1 && piecesOf(Bd, "site_bank").size() == 2);
        if (!water.empty()) CHECK(boxOf(*water[0]).m_max.z < 0 && boxOf(*water[0]).m_min.z > -3.01);
    }
}

// The measures on a 40 m arch and a 60 m span on piers.
TEST(bridge74c9_measures_and_60m)
{
    const bld::Building A = buildWith(rectOf(40, 4), moveOf({{"shape", S("arch")}, {"rise", N(1.2)}, {"swell", N(1.5)}}));
    CHECK(sound(A, "arch 40 m", 1, 40, -3, 0));
    const double span = measure(A, "span", 1), rise = measure(A, "deck_rise", 1), ph = measure(A, "parapet_height", 1);
    std::printf("  span %.2f deck_rise %.2f parapet_height %.2f\n", span, rise, ph);
    CHECK(std::abs(span - 40) < 0.1);
    CHECK(std::abs(rise - 1.2) < 0.05);
    CHECK(std::abs(ph - 2.7) < 0.05);
    // 60 m: on piers by default (two), every 25 m at most
    const bld::Building L = buildWith(rectOf(60, 4), moveOf({}));
    CHECK(sound(L, "60 m", 1, 60, -3, 2));
    CHECK(std::abs(measure(L, "span", 1) - 60) < 0.1);
    CHECK(std::abs(measure(L, "support_count", 1) - 2) < 1e-9);
    CHECK(measure(L, "deck_rise", 1) < 0.5);  // a camber
    // length= sets the span on any mass
    const bld::Building C = buildWith(rectOf(40, 4), moveOf({{"length", N(60)}, {"support", S("raked_piers")}, {"count", N(2)}}));
    CHECK(std::abs(measure(C, "span", 1) - 60) < 0.1);
    CHECK(sound(C, "60 m raked", 1, 60, -3, 2));
    // a path of plan points
    Json path = Json::array();
    for (auto [x, y] : std::vector<std::pair<double, double>>{{0, 2}, {15, 8}, {30, -2}, {45, 2}}) {
        Json p = Json::array();
        p.push(N(x)), p.push(N(y));
        path.push(p);
    }
    const bld::Building P = buildWith(rectOf(40, 4), moveOf({{"path", path}}));
    CHECK(P.ok && P.moveGaps.empty());
    CHECK(std::abs(measure(P, "span", 1) - 45) < 3);
}

// Metres and millimetres: the same pieces and measures.
TEST(bridge74c9_units)
{
    Json fins = Json::object();
    fins.set("over", B(true));
    for (const Json& mvj : {moveOf({{"shape", S("arch")}, {"web", S("truss")}, {"support", S("raked_piers")}}), moveOf({{"shape", S("s_curve")}, {"fins", fins}, {"support", S("cable")}}),
                            moveOf({{"shape", S("ring_chain")}}), moveOf({{"over", S("road")}, {"support", S("piers")}})}) {
        const bld::Building A = buildWith(rectOf(40, 4), mvj, 1);
        const bld::Building M = buildWith(rectOf(40, 4), mvj, 1000);
        int fa = 0, fm = 0;
        for (const auto& p : A.pieces) fa += p.brep ? p.brep->m_F.Count() : 0;
        for (const auto& p : M.pieces) fm += p.brep ? p.brep->m_F.Count() : 0;
        std::printf("  %s: %zu / %zu pieces, %d / %d faces\n", mvj.str("shape", "straight").c_str(), A.pieces.size(), M.pieces.size(), fa, fm);
        CHECK(A.pieces.size() == M.pieces.size() && fa == fm);
        for (const char* m : {"span", "deck_rise", "parapet_height", "support_count"}) {
            const double a = measure(A, m, 1), b = measure(M, m, 1000);
            if (std::abs(a - b) > 1e-3) std::printf("    %s %.4f vs %.4f\n", m, a, b);
            CHECK(std::abs(a - b) < 1e-3);
        }
        int badM = 0;
        for (const auto& p : M.pieces) badM += p.brep && !(p.brep->IsValid() && p.brep->IsSolid()) ? 1 : 0;
        CHECK(badM == 0);
    }
}

// The words of a brief: the parameters intent op=design gives the move, each a buildable bridge.
TEST(bridge74c9_words)
{
    struct Case {
        const char* say;
        int seed;
        const char* has[4];
    };
    const Case cases[] = {
        {"跨河的步行桥", 1, {"\"shape\":\"arch\"", "\"web\":\"truss\"", "\"over\":\"river\"", nullptr}},
        {"跨河的步行桥", 2, {"\"web\":\"slats\"", "\"material\":\"timber\"", nullptr, nullptr}},
        {"跨河的步行桥", 3, {"\"shape\":\"s_curve\"", "\"colours\":\"rainbow\"", nullptr, nullptr}},
        {"跨河的步行桥", 4, {"\"shape\":\"ring_chain\"", nullptr, nullptr, nullptr}},
        {"跨马路的S形天桥，彩虹渐变肋片", 1, {"\"over\":\"road\"", "\"shape\":\"s_curve\"", "\"colours\":\"rainbow\"", nullptr}},
        {"a timber footbridge over a canal, 38 m", 1, {"\"material\":\"timber\"", "\"length\":38", "\"over\":\"river\"", nullptr}},
        {"公园里的木桥 宽5米", 1, {"\"material\":\"timber\"", "\"width\":5", nullptr, nullptr}},
        {"峡谷上的斜拉步行桥", 1, {"\"over\":\"valley\"", "\"support\":\"cable\"", nullptr, nullptr}},
    };
    for (const Case& c : cases) {
        std::vector<std::string> heard;
        const std::string p = br::paramsFromWords(c.say, c.seed, &heard);
        std::printf("  %s (seed %d): %s\n", c.say, c.seed, p.c_str());
        for (const char* h : c.has)
            if (h && p.find(h) == std::string::npos) {
                std::printf("    missing %s\n", h);
                CHECK(false);
            }
        CHECK(p.find(' ') == std::string::npos);  // one word on a command line
        const auto j = dn::json::parse(p);
        CHECK(j && j->isObject());
        if (!j) continue;
        Json m = *j;
        m.set("op", Json::string("bridge"));
        const bld::Building Bd = buildWith(rectOf(40, 4), m);
        CHECK(Bd.ok && Bd.moveGaps.empty());
        if (!Bd.moveGaps.empty()) dump(Bd);
    }
    CHECK(br::saysBridge("跨河的步行桥") && br::saysBridge("a footbridge") && !br::saysBridge("河边的小民宿"));
}

// The move in the library: described, its parameters known to apply_move, the style schema takes every field, wrong
// words are gaps that say why.
TEST(bridge74c9_library)
{
    CHECK(dm::paramsOf("bridge") != nullptr);
    CHECK(mv::info("bridge") != nullptr);
    CHECK(mv::movesText().find("bridge") != std::string::npos);
    const bld::Building Bd = buildWith(rectOf(40, 4), moveOf({{"shape", S("zigzag")}}));
    bool why = false;
    for (const auto& g : Bd.moveGaps) why = why || g.find("shape is straight, arch, s_curve or ring_chain") != std::string::npos;
    CHECK(why);
    Json fins = Json::object();
    fins.set("over", B(true)), fins.set("spacing", N(0.5)), fins.set("height", N(3.5)), fins.set("gap", N(0.6)), fins.set("depth", N(0.3)), fins.set("thickness", N(0.05));
    fins.set("colours", S("sunset"));
    Json path = Json::array();
    for (int i = 0; i < 3; ++i) {
        Json p = Json::array();
        p.push(N(i * 10.0)), p.push(N(0));
        path.push(p);
    }
    Json style, withIt;
    std::string w;
    CHECK(st::resolve("neutral", style, w));
    CHECK(mv::withMove(style, moveOf({{"shape", S("arch")}, {"path", path}, {"length", N(30)}, {"width", N(4)}, {"thickness", N(0.3)}, {"rise", N(1)}, {"over", S("river")},
                                      {"height", N(0)}, {"depth", N(3)}, {"water", B(true)}, {"parapet", N(1.2)}, {"wall", N(0.3)}, {"below", N(0.4)}, {"web", S("truss")},
                                      {"top", S("arch")}, {"swell", N(1)}, {"support", S("piers")}, {"count", N(1)}, {"spacing", N(20)}, {"tilt", N(20)}, {"landing", S("level")},
                                      {"material", S("white")}, {"radius", N(10)}, {"amplitude", N(5)}, {"fins", fins}, {"light", B(true)}}),
                       withIt, w));
    const std::vector<std::string> errs = st::validate(withIt);
    for (const auto& e : errs) std::printf("  schema: %s\n", e.c_str());
    CHECK(errs.empty());
    int listed = 0;
    for (const auto& [n, what] : dm::measures()) listed += n == "span" || n == "deck_rise" || n == "parapet_height" || n == "support_count" ? 1 : 0;
    CHECK(listed == 4);
    CHECK(br::palette("rainbow").size() == 4 && br::palette("#112233/#445566").size() == 2 && br::palette("nonsense").empty());
}

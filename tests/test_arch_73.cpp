// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 73 (docs/commands/batch73_case_moves.md): moves and fixes from the case notes. 73A: awnings hung home by home
// (colours from the move, a named palette or one chosen by the building; drawn down by tiers with their shares; a
// bay's panels mostly alike; the fabric leaning out), floor_ledges stopped at the facades' ends with a rail, the schema.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <string>

#include "core/arch/ArchStyle.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/StyleMoves.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace bld = dn::arch::building;
namespace mv = dn::arch::moves;
namespace st = dn::arch::style;
using Json = dn::json::Value;

namespace {

// A slab block (metres): 16.4 x 28, 15 storeys of 2.8 m over a 4.1 m ground storey.
bld::Input towerInput(double x0 = 0, double y0 = 0, double w = 16.4, double d = 28, double h = 43.3)
{
    bld::Input in;
    in.footprint.outer = {bld::Pt(x0, y0), bld::Pt(x0 + w, y0), bld::Pt(x0 + w, y0 + d), bld::Pt(x0, y0 + d)};
    in.height = h;
    return in;
}

Json parse(const std::string& text)
{
    const auto v = dn::json::parse(text);
    return v ? *v : Json::object();
}

// A style from JSON over "neutral", its rules (metres, simple detail, no flats).
bool rulesOf(const std::string& styleText, bld::Rules& r, std::string& why, Json* out = nullptr)
{
    Json style = parse(styleText);
    const auto errs = st::validate(style);
    if (!errs.empty()) {
        why = errs.front();
        return false;
    }
    Json base;
    if (!st::resolve("neutral", base, why)) return false;
    for (const auto& [k, v] : style.fields) base.set(k, v);
    if (out) *out = base;
    r = bld::Rules{};
    r.unit = 1;
    r.detail = "simple";
    r.units = "off";
    st::toRules(base, r, [](const std::string&) { return false; });
    return true;
}

const char* kTorriLike = R"({
  "proportion": {"bay": 7.0, "ground_height": 4.1, "typical_height": 2.8, "top_height": 2.8, "slab": 0.25, "wall": 0.3},
  "typology": {"storeys": 15},
  "composition": {"window": "W=french E=french N=none S=none", "window_ratio": 0.45},
  "materials": {"palettes": [{"name": "blue", "colours": ["#1f4e8c", "#2f6db5", "#5fa8d8"]},
                             {"name": "red", "colours": ["#8e1b1b", "#c0392b", "#e74c3c"]}]},
  "moves": {"ops": [
    {"op": "floor_ledges", "on": "W E", "levels": "upper", "depth": 1.4, "thickness": 0.2, "ends": "flush", "rail": "solid", "rail_height": 1.0},
    {"op": "awnings", "on": "W E", "levels": "upper", "seed": 3}
  ]}
})";

std::map<std::string, int> awningKinds(const bld::Building& B)
{
    std::map<std::string, int> out;
    for (const auto& p : B.pieces)
        if (p.part == bld::Part::Canopy && p.kind.rfind("awning#", 0) == 0) ++out[p.kind];
    return out;
}

// Every piece a valid brep (a bake drops an invalid one silently).
bool allValid(const bld::Building& B)
{
    bool ok = true;
    for (const auto& p : B.pieces)
        if (p.brep && !p.brep->IsValid()) {
            std::printf("  invalid: %s %s storey %d\n", bld::partName(p.part), p.kind.c_str(), p.storey);
            ok = false;
        }
    return ok;
}

bool said(const std::vector<std::string>& lines, const std::string& part)
{
    return std::any_of(lines.begin(), lines.end(), [&](const std::string& l) { return l.find(part) != std::string::npos; });
}

}  // namespace

TEST(arch73a_awnings_in_the_library_and_schema)
{
    const mv::Info* i = mv::info("awnings");
    CHECK(i != nullptr);
    if (!i) return;
    CHECK(i->group == "skin" && i->stage == "building");
    CHECK(!i->effect.empty() && !i->situation.empty() && !i->problem.empty());
    CHECK(i->effect.find("遮阳篷") != std::string::npos && i->effect.find("awnings") != std::string::npos);
    const std::string text = mv::movesText();
    CHECK(text.find("awnings (") != std::string::npos && text.find("Effect: colourful awnings") != std::string::npos);
    // a style with palettes and the two moves reads
    Json style = parse(kTorriLike);
    CHECK(st::validate(style).empty());
    // a wrong palette colour is named
    Json bad = parse(R"({"materials": {"palettes": [{"name": "x", "colours": ["red"]}]}})");
    CHECK(!st::validate(bad).empty());
}

TEST(arch73a_awnings_on_a_slab_block)
{
    bld::Rules r;
    std::string why;
    CHECK(rulesOf(kTorriLike, r, why));
    if (!why.empty()) std::printf("  %s\n", why.c_str());
    const bld::Building B = bld::build(towerInput(), r, 0.001);
    CHECK(B.ok);
    if (!B.ok) return;
    for (const auto& l : B.moves) std::printf("    %s\n", l.c_str());
    CHECK(B.moveGaps.empty());
    CHECK(said(B.moves, "awnings: done") || said(B.moves, "awnings ("));
    CHECK(allValid(B));
    // colours from one of the two palettes, several of them
    const auto kinds = awningKinds(B);
    CHECK(kinds.size() >= 2);
    const std::set<std::string> blue{"awning#1f4e8c", "awning#2f6db5", "awning#5fa8d8"}, red{"awning#8e1b1b", "awning#c0392b", "awning#e74c3c"};
    bool allBlue = true, allRed = true;
    for (const auto& [k, n] : kinds) allBlue = allBlue && blue.count(k), allRed = allRed && red.count(k);
    CHECK(allBlue != allRed);
    // the boxes, and the fabric leaning out past the ledge's edge (1.4 m) at its foot
    int boxes = 0;
    double outMost = 0;
    for (const auto& p : B.pieces) {
        if (p.part == bld::Part::Frame && p.kind == "awning-box") ++boxes;
        if (p.part == bld::Part::Canopy && p.kind.rfind("awning#", 0) == 0 && p.brep) {
            const ON_BoundingBox bb = p.brep->BoundingBox();
            outMost = std::max({outMost, -bb.m_min.x, bb.m_max.x - 16.4});
        }
    }
    CHECK(boxes >= 14);
    CHECK(outMost > 1.4 && outMost < 2.0);
    // the tiers' shares are said, near what was asked (30 / 50 / 20 %)
    std::string line;
    for (const auto& l : B.moves)
        if (l.find("awnings") != std::string::npos) line = l;
    int up = -1, mid = -1, down = -1;
    if (const size_t a = line.find("up "); a != std::string::npos) up = std::atoi(line.c_str() + a + 3);
    if (const size_t a = line.find("mid "); a != std::string::npos) mid = std::atoi(line.c_str() + a + 4);
    if (const size_t a = line.find("down "); a != std::string::npos) down = std::atoi(line.c_str() + a + 5);
    CHECK(up >= 18 && up <= 42);
    CHECK(mid >= 38 && mid <= 62);
    CHECK(down >= 10 && down <= 30);
    // the ledges stop at the facades' ends (flush): nothing of them past y 0 .. 28
    for (const auto& p : B.pieces)
        if (p.part == bld::Part::Slab && p.kind == "ledge" && p.brep) {
            const ON_BoundingBox bb = p.brep->BoundingBox();
            CHECK(bb.m_min.y > -1e-6 && bb.m_max.y < 28 + 1e-6);
        }
    // a solid rail on each storey's ledges
    int rails = 0;
    for (const auto& p : B.pieces)
        if (p.part == bld::Part::Balcony && p.kind == "rail") ++rails;
    CHECK(rails == 14);
}

TEST(arch73a_palette_by_building_and_by_name)
{
    bld::Rules r;
    std::string why;
    CHECK(rulesOf(kTorriLike, r, why));
    // several buildings of the same style take both palettes between them
    std::set<std::string> firsts;
    for (int k = 0; k < 8; ++k) {
        const bld::Building B = bld::build(towerInput(k * 40.0, 0), r, 0.001);
        CHECK(B.ok);
        const auto kinds = awningKinds(B);
        if (!kinds.empty()) firsts.insert(kinds.begin()->first.substr(0, 8));
    }
    CHECK(firsts.size() >= 2);
    // named: always red
    std::string named = kTorriLike;
    const std::string from = "\"seed\": 3}";
    named.replace(named.find(from), from.size(), "\"seed\": 3, \"palette\": \"red\"}");
    CHECK(rulesOf(named, r, why));
    for (int k = 0; k < 3; ++k) {
        const bld::Building B = bld::build(towerInput(k * 40.0, 0), r, 0.001);
        for (const auto& [kind, n] : awningKinds(B)) CHECK(kind == "awning#8e1b1b" || kind == "awning#c0392b" || kind == "awning#e74c3c");
    }
}

TEST(arch73a_awnings_parameters)
{
    std::string why;
    bld::Rules r;
    // every panel its own colour, three a bay, all alike within a bay, a bad drop said
    CHECK(rulesOf(R"({"proportion": {"bay": 6}, "moves": {"ops": [{"op": "awnings", "on": "S N", "levels": "all", "by": "random", "panels": 3, "pair_sync": 1,
                     "colours": "#111111/#222222/#333333/#444444", "drop": "half=0.5:1"}]}})",
                  r, why));
    bld::Building B = bld::build(towerInput(0, 0, 30, 18, 12), r, 0.001);
    CHECK(B.ok && B.moveGaps.empty());
    CHECK(said(B.moves, "3 a bay") && said(B.moves, "by random") && said(B.moves, "0 homes with panels drawn unlike"));
    CHECK(awningKinds(B).size() == 4);
    CHECK(rulesOf(R"({"moves": {"ops": [{"op": "awnings", "drop": "up=2:1"}]}})", r, why));
    B = bld::build(towerInput(0, 0, 30, 18, 12), r, 0.001);
    CHECK(B.ok && !B.moveGaps.empty() && said(B.moveGaps, "drop"));
}

// ---- 73B

namespace {

double glassArea(const bld::Building& B, int storey)
{
    double a = 0;
    for (const auto& p : B.pieces)
        if (p.part == bld::Part::Glass && p.storey == storey && p.brep) {
            const ON_BoundingBox bb = p.brep->BoundingBox();
            a += std::max(bb.m_max.x - bb.m_min.x, bb.m_max.y - bb.m_min.y) * (bb.m_max.z - bb.m_min.z);
        }
    return a;
}

double glassFaceArea(const bld::Building& B, int storey)
{
    // the glass panes' area seen from outside: each closed pane's largest face
    double a = 0;
    for (const auto& p : B.pieces)
        if (p.part == bld::Part::Glass && p.storey == storey && p.brep)
            for (int f = 0; f < p.brep->m_F.Count(); ++f) {
                double area = 0;
                if (const ON_BrepFace* bf = p.brep->Face(f); bf && bf->GetSurfaceSize(nullptr, nullptr)) {
                    ON_BoundingBox bb = bf->BoundingBox();
                    const double dx = bb.m_max.x - bb.m_min.x, dy = bb.m_max.y - bb.m_min.y, dz = bb.m_max.z - bb.m_min.z;
                    if (dz > 0.3 && (dx < 0.05 || dy < 0.05)) area = std::max(dx, dy) * dz;
                }
                a += area / 2;  // both faces of each pane
            }
    return a;
}

}  // namespace

TEST(arch73b_french_follows_the_window_ratio)
{
    std::string why;
    bld::Rules r45, r85;
    const std::string base = R"({"proportion": {"bay": 7.0, "ground_height": 4.1, "typical_height": 2.8, "top_height": 2.8},
      "composition": {"window": "W=french E=french N=none S=none", "window_ratio": RATIO}})";
    std::string a = base, b = base;
    a.replace(a.find("RATIO"), 5, "0.45"), b.replace(b.find("RATIO"), 5, "0.85");
    CHECK(rulesOf(a, r45, why) && rulesOf(b, r85, why));
    const bld::Building A = bld::build(towerInput(), r45, 0.001), B = bld::build(towerInput(), r85, 0.001);
    CHECK(A.ok && B.ok);
    const double ga = glassFaceArea(A, 5), gb = glassFaceArea(B, 5);
    std::printf("  french glass on storey 6: ratio 0.45 %.1f m2, 0.85 %.1f m2\n", ga, gb);
    CHECK(gb > ga * 1.4);
    (void)glassArea;
}

TEST(arch73b_walls_by_side)
{
    std::string why;
    bld::Rules r;
    CHECK(rulesOf(R"({"materials": {"wall": {"name": "grey", "colour": "#9a9a96"},
      "wall_by_side": {"W": {"name": "white", "colour": "#ffffff"}, "E": {"name": "white", "colour": "#ffffff"}}}})", r, why));
    CHECK((r.wallSides == std::set<std::string>{"E", "W"}));
    const bld::Building B = bld::build(towerInput(0, 0, 16.4, 28, 12), r, 0.001);
    CHECK(B.ok);
    std::map<std::string, int> kinds;
    for (const auto& p : B.pieces)
        if (p.part == bld::Part::Wall) {
            ++kinds[p.kind];
            CHECK(p.faces.size() == size_t(p.brep ? p.brep->m_F.Count() : 0));
            if (p.kind == "wall-W" && p.brep) CHECK(p.brep->BoundingBox().m_max.x < 1.0);
            if (p.kind == "wall-E" && p.brep) CHECK(p.brep->BoundingBox().m_min.x > 15.4);
        }
    CHECK(kinds["wall-W"] >= 3 && kinds["wall-E"] >= 3 && kinds["wall"] >= 3);
    // the colour lookup
    Json style = parse(R"({"materials": {"wall_by_side": {"W": {"name": "white", "colour": "#ffffff"}}}})");
    unsigned char rgb[3] = {0, 0, 0};
    std::string name;
    CHECK(st::sideMaterial(style, "W", rgb, nullptr, &name) && rgb[0] == 255 && name == "white");
    CHECK(!st::sideMaterial(style, "N", rgb));
}

// ---- 73C

namespace {
const char* kPousoLike = R"({
  "proportion": {"bay": 3.4, "ground_height": 2.2, "typical_height": 2.2, "top_height": 2.2, "wall": 0.1},
  "elements": {"column": 0.2, "balcony_rail": "lattice"},
  "roof": {"type": "gable", "pitch": 14, "overhang": 1.0, "fascia": 0.15, "cover": "W=2.4 E=2.4", "ridge_offset": 1.0},
  "site": {"grounding": "pilotis", "post_height": 1.4, "deck": "W=2.2 E=2.2 S=0.9 N=0.9"}
})";
}

TEST(arch73c_posts_cover_ridge_rails)
{
    std::string why;
    bld::Rules r;
    CHECK(rulesOf(kPousoLike, r, why));
    if (!why.empty()) std::printf("  %s\n", why.c_str());
    bld::Input in = towerInput(0, 0, 11.4, 10.6, 3.6);
    const bld::Building B = bld::build(in, r, 0.001);
    CHECK(B.ok);
    if (!B.ok) {
        std::printf("  %s\n", B.why.c_str());
        return;
    }
    for (const auto& w : B.warnings) std::printf("  warning: %s\n", w.c_str());
    for (const auto& w : B.notes) std::printf("  note: %s\n", w.c_str());
    CHECK(allValid(B));
    // one storey on the posts, its floor at 1.4 m
    CHECK(B.storeys.size() == 1);
    if (!B.storeys.empty()) CHECK(std::fabs(B.storeys[0].z - 1.4) < 1e-6);
    std::map<std::string, int> kinds;
    ON_BoundingBox roof, deck;
    for (const auto& p : B.pieces) {
        ++kinds[bld::partName(p.part) + std::string(":") + p.kind];
        if (p.part == bld::Part::Roof && p.kind == "roof" && p.brep) roof = p.brep->BoundingBox();
        if (p.part == bld::Part::Slab && p.kind == "deck" && p.brep) deck = p.brep->BoundingBox();
    }
    for (const auto& [k, n] : kinds) std::printf("  %s x%d\n", k.c_str(), n);
    CHECK(kinds["wall:column"] >= 1 && kinds["balcony:rail"] >= 1 && kinds["slab:steps"] >= 1 && kinds["slab:deck"] >= 1);
    CHECK(deck.IsValid() && std::fabs(deck.m_min.x + 2.2) < 1e-3 && std::fabs(deck.m_max.y - 11.5) < 1e-3);
    // the roof: west and east 2.4 m past the walls, north and south 1.0
    CHECK(roof.IsValid());
    std::printf("  roof box x %.2f..%.2f y %.2f..%.2f z %.2f..%.2f\n", roof.m_min.x, roof.m_max.x, roof.m_min.y, roof.m_max.y, roof.m_min.z, roof.m_max.z);
    CHECK(std::fabs(roof.m_min.x + 2.4) < 0.05 && std::fabs(roof.m_max.x - 13.8) < 0.05);
    CHECK(std::fabs(roof.m_min.y + 1.0) < 0.3 && std::fabs(roof.m_max.y - 11.6) < 0.3);
    // a low roof: 14 deg over about 6.3 m (the ridge 1 m north of the middle) is under 2 m
    CHECK(roof.m_max.z - 3.6 < 2.0);
}

TEST(arch73c_ridge_offset_moves_the_ridge)
{
    std::string why;
    bld::Rules r0, r1;
    const std::string a = R"({"roof": {"type": "gable", "pitch": 20, "overhang": 0.5}})";
    const std::string b = R"({"roof": {"type": "gable", "pitch": 20, "overhang": 0.5, "ridge_offset": 2}})";
    CHECK(rulesOf(a, r0, why) && rulesOf(b, r1, why));
    // a plan 20 x 10: the ridge runs east-west along y 5; moved 2 m north
    auto ridgeY = [](const bld::Building& B) {
        double best = -1e300, y = 0;
        for (const auto& p : B.pieces)
            if (p.part == bld::Part::Roof && p.kind == "roof" && p.brep)
                for (int v = 0; v < p.brep->m_V.Count(); ++v)
                    if (p.brep->m_V[v].point.z > best + 1e-6) best = p.brep->m_V[v].point.z, y = p.brep->m_V[v].point.y;
        return y;
    };
    const bld::Building A = bld::build(towerInput(0, 0, 20, 10, 7), r0, 0.001), B = bld::build(towerInput(0, 0, 20, 10, 7), r1, 0.001);
    CHECK(A.ok && B.ok);
    std::printf("  ridge y %.2f -> %.2f\n", ridgeY(A), ridgeY(B));
    CHECK(std::fabs(ridgeY(A) - 5) < 0.05 && std::fabs(ridgeY(B) - 7) < 0.05);
}

TEST(arch73c_balcony_rails)
{
    std::string why;
    for (const char* kind : {"solid", "bars", "lattice"}) {
        bld::Rules r;
        std::string t = std::string(R"({"elements": {"balconies": "all", "balcony_depth": 1.4, "balcony_rail": ")") + kind + "\"}}";
        CHECK(rulesOf(t, r, why));
        const bld::Building B = bld::build(towerInput(0, 0, 20, 12, 9.6), r, 0.001);
        CHECK(B.ok);
        int faces = 0;
        for (const auto& p : B.pieces)
            if (p.part == bld::Part::Balcony && p.brep) faces += p.brep->m_F.Count();
        std::printf("  %s rails: %d balcony faces\n", kind, faces);
        CHECK(allValid(B));
        CHECK(faces > 0);
    }
}

// ---- 73D

TEST(arch73d_roles_screen_loggia_slab_edge)
{
    // the role laid over the style
    Json style = parse(R"({"composition": {"window": "punched", "window_ratio": 0.08},
       "roles": {"light": {"composition": {"window": "curtain", "window_ratio": 0.8}}}})");
    CHECK(st::validate(style).empty());
    Json light;
    CHECK(st::withRole(style, "light", light));
    CHECK(light.get("composition")->str("window") == "curtain" && light.get("composition")->num("window_ratio") == 0.8);
    CHECK(!st::withRole(style, "heavy", light));
    CHECK(!st::validate(parse(R"({"roles": {"medium": {}}})")).empty());
    // the loggia
    std::string why;
    bld::Rules r;
    CHECK(rulesOf(R"({"proportion": {"wall": 0.45}, "composition": {"window": "punched", "window_ratio": 0.1, "slab_edge": "hidden"},
       "moves": {"ops": [{"op": "recess_loggia", "on": "S", "levels": "2", "width": 2.4, "depth": 1.3}]}})", r, why));
    CHECK(r.slabEdge == "hidden");
    const bld::Building B = bld::build(towerInput(0, 0, 10.7, 6, 6.6), r, 0.001);
    CHECK(B.ok);
    for (const auto& l : B.moves) std::printf("    %s\n", l.c_str());
    CHECK(B.moveGaps.empty() && said(B.moves, "1 loggias"));
    int metal = 0;
    for (const auto& p : B.pieces) {
        if (p.part == bld::Part::Frame && p.kind == "metal") ++metal;
        // hidden slab edges: the floors stop inside the walls
        if (p.part == bld::Part::Slab && p.kind == "floor" && p.brep && p.storey > 0) {
            const ON_BoundingBox bb = p.brep->BoundingBox();
            CHECK(bb.m_min.x > 0.4 && bb.m_max.x < 10.3);
        }
    }
    CHECK(metal == 1);
    CHECK(allValid(B));
}

TEST(arch73a_shutters_on_a_stick_lattice)
{
    // the same state distribution as the awnings: leaves 1.2 m wide, about 30 % swung 60-90 deg, their places empty
    std::string why;
    bld::Rules r;
    CHECK(rulesOf(R"({"proportion": {"typical_height": 3.7, "ground_height": 3.7, "top_height": 3.7},
      "materials": {"timber": {"name": "teak", "colour": "#9a5a32"}},
      "moves": {"ops": [{"op": "stick_lattice", "on": "S", "levels": "2", "orientation": "vertical", "spacing": 0.12, "size": 0.04, "offset": 1.2,
                         "shutters": {"width": 1.2, "open_share": 0.3, "angle": [60, 90], "hinge": "random", "seed": 4}}]}})", r, why));
    if (!why.empty()) std::printf("  %s\n", why.c_str());
    const bld::Building B = bld::build(towerInput(0, 0, 36, 16.5, 11.1), r, 0.001);
    CHECK(B.ok && B.moveGaps.empty());
    std::string line;
    for (const auto& l : B.moves)
        if (l.find("stick_lattice") != std::string::npos) line = l;
    std::printf("    %s\n", line.c_str());
    int leaves = -1, open = -1;
    if (const size_t a = line.find("; "); a != std::string::npos) std::sscanf(line.c_str() + a + 2, "%d leaves", &leaves);
    if (const size_t a = line.find(" wide, "); a != std::string::npos) std::sscanf(line.c_str() + a + 7, "%d swung open", &open);
    CHECK(leaves == 32);  // the screen runs 1.2 m past each corner: 38.4 m
    CHECK(open >= 4 && open <= 16);
    CHECK(allValid(B));
    // something stands well out of the screen's line (an open leaf turned out)
    double out = 0;
    for (const auto& p : B.pieces)
        if (p.part == bld::Part::Wall && p.kind == "lattice" && p.brep) out = std::max(out, -p.brep->BoundingBox().m_min.y);
    CHECK(out > 1.2 + 0.8);
    // none open: no leaf out
    bld::Rules r0;
    CHECK(rulesOf(R"({"moves": {"ops": [{"op": "stick_lattice", "on": "S", "levels": "2", "orientation": "vertical", "offset": 1.2,
                         "shutters": {"open_share": 0}}]}})", r0, why));
    const bld::Building B0 = bld::build(towerInput(0, 0, 36, 16.5, 11.1), r0, 0.001);
    CHECK(said(B0.moves, " 0 swung open"));
    // a bad states line is a gap
    CHECK(rulesOf(R"({"moves": {"ops": [{"op": "stick_lattice", "orientation": "vertical", "shutters": {"states": "open=200:1"}}]}})", r0, why));
    const bld::Building B1 = bld::build(towerInput(0, 0, 36, 16.5, 11.1), r0, 0.001);
    CHECK(!B1.moveGaps.empty());
}

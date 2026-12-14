// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74F (docs/commands/batch74_design_moves_library.md "74F"): what the 20 vague briefs showed, fixed. The briefs'
// types read with their usual programmes (a school, a kindergarten, a chapel, a metro entrance, a footbridge, a hotel,
// an office ... were "a small building, 16 x 10 m, 3 storeys"); a fan plan's curved front gets its windows (24 facets of
// 1.4 m left it blank); intent op=design's trials bounded (a 24-storey tower took over 90 s); naming the pieces of a
// step that replaces a whole building matches each piece only against the old pieces near it.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/File3dm.h"
#include "core/PartNames.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/DesignFlow.h"
#include "core/arch/DesignMoves.h"
#include "core/nodes/Json.h"
#include "opennurbs.h"
#include "testing.h"

namespace bld = dn::arch::building;
namespace dm = dn::arch::design_moves;
namespace df = dn::arch::design_flow;
namespace st = dn::arch::style;
using Json = dn::json::Value;

namespace {

bool has(const std::vector<std::string>& v, const std::string& x) { return std::find(v.begin(), v.end(), x) != v.end(); }
bool textHas(const std::string& t, const std::string& part) { return t.find(part) != std::string::npos; }

double secondsSince(std::chrono::steady_clock::time_point t0)
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

// A building on a w x d x h box in the neutral style with the given moves (seed 1), simple detail, metres.
bld::Building buildWith(const std::vector<std::string>& moves, double w, double d, double h)
{
    Json style;
    std::string why;
    if (!st::resolve("neutral", style, why)) return {};
    for (const std::string& id : moves) {
        const dm::Resolved r = dm::resolve(id, 1, Json(), dm::MassSize{w, d, h});
        Json next;
        if (!r.ok || !dm::applyTo(style, r, next, why)) return {};
        style = std::move(next);
    }
    bld::Rules rules;
    rules.unit = 1;
    rules.detail = "simple";
    rules.units = "off";
    st::toRules(style, rules, [](const std::string&) { return false; });
    bld::Input in;
    in.footprint.outer = {bld::Pt(0, 0), bld::Pt(w, 0), bld::Pt(w, d), bld::Pt(0, d)};
    in.height = h;
    return bld::build(in, rules, 0.001);
}

}  // namespace

// Card 74F-1: each brief's type read, with a programme that fits it (footprint, storeys, height).
TEST(design74f_brief_types_read)
{
    struct Want {
        const char* say;
        const char* what;     // in Brief::what
        const char* typology;  // one of the typologies read
        double w, d;
        int storeys;
    };
    const Want wants[] = {
        {"社区里的小学", "a school", "public", 48, 18, 3},
        {"a kindergarten in a quiet neighbourhood", "a kindergarten", "public", 30, 16, 2},
        {"小镇上的图书馆", "a library", "public", 30, 20, 2},
        {"a small art museum by the sea", "a museum", "public", 40, 24, 2},
        {"创意园区里的小办公楼", "an office building", "slab", 36, 16, 4},
        {"a covered market on a town square", "a covered market", "public", 40, 24, 1},
        {"地铁站出入口", "a metro entrance", "pavilion", 12, 6, 1},
        {"跨河的步行桥", "a footbridge", "bridge", 40, 4, 1},  // card 74I: a bridge's moves (none yet), not a long hall's
        {"a resort hotel by the beach", "a hotel", "slab", 60, 16, 5},
        {"树林里的小教堂", "a chapel", "public", 16, 9, 1},
        {"a quiet memorial hall for a flood", "a memorial hall", "public", 30, 30, 1},
        {"寒冷北方村子里的社区中心", "a community centre", "public", 24, 14, 2},
    };
    for (const Want& w : wants) {
        df::Given g;
        g.say = w.say;
        const df::Brief b = df::read(g);
        const bool ok = textHas(b.what, w.what) && has(b.typology, w.typology) && b.width == w.w && b.depth == w.d && b.storeys == w.storeys;
        if (!ok) std::printf("    %s -> %s, %g x %g m, %d storeys\n", w.say, b.what.c_str(), b.width, b.depth, b.storeys);
        CHECK(ok);
        for (const auto& a : b.assumed) CHECK(!textHas(a, "type: nothing in the words"));
    }
    // a said form wins over the programme: an office slab, an office tower
    df::Given g;
    g.say = "an office slab 40 x 15 m, 8 storeys, by the river";
    df::Brief b = df::read(g);
    CHECK(textHas(b.what, "slab block") && b.width == 40 && b.storeys == 8);
    g.say = "a 24-storey office tower in the city centre";
    b = df::read(g);
    CHECK(textHas(b.what, "tower") && b.storeys == 24 && has(b.typology, "tower"));
}

// Card 74F-2: the fan plan's curved front has windows (a library 30 x 20 m, 9 m: its curved walls were blank).
TEST(design74f_fan_plan_front_has_windows)
{
    const bld::Building plain = buildWith({}, 30, 20, 9), fan = buildWith({"fan-plan"}, 30, 20, 9);
    CHECK(plain.ok && fan.ok);
    std::printf("    windowed bays: box %d, fan plan %d\n", plain.bays, fan.bays);
    CHECK(fan.bays >= plain.bays * 6 / 10);
    // and its own check still passes
    ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(30, 0, 0), ON_3dPoint(30, 20, 0), ON_3dPoint(0, 20, 0),
                       ON_3dPoint(0, 0, 9), ON_3dPoint(30, 0, 9), ON_3dPoint(30, 20, 9), ON_3dPoint(0, 20, 9)};
    const std::shared_ptr<const ON_Geometry> box(ON_BrepBox(c));
    for (const auto& k : dm::checks(*dm::entry("fan-plan"), fan, {box}, 1)) CHECK(k.pass);
}

// Card 74F-3: choosing moves for a 24-storey tower stays bounded (each trial builds the whole tower).
TEST(design74f_tower_choice_bounded)
{
    df::Given g;
    g.say = "a 24-storey office tower in the city centre";
    g.width = 28, g.depth = 28, g.height = 96, g.storeys = 24;
    const df::Brief b = df::read(g);
    const auto t0 = std::chrono::steady_clock::now();
    const df::Choice c = df::chooseMoves(g, b, "neutral", 1);
    const double s = secondsSince(t0);
    std::printf("    tower: %zu moves chosen in %.1f s\n", c.moves.size(), s);
    CHECK(c.why.empty() && c.moves.size() == 2);
    CHECK(s < 40);
}

// Card 74F-4: one step replaces 120 pieces by 120 new ones in the same places (as a building made again): each new
// piece is named from the old one where it lies, and quickly.
TEST(design74f_naming_a_replaced_building)
{
    dn::initOpenNurbs();
    dn::Document doc;
    auto boxAt = [](int i) {
        const double x = (i % 10) * 12.0, y = (i / 10 % 4) * 12.0, z = (i / 40) * 4.0;
        ON_3dPoint c[8] = {ON_3dPoint(x, y, z),         ON_3dPoint(x + 10, y, z),         ON_3dPoint(x + 10, y + 10, z),         ON_3dPoint(x, y + 10, z),
                           ON_3dPoint(x, y, z + 3),     ON_3dPoint(x + 10, y, z + 3),     ON_3dPoint(x + 10, y + 10, z + 3),     ON_3dPoint(x, y + 10, z + 3)};
        return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
    };
    std::vector<dn::ObjectId> old;
    doc.beginUndo("Box");
    for (int i = 0; i < 120; ++i) old.push_back(doc.add(*boxAt(i)));
    doc.endUndo();
    const auto t0 = std::chrono::steady_clock::now();
    doc.beginUndo("ArchStyle");
    for (dn::ObjectId id : old) doc.remove(id);
    std::vector<dn::ObjectId> made;
    for (int i = 0; i < 120; ++i) made.push_back(doc.add(*boxAt(i)));
    doc.endUndo();
    const double s = secondsSince(t0);
    std::printf("    120 pieces replaced: %.2f s with their names\n", s);
    int named = 0;
    for (dn::ObjectId id : made) {
        const dn::Object* o = doc.find(id);
        if (o && o->partNames && o->partNames->faces.size() == 6 &&
            std::any_of(o->partNames->faces.begin(), o->partNames->faces.end(), [](const dn::FaceName& f) { return f.alias == "top"; }))
            ++named;
    }
    CHECK(named == 120);
    CHECK(s < 5);
}

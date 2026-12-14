// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74C5 (docs/commands/batch74_design_moves_library.md "74C5"): roof lanterns and clerestories. A lantern on each
// roof type (flat, gable, hip, shed, 74G's barrel and curved roof): its pieces closed and valid, glass in them, the light
// well cut through the roof under it; a raised ridge on a gable and a hip; several lanterns of different heights; a well
// through the floor under the roof; a clerestory where the roof is lifted off the walls, at a step, round a crown;
// metres and millimetres alike; the measures lantern_count, lantern_share, clerestory_length; the roof-lantern design
// move as drafted (its steps validate, it builds on a chapel and a kindergarten and its check passes).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "core/Boolean.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/DesignMoves.h"
#include "core/arch/RoofLight.h"
#include "core/arch/StyleMoves.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace bld = dn::arch::building;
namespace mv = dn::arch::moves;
namespace st = dn::arch::style;
namespace dm = dn::arch::design_moves;
namespace rl = dn::arch::rooflight;
using Json = dn::json::Value;

namespace {

struct Spec {
    double w = 24, d = 12;
    int storeys = 2;
    double height = 7;
    std::string roof = "flat";
    double curve = 0;
    int setback = 0;
    double unit = 1;
};

Json moveOf(const std::string& op, std::initializer_list<std::pair<const char*, Json>> fields = {})
{
    Json m = Json::object();
    m.set("op", Json::string(op));
    for (const auto& [k, v] : fields) m.set(k, v);
    return m;
}
Json S(const char* s) { return Json::string(s); }
Json N(double x) { return Json::number(x); }
Json pair(double a, double b)
{
    Json v = Json::array();
    v.push(Json::number(a));
    v.push(Json::number(b));
    return v;
}

bld::Building buildWith(const std::vector<Json>& moves, const Spec& s)
{
    Json style, withIt;
    std::string why;
    CHECK(st::resolve("neutral", style, why));
    for (const Json& m : moves) {
        CHECK(mv::withMove(style, m, withIt, why));
        style = withIt;
    }
    bld::Rules r;
    r.unit = s.unit;
    r.detail = "simple";
    r.units = "off";
    st::toRules(style, r, [](const std::string&) { return false; });
    if (moves.empty()) r.moves = nullptr;
    r.roof = s.roof, r.pitch = s.roof == "barrel" ? 40 : 35, r.roofCurve = s.curve;
    if (s.setback) r.setbackAbove = s.setback, r.setbackDepth = 4;
    bld::Input in;
    const double u = s.unit;
    in.footprint.outer = {bld::Pt(0, 0), bld::Pt(s.w * u, 0), bld::Pt(s.w * u, s.d * u), bld::Pt(0, s.d * u)};
    in.storeys = s.storeys, in.height = s.height * u;
    return bld::build(in, r, 1e-6 * u);
}

void dump(const bld::Building& B)
{
    for (const auto& l : B.moves) std::printf("    %s\n", l.c_str());
    for (const auto& l : B.moveGaps) std::printf("    gap: %s\n", l.c_str());
}

bool done(const bld::Building& B, const char* op)
{
    for (const auto& l : B.moves)
        if (l.find(op) != std::string::npos && l.find("done") != std::string::npos) return true;
    return false;
}

std::vector<const bld::Piece*> of(const bld::Building& B, bld::Part part, const std::string& kind)
{
    std::vector<const bld::Piece*> out;
    for (const auto& p : B.pieces)
        if (p.part == part && p.kind == kind && p.brep) out.push_back(&p);
    return out;
}

// Every piece of these kinds is a valid closed solid.
bool closedAndValid(const bld::Building& B, const std::set<std::string>& kinds)
{
    bool ok = true;
    for (const auto& p : B.pieces) {
        if (!p.brep || !kinds.count(p.kind)) continue;
        if (!p.brep->IsValid() || !p.brep->IsSolid()) {
            std::printf("    %s %s: valid %d closed %d\n", bld::partName(p.part), p.kind.c_str(), int(p.brep->IsValid()), int(p.brep->IsSolid()));
            ok = false;
        }
    }
    return ok;
}

// Is the point inside any roof skin (kind roof)?
bool inRoof(const bld::Building& B, const ON_3dPoint& q)
{
    for (const auto& p : B.pieces)
        if (p.part == bld::Part::Roof && p.kind == "roof" && p.brep && p.brep->IsSolid() && dn::insideSolid(*p.brep, q)) return true;
    return false;
}

// From the vertices (a Boolean's faces keep their planes' wider extents in BoundingBox()).
ON_BoundingBox boxOf(const std::vector<const bld::Piece*>& ps)
{
    ON_BoundingBox b;
    for (const auto* p : ps)
        for (int v = 0; v < p->brep->m_V.Count(); ++v) b.Set(p->brep->m_V[v].point, true);
    return b;
}

ON_BoundingBox roofSkinBox(const bld::Building& B) { return boxOf(of(B, bld::Part::Roof, "roof")); }

double measure(const bld::Building& B, const char* m, double unit = 1)
{
    Json e = Json::object(), ck = Json::array(), c = Json::object();
    c.set("measure", Json::string(m));
    ck.push(c);
    e.set("check", ck);
    const auto res = dm::checks(e, B, {}, unit);
    if (!res.empty() && !res[0].measured) std::printf("    %s not measured: %s\n", m, res[0].miss.c_str());
    return res.empty() || !res[0].measured ? -1 : res[0].value;
}

// The roof's top over a plan point on the plain building (no moves).
double topOver(const bld::Building& plain, double x, double y)
{
    std::vector<const ON_Brep*> b;
    for (const auto* p : of(plain, bld::Part::Roof, "roof")) b.push_back(p->brep.get());
    rl::Surface s(b, 1e-4);
    double z = 0;
    return s.topAt(x, y, z) ? z : -1;
}

}  // namespace

// A lantern in the middle of a flat roof: closed, valid, glazed, the well cut through the roof slab under it; metres and
// millimetres alike; lantern_count and lantern_share.
TEST(roof74c5_lantern_on_a_flat_roof_metres_and_millimetres)
{
    for (double unit : {1.0, 1000.0}) {
        Spec s;
        s.w = 30, s.d = 18, s.storeys = 3, s.height = 12, s.unit = unit;
        const bld::Building B = buildWith({moveOf("roof_lantern")}, s);
        dump(B);
        CHECK(B.ok);
        CHECK(done(B, "roof_lantern"));
        CHECK(of(B, bld::Part::Roof, "lantern").size() == 1);
        CHECK(!of(B, bld::Part::Glass, "lantern").empty());
        CHECK(!of(B, bld::Part::Wall, "lantern").empty());
        CHECK(closedAndValid(B, {"lantern", "roof"}));
        // the hole under the lantern, the slab elsewhere
        const ON_BoundingBox rb = roofSkinBox(B);
        const double zmid = 0.5 * (rb.m_min.z + rb.m_max.z);
        CHECK(!inRoof(B, ON_3dPoint(15 * unit, 9 * unit, zmid)));
        CHECK(inRoof(B, ON_3dPoint(3 * unit, 3 * unit, zmid)));
        // about 0.1 of the plan, rising 2.5 m (its top over the roof slab's)
        const ON_BoundingBox lb = boxOf(of(B, bld::Part::Roof, "lantern"));
        const double rise = (lb.m_min.z - rb.m_max.z) / unit;
        std::printf("  unit %g: lantern %.2f x %.2f m, top %.2f m over the roof\n", unit, (lb.m_max.x - lb.m_min.x) / unit, (lb.m_max.y - lb.m_min.y) / unit, rise);
        CHECK(rise > 2.3 && rise < 2.7);
        const double side = (lb.m_max.x - lb.m_min.x) / unit;
        CHECK(side > 6 && side < 11.5);
        CHECK(measure(B, "lantern_count", unit) == 1);
        const double share = measure(B, "lantern_share", unit);
        std::printf("  lantern_share %.3f\n", share);
        CHECK(share > 0.02 && share < 0.2);
    }
}

// A lantern box on every pitched roof (over the ridge) and on 74G's barrel and curved roofs: the walls stand on the
// slopes, closed and valid, glazed, the well cut through the roof.
TEST(roof74c5_lantern_box_on_each_roof_type)
{
    struct Case {
        const char* roof;
        double curve;
    };
    for (const Case& k : {Case{"gable", 0}, Case{"hip", 0}, Case{"shed", 0}, Case{"half-hip", 0}, Case{"barrel", 0}, Case{"gable", 0.7}}) {
        Spec s;
        s.roof = k.roof, s.curve = k.curve;
        const bld::Building plain = buildWith({}, s);
        const bld::Building B = buildWith({moveOf("roof_lantern", {{"at", S("ridge")}, {"form", S("box")}, {"size", N(0.06)}})}, s);
        std::printf("  %s curve %.1f\n", k.roof, k.curve);
        dump(B);
        CHECK(B.ok);
        CHECK(done(B, "roof_lantern"));
        CHECK(of(B, bld::Part::Roof, "lantern").size() == 1);
        CHECK(!of(B, bld::Part::Glass, "lantern").empty());
        CHECK(closedAndValid(B, {"lantern", "roof"}));
        const ON_BoundingBox lb = boxOf(of(B, bld::Part::Roof, "lantern"));
        const ON_3dPoint c = lb.Center();
        const double top = topOver(plain, c.x, c.y);
        CHECK(top > 0);
        // under the lantern the roof is cut (just under its old top), beside it not
        CHECK(!inRoof(B, ON_3dPoint(c.x, c.y, top - 0.15)));
        CHECK(inRoof(plain, ON_3dPoint(c.x, c.y, top - 0.15)));
        // the lantern's top clears the roof's highest point
        CHECK(lb.m_min.z > roofSkinBox(plain).m_max.z + 0.5);
        CHECK(measure(B, "lantern_count") == 1);
    }
}

// A raised ridge on a gable (a third of it, the slot glazed) and on a hip over a square (its top lifted, louvred as a
// vent): the crown over the old ridge by the slot, the roof cut under it, all closed and valid.
TEST(roof74c5_raised_ridge_on_gable_and_hip)
{
    {
        Spec s;
        s.roof = "gable", s.w = 20, s.d = 8, s.storeys = 1, s.height = 4;
        const bld::Building plain = buildWith({}, s);
        const bld::Building B = buildWith({moveOf("roof_lantern", {{"at", S("ridge")}})}, s);
        dump(B);
        CHECK(done(B, "roof_lantern"));
        const auto crowns = of(B, bld::Part::Roof, "lantern");
        CHECK(crowns.size() == 1);
        const ON_BoundingBox cb = boxOf(crowns);
        const double ridge = roofSkinBox(plain).m_max.z;
        std::printf("  gable: crown %.2f long, top %.2f over the old ridge\n", cb.m_max.x - cb.m_min.x, cb.m_max.z - ridge);
        CHECK(std::fabs(cb.m_max.z - ridge - 0.4 - 0.3) < 0.05);  // the slot 0.4 m, the crown 0.3 m deep
        CHECK(cb.m_max.x - cb.m_min.x > 5 && cb.m_max.x - cb.m_min.x < 8);  // a third of the 20 m ridge
        CHECK(!of(B, bld::Part::Glass, "lantern").empty());
        CHECK(closedAndValid(B, {"lantern", "roof"}));
        CHECK(!inRoof(B, ON_3dPoint(10, 4, ridge - 0.1)));
        CHECK(inRoof(B, ON_3dPoint(2, 4, ridge - 0.9)));
    }
    {
        Spec s;
        s.roof = "hip", s.w = 9, s.d = 9, s.storeys = 1, s.height = 3;
        const bld::Building plain = buildWith({}, s);
        const bld::Building B = buildWith({moveOf("roof_lantern", {{"at", S("ridge")}, {"glazing", S("vent")}})}, s);
        dump(B);
        CHECK(done(B, "roof_lantern"));
        CHECK(of(B, bld::Part::Roof, "lantern").size() == 1);
        CHECK(!of(B, bld::Part::Frame, "lantern").empty());  // the louvres
        CHECK(of(B, bld::Part::Glass, "lantern").empty());
        CHECK(closedAndValid(B, {"lantern", "roof"}));
        const ON_BoundingBox cb = boxOf(of(B, bld::Part::Roof, "lantern"));
        CHECK(cb.m_max.z > roofSkinBox(plain).m_max.z + 0.3);
        CHECK(!inRoof(B, ON_3dPoint(4.5, 4.5, roofSkinBox(plain).m_max.z - 0.1)));
    }
}

// Several lanterns scattered on a flat roof, of different heights, clear of each other; one glazed on one side with a
// shed top and solar panels; the well opened a storey down.
TEST(roof74c5_scattered_lanterns_shed_top_and_well)
{
    Spec s;
    s.w = 32, s.d = 25, s.storeys = 1, s.height = 3.5;
    const bld::Building B = buildWith({moveOf("roof_lantern", {{"at", S("scattered")}, {"count", N(3)}, {"size", N(0.12)}, {"vary", N(0.25)}, {"seed", N(4)}})}, s);
    dump(B);
    CHECK(done(B, "roof_lantern"));
    const auto tops = of(B, bld::Part::Roof, "lantern");
    CHECK(tops.size() == 3);
    std::set<long> heights;
    for (const auto* p : tops) heights.insert(std::lround(p->brep->BoundingBox().m_max.z * 100));
    CHECK(heights.size() == 3);
    for (size_t i = 0; i < tops.size(); ++i)
        for (size_t j = i + 1; j < tops.size(); ++j) CHECK(!tops[i]->brep->BoundingBox().Intersection(tops[j]->brep->BoundingBox()));
    CHECK(closedAndValid(B, {"lantern", "roof"}));
    CHECK(measure(B, "lantern_count") == 3);

    Spec s2;
    s2.w = 24, s2.d = 16, s2.storeys = 2, s2.height = 7.2;
    const bld::Building C = buildWith({moveOf("roof_lantern", {{"glazing", S("one_side")}, {"toward", S("s")}, {"face", S("pv")}, {"well", N(1)}, {"place", pair(0.55, 0)}})}, s2);
    dump(C);
    CHECK(done(C, "roof_lantern"));
    CHECK(!of(C, bld::Part::Glass, "lantern pv").empty());
    CHECK(closedAndValid(C, {"lantern", "lantern pv", "roof"}));
    // the cap slopes (a shed): its top face is not level
    const ON_BoundingBox cap = boxOf(of(C, bld::Part::Roof, "lantern"));
    CHECK(cap.m_max.z - cap.m_min.z > 0.5);
    // the glass on the south side only
    const ON_BoundingBox g = boxOf(of(C, bld::Part::Glass, "lantern"));
    CHECK(g.m_max.y - g.m_min.y < 0.2);
    // the first floor's slab is cut under the lantern (in the plain building a slab is there), kept elsewhere
    const bld::Building plainC = buildWith({}, s2);
    auto slabAt = [](const bld::Building& b, double x, double y) {
        const double z1 = b.storeys[1].z;
        for (double z = z1 - 0.5; z <= z1 + 0.5; z += 0.05)
            for (const auto& p : b.pieces)
                if (p.part == bld::Part::Slab && p.storey == 1 && p.brep && p.brep->IsSolid() && dn::insideSolid(*p.brep, ON_3dPoint(x, y, z))) return true;
        return false;
    };
    // points under the lantern (7.6 x 5.1 m, its middle at x 18.6: off the cores in the plan's middle)
    int opened = 0;
    for (const auto& [x, y] : std::vector<std::pair<double, double>>{{16, 7}, {21, 7}, {16, 9}, {21, 9}, {18.6, 8}})
        opened += slabAt(plainC, x, y) && !slabAt(C, x, y);
    CHECK(opened == 5);
    CHECK(slabAt(C, 3, 3));
}

// The roof lifted off the walls on a band of glass (flat and gable roofs); a band at a setback's step; a crown round a
// flat roof's middle.
TEST(roof74c5_clerestory_eave_step_and_crown)
{
    {
        Spec s;
        s.storeys = 2, s.height = 7;
        const bld::Building plain = buildWith({}, s);
        const bld::Building B = buildWith({moveOf("clerestory", {{"at", S("eave")}, {"height", N(0.9)}})}, s);
        dump(B);
        CHECK(done(B, "clerestory"));
        const double lift = roofSkinBox(B).m_min.z - roofSkinBox(plain).m_min.z;
        CHECK(std::fabs(lift - 0.9) < 1e-6);
        const double run = measure(B, "clerestory_length");
        std::printf("  flat: clerestory %.2f m (perimeter 72 m)\n", run);
        CHECK(run > 60 && run <= 72.5);
        CHECK(closedAndValid(B, {"clerestory", "roof"}));
    }
    {
        Spec s;
        s.roof = "gable", s.storeys = 1, s.height = 4;
        const bld::Building B = buildWith({moveOf("clerestory", {{"at", S("eave")}, {"on", S("long")}, {"share", N(0.8)}})}, s);
        dump(B);
        CHECK(done(B, "clerestory"));
        const double run = measure(B, "clerestory_length");
        std::printf("  gable: clerestory %.2f m (two 24 m sides, 0.8 of each)\n", run);
        CHECK(run > 36 && run < 40);
        CHECK(closedAndValid(B, {"clerestory", "roof"}));
    }
    {
        Spec s;
        s.storeys = 3, s.height = 10.5, s.setback = -1, s.w = 30, s.d = 18;
        const bld::Building B = buildWith({moveOf("clerestory", {{"at", S("step")}})}, s);
        dump(B);
        CHECK(done(B, "clerestory"));
        CHECK(measure(B, "clerestory_length") > 10);
        CHECK(closedAndValid(B, {"clerestory", "wall"}));
        const bld::Building none = buildWith({moveOf("clerestory", {{"at", S("step")}})}, Spec());
        CHECK(!done(none, "clerestory"));  // a box has no step: said, not made
    }
    {
        Spec s;
        s.w = 18, s.d = 18, s.storeys = 2, s.height = 9;
        const bld::Building B = buildWith({moveOf("clerestory", {{"at", S("crown")}, {"height", N(2.5)}})}, s);
        dump(B);
        CHECK(done(B, "clerestory"));
        CHECK(measure(B, "lantern_count") == 1);
        const ON_BoundingBox lb = boxOf(of(B, bld::Part::Roof, "lantern"));
        CHECK(lb.m_max.x - lb.m_min.x > 10);  // most of the 18 m box
        CHECK(closedAndValid(B, {"lantern", "roof"}));
    }
}

// The roof-lantern design move as drafted for the library (docs/案例笔记/第三轮汇总.md; to be added by the library's
// owner as ready): its steps validate against the executor's parameters, and it builds and passes its check on a chapel
// (a steep gable: a raised ridge) and a kindergarten (a flat roof: a lantern over the middle).
TEST(roof74c5_design_move_entry_draft)
{
    const char* text = R"({
      "id": "roof-lantern", "name": "A lantern rising from the roof", "name_zh": "屋顶升起的采光塔、屋脊天光",
      "what": "A glazed lantern rises out of the roof over the room under it, or a strip of the ridge is raised on a slot of glass or louvres.",
      "what_zh": "屋顶中间升起一个玻璃采光塔，或屋脊一段抬起，缝里是玻璃或百叶。",
      "found_by": {"effect": ["屋顶中间升起一个高侧窗塔", "屋脊一条天光", "a glazed lantern over the central hall", "a raised vented ridge"],
                   "situation": ["幼儿园中央游戏厅", "小礼拜堂", "a kindergarten round a central play hall", "a small chapel"],
                   "problem": ["进深大的中间要天光", "the middle of a deep plan is dark"]},
      "applies": {"typology": ["low", "house", "pavilion", "public"], "storeys": [1, 3], "climate": ["any"], "site": ["any"]},
      "steps": [{"op": "roof_lantern", "at": "ridge", "size": [0.06, 0.12], "length": [0.3, 0.45]}],
      "check": [{"measure": "lantern_count", "min": 1, "what": "a lantern or raised ridge on the roof", "what_zh": "屋顶有采光塔或抬起的屋脊"}],
      "status": "ready",
      "cases": [{"name": "Kinderhaus Kreuzfeld", "architects": "Innauer-Matt Architekten", "year": 2023, "learned": "A clerestory tower over the central play hall."}]
    })";
    std::string why;
    const auto parsed = dn::json::parse(text, &why);
    CHECK(parsed.has_value());
    if (!parsed) return;
    const Json e = *parsed;
    const auto problems = dm::validate(e);
    for (const auto& p : problems) std::printf("    problem: %s\n", p.c_str());
    CHECK(problems.empty());
    for (int seed : {1, 2, 3}) {
        const dm::Resolved r = dm::resolve(e, seed);
        CHECK(r.ok);
        Json style = dm::asStyle(r);
        Json full;
        CHECK(st::resolve("neutral", full, why));
        CHECK(dm::applyTo(full, r, style, why));
        for (const char* roof : {"gable", "flat"}) {
            bld::Rules rr;
            rr.unit = 1, rr.detail = "simple", rr.units = "off";
            st::toRules(style, rr, [](const std::string&) { return false; });
            rr.roof = roof, rr.pitch = 55;
            bld::Input in;
            const bool chapel = std::string(roof) == "gable";
            const double w = chapel ? 9 : 30, d = chapel ? 16 : 16;
            in.footprint.outer = {bld::Pt(0, 0), bld::Pt(d, 0), bld::Pt(d, w), bld::Pt(0, w)};
            in.storeys = chapel ? 1 : 2, in.height = chapel ? 6 : 7;
            const bld::Building B = bld::build(in, rr, 1e-6);
            dump(B);
            const auto res = dm::checks(e, B, {}, 1);
            CHECK(!res.empty() && res[0].pass);
            CHECK(closedAndValid(B, {"lantern", "roof"}));
        }
    }
}

// The executor's library lists both moves with their words, the parameters table knows them, and the measures are listed.
TEST(roof74c5_library_params_measures)
{
    CHECK(mv::info("roof_lantern") != nullptr && mv::info("clerestory") != nullptr);
    CHECK(dm::paramsOf("roof_lantern") != nullptr && dm::paramsOf("clerestory") != nullptr);
    std::set<std::string> names;
    for (const auto& [n, w] : dm::measures()) names.insert(n);
    for (const char* m : {"lantern_count", "lantern_share", "clerestory_length"}) CHECK(names.count(m) == 1);
    // on a building without them: none
    const bld::Building B = buildWith({}, Spec());
    CHECK(measure(B, "lantern_count") == 0);
    CHECK(measure(B, "clerestory_length") == 0);
}

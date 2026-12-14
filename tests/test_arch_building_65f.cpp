// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 65F (docs/commands/batch65_arch_style_quality.md "65F"): Building Rules' own moves and the style window's tuning
// in the core. Each move as a rule on a plain slab (the entrance's canopy, recess and double-height lobby; the ground
// storey set in, on an arcade or pilotis; the top stepped back, reaching out or crowned; split levels and an atrium; the
// roof's coping, eave, gutter and flush edge); several masses as one building (main and secondary, covered walks, a
// wall round them with a gate; by a group attribute through the node); the siheyuan regrouped as separate halls and a
// gate house that are one building; the style data driving each move; Strength, works, a composed style, my style; the
// node's Work list following its Style input.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/arch/ArchFit.h"
#include "core/arch/ArchPreviews.h"
#include "core/arch/ArchStrength.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/ArchStyleOwn.h"
#include "core/arch/ArchTypology.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/BuildingShape.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/MassGroup.h"
#include "core/nodes/NodeGraph.h"
#include "testing.h"

namespace bld = dn::arch::building;
namespace shp = dn::arch::building::shape;
namespace st = dn::arch::style;
namespace af = dn::arch::fit;
namespace pv = dn::arch::previews;
using Json = dn::json::Value;
using bld::Pt;

namespace {

bld::Input slab(double x0, double y0, double w, double d, double h)
{
    bld::Input in;
    in.footprint.outer = {Pt(x0, y0), Pt(x0 + w, y0), Pt(x0 + w, y0 + d), Pt(x0, y0 + d)};
    in.height = h;
    return in;
}

bld::Rules plain()
{
    bld::Rules r;
    r.unit = 1;
    r.detail = "simple";
    r.units = "off";
    r.function = "residential";
    return r;
}

ON_BoundingBox boxOf(const bld::Building& B, bld::Part part, const std::string& kind)
{
    ON_BoundingBox bb;
    for (const auto& p : B.pieces)
        if (p.part == part && p.kind == kind && p.brep) bb.Union(p.brep->BoundingBox());
    return bb;
}

int count(const bld::Building& B, bld::Part part, const std::string& kind)
{
    int n = 0;
    for (const auto& p : B.pieces)
        if (p.part == part && p.kind == kind && p.brep) n += p.brep->m_F.Count() > 0;
    return n;
}

bool contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

bool warned(const bld::Building& B, const std::string& part)
{
    for (const auto& w : B.warnings)
        if (contains(w, part)) return true;
    for (const auto& w : B.notes)  // the moves' own notes (not warnings)
        if (contains(w, part)) return true;
    return false;
}

Json styleOf(const std::string& id)
{
    Json s;
    std::string why;
    CHECK(st::resolve(id, s, why));
    return s;
}

double measureOf(const af::Building& b, const std::string& name)
{
    for (const auto& [n, v] : af::measureAll(b))
        if (n == name) return v;
    return -1;
}

}  // namespace

// The entrance: a deep canopy over the door, the door set into the ground storey, a lobby two storeys high behind glass.
TEST(arch65f_entrance_canopy_recess_double)
{
    // Canopy alone: a slab out of the south facade, 3 m by default, at the ground storey's head.
    bld::Rules r = plain();
    r.entry.kind = "canopy";
    bld::Building B = bld::build(slab(0, 0, 30, 18, 12), r, 0.001);
    CHECK(B.ok);
    const ON_BoundingBox c = boxOf(B, bld::Part::Canopy, "entrance canopy");
    CHECK(c.IsValid());
    if (c.IsValid()) {
        CHECK(std::fabs(c.m_min.y - -3.0) < 0.05 && c.m_max.y <= 0.01);       // reaches 3 m out of the south face
        CHECK(c.m_max.x - c.m_min.x >= 10 && c.m_max.x - c.m_min.x <= 13);    // a third of the 30 m facade, a little wider
        CHECK(std::fabs(c.m_max.z - (B.storeys[1].z + 0.3)) < 0.05);           // flush with the first floor's slab
    }
    // Recess: the ground storey's plan notched 2.4 m deep, the storey above whole; no warning.
    r.entry.kind = "recess";
    B = bld::build(slab(0, 0, 30, 18, 12), r, 0.001);
    CHECK(B.ok && B.storeys.size() >= 3);
    CHECK(std::fabs(B.storeys[0].area - (540 - 10 * 2.4)) < 0.5);
    CHECK(std::fabs(B.storeys[1].area - 540) < 0.5);
    bool back = false;
    for (const Pt& p : B.storeys[0].plan.outer) back = back || std::fabs(p.y - 2.4) < 0.01;
    CHECK(back && !warned(B, "recess"));
    // Recess and canopy: the canopy spans the recess on the facade line.
    r.entry.kind = "recess canopy";
    B = bld::build(slab(0, 0, 30, 18, 12), r, 0.001);
    const ON_BoundingBox c2 = boxOf(B, bld::Part::Canopy, "entrance canopy");
    CHECK(c2.IsValid() && c2.m_max.y <= 0.01 && c2.m_min.x < 10 && c2.m_max.x > 20);
    // Double: two storeys notched (0.6 m without recess), the back line glazed.
    r.entry.kind = "double";
    B = bld::build(slab(0, 0, 30, 18, 12), r, 0.001);
    CHECK(B.ok && std::fabs(B.storeys[0].area - B.storeys[1].area) < 0.01 && B.storeys[1].area < 540 - 5);
    CHECK(std::fabs(B.storeys[2].area - 540) < 0.5);
    std::vector<bld::Storey> sts = B.storeys;
    for (auto& s : sts) s.plan.outer = {Pt(0, 0), Pt(30, 0), Pt(30, 18), Pt(0, 18)}, s.plan.holes.clear(), s.area = 540;
    std::vector<std::string> w;
    const shp::Plans p = shp::plans(r, sts, 1, 1e-5, [](const bld::Region& g, size_t i) { return g.outer[i].y < 0.01 && g.outer[(i + 1) % 4].y < 0.01 ? 1.0 : -1e300; }, w);
    CHECK(p.glass.size() == 1 && p.entrance >= 0 && p.hasSpan);
    CHECK(p.hintOn(Pt(12, 0.6), Pt(18, 0.6), 0.05) != nullptr && p.hintOn(Pt(0, 0), Pt(30, 0), 0.05) == nullptr);
    // A misspelt word is said.
    r.entry.kind = "porch";
    B = bld::build(slab(0, 0, 30, 18, 12), r, 0.001);
    CHECK(!B.ok && contains(B.why, "Entry must"));
}

// The ground and top storeys: set in, an arcade, pilotis; the top stepped back, reaching out, crowned.
TEST(arch65f_ground_and_top)
{
    bld::Rules r = plain();
    r.ends.ground = "recess";
    bld::Building B = bld::build(slab(0, 0, 30, 18, 12), r, 0.001);
    CHECK(B.ok && std::fabs(B.storeys[0].area - (30 - 4.8) * (18 - 4.8)) < 0.5 && std::fabs(B.storeys[1].area - 540) < 0.5);
    CHECK(count(B, bld::Part::Wall, "column") == 0);
    r.ends.ground = "arcade";
    B = bld::build(slab(0, 0, 30, 18, 12), r, 0.001);
    const ON_BoundingBox cols = boxOf(B, bld::Part::Wall, "column");
    CHECK(cols.IsValid() && cols.m_min.x < 0.6 && cols.m_max.x > 29.4 && cols.m_max.z <= B.storeys[1].z + 0.01);
    r.ends.ground = "pilotis";
    const bld::Rules pr = shp::prepared(r);
    CHECK(std::any_of(pr.massing.begin(), pr.massing.end(), [](const bld::Rules::MassOp& o) { return o.op == "pilotis"; }));
    B = bld::build(slab(0, 0, 30, 18, 12), r, 0.001);
    CHECK(B.ok && B.storeys[0].area < B.storeys[1].area);
    r.ends.ground = "none";
    // Top: stepped back 2 m (the setback rule), out 2 m, a crown 4 m over the roof.
    r.ends.top = "setback";
    B = bld::build(slab(0, 0, 30, 18, 15), r, 0.001);
    CHECK(B.ok && B.storeys.back().area < B.storeys.front().area - 50);
    r.ends.top = "overhang";
    B = bld::build(slab(0, 0, 30, 18, 15), r, 0.001);
    CHECK(B.ok && std::fabs(B.storeys.back().area - 34 * 22) < 1 && std::fabs(B.storeys.front().area - 540) < 0.5);
    r.ends.top = "crown";
    B = bld::build(slab(0, 0, 30, 18, 15), r, 0.001);
    const ON_BoundingBox cr = boxOf(B, bld::Part::Roof, "crown");
    const double roofTop = B.storeys.back().z + B.storeys.back().height + 0.3;
    CHECK(cr.IsValid() && std::fabs(cr.m_max.z - (roofTop + 4)) < 0.05 && std::fabs(cr.m_min.z - roofTop) < 0.05);
}

// The section: split levels (the back half half a storey up), an atrium through the upper storeys with glass over it.
TEST(arch65f_section_split_and_atrium)
{
    bld::Rules r = plain();
    r.section.kind = "split";
    bld::Building B = bld::build(slab(0, 0, 30, 18, 12), r, 0.001);
    CHECK(B.ok && warned(B, "split levels"));
    std::set<long long> slabFeet;
    for (const auto& p : B.pieces)
        if (p.part == bld::Part::Slab && p.kind == "floor" && p.brep) slabFeet.insert(std::llround(p.brep->BoundingBox().m_min.z * 100));
    CHECK(slabFeet.count(0) && slabFeet.count(150));  // the front at 0, the back 1.5 m up (half of a 3 m storey)
    // Too shallow: one building as it was, said.
    B = bld::build(slab(0, 0, 30, 10, 12), r, 0.001);
    CHECK(B.ok && warned(B, "too shallow"));
    r.section.kind = "atrium";
    B = bld::build(slab(0, 0, 30, 24, 15), r, 0.001);
    CHECK(B.ok && B.storeys.size() >= 4);
    CHECK(B.storeys[0].plan.holes.empty());
    for (size_t i = 1; i < B.storeys.size(); ++i) CHECK(B.storeys[i].plan.holes.size() == 1);
    const ON_BoundingBox sky = boxOf(B, bld::Part::Glass, "skylight");
    CHECK(sky.IsValid() && sky.m_min.z >= B.storeys.back().z + B.storeys.back().height - 0.01);
    CHECK(sky.IsValid() && sky.m_max.x - sky.m_min.x > 6 && sky.m_max.x - sky.m_min.x < 20);
    // The ground storey's floor is the atrium's: the first floor's slab has the hole too (not the storey below's plan).
    bool holed = false;
    for (const auto& p : B.pieces)
        if (p.part == bld::Part::Slab && p.kind == "floor" && p.storey == 1 && p.brep) holed = p.brep->m_F.Count() > 6;
    CHECK(holed);
    // Too narrow for one: said, nothing cut.
    B = bld::build(slab(0, 0, 30, 12, 15), r, 0.001);
    CHECK(B.ok && warned(B, "too narrow for an atrium") && B.storeys[1].plan.holes.empty());
}

// Where the roof meets the walls: a coping, an eave, a gutter, a flush edge.
TEST(arch65f_roof_edge)
{
    bld::Rules r = plain();
    r.edge.kind = "coping";
    bld::Building B = bld::build(slab(0, 0, 30, 18, 12), r, 0.001);
    const ON_BoundingBox cp = boxOf(B, bld::Part::Roof, "coping"), pa = boxOf(B, bld::Part::Roof, "parapet");
    CHECK(cp.IsValid() && pa.IsValid() && std::fabs(cp.m_min.z - pa.m_max.z) < 0.01 && cp.m_min.x < -0.05 && cp.m_max.y > 18.05);
    r.edge.kind = "eave";
    B = bld::build(slab(0, 0, 30, 18, 12), r, 0.001);
    const ON_BoundingBox ev = boxOf(B, bld::Part::Roof, "eave");
    CHECK(count(B, bld::Part::Roof, "parapet") == 0 && ev.IsValid() && ev.m_min.x < -1.1 && ev.m_max.y > 19.1);
    r.edge.kind = "flush";
    B = bld::build(slab(0, 0, 30, 18, 12), r, 0.001);
    CHECK(count(B, bld::Part::Roof, "parapet") == 0 && count(B, bld::Part::Roof, "trim") == 1);
    r.edge.kind = "gutter";
    B = bld::build(slab(0, 0, 30, 18, 12), r, 0.001);
    const ON_BoundingBox gf = boxOf(B, bld::Part::Roof, "gutter"), pf = boxOf(B, bld::Part::Roof, "parapet");
    CHECK(gf.IsValid() && pf.IsValid() && pf.m_max.z - pf.m_min.z <= 0.46 && gf.m_min.x < -0.15);
    r.roof = "gable";
    B = bld::build(slab(0, 0, 30, 18, 12), r, 0.001);
    const ON_BoundingBox gp = boxOf(B, bld::Part::Roof, "gutter");
    CHECK(gp.IsValid() && (gp.m_min.y < -0.5 || gp.m_max.y > 18.5));  // along the eaves, out past the walls
    r.edge.kind = "flush";
    const bld::Rules flushPitched = shp::prepared(r);
    CHECK(flushPitched.overhang <= 0.05 + 1e-9);
    r.edge.kind = "drip";
    B = bld::build(slab(0, 0, 30, 18, 12), r, 0.001);
    CHECK(!B.ok && contains(B.why, "Edge must"));
}

// Several masses as one building: the main one, lower secondary ones, covered walks between them, a wall round them.
TEST(arch65f_group_of_masses)
{
    bld::Rules r = plain();
    r.roof = "gable";
    r.pitch = 28;
    r.group.secondary = 0.8;
    r.group.links = "covered";
    r.group.enclosure = "wall";
    std::vector<bld::Input> ms = {slab(0, 22, 24, 8, 4), slab(0, 4, 7, 14, 4), slab(17, 4, 7, 14, 4), slab(18, 0, 6, 4, 4)};
    const bld::Building B = shp::buildGroup(ms, {"main", "", "", "gate"}, r, 0.001);
    CHECK(B.ok && warned(B, "one building of 4 masses") && warned(B, "80 % of its height"));
    // The side halls' roofs lower than the main hall's.
    double mainTop = -1, sideTop = -1;
    for (const auto& p : B.pieces) {
        if (p.part != bld::Part::Roof || p.kind != "roof" || !p.brep) continue;
        const ON_BoundingBox bb = p.brep->BoundingBox();
        if (bb.m_min.y > 20) mainTop = std::max(mainTop, bb.m_max.z);
        else if (bb.m_max.x < 9) sideTop = std::max(sideTop, bb.m_max.z);
    }
    CHECK(mainTop > 0 && sideTop > 0 && sideTop < mainTop - 0.3);
    // Covered walks across the gaps (the side halls to the main hall, 4 m), each with a roof over 1 m up.
    CHECK(count(B, bld::Part::Slab, "link") == 1 && count(B, bld::Part::Roof, "link") == 1);
    const ON_BoundingBox lk = boxOf(B, bld::Part::Roof, "link");
    CHECK(lk.IsValid() && lk.m_min.z > 2 && lk.m_min.y >= 17.9 && lk.m_max.y <= 22.1);
    // The wall on the group's box where no mass stands; the gate house stands in its line (no extra opening).
    const ON_BoundingBox wl = boxOf(B, bld::Part::Wall, "enclosure");
    CHECK(wl.IsValid() && wl.m_min.x <= 0.01 && wl.m_max.x >= 23.99 && wl.m_min.y <= 0.01 && wl.m_max.z > 2.3 && wl.m_max.z < 2.6);
    // Through the node: masses carrying the same group are one building, without it three.
    dn::Document model;
    model.setUnits(ON::LengthUnitSystem::Meters);
    auto boxGeo = [](double x0, double y0, double x1, double y1, double h) {
        const ON_3dPoint c[8] = {ON_3dPoint(x0, y0, 0), ON_3dPoint(x1, y0, 0), ON_3dPoint(x1, y1, 0), ON_3dPoint(x0, y1, 0),
                                 ON_3dPoint(x0, y0, h), ON_3dPoint(x1, y0, h), ON_3dPoint(x1, y1, h), ON_3dPoint(x0, y1, h)};
        return std::shared_ptr<const ON_Geometry>(ON_BrepBox(c));
    };
    const std::vector<std::shared_ptr<const ON_Geometry>> geos = {boxGeo(0, 22, 24, 30, 4), boxGeo(0, 4, 7, 18, 4), boxGeo(17, 4, 24, 18, 4)};
    for (int grouped = 0; grouped < 2; ++grouped) {
        dn::nodes::Graph g;
        const dn::nodes::NodeId n = g.add("arch.building");
        CHECK(g.setValue(n, "Masses", grouped ? dn::nodes::groupedMasses(geos, {0, 0, 0}, {"main", "", ""}) : dn::nodes::groupedMasses(geos, {}, {})));
        CHECK(g.setValue(n, "Detail", dn::nodes::Data{dn::nodes::Value::text("simple")}));
        CHECK(g.setValue(n, "Style", dn::nodes::Data{dn::nodes::Value::text("beijing-siheyuan")}));
        dn::nodes::EvalContext ctx;
        ctx.model = &model;
        dn::nodes::Evaluator ev(g);
        ev.runAll(ctx);
        const auto* s = g.state(n);
        CHECK(s && s->error.empty());
        if (s && s->error.empty()) {
            const long long* b = s->outputs[9].empty() ? nullptr : s->outputs[9][0].asInteger();
            // the siheyuan's Group is "all": without attributes the three are one building too
            CHECK(b && *b == 1);
        }
    }
    // A style without a group: three buildings unless the masses carry one.
    for (int grouped = 0; grouped < 2; ++grouped) {
        dn::nodes::Graph g;
        const dn::nodes::NodeId n = g.add("arch.building");
        CHECK(g.setValue(n, "Masses", grouped ? dn::nodes::groupedMasses(geos, {4, 4, 4}, {}) : dn::nodes::groupedMasses(geos, {}, {})));
        CHECK(g.setValue(n, "Detail", dn::nodes::Data{dn::nodes::Value::text("simple")}));
        dn::nodes::EvalContext ctx;
        ctx.model = &model;
        dn::nodes::Evaluator ev(g);
        ev.runAll(ctx);
        const auto* s = g.state(n);
        CHECK(s && s->error.empty());
        if (s && s->error.empty()) {
            const long long* b = s->outputs[9].empty() ? nullptr : s->outputs[9][0].asInteger();
            CHECK(b && *b == (grouped ? 1 : 3));
        }
    }
}

// 65C's leftover: the siheyuan regrouped is separate halls and a gate house, one building; its type criteria still pass.
TEST(arch65f_siheyuan_halls_one_building)
{
    const pv::Tile t = pv::makeTile("beijing-siheyuan", "plot", "simple", false, nullptr, "regroup");
    CHECK(t.ok);
    if (!t.ok) {
        std::printf("    %s\n", t.why.c_str());
        return;
    }
    bool said = false;
    for (const std::string& n : t.notes) said = said || contains(n, "separate one-storey halls");
    CHECK(said);
    CHECK(t.building.masses.size() >= 5);
    CHECK(measureOf(t.building, "storeys") == 1);
    CHECK(measureOf(t.building, "court_count") >= 1 && measureOf(t.building, "court_share") >= 0.25);
    CHECK(measureOf(t.building, "eave_height") < 5);
    std::string misses;
    for (const auto& r : t.fit.rows)
        if (!r.pass) misses += " " + r.measure;
    if (!misses.empty()) std::printf("    siheyuan on the plot misses:%s\n", misses.c_str());
    CHECK(misses.empty());
    // The halls do not touch: four corners of the court open between them (walks and the wall close it).
    const dn::arch::typology::Regrouped rg = dn::arch::typology::regroup(styleOf("beijing-siheyuan"), {pv::testMass("plot", 1)}, 1, 0.001);
    CHECK(rg.ok && rg.masses.size() >= 5 && rg.roles.size() == rg.masses.size() && rg.groups.size() == rg.masses.size());
    int mains = 0, gates = 0;
    for (const auto& role : rg.roles) mains += role == "main", gates += role == "gate";
    CHECK(mains == 1 && gates == 1);
    for (size_t i = 0; i < rg.masses.size(); ++i)
        for (size_t j = i + 1; j < rg.masses.size(); ++j) {
            ON_BoundingBox a = rg.masses[i]->BoundingBox(), b = rg.masses[j]->BoundingBox();
            a.m_min.z = b.m_min.z = -1, a.m_max.z = b.m_max.z = 1;
            const bool apart = a.m_max.x < b.m_min.x + 1e-6 || b.m_max.x < a.m_min.x + 1e-6 || a.m_max.y < b.m_min.y + 1e-6 || b.m_max.y < a.m_min.y + 1e-6;
            CHECK(apart);
        }
    // The command: one building of the new masses.
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    doc.setAbsoluteTolerance(0.001);
    dn::CommandRunner run{doc};
    std::string out;
    run.onMessage([&out](const std::string& m) { out += m + "\n"; });
    const auto plot = pv::testMass("plot", 1);
    const ON_Brep* pb = ON_Brep::Cast(plot.get());
    CHECK(pb != nullptr);
    if (!pb) return;
    const dn::ObjectId m = doc.add(*pb);
    doc.setSelection({m});
    run.start("ArchStyle", "Style=beijing-siheyuan Typology=Regroup");
    CHECK(!run.active());
    CHECK(contains(out, "1 building in the style"));
    int regrouped = 0;
    for (const auto& x : doc.objects()) regrouped += x.name == "Regrouped mass";
    CHECK(regrouped >= 5);
    run.start("ArchStyle", "Style=modernist Typology=Keep");  // set back for the other tests
    run.input(dn::Input::escape());
}

// The style data turns each move on; the format takes the new fields; a style's own moves at full strength.
TEST(arch65f_style_data_drives_the_moves)
{
    auto rules = [](const std::string& id) {
        bld::Rules r;
        st::toRules(styleOf(id), r, [](const std::string&) { return false; });
        return r;
    };
    bld::Rules r = rules("art-deco");
    CHECK(r.entry.kind == "recess double" && r.ends.top == "crown" && r.ends.topDepth == 5 && r.edge.kind == "coping");
    r = rules("beijing-siheyuan");
    CHECK(r.group.by == "all" && r.group.links == "covered" && r.group.enclosure == "wall" && std::fabs(r.group.secondary - 0.85) < 1e-9);
    CHECK(rules("adolf-loos").section.kind == "split" && rules("louis-kahn").section.kind == "atrium" && rules("brutalism").ends.top == "overhang");
    CHECK(rules("frank-lloyd-wright-prairie").edge.kind == "eave" && rules("victorian").edge.kind == "gutter" && rules("tadao-ando").edge.kind == "flush");
    CHECK(rules("neutral").entry.kind == "none" && !shp::any(rules("neutral")));
    // Inherited: a child of modernist gets its canopy unless it writes its own entrance.
    CHECK(rules("high-tech").entry.kind == "canopy" && rules("brutalism").entry.kind == "recess");
    // Every style that writes a move validates, and its words are Building Rules'.
    int writes = 0;
    for (const std::string& id : st::libraryIds()) {
        const auto own = dn::json::parse(st::libraryText(id));
        if (!own) continue;
        bool any = false;
        for (const char* l : {"composition", "massing", "roof", "plan"})
            if (const Json* layer = own->get(l))
                for (const auto& [k, v] : layer->fields)
                    any = any || k == "entry" || k == "ground" || k == "top" || k == "section" || k == "edge" || k == "group";
        if (!any) continue;
        ++writes;
        const auto problems = st::validate(*own);
        if (!problems.empty()) std::printf("    %s: %s\n", id.c_str(), problems.front().c_str());
        CHECK(problems.empty());
        CHECK(shp::check(rules(id)).empty());
    }
    CHECK(writes >= 35);
    // The format says what each takes; a wrong word is caught there too.
    Json bad = styleOf("neutral");
    Json roof = Json::object();
    roof.set("edge", Json::string("drip"));
    bad.set("roof", roof);
    bad.set("id", Json::string("bad-edge"));
    const auto pr = st::validate(bad);
    CHECK(!pr.empty() && contains(pr.front(), "roof.edge"));
    // A style's moves built: art-deco on a tower has its crown, its coping and its recessed double-height entrance.
    bld::Rules ad = rules("art-deco");
    ad.unit = 1, ad.detail = "simple", ad.units = "off";
    const bld::Building B = bld::build(slab(0, 0, 30, 30, 60), ad, 0.001);
    CHECK(B.ok && count(B, bld::Part::Roof, "crown") == 1 && count(B, bld::Part::Roof, "coping") == 1);
    CHECK(B.storeys.size() > 3 && B.storeys[0].area < 900 - 5 && std::fabs(B.storeys[1].area - B.storeys[0].area) < 0.01);
}

// Strength: numbers toward the plain ones and fewer features; the hook; works; a composed style; kept as my style.
TEST(arch65f_strength_works_compose_and_save)
{
    CHECK(st::featuresAt(10, 1) == 10 && st::featuresAt(10, 0.5) == 5 && st::featuresAt(10, 0.01) == 1 && st::featuresAt(10, 0) == 0 && st::featuresAt(0, 0.5) == 0);
    const Json full = styleOf("art-deco");
    const Json half = st::atStrength(full, 0.5), none = st::atStrength(full, 0);
    CHECK(dn::json::write(st::atStrength(full, 1)) == dn::json::write(full));
    CHECK(std::fabs(st::number(half, "composition", "base_projection", -1) - 0.075) < 1e-9);  // 0.15 halfway to 0
    CHECK(std::fabs(st::number(half, "roof", "parapet", -1) - (1.1 + 0.5 * 0.1)) < 1e-9);
    CHECK(std::fabs(half.num("_strength") - 0.5) < 1e-9);
    auto listSize = [](const Json& s) {
        const Json* e = s.get("elements");
        const Json* l = e ? e->get("list") : nullptr;
        return l && l->isArray() ? l->items.size() : size_t(0);
    };
    CHECK(listSize(full) == 2 && listSize(none) == 0);
    CHECK(st::text(none, "composition", "entry").empty() && st::text(none, "roof", "type").empty() && st::text(none, "massing", "top").empty());
    CHECK(st::text(st::atStrength(full, 0.9), "composition", "entry") == "recess double");  // the moves are among the first features
    // Fewer features as the strength goes down, never more.
    size_t last = 1000;
    for (double s : {1.0, 0.8, 0.6, 0.4, 0.2, 0.0}) {
        const std::string t = dn::json::write(st::atStrength(full, s));
        size_t n = 0;
        for (const char* f : {"\"entry\"", "\"top\"", "\"edge\"", "\"tripartite\"", "\"symmetry\"", "\"ends\"", "\"corners\"", "\"art-deco-lines\"", "\"setback-spire\"", "\"setback\""})
            n += contains(t, f);
        CHECK(n <= last);
        last = n;
    }
    // A hook (65B's moves join this way): called with the share.
    double seen = -1;
    st::addStrengthHook("test65f", [&seen](Json& s, double v) {
        if (s.get("_test65f")) seen = v;
    });
    Json marked = full;
    marked.set("_test65f", Json::boolean(true));
    st::atStrength(marked, 0.3);
    CHECK(std::fabs(seen - 0.3) < 1e-9);
    st::addStrengthHook("test65f", nullptr);
    // 65B's moves: the first ones kept, in order, as the strength goes down.
    {
        Json withMoves = full;
        Json ops = Json::array();
        for (const char* op : {"wall_plates", "light_slits", "deep_eaves", "folded_roof"}) {
            Json o = Json::object();
            o.set("op", Json::string(op));
            ops.items.push_back(o);
        }
        Json mv = Json::object();
        mv.set("ops", ops);
        withMoves.set("moves", mv);
        auto movesAt = [&](double s) {
            const Json r = st::atStrength(withMoves, s);
            const Json* m = r.get("moves");
            const Json* l = m ? m->get("ops") : nullptr;
            std::vector<std::string> out;
            if (l && l->isArray())
                for (const Json& o : l->items) out.push_back(o.str("op"));
            return out;
        };
        CHECK(movesAt(1).size() == 4);
        CHECK((movesAt(0.5) == std::vector<std::string>{"wall_plates", "light_slits"}));
        CHECK(movesAt(0.1).size() == 1 && movesAt(0).empty());
    }
    // Works.
    const auto works = st::worksOf("le-corbusier");
    CHECK(std::find(works.begin(), works.end(), "Villa Savoye") != works.end());
    CHECK(st::worksOf("neutral").empty() && st::worksOf("no-such-style").empty());
    // Composed: the work first, the mix, the strength; the name stays the picked style's.
    st::Composed c;
    c.style = "le-corbusier", c.with = "art-deco", c.weight = 0.3, c.work = "Villa Savoye", c.strength = 0.7;
    Json out;
    std::string why;
    bool tuned = false;
    CHECK(st::compose(c, out, why, &tuned) && tuned);
    CHECK(st::text(out, "about", "name") == st::text(styleOf("le-corbusier"), "about", "name") && out.get("_mix") && out.get("_strength"));
    CHECK(st::composedOptions(c) == "Style=le-corbusier Mix=art-deco:0.30 Work=Villa_Savoye Strength=70");
    st::Composed plainC;
    plainC.style = "le-corbusier";
    CHECK(st::compose(plainC, out, why, &tuned) && !tuned && st::composedOptions(plainC) == "Style=le-corbusier");
    c.work = "Not A Work";
    CHECK(!st::compose(c, out, why) && contains(why, "Villa Savoye"));
    // The command takes the same options.
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    dn::CommandRunner run{doc};
    std::string said;
    run.onMessage([&said](const std::string& m) { said += m + "\n"; });
    const ON_3dPoint corners[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(30, 0, 0), ON_3dPoint(30, 18, 0), ON_3dPoint(0, 18, 0),
                                   ON_3dPoint(0, 0, 12), ON_3dPoint(30, 0, 12), ON_3dPoint(30, 18, 12), ON_3dPoint(0, 18, 12)};
    std::unique_ptr<ON_Brep> b(ON_BrepBox(corners));
    doc.setSelection({doc.add(*b)});
    run.start("ArchStyle", "Style=le-corbusier Mix=art-deco:0.3 Work=Villa_Savoye Strength=70");
    CHECK(!run.active() && contains(said, "1 building"));
    said.clear();
    run.start("ArchStyle", "Strength=140");
    CHECK(contains(said, "Strength is 0 to 100"));
    run.input(dn::Input::escape());
    // Kept as my style: a new id, the composed layers, the user's folder.
    c.work = "Villa Savoye";
    CHECK(st::compose(c, out, why));
    Json own;
    CHECK(st::asOwnStyle(out, "My Corbu Deco", own, why));
    CHECK(own.str("id") == "my-corbu-deco" && st::text(own, "about", "name") == "My Corbu Deco" && !own.get("parent") && !own.get("_chain"));
    CHECK(st::validate(own).empty());
    Json own2;
    CHECK(st::asOwnStyle(out, "art deco", own2, why) && own2.str("id") == "my-art-deco");  // a library id is never taken
}

// The node: Architectural Style's Work lists the works of the style on its Style input; Strength works there too.
TEST(arch65f_node_work_follows_style)
{
    dn::nodes::Graph g;
    const dn::nodes::NodeId n = g.add("arch.style");
    const dn::nodes::NodeKind* k = g.kindOf(n);
    CHECK(k != nullptr);
    if (!k) return;
    const int wi = k->inputIndex("Work"), si = k->inputIndex("Strength");
    CHECK(wi >= 0 && si == 3 && k->inputs[size_t(wi)].hasChoices() && k->inputs[size_t(wi)].choicesFrom);
    auto worksListed = [&] {
        std::vector<std::string> out;
        for (const auto& [v, label] : dn::nodes::portChoices(g, n, k->inputs[size_t(wi)])) out.push_back(v);
        return out;
    };
    auto l = worksListed();
    CHECK(l.size() == 1 && l[0].empty());  // neutral: no works, only "(no work)"
    CHECK(g.setValue(n, "Style", {dn::nodes::Value::text("tadao-ando")}));
    l = worksListed();
    CHECK(l.size() >= 4 && std::find(l.begin(), l.end(), "Church of the Light") != l.end());
    CHECK(g.setValue(n, "Style", {dn::nodes::Value::text("le-corbusier")}));
    l = worksListed();
    CHECK(std::find(l.begin(), l.end(), "Villa Savoye") != l.end() && std::find(l.begin(), l.end(), "Church of the Light") == l.end());
    // Through a link: the Style input fed by another node (once it has run).
    {
        dn::nodes::Graph g2;
        const dn::nodes::NodeId t = g2.add("text.concat");
        const dn::nodes::NodeId s2 = g2.add("arch.style");
        CHECK(t && s2);
        CHECK(g2.setValue(t, "A", {dn::nodes::Value::text("tadao-")}) && g2.setValue(t, "B", {dn::nodes::Value::text("ando")}));
        CHECK(g2.connect(t, "Result", s2, "Style"));
        dn::nodes::EvalContext ctx;
        dn::nodes::Evaluator ev(g2);
        ev.runAll(ctx);
        std::vector<std::string> l2;
        for (const auto& [v, label] : dn::nodes::portChoices(g2, s2, g2.kindOf(s2)->inputs[size_t(wi)])) l2.push_back(v);
        CHECK(std::find(l2.begin(), l2.end(), "Church of the Light") != l2.end());
    }
    // The Style input still lists styles (its own choices, as before).
    CHECK(dn::nodes::portChoices(g, n, k->inputs[0]).size() > 200);
    // Strength on the node: the style at that share comes out.
    CHECK(g.setValue(n, "Style", {dn::nodes::Value::text("art-deco")}));
    CHECK(g.setValue(n, "Strength", {dn::nodes::Value::number(50)}));
    dn::nodes::EvalContext ctx;
    {
        dn::nodes::Evaluator ev(g);
        ev.runAll(ctx);
    }
    const auto* s = g.state(n);
    CHECK(s && s->error.empty() && !s->outputs[0].empty());
    if (s && !s->outputs[0].empty()) {
        const auto v = dn::json::parse(dn::nodes::toText(s->outputs[0][0]));
        CHECK(v && std::fabs(v->num("_strength") - 0.5) < 1e-9);
    }
    CHECK(g.setValue(n, "Strength", {dn::nodes::Value::number(150)}));
    {
        dn::nodes::Evaluator ev(g);
        ev.runAll(ctx);
    }
    s = g.state(n);
    CHECK(s && contains(s->error, "Strength is 0 to 100"));
}

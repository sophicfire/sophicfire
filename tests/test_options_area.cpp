// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card OPT-AREA (docs/commands/batch51_light_bim.md, "OPT-AREA 完成"): design options standing on one plot do not eat
// each other's floor area. Every scheme makes its own levels and levels are shared, so before the fix the levels of
// several options interleaved and a floor's storey ended at another option's level a few hundred mm up: whole floors
// counted as low headroom (batch 55: V06 0 m2, V08 2 383 m2, only the last V02 right). Here each option's column of
// options::compare must equal the schedule of a document holding only the shared objects and that option, built the same
// way (FloorsFromMass with each option's own levels; three masses baked into options and cut at once; BuildingFromMass
// as design_loop's keep builds variants; a mass changed and its floors cut again); read_building's mass buildings read
// only the shared objects and the primary option; the comparison image draws an option's building by its masses.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/DesignOptions.h"
#include "core/Document.h"
#include "core/History.h"
#include "core/ToolsFiles.h"
#include "core/arch/ArchObject.h"
#include "core/arch/Floors.h"
#include "core/arch/MassBuilding.h"
#include "core/arch/Schedule.h"
#include "testing.h"

namespace {

namespace op = dn::options;
namespace sc = dn::arch::schedule;

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double t) { return std::abs(a - b) <= t; }
bool verbose() { return std::getenv("DNOPTAREA_VERBOSE") != nullptr; }

std::unique_ptr<ON_Brep> boxBrep(double x0, double y0, double z0, double x1, double y1, double z1)
{
    const ON_3dPoint c[8] = {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0), P(x0, y0, z1), P(x1, y0, z1), P(x1, y1, z1), P(x0, y1, z1)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    Session()
    {
        run.onMessage([this](const std::string& s) { said.push_back(s); });
        player.onMessage([this](const std::string& s) { said.push_back(s); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
        dn::setHistoryMessages([this](const std::string& s) { said.push_back(s); });
        said.clear();
    }
    ~Session() { dn::setHistoryMessages(nullptr); }
    std::string line(const std::string& text)
    {
        const size_t from = said.size();
        player.play(dn::commandFileLines(text), "test");
        std::string out;
        for (size_t i = from; i < said.size(); ++i) out += said[i] + "\n";
        if (verbose()) std::printf("> %s\n%s", text.c_str(), out.c_str()), std::fflush(stdout);
        return out;
    }
    dn::ObjectId box(double x0, double y0, double z0, double x1, double y1, double z1)
    {
        doc.beginUndo("add");
        const dn::ObjectId id = doc.add(*boxBrep(x0, y0, z0, x1, y1, z1), -1);
        doc.endUndo();
        return id;
    }
    template <class F>
    void step(const char* name, F f)
    {
        doc.beginUndo(name);
        f();
        doc.endUndo();
    }
};

// The three towers on the podium (mm): overlapping in plan, of different heights and storeys.
struct Tower {
    const char* option;
    double x0, y0, x1, y1, top, storey;
    int count;
};
const Tower kTowers[3] = {
    {"A", 4000, 4000, 30000, 22000, 9000 + 36000, 3600, 10},
    {"B", 10000, 6000, 36000, 26000, 9000 + 45500, 3500, 13},
    {"C", 2000, 10000, 26000, 30000, 9000 + 52000, 3250, 16},
};

void podium(Session& s)
{
    const dn::ObjectId p = s.box(0, 0, 0, 40000, 32000, 9000);
    s.doc.setSelection({p});
    s.line("FloorsFromMass Levels=New Ground=0 First=4500 Typical=4500 Count=2 Cut=1200 Headroom=2200 Thickness=200 Enter");
}

std::string towerFloors(const Tower& t)
{
    char b[200];
    std::snprintf(b, sizeof b, "FloorsFromMass Levels=New Ground=9000 First=%g Typical=%g Count=%d Cut=1200 Headroom=2200 Thickness=200 Enter",
                  t.storey, t.storey, t.count);
    return b;
}

// FloorsFromMass Levels=New Ground=0 First=4500 Typical=3500 Count=17 on these masses.
dn::arch::floors::Request cutAll(const std::vector<dn::ObjectId>& masses)
{
    dn::arch::floors::Request r;
    r.masses = masses;
    r.makeLevels = true;
    r.ground = 0, r.first = 4500, r.typical = 3500, r.count = 17;
    r.cut.cut = 1200, r.cut.headroom = 2200, r.cut.thickness = 200;
    r.slabThickness = 200;
    return r;
}

// The reference: the shared podium and one tower, no options.
sc::Table reference(const Tower& t)
{
    Session r;
    podium(r);
    const dn::ObjectId id = r.box(t.x0, t.y0, 9000, t.x1, t.y1, t.top);
    r.doc.setSelection({id});
    r.line(towerFloors(t));
    return sc::compute(r.doc);
}

// Each column against its reference: floor area, low headroom, floors, footprint.
void checkColumns(const op::Table& t, const std::vector<sc::Table>& refs, const char* what)
{
    CHECK(t.columns.size() == refs.size());
    for (size_t i = 0; i < t.columns.size() && i < refs.size(); ++i) {
        const op::Column& c = t.columns[i];
        const sc::Table& r = refs[i];
        if (verbose())
            std::printf("%s %s: %.1f m2 (ref %.1f), low %.1f (ref %.1f), %d floors (ref %zu), footprint %.1f (ref %.1f)\n", what,
                        c.option.c_str(), c.floorArea, r.gfa, c.lowArea, r.low, c.floors, r.floors.size(), c.footprint, r.footprint);
        CHECK(near(c.floorArea, r.gfa, 0.5));
        CHECK(near(c.lowArea, r.low, 0.5));
        CHECK(c.floors == int(r.floors.size()));
        CHECK(near(c.footprint, r.footprint, 0.5));
    }
}

}  // namespace

TEST(options_51c_area_own_levels_per_option)
{
    // The AI's way (and the batch 55 failure): work in each option and cut its tower on its own new levels.
    Session s;
    podium(s);
    s.step("group", [&] { op::createGroup(s.doc, "Tower", {"A", "B", "C"}); });
    for (const Tower& t : kTowers) {
        s.step("work", [&] { op::workIn(s.doc, "Tower", t.option); });
        const dn::ObjectId id = s.box(t.x0, t.y0, 9000, t.x1, t.y1, t.top);
        s.doc.setSelection({id});
        s.line(towerFloors(t));
    }
    s.step("switch", [&] { op::setPrimary(s.doc, "Tower", "A"); });
    std::vector<sc::Table> refs;
    for (const Tower& t : kTowers) refs.push_back(reference(t));
    // 2 podium floors + the tower's, all full height: nothing low.
    CHECK(refs[0].floors.size() == 12 && refs[1].floors.size() == 15 && refs[2].floors.size() == 18);
    CHECK(refs[0].low < 1 && refs[1].low < 1 && refs[2].low < 1);
    const op::Table t = op::compare(s.doc, "Tower");
    if (verbose()) std::printf("%s", op::tableText(t).c_str());
    checkColumns(t, refs, "own levels");
    // The primary's column is what the Schedule panel shows.
    CHECK(near(sc::compute(s.doc).gfa, t.columns[0].floorArea, 1e-6));
    // Every option's floors are in its option; no floor of one option counts for another.
    for (const Tower& tw : kTowers) {
        const auto filter = op::optionFilter(s.doc, "Tower", tw.option);
        int foreign = 0;
        for (const auto& f : dn::arch::floors::floorAreas(s.doc, filter)) foreign += f.counted <= 0;
        CHECK(foreign == 0);
    }

    // A tower made wider: its floors are cut again (the step's update), the others keep their numbers.
    const Tower& b = kTowers[1];
    const op::Table before = t;
    s.step("wider", [&] {
        dn::ObjectId bid = 0;
        for (dn::ObjectId id : op::members(s.doc, "Tower", "B"))
            if (const dn::Object* o = s.doc.find(id); o && ON_Brep::Cast(o->geometry.get()) && !dn::arch::isArch(*o)) bid = id;
        CHECK(bid != 0);
        if (bid) s.doc.replace(bid, *boxBrep(b.x0, b.y0, 9000, b.x1 + 6000, b.y1, b.top));
    });
    const op::Table after = op::compare(s.doc, "Tower");
    if (verbose()) std::printf("%s", op::tableText(after).c_str());
    CHECK(after.columns[1].floorArea > before.columns[1].floorArea + 1000);
    CHECK(near(after.columns[0].floorArea, before.columns[0].floorArea, 0.5));
    CHECK(near(after.columns[2].floorArea, before.columns[2].floorArea, 0.5));
    Tower wider = b;
    wider.x1 += 6000;
    checkColumns({after.group, {after.columns[1]}, {}}, {reference(wider)}, "B wider");
}

TEST(options_51c_area_baked_masses_cut_together)
{
    // A Wedge's variants baked into options, then FloorsFromMass on all of them and the podium at once: each option is
    // cut with the shared podium alone (never the three towers in one union), and its floors go into its option.
    Session s;
    const dn::ObjectId pod = s.box(0, 0, 0, 40000, 32000, 9000);
    std::vector<dn::ObjectId> ids{pod};
    s.step("bake", [&] {
        for (const Tower& t : kTowers) {
            std::vector<std::shared_ptr<const ON_Geometry>> g{std::shared_ptr<const ON_Geometry>(boxBrep(t.x0, t.y0, 9000, t.x1, t.y1, t.top).release())};
            for (dn::ObjectId id : op::bake(s.doc, "Variants", t.option, g, "baked")) ids.push_back(id);
        }
    });
    CHECK(ids.size() == 4);
    // (Hidden options cannot be selected in the view: FloorsFromMass's core is given them, as a node or the AI would.)
    s.step("floors", [&] { CHECK(dn::arch::floors::makeFloors(s.doc, cutAll(ids)).ok); });
    std::vector<sc::Table> refs;
    for (const Tower& t : kTowers) {
        Session r;
        const dn::ObjectId p = r.box(0, 0, 0, 40000, 32000, 9000);
        const dn::ObjectId id = r.box(t.x0, t.y0, 9000, t.x1, t.y1, t.top);
        r.step("floors", [&] { CHECK(dn::arch::floors::makeFloors(r.doc, cutAll({p, id})).ok); });
        refs.push_back(sc::compute(r.doc));
    }
    const op::Table t = op::compare(s.doc, "Variants");
    if (verbose()) std::printf("%s", op::tableText(t).c_str());
    checkColumns(t, refs, "baked");
    // No floor is shared between the options (the podium's floors are each option's: cut with its tower).
    int shared = 0;
    const auto where = op::whereFn(s.doc);
    for (const auto& f : dn::arch::floors::floorAreas(s.doc, nullptr))
        if (const dn::Object* o = s.doc.find(f.slab); o && where && where(*o).shared()) ++shared;
    CHECK(shared == 0);
}

TEST(options_51c_area_buildings_from_mass_as_design_loop_keeps)
{
    // design_loop op=keep: one undo step, work in each option and build the variant (a mass and BuildingFromMass on it,
    // each with its own levels), the first primary. Metres, as intent op=mass makes them.
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    namespace mb = dn::arch::massbuilding;
    auto site = [](dn::Document& d) {
        d.beginUndo("site");
        const dn::ObjectId id = d.add(*boxBrep(-10, -10, -0.2, 60, 50, 0), -1);
        d.endUndo();
        return id;
    };
    struct V {
        const char* option;
        double x0, y0, x1, y1, h;
        int storeys;
    };
    const V vs[3] = {{"V06", 0, 0, 36, 24, 33, 10}, {"V08", 6, 4, 40, 30, 45.5, 13}, {"V02", 2, 8, 30, 36, 60, 18}};
    auto build = [&](dn::Document& d, const V& v) {
        const dn::ObjectId m = d.add(*boxBrep(v.x0, v.y0, 0, v.x1, v.y1, v.h), -1);
        mb::Options mo;
        mo.storeys = v.storeys;
        mo.structure = "none";
        mo.facade = "windows";
        return mb::make(d, {m}, mo).ok;
    };
    site(doc);
    doc.beginUndo("design loop keep");
    op::createGroup(doc, "Loop", {"V06", "V08", "V02"});
    for (const V& v : vs) {
        op::workIn(doc, "Loop", v.option);
        CHECK(build(doc, v));
    }
    op::setPrimary(doc, "Loop", "V06");
    doc.endUndo();
    std::vector<sc::Table> refs;
    for (const V& v : vs) {
        dn::Document r;
        r.setUnits(ON::LengthUnitSystem::Meters);
        site(r);
        r.beginUndo("variant");
        CHECK(build(r, v));
        r.endUndo();
        refs.push_back(sc::compute(r));
    }
    const op::Table t = op::compare(doc, "Loop");
    if (verbose()) std::printf("%s", op::tableText(t).c_str());
    for (const auto& r : refs) CHECK(r.gfa > 5000);
    checkColumns(t, refs, "design loop");
    CHECK(near(sc::compute(doc).gfa, t.columns[0].floorArea, 1e-6));
    // read_building's mass buildings: the primary's only (and the option asked for).
    const dn::Info all = mb::reading(doc), primary = mb::reading(doc, op::modelFilter(doc)), v02 = mb::reading(doc, op::optionFilter(doc, "Loop", "V02"));
    if (verbose()) std::printf("mass buildings: %zu all, %zu primary, %zu V02\n", all.list.size(), primary.list.size(), v02.list.size());
    CHECK(all.list.size() == 3 && primary.list.size() == 1 && v02.list.size() == 1);
    // The comparison image: each option drawn by its mass (one object of its own a tile), not its window frames.
    const dn::DiagramRequest req = op::comparisonRequest(doc, "Loop");
    CHECK(req.steps.size() == 3);
    for (const auto& st : req.steps) {
        int own = 0;
        for (const auto& d : st.objects) own += d.role != "context";
        CHECK(own == 1);
    }
    // Accepting V08: the other schemes' levels go with them (left empty they would be the next level over V08's
    // floors); V08's numbers stay those of its column.
    auto levels = [&] {
        int n = 0;
        for (const auto& o : doc.objects()) n += dn::arch::kindOf(o) == dn::arch::Kind::Level;
        return n;
    };
    const int levelsBefore = levels();
    doc.beginUndo("accept");
    CHECK(op::accept(doc, "Loop", "V08").ok);
    doc.endUndo();
    CHECK(levels() == levelsBefore - vs[0].storeys - vs[2].storeys);
    CHECK(near(sc::compute(doc).gfa, refs[1].gfa, 0.5) && near(sc::compute(doc).low, refs[1].low, 0.5));
}

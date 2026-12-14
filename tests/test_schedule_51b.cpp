// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 51B (docs/commands/batch51_light_bim.md, "51B 实时明细表"): the live area schedule. A box cut into floors gives
// GFA, FAR and coverage on a picked site; targets kept in the file pass or say by how much they are missed; a millimetre
// and a metre model give the same numbers; rooms' uses and programme plates give shares; the footprint is the plan's
// union; the site is found (named Site, the lot) or reported gone; a change of the mass says what changed; CSV, JSON and
// the card (51D's entry point) carry the same table.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Diagram.h"
#include "core/Document.h"
#include "core/History.h"
#include "core/NamedItems.h"
#include "core/Sketch1001.h"
#include "core/SketchModel.h"
#include "core/ToolsFiles.h"
#include "core/arch/ArchObject.h"
#include "core/arch/Floors.h"
#include "core/arch/Schedule.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace {

namespace sc = dn::arch::schedule;

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
bool near(double a, double b, double t) { return std::abs(a - b) <= t; }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    explicit Session(ON::LengthUnitSystem units = ON::LengthUnitSystem::Millimeters)
    {
        doc.setUnits(units);
        run.onMessage([this](const std::string& s) { said.push_back(s); });
        player.onMessage([this](const std::string& s) { said.push_back(s); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
        dn::setHistoryMessages([this](const std::string& s) { said.push_back(s); });
        // FloorsFromMass's remembered options as they start, in this model's units.
        const double k = ON::UnitScale(ON::LengthUnitSystem::Millimeters, units);
        char buf[256];
        std::snprintf(buf, sizeof buf, "FloorsFromMass First=%g Typical=%g Cut=%g Headroom=%g Thickness=%g Rooms=No Escape", 4500 * k, 3600 * k,
                      1200 * k, 2200 * k, 200 * k);
        player.play(dn::commandFileLines(buf), "reset");
        said.clear();
    }
    ~Session()
    {
        // The options back as other tests expect them (millimetres).
        player.play(dn::commandFileLines("FloorsFromMass First=4500 Typical=3600 Cut=1200 Headroom=2200 Thickness=200 Rooms=No Escape"), "reset");
        dn::setHistoryMessages(nullptr);
    }
    std::string line(const std::string& text)
    {
        const size_t from = said.size();
        player.play(dn::commandFileLines(text), "test");
        std::string out;
        for (size_t i = from; i < said.size(); ++i) out += said[i] + "\n";
        if (std::getenv("DN51B_VERBOSE")) std::printf("> %s\n%s", text.c_str(), out.c_str()), std::fflush(stdout);
        return out;
    }
    dn::ObjectId add(const ON_Geometry& g, const std::string& name = {}, const std::string& role = {})
    {
        doc.beginUndo("add");
        const dn::ObjectId id = doc.add(g);
        if (!name.empty()) doc.setObjectName(id, name);
        if (!role.empty()) doc.setObjectUserStrings(id, {{"Diagram.Role", role}});
        doc.endUndo();
        return id;
    }
    std::string keyOf(dn::ObjectId id) const { return dn::arch::key(doc.find(id)->uuid); }
};

std::unique_ptr<ON_Brep> box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    const ON_3dPoint c[8] = {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0), P(x0, y0, z1), P(x1, y0, z1), P(x1, y1, z1), P(x0, y1, z1)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}

ON_PolylineCurve rect(double x0, double y0, double x1, double y1, double z = 0)
{
    ON_Polyline pl;
    for (const auto& p : {P(x0, y0, z), P(x1, y0, z), P(x1, y1, z), P(x0, y1, z), P(x0, y0, z)}) pl.Append(p);
    return ON_PolylineCurve(pl);
}

const sc::Check* checkOf(const sc::Table& t, const std::string& id)
{
    for (const auto& c : t.checks)
        if (c.id == id) return &c;
    return nullptr;
}

// A 30 x 20 x 40 m box cut into floors (11 of 600 m2), in the model's units (k: units in a millimetre).
void boxFloors(Session& s, double k)
{
    const auto b = box(0, 0, 0, 30000 * k, 20000 * k, 40000 * k);
    const dn::ObjectId id = s.add(*b, "Tower");
    s.doc.setSelection({id});
    s.line("FloorsFromMass");
}

}  // namespace

TEST(schedule_51b_box_far_coverage_targets)
{
    Session s;
    boxFloors(s, 1);
    sc::Table t = sc::compute(s.doc);
    CHECK(t.floors.size() == 11);
    CHECK(near(t.gfa, 6600, 0.5));
    CHECK(near(t.low, 0, 1e-6));
    CHECK(near(t.footprint, 600, 0.5));
    CHECK(!t.site && !t.far && !t.coverage);
    CHECK(t.floors.size() > 1 && t.floors[0].label == "1F" && t.floors[0].source == "mass" && near(t.floors[0].m2, 600, 0.1));
    CHECK(t.largest() && near(t.largest()->m2, 600, 0.1));

    // A site of 60 x 50 m picked: FAR 2.2, coverage 20 %.
    const dn::ObjectId site = s.add(rect(-15000, -15000, 45000, 35000), "Lot 7");
    sc::Settings st;
    st.site = s.keyOf(site);
    st.targets.far.hi = 2.0;
    st.targets.coverage.hi = 40;
    st.targets.floor.hi = 500;
    st.targets.gfa.lo = 5000;
    sc::setSettings(s.doc, st);
    CHECK(sc::settingsOf(s.doc) == st);
    t = sc::compute(s.doc);
    CHECK(t.site && near(*t.site, 3000, 0.01));
    CHECK(t.siteName == "Lot 7" && !t.siteAuto && t.siteId == site);
    CHECK(t.far && near(*t.far, 2.2, 1e-3));
    CHECK(t.coverage && near(*t.coverage, 20, 0.05));
    const sc::Check* far = checkOf(t, "far");
    CHECK(far && !far->ok && near(far->over, 0.2, 1e-3));
    CHECK(far && has(far->text, "FAR 2.20 over 2.00 by 0.20"));
    const sc::Check* cov = checkOf(t, "coverage");
    CHECK(cov && cov->ok && has(cov->text, "within"));
    const sc::Check* fl = checkOf(t, "floor");
    CHECK(fl && !fl->ok && near(fl->over, 100, 0.5) && has(fl->where, "1F") && has(fl->text, "11 floors over 500"));
    const sc::Check* gfa = checkOf(t, "gfa");
    CHECK(gfa && gfa->ok);
    CHECK(t.failing == 2);

    // Kept in the file as document text; undo takes them back.
    bool found = false;
    const std::string text = dn::documentTextValue(s.doc, sc::kKey, &found);
    CHECK(found && has(text, "\"far\"") && has(text, "\"site\""));
    st.targets.far.hi = 2.5;
    st.targets.floor.hi = 2000;
    sc::setSettings(s.doc, st, "Schedule targets");
    t = sc::compute(s.doc);
    CHECK(t.failing == 0);
    s.doc.undo();
    t = sc::compute(s.doc);
    CHECK(t.failing == 2);
}

TEST(schedule_51b_metre_model_same_numbers)
{
    Session mm;
    boxFloors(mm, 1);
    Session m(ON::LengthUnitSystem::Meters);
    boxFloors(m, 0.001);
    const auto a = sc::compute(mm.doc), b = sc::compute(m.doc);
    CHECK(a.floors.size() == b.floors.size());
    CHECK(near(a.gfa, b.gfa, 0.01));
    CHECK(near(a.footprint, b.footprint, 0.01));
    CHECK(b.units == "m" && a.units == "mm");
    for (size_t i = 0; i < std::min(a.floors.size(), b.floors.size()); ++i) CHECK(near(a.floors[i].m2, b.floors[i].m2, 0.01));
    // The same site in each.
    mm.add(rect(0, 0, 60000, 50000), "Site");
    m.add(rect(0, 0, 60, 50), "Site");
    const auto c = sc::compute(mm.doc), d = sc::compute(m.doc);
    CHECK(c.siteAuto && d.siteAuto);
    CHECK(c.far && d.far && near(*c.far, *d.far, 1e-6) && near(*c.far, 2.2, 1e-3));
    CHECK(sc::csv(c) == sc::csv(d) || has(sc::csv(d), "FAR,2.200"));
}

TEST(schedule_51b_rooms_and_plates_give_uses)
{
    Session s;
    const auto b = box(0, 0, 0, 30000, 20000, 12000);
    const dn::ObjectId id = s.add(*b);
    s.doc.setSelection({id});
    s.line("FloorsFromMass Rooms=Yes Use=residential Count=2 Levels=New");
    auto t = sc::compute(s.doc);
    CHECK(t.floors.size() == 2);
    CHECK(t.uses.size() == 1 && !t.uses.empty() && t.uses[0].key == "res" && near(t.uses[0].share, 100, 0.5));
    CHECK(near(t.unassigned, 0, 1));

    // Two retail plates (a programme role) above, one 10 x 10 m and one shifted 5 m: the footprint is the union.
    auto plate = [](double x0, double y0, double x1, double y1, double z) { return box(x0, y0, z - 200, x1, y1, z); };
    s.add(*plate(40000, 0, 50000, 10000, 3000), "Building 2 / 1F / floor", "program:com");
    s.add(*plate(45000, 0, 55000, 10000, 6000), "Building 2 / 2F / floor", "program:com");
    t = sc::compute(s.doc);
    CHECK(near(t.gfa, 1200 + 200, 2));
    double com = 0;
    for (const auto& u : t.uses)
        if (u.key == "com") com = u.share;
    CHECK(near(com, 100 * 200 / 1400.0, 0.2));
    CHECK(near(t.footprint, 600 + 150, 1));
    bool plates = false;
    for (const auto& f : t.floors) plates = plates || (f.source == "plates" && f.label == "1F" && near(f.m2, 100, 0.1));
    CHECK(plates);

    // A share target: housing 60-70 % (written as "residential").
    sc::Settings st;
    std::string why;
    CHECK(sc::parseSettings(*dn::json::parse(R"({"targets": {"uses": {"residential": [60, 70]}}})"), st, &why));
    CHECK(st.targets.uses.size() == 1 && st.targets.uses[0].first == "res");
    sc::setSettings(s.doc, st);
    t = sc::compute(s.doc);
    const sc::Check* c = checkOf(t, "use:res");
    CHECK(c && !c->ok && c->over > 0 && has(c->text, "Housing share 85.7 % over 70.0 % by 15.7"));
}

TEST(schedule_51b_settings_and_words)
{
    sc::Settings s;
    std::string why;
    CHECK(sc::parseSettings(*dn::json::parse(R"({"site": "abc", "targets": {"far": 2.5, "coverage": [null, 40], "gfa": {"min": 1000}, "floor": {"max": 2000}}})"), s, &why));
    CHECK(s.site == "abc" && s.targets.far.hi == 2.5 && !s.targets.far.lo && s.targets.coverage.hi == 40 && s.targets.gfa.lo == 1000 && s.targets.floor.hi == 2000);
    sc::Settings back;
    CHECK(sc::parseSettings(sc::settingsJson(s), back) && back == s);
    CHECK(!sc::parseSettings(*dn::json::parse(R"({"targets": {"height": 50}})"), s, &why) && has(why, "no such target"));
    CHECK(!sc::parseSettings(*dn::json::parse(R"({"targets": {"far": [3, 2]}})"), s, &why) && has(why, "min not over max"));
    CHECK(sc::useKey("Residential") == "res" && sc::useKey("住宅") == "res" && sc::useKey("office") == "off" && sc::useKey("Shop") == "com" &&
          sc::useKey("parking") == "trn" && sc::useKey("lobby") == "pub" && sc::useKey("Studio") == "studio");
    CHECK(sc::useLabel("res") == "Housing" && sc::useLabel("res", true) == "住宅" && sc::useLabel("studio") == "Studio");
    CHECK(sc::areaText(12480.4) == "12,480" && sc::farText(2.304) == "2.30" && sc::percentText(38.44) == "38.4");
}

TEST(schedule_51b_site_found_and_gone)
{
    Session s;
    boxFloors(s, 1);
    // Two lots: which one is the site is not guessed.
    const dn::ObjectId a = s.add(rect(-10000, -10000, 40000, 30000), "", "lot");
    const dn::ObjectId b = s.add(rect(100000, 0, 140000, 30000), "", "lot");
    auto t = sc::compute(s.doc);
    CHECK(!t.site && !t.notes.empty() && has(t.notes[0], "pick one"));
    s.doc.beginUndo("del");
    s.doc.remove(b);
    s.doc.endUndo();
    t = sc::compute(s.doc);
    CHECK(t.site && t.siteAuto && near(*t.site, 2000, 0.01) && near(*t.far, 3.3, 1e-3));
    // Picked, then deleted: said, not guessed again.
    sc::Settings st;
    st.site = s.keyOf(a);
    sc::setSettings(s.doc, st);
    s.doc.beginUndo("del");
    s.doc.remove(a);
    s.doc.endUndo();
    t = sc::compute(s.doc);
    CHECK(!t.site && t.siteGone && !t.notes.empty() && has(t.notes[0], "no longer"));
}

TEST(schedule_51b_changes_said)
{
    Session s;
    boxFloors(s, 1);
    const auto before = sc::compute(s.doc);
    // The mass made narrower (30 -> 15 m wide): every floor halves at the step's end.
    dn::ObjectId mass = 0;
    for (const auto& o : s.doc.objects())
        if (o.name == "Tower") mass = o.id;
    s.doc.beginUndo("narrow");
    s.doc.replace(mass, *box(0, 0, 0, 15000, 20000, 40000));
    s.doc.endUndo();
    const auto after = sc::compute(s.doc);
    CHECK(near(after.gfa, 3300, 0.5));
    const auto ch = sc::changes(before, after);
    bool gfa = false, floor = false, far = false;
    for (const auto& c : ch) {
        gfa = gfa || (c.key == "gfa" && has(c.text, "−3,300 m²"));
        floor = floor || (c.key == "floor:3F" && near(c.after - c.before, -300, 0.5));
        far = far || c.key == "far";
    }
    CHECK(gfa && floor && !far);
    CHECK(sc::changes(after, after).empty());
}

TEST(schedule_51b_json_csv_card)
{
    Session s;
    boxFloors(s, 1);
    const dn::ObjectId site = s.add(rect(-15000, -15000, 45000, 35000));
    sc::Settings st;
    st.site = s.keyOf(site);
    st.targets.far.hi = 2.0;
    sc::setSettings(s.doc, st);
    const auto t = sc::compute(s.doc);
    const auto j = sc::toJson(t);
    CHECK(near(j.num("gfa_m2"), 6600, 0.5) && near(j.num("far"), 2.2, 1e-3) && near(j.num("failing"), 1, 0));
    const auto* checks = j.get("checks");
    CHECK(checks && checks->items.size() == 1 && near(checks->items[0].num("over_by"), 0.2, 1e-3));
    CHECK(j.get("floors") && j.get("floors")->items.size() == 11);
    const std::string c = sc::csv(t);
    CHECK(has(c, "item,value,unit,target,status\n") && has(c, "FAR,2.200,,<=2,over by 0.20") && has(c, "\nfloor,elevation_m,area_m2"));
    CHECK(has(c, "\n11F,") && has(c, "\n1F,0.000,600.00,0.00,1,mass"));

    // The card: the grammar's colours, red only for what is over, and an SVG of its own.
    const dn::DiagramStyle& style = dn::diagramStyle();
    sc::CardOptions o;
    o.width = 320;
    auto card = sc::card(t, style, o);
    bool farRed = false, gfaInk = false, more = false;
    for (const auto& it : card.tile.items) {
        if (it.kind != dn::DiagramItem::Kind::Text) continue;
        if (it.text == "2.20") farRed = it.fillColor == style.color("op");
        if (it.text == "6,600") gfaInk = it.fillColor == style.color("ink");
        more = more || has(it.text, "Show all");
    }
    CHECK(farRed && gfaInk && !more);
    CHECK(card.height > 300 && card.tile.items.size() > 40);
    o.panel = true;
    card = sc::card(t, style, o);
    bool hotMore = false;
    for (const auto& [k, b] : card.hot) hotMore = hotMore || k == "more";
    CHECK(hotMore);
    o.panel = false;
    o.all = true;
    o.zh = true;
    const auto sheet = sc::cardSheet(t, style, o);
    const std::string svg = dn::diagramSvg(sheet);
    CHECK(has(svg, "<svg") && has(svg, "总建筑面积") && has(svg, "容积率") && has(svg, "11F"));
    // A flash: the changed row washed in red, its change beside it.
    sc::CardOptions f;
    f.flash["gfa"] = sc::Flash{1, "+320 m²", 1};
    const auto fl = sc::card(t, style, f);
    bool wash = false, delta = false;
    for (const auto& it : fl.tile.items) {
        wash = wash || it.layer == "flash";
        delta = delta || it.text == "+320 m²";
    }
    CHECK(wash && delta);
}

TEST(schedule_51b_empty_model)
{
    Session s;
    const auto t = sc::compute(s.doc);
    CHECK(t.floors.empty() && t.gfa == 0 && t.failing == 0);
    const auto card = sc::card(t, dn::diagramStyle(), sc::CardOptions{});
    bool said = false;
    for (const auto& it : card.tile.items) said = said || has(it.text, "No floors yet");
    CHECK(said);
}

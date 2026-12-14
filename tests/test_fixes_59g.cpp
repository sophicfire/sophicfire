// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 59G (docs/commands/batch59_curved_architecture.md "59G 打分后补修"): the fixes after scoring 59E-2:
//   - BuildingFromMass on a closed FlowLoft solid of arched sections (it said "no plan at its foot");
//   - one cell of a pixel block given: the whole block one building;
//   - read_building's mass_buildings (storeys, areas, facade, roof) for BuildingFromMass's buildings;
//   - flow's ends= (low at both ends, high in the middle) and 59D2's sweep / peak / cluster said;
//   - check curved: headroom on the building's storeys (not the attic under a sloped roof), not guessed with no
//     building; railings along the whole open edge of a walkable roof; fairness by form.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/FlowForms.h"
#include "core/ModelCheck.h"
#include "core/arch/ArchIntent.h"
#include "core/arch/BuildingForm.h"
#include "core/arch/Floors.h"
#include "core/arch/MassBuilding.h"
#include "core/arch/MassFlow.h"
#include "core/arch/MassPhrase.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace {

namespace ms = dn::arch::mass;
namespace mb = dn::arch::massbuilding;
using Answer = dn::arch::intent::Answer;

bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
bool verbose() { return std::getenv("DN59G_VERBOSE") != nullptr; }
std::string joined(const std::vector<std::string>& v)
{
    std::string s;
    for (const auto& x : v) s += x + "\n";
    return s;
}

Answer intent(dn::Document& doc, const std::string& args)
{
    auto v = dn::json::parse(args);
    CHECK(v.has_value());
    doc.beginUndo("intent mass");
    Answer a = dn::arch::intent::run(doc, "mass", v ? *v : dn::json::Value::object());
    doc.endUndo();
    if (verbose()) std::printf("> %s\n%s%s%s\n", args.c_str(), a.error.empty() ? "" : ("error: " + a.error + "\n").c_str(), joined(a.lines).c_str(), joined(a.notes).c_str());
    return a;
}

const dn::Info* item(const dn::Info& r, const std::string& name)
{
    const dn::Info* rs = r.get("results");
    if (!rs) return nullptr;
    for (const auto& x : rs->list)
        if (const dn::Info* it = x.get("item"); it && it->text == name) return &x;
    return nullptr;
}
bool passOf(const dn::Info* row) { return row && row->get("pass") && row->get("pass")->flag; }
std::string summaryOf(const dn::Info* row) { return row && row->get("summary") ? row->get("summary")->text : std::string("(no row)"); }
double numOf(const dn::Info* row, const char* k) { return row && row->get(k) ? row->get(k)->number : -1; }

int countNamed(const dn::Document& doc, const std::string& part)
{
    int n = 0;
    for (const auto& o : doc.objects()) n += o.name.find(part) != std::string::npos ? 1 : 0;
    return n;
}

}  // namespace

TEST(fixes_59g_flowloft_mass)
{
    // Scoring 59E-2's cultural centre: five arched sections across a 60 m long plan (closed: the arch and its foot
    // line), low at the ends and 18 m in the middle, lofted and capped by FlowLoft; BuildingFromMass refused it.
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Millimeters);
    const double xs[5] = {0, 15000, 30000, 45000, 60000}, hs[5] = {8000, 15000, 18000, 15000, 7000}, ws[5] = {24000, 32000, 34000, 30000, 21000};
    const double cy[5] = {14500, 18500, 18000, 18000, 21500};
    std::vector<std::unique_ptr<ON_PolylineCurve>> secs;
    std::vector<const ON_Curve*> cs;
    for (int i = 0; i < 5; ++i) {
        ON_Polyline pl;
        const int n = 24;
        for (int k = 0; k <= n; ++k) {
            const double a = ON_PI * k / n;
            pl.Append(ON_3dPoint(xs[i], cy[i] + 0.5 * ws[i] * std::cos(a), hs[i] * std::sin(a)));
        }
        pl.Append(pl[0]);
        secs.push_back(std::make_unique<ON_PolylineCurve>(pl));
        cs.push_back(secs.back().get());
    }
    dn::flow::FlowLoftOptions fo;
    fo.cap = true;
    fo.keepOrder = true;
    auto L = dn::flow::flowLoft(cs, fo, doc.absoluteTolerance());
    CHECK(L.brep != nullptr && L.capped);
    if (!L.brep) return void(std::printf("    flowLoft: %s\n", L.error.c_str()));
    CHECK(L.brep->IsSolid());
    doc.beginUndo("add");
    const dn::ObjectId mass = doc.add(*L.brep);
    doc.endUndo();
    // Its box is its own (not its control net's, 11 m under its foot) and its foot is cut.
    const auto foot = dn::arch::floors::sectionAt({L.brep.get()}, 500, doc.absoluteTolerance());
    CHECK(!foot.empty() && foot[0].area() > 1500e6);
    CHECK(dn::arch::building::form::cutBox(*L.brep).m_min.z > -1000);
    doc.beginUndo("b");
    mb::Options o;
    o.function = "public", o.structure = "none";
    const mb::Result R = mb::make(doc, {mass}, o);
    doc.endUndo();
    if (verbose() || !R.ok) std::printf("  BuildingFromMass: %s%s\n", R.ok ? "" : ("FAILED " + R.why + " ").c_str(), R.said.c_str());
    CHECK(R.ok && R.storeys >= 2 && R.gfa > 1000e6);
    CHECK(countNamed(doc, "Building /") > 15 && R.panels > 100);  // 59F: a public building on a curved mass: a curtain wall
}

TEST(fixes_59g_pixel_block)
{
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Millimeters);
    Answer a = intent(doc, R"({"op": "mass", "ops": "pixel 5000 rule=view/sun/push by=void toward=S push=2500 seed=4", "size": [45000, 15000], "height": 30000, "storey_height": 5000})");
    CHECK(a.ok());
    std::vector<dn::ObjectId> cells;
    for (const auto& o : doc.objects())
        if (o.name.rfind("Mass / cell", 0) == 0) cells.push_back(o.id);
    CHECK(cells.size() > 50);
    if (cells.empty()) return;
    // One cell given: the whole block (tagged by the run) is one building.
    a = intent(doc, R"({"op": "mass", "host": )" + std::to_string(cells[0]) + R"(, "building": true, "function": "residential", "floors": false})");
    CHECK(a.ok() && has(joined(a.lines), "rest of its block"));
    const int slabs = countNamed(doc, "/ slab");
    if (verbose()) std::printf("  slabs %d\n", slabs);
    CHECK(slabs >= 6);
    // A storey's slab spans the block (not one 5 m cell).
    double widest = 0;
    for (const auto& o : doc.objects())
        if (o.name.find("/ slab") != std::string::npos) {
            const ON_BoundingBox b = o.geometry->BoundingBox();
            widest = std::max(widest, b.m_max.x - b.m_min.x);
        }
    CHECK(widest > 30000);
    // Cells made before card 59G (no block tag): the touching cells, cell by cell.
    dn::Document d2;
    d2.setUnits(ON::LengthUnitSystem::Millimeters);
    a = intent(d2, R"({"op": "mass", "ops": "pixel 5000", "size": [20000, 10000], "height": 10000, "storey_height": 5000})");
    CHECK(a.ok());
    std::vector<dn::ObjectId> c2;
    for (const auto& o : d2.objects())
        if (o.name.rfind("Mass / cell", 0) == 0) {
            c2.push_back(o.id);
            d2.setObjectUserStrings(o.id, {});
        }
    int added = 0;
    const auto all = mb::withBlock(d2, {c2.front()}, &added);
    CHECK(all.size() == c2.size() && added == int(c2.size()) - 1);
    // A cell standing apart is not taken in.
    ON_BoundingBox far(ON_3dPoint(90000, 0, 0), ON_3dPoint(95000, 5000, 5000));
    ON_Brep* box = ON_BrepBox(std::vector<ON_3dPoint>{far.Corner(0, 0, 0), far.Corner(1, 0, 0), far.Corner(1, 1, 0), far.Corner(0, 1, 0), far.Corner(0, 0, 1),
                                                     far.Corner(1, 0, 1), far.Corner(1, 1, 1), far.Corner(0, 1, 1)}
                                  .data());
    d2.beginUndo("far");
    const dn::ObjectId lone = d2.add(*box);
    d2.setObjectName(lone, "Mass / cell 9:9:9");
    d2.endUndo();
    delete box;
    CHECK(mb::withBlock(d2, {c2.front()}).size() == c2.size());
}

TEST(fixes_59g_read_building)
{
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Millimeters);
    CHECK(mb::reading(doc).kind == dn::Info::Kind::Null);
    Answer a = intent(doc, R"({"op": "mass", "ops": "round 3000; twist 45", "size": [30000, 30000], "height": 48000, "storeys": 16, "building": true, "function": "residential"})");
    CHECK(a.ok());
    const dn::Info r = mb::reading(doc);
    CHECK(r.kind == dn::Info::Kind::List && r.list.size() == 1);
    if (r.list.empty()) return;
    const dn::Info& b = r.list[0];
    if (verbose()) std::printf("  %s\n", b.json().substr(0, 1500).c_str());
    const dn::Info* st = b.get("storeys");
    CHECK(st && st->list.size() >= 15);
    CHECK(st && !st->list.empty() && st->list[0].get("area_m2") && st->list[0].get("area_m2")->number > 500);
    const dn::Info* f = b.get("facade");
    CHECK(f && f->get("type") && f->get("type")->text == "curtain wall");  // 59F: a twisted mass is a curtain wall
    CHECK(f && f->get("panels") && f->get("panels")->number > 100 && f->get("cold_bent"));
    CHECK(b.get("gfa_m2") && b.get("gfa_m2")->number > 8000);
    CHECK(b.get("floors_51a") != nullptr);
    CHECK(b.get("pieces") && b.get("pieces")->get("glass curtain-flat"));
    // The answer has the curved check's summary already.
    CHECK(has(joined(a.lines), "check curved (already run)") && has(joined(a.lines), "headroom"));
}

TEST(fixes_59g_flow_ends_and_phrases)
{
    // The one-line form with ends=.
    ms::FormSpec f;
    std::string why;
    CHECK(ms::parseFlowForm("flow swell=0.12 ends=0.4 top=0.9", 1000, f, why) && f.ends == 0.4);
    CHECK(has(ms::flowFormText(f, 1000), "ends=0.4"));
    // A 60 x 35 x 18 m flowing mass low at both ends: 40 % up it is still the plan's length, 80 % up much shorter.
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Millimeters);
    Answer a = intent(doc, R"({"op": "mass", "form": "flow swell=0.12 ends=0.4 top=0.9", "size": [60000, 35000], "height": 18000})");
    CHECK(a.ok() && !a.made.empty());
    if (a.made.empty()) return;
    const dn::Object* m = doc.find(a.made[0]);
    CHECK(m != nullptr);
    if (!m) return;
    auto lengthAt = [&](double z) {
        const auto rs = dn::arch::floors::sectionAt({m->geometry.get()}, z, doc.absoluteTolerance());
        double lo = 1e300, hi = -1e300;
        for (const auto& r : rs)
            for (const auto& p : r.outer) lo = std::min(lo, p.x), hi = std::max(hi, p.x);
        return hi - lo;
    };
    const double l30 = lengthAt(0.3 * 18000), l85 = lengthAt(0.85 * 18000);
    if (verbose()) std::printf("  length at 30 %% %.0f, at 85 %% %.0f\n", l30, l85);
    CHECK(l30 > 0.85 * 60000 && l85 < 0.75 * l30);
    // The words: scoring 59E-2's cultural centre read without asking back, flow low at the ends and drifting.
    ms::say::Reading R = ms::say::read("一个流动的文化中心，光顺流动的形体，不是盒子，两头收低，中间鼓起，往一边飘，60 x 35 m，18 m 高", 1000);
    CHECK(R.ask.empty() && has(R.form, "flow") && has(R.form, "ends=0.4") && has(R.form, "sway="));
    R = ms::say::read("a flowing hall, low at both ends and high in the middle", 1000);
    CHECK(R.ask.empty() && has(R.form, "ends=0.4"));
    // 59D2's forms said.
    R = ms::say::read("a swept volume like Hadid", 1000);
    CHECK(R.form.rfind("sweep", 0) == 0 && R.style == "zaha-hadid");
    R = ms::say::read("像哈迪德那样一体的流线体", 1000);
    CHECK(R.form.rfind("sweep", 0) == 0);
    R = ms::say::read("a tower like a mountain", 1000);
    CHECK(R.form.rfind("peak", 0) == 0);
    R = ms::say::read("像山一样的塔，马岩松那样", 1000);
    CHECK(R.form.rfind("peak", 0) == 0 && R.style == "ma-yansong");
    R = ms::say::read("a cluster of volumes like Gehry", 1000);
    CHECK(R.form.rfind("cluster", 0) == 0 && R.style == "frank-gehry");
    R = ms::say::read("盖里那样的一簇体块", 1000);
    CHECK(R.form.rfind("cluster", 0) == 0);
    R = ms::say::read("一个展厅，屋面和墙是揉皱的金属板", 1000);
    CHECK(R.form.rfind("crumple", 0) == 0);
    // Each made (the three forms over a plan).
    for (const char* form : {"sweep", "peak", "cluster"}) {
        dn::Document d;
        d.setUnits(ON::LengthUnitSystem::Millimeters);
        const bool tall = std::string(form) == "peak";
        a = intent(d, std::string(R"({"op": "mass", "form": ")") + form + R"(", "size": [60000, 30000], "height": )" + (tall ? "120000" : "20000") + "}");
        CHECK(a.ok() && !a.made.empty());
        if (!a.ok()) std::printf("    %s: %s\n", form, a.error.c_str());
    }
}

TEST(fixes_59g_check_headroom_and_railings)
{
    // Scoring 59E-2's housing with a walkable roof (24 x 60 m, 4 m at the south end, rising north 1:12): its building's
    // headroom on its storeys (the attic under the slope is no low floor), railings along the whole open edge.
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Millimeters);
    Answer a = intent(doc, R"({"op": "mass", "ops": "ramp 1:12 toward=N low=4000", "size": [24000, 60000], "height": 9000})");
    CHECK(a.ok() && !a.made.empty());
    if (a.made.empty()) return;
    const dn::ObjectId mass = a.made[0];
    // No building yet: headroom is not guessed.
    dn::CheckRequest q;
    q.ids = {mass};
    q.checks = {"curved"};
    dn::Info r = dn::runChecks(doc, q);
    CHECK(passOf(item(r, "headroom")) && has(summaryOf(item(r, "headroom")), "not measured"));
    // storey_height= measures every so often on purpose.
    dn::CurvedLimits L;
    L.storeyHeight = 3000;
    q.curved = L;
    r = dn::runChecks(doc, q);
    CHECK(has(summaryOf(item(r, "headroom")), "floors every 3000"));
    q.curved.reset();
    a = intent(doc, R"({"op": "mass", "host": )" + std::to_string(mass) + R"(, "building": true, "function": "residential"})");
    CHECK(a.ok());
    r = dn::runChecks(doc, q);
    const dn::Info* h = item(r, "headroom");
    if (verbose() || !passOf(h)) std::printf("    headroom: %s\n", summaryOf(h).c_str());
    CHECK(passOf(h) && has(summaryOf(h), "the building's storeys"));
    const dn::Info* w = item(r, "walkable_roof");
    if (verbose() || !passOf(w)) std::printf("    walkable: %s\n", summaryOf(w).c_str());
    CHECK(passOf(w) && numOf(w, "railed_share") >= 0.95);
    // A railing along one side only (the building's taken off): the check finds the open edge not railed.
    std::vector<std::pair<std::string, std::string>> us;
    std::vector<dn::ObjectId> rails;
    for (const auto& o : doc.objects())
        if (o.name.find("railing") != std::string::npos) rails.push_back(o.id), us = o.userStrings;
    CHECK(!rails.empty());
    const ON_3dPoint c[8] = {ON_3dPoint(0, 0, 4000), ON_3dPoint(80, 0, 4000), ON_3dPoint(80, 60000, 9000), ON_3dPoint(0, 60000, 9000),
                             ON_3dPoint(0, 0, 5100), ON_3dPoint(80, 0, 5100), ON_3dPoint(80, 60000, 10100), ON_3dPoint(0, 60000, 10100)};
    std::unique_ptr<ON_Brep> side(ON_BrepBox(c));
    CHECK(side != nullptr);
    if (!side) return;
    doc.beginUndo("rails");
    for (dn::ObjectId id : rails) doc.remove(id);
    const dn::ObjectId one = doc.add(*side);
    doc.setObjectName(one, "Building / RF / roof railing");
    doc.setObjectUserStrings(one, us);
    doc.endUndo();
    r = dn::runChecks(doc, q);
    w = item(r, "walkable_roof");
    if (verbose()) std::printf("    walkable with one side railed: %s\n", summaryOf(w).c_str());
    CHECK(!passOf(w) && has(summaryOf(w), "not railed at") && numOf(w, "railed_share") < 0.6);
}

TEST(fixes_59g_crumpled_hall)
{
    // Scoring 59E-2's crumpled hall, as its reference makes it: the building on the rough form, the panels counted.
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Millimeters);
    Answer a = intent(doc, R"({"op": "mass", "size": [50000, 35000], "height": 16000, "form": "crumple blocks=3 softness=0.8 variation=0.7 amount=0.05 fold=0.45 billow=0.5 panel=3000 seed=2", "building": true, "function": "retail", "floors": false})");
    if (!a.ok()) std::printf("    %s\n", a.error.c_str());
    for (const auto& o : doc.objects())
        if (verbose() && o.name.find("rough") != std::string::npos) {
            const ON_BoundingBox b = dn::arch::building::form::cutBox(*o.geometry), l = o.geometry->BoundingBox();
            std::printf("  rough %s: cut box z %.0f..%.0f, box z %.0f..%.0f\n", o.geometry->ClassId()->ClassName(), b.m_min.z, b.m_max.z, l.m_min.z, l.m_max.z);
        }
    CHECK(a.ok() && countNamed(doc, "Building /") >= 10);
    dn::CheckRequest q;
    q.checks = {"curved"};
    q.curved = dn::CurvedLimits{};
    q.curved->maxFolded = 1;
    const dn::Info r = dn::runChecks(doc, q);
    const dn::Info* p = item(r, "panels");
    CHECK(p && numOf(p, "made_panels") >= 40);
}

TEST(fixes_59g_facade_after_scoring)
{
    // Scoring 59G: a two-storey ramp house and pixel housing came out all curtain wall (their upright walls only follow
    // the roof or the steps): windows now; a pixel block's storeys are a cell high; facade= on intent op=mass.
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Millimeters);
    Answer a = intent(doc, R"({"op": "mass", "ops": "ramp 1:12 toward=N low=4000", "size": [24000, 60000], "height": 9000, "building": true, "function": "residential"})");
    CHECK(a.ok() && !has(joined(a.lines), "a curtain wall") && has(joined(a.lines), "windows ("));
    dn::Document d2;
    d2.setUnits(ON::LengthUnitSystem::Millimeters);
    a = intent(d2, R"({"op": "mass", "say": "像素堆叠的住宅：5 米格子，中间穿一个看景的洞，朝南退台", "size": [45000, 15000], "height": 30000, "building": true})");
    CHECK(a.ok() && has(joined(a.lines), "StoreyHeight=5000") && !has(joined(a.lines), "a curtain wall"));
    CHECK(has(joined(a.lines), "- headroom: pass"));
    dn::Document d3;
    d3.setUnits(ON::LengthUnitSystem::Millimeters);
    a = intent(d3, R"({"op": "mass", "ops": "twist 45", "size": [30000, 30000], "height": 90000, "storeys": 30, "building": true, "function": "residential", "facade": "windows", "floors": false})");
    CHECK(a.ok() && has(joined(a.lines), "Facade=windows") && !has(joined(a.lines), "a curtain wall"));
}

TEST(fixes_59g_fairness_by_form)
{
    // 59B's FlowLoft over rounded rectangles reaches about a dozen inflections a section; the curved check's default
    // reads what the form is.
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Millimeters);
    Answer a = intent(doc, R"({"op": "mass", "form": "flow sections=6 swell=0.12 sway=5000 waves=1 top=0.85 twist=20", "size": [40000, 30000], "height": 60000})");
    CHECK(a.ok() && !a.made.empty());
    if (a.made.empty()) return;
    dn::CheckRequest q;
    q.ids = {a.made[0]};
    q.checks = {"curved"};
    const dn::Info r = dn::runChecks(doc, q);
    const dn::Info* f = item(r, "fairness");
    std::printf("    fairness: %s\n", summaryOf(f).c_str());
}

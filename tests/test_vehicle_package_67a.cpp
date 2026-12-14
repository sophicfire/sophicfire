// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 67A (docs/commands/batch67_vehicles.md "67A"): vehicle categories, packages and check vehicle_package. The
// library (24 categories, kind=vehicle, 3-5 criteria each); every category built at its test size, passing its own
// criteria and its package check; close relatives failing each other's criteria; the rules (a dragged wheelbase or length
// and what follows); the check catching what is wrong; the Vehicle command in a millimetre model (history, Edit, a line,
// check vehicle_package, style_fit kind=vehicle); the vehicle.package node.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/History.h"
#include "core/ModelCheck.h"
#include "core/Vehicle.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeGraph.h"
#include "testing.h"

namespace vh = dn::vehicle;

namespace {

vh::Package make(const std::string& id, std::map<std::string, double> values = {}, double person = 1.75)
{
    vh::Params p;
    p.category = id;
    p.values = std::move(values);
    p.person = person;
    vh::Package pk;
    std::string why;
    const bool ok = vh::build(p, pk, why);
    if (!ok) std::printf("  %s not made: %s\n", id.c_str(), why.c_str());
    CHECK(ok);
    return pk;
}

int fails(const std::vector<vh::CheckItem>& items, const std::string& which = {})
{
    int n = 0;
    for (const auto& c : items) n += c.level == "fail" && (which.empty() || c.item == which) ? 1 : 0;
    return n;
}

const vh::CheckItem* itemOf(const std::vector<vh::CheckItem>& items, const std::string& which)
{
    for (const auto& c : items)
        if (c.item == which) return &c;
    return nullptr;
}

}  // namespace

TEST(vehicle67a_library)
{
    const auto ids = vh::ids();
    CHECK(ids.size() == 24);
    for (const char* need : {"sedan", "hatchback", "fastback", "suv", "sports-car", "pickup", "van", "convertible", "bicycle", "motorcycle", "truck", "bus", "tram",
                             "locomotive", "airliner", "business-jet", "light-aircraft", "glider", "helicopter", "drone", "sailboat", "speedboat", "yacht", "cargo-ship"})
        CHECK(std::find(ids.begin(), ids.end(), need) != ids.end());
    // Registered as kind "vehicle" with the shared style lookup.
    CHECK(dn::style::libraryOf("vehicle") == &vh::library());
    CHECK(dn::style::kindOf("hatchback") == "vehicle");
    int families = 0;
    for (const std::string& f : vh::families()) families += vh::idsOfFamily(f).empty() ? 0 : 1;
    CHECK(families == 5);
    std::set<std::string> measures;
    for (const auto& [n, w] : vh::measureNames()) {
        measures.insert(n);
        CHECK(!w.empty());
    }
    for (const std::string& id : ids) {
        const vh::Json* w = vh::library().written(id);
        CHECK(w != nullptr);
        if (!w) continue;
        const auto problems = vh::library().validate(*w);
        for (const auto& pr : problems) std::printf("  %s: %s\n", id.c_str(), pr.c_str());
        CHECK(problems.empty());
        const vh::Json* about = w->get("about");
        CHECK(about && !about->str("name").empty() && !about->str("name_zh").empty() && !about->str("test").empty());
        CHECK(about && about->get("differs_from") && !about->get("differs_from")->items.empty());
        const vh::Json* c = w->get("recognition") ? w->get("recognition")->get("criteria") : nullptr;
        CHECK(c && c->items.size() >= 3 && c->items.size() <= 5);
        if (c)
            for (const auto& x : c->items) CHECK(measures.count(x.str("measure")) == 1);
    }
    // Names in either language and aliases find the category.
    CHECK(vh::idOf("两厢车") == "hatchback");
    CHECK(vh::idOf("saloon") == "sedan");
    CHECK(vh::idOf("quadcopter") == "drone");
    CHECK(vh::fieldOf("Wheelbase") == "wheelbase" && vh::fieldOf("WheelD") == "wheel_d" && vh::fieldOf("FrontOverhang") == "front_overhang");
    CHECK(vh::groupMembers("car-rear") == std::vector<std::string>({"fastback", "hatchback", "sedan"}));
}

TEST(vehicle67a_every_category_builds_fits_and_checks)
{
    for (const std::string& id : vh::ids()) {
        const vh::Package pk = make(id);
        CHECK(!pk.parts.empty());
        const auto fit = vh::fitId(pk, id);
        if (fit.passed != fit.total()) std::printf("  %s\n", fit.text().c_str());
        CHECK(fit.total() >= 3 && fit.passed == fit.total());
        const auto items = vh::check(pk);
        if (fails(items)) std::printf("  %s %s\n", id.c_str(), vh::checkText(items).c_str());
        CHECK(fails(items) == 0);
        // Every solid part is a valid closed solid.
        for (const auto& part : pk.parts) {
            // Card 67B's body: panel lines are curves, glass patches open surfaces, the cage a SubD.
            if (part.role == "seam" || part.role == "window" || part.role == "cage") continue;
            const ON_Brep* b = ON_Brep::Cast(part.geometry.get());
            CHECK(b != nullptr);
            if (!b) continue;
            const bool flat = part.role == "ground" || part.role == "waterline";
            if (!b->IsValid() || (!flat && !b->IsSolid())) std::printf("  %s: %s (%s) not a valid solid\n", id.c_str(), part.name.c_str(), part.role.c_str());
            CHECK(b->IsValid() && (flat || b->IsSolid()));
        }
    }
    // The test sizes are believable.
    const auto m = vh::measure(make("sedan"));
    CHECK(std::fabs(m.at("length") - 4.85) < 0.02);
    CHECK(std::fabs(vh::measure(make("airliner")).at("length") - 38) < 0.05);
    CHECK(std::fabs(vh::measure(make("cargo-ship")).at("length") - 140) < 0.1);
}

TEST(vehicle67a_close_relatives_fail_each_other)
{
    for (const std::string& g : vh::groups()) {
        const auto members = vh::groupMembers(g);
        for (const std::string& a : members)
            for (const std::string& b : members) {
                if (a == b) continue;
                const auto f = vh::fitId(make(b), a);
                if (f.passed == f.total()) std::printf("  %s's criteria all pass on %s (group %s)\n", a.c_str(), b.c_str(), g.c_str());
                CHECK(f.passed < f.total());
            }
    }
}

TEST(vehicle67a_rules_follow_the_main_dimension)
{
    const vh::Package a = make("sedan"), b = make("sedan", {{"wheelbase", 3.02}});
    // +0.2 m of wheelbase: the front overhang takes 10 %, the rear 20 %, the cabin behind the first row 70 %.
    CHECK(std::fabs(b.n("front_overhang") - a.n("front_overhang") - 0.02) < 1e-9);
    CHECK(std::fabs(b.n("rear_overhang") - a.n("rear_overhang") - 0.04) < 1e-9);
    CHECK(std::fabs(b.n("length") - a.n("length") - 0.26) < 1e-9);
    CHECK(std::fabs(b.n("roof_rear") - a.n("roof_rear") - 0.14) < 1e-9);
    CHECK(!b.notes.empty());
    // The second row moves back with the axle: more knee room.
    const auto ca = vh::check(a), cb = vh::check(b);
    const auto ka = itemOf(ca, "knee_room"), kb = itemOf(cb, "knee_room");
    if (ka && kb) std::printf("  knee room %.3f -> %.3f (pitch %.3f -> %.3f)\n", ka->value, kb->value, a.n("row_pitch"), b.n("row_pitch"));
    CHECK(ka && kb && kb->value > ka->value + 0.1);
    // A length asked for: the wheelbase and its followers share it.
    const vh::Package c = make("sedan", {{"length", 5.11}});
    CHECK(std::fabs(c.n("length") - 5.11) < 1e-9 && std::fabs(c.n("wheelbase") - 3.02) < 1e-6);
    // An overhang given stays as given.
    const vh::Package d = make("sedan", {{"wheelbase", 3.02}, {"front_overhang", 0.8}});
    CHECK(std::fabs(d.n("front_overhang") - 0.8) < 1e-12);
    // The bus keeps its front overhang (the door) and stretches its rear.
    const vh::Package bus = make("bus", {{"wheelbase", 6.9}});
    CHECK(std::fabs(bus.n("front_overhang") - 2.7) < 1e-12 && std::fabs(bus.n("rear_overhang") - 3.7) < 1e-9);
    // An aircraft's length: the span follows by 60 %.
    const vh::Package j = make("airliner", {{"length", 45.6}});
    CHECK(std::fabs(j.n("span") - 34 * 1.12) < 1e-9);
    // A boat's length: the beam by 70 %.
    const vh::Package s = make("sailboat", {{"length", 12}});
    CHECK(std::fabs(s.n("width") - 3.4 * 1.14) < 1e-9);
    // Unknown values are refused.
    vh::Params bad;
    bad.category = "sedan";
    bad.values["wingspan_of_a_car"] = 1;
    vh::Package x;
    std::string why;
    CHECK(!vh::build(bad, x, why) && why.find("no package value") != std::string::npos);
}

TEST(vehicle67a_check_catches_problems)
{
    // Wheel arches too narrow for the tyres to turn.
    CHECK(fails(vh::check(make("sedan", {{"arch_width", 0.03}})), "steer") == 1);
    // Too low.
    CHECK(fails(vh::check(make("suv", {{"ground_clearance", 0.12}})), "ground_clearance") == 1);
    // A roof too low for the people: headroom fails.
    CHECK(fails(vh::check(make("sedan", {{"roof", 1.22}})), "headroom") == 1);
    // Tall people in a sports car.
    CHECK(fails(vh::check(make("sports-car", {}, 2.05)), "headroom") == 1);
    // A long front overhang with a low lip: the approach angle fails.
    CHECK(fails(vh::check(make("suv", {{"front_overhang", 1.5}, {"front_lip", 0.3}})), "approach_angle") == 1);
    // Rows squeezed together: knee room.
    CHECK(fails(vh::check(make("sedan", {{"row_pitch", 0.55}})), "knee_room") == 1);
    // A tiny tailplane.
    CHECK(fails(vh::check(make("airliner", {{"htail_span", 4}})), "htail_ratio") == 1);
    // Engines into the ground.
    CHECK(fails(vh::check(make("airliner", {{"gear", 0.6}})), "belly") == 1);
    // Drone propellers overlapping.
    CHECK(fails(vh::check(make("drone", {{"arm", 0.14}})), "rotor_overlap") == 1);
    // A boat with almost no freeboard.
    CHECK(fails(vh::check(make("sailboat", {{"freeboard", 0.25}})), "freeboard") == 1);
    // Each item says its numbers.
    const auto items = vh::check(make("sedan"));
    const auto* st = itemOf(items, "steer");
    CHECK(st && st->hasValue && st->hasLimit && st->text.find("arch") != std::string::npos);
    CHECK(itemOf(items, "approach_angle") && itemOf(items, "departure_angle") && itemOf(items, "turning_circle"));
    const auto* ap = itemOf(items, "approach_angle");
    if (ap) std::printf("  sedan approach %.2f\n", ap->value);
    CHECK(ap && ap->value > 12 && ap->value < 25);
}

TEST(vehicle67a_command_history_and_checks)
{
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Millimeters);
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    run.start("Vehicle", "Type=sedan");
    CHECK(!run.active());
    CHECK(said.find("Sedan") != std::string::npos && said.find("with history") != std::string::npos);
    const size_t n = doc.objects().size();
    CHECK(n > 10);
    // In millimetres: the package is 4850 long (read back off the model: 4.85 m).
    auto lengthNow = [&]() {
        std::vector<const dn::Object*> objs;
        for (const dn::Object& o : doc.objects()) objs.push_back(&o);
        vh::Package back;
        vh::Place pl;
        std::string w;
        if (!vh::fromDocument(doc, objs, back, pl, w)) return -1.0;
        CHECK(std::fabs(pl.unitsPerMetre - 1000) < 1e-9);
        return vh::measure(back).at("length") * pl.unitsPerMetre;
    };
    CHECK(std::fabs(lengthNow() - 4850) < 1);
    // check vehicle_package and style_fit kind=vehicle on the whole model.
    dn::CheckRequest q;
    q.checks = {"vehicle_package"};
    dn::Info r = dn::runChecks(doc, q);
    CHECK(r.get("pass") && r.get("pass")->flag);
    dn::CheckRequest q2;
    q2.checks = {"style_fit"};
    q2.style = "sedan";
    q2.styleKind = "vehicle";
    dn::Info r2 = dn::runChecks(doc, q2);
    CHECK(r2.get("pass") && r2.get("pass")->flag);
    dn::CheckRequest q3 = q2;
    q3.style = "hatchback";
    dn::Info r3 = dn::runChecks(doc, q3);
    CHECK(r3.get("pass") && !r3.get("pass")->flag);
    // set_history_value: the wheelbase dragged to 3020 mm, the overhangs follow (front +20, rear +40).
    dn::ObjectId body = 0;
    for (const dn::Object& o : doc.objects())
        for (const auto& [k, v] : o.userStrings)
            if (k == vh::kRoleKey && v == "shell") body = o.id;  // card 67B: the body surface (the envelope is hidden)
    std::string why;
    doc.beginUndo("drag");
    const int remade = dn::setHistoryValue(doc, body, "wheelbase", 3020, &why);
    doc.endUndo();
    if (!remade) std::printf("  set_history_value: %s\n", why.c_str());
    CHECK(remade == int(n));
    CHECK(std::fabs(lengthNow() - 5110) < 1);
    doc.undo();
    // Edit: the selected package made again with a 3.1 m wheelbase and 1.9 m people, the same package id.
    doc.setSelection({body});
    said.clear();
    run.start("Vehicle", "Edit Wheelbase=3100 Person=1900");
    CHECK(said.find("made again") != std::string::npos);
    std::set<std::string> ids;
    for (const dn::Object& o : doc.objects())
        for (const auto& [k, v] : o.userStrings)
            if (k == vh::kIdKey) ids.insert(v);
    CHECK(ids.size() == 1 && doc.objects().size() == n);
    // Check from the command.
    doc.setSelection({doc.objects().front().id});
    said.clear();
    run.start("Vehicle", "Check");
    CHECK(said.find("check vehicle_package") != std::string::npos && said.find("style_fit") != std::string::npos);
    // On a line: a hatchback along a 2700 mm line at 45 degrees; moving the line's end remakes it.
    dn::Document d2;
    d2.setUnits(ON::LengthUnitSystem::Millimeters);
    dn::CommandRunner run2(d2);
    const ON_LineCurve line(ON_3dPoint(1000, 1000, 0), ON_3dPoint(1000 + 2700 / std::sqrt(2.0), 1000 + 2700 / std::sqrt(2.0), 0));
    const dn::ObjectId lineId = d2.add(line);
    d2.setSelection({lineId});
    std::string s2;
    run2.onMessage([&](const std::string& s) { s2 += s + "\n"; });
    run2.start("Vehicle", "Type=hatchback");
    CHECK(s2.find("Along the selected line") != std::string::npos);
    std::vector<const dn::Object*> parts;
    for (const dn::Object& o : d2.objects())
        if (o.id != lineId) parts.push_back(&o);
    vh::Package pk;
    vh::Place place;
    CHECK(vh::fromDocument(d2, parts, pk, place, why));
    CHECK(std::fabs(pk.n("wheelbase") - 2.7) < 1e-9);
    const auto m0 = vh::measure(pk);
    CHECK(std::fabs(m0.at("length") - (2.7 + pk.n("front_overhang") + pk.n("rear_overhang"))) < 0.002);
    // Longer line: history makes it again with a 3.0 m wheelbase.
    d2.beginUndo("longer");
    d2.replace(lineId, ON_LineCurve(ON_3dPoint(1000, 1000, 0), ON_3dPoint(1000 + 3000 / std::sqrt(2.0), 1000 + 3000 / std::sqrt(2.0), 0)));
    d2.endUndo();
    parts.clear();
    for (const dn::Object& o : d2.objects())
        if (o.id != lineId) parts.push_back(&o);
    vh::Package pk2;
    CHECK(vh::fromDocument(d2, parts, pk2, place, why));
    const auto m1 = vh::measure(pk2);
    CHECK(m1.at("length") > m0.at("length") + 0.3);
    // List and Describe.
    said.clear();
    run.start("Vehicle", "List");
    CHECK(said.find("cargo-ship") != std::string::npos && said.find("aircraft:") != std::string::npos);
    said.clear();
    run.start("Vehicle", "Describe=pickup");
    CHECK(said.find("criterion bed_share") != std::string::npos);
}

TEST(vehicle67a_node)
{
    using dn::nodes::Value;
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    dn::nodes::Graph g;
    const auto id = g.add("vehicle.package");
    g.setValue(id, "Type", {Value::text("airliner")});
    dn::nodes::EvalContext ec;
    ec.model = &doc;
    dn::nodes::Evaluator ev(g);
    ev.runAll(ec);
    const auto* s = g.state(id);
    CHECK(s && s->error.empty());
    if (s && !s->error.empty()) std::printf("  node error: %s\n", s->error.c_str());
    CHECK(s && s->outputs.size() == 12);
    if (s && s->outputs.size() == 12) {
        CHECK(!s->outputs[7].empty());  // Lift: wings and tails
        CHECK(!s->outputs[2].empty());  // People
        CHECK(!s->outputs[9].empty() && s->outputs[9].front().asNumber() && std::fabs(*s->outputs[9].front().asNumber() - 38) < 0.1);
        const std::string* check = s->outputs[10].empty() ? nullptr : s->outputs[10].front().asText();
        CHECK(check && check->find("every item passes") != std::string::npos);
    }
    // In a millimetre model, Main 3000 is a 3 m wheelbase.
    dn::Document mm;
    mm.setUnits(ON::LengthUnitSystem::Millimeters);
    dn::nodes::Graph g2;
    const auto car = g2.add("vehicle.package");
    g2.setValue(car, "Type", {Value::text("sedan")});
    g2.setValue(car, "Main", {Value::number(3020)});
    dn::nodes::EvalContext e2;
    e2.model = &mm;
    dn::nodes::Evaluator ev2(g2);
    ev2.runAll(e2);
    const auto* s2 = g2.state(car);
    CHECK(s2 && s2->error.empty() && s2->outputs.size() == 12);
    if (s2 && s2->outputs.size() == 12) CHECK(s2->outputs[9].front().asNumber() && std::fabs(*s2->outputs[9].front().asNumber() - 5110) < 1);
}

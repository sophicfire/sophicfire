// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 67F (docs/commands/batch67_vehicles.md "67F"): a car's anatomy. The hard points from the package's numbers and
// the category's anatomy layer; every car category built with its greenhouse (glass between real pillars), its door
// cuts, bonnet, fascia, lamps, wipers, mirrors and handles placed by them passes check vehicle_anatomy; the check
// catches each fault it names (a missing B pillar, a floating wiper, a mirror off the A pillar's foot, a grille under
// the lamps, a handle outside the doors ...); the form languages still pass their criteria; the check in a document.
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/ModelCheck.h"
#include "core/Vehicle.h"
#include "core/VehicleAnatomy.h"
#include "core/VehicleLanguage.h"
#include "testing.h"

namespace vh = dn::vehicle;

namespace {

vh::Package make(const std::string& id, std::map<std::string, double> values = {}, const std::string& language = {})
{
    vh::Params p;
    p.category = id;
    p.values = std::move(values);
    p.language = language;
    vh::Package pk;
    std::string why;
    if (!vh::build(p, pk, why)) std::printf("  %s: %s\n", id.c_str(), why.c_str());
    return pk;
}

const vh::CheckItem* itemOf(const std::vector<vh::CheckItem>& items, const std::string& name)
{
    for (const auto& c : items)
        if (c.item == name) return &c;
    return nullptr;
}

int fails(const std::vector<vh::CheckItem>& items)
{
    int n = 0;
    for (const auto& c : items) n += c.level == "fail";
    return n;
}

vh::Part* partNamed(vh::Package& pk, const std::string& role, const std::string& name)
{
    for (auto& p : pk.parts)
        if (p.role == role && p.name == name) return &p;
    return nullptr;
}

void moveGeometry(vh::Part* p, const ON_3dVector& by)
{
    if (!p || !p->geometry) return;
    std::unique_ptr<ON_Geometry> g(p->geometry->Duplicate());
    g->Translate(by);
    p->geometry = std::shared_ptr<const ON_Geometry>(g.release());
}

}  // namespace

TEST(vehicle67f_library_anatomy_layer)
{
    const char* cars[] = {"sedan", "hatchback", "fastback", "suv", "sports-car", "pickup", "van", "convertible"};
    for (const char* id : cars) {
        const auto r = vh::anatomyRanges(id);
        CHECK(r.count("screen_rake") && r.at("screen_rake").lo < r.at("screen_rake").hi);
        CHECK(r.count("dash_to_axle") && r.count("cowl_height"));
        if (std::string(id) != "convertible") {
            CHECK(r.count("a_pillar") && r.count("b_pillar") && r.count("c_pillar") && r.count("dlo_share"));
        }
    }
    CHECK(vh::anatomyRanges("suv").count("d_pillar") && vh::anatomyRanges("van").count("d_pillar"));
    CHECK(vh::anatomyRanges("airliner").empty());
    // The hard points' values are package numbers (options of Vehicle, changeable by the languages).
    CHECK(vh::fieldOf("BPillar") == "b_pillar" && vh::fieldOf("c_pillar") == "c_pillar" && vh::fieldOf("ScreenBow") == "screen_bow");
    CHECK(vh::isLength("a_pillar") && !vh::isLength("pillar_black"));
    // Every category still validates against the schema (the anatomy layer is in it).
    for (const std::string& id : vh::ids()) CHECK(vh::library().validate(*vh::library().written(id)).empty());
}

TEST(vehicle67f_hard_points)
{
    const vh::Package se = make("sedan");
    const vh::Anatomy a = vh::anatomyOf(se);
    CHECK(a.car && !a.open);
    CHECK(a.pillars == "ABC" && a.openings.size() == 2 && a.doors == 2);
    // Along the car, front to rear: the cowl point, the A pillar's foot, the front door's front edge, the B pillar, the
    // rear door's rear edge, the rear glass's foot.
    CHECK(a.cowlX > a.frontDoorFrontX && a.frontDoorFrontX > a.bX && a.bX > a.rearDoorRearX && a.rearDoorRearX > a.rearBaseX);
    CHECK(a.cowlX < a.frontAxle && a.frontDoorFrontX < a.frontAxle - a.wheelR);
    // The windscreen's rake from the numbers, in the sedan's range.
    const double rake = std::atan2(a.cowlX - a.headerX, a.roofZ - a.cowlZ) * 180 / 3.14159265358979;
    CHECK(rake > a.ranges.at("screen_rake").lo && rake < a.ranges.at("screen_rake").hi);
    // Heights: sill < bumper line < lamps < bonnet's front edge height; the shoulder line under the belt; the DLO's top under the roof.
    CHECK(a.sillZ < a.bumperFrontZ && a.bumperFrontZ < a.lampZ0 && a.lampZ0 < a.lampZ1);
    CHECK(a.shoulderZ < a.beltZ && a.dloTopZ < a.roofZ && a.dloTopZ > a.beltZ + 0.25);
    CHECK(a.pillarWidth.at('B') > 0.05 && a.pillarWidth.at('C') > a.pillarWidth.at('B'));
    // An SUV: a quarter glass and a D pillar; a coupe: one door and a quarter glass; a convertible: roof down.
    const vh::Anatomy suv = vh::anatomyOf(make("suv"));
    CHECK(suv.pillars == "ABCD" && suv.openings.size() == 3 && !suv.openings[2].door && suv.cX < suv.bX);
    const vh::Anatomy sp = vh::anatomyOf(make("sports-car"));
    CHECK(sp.doors == 1 && sp.pillars == "ABC");
    CHECK(vh::anatomyOf(make("convertible")).open);
    CHECK(!vh::anatomyOf(make("bus")).car);
    // Given values move the hard points: a wider B pillar.
    CHECK(vh::anatomyOf(make("sedan", {{"b_pillar", 0.13}})).pillarWidth.at('B') == 0.13);
}

TEST(vehicle67f_every_car_passes_its_anatomy)
{
    for (const std::string& id : vh::idsOfFamily("car")) {
        const vh::Package pk = make(id);
        const auto items = vh::checkAnatomy(pk);
        if (fails(items)) std::printf("  %s:\n%s\n", id.c_str(), vh::checkText(items).c_str());
        CHECK(fails(items) == 0);
        int shells = 0, windows = 0, seams = 0;
        for (const auto& p : pk.parts) {
            shells += p.role == "shell";
            windows += p.role == "window";
            seams += p.role == "seam";
            if (p.role == "shell" || p.role == "fitting") {
                const ON_Brep* b = ON_Brep::Cast(p.geometry.get());
                CHECK(b && b->IsValid() && b->IsSolid());
            }
        }
        if (id != "convertible") {
            // The greenhouse is its own shell; glass: the windscreen, the rear glass and a pane each side an opening.
            CHECK(shells == 2);
            const vh::Anatomy a = vh::anatomyOf(pk);
            CHECK(windows == 2 + 2 * int(a.openings.size()));
            CHECK(itemOf(items, "b_pillar") && itemOf(items, "b_pillar")->pass);
        }
        CHECK(seams >= 10);
        for (const char* f : {"headlamps", "tail lamps", "grille", "mirrors", "wipers", "door handles left", "door handles right"}) CHECK(partNamed(const_cast<vh::Package&>(pk), "fitting", f));
        // The body still checks as a clean surface (light, closed, G2, no bumps, the wheels seen).
        const auto surf = vh::checkSurface(pk);
        if (fails(surf)) std::printf("  %s surface:\n%s\n", id.c_str(), vh::checkText(surf).c_str());
        CHECK(fails(surf) == 0);
    }
}

TEST(vehicle67f_check_catches_each_fault)
{
    const vh::Package good = make("sedan");
    CHECK(fails(vh::checkAnatomy(good)) == 0);
    auto failsItem = [](const vh::Package& pk, const char* name) {
        const auto items = vh::checkAnatomy(pk);
        const auto* it = itemOf(items, name);
        if (it && it->pass) std::printf("  expected %s to fail: %s\n", name, it->text.c_str());
        return it && !it->pass;
    };
    {   // Wipers lifted off the glass's foot.
        vh::Package pk = good;
        moveGeometry(partNamed(pk, "fitting", "wipers"), ON_3dVector(-0.2, 0, 0.25));
        CHECK(failsItem(pk, "wipers"));
        CHECK(failsItem(pk, "attached"));
    }
    {   // Mirrors moved back onto the door.
        vh::Package pk = good;
        moveGeometry(partNamed(pk, "fitting", "mirrors"), ON_3dVector(-0.6, 0, -0.2));
        CHECK(failsItem(pk, "mirrors"));
    }
    {   // The grille dropped under the lamps.
        vh::Package pk = good;
        moveGeometry(partNamed(pk, "fitting", "grille"), ON_3dVector(0, 0, -0.25));
        CHECK(failsItem(pk, "grille"));
    }
    {   // A handle moved behind the rear door.
        vh::Package pk = good;
        moveGeometry(partNamed(pk, "fitting", "door handles left"), ON_3dVector(-1.6, 0, 0));
        CHECK(failsItem(pk, "handles"));
    }
    {   // Headlamps pulled in from the corners.
        vh::Package pk = good;
        vh::Part* l = partNamed(pk, "fitting", "headlamps");
        CHECK(l != nullptr);
        if (l) {
            std::unique_ptr<ON_Geometry> g(l->geometry->Duplicate());
            ON_Xform s = ON_Xform::ScaleTransformation(ON_3dPoint(good.n("wheelbase") + good.n("front_overhang"), 0, 0.6), 1.0, 0.5, 1.0);
            g->Transform(s);
            l->geometry = std::shared_ptr<const ON_Geometry>(g.release());
        }
        CHECK(failsItem(pk, "lamps"));
    }
    {   // No B pillar: the two left panes made one (the rear one removed, the front one stretched over it).
        vh::Package pk = good;
        for (auto it = pk.parts.begin(); it != pk.parts.end(); ++it)
            if (it->name == "rear door glass left") {
                pk.parts.erase(it);
                break;
            }
        CHECK(failsItem(pk, "c_pillar") || failsItem(pk, "b_pillar"));
    }
    {   // The front door's rear edge moved off the B pillar.
        vh::Package pk = good;
        vh::Part* s = partNamed(pk, "seam", "front door rear edge left");
        moveGeometry(s, ON_3dVector(0.3, 0, 0));
        CHECK(failsItem(pk, "door_cuts"));
    }
    {   // A bonnet line down the middle of the bonnet.
        vh::Package pk = good;
        vh::Part* s = partNamed(pk, "seam", "bonnet edge left");
        moveGeometry(s, ON_3dVector(0, -0.6, 0));
        CHECK(failsItem(pk, "bonnet"));
    }
    {   // A windscreen too upright for a sedan (its range: from the anatomy layer).
        const vh::Package up = make("sedan", {{"roof_front", 0.6}});
        CHECK(failsItem(up, "screen_rake"));
    }
    // Not a car: one info item.
    const auto bus = vh::checkAnatomy(make("bus"));
    CHECK(bus.size() == 1 && bus[0].level == "info");
}

TEST(vehicle67f_languages_act_through_the_anatomy)
{
    // A floating roof (the japanese language): the B and rear pillars blacked out, still in range.
    const vh::Package jp = make("sedan", {}, "japanese");
    int black = 0;
    for (const auto& p : jp.parts) black += p.role == "trim" && p.name.find("pillar black") != std::string::npos;
    CHECK(black >= 4);
    // Every car language on its test categories keeps a car's anatomy.
    for (const std::string& lang : vh::languageIds()) {
        const auto tests = vh::languageTests(lang);
        if (tests.empty() || vh::anatomyRanges(tests[0]).empty()) continue;  // a car language's test categories are cars
        for (const std::string& cat : tests) {
            const vh::Package pk = make(cat, {}, lang);
            const auto items = vh::checkAnatomy(pk);
            int bad = 0;
            // A language that squeezes the glasshouse (a very raked screen on a short cabin) may squeeze its pillars out of
            // their ranges; the doors' cuts follow them then.
            const auto* bp = itemOf(items, "b_pillar");
            const bool squeezed = bp && !bp->pass;
            int langFails = 0;
            for (const auto& c : items) langFails += c.level == "fail";
            std::printf("  %s@%s: %d anatomy items out of the category's ranges\n", cat.c_str(), lang.c_str(), langFails);
            // The fittings a language must leave where a car has them (its proportions, pillars, lamps' wrap and bonnet line
            // may leave the category's ranges: the leftovers in the doc list which).
            for (const auto& c : items) {
                if (squeezed && c.item == "door_cuts") continue;
                if (c.level == "fail" && (c.item == "attached" || c.item == "wipers" || c.item == "mirrors" || c.item == "handles" || c.item == "grille")) ++bad;
            }
            if (bad) std::printf("  %s@%s:\n%s\n", cat.c_str(), lang.c_str(), vh::checkText(items).c_str());
            CHECK(bad == 0);
        }
    }
}

TEST(vehicle67f_check_in_a_document)
{
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Millimeters);
    dn::CommandRunner run(doc);
    run.start("Vehicle", "Type=hatchback");
    dn::CheckRequest req;
    req.checks = {"vehicle_anatomy"};
    const dn::Info r = dn::runChecks(doc, req);
    if (!(r.get("pass") && r.get("pass")->flag)) std::printf("%s\n", r.json().c_str());
    CHECK(r.get("pass") && r.get("pass")->flag);
    const dn::Info* res = r.get("results");
    int rows = 0;
    if (res)
        for (const dn::Info& row : res->list)
            if (const dn::Info* c = row.get("check"); c && c->text == "vehicle_anatomy") ++rows;
    CHECK(rows >= 12);
    // A wiper lifted off the glass in the model: the check reads the model as it is now and fails.
    dn::ObjectId wipers = 0;
    for (const dn::Object& o : doc.objects())
        for (const auto& [k, v] : o.userStrings)
            if (k == vh::kPartKey && v == "wipers") wipers = o.id;
    CHECK(wipers != 0);
    if (const dn::Object* o = doc.find(wipers)) {
        std::unique_ptr<ON_Geometry> g(o->geometry->Duplicate());
        g->Translate(ON_3dVector(0, 0, 300));
        CHECK(doc.replace(wipers, *g));
    }
    const dn::Info r2 = dn::runChecks(doc, req);
    CHECK(r2.get("pass") && !r2.get("pass")->flag);
}

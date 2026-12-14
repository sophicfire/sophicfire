// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 67E (docs/commands/batch67_vehicles.md "67E"): the vehicles for AI clients and from pictures. One sentence read
// into a category, a language and values (intent op=vehicle); a category or language described (describe_style
// kind=vehicle); our own side and front views of a package read back into its numbers and its category (reference_image
// op=vehicle) and the Vehicle line they come to built again; the car languages' new signatures (a wedge line, one arc,
// wings over the wheels, a long line, a rising cut, aero and wire wheels) measured on the sedan.
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include <algorithm>

#include "core/Vehicle.h"
#include "core/VehicleIntent.h"
#include "core/VehicleLanguage.h"
#include "core/VehicleRead.h"
#include "testing.h"

namespace vh = dn::vehicle;
namespace vi = dn::vehicle::intent;

namespace {

vh::Package make(const std::string& id, std::map<std::string, double> values = {}, const std::string& language = {}, const std::string& detail = "full")
{
    vh::Params p;
    p.category = id;
    p.values = std::move(values);
    p.language = language;
    p.detail = detail;
    vh::Package pk;
    std::string why;
    if (!vh::build(p, pk, why)) std::printf("  %s: %s\n", id.c_str(), why.c_str());
    return pk;
}

bool near(double a, double b, double tol) { return std::fabs(a - b) <= tol; }

dn::RgbImage mirrored(const dn::RgbImage& in)
{
    dn::RgbImage out = in;
    for (int y = 0; y < in.height; ++y)
        for (int x = 0; x < in.width; ++x) out.pixels[size_t(y) * size_t(in.width) + size_t(x)] = in.at(in.width - 1 - x, y);
    return out;
}

}  // namespace

TEST(vehicle67e_intent_reads_a_sentence)
{
    {
        const vi::Parsed p = vi::parse("a wedge two-door sports car, wheelbase 2.5 m");
        CHECK(p.ok());
        CHECK(p.params.category == "sports-car");
        CHECK(p.params.language == "wedge");
        CHECK(p.params.values.count("wheelbase") && near(p.params.values.at("wheelbase"), 2.5, 1e-9));
        CHECK(p.command(1000) == "Vehicle Type=sports-car Language=wedge Wheelbase=2500");
        CHECK(p.command(1) == "Vehicle Type=sports-car Language=wedge Wheelbase=2.5");
    }
    {
        const vi::Parsed p = vi::parse("一辆楔形的两门跑车，轴距 2.5 米");
        CHECK(p.ok());
        CHECK(p.params.category == "sports-car");
        CHECK(p.params.language == "wedge");
        CHECK(p.params.values.count("wheelbase") && near(p.params.values.at("wheelbase"), 2.5, 1e-9));
    }
    {
        // Millimetres without a unit, rim inches, a height that is a car's roof, a stature.
        const vi::Parsed p = vi::parse("a Japanese hatchback, wheelbase 2600, 18-inch wheels, height 1.5 m, driver 1.9 m");
        CHECK(p.ok());
        CHECK(p.params.category == "hatchback" && p.params.language == "japanese");
        CHECK(near(p.params.values.at("wheelbase"), 2.6, 1e-9));
        CHECK(p.params.values.count("wheel_d") && near(p.params.values.at("wheel_d"), 18 * 0.0254 + 0.19, 1e-9));
        CHECK(p.params.values.count("roof") && near(p.params.values.at("roof"), 1.5, 1e-9));
        CHECK(near(p.params.person, 1.9, 1e-9));
    }
    {
        // A family word, a language alone (its first test category), one that does not apply, nothing.
        const vi::Parsed car = vi::parse("a streamlined car");
        CHECK(car.ok() && car.params.category == "sedan" && car.params.language == "streamline" && !car.assumed.empty());
        const vi::Parsed lang = vi::parse("composite era");
        CHECK(lang.ok() && lang.params.category == "airliner" && lang.params.language == "composite-era");
        const vi::Parsed wrong = vi::parse("a tailfin glider");
        CHECK(wrong.ok() && wrong.params.category == "glider" && wrong.params.language.empty() && !wrong.unused.empty());
        CHECK(!vi::parse("something nice").ok());
        const vi::Parsed span = vi::parse("一架翼展 36 米的客机");
        CHECK(span.ok() && span.params.category == "airliner" && span.params.values.count("span") && near(span.params.values.at("span"), 36, 1e-9));
    }
    {
        // Given by name wins.
        vi::Given g;
        g.type = "suv";
        g.values["wheelbase"] = 2.9;
        const vi::Parsed p = vi::parse("a sedan, wheelbase 2.7 m", g);
        CHECK(p.ok() && p.params.category == "suv" && near(p.params.values.at("wheelbase"), 2.9, 1e-9));
        CHECK(p.summary().find("built: a SUV") != std::string::npos || p.summary().find("built: a ") != std::string::npos);
    }
}

TEST(vehicle67e_described_for_ai)
{
    const std::string sedan = vh::describeText("sedan"), wedge = vh::describeText("wedge"), zh = vh::describeText("轿车");
    CHECK(sedan.find("Sedan") != std::string::npos && sedan.find("wheelbase=") != std::string::npos && sedan.find("form languages") != std::string::npos);
    CHECK(!wedge.empty() && wedge != sedan);
    CHECK(zh == sedan);
    CHECK(vh::describeText("no-such-thing").empty());
    const std::string list = vh::listText();
    for (const auto& id : vh::ids()) CHECK(list.find(id) != std::string::npos);
    for (const auto& id : vh::languageIds()) CHECK(list.find(id) != std::string::npos);
}

TEST(vehicle67e_side_view_read_back)
{
    // Our own side views (a flat render of the package, 60 pixels a metre) read back: numbers within a few per cent.
    int topCategory = 0, tried = 0;
    for (const std::string id : {"sedan", "hatchback", "suv", "sports-car", "van", "pickup"}) {
        const vh::Package pk = make(id);
        const dn::RgbImage side = vh::renderSideView(pk, 60);
        CHECK(!side.empty());
        vh::ReadOptions o;
        o.wheelD = pk.n("wheel_d");
        const vh::SideReading r = vh::readSideView(side, o);
        CHECK(r.ok);
        if (!r.ok) {
            std::printf("  %s: %s\n", id.c_str(), r.why.c_str());
            continue;
        }
        const double wb = pk.n("wheelbase"), len = pk.n("wheelbase") + pk.n("front_overhang") + pk.n("rear_overhang");
        std::printf("  %-10s wheelbase %.3f/%.3f length %.3f/%.3f roof %.3f/%.3f fo %.3f/%.3f ro %.3f/%.3f gc %.3f/%.3f; nearest %s\n", id.c_str(),
                    r.values.at("wheelbase"), wb, r.values.at("length"), len, r.values.at("roof"), pk.n("roof"), r.values.at("front_overhang"),
                    pk.n("front_overhang"), r.values.at("rear_overhang"), pk.n("rear_overhang"), r.values.at("ground_clearance"), pk.n("ground_clearance"),
                    r.ranking.empty() ? "-" : r.ranking.front().first.c_str());
        CHECK(r.facingRight);
        CHECK(r.wheels.size() == 2);
        CHECK(near(r.values.at("wheelbase"), wb, 0.03 * wb));
        CHECK(near(r.values.at("length"), len, 0.03 * len));
        CHECK(near(r.values.at("roof"), pk.n("roof"), 0.05 * pk.n("roof")));
        CHECK(near(r.values.at("front_overhang"), pk.n("front_overhang"), 0.08));
        CHECK(near(r.values.at("rear_overhang"), pk.n("rear_overhang"), 0.08));
        CHECK(near(r.values.at("ground_clearance"), pk.n("ground_clearance"), 0.04));
        ++tried;
        bool inTop = false;
        for (size_t i = 0; i < r.ranking.size() && i < 2; ++i) inTop = inTop || r.ranking[i].first == id;
        topCategory += inTop;
        // Mirrored: facing left, the same numbers.
        const vh::SideReading m = vh::readSideView(mirrored(side), o);
        CHECK(m.ok && !m.facingRight && near(m.values.at("wheelbase"), r.values.at("wheelbase"), 0.02));
    }
    std::printf("  the category among the nearest two: %d of %d\n", topCategory, tried);
    CHECK(topCategory >= tried - 1);
    // No scale given: the category's wheel (said as assumed); a front view adds width and track.
    const vh::Package pk = make("sedan");
    vh::ReadOptions o;
    o.category = "sedan";
    vh::SideReading r = vh::readSideView(vh::renderSideView(pk, 50), o);
    CHECK(r.ok && r.scaleFrom.find("ASSUMED") != std::string::npos);
    CHECK(near(r.values.at("wheelbase"), pk.n("wheelbase"), 0.05 * pk.n("wheelbase")));
    CHECK(vh::readFrontView(vh::renderSideView(pk, 50, true), r.values.at("roof"), r.values, r.notes));
    CHECK(r.values.count("width") && near(r.values.at("width"), pk.n("width"), 0.06 * pk.n("width")));
    CHECK(r.values.count("track") && near(r.values.at("track"), pk.n("track"), 0.08 * pk.n("track")));
    // The line it comes to, built: the same wheelbase and overhangs.
    const std::string line = vh::readingCommand(r, 1000);
    CHECK(line.rfind("Vehicle Type=sedan Wheelbase=", 0) == 0);
    vh::Params p;
    p.category = r.category;
    for (const char* k : {"wheelbase", "front_overhang", "rear_overhang", "wheel_d", "roof", "ground_clearance"}) p.values[k] = r.values.at(k);
    vh::Package again;
    std::string why;
    CHECK(vh::build(p, again, why));
    CHECK(near(again.n("wheelbase"), pk.n("wheelbase"), 0.05 * pk.n("wheelbase")));
    // Nothing to read.
    dn::RgbImage blank;
    blank.width = 50, blank.height = 40;
    blank.pixels.assign(2000, 0xffffffu);
    CHECK(!vh::readSideView(blank).ok);
}

TEST(vehicle67e_car_language_signatures)
{
    // Each car language now carries a signature that shows from the side (card 67E), measured on the sedan.
    const auto plain = vh::measure(make("sedan"));
    auto m = [](const std::string& lang) { return vh::measure(make("sedan", {}, lang)); };
    const auto wedge = m("wedge"), electric = m("electric-minimal"), italian = m("italian-coachbuilt"), hard = m("hard-edge"), japanese = m("japanese"),
               german = m("german-functional"), muscle = m("american-muscle");
    CHECK(wedge.at("wedge_angle") >= plain.at("wedge_angle") + 1.5);
    CHECK(electric.at("wheel_spokes") == 0 && plain.at("wheel_spokes") > 0);
    CHECK(electric.at("screen_rake") <= plain.at("screen_rake") - 4);
    CHECK(italian.at("fender_peak") >= plain.at("fender_peak") + 0.03);
    CHECK(italian.at("wheel_spokes") >= 20);
    CHECK(hard.at("strakes") == 1);
    CHECK(japanese.at("strake_rise") >= 0.15);
    CHECK(german.at("strakes") == 1 && std::fabs(german.at("strake_rise")) < 0.02 && german.at("glass_share") >= plain.at("glass_share") + 0.05);
    CHECK(muscle.at("flare_rear") >= 0.05 && muscle.at("hood_crown") >= 0.1);
}

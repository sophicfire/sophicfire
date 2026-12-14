// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 42A (docs/commands/diagram.md, section 12): the Analysis command's second step.
//  - analysis_42a_sun_hours: residential sunlight against a hand calculation: on 大寒 (8-16 true solar time) an open
//    south window gets all 8 hours, an open east one the morning's 4; behind a long wall to the south the hours are the
//    minutes the sun's profile angle clears the wall, counted with the textbook formulas (Cooper's declination, the
//    hour angle) independently of the pack's sun position.
//  - analysis_42a_sunlight_estate: two slabs, one behind the other: the rear slab's low floors fail, its top floor and
//    the front slab pass; only facades that could get the hours have points; the table.
//  - analysis_42a_wind_weighting: the year's wind: the speed exceeded 5% of the time, by hand for Weibull winds (one
//    direction; two directions half the time each, one sheltered) and for an EPW file's hours.
//  - analysis_42a_seed: the wind with the same seed twice gives the same field; another seed, another.
//  - analysis_42a_sheets: an estate with sunlight to the code, radiation on the buildings and the year's wind: the four
//    sheets, checks pass, red only on what fails, titles the user gave.
#include <unistd.h>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>

#include "core/AnalysisCode.h"
#include "core/AnalysisSetup.h"
#include "core/nodes/NativePacks.h"
#include "core/nodes/ScriptNode.h"
#include "testing.h"

using namespace dn;
using P = ON_3dPoint;
#define CHECK_NEAR(a, b, tol) CHECK(std::abs(double(a) - double(b)) <= (tol))

namespace {

std::shared_ptr<const ON_Geometry> box42a(double x0, double y0, double x1, double y1, double h, double z0 = 0)
{
    ON_3dPoint c[8] = {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0), P(x0, y0, h), P(x1, y0, h), P(x1, y1, h), P(x0, y1, h)};
    return std::shared_ptr<const ON_Geometry>(ON_BrepBox(c));
}

bool loadPack42a()
{
    namespace fs = std::filesystem;
    static bool done = false, loaded = false;
    if (done) return loaded;
    done = true;
    const fs::path user = fs::temp_directory_path() / ("sf42a_" + std::to_string(::getpid()));
    fs::create_directories(user);
    nodes::setBuiltInNativePackFolders({DNURBS_ENV_PACK_DIR});
    nodes::loadNodePacks(user.string(), {});
    for (const nodes::NativePackStatus& s : nodes::nativePacks())
        if (s.name == "Environment") loaded = s.loaded;
    return loaded;
}

// A small estate: three rows of slabs, the rows 24 m apart (too close for the low floors behind).
AnalysisSetup estate42a()
{
    AnalysisSetup s;
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 2; ++col) {
            const double x0 = col * 70, y0 = row * 36;
            s.buildings.push_back(box42a(x0, y0, x0 + 54, y0 + 12, row == 2 ? 45 : 33));
        }
    s.context = {box42a(-60, -50, 160, -38, 18)};
    s.sun = s.field = s.wind = s.sight = false;
    s.quality = 1;
    return s;
}

std::vector<DiagramObject> masses42a(const AnalysisSetup& s)
{
    std::vector<DiagramObject> m;
    for (const auto& b : s.buildings) m.push_back(DiagramObject{b, {}, {}, {}, 0});
    for (const auto& b : s.context) m.push_back(DiagramObject{b, "context", {}, {}, 0});
    return m;
}

}  // namespace

TEST(analysis_42a_sun_hours)
{
    SunlightParams p;  // 大寒 2026-01-20, 8-16 true solar time, Shanghai, 1-minute steps
    p.stepMinutes = 1;
    double each = 0;
    const auto suns = sunlightVectors(p, &each);
    CHECK_NEAR(each, 1, 1e-12);
    CHECK(suns.size() == 480);  // the sun is up all of 8-16 (it rises near 6:52 solar time)
    const std::vector<std::array<ON_3dPoint, 3>> none;
    const double south = sunlightHoursAt(P(0, 0, 0.9), ON_3dVector(0, -1, 0), none, p);
    const double east = sunlightHoursAt(P(0, 0, 0.9), ON_3dVector(1, 0, 0), none, p);
    const double north = sunlightHoursAt(P(0, 0, 0.9), ON_3dVector(0, 1, 0), none, p);
    std::printf("analysis_42a_sun_hours: open south %.3f h, east %.3f h, north %.3f h\n", south, east, north);
    CHECK_NEAR(south, 8, 1e-9);  // all of the period
    CHECK_NEAR(east, 4, 1e-9);   // the morning: the sun is east of the meridian before solar noon
    CHECK_NEAR(north, 0, 1e-9);

    // A wall 2 km long, D = 30 m to the south, H = 15 m above the window: the window sees the sun while its profile angle
    // (in the vertical plane through the window's normal) is above atan(H / D): tan(alt) / cos(azimuth from south) > H/D.
    const double D = 30, H = 15;
    const auto wall = geometryTriangles({box42a(-1000, -D - 1, 1000, -D, 0.9 + H, -5)});
    const double got = sunlightHoursAt(P(0, 0, 0.9), ON_3dVector(0, -1, 0), wall, p);
    // By hand: Cooper's declination for day 20, the hour angle from solar time, altitude and azimuth from the spherical
    // triangle.
    const double phi = p.latitude * ON_PI / 180, dec = 23.45 * std::sin(2 * ON_PI * (284 + 20) / 365.0) * ON_PI / 180;
    int minutes = 0;
    for (int m = 0; m < 480; ++m) {
        const double solar = 8 + (m + 0.5) / 60, w = (solar - 12) * 15 * ON_PI / 180;
        const double sinAlt = std::sin(phi) * std::sin(dec) + std::cos(phi) * std::cos(dec) * std::cos(w);
        const double alt = std::asin(sinAlt);
        // the sun's components: east, north, up
        const double e = -std::cos(dec) * std::sin(w), n = std::cos(phi) * std::sin(dec) - std::sin(phi) * std::cos(dec) * std::cos(w);
        const double southward = -n;  // towards the wall
        if (southward <= 0) continue;
        const double tanProfile = std::tan(alt) * std::sqrt(e * e + n * n) / southward;
        (void)e;
        if (tanProfile > H / D) ++minutes;
    }
    const double hand = minutes / 60.0;
    std::printf("analysis_42a_sun_hours: behind a %g m wall %g m away: %.3f h (by hand %.3f h)\n", H, D, got, hand);
    CHECK(got > 0.5 && got < 7.5);
    CHECK_NEAR(got, hand, 0.1);  // the two declinations differ by a few hundredths of a degree
    // A wall high enough to hide the noon sun: none.
    const auto high = geometryTriangles({box42a(-1000, -D - 1, 1000, -D, 0.9 + 40, -5)});
    CHECK_NEAR(sunlightHoursAt(P(0, 0, 0.9), ON_3dVector(0, -1, 0), high, p), 0, 1e-9);
    // 冬至: 9-15, an open south window gets the 6 hours.
    const SunlightStandard* dz = sunlightStandard("dongzhi");
    CHECK(dz && dz->month == 12 && dz->day == 22 && dz->start == 9 && dz->end == 15);
    if (dz) {
        SunlightParams q = p;
        q.month = dz->month, q.day = dz->day, q.start = dz->start, q.end = dz->end;
        CHECK_NEAR(sunlightHoursAt(P(0, 0, 0.9), ON_3dVector(0, -1, 0), none, q), 6, 1e-9);
    }
}

TEST(analysis_42a_sunlight_estate)
{
    // Two slabs 60 m long, 12 m deep, 10 floors (30 m); the rear one 20 m behind: its low floors are in the front one's
    // winter shadow.
    const auto front = box42a(0, 0, 60, 12, 30), rear = box42a(0, 32, 60, 44, 30);
    SunlightParams p;
    p.stepMinutes = 2;
    const SunlightResult r = computeSunlight({front, rear}, {front, rear}, p);
    std::printf("analysis_42a_sunlight_estate: %zu points, %zu rows in %.2f s\n", r.samples.size(), r.rows.size(), r.seconds);
    CHECK(r.names.size() == 2 && r.names[0] == "1#");
    // Points: the south facades (20 columns x 10 floors each) and the east and west ends (4 x 10 each: they get 4 hours
    // with nothing in the way, more than 2); no north facade.
    CHECK(r.samples.size() == 2 * (200 + 80));
    bool noNorth = true, sill = true;
    for (const auto& s : r.samples) {
        noNorth = noNorth && s.n.y < 0.5;
        const double above = std::fmod(s.p.z, 3.0);
        sill = sill && std::fabs(above - 0.9) < 1e-6;
    }
    CHECK(noNorth);
    CHECK(sill);
    CHECK(r.rows.size() == 20);
    const SunlightRow* f1 = nullptr;
    const SunlightRow* r1 = nullptr;
    const SunlightRow* r10 = nullptr;
    for (const auto& row : r.rows) {
        if (row.building == 0 && row.floor == 1) f1 = &row;
        if (row.building == 1 && row.floor == 1) r1 = &row;
        if (row.building == 1 && row.floor == 10) r10 = &row;
    }
    CHECK(f1 && f1->pass && f1->minHours >= 2);
    CHECK(r1 && !r1->pass && r1->failing > 0);
    CHECK(r10 && r10->pass);
    if (r1 && r10) std::printf("  rear slab: ground floor worst %.2f h, top floor worst %.2f h\n", r1->minHours, r10->minHours);
    const std::string table = sunlightTable(r);
    CHECK(table.rfind("building\tfloor\tmin_hours", 0) == 0);
    CHECK(table.find("2#\t1\t") != std::string::npos);
}

TEST(analysis_42a_wind_weighting)
{
    // One direction (north), mean 5 m/s, Weibull k = 2: c = 5 / Gamma(1.5) = 5.642; the speed exceeded 5% of the time is
    // c * sqrt(ln 20) = 9.765 m/s.
    const double c = 5 / 0.886226925452758;
    WindClimate one = windClimateGiven(8, {1, 0, 0, 0, 0, 0, 0, 0}, 5);
    CHECK(one.source == "given");
    std::vector<double> ratio(8, 1.0);
    CHECK_NEAR(windSpeedExceeded(one, ratio, 0.05), c * std::sqrt(std::log(20.0)), 1e-6);
    // The place doubles the wind: doubled.
    std::vector<double> twice(8, 2.0);
    CHECK_NEAR(windSpeedExceeded(one, twice, 0.05), 2 * c * std::sqrt(std::log(20.0)), 1e-6);
    // Half the time from the north (open, ratio 1), half from the south (sheltered, ratio 0): 0.5 exp(-(x/c)^2) = 0.05,
    // x = c sqrt(ln 10) = 8.561 m/s.
    WindClimate two = windClimateGiven(8, {1, 0, 0, 0, 1, 0, 0, 0}, 5);
    std::vector<double> r2 = {1, 1, 1, 1, 0, 1, 1, 1};
    CHECK_NEAR(windSpeedExceeded(two, r2, 0.05), c * std::sqrt(std::log(10.0)), 1e-6);
    CHECK_NEAR(windExceedance(two, r2, 0), 0.5, 1e-9);
    // Even: every direction an eighth.
    WindClimate even = windClimateGiven(8, {}, 5);
    CHECK(even.source == "even");
    CHECK_NEAR(even.frequency[3], 0.125, 1e-12);
    // An EPW file: 10 hours from the north at 10 m/s, 85 from the south at 2 m/s, 5 calm.
    namespace fs = std::filesystem;
    const fs::path f = fs::temp_directory_path() / ("sf42a_" + std::to_string(::getpid()) + ".epw");
    {
        std::ofstream o(f);
        for (int i = 0; i < 8; ++i) o << "HEADER,line\n";
        auto row = [&](double dir, double spd) {
            o << "2026,1,1,1,0,?,5,0,50,101325,0,0,0,0,0,0,0,0,0,0," << dir << "," << spd << ",0,0\n";
        };
        for (int i = 0; i < 10; ++i) row(0, 10);
        for (int i = 0; i < 85; ++i) row(180, 2);
        for (int i = 0; i < 5; ++i) row(0, 0);
        row(999, 999);  // missing: left out
    }
    WindClimate e;
    std::string why;
    CHECK(windClimateFromEpw(f.string(), 8, e, &why));
    CHECK_NEAR(e.frequency[0], 0.10, 1e-12);
    CHECK_NEAR(e.frequency[4], 0.85, 1e-12);
    CHECK_NEAR(e.calm, 0.05, 1e-12);
    CHECK(windPrevailing(e) == 4);
    // Above 5 m/s only the north hours (10%): 5% of the time the speed is above ... the north wind's 10 m/s (the
    // speeds are a step: the share drops from 10% to 0 at 10 m/s).
    CHECK_NEAR(windExceedance(e, ratio, 5), 0.10, 1e-12);
    CHECK_NEAR(windSpeedExceeded(e, ratio, 0.05), 10, 1e-6);
    // Sheltered from the north: the south wind's 2 m/s.
    std::vector<double> lee = {0, 1, 1, 1, 1, 1, 1, 1};
    CHECK_NEAR(windSpeedExceeded(e, lee, 0.05), 2, 1e-6);
    fs::remove(f);
    CHECK(!windClimateFromEpw((fs::temp_directory_path() / "no_such_42a.epw").string(), 8, e, &why) && !why.empty());
}

TEST(analysis_42a_seed)
{
    using namespace dn::nodes;
    CHECK(loadPack42a());
    AnalysisSetup s;
    s.buildings = {box42a(0, 0, 30, 20, 24), box42a(45, 10, 60, 40, 36)};
    s.sun = s.field = s.sight = false;
    s.quality = 1;
    auto speeds = [&](int seed) {
        AnalysisSetup t = s;
        t.windSeed = seed;
        Graph g;
        const AnalysisGraph ag = buildAnalysisGraph(t, g);
        std::string why;
        runAnalysisGraph(g, ag, nullptr, {}, &why);
        std::vector<double> v;
        // The wind field node: the first with a Speeds output of numbers.
        for (const NodeId id : ag.nodes)
            if (const NodeState* st = g.state(id); st && g.node(id)->kind.find("wind.field") != std::string::npos)
                for (const auto& x : st->outputs[2]) v.push_back(x.asNumber() ? *x.asNumber() : -1);
        return v;
    };
    const auto a = speeds(7), b = speeds(7), c = speeds(8);
    CHECK(!a.empty() && a.size() == b.size() && a.size() == c.size());
    size_t same = 0, differ = 0;
    for (size_t i = 0; i < a.size() && i < b.size(); ++i) same += a[i] == b[i];
    for (size_t i = 0; i < a.size() && i < c.size(); ++i) differ += a[i] != c[i];
    std::printf("analysis_42a_seed: %zu points; same seed: %zu equal; another seed: %zu differ\n", a.size(), same, differ);
    CHECK(same == a.size());
    CHECK(differ > a.size() / 4);
}

TEST(analysis_42a_sheets)
{
    using namespace dn::nodes;
    CHECK(loadPack42a());
    AnalysisSetup s = estate42a();
    s.sunlightCode = s.facadeRadiation = s.annualWind = true;
    s.windFrequencies = {3, 1, 1, 1, 2, 1, 1, 6};  // most from the north-west
    s.titles["sunlight_code"] = "SUNLIGHT  大寒日照";
    Graph g;
    const AnalysisGraph ag = buildAnalysisGraph(s, g);
    CHECK(ag.ok);
    CHECK(ag.facade && ag.extras && ag.extras->windByDirection.size() == 8 && ag.extras->annualStream);
    double last = -1, top = 0;
    bool rising = true;
    std::string why;
    const auto t0 = std::chrono::steady_clock::now();
    CHECK(runAnalysisGraph(g, ag, nullptr, [&](double f, const std::string&) {
        rising = rising && f >= last - 1e-9;
        last = f, top = std::max(top, f);
    }, &why));
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("analysis_42a_sheets: %zu nodes, %zu patches, %zu sunlight points in %.1f s (sunlight %.2f s) %s\n", ag.nodes.size(),
                ag.extras->patches.rings.size(), ag.extras->sunlight.samples.size(), secs, ag.extras->sunlight.seconds, why.c_str());
    CHECK(rising);
    CHECK_NEAR(top, 1, 1e-6);
    const AnalysisRequest rq = analysisRequestFor(s, g, ag, masses42a(s));
    CHECK(rq.sheets.size() == 4);
    if (rq.sheets.size() != 4) return;
    CHECK(rq.sheets[0].kind == "sunlight_code" && rq.sheets[1].kind == "sunlight_plan" && rq.sheets[2].kind == "facade_radiation" &&
          rq.sheets[3].kind == "annual_wind");
    CHECK(rq.sheets[0].title == "SUNLIGHT  大寒日照");
    // The rear rows' low floors are behind the front rows: some fail; the tall back row's top floors pass.
    size_t fail = 0;
    for (double h : rq.sheets[0].layers[0].values) fail += h < 2;
    CHECK(fail > 0 && fail < rq.sheets[0].layers[0].values.size());
    // Radiation: roofs get more than north walls.
    double roof = 0, northWall = 1e9;
    const auto& fl = rq.sheets[2].layers[0];
    for (size_t i = 0; i < fl.values.size(); ++i) {
        if (fl.vectors[i].z > 0.9) roof = std::max(roof, fl.values[i]);
        if (fl.vectors[i].y > 0.9) northWall = std::min(northWall, fl.values[i]);
    }
    std::printf("  radiation: roof up to %.0f, north walls from %.0f kWh/m2\n", roof, northWall);
    CHECK(roof > 2 * northWall);
    // The year's wind: a speed a point, rose of 8 summing to 1.
    const auto& wl = rq.sheets[3].layers[0];
    CHECK(wl.values.size() == wl.points.size() && wl.rose.size() == 8);
    double rs = 0, vmax = 0;
    for (double f : wl.rose) rs += f;
    for (double v : wl.values) vmax = std::max(vmax, v);
    CHECK_NEAR(rs, 1, 1e-9);
    CHECK(vmax > 0 && vmax < 40);
    const DiagramSheet sh = buildAnalysisDiagram(rq);
    CHECK(sh.tiles.size() == 4);
    const DiagramCheck c = checkAnalysisDiagram(sh, rq);
    for (const auto& p : c.problems) std::printf("  %s\n", p.c_str());
    CHECK(c.ok());
    // Red only where a floor fails; white dots where it passes; facade patches drawn on the buildings.
    size_t reds = 0, whites = 0, patches = 0;
    for (const auto& it : sh.tiles[0].items) reds += it.role == "fails", whites += it.role == "pass";
    for (const auto& it : sh.tiles[2].items) patches += it.role == "facade";
    std::printf("  sheet 1: %zu red, %zu white dots; sheet 3: %zu patches drawn\n", reds, whites, patches);
    CHECK(reds > 0 && whites > 0);
    CHECK(patches > 50);
    // The layers survive JSON.
    const auto back = parseAnalysisLayer(analysisLayerJson(rq.sheets[0].layers[0]));
    CHECK(back && back->owners == rq.sheets[0].layers[0].owners && back->levels == rq.sheets[0].layers[0].levels && back->names.size() == 6);
}

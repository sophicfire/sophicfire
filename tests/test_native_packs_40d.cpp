// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 40D (docs/commands/nodes.md, 原生节点包 and 环境分析包): the native node pack loader with the small test packs
// built from tests/nodepacks/test_pack.cpp, and the Environment pack (nodepacks/environment) through the loader: sun
// position against published reference values, radiation on an open horizontal plane against the EPW global horizontal
// sum (a synthetic EPW made here), the shadow of a unit box, sight lines past one obstacle.
#include <unistd.h>

#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <fstream>
#include <set>

#include "../nodepacks/environment/Solar.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NativePacks.h"
#include "core/nodes/ScriptNode.h"
#include "testing.h"
#include "timing.h"

using namespace dn::nodes;
namespace fs = std::filesystem;
using P = ON_3dPoint;

namespace {

#ifdef __APPLE__
const char* kExt = ".dylib";
#else
const char* kExt = ".so";
#endif

fs::path testPack(int v) { return fs::path(DNURBS_TEST_PACK_DIR) / ("test_pack_" + std::to_string(v) + kExt); }

fs::path freshDir(const std::string& name)
{
    const fs::path d = fs::temp_directory_path() / ("sf40d_" + std::to_string(::getpid()) + "_" + name);
    fs::remove_all(d);
    fs::create_directories(d);
    return d;
}

const NativePackStatus* statusOf(const std::vector<NativePackStatus>& all, const std::string& fileName)
{
    for (const NativePackStatus& s : all)
        if (fs::path(s.file).filename() == fileName) return &s;
    return nullptr;
}

bool contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

struct Run {
    Graph g;
    EvalContext ctx;
    void all()
    {
        Evaluator ev(g);
        ev.runAll(ctx);
    }
    std::vector<double> numbers(NodeId id, size_t o = 0)
    {
        std::vector<double> v;
        const NodeState* s = g.state(id);
        if (!s || o >= s->outputs.size()) return v;
        for (const Value& x : s->outputs[o])
            if (const auto c = convert(x, Type::Number)) v.push_back(*c->asNumber());
        return v;
    }
    std::string error(NodeId id)
    {
        const NodeState* s = g.state(id);
        return s ? s->error : std::string("no state");
    }
};

double sum(const std::vector<double>& v)
{
    double s = 0;
    for (double d : v) s += d;
    return s;
}

}  // namespace

TEST(native_packs_40d_loader)
{
    // Start from no packs at all: an earlier test in the same process may have left the built-in Environment pack
    // loaded (the full suite counted 7 packs here after batch 46's guide tests).
    unloadNativePacks();
    setBuiltInNativePackFolders({});
    const fs::path dir = freshDir("loader");
    for (int v : {1, 2, 3, 4, 5, 7}) fs::copy_file(testPack(v), dir / testPack(v).filename());
    std::vector<std::string> asked;
    setNativePackTrust([&](const std::string& path, const std::string& hash) {
        asked.push_back(fs::path(path).filename().string());
        return hash.size() == 64;
    });
    std::vector<std::string> logged;
    setNativePackLog([&](const std::string& s) { logged.push_back(s); });

    const auto packs = loadNodePacks(dir.string(), {});
    const auto& st = nativePacks();
    CHECK(st.size() == 6);
    CHECK(asked.size() == 6);  // every user library asked about before it was opened
    const NativePackStatus* good = statusOf(st, testPack(1).filename().string());
    CHECK(good && good->loaded && good->error.empty() && good->name == "Test Good" && good->version == "1.2.0" && good->kinds.size() == 3);
    const NativePackStatus* ver = statusOf(st, testPack(2).filename().string());
    CHECK(ver && !ver->loaded && contains(ver->error, "version 999") && contains(ver->error, "supports version 1"));
    const NativePackStatus* noEntry = statusOf(st, testPack(3).filename().string());
    CHECK(noEntry && !noEntry->loaded && contains(noEntry->error, "sophicfire_node_pack is missing"));
    const NativePackStatus* thrown = statusOf(st, testPack(4).filename().string());
    CHECK(thrown && !thrown->loaded && contains(thrown->error, "threw an exception while registering") && contains(thrown->error, "on purpose"));
    const NativePackStatus* dep = statusOf(st, testPack(5).filename().string());
    CHECK(dep && !dep->loaded && contains(dep->error, "needs Missing Pack 2.0 or later"));
    const NativePackStatus* notPack = statusOf(st, testPack(7).filename().string());
    CHECK(notPack && !notPack->loaded && contains(notPack->error, "sophicfire_node_pack_api is missing"));
    for (const NativePackStatus& s : st)
        if (!s.loaded) std::printf("  refused as it should be: %s: %s\n", fs::path(s.file).filename().string().c_str(), s.error.c_str());
    // Failed packs are listed (NodePluginList shows the problem in red); the log has a line for each.
    int problems = 0;
    for (const NodePack& p : packs) problems += int(p.problems.size());
    CHECK(problems == 5);
    CHECK(logged.size() >= 5);
    bool pluginLogged = false;
    for (const std::string& l : logged) pluginLogged = pluginLogged || l == "test pack registering";
    CHECK(pluginLogged);

    // The kinds run; the app goes on after the failures.
    const std::string add = "native:Test Good/add";
    CHECK(findKind(add) && findKind(add)->name == "Add Native" && findKind(add)->inputs.size() == 2);
    CHECK(userKindDescription(add) == "Adds A and B.");
    CHECK(nativeKindHelp(add) == "Help text of Add Native.");
    CHECK(contains(nativeKindIcon(add), "<svg"));
    Run r;
    const NodeId a = r.g.add(add), dflt = r.g.add(add), f = r.g.add("native:Test Good/fails"), t = r.g.add("native:Test Good/throws");
    r.g.setValue(a, "A", {Value::number(4)});
    r.g.setValue(a, "B", {Value::number(5)});
    r.all();
    CHECK(r.numbers(a) == std::vector<double>{9});
    CHECK(r.numbers(dflt) == std::vector<double>{3});  // the pack's defaults "1" and "2"
    CHECK(r.error(f) == "this node always fails");
    CHECK(contains(r.error(t), "boom in compute"));
    // Item by item: a list of three into A.
    const NodeId series = r.g.add("list.series");
    r.g.setValue(series, "Count", {Value::integer(3)});
    r.g.connect(series, "Series", a, "A");
    r.all();
    CHECK(r.numbers(a) == (std::vector<double>{5, 6, 7}));

    // Turned off in NodePluginList: hidden, and fails when run; on again: runs.
    loadNodePacks(dir.string(), {"Test Good"});
    CHECK(kindHidden(add));
    r.g.markAllDirty();
    r.all();
    CHECK(contains(r.error(a), "turned off"));
    loadNodePacks(dir.string(), {});
    CHECK(!kindHidden(add));
    r.g.markAllDirty();
    r.all();
    CHECK(r.numbers(a) == (std::vector<double>{5, 6, 7}));

    // A library not trusted is not opened; once trusted it loads (its dependency "Test Good" 1.0 is met).
    const fs::path dir2 = freshDir("dependent");
    fs::copy_file(testPack(6), dir2 / "dependent.dylib");
    setNativePackTrust([](const std::string&, const std::string&) { return false; });
    loadNodePacks(dir2.string(), {});
    const NativePackStatus* untrusted = statusOf(nativePacks(), "dependent.dylib");
    CHECK(untrusted && !untrusted->loaded && contains(untrusted->error, "not trusted"));
    CHECK(!findKind("native:Test Dependent/twice"));
    setNativePackTrust(nullptr);  // no check at all: refused too
    loadNodePacks(dir2.string(), {});
    CHECK(statusOf(nativePacks(), "dependent.dylib") && !statusOf(nativePacks(), "dependent.dylib")->loaded);
    setNativePackTrust([](const std::string&, const std::string&) { return true; });
    loadNodePacks(dir2.string(), {});
    const NativePackStatus* dependent = statusOf(nativePacks(), "dependent.dylib");
    CHECK(dependent && dependent->loaded);
    // "Test Good" (loaded from the first folder) stays loaded and listed.
    CHECK(statusOf(nativePacks(), testPack(1).filename().string()) && statusOf(nativePacks(), testPack(1).filename().string())->loaded);
    {
        Run r2;
        const NodeId tw = r2.g.add("native:Test Dependent/twice");
        r2.all();
        CHECK(r2.numbers(tw) == std::vector<double>{6});
    }
    // SHA-256 of "abc" (FIPS 180-4's example).
    CHECK(sha256Hex("abc", 3) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

    // Unloaded (the app quitting): the kinds stay known but fail plainly; loading again brings them back.
    unloadNativePacks();
    r.g.markAllDirty();
    r.all();
    CHECK(contains(r.error(a), "not loaded"));
    unloadNativePacks();  // twice is fine
    loadNodePacks(dir.string(), {});
    r.g.markAllDirty();
    r.all();
    CHECK(r.numbers(a) == (std::vector<double>{5, 6, 7}));
    unloadNativePacks();
    setNativePackTrust(nullptr);
    setNativePackLog(nullptr);
    loadNodePacks((dir / "none").string(), {});
    fs::remove_all(dir);
    fs::remove_all(dir2);
}

// ---------------------------------------------------------------- the Environment pack

namespace {

// Loads the built Environment pack as a built-in one (no trust question).
bool loadEnvironment()
{
    setBuiltInNativePackFolders({DNURBS_ENV_PACK_DIR});
    loadNodePacks(freshDir("env_user").string(), {});
    for (const NativePackStatus& s : nativePacks())
        if (s.name == "Environment") {
            if (!s.loaded) std::printf("  Environment pack not loaded: %s\n", s.error.c_str());
            return s.loaded && s.builtIn;
        }
    std::printf("  Environment pack not found in %s\n", DNURBS_ENV_PACK_DIR);
    return false;
}

void doneWithEnvironment()
{
    unloadNativePacks();
    setBuiltInNativePackFolders({});
    loadNodePacks(freshDir("env_user").string(), {});
}

std::shared_ptr<ON_Mesh> quadMesh(const std::vector<ON_3dPoint>& v, const std::vector<std::array<int, 4>>& f)
{
    auto m = std::make_shared<ON_Mesh>();
    for (const ON_3dPoint& p : v) m->SetVertex(m->VertexCount(), p);
    for (const auto& q : f) m->SetQuad(m->FaceCount(), q[0], q[1], q[2], q[3]);
    m->ComputeVertexNormals();
    return m;
}

// A box mesh, faces facing out.
std::shared_ptr<ON_Mesh> boxMesh(ON_3dPoint lo, ON_3dPoint hi)
{
    std::vector<ON_3dPoint> v;
    for (int i = 0; i < 8; ++i) v.emplace_back(i & 1 ? hi.x : lo.x, i & 2 ? hi.y : lo.y, i & 4 ? hi.z : lo.z);
    return quadMesh(v, {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}});
}

// A synthetic clear-sky year for 40 N, 105 W, UTC-7, made with formulas independent of the pack's (Cooper's
// declination, Spencer's equation of time, a simple clear-sky beam): GHI = DNI x sin(altitude) + DHI at mid-hour.
double writeSyntheticEpw(const fs::path& file)
{
    std::ofstream f(file);
    f << "LOCATION,Testville,-,Nowhere,Synthetic,000000,40.0,-105.0,-7.0,1600\n"
         "DESIGN CONDITIONS,0\nTYPICAL/EXTREME PERIODS,0\nGROUND TEMPERATURES,0\nHOLIDAYS/DAYLIGHT SAVINGS,No,0,0,0\n"
         "COMMENTS 1,Synthetic clear-sky year made by Sophicfire's test (not measured data)\nCOMMENTS 2,\n"
         "DATA PERIODS,1,1,Data,Thursday, 1/ 1,12/31\n";
    const double pi = 3.14159265358979323846, lat = 40 * pi / 180;
    double ghiSum = 0;
    int doy = 0;
    for (int m = 1; m <= 12; ++m)
        for (int d = 1; d <= sfenv::daysInMonth(2026, m); ++d) {
            ++doy;
            const double dec = 23.45 * pi / 180 * std::sin(2 * pi * (284 + doy) / 365.0);
            const double b = 2 * pi * (doy - 1) / 365.0;
            const double eot = 229.18 * (0.000075 + 0.001868 * std::cos(b) - 0.032077 * std::sin(b) - 0.014615 * std::cos(2 * b) - 0.04089 * std::sin(2 * b));
            for (int h = 1; h <= 24; ++h) {
                const double solar = (h - 0.5) + (4 * (-105.0 - 15 * -7.0) + eot) / 60.0;
                const double ha = 15 * (solar - 12) * pi / 180;
                const double sinAlt = std::sin(lat) * std::sin(dec) + std::cos(lat) * std::cos(dec) * std::cos(ha);
                double dni = 0, dhi = 0;
                if (sinAlt > 0.0) {
                    dni = sinAlt > 0.02 ? 1000 * std::pow(0.7, std::pow(1 / sinAlt, 0.678)) : 0;
                    dhi = 40 + 80 * sinAlt;
                }
                const double ghi = dni * std::max(0.0, sinAlt) + dhi;
                ghiSum += ghi;
                char line[256];
                std::snprintf(line, sizeof line, "2026,%d,%d,%d,60,?9?9?9?9E0?9?9?9?9?9?9?9?9?9?9?9?9?9*9*9?9?9?9,20.0,10.0,50,84000,9999,9999,9999,%.3f,%.3f,%.3f,999999,999999,999999,9999,180,3.0,5,5,9999,77777,9,999999999,999,0.99,0,88,0.0,0.0,0.0\n", m, d, h, ghi, dni, dhi);
                f << line;
            }
        }
    return ghiSum;
}

}  // namespace

// Published reference values (cited per check). The pack follows NOAA's solar calculator equations (Meeus).
TEST(native_packs_40d_sun_position)
{
    // Meeus, "Astronomical Algorithms" 2nd ed., Example 25.a: 1992 October 13.0 TD (JD 2448908.5), apparent
    // declination -7.78507 degrees (low-accuracy method). Example 28.b: equation of time on that date +13m 42.7s.
    const sfenv::SunPosition m = sfenv::sunAtJulianDay(2448908.5, 0, 0, 0, 0, false);
    std::printf("  Meeus 25.a declination %.5f (ref -7.78507), 28.b equation of time %.3f min (ref 13.712)\n", m.declination, m.equationOfTime);
    CHECK(std::fabs(m.declination - -7.78507) < 0.001);
    CHECK(std::fabs(m.equationOfTime - (13 + 42.7 / 60)) < 0.05);
    CHECK(std::fabs(sfenv::julianDay(1992, 10, 13, 0) - 2448908.5) < 1e-9);
    CHECK(std::fabs(sfenv::julianDay(2000, 1, 1, 12) - 2451545.0) < 1e-9);  // J2000.0 (Meeus ch. 7)

    CHECK(loadEnvironment());
    // Reda & Andreas, "Solar Position Algorithm for Solar Radiation Applications", NREL/TP-560-34302 (2003, rev. 2008),
    // the worked example: 17 October 2003, 12:30:30 local (UTC-7), 39.742476 N, 105.1786 W: topocentric zenith
    // 50.11162 degrees, azimuth 194.34024 degrees (from north, eastward). (SPA's own refraction uses 820 mbar, 11 C;
    // the NOAA equations a standard atmosphere: about 0.004 degrees apart here.)
    Run r;
    const NodeId sp = r.g.add("native:Environment/sun.position");
    CHECK(sp != 0);
    r.g.setValue(sp, "Latitude", {Value::number(39.742476)});
    r.g.setValue(sp, "Longitude", {Value::number(-105.1786)});
    r.g.setValue(sp, "Time Zone", {Value::number(-7)});
    r.g.setValue(sp, "Year", {Value::integer(2003)});
    r.g.setValue(sp, "Month", {Value::integer(10)});
    r.g.setValue(sp, "Day", {Value::integer(17)});
    r.g.setValue(sp, "Hour", {Value::number(12 + 30 / 60.0 + 30 / 3600.0)});
    r.all();
    CHECK(r.error(sp).empty());
    const auto alt = r.numbers(sp, 1), az = r.numbers(sp, 2);
    CHECK(alt.size() == 1 && az.size() == 1);
    if (alt.size() == 1 && az.size() == 1) {
        std::printf("  SPA example: zenith %.5f (ref 50.11162), azimuth %.5f (ref 194.34024)\n", 90 - alt[0], az[0]);
        CHECK(std::fabs((90 - alt[0]) - 50.11162) < 0.03);
        CHECK(std::fabs(az[0] - 194.34024) < 0.03);
    }
    // The vector: unit, its altitude and azimuth as given.
    const NodeState* s = r.g.state(sp);
    if (s && !s->outputs.empty() && !s->outputs[0].empty() && s->outputs[0][0].asVector()) {
        const ON_3dVector v = *s->outputs[0][0].asVector();
        CHECK(std::fabs(v.Length() - 1) < 1e-9);
        CHECK(std::fabs(std::asin(v.z) * 180 / ON_PI - alt[0]) < 1e-6);
    }
    // Bad input: an error, not a crash.
    r.g.setValue(sp, "Latitude", {Value::number(NAN)});
    r.all();
    CHECK(contains(r.error(sp), "Latitude"));
    r.g.setValue(sp, "Latitude", {Value::number(40)});
    r.g.setValue(sp, "Month", {Value::integer(2)});
    r.g.setValue(sp, "Day", {Value::integer(30)});
    r.all();
    CHECK(contains(r.error(sp), "no such day"));

    // Sun Path: 21 June at 40 N, hourly: noon altitude about 90 - 40 + 23.44; arcs; too many positions refused.
    const NodeId path = r.g.add("native:Environment/sun.path");
    r.g.setValue(path, "Start Month", {Value::integer(6)});
    r.g.setValue(path, "Start Day", {Value::integer(21)});
    r.g.setValue(path, "End Month", {Value::integer(6)});
    r.g.setValue(path, "End Day", {Value::integer(21)});
    r.g.setValue(path, "Longitude", {Value::number(-105)});
    r.g.setValue(path, "Latitude", {Value::number(40)});
    r.all();
    CHECK(r.error(path).empty());
    const auto alts = r.numbers(path, 2);
    double top = 0;
    for (double a : alts) top = std::max(top, a);
    std::printf("  sun path 21 June 40N: %zu hourly positions, highest %.2f degrees\n", alts.size(), top);
    CHECK(alts.size() >= 14 && alts.size() <= 16);
    CHECK(top > 72 && top < 73.6);
    CHECK(r.g.state(path)->outputs[5].size() == 1);  // one day arc
    r.g.setValue(path, "End Month", {Value::integer(12)});
    r.g.setValue(path, "End Day", {Value::integer(31)});
    r.g.setValue(path, "Hour Step", {Value::number(0.02)});
    r.all();
    CHECK(contains(r.error(path), "200,000"));
    doneWithEnvironment();
}

TEST(native_packs_40d_radiation)
{
    CHECK(loadEnvironment());
    const fs::path dir = freshDir("epw");
    const fs::path epw = dir / "synthetic.epw";
    const double ghi = writeSyntheticEpw(epw);
    Run r;
    const NodeId read = r.g.add("native:Environment/epw.read");
    r.g.setValue(read, "Path", {Value::text(epw.string())});
    // An open horizontal 10 x 10 plane of four faces, facing up.
    auto plane = quadMesh({P(0, 0, 0), P(5, 0, 0), P(10, 0, 0), P(0, 5, 0), P(5, 5, 0), P(10, 5, 0), P(0, 10, 0), P(5, 10, 0), P(10, 10, 0)},
                          {{0, 1, 4, 3}, {1, 2, 5, 4}, {3, 4, 7, 6}, {4, 5, 8, 7}});
    const NodeId rad = r.g.add("native:Environment/solar.radiation");
    r.g.setValue(rad, "Mesh", {Value::geometry(plane)});
    for (const char* p : {"Latitude", "Longitude", "Time Zone", "Direct Normal", "Diffuse Horizontal"}) CHECK(r.g.connect(read, p, rad, p));
    const auto t0 = std::chrono::steady_clock::now();
    r.all();
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK(r.error(read).empty());
    CHECK(r.error(rad).empty());
    if (!r.error(rad).empty()) std::printf("  radiation error: %s\n", r.error(rad).c_str());
    CHECK(r.numbers(read, 12).size() == 8760);
    CHECK(std::fabs(sum(r.numbers(read, 12)) - ghi) < 1);  // the reader gives back what was written
    const auto values = r.numbers(rad, 0);
    CHECK(values.size() == 4);
    const double expected = ghi / 1000.0;
    for (double v : values) {
        std::printf("  open horizontal face: %.2f kWh/m2 (EPW global horizontal sum %.2f, %+.2f%%)\n", v, expected, 100 * (v - expected) / expected);
        CHECK(std::fabs(v - expected) / expected < 0.03);
    }
    const auto total = r.numbers(rad, 2);
    CHECK(total.size() == 1 && std::fabs(total[0] - expected * 100) / (expected * 100) < 0.03);
    CHECK(r.g.state(rad)->outputs[1].size() == 1);  // the coloured mesh
    std::printf("  read EPW + radiation on 4 faces: %.0f ms\n", ms);

    // A roof over one face (and far to the south-west): that face loses most of its sky and sun; the others lose some.
    const NodeId ctx = r.g.add("native:Environment/solar.radiation");
    for (const char* p : {"Latitude", "Longitude", "Time Zone", "Direct Normal", "Diffuse Horizontal"}) r.g.connect(read, p, ctx, p);
    r.g.setValue(ctx, "Mesh", {Value::geometry(plane)});
    r.g.setValue(ctx, "Context", {Value::geometry(boxMesh(P(-20, -20, 1), P(5, 5, 1.5)))});
    r.all();
    const auto shaded = r.numbers(ctx, 0);
    CHECK(shaded.size() == 4);
    if (shaded.size() == 4) {
        std::printf("  under a roof: %.2f, beside it: %.2f %.2f %.2f kWh/m2\n", shaded[0], shaded[1], shaded[2], shaded[3]);
        CHECK(shaded[0] < 0.5 * expected);
        for (int i = 1; i < 4; ++i) CHECK(shaded[i] < values[i] && shaded[i] > shaded[0]);
    }
    // A file that is not an EPW: a plain error.
    std::ofstream(dir / "bad.epw") << "hello\n";
    r.g.setValue(read, "Path", {Value::text((dir / "bad.epw").string())});
    r.all();
    CHECK(contains(r.error(read), "LOCATION"));
    fs::remove_all(dir);
    doneWithEnvironment();
}

TEST(native_packs_40d_shadow_and_sight)
{
    CHECK(loadEnvironment());
    Run r;
    // A unit box (a polysurface: the host meshes it for the pack) on the ground.
    ON_3dPoint c[8] = {P(0, 0, 0), P(1, 0, 0), P(1, 1, 0), P(0, 1, 0), P(0, 0, 1), P(1, 0, 1), P(1, 1, 1), P(0, 1, 1)};
    std::shared_ptr<const ON_Geometry> box(ON_BrepBox(c));
    const NodeId sh = r.g.add("native:Environment/sun.shadow");
    r.g.setValue(sh, "Geometry", {Value::geometry(box)});
    // Sun due south at 45 degrees: the shadow reaches 1 north of the box: a 1 x 2 rectangle.
    r.g.setValue(sh, "Sun", {Value::vector(ON_3dVector(0, -1, 1))});
    r.all();
    CHECK(r.error(sh).empty());
    auto area = r.numbers(sh, 1);
    CHECK(area.size() == 1 && std::fabs(area[0] - 2) < 1e-6);
    const NodeState* s = r.g.state(sh);
    CHECK(s && s->outputs[0].size() == 1);
    if (s && s->outputs[0].size() == 1) {
        const ON_Geometry* g = s->outputs[0][0].asGeometry()->get();
        ON_BoundingBox bb = g->BoundingBox();
        std::printf("  unit box, sun south at 45: shadow area %.6f, from (%.3f,%.3f) to (%.3f,%.3f)\n", area[0], bb.m_min.x, bb.m_min.y, bb.m_max.x, bb.m_max.y);
        CHECK(bb.m_min.DistanceTo(ON_3dPoint(0, 0, 0)) < 1e-6 && bb.m_max.DistanceTo(ON_3dPoint(1, 2, 0)) < 1e-6);
    }
    // Sun to the south-west at 45 degrees altitude: the shadow is the square swept 1/sqrt(2) east and north: area 1 + sqrt(2).
    r.g.setValue(sh, "Sun", {Value::vector(ON_3dVector(-1, -1, std::sqrt(2.0)))});
    r.all();
    area = r.numbers(sh, 1);
    CHECK(area.size() == 1 && std::fabs(area[0] - (1 + std::sqrt(2.0))) < 1e-6);
    if (!area.empty()) std::printf("  sun south-west at 45: shadow area %.6f (expected %.6f)\n", area[0], 1 + std::sqrt(2.0));
    // On a plane 1 below the box: the 1 x 2 rectangle moved 1 north.
    r.g.setValue(sh, "Plane", {Value::plane(ON_Plane(ON_3dPoint(0, 0, -1), ON_3dVector(0, 0, 1)))});
    r.g.setValue(sh, "Sun", {Value::vector(ON_3dVector(0, -1, 1))});
    r.all();
    area = r.numbers(sh, 1);
    CHECK(area.size() == 1 && std::fabs(area[0] - 2) < 1e-6);
    if (r.g.state(sh)->outputs[0].size() == 1) {
        const ON_BoundingBox bb = r.g.state(sh)->outputs[0][0].asGeometry()->get()->BoundingBox();
        CHECK(bb.m_min.DistanceTo(ON_3dPoint(0, 1, -1)) < 1e-6 && bb.m_max.DistanceTo(ON_3dPoint(1, 3, -1)) < 1e-6);
    }
    // Sun below the plane: no shadow, a warning.
    r.g.setValue(sh, "Sun", {Value::vector(ON_3dVector(0, -1, -1))});
    r.all();
    area = r.numbers(sh, 1);
    CHECK(area.size() == 1 && area[0] == 0 && !r.g.state(sh)->warnings.empty());

    // Sight lines: one obstacle between the first point and the target; the second point looks past it.
    const NodeId sl = r.g.add("native:Environment/view.lines");
    r.g.setValue(sl, "Points", {Value::point(P(0, 0, 0)), Value::point(P(0, 5, 0))});
    r.g.setValue(sl, "Targets", {Value::point(P(10, 0, 0)), Value::point(P(10, 5, 0))});
    r.g.setValue(sl, "Obstacles", {Value::geometry(boxMesh(P(4, -1, -1), P(6, 1, 1)))});
    r.all();
    CHECK(r.error(sl).empty());
    const auto counts = r.numbers(sl, 3), percent = r.numbers(sl, 4), seen = r.numbers(sl, 2);
    std::printf("  sight lines: counts %zu, seen", counts.size());
    for (double d : seen) std::printf(" %g", d);
    std::printf("\n");
    CHECK(counts == (std::vector<double>{1, 2}));
    CHECK(percent == (std::vector<double>{50, 100}));
    CHECK(seen == (std::vector<double>{0, 1, 1, 1}));
    CHECK(r.g.state(sl)->outputs[0].size() == 3 && r.g.state(sl)->outputs[1].size() == 1);

    // Sunlight hours: a face under a roof gets none of the noon sun, an open one all.
    const NodeId hrs = r.g.add("native:Environment/sun.hours");
    r.g.setValue(hrs, "Mesh", {Value::geometry(quadMesh({P(0, 0, 0), P(1, 0, 0), P(1, 1, 0), P(0, 1, 0), P(5, 0, 0), P(6, 0, 0), P(6, 1, 0), P(5, 1, 0)},
                                                        {{0, 1, 2, 3}, {4, 5, 6, 7}}))});
    r.g.setValue(hrs, "Context", {Value::geometry(boxMesh(P(-1, -1, 2), P(2, 2, 2.2)))});
    r.g.setValue(hrs, "Sun", {Value::vector(ON_3dVector(0, -0.3, 1)), Value::vector(ON_3dVector(0.2, -0.3, 1)), Value::vector(ON_3dVector(-0.2, -0.3, 1))});
    r.all();
    CHECK(r.error(hrs).empty());
    CHECK(r.numbers(hrs, 0) == (std::vector<double>{0, 3}));
    doneWithEnvironment();
}

// 40G's rules for the new kinds: every input of every Environment kind given NaN, infinity, a huge number, an empty
// value: no crash, no hang; an error or a result.
TEST(native_packs_40d_bad_inputs)
{
    CHECK(loadEnvironment());
    const double inf = std::numeric_limits<double>::infinity();
    int runs = 0, errors = 0;
    for (const NativePackStatus& st : nativePacks())
        for (const std::string& key : st.kinds) {
            const NodeKind* k = findKind(key);
            if (!k) continue;
            for (size_t i = 0; i < k->inputs.size(); ++i)
                for (int special = 0; special < 5; ++special) {
                    Run r;
                    const NodeId id = r.g.add(key);
                    const Port& p = k->inputs[i];
                    Data d;
                    switch (special) {
                    case 0: d = {Value::number(NAN)}; break;
                    case 1: d = {Value::number(inf)}; break;
                    case 2: d = {Value::number(1e300)}; break;
                    case 3: d = {Value::integer(1LL << 40)}; break;
                    default: d = {Value{}}; break;
                    }
                    if (p.type == Type::Point || p.type == Type::Vector) d = {Value::point(P(special == 0 ? NAN : inf, 0, 1e300))};
                    if (p.type == Type::Geometry) d = special == 4 ? Data{Value{}} : Data{Value::geometry(boxMesh(P(0, 0, 0), P(special == 0 ? NAN : 1e300, 1, 1)))};
                    r.g.setValue(id, p.name, d);
                    const auto t0 = std::chrono::steady_clock::now();
                    r.all();
                    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
                    ++runs;
                    if (!r.error(id).empty()) ++errors;
                    if (s > 5) std::printf("  slow: %s %s special %d: %.1f s\n", key.c_str(), p.name.c_str(), special, s);
                    CHECK(s < testing::loadScaled(5));
                }
        }
    std::printf("  %d runs with special values, %d gave an error, none crashed\n", runs, errors);
    CHECK(runs > 200);
    doneWithEnvironment();
}

// ---------------------------------------------------------------- card 41A: shadow areas joined, ground reflection

namespace {

// A prism: the polygon (anticlockwise seen from above) from z 0 to `height`, faces out.
std::shared_ptr<ON_Mesh> prismMesh(const std::vector<ON_2dPoint>& poly, double height)
{
    auto m = std::make_shared<ON_Mesh>();
    const int n = int(poly.size());
    for (const ON_2dPoint& p : poly) m->SetVertex(m->VertexCount(), ON_3dPoint(p.x, p.y, 0));
    for (const ON_2dPoint& p : poly) m->SetVertex(m->VertexCount(), ON_3dPoint(p.x, p.y, height));
    for (int i = 0; i < n; ++i) m->SetQuad(m->FaceCount(), i, (i + 1) % n, n + (i + 1) % n, n + i);
    // The caps by ear clipping (the polygon need not be star-shaped: a U is not).
    std::vector<int> left(poly.size());
    for (int i = 0; i < n; ++i) left[size_t(i)] = i;
    auto cross2 = [&](int a, int b, int c) {
        return (poly[b].x - poly[a].x) * (poly[c].y - poly[a].y) - (poly[b].y - poly[a].y) * (poly[c].x - poly[a].x);
    };
    for (int guard = 0; left.size() > 3 && guard < 1000; ++guard)
        for (size_t k = 0; k < left.size(); ++k) {
            const int a = left[(k + left.size() - 1) % left.size()], b = left[k], c = left[(k + 1) % left.size()];
            if (cross2(a, b, c) <= 0) continue;  // not convex here
            bool empty = true;
            for (int q : left)
                if (q != a && q != b && q != c && cross2(a, b, q) >= 0 && cross2(b, c, q) >= 0 && cross2(c, a, q) >= 0) empty = false;
            if (!empty) continue;
            m->SetTriangle(m->FaceCount(), n + a, n + b, n + c);  // top, up
            m->SetTriangle(m->FaceCount(), a, c, b);              // bottom, down
            left.erase(left.begin() + long(k));
            break;
        }
    m->SetTriangle(m->FaceCount(), n + left[0], n + left[1], n + left[2]);
    m->SetTriangle(m->FaceCount(), left[0], left[2], left[1]);
    m->ComputeVertexNormals();
    return m;
}

bool insidePolygon(const std::vector<ON_2dPoint>& poly, double x, double y)
{
    bool in = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++)
        if ((poly[i].y > y) != (poly[j].y > y) && x < (poly[j].x - poly[i].x) * (y - poly[i].y) / (poly[j].y - poly[i].y) + poly[i].x) in = !in;
    return in;
}

// The prism's shadow on z = 0 counted on a grid (independent of the pack): a ground point is in shadow when, going up
// towards the sun, it passes inside the prism at some height.
double sampledShadow(const std::vector<ON_2dPoint>& poly, double height, ON_3dVector sun, double x0, double y0, double x1, double y1)
{
    const int n = 400, hs = 300;
    const double dx = (x1 - x0) / n, dy = (y1 - y0) / n;
    int count = 0;
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j) {
            const double x = x0 + (i + 0.5) * dx, y = y0 + (j + 0.5) * dy;
            for (int k = 0; k <= hs; ++k) {
                const double h = height * k / hs;
                if (insidePolygon(poly, x + sun.x / sun.z * h, y + sun.y / sun.z * h)) {
                    ++count;
                    break;
                }
            }
        }
    return count * dx * dy;
}

}  // namespace

TEST(native_packs_41a_shadow_joined)
{
    CHECK(loadEnvironment());
    Run r;
    const NodeId sh = r.g.add("native:Environment/sun.shadow");
    // Two boxes that overlap, the sun straight above: 2 + 2 - 1 = 3 (each loop alone adds up to 4).
    r.g.setValue(sh, "Geometry", {Value::geometry(boxMesh(P(0, 0, 0), P(2, 1, 1))), Value::geometry(boxMesh(P(0, 0, 0), P(1, 2, 1)))});
    r.g.setValue(sh, "Sun", {Value::vector(ON_3dVector(0, 0, 1))});
    r.all();
    auto area = r.numbers(sh, 1);
    CHECK(r.error(sh).empty() && area.size() == 1 && std::fabs(area[0] - 3) < 1e-9);
    if (area.size() == 1) std::printf("  two overlapping boxes, sun above: %.6f (expected 3)\n", area[0]);
    // A frame of four boxes around a hole: 9 - 1 = 8 (the four loops add up to 12; the hole is not in shadow).
    r.g.setValue(sh, "Geometry", {Value::geometry(boxMesh(P(0, 0, 0), P(3, 1, 1))), Value::geometry(boxMesh(P(0, 2, 0), P(3, 3, 1))),
                                  Value::geometry(boxMesh(P(0, 0, 0), P(1, 3, 1))), Value::geometry(boxMesh(P(2, 0, 0), P(3, 3, 1)))});
    r.all();
    area = r.numbers(sh, 1);
    CHECK(area.size() == 1 && std::fabs(area[0] - 8) < 1e-9);
    if (area.size() == 1) std::printf("  frame of four boxes, sun above: %.6f (expected 8)\n", area[0]);
    // The unit box of 40D: still exact.
    r.g.setValue(sh, "Geometry", {Value::geometry(boxMesh(P(0, 0, 0), P(1, 1, 1)))});
    r.g.setValue(sh, "Sun", {Value::vector(ON_3dVector(-1, -1, std::sqrt(2.0)))});
    r.all();
    area = r.numbers(sh, 1);
    CHECK(area.size() == 1 && std::fabs(area[0] - (1 + std::sqrt(2.0))) < 1e-9);
    // Concave: an L and a U, the sun from several sides (low ones too): against the shadow counted on a grid.
    const std::vector<ON_2dPoint> ell = {ON_2dPoint(0, 0), ON_2dPoint(4, 0), ON_2dPoint(4, 1), ON_2dPoint(1, 1), ON_2dPoint(1, 4), ON_2dPoint(0, 4)};
    const std::vector<ON_2dPoint> you = {ON_2dPoint(0, 0), ON_2dPoint(5, 0), ON_2dPoint(5, 4), ON_2dPoint(4, 4), ON_2dPoint(4, 1), ON_2dPoint(1, 1), ON_2dPoint(1, 4), ON_2dPoint(0, 4)};
    struct Case {
        const char* name;
        const std::vector<ON_2dPoint>* poly;
        ON_3dVector sun;
    };
    const Case cases[] = {{"L, sun from the inner corner side", &ell, ON_3dVector(1, 1, 0.8)},
                          {"L, sun low from the north-east", &ell, ON_3dVector(1, 0.6, 0.35)},
                          {"L, sun from the south-west", &ell, ON_3dVector(-1, -1, 1)},
                          {"U, sun low into its opening", &you, ON_3dVector(0.2, 1, 0.4)},
                          {"U, sun low from the side", &you, ON_3dVector(1, 0.3, 0.3)}};
    for (const Case& c : cases) {
        r.g.setValue(sh, "Geometry", {Value::geometry(prismMesh(*c.poly, 2))});
        r.g.setValue(sh, "Sun", {Value::vector(c.sun)});
        r.all();
        area = r.numbers(sh, 1);
        CHECK(r.error(sh).empty() && area.size() == 1);
        if (area.size() != 1) continue;
        const double reach = 2 / c.sun.z;
        const double sampled = sampledShadow(*c.poly, 2, c.sun, -reach * std::fabs(c.sun.x) - 1, -reach * std::fabs(c.sun.y) - 1,
                                             6 + reach * std::fabs(c.sun.x), 6 + reach * std::fabs(c.sun.y));
        double loops = 0;  // what 40D gave: each loop's own area, added up
        for (const Value& v : r.g.state(sh)->outputs[0])
            if (const auto* g = v.asGeometry(); g && *g)
                if (const auto* pc = ON_PolylineCurve::Cast(g->get()); pc && pc->IsClosed()) {
                    double a = 0;
                    const ON_Polyline& pl = pc->m_pline;
                    for (int i = 0; i + 1 < pl.Count(); ++i) a += pl[i].x * pl[i + 1].y - pl[i + 1].x * pl[i].y;
                    loops += std::fabs(a) / 2;
                }
        std::printf("  %s: %.4f (counted on a grid %.4f, %+.2f%%; loops added up %.4f, %zu loops)\n", c.name, area[0], sampled,
                    100 * (area[0] - sampled) / sampled, loops, r.g.state(sh)->outputs[0].size());
        CHECK(std::fabs(area[0] - sampled) / sampled < 0.01);
        CHECK(area[0] <= loops + 1e-9);
    }
    doneWithEnvironment();
}

TEST(native_packs_41a_ground_reflection)
{
    CHECK(loadEnvironment());
    const fs::path dir = freshDir("epw41");
    const fs::path epw = dir / "synthetic.epw";
    const double ghi = writeSyntheticEpw(epw) / 1000.0;
    Run r;
    const NodeId read = r.g.add("native:Environment/epw.read");
    r.g.setValue(read, "Path", {Value::text(epw.string())});
    auto radiation = [&](std::shared_ptr<ON_Mesh> mesh, const Data& albedo, const Data& context) {
        const NodeId rad = r.g.add("native:Environment/solar.radiation");
        r.g.setValue(rad, "Mesh", {Value::geometry(mesh)});
        if (!albedo.empty()) r.g.setValue(rad, "Albedo", albedo);
        if (!context.empty()) r.g.setValue(rad, "Context", context);
        for (const char* p : {"Latitude", "Longitude", "Time Zone", "Direct Normal", "Diffuse Horizontal"}) r.g.connect(read, p, rad, p);
        r.all();
        const auto v = r.numbers(rad, 0);
        const std::string e = r.error(rad);
        return std::make_pair(v.size() == 1 ? v[0] : NAN, e);
    };
    // An open wall facing south, from the ground up: the ground adds albedo x global horizontal / 2.
    auto wall = quadMesh({P(0, 0, 0), P(1, 0, 0), P(1, 0, 1), P(0, 0, 1)}, {{0, 1, 2, 3}});
    const auto none = radiation(wall, {Value::number(0)}, {});
    const auto standard = radiation(wall, {}, {});  // the default, 0.2
    const auto snow = radiation(wall, {Value::number(0.8)}, {});
    CHECK(none.second.empty() && standard.second.empty() && snow.second.empty());
    const double expectedWall = 0.2 * ghi / 2;
    std::printf("  south wall: %.2f without the ground, %.2f with albedo 0.2 (+%.2f, expected +%.2f), %.2f with 0.8\n", none.first, standard.first,
                standard.first - none.first, expectedWall, snow.first);
    CHECK(std::fabs((standard.first - none.first) - expectedWall) / expectedWall < 0.03);
    CHECK(std::fabs((snow.first - none.first) - 4 * expectedWall) / (4 * expectedWall) < 0.03);
    // An open face looking straight down: only the ground, albedo x global horizontal.
    auto down = quadMesh({P(0, 0, 2), P(0, 1, 2), P(1, 1, 2), P(1, 0, 2)}, {{0, 1, 2, 3}});
    const auto under = radiation(down, {}, {});
    std::printf("  face looking down: %.2f (expected %.2f)\n", under.first, 0.2 * ghi);
    CHECK(std::fabs(under.first - 0.2 * ghi) / (0.2 * ghi) < 0.03);
    // The same face 1 above a wide block: it sees the block, not the ground.
    const auto overBlock = radiation(down, {}, {Value::geometry(boxMesh(P(-50, -50, 0), P(50, 50, 1)))});
    std::printf("  looking down 1 above a wide block: %.3f\n", overBlock.first);
    CHECK(overBlock.second.empty() && overBlock.first < 0.05 * 0.2 * ghi);
    // A face looking up gets nothing from the ground (the 40D numbers stay).
    auto up = quadMesh({P(0, 0, 0), P(1, 0, 0), P(1, 1, 0), P(0, 1, 0)}, {{0, 1, 2, 3}});
    const auto upNone = radiation(up, {Value::number(0)}, {}), upStd = radiation(up, {}, {});
    CHECK(std::fabs(upNone.first - upStd.first) < 1e-9);
    // Bad albedo: an error.
    CHECK(contains(radiation(wall, {Value::number(1.5)}, {}).second, "Albedo"));
    CHECK(contains(radiation(wall, {Value::number(NAN)}, {}).second, "Albedo"));
    fs::remove_all(dir);
    doneWithEnvironment();
}

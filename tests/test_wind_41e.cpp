// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 41E (docs/commands/wind.md): the fast wind solver (nodepacks/environment/Lbm.h) and the Environment pack's
// wind kinds (Wind Field, Streamlines, Wind Comfort) through the native pack loader.
//  - wind_41e_mass: a closed box keeps its mass; an open channel's mass settles.
//  - wind_41e_stability: near-inviscid runs (tau0 0.5001) with sharp blocks stay finite and bounded.
//  - wind_41e_symmetry: a block centred on the wind axis gives a mirror-symmetric field (2D and 3D).
//  - wind_41e_cube: flow round a surface-mounted cube against Martinuzzi & Tropea (1993): recirculation length behind
//    the cube and the stagnation point on its front face.
//  - wind_41e_passage: two parallel buildings (Blocken, Carmeliet & Stathopoulos 2007 / Stathopoulos & Storms 1986):
//    the speed-up along the passage centre line.
//  - wind_41e_speed: a 300 m x 300 m block as a 2D slice and coarse 3D (times printed).
//  - wind_41e_nodes: Streamlines and Wind Comfort on a slice.
//  - wind_41e_bad_inputs: every input of the three kinds with NaN, inf, 1e300, 2^40 and empty (the 40G rules).
// The heavy ones print their numbers; the tolerances are the card's "trends and magnitudes right".
#include <atomic>
#include <unistd.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <thread>

#include "../nodepacks/environment/Lbm.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/Limits.h"
#include "core/nodes/NativePacks.h"
#include "core/nodes/ScriptNode.h"
#include "testing.h"
#include "timing.h"

using namespace dn::nodes;
namespace fs = std::filesystem;
namespace lbm = sfenv::wind;
using P = ON_3dPoint;

namespace {

fs::path freshDir(const std::string& name)
{
    const fs::path d = fs::temp_directory_path() / ("sf41e_" + std::to_string(::getpid()) + "_" + name);
    fs::remove_all(d);
    fs::create_directories(d);
    return d;
}

bool loadEnvironment()
{
    setBuiltInNativePackFolders({DNURBS_ENV_PACK_DIR});
    loadNodePacks(freshDir("env_user").string(), {});
    for (const NativePackStatus& s : nativePacks())
        if (s.name == "Environment") return s.loaded && s.builtIn;
    return false;
}

void doneWithEnvironment()
{
    unloadNativePacks();
    setBuiltInNativePackFolders({});
    loadNodePacks(freshDir("env_user").string(), {});
}

std::shared_ptr<ON_Mesh> boxMesh(P lo, P hi)
{
    auto m = std::make_shared<ON_Mesh>();
    for (int i = 0; i < 8; ++i) m->SetVertex(i, P(i & 1 ? hi.x : lo.x, i & 2 ? hi.y : lo.y, i & 4 ? hi.z : lo.z));
    const int f[6][4] = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
    for (int k = 0; k < 6; ++k) m->SetQuad(k, f[k][0], f[k][1], f[k][2], f[k][3]);
    m->ComputeVertexNormals();
    return m;
}

struct Run {
    Graph g;
    EvalContext ctx;
    void all()
    {
        Evaluator ev(g);
        ev.runAll(ctx);
    }
    const Data* out(NodeId id, size_t o)
    {
        const NodeState* s = g.state(id);
        return s && o < s->outputs.size() ? &s->outputs[o] : nullptr;
    }
    std::vector<double> numbers(NodeId id, size_t o)
    {
        std::vector<double> v;
        if (const Data* d = out(id, o))
            for (const Value& x : *d)
                if (const auto c = convert(x, Type::Number)) v.push_back(*c->asNumber());
        return v;
    }
    std::vector<ON_3dVector> vectors(NodeId id, size_t o)
    {
        std::vector<ON_3dVector> v;
        if (const Data* d = out(id, o))
            for (const Value& x : *d)
                if (const ON_3dVector* p = x.asVector()) v.push_back(*p);
        return v;
    }
    std::string error(NodeId id)
    {
        const NodeState* s = g.state(id);
        return s ? s->error : std::string("no state");
    }
};

double seconds(std::chrono::steady_clock::time_point t0) { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); }

// Sign change of f between consecutive samples (linear), the last one along the list (or first when `first`).
double crossing(const std::vector<double>& at, const std::vector<double>& f, bool first, bool negToPos)
{
    double found = NAN;
    for (size_t i = 0; i + 1 < f.size(); ++i) {
        const bool hit = negToPos ? (f[i] < 0 && f[i + 1] >= 0) : (f[i] >= 0 && f[i + 1] < 0);
        if (!hit) continue;
        found = at[i] + (at[i + 1] - at[i]) * f[i] / (f[i] - f[i + 1]);
        if (first) break;
    }
    return found;
}

// Lifts the per-node time limit for the heavy runs (a busy machine), restoring it afterwards.
struct LongRuns {
    RunLimits old = runLimits();
    LongRuns()
    {
        RunLimits l = old;
        l.seconds = 1200;  // the cloud's machines have two processors for it
        setRunLimits(l);
    }
    ~LongRuns() { setRunLimits(old); }
};

}  // namespace

TEST(wind_41e_mass)
{
    // A closed box (no-slip walls all round) with a swirling start and a block inside: bounce-back keeps the mass.
    for (int nz : {1, 12}) {
        lbm::Config c;
        c.nx = 32, c.ny = 24, c.nz = nz, c.closed = true, c.tau0 = 0.52, c.threads = 4;
        c.inlet.assign(size_t(nz), 0.f);
        std::vector<uint8_t> solid(size_t(c.nx) * c.ny * nz, 0);
        for (int z = 0; z < std::max(1, nz / 2); ++z)
            for (int y = 8; y < 14; ++y)
                for (int x = 12; x < 18; ++x) solid[size_t(x) + size_t(c.nx) * (size_t(y) + size_t(c.ny) * size_t(z))] = 1;
        lbm::Solver s(c, solid);
        s.init([&](int x, int y, int z, float u[3]) {
            u[0] = 0.05f * std::sin(6.2832f * y / c.ny), u[1] = 0.05f * std::sin(6.2832f * x / c.nx), u[2] = nz > 1 ? 0.02f * std::sin(3.1416f * z / nz) : 0.f;
        });
        const double m0 = s.mass();
        for (int k = 0; k < 2000; ++k) s.step();
        const double m1 = s.mass();
        std::printf("  closed %s box: mass %.6f -> %.6f (relative change %.2e)\n", nz > 1 ? "3D" : "2D", m0, m1, std::fabs(m1 - m0) / m0);
        CHECK(s.healthy());
        CHECK(std::fabs(m1 - m0) / m0 < 1e-5);
    }
    // An open channel with a block: inflow and outflow balance, so the mass settles. Vortex shedding makes it swing
    // a little (weakly compressible), so the means over two later passes are compared (< 0.5%).
    lbm::Config c;
    c.nx = 120, c.ny = 48, c.nz = 1, c.sponge = 10, c.smagorinsky = 0.25;
    c.inlet.assign(1, 0.1f);
    std::vector<uint8_t> solid(size_t(c.nx) * c.ny, 0);
    for (int y = 20; y < 28; ++y)
        for (int x = 30; x < 38; ++x) solid[size_t(x) + size_t(c.nx) * size_t(y)] = 1;
    lbm::Solver s(c, solid);
    s.init();
    const double m0 = s.mass();
    for (int k = 0; k < 1200; ++k) s.step();
    double pass[2] = {0, 0};
    for (int p = 0; p < 2; ++p)
        for (int k = 0; k < 1200; ++k) {
            s.step();
            if (k % 20 == 0) pass[p] += s.mass() / 60;
        }
    std::printf("  open channel: mass at the start %.2f, mean over pass 2 %.2f, pass 3 %.2f (%.3f%% apart)\n", m0, pass[0], pass[1],
                100 * std::fabs(pass[1] - pass[0]) / pass[0]);
    CHECK(s.healthy());
    CHECK(std::fabs(pass[1] - pass[0]) / pass[0] < 0.005);
    CHECK(std::fabs(pass[1] - m0) / m0 < 0.02);
}

TEST(wind_41e_stability)
{
    // Almost no molecular viscosity: only the regularised collision and the Smagorinsky model hold it.
    for (int nz : {1, 16}) {
        lbm::Config c;
        c.nx = 96, c.ny = 96, c.nz = nz, c.tau0 = 0.5001, c.smagorinsky = nz > 1 ? 0.17 : 0.25, c.sponge = 8, c.turbulence = 0.2, c.turbulenceScale = 8;
        c.inlet.resize(size_t(nz));
        for (int z = 0; z < nz; ++z) c.inlet[size_t(z)] = nz > 1 ? 0.1f * float(std::pow((z + 0.5) / nz, 0.25)) : 0.1f;
        std::vector<uint8_t> solid(size_t(c.nx) * c.ny * nz, 0);
        for (int z = 0; z < std::max(1, nz / 2); ++z)
            for (int y = 0; y < c.ny; ++y)
                for (int x = 0; x < c.nx; ++x) {
                    const bool a = x >= 20 && x < 30 && y >= 36 && y < 46, b = x >= 40 && x < 46 && y >= 50 && y < 64;
                    if (a || b) solid[size_t(x) + size_t(c.nx) * (size_t(y) + size_t(c.ny) * size_t(z))] = 1;
                }
        lbm::Solver s(c, solid);
        s.init();
        double umax = 0;
        for (int k = 0; k < 4000; ++k) {
            s.step();
            if (k % 500 == 499) {
                CHECK(s.healthy());
                for (size_t i = 0; i < s.cells(); ++i) {
                    double u[3];
                    s.velocity(i, u);
                    umax = std::max(umax, std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]));
                }
            }
        }
        std::printf("  %s, tau0 0.5001, 4000 steps: healthy, largest speed %.3f (inlet 0.1)\n", nz > 1 ? "3D" : "2D", umax);
        CHECK(s.healthy());
        CHECK(umax < 0.45);
    }
}

TEST(wind_41e_symmetry)
{
    // A block on the axis of a symmetric channel, steady inflow: the field is a mirror image across the axis
    // (u_x even, u_y odd), until round-off lets vortex shedding start; checked early, to round-off.
    for (int nz : {1, 10}) {
        lbm::Config c;
        c.nx = 80, c.ny = 40, c.nz = nz, c.sponge = 8, c.threads = 3;
        c.inlet.resize(size_t(nz));
        for (int z = 0; z < nz; ++z) c.inlet[size_t(z)] = nz > 1 ? 0.1f * float(std::pow((z + 0.5) / nz, 0.2)) : 0.1f;
        std::vector<uint8_t> solid(size_t(c.nx) * c.ny * nz, 0);
        for (int z = 0; z < std::max(1, nz / 2); ++z)
            for (int y = 16; y < 24; ++y)
                for (int x = 20; x < 28; ++x) solid[size_t(x) + size_t(c.nx) * (size_t(y) + size_t(c.ny) * size_t(z))] = 1;
        lbm::Solver s(c, solid);
        s.init();
        for (int k = 0; k < 400; ++k) s.step();
        double worst = 0, scale = 0;
        for (int z = 0; z < nz; ++z)
            for (int y = 0; y < c.ny / 2; ++y)
                for (int x = 0; x < c.nx; ++x) {
                    double a[3], b[3];
                    s.velocity(s.index(x, y, z), a);
                    s.velocity(s.index(x, c.ny - 1 - y, z), b);
                    worst = std::max({worst, std::fabs(a[0] - b[0]), std::fabs(a[1] + b[1]), std::fabs(a[2] - b[2])});
                    scale = std::max(scale, std::fabs(a[1]));
                }
        std::printf("  %s mirror test after 400 steps: largest asymmetry %.2e (largest cross speed %.3f)\n", nz > 1 ? "3D" : "2D", worst, scale);
        CHECK(scale > 0.005);  // there is a cross flow to compare
        CHECK(worst < 1e-4);
    }
}

TEST(wind_41e_cube)
{
    // Martinuzzi & Tropea, "The flow around surface-mounted, prismatic obstacles placed in a fully developed channel
    // flow", J. Fluids Eng. 115 (1993) 85-92; cube of height H in a channel 2H high, Re_H = 40,000. Quoted in the
    // ERCOFTAC knowledge base (UFR 3-14): front separation 1.040 H ahead of the cube, reattachment 1.612 H behind it.
    // The stagnation point on the front face of a cube in a boundary layer is near 0.6-0.7 H (Castro & Robins,
    // J. Fluid Mech. 79 (1977) 307-335; Pancholy et al. 2017, arXiv:1703.08963: Cp max 0.73 at 0.6 H).
    // Here: a 10 m cube, a 1/7 power-law profile, our default domain (not a 2H channel), cell H/10.
    LongRuns longRuns;
    CHECK(loadEnvironment());
    Run r;
    const NodeId w = r.g.add("native:Environment/wind.field");
    CHECK(w != 0);
    r.g.setValue(w, "Buildings", {Value::geometry(boxMesh(P(-5, -5, 0), P(5, 5, 10)))});
    r.g.setValue(w, "Direction", {Value::number(270)});  // from the west: blows along +x
    r.g.setValue(w, "Exponent", {Value::number(1.0 / 7)});
    r.g.setValue(w, "3D", {Value::boolean(true)});
    r.g.setValue(w, "Cell Size", {Value::number(1.0)});
    r.g.setValue(w, "Quality", {Value::integer(3)});  // the longest average: the mean recirculation needs it
    Data pts;
    std::vector<double> xs, zs;
    for (double x = 5.25; x <= 45; x += 0.5) xs.push_back(x), pts.push_back(Value::point(P(x, 0, 0.5)));  // behind, near the ground
    for (double z = 0.5; z <= 9.5; z += 0.5) zs.push_back(z), pts.push_back(Value::point(P(-5.5, 0, z)));  // in front of the face
    std::vector<double> ahead;
    for (double x = -29; x <= -5.5; x += 0.5) ahead.push_back(x), pts.push_back(Value::point(P(x, 0, 0.5)));
    r.g.setValue(w, "Points", pts);
    const auto t0 = std::chrono::steady_clock::now();
    r.all();
    const double secs = seconds(t0);
    CHECK(r.error(w).empty());
    if (!r.error(w).empty()) std::printf("  error: %s\n", r.error(w).c_str());
    const auto v = r.vectors(w, 1);
    CHECK(v.size() == xs.size() + zs.size() + ahead.size());
    if (v.size() != xs.size() + zs.size() + ahead.size()) return doneWithEnvironment();
    std::vector<double> ux, wz, uf;
    for (size_t i = 0; i < xs.size(); ++i) ux.push_back(v[i].x);
    for (size_t i = 0; i < zs.size(); ++i) wz.push_back(v[xs.size() + i].z);
    for (size_t i = 0; i < ahead.size(); ++i) uf.push_back(v[xs.size() + zs.size() + i].x);
    const double xr = (crossing(xs, ux, false, true) - 5) / 10;      // last return to forward flow behind the cube
    const double zst = crossing(zs, wz, true, true) / 10;            // w < 0 below the stagnation point, > 0 above
    const double xf = (-5 - crossing(ahead, uf, true, false)) / 10;  // where the ground flow first turns back ahead
    const auto rep = r.out(w, 7);
    std::printf("  %s\n", rep && !rep->empty() && rep->front().asText() ? rep->front().asText()->c_str() : "");
    std::printf("  cube: recirculation X_R = %.2f H (measured 1.612 H, %+.0f%%); stagnation z = %.2f H (about 0.6-0.7 H); "
                "front separation %.2f H (measured 1.04 H); %.1f s\n",
                xr, 100 * (xr - 1.612) / 1.612, zst, xf, secs);
    CHECK(xr > 1.0 && xr < 3.0);
    CHECK(zst > 0.4 && zst < 0.85);
    doneWithEnvironment();
}

TEST(wind_41e_passage)
{
    // Blocken, Carmeliet & Stathopoulos, "CFD evaluation of wind speed conditions in passages between parallel
    // buildings", J. Wind Eng. Ind. Aerodyn. 95 (2007) 941-962, validated against the wind tunnel measurements of
    // Stathopoulos & Storms, "Wind environmental conditions in passages between buildings", J. Wind Eng. Ind.
    // Aerodyn. 24 (1986) 19-31: two buildings L x D x H = 40 x 20 x 20 m side by side, passage w = 6 m, wind along the
    // passage, power-law exponent 0.15, speed-up K = U/U0 along the passage centre line at 2 m (x = 0 ... D). The
    // paper: "amplification factors up to 1.4 have been reported at the passage centre line" (earlier wind tunnel
    // studies); its CFD gives K_p,max about 1.47 (at w = 8 m). The values at the six points are only in its figure 4,
    // so the check here is the magnitude: K above 1 in the passage and its maximum between 1.1 and 1.7.
    LongRuns longRuns;
    CHECK(loadEnvironment());
    Run r;
    const NodeId w = r.g.add("native:Environment/wind.field");
    r.g.setValue(w, "Buildings", {Value::geometry(boxMesh(P(0, 3, 0), P(20, 43, 20))), Value::geometry(boxMesh(P(0, -43, 0), P(20, -3, 20)))});
    r.g.setValue(w, "Direction", {Value::number(270)});
    r.g.setValue(w, "Exponent", {Value::number(0.15)});
    r.g.setValue(w, "Reference Height", {Value::number(2)});
    r.g.setValue(w, "3D", {Value::boolean(true)});
    r.g.setValue(w, "Cell Size", {Value::number(1.5)});
    r.g.setValue(w, "Quality", {Value::integer(1)});
    Data pts;
    for (int i = 0; i <= 5; ++i) pts.push_back(Value::point(P(4.0 * i, 0, 2)));
    pts.push_back(Value::point(P(10, 50, 2)));  // the outer corner stream (beside the north building)
    r.g.setValue(w, "Points", pts);
    const auto t0 = std::chrono::steady_clock::now();
    r.all();
    const double secs = seconds(t0);
    CHECK(r.error(w).empty());
    const auto k = r.numbers(w, 3);
    CHECK(k.size() == 7);
    if (k.size() != 7) return doneWithEnvironment();
    double kmax = 0;
    std::printf("  passage w = 6 m, K along the centre line at 2 m, x/D = 0 0.2 ... 1:");
    for (int i = 0; i <= 5; ++i) std::printf(" %.2f", k[size_t(i)]), kmax = std::max(kmax, k[size_t(i)]);
    const auto rep = r.out(w, 7);
    std::printf("\n  max %.2f (literature up to about 1.4; Blocken et al. CFD 1.47 at w = 8 m); outer corner stream K %.2f; %.1f s\n  %s\n", kmax, k[6], secs,
                rep && !rep->empty() && rep->front().asText() ? rep->front().asText()->c_str() : "");
    CHECK(kmax > 1.1 && kmax < 1.7);
    CHECK(k[2] > 1.0 && k[3] > 1.0);
    doneWithEnvironment();
}

namespace {
// A 300 m x 300 m block: nine buildings 70 x 70 m on a 115 m grid (45 m streets), 18 to 60 m tall.
Data block300()
{
    Data b;
    const double heights[9] = {24, 45, 18, 30, 60, 27, 21, 36, 33};
    for (int j = 0; j < 3; ++j)
        for (int i = 0; i < 3; ++i) {
            const double x = -150 + i * 115, y = -150 + j * 115;
            b.push_back(Value::geometry(boxMesh(P(x, y, 0), P(x + 70, y + 70, heights[3 * j + i]))));
        }
    return b;
}
}  // namespace

TEST(wind_41e_speed)
{
    LongRuns longRuns;
    CHECK(loadEnvironment());
    double load[3] = {0, 0, 0};
    if (getloadavg(load, 3) == 3) std::printf("  machine: %u cores, load average %.1f (1 min)\n", std::thread::hardware_concurrency(), load[0]);
    for (int run = 0; run < 4; ++run) {
        const bool threeD = run >= 2;
        const int quality = run % 2 ? 2 : 1;
        Run r;
        const NodeId w = r.g.add("native:Environment/wind.field");
        r.g.setValue(w, "Buildings", block300());
        r.g.setValue(w, "Direction", {Value::number(225)});
        r.g.setValue(w, "3D", {Value::boolean(threeD)});
        r.g.setValue(w, "Quality", {Value::integer(quality)});
        const auto t0 = std::chrono::steady_clock::now();
        r.all();
        const double secs = seconds(t0);
        CHECK(r.error(w).empty());
        const auto s = r.numbers(w, 2), k = r.numbers(w, 3);
        double smax = 0, kmax = 0;
        for (double x : s) smax = std::max(smax, x);
        for (double x : k) kmax = std::max(kmax, x);
        const auto rep = r.out(w, 7);
        if (!r.error(w).empty()) std::printf("  error: %s\n", r.error(w).c_str());
        std::printf("  300 m block, %s, Quality %d: %.1f s in all, %zu output points, top speed %.1f m/s, top speed-up %.2f\n  %s\n", threeD ? "3D" : "2D slice", quality, secs,
                    s.size(), smax, kmax, rep && !rep->empty() && rep->front().asText() ? rep->front().asText()->c_str() : "");
        CHECK(!s.empty());
        CHECK(kmax > 1.0 && kmax < 3.0);
        CHECK(secs < (threeD ? 280 : 120));  // generous: a busy machine; the numbers above are what counts
    }
    doneWithEnvironment();
}

TEST(wind_41e_nodes)
{
    CHECK(loadEnvironment());
    Run r;
    const NodeId w = r.g.add("native:Environment/wind.field");
    r.g.setValue(w, "Buildings", {Value::geometry(boxMesh(P(-10, -10, 0), P(10, 10, 20)))});
    r.g.setValue(w, "Direction", {Value::number(0)});  // from the north: blows along -y
    r.g.setValue(w, "Speed", {Value::number(8)});
    r.g.setValue(w, "Quality", {Value::integer(1)});
    const NodeId s = r.g.add("native:Environment/wind.streamlines");
    CHECK(r.g.connect(w, "Points", s, "Points"));
    CHECK(r.g.connect(w, "Vectors", s, "Vectors"));
    r.g.setValue(s, "Count", {Value::integer(12)});
    const NodeId c = r.g.add("native:Environment/wind.comfort");
    CHECK(r.g.connect(w, "Speeds", c, "Speeds"));
    CHECK(r.g.connect(w, "Points", c, "Points"));
    // the pack's progress reaches the run's progress bar (SfHost::progress, wired in NativePacks.cpp)
    std::atomic<int> progressCalls{0};
    std::atomic<bool> progressInRange{true};
    r.ctx.progress = [&](const std::string&, double f) {
        progressCalls += 1;
        if (!(f >= 0 && f <= 1)) progressInRange = false;
        return true;
    };
    r.all();
    std::printf("  progress reported %d times\n", progressCalls.load());
    CHECK(progressCalls > 20 && progressInRange);
    CHECK(r.error(w).empty() && r.error(s).empty() && r.error(c).empty());
    // the wind comes from the north: far upwind the speed is the open-field one, pointing south
    const auto pts = r.out(w, 0);
    const auto vec = r.vectors(w, 1);
    const auto spd = r.numbers(w, 2), ratio = r.numbers(w, 3), dir = r.numbers(w, 4);
    CHECK(pts && pts->size() == vec.size() && vec.size() == spd.size() && spd.size() == ratio.size() && ratio.size() == dir.size());
    double upK = 0, upDir = 0;
    int up = 0;
    for (size_t i = 0; pts && i < pts->size(); ++i)
        if (const ON_3dPoint* p = (*pts)[i].asPoint(); p && p->y > 60 && std::fabs(p->x) < 10) upK += ratio[i], upDir += dir[i], ++up;
    CHECK(up > 0);
    if (up) {
        upK /= up, upDir /= up;
        std::printf("  far upwind: speed-up %.2f, heading %.0f degrees (south = 180)\n", upK, upDir);
        CHECK(std::fabs(upK - 1) < 0.1);
        CHECK(std::fabs(upDir - 180) < 10);
    }
    // streamlines: lines with a speed for every vertex
    const auto counts = r.numbers(s, 2), lineSpeeds = r.numbers(s, 1);
    double total = 0;
    for (double n : counts) total += n;
    std::printf("  %zu streamlines, %.0f vertices\n", counts.size(), total);
    CHECK(counts.size() >= 8);
    CHECK(size_t(total) == lineSpeeds.size());
    const Data* lines = r.out(s, 0);
    CHECK(lines && lines->size() == counts.size());
    // comfort: bands rise with speed, shares add up to 100
    const auto bands = r.numbers(c, 0), shares = r.numbers(c, 4);
    CHECK(bands.size() == spd.size() && shares.size() == 5);
    double sum = 0;
    for (double x : shares) sum += x;
    CHECK(std::fabs(sum - 100) < 1e-6);
    bool ordered = true;
    for (size_t i = 0; i < bands.size(); ++i) {
        const int expect = spd[i] < 4 ? 0 : spd[i] < 6 ? 1 : spd[i] < 8 ? 2 : spd[i] < 10 ? 3 : 4;
        ordered = ordered && int(bands[i]) == expect;
    }
    CHECK(ordered);
    std::printf("  comfort shares %%: sitting %.0f, standing %.0f, strolling %.0f, walking %.0f, uncomfortable %.0f\n", shares[0], shares[1], shares[2], shares[3], shares[4]);
    doneWithEnvironment();
}

TEST(wind_41e_bad_inputs)
{
    // Each input of the three kinds gets NaN, inf, 1e300, 2^40 and empty, the others a small valid case (so a solve
    // can run): no crash, each run under 5 seconds (40G).
    CHECK(loadEnvironment());
    const double inf = std::numeric_limits<double>::infinity();
    int runs = 0, errors = 0;
    for (const char* key : {"native:Environment/wind.field", "native:Environment/wind.streamlines", "native:Environment/wind.comfort"}) {
        const NodeKind* k = findKind(key);
        CHECK(k != nullptr);
        if (!k) continue;
        for (size_t i = 0; i < k->inputs.size(); ++i)
            for (int special = 0; special < 5; ++special) {
                Run r;
                const NodeId id = r.g.add(key);
                const std::string kk = key;
                if (kk.ends_with("wind.field")) {
                    r.g.setValue(id, "Buildings", {Value::geometry(boxMesh(P(0, 0, 0), P(4, 4, 4)))});
                    r.g.setValue(id, "Cell Size", {Value::number(1)});
                    r.g.setValue(id, "Quality", {Value::integer(1)});
                } else if (kk.ends_with("streamlines")) {
                    Data p, v;
                    for (int y = 0; y < 10; ++y)
                        for (int x = 0; x < 10; ++x) p.push_back(Value::point(P(x, y, 0))), v.push_back(Value::vector(ON_3dVector(1, 0.1 * y, 0)));
                    r.g.setValue(id, "Points", p);
                    r.g.setValue(id, "Vectors", v);
                } else {
                    r.g.setValue(id, "Speeds", {Value::number(3), Value::number(7), Value::number(12)});
                }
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
                const double s = seconds(t0);
                ++runs;
                if (!r.error(id).empty()) ++errors;
                if (s > 5) std::printf("  slow: %s %s special %d: %.1f s\n", key, p.name.c_str(), special, s);
                CHECK(s < testing::loadScaled(5));
            }
    }
    std::printf("  %d runs with special values, %d gave an error, none crashed\n", runs, errors);
    CHECK(runs == 5 * (15 + 6 + 5));  // card 42A: Wind Field has a Seed input (14); 46B: Follow Ground (15)
    doneWithEnvironment();
}

TEST(wind_41e_vector_path)
{
    // The vectorised inner-row kernel and the plain per-cell code give the same flow (blocks, inflow turbulence and the
    // slice's drag), to float round-off.
    for (int nz : {1, 12}) {
        lbm::Config c;
        c.nx = 60, c.ny = 30, c.nz = nz, c.sponge = 6, c.turbulence = 0.1, c.turbulenceScale = 6, c.relax = 0.003, c.tau0 = 0.55;
        c.inlet.assign(size_t(nz), 0.1f);
        std::vector<uint8_t> s(size_t(c.nx) * c.ny * nz, 0);
        for (int z = 0; z < std::max(1, nz / 2); ++z)
            for (int y = 10; y < 18; ++y)
                for (int x = 15; x < 22; ++x) s[size_t(x) + size_t(c.nx) * (size_t(y) + size_t(c.ny) * size_t(z))] = 1;
        lbm::Config c2 = c;
        c2.vectorised = false;
        lbm::Solver a(c, s), b(c2, s);
        a.init(), b.init();
        a.startAverage(), b.startAverage();
        for (int k = 0; k < 100; ++k) a.step(), b.step();
        double worst = 0;
        for (size_t i = 0; i < a.cells(); ++i) {
            double u[3], v[3];
            a.velocity(i, u), b.velocity(i, v);
            for (int k = 0; k < 3; ++k) worst = std::max(worst, std::fabs(u[k] - v[k]));
            if (!s[i]) worst = std::max(worst, std::fabs(a.density(i) - b.density(i)));
        }
        std::printf("  %s: vectorised vs per-cell after 100 steps: largest difference %.2e\n", nz > 1 ? "3D" : "2D", worst);
        CHECK(worst < 1e-4);
    }
}

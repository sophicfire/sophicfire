// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 41E (docs/commands/wind.md): the Environment pack's wind kinds: Wind Field (our own lattice Boltzmann solver,
// Lbm.h), Streamlines and Wind Comfort. Design-stage, qualitative results: fast, with the right trends and magnitudes.
// Built into the same library as EnvironmentPack.cpp, against include/sophicfire/NodePlugin.h only.
//
// Conventions as in the rest of the pack: x east, y north, z up; North turns north anticlockwise from +y; wind
// Direction is where the wind comes FROM, degrees clockwise from north (as in EPW files); model units are metres.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <new>
#include <string>
#include <unordered_map>
#include <vector>

#include "Lbm.h"
#include "Rays.h"
#include "Solar.h"
#include "WindKinds.h"
#include "sophicfire/NodePlugin.h"

using namespace sfenv;

namespace {

// ---------------------------------------------------------------- reading inputs, giving outputs

double num(const SfInput* in, uint32_t i, size_t k = 0)
{
    if (k >= in[i].count) return NAN;
    const SfValue& v = in[i].values[k];
    switch (v.type) {
    case SF_NUMBER: return v.num[0];
    case SF_INTEGER:
    case SF_BOOLEAN: return double(v.integer);
    default: return NAN;
    }
}
bool boolean(const SfInput* in, uint32_t i, bool fallback)
{
    const double d = num(in, i);
    return std::isfinite(d) ? d != 0 : fallback;
}
bool point(const SfInput* in, uint32_t i, size_t k, V3& p)
{
    if (k >= in[i].count) return false;
    const SfValue& v = in[i].values[k];
    if (v.type != SF_POINT && v.type != SF_VECTOR) return false;
    p = {v.num[0], v.num[1], v.num[2]};
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) && std::fabs(p.x) < 1e12 && std::fabs(p.y) < 1e12 && std::fabs(p.z) < 1e12;
}

int fail(const SfHost* h, SfRun* run, const std::string& why)
{
    h->fail(run, why.c_str());
    return 0;
}
void progress(const SfHost* h, SfRun* run, double f)
{
    if (h->struct_size >= offsetof(SfHost, progress) + sizeof(h->progress) && h->progress) h->progress(run, std::clamp(f, 0.0, 1.0));
}

void emitNumber(const SfHost* h, SfRun* run, uint32_t o, double d)
{
    SfValue v{};
    v.type = SF_NUMBER, v.num[0] = d;
    h->emit(run, o, &v);
}
void emitInteger(const SfHost* h, SfRun* run, uint32_t o, long long i)
{
    SfValue v{};
    v.type = SF_INTEGER, v.integer = i;
    h->emit(run, o, &v);
}
void emitBoolean(const SfHost* h, SfRun* run, uint32_t o, bool b)
{
    SfValue v{};
    v.type = SF_BOOLEAN, v.integer = b ? 1 : 0;
    h->emit(run, o, &v);
}
void emitText(const SfHost* h, SfRun* run, uint32_t o, const std::string& s)
{
    SfValue v{};
    v.type = SF_TEXT, v.text = s.c_str();
    h->emit(run, o, &v);
}
void emitVec(const SfHost* h, SfRun* run, uint32_t o, V3 p, int32_t type)
{
    SfValue v{};
    v.type = type, v.num[0] = p.x, v.num[1] = p.y, v.num[2] = p.z;
    h->emit(run, o, &v);
}
void emitPolyline(const SfHost* h, SfRun* run, uint32_t o, const std::vector<V3>& pts)
{
    if (pts.size() < 2) return;
    std::vector<double> xyz;
    xyz.reserve(pts.size() * 3);
    for (const V3& p : pts) xyz.insert(xyz.end(), {p.x, p.y, p.z});
    SfValue v{};
    v.type = SF_POLYLINE, v.points = xyz.data(), v.point_count = pts.size();
    h->emit(run, o, &v);
}

// Quads (4 corners each) with one colour each, as one mesh.
struct QuadMesh {
    std::vector<double> xyz;
    std::vector<int32_t> faces;
    std::vector<float> colours;
    void add(const std::array<V3, 4>& q, const std::array<float, 4>& c)
    {
        const int32_t base = int32_t(xyz.size() / 3);
        for (const V3& p : q) {
            xyz.insert(xyz.end(), {p.x, p.y, p.z});
            colours.insert(colours.end(), c.begin(), c.end());
        }
        faces.insert(faces.end(), {base, base + 1, base + 2, base + 3});
    }
    void emit(const SfHost* h, SfRun* run, uint32_t o) const
    {
        if (faces.empty()) return;
        SfValue v{};
        v.type = SF_MESH, v.points = xyz.data(), v.point_count = xyz.size() / 3, v.faces = faces.data(), v.face_count = faces.size() / 4;
        v.colours = colours.data();
        h->emit(run, o, &v);
    }
};

// Our own calm-to-strong wind scale: pale blue - teal - green - yellow - orange - deep red (t in 0..1).
std::array<float, 4> windColour(double t)
{
    static const double stops[6][3] = {{0.80, 0.88, 0.96}, {0.36, 0.70, 0.80}, {0.42, 0.74, 0.42},
                                       {0.96, 0.84, 0.30}, {0.94, 0.52, 0.20}, {0.74, 0.12, 0.12}};
    t = std::clamp(std::isfinite(t) ? t : 0.0, 0.0, 1.0) * 5;
    const int i = std::min(4, int(t));
    const double u = t - i;
    std::array<float, 4> c{};
    for (int k = 0; k < 3; ++k) c[k] = float(stops[i][k] * (1 - u) + stops[i + 1][k] * u);
    c[3] = 1;
    return c;
}

V3 turnNorth(V3 d, double north)
{
    const double a = rad(north), c = std::cos(a), s = std::sin(a);
    return {d.x * c - d.y * s, d.x * s + d.y * c, d.z};
}

// Meshes given to an input, as triangles (false: a value was not a mesh or had bad indices / non-finite points).
bool readTriangles(const SfInput& in, std::vector<wind::Tri3>& out, long long& faces, int& bad)
{
    for (size_t g = 0; g < in.count; ++g) {
        const SfValue& m = in.values[g];
        if (m.type == SF_EMPTY) continue;
        if (m.type != SF_MESH || !m.points || !m.faces) {
            ++bad;
            continue;
        }
        faces += (long long)m.face_count;
        if (faces > 2000000) return false;
        bool ok = true;
        for (size_t i = 0; i < m.point_count * 3 && ok; ++i) ok = std::isfinite(m.points[i]) && std::fabs(m.points[i]) < 1e9;
        for (size_t f = 0; f < m.face_count * 4 && ok; ++f) ok = m.faces[f] >= 0 && size_t(m.faces[f]) < m.point_count;
        if (!ok) {
            ++bad;
            continue;
        }
        auto P = [&](int32_t i, double* p) { p[0] = m.points[3 * i], p[1] = m.points[3 * i + 1], p[2] = m.points[3 * i + 2]; };
        for (size_t f = 0; f < m.face_count; ++f) {
            const int32_t* q = m.faces + 4 * f;
            wind::Tri3 t;
            P(q[0], t.p[0]), P(q[1], t.p[1]), P(q[2], t.p[2]);
            out.push_back(t);
            if (q[2] != q[3]) {
                P(q[0], t.p[0]), P(q[2], t.p[1]), P(q[3], t.p[2]);
                out.push_back(t);
            }
        }
    }
    return true;
}

// ---------------------------------------------------------------- Wind Field

// Card 46B: a slice that follows the ground. Each column's ground is the terrain's top over it (`ground` where there is
// no terrain); the slice is `height` above it. A cell is solid where the slice's height there lies inside a building:
// the buildings' crossings along the vertical through the cell's centre, taken in pairs. So a canopy, a membrane, a roof
// on posts or a bridge above the slice lets the wind through below it (only its posts block), and an open sheet that
// crosses the slice once (a membrane's low corner) closes nothing. `top` gets each column's ground.
void voxeliseFollowing(const std::vector<wind::Tri3>& buildings, const std::vector<wind::Tri3>& terrain, const wind::GridSpec& g, double ground,
                       double height, std::vector<uint8_t>& solid, std::vector<double>& top, const std::function<bool()>& stop)
{
    const size_t n = size_t(g.nx) * size_t(g.ny);
    top.assign(n, -1e300);
    size_t k = 0;
    for (const wind::Tri3& t : terrain) {
        if ((++k & 4095) == 0 && stop && stop()) return;
        wind::detail::raster(t, g, 0, 1, g.nx, g.ny, [&](int i, int j, double z) {
            double& m = top[size_t(i) + size_t(g.nx) * size_t(j)];
            m = std::max(m, z);
        });
    }
    for (double& z : top)
        if (z < -1e299) z = ground;
    std::vector<std::vector<double>> cols(n);
    for (const wind::Tri3& t : buildings) {
        if ((++k & 4095) == 0 && stop && stop()) return;
        wind::detail::raster(t, g, 0, 1, g.nx, g.ny, [&](int i, int j, double z) { cols[size_t(i) + size_t(g.nx) * size_t(j)].push_back(z); });
    }
    for (size_t c = 0; c < n; ++c) {
        auto& zs = cols[c];
        if (zs.size() < 2) continue;
        std::sort(zs.begin(), zs.end());
        const double z = top[c] + height;
        for (size_t p = 0; p + 1 < zs.size(); p += 2)
            if (z >= zs[p] && z <= zs[p + 1]) {
                solid[c] = 1;
                break;
            }
    }
}

int windFieldRun(const SfHost* h, SfRun* run, const SfInput* in, uint32_t)
{
    const double direction = num(in, 2), speed = num(in, 3), refHeight = num(in, 4), exponent = num(in, 5);
    const bool threeD = boolean(in, 6, false);
    const double height = num(in, 7), cellIn = num(in, 8), turbulence = num(in, 11), north = num(in, 12);
    const double qd = num(in, 10);
    // Card 46B: the slice follows the ground (Terrain) and only what reaches it blocks (No: as before, a flat slice above
    // the lowest point, everything under the terrain solid).
    const bool follow = boolean(in, 14, false) && !boolean(in, 6, false);
    if (!std::isfinite(direction)) return fail(h, run, "Direction must be a finite number of degrees (where the wind comes from, clockwise from north).");
    if (!std::isfinite(speed) || speed <= 0 || speed > 100) return fail(h, run, "Speed must be a wind speed above 0 and up to 100 m/s.");
    if (!std::isfinite(refHeight) || refHeight <= 0 || refHeight > 10000) return fail(h, run, "Reference Height must be above 0 and up to 10,000 m.");
    if (!std::isfinite(exponent) || exponent < 0 || exponent > 1) return fail(h, run, "Exponent must be from 0 to 1 (about 0.15 open country, 0.2-0.27 suburbs, 0.35 city centres).");
    if (!std::isfinite(height) || height <= 0 || height > 10000) return fail(h, run, "Height must be above 0 (the slice height above the ground, m).");
    if (!std::isfinite(cellIn) || cellIn < 0 || cellIn > 1e6) return fail(h, run, "Cell Size must be 0 (automatic) or a positive size.");
    if (!std::isfinite(qd) || qd < 1 || qd > 3) return fail(h, run, "Quality must be 1 (fast), 2 or 3 (longer run).");
    if (!std::isfinite(turbulence) || turbulence < 0 || turbulence > 0.5) return fail(h, run, "Turbulence must be from 0 to 0.5 (intensity of the incoming gusts).");
    if (!std::isfinite(north)) return fail(h, run, "North must be a finite number of degrees.");
    // Card 42A: the inflow turbulence's random modes come from this seed: the same seed and inputs, the same field.
    const double seedIn = num(in, 13);
    if (in[13].count && (!std::isfinite(seedIn) || seedIn < 0 || seedIn > 4294967295.0)) return fail(h, run, "Seed must be a whole number from 0 to 4294967295.");
    const int quality = int(std::lround(qd));

    std::vector<wind::Tri3> buildings, terrain;
    long long faces = 0;
    int bad = 0;
    if (!readTriangles(in[0], buildings, faces, bad) || !readTriangles(in[1], terrain, faces, bad))
        return fail(h, run, "More than 2 million mesh faces; mesh more coarsely.");
    if (buildings.empty() && terrain.empty())
        return fail(h, run, bad ? "Buildings and Terrain had no usable mesh (non-finite or out-of-range points)." : "Give Buildings (closed meshes, surfaces or polysurfaces) and/or Terrain.");
    std::vector<V3> samples;
    for (size_t i = 0; i < in[9].count; ++i)
        if (V3 p; point(in, 9, i, p)) samples.push_back(p);
    if (samples.size() > 150000) return fail(h, run, "More than 150,000 Points.");

    // the wind's frame: x along the flow, y to its left, z up
    const V3 N = turnNorth({0, 1, 0}, north), E = turnNorth({1, 0, 0}, north);
    const double th = rad(direction);
    const V3 d = (E * std::sin(th) + N * std::cos(th)) * -1.0;
    const V3 e{-d.y, d.x, 0};
    auto toFrame = [&](wind::Tri3& t) {
        for (auto& p : t.p) {
            const V3 w{p[0], p[1], p[2]};
            p[0] = dot(w, d), p[1] = dot(w, e);
        }
    };
    double lo[3] = {1e300, 1e300, 1e300}, hi[3] = {-1e300, -1e300, -1e300}, zb = -1e300;
    for (auto* set : {&buildings, &terrain})
        for (wind::Tri3& t : *set) {
            toFrame(t);
            for (auto& p : t.p)
                for (int a = 0; a < 3; ++a) lo[a] = std::min(lo[a], p[a]), hi[a] = std::max(hi[a], p[a]);
        }
    for (const wind::Tri3& t : buildings)
        for (auto& p : t.p) zb = std::max(zb, p[2]);
    const double ground = lo[2];
    const double ext = std::max(hi[0] - lo[0], hi[1] - lo[1]);
    const double hmax = std::max(hi[2], zb) - ground;
    double hs = std::min(hmax, std::max(ext, 1e-9));
    hs = std::max(hs, 0.2 * ext);
    if (!(hs > 1e-6)) return fail(h, run, "The geometry has no size.");
    if (!threeD && !follow && height >= hmax && !buildings.empty()) h->warn(run, "Height is above every building: the slice meets nothing.");

    // the domain: 3 Hs upstream, 6 Hs downstream, 2.5 Hs to each side, 3 Hs above the highest point; a slice has no
    // way over the roofs, so its sides are also at least half the site's width away (less blockage)
    const double side = threeD ? 2.5 * hs : std::max(2.5 * hs, 0.5 * (hi[1] - lo[1]));
    const double x0 = lo[0] - 3 * hs, x1 = hi[0] + 6 * hs, y0 = lo[1] - side, y1 = hi[1] + side, top = hmax + 3 * hs;
    double cell = cellIn;
    if (cell <= 0) {
        if (!threeD) cell = std::max(x1 - x0, y1 - y0) / (quality == 1 ? 220.0 : quality == 2 ? 320.0 : 450.0);
        else cell = std::cbrt((x1 - x0) * (y1 - y0) * top / (quality == 1 ? 1.2e5 : quality == 2 ? 2.5e5 : 6e5));
    }
    const double fx = (x1 - x0) / cell, fy = (y1 - y0) / cell, fz = threeD ? top / cell : 1;
    const double cellLimit = threeD ? 3e6 : 4e6;
    if (!(fx * fy * fz <= cellLimit)) {
        char b[200];
        std::snprintf(b, sizeof b, "That is about %.3g cells (the limit is %.0f million%s); use a larger Cell Size.", fx * fy * fz, cellLimit / 1e6, threeD ? " in 3D" : "");
        return fail(h, run, b);
    }
    wind::GridSpec g;
    g.h = cell;
    g.nx = int(std::ceil(fx)), g.ny = int(std::ceil(fy)), g.nz = threeD ? int(std::ceil(fz)) : 1;
    if (g.nx < 16 || g.ny < 8 || (threeD && g.nz < 6)) return fail(h, run, "Cell Size is too large for the geometry (fewer than 16 cells along the wind).");
    g.origin[0] = x0, g.origin[1] = y0, g.origin[2] = threeD ? ground : ground + height - cell / 2;
    auto stop = [&] { return h->stopped(run) != 0; };
    std::vector<uint8_t> solid(size_t(g.nx) * size_t(g.ny) * size_t(g.nz), 0);
    std::vector<double> colGround;  // card 46B: each column's ground (a following slice)
    int odd = 0;
    if (follow) {
        voxeliseFollowing(buildings, terrain, g, ground, height, solid, colGround, stop);
    } else {
        odd = wind::voxeliseSolids(buildings, g, solid, stop);
        wind::voxeliseTerrain(terrain, g, solid, stop);
    }
    if (stop()) return fail(h, run, "Stopped.");
    if (odd) h->warn(run, "Some Buildings are not closed: parts of them may be left open to the wind. Close them (Cap, MeshRepair) for a clean result.");

    // the inlet: the power law, the fastest cell at lattice speed 0.1
    wind::Config cfg;
    cfg.nx = g.nx, cfg.ny = g.ny, cfg.nz = g.nz;
    cfg.inlet.resize(size_t(g.nz));
    auto profile = [&](double z) { return std::pow(std::max(z, 0.05 * cell) / refHeight, exponent); };
    double pmax = 0;
    for (int k = 0; k < g.nz; ++k) pmax = std::max(pmax, profile(threeD ? (k + 0.5) * cell : height));
    const double lattice = 0.1 / pmax;  // lattice speed of profile value 1 (= Speed at the reference height)
    for (int k = 0; k < g.nz; ++k) cfg.inlet[size_t(k)] = float(lattice * profile(threeD ? (k + 0.5) * cell : height));
    cfg.sponge = std::max(4, g.nx / 12);
    // Cs: Lilly's 0.17 in 3D; a slice has no vortex stretching, so energy piles up in big eddies: damp it more.
    cfg.smagorinsky = threeD ? 0.17 : 0.25;
    cfg.turbulence = turbulence;
    cfg.seed = in[13].count ? uint32_t(std::llround(seedIn)) : 12345u;
    cfg.turbulenceScale = std::clamp(hs / cell, 2.0, double(std::max(g.nx, g.ny)));
    if (!threeD) cfg.relax = 0.1 / (2 * std::max(2.0, hs / cell));  // the slice relaxes to the free wind over ~2 Hs
    const auto t0 = std::chrono::steady_clock::now();
    wind::Solver solver(cfg, std::move(solid));
    solver.init();
    // passes of the domain length to settle, then to average over (the slice's drag settles it sooner)
    static const double passes[2][3][2] = {{{0.8, 0.4}, {1.2, 0.8}, {2.0, 1.2}}, {{1.2, 0.6}, {1.8, 1.0}, {2.5, 1.5}}};
    const double* pp = passes[threeD ? 1 : 0][quality - 1];
    const wind::RunPlan plan = wind::planRun(cfg, pp[0], pp[1]);
    bool blewUp = false;
    if (!wind::runCase(solver, plan, stop, [&](double f) { progress(h, run, f); }, blewUp)) {
        if (blewUp) return fail(h, run, "The flow became unstable; try a smaller Cell Size or less Turbulence.");
        return fail(h, run, "Stopped.");
    }
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    const double toMs = speed / lattice;  // lattice speed -> m/s

    // outputs: a point's velocity in the world, its speed, its speed-up against the open-field speed at its height
    auto sampleAt = [&](V3 world, V3& v, double& s, double& ratio) {
        const double gx = (dot(world, d) - g.origin[0]) / cell, gy = (dot(world, e) - g.origin[1]) / cell;
        const double zAbove = world.z - ground;
        const double gz = threeD ? zAbove / cell : 0.5;
        double u[3];
        wind::sampleCells(solver, gx, gy, gz, u);
        v = (d * u[0] + e * u[1] + V3{0, 0, threeD ? u[2] : 0}) * toMs;
        s = length(v);
        const double open = speed * profile(threeD ? zAbove : height);
        ratio = open > 0 ? s / open : 0;
    };
    auto emitSample = [&](V3 p, V3 v, double s, double ratio) {
        emitVec(h, run, 0, p, SF_POINT);
        emitVec(h, run, 1, v, SF_VECTOR);
        emitNumber(h, run, 2, s);
        emitNumber(h, run, 3, ratio);
        emitNumber(h, run, 4, s > 0 ? wrap360(deg(std::atan2(dot(v, E), dot(v, N)))) : 0.0);
    };
    QuadMesh mesh;
    if (!samples.empty()) {
        for (const V3& p : samples) {
            V3 v;
            double s, r;
            sampleAt(p, v, s, r);
            emitSample(p, v, s, r);
        }
    } else {
        // the slice at Height: every fluid cell (every stride-th when there are many)
        long long fluid = 0;
        const int kz = threeD ? std::clamp(int(std::floor(height / cell)), 0, g.nz - 1) : 0;
        for (int j = 0; j < g.ny; ++j)
            for (int i = 0; i < g.nx; ++i) fluid += !solver.solid()[solver.index(i, j, kz)];
        const int stride = std::max(1, int(std::ceil(std::sqrt(double(fluid) / 150000.0))));
        struct Cell {
            V3 p, v;
            double s, r;
        };
        std::vector<Cell> cells;
        double smax = 0;
        for (int j = 0; j < g.ny; j += stride)
            for (int i = 0; i < g.nx; i += stride) {
                if (solver.solid()[solver.index(i, j, kz)]) continue;
                const double cx = g.centre(0, i) + (stride - 1) * cell / 2, cy = g.centre(1, j) + (stride - 1) * cell / 2;
                const double zg = follow && !colGround.empty() ? colGround[size_t(i) + size_t(g.nx) * size_t(j)] : ground;
                const V3 p = d * cx + e * cy + V3{0, 0, zg + height};
                Cell c{p, {}, 0, 0};
                sampleAt(p, c.v, c.s, c.r);
                smax = std::max(smax, c.s);
                cells.push_back(c);
            }
        const double half = stride * cell / 2;
        for (const Cell& c : cells) {
            emitSample(c.p, c.v, c.s, c.r);
            const V3 a = d * half, b = e * half;
            mesh.add({c.p - a - b, c.p + a - b, c.p + a + b, c.p - a + b}, windColour(smax > 0 ? c.s / smax : 0));
        }
    }
    mesh.emit(h, run, 5);
    emitNumber(h, run, 6, cell);
    char report[400];
    std::snprintf(report, sizeof report, "%s lattice Boltzmann (%s), grid %d x %d x %d = %zu cells, %lld steps (%lld averaged), %d threads, %.1f s.",
                  threeD ? "3D" : "2D slice", threeD ? "D3Q19" : "D2Q9", g.nx, g.ny, g.nz, solver.cells(), plan.warmSteps + plan.averageSteps,
                  plan.averageSteps, solver.threads(), secs);
    emitText(h, run, 7, report);
    progress(h, run, 1);
    return 1;
}

// ---------------------------------------------------------------- a vector field from points (Streamlines)

struct Field {
    std::vector<V3> p, v;
    double spacing = 1;
    bool planar = false;
    double planeZ = 0;
    double lo[3]{}, hi[3]{};
    std::unordered_map<long long, std::vector<uint32_t>> grid;
    long long key(long long i, long long j, long long k) const { return (i * 73856093LL) ^ (j * 19349663LL) ^ (k * 83492791LL); }
    void cellOf(V3 q, long long& i, long long& j, long long& k) const
    {
        i = (long long)std::floor((q.x - lo[0]) / spacing), j = (long long)std::floor((q.y - lo[1]) / spacing);
        k = planar ? 0 : (long long)std::floor((q.z - lo[2]) / spacing);
    }
    void build()
    {
        for (int a = 0; a < 3; ++a) lo[a] = 1e300, hi[a] = -1e300;
        for (const V3& q : p) {
            lo[0] = std::min(lo[0], q.x), hi[0] = std::max(hi[0], q.x);
            lo[1] = std::min(lo[1], q.y), hi[1] = std::max(hi[1], q.y);
            lo[2] = std::min(lo[2], q.z), hi[2] = std::max(hi[2], q.z);
        }
        const double ex = hi[0] - lo[0], ey = hi[1] - lo[1], ez = hi[2] - lo[2];
        const double big = std::max({ex, ey, ez, 1e-9});
        planar = ez <= 1e-6 * big;
        planeZ = (lo[2] + hi[2]) / 2;
        const double n = double(p.size());
        spacing = planar ? std::sqrt(std::max(ex * ey, big * big * 1e-6) / n) : std::cbrt(std::max(ex * ey * ez, big * big * big * 1e-9) / n);
        spacing = std::max(spacing, big * 1e-6);
        for (uint32_t i = 0; i < p.size(); ++i) {
            long long a, b, c;
            cellOf(p[i], a, b, c);
            grid[key(a, b, c)].push_back(i);
        }
    }
    // Inverse-distance mean of the nearby points' vectors; false when no point is near (outside the field).
    bool at(V3 q, V3& out) const
    {
        long long a, b, c;
        cellOf(q, a, b, c);
        const double r2 = 2.25 * spacing * spacing;
        double ws = 0;
        V3 s{};
        const int kr = planar ? 0 : 1;
        for (long long dk = -kr; dk <= kr; ++dk)
            for (long long dj = -1; dj <= 1; ++dj)
                for (long long di = -1; di <= 1; ++di) {
                    const auto it = grid.find(key(a + di, b + dj, c + dk));
                    if (it == grid.end()) continue;
                    for (uint32_t i : it->second) {
                        V3 dd = p[i] - q;
                        if (planar) dd.z = 0;
                        const double d2 = dot(dd, dd);
                        if (d2 > r2) continue;
                        const double w = 1.0 / (d2 + 1e-6 * spacing * spacing);
                        s = s + v[i] * w, ws += w;
                    }
                }
        if (ws <= 0) return false;
        out = s * (1.0 / ws);
        if (planar) out.z = 0;
        return true;
    }
};

int streamlinesRun(const SfHost* h, SfRun* run, const SfInput* in, uint32_t)
{
    Field f;
    if (in[0].count != in[1].count) return fail(h, run, "Points and Vectors must be lists of the same length (Wind Field gives both).");
    if (in[0].count > 2000000) return fail(h, run, "More than 2 million points.");
    for (size_t i = 0; i < in[0].count; ++i) {
        V3 p, v;
        if (point(in, 0, i, p) && point(in, 1, i, v)) f.p.push_back(p), f.v.push_back(v);
    }
    if (f.p.size() < 4) return fail(h, run, "Give at least 4 points with finite vectors.");
    const double countD = num(in, 3), stepIn = num(in, 4), maxD = num(in, 5);
    if (!std::isfinite(countD) || countD < 1 || countD > 5000) return fail(h, run, "Count must be from 1 to 5,000.");
    if (!std::isfinite(stepIn) || stepIn < 0 || stepIn > 1e9) return fail(h, run, "Step must be 0 (automatic) or a positive length.");
    if (!std::isfinite(maxD) || maxD < 2 || maxD > 100000) return fail(h, run, "Max Steps must be from 2 to 100,000.");
    f.build();
    double vmax = 0;
    V3 mean{};
    for (const V3& v : f.v) vmax = std::max(vmax, length(v)), mean = mean + v;
    if (!(vmax > 0)) return fail(h, run, "Every vector is zero: there is no flow to follow.");
    const double step = stepIn > 0 ? std::max(stepIn, f.spacing * 1e-3) : f.spacing * 0.5;
    const long long maxSteps = (long long)maxD;

    std::vector<V3> seeds;
    for (size_t i = 0; i < in[2].count; ++i)
        if (V3 p; point(in, 2, i, p)) seeds.push_back(p);
    if (seeds.empty()) {
        // the most upstream point in each of Count lanes across the mean flow
        V3 m = unit(V3{mean.x, mean.y, f.planar ? 0 : mean.z});
        if (length(m) < 0.5) m = {1, 0, 0};
        V3 across = unit(V3{-m.y, m.x, 0});
        if (length(across) < 0.5) across = {1, 0, 0};
        double a0 = 1e300, a1 = -1e300;
        for (const V3& p : f.p) a0 = std::min(a0, dot(p, across)), a1 = std::max(a1, dot(p, across));
        const int lanes = int(countD);
        std::vector<long long> best(size_t(lanes), -1);
        std::vector<double> bestAlong(size_t(lanes), 1e300);
        for (size_t i = 0; i < f.p.size(); ++i) {
            if (length(f.v[i]) < 0.05 * vmax) continue;
            const double t = a1 > a0 ? (dot(f.p[i], across) - a0) / (a1 - a0) : 0.5;
            const int lane = std::clamp(int(t * lanes), 0, lanes - 1);
            const double along = dot(f.p[i], m);
            if (along < bestAlong[size_t(lane)]) bestAlong[size_t(lane)] = along, best[size_t(lane)] = (long long)i;
        }
        for (long long b : best)
            if (b >= 0) seeds.push_back(f.p[size_t(b)]);
    }
    if (double(seeds.size()) * double(maxSteps) > 5e7) return fail(h, run, "Seeds x Max Steps is more than 50 million steps.");
    for (size_t s = 0; s < seeds.size(); ++s) {
        if (h->stopped(run)) return fail(h, run, "Stopped.");
        progress(h, run, double(s) / double(seeds.size()));
        std::vector<V3> line;
        std::vector<double> speeds;
        V3 q = seeds[s];
        if (f.planar) q.z = f.planeZ;
        V3 v;
        if (!f.at(q, v)) continue;
        line.push_back(q), speeds.push_back(length(v));
        for (long long k = 0; k < maxSteps; ++k) {
            const double sp = length(v);
            if (sp < 1e-3 * vmax) break;
            const V3 mid = q + v * (0.5 * step / sp);  // RK2 (midpoint), a fixed length per step
            V3 vm;
            if (!f.at(mid, vm) || length(vm) < 1e-3 * vmax) break;
            const V3 next = q + vm * (step / length(vm));
            V3 vn;
            if (!f.at(next, vn)) break;
            q = next, v = vn;
            line.push_back(q), speeds.push_back(length(v));
        }
        if (line.size() < 2) continue;
        emitPolyline(h, run, 0, line);
        double sum = 0;
        for (double x : speeds) emitNumber(h, run, 1, x), sum += x;
        emitInteger(h, run, 2, (long long)line.size());
        emitNumber(h, run, 3, sum / double(speeds.size()));
    }
    progress(h, run, 1);
    return 1;
}

// ---------------------------------------------------------------- Wind Comfort

// The bands follow the idea of the Lawson criteria (T.V. Lawson, "Building Aerodynamics", Imperial College Press
// 2001; the London Docklands version): the mean (or gust-equivalent mean) wind speed exceeded 5% of the time below
// 4, 6, 8, 10 m/s is acceptable for sitting, standing, strolling, walking; above 10 m/s uncomfortable; above 15 m/s
// (exceeded about 2 hours a year) a safety concern for the general public.
const char* kBandNames[5] = {"Sitting", "Standing", "Strolling", "Walking", "Uncomfortable"};

int comfortRun(const SfHost* h, SfRun* run, const SfInput* in, uint32_t)
{
    const size_t n = in[0].count;
    if (!n) return fail(h, run, "Give Speeds (Wind Field's Speeds, m/s).");
    if (n > 2000000) return fail(h, run, "More than 2 million speeds.");
    double th[4] = {4, 6, 8, 10};
    if (in[3].count) {
        if (in[3].count != 4) return fail(h, run, "Thresholds must be 4 speeds in m/s, rising (default 4, 6, 8, 10).");
        for (int k = 0; k < 4; ++k) {
            th[k] = num(in, 3, size_t(k));
            if (!std::isfinite(th[k]) || th[k] <= 0 || (k && th[k] <= th[k - 1])) return fail(h, run, "Thresholds must be 4 finite speeds above 0, rising.");
        }
    }
    const double unsafe = num(in, 4);
    if (!std::isfinite(unsafe) || unsafe <= 0) return fail(h, run, "Unsafe must be a speed above 0 (m/s).");
    const bool withPoints = in[1].count > 0;
    if (withPoints && in[1].count != n) return fail(h, run, "Points must be as many as Speeds (or none).");
    double cell = num(in, 2);
    if (!std::isfinite(cell) || cell < 0 || cell > 1e9) return fail(h, run, "Cell Size must be 0 (automatic) or a positive size.");
    std::vector<V3> pts;
    V3 axis{1, 0, 0};
    if (withPoints) {
        for (size_t i = 0; i < n; ++i) {
            V3 p;
            if (!point(in, 1, i, p)) return fail(h, run, "Point " + std::to_string(i) + " is not a finite point.");
            pts.push_back(p);
        }
        // the grid's own direction and spacing from the first point's nearest neighbour (Wind Field's grid is
        // turned to the wind), so the cells tile without gaps
        double best = 1e300;
        for (size_t i = 1; i < n; ++i) {
            const V3 d{pts[i].x - pts[0].x, pts[i].y - pts[0].y, 0};
            const double l = length(d);
            if (l > 1e-12 && l < best) best = l, axis = d * (1.0 / l);
        }
        if (cell == 0) cell = best < 1e300 ? best : 1.0;
    }
    const V3 across{-axis.y, axis.x, 0};
    static const std::array<float, 4> colours[5] = {{0.55f, 0.75f, 0.90f, 1}, {0.60f, 0.82f, 0.62f, 1}, {0.96f, 0.86f, 0.45f, 1},
                                                    {0.95f, 0.60f, 0.32f, 1}, {0.80f, 0.22f, 0.20f, 1}};
    long long count[5] = {0, 0, 0, 0, 0};
    QuadMesh mesh;
    for (size_t i = 0; i < n; ++i) {
        if ((i & 4095) == 0 && h->stopped(run)) return fail(h, run, "Stopped.");
        const double s = num(in, 0, i);
        if (!std::isfinite(s) || s < 0) return fail(h, run, "Speed " + std::to_string(i) + " is not a finite speed of 0 or more.");
        int band = 0;
        while (band < 4 && s >= th[band]) ++band;
        ++count[band];
        emitInteger(h, run, 0, band);
        emitText(h, run, 1, kBandNames[band]);
        emitBoolean(h, run, 2, s >= unsafe);
        if (withPoints) {
            const V3 a = axis * (cell / 2), b = across * (cell / 2), p = pts[i];
            mesh.add({p - a - b, p + a - b, p + a + b, p - a + b}, colours[band]);
        }
    }
    mesh.emit(h, run, 3);
    for (long long c : count) emitNumber(h, run, 4, 100.0 * double(c) / double(n));
    return 1;
}

// Catches what must not leak out of a compute (out of memory above all).
template <int (*F)(const SfHost*, SfRun*, const SfInput*, uint32_t)>
int guarded(const SfHost* h, SfRun* run, const SfInput* in, uint32_t count)
{
    try {
        return F(h, run, in, count);
    } catch (const std::bad_alloc&) {
        return fail(h, run, "Out of memory; use a larger Cell Size.");
    } catch (const std::exception& e) {
        return fail(h, run, std::string("Failed: ") + e.what());
    } catch (...) {
        return fail(h, run, "Failed.");
    }
}

// ---------------------------------------------------------------- the kinds

constexpr uint32_t L = SF_PORT_WHOLE_LIST, O = SF_PORT_OPTIONAL;

const char* kWindIcon =
    "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24'><g fill='none' stroke='#1a85c9' stroke-width='1.6' stroke-linecap='round'>"
    "<path d='M3 8h11a3 3 0 1 0-3-3'/><path d='M3 12h15a3 3 0 1 1-3 3'/><path d='M3 16h7'/></g></svg>";
const char* kStreamIcon =
    "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24'><rect x='10' y='9' width='5' height='6' fill='#55606b'/>"
    "<g fill='none' stroke='#1a85c9' stroke-width='1.3'><path d='M2 6c6 0 7 1 10 1s5-1 10-1'/><path d='M2 12c5 0 6-5 10-5s5 5 10 5'/>"
    "<path d='M2 18c6 0 7-1 10-1s5 1 10 1'/></g></svg>";
const char* kComfortIcon =
    "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24'><rect x='3' y='3' width='6' height='6' fill='#8cbfe6'/><rect x='9' y='3' width='6' height='6' fill='#99d19e'/>"
    "<rect x='15' y='3' width='6' height='6' fill='#f5db73'/><rect x='3' y='9' width='6' height='6' fill='#99d19e'/><rect x='9' y='9' width='6' height='6' fill='#f29952'/>"
    "<rect x='15' y='9' width='6' height='6' fill='#cc3833'/><circle cx='12' cy='18.5' r='2' fill='#2f3a45'/></svg>";

const SfPortInfo kWindIn[] = {
    {"Buildings", SF_MESH, L | O, nullptr, "Closed meshes, surfaces or polysurfaces the wind goes round."},
    {"Terrain", SF_MESH, L | O, nullptr, "Ground surfaces: everything below them is solid (open surfaces are fine)."},
    {"Direction", SF_NUMBER, 0, "0", "Where the wind comes from, degrees clockwise from north (as in EPW files)."},
    {"Speed", SF_NUMBER, 0, "5", "Wind speed at the reference height, m/s (for comfort: the speed exceeded 5% of the time)."},
    {"Reference Height", SF_NUMBER, 0, "10", "Height of Speed above the ground, m (weather stations: 10)."},
    {"Exponent", SF_NUMBER, 0, "0.22", "Power-law exponent of the incoming wind: ~0.15 open country, 0.2-0.27 suburbs, 0.35 city centres."},
    {"3D", SF_BOOLEAN, 0, "No", "No: a horizontal slice at Height (seconds). Yes: a coarse 3D field (tens of seconds)."},
    {"Height", SF_NUMBER, 0, "1.5", "Height above the ground of the slice and of the output grid, m (pedestrians: 1.5)."},
    {"Cell Size", SF_NUMBER, 0, "0", "Grid cell size, m; 0 picks one from the site size and Quality."},
    {"Points", SF_POINT, L | O, nullptr, "Where to give the wind; empty: every cell of the slice at Height."},
    {"Quality", SF_INTEGER, 0, "2", "1 fast, 2 normal, 3 finer grid and a longer average."},
    {"Turbulence", SF_NUMBER, 0, "0.1", "Gustiness of the incoming wind (turbulence intensity, 0 to 0.5)."},
    {"North", SF_NUMBER, 0, "0", "Degrees north is turned anticlockwise from +Y."},
    {"Seed", SF_INTEGER, 0, "12345", "Seed of the random gusts in the incoming wind: the same seed and inputs give the same field."},
    {"Follow Ground", SF_BOOLEAN, 0, "No",
     "A slice (3D No) at Height above the ground under each place (Terrain, else the lowest point), blocked only where a building reaches that height: "
     "canopies, membranes, roofs on posts and bridges let the wind through below them. No: a flat slice above the lowest point."},
};
const SfPortInfo kWindOut[] = {
    {"Points", SF_POINT, L, nullptr, "Where each value is."},
    {"Vectors", SF_VECTOR, L, nullptr, "Mean wind velocity there, m/s."},
    {"Speeds", SF_NUMBER, L, nullptr, "Mean wind speed, m/s."},
    {"Ratios", SF_NUMBER, L, nullptr, "Speed-up: the speed over the open-field speed at the same height (1: as without buildings)."},
    {"Directions", SF_NUMBER, L, nullptr, "Where the wind blows to, degrees clockwise from north."},
    {"Mesh", SF_MESH, 0, nullptr, "The slice coloured by speed (calm pale blue to strong deep red)."},
    {"Cell Size", SF_NUMBER, 0, nullptr, "The grid cell size used, m."},
    {"Report", SF_TEXT, 0, nullptr, "Grid, steps, threads and time."},
};

const SfPortInfo kStreamIn[] = {
    {"Points", SF_POINT, L, nullptr, "Where the vectors are (Wind Field's Points)."},
    {"Vectors", SF_VECTOR, L, nullptr, "The flow at each point (Wind Field's Vectors)."},
    {"Seeds", SF_POINT, L | O, nullptr, "Where lines start; empty: Count lines from the upwind edge."},
    {"Count", SF_INTEGER, 0, "24", "Lines from the upwind edge when no Seeds are given."},
    {"Step", SF_NUMBER, 0, "0", "Length of each step; 0: half the point spacing."},
    {"Max Steps", SF_INTEGER, 0, "2000", "Steps per line at most."},
};
const SfPortInfo kStreamOut[] = {
    {"Streamlines", SF_POLYLINE, L, nullptr, "One polyline per seed, following the flow."},
    {"Speeds", SF_NUMBER, L, nullptr, "Speed at every vertex, line after line (Counts splits them)."},
    {"Counts", SF_INTEGER, L, nullptr, "Vertices of each line."},
    {"Mean Speeds", SF_NUMBER, L, nullptr, "Mean speed along each line."},
};

const SfPortInfo kComfortIn[] = {
    {"Speeds", SF_NUMBER, L, nullptr, "Wind speeds, m/s (Wind Field run with the speed exceeded 5% of the time)."},
    {"Points", SF_POINT, L | O, nullptr, "Where the speeds are (for the coloured cells); as many as Speeds."},
    {"Cell Size", SF_NUMBER, 0, "0", "Size of each coloured cell; 0: from the point spacing."},
    {"Thresholds", SF_NUMBER, L | O, nullptr, "4 rising speeds between the bands, m/s (default 4, 6, 8, 10: Lawson)."},
    {"Unsafe", SF_NUMBER, 0, "15", "Speed above which the place is unsafe for the general public, m/s."},
};
const SfPortInfo kComfortOut[] = {
    {"Bands", SF_INTEGER, L, nullptr, "0 sitting, 1 standing, 2 strolling, 3 walking, 4 uncomfortable."},
    {"Labels", SF_TEXT, L, nullptr, "The band's name."},
    {"Unsafe", SF_BOOLEAN, L, nullptr, "At or above the Unsafe speed."},
    {"Mesh", SF_MESH, 0, nullptr, "A coloured cell per point, by band."},
    {"Shares", SF_NUMBER, L, nullptr, "Percent of the points in each of the 5 bands."},
};

#define N(a) uint32_t(sizeof(a) / sizeof((a)[0]))
const SfKindInfo kWindKinds[] = {
    {sizeof(SfKindInfo), "wind.field", "Wind Field", "Environment", "Mean wind round buildings: a fast lattice Boltzmann solver (design stage, qualitative).",
     "Our own lattice Boltzmann solver (D2Q9 slice or D3Q19 3D, regularised collision, Smagorinsky subgrid model, power-law inlet with light "
     "turbulence). Seconds for a block-sized slice, tens of seconds in 3D. Trends and magnitudes, not engineering accuracy: see "
     "docs/commands/wind.md. A 2D slice has no flow over the roofs, so its wakes are longer than real ones.",
     kWindIcon, kWindIn, N(kWindIn), kWindOut, N(kWindOut), guarded<windFieldRun>},
    {sizeof(SfKindInfo), "wind.streamlines", "Streamlines", "Environment", "Lines that follow a vector field (Wind Field's points and vectors).",
     "Second-order (midpoint) steps of a fixed length through the field, interpolated from the nearby points. Lines stop where the flow stops "
     "or leaves the points.",
     kStreamIcon, kStreamIn, N(kStreamIn), kStreamOut, N(kStreamOut), guarded<streamlinesRun>},
    {sizeof(SfKindInfo), "wind.comfort", "Wind Comfort", "Environment", "Pedestrian wind comfort bands from wind speeds (after the Lawson criteria).",
     "Bands after the Lawson criteria (London Docklands): the speed exceeded 5% of the time under 4 m/s sitting, 6 standing, 8 strolling, "
     "10 walking, above that uncomfortable; 15 m/s and above unsafe. Run Wind Field with Speed = the reference-height speed exceeded 5% of "
     "the hours (and each main wind direction) for a fair picture.",
     kComfortIcon, kComfortIn, N(kComfortIn), kComfortOut, N(kComfortOut), guarded<comfortRun>},
};

}  // namespace

namespace sfenv {
const SfKindInfo* windKinds(uint32_t* count)
{
    *count = N(kWindKinds);
    return kWindKinds;
}
}  // namespace sfenv

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 41E (docs/commands/wind.md): our own fast wind solver for the Environment pack. A lattice Boltzmann method on a
// voxel grid: D2Q9 for a horizontal slice, D3Q19 for a coarse 3D field. Design-stage and qualitative: fast and with
// the right trends, not an engineering CFD code. Header-only C++ with no app or host dependency, so the core tests can
// run it directly.
//
// What it follows (all written here from the published descriptions; no code taken from anywhere):
//  - Lattice BGK and the D2Q9 / D3Q19 lattices: Qian, d'Humieres & Lallemand, "Lattice BGK models for Navier-Stokes
//    equation", Europhys. Lett. 17 (1992) 479-484. Equilibrium to second order in u, cs^2 = 1/3.
//  - Regularised collision (the non-equilibrium part is rebuilt from its second moment before relaxing; far more
//    stable near tau = 0.5): Latt & Chopard, "Lattice Boltzmann method with regularized pre-collision distribution
//    functions", Math. Comput. Simul. 72 (2006) 165-168.
//  - Smagorinsky subgrid model inside LBM, with the local relaxation time solved from the non-equilibrium momentum
//    flux: Hou, Sterling, Chen & Doolen, "A lattice Boltzmann subgrid model for high Reynolds number flows", Fields
//    Inst. Commun. 6 (1996) 151-166. tau = (tau0 + sqrt(tau0^2 + 18 sqrt(2) Cs^2 |Pi_neq| / rho)) / 2 (derived again
//    in the comment at collide()).
//  - Half-way bounce-back on solid cells (no-slip walls), specular reflection for free-slip sides: e.g. Kruger et al.,
//    "The Lattice Boltzmann Method: Principles and Practice", Springer 2017, ch. 5.
//  - Inflow turbulence (optional): a sum of random Fourier modes, each divergence-free (amplitude at right angles to
//    its wave vector) and carried with the mean inlet speed (frozen turbulence), after Kraichnan, "Diffusion by a
//    random velocity field", Phys. Fluids 13 (1970) 22-31, and Smirnov, Shi & Celik, "Random flow generation
//    technique for large eddy simulations and particle-dynamics modeling", J. Fluids Eng. 123 (2001) 359-371.
//    Without it the wake behind a block mixes too little and its recirculation is far too long.
//  - Inlet: power-law profile u(z) = Uref (z / zref)^alpha (wind engineering practice; AIJ Recommendations for Loads
//    on Buildings (2004) give alpha = 0.10, 0.15, 0.20, 0.27, 0.35 for terrain categories I-V), imposed as the
//    equilibrium with density 1. Outlet: zero gradient with a sponge (extra viscosity) over the last cells.
//
// Units: everything inside is lattice units (cell = 1, step = 1). The lattice speed of the fastest inlet cell is 0.1
// (Mach ~0.17); the field is scaled back to m/s by the reference speed. At design scale the flow round sharp-edged
// buildings is close to Reynolds-number independent, so one lattice run serves any reference speed.
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace sfenv::wind {

// ---------------------------------------------------------------- a small thread pool (persistent; one job at a time)

class Pool {
public:
    explicit Pool(int threads)
    {
        int n = threads > 0 ? threads : int(std::thread::hardware_concurrency());
        n = std::clamp(n, 1, 64);
        for (int i = 1; i < n; ++i) m_workers.emplace_back([this, i] { loop(i); });
        m_count = n;
    }
    ~Pool()
    {
        {
            std::lock_guard<std::mutex> l(m_mutex);
            m_quit = true;
            ++m_generation;
        }
        m_wake.notify_all();
        for (std::thread& t : m_workers) t.join();
    }
    Pool(const Pool&) = delete;
    Pool& operator=(const Pool&) = delete;
    int size() const { return m_count; }
    // fn(begin, end) over [0, n) in size() chunks; returns when all are done.
    void run(size_t n, const std::function<void(size_t, size_t)>& fn)
    {
        if (m_count == 1 || n < 2) {
            fn(0, n);
            return;
        }
        {
            std::lock_guard<std::mutex> l(m_mutex);
            m_job = &fn;
            m_n = n;
            m_left = m_count - 1;
            ++m_generation;
        }
        m_wake.notify_all();
        chunk(0);
        std::unique_lock<std::mutex> l(m_mutex);
        m_done.wait(l, [this] { return m_left == 0; });
        m_job = nullptr;
    }

private:
    void chunk(int i)
    {
        const size_t b = m_n * size_t(i) / size_t(m_count), e = m_n * size_t(i + 1) / size_t(m_count);
        if (b < e) (*m_job)(b, e);
    }
    void loop(int i)
    {
        uint64_t seen = 0;
        for (;;) {
            {
                std::unique_lock<std::mutex> l(m_mutex);
                m_wake.wait(l, [&] { return m_generation != seen; });
                seen = m_generation;
                if (m_quit) return;
            }
            chunk(i);
            {
                std::lock_guard<std::mutex> l(m_mutex);
                if (--m_left == 0) m_done.notify_one();
            }
        }
    }
    std::vector<std::thread> m_workers;
    int m_count = 1;
    std::mutex m_mutex;
    std::condition_variable m_wake, m_done;
    uint64_t m_generation = 0;
    bool m_quit = false;
    const std::function<void(size_t, size_t)>* m_job = nullptr;
    size_t m_n = 0;
    int m_left = 0;
};

// ---------------------------------------------------------------- lattices

struct Lattice {
    int q = 0;
    int c[19][3]{};
    float w[19]{};
    int opp[19]{}, flipY[19]{}, flipZ[19]{};
    // Q_i : Pi coefficients: c_a c_b - delta_ab / 3, in the order xx, yy, zz, xy, xz, yz (off-diagonals counted twice)
    float qq[19][6]{};

    explicit Lattice(bool threeD)
    {
        std::vector<std::array<int, 3>> dirs;
        std::vector<float> ws;
        dirs.push_back({0, 0, 0});
        if (!threeD) {
            ws.push_back(4.f / 9);
            for (auto d : {std::array<int, 3>{1, 0, 0}, {0, 1, 0}, {-1, 0, 0}, {0, -1, 0}}) dirs.push_back(d), ws.push_back(1.f / 9);
            for (auto d : {std::array<int, 3>{1, 1, 0}, {-1, 1, 0}, {-1, -1, 0}, {1, -1, 0}}) dirs.push_back(d), ws.push_back(1.f / 36);
        } else {
            ws.push_back(1.f / 3);
            for (int a = 0; a < 3; ++a)
                for (int s : {1, -1}) {
                    std::array<int, 3> d{0, 0, 0};
                    d[a] = s;
                    dirs.push_back(d), ws.push_back(1.f / 18);
                }
            for (int a = 0; a < 3; ++a)
                for (int b = a + 1; b < 3; ++b)
                    for (int s : {1, -1})
                        for (int t : {1, -1}) {
                            std::array<int, 3> d{0, 0, 0};
                            d[a] = s, d[b] = t;
                            dirs.push_back(d), ws.push_back(1.f / 36);
                        }
        }
        q = int(dirs.size());
        for (int i = 0; i < q; ++i) {
            for (int a = 0; a < 3; ++a) c[i][a] = dirs[i][a];
            w[i] = ws[i];
        }
        auto find = [&](int x, int y, int z) {
            for (int j = 0; j < q; ++j)
                if (c[j][0] == x && c[j][1] == y && c[j][2] == z) return j;
            return 0;
        };
        for (int i = 0; i < q; ++i) {
            opp[i] = find(-c[i][0], -c[i][1], -c[i][2]);
            flipY[i] = find(c[i][0], -c[i][1], c[i][2]);
            flipZ[i] = find(c[i][0], c[i][1], -c[i][2]);
            const float x = float(c[i][0]), y = float(c[i][1]), z = float(c[i][2]);
            qq[i][0] = x * x - 1.f / 3, qq[i][1] = y * y - 1.f / 3, qq[i][2] = threeD ? z * z - 1.f / 3 : 0.f;
            qq[i][3] = 2 * x * y, qq[i][4] = 2 * x * z, qq[i][5] = 2 * y * z;
        }
    }
};

// ---------------------------------------------------------------- the solver

struct Config {
    int nx = 0, ny = 0, nz = 1;  // nz == 1: D2Q9 in x, y
    std::vector<float> inlet;    // lattice inlet speed along +x, one per z layer (size nz)
    double tau0 = 0.5005;        // molecular part (lattice viscosity (tau0 - 0.5) / 3)
    double smagorinsky = 0.17;   // Cs (Lilly's value for 3D; Wind Field uses 0.25 for a 2D slice)
    bool groundNoSlip = false;   // z = 0 side of a 3D grid: bounce-back (else free-slip)
    bool closed = false;         // every side a no-slip wall, no inlet (tests: mass conservation)
    int sponge = 0;              // cells before the outlet with extra viscosity
    double turbulence = 0.0;     // inflow turbulence intensity (rms / local inlet speed); 0: steady inflow
    double turbulenceScale = 8;  // its length scale, cells
    uint32_t seed = 12345;
    // 2D only: each step the velocity relaxes towards the free wind by this fraction (a linear drag towards U). A
    // horizontal slice has no wind above the roofs to mix with; this stands in for that exchange, as linear (Rayleigh)
    // drag is used to stand in for the third dimension in two-dimensional turbulence (e.g. Boffetta & Ecke, "Two-
    // dimensional turbulence", Annu. Rev. Fluid Mech. 44 (2012) 427-451). Without it the slice grows huge eddies.
    double relax = 0;
    bool vectorised = true;      // false: every cell through the plain per-cell code (tests compare the two)
    int threads = 0;             // 0: all cores
};

class Solver {
public:
    Solver(Config cfg, std::vector<uint8_t> solid)
        : m_cfg(std::move(cfg)), m_lat(m_cfg.nz > 1), m_solid(std::move(solid)), m_pool(m_cfg.threads)
    {
        m_n = size_t(m_cfg.nx) * size_t(m_cfg.ny) * size_t(m_cfg.nz);
        if (m_solid.size() != m_n) m_solid.assign(m_n, 0);
        m_stride = (m_n + 1023) / 1024 * 1024 + 48;  // 19 streams 192 bytes apart in the cache sets
        if (int(m_cfg.inlet.size()) != m_cfg.nz) m_cfg.inlet.assign(size_t(m_cfg.nz), 0.f);
        const int q = m_lat.q;
        m_a.assign(m_stride * q, 0.f);
        m_b.assign(m_stride * q, 0.f);
        makeModes();
        m_inflow.assign(size_t(m_cfg.ny) * size_t(m_cfg.nz) * 3, 0.f);
        updateInflow();
        for (int i = 0; i < q; ++i)
            m_off[i] = -(long long)m_lat.c[i][0] - (long long)m_lat.c[i][1] * m_cfg.nx - (long long)m_lat.c[i][2] * m_cfg.nx * m_cfg.ny;
    }

    const Config& config() const { return m_cfg; }
    size_t cells() const { return m_n; }
    int threads() const { return m_pool.size(); }
    const std::vector<uint8_t>& solid() const { return m_solid; }
    size_t index(int x, int y, int z) const { return size_t(x) + size_t(m_cfg.nx) * (size_t(y) + size_t(m_cfg.ny) * size_t(z)); }

    // Density 1 and the inlet velocity everywhere (0 in solids); `perturb` adds a small smooth disturbance (tests).
    void init(const std::function<void(int, int, int, float u[3])>& velocity = {})
    {
        for (int z = 0; z < m_cfg.nz; ++z)
            for (int y = 0; y < m_cfg.ny; ++y)
                for (int x = 0; x < m_cfg.nx; ++x) {
                    const size_t id = index(x, y, z);
                    float u[3] = {m_cfg.closed ? 0.f : m_cfg.inlet[size_t(z)], 0.f, 0.f};
                    if (velocity) velocity(x, y, z, u);
                    if (m_solid[id]) u[0] = u[1] = u[2] = 0;
                    float f[19];
                    equilibrium(1.f, u, f);
                    for (int i = 0; i < m_lat.q; ++i) m_a[size_t(i) * m_stride + id] = f[i];
                }
        m_b = m_a;
        m_steps = 0;
    }

    // One time step (pull streaming fused with the collision), on all threads.
    void step()
    {
        updateInflow();
        const size_t rows = size_t(m_cfg.ny) * size_t(m_cfg.nz);
        m_pool.run(rows, [&](size_t r0, size_t r1) {
            for (size_t r = r0; r < r1; ++r) row(int(r % size_t(m_cfg.ny)), int(r / size_t(m_cfg.ny)));
        });
        std::swap(m_a, m_b);
        ++m_steps;
        if (m_averaging) ++m_samples;
    }
    long long steps() const { return m_steps; }

    // Time averaging of the velocity from the next step on.
    void startAverage()
    {
        m_mean.assign(m_n * 3, 0.0);
        m_samples = 0;
        m_averaging = true;
    }
    void stopAverage() { m_averaging = false; }
    long long samples() const { return m_samples; }

    // Velocity at a cell: the time mean when averaging was run, else the current one. Solid cells: 0.
    void velocity(size_t id, double u[3]) const
    {
        u[0] = u[1] = u[2] = 0;
        if (id >= m_n || m_solid[id]) return;
        if (m_samples > 0) {
            for (int a = 0; a < 3; ++a) u[a] = m_mean[3 * id + a] / double(m_samples);
            return;
        }
        double rho = 1;
        for (int i = 0; i < m_lat.q; ++i) {
            const double f = m_a[size_t(i) * m_stride + id];
            rho += f;
            for (int a = 0; a < 3; ++a) u[a] += f * m_lat.c[i][a];
        }
        for (int a = 0; a < 3; ++a) u[a] /= rho;
    }
    double density(size_t id) const
    {
        double rho = 1;
        for (int i = 0; i < m_lat.q; ++i) rho += m_a[size_t(i) * m_stride + id];
        return rho;
    }
    // Total mass in the fluid cells.
    double mass() const
    {
        double m = 0;
        for (size_t id = 0; id < m_n; ++id)
            if (!m_solid[id]) m += density(id);
        return m;
    }
    // Every population finite and every speed below 0.5 (lattice): the run has not blown up.
    bool healthy() const
    {
        for (size_t id = 0; id < m_n; ++id) {
            if (m_solid[id]) continue;
            double u[3];
            double rho = 1, j[3] = {0, 0, 0};
            for (int i = 0; i < m_lat.q; ++i) {
                const double f = m_a[size_t(i) * m_stride + id];
                if (!std::isfinite(f)) return false;
                rho += f;
                for (int a = 0; a < 3; ++a) j[a] += f * m_lat.c[i][a];
            }
            if (!(rho > 0.2 && rho < 5)) return false;
            for (int a = 0; a < 3; ++a) u[a] = j[a] / rho;
            if (u[0] * u[0] + u[1] * u[1] + u[2] * u[2] > 0.25) return false;
        }
        return true;
    }

private:
    // Shifted equilibrium (f - w): w (rho (1 + 3 c.u + 4.5 (c.u)^2 - 1.5 u.u) - 1).
    void equilibrium(float rho, const float u[3], float* f) const
    {
        const float uu = u[0] * u[0] + u[1] * u[1] + u[2] * u[2];
        for (int i = 0; i < m_lat.q; ++i) {
            const float cu = m_lat.c[i][0] * u[0] + m_lat.c[i][1] * u[1] + m_lat.c[i][2] * u[2];
            f[i] = m_lat.w[i] * (rho * (1.f + 3.f * cu + 4.5f * cu * cu - 1.5f * uu) - 1.f);
        }
    }

    // The population arriving at (x, y, z) along direction i (the post-collision values of the last step).
    float pull(const float* src, int x, int y, int z, size_t id, int i) const
    {
        const int* c = m_lat.c[i];
        int sx = x - c[0], sy = y - c[1], sz = z - c[2], d = i;
        const int nx = m_cfg.nx, ny = m_cfg.ny, nz = m_cfg.nz;
        if (m_cfg.closed) {
            if (sx < 0 || sx >= nx || sy < 0 || sy >= ny || sz < 0 || sz >= nz) return src[size_t(m_lat.opp[i]) * m_stride + id];
        } else {
            if (sz < 0) {
                if (m_cfg.groundNoSlip) return src[size_t(m_lat.opp[i]) * m_stride + id];
                sz = z, d = m_lat.flipZ[d];
            } else if (sz >= nz) {
                sz = z, d = m_lat.flipZ[d];
            }
            if (sy < 0 || sy >= ny) sy = y, d = m_lat.flipY[d];
            // inlet: the equilibrium of the given velocity at density 1 (simple and robust; it fixes the mean
            // pressure too); outlet: zero gradient (this cell's own value), with the sponge before it.
            if (sx < 0) {
                const float* u = &m_inflow[3 * (size_t(y) + size_t(ny) * size_t(z))];
                const float uu = u[0] * u[0] + u[1] * u[1] + u[2] * u[2];
                const float cu = c[0] * u[0] + c[1] * u[1] + c[2] * u[2];
                return m_lat.w[i] * (3.f * cu + 4.5f * cu * cu - 1.5f * uu);
            }
            if (sx >= nx) sx = x;
        }
        const size_t s = size_t(sx) + size_t(nx) * (size_t(sy) + size_t(ny) * size_t(sz));
        if (m_solid[s]) return src[size_t(m_lat.opp[i]) * m_stride + id];
        return src[size_t(d) * m_stride + s];
    }

    struct Mode {
        double k[3], a[3], phase;
    };
    // Random Fourier modes for the inflow turbulence (see the header comment); a fixed seed, so runs repeat.
    void makeModes()
    {
        m_modes.clear();
        if (!(m_cfg.turbulence > 0)) return;
        uint64_t st = m_cfg.seed * 6364136223846793005ULL + 1442695040888963407ULL;
        auto rnd = [&] {
            st = st * 6364136223846793005ULL + 1442695040888963407ULL;
            return double(st >> 11) / 9007199254740992.0;
        };
        const bool threeD = m_cfg.nz > 1;
        const int n = 24;
        const double L = std::max(2.0, m_cfg.turbulenceScale);
        for (int m = 0; m < n; ++m) {
            Mode md{};
            double d[3];
            if (threeD) {
                const double cz = 2 * rnd() - 1, ph = 2 * 3.14159265358979 * rnd(), r = std::sqrt(1 - cz * cz);
                d[0] = r * std::cos(ph), d[1] = r * std::sin(ph), d[2] = cz;
            } else {
                const double ph = 2 * 3.14159265358979 * rnd();
                d[0] = std::cos(ph), d[1] = std::sin(ph), d[2] = 0;
            }
            const double lambda = L * (0.5 + 1.5 * rnd());
            const double kk = 2 * 3.14159265358979 / lambda;
            double a[3];
            if (threeD) {
                const double z0 = 2 * rnd() - 1, z1 = 2 * rnd() - 1, z2 = 2 * rnd() - 1;  // a = zeta x d
                a[0] = z1 * d[2] - z2 * d[1], a[1] = z2 * d[0] - z0 * d[2], a[2] = z0 * d[1] - z1 * d[0];
            } else {
                a[0] = -d[1], a[1] = d[0], a[2] = 0;
            }
            const double al = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
            const double scale = (al > 1e-9 ? 1 / al : 0) * std::sqrt((threeD ? 6.0 : 4.0) / n);
            for (int c = 0; c < 3; ++c) md.k[c] = kk * d[c], md.a[c] = a[c] * scale;
            md.phase = 2 * 3.14159265358979 * rnd();
            m_modes.push_back(md);
        }
    }
    // The inlet velocity of every (y, z) for the coming step: the profile plus the modes at x = -U t.
    void updateInflow()
    {
        const int ny = m_cfg.ny, nz = m_cfg.nz;
        float umean = 0;
        for (float u : m_cfg.inlet) umean = std::max(umean, u);
        umean *= 0.8f;
        m_freeU = m_cfg.inlet[0];
        for (int z = 0; z < nz; ++z)
            for (int y = 0; y < ny; ++y) {
                float* u = &m_inflow[3 * (size_t(y) + size_t(ny) * size_t(z))];
                const double U = m_cfg.inlet[size_t(z)];
                double v[3] = {0, 0, 0};
                for (const Mode& md : m_modes) {
                    const double arg = md.k[1] * (y + 0.5) + md.k[2] * (z + 0.5) - md.k[0] * umean * double(m_steps) + md.phase;
                    const double cs = std::cos(arg);
                    for (int c = 0; c < 3; ++c) v[c] += md.a[c] * cs;
                }
                const double I = m_cfg.turbulence * U;
                u[0] = float(U + I * v[0]), u[1] = float(I * v[1]), u[2] = float(I * v[2]);
            }
    }

    void row(int y, int z)
    {
        if (m_lat.q == 9) rowT<9>(y, z);
        else rowT<19>(y, z);
    }

    // The same step for the cells 1 .. nx-2 of a row whose neighbours are all inside the grid, written as loops over x
    // for each direction so the compiler vectorises them (several cells per instruction). Solid cells are computed
    // too and their values written: nothing reads a solid cell's populations (a fluid cell next to it bounces its
    // own back), and velocity(), mass() and healthy() skip solids.
    template <int Q>
    void rowInner(int y, int z)
    {
        const int L = m_cfg.nx - 2;
        const bool threeD = m_cfg.nz > 1;
        const size_t n = m_stride, base = index(1, y, z);
        const float* src = m_a.data();
        float* dst = m_b.data();
        const uint8_t* solid = m_solid.data();
        thread_local std::vector<float> buffer;
        buffer.resize(size_t(Q + 12) * size_t(L));
        float* F = buffer.data();  // F[i * L + k]: the pulled populations, later the equilibria
        float *rho = F + size_t(Q) * L, *ux = rho + L, *uy = ux + L, *uz = uy + L, *pxx = uz + L, *pyy = pxx + L, *pzz = pyy + L;
        float *pxy = pzz + L, *pxz = pxy + L, *pyz = pxz + L, *keep = pyz + L, *tmp = keep + L;
        (void)tmp;
        for (int i = 0; i < Q; ++i) {
            const long long o = m_off[i];
            const float* a = src + size_t(i) * n + size_t((long long)base + o);
            const float* b = src + size_t(m_lat.opp[i]) * n + base;
            const uint8_t* sa = solid + size_t((long long)base + o);
            float* Fi = F + size_t(i) * L;
            for (int k = 0; k < L; ++k) Fi[k] = sa[k] ? b[k] : a[k];
        }
        for (int k = 0; k < L; ++k) rho[k] = 1.f, ux[k] = uy[k] = uz[k] = 0.f;
        for (int i = 0; i < Q; ++i) {
            const float cx = float(m_lat.c[i][0]), cy = float(m_lat.c[i][1]), cz = float(m_lat.c[i][2]);
            const float* Fi = F + size_t(i) * L;
            for (int k = 0; k < L; ++k) rho[k] += Fi[k], ux[k] += cx * Fi[k], uy[k] += cy * Fi[k], uz[k] += cz * Fi[k];
        }
        for (int k = 0; k < L; ++k) {
            const float r = rho[k] > 0.05f ? rho[k] : 0.05f;  // keeps a bad cell from dividing by zero
            const float inv = 1.f / r;
            rho[k] = r, ux[k] *= inv, uy[k] *= inv, uz[k] *= inv;
            pxx[k] = pyy[k] = pzz[k] = pxy[k] = pxz[k] = pyz[k] = 0.f;
        }
        if (m_averaging) {
            double* m = m_mean.data() + 3 * base;
            for (int k = 0; k < L; ++k) m[3 * k] += ux[k], m[3 * k + 1] += uy[k], m[3 * k + 2] += uz[k];
        }
        for (int i = 0; i < Q; ++i) {
            const float cx = float(m_lat.c[i][0]), cy = float(m_lat.c[i][1]), cz = float(m_lat.c[i][2]), w = m_lat.w[i];
            float* Fi = F + size_t(i) * L;
            for (int k = 0; k < L; ++k) {
                const float cu = cx * ux[k] + cy * uy[k] + cz * uz[k];
                const float uu = 1.5f * (ux[k] * ux[k] + uy[k] * uy[k] + uz[k] * uz[k]);
                const float feq = w * (rho[k] * (1.f + 3.f * cu + 4.5f * cu * cu - uu) - 1.f);
                const float g = Fi[k] - feq;
                pxx[k] += g * cx * cx, pyy[k] += g * cy * cy, pzz[k] += g * cz * cz;
                pxy[k] += g * cx * cy, pxz[k] += g * cx * cz, pyz[k] += g * cy * cz;
                Fi[k] = feq;
            }
        }
        const float tau0 = float(m_cfg.tau0), cs2 = float(m_cfg.smagorinsky * m_cfg.smagorinsky);
        const int spongeStart = m_cfg.nx - m_cfg.sponge;
        const float relax = threeD ? 0.f : float(m_cfg.relax), freeU = m_freeU;
        for (int k = 0; k < L; ++k) {
            const float pp = pxx[k] * pxx[k] + pyy[k] * pyy[k] + pzz[k] * pzz[k] + 2 * (pxy[k] * pxy[k] + pxz[k] * pxz[k] + pyz[k] * pyz[k]);
            float tau = 0.5f * (tau0 + std::sqrt(tau0 * tau0 + 18.f * cs2 * std::sqrt(2.f * pp) / rho[k]));
            const int x = k + 1;
            if (x >= spongeStart) {
                const float s = float(x - spongeStart + 1) / float(m_cfg.sponge);
                tau += 0.5f * s * s;
            }
            keep[k] = 4.5f * (1.f - 1.f / tau);
            if (relax > 0) ux[k] += tau * relax * (freeU - ux[k]), uy[k] -= tau * relax * uy[k];  // see rowT
        }
        if (relax > 0)
            for (int i = 0; i < Q; ++i) {
                const float cx = float(m_lat.c[i][0]), cy = float(m_lat.c[i][1]), w = m_lat.w[i];
                float* Fi = F + size_t(i) * L;
                for (int k = 0; k < L; ++k) {
                    const float cu = cx * ux[k] + cy * uy[k];
                    Fi[k] = w * (rho[k] * (1.f + 3.f * cu + 4.5f * cu * cu - 1.5f * (ux[k] * ux[k] + uy[k] * uy[k])) - 1.f);
                }
            }
        for (int i = 0; i < Q; ++i) {
            const float* a = m_lat.qq[i];
            const float q0 = a[0], q1 = a[1], q2 = a[2], q3 = a[3], q4 = a[4], q5 = a[5], w = m_lat.w[i];
            const float* Fi = F + size_t(i) * L;
            float* out = dst + size_t(i) * n + base;
            for (int k = 0; k < L; ++k)
                out[k] = Fi[k] + keep[k] * w * (q0 * pxx[k] + q1 * pyy[k] + q2 * pzz[k] + q3 * pxy[k] + q4 * pxz[k] + q5 * pyz[k]);
        }
    }

    // The kernel for one row of cells along x. The lattice tables are copied to locals so the compiler knows the
    // stores into dst cannot change them (and unrolls the Q loops).
    template <int Q>
    void rowT(int y, int z)
    {
        const int nx = m_cfg.nx;
        const bool threeD = m_cfg.nz > 1;
        const bool edgeRow = y == 0 || y == m_cfg.ny - 1 || (threeD && (z == 0 || z == m_cfg.nz - 1));
        const float* src = m_a.data();
        float* dst = m_b.data();
        const uint8_t* solid = m_solid.data();
        const size_t n = m_stride;
        float cx[Q], cy[Q], cz[Q], w[Q], qq[Q][6];
        int opp[Q];
        long long off[Q];
        for (int i = 0; i < Q; ++i) {
            cx[i] = float(m_lat.c[i][0]), cy[i] = float(m_lat.c[i][1]), cz[i] = float(m_lat.c[i][2]);
            w[i] = m_lat.w[i], opp[i] = m_lat.opp[i], off[i] = m_off[i];
            for (int k = 0; k < 6; ++k) qq[i][k] = m_lat.qq[i][k];
        }
        const float tau0 = float(m_cfg.tau0), cs2 = float(m_cfg.smagorinsky * m_cfg.smagorinsky);
        const int spongeStart = nx - m_cfg.sponge;
        const float relax = threeD ? 0.f : float(m_cfg.relax), freeU = m_freeU;
        double* mean = m_averaging ? m_mean.data() : nullptr;
        float f[Q];
        const size_t base = index(0, y, z);
        for (int x = 0; x < nx; ++x) {
            if (!edgeRow && x == 1 && nx > 2 && m_cfg.vectorised) {
                rowInner<Q>(y, z);  // the inside of the row, vectorised
                x = nx - 2;
                continue;
            }
            const size_t id = base + size_t(x);
            if (solid[id]) continue;
            if (!edgeRow && x > 0 && x < nx - 1) {
                for (int i = 0; i < Q; ++i) {
                    const size_t s = size_t((long long)id + off[i]);
                    f[i] = solid[s] ? src[size_t(opp[i]) * n + id] : src[size_t(i) * n + s];
                }
            } else {
                for (int i = 0; i < Q; ++i) f[i] = pull(src, x, y, z, id, i);
            }
            float rho = 1.f, jx = 0, jy = 0, jz = 0;
            for (int i = 0; i < Q; ++i) rho += f[i], jx += f[i] * cx[i], jy += f[i] * cy[i], jz += f[i] * cz[i];
            if (!(rho > 0.05f)) rho = 0.05f;  // keeps a bad cell from dividing by zero; healthy() reports it
            const float ux = jx / rho, uy = jy / rho, uz = jz / rho;
            if (mean) {
                double* m = mean + 3 * id;
                m[0] += ux, m[1] += uy, m[2] += uz;
            }
            const float uu = 1.5f * (ux * ux + uy * uy + uz * uz);
            float feq[Q];
            float pxx = 0, pyy = 0, pzz = 0, pxy = 0, pxz = 0, pyz = 0;  // non-equilibrium momentum flux
            for (int i = 0; i < Q; ++i) {
                const float cu = cx[i] * ux + cy[i] * uy + cz[i] * uz;
                feq[i] = w[i] * (rho * (1.f + 3.f * cu + 4.5f * cu * cu - uu) - 1.f);
                const float g = f[i] - feq[i];
                pxx += g * cx[i] * cx[i], pyy += g * cy[i] * cy[i], pzz += g * cz[i] * cz[i];
                pxy += g * cx[i] * cy[i], pxz += g * cx[i] * cz[i], pyz += g * cy[i] * cz[i];
            }
            // Smagorinsky (Hou et al. 1996): Pi_neq ~ -2 rho cs^2 tau S, so |S| = sqrt(2 S:S) = 3 Q / (2 rho tau) with
            // Q = sqrt(2 Pi:Pi); tau = tau0 + 3 Cs^2 |S| then gives tau^2 - tau0 tau - 9 Cs^2 Q / (2 rho) = 0.
            const float pp = pxx * pxx + pyy * pyy + pzz * pzz + 2 * (pxy * pxy + pxz * pxz + pyz * pyz);
            const float Qn = std::sqrt(2.f * pp);
            float tau = 0.5f * (tau0 + std::sqrt(tau0 * tau0 + 18.f * cs2 * Qn / rho));
            if (x >= spongeStart) {
                const float s = float(x - spongeStart + 1) / float(m_cfg.sponge);
                tau += 0.5f * s * s;
            }
            const float keep = 4.5f * (1.f - 1.f / tau);
            if (relax > 0) {
                // the slice's pull towards the free wind (a force rho lambda (U - u), put in by shifting the equilibrium
                // velocity by tau F / rho)
                const float ex = ux + tau * relax * (freeU - ux), ey = uy - tau * relax * uy;
                const float uu2 = 1.5f * (ex * ex + ey * ey);
                for (int i = 0; i < Q; ++i) {
                    const float cu = cx[i] * ex + cy[i] * ey;
                    feq[i] = w[i] * (rho * (1.f + 3.f * cu + 4.5f * cu * cu - uu2) - 1.f);
                }
            }
            // regularised collision (Latt & Chopard 2006): f = feq + (1 - 1/tau) w_i 4.5 Q_i : Pi
            for (int i = 0; i < Q; ++i) {
                const float qp = qq[i][0] * pxx + qq[i][1] * pyy + qq[i][2] * pzz + qq[i][3] * pxy + qq[i][4] * pxz + qq[i][5] * pyz;
                dst[size_t(i) * n + id] = feq[i] + keep * w[i] * qp;
            }
        }
    }

    Config m_cfg;
    Lattice m_lat;
    std::vector<uint8_t> m_solid;
    Pool m_pool;
    size_t m_n = 0, m_stride = 0;  // cells; distance between two directions' arrays
    long long m_off[19]{};
    std::vector<float> m_a, m_b;  // populations minus their weights, [direction][cell]
    std::vector<double> m_mean;
    std::vector<Mode> m_modes;
    std::vector<float> m_inflow;  // inlet velocity per (y, z), 3 floats
    float m_freeU = 0;            // the slice's free wind this step (2D relax)
    bool m_averaging = false;
    long long m_samples = 0, m_steps = 0;
};

// ---------------------------------------------------------------- voxelising meshes

struct Tri3 {
    double p[3][3];  // three corners, xyz
};

// A regular grid of cells: centre of cell (i, j, k) at origin + (i + 0.5, j + 0.5, k + 0.5) * h.
struct GridSpec {
    double origin[3] = {0, 0, 0};
    double h = 1;
    int nx = 0, ny = 0, nz = 1;
    double centre(int axis, int i) const { return origin[axis] + (i + 0.5) * h; }
};

namespace detail {
// Rasterises a triangle onto the plane of axes (a, b) at cell centres; for each centre inside, gives the third
// coordinate there. Centres are nudged by tiny odd fractions of a cell so shared edges and vertices of axis-aligned
// boxes never fall exactly on a centre (each crossing counted once).
template <class Fn>
void raster(const Tri3& t, const GridSpec& g, int a, int b, int na, int nb, Fn&& fn)
{
    const int c = 3 - a - b;
    const double ea = 1.234567e-6 * g.h, eb = 2.718281e-6 * g.h;
    double lo[2] = {1e300, 1e300}, hi[2] = {-1e300, -1e300};
    for (int k = 0; k < 3; ++k) {
        lo[0] = std::min(lo[0], t.p[k][a]), hi[0] = std::max(hi[0], t.p[k][a]);
        lo[1] = std::min(lo[1], t.p[k][b]), hi[1] = std::max(hi[1], t.p[k][b]);
    }
    const int i0 = std::max(0, int(std::floor((lo[0] - g.origin[a]) / g.h - 0.5))), i1 = std::min(na - 1, int(std::ceil((hi[0] - g.origin[a]) / g.h - 0.5)));
    const int j0 = std::max(0, int(std::floor((lo[1] - g.origin[b]) / g.h - 0.5))), j1 = std::min(nb - 1, int(std::ceil((hi[1] - g.origin[b]) / g.h - 0.5)));
    if (i0 > i1 || j0 > j1) return;
    const double ax = t.p[0][a], ay = t.p[0][b], bx = t.p[1][a], by = t.p[1][b], cx = t.p[2][a], cy = t.p[2][b];
    const double area = (bx - ax) * (cy - ay) - (cx - ax) * (by - ay);
    if (std::fabs(area) < 1e-30) return;
    for (int j = j0; j <= j1; ++j)
        for (int i = i0; i <= i1; ++i) {
            const double px = g.centre(a, i) + ea, py = g.centre(b, j) + eb;
            const double w0 = ((bx - px) * (cy - py) - (cx - px) * (by - py)) / area;
            const double w1 = ((cx - px) * (ay - py) - (ax - px) * (cy - py)) / area;
            const double w2 = 1 - w0 - w1;
            if (w0 < 0 || w1 < 0 || w2 < 0) continue;
            fn(i, j, w0 * t.p[0][c] + w1 * t.p[1][c] + w2 * t.p[2][c]);
        }
}
}  // namespace detail

// Marks the cells whose centres are inside closed meshes (crossings counted along +x in each row). Returns how many
// rows had an odd number of crossings (open meshes: their last span is left open).
inline int voxeliseSolids(const std::vector<Tri3>& tris, const GridSpec& g, std::vector<uint8_t>& solid, const std::function<bool()>& stop = {})
{
    std::vector<std::vector<double>> rows(size_t(g.ny) * size_t(g.nz));
    size_t k = 0;
    for (const Tri3& t : tris) {
        if ((++k & 4095) == 0 && stop && stop()) return 0;
        detail::raster(t, g, 1, 2, g.ny, g.nz, [&](int j, int kz, double x) { rows[size_t(j) + size_t(g.ny) * size_t(kz)].push_back(x); });
    }
    int odd = 0;
    for (size_t r = 0; r < rows.size(); ++r) {
        auto& xs = rows[r];
        if (xs.empty()) continue;
        std::sort(xs.begin(), xs.end());
        if (xs.size() % 2) ++odd;
        const int j = int(r % size_t(g.ny)), kz = int(r / size_t(g.ny));
        for (size_t p = 0; p + 1 < xs.size(); p += 2) {
            const int a = std::max(0, int(std::ceil((xs[p] - g.origin[0]) / g.h - 0.5)));
            const int b = std::min(g.nx - 1, int(std::floor((xs[p + 1] - g.origin[0]) / g.h - 0.5)));
            for (int i = a; i <= b; ++i) solid[size_t(i) + size_t(g.nx) * (size_t(j) + size_t(g.ny) * size_t(kz))] = 1;
        }
    }
    return odd;
}

// Marks every cell below the highest point of the terrain meshes in its column (open surfaces are fine).
inline void voxeliseTerrain(const std::vector<Tri3>& tris, const GridSpec& g, std::vector<uint8_t>& solid, const std::function<bool()>& stop = {})
{
    std::vector<double> top(size_t(g.nx) * size_t(g.ny), -1e300);
    size_t k = 0;
    for (const Tri3& t : tris) {
        if ((++k & 4095) == 0 && stop && stop()) return;
        detail::raster(t, g, 0, 1, g.nx, g.ny, [&](int i, int j, double z) {
            double& m = top[size_t(i) + size_t(g.nx) * size_t(j)];
            m = std::max(m, z);
        });
    }
    for (int j = 0; j < g.ny; ++j)
        for (int i = 0; i < g.nx; ++i) {
            const double zt = top[size_t(i) + size_t(g.nx) * size_t(j)];
            for (int kz = 0; kz < g.nz && g.centre(2, kz) < zt; ++kz) solid[size_t(i) + size_t(g.nx) * (size_t(j) + size_t(g.ny) * size_t(kz))] = 1;
        }
}

// ---------------------------------------------------------------- sampling

// Trilinear mean velocity at a point in cell units (cell centres at integer + 0.5); solid cells count as 0, points
// outside the grid are clamped to its edge cells.
inline void sampleCells(const Solver& s, double x, double y, double z, double u[3])
{
    const Config& c = s.config();
    u[0] = u[1] = u[2] = 0;
    double p[3] = {x - 0.5, y - 0.5, z - 0.5};
    const int n[3] = {c.nx, c.ny, c.nz};
    int i0[3];
    double t[3];
    for (int a = 0; a < 3; ++a) {
        p[a] = std::clamp(p[a], 0.0, double(n[a] - 1));
        i0[a] = std::min(int(p[a]), std::max(0, n[a] - 2));
        t[a] = n[a] > 1 ? p[a] - i0[a] : 0;
    }
    for (int dz = 0; dz < (n[2] > 1 ? 2 : 1); ++dz)
        for (int dy = 0; dy < 2; ++dy)
            for (int dx = 0; dx < 2; ++dx) {
                const double w = (dx ? t[0] : 1 - t[0]) * (dy ? t[1] : 1 - t[1]) * (n[2] > 1 ? (dz ? t[2] : 1 - t[2]) : 1.0);
                if (w == 0) continue;
                double v[3];
                s.velocity(s.index(std::min(i0[0] + dx, n[0] - 1), std::min(i0[1] + dy, n[1] - 1), std::min(i0[2] + dz, n[2] - 1)), v);
                for (int a = 0; a < 3; ++a) u[a] += w * v[a];
            }
}

// ---------------------------------------------------------------- running a case

struct RunPlan {
    long long warmSteps = 0, averageSteps = 0;
};
// Steps for `warm` and `average` flow-throughs of the domain length at the fastest inlet speed.
inline RunPlan planRun(const Config& c, double warm, double average)
{
    float umax = 0.01f;
    for (float u : c.inlet) umax = std::max(umax, u);
    const double through = double(c.nx) / double(umax);
    return {(long long)std::ceil(warm * through), (long long)std::ceil(average * through)};
}

// Runs warm-up then averaging; progress(0..1) and stop() are called every few steps. Returns false when stopped or
// when the run blew up (`blewUp` set).
inline bool runCase(Solver& s, const RunPlan& plan, const std::function<bool()>& stop, const std::function<void(double)>& progress, bool& blewUp)
{
    blewUp = false;
    const long long total = plan.warmSteps + plan.averageSteps;
    for (long long k = 0; k < total; ++k) {
        if (k == plan.warmSteps) s.startAverage();
        s.step();
        if ((k & 15) == 15) {
            if (stop && stop()) return false;
            if (progress) progress(double(k + 1) / double(total));
        }
        if ((k & 511) == 511 && !s.healthy()) {
            blewUp = true;
            return false;
        }
    }
    s.stopAverage();
    if (!s.healthy()) {
        blewUp = true;
        return false;
    }
    return true;
}

}  // namespace sfenv::wind

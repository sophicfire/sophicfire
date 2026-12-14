// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 45D: heightfield terrain operations (TerrainField.h). Our own code from public descriptions.
#include "core/TerrainField.h"

#include "core/Interrupt.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <unordered_map>

namespace dn::tfield {

namespace {

// Stop (the node's Stop button) or its time limit (the evaluator's InterruptScope).
bool stopped(const std::atomic<bool>* c) { return (c && c->load(std::memory_order_relaxed)) || dn::interrupted(); }

double smoothstep(double e0, double e1, double x)
{
    if (e1 <= e0) return x >= e1 ? 1.0 : 0.0;
    const double u = std::clamp((x - e0) / (e1 - e0), 0.0, 1.0);
    return u * u * (3 - 2 * u);
}

// ---------------------------------------------------------------- the spline fit
// Unknowns: the heights at the grid points. Energy: data (each sample's bilinear height minus its height, squared,
// times w) + (1 - tension) x the thin-plate energy (second differences along x, along y and twice the mixed one, squared)
// + tension / 10 x the membrane energy (first differences squared). Its normal equations are solved by conjugate
// gradients with a diagonal preconditioner, on a coarse grid first, each finer grid starting from the coarser answer.
struct Sample {
    double x, y, h;
};

struct Fit {
    int nx = 0, ny = 0;
    double x0 = 0, y0 = 0, dx = 1, dy = 1;
    double w = 10, alpha = 0.75, tau = 0.025;
    // each sample's four corners and weights
    std::vector<int> corner;  // 4 per sample
    std::vector<double> bw;   // 4 per sample
    std::vector<double> h;

    size_t n() const { return size_t(nx) * size_t(ny); }
    void bind(const std::vector<Sample>& s)
    {
        corner.clear(), bw.clear(), h.clear();
        corner.reserve(s.size() * 4), bw.reserve(s.size() * 4), h.reserve(s.size());
        for (const Sample& p : s) {
            const double u = std::clamp((p.x - x0) / dx, 0.0, double(nx - 1)), v = std::clamp((p.y - y0) / dy, 0.0, double(ny - 1));
            const int i = std::min(int(u), nx - 2), j = std::min(int(v), ny - 2);
            const double fu = u - i, fv = v - j;
            const int a = j * nx + i;
            corner.insert(corner.end(), {a, a + 1, a + nx, a + nx + 1});
            bw.insert(bw.end(), {(1 - fu) * (1 - fv), fu * (1 - fv), (1 - fu) * fv, fu * fv});
            h.push_back(p.h);
        }
    }
    // out = A z
    void apply(const std::vector<double>& z, std::vector<double>& out) const
    {
        std::fill(out.begin(), out.end(), 0.0);
        for (size_t s = 0; s < h.size(); ++s) {
            const int* c = &corner[4 * s];
            const double* b = &bw[4 * s];
            const double v = w * (b[0] * z[c[0]] + b[1] * z[c[1]] + b[2] * z[c[2]] + b[3] * z[c[3]]);
            for (int k = 0; k < 4; ++k) out[c[k]] += b[k] * v;
        }
        const double a = alpha, t = tau;
        for (int j = 0; j < ny; ++j) {
            const size_t r = size_t(j) * nx;
            for (int i = 1; i + 1 < nx; ++i) {
                const double d = a * (z[r + i - 1] - 2 * z[r + i] + z[r + i + 1]);
                out[r + i - 1] += d, out[r + i] -= 2 * d, out[r + i + 1] += d;
            }
            for (int i = 0; i + 1 < nx; ++i) {
                const double d = t * (z[r + i + 1] - z[r + i]);
                out[r + i] -= d, out[r + i + 1] += d;
            }
        }
        for (int j = 1; j + 1 < ny; ++j) {
            const size_t r = size_t(j) * nx;
            for (int i = 0; i < nx; ++i) {
                const double d = a * (z[r - nx + i] - 2 * z[r + i] + z[r + nx + i]);
                out[r - nx + i] += d, out[r + i] -= 2 * d, out[r + nx + i] += d;
            }
        }
        for (int j = 0; j + 1 < ny; ++j) {
            const size_t r = size_t(j) * nx;
            for (int i = 0; i < nx; ++i) {
                const double d = t * (z[r + nx + i] - z[r + i]);
                out[r + i] -= d, out[r + nx + i] += d;
            }
            for (int i = 0; i + 1 < nx; ++i) {
                const double d = 2 * a * (z[r + i] - z[r + i + 1] - z[r + nx + i] + z[r + nx + i + 1]);
                out[r + i] += d, out[r + i + 1] -= d, out[r + nx + i] -= d, out[r + nx + i + 1] += d;
            }
        }
    }
    std::vector<double> diagonal() const
    {
        std::vector<double> dg(n(), 0.0);
        for (size_t s = 0; s < h.size(); ++s)
            for (int k = 0; k < 4; ++k) dg[corner[4 * s + k]] += w * bw[4 * s + k] * bw[4 * s + k];
        for (int j = 0; j < ny; ++j)
            for (int i = 0; i < nx; ++i) {
                double d = 0;
                const int ex = (i > 0 && i + 1 < nx) ? 4 : 0;  // centre of an x second difference
                d += alpha * (ex + (i > 0 ? 1 : 0) * (i - 1 > 0 ? 1 : 0) + (i + 1 < nx ? 1 : 0) * (i + 2 < nx ? 1 : 0));
                const int ey = (j > 0 && j + 1 < ny) ? 4 : 0;
                d += alpha * (ey + (j > 0 ? 1 : 0) * (j - 1 > 0 ? 1 : 0) + (j + 1 < ny ? 1 : 0) * (j + 2 < ny ? 1 : 0));
                const int cells = (i > 0 && j > 0) + (i + 1 < nx && j > 0) + (i > 0 && j + 1 < ny) + (i + 1 < nx && j + 1 < ny);
                d += 2 * alpha * cells;
                d += tau * ((i > 0) + (i + 1 < nx) + (j > 0) + (j + 1 < ny));
                dg[size_t(j) * nx + i] += d;
            }
        for (double& d : dg)
            if (d <= 0) d = 1;
        return dg;
    }
    // Preconditioned conjugate gradients from z; at most `iters` steps or until the residual falls by `tol`.
    void solve(std::vector<double>& z, int iters, double tol, const std::atomic<bool>* cancel) const
    {
        const size_t N = n();
        std::vector<double> b(N, 0.0), r(N), p(N), q(N), zr(N);
        for (size_t s = 0; s < h.size(); ++s)
            for (int k = 0; k < 4; ++k) b[corner[4 * s + k]] += w * bw[4 * s + k] * h[s];
        const std::vector<double> dg = diagonal();
        apply(z, q);
        double bn = 0;
        for (size_t i = 0; i < N; ++i) r[i] = b[i] - q[i], bn += b[i] * b[i];
        bn = std::sqrt(bn);
        if (bn == 0) bn = 1;
        double rz = 0;
        for (size_t i = 0; i < N; ++i) zr[i] = r[i] / dg[i], p[i] = zr[i], rz += r[i] * zr[i];
        for (int it = 0; it < iters; ++it) {
            if ((it & 15) == 0 && stopped(cancel)) return;
            apply(p, q);
            double pq = 0;
            for (size_t i = 0; i < N; ++i) pq += p[i] * q[i];
            if (pq <= 0) break;
            const double al = rz / pq;
            double rn = 0;
            for (size_t i = 0; i < N; ++i) z[i] += al * p[i], r[i] -= al * q[i], rn += r[i] * r[i];
            if (std::sqrt(rn) < tol * bn) break;
            double rz2 = 0;
            for (size_t i = 0; i < N; ++i) zr[i] = r[i] / dg[i], rz2 += r[i] * zr[i];
            const double be = rz2 / rz;
            rz = rz2;
            for (size_t i = 0; i < N; ++i) p[i] = zr[i] + be * p[i];
        }
    }
};

// The terrain over [x0, x0 + width] x [y0, y0 + length] through the samples.
std::optional<Terrain> fitSamples(const std::vector<Sample>& samples, double x0, double y0, double width, double length,
                                  const FitSettings& s, std::string* why)
{
    if (samples.empty()) {
        if (why) *why = "There are no heights to build the terrain from.";
        return std::nullopt;
    }
    const auto grid = terrainGrid(width, length, s.cell, why);
    if (!grid) return std::nullopt;
    Terrain t = flatTerrain(x0, y0, *grid, 0);
    const double tension = std::clamp(s.tension, 0.0, 1.0);
    // Levels, each about half the points of the one before, down to some 48 a side.
    struct Level {
        int nx, ny;
    };
    std::vector<Level> levels{{t.nx, t.ny}};
    while (std::max(levels.back().nx, levels.back().ny) > 48) {
        const Level& l = levels.back();
        levels.push_back({std::max(2, (l.nx - 1 + 1) / 2 + 1), std::max(2, (l.ny - 1 + 1) / 2 + 1)});
    }
    double mean = 0;
    for (const Sample& p : samples) mean += p.h;
    mean /= double(samples.size());
    std::vector<double> z;
    Fit prev;
    for (int k = int(levels.size()) - 1; k >= 0; --k) {
        Fit f;
        f.nx = levels[size_t(k)].nx, f.ny = levels[size_t(k)].ny;
        f.x0 = x0, f.y0 = y0, f.dx = width / (f.nx - 1), f.dy = length / (f.ny - 1);
        f.alpha = 1 - tension, f.tau = 0.02 * tension;
        f.bind(samples);
        std::vector<double> z2(f.n(), mean);
        if (!z.empty()) {
            // bilinear from the coarser level
            for (int j = 0; j < f.ny; ++j)
                for (int i = 0; i < f.nx; ++i) {
                    const double u = std::clamp(i * f.dx / prev.dx, 0.0, double(prev.nx - 1));
                    const double v = std::clamp(j * f.dy / prev.dy, 0.0, double(prev.ny - 1));
                    const int a = std::min(int(u), prev.nx - 2), b = std::min(int(v), prev.ny - 2);
                    const double fu = u - a, fv = v - b;
                    const auto Z = [&](int ii, int jj) { return z[size_t(jj) * prev.nx + ii]; };
                    z2[size_t(j) * f.nx + i] = (Z(a, b) * (1 - fu) + Z(a + 1, b) * fu) * (1 - fv) + (Z(a, b + 1) * (1 - fu) + Z(a + 1, b + 1) * fu) * fv;
                }
        }
        const bool coarsest = k == int(levels.size()) - 1;
        f.solve(z2, coarsest ? 3000 : (k == 0 ? 80 : 120), coarsest ? 1e-9 : 1e-6, s.cancel);
        if (stopped(s.cancel)) {
            if (why) *why = "Stopped.";
            return std::nullopt;
        }
        z = std::move(z2);
        prev = std::move(f);
    }
    t.z = std::move(z);
    return t;
}

ON_BoundingBox boxOf(const std::vector<Sample>& s)
{
    ON_BoundingBox b;
    for (const Sample& p : s) b.Set(ON_3dPoint(p.x, p.y, 0), true);
    return b;
}

std::optional<Terrain> fitOver(const std::vector<Sample>& s, const FitSettings& set, std::string* why)
{
    if (s.size() < 3) {
        if (why) *why = "At least 3 heights are needed.";
        return std::nullopt;
    }
    const ON_BoundingBox b = boxOf(s);
    const double m = std::max(0.0, set.margin);
    const double w = b.m_max.x - b.m_min.x + 2 * m, l = b.m_max.y - b.m_min.y + 2 * m;
    if (w <= 0 || l <= 0) {
        if (why) *why = "The heights lie along a line seen from above; they need to spread over an area (or give a Margin).";
        return std::nullopt;
    }
    return fitSamples(s, b.m_min.x - m, b.m_min.y - m, w, l, set, why);
}

// ---------------------------------------------------------------- noise
std::uint64_t mix(std::uint64_t x)
{
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

double lattice(long long ix, long long iy, unsigned octave, unsigned seed)
{
    const std::uint64_t k = mix(std::uint64_t(ix) * 0x8da6b343ULL ^ mix(std::uint64_t(iy) * 0xd8163841ULL ^ (std::uint64_t(seed) << 20) ^ octave));
    return double(k >> 11) * (2.0 / 9007199254740992.0) - 1.0;  // -1 .. 1
}

double fade(double t) { return t * t * t * (t * (t * 6 - 15) + 10); }

double valueNoise(double x, double y, unsigned octave, unsigned seed)
{
    const double fx = std::floor(x), fy = std::floor(y);
    const long long ix = (long long)fx, iy = (long long)fy;
    const double u = fade(x - fx), v = fade(y - fy);
    const double a = lattice(ix, iy, octave, seed), b = lattice(ix + 1, iy, octave, seed);
    const double c = lattice(ix, iy + 1, octave, seed), d = lattice(ix + 1, iy + 1, octave, seed);
    return (a * (1 - u) + b * u) * (1 - v) + (c * (1 - u) + d * u) * v;
}

double pointSegment(double px, double py, const ON_3dPoint& a, const ON_3dPoint& b)
{
    const double ex = b.x - a.x, ey = b.y - a.y;
    const double l2 = ex * ex + ey * ey;
    double t = l2 > 0 ? ((px - a.x) * ex + (py - a.y) * ey) / l2 : 0;
    t = std::clamp(t, 0.0, 1.0);
    const double qx = a.x + t * ex - px, qy = a.y + t * ey - py;
    return std::sqrt(qx * qx + qy * qy);
}

double pointPolygon(double px, double py, const std::vector<ON_2dPoint>& poly)
{
    double best = std::numeric_limits<double>::max();
    for (size_t k = 0; k < poly.size(); ++k) {
        const ON_2dPoint& a = poly[k];
        const ON_2dPoint& b = poly[(k + 1) % poly.size()];
        best = std::min(best, pointSegment(px, py, ON_3dPoint(a.x, a.y, 0), ON_3dPoint(b.x, b.y, 0)));
    }
    return best;
}

// Grid weights for volumes (trapezoids: half along the edges, a quarter at the corners).
double cellWeight(const Terrain& t, int i, int j)
{
    double w = t.dx * t.dy;
    if (i == 0 || i == t.nx - 1) w *= 0.5;
    if (j == 0 || j == t.ny - 1) w *= 0.5;
    return w;
}

}  // namespace

// ---------------------------------------------------------------- building

std::optional<Terrain> fromPoints(const std::vector<ON_3dPoint>& pts, const FitSettings& s, std::string* why)
{
    std::vector<Sample> smp;
    smp.reserve(pts.size());
    for (const ON_3dPoint& p : pts)
        if (p.IsValid()) smp.push_back({p.x, p.y, p.z});
    return fitOver(smp, s, why);
}

std::optional<Terrain> fromContours(const std::vector<const ON_Curve*>& curves, const FitSettings& s, std::string* why)
{
    std::vector<Sample> smp;
    const double spacing = std::max(1e-6, s.cell / 3);
    for (const ON_Curve* c : curves) {
        if (!c) continue;
        const ON_Polyline pl = curvePolyline(*c, spacing);
        for (int k = 0; k < pl.Count(); ++k) smp.push_back({pl[k].x, pl[k].y, pl[k].z});
    }
    if (smp.empty()) {
        if (why) *why = "Curves is empty: give contour curves, each at its height.";
        return std::nullopt;
    }
    return fitOver(smp, s, why);
}

std::optional<Terrain> fromMesh(const ON_Mesh& mesh, const FitSettings& s, std::string* why)
{
    if (mesh.VertexCount() < 3 || mesh.FaceCount() < 1) {
        if (why) *why = "The mesh has no faces.";
        return std::nullopt;
    }
    const ON_BoundingBox b = mesh.BoundingBox();
    const double m = std::max(0.0, s.margin);
    const auto grid = terrainGrid(b.m_max.x - b.m_min.x + 2 * m, b.m_max.y - b.m_min.y + 2 * m, s.cell, why);
    if (!grid) return std::nullopt;
    Terrain t = flatTerrain(b.m_min.x - m, b.m_min.y - m, *grid, -std::numeric_limits<double>::infinity());
    const auto rasterise = [&](const ON_3dPoint& A, const ON_3dPoint& B, const ON_3dPoint& C) {
        const double det = (B.x - A.x) * (C.y - A.y) - (C.x - A.x) * (B.y - A.y);
        if (std::fabs(det) < 1e-14) return;
        const int i0 = std::max(0, int(std::ceil((std::min({A.x, B.x, C.x}) - t.x0) / t.dx - 1e-9)));
        const int i1 = std::min(t.nx - 1, int(std::floor((std::max({A.x, B.x, C.x}) - t.x0) / t.dx + 1e-9)));
        const int j0 = std::max(0, int(std::ceil((std::min({A.y, B.y, C.y}) - t.y0) / t.dy - 1e-9)));
        const int j1 = std::min(t.ny - 1, int(std::floor((std::max({A.y, B.y, C.y}) - t.y0) / t.dy + 1e-9)));
        for (int j = j0; j <= j1; ++j)
            for (int i = i0; i <= i1; ++i) {
                const double x = t.x0 + i * t.dx, y = t.y0 + j * t.dy;
                const double l1 = ((B.x - x) * (C.y - y) - (C.x - x) * (B.y - y)) / det;
                const double l2 = ((C.x - x) * (A.y - y) - (A.x - x) * (C.y - y)) / det;
                const double l3 = 1 - l1 - l2;
                if (l1 < -1e-9 || l2 < -1e-9 || l3 < -1e-9) continue;
                double& z = t.at(i, j);
                z = std::max(z, l1 * A.z + l2 * B.z + l3 * C.z);
            }
    };
    for (int f = 0; f < mesh.FaceCount(); ++f) {
        const ON_MeshFace& F = mesh.m_F[f];
        const ON_3dPoint P0 = mesh.Vertex(F.vi[0]), P1 = mesh.Vertex(F.vi[1]), P2 = mesh.Vertex(F.vi[2]), P3 = mesh.Vertex(F.vi[3]);
        rasterise(P0, P1, P2);
        if (F.IsQuad()) rasterise(P0, P2, P3);
    }
    std::vector<Sample> known;
    size_t unknown = 0;
    for (int j = 0; j < t.ny; ++j)
        for (int i = 0; i < t.nx; ++i) {
            const double z = t.at(i, j);
            if (std::isfinite(z)) known.push_back({t.x0 + i * t.dx, t.y0 + j * t.dy, z});
            else ++unknown;
        }
    if (known.size() < 3) {
        if (why) *why = "The mesh covers too little of the ground seen from above (make Cell smaller).";
        return std::nullopt;
    }
    if (unknown == 0) return t;
    FitSettings s2 = s;
    auto f = fitSamples(known, t.x0, t.y0, t.width(), t.length(), s2, why);
    if (!f) return std::nullopt;
    // keep the mesh's own heights where it has them
    for (size_t k = 0; k < t.z.size() && k < f->z.size(); ++k)
        if (std::isfinite(t.z[k])) f->z[k] = t.z[k];
    return f;
}

std::optional<Terrain> plane(double x0, double y0, double width, double length, double cell, double height, double grade,
                             double direction, std::string* why)
{
    const auto grid = terrainGrid(width, length, cell, why);
    if (!grid) return std::nullopt;
    Terrain t = flatTerrain(x0, y0, *grid, height);
    const double a = direction * ON_PI / 180;
    const double ux = std::sin(a), uy = std::cos(a);
    const double cx = x0 + width / 2, cy = y0 + length / 2;
    for (int j = 0; j < t.ny; ++j)
        for (int i = 0; i < t.nx; ++i) t.at(i, j) = height + grade * ((t.x0 + i * t.dx - cx) * ux + (t.y0 + j * t.dy - cy) * uy);
    return t;
}

// ---------------------------------------------------------------- shaping

void addNoise(Terrain& t, double amplitude, double wavelength, int octaves, unsigned seed)
{
    if (!t.valid() || amplitude == 0 || !(wavelength > 0)) return;
    octaves = std::clamp(octaves, 1, 10);
    double norm = 0;
    for (int o = 0; o < octaves; ++o) norm += std::pow(0.5, o);
    for (int j = 0; j < t.ny; ++j)
        for (int i = 0; i < t.nx; ++i) {
            const double x = t.x0 + i * t.dx, y = t.y0 + j * t.dy;
            double v = 0, amp = 1, f = 1 / wavelength;
            for (int o = 0; o < octaves; ++o) {
                v += amp * valueNoise(x * f, y * f, unsigned(o), seed);
                amp *= 0.5, f *= 2;
            }
            t.at(i, j) += amplitude * v / norm;
        }
}

void smooth(Terrain& t, int passes, double strength)
{
    if (!t.valid() || passes <= 0) return;
    strength = std::clamp(strength, 0.0, 1.0);
    const std::vector<double> old = t.z;
    std::vector<double> tmp(t.z.size());
    for (int p = 0; p < passes; ++p) {
        for (int j = 0; j < t.ny; ++j)
            for (int i = 0; i < t.nx; ++i) {
                const int a = std::max(0, i - 1), b = std::min(t.nx - 1, i + 1);
                tmp[t.index(i, j)] = 0.25 * t.at(a, j) + 0.5 * t.at(i, j) + 0.25 * t.at(b, j);
            }
        for (int j = 0; j < t.ny; ++j) {
            const int a = std::max(0, j - 1), b = std::min(t.ny - 1, j + 1);
            for (int i = 0; i < t.nx; ++i) t.at(i, j) = 0.25 * tmp[t.index(i, a)] + 0.5 * tmp[t.index(i, j)] + 0.25 * tmp[t.index(i, b)];
        }
    }
    if (strength < 1)
        for (size_t k = 0; k < t.z.size(); ++k) t.z[k] = old[k] + strength * (t.z[k] - old[k]);
}

void terrace(Terrain& t, double step, double sharpness, double base)
{
    if (!t.valid() || !(step > 0)) return;
    sharpness = std::clamp(sharpness, 0.0, 1.0);
    // risers take the top fifth of each step's heights, eased; sharpness blends from the old ground
    const double riser = 0.2;
    for (double& z : t.z) {
        const double q = (z - base) / step;
        const double k = std::floor(q), f = q - k;
        const double g = smoothstep(1 - riser, 1, f);
        const double terr = base + step * (k + g);
        z = z + sharpness * (terr - z);
    }
}

// ---------------------------------------------------------------- grading

void volumes(const Terrain& before, const Terrain& after, double& cut, double& fill)
{
    cut = fill = 0;
    if (before.z.size() != after.z.size()) return;
    for (int j = 0; j < after.ny; ++j)
        for (int i = 0; i < after.nx; ++i) {
            const double d = after.at(i, j) - before.at(i, j);
            const double w = cellWeight(after, i, j);
            if (d > 0) fill += d * w;
            else cut -= d * w;
        }
}

namespace {
thread_local double g_togetherShift = 0;

// Card 46E: every pad at its own level plus one shift, the shift found where the total cut equals the total fill.
std::vector<PadResult> gradeTogether(Terrain& t, const std::vector<Pad>& pads, const GradeSettings& s, std::vector<double>* dz)
{
    std::vector<PadResult> out(pads.size());
    const std::vector<double> start = t.z;
    const double cr = std::max(0.0, s.cutRatio), fr = std::max(0.0, s.fillRatio);
    const double lo = t.lowest(), hi = t.highest();
    // Each pad's level relative to the others.
    std::vector<double> ref(pads.size(), 0);
    double rlo = 1e300, rhi = -1e300;
    for (size_t i = 0; i < pads.size(); ++i) {
        if (pads[i].outline.size() < 3) continue;
        ref[i] = pads[i].balance ? heightsUnder(t, pads[i].outline).mean : pads[i].level;
        rlo = std::min(rlo, ref[i]), rhi = std::max(rhi, ref[i]);
    }
    if (rlo > rhi) return out;
    // The points each pad can reach (for any shift between the ground's lowest and highest).
    struct P {
        size_t k;
        double d;
        bool in;
    };
    std::vector<std::vector<P>> pts(pads.size());
    std::vector<double> w(t.z.size(), 0);
    std::vector<size_t> touched;
    const double span = (hi - lo) + (rhi - rlo) + std::max(std::fabs(rhi - lo), std::fabs(hi - rlo));
    const double reach = span * std::max(cr, fr) + 2 * std::max(t.dx, t.dy);
    for (size_t pi = 0; pi < pads.size(); ++pi) {
        const Pad& pad = pads[pi];
        if (pad.outline.size() < 3) continue;
        ON_BoundingBox b;
        for (const ON_2dPoint& p : pad.outline) b.Set(ON_3dPoint(p.x, p.y, 0), true);
        const int i0 = std::max(0, int(std::floor((b.m_min.x - reach - t.x0) / t.dx)));
        const int i1 = std::min(t.nx - 1, int(std::ceil((b.m_max.x + reach - t.x0) / t.dx)));
        const int j0 = std::max(0, int(std::floor((b.m_min.y - reach - t.y0) / t.dy)));
        const int j1 = std::min(t.ny - 1, int(std::ceil((b.m_max.y + reach - t.y0) / t.dy)));
        for (int j = j0; j <= j1; ++j)
            for (int i = i0; i <= i1; ++i) {
                const double x = t.x0 + i * t.dx, y = t.y0 + j * t.dy;
                const bool in = insidePolygon(pad.outline, x, y);
                const double d = in ? 0 : pointPolygon(x, y, pad.outline);
                if (d > reach) continue;
                const size_t k = t.index(i, j);
                pts[pi].push_back({k, d, in});
                if (w[k] == 0) w[k] = cellWeight(t, i, j), touched.push_back(k);
            }
    }
    auto shaped = [&](double z0, const P& p, double L) {
        if (p.in) return L;
        const double low = fr > 0 ? L - p.d / fr : -std::numeric_limits<double>::max();
        const double high = cr > 0 ? L + p.d / cr : std::numeric_limits<double>::max();
        return std::clamp(z0, low, high);
    };
    // Grades every pad (one after another, as grade() does) at shift D; the total fill less cut.
    auto run = [&](double D, bool keep) {
        for (size_t k : touched) t.z[k] = start[k];
        for (size_t pi = 0; pi < pads.size(); ++pi) {
            if (pads[pi].outline.size() < 3) continue;
            double c = 0, f = 0;
            for (const P& p : pts[pi]) {
                const double z0 = t.z[p.k], z1 = shaped(z0, p, ref[pi] + D);
                if (keep) (z1 > z0 ? f : c) += std::fabs(z1 - z0) * w[p.k];
                t.z[p.k] = z1;
            }
            if (keep) out[pi].level = ref[pi] + D, out[pi].cut = c, out[pi].fill = f;
        }
        double net = 0;
        for (size_t k : touched) net += (t.z[k] - start[k]) * w[k];
        return net;
    };
    double a = lo - rhi, b = hi - rlo;
    for (int it = 0; it < 60; ++it) {
        const double mid = 0.5 * (a + b);
        if (run(mid, false) > 0) b = mid;
        else a = mid;
    }
    const double D = 0.5 * (a + b);
    run(D, true);
    g_togetherShift = D;
    if (dz) {
        dz->resize(t.z.size());
        for (size_t k = 0; k < t.z.size(); ++k) (*dz)[k] = t.z[k] - start[k];
    }
    return out;
}
}  // namespace

double lastTogetherShift() { return g_togetherShift; }

std::vector<PadResult> grade(Terrain& t, const std::vector<Pad>& pads, const GradeSettings& s, std::vector<double>* dz)
{
    std::vector<PadResult> out;
    g_togetherShift = 0;
    if (!t.valid()) return out;
    if (s.together && !pads.empty()) return gradeTogether(t, pads, s, dz);
    const std::vector<double> start = t.z;
    const double cr = std::max(0.0, s.cutRatio), fr = std::max(0.0, s.fillRatio);
    const double lo = t.lowest(), hi = t.highest();
    for (const Pad& pad : pads) {
        PadResult res;
        if (pad.outline.size() < 3) {
            out.push_back(res);
            continue;
        }
        ON_BoundingBox b;
        for (const ON_2dPoint& p : pad.outline) b.Set(ON_3dPoint(p.x, p.y, 0), true);
        const double level0 = pad.level;
        const double span = std::max({hi - lo, std::fabs(level0 - lo), std::fabs(level0 - hi)});
        const double reach = span * std::max(cr, fr) + 2 * std::max(t.dx, t.dy);
        const int i0 = std::max(0, int(std::floor((b.m_min.x - reach - t.x0) / t.dx)));
        const int i1 = std::min(t.nx - 1, int(std::ceil((b.m_max.x + reach - t.x0) / t.dx)));
        const int j0 = std::max(0, int(std::floor((b.m_min.y - reach - t.y0) / t.dy)));
        const int j1 = std::min(t.ny - 1, int(std::ceil((b.m_max.y + reach - t.y0) / t.dy)));
        struct P {
            size_t k;
            double z0, d, w;
            bool in;
        };
        std::vector<P> pts;
        double inLo = std::numeric_limits<double>::max(), inHi = -inLo;
        for (int j = j0; j <= j1; ++j)
            for (int i = i0; i <= i1; ++i) {
                const double x = t.x0 + i * t.dx, y = t.y0 + j * t.dy;
                const bool in = insidePolygon(pad.outline, x, y);
                const double d = in ? 0 : pointPolygon(x, y, pad.outline);
                if (d > reach) continue;
                const size_t k = t.index(i, j);
                pts.push_back({k, t.z[k], d, cellWeight(t, i, j), in});
                if (in) inLo = std::min(inLo, t.z[k]), inHi = std::max(inHi, t.z[k]);
            }
        const auto shaped = [&](const P& p, double L) {
            if (p.in) return L;
            const double low = fr > 0 ? L - p.d / fr : -std::numeric_limits<double>::max();
            const double high = cr > 0 ? L + p.d / cr : std::numeric_limits<double>::max();
            return std::clamp(p.z0, low, high);
        };
        const auto net = [&](double L, double& c, double& f) {
            c = f = 0;
            for (const P& p : pts) {
                const double d = shaped(p, L) - p.z0;
                if (d > 0) f += d * p.w;
                else c -= d * p.w;
            }
        };
        double L = level0;
        if (pad.balance) {
            if (inLo > inHi) {  // a pad smaller than a cell: the ground at its middle
                const ON_3dPoint m = b.Center();
                inLo = inHi = t.heightAt(m.x, m.y);
            }
            double a = inLo, bb = inHi;
            for (int it = 0; it < 60; ++it) {
                const double mid = 0.5 * (a + bb);
                double c, f;
                net(mid, c, f);
                if (f > c) bb = mid;
                else a = mid;
            }
            L = 0.5 * (a + bb);
        }
        for (const P& p : pts) t.z[p.k] = shaped(p, L);
        res.level = L;
        net(L, res.cut, res.fill);
        out.push_back(res);
    }
    if (dz) {
        dz->resize(t.z.size());
        for (size_t k = 0; k < t.z.size(); ++k) (*dz)[k] = t.z[k] - start[k];
    }
    return out;
}

// ---------------------------------------------------------------- erosion

void erode(Terrain& t, const ErodeSettings& s)
{
    if (!t.valid() || s.droplets <= 0) return;
    const double lo = t.lowest(), hi = t.highest();
    const int nx = t.nx, ny = t.ny;
    // erosion brush: points within `radius` cells, weighted by closeness
    const double R = std::max(1.0, s.radius);
    const int ri = int(std::ceil(R));
    struct BW {
        int di, dj;
        double w;
    };
    std::vector<BW> brush;
    double bsum = 0;
    for (int dj = -ri; dj <= ri; ++dj)
        for (int di = -ri; di <= ri; ++di) {
            const double d = std::sqrt(double(di * di + dj * dj));
            if (d >= R) continue;
            brush.push_back({di, dj, 1 - d / R});
            bsum += 1 - d / R;
        }
    for (BW& b : brush) b.w /= bsum;
    const double cell = std::min(t.dx, t.dy);
    const auto heightGrad = [&](double u, double v, double& h, double& gx, double& gy) {
        const int i = std::clamp(int(u), 0, nx - 2), j = std::clamp(int(v), 0, ny - 2);
        const double fu = u - i, fv = v - j;
        const double a = t.at(i, j), b = t.at(i + 1, j), c = t.at(i, j + 1), d = t.at(i + 1, j + 1);
        gx = ((b - a) * (1 - fv) + (d - c) * fv) / t.dx;
        gy = ((c - a) * (1 - fu) + (d - b) * fu) / t.dy;
        h = (a * (1 - fu) + b * fu) * (1 - fv) + (c * (1 - fu) + d * fu) * fv;
    };
    std::uint64_t state = mix(s.seed * 0x2545F4914F6CDD1DULL + 77);
    const auto rnd = [&]() {
        state = mix(state);
        return double(state >> 11) / 9007199254740992.0;
    };
    const double inertia = std::clamp(s.inertia, 0.0, 0.99);
    for (int d = 0; d < s.droplets; ++d) {
        if ((d & 1023) == 0 && stopped(s.cancel)) return;
        double u = rnd() * (nx - 1), v = rnd() * (ny - 1);
        double dirx = 0, diry = 0, speed = 1, water = 1, sediment = 0;
        bool gone = false;  // ran off the ground (its sediment with it)
        for (int step = 0; step < s.steps; ++step) {
            const int i = int(u), j = int(v);
            if (i < 0 || j < 0 || i >= nx - 1 || j >= ny - 1) {
                gone = true;
                break;
            }
            const double fu = u - i, fv = v - j;
            double h, gx, gy;
            heightGrad(u, v, h, gx, gy);
            dirx = dirx * inertia - gx * (1 - inertia);
            diry = diry * inertia - gy * (1 - inertia);
            const double len = std::sqrt(dirx * dirx + diry * diry);
            if (len < 1e-12) break;  // flat: the droplet stays
            dirx /= len, diry /= len;
            const double nu = u + dirx * (cell / t.dx), nv = v + diry * (cell / t.dy);
            if (nu < 0 || nv < 0 || nu >= nx - 1 || nv >= ny - 1) {
                gone = true;
                break;
            }
            double nh, ngx, ngy;
            heightGrad(nu, nv, nh, ngx, ngy);
            const double dh = nh - h;
            const double cap = std::max(-dh / cell, 0.01) * speed * water * s.capacity * cell * 0.1;
            if (sediment > cap || dh > 0) {
                const double drop = dh > 0 ? std::min(dh, sediment) : (sediment - cap) * s.deposition;
                sediment -= drop;
                t.at(i, j) += drop * (1 - fu) * (1 - fv);
                t.at(i + 1, j) += drop * fu * (1 - fv);
                t.at(i, j + 1) += drop * (1 - fu) * fv;
                t.at(i + 1, j + 1) += drop * fu * fv;
            } else {
                const double take = std::min((cap - sediment) * s.erosion, -dh);
                for (const BW& b : brush) {
                    const int ii = i + b.di, jj = j + b.dj;
                    if (ii < 0 || jj < 0 || ii >= nx || jj >= ny) continue;
                    double& z = t.at(ii, jj);
                    const double dz = std::min(z - lo, take * b.w);
                    z -= dz;
                    sediment += dz;
                }
            }
            speed = std::sqrt(std::max(0.0, speed * speed - dh / cell * 4));
            water *= 1 - s.evaporation;
            u = nu, v = nv;
        }
        if (!gone && sediment > 0) {  // the drop dries where it stopped: its sediment spread round there
            const int i = std::clamp(int(std::lround(u)), 0, nx - 1), j = std::clamp(int(std::lround(v)), 0, ny - 1);
            double wsum = 0;
            for (const BW& b : brush)
                if (i + b.di >= 0 && j + b.dj >= 0 && i + b.di < nx && j + b.dj < ny) wsum += b.w;
            for (const BW& b : brush)
                if (i + b.di >= 0 && j + b.dj >= 0 && i + b.di < nx && j + b.dj < ny) t.at(i + b.di, j + b.dj) += sediment * b.w / wsum;
        }
    }
    for (double& z : t.z) z = std::isfinite(z) ? std::clamp(z, lo, hi) : lo;
}

// ---------------------------------------------------------------- reading

void slopeAspect(const Terrain& t, std::vector<double>& slope, std::vector<double>& aspect)
{
    slope.assign(t.z.size(), 0.0);
    aspect.assign(t.z.size(), -1.0);
    if (!t.valid()) return;
    for (int j = 0; j < t.ny; ++j)
        for (int i = 0; i < t.nx; ++i) {
            const int a = std::max(0, i - 1), b = std::min(t.nx - 1, i + 1);
            const int c = std::max(0, j - 1), d = std::min(t.ny - 1, j + 1);
            const double gx = (t.at(b, j) - t.at(a, j)) / ((b - a) * t.dx);
            const double gy = (t.at(i, d) - t.at(i, c)) / ((d - c) * t.dy);
            const double g = std::sqrt(gx * gx + gy * gy);
            const size_t k = t.index(i, j);
            slope[k] = std::atan(g) * 180 / ON_PI;
            if (g > 1e-9) {
                double asp = std::atan2(-gx, -gy) * 180 / ON_PI;
                if (asp < 0) asp += 360;
                aspect[k] = asp;
            }
        }
}

std::vector<ON_Polyline> fieldLines(const Terrain& t, const std::vector<double>& field, double level, double z, bool onGround)
{
    std::vector<ON_Polyline> out;
    if (!t.valid() || field.size() != t.z.size()) return out;
    const int nx = t.nx, ny = t.ny;
    const auto F = [&](int i, int j) { return field[size_t(j) * nx + i]; };
    // edge keys: horizontal (i, j)-(i+1, j): 2 * (j * nx + i); vertical (i, j)-(i, j+1): 2 * (j * nx + i) + 1
    const auto hKey = [&](int i, int j) { return 2 * (long long)(j * (long long)nx + i); };
    const auto vKey = [&](int i, int j) { return 2 * (long long)(j * (long long)nx + i) + 1; };
    std::unordered_map<long long, ON_3dPoint> where;
    const auto pointOn = [&](long long key) {
        auto it = where.find(key);
        if (it != where.end()) return it->second;
        const long long base = key / 2;
        const int i = int(base % nx), j = int(base / nx);
        const int i2 = (key & 1) ? i : i + 1, j2 = (key & 1) ? j + 1 : j;
        const double a = F(i, j), b = F(i2, j2);
        const double s = (b != a) ? std::clamp((level - a) / (b - a), 0.0, 1.0) : 0.5;
        const ON_3dPoint p0 = t.point(i, j), p1 = t.point(i2, j2);
        ON_3dPoint p = p0 + s * (p1 - p0);
        if (!onGround) p.z = z;
        where.emplace(key, p);
        return p;
    };
    std::vector<std::pair<long long, long long>> segs;
    for (int j = 0; j + 1 < ny; ++j)
        for (int i = 0; i + 1 < nx; ++i) {
            const double a = F(i, j), b = F(i + 1, j), c = F(i + 1, j + 1), d = F(i, j + 1);
            const int code = (a >= level) | ((b >= level) << 1) | ((c >= level) << 2) | ((d >= level) << 3);
            if (code == 0 || code == 15) continue;
            const long long e0 = hKey(i, j), e1 = vKey(i + 1, j), e2 = hKey(i, j + 1), e3 = vKey(i, j);
            switch (code) {
            case 1: case 14: segs.push_back({e3, e0}); break;
            case 2: case 13: segs.push_back({e0, e1}); break;
            case 3: case 12: segs.push_back({e3, e1}); break;
            case 4: case 11: segs.push_back({e1, e2}); break;
            case 6: case 9: segs.push_back({e0, e2}); break;
            case 7: case 8: segs.push_back({e3, e2}); break;
            case 5: case 10: {
                const bool centre = 0.25 * (a + b + c + d) >= level;
                if ((code == 5) == centre) segs.push_back({e3, e2}), segs.push_back({e0, e1});
                else segs.push_back({e3, e0}), segs.push_back({e1, e2});
                break;
            }
            default: break;
            }
        }
    if (segs.empty()) return out;
    std::unordered_map<long long, std::vector<int>> at;
    at.reserve(segs.size() * 2);
    for (size_t s = 0; s < segs.size(); ++s) at[segs[s].first].push_back(int(s)), at[segs[s].second].push_back(int(s));
    std::vector<char> used(segs.size(), 0);
    const auto walk = [&](int s0, long long from) {
        std::vector<long long> keys{from};
        int s = s0;
        long long cur = from;
        while (s >= 0 && !used[size_t(s)]) {
            used[size_t(s)] = 1;
            const long long next = segs[size_t(s)].first == cur ? segs[size_t(s)].second : segs[size_t(s)].first;
            keys.push_back(next);
            cur = next;
            int ns = -1;
            for (int c : at[cur])
                if (!used[size_t(c)]) ns = c;
            s = ns;
        }
        ON_Polyline pl;
        for (long long k : keys) {
            const ON_3dPoint p = pointOn(k);
            if (pl.Count() == 0 || pl.Last()->DistanceTo(p) > 1e-9) pl.Append(p);
        }
        if (keys.size() > 2 && keys.front() == keys.back() && pl.Count() > 2 && pl[0].DistanceTo(*pl.Last()) > 1e-9) pl.Append(pl[0]);
        if (pl.Count() >= 2) out.push_back(pl);
    };
    // open lines first (from their ends), then loops
    for (auto& [key, list] : at)
        if (list.size() == 1 && !used[size_t(list[0])]) walk(list[0], key);
    for (size_t s = 0; s < segs.size(); ++s)
        if (!used[s]) walk(int(s), segs[s].first);
    // a stable order (the map's order is not): by first point
    std::sort(out.begin(), out.end(), [](const ON_Polyline& a, const ON_Polyline& b) {
        if (a[0].y != b[0].y) return a[0].y < b[0].y;
        if (a[0].x != b[0].x) return a[0].x < b[0].x;
        return a.Count() < b.Count();
    });
    return out;
}

std::vector<ON_Polyline> contoursAt(const Terrain& t, double level) { return fieldLines(t, t.z, level, level, false); }

std::vector<ON_Polyline> contours(const Terrain& t, double interval, double base, std::vector<double>& levels)
{
    std::vector<ON_Polyline> out;
    levels.clear();
    if (!t.valid() || !(interval > 0)) return out;
    const double lo = t.lowest(), hi = t.highest();
    const long long k0 = (long long)std::ceil((lo - base) / interval - 1e-9), k1 = (long long)std::floor((hi - base) / interval + 1e-9);
    if (k1 - k0 > 2000) return out;
    for (long long k = k0; k <= k1; ++k) {
        const double L = base + double(k) * interval;
        // A level at the very bottom or top: looked for a hair inside, and put at the level (else the last digit of the
        // heights along that border decided whether it was drawn).
        const double hair = 1e-9 * (hi - lo);
        const double at = hi - lo > 4 * hair ? std::clamp(L, lo + hair, hi - hair) : L;
        for (ON_Polyline& pl : fieldLines(t, t.z, at, L, false)) {
            out.push_back(std::move(pl));
            levels.push_back(L);
        }
    }
    return out;
}

// ---------------------------------------------------------------- masks and distances

ON_Polyline curvePolyline(const ON_Curve& c, double spacing)
{
    ON_Polyline pl;
    ON_SimpleArray<ON_3dPoint> pts;
    if (c.IsPolyline(&pts) >= 2) {
        for (int k = 0; k < pts.Count(); ++k) {
            if (spacing > 0 && k > 0) {
                const ON_3dPoint a = pts[k - 1], b = pts[k];
                const int n = int(std::ceil(a.DistanceTo(b) / spacing));
                for (int s = 1; s < n; ++s) pl.Append(a + (b - a) * (double(s) / n));
            }
            pl.Append(pts[k]);
        }
        return pl;
    }
    // a fine walk in parameter, then points evenly along its length
    const ON_Interval dom = c.Domain();
    const int fine = 2048;
    std::vector<ON_3dPoint> walk(static_cast<size_t>(fine) + 1);
    std::vector<double> run(static_cast<size_t>(fine) + 1, 0.0);
    for (int k = 0; k <= fine; ++k) {
        walk[size_t(k)] = c.PointAt(dom.ParameterAt(double(k) / fine));
        if (k > 0) run[size_t(k)] = run[size_t(k) - 1] + walk[size_t(k)].DistanceTo(walk[size_t(k) - 1]);
    }
    const double len = run.back();
    int n = spacing > 0 ? int(std::ceil(len / spacing)) : 64;
    n = std::clamp(n, 8, 200000);
    size_t seg = 0;
    for (int k = 0; k <= n; ++k) {
        const double want = len * k / n;
        while (seg + 1 < run.size() - 1 && run[seg + 1] < want) ++seg;
        const double l0 = run[seg], l1 = run[seg + 1];
        const double f = l1 > l0 ? std::clamp((want - l0) / (l1 - l0), 0.0, 1.0) : 0;
        const double tp = dom.ParameterAt((seg + f) / fine);
        pl.Append(len > 0 ? c.PointAt(tp) : walk[size_t(std::min(k, fine))]);
    }
    if (c.IsClosed() && pl.Count() > 1) pl[pl.Count() - 1] = pl[0];
    return pl;
}

bool insidePolygon(const std::vector<ON_2dPoint>& poly, double x, double y)
{
    bool in = false;
    const size_t n = poly.size();
    for (size_t a = 0, b = n - 1; a < n; b = a++) {
        const ON_2dPoint& p = poly[a];
        const ON_2dPoint& q = poly[b];
        if ((p.y > y) != (q.y > y) && x < (q.x - p.x) * (y - p.y) / (q.y - p.y) + p.x) in = !in;
    }
    return in;
}

std::vector<double> distanceTo(const Terrain& t, const std::vector<ON_Polyline>& lines, double reach)
{
    std::vector<double> d(t.z.size(), reach);
    if (!t.valid()) return d;
    for (const ON_Polyline& pl : lines) {
        if (pl.Count() < 2) continue;
        for (int s = 0; s + 1 < pl.Count(); ++s) {
            const ON_3dPoint a = pl[s], b = pl[s + 1];
            const int i0 = std::max(0, int(std::floor((std::min(a.x, b.x) - reach - t.x0) / t.dx)));
            const int i1 = std::min(t.nx - 1, int(std::ceil((std::max(a.x, b.x) + reach - t.x0) / t.dx)));
            const int j0 = std::max(0, int(std::floor((std::min(a.y, b.y) - reach - t.y0) / t.dy)));
            const int j1 = std::min(t.ny - 1, int(std::ceil((std::max(a.y, b.y) + reach - t.y0) / t.dy)));
            for (int j = j0; j <= j1; ++j)
                for (int i = i0; i <= i1; ++i) {
                    double& v = d[t.index(i, j)];
                    v = std::min(v, pointSegment(t.x0 + i * t.dx, t.y0 + j * t.dy, a, b));
                }
        }
        if (pl.IsClosed(0)) {
            std::vector<ON_2dPoint> poly;
            for (int k = 0; k + 1 < pl.Count(); ++k) poly.emplace_back(pl[k].x, pl[k].y);
            ON_BoundingBox b = pl.BoundingBox();
            const int i0 = std::max(0, int(std::floor((b.m_min.x - t.x0) / t.dx))), i1 = std::min(t.nx - 1, int(std::ceil((b.m_max.x - t.x0) / t.dx)));
            const int j0 = std::max(0, int(std::floor((b.m_min.y - t.y0) / t.dy))), j1 = std::min(t.ny - 1, int(std::ceil((b.m_max.y - t.y0) / t.dy)));
            for (int j = j0; j <= j1; ++j)
                for (int i = i0; i <= i1; ++i)
                    if (insidePolygon(poly, t.x0 + i * t.dx, t.y0 + j * t.dy)) d[t.index(i, j)] = 0;
        }
    }
    return d;
}

std::vector<double> mask(const Terrain& t, const MaskSettings& s, const std::vector<ON_Polyline>& avoid)
{
    std::vector<double> m(t.z.size(), 1.0);
    if (!t.valid()) return m;
    std::vector<double> slope, aspect;
    slopeAspect(t, slope, aspect);
    const double soft = 2;  // degrees
    const double fo = std::max(0.0, s.falloff);
    std::vector<double> dist;
    if (!avoid.empty()) dist = distanceTo(t, avoid, s.distance + fo + 1);
    for (size_t k = 0; k < m.size(); ++k) {
        double v = 1;
        if (s.slopeMin > 0) v *= smoothstep(s.slopeMin - soft, s.slopeMin, slope[k]);
        if (s.slopeMax < 90) v *= 1 - smoothstep(s.slopeMax, s.slopeMax + soft, slope[k]);
        if (s.heightMin > -1e299) v *= fo > 0 ? smoothstep(s.heightMin - fo, s.heightMin, t.z[k]) : (t.z[k] >= s.heightMin ? 1 : 0);
        if (s.heightMax < 1e299) v *= fo > 0 ? 1 - smoothstep(s.heightMax, s.heightMax + fo, t.z[k]) : (t.z[k] <= s.heightMax ? 1 : 0);
        if (!dist.empty()) {
            if (fo > 0) v *= smoothstep(s.distance, s.distance + fo, dist[k]);
            else v *= dist[k] > s.distance ? 1 : 0;
        }
        m[k] = v;
    }
    return m;
}

// ---------------------------------------------------------------- draping

Under heightsUnder(const Terrain& t, const std::vector<ON_2dPoint>& outline)
{
    Under u;
    if (!t.valid() || outline.empty()) return u;
    u.low = std::numeric_limits<double>::max(), u.high = -u.low;
    double sum = 0;
    const auto add = [&](double z) {
        u.low = std::min(u.low, z), u.high = std::max(u.high, z), sum += z, ++u.count;
    };
    ON_BoundingBox b;
    for (const ON_2dPoint& p : outline) b.Set(ON_3dPoint(p.x, p.y, 0), true);
    if (outline.size() >= 3) {
        const int i0 = std::max(0, int(std::ceil((b.m_min.x - t.x0) / t.dx))), i1 = std::min(t.nx - 1, int(std::floor((b.m_max.x - t.x0) / t.dx)));
        const int j0 = std::max(0, int(std::ceil((b.m_min.y - t.y0) / t.dy))), j1 = std::min(t.ny - 1, int(std::floor((b.m_max.y - t.y0) / t.dy)));
        for (int j = j0; j <= j1; ++j)
            for (int i = i0; i <= i1; ++i)
                if (insidePolygon(outline, t.x0 + i * t.dx, t.y0 + j * t.dy)) add(t.at(i, j));
    }
    const double step = 0.5 * std::min(t.dx, t.dy);
    const size_t n = outline.size();
    for (size_t k = 0; k < n; ++k) {
        const ON_2dPoint a = outline[k], c = outline[(k + 1) % n];
        const int m = std::max(1, int(std::ceil(a.DistanceTo(c) / step)));
        for (int s = 0; s < m; ++s) {
            const ON_2dPoint p = a + (c - a) * (double(s) / m);
            add(t.heightAt(p.x, p.y));
        }
    }
    u.mean = u.count ? sum / u.count : 0;
    if (!u.count) u.low = u.high = 0;
    return u;
}

ON_Polyline followGround(const Terrain& t, const ON_Curve& c, double spacing, double offset, double smoothLength)
{
    ON_Polyline pl = curvePolyline(c, std::max(1e-6, spacing));
    const int n = pl.Count();
    if (n == 0) return pl;
    std::vector<double> s(static_cast<size_t>(n), 0.0), h(static_cast<size_t>(n));
    for (int k = 0; k < n; ++k) {
        if (k > 0) s[size_t(k)] = s[size_t(k) - 1] + ON_2dPoint(pl[k].x, pl[k].y).DistanceTo(ON_2dPoint(pl[k - 1].x, pl[k - 1].y));
        h[size_t(k)] = t.heightAt(pl[k].x, pl[k].y);
    }
    std::vector<double> z = h;
    if (smoothLength > 0) {
        const double half = smoothLength / 2 + 1e-9 * std::max(1.0, s.back());  // both ends of the window in
        int a = 0, b = 0;
        double sum = 0;
        for (int k = 0; k < n; ++k) {
            while (b < n && s[size_t(b)] <= s[size_t(k)] + half) sum += h[size_t(b++)];
            while (a < n && s[size_t(a)] < s[size_t(k)] - half) sum -= h[size_t(a++)];
            z[size_t(k)] = sum / std::max(1, b - a);
        }
    }
    for (int k = 0; k < n; ++k) pl[k].z = z[size_t(k)] + offset;
    return pl;
}

ON_Polyline followGround(const Terrain& t, const ON_Curve& c, double spacing, double offset, double smoothLength, double maxGrade, bool ease,
                         ProfileReport* report)
{
    ON_Polyline pl = followGround(t, c, spacing, offset, smoothLength);
    const int n = pl.Count();
    ProfileReport rep;
    if (n >= 2) {
        std::vector<double> ds(size_t(n), 0.0);
        double along = 0;
        for (int k = 1; k < n; ++k) ds[size_t(k)] = ON_2dPoint(pl[k].x, pl[k].y).DistanceTo(ON_2dPoint(pl[k - 1].x, pl[k - 1].y));
        // Grades over about a few metres' worth of points (a single grid step exaggerates the ground's facets).
        for (int k = 1; k < n; ++k) {
            along += ds[size_t(k)];
            if (!(ds[size_t(k)] > 0)) continue;
            const double g = std::fabs(pl[k].z - pl[k - 1].z) / ds[size_t(k)];
            if (g > rep.steepestGround) rep.steepestGround = g, rep.atLength = along;
            if (maxGrade > 0 && g > maxGrade * (1 + 1e-9)) rep.overLength += ds[size_t(k)];
        }
        rep.steepest = rep.steepestGround;
        if (ease && maxGrade > 0 && rep.overLength > 0) {
            const size_t N = static_cast<size_t>(n);
            std::vector<double> z(N), lo(N), hi(N);
            for (int k = 0; k < n; ++k) z[size_t(k)] = lo[size_t(k)] = hi[size_t(k)] = pl[k].z;
            for (int k = 1; k < n; ++k) {
                lo[size_t(k)] = std::min(lo[size_t(k)], lo[size_t(k) - 1] + maxGrade * ds[size_t(k)]);
                hi[size_t(k)] = std::max(hi[size_t(k)], hi[size_t(k) - 1] - maxGrade * ds[size_t(k)]);
            }
            for (int k = n - 2; k >= 0; --k) {
                lo[size_t(k)] = std::min(lo[size_t(k)], lo[size_t(k) + 1] + maxGrade * ds[size_t(k) + 1]);
                hi[size_t(k)] = std::max(hi[size_t(k)], hi[size_t(k) + 1] - maxGrade * ds[size_t(k) + 1]);
            }
            rep.steepest = 0;
            for (int k = 0; k < n; ++k) {
                const double e = 0.5 * (lo[size_t(k)] + hi[size_t(k)]);
                const double d = e - z[size_t(k)];
                rep.maxFill = std::max(rep.maxFill, d), rep.maxCut = std::max(rep.maxCut, -d);
                pl[k].z = e;
                if (k > 0 && ds[size_t(k)] > 0) rep.steepest = std::max(rep.steepest, std::fabs(pl[k].z - pl[k - 1].z) / ds[size_t(k)]);
            }
            rep.eased = true;
        }
    }
    if (report) *report = rep;
    return pl;
}

}  // namespace dn::tfield

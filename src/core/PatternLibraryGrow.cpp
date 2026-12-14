// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66N-2 (docs/commands/batch66_jewelry_language.md, 66N item 9 and the 2026-11-29 note): the patterns made
// straight over the rectangle rather than as a repeated cell: Penrose rhombs (golden-ratio cutting of Robinson
// triangles), Voronoi (our own half-plane cells, evened twice), pebbles, cracked ice, shattered triangles, coursed stone,
// a maze (depth-first, seeded), veins and growth (space colonisation: attraction points pulling the nearest vein end),
// sunflower (the golden angle), the row-stacked tilings (elongated triangular and two 2-uniform ones), kagome, plain
// weave, and the overlapping patterns (wave fans, armour plates, ginkgo fans) where nearer shapes hide farther ones.
// Every random choice comes from the seed, so the same seed gives the same pattern. Our own code.
#include <algorithm>
#include "SameRandom.h"
#include <cmath>
#include <complex>
#include <map>
#include <random>
#include <unordered_map>

#include "core/PatternLibraryParts.h"

namespace dn::patterns::parts {

namespace {

constexpr double kPi = ON_PI;
const double kRoot3 = std::sqrt(3.0);
const double kPhi = (1 + std::sqrt(5.0)) / 2;

using Poly = std::vector<Vec2>;

double area(const Poly& p)
{
    double a = 0;
    for (size_t i = 0; i < p.size(); ++i) a += cross(p[i], p[(i + 1) % p.size()]);
    return a / 2;
}

Vec2 centroid(const Poly& p)
{
    double a = 0;
    Vec2 c{0, 0};
    for (size_t i = 0; i < p.size(); ++i) {
        const Vec2 q = p[i], r = p[(i + 1) % p.size()];
        const double w = cross(q, r);
        a += w;
        c = c + (q + r) * w;
    }
    if (std::abs(a) < 1e-15) {
        Vec2 m{0, 0};
        for (const Vec2& q : p) m = m + q;
        return m * (1.0 / std::max<size_t>(1, p.size()));
    }
    return c * (1 / (3 * a));
}

// The part of convex `p` on the side of the line through `o` with normal `n` where n . (x - o) <= 0.
Poly clipHalf(const Poly& p, Vec2 o, Vec2 n)
{
    Poly out;
    for (size_t i = 0; i < p.size(); ++i) {
        const Vec2 a = p[i], b = p[(i + 1) % p.size()];
        const double da = dot(n, a - o), db = dot(n, b - o);
        if (da <= 0) out.push_back(a);
        if ((da < 0 && db > 0) || (da > 0 && db < 0)) out.push_back(a + (b - a) * (da / (da - db)));
    }
    return out;
}

void outline(std::vector<ProductCurve>& out, const Poly& p) { polyline(out, p, true); }

Poly rectPoly(double W, double H) { return {{0, 0}, {W, 0}, {W, H}, {0, H}}; }

std::vector<Poly> voronoiCells(const std::vector<Vec2>& seeds, double W, double H)
{
    std::vector<Poly> cells;
    cells.reserve(seeds.size());
    std::vector<std::pair<double, size_t>> order;
    for (size_t i = 0; i < seeds.size(); ++i) {
        order.clear();
        for (size_t j = 0; j < seeds.size(); ++j)
            if (j != i) order.push_back({len(seeds[j] - seeds[i]), j});
        std::sort(order.begin(), order.end());
        Poly cell = rectPoly(W, H);
        for (const auto& [d, j] : order) {
            double reach = 0;
            for (const Vec2& q : cell) reach = std::max(reach, len(q - seeds[i]));
            if (d > 2 * reach) break;
            cell = clipHalf(cell, (seeds[i] + seeds[j]) * 0.5, seeds[j] - seeds[i]);
            if (cell.size() < 3) break;
        }
        cells.push_back(cell);
    }
    return cells;
}

std::vector<Vec2> evenSeeds(int n, double W, double H, std::mt19937& rng)
{
    dn::UniformReal ux(0, W), uy(0, H);
    std::vector<Vec2> s;
    for (int i = 0; i < n; ++i) s.push_back({ux(rng), uy(rng)});
    for (int it = 0; it < 2; ++it) {
        const auto cells = voronoiCells(s, W, H);
        for (size_t i = 0; i < s.size(); ++i)
            if (cells[i].size() >= 3) s[i] = centroid(cells[i]);
    }
    return s;
}

int seedCount(double W, double H, double cell, int most) { return std::clamp(int(std::lround(W * H / (cell * cell))), 2, most); }

// ---------------------------------------------------------------- Penrose (P3 rhombs)

struct RobinsonTri {
    int kind;  // 0 thin, 1 thick
    std::complex<double> A, B, C;
};

void penrose(const PatternSettings& s, double W, double H, PatternResult& r)
{
    const std::complex<double> mid(W / 2, H / 2);
    const double R = std::hypot(W, H) / 2 * 1.15;
    std::vector<RobinsonTri> tris;
    for (int i = 0; i < 10; ++i) {
        std::complex<double> B = mid + std::polar(R, (2 * i - 1) * kPi / 10), C = mid + std::polar(R, (2 * i + 1) * kPi / 10);
        if (i % 2 == 0) std::swap(B, C);
        tris.push_back({0, mid, B, C});
    }
    auto outside = [&](const RobinsonTri& t) {
        const double x0 = std::min({t.A.real(), t.B.real(), t.C.real()}), x1 = std::max({t.A.real(), t.B.real(), t.C.real()});
        const double y0 = std::min({t.A.imag(), t.B.imag(), t.C.imag()}), y1 = std::max({t.A.imag(), t.B.imag(), t.C.imag()});
        return x1 < 0 || y1 < 0 || x0 > W || y0 > H;
    };
    const int gens = std::clamp(int(std::ceil(std::log(R / s.cell) / std::log(kPhi))), 1, 14);
    for (int g = 0; g < gens; ++g) {
        std::vector<RobinsonTri> next;
        for (const auto& t : tris) {
            if (t.kind == 0) {
                const auto P = t.A + (t.B - t.A) / kPhi;
                next.push_back({0, t.C, P, t.B});
                next.push_back({1, P, t.C, t.A});
            } else {
                const auto Q = t.B + (t.A - t.B) / kPhi, Rr = t.B + (t.C - t.B) / kPhi;
                next.push_back({1, Rr, t.C, t.A});
                next.push_back({1, Q, Rr, t.B});
                next.push_back({0, Rr, Q, t.A});
            }
        }
        tris.clear();
        for (auto& t : next)
            if (!outside(t)) tris.push_back(t);
        if (tris.size() > 200000) return void(r.why = "too many rhombs: make the cell larger");
    }
    std::vector<ProductCurve> lines;
    auto V = [](std::complex<double> z) { return Vec2{z.real(), z.imag()}; };
    for (const auto& t : tris) {
        lines.push_back(segment(V(t.C), V(t.A)));
        lines.push_back(segment(V(t.A), V(t.B)));
    }
    r.lines = clipToRect(tracery::mergeCurves(lines), 0, 0, W, H);
    r.cell = R / std::pow(kPhi, gens);
}

// ---------------------------------------------------------------- space colonisation (veins, growth)

struct Grower {
    std::vector<Vec2> nodes;
    std::vector<int> parent;
};

void colonise(Grower& g, std::vector<Vec2> attract, double step, double reach, double kill, int most)
{
    const double cellSize = reach;
    auto key = [&](Vec2 p) { return (long long)std::floor(p.x / cellSize) * 1000003LL + (long long)std::floor(p.y / cellSize); };
    std::unordered_map<long long, std::vector<int>> grid;
    for (size_t i = 0; i < g.nodes.size(); ++i) grid[key(g.nodes[i])].push_back(int(i));
    for (int it = 0; it < 600 && !attract.empty() && int(g.nodes.size()) < most; ++it) {
        std::map<int, Vec2> pull;
        for (const Vec2& a : attract) {
            int best = -1;
            double bd = reach;
            const long long cx = (long long)std::floor(a.x / cellSize), cy = (long long)std::floor(a.y / cellSize);
            for (long long dx = -1; dx <= 1; ++dx)
                for (long long dy = -1; dy <= 1; ++dy) {
                    const auto f = grid.find((cx + dx) * 1000003LL + (cy + dy));
                    if (f == grid.end()) continue;
                    for (int n : f->second) {
                        const double d = len(a - g.nodes[size_t(n)]);
                        if (d < bd) bd = d, best = n;
                    }
                }
            if (best >= 0) {
                auto& v = pull[best];
                v = v + unit(a - g.nodes[size_t(best)]);
            }
        }
        if (pull.empty()) break;
        std::vector<int> added;
        for (const auto& [n, dir] : pull) {
            if (len(dir) < 1e-9) continue;
            const Vec2 p = g.nodes[size_t(n)] + unit(dir) * step;
            g.nodes.push_back(p);
            g.parent.push_back(n);
            added.push_back(int(g.nodes.size()) - 1);
            grid[key(p)].push_back(added.back());
        }
        if (added.empty()) break;
        attract.erase(std::remove_if(attract.begin(), attract.end(),
                                     [&](const Vec2& a) {
                                         for (int n : added)
                                             if (len(a - g.nodes[size_t(n)]) < kill) return true;
                                         return false;
                                     }),
                      attract.end());
    }
}

void grown(const PatternSettings& s, double W, double H, bool veins, PatternResult& r)
{
    std::mt19937 rng(unsigned(s.seed) * 2654435761u + (veins ? 11u : 23u));
    dn::UniformReal u(0, 1);
    const double c = s.cell;
    const int na = std::clamp(int(W * H / (c * c) * 6), 20, 4000);
    std::vector<Vec2> attract;
    for (int i = 0; i < na; ++i) attract.push_back({u(rng) * W, u(rng) * H});
    Grower g;
    const double step = c * 0.22;
    if (veins) {
        // the midrib: a straight line along the middle, nodes one step apart
        const int n = std::max(2, int(W / step));
        for (int i = 0; i <= n; ++i) {
            g.nodes.push_back({W * i / n, H / 2});
            g.parent.push_back(i == 0 ? -1 : i - 1);
        }
    } else {
        const int roots = std::max(2, int(std::lround(W / (c * 3))));
        for (int i = 0; i < roots; ++i) {
            g.nodes.push_back({W * (i + 0.2 + 0.6 * u(rng)) / roots, 0});
            g.parent.push_back(-1);
        }
    }
    colonise(g, attract, step, c * 2.2, c * 0.45, 40000);
    std::vector<ProductCurve> lines;
    for (size_t i = 0; i < g.nodes.size(); ++i)
        if (g.parent[i] >= 0) lines.push_back(segment(g.nodes[size_t(g.parent[i])], g.nodes[i]));
    r.lines = clipToRect(lines, 0, 0, W, H);
}

// ---------------------------------------------------------------- the others

void maze(const PatternSettings& s, double W, double H, PatternResult& r)
{
    const int nx = std::max(2, int(std::lround(W / s.cell))), ny = std::max(2, int(std::lround(H / s.cell)));
    const double cx = W / nx, cy = H / ny;
    std::vector<char> seen(size_t(nx * ny), 0), openRight(size_t(nx * ny), 0), openUp(size_t(nx * ny), 0);
    std::mt19937 rng(unsigned(s.seed) * 2246822519u + 3u);
    std::vector<int> stack = {0};
    seen[0] = 1;
    while (!stack.empty()) {
        const int c = stack.back(), x = c % nx, y = c / nx;
        int opts[4], n = 0;
        if (x + 1 < nx && !seen[size_t(c + 1)]) opts[n++] = 0;
        if (x > 0 && !seen[size_t(c - 1)]) opts[n++] = 1;
        if (y + 1 < ny && !seen[size_t(c + nx)]) opts[n++] = 2;
        if (y > 0 && !seen[size_t(c - nx)]) opts[n++] = 3;
        if (n == 0) {
            stack.pop_back();
            continue;
        }
        const int d = opts[dn::UniformInt(0, n - 1)(rng)];
        int nb = c;
        if (d == 0) openRight[size_t(c)] = 1, nb = c + 1;
        if (d == 1) openRight[size_t(c - 1)] = 1, nb = c - 1;
        if (d == 2) openUp[size_t(c)] = 1, nb = c + nx;
        if (d == 3) openUp[size_t(c - nx)] = 1, nb = c - nx;
        seen[size_t(nb)] = 1;
        stack.push_back(nb);
    }
    std::vector<ProductCurve> w;
    w.push_back(segment({cx, 0}, {W, 0}));      // the bottom, open at the first room
    w.push_back(segment({0, H}, {W - cx, H}));  // the top, open at the last room
    w.push_back(segment({0, 0}, {0, H}));
    w.push_back(segment({W, 0}, {W, H}));
    for (int y = 0; y < ny; ++y)
        for (int x = 0; x < nx; ++x) {
            const int c = y * nx + x;
            if (x + 1 < nx && !openRight[size_t(c)]) w.push_back(segment({(x + 1) * cx, y * cy}, {(x + 1) * cx, (y + 1) * cy}));
            if (y + 1 < ny && !openUp[size_t(c)]) w.push_back(segment({x * cx, (y + 1) * cy}, {(x + 1) * cx, (y + 1) * cy}));
        }
    r.lines = tracery::mergeCurves(w);
    r.across = nx, r.up = ny, r.cell = cx;
}

// Card 58A (batch46 L12): real cracked-ice panes are mostly four- and five-sided, few triangles. Each split tries a few
// cuts and keeps the one leaving the fewest triangles (a corner sliced off a pane), the area still split 22-78 %.
std::vector<Poly> iceCrackPieces(const PatternSettings& s, double W, double H)
{
    std::mt19937 rng(unsigned(s.seed) * 3266489917u + 5u);
    dn::UniformReal u(0, 1);
    std::vector<Poly> pieces = {rectPoly(W, H)};
    const int target = seedCount(W, H, s.cell, 3000);
    for (int guard = 0; int(pieces.size()) < target && guard < target * 12; ++guard) {
        size_t big = 0;
        for (size_t i = 1; i < pieces.size(); ++i)
            if (std::abs(area(pieces[i])) > std::abs(area(pieces[big]))) big = i;
        const Poly p = pieces[big];
        const double A = std::abs(area(p));
        const double rad = std::sqrt(A) * 0.25;
        Poly bestA, bestB;
        int bestTriangles = 3;
        for (int k = 0; k < 6 && bestTriangles > 0; ++k) {
            const Vec2 o = centroid(p) + Vec2{(u(rng) - 0.5) * rad, (u(rng) - 0.5) * rad};
            const double ang = u(rng) * kPi;
            const Vec2 n{std::cos(ang), std::sin(ang)};
            Poly a = clipHalf(p, o, n), b = clipHalf(p, o, n * -1.0);
            if (a.size() < 3 || b.size() < 3) continue;
            const double fa = std::abs(area(a)) / A;
            if (fa < 0.22 || fa > 0.78) continue;
            const int t = int(a.size() == 3) + int(b.size() == 3);
            if (t < bestTriangles) bestTriangles = t, bestA = std::move(a), bestB = std::move(b);
        }
        if (bestTriangles > 2) continue;
        pieces[big] = std::move(bestA);
        pieces.push_back(std::move(bestB));
    }
    return pieces;
}

void iceCrack(const PatternSettings& s, double W, double H, PatternResult& r)
{
    std::vector<ProductCurve> lines;
    for (const auto& p : iceCrackPieces(s, W, H)) outline(lines, p);
    r.lines = tracery::mergeCurves(lines);
}

void shattered(const PatternSettings& s, double W, double H, PatternResult& r)
{
    std::mt19937 rng(unsigned(s.seed) * 668265263u + 7u);
    dn::UniformReal u(0, 1);
    const double a = s.cell, h = a * kRoot3 / 2;
    std::vector<ProductCurve> lines;
    std::function<void(const Poly&, int)> split = [&](const Poly& t, int depth) {
        const double q = u(rng);
        if (depth > 1 || q < 0.5) return outline(lines, t);
        const Vec2 A = t[0], B = t[1], C = t[2];
        if (q < 0.68) {
            const Vec2 m = (A + B + C) * (1.0 / 3);
            for (const Poly& p : {Poly{A, B, m}, Poly{B, C, m}, Poly{C, A, m}}) split(p, depth + 1);
        } else if (q < 0.86) {
            const Vec2 ab = (A + B) * 0.5, bc = (B + C) * 0.5, ca = (C + A) * 0.5;
            for (const Poly& p : {Poly{A, ab, ca}, Poly{ab, B, bc}, Poly{ca, bc, C}, Poly{ab, bc, ca}}) split(p, depth + 1);
        } else {
            const Vec2 m = (B + C) * 0.5;
            for (const Poly& p : {Poly{A, B, m}, Poly{A, m, C}}) split(p, depth + 1);
        }
    };
    const int rows = int(std::ceil(H / h)) + 1, cols = int(std::ceil(W / a)) + 2;
    for (int j = 0; j < rows; ++j)
        for (int i = -1; i < cols; ++i) {
            const double x = i * a + (j % 2) * a / 2, y = j * h;
            split({{x, y}, {x + a, y}, {x + a / 2, y + h}}, 0);
            split({{x + a, y}, {x + 1.5 * a, y + h}, {x + a / 2, y + h}}, 0);
        }
    r.lines = clipToRect(tracery::mergeCurves(lines), 0, 0, W, H);
}

void ashlar(const PatternSettings& s, double W, double H, PatternResult& r)
{
    std::mt19937 rng(unsigned(s.seed) * 374761393u + 9u);
    dn::UniformReal u(0, 1);
    std::vector<ProductCurve> lines;
    std::vector<double> ys = {0};
    while (ys.back() < H - 1e-9) ys.push_back(std::min(H, ys.back() + s.cell * (0.6 + 0.6 * u(rng))));
    if (ys.size() > 2 && ys.back() - ys[ys.size() - 2] < 0.4 * s.cell) ys.erase(ys.end() - 2);
    for (double y : ys) lines.push_back(segment({0, y}, {W, y}));
    lines.push_back(segment({0, 0}, {0, H}));
    lines.push_back(segment({W, 0}, {W, H}));
    for (size_t k = 0; k + 1 < ys.size(); ++k)
        for (double x = s.cell * (0.3 + 1.2 * u(rng)); x < W - 0.5 * s.cell; x += s.cell * (1 + 1.5 * u(rng)))
            lines.push_back(segment({x, ys[k]}, {x, ys[k + 1]}));
    r.lines = tracery::mergeCurves(lines);
}

void sunflower(const PatternSettings& s, double W, double H, PatternResult& r)
{
    const double c = s.cell * 0.5, golden = kPi * (3 - std::sqrt(5.0)), rad = c * 0.42;
    const Vec2 mid{W / 2, H / 2};
    const double reach = std::hypot(W, H) / 2;
    const int n = std::min(20000, int(std::pow(reach / c, 2)) + 1);
    for (int k = 1; k <= n; ++k) {
        const Vec2 p = mid + polar(c * std::sqrt(double(k)), k * golden);
        if (p.x - rad < 0 || p.y - rad < 0 || p.x + rad > W || p.y + rad > H) continue;
        r.lines.push_back(arc(p, rad * (0.75 + 0.25 * std::min(1.0, std::sqrt(double(k)) * c / reach * 2)), 0, 2 * kPi));
    }
}

// Rows of squares ('S') and of triangles ('T'), side a, stacked up from y = 0; each triangle row moves the rows above
// it half a side along.
void rowStack(const std::string& rows, double a, double W, double H, PatternResult& r)
{
    std::vector<ProductCurve> lines;
    double y = 0, shift = 0;
    const double h = a * kRoot3 / 2;
    for (size_t k = 0; y < H + 1e-9; ++k) {
        const char t = rows[k % rows.size()];
        lines.push_back(segment({0, y}, {W, y}));
        const double top = y + (t == 'S' ? a : h);
        const int i0 = int(std::floor(-shift / a)) - 1, i1 = int(std::ceil((W - shift) / a)) + 1;
        for (int i = i0; i <= i1; ++i) {
            const double x = shift + i * a;
            if (t == 'S') lines.push_back(segment({x, y}, {x, top}));
            else {
                lines.push_back(segment({x, y}, {x + a / 2, top}));
                lines.push_back(segment({x + a / 2, top}, {x + a, y}));
            }
        }
        if (t == 'T') shift += a / 2;
        y = top;
        if (k > 100000) break;
    }
    r.lines = clipToRect(tracery::mergeCurves(lines), 0, 0, W, H);
    r.cell = a;
}

void kagome(const PatternSettings& s, double W, double H, PatternResult& r)
{
    const double h = s.cell * kRoot3 / 2;
    std::vector<ProductCurve> lines;
    const double reach = std::hypot(W, H);
    for (int f = 0; f < 3; ++f) {
        const double ang = f * kPi / 3;  // the lines' direction
        const Vec2 d = polar(1, ang), n{-d.y, d.x};
        const double off = f == 0 ? h / 2 : 0;
        const int k0 = int(std::floor(-reach / h)) - 1, k1 = int(std::ceil(reach / h)) + 1;
        for (int k = k0; k <= k1; ++k) {
            const Vec2 o = n * (off + k * h);
            lines.push_back(segment(o - d * reach, o + d * reach));
        }
    }
    r.lines = clipToRect(lines, 0, 0, W, H);
    r.cell = s.cell;
}

void weavePlain(const PatternSettings& s, double W, double H, PatternResult& r)
{
    const double c = s.cell, w = 0.8 * c;
    const int nx = int(std::ceil(W / c)) + 1, ny = int(std::ceil(H / c)) + 1;
    std::vector<ProductCurve> lines;
    // across strip j: centre y = (j + 1/2) c; it is over at crossing (i, j) when i + j is even
    for (int j = 0; j < ny; ++j)
        for (double e : {-w / 2, w / 2}) {
            const double y = (j + 0.5) * c + e;
            double from = 0;
            for (int i = 0; i < nx; ++i) {
                const double x0 = (i + 0.5) * c - w / 2, x1 = x0 + w;
                if ((i + j) % 2 != 0) {  // under: stop at the strip above
                    if (x0 > from) lines.push_back(segment({from, y}, {x0, y}));
                    from = x1;
                }
            }
            if (W > from) lines.push_back(segment({from, y}, {W + c, y}));
        }
    for (int i = 0; i < nx; ++i)
        for (double e : {-w / 2, w / 2}) {
            const double x = (i + 0.5) * c + e;
            double from = 0;
            for (int j = 0; j < ny; ++j) {
                const double y0 = (j + 0.5) * c - w / 2, y1 = y0 + w;
                if ((i + j) % 2 == 0) {
                    if (y0 > from) lines.push_back(segment({x, from}, {x, y0}));
                    from = y1;
                }
            }
            if (H > from) lines.push_back(segment({x, from}, {x, H + c}));
        }
    r.lines = clipToRect(lines, 0, 0, W, H);
    r.cell = c;
}

// Overlapping shapes in rows: shapes of a lower row in front (`lowerInFront`), or of a higher one.
struct Shape {
    Vec2 c;
    double r = 0;
};

void waveFans(const PatternSettings& s, double W, double H, PatternResult& r)
{
    const double R = s.cell / 2;
    const int rings = 3 + int(std::lround(std::clamp(s.shape, 0.0, 1.0) * 2));
    std::vector<Shape> shapes;  // in drawing order: back (top rows) first
    const int rows = int(std::ceil(H / (R / 2))) + 3, cols = int(std::ceil(W / (2 * R))) + 2;
    for (int j = rows; j >= -1; --j)
        for (int i = -1; i <= cols; ++i) shapes.push_back({{2 * R * i + R * ((j % 2 + 2) % 2), R * j / 2}, R});
    std::vector<std::pair<ProductCurve, int>> curves;
    for (size_t k = 0; k < shapes.size(); ++k)
        for (int q = 1; q <= rings; ++q) curves.push_back({arc(shapes[k].c, R * q / rings, 0, kPi), int(k)});
    // only shapes near each other can hide: keep the test local
    const auto inside = [&](int k, Vec2 p) {
        const Shape& sh = shapes[size_t(k)];
        return p.y > sh.c.y + 1e-12 && len(p - sh.c) < sh.r - 1e-9;
    };
    r.lines = clipToRect(occlude(curves, int(shapes.size()), inside), 0, 0, W, H);
    r.cell = 2 * R;
}

void lamellar(const PatternSettings& s, double W, double H, PatternResult& r)
{
    const double w = s.cell, top = 0.95 * w, row = 0.55 * w;
    struct Plate {
        Vec2 o;  // the bottom arc's centre
    };
    std::vector<Plate> plates;  // back first: lower rows behind, higher rows in front
    const int rows = int(std::ceil(H / row)) + 2, cols = int(std::ceil(W / w)) + 2;
    for (int j = -1; j <= rows; ++j)
        for (int i = -1; i <= cols; ++i) plates.push_back({{w * i + w * 0.5 * ((j % 2 + 2) % 2), row * j}});
    std::vector<std::pair<ProductCurve, int>> curves;
    for (size_t k = 0; k < plates.size(); ++k) {
        const Vec2 o = plates[k].o;
        curves.push_back({arc(o, w / 2, kPi, kPi), int(k)});
        curves.push_back({segment({o.x - w / 2, o.y}, {o.x - w / 2, o.y + top}), int(k)});
        curves.push_back({segment({o.x + w / 2, o.y}, {o.x + w / 2, o.y + top}), int(k)});
    }
    const auto inside = [&](int k, Vec2 p) {
        const Vec2 o = plates[size_t(k)].o;
        if (std::abs(p.x - o.x) >= w / 2 - 1e-9) return false;
        if (p.y >= o.y) return p.y < o.y + top - 1e-9;
        return len(p - o) < w / 2 - 1e-9;
    };
    r.lines = clipToRect(occlude(curves, int(plates.size()), inside), 0, 0, W, H);
    r.cell = w;
}

void fans(const PatternSettings& s, double W, double H, PatternResult& r)
{
    const double w = s.cell, R = w / std::sqrt(2.0), row = 0.42 * w;
    const double a0 = kPi / 4, a1 = 3 * kPi / 4;
    std::vector<Vec2> apex;  // back first: top rows
    const int rows = int(std::ceil((H + R) / row)) + 2, cols = int(std::ceil(W / w)) + 2;
    for (int j = rows; j >= -3; --j)
        for (int i = -1; i <= cols; ++i) apex.push_back({w * i + w * 0.5 * ((j % 2 + 2) % 2), row * j});
    std::vector<std::pair<ProductCurve, int>> curves;
    for (size_t k = 0; k < apex.size(); ++k) {
        const Vec2 o = apex[k];
        curves.push_back({arc(o, R, a0, a1 - a0), int(k)});
        curves.push_back({arc(o, R * 0.38, a0, a1 - a0), int(k)});
        for (double a : {a0, a1}) curves.push_back({segment(o, o + polar(R, a)), int(k)});
        for (double a : {kPi / 2 - 0.26, kPi / 2 + 0.26}) curves.push_back({segment(o + polar(R * 0.38, a), o + polar(R * 0.92, a)), int(k)});
    }
    const auto inside = [&](int k, Vec2 p) {
        const Vec2 d = p - apex[size_t(k)];
        const double L = len(d);
        if (L >= R - 1e-9 || L < 1e-9) return false;
        const double a = std::atan2(d.y, d.x);
        return a > a0 + 1e-9 && a < a1 - 1e-9;
    };
    r.lines = clipToRect(occlude(curves, int(apex.size()), inside), 0, 0, W, H);
    r.cell = w;
}

void pebbles(const PatternSettings& s, double W, double H, PatternResult& r)
{
    std::mt19937 rng(unsigned(s.seed) * 2654435761u + 13u);
    const auto seeds = evenSeeds(seedCount(W, H, s.cell, 1500), W, H, rng);
    const double gap = s.cell * (0.05 + 0.1 * std::clamp(s.shape, 0.0, 1.0));
    for (const auto& cell : voronoiCells(seeds, W, H)) {
        if (cell.size() < 3) continue;
        const Vec2 m = centroid(cell);
        std::vector<ON_3dPoint> cp;
        for (const Vec2& q : cell) {
            const Vec2 d = q - m;
            const double L = len(d);
            if (L <= gap * 1.5) continue;
            const Vec2 p = m + d * ((L - gap) / L);
            cp.push_back(ON_3dPoint(p.x, p.y, 0));
        }
        if (cp.size() < 3) continue;
        auto c = std::make_unique<ON_NurbsCurve>();
        if (c->CreatePeriodicUniformNurbs(3, std::min<int>(4, int(cp.size())), int(cp.size()), cp.data())) r.smooth.push_back(std::move(c));
    }
    if (r.smooth.empty()) r.why = "no pebbles: make the cell smaller than the rectangle";
}

void voronoi(const PatternSettings& s, double W, double H, PatternResult& r)
{
    std::mt19937 rng(unsigned(s.seed) * 2654435761u + 17u);
    const auto seeds = evenSeeds(seedCount(W, H, s.cell, 1500), W, H, rng);
    std::vector<ProductCurve> lines;
    for (const auto& cell : voronoiCells(seeds, W, H))
        if (cell.size() >= 3) outline(lines, cell);
    r.lines = tracery::mergeCurves(lines);
}

}  // namespace

std::vector<int> iceCrackCorners(const PatternSettings& s, double W, double H)
{
    std::vector<int> out;
    for (const auto& p : iceCrackPieces(s, W, H)) out.push_back(int(p.size()));
    return out;
}

bool growPattern(const std::string& id, const PatternSettings& s, double W, double H, PatternResult& r)
{
    r.width = W, r.height = H;
    if (id == "penrose") penrose(s, W, H, r);
    else if (id == "voronoi") voronoi(s, W, H, r);
    else if (id == "pebbles") pebbles(s, W, H, r);
    else if (id == "ice_crack") iceCrack(s, W, H, r);
    else if (id == "shattered") shattered(s, W, H, r);
    else if (id == "ashlar") ashlar(s, W, H, r);
    else if (id == "maze") maze(s, W, H, r);
    else if (id == "veins") grown(s, W, H, true, r);
    else if (id == "growth") grown(s, W, H, false, r);
    else if (id == "sunflower") sunflower(s, W, H, r);
    else if (id == "elongated_tri") rowStack("ST", s.cell, W, H, r);
    else if (id == "uniform2_tts") rowStack("TTS", s.cell, W, H, r);
    else if (id == "uniform2_tss") rowStack("TSS", s.cell, W, H, r);
    else if (id == "kagome") kagome(s, W, H, r);
    else if (id == "weave_plain") weavePlain(s, W, H, r);
    else if (id == "wave_scales") waveFans(s, W, H, r);
    else if (id == "lamellar") lamellar(s, W, H, r);
    else if (id == "fans") fans(s, W, H, r);
    else return false;
    if (r.cell == 0) r.cell = s.cell;
    if (r.why.empty() && r.lines.empty() && r.smooth.empty()) r.why = "nothing of the pattern falls inside the rectangle";
    return true;
}

}  // namespace dn::patterns::parts

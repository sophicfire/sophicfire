// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Terrain (docs/commands/terrain.md, batch 15): the grid of heights, its mesh object, brushes, paint and the ways of making
// one. DNURBS's own code, written from the card; no other program's code or files looked at.
#include "core/Terrain.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <deque>
#include <limits>
#include <map>
#include <mutex>
#include <sstream>

#include "core/Meshing.h"
#include "core/PatchDrape.h"
#include "core/SoftEdit.h"

namespace dn {

namespace {

const wchar_t* const kMarkKey = L"dnurbs.terrain";
const wchar_t* const kPaintKey = L"dnurbs.terrain.paint";
const wchar_t* const kPaletteKey = L"dnurbs.terrain.palette";

std::string narrow(const ON_wString& w)
{
    const ON_String s(w);
    return s.Array() ? std::string(s.Array()) : std::string();
}

ON_wString wide(const std::string& s) { return ON_wString(s.c_str()); }

struct Mark {
    int nx = 0, ny = 0;
    double dx = 1, dy = 1, x0 = 0, y0 = 0;
};

std::optional<Mark> markOf(const ON_Geometry& g)
{
    ON_wString w;
    if (!g.GetUserString(kMarkKey, w) || w.IsEmpty()) return std::nullopt;
    std::istringstream in(narrow(w));
    int version = 0;
    Mark m;
    if (!(in >> version >> m.nx >> m.ny >> m.dx >> m.dy >> m.x0 >> m.y0) || version != 1) return std::nullopt;
    if (m.nx < 2 || m.ny < 2 || !(m.dx > 0) || !(m.dy > 0)) return std::nullopt;
    return m;
}

std::string number(double v)
{
    char buf[40];
    std::snprintf(buf, sizeof buf, "%.17g", v);
    return buf;
}

// Paint as runs: "count:index,count:index ...".
std::string paintRuns(const std::vector<std::uint8_t>& paint)
{
    std::string out;
    out.reserve(64);
    size_t i = 0;
    while (i < paint.size()) {
        size_t k = i;
        while (k < paint.size() && paint[k] == paint[i]) ++k;
        if (!out.empty()) out += ',';
        out += std::to_string(k - i);
        out += ':';
        out += std::to_string(int(paint[i]));
        i = k;
    }
    return out;
}

std::vector<std::uint8_t> paintFromRuns(const std::string& s, size_t cells)
{
    std::vector<std::uint8_t> out;
    out.reserve(cells);
    std::istringstream in(s);
    std::string run;
    while (std::getline(in, run, ',')) {
        const auto colon = run.find(':');
        if (colon == std::string::npos) return {};
        const long n = std::atol(run.substr(0, colon).c_str());
        const int v = std::atoi(run.substr(colon + 1).c_str());
        if (n <= 0 || v < 0 || v > 255 || out.size() + size_t(n) > cells) return {};
        out.insert(out.end(), size_t(n), std::uint8_t(v));
    }
    if (out.size() != cells) return {};
    return out;
}

void writeMark(ON_Mesh& m, const Terrain& t)
{
    const std::string mark = "1 " + std::to_string(t.nx) + " " + std::to_string(t.ny) + " " + number(t.dx) + " " + number(t.dy) +
                             " " + number(t.x0) + " " + number(t.y0);
    m.SetUserString(kMarkKey, wide(mark));
    const bool painted = std::any_of(t.paint.begin(), t.paint.end(), [](std::uint8_t v) { return v != 0; });
    if (painted) {
        m.SetUserString(kPaintKey, wide(paintRuns(t.paint)));
        std::string pal;
        for (const ON_Color& c : t.palette) {
            if (!pal.empty()) pal += ';';
            pal += std::to_string(c.Red()) + "," + std::to_string(c.Green()) + "," + std::to_string(c.Blue());
        }
        m.SetUserString(kPaletteKey, wide(pal));
    } else {
        m.SetUserString(kPaintKey, nullptr);
        m.SetUserString(kPaletteKey, nullptr);
    }
}

ON_3fVector normalAt(const Terrain& t, int i, int j)
{
    const int a = std::max(0, i - 1), b = std::min(t.nx - 1, i + 1);
    const int c = std::max(0, j - 1), d = std::min(t.ny - 1, j + 1);
    const double gx = (t.at(b, j) - t.at(a, j)) / ((b - a) * t.dx);
    const double gy = (t.at(i, d) - t.at(i, c)) / ((d - c) * t.dy);
    ON_3dVector n(-gx, -gy, 1);
    n.Unitize();
    return ON_3fVector(float(n.x), float(n.y), float(n.z));
}

TerrainRange clampRange(const Terrain& t, int i0, int j0, int i1, int j1)
{
    TerrainRange r{std::max(0, i0), std::max(0, j0), std::min(t.nx - 1, i1), std::min(t.ny - 1, j1)};
    return r;
}

// The points within `r` of (x, y).
TerrainRange around(const Terrain& t, double x, double y, double r)
{
    return clampRange(t, int(std::floor((x - r - t.x0) / t.dx)), int(std::floor((y - r - t.y0) / t.dy)),
                      int(std::ceil((x + r - t.x0) / t.dx)), int(std::ceil((y + r - t.y0) / t.dy)));
}

double hash2(int x, int y)
{
    std::uint32_t h = std::uint32_t(x) * 374761393u + std::uint32_t(y) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return double(h & 0xffffff) / double(0xffffff) * 2 - 1;
}

// Smooth value noise in [-1, 1], one bump about every unit.
double valueNoise(double x, double y)
{
    const int ix = int(std::floor(x)), iy = int(std::floor(y));
    double fx = x - ix, fy = y - iy;
    fx = fx * fx * (3 - 2 * fx), fy = fy * fy * (3 - 2 * fy);
    const double a = hash2(ix, iy), b = hash2(ix + 1, iy), c = hash2(ix, iy + 1), d = hash2(ix + 1, iy + 1);
    return (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy;
}

// A curve as points (each with its height), corners of polylines kept.
std::vector<ON_3dPoint> sampleCurve(const ON_Curve& c, double spacing)
{
    std::vector<ON_3dPoint> out;
    spacing = std::max(spacing, 1e-6);
    ON_Polyline pl;
    if (c.IsPolyline(&pl) >= 2) {
        for (int k = 0; k + 1 < pl.Count(); ++k) {
            const int n = std::clamp(int(std::ceil(pl[k].DistanceTo(pl[k + 1]) / spacing)), 1, 20000);
            for (int s = 0; s < n; ++s) out.push_back(pl[k] + (pl[k + 1] - pl[k]) * (double(s) / n));
        }
        out.push_back(pl[pl.Count() - 1]);
        return out;
    }
    // Finely by parameter, then evenly along the length.
    const double len = std::max(curveLength(c), c.BoundingBox().Diagonal().Length() * 1e-3);
    const int fine = std::clamp(int(std::ceil(8 * len / spacing)), 64, 200000);
    const ON_Interval dom = c.Domain();
    std::vector<ON_3dPoint> f(size_t(fine) + 1);
    std::vector<double> at(size_t(fine) + 1, 0);
    for (int k = 0; k <= fine; ++k) {
        f[size_t(k)] = c.PointAt(dom.ParameterAt(double(k) / fine));
        if (k) at[size_t(k)] = at[size_t(k - 1)] + f[size_t(k)].DistanceTo(f[size_t(k - 1)]);
    }
    const double total = at.back();
    const int n = std::clamp(int(std::ceil(total / spacing)), 4, 40000);
    size_t seg = 0;
    for (int s = 0; s <= n; ++s) {
        const double want = total * s / n;
        while (seg + 1 < at.size() - 1 && at[seg + 1] < want) ++seg;
        const double span = at[seg + 1] - at[seg];
        const double u = span > 0 ? std::clamp((want - at[seg]) / span, 0.0, 1.0) : 0;
        out.push_back(f[seg] + (f[seg + 1] - f[seg]) * u);
    }
    return out;
}

}  // namespace

// ---------------------------------------------------------------- the grid

void TerrainRange::add(const TerrainRange& r)
{
    if (r.empty()) return;
    if (empty()) {
        *this = r;
        return;
    }
    i0 = std::min(i0, r.i0), j0 = std::min(j0, r.j0), i1 = std::max(i1, r.i1), j1 = std::max(j1, r.j1);
}

bool Terrain::contains(double x, double y) const
{
    const double ex = 1e-9 * std::max(1.0, width()), ey = 1e-9 * std::max(1.0, length());
    return x >= x0 - ex && x <= x0 + width() + ex && y >= y0 - ey && y <= y0 + length() + ey;
}

double Terrain::heightAt(double x, double y) const
{
    const double u = std::clamp((x - x0) / dx, 0.0, double(nx - 1)), v = std::clamp((y - y0) / dy, 0.0, double(ny - 1));
    const int i = std::min(int(u), nx - 2), j = std::min(int(v), ny - 2);
    const double fu = u - i, fv = v - j;
    return (at(i, j) * (1 - fu) + at(i + 1, j) * fu) * (1 - fv) + (at(i, j + 1) * (1 - fu) + at(i + 1, j + 1) * fu) * fv;
}

double Terrain::lowest() const { return z.empty() ? 0 : *std::min_element(z.begin(), z.end()); }
double Terrain::highest() const { return z.empty() ? 0 : *std::max_element(z.begin(), z.end()); }

std::uint8_t Terrain::paintAt(int ci, int cj) const
{
    if (paint.empty()) return 0;
    return paint[size_t(cj) * size_t(nx - 1) + size_t(ci)];
}

std::uint8_t Terrain::colourIndex(const ON_Color& c)
{
    for (size_t k = 0; k < palette.size(); ++k)
        if (palette[k].Red() == c.Red() && palette[k].Green() == c.Green() && palette[k].Blue() == c.Blue())
            return std::uint8_t(k + 1);
    if (palette.size() >= 254) return 0;
    palette.push_back(ON_Color(c.Red(), c.Green(), c.Blue()));
    return std::uint8_t(palette.size());
}

std::optional<ON_3dPoint> Terrain::hit(const ON_Line& ray) const
{
    if (!valid()) return std::nullopt;
    ON_3dVector d = ray.to - ray.from;
    if (!d.Unitize()) return std::nullopt;
    // Over the grid seen from above (no pass over all the heights for their range: this runs at every mouse move).
    const double pad = 1e-9 * std::max({1.0, width(), length()});
    const double bmin[2] = {x0 - pad, y0 - pad}, bmax[2] = {x0 + width() + pad, y0 + length() + pad};
    double t0 = 0, t1 = std::numeric_limits<double>::max();
    for (int k = 0; k < 2; ++k) {
        const double o = ray.from[k], v = d[k];
        if (std::abs(v) < 1e-15) {
            if (o < bmin[k] || o > bmax[k]) return std::nullopt;
            continue;
        }
        double a = (bmin[k] - o) / v, b = (bmax[k] - o) / v;
        if (a > b) std::swap(a, b);
        t0 = std::max(t0, a), t1 = std::min(t1, b);
        if (t0 > t1) return std::nullopt;
    }
    auto above = [&](double t) {
        const ON_3dPoint p = ray.from + t * d;
        return p.z - heightAt(p.x, p.y);
    };
    const double flat = std::hypot(d.x, d.y);
    if (flat < 1e-12) {  // looking straight down (or up): where it is over the ground
        const double h = heightAt(ray.from.x, ray.from.y);
        if ((h - ray.from.z) * d.z < 0) return std::nullopt;
        return ON_3dPoint(ray.from.x, ray.from.y, h);
    }
    const double step = 0.5 * std::min(dx, dy) / flat;
    double ta = t0, fa = above(ta);
    if (fa <= 0) return ray.from + ta * d;
    for (int n = 0; n < 200000 && ta < t1; ++n) {
        double tb = std::min(t1, ta + step);
        const double fb = above(tb);
        if (fb <= 0) {
            for (int k = 0; k < 40; ++k) {  // between them, the place where it crosses
                const double tm = 0.5 * (ta + tb), fm = above(tm);
                (fm > 0 ? ta : tb) = tm;
            }
            const ON_3dPoint p = ray.from + tb * d;
            return ON_3dPoint(p.x, p.y, heightAt(p.x, p.y));
        }
        ta = tb, fa = fb;
        if (tb >= t1) break;
    }
    return std::nullopt;
}

std::optional<TerrainGrid> terrainGrid(double width, double length, double cell, std::string* why)
{
    if (!(width > 0) || !(length > 0)) {
        if (why) *why = "The terrain needs some width and length.";
        return std::nullopt;
    }
    if (!(cell > 0)) {
        if (why) *why = "The cell size must be more than 0.";
        return std::nullopt;
    }
    const double cx = std::max(1.0, std::round(width / cell)), cy = std::max(1.0, std::round(length / cell));
    if (cx * cy > double(kTerrainMaxCells)) {
        if (why) {
            const double fit = std::sqrt(width * length / double(kTerrainMaxCells));
            char buf[200];
            std::snprintf(buf, sizeof buf,
                          "That makes %.0f cells; about %ld at most. Use a larger Resolution (%.3g or more).", cx * cy,
                          kTerrainMaxCells, fit * 1.0001);
            *why = buf;
        }
        return std::nullopt;
    }
    TerrainGrid g;
    g.nx = int(cx) + 1, g.ny = int(cy) + 1;
    g.dx = width / cx, g.dy = length / cy;
    return g;
}

Terrain flatTerrain(double x0, double y0, const TerrainGrid& grid, double height)
{
    Terrain t;
    t.x0 = x0, t.y0 = y0, t.dx = grid.dx, t.dy = grid.dy, t.nx = grid.nx, t.ny = grid.ny;
    t.z.assign(size_t(t.nx) * size_t(t.ny), height);
    return t;
}

// ---------------------------------------------------------------- as a mesh object

ON_Mesh terrainMesh(const Terrain& t)
{
    const int nv = t.nx * t.ny;
    const int nf = (t.nx - 1) * (t.ny - 1);
    ON_Mesh m(nf, nv, true, false);
    m.m_V.SetCount(nv);
    m.m_N.SetCount(nv);
    for (int j = 0; j < t.ny; ++j)
        for (int i = 0; i < t.nx; ++i) {
            const size_t k = t.index(i, j);
            m.m_V[int(k)] = ON_3fPoint(float(t.x0 + i * t.dx), float(t.y0 + j * t.dy), float(t.z[k]));
            m.m_N[int(k)] = normalAt(t, i, j);
        }
    m.m_F.SetCount(nf);
    for (int j = 0; j + 1 < t.ny; ++j)
        for (int i = 0; i + 1 < t.nx; ++i) {
            ON_MeshFace& f = m.m_F[j * (t.nx - 1) + i];
            f.vi[0] = int(t.index(i, j)), f.vi[1] = int(t.index(i + 1, j));
            f.vi[2] = int(t.index(i + 1, j + 1)), f.vi[3] = int(t.index(i, j + 1));
        }
    writeMark(m, t);
    return m;
}

void updateTerrainMesh(ON_Mesh& m, const Terrain& t, const TerrainRange& range)
{
    if (m.m_V.Count() != t.nx * t.ny || m.m_N.Count() != m.m_V.Count()) {
        m = terrainMesh(t);
        return;
    }
    if (!range.empty()) {
        for (int j = range.j0; j <= range.j1; ++j)
            for (int i = range.i0; i <= range.i1; ++i) m.m_V[int(t.index(i, j))].z = float(t.at(i, j));
        // The normals of the points round them too (they lean on their neighbours).
        const TerrainRange n = clampRange(t, range.i0 - 1, range.j0 - 1, range.i1 + 1, range.j1 + 1);
        for (int j = n.j0; j <= n.j1; ++j)
            for (int i = n.i0; i <= n.i1; ++i) m.m_N[int(t.index(i, j))] = normalAt(t, i, j);
        if (m.HasDoublePrecisionVertices()) m.DestroyDoublePrecisionVertices();
        m.InvalidateBoundingBoxes();
        m.DestroyTree();
        m.DestroyTopology();
    }
    writeMark(m, t);
}

std::optional<Terrain> terrainOf(const ON_Geometry& g)
{
    const auto* m = ON_Mesh::Cast(&g);
    if (!m) return std::nullopt;
    const auto mark = markOf(g);
    if (!mark || long(mark->nx) * long(mark->ny) != long(m->VertexCount())) return std::nullopt;
    Terrain t;
    t.nx = mark->nx, t.ny = mark->ny, t.dx = mark->dx, t.dy = mark->dy, t.x0 = mark->x0, t.y0 = mark->y0;
    t.z.resize(size_t(t.nx) * size_t(t.ny));
    const bool dbl = m->HasDoublePrecisionVertices() && m->m_dV.Count() == m->m_V.Count();
    for (int k = 0; k < m->VertexCount(); ++k) t.z[size_t(k)] = dbl ? m->m_dV[k].z : double(m->m_V[k].z);
    ON_wString w;
    if (m->GetUserString(kPaintKey, w) && !w.IsEmpty()) {
        t.paint = paintFromRuns(narrow(w), size_t(t.cells()));
        ON_wString p;
        if (!t.paint.empty() && m->GetUserString(kPaletteKey, p)) {
            std::istringstream in(narrow(p));
            std::string c;
            while (std::getline(in, c, ';')) {
                int r = 0, gg = 0, b = 0;
                if (std::sscanf(c.c_str(), "%d,%d,%d", &r, &gg, &b) == 3) t.palette.push_back(ON_Color(r, gg, b));
            }
        }
        // A colour index with no palette entry is dropped.
        for (std::uint8_t& v : t.paint)
            if (v > t.palette.size()) v = 0;
    }
    return t;
}

bool isTerrain(const ON_Geometry& g)
{
    const auto* m = ON_Mesh::Cast(&g);
    const auto mark = m ? markOf(g) : std::nullopt;
    return mark && long(mark->nx) * long(mark->ny) == long(m->VertexCount());
}

DisplayMesh terrainDisplayMesh(const ON_Mesh& m)
{
    DisplayMesh d;
    const int nv = m.VertexCount();
    d.vertices.resize(size_t(nv));
    d.normals.resize(size_t(nv));
    const bool dbl = m.HasDoublePrecisionVertices() && m.m_dV.Count() == nv;
    const bool normals = m.m_N.Count() == nv;
    for (int k = 0; k < nv; ++k) {
        d.vertices[size_t(k)] = dbl ? m.m_dV[k] : ON_3dPoint(m.m_V[k]);
        d.normals[size_t(k)] = normals ? ON_3dVector(m.m_N[k]) : ON_3dVector::ZAxis;
    }
    d.faces.resize(size_t(m.FaceCount()));
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& mf = m.m_F[f];
        d.faces[size_t(f)] = {mf.vi[0], mf.vi[1], mf.vi[2], mf.vi[3]};
    }
    return d;
}

std::vector<ON_3dPoint> terrainBorder(const ON_Mesh& m)
{
    const auto mark = markOf(m);
    std::vector<ON_3dPoint> out;
    if (!mark || long(mark->nx) * long(mark->ny) != long(m.VertexCount())) return out;
    const int nx = mark->nx, ny = mark->ny;
    auto at = [&](int i, int j) { return m.Vertex(j * nx + i); };
    for (int i = 0; i < nx; ++i) out.push_back(at(i, 0));
    for (int j = 1; j < ny; ++j) out.push_back(at(nx - 1, j));
    for (int i = nx - 2; i >= 0; --i) out.push_back(at(i, ny - 1));
    for (int j = ny - 2; j >= 0; --j) out.push_back(at(0, j));
    return out;
}

ON_Mesh plainTerrainMesh(const ON_Mesh& terrain)
{
    ON_Mesh m(terrain);
    m.SetUserString(kMarkKey, nullptr);
    m.SetUserString(kPaintKey, nullptr);
    m.SetUserString(kPaletteKey, nullptr);
    return m;
}

// ---------------------------------------------------------------- brushes

const char* terrainBrushName(TerrainBrush b)
{
    switch (b) {
    case TerrainBrush::Raise: return "Raise";
    case TerrainBrush::Lower: return "Lower";
    case TerrainBrush::Smooth: return "Smooth";
    case TerrainBrush::Flatten: return "Flatten";
    case TerrainBrush::Level: return "Level";
    case TerrainBrush::Noise: return "Noise";
    }
    return "Raise";
}

std::optional<TerrainBrush> terrainBrushNamed(const std::string& name)
{
    std::string n;
    for (char c : name) n += char(std::tolower(static_cast<unsigned char>(c)));
    for (TerrainBrush b : {TerrainBrush::Raise, TerrainBrush::Lower, TerrainBrush::Smooth, TerrainBrush::Flatten,
                           TerrainBrush::Level, TerrainBrush::Noise}) {
        std::string m;
        for (const char* p = terrainBrushName(b); *p; ++p) m += char(std::tolower(static_cast<unsigned char>(*p)));
        if (!n.empty() && m.rfind(n, 0) == 0) return b;
    }
    return std::nullopt;
}

double brushWeight(double d, double radius, double falloff)
{
    if (!(radius > 0) || d >= radius) return 0;
    const double core = radius * (1 - std::clamp(falloff, 0.0, 1.0));
    if (d <= core) return 1;
    const double s = (d - core) / (radius - core);
    return 0.5 * (1 + std::cos(ON_PI * s));
}

TerrainRange sculptDab(Terrain& t, const BrushSettings& s, double x, double y, double target, bool reverse)
{
    const double r = s.radius;
    const TerrainRange range = around(t, x, y, r);
    if (range.empty() || !(r > 0)) return {};
    const double strength = std::clamp(s.strength, 0.0, 1.0);
    TerrainBrush kind = s.kind;
    if (reverse && kind == TerrainBrush::Raise) kind = TerrainBrush::Lower;
    else if (reverse && kind == TerrainBrush::Lower) kind = TerrainBrush::Raise;
    const double lift = strength * r * 0.04;  // a dab's rise at the middle
    // Smooth: the heights round the brush as they were before this dab.
    std::vector<double> before;
    TerrainRange src;
    if (kind == TerrainBrush::Smooth) {
        src = clampRange(t, range.i0 - 1, range.j0 - 1, range.i1 + 1, range.j1 + 1);
        before.reserve(size_t(src.i1 - src.i0 + 1) * size_t(src.j1 - src.j0 + 1));
        for (int j = src.j0; j <= src.j1; ++j)
            for (int i = src.i0; i <= src.i1; ++i) before.push_back(t.at(i, j));
    }
    const int sw = src.i1 - src.i0 + 1;
    auto old = [&](int i, int j) { return before[size_t(j - src.j0) * size_t(sw) + size_t(i - src.i0)]; };
    const double wave = std::max(r / 3, 2 * std::min(t.dx, t.dy));
    TerrainRange changed;
    for (int j = range.j0; j <= range.j1; ++j)
        for (int i = range.i0; i <= range.i1; ++i) {
            const double px = t.x0 + i * t.dx, py = t.y0 + j * t.dy;
            const double w = brushWeight(std::hypot(px - x, py - y), r, s.falloff);
            if (w <= 0) continue;
            double& h = t.at(i, j);
            const double was = h;
            switch (kind) {
            case TerrainBrush::Raise: h += lift * w; break;
            case TerrainBrush::Lower: h -= lift * w; break;
            case TerrainBrush::Smooth: {
                double sum = 0;
                int n = 0;
                for (int b = std::max(0, j - 1); b <= std::min(t.ny - 1, j + 1); ++b)
                    for (int a = std::max(0, i - 1); a <= std::min(t.nx - 1, i + 1); ++a) sum += old(a, b), ++n;
                const double avg = sum / n;
                h = old(i, j) + (reverse ? -1 : 1) * strength * w * (avg - old(i, j));
                break;
            }
            case TerrainBrush::Flatten: h += strength * w * (target - h); break;
            case TerrainBrush::Level: h += strength * w * (s.level - h); break;
            case TerrainBrush::Noise: h += (reverse ? -1 : 1) * lift * 1.25 * w * valueNoise(px / wave, py / wave); break;
            }
            if (h != was) changed.add({i, j, i, j});
        }
    return changed;
}

TerrainRange sculptStroke(Terrain& t, const BrushSettings& s, const ON_2dPoint& from, const ON_2dPoint& to, double target,
                          bool reverse)
{
    const double gap = std::max(s.radius * 0.25, 0.5 * std::min(t.dx, t.dy));
    const int n = std::max(1, int(std::ceil(from.DistanceTo(to) / gap)));
    TerrainRange changed;
    for (int k = 1; k <= n; ++k) {
        const ON_2dPoint p = from + (to - from) * (double(k) / n);
        changed.add(sculptDab(t, s, p.x, p.y, target, reverse));
    }
    return changed;
}

// ---------------------------------------------------------------- paint

const std::vector<TerrainPaintColour>& terrainPaintColours()
{
    static const std::vector<TerrainPaintColour> colours = {
        {"Grass", ON_Color(104, 158, 68)},
        {"Soil", ON_Color(164, 128, 84)},
        {"Road", ON_Color(128, 128, 128)},
        {"Water", ON_Color(70, 132, 206)},
    };
    return colours;
}

TerrainRange paintDab(Terrain& t, double x, double y, double radius, std::uint8_t index)
{
    if (!t.valid() || !(radius > 0)) return {};
    const int cw = t.nx - 1, ch = t.ny - 1;
    if (t.paint.empty()) {
        if (index == 0) return {};
        t.paint.assign(size_t(cw) * size_t(ch), 0);
    }
    const int ci0 = std::max(0, int(std::floor((x - radius - t.x0) / t.dx))), ci1 = std::min(cw - 1, int(std::ceil((x + radius - t.x0) / t.dx)));
    const int cj0 = std::max(0, int(std::floor((y - radius - t.y0) / t.dy))), cj1 = std::min(ch - 1, int(std::ceil((y + radius - t.y0) / t.dy)));
    TerrainRange changed;
    for (int cj = cj0; cj <= cj1; ++cj)
        for (int ci = ci0; ci <= ci1; ++ci) {
            const double cx = t.x0 + (ci + 0.5) * t.dx, cy = t.y0 + (cj + 0.5) * t.dy;
            if (std::hypot(cx - x, cy - y) > radius) continue;
            std::uint8_t& v = t.paint[size_t(cj) * size_t(cw) + size_t(ci)];
            if (v == index) continue;
            v = index;
            changed.add({ci, cj, ci + 1, cj + 1});
        }
    return changed;
}

TerrainRange paintStroke(Terrain& t, const ON_2dPoint& from, const ON_2dPoint& to, double radius, std::uint8_t index)
{
    const double gap = std::max(radius * 0.25, 0.5 * std::min(t.dx, t.dy));
    const int n = std::max(1, int(std::ceil(from.DistanceTo(to) / gap)));
    TerrainRange changed;
    for (int k = 1; k <= n; ++k) {
        const ON_2dPoint p = from + (to - from) * (double(k) / n);
        changed.add(paintDab(t, p.x, p.y, radius, index));
    }
    return changed;
}

std::vector<std::pair<ON_Color, std::shared_ptr<const ON_Geometry>>> terrainColourPieces(const std::shared_ptr<const ON_Geometry>& g)
{
    using Pieces = std::vector<std::pair<ON_Color, std::shared_ptr<const ON_Geometry>>>;
    static std::mutex lock;
    static std::map<const ON_Geometry*, std::pair<std::weak_ptr<const ON_Geometry>, Pieces>> cache;
    if (!g) return {};
    {
        std::lock_guard<std::mutex> l(lock);
        auto it = cache.find(g.get());
        if (it != cache.end() && it->second.first.lock() == g) return it->second.second;
    }
    Pieces pieces;
    const auto* mesh = ON_Mesh::Cast(g.get());
    ON_wString w;
    if (mesh && mesh->GetUserString(kPaintKey, w) && !w.IsEmpty()) {
        if (const auto t = terrainOf(*g); t && !t->paint.empty()) {
            const int cw = t->nx - 1, chh = t->ny - 1, nv = mesh->VertexCount();
            std::vector<int> remap(size_t(nv), -1);
            for (int k = 0; k <= int(t->palette.size()); ++k) {
                std::vector<int> cells;
                for (int c = 0; c < cw * chh; ++c)
                    if (t->paint[size_t(c)] == k) cells.push_back(c);
                if (cells.empty()) continue;
                auto piece = std::make_shared<ON_Mesh>(int(cells.size()), int(cells.size()) * 2, true, false);
                std::fill(remap.begin(), remap.end(), -1);
                for (int c : cells) {
                    const ON_MeshFace& f = mesh->m_F[c];
                    ON_MeshFace nf;
                    for (int q = 0; q < 4; ++q) {
                        int& r = remap[size_t(f.vi[q])];
                        if (r < 0) {
                            r = piece->m_V.Count();
                            piece->m_V.Append(mesh->m_V[f.vi[q]]);
                            piece->m_N.Append(mesh->m_N[f.vi[q]]);
                        }
                        nf.vi[q] = r;
                    }
                    piece->m_F.Append(nf);
                }
                pieces.emplace_back(k == 0 ? ON_Color::UnsetColor : t->palette[size_t(k - 1)], std::move(piece));
            }
        }
    }
    std::lock_guard<std::mutex> l(lock);
    for (auto e = cache.begin(); e != cache.end();) e = e->second.first.expired() ? cache.erase(e) : std::next(e);
    cache[g.get()] = {g, pieces};
    return pieces;
}

// ---------------------------------------------------------------- making terrains

std::optional<Terrain> terrainFromImage(const GrayImage& img, double x0, double y0, double width, double length, double low,
                                        double high, std::string* why)
{
    if (img.width < 2 || img.height < 2) {
        if (why) *why = "The picture needs at least 2 x 2 pixels.";
        return std::nullopt;
    }
    if (!(width > 0) || !(length > 0)) {
        if (why) *why = "The terrain needs some width and length.";
        return std::nullopt;
    }
    int nx = img.width, ny = img.height;
    const double cells = double(nx - 1) * double(ny - 1);
    if (cells > double(kTerrainMaxCells)) {  // fewer points than pixels
        const double k = std::sqrt(cells / double(kTerrainMaxCells));
        nx = std::max(2, int((img.width - 1) / k) + 1), ny = std::max(2, int((img.height - 1) / k) + 1);
        while (long(nx - 1) * long(ny - 1) > kTerrainMaxCells) --nx, --ny;
    }
    Terrain t;
    t.x0 = x0, t.y0 = y0, t.nx = nx, t.ny = ny, t.dx = width / (nx - 1), t.dy = length / (ny - 1);
    t.z.resize(size_t(nx) * size_t(ny));
    const bool exact = nx == img.width && ny == img.height;
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) {
            double v;
            if (exact) v = img.at(i, img.height - 1 - j);
            else {
                // Through the pixels' middles, the corners on the corner pixels.
                const double px = double(i) / (nx - 1) * (img.width - 1), py = double(j) / (ny - 1) * (img.height - 1);
                v = img.sample((px + 0.5) / img.width, (py + 0.5) / img.height);
            }
            t.at(i, j) = low + (high - low) * std::clamp(v, 0.0, 1.0);
        }
    return t;
}

std::vector<ON_3dPoint> curveSamples(const std::vector<const ON_Curve*>& curves, double spacing)
{
    std::vector<ON_3dPoint> out;
    for (const ON_Curve* c : curves)
        if (c) {
            auto s = sampleCurve(*c, spacing);
            out.insert(out.end(), s.begin(), s.end());
        }
    return out;
}

std::optional<Terrain> terrainFromSamples(const std::vector<ON_3dPoint>& points, double cell, std::string* why)
{
    if (points.size() < 3) {
        if (why) *why = "At least 3 points are needed.";
        return std::nullopt;
    }
    ON_BoundingBox box;
    for (const ON_3dPoint& p : points) box.Set(p, true);
    const auto grid = terrainGrid(box.m_max.x - box.m_min.x, box.m_max.y - box.m_min.y, cell, why);
    if (!grid) {
        if (why && (box.m_max.x - box.m_min.x <= 0 || box.m_max.y - box.m_min.y <= 0))
            *why = "The input lies along a line seen from above; it needs to spread over an area.";
        return std::nullopt;
    }
    Terrain t = flatTerrain(box.m_min.x, box.m_min.y, *grid, std::numeric_limits<double>::quiet_NaN());
    // Points closer than a quarter cell taken once.
    const double tol = 0.25 * std::min(t.dx, t.dy);
    std::map<std::pair<long, long>, int> seen;
    std::vector<ON_2dPoint> flat;
    std::vector<double> heights;
    for (const ON_3dPoint& p : points) {
        const auto key = std::make_pair(long(std::floor(p.x / tol)), long(std::floor(p.y / tol)));
        if (!seen.emplace(key, int(flat.size())).second) continue;
        // Nudged by a hair (a fixed pattern), so points on one circle or line do not leave the triangulation undecided.
        const double h = 1e-4 * tol;
        const size_t k = flat.size();
        flat.emplace_back(p.x + h * std::sin(double(k) * 12.9898), p.y + h * std::sin(double(k) * 78.233));
        heights.push_back(p.z);
    }
    std::vector<int> used;
    const auto tris = delaunayTriangles(flat, &used);
    if (tris.empty()) {
        if (why) *why = "The input lies along a line seen from above; it needs to spread over an area.";
        return std::nullopt;
    }
    for (const auto& tri : tris) {
        const ON_2dPoint a = flat[size_t(tri[0])], b = flat[size_t(tri[1])], c = flat[size_t(tri[2])];
        const double den = (b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y);
        if (std::abs(den) < 1e-18) continue;
        const double ha = heights[size_t(tri[0])], hb = heights[size_t(tri[1])], hc = heights[size_t(tri[2])];
        const int i0 = std::max(0, int(std::floor((std::min({a.x, b.x, c.x}) - t.x0) / t.dx)));
        const int i1 = std::min(t.nx - 1, int(std::ceil((std::max({a.x, b.x, c.x}) - t.x0) / t.dx)));
        const int j0 = std::max(0, int(std::floor((std::min({a.y, b.y, c.y}) - t.y0) / t.dy)));
        const int j1 = std::min(t.ny - 1, int(std::ceil((std::max({a.y, b.y, c.y}) - t.y0) / t.dy)));
        const double eps = 1e-4;  // a little outside counts (the points were nudged by a hair)
        for (int j = j0; j <= j1; ++j)
            for (int i = i0; i <= i1; ++i) {
                const double x = t.x0 + i * t.dx, y = t.y0 + j * t.dy;
                const double l1 = ((b.y - c.y) * (x - c.x) + (c.x - b.x) * (y - c.y)) / den;
                const double l2 = ((c.y - a.y) * (x - c.x) + (a.x - c.x) * (y - c.y)) / den;
                const double l3 = 1 - l1 - l2;
                if (l1 < -eps || l2 < -eps || l3 < -eps) continue;
                t.at(i, j) = l1 * ha + l2 * hb + l3 * hc;
            }
    }
    // Grid points outside every triangle (inside the extent, outside the points' hull) take the height of the nearest
    // place on the hull. Card 77M: the nearest grid point's, as before, carried each small step of the grid along the hull
    // out to the border, which came out ragged where the hull was level.
    std::map<std::pair<int, int>, int> sides;  // an edge and how many triangles have it
    for (const auto& tri : tris)
        for (int k = 0; k < 3; ++k) {
            const int a = tri[size_t(k)], b = tri[size_t((k + 1) % 3)];
            ++sides[{std::min(a, b), std::max(a, b)}];
        }
    std::vector<std::pair<int, int>> rim;
    std::vector<std::vector<int>> rimAt(flat.size());  // the rim's edges at a point
    for (const auto& [e, n] : sides)
        if (n == 1) {
            rimAt[size_t(e.first)].push_back(int(rim.size()));
            rimAt[size_t(e.second)].push_back(int(rim.size()));
            rim.push_back(e);
        }
    std::deque<size_t> queue;
    for (size_t k = 0; k < t.z.size(); ++k)
        if (!std::isnan(t.z[k])) queue.push_back(k);
    if (queue.empty() || rim.empty()) {
        if (why) *why = "No heights could be found for the grid.";
        return std::nullopt;
    }
    auto toRim = [&](size_t e, double x, double y, double& h) {
        const ON_2dPoint a = flat[size_t(rim[e].first)], b = flat[size_t(rim[e].second)];
        const ON_2dVector d = b - a;
        const double l2 = d * d, u = l2 > 0 ? std::clamp(((x - a.x) * d.x + (y - a.y) * d.y) / l2, 0.0, 1.0) : 0.0;
        h = (1 - u) * heights[size_t(rim[e].first)] + u * heights[size_t(rim[e].second)];
        const double ex = a.x + u * d.x - x, ey = a.y + u * d.y - y;
        return ex * ex + ey * ey;
    };
    // Outwards from the hull, each point starting from the edge of the one it was reached from and going along the rim
    // while that brings it nearer; the first ones look at every edge.
    std::vector<int> edgeOf(t.z.size(), -1);
    while (!queue.empty()) {
        const size_t k = queue.front();
        queue.pop_front();
        const int i = int(k % size_t(t.nx)), j = int(k / size_t(t.nx));
        const int nb[4][2] = {{i - 1, j}, {i + 1, j}, {i, j - 1}, {i, j + 1}};
        for (const auto& n : nb) {
            if (n[0] < 0 || n[1] < 0 || n[0] >= t.nx || n[1] >= t.ny) continue;
            const size_t at = t.index(n[0], n[1]);
            if (!std::isnan(t.z[at])) continue;
            const double x = t.x0 + n[0] * t.dx, y = t.y0 + n[1] * t.dy;
            double h = 0, hBest = 0, best = std::numeric_limits<double>::max();
            int e = edgeOf[k];
            if (e < 0)
                for (size_t r = 0; r < rim.size(); ++r) {
                    if (const double d = toRim(r, x, y, h); d < best) best = d, hBest = h, e = int(r);
                }
            else best = toRim(size_t(e), x, y, hBest);
            for (bool moved = true; moved;) {
                moved = false;
                for (int p : {rim[size_t(e)].first, rim[size_t(e)].second})
                    for (int r : rimAt[size_t(p)])
                        if (const double d = toRim(size_t(r), x, y, h); d < best) best = d, hBest = h, e = r, moved = true;
            }
            t.z[at] = hBest;
            edgeOf[at] = e;
            queue.push_back(at);
        }
    }
    return t;
}

// ---------------------------------------------------------------- TerrainFlatten

std::optional<TerrainRange> flattenToCurve(Terrain& t, const ON_Curve& c, const FlattenSettings& s, std::string* why)
{
    if (!t.valid()) return std::nullopt;
    const bool closed = s.width <= 0;
    if (closed && !c.IsClosed()) {
        if (why) *why = "An open curve needs a Width (a road along it).";
        return std::nullopt;
    }
    if (s.bySlope && !(s.slope > 0 && s.slope < 90)) {
        if (why) *why = "The slope is an angle between 0 and 90 degrees.";
        return std::nullopt;
    }
    const double cell = std::min(t.dx, t.dy);
    std::vector<ON_3dPoint> poly = sampleCurve(c, 0.5 * cell);
    if (poly.size() < 2) {
        if (why) *why = "The curve is too short.";
        return std::nullopt;
    }
    if (closed && poly.front().DistanceTo(poly.back()) > 1e-9) poly.push_back(poly.front());
    ON_BoundingBox cbox;
    for (const ON_3dPoint& p : poly) cbox.Set(p, true);
    const double half = closed ? 0 : 0.5 * s.width;
    const double tanS = s.bySlope ? std::tan(s.slope * ON_PI / 180) : 0;
    const double rise = std::max(t.highest(), cbox.m_max.z) - std::min(t.lowest(), cbox.m_min.z);
    const double margin = (s.bySlope ? rise / std::max(tanS, 1e-6) : std::max(0.0, s.blend)) + 2 * cell;
    const double reach = half + margin;  // the farthest a changed point can be from the curve
    // Segments in buckets, for the nearest one to each grid point.
    const double bucket = std::max(8 * cell, reach / 16);
    const double bx0 = cbox.m_min.x - reach - bucket, by0 = cbox.m_min.y - reach - bucket;
    const int bw = int(std::ceil((cbox.m_max.x + reach + bucket - bx0) / bucket)) + 1;
    const int bh = int(std::ceil((cbox.m_max.y + reach + bucket - by0) / bucket)) + 1;
    std::vector<std::vector<int>> buckets(size_t(bw) * size_t(bh));
    const int segs = int(poly.size()) - 1;
    for (int k = 0; k < segs; ++k) {
        const ON_3dPoint a = poly[size_t(k)], b = poly[size_t(k + 1)];
        const int u0 = int((std::min(a.x, b.x) - bx0) / bucket), u1 = int((std::max(a.x, b.x) - bx0) / bucket);
        const int v0 = int((std::min(a.y, b.y) - by0) / bucket), v1 = int((std::max(a.y, b.y) - by0) / bucket);
        for (int v = std::max(0, v0); v <= std::min(bh - 1, v1); ++v)
            for (int u = std::max(0, u0); u <= std::min(bw - 1, u1); ++u) buckets[size_t(v) * size_t(bw) + size_t(u)].push_back(k);
    }
    // The nearest place on the curve seen from above: how far, and the curve's height there.
    auto nearest = [&](double x, double y, double& dist, double& h) {
        const int u = int((x - bx0) / bucket), v = int((y - by0) / bucket);
        double best = std::numeric_limits<double>::max();
        const int rings = int(std::ceil(reach / bucket)) + 2;
        for (int r = 0; r <= rings; ++r) {
            if (best < (r - 1) * bucket) break;  // nothing nearer in rings further out
            for (int b = v - r; b <= v + r; ++b)
                for (int a = u - r; a <= u + r; ++a) {
                    if (std::max(std::abs(a - u), std::abs(b - v)) != r) continue;
                    if (a < 0 || b < 0 || a >= bw || b >= bh) continue;
                    for (int k : buckets[size_t(b) * size_t(bw) + size_t(a)]) {
                        const ON_3dPoint p = poly[size_t(k)], q = poly[size_t(k + 1)];
                        const double ex = q.x - p.x, ey = q.y - p.y, len2 = ex * ex + ey * ey;
                        double f = len2 > 0 ? ((x - p.x) * ex + (y - p.y) * ey) / len2 : 0;
                        f = std::clamp(f, 0.0, 1.0);
                        const double d = std::hypot(x - (p.x + f * ex), y - (p.y + f * ey));
                        if (d < best) best = d, h = p.z + f * (q.z - p.z);
                    }
                }
        }
        dist = best;
    };
    auto inside = [&](double x, double y) {  // winding number seen from above
        int wn = 0;
        for (int k = 0; k < segs; ++k) {
            const ON_3dPoint& a = poly[size_t(k)];
            const ON_3dPoint& b = poly[size_t(k + 1)];
            const double cross = (b.x - a.x) * (y - a.y) - (x - a.x) * (b.y - a.y);
            if (a.y <= y) {
                if (b.y > y && cross > 0) ++wn;
            } else if (b.y <= y && cross < 0) --wn;
        }
        return wn != 0;
    };
    const TerrainRange area = clampRange(t, int(std::floor((cbox.m_min.x - reach - t.x0) / t.dx)),
                                         int(std::floor((cbox.m_min.y - reach - t.y0) / t.dy)),
                                         int(std::ceil((cbox.m_max.x + reach - t.x0) / t.dx)),
                                         int(std::ceil((cbox.m_max.y + reach - t.y0) / t.dy)));
    TerrainRange changed;
    if (area.empty()) {
        if (why) *why = "The curve is not over the terrain.";
        return std::nullopt;
    }
    for (int j = area.j0; j <= area.j1; ++j)
        for (int i = area.i0; i <= area.i1; ++i) {
            const double x = t.x0 + i * t.dx, y = t.y0 + j * t.dy;
            double d = 0, h = 0;
            nearest(x, y, d, h);
            if (d == std::numeric_limits<double>::max()) continue;
            const bool in = closed ? inside(x, y) : d <= half;
            double& z = t.at(i, j);
            const double was = z;
            if (in) z = h;
            else {
                const double e = closed ? d : d - half;  // how far outside the flat part
                if (s.bySlope) z = std::clamp(z, h - e * tanS, h + e * tanS);
                else if (e < s.blend) {
                    double f = e / s.blend;
                    f = f * f * (3 - 2 * f);
                    z = h + (z - h) * f;
                }
            }
            if (z != was) changed.add({i, j, i, j});
        }
    if (changed.empty()) {
        if (why) *why = "Nothing on the terrain changed (the curve is not over it, or the ground already fits).";
        return std::nullopt;
    }
    return changed;
}

}  // namespace dn

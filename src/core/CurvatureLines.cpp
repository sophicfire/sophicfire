// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 52C: principal curvature lines. See CurvatureLines.h. Our own code.
#include "core/CurvatureLines.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <deque>
#include <unordered_map>

#include "core/SplitIso.h"

namespace dn {

namespace {

struct Frame {
    bool ok = false;
    ON_3dPoint p;
    ON_3dVector su, sv, n, d[2];
    double k[2] = {0, 0};
};

Frame frameAt(const ON_Surface& s, double u, double v)
{
    Frame f;
    ON_3dVector suu, suv, svv;
    if (!s.Ev2Der(u, v, f.p, f.su, f.sv, suu, suv, svv)) return f;
    f.n = ON_CrossProduct(f.su, f.sv);
    if (!f.n.Unitize()) return f;
    double gauss = 0, mean = 0, k1 = 0, k2 = 0;
    ON_3dVector K1, K2;
    if (!ON_EvPrincipalCurvatures(f.su, f.sv, suu, suv, svv, f.n, &gauss, &mean, &k1, &k2, K1, K2)) return f;
    if (k1 < k2) {
        std::swap(k1, k2);
        std::swap(K1, K2);
    }
    f.k[0] = k1, f.k[1] = k2;
    f.d[0] = K1, f.d[1] = K2;
    f.ok = f.d[0].Unitize() && f.d[1].Unitize();
    return f;
}

// The (du, dv) that moves along the 3D tangent t (least squares through the first fundamental form).
bool uvOf(const Frame& f, const ON_3dVector& t, double& du, double& dv)
{
    const double E = f.su * f.su, F = f.su * f.sv, G = f.sv * f.sv;
    const double a = t * f.su, b = t * f.sv;
    const double det = E * G - F * F;
    if (!(std::fabs(det) > 1e-300)) return false;
    du = (a * G - b * F) / det;
    dv = (b * E - a * F) / det;
    return std::isfinite(du) && std::isfinite(dv);
}

struct Hash {
    double cell = 1;
    struct Entry {
        ON_3dPoint p;
        int line;
    };
    std::unordered_map<long long, std::vector<Entry>> cells;
    static long long key(long long x, long long y, long long z) { return ((x & 0x1FFFFF) << 42) | ((y & 0x1FFFFF) << 21) | (z & 0x1FFFFF); }
    void add(const ON_3dPoint& p, int line)
    {
        cells[key(std::llround(std::floor(p.x / cell)), std::llround(std::floor(p.y / cell)), std::llround(std::floor(p.z / cell)))].push_back({p, line});
    }
    // The nearest point not of `skip`, within the cell size (else a large number).
    double nearest(const ON_3dPoint& p, int skip) const
    {
        const long long x = std::llround(std::floor(p.x / cell)), y = std::llround(std::floor(p.y / cell)), z = std::llround(std::floor(p.z / cell));
        double best = 1e300;
        for (long long i = -1; i <= 1; ++i)
            for (long long j = -1; j <= 1; ++j)
                for (long long k = -1; k <= 1; ++k) {
                    const auto it = cells.find(key(x + i, y + j, z + k));
                    if (it == cells.end()) continue;
                    for (const Entry& e : it->second)
                        if (e.line != skip) best = std::min(best, e.p.DistanceTo(p));
                }
        return best;
    }
};

class Tracer {
public:
    Tracer(const ON_Surface& s, const CurvatureLineOptions& o, double size, double spacing)
        : m_s(s), m_o(o), m_size(size), m_spacing(spacing), m_h(spacing / 6), m_tau(o.umbilicShare)
    {
        m_du = s.Domain(0);
        m_dv = s.Domain(1);
        m_closed[0] = s.IsClosed(0);
        m_closed[1] = s.IsClosed(1);
        for (int f = 0; f < 2; ++f) m_hash[f].cell = spacing;
    }
    bool umbilicAt(const Frame& f) const { return !f.ok || std::fabs(f.k[0] - f.k[1]) * m_size < m_tau; }
    bool inside(double u, double v) const { return !m_o.inside || m_o.inside(u, v); }
    // Wraps a closed direction; false when (u, v) left the domain.
    bool domain(double& u, double& v) const
    {
        auto fix = [](double& x, const ON_Interval& d, bool closed) {
            if (closed) {
                const double L = d.Length();
                while (x < d.Min()) x += L;
                while (x > d.Max()) x -= L;
                return true;
            }
            return x >= d.Min() - 1e-12 && x <= d.Max() + 1e-12;
        };
        return fix(u, m_du, m_closed[0]) && fix(v, m_dv, m_closed[1]);
    }
    // One midpoint step of length h along family `fam`, keeping on the side of `prev`.
    bool step(double& u, double& v, int fam, ON_3dVector& prev, double h) const
    {
        const Frame f0 = frameAt(m_s, u, v);
        if (!f0.ok) return false;
        ON_3dVector t0 = f0.d[fam ^ m_swap];
        if (prev.IsValid() && t0 * prev < 0) t0 = -t0;
        double du = 0, dv = 0;
        if (!uvOf(f0, t0, du, dv)) return false;
        double um = u + 0.5 * h * du, vm = v + 0.5 * h * dv;
        if (!domain(um, vm)) {
            um = std::clamp(um, m_du.Min(), m_du.Max());
            vm = std::clamp(vm, m_dv.Min(), m_dv.Max());
        }
        const Frame f1 = frameAt(m_s, um, vm);
        if (!f1.ok) return false;
        ON_3dVector t1 = f1.d[fam ^ m_swap];
        if (t1 * t0 < 0) t1 = -t1;
        if (!uvOf(f1, t1, du, dv)) return false;
        u += h * du, v += h * dv;
        prev = t1;
        return true;
    }
    // A line of family `fam` from (u, v) both ways; empty when it is too short.
    CurvatureLine trace(double u0, double v0, int fam, int id) const
    {
        std::vector<ON_2dPoint> halves[2];
        bool closedLoop = false;
        const Frame start = frameAt(m_s, u0, v0);
        if (!start.ok) return {};
        const int maxSteps = int(6 * m_size / m_h) + 10;
        for (int side = 0; side < 2 && !closedLoop; ++side) {
            double u = u0, v = v0;
            ON_3dVector prev = side == 0 ? start.d[fam ^ m_swap] : -start.d[fam ^ m_swap];
            for (int i = 0; i < maxSteps; ++i) {
                double nu = u, nv = v;
                if (!step(nu, nv, fam, prev, m_h)) break;
                bool out = !domain(nu, nv);
                if (out) {
                    // Up to the edge of the domain.
                    nu = std::clamp(nu, m_du.Min(), m_du.Max());
                    nv = std::clamp(nv, m_dv.Min(), m_dv.Max());
                }
                if (!inside(nu, nv)) break;
                const Frame f = frameAt(m_s, nu, nv);
                if (umbilicAt(f)) break;
                if (m_hash[fam].nearest(f.p, id) < 0.5 * m_spacing) break;
                halves[side].push_back(ON_2dPoint(nu, nv));
                u = nu, v = nv;
                if (out) break;
                if (i > 12 && f.p.DistanceTo(start.p) < 0.8 * m_h) {
                    closedLoop = true;
                    break;
                }
            }
        }
        std::vector<ON_2dPoint> uv(halves[1].rbegin(), halves[1].rend());
        uv.push_back(ON_2dPoint(u0, v0));
        uv.insert(uv.end(), halves[0].begin(), halves[0].end());
        if (closedLoop) uv.push_back(ON_2dPoint(u0, v0));
        CurvatureLine line;
        line.family = fam;
        for (const ON_2dPoint& q : uv) {
            const Frame f = frameAt(m_s, q.x, q.y);
            line.points.Append(f.ok ? f.p : m_s.PointAt(q.x, q.y));
            line.uv.push_back(q);
            line.normals.push_back(f.n);
        }
        if (line.points.Count() < 2 || line.points.Length() < 0.5 * m_spacing) return {};
        return line;
    }
    // Walks `dist` along family `fam` (sign: which way), small steps; false when it leaves the form.
    bool walk(double& u, double& v, int fam, int sign, double dist) const
    {
        const Frame f = frameAt(m_s, u, v);
        if (!f.ok) return false;
        ON_3dVector prev = sign > 0 ? f.d[fam ^ m_swap] : -f.d[fam ^ m_swap];
        const int n = 4;
        for (int i = 0; i < n; ++i) {
            if (!step(u, v, fam, prev, dist / n)) return false;
            if (!domain(u, v) || !inside(u, v)) return false;
        }
        return true;
    }
    bool seedOk(double u, double v, int fam) const
    {
        if (!inside(u, v)) return false;
        const Frame f = frameAt(m_s, u, v);
        if (umbilicAt(f)) return false;
        return m_hash[fam].nearest(f.p, -1) >= 0.9 * m_spacing;
    }
    void add(const CurvatureLine& l, int id)
    {
        for (int i = 0; i < l.points.Count(); ++i) m_hash[l.family].add(l.points[i], id);
    }
    double h() const { return m_h; }

private:
    const ON_Surface& m_s;
    const CurvatureLineOptions& m_o;
    double m_size, m_spacing, m_h, m_tau;
    ON_Interval m_du, m_dv;
    bool m_closed[2] = {false, false};

public:
    int m_swap = 0;  // 1: the surface's normal faces the way it bends, so the algebraic smaller curvature bends most
    Hash m_hash[2];
};

// Equal-length parameters along a direction of the surface (at the middle of the other).
std::vector<double> evenParams(const ON_Surface& s, int dir, double spacing)
{
    const ON_Interval d = s.Domain(dir), o = s.Domain(1 - dir);
    const int n = 64;
    std::vector<double> t(n + 1), len(n + 1, 0);
    ON_3dPoint last;
    for (int i = 0; i <= n; ++i) {
        t[size_t(i)] = d.ParameterAt(double(i) / n);
        const ON_3dPoint p = dir == 0 ? s.PointAt(t[size_t(i)], o.Mid()) : s.PointAt(o.Mid(), t[size_t(i)]);
        if (i) len[size_t(i)] = len[size_t(i - 1)] + p.DistanceTo(last);
        last = p;
    }
    const int cells = std::max(1, int(std::lround(len.back() / std::max(spacing, 1e-12))));
    std::vector<double> out;
    for (int k = 0; k <= cells; ++k) {
        const double L = len.back() * k / cells;
        size_t i = size_t(std::upper_bound(len.begin(), len.end(), L) - len.begin());
        i = std::clamp<size_t>(i, 1, size_t(n));
        const double a = len[i - 1], b = len[i];
        const double w = b > a ? (L - a) / (b - a) : 0;
        out.push_back(t[i - 1] + w * (t[i] - t[i - 1]));
    }
    return out;
}

}  // namespace

bool principalAt(const ON_Surface& s, double u, double v, double& k1, double& k2, ON_3dVector& d1, ON_3dVector& d2, ON_3dPoint* p, ON_3dVector* n)
{
    const Frame f = frameAt(s, u, v);
    if (!f.ok) return false;
    k1 = f.k[0], k2 = f.k[1], d1 = f.d[0], d2 = f.d[1];
    if (p) *p = f.p;
    if (n) *n = f.n;
    return true;
}

CurvatureLinesResult curvatureLines(const ON_Surface& s, const CurvatureLineOptions& o)
{
    CurvatureLinesResult r;
    ON_BoundingBox box = s.BoundingBox();
    r.size = std::max(box.Diagonal().Length(), 1e-9);
    r.spacing = o.spacing > 0 ? o.spacing : r.size / 12;
    const ON_Interval du = s.Domain(0), dv = s.Domain(1);
    // ---- a sample grid: where it is umbilic or flat
    const int N = 40;
    struct Sample {
        double u = 0, v = 0, d = 0, m = 0;
        ON_3dPoint p;
        bool ok = false, umb = false, in = true;
    };
    std::vector<Sample> grid(size_t((N + 1) * (N + 1)));
    int total = 0, umbilic = 0, flat = 0;
    for (int i = 0; i <= N; ++i)
        for (int j = 0; j <= N; ++j) {
            Sample& g = grid[size_t(i * (N + 1) + j)];
            g.u = du.ParameterAt(std::clamp(double(i) / N, 0.002, 0.998));
            g.v = dv.ParameterAt(std::clamp(double(j) / N, 0.002, 0.998));
            g.in = !o.inside || o.inside(g.u, g.v);
            const Frame f = frameAt(s, g.u, g.v);
            g.ok = f.ok;
            g.p = f.ok ? f.p : s.PointAt(g.u, g.v);
            g.d = f.ok ? std::fabs(f.k[0] - f.k[1]) * r.size : 0;
            g.m = f.ok ? (std::fabs(f.k[0]) + std::fabs(f.k[1])) * r.size : 0;
            g.umb = !f.ok || g.d < o.umbilicShare;
            if (!g.in) continue;
            ++total;
            if (g.umb) ++umbilic;
            if (g.umb && g.m < o.umbilicShare) ++flat;
        }
    if (total == 0) return r;
    const bool wantMax = (o.families & 1) != 0, wantMin = (o.families & 2) != 0;
    if (umbilic > 0.85 * total) {
        // ---- no principal directions to follow: isoparametric lines instead
        r.umbilicSurface = true;
        r.flatSurface = flat > 0.85 * total;
        if (r.flatSurface) {
            r.notes.push_back("The surface is flat: it has no principal curvature directions; isoparametric lines are given instead.");
            r.notesZh.push_back("曲面是平的，没有主曲率方向；改给等参线。");
        } else {
            r.notes.push_back("The surface bends alike in every direction nearly everywhere (umbilic, like a sphere): any direction is a principal one; "
                              "isoparametric lines are given instead (on a surface of revolution these are its meridians and parallels).");
            r.notesZh.push_back("曲面几乎处处各方向弯得一样（脐点，像球面），任何方向都是主方向；改给等参线（旋转面上就是经线和纬线）。");
        }
        for (int dir = 0; dir < 2; ++dir) {
            if ((dir == 0 && !wantMax) || (dir == 1 && !wantMin)) continue;
            for (double t : evenParams(s, dir, r.spacing)) {
                CurvatureLine line;
                line.family = dir;
                line.iso = true;
                const ON_Interval along = s.Domain(1 - dir);
                const int n = 96;
                ON_Polyline run;
                std::vector<ON_2dPoint> uvs;
                std::vector<ON_3dVector> ns;
                auto flush = [&] {
                    if (run.Count() >= 2 && run.Length() > 1e-9) {
                        CurvatureLine piece = line;
                        piece.points = run;
                        piece.uv = uvs;
                        piece.normals = ns;
                        r.lines.push_back(std::move(piece));
                    }
                    run.Empty();
                    uvs.clear();
                    ns.clear();
                };
                for (int k = 0; k <= n; ++k) {
                    const double a = along.ParameterAt(double(k) / n);
                    const double u = dir == 0 ? t : a, v = dir == 0 ? a : t;
                    if (o.inside && !o.inside(u, v)) {
                        flush();
                        continue;
                    }
                    ON_3dPoint p;
                    ON_3dVector d1, d2, nn;
                    double k1, k2;
                    if (!principalAt(s, u, v, k1, k2, d1, d2, &p, &nn)) {
                        p = s.PointAt(u, v);
                        nn = s.NormalAt(u, v);
                    }
                    if (run.Count() && run[run.Count() - 1].DistanceTo(p) < 1e-12) continue;
                    run.Append(p);
                    uvs.push_back(ON_2dPoint(u, v));
                    ns.push_back(nn);
                }
                flush();
            }
        }
        return r;
    }
    // ---- umbilic patches: connected umbilic samples
    {
        std::vector<int> comp(grid.size(), -1);
        int nc = 0;
        for (size_t i = 0; i < grid.size(); ++i) {
            if (!grid[i].umb || !grid[i].in || comp[i] >= 0) continue;
            std::vector<size_t> stack{i}, members;
            comp[i] = nc;
            while (!stack.empty()) {
                const size_t c = stack.back();
                stack.pop_back();
                members.push_back(c);
                const int ci = int(c) / (N + 1), cj = int(c) % (N + 1);
                for (int a = -1; a <= 1; ++a)
                    for (int b = -1; b <= 1; ++b) {
                        const int ni = ci + a, nj = cj + b;
                        if (ni < 0 || nj < 0 || ni > N || nj > N) continue;
                        const size_t k = size_t(ni * (N + 1) + nj);
                        if (grid[k].umb && grid[k].in && comp[k] < 0) comp[k] = nc, stack.push_back(k);
                    }
            }
            ++nc;
            size_t best = members[0];
            for (size_t m : members)
                if (grid[m].d < grid[best].d) best = m;
            UmbilicPoint up;
            up.at = grid[best].p;
            up.uv = ON_2dPoint(grid[best].u, grid[best].v);
            up.flat = grid[best].m < o.umbilicShare;
            double rad = 0;
            for (size_t m : members) rad = std::max(rad, grid[m].p.DistanceTo(up.at));
            const double cellSize = r.size / N;
            up.radius = std::max(rad + 0.5 * cellSize, 0.75 * r.spacing);
            r.umbilics.push_back(up);
        }
        std::sort(r.umbilics.begin(), r.umbilics.end(), [](const UmbilicPoint& a, const UmbilicPoint& b) { return a.radius > b.radius; });
        // The same umbilic seen on both sides of a closed surface's seam: once.
        std::vector<UmbilicPoint> merged;
        for (const UmbilicPoint& u : r.umbilics) {
            bool dup = false;
            for (const UmbilicPoint& m : merged) dup = dup || m.at.DistanceTo(u.at) < std::max(m.radius, u.radius);
            if (!dup) merged.push_back(u);
        }
        r.umbilics = std::move(merged);
        for (const UmbilicPoint& u : r.umbilics) {
            char b[200], z[200];
            std::snprintf(b, sizeof b, "An %s near %.4g,%.4g,%.4g (radius about %.3g): the lines stop there.", u.flat ? "almost flat patch" : "umbilic",
                          u.at.x, u.at.y, u.at.z, u.radius);
            std::snprintf(z, sizeof z, "%s在 %.4g,%.4g,%.4g 附近（半径约 %.3g）：线在那里停下。", u.flat ? "近乎平的一块" : "脐点", u.at.x, u.at.y, u.at.z, u.radius);
            r.notes.push_back(b);
            r.notesZh.push_back(z);
        }
    }
    // ---- the lines
    Tracer tr(s, o, r.size, r.spacing);
    {
        // Family 0 is the direction the surface bends most: by size, whichever way its normal faces.
        double mean = 0;
        for (const Sample& g : grid)
            if (g.in && g.ok) {
                const Frame f = frameAt(s, g.u, g.v);
                if (f.ok) mean += f.k[0] + f.k[1];
            }
        tr.m_swap = mean < 0 ? 1 : 0;
    }
    std::deque<std::pair<ON_2dPoint, int>> seeds;
    {
        // The first seed: the most clearly directional sample, nearest the middle.
        double best = -1;
        size_t at = 0;
        for (size_t i = 0; i < grid.size(); ++i) {
            if (!grid[i].in || grid[i].umb) continue;
            const double cu = du.NormalizedParameterAt(grid[i].u) - 0.5, cv = dv.NormalizedParameterAt(grid[i].v) - 0.5;
            const double score = std::min(grid[i].d, 4 * o.umbilicShare) * (1.5 - std::sqrt(cu * cu + cv * cv));
            if (score > best) best = score, at = i;
        }
        if (best < 0) return r;
        if (wantMax) seeds.push_back({ON_2dPoint(grid[at].u, grid[at].v), 0});
        if (wantMin) seeds.push_back({ON_2dPoint(grid[at].u, grid[at].v), 1});
    }
    size_t fill = 0;  // the next grid sample tried as a seed once the queue is empty
    int id = 0;
    while (int(r.lines.size()) < o.maxLines) {
        if (seeds.empty()) {
            // Regions not reached from the first line (cut off by umbilics): seed from the grid.
            while (fill < 2 * grid.size() && seeds.empty()) {
                const size_t k = fill % grid.size();
                const int fam = fill < grid.size() ? 0 : 1;
                ++fill;
                if ((fam == 0 && !wantMax) || (fam == 1 && !wantMin)) continue;
                if (grid[k].in && !grid[k].umb && tr.seedOk(grid[k].u, grid[k].v, fam)) seeds.push_back({ON_2dPoint(grid[k].u, grid[k].v), fam});
            }
            if (seeds.empty()) break;
        }
        const auto [q, fam] = seeds.front();
        seeds.pop_front();
        if (!tr.seedOk(q.x, q.y, fam)) continue;
        CurvatureLine line = tr.trace(q.x, q.y, fam, id);
        if (line.points.Count() < 2) continue;
        tr.add(line, id);
        ++id;
        // New seeds: this family a spacing to either side; the other family through points along it.
        const int every = std::max(1, int(std::lround(r.spacing / tr.h())));
        for (size_t i = 0; i < line.uv.size(); i += size_t(every)) {
            for (int sign : {1, -1}) {
                double u = line.uv[i].x, v = line.uv[i].y;
                if (tr.walk(u, v, 1 - fam, sign, r.spacing)) seeds.push_back({ON_2dPoint(u, v), fam});
            }
            const int other = 1 - fam;
            if ((other == 0 && wantMax) || (other == 1 && wantMin)) seeds.push_back({line.uv[i], other});
        }
        r.lines.push_back(std::move(line));
    }
    if (int(r.lines.size()) >= o.maxLines) {
        r.notes.push_back("Stopped at " + std::to_string(o.maxLines) + " lines: give a larger spacing.");
        r.notesZh.push_back("到 " + std::to_string(o.maxLines) + " 条线停下了：请把间距调大。");
    }
    return r;
}

CurvatureLinesResult curvatureLines(const ON_Brep& b, const CurvatureLineOptions& o)
{
    CurvatureLinesResult all;
    const ON_BoundingBox box = b.BoundingBox();
    all.size = std::max(box.Diagonal().Length(), 1e-9);
    all.spacing = o.spacing > 0 ? o.spacing : all.size / 12;
    int umbilicFaces = 0, flatFaces = 0;
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        const ON_BrepFace& face = b.m_F[fi];
        const ON_Surface* s = face.SurfaceOf();
        if (!s) continue;
        CurvatureLineOptions fo = o;
        fo.spacing = all.spacing;
        const bool trimmed = !b.FaceIsSurface(fi);
        if (trimmed)
            fo.inside = [&face, outer = o.inside](double u, double v) { return insideTrims(face, u, v) && (!outer || outer(u, v)); };
        CurvatureLinesResult r = curvatureLines(*s, fo);
        if (r.umbilicSurface) ++umbilicFaces;
        if (r.flatSurface) ++flatFaces;
        for (CurvatureLine& l : r.lines) {
            if (face.m_bRev)
                for (ON_3dVector& n : l.normals) n = -n;
            all.lines.push_back(std::move(l));
        }
        for (const UmbilicPoint& u : r.umbilics) all.umbilics.push_back(u);
        if (b.m_F.Count() == 1) {
            all.notes = r.notes;
            all.notesZh = r.notesZh;
            all.umbilicSurface = r.umbilicSurface;
            all.flatSurface = r.flatSurface;
        }
    }
    if (b.m_F.Count() > 1) {
        all.umbilicSurface = umbilicFaces == b.m_F.Count();
        all.flatSurface = flatFaces == b.m_F.Count();
        if (umbilicFaces) {
            all.notes.push_back(std::to_string(umbilicFaces) + " of " + std::to_string(b.m_F.Count()) +
                                " faces bend alike every way (or are flat): isoparametric lines on them instead.");
            all.notesZh.push_back(std::to_string(b.m_F.Count()) + " 个面里有 " + std::to_string(umbilicFaces) + " 个各方向弯得一样（或者是平的）：那些面上改给等参线。");
        }
        if (!all.umbilics.empty()) {
            all.notes.push_back(std::to_string(all.umbilics.size()) + " umbilic point(s): the lines stop there.");
            all.notesZh.push_back(std::to_string(all.umbilics.size()) + " 个脐点：线在那里停下。");
        }
    }
    return all;
}

}  // namespace dn

// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72H part 3: agents (a flock, trail-following crawlers on a mesh, edge bundling). See Generative.h. Our own code
// after Reynolds 1987 (boids), Jones 2010 (trail-following agents) and Holten & van Wijk 2009 (edge bundling).
#include <algorithm>
#include "core/SameRandom.h"
#include <cmath>
#include <random>
#include <unordered_map>

#include "core/VoxelField.h"
#include "core/nodes/Generative.h"

namespace dn::nodes::gen {

namespace {

constexpr double kPi = ON_PI;

ON_3dVector unitOr0(const ON_3dVector& v)
{
    const double l = v.Length();
    return l > 1e-300 ? v / l : ON_3dVector(0, 0, 0);
}

ON_3dVector tangent(const ON_3dVector& v, const ON_3dVector& n) { return v - (v * n) * n; }

// Random points on triangles, by area.
std::vector<std::pair<ON_3dPoint, int>> pointsByArea(const std::vector<Triangle3>& tris, int count, std::mt19937& rng)
{
    std::vector<double> area;
    for (const auto& t : tris) area.push_back(0.5 * ON_CrossProduct(t[1] - t[0], t[2] - t[0]).Length() + 1e-300);
    std::discrete_distribution<int> pick(area.begin(), area.end());
    dn::UniformReal u(0, 1);
    std::vector<std::pair<ON_3dPoint, int>> out;
    for (int i = 0; i < count; ++i) {
        const int t = pick(rng);
        double a = u(rng), b = u(rng);
        if (a + b > 1) a = 1 - a, b = 1 - b;
        const auto& T = tris[size_t(t)];
        out.push_back({T[0] + a * (T[1] - T[0]) + b * (T[2] - T[0]), t});
    }
    return out;
}

// A sparse grid of cells `h` across.
struct CellHash {
    double h = 1;
    static long long key(long x, long y, long z) { return ((long long)(x & 0x1fffff) << 42) | ((long long)(y & 0x1fffff) << 21) | (long long)(z & 0x1fffff); }
    long long keyOf(const ON_3dPoint& p) const { return key(long(std::floor(p.x / h)), long(std::floor(p.y / h)), long(std::floor(p.z / h))); }
};

}  // namespace

ON_3dPoint AgentSurface::nearest(const ON_3dPoint& p, ON_3dVector* normal) const
{
    const TriangleTree::Nearest n = tree->nearest(p);
    if (normal) *normal = n.triangle >= 0 ? tree->normal(n.triangle) : ON_3dVector(0, 0, 1);
    return n.triangle >= 0 ? n.point : p;
}

AgentSurface agentSurface(const ON_Mesh& m)
{
    AgentSurface s;
    s.tree = std::make_shared<TriangleTree>(trianglesOfMeshes({&m}));
    if (s.tree->empty()) s.tree.reset();
    else s.size = s.tree->box().Diagonal().Length();
    return s;
}

// ---------------------------------------------------------------- flock

std::vector<ON_Polyline> flock(const FlockOptions& o, std::vector<ON_3dVector>* headings)
{
    const int n = std::clamp(o.count, 1, 20000);
    std::mt19937 rng(o.seed ? o.seed : 1u);
    dn::UniformReal u(-0.5, 0.5);
    std::vector<ON_3dPoint> p(static_cast<size_t>(n));
    std::vector<ON_3dVector> v(static_cast<size_t>(n));
    const double speed = o.speed > 0 ? o.speed : 0.3, radius = o.radius > 0 ? o.radius : 2;
    if (o.surface && o.surface->valid()) {
        const auto starts = pointsByArea(o.surface->tree->triangles(), n, rng);
        for (int i = 0; i < n; ++i) {
            p[size_t(i)] = starts[size_t(i)].first;
            const ON_3dVector nr = o.surface->tree->normal(starts[size_t(i)].second);
            ON_3dVector d{u(rng), u(rng), u(rng)};
            d = unitOr0(tangent(d, nr));
            if (d.IsZero()) d.PerpendicularTo(nr), d.Unitize();
            v[size_t(i)] = d * speed;
        }
    } else {
        for (int i = 0; i < n; ++i) {
            for (int tries = 0; tries < 50; ++tries) {
                p[size_t(i)] = o.centre + o.size * ON_3dVector{u(rng), u(rng), u(rng)};
                if (!o.bounds || o.bounds->winding(p[size_t(i)]) > 0.5) break;
            }
            v[size_t(i)] = unitOr0(ON_3dVector{u(rng), u(rng), u(rng)}) * speed;
        }
    }
    std::vector<ON_Polyline> trails(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) trails[size_t(i)].Append(p[size_t(i)]);
    CellHash H{radius};
    std::unordered_map<long long, std::vector<int>> grid;
    std::vector<ON_3dPoint> np(static_cast<size_t>(n));
    std::vector<ON_3dVector> nv(static_cast<size_t>(n));
    for (int step = 0; step < o.steps; ++step) {
        if (o.stop && o.stop()) break;
        grid.clear();
        for (int i = 0; i < n; ++i) grid[H.keyOf(p[size_t(i)])].push_back(i);
        for (int i = 0; i < n; ++i) {
            const ON_3dPoint& P = p[size_t(i)];
            ON_3dVector sep(0, 0, 0), ali(0, 0, 0), coh(0, 0, 0);
            int count = 0;
            const long cx = long(std::floor(P.x / radius)), cy = long(std::floor(P.y / radius)), cz = long(std::floor(P.z / radius));
            for (long dx = -1; dx <= 1; ++dx)
                for (long dy = -1; dy <= 1; ++dy)
                    for (long dz = -1; dz <= 1; ++dz) {
                        auto it = grid.find(CellHash::key(cx + dx, cy + dy, cz + dz));
                        if (it == grid.end()) continue;
                        for (int j : it->second) {
                            if (j == i) continue;
                            const ON_3dVector d = P - p[size_t(j)];
                            const double l = d.Length();
                            if (l > radius || l <= 0) continue;
                            ++count;
                            ali += v[size_t(j)];
                            coh += ON_3dVector(p[size_t(j)]);
                            if (l < 0.5 * radius) sep += d / (l * l) * (0.5 * radius);
                        }
                    }
            ON_3dVector acc(0, 0, 0);
            if (count) {
                acc += o.separation * unitOr0(sep) * std::min(1.0, sep.Length());
                acc += o.alignment * unitOr0(ali / count - v[size_t(i)]);
                acc += o.cohesion * unitOr0(ON_3dPoint(coh / count) - P);
            }
            if (!o.attractors.empty()) {
                ON_3dPoint best = o.attractors[0];
                for (const ON_3dPoint& a : o.attractors)
                    if (a.DistanceTo(P) < best.DistanceTo(P)) best = a;
                acc += o.attraction * unitOr0(best - P);
            }
            if (o.bounds) {
                const TriangleTree::Nearest nn = o.bounds->nearest(P);
                const bool inside = o.bounds->winding(P) > 0.5;
                if (!inside) acc += 3 * unitOr0(nn.point - P);
                else if (nn.distance < radius) acc += 2 * (1 - nn.distance / radius) * unitOr0(P - nn.point);
            } else if (!(o.surface && o.surface->valid())) {
                const double d = P.DistanceTo(o.centre);
                if (d > o.size) acc += 2 * (d / o.size - 1) * unitOr0(o.centre - P);
            }
            ON_3dVector vel = v[size_t(i)] + 0.25 * speed * acc;
            ON_3dPoint to;
            if (o.surface && o.surface->valid()) {
                ON_3dVector nr;
                o.surface->nearest(P, &nr);
                vel = tangent(vel, nr);
                vel = unitOr0(vel) * speed;
                to = o.surface->nearest(P + vel, &nr);
                vel = unitOr0(tangent(vel, nr)) * speed;
                if (to.DistanceTo(P) < 0.2 * speed) vel = -vel;  // at an open edge: turn back
            } else {
                vel = unitOr0(vel) * speed;
                to = P + vel;
            }
            np[size_t(i)] = to;
            nv[size_t(i)] = vel;
        }
        p.swap(np);
        v.swap(nv);
        for (int i = 0; i < n; ++i) trails[size_t(i)].Append(p[size_t(i)]);
    }
    if (headings) *headings = v;
    return trails;
}

// ---------------------------------------------------------------- crawlers

CrawlResult crawl(const PolyMesh& pm, const CrawlOptions& o)
{
    CrawlResult r;
    const ON_Mesh mesh = meshFromPoly(pm);
    AgentSurface S = agentSurface(mesh);
    if (!S.valid()) return r;
    const int n = std::clamp(o.count, 1, 20000);
    const double step = o.stepLength > 0 ? o.stepLength : 0.01 * S.size;
    std::mt19937 rng(o.seed ? o.seed : 1u);
    dn::UniformReal u(-1, 1);
    struct Agent {
        ON_3dPoint p;
        ON_3dVector h, n;
    };
    std::vector<Agent> ag;
    if (!o.starts.empty()) {
        for (int i = 0; i < n; ++i) {
            Agent a;
            a.p = S.nearest(o.starts[size_t(i) % o.starts.size()], &a.n);
            ag.push_back(a);
        }
    } else {
        for (const auto& [q, t] : pointsByArea(S.tree->triangles(), n, rng)) ag.push_back({q, {}, S.tree->normal(t)});
    }
    for (Agent& a : ag) {
        ON_3dVector d{u(rng), u(rng), u(rng)};
        d = unitOr0(tangent(d, a.n));
        if (d.IsZero()) d.PerpendicularTo(a.n), d.Unitize();
        a.h = d;
    }
    CellHash H{std::max(step, 1e-9)};
    std::unordered_map<long long, float> trail;
    auto read = [&](const ON_3dPoint& q) {
        auto it = trail.find(H.keyOf(q));
        return it == trail.end() ? 0.0 : double(it->second);
    };
    auto lay = [&](const ON_3dPoint& q) {
        const long cx = long(std::floor(q.x / H.h)), cy = long(std::floor(q.y / H.h)), cz = long(std::floor(q.z / H.h));
        for (long dx = -1; dx <= 1; ++dx)
            for (long dy = -1; dy <= 1; ++dy)
                for (long dz = -1; dz <= 1; ++dz) {
                    const int far = std::abs(int(dx)) + std::abs(int(dy)) + std::abs(int(dz));
                    trail[CellHash::key(cx + dx, cy + dy, cz + dz)] += float(o.deposit * (far == 0 ? 1.0 : far == 1 ? 0.3 : far == 2 ? 0.1 : 0.04));
                }
    };
    std::vector<ON_Polyline> cur(ag.size());
    for (size_t i = 0; i < ag.size(); ++i) cur[i].Append(ag[i].p);
    const double sa = o.sensorAngle * kPi / 180, ta = o.turnAngle * kPi / 180, wa = o.wander * kPi / 180;
    const double sd = o.sensorDistance > 0 ? o.sensorDistance : 4 * step;
    dn::UniformInt coin(0, 1);
    for (int s = 0; s < o.steps; ++s) {
        if (o.stop && o.stop()) break;
        for (size_t i = 0; i < ag.size(); ++i) {
            Agent& a = ag[i];
            auto turned = [&](double ang) {
                ON_3dVector d = a.h;
                d.Rotate(ang, a.n);
                return d;
            };
            double turn = 0;
            if (o.follow == CrawlFollow::Trail) {
                const double L = read(S.nearest(a.p + turned(sa) * sd)), C = read(S.nearest(a.p + a.h * sd)), R = read(S.nearest(a.p + turned(-sa) * sd));
                if (C >= L && C >= R) turn = 0;
                else if (C < L && C < R) turn = coin(rng) ? ta : -ta;
                else if (L > R) turn = ta;
                else turn = -ta;
            } else if (o.follow == CrawlFollow::Slope) {
                const ON_3dVector want = unitOr0(tangent(o.down, a.n));
                if (!want.IsZero()) {
                    const double side = ON_CrossProduct(a.h, want) * a.n, ahead = a.h * want;
                    const double ang = std::atan2(side, ahead);
                    turn = std::clamp(ang, -ta, ta);
                }
            }
            turn += wa * u(rng) * (o.follow == CrawlFollow::Wander ? 1.0 : 0.5);
            a.h = turned(turn);
            ON_3dVector nn;
            const ON_3dPoint to = S.nearest(a.p + a.h * step, &nn);
            if (to.DistanceTo(a.p) < 0.25 * step) {
                a.h = turned(kPi * (0.75 + 0.5 * (u(rng) + 1) / 2));  // an open edge: turn about
                continue;
            }
            const double jump = to.DistanceTo(a.p);
            a.p = to;
            a.n = nn;
            ON_3dVector h = unitOr0(tangent(a.h, a.n));
            if (!h.IsZero()) a.h = h;
            if (jump > 3 * step) {
                if (cur[i].Count() >= 2) r.trails.push_back(cur[i]);
                cur[i].Empty();
            }
            cur[i].Append(a.p);
            lay(a.p);
        }
        if (o.decay > 0) {
            const float keep = float(std::clamp(1 - o.decay, 0.0, 1.0));
            for (auto it = trail.begin(); it != trail.end();) {
                it->second *= keep;
                if (it->second < 1e-4f) it = trail.erase(it);
                else ++it;
            }
        }
    }
    for (auto& c : cur)
        if (c.Count() >= 2) r.trails.push_back(c);
    double top = 0;
    for (const ON_3dPoint& q : pm.v) {
        r.density.push_back(read(q));
        top = std::max(top, r.density.back());
    }
    if (top > 0)
        for (double& d : r.density) d /= top;
    return r;
}

// ---------------------------------------------------------------- bundling

std::vector<ON_Polyline> bundle(const std::vector<ON_Polyline>& lines, const BundleOptions& o)
{
    const size_t E = lines.size();
    std::vector<ON_3dPoint> a(E), b(E);
    double mean = 0;
    for (size_t e = 0; e < E; ++e) {
        a[e] = lines[e][0], b[e] = lines[e][lines[e].Count() - 1];
        mean += a[e].DistanceTo(b[e]);
    }
    mean = E ? mean / double(E) : 1;
    if (!(mean > 0)) mean = 1;
    // Compatibility (angle, scale, position) of each pair.
    std::vector<std::vector<std::pair<int, bool>>> compat(E);  // other edge, flipped (runs the other way)
    for (size_t p = 0; p < E; ++p)
        for (size_t q = p + 1; q < E; ++q) {
            const ON_3dVector P = b[p] - a[p], Q = b[q] - a[q];
            const double lp = P.Length(), lq = Q.Length();
            if (lp <= 0 || lq <= 0) continue;
            const double cosA = (P * Q) / (lp * lq);
            const double ca = std::abs(cosA);
            const double lavg = (lp + lq) / 2;
            const double cs = 2 / (lavg / std::min(lp, lq) + std::max(lp, lq) / lavg);
            const ON_3dPoint mp = (a[p] + b[p]) / 2, mq = (a[q] + b[q]) / 2;
            const double cp = lavg / (lavg + mp.DistanceTo(mq));
            if (ca * cs * cp >= o.compatibility) {
                compat[p].push_back({int(q), cosA < 0});
                compat[q].push_back({int(p), cosA < 0});
            }
        }
    // Points along each line (ends kept apart).
    std::vector<std::vector<ON_3dPoint>> pts(E);
    for (size_t e = 0; e < E; ++e) pts[e] = {a[e], (a[e] + b[e]) / 2, b[e]};
    double S = o.step * mean;
    int I = std::max(1, o.iterations);
    for (int c = 0; c < std::max(1, o.cycles); ++c) {
        if (c > 0) {
            // Double the points.
            for (auto& L : pts) {
                std::vector<ON_3dPoint> m;
                for (size_t i = 0; i + 1 < L.size(); ++i) m.push_back(L[i]), m.push_back((L[i] + L[i + 1]) / 2);
                m.push_back(L.back());
                L.swap(m);
            }
            S /= 2;
            I = std::max(1, I * 2 / 3);
        }
        for (int it = 0; it < I; ++it) {
            if (o.stop && o.stop()) return {};
            std::vector<std::vector<ON_3dPoint>> next = pts;
            for (size_t e = 0; e < E; ++e) {
                const double le = a[e].DistanceTo(b[e]);
                const size_t m = pts[e].size();
                // Springs (against the line's spacing), and the pull of alike lines (a unit towards each, weaker further
                // off), averaged.
                const double ks = o.stiffness * double(m - 1) / std::max(le, 1e-12);
                const double reach = 0.2 * mean;
                for (size_t i = 1; i + 1 < m; ++i) {
                    const ON_3dPoint& x = pts[e][i];
                    ON_3dVector f = ks * ((pts[e][i - 1] - x) + (pts[e][i + 1] - x));
                    ON_3dVector pull(0, 0, 0);
                    for (const auto& [q, flip] : compat[e]) {
                        const ON_3dPoint& y = pts[size_t(q)][flip ? m - 1 - i : i];
                        const ON_3dVector d = y - x;
                        const double l = d.Length();
                        if (l > 1e-6 * mean) pull += d / l / (1 + l / reach);
                    }
                    if (!compat[e].empty()) f += pull / std::sqrt(double(compat[e].size()));
                    ON_3dVector mv = S * f;
                    if (mv.Length() > S) mv = mv / mv.Length() * S;
                    next[e][i] = x + mv;
                }
            }
            pts.swap(next);
        }
    }
    for (int s = 0; s < o.smooth; ++s)
        for (auto& L : pts) {
            std::vector<ON_3dPoint> m = L;
            for (size_t i = 1; i + 1 < L.size(); ++i) m[i] = L[i] * 0.5 + (L[i - 1] + L[i + 1]) * 0.25;
            L.swap(m);
        }
    std::vector<ON_Polyline> out;
    for (auto& L : pts) {
        ON_Polyline pl;
        for (const auto& q : L) pl.Append(q);
        out.push_back(pl);
    }
    return out;
}

}  // namespace dn::nodes::gen

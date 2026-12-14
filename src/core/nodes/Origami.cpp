// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72E (docs/commands/batch72_node_ecosystem.md, 72E 折纸和可展结构): crease patterns, their folding with the 72D
// goals solver, the usual tessellations and the making of folded things. See Origami.h.
#include "core/nodes/Origami.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <deque>
#include <functional>
#include <map>
#include <numeric>
#include <set>

#include "core/Tr.h"
#include "core/nodes/PhysicsGoals.h"

namespace dn::nodes::origami {

namespace ph = dn::nodes::physics;

namespace {

bool isCrease(Type t) { return t == Type::Mountain || t == Type::Valley || t == Type::Auto; }
int signOf(Type t) { return t == Type::Mountain ? 1 : t == Type::Valley ? -1 : 0; }

ON_3dVector newell(const std::vector<ON_3dPoint>& p)
{
    ON_3dVector n(0, 0, 0);
    for (size_t i = 0; i < p.size(); ++i) {
        const ON_3dPoint& a = p[i];
        const ON_3dPoint& b = p[(i + 1) % p.size()];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    return n;
}

double signedArea2d(const std::vector<ON_3dPoint>& p)
{
    double s = 0;
    for (size_t i = 0; i < p.size(); ++i) {
        const ON_3dPoint& a = p[i];
        const ON_3dPoint& b = p[(i + 1) % p.size()];
        s += a.x * b.y - b.x * a.y;
    }
    return s / 2;
}

// The vertex of face f that comes after v (counter-clockwise).
int after(const std::vector<int>& f, int v)
{
    for (size_t i = 0; i < f.size(); ++i)
        if (f[i] == v) return f[(i + 1) % f.size()];
    return -1;
}

// ---- 3 × 3 rotations (a vertex's closure)
struct M3 {
    double m[3][3];
};
M3 identity3()
{
    M3 r{};
    for (int i = 0; i < 3; ++i) r.m[i][i] = 1;
    return r;
}
M3 mul(const M3& a, const M3& b)
{
    M3 r{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            for (int k = 0; k < 3; ++k) r.m[i][j] += a.m[i][k] * b.m[k][j];
    return r;
}
// Right-handed turn by t about the unit axis u (Rodrigues).
M3 rot(const ON_3dVector& u, double t)
{
    const double c = std::cos(t), s = std::sin(t), C = 1 - c;
    M3 r{};
    r.m[0][0] = c + u.x * u.x * C, r.m[0][1] = u.x * u.y * C - u.z * s, r.m[0][2] = u.x * u.z * C + u.y * s;
    r.m[1][0] = u.y * u.x * C + u.z * s, r.m[1][1] = c + u.y * u.y * C, r.m[1][2] = u.y * u.z * C - u.x * s;
    r.m[2][0] = u.z * u.x * C - u.y * s, r.m[2][1] = u.z * u.y * C + u.x * s, r.m[2][2] = c + u.z * u.z * C;
    return r;
}

// Going round a vertex counter-clockwise, sector k to sector k+1 across crease k+1 turns by Rot(-u, ρ) (the edge runs
// into the vertex in sector k's order; the face on its right turns +ρ for a mountain). Closed when the product is I.
void closure(const std::vector<ON_3dVector>& u, const std::vector<double>& rho, double r[3])
{
    M3 m = identity3();
    for (size_t k = 0; k < u.size(); ++k) m = mul(m, rot(-u[k], rho[k]));
    // The skew part: sin(turn left over) × its axis (enough near closed, where the search starts).
    r[0] = (m.m[2][1] - m.m[1][2]) / 2, r[1] = (m.m[0][2] - m.m[2][0]) / 2, r[2] = (m.m[1][0] - m.m[0][1]) / 2;
}

// Gaussian elimination with partial pivoting, n ≤ 3.
bool solve3(double A[3][3], double b[3], int n)
{
    for (int c = 0; c < n; ++c) {
        int p = c;
        for (int r = c + 1; r < n; ++r)
            if (std::fabs(A[r][c]) > std::fabs(A[p][c])) p = r;
        if (std::fabs(A[p][c]) < 1e-300) return false;
        if (p != c) {
            for (int k = 0; k < n; ++k) std::swap(A[c][k], A[p][k]);
            std::swap(b[c], b[p]);
        }
        for (int r = c + 1; r < n; ++r) {
            const double f = A[r][c] / A[c][c];
            for (int k = c; k < n; ++k) A[r][k] -= f * A[c][k];
            b[r] -= f * b[c];
        }
    }
    for (int c = n - 1; c >= 0; --c) {
        for (int k = c + 1; k < n; ++k) b[c] -= A[c][k] * b[k];
        b[c] /= A[c][c];
    }
    return true;
}

// The rigid folding of one vertex: the folds (driver fixed at `drive`) that close, nearest `guess` (Gauss-Newton with
// the least-norm step). False when it does not close.
bool closeVertex(const std::vector<ON_3dVector>& u, int driver, std::vector<double>& rho)
{
    const size_t n = u.size();
    std::vector<int> free;
    for (size_t k = 0; k < n; ++k)
        if (int(k) != driver) free.push_back(int(k));
    const size_t m = free.size();
    double r[3];
    closure(u, rho, r);
    double err = std::sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
    for (int it = 0; it < 200 && err > 1e-13; ++it) {
        std::vector<std::array<double, 3>> J(m);
        for (size_t j = 0; j < m; ++j) {
            const double h = 1e-7;
            std::vector<double> a = rho, b = rho;
            a[size_t(free[j])] += h, b[size_t(free[j])] -= h;
            double ra[3], rb[3];
            closure(u, a, ra), closure(u, b, rb);
            for (int i = 0; i < 3; ++i) J[j][size_t(i)] = (ra[i] - rb[i]) / (2 * h);
        }
        std::vector<double> step(m, 0.0);
        if (m >= 3) {
            // Least norm: Δ = -Jᵀ (J Jᵀ + λ)⁻¹ r.
            double A[3][3] = {}, y[3] = {r[0], r[1], r[2]};
            for (int i = 0; i < 3; ++i)
                for (int k = 0; k < 3; ++k)
                    for (size_t j = 0; j < m; ++j) A[i][k] += J[j][size_t(i)] * J[j][size_t(k)];
            for (int i = 0; i < 3; ++i) A[i][i] += 1e-12;
            if (!solve3(A, y, 3)) return false;
            for (size_t j = 0; j < m; ++j) step[j] = -(J[j][0] * y[0] + J[j][1] * y[1] + J[j][2] * y[2]);
        } else {
            // Least squares: Δ = -(JᵀJ + λ)⁻¹ Jᵀ r.
            double A[3][3] = {}, y[3] = {};
            for (size_t i = 0; i < m; ++i) {
                for (size_t k = 0; k < m; ++k)
                    for (int q = 0; q < 3; ++q) A[i][k] += J[i][size_t(q)] * J[k][size_t(q)];
                for (int q = 0; q < 3; ++q) y[i] += J[i][size_t(q)] * r[q];
                A[i][i] += 1e-12;
            }
            if (!solve3(A, y, int(m))) return false;
            for (size_t j = 0; j < m; ++j) step[j] = -y[j];
        }
        // Halve the step until the closure error falls.
        double t = 1;
        bool better = false;
        for (int h = 0; h < 30; ++h, t /= 2) {
            std::vector<double> x = rho;
            for (size_t j = 0; j < m; ++j) x[size_t(free[j])] += t * step[j];
            double rx[3];
            closure(u, x, rx);
            const double e = std::sqrt(rx[0] * rx[0] + rx[1] * rx[1] + rx[2] * rx[2]);
            if (e < err) {
                rho = x, err = e, r[0] = rx[0], r[1] = rx[1], r[2] = rx[2], better = true;
                break;
            }
        }
        if (!better) break;
    }
    return err < 1e-9;
}

ON_3dPoint pointAt(const ON_Mesh& m, int v) { return ON_3dPoint(m.m_V[v]); }

// ---- building sheets: points kept once (by place), faces counter-clockwise.
struct Builder {
    Sheet s;
    std::map<std::pair<long long, long long>, int> index;
    double q = 1e-6;
    int v(double x, double y)
    {
        const auto key = std::make_pair(std::llround(x / q), std::llround(y / q));
        if (auto it = index.find(key); it != index.end()) return it->second;
        const int i = s.mesh.m_V.Count();
        s.mesh.SetVertex(i, ON_3dPoint(x, y, 0));
        index[key] = i;
        return i;
    }
    ON_3dPoint p(int i) const { return ON_3dPoint(s.mesh.m_V[i]); }
    void face(std::vector<int> f)
    {
        std::vector<ON_3dPoint> pts;
        for (int i : f) pts.push_back(p(i));
        if (signedArea2d(pts) < 0) std::reverse(f.begin(), f.end());
        const int k = s.mesh.m_F.Count();
        if (f.size() == 3) s.mesh.SetTriangle(k, f[0], f[1], f[2]);
        else s.mesh.SetQuad(k, f[0], f[1], f[2], f[3]);
    }
    ON_Line line(int a, int b) const { return ON_Line(p(a), p(b)); }
    Sheet done()
    {
        s.mesh.ComputeFaceNormals();
        s.mesh.ComputeVertexNormals();
        return std::move(s);
    }
};

}  // namespace

// ---------------------------------------------------------------- the pattern

int Pattern::innerVertex(int v) const
{
    for (const Edge& e : edges)
        if ((e.a == v || e.b == v) && e.right < 0) return -1;
    return v;
}

std::vector<int> Pattern::boundaryLoop() const
{
    std::map<int, int> next;
    for (const Edge& e : edges)
        if (e.right < 0) next[e.a] = e.b;
    std::vector<int> best;
    std::set<int> seen;
    for (const auto& [start, ignored] : next) {
        if (seen.count(start)) continue;
        std::vector<int> loop;
        int v = start;
        while (!seen.count(v) && next.count(v)) {
            seen.insert(v);
            loop.push_back(v);
            v = next[v];
        }
        if (loop.size() > best.size()) best = loop;
    }
    return best;
}

namespace {

struct Star {
    int v = -1;
    std::vector<int> edges;     // creases round it, counter-clockwise
    std::vector<double> angle;  // each one's direction
    std::vector<double> sector; // sector after each (to the next crease)
};

Star starOf(const Pattern& p, int v, const std::vector<std::vector<int>>& at)
{
    Star s;
    s.v = v;
    std::vector<std::pair<double, int>> dir;
    for (int e : at[size_t(v)]) {
        if (!isCrease(p.edges[size_t(e)].type)) continue;
        const int o = p.edges[size_t(e)].a == v ? p.edges[size_t(e)].b : p.edges[size_t(e)].a;
        const ON_3dVector d = p.pts[size_t(o)] - p.pts[size_t(v)];
        dir.push_back({std::atan2(d.y, d.x), e});
    }
    std::sort(dir.begin(), dir.end());
    for (const auto& [a, e] : dir) s.edges.push_back(e), s.angle.push_back(a);
    const size_t n = s.edges.size();
    for (size_t k = 0; k < n; ++k) {
        double d = (k + 1 < n ? s.angle[k + 1] : s.angle[0] + 2 * ON_PI) - s.angle[k];
        if (n == 1) d = 2 * ON_PI;
        s.sector.push_back(d);
    }
    return s;
}

std::vector<std::vector<int>> edgesAt(const Pattern& p)
{
    std::vector<std::vector<int>> at(p.pts.size());
    for (size_t e = 0; e < p.edges.size(); ++e) at[size_t(p.edges[e].a)].push_back(int(e)), at[size_t(p.edges[e].b)].push_back(int(e));
    return at;
}

// At a flat-foldable vertex of four creases: the crease between its two smallest sectors (the odd one out), else -1.
int oddOneOut(const Star& s)
{
    if (s.edges.size() != 4) return -1;
    const double kaw = std::fabs(s.sector[0] + s.sector[2] - ON_PI);
    if (kaw > 1e-6) return -1;
    double least = ON_DBL_MAX;
    std::vector<double> sum(4);
    for (size_t k = 0; k < 4; ++k) sum[k] = s.sector[(k + 3) % 4] + s.sector[k], least = std::min(least, sum[k]);
    if (least > ON_PI - 1e-6) return -1;
    int which = -1, count = 0;
    for (size_t k = 0; k < 4; ++k)
        if (sum[k] < least + 1e-9) which = int(k), ++count;
    return count == 1 ? which : -1;
}

// Mountain or valley for the Auto creases: a search over them (Maekawa at every inner vertex of an even number of
// creases; at a flat-foldable vertex of four, the odd one out), the creases taken from the middle outwards.
void chooseAuto(Pattern& p, const std::vector<std::vector<int>>& at)
{
    std::vector<int> autos;
    for (size_t e = 0; e < p.edges.size(); ++e)
        if (p.edges[e].type == Type::Auto) autos.push_back(int(e));
    if (autos.empty()) return;
    struct Rule {
        std::vector<int> edges;
        int odd = -1;  // index into edges
    };
    std::vector<Rule> rules;
    std::vector<std::vector<int>> rulesOf(p.edges.size());
    for (size_t v = 0; v < p.pts.size(); ++v) {
        if (p.innerVertex(int(v)) < 0) continue;
        const Star s = starOf(p, int(v), at);
        if (s.edges.size() % 2 || s.edges.empty()) continue;
        bool hasAuto = false;
        for (int e : s.edges) hasAuto = hasAuto || p.edges[size_t(e)].type == Type::Auto;
        if (!hasAuto) continue;
        Rule r{s.edges, oddOneOut(s)};
        for (int e : s.edges) rulesOf[size_t(e)].push_back(int(rules.size()));
        rules.push_back(std::move(r));
    }
    // Middle outwards.
    ON_3dPoint mid(0, 0, 0);
    for (const ON_3dPoint& q : p.pts) mid += q;
    mid = mid / double(std::max<size_t>(1, p.pts.size()));
    std::sort(autos.begin(), autos.end(), [&](int x, int y) {
        const ON_3dPoint cx = (p.pts[size_t(p.edges[size_t(x)].a)] + p.pts[size_t(p.edges[size_t(x)].b)]) / 2;
        const ON_3dPoint cy = (p.pts[size_t(p.edges[size_t(y)].a)] + p.pts[size_t(p.edges[size_t(y)].b)]) / 2;
        return cx.DistanceTo(mid) < cy.DistanceTo(mid);
    });
    std::vector<int> value(p.edges.size(), 0);
    for (size_t e = 0; e < p.edges.size(); ++e) value[e] = signOf(p.edges[e].type);
    auto feasible = [&](const Rule& r, bool useOdd) {
        int m = 0, vv = 0, u = 0;
        for (int e : r.edges) {
            const int x = value[size_t(e)];
            x > 0 ? ++m : x < 0 ? ++vv : ++u;
        }
        const int n = int(r.edges.size());
        bool ok = false;
        for (int want : {(n + 2) / 2, (n - 2) / 2})
            if (want >= m && want <= m + u) ok = true;
        if (!ok) return false;
        if (useOdd && r.odd >= 0) {
            const int o = value[size_t(r.edges[size_t(r.odd)])];
            for (size_t k = 0; k < r.edges.size(); ++k) {
                if (int(k) == r.odd) continue;
                const int x = value[size_t(r.edges[k])];
                if (x != 0 && o != 0 && x == o) return false;
                for (size_t j = k + 1; j < r.edges.size(); ++j) {
                    if (int(j) == r.odd) continue;
                    const int y = value[size_t(r.edges[j])];
                    if (x != 0 && y != 0 && x != y) return false;
                }
            }
        }
        return true;
    };
    for (bool useOdd : {true, false}) {
        std::fill(value.begin(), value.end(), 0);
        for (size_t e = 0; e < p.edges.size(); ++e) value[e] = signOf(p.edges[e].type);
        long long visits = 0;
        std::function<bool(size_t)> go = [&](size_t i) -> bool {
            if (i == autos.size()) return true;
            if (++visits > 2000000) return false;
            const int e = autos[i];
            for (int x : {1, -1}) {
                value[size_t(e)] = x;
                bool ok = true;
                for (int r : rulesOf[size_t(e)]) ok = ok && feasible(rules[size_t(r)], useOdd);
                if (ok && go(i + 1)) return true;
            }
            value[size_t(e)] = 0;
            return false;
        };
        // Rules that fail before any choice (the given creases alone break them) are left out of the search.
        bool given = true;
        for (const Rule& r : rules) given = given && feasible(r, useOdd);
        if (!given) {
            for (Rule& r : rules) {
                if (!feasible(r, useOdd)) r.edges.clear();
            }
        }
        if (go(0)) {
            for (int e : autos) p.edges[size_t(e)].type = value[size_t(e)] > 0 ? Type::Mountain : Type::Valley;
            if (!useOdd) p.warnings.push_back(dn::tr("Mountain and valley were chosen by Maekawa's rule alone (the smallest-sector rule could not be kept everywhere)."));
            return;
        }
    }
    for (int e : autos) p.edges[size_t(e)].type = Type::Mountain;
    p.warnings.push_back(dn::tr("No mountain-valley choice keeps Maekawa's rule at every vertex: the undecided creases were made mountains."));
}

// Each vertex's rigid folding gives its creases' tan(ρ/2) ratios; spread over the sheet from the middle.
void coefficients(Pattern& p, const std::vector<std::vector<int>>& at)
{
    std::vector<double> c(p.edges.size(), 0.0);
    std::vector<bool> known(p.edges.size(), false);
    if (p.fromFolded) {
        double most = 0;
        for (const Edge& e : p.edges)
            if (isCrease(e.type)) most = std::max(most, std::fabs(e.full));
        for (size_t e = 0; e < p.edges.size(); ++e)
            if (isCrease(p.edges[e].type)) p.edges[e].coef = std::tan(p.edges[e].full / 2) / std::max(std::tan(most / 2), 1e-12);
        return;
    }
    // Vertices from the middle outwards (by distance).
    ON_3dPoint mid(0, 0, 0);
    for (const ON_3dPoint& q : p.pts) mid += q;
    mid = mid / double(std::max<size_t>(1, p.pts.size()));
    std::vector<int> order;
    for (const VertexCheck& vc : p.checks) order.push_back(int(&vc - p.checks.data()));
    std::sort(order.begin(), order.end(), [&](int x, int y) {
        return p.pts[size_t(p.checks[size_t(x)].vertex)].DistanceTo(mid) < p.pts[size_t(p.checks[size_t(y)].vertex)].DistanceTo(mid);
    });
    // Each vertex solved once; then placed in an order where each one shares a crease with one already placed.
    struct Solved {
        Star s;
        std::vector<double> t;  // tan(ρ/2) per crease of the star
        bool ok = false;
    };
    std::vector<Solved> solved(p.checks.size());
    for (size_t i = 0; i < p.checks.size(); ++i) {
        VertexCheck& vc = p.checks[i];
        Solved& sv = solved[i];
        sv.s = starOf(p, vc.vertex, at);
        const size_t n = sv.s.edges.size();
        if (n < 2) continue;
        std::vector<ON_3dVector> u;
        for (size_t k = 0; k < n; ++k) u.push_back(ON_3dVector(std::cos(sv.s.angle[k]), std::sin(sv.s.angle[k]), 0));
        // Crease k+1 follows sector k: the product runs over creases 1 .. n, 0 (any start closes the same way).
        std::vector<ON_3dVector> uu;
        for (size_t k = 1; k <= n; ++k) uu.push_back(u[k % n]);
        bool found = false;
        for (size_t d = 0; d < n && !found; ++d) {
            for (double drive : {0.6, 0.3, 1.0}) {
                std::vector<double> rho(n);
                for (size_t k = 0; k < n; ++k) rho[k] = signOf(p.edges[size_t(sv.s.edges[(k + 1) % n])].type) * drive;
                if (!closeVertex(uu, int(d), rho)) continue;
                bool signs = true;
                for (size_t k = 0; k < n; ++k) {
                    const int want = signOf(p.edges[size_t(sv.s.edges[(k + 1) % n])].type);
                    if (rho[k] * want <= 1e-9 || std::fabs(rho[k]) > ON_PI - 1e-3) signs = false;
                }
                if (!signs) continue;
                sv.t.assign(n, 0.0);
                for (size_t k = 0; k < n; ++k) sv.t[(k + 1) % n] = std::tan(rho[k] / 2);
                found = true;
                break;
            }
        }
        sv.ok = found;
        vc.rigid = found;
        if (!found) {
            sv.t.assign(n, 0.0);
            for (size_t k = 0; k < n; ++k) sv.t[k] = signOf(p.edges[size_t(sv.s.edges[k])].type);
        }
    }
    std::vector<bool> placed(p.checks.size(), false);
    size_t left = p.checks.size();
    while (left) {
        // The nearest unplaced vertex sharing a crease with what is known (or the nearest of all to start a new part).
        int pick = -1;
        for (int i : order) {
            if (placed[size_t(i)]) continue;
            bool touches = false;
            for (int e : solved[size_t(i)].s.edges) touches = touches || known[size_t(e)];
            if (touches) {
                pick = i;
                break;
            }
        }
        if (pick < 0)
            for (int i : order)
                if (!placed[size_t(i)]) {
                    pick = i;
                    break;
                }
        placed[size_t(pick)] = true, --left;
        Solved& sv = solved[size_t(pick)];
        double logScale = 0;
        int n = 0;
        for (size_t k = 0; k < sv.s.edges.size(); ++k) {
            const int e = sv.s.edges[k];
            if (known[size_t(e)] && std::fabs(sv.t[k]) > 1e-12) logScale += std::log(std::fabs(c[size_t(e)]) / std::fabs(sv.t[k])), ++n;
        }
        double most = 0;
        for (double t : sv.t) most = std::max(most, std::fabs(t));
        const double scale = n ? std::exp(logScale / n) : 1 / std::max(most, 1e-12);
        for (size_t k = 0; k < sv.s.edges.size(); ++k) {
            const int e = sv.s.edges[k];
            if (known[size_t(e)]) {
                if (std::fabs(std::log(std::fabs(c[size_t(e)]) / std::max(std::fabs(scale * sv.t[k]), 1e-300))) > 1e-3) p.checks[size_t(pick)].rigid = false;
                continue;
            }
            c[size_t(e)] = scale * sv.t[k], known[size_t(e)] = true;
        }
    }
    // Creases no inner vertex reached: the middle size.
    std::vector<double> sizes;
    for (size_t e = 0; e < c.size(); ++e)
        if (known[e]) sizes.push_back(std::fabs(c[e]));
    double median = 1;
    if (!sizes.empty()) {
        std::nth_element(sizes.begin(), sizes.begin() + long(sizes.size() / 2), sizes.end());
        median = sizes[sizes.size() / 2];
    }
    double most = 0;
    for (size_t e = 0; e < p.edges.size(); ++e) {
        if (!isCrease(p.edges[e].type)) continue;
        const int sgn = signOf(p.edges[e].type);
        double x = known[e] ? c[e] : sgn * median;
        if (x * sgn <= 0) x = sgn * std::max(std::fabs(x), 1e-6);
        c[e] = x, most = std::max(most, std::fabs(x));
    }
    for (size_t e = 0; e < p.edges.size(); ++e) p.edges[e].coef = isCrease(p.edges[e].type) ? c[e] / std::max(most, 1e-300) : 0;
}

void analyse(Pattern& p)
{
    const auto at = edgesAt(p);
    if (!p.fromFolded) chooseAuto(p, at);
    p.checks.clear();
    for (size_t v = 0; v < p.pts.size(); ++v) {
        if (p.innerVertex(int(v)) < 0) continue;
        const Star s = starOf(p, int(v), at);
        VertexCheck vc;
        vc.vertex = int(v);
        vc.degree = int(s.edges.size());
        for (int e : s.edges) vc.maekawa += signOf(p.edges[size_t(e)].type);
        if (vc.degree % 2 == 0 && vc.degree > 0) {
            double alt = 0;
            for (size_t k = 0; k < s.sector.size(); k += 2) alt += s.sector[k];
            vc.kawasaki = std::fabs(alt - ON_PI);
        } else
            vc.kawasaki = ON_PI;
        vc.flatFoldable = vc.degree % 2 == 0 && vc.degree > 0 && std::abs(vc.maekawa) == 2 && vc.kawasaki < 1e-6;
        if (vc.degree == 0) continue;  // a vertex inside a flat panel
        p.checks.push_back(vc);
    }
    coefficients(p, at);
}

}  // namespace

bool makePattern(const ON_Mesh& mesh, const std::vector<ON_Line>& mountain, const std::vector<ON_Line>& valley, const std::vector<ON_Line>& flat,
                 bool flip, double tol, Pattern& out, std::string& why)
{
    out = Pattern{};
    if (mesh.m_F.Count() == 0) return why = dn::tr("the mesh has no faces"), false;
    const ON_MeshTopology& top = mesh.Topology();
    const int nv = top.m_topv.Count();
    out.given.resize(size_t(nv));
    for (int i = 0; i < nv; ++i) out.given[size_t(i)] = pointAt(mesh, top.m_topv[i].m_vi[0]);
    for (int f = 0; f < mesh.m_F.Count(); ++f) {
        const ON_MeshFace& F = mesh.m_F[f];
        std::vector<int> c;
        for (int i = 0; i < (F.IsQuad() ? 4 : 3); ++i) {
            const int t = top.m_topv_map[F.vi[i]];
            if (c.empty() || (c.back() != t && c.front() != t)) c.push_back(t);
        }
        if (c.size() >= 3) out.faces.push_back(c);
    }
    if (out.faces.empty()) return why = dn::tr("the mesh has no faces with area"), false;
    ON_BoundingBox box;
    for (const ON_3dPoint& q : out.given) box.Set(q, true);
    out.size = std::max(box.Diagonal().Length(), 1e-12);
    const double eps = std::max(tol, 1e-9 * out.size);
    const ON_Plane fit = ph::fitPlane(out.given.data(), out.given.size());
    double off = 0;
    for (const ON_3dPoint& q : out.given) off = std::max(off, std::fabs(fit.DistanceTo(q)));
    out.fromFolded = off > eps;

    // Edges, each with its two faces.
    std::map<std::pair<int, int>, int> edgeOf;
    bool mixed = false;
    for (size_t f = 0; f < out.faces.size(); ++f) {
        const auto& F = out.faces[f];
        for (size_t i = 0; i < F.size(); ++i) {
            const int a = F[i], b = F[(i + 1) % F.size()];
            const auto key = std::minmax(a, b);
            if (auto it = edgeOf.find(key); it == edgeOf.end()) {
                Edge e;
                e.a = a, e.b = b, e.left = int(f);
                edgeOf[key] = int(out.edges.size());
                out.edges.push_back(e);
            } else {
                Edge& e = out.edges[size_t(it->second)];
                if (e.right >= 0) return why = dn::tr("an edge of the mesh has more than two faces"), false;
                if (e.a == a) mixed = true;
                e.right = int(f);
            }
        }
    }
    if (mixed) out.warnings.push_back(dn::tr("Faces of the mesh face different ways: the pattern may fold oddly (unify the mesh's normals)."));
    for (Edge& e : out.edges) e.type = e.right < 0 ? Type::Boundary : Type::Auto;

    if (!out.fromFolded) {
        ON_Plane plane = fit;
        ON_3dVector sum(0, 0, 0);
        for (const auto& F : out.faces) {
            std::vector<ON_3dPoint> q;
            for (int v : F) q.push_back(out.given[size_t(v)]);
            sum += newell(q);
        }
        if (sum * plane.Normal() < 0) plane.Flip();
        ON_Xform toLocal;
        toLocal.Rotation(plane, ON_Plane::World_xy);
        out.toWorld.Rotation(ON_Plane::World_xy, plane);
        out.pts.resize(out.given.size());
        for (size_t i = 0; i < out.given.size(); ++i) {
            ON_3dPoint q = toLocal * out.given[i];
            q.z = 0;
            out.pts[i] = q;
        }
    } else {
        // Unfold: each face laid flat next to the one it was reached from, about the edge they share.
        out.pts.assign(out.given.size(), ON_UNSET_POINT);
        std::vector<bool> placedV(out.given.size(), false), placedF(out.faces.size(), false);
        std::vector<std::vector<int>> edgesOfFace(out.faces.size());
        for (size_t e = 0; e < out.edges.size(); ++e) {
            edgesOfFace[size_t(out.edges[e].left)].push_back(int(e));
            if (out.edges[e].right >= 0) edgesOfFace[size_t(out.edges[e].right)].push_back(int(e));
        }
        auto layFace = [&](int f, int a, int b) {
            // a -> b runs round f; a and b are flat already (or f is the first face).
            std::vector<ON_3dPoint> q;
            for (int v : out.faces[size_t(f)]) q.push_back(out.given[size_t(v)]);
            ON_3dVector n = newell(q);
            n.Unitize();
            const ON_3dPoint A = out.given[size_t(a)];
            ON_3dVector x = out.given[size_t(b)] - A;
            x.Unitize();
            const ON_3dVector y = ON_CrossProduct(n, x);
            ON_3dVector X = out.pts[size_t(b)] - out.pts[size_t(a)];
            X.z = 0;
            X.Unitize();
            const ON_3dVector Y(-X.y, X.x, 0);
            double worst = 0;
            for (int v : out.faces[size_t(f)]) {
                const ON_3dVector d = out.given[size_t(v)] - A;
                const ON_3dPoint flat = out.pts[size_t(a)] + (d * x) * X + (d * y) * Y;
                if (placedV[size_t(v)]) worst = std::max(worst, flat.DistanceTo(out.pts[size_t(v)]));
                else out.pts[size_t(v)] = flat, placedV[size_t(v)] = true;
            }
            return worst;
        };
        // The first face: its first edge along X from the origin.
        std::vector<ON_3dPoint> q0;
        for (int v : out.faces[0]) q0.push_back(out.given[size_t(v)]);
        const int a0 = out.faces[0][0], b0 = out.faces[0][1];
        out.pts[size_t(a0)] = ON_3dPoint(0, 0, 0);
        out.pts[size_t(b0)] = ON_3dPoint(out.given[size_t(a0)].DistanceTo(out.given[size_t(b0)]), 0, 0);
        placedV[size_t(a0)] = placedV[size_t(b0)] = true;
        layFace(0, a0, b0);
        placedF[0] = true;
        std::deque<int> todo = {0};
        double tear = 0;
        while (!todo.empty()) {
            const int f = todo.front();
            todo.pop_front();
            for (int e : edgesOfFace[size_t(f)]) {
                const Edge& E = out.edges[size_t(e)];
                const int g = E.left == f ? E.right : E.left;
                if (g < 0 || placedF[size_t(g)]) continue;
                // In g the edge runs the other way round from f.
                const int a = after(out.faces[size_t(g)], E.a) == E.b ? E.a : E.b, b = a == E.a ? E.b : E.a;
                tear = std::max(tear, layFace(g, a, b));
                placedF[size_t(g)] = true;
                todo.push_back(g);
            }
        }
        for (size_t f = 0; f < placedF.size(); ++f)
            if (!placedF[f]) return why = dn::tr("the mesh is in more than one piece"), false;
        if (tear > eps * 10) {
            char m[64];
            std::snprintf(m, sizeof m, "%.3g", tear);
            out.warnings.push_back(dn::tr("The folded mesh is not developable: unfolding it tears up to %1.", std::string(m)));
        }
        // Each edge's fold as it is.
        for (Edge& e : out.edges) {
            if (e.right < 0) continue;
            const int c = after(out.faces[size_t(e.left)], e.b), d = after(out.faces[size_t(e.right)], e.a);
            const ON_3dPoint h[4] = {out.given[size_t(e.a)], out.given[size_t(e.b)], out.given[size_t(c)], out.given[size_t(d)]};
            e.full = ph::dihedral(h);
            e.type = std::fabs(e.full) < 0.5 * ON_PI / 180 ? Type::Panel : e.full > 0 ? Type::Mountain : Type::Valley;
        }
    }

    // Lines name the edges along them (each end of the edge on the line).
    auto along = [&](const ON_Line& l, const Edge& e) {
        return l.MinimumDistanceTo(out.given[size_t(e.a)]) <= eps * 10 && l.MinimumDistanceTo(out.given[size_t(e.b)]) <= eps * 10;
    };
    int unused = 0;
    auto mark = [&](const std::vector<ON_Line>& lines, Type t) {
        for (const ON_Line& l : lines) {
            bool used = false;
            for (Edge& e : out.edges)
                if (e.right >= 0 && along(l, e)) e.type = t, used = true;
            if (!used) ++unused;
        }
    };
    mark(flat, Type::Facet);
    mark(valley, Type::Valley);
    mark(mountain, Type::Mountain);
    if (unused) out.warnings.push_back(dn::tr("%1 lines are not along inner edges of the mesh: left out.", unused));
    if (flip)
        for (Edge& e : out.edges) {
            if (e.type == Type::Mountain) e.type = Type::Valley;
            else if (e.type == Type::Valley) e.type = Type::Mountain;
            e.full = -e.full;
        }
    // Faces that run clockwise in the flat (a mesh turned over in places): turned.
    if (!out.fromFolded) {
        int turned = 0;
        for (const auto& F : out.faces) {
            std::vector<ON_3dPoint> q;
            for (int v : F) q.push_back(out.pts[size_t(v)]);
            if (signedArea2d(q) < 0) ++turned;
        }
        if (turned) out.warnings.push_back(dn::tr("%1 faces face down: unify the mesh's normals.", turned));
    }
    analyse(out);
    return true;
}

// ---------------------------------------------------------------- folding

int middleFace(const Pattern& p)
{
    ON_3dPoint mid(0, 0, 0);
    for (const ON_3dPoint& q : p.pts) mid += q;
    mid = mid / double(std::max<size_t>(1, p.pts.size()));
    int best = 0;
    double d = ON_DBL_MAX;
    for (size_t f = 0; f < p.faces.size(); ++f) {
        ON_3dPoint c(0, 0, 0);
        for (int v : p.faces[f]) c += p.pts[size_t(v)];
        c = c / double(p.faces[f].size());
        if (const double x = c.DistanceTo(mid); x < d) d = x, best = int(f);
    }
    return best;
}

std::vector<double> foldTargets(const Pattern& p, double f, double maxFold)
{
    double most = 0;
    for (const Edge& e : p.edges)
        if (isCrease(e.type)) most = std::max(most, std::fabs(e.full));
    const double top = p.fromFolded ? most : maxFold;
    const double A = std::clamp(f, 0.0, 1.0) * std::clamp(top, 0.0, ON_PI - 0.02);
    const double s = std::tan(A / 2);
    std::vector<double> out(p.edges.size(), 0.0);
    for (size_t e = 0; e < p.edges.size(); ++e)
        if (isCrease(p.edges[e].type)) out[e] = 2 * std::atan(s * p.edges[e].coef);
    return out;
}

std::vector<ON_3dPoint> placePanels(const Pattern& p, const std::vector<double>& angles, int fixedFace)
{
    const size_t nf = p.faces.size();
    std::vector<ON_Xform> T(nf, ON_Xform::IdentityTransformation);
    std::vector<bool> done(nf, false);
    std::vector<std::vector<int>> edgesOfFace(nf);
    for (size_t e = 0; e < p.edges.size(); ++e) {
        edgesOfFace[size_t(p.edges[e].left)].push_back(int(e));
        if (p.edges[e].right >= 0) edgesOfFace[size_t(p.edges[e].right)].push_back(int(e));
    }
    const int root = fixedFace >= 0 && size_t(fixedFace) < nf ? fixedFace : middleFace(p);
    done[size_t(root)] = true;
    std::deque<int> todo = {root};
    while (!todo.empty()) {
        const int f = todo.front();
        todo.pop_front();
        for (int e : edgesOfFace[size_t(f)]) {
            const Edge& E = p.edges[size_t(e)];
            const int g = E.left == f ? E.right : E.left;
            if (g < 0 || done[size_t(g)]) continue;
            // The edge as it runs round f; g is on its right and turns +ρ for a mountain.
            const ON_3dPoint a = E.left == f ? p.pts[size_t(E.a)] : p.pts[size_t(E.b)], b = E.left == f ? p.pts[size_t(E.b)] : p.pts[size_t(E.a)];
            ON_Xform R;
            R.Rotation(angles[size_t(e)], b - a, a);
            T[size_t(g)] = T[size_t(f)] * R;
            done[size_t(g)] = true;
            todo.push_back(g);
        }
    }
    std::vector<ON_3dPoint> sum(p.pts.size(), ON_3dPoint(0, 0, 0));
    std::vector<int> count(p.pts.size(), 0);
    for (size_t f = 0; f < nf; ++f)
        for (int v : p.faces[f]) sum[size_t(v)] += T[f] * p.pts[size_t(v)], ++count[size_t(v)];
    for (size_t v = 0; v < sum.size(); ++v) sum[v] = count[v] ? sum[v] / double(count[v]) : p.pts[v];
    return sum;
}

double foldAngle(const Pattern& p, const std::vector<ON_3dPoint>& pts, int e)
{
    const Edge& E = p.edges[size_t(e)];
    if (E.right < 0) return 0;
    const int c = after(p.faces[size_t(E.left)], E.b), d = after(p.faces[size_t(E.right)], E.a);
    const ON_3dPoint h[4] = {pts[size_t(E.a)], pts[size_t(E.b)], pts[size_t(c)], pts[size_t(d)]};
    return ph::dihedral(h);
}

namespace {

// The folds nearest `want` (weighted by `weight`) at which every inner vertex closes, the rigid folding the pattern
// allows: each step goes towards `want` and is projected onto the vertices' closure (the constrained projection of
// rigid origami simulation in the public literature). Unknowns are the creases and facets; panel edges stay flat.
std::vector<double> settleFolds(const Pattern& p, const std::vector<double>& want, double hinge, double bend, int steps, double* closeErr)
{
    const size_t ne = p.edges.size();
    std::vector<int> unk(ne, -1);
    std::vector<int> edgeOfUnk;
    std::vector<double> w;
    for (size_t e = 0; e < ne; ++e) {
        const Edge& E = p.edges[e];
        if (E.right < 0 || !(isCrease(E.type) || E.type == Type::Facet)) continue;
        unk[e] = int(edgeOfUnk.size());
        edgeOfUnk.push_back(int(e));
        w.push_back(std::max(isCrease(E.type) ? hinge : bend, 1e-6));
    }
    const size_t n = edgeOfUnk.size();
    // Each inner vertex: its creases and facets counter-clockwise, in closure order (the second first, the first last).
    struct Vs {
        std::vector<int> u;
        std::vector<ON_3dVector> dir;
    };
    std::vector<Vs> vs;
    const auto at = edgesAt(p);
    for (size_t v = 0; v < p.pts.size(); ++v) {
        if (p.innerVertex(int(v)) < 0) continue;
        std::vector<std::pair<double, int>> d;
        for (int e : at[v]) {
            if (unk[size_t(e)] < 0) continue;
            const int o = p.edges[size_t(e)].a == int(v) ? p.edges[size_t(e)].b : p.edges[size_t(e)].a;
            const ON_3dVector x = p.pts[size_t(o)] - p.pts[v];
            d.push_back({std::atan2(x.y, x.x), e});
        }
        if (d.empty()) continue;
        std::sort(d.begin(), d.end());
        Vs s;
        for (size_t k = 1; k <= d.size(); ++k) {
            const auto& [a, e] = d[k % d.size()];
            s.u.push_back(unk[size_t(e)]);
            s.dir.push_back(ON_3dVector(std::cos(a), std::sin(a), 0));
        }
        vs.push_back(std::move(s));
    }
    const size_t m = 3 * vs.size();
    std::vector<double> rho(n, 0.0), goal(n, 0.0);
    for (size_t i = 0; i < n; ++i) goal[i] = want[size_t(edgeOfUnk[i])];
    // J as a block per vertex: 3 rows by its unknowns.
    std::vector<std::vector<std::array<double, 3>>> J(vs.size());
    std::vector<double> r(m);
    auto linearise = [&] {
        double worst = 0;
        for (size_t k = 0; k < vs.size(); ++k) {
            const Vs& s = vs[k];
            std::vector<double> x(s.u.size());
            for (size_t j = 0; j < s.u.size(); ++j) x[j] = rho[size_t(s.u[j])];
            double c[3];
            closure(s.dir, x, c);
            for (int q = 0; q < 3; ++q) r[3 * k + size_t(q)] = c[q], worst = std::max(worst, std::fabs(c[q]));
            J[k].assign(s.u.size(), {0, 0, 0});
            for (size_t j = 0; j < s.u.size(); ++j) {
                const double h = 1e-7;
                std::vector<double> a = x, b = x;
                a[j] += h, b[j] -= h;
                double ca[3], cb[3];
                closure(s.dir, a, ca), closure(s.dir, b, cb);
                for (int q = 0; q < 3; ++q) J[k][j][size_t(q)] = (ca[q] - cb[q]) / (2 * h);
            }
        }
        return worst;
    };
    auto Jt = [&](const std::vector<double>& y) {
        std::vector<double> out(n, 0.0);
        for (size_t k = 0; k < vs.size(); ++k)
            for (size_t j = 0; j < vs[k].u.size(); ++j)
                for (int q = 0; q < 3; ++q) out[size_t(vs[k].u[j])] += J[k][j][size_t(q)] * y[3 * k + size_t(q)];
        return out;
    };
    auto Jx = [&](const std::vector<double>& x) {
        std::vector<double> out(m, 0.0);
        for (size_t k = 0; k < vs.size(); ++k)
            for (size_t j = 0; j < vs[k].u.size(); ++j)
                for (int q = 0; q < 3; ++q) out[3 * k + size_t(q)] += J[k][j][size_t(q)] * x[size_t(vs[k].u[j])];
        return out;
    };
    auto project = [&](std::vector<double> d0) {
        // d = d0 - W^-1 Jt lambda, with (J W^-1 Jt + mu) lambda = J d0 + r solved by conjugate gradients.
        std::vector<double> b = Jx(d0);
        for (size_t i = 0; i < m; ++i) b[i] += r[i];
        auto A = [&](const std::vector<double>& x) {
            std::vector<double> t = Jt(x);
            for (size_t i = 0; i < n; ++i) t[i] /= w[i];
            std::vector<double> y = Jx(t);
            for (size_t i = 0; i < m; ++i) y[i] += 1e-10 * x[i];
            return y;
        };
        std::vector<double> lam(m, 0.0), res = b, dir = b;
        double rr = 0;
        for (double x : res) rr += x * x;
        const double stop = 1e-26 + 1e-24 * rr;
        for (int it = 0; it < 400 && rr > stop; ++it) {
            const std::vector<double> Ad = A(dir);
            double dAd = 0;
            for (size_t i = 0; i < m; ++i) dAd += dir[i] * Ad[i];
            if (dAd <= 0) break;
            const double alpha = rr / dAd;
            double rr2 = 0;
            for (size_t i = 0; i < m; ++i) lam[i] += alpha * dir[i], res[i] -= alpha * Ad[i], rr2 += res[i] * res[i];
            for (size_t i = 0; i < m; ++i) dir[i] = res[i] + rr2 / rr * dir[i];
            rr = rr2;
        }
        const std::vector<double> t = Jt(lam);
        for (size_t i = 0; i < n; ++i) d0[i] -= t[i] / w[i];
        return d0;
    };
    const int towards = std::max(10, steps);
    for (int it = 0; it < towards + 30; ++it) {
        linearise();
        const double frac = std::min(1.0, (it + 1) / (0.7 * towards));
        std::vector<double> d0(n, 0.0);
        if (it < towards)
            for (size_t i = 0; i < n; ++i) d0[i] = std::clamp(frac * goal[i] - rho[i], -0.05, 0.05);
        const std::vector<double> d = project(d0);
        for (size_t i = 0; i < n; ++i) rho[i] = std::clamp(rho[i] + std::clamp(d[i], -0.1, 0.1), -(ON_PI - 0.01), ON_PI - 0.01);
    }
    const double err = linearise();
    if (closeErr) *closeErr = err;
    std::vector<double> out(ne, 0.0);
    for (size_t i = 0; i < n; ++i) out[size_t(edgeOfUnk[i])] = rho[i];
    return out;
}

}  // namespace

FoldResult fold(const Pattern& p, const FoldSettings& s)
{
    FoldResult r;
    const size_t nv = p.pts.size();
    // Welding: with Wrap the right edge's points become the left edge's.
    std::vector<int> weld(nv);
    std::iota(weld.begin(), weld.end(), 0);
    std::vector<ON_3dPoint> start = p.pts;
    std::set<std::pair<int, int>> seam;
    const double eps = 1e-6 * p.size;
    if (s.wrap) {
        ON_BoundingBox box;
        for (const ON_3dPoint& q : p.pts) box.Set(q, true);
        const double W = box.m_max.x - box.m_min.x;
        if (W > 0) {
            const double R = W / (2 * ON_PI);
            for (size_t v = 0; v < nv; ++v) {
                const double t = -2 * ON_PI * (p.pts[v].x - box.m_min.x) / W;
                start[v] = ON_3dPoint(R * std::cos(t), p.pts[v].y, R * std::sin(t));
            }
            for (size_t v = 0; v < nv; ++v) {
                if (std::fabs(p.pts[v].x - box.m_max.x) > eps) continue;
                for (size_t w = 0; w < nv; ++w)
                    if (std::fabs(p.pts[w].x - box.m_min.x) <= eps && std::fabs(p.pts[w].y - p.pts[v].y) <= eps) weld[v] = int(w);
            }
            // The seam's edges: boundary edges on the right side (they meet the left side's).
            for (const Edge& e : p.edges)
                if (e.right < 0 && weld[size_t(e.a)] != e.a && weld[size_t(e.b)] != e.b) seam.insert(std::minmax(weld[size_t(e.a)], weld[size_t(e.b)]));
        } else
            r.warnings.push_back(dn::tr("Wrap needs a sheet with some width."));
    }
    // The welded mesh's vertices: the pattern's, one per weld.
    std::vector<int> slot(nv, -1);
    std::vector<int> back;
    for (size_t v = 0; v < nv; ++v)
        if (weld[v] == int(v)) slot[v] = int(back.size()), back.push_back(int(v));
    for (size_t v = 0; v < nv; ++v) slot[v] = slot[size_t(weld[v])];

    // A pattern whose every vertex folds rigidly starts from its panels turned about the creases (exact: the solver has
    // nothing left to do). Others fold in stages from flat (or from the tube), each stage starting where the last ended.
    bool rigid = !p.fromFolded || s.fold >= 1;
    for (const VertexCheck& c : p.checks) rigid = rigid && c.rigid;
    const bool turned = !s.wrap;
    // Wrap: the folds come in over the stages, then a last stage lets the creases go (a closed tube has few shapes it can
    // take: the panels keep their size and the creases settle where the tube lets them).
    const int stages = turned ? 1 : std::max(2, int(std::ceil(std::clamp(s.fold, 0.0, 1.0) * 12))) + 1;
    // A pattern that does not fold rigidly as asked: the nearest folds at which every vertex still closes (facets bend
    // as cheaply as Bend says), so the panels turned about them meet up.
    const std::vector<double> asked = foldTargets(p, s.fold, s.maxFold);
    std::vector<double> settled = asked;
    if (turned && !rigid) {
        double err = 0;
        settled = settleFolds(p, asked, s.hinge, s.bend, 200, &err);
        if (err > 1e-6) r.warnings.push_back(dn::tr("The pattern does not close at every vertex as folded (off by %1): the solver evens it out.", std::to_string(err)));
    }
    ph::Solver solver;
    std::unique_ptr<ph::Solver> previous;
    std::vector<double> targets;
    const auto t0 = std::chrono::steady_clock::now();
    for (int stage = 1; stage <= stages; ++stage) {
        const bool letGo = !turned && stage == stages;
        targets = turned ? settled : foldTargets(p, s.fold * std::min(stage, stages - 1) / (stages - 1), s.maxFold);
        // The goals start at `guess`; later stages keep the particles where the last stage left them.
        const std::vector<ON_3dPoint> guess = turned ? placePanels(p, targets, s.fixedFace) : start;
        auto m = std::make_shared<ON_Mesh>();
        for (size_t i = 0; i < back.size(); ++i) m->SetVertex(int(i), guess[size_t(back[i])]);
        for (const auto& F : p.faces) {
            const int k = m->m_F.Count();
            if (F.size() == 3) m->SetTriangle(k, slot[size_t(F[0])], slot[size_t(F[1])], slot[size_t(F[2])]);
            else if (F.size() == 4) m->SetQuad(k, slot[size_t(F[0])], slot[size_t(F[1])], slot[size_t(F[2])], slot[size_t(F[3])]);
        }
        m->ComputeFaceNormals();
        m->ComputeVertexNormals();
        auto P = [&](int v) { return guess[size_t(v)]; };
        std::vector<ph::GoalPtr> goals;
        goals.push_back(ph::showGoal(m));
        std::vector<ON_Line> creaseLines, panelLines, facetLines;
        std::vector<double> creaseAngles, facetAngles;
        for (size_t e = 0; e < p.edges.size(); ++e) {
            const Edge& E = p.edges[e];
            const ON_Line l(P(E.a), P(E.b));
            if (E.right < 0) continue;
            if (isCrease(E.type)) creaseLines.push_back(l), creaseAngles.push_back(targets[e]);
            else if (E.type == Type::Facet) facetLines.push_back(l), facetAngles.push_back(targets[e]);
            else panelLines.push_back(l);
        }
        for (const auto& [a, b] : seam) panelLines.push_back(ON_Line(guess[size_t(back[size_t(slot[size_t(a)])])], guess[size_t(back[size_t(slot[size_t(b)])])]));
        const double htol = 1e-7 * p.size;
        if (!creaseLines.empty()) {
            auto h = ph::meshHinges(m, creaseLines, creaseAngles, letGo ? 0.02 * s.hinge : s.hinge, htol);
            goals.insert(goals.end(), h.begin(), h.end());
        }
        if (!panelLines.empty()) {
            auto h = ph::meshHinges(m, panelLines, {0.0}, s.panel, htol);
            goals.insert(goals.end(), h.begin(), h.end());
        }
        if (!facetLines.empty()) {
            auto h = ph::meshHinges(m, facetLines, facetAngles, s.bend, htol);
            goals.insert(goals.end(), h.begin(), h.end());
        }
        // Panels keep their sizes (edges and, for quads, diagonals: flat lengths) and stay flat.
        std::set<std::pair<int, int>> sides;
        for (const auto& F : p.faces) {
            const size_t n = F.size();
            for (size_t i = 0; i < n; ++i) {
                for (size_t j = i + 1; j < n; ++j) {
                    const bool side = j == i + 1 || (i == 0 && j == n - 1);
                    if (!side && n != 4) continue;
                    const auto key = std::minmax(slot[size_t(F[i])], slot[size_t(F[j])]);
                    if (!sides.insert(key).second) continue;
                    goals.push_back(ph::length(ON_Line(P(F[i]), P(F[j])), p.pts[size_t(F[i])].DistanceTo(p.pts[size_t(F[j])]), 0, 0, s.panel));
                }
            }
        }
        auto flat = ph::meshGoals("Planarize", m, 0, s.panel);
        goals.insert(goals.end(), flat.begin(), flat.end());
        if (!s.wrap) {
            const int root = s.fixedFace >= 0 && size_t(s.fixedFace) < p.faces.size() ? s.fixedFace : middleFace(p);
            for (int v : p.faces[size_t(root)]) goals.push_back(ph::anchor(P(v), P(v), 1, true));
        }
        ph::Settings set;
        set.momentum = 0.8;
        set.threshold = 1e-10 * p.size;
        set.tolerance = 1e-7 * p.size;
        set.iterations = s.iterations;
        ph::Solver next;
        next.setup(goals, set, previous.get());
        ph::RunLimit lim;
        // Most of the iterations go to the last stage, where the shape settles.
        lim.steps = stage < stages ? std::max(1, s.iterations / (2 * stages)) : std::max(1, s.iterations - (s.iterations / (2 * stages)) * (stages - 1));
        const double spent = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        lim.seconds = std::max(0.05, s.seconds - spent);
        const ph::RunReport rep = next.solve(lim);
        r.iterations += rep.iterations;
        r.stoppedBy = rep.stoppedBy;
        r.goals = goals;
        previous = std::make_unique<ph::Solver>(std::move(next));
        if (rep.stoppedBy == "diverged") break;
    }
    const ph::Solver& done = *previous;
    r.residuals = done.residuals();
    const auto shapes = done.shapes();
    std::shared_ptr<ON_Mesh> got;
    for (const auto& g : shapes)
        if (auto* mm = ON_Mesh::Cast(g.get())) {
            got = std::static_pointer_cast<ON_Mesh>(g);
            break;
        }
    if (!got) {
        r.warnings.push_back(dn::tr("The solver gave back no mesh."));
        return r;
    }
    std::vector<ON_3dPoint> now(nv);
    for (size_t v = 0; v < nv; ++v) now[v] = ON_3dPoint(got->m_V[slot[v]]);
    // Levelled: a folded sheet lies along its mean plane (a Miura-ori's panels all lean; the fixed one would tilt the
    // whole), turned about the fixed panel's middle.
    if (!s.wrap && nv >= 3) {
        const ON_Plane mean = ph::fitPlane(now.data(), now.size());
        ON_3dVector n = mean.Normal();
        if (n.z < 0) n = -n;
        const int root = s.fixedFace >= 0 && size_t(s.fixedFace) < p.faces.size() ? s.fixedFace : middleFace(p);
        ON_3dPoint c(0, 0, 0);
        for (int v : p.faces[size_t(root)]) c += now[size_t(v)];
        c = c / double(p.faces[size_t(root)].size());
        ON_Xform level;
        if (n.z < 1 - 1e-12) {
            level.Rotation(n, ON_3dVector::ZAxis, c);
            for (ON_3dPoint& q : now) q = level * q;
            for (int i = 0; i < got->m_V.Count(); ++i) got->m_V[i] = ON_3fPoint(level * ON_3dPoint(got->m_V[i]));
            if (got->HasDoublePrecisionVertices()) got->DestroyDoublePrecisionVertices();
        }
    }
    r.targets = asked;
    r.angles.assign(p.edges.size(), 0.0);
    for (size_t e = 0; e < p.edges.size(); ++e) {
        if (p.edges[e].right < 0) continue;
        r.angles[e] = foldAngle(p, now, int(e));
        if (isCrease(p.edges[e].type)) r.worstHinge = std::max(r.worstHinge, std::fabs(r.angles[e] - asked[e]));
    }
    got->Transform(p.toWorld);
    got->ComputeFaceNormals();
    got->ComputeVertexNormals();
    r.mesh = got;
    for (size_t e = 0; e < p.edges.size(); ++e) {
        const Edge& E = p.edges[e];
        if (E.right < 0 || !isCrease(E.type)) continue;
        ON_Line l(p.toWorld * now[size_t(E.a)], p.toWorld * now[size_t(E.b)]);
        (E.type == Type::Mountain ? r.mountain : r.valley).push_back(l);
    }
    return r;
}

// ---------------------------------------------------------------- the usual patterns

Sheet miura(int nx, int ny, double a, double b, double angle)
{
    Builder B;
    B.q = 1e-9 * std::max(a, b);
    const double dx = b * std::cos(angle), h = b * std::sin(angle);
    std::vector<std::vector<int>> id(size_t(nx + 1), std::vector<int>(size_t(ny + 1)));
    for (int j = 0; j <= ny; ++j)
        for (int i = 0; i <= nx; ++i) id[size_t(i)][size_t(j)] = B.v(i * a + (j % 2) * dx, j * h);
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) B.face({id[size_t(i)][size_t(j)], id[size_t(i + 1)][size_t(j)], id[size_t(i + 1)][size_t(j + 1)], id[size_t(i)][size_t(j + 1)]});
    // Zigzag columns alternate; along a straight row each crease is the odd one out at one of its ends (the side its
    // vertex's two acute sectors are on).
    auto t = [](int i) { return i % 2 ? 1 : -1; };
    for (int i = 1; i < nx; ++i)
        for (int j = 0; j < ny; ++j) (t(i) > 0 ? B.s.mountain : B.s.valley).push_back(B.line(id[size_t(i)][size_t(j)], id[size_t(i)][size_t(j + 1)]));
    for (int j = 1; j < ny; ++j)
        for (int i = 0; i < nx; ++i) {
            const int x = j % 2 ? t(i) : -t(i);
            (x > 0 ? B.s.mountain : B.s.valley).push_back(B.line(id[size_t(i)][size_t(j)], id[size_t(i + 1)][size_t(j)]));
        }
    return B.done();
}

namespace {
// Two rows of points (sorted by x) joined by triangles, sweeping along x.
void stitch(Builder& B, const std::vector<int>& lo, const std::vector<int>& hi)
{
    size_t i = 0, j = 0;
    while (i + 1 < lo.size() || j + 1 < hi.size()) {
        const bool advanceLo = j + 1 >= hi.size() || (i + 1 < lo.size() && B.p(lo[i + 1]).x <= B.p(hi[j + 1]).x + 1e-12);
        if (advanceLo) B.face({lo[i], lo[i + 1], hi[j]}), ++i;
        else B.face({lo[i], hi[j + 1], hi[j]}), ++j;
    }
}
}  // namespace

Sheet yoshimura(int nx, int ny, double w, double h)
{
    Builder B;
    B.q = 1e-9 * std::max(w, h);
    std::vector<std::vector<int>> rows(size_t(ny + 1));
    for (int j = 0; j <= ny; ++j) {
        if (j % 2 == 0)
            for (int i = 0; i <= nx; ++i) rows[size_t(j)].push_back(B.v(i * w, j * h));
        else {
            rows[size_t(j)].push_back(B.v(0, j * h));
            for (int i = 0; i < nx; ++i) rows[size_t(j)].push_back(B.v((i + 0.5) * w, j * h));
            rows[size_t(j)].push_back(B.v(nx * w, j * h));
        }
    }
    for (int j = 0; j < ny; ++j) stitch(B, rows[size_t(j)], rows[size_t(j + 1)]);
    // Rows valley, diagonals mountain; the half triangles' vertical sides are the outline.
    for (int f = 0; f < B.s.mesh.m_F.Count(); ++f) {
        const ON_MeshFace& F = B.s.mesh.m_F[f];
        for (int k = 0; k < 3; ++k) {
            const int a = F.vi[k], b = F.vi[(k + 1) % 3];
            if (a > b) continue;  // each inner edge once (listed twice is harmless anyway)
            const ON_3dPoint pa = B.p(a), pb = B.p(b);
            const bool rowLine = std::fabs(pa.y - pb.y) < 1e-12;
            const bool side = std::fabs(pa.x - pb.x) < 1e-12;
            if (side) continue;
            if (rowLine) {
                if (pa.y > 1e-12 && pa.y < ny * h - 1e-12) B.s.valley.push_back(ON_Line(pa, pb));
            } else
                B.s.mountain.push_back(ON_Line(pa, pb));
        }
    }
    return B.done();
}

Sheet waterbomb(int nx, int ny, double w, double h)
{
    Builder B;
    B.q = 1e-9 * std::max(w, h);
    const double W = nx * w;
    for (int r = 0; r < ny; ++r) {
        const double y0 = r * h, ym = y0 + h / 2, y1 = y0 + h;
        const double shift = r % 2 ? w / 2 : 0;
        // Cells (whole and, on offset rows, a half at each end).
        for (int k = -1; k <= nx; ++k) {
            const double x0 = k * w + shift, x1 = x0 + w, xm = x0 + w / 2;
            const double cl = std::max(x0, 0.0), cr = std::min(x1, W);
            if (cr - cl < 1e-9 * w) continue;
            const int C = B.v(std::clamp(xm, 0.0, W), ym);
            const bool leftHalf = x0 < -1e-12, rightHalf = x1 > W + 1e-12;
            // The cell's points: corners, middles of its sides, the bottom and top middles (corners of the next rows).
            const int BL = B.v(cl, y0), BR = B.v(cr, y0), TL = B.v(cl, y1), TR = B.v(cr, y1);
            const int LM = B.v(cl, ym), RM = B.v(cr, ym);
            const bool half = leftHalf || rightHalf;
            if (!half) {
                const int BM = B.v(xm, y0), TM = B.v(xm, y1);
                B.face({BL, BM, C}), B.face({BM, BR, C}), B.face({C, BR, RM}), B.face({C, RM, TR});
                B.face({C, TR, TM}), B.face({C, TM, TL}), B.face({C, TL, LM}), B.face({C, LM, BL});
                for (int c : {BL, BR, TR, TL}) B.s.valley.push_back(B.line(C, c));
                B.s.mountain.push_back(B.line(LM, C)), B.s.mountain.push_back(B.line(C, RM));
                B.s.facet.push_back(B.line(BM, C)), B.s.facet.push_back(B.line(TM, C));
                if (r > 0) B.s.autos.push_back(B.line(BL, BM)), B.s.autos.push_back(B.line(BM, BR));
            } else {
                // A half cell: its middle C is on the sheet's side, which is the outline.
                const int out = leftHalf ? BR : BL, top = leftHalf ? TR : TL, mid = leftHalf ? RM : LM;
                B.face({C, out, mid}), B.face({C, mid, top});
                B.face({leftHalf ? BL : BR, out, C}), B.face({leftHalf ? TL : TR, C, top});
                B.s.valley.push_back(B.line(C, out)), B.s.valley.push_back(B.line(C, top));
                B.s.mountain.push_back(B.line(C, mid));
                if (r > 0) B.s.autos.push_back(B.line(leftHalf ? BL : BR, out));
            }
            if (!half) {
                // The cells' upright sides inside a row stay flat panels' sides (they bend only a little).
                if (cl > 1e-12) B.s.facet.push_back(B.line(BL, LM)), B.s.facet.push_back(B.line(LM, TL));
            } else if (rightHalf && cl > 1e-12)
                B.s.facet.push_back(B.line(BL, LM)), B.s.facet.push_back(B.line(LM, TL));
        }
    }
    return B.done();
}

Sheet diagonalGrid(int rings, double size)
{
    Builder B;
    B.q = 1e-9 * size;
    const int n = std::max(1, rings);
    const int centre = B.v(0, 0);
    auto corner = [&](int k, int q) {
        const double r = size / 2 * k / n;
        static const double sx[4] = {1, -1, -1, 1}, sy[4] = {1, 1, -1, -1};
        return B.v(sx[q] * r, sy[q] * r);
    };
    for (int q = 0; q < 4; ++q) {
        const int q2 = (q + 1) % 4;
        B.face({centre, corner(1, q), corner(1, q2)});
        for (int k = 2; k <= n; ++k) {
            const int a = corner(k - 1, q), b = corner(k - 1, q2), c = corner(k, q2), d = corner(k, q);
            // The trapezoid cut in two, the cut turning each ring.
            if (k % 2) B.face({a, d, c}), B.face({a, c, b}), B.s.facet.push_back(B.line(a, c));
            else B.face({a, d, b}), B.face({b, d, c}), B.s.facet.push_back(B.line(b, d));
        }
        for (int k = 1; k < n; ++k) (k % 2 ? B.s.mountain : B.s.valley).push_back(B.line(corner(k, q), corner(k, q2)));
        for (int k = 1; k <= n; ++k) B.s.autos.push_back(B.line(corner(k - 1, q), corner(k, q)));
    }
    return B.done();  // corner(0, q) is the centre: the first piece of each diagonal starts there
}

// ---------------------------------------------------------------- making

namespace {

std::shared_ptr<ON_Mesh> prism(const std::vector<ON_3dPoint>& bottom, const ON_3dVector& up)
{
    auto m = std::make_shared<ON_Mesh>();
    const int n = int(bottom.size());
    for (int i = 0; i < n; ++i) m->SetVertex(i, bottom[size_t(i)]);
    for (int i = 0; i < n; ++i) m->SetVertex(n + i, bottom[size_t(i)] + up);
    // Bottom faces down (reversed fan), top faces up, sides outward (the polygon runs counter-clockwise about `up`).
    for (int i = 1; i + 1 < n; ++i) m->SetTriangle(m->m_F.Count(), 0, i + 1, i);
    for (int i = 1; i + 1 < n; ++i) m->SetTriangle(m->m_F.Count(), n, n + i, n + i + 1);
    for (int i = 0; i < n; ++i) {
        const int j = (i + 1) % n;
        m->SetQuad(m->m_F.Count(), i, j, n + j, n + i);
    }
    m->ComputeFaceNormals();
    m->ComputeVertexNormals();
    return m;
}

bool lineThrough(const std::vector<ON_Line>& lines, const ON_3dPoint& a, const ON_3dPoint& b, double tol)
{
    for (const ON_Line& l : lines)
        if (l.MinimumDistanceTo(a) <= tol && l.MinimumDistanceTo(b) <= tol) return true;
    return false;
}

}  // namespace

std::vector<std::shared_ptr<ON_Mesh>> thickPanels(const ON_Mesh& folded, const std::vector<ON_Line>& creases, double thickness, double gap, int side, double tol)
{
    std::vector<std::shared_ptr<ON_Mesh>> out;
    for (int f = 0; f < folded.m_F.Count(); ++f) {
        const ON_MeshFace& F = folded.m_F[f];
        std::vector<ON_3dPoint> q;
        for (int i = 0; i < (F.IsQuad() ? 4 : 3); ++i) q.push_back(pointAt(folded, F.vi[i]));
        ON_3dVector n = newell(q);
        if (!n.Unitize()) continue;
        const ON_Plane pl(q[0], n);
        const size_t k = q.size();
        // Each side moved in by its set-back (half the gap on a crease), then the corners where the moved sides meet.
        std::vector<ON_3dPoint> base(k), dir(k);
        std::vector<ON_3dVector> d(k);
        for (size_t i = 0; i < k; ++i) {
            const ON_3dPoint a = q[i], b = q[(i + 1) % k];
            d[i] = b - a;
            d[i].Unitize();
            const ON_3dVector inward = ON_CrossProduct(n, d[i]);
            const double back = lineThrough(creases, a, b, tol) ? gap / 2 : 0;
            base[i] = a + inward * back;
        }
        std::vector<ON_3dPoint> poly(k);
        for (size_t i = 0; i < k; ++i) {
            const size_t p = (i + k - 1) % k;
            // base[p] + s d[p] = base[i] + t d[i], in the plane.
            const ON_3dVector w = base[i] - base[p];
            const ON_3dVector c = ON_CrossProduct(d[p], d[i]);
            const double cc = c * c;
            if (cc < 1e-24) {
                poly[i] = base[i];
                continue;
            }
            const double s = ON_CrossProduct(w, d[i]) * c / cc;
            poly[i] = base[p] + d[p] * s;
        }
        const double z0 = side < 0 ? -thickness : side > 0 ? 0 : -thickness / 2;
        for (ON_3dPoint& x : poly) x = x + n * z0;
        out.push_back(prism(poly, n * thickness));
    }
    return out;
}

std::vector<std::shared_ptr<ON_Mesh>> knuckles(const std::vector<ON_Line>& creases, double size, int count, double gap)
{
    std::vector<std::shared_ptr<ON_Mesh>> out;
    const int sides = 16;
    for (const ON_Line& l : creases) {
        const double L = l.Length();
        const double each = (L - (count + 1) * gap) / std::max(1, count);
        if (each <= 0 || count < 1) continue;
        ON_3dVector ax = l.Direction();
        ax.Unitize();
        ON_3dVector u = ax.Perpendicular(ax);
        u.Unitize();
        const ON_3dVector v = ON_CrossProduct(ax, u);
        for (int c = 0; c < count; ++c) {
            const ON_3dPoint s = l.from + ax * (gap + c * (each + gap));
            std::vector<ON_3dPoint> ring;
            for (int i = 0; i < sides; ++i) {
                const double t = 2 * ON_PI * i / sides;
                ring.push_back(s + (u * std::cos(t) + v * std::sin(t)) * (size / 2));
            }
            out.push_back(prism(ring, ax * each));
        }
    }
    return out;
}

std::vector<std::shared_ptr<ON_Mesh>> grooves(const std::vector<ON_Line>& creases, const std::vector<int>& sign, const ON_3dVector& up0, double thickness,
                                              double depth, double angle)
{
    std::vector<std::shared_ptr<ON_Mesh>> out;
    ON_3dVector up = up0;
    up.Unitize();
    const double half = depth * std::tan(std::clamp(angle, 0.01, ON_PI - 0.01) / 2);
    const double over = 0.01 * std::max(depth, 1e-9);  // past the face, so a boolean cuts cleanly
    for (size_t i = 0; i < creases.size(); ++i) {
        const ON_Line& l = creases[i];
        ON_3dVector ax = l.Direction();
        if (!ax.Unitize()) continue;
        const ON_3dVector across = ON_CrossProduct(up, ax);
        // A valley closes over the sheet (cut from the top face down), a mountain under it (cut from the bottom up).
        const bool valley = i < sign.size() && sign[i] < 0;
        const ON_3dPoint face = valley ? l.from + up * over : l.from - up * (thickness + over);
        const ON_3dPoint tip = valley ? l.from - up * depth : l.from - up * (thickness - depth);
        std::vector<ON_3dPoint> tri = {face - across * half, face + across * half, tip};
        // Counter-clockwise about the crease's direction.
        if (ON_CrossProduct(tri[1] - tri[0], tri[2] - tri[0]) * ax < 0) std::swap(tri[0], tri[1]);
        out.push_back(prism(tri, l.to - l.from));
    }
    return out;
}

std::vector<ON_Polyline> slots(const std::vector<ON_Line>& creases, const ON_3dVector& up0, double size, int count, double gap)
{
    std::vector<ON_Polyline> out;
    ON_3dVector up = up0;
    up.Unitize();
    for (const ON_Line& l : creases) {
        const double L = l.Length();
        const double each = (L - (count + 1) * gap) / std::max(1, count);
        if (each <= 0 || count < 1) continue;
        ON_3dVector ax = l.Direction();
        ax.Unitize();
        const ON_3dVector across = ON_CrossProduct(up, ax) * (size / 2);
        for (int c = 0; c < count; ++c) {
            const ON_3dPoint s = l.from + ax * (gap + c * (each + gap)), e = s + ax * each;
            ON_Polyline pl;
            pl.Append(s - across), pl.Append(e - across), pl.Append(e + across), pl.Append(s + across), pl.Append(s - across);
            out.push_back(pl);
        }
    }
    return out;
}

ON_Polyline glueTab(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dVector& outward0, double width, double angle)
{
    ON_3dVector d = b - a;
    const double L = d.Length();
    d.Unitize();
    ON_3dVector out = outward0;
    out.Unitize();
    double in = width / std::tan(std::clamp(angle, 0.05, ON_PI / 2));
    double w = width;
    if (2 * in > L * 0.98) {
        // Too short for its ends: a triangle-ish tab no deeper than its slopes allow.
        in = L * 0.49;
        w = in * std::tan(std::clamp(angle, 0.05, ON_PI / 2));
    }
    ON_Polyline pl;
    pl.Append(a), pl.Append(a + out * w + d * in), pl.Append(b + out * w - d * in), pl.Append(b), pl.Append(a);
    return pl;
}

}  // namespace dn::nodes::origami

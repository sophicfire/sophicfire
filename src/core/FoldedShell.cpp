// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/FoldedShell.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <tuple>
#include <unordered_map>

#include "core/SubDNet.h"

namespace dn {

namespace {

constexpr double kPi = 3.14159265358979323846;

double cross(const ON_2dVector& a, const ON_2dVector& b) { return a.x * b.y - a.y * b.x; }

// Where the line a-b meets the line c-d (both endless): the point, t along a-b and u along c-d (0 at a / c, 1 at b / d).
struct Hit {
    ON_2dPoint p;
    double t = 0, u = 0;
};
std::optional<Hit> meet(const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& c, const ON_2dPoint& d)
{
    const ON_2dVector ab = b - a, cd = d - c;
    const double den = cross(ab, cd);
    if (std::abs(den) < 1e-10) return std::nullopt;
    const ON_2dVector ac = c - a;
    Hit h;
    h.t = cross(ac, cd) / den;
    h.u = cross(ac, ab) / den;
    h.p = a + ab * h.t;
    return h;
}

double angleOf(const ON_2dVector& v) { return std::atan2(v.y, v.x); }
double angleDiff(double a, double b)
{
    double d = a - b;
    while (d > kPi) d -= 2 * kPi;
    while (d < -kPi) d += 2 * kPi;
    return std::abs(d);
}

// Points within `eps` of each other share one index (a grid of cells `eps` wide, the cells round each looked at).
class Welder {
public:
    explicit Welder(double eps) : m_eps(eps) {}
    template <class Make>
    int find(double x, double y, Make make)
    {
        const long long cx = std::llround(x / m_eps), cy = std::llround(y / m_eps);
        int best = -1;
        double bestD = m_eps;
        for (long long i = cx - 1; i <= cx + 1; ++i)
            for (long long j = cy - 1; j <= cy + 1; ++j) {
                auto it = m_cells.find(key(i, j));
                if (it == m_cells.end()) continue;
                for (const auto& [idx, px, py] : it->second) {
                    const double d = std::hypot(px - x, py - y);
                    if (d < bestD) bestD = d, best = idx;
                }
            }
        if (best >= 0) return best;
        const int idx = make();
        m_cells[key(cx, cy)].push_back({idx, x, y});
        return idx;
    }

private:
    static long long key(long long i, long long j) { return i * 73856093LL ^ j * 19349663LL; }
    double m_eps;
    std::unordered_map<long long, std::vector<std::tuple<int, double, double>>> m_cells;
};

}  // namespace

int FoldedShellGraph::degree(int node) const
{
    int n = 0;
    for (const auto& [a, b] : edges) n += (a == node) + (b == node);
    return n;
}

FoldedShellGraph foldedShellGraph(const std::vector<std::pair<ON_2dPoint, ON_2dPoint>>& pieces, double tol)
{
    tol = std::max(tol, 1e-9);
    const size_t n = pieces.size();
    std::vector<std::vector<double>> cuts(n, std::vector<double>{0.0, 1.0});
    for (size_t i = 0; i < n; ++i)
        for (size_t j = i + 1; j < n; ++j) {
            const auto& [a, b] = pieces[i];
            const auto& [c, d] = pieces[j];
            const double li = a.DistanceTo(b), lj = c.DistanceTo(d);
            if (li <= tol || lj <= tol) continue;
            const auto h = meet(a, b, c, d);
            if (!h) continue;
            const double ti = tol / li, tj = tol / lj;
            if (h->t < -ti || h->t > 1 + ti || h->u < -tj || h->u > 1 + tj) continue;
            cuts[i].push_back(std::clamp(h->t, 0.0, 1.0));
            cuts[j].push_back(std::clamp(h->u, 0.0, 1.0));
        }
    FoldedShellGraph g;
    auto node = [&](const ON_2dPoint& p) {
        for (size_t k = 0; k < g.nodes.size(); ++k)
            if (g.nodes[k].DistanceTo(p) <= tol) return int(k);
        g.nodes.push_back(p);
        return int(g.nodes.size() - 1);
    };
    std::set<std::pair<int, int>> have;
    for (size_t i = 0; i < n; ++i) {
        auto& ts = cuts[i];
        std::sort(ts.begin(), ts.end());
        const auto& [a, b] = pieces[i];
        int last = -1;
        for (double t : ts) {
            const int k = node(a + (b - a) * t);
            if (last >= 0 && k != last) {
                const auto key = std::minmax(last, k);
                if (have.insert(key).second) g.edges.push_back({last, k});
            }
            last = k;
        }
    }
    return g;
}

std::vector<std::vector<FoldedShellLine>> foldedShellLines(const FoldedShellGraph& g, double width, int folds)
{
    // WIRE SIM's computeAll: each edge a rectangle; where edges meet, the long edges facing each other are cut at their
    // crossing (the miter point) and a miter line runs from there to the node; fold lines end on the miter lines.
    const double hw = width / 2;
    const size_t ne = g.edges.size();
    using Rect = std::array<ON_2dPoint, 4>;  // from+left, to+left, to-right, from-right
    std::vector<Rect> rects(ne);
    for (size_t e = 0; e < ne; ++e) {
        const ON_2dPoint f = g.nodes[size_t(g.edges[e].first)], t = g.nodes[size_t(g.edges[e].second)];
        ON_2dVector d = t - f;
        const double len = d.Length() > 0 ? d.Length() : 1;
        const ON_2dVector p(-d.y / len, d.x / len);
        rects[e] = {f + p * hw, t + p * hw, t - p * hw, f - p * hw};
    }
    // Each node's edges by their direction from it.
    std::map<int, std::vector<std::pair<int, int>>> adj;  // node -> (edge, other node)
    for (size_t e = 0; e < ne; ++e) {
        adj[g.edges[e].first].push_back({int(e), g.edges[e].second});
        adj[g.edges[e].second].push_back({int(e), g.edges[e].first});
    }
    for (auto& [n, list] : adj) {
        const ON_2dPoint c = g.nodes[size_t(n)];
        std::stable_sort(list.begin(), list.end(), [&](const auto& a, const auto& b) {
            return angleOf(g.nodes[size_t(a.second)] - c) < angleOf(g.nodes[size_t(b.second)] - c);
        });
    }
    auto degree = [&](int n) { return adj.count(n) ? int(adj[n].size()) : 0; };

    struct Corner {
        ON_2dPoint corner, a, b;  // the corner and the long edge from it
        bool left;
    };
    auto corners = [&](int e, int n) -> std::array<Corner, 2> {
        const Rect& r = rects[size_t(e)];
        if (g.edges[size_t(e)].first == n) return {Corner{r[0], r[0], r[1], true}, Corner{r[3], r[3], r[2], false}};
        return {Corner{r[1], r[1], r[0], true}, Corner{r[2], r[2], r[3], false}};
    };
    struct Ends {
        std::optional<ON_2dPoint> left, right;
    };
    std::vector<std::array<Ends, 2>> trim(ne);                                 // [edge][0 from, 1 to]
    std::vector<std::array<std::vector<std::pair<ON_2dPoint, ON_2dPoint>>, 2>> miters(ne);  // miter lines at each end
    for (auto& [n, list] : adj) {
        if (list.size() < 2) continue;
        const ON_2dPoint c = g.nodes[size_t(n)];
        for (size_t j = 0; j < list.size(); ++j) {
            const auto& eA = list[j];
            const auto& eB = list[(j + 1) % list.size()];
            const double angA = angleOf(g.nodes[size_t(eA.second)] - c), angB = angleOf(g.nodes[size_t(eB.second)] - c);
            double diff = angB - angA;
            if (diff < 0) diff += 2 * kPi;
            const double gm = angA + diff / 2;
            auto nearer = [&](const std::array<Corner, 2>& cs) {
                return angleDiff(angleOf(cs[0].corner - c), gm) < angleDiff(angleOf(cs[1].corner - c), gm) ? cs[0] : cs[1];
            };
            const Corner cA = nearer(corners(eA.first, n)), cB = nearer(corners(eB.first, n));
            const auto ix = meet(cA.a, cA.b, cB.a, cB.b);
            if (!ix) continue;
            const int ak = g.edges[size_t(eA.first)].first == n ? 0 : 1;
            const int bk = g.edges[size_t(eB.first)].first == n ? 0 : 1;
            (cA.left ? trim[size_t(eA.first)][size_t(ak)].left : trim[size_t(eA.first)][size_t(ak)].right) = ix->p;
            (cB.left ? trim[size_t(eB.first)][size_t(bk)].left : trim[size_t(eB.first)][size_t(bk)].right) = ix->p;
            miters[size_t(eA.first)][size_t(ak)].push_back({ix->p, c});
            miters[size_t(eB.first)][size_t(bk)].push_back({ix->p, c});
        }
    }

    std::vector<std::vector<FoldedShellLine>> out(ne);
    for (size_t e = 0; e < ne; ++e) {
        const Rect& r = rects[e];
        const bool fixFrom = degree(g.edges[e].first) <= 1, fixTo = degree(g.edges[e].second) <= 1;
        auto& lines = out[e];
        const Ends& tf = trim[e][0];
        const Ends& tt = trim[e][1];
        lines.push_back({tf.left.value_or(r[0]), tt.left.value_or(r[1]), fixFrom, fixTo});
        for (int i = 1; i < folds; ++i) {
            const double t = double(i) / folds;
            ON_2dPoint f = r[0] + (r[3] - r[0]) * t, to = r[1] + (r[2] - r[1]) * t;
            // Cut on a miter line of this end. Unlike WIRE SIM, only where the fold meets the miter line itself (not
            // its extension), so at a T the strips running on keep their folds square and meet edge to edge.
            auto cutAt = [&](int end, bool atFrom) -> std::optional<ON_2dPoint> {
                std::optional<ON_2dPoint> best;
                double bestT = atFrom ? -1e300 : 1e300;
                for (const auto& [m0, m1] : miters[e][size_t(end)]) {
                    const auto h = meet(f, to, m0, m1);
                    if (!h || h->u < -1e-6 || h->u > 1 + 1e-6) continue;
                    if (atFrom ? (h->t > -0.5 && h->t < 0.99 && h->t > bestT) : (h->t > 0.01 && h->t < 1.5 && h->t < bestT)) {
                        bestT = h->t;
                        best = h->p;
                    }
                }
                return best;
            };
            const auto nf = cutAt(0, true);
            const auto nt = cutAt(1, false);
            if (!fixFrom && nf) f = *nf;
            if (!fixTo && nt) to = *nt;
            lines.push_back({f, to, fixFrom, fixTo});
        }
        lines.push_back({tf.right.value_or(r[3]), tt.right.value_or(r[2]), fixFrom, fixTo});
    }
    return out;
}

FoldedShellSim buildFoldedShell(const FoldedShellGraph& g, const FoldedShellOptions& o, const std::vector<ON_2dPoint>& pins,
                                std::string* why)
{
    FoldedShellSim s;
    s.force = o.force;
    const int folds = std::max(1, o.folds), sub = std::max(1, o.segments);
    if (g.edges.empty()) {
        if (why) *why = "No centerlines to make strips from.";
        return s;
    }
    const auto lines = foldedShellLines(g, o.width, folds);
    // Points closer than WIRE SIM's 0.5 at its width of 40 are one (scaled with the width).
    Welder weld(std::max(o.width / 80, 1e-9));
    const double ridgeK = o.ridge / 100, valleyK = o.valley / 100;
    for (size_t e = 0; e < lines.size(); ++e) {
        FoldedShellSim::Strip st;
        const auto& ls = lines[e];
        for (size_t li = 0; li < ls.size(); ++li) {
            const FoldedShellLine& l = ls[li];
            const int kind = li == 0 || li + 1 == ls.size() ? FoldedShellSim::Edge
                             : li % 2 == 1                  ? FoldedShellSim::Ridge
                                                            : FoldedShellSim::Valley;
            const double k = kind == FoldedShellSim::Ridge ? ridgeK : valleyK;
            std::vector<int> row;
            for (int j = 0; j <= sub; ++j) {
                const double t = double(j) / sub;
                const ON_2dPoint p = l.from + (l.to - l.from) * t;
                const bool fix = (j == 0 && l.fixFrom) || (j == sub && l.fixTo);
                const int idx = weld.find(p.x, p.y, [&] {
                    s.pos.push_back(ON_3dPoint(p.x, p.y, 0));
                    s.prev.push_back(ON_3dPoint(p.x, p.y, 0));
                    s.fixed.push_back(0);
                    return int(s.pos.size() - 1);
                });
                if (fix && o.supports == FoldedShellSupports::Ends) s.fixed[size_t(idx)] = 1;
                row.push_back(idx);
            }
            // Along the line: its own length, the fold's stiffness.
            for (int j = 0; j < sub; ++j)
                if (row[size_t(j)] != row[size_t(j + 1)])
                    s.constraints.push_back({row[size_t(j)], row[size_t(j + 1)],
                                             s.pos[size_t(row[size_t(j)])].DistanceTo(s.pos[size_t(row[size_t(j + 1)])]), k, false});
            st.grid.push_back(std::move(row));
            st.kind.push_back(kind);
        }
        // Across: the spacing in the plane kept, the height free.
        for (size_t li = 0; li + 1 < st.grid.size(); ++li)
            for (int j = 0; j <= sub; ++j) {
                const int a = st.grid[li][size_t(j)], b = st.grid[li + 1][size_t(j)];
                if (a == b) continue;
                const double dx = s.pos[size_t(a)].x - s.pos[size_t(b)].x, dy = s.pos[size_t(a)].y - s.pos[size_t(b)].y;
                s.constraints.push_back({a, b, std::hypot(dx, dy), 1.0, true});
            }
        st.capFrom = ls.front().fixFrom;
        st.capTo = ls.front().fixTo;
        // Faces up: a face runs (line r, j) -> (r + 1, j) -> (r + 1, j + 1) -> (r, j + 1), anticlockwise seen from
        // above when "across" turns clockwise to "along"; otherwise the strip's faces are turned round.
        if (st.grid.size() >= 2) {
            const ON_3dPoint& a = s.pos[size_t(st.grid[0][0])];
            const ON_3dPoint& b = s.pos[size_t(st.grid[0][size_t(sub)])];
            const ON_3dPoint& c = s.pos[size_t(st.grid[1][0])];
            st.flipped = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x) > 0;
        }
        s.strips.push_back(std::move(st));
    }
    if (o.supports == FoldedShellSupports::Pick) {
        for (const ON_2dPoint& pin : pins) {
            int nearest = -1;
            double nd = 1e300;
            bool any = false;
            for (size_t i = 0; i < s.pos.size(); ++i) {
                const double d = std::hypot(s.pos[i].x - pin.x, s.pos[i].y - pin.y);
                if (d <= o.width / 2) s.fixed[i] = 1, any = true;
                if (d < nd) nd = d, nearest = int(i);
            }
            if (!any && nearest >= 0) s.fixed[size_t(nearest)] = 1;
        }
    }
    if (std::none_of(s.fixed.begin(), s.fixed.end(), [](char f) { return f != 0; })) {
        if (why)
            *why = o.supports == FoldedShellSupports::Pick
                       ? "Nothing holds the shell down: click support points."
                       : "Nothing holds the shell down: the centerlines have no free ends. Use Supports=Pick.";
        s.strips.clear();
    }
    return s;
}

void FoldedShellSim::step(int n)
{
    // WIRE SIM's stepSim.
    constexpr double dt = 0.016, damp = 0.98;
    const double up = force * 0.1 * dt * dt;
    std::vector<ON_3dPoint> before;
    for (int it = 0; it < n; ++it) {
        before = pos;
        for (size_t i = 0; i < pos.size(); ++i) {
            if (fixed[i]) continue;
            ON_3dPoint& p = pos[i];
            ON_3dPoint& q = prev[i];
            const ON_3dVector v = (p - q) * damp;
            q = p;
            p.x += v.x;
            p.y += v.y;
            p.z += v.z + up;
            p.z = p.z < 0 ? (q.z = 0, 0.0) : p.z;
        }
        for (int pass = 0; pass < 4; ++pass)
            for (const Constraint& c : constraints) {
                const bool fa = fixed[size_t(c.a)], fb = fixed[size_t(c.b)];
                if (fa && fb) continue;
                ON_3dPoint& a = pos[size_t(c.a)];
                ON_3dPoint& b = pos[size_t(c.b)];
                const double dx = b.x - a.x, dy = b.y - a.y, dz = c.flat ? 0 : b.z - a.z;
                double dist = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (!(dist > 0)) dist = 0.001;
                const double diff = (dist - c.rest) / dist * c.stiff;
                const ON_3dVector m(dx * diff, dy * diff, dz * diff);
                if (fa) b -= m;
                else if (fb) a += m;
                else a += m * 0.5, b -= m * 0.5;
            }
        double most = 0;
        for (size_t i = 0; i < pos.size(); ++i) most = std::max(most, pos[i].DistanceTo(before[i]));
        lastMove = most;
        ++steps;
    }
}

namespace {

ON_3dPoint world(const FoldedShellSim& s, int i, const ON_Xform& xf) { return xf * s.pos[size_t(i)]; }

std::vector<ON_3dPoint> polyline(const FoldedShellSim& s, const std::vector<int>& idx, const ON_Xform& xf)
{
    std::vector<ON_3dPoint> out;
    for (size_t k = 0; k < idx.size(); ++k)
        if (k == 0 || idx[k] != idx[k - 1]) out.push_back(world(s, idx[k], xf));
    return out;
}

// The quads of the net (each turning anticlockwise seen from above), corners that coincide dropped.
std::vector<std::vector<int>> quads(const FoldedShellSim& s)
{
    std::vector<std::vector<int>> out;
    for (const auto& st : s.strips)
        for (size_t r = 0; r + 1 < st.grid.size(); ++r)
            for (size_t j = 0; j + 1 < st.grid[r].size(); ++j) {
                std::vector<int> f = {st.grid[r][j], st.grid[r + 1][j], st.grid[r + 1][j + 1], st.grid[r][j + 1]};
                if (st.flipped) std::reverse(f.begin(), f.end());
                std::vector<int> g;
                for (int v : f)
                    if (std::find(g.begin(), g.end(), v) == g.end()) g.push_back(v);
                if (g.size() >= 3) out.push_back(std::move(g));
            }
    return out;
}

std::set<std::pair<int, int>> foldEdges(const FoldedShellSim& s)
{
    std::set<std::pair<int, int>> out;
    for (const auto& st : s.strips)
        for (size_t r = 0; r < st.grid.size(); ++r) {
            if (st.kind[r] == FoldedShellSim::Edge) continue;
            for (size_t j = 0; j + 1 < st.grid[r].size(); ++j)
                if (st.grid[r][j] != st.grid[r][j + 1]) out.insert(SubDNet::key(st.grid[r][j], st.grid[r][j + 1]));
        }
    return out;
}

}  // namespace

FoldedShellLines foldedShellPolylines(const FoldedShellSim& s, const ON_Xform& xf)
{
    FoldedShellLines out;
    for (const auto& st : s.strips) {
        for (size_t r = 0; r < st.grid.size(); ++r) {
            auto pl = polyline(s, st.grid[r], xf);
            if (pl.size() < 2) continue;
            (st.kind[r] == FoldedShellSim::Ridge ? out.ridge : st.kind[r] == FoldedShellSim::Valley ? out.valley : out.edge)
                .push_back(std::move(pl));
        }
        // The free ends across the strip.
        for (int end = 0; end < 2; ++end) {
            if (!(end == 0 ? st.capFrom : st.capTo)) continue;
            std::vector<int> col;
            for (const auto& row : st.grid) col.push_back(end == 0 ? row.front() : row.back());
            auto pl = polyline(s, col, xf);
            if (pl.size() >= 2) out.edge.push_back(std::move(pl));
        }
    }
    return out;
}

std::unique_ptr<ON_SubD> foldedShellSubD(const FoldedShellSim& s, const ON_Xform& xf, std::string* why)
{
    SubDNet net;
    for (size_t i = 0; i < s.pos.size(); ++i) net.pts.push_back(world(s, int(i), xf));
    net.faces = quads(s);
    const auto creases = foldEdges(s);
    // Only edges between two faces can be creases (open edges are creased anyway).
    for (const auto& k : creases)
        if (net.facesOf(k.first, k.second).size() == 2) net.creases.insert(k);
    return subdOfNet(net, nullptr, why);
}

std::unique_ptr<ON_Mesh> foldedShellMesh(const FoldedShellSim& s, const ON_Xform& xf)
{
    const auto fs = quads(s);
    auto m = std::make_unique<ON_Mesh>(int(fs.size()), int(s.pos.size()), false, false);
    for (size_t i = 0; i < s.pos.size(); ++i) m->SetVertex(int(i), world(s, int(i), xf));
    int fi = 0;
    for (const auto& f : fs) {
        if (f.size() == 4) m->SetQuad(fi++, f[0], f[1], f[2], f[3]);
        else m->SetTriangle(fi++, f[0], f[1], f[2]);
    }
    m->ComputeVertexNormals();
    m->Compact();
    return m;
}

std::vector<std::unique_ptr<ON_NurbsSurface>> foldedShellSurfaces(const FoldedShellSim& s, const ON_Xform& xf)
{
    std::vector<std::unique_ptr<ON_NurbsSurface>> out;
    for (const auto& st : s.strips)
        for (size_t r = 0; r + 1 < st.grid.size(); ++r) {
            const int n = int(st.grid[r].size());
            const int order = std::min(4, n);
            auto srf = std::make_unique<ON_NurbsSurface>(3, false, 2, order, 2, n);
            srf->m_knot[0][0] = 0, srf->m_knot[0][1] = 1;
            ON_MakeClampedUniformKnotVector(order, n, srf->m_knot[1], 1.0);
            for (int j = 0; j < n; ++j) {
                const size_t a = st.flipped ? r + 1 : r, b = st.flipped ? r : r + 1;
                srf->SetCV(0, j, world(s, st.grid[a][size_t(j)], xf));
                srf->SetCV(1, j, world(s, st.grid[b][size_t(j)], xf));
            }
            out.push_back(std::move(srf));
        }
    return out;
}

int foldedShellFoldSegments(const FoldedShellSim& s) { return int(foldEdges(s).size()); }

}  // namespace dn

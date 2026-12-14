// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "FlatPanels.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <map>
#include <numeric>
#include <queue>

#include "core/ExtrudeSrf.h"
#include "core/Interrupt.h"
#include "core/Meshing.h"
#include "core/SubD.h"
#include "core/SurfacePanels.h"
#include "core/Tr.h"
#include "core/UrbanPlan.h"

namespace dn {

namespace {

using Patch = FlatPanelBase::Patch;
using Complex = std::complex<double>;
using Shape = std::array<Complex, 4>;

// ---------------------------------------------------------------- a SubD as rectangular blocks of its net

// The SubD's quads gathered into the largest rectangles their net allows, so a panel can be larger than a quad: the lines
// through points that do not have four quads round them, and the creases, are the blocks' edges.
class Blocks {
public:
    explicit Blocks(const std::vector<SubDLimitQuad>& quads) : m_q(quads)
    {
        std::map<std::pair<unsigned, unsigned>, int> ids;
        m_edge.resize(quads.size());
        for (size_t f = 0; f < quads.size(); ++f)
            for (int k = 0; k < 4; ++k) {
                const unsigned a = quads[f].vertex[size_t(k)], b = quads[f].vertex[size_t((k + 1) % 4)];
                const auto [it, fresh] = ids.try_emplace({std::min(a, b), std::max(a, b)}, int(m_e.size()));
                if (fresh) m_e.push_back({a, b, {}, false});
                m_edge[f][size_t(k)] = it->second;
                m_e[size_t(it->second)].at.push_back({int(f), k});
            }
        for (size_t e = 0; e < m_e.size(); ++e) m_v[m_e[e].a].edges.push_back(int(e)), m_v[m_e[e].b].edges.push_back(int(e));
        for (const auto& q : quads)
            for (size_t k = 0; k < 4; ++k) {
                Vertex& v = m_v[q.vertex[k]];
                ++v.faces;
                v.corner |= q.corner[k];
            }
        for (size_t e = 0; e < m_e.size(); ++e) {
            const Edge& x = m_e[e];
            if (x.at.size() != 2) m_v[x.a].open = m_v[x.b].open = true;
            if (x.at.size() != 2 || quads[size_t(x.at[0].first)].crease[size_t(x.at[0].second)]) mark(int(e));
        }
        for (auto& [id, v] : m_v) {
            const bool plain = v.open ? v.faces == 2 && v.edges.size() == 3 && !v.corner : v.faces == 4 && v.edges.size() == 4;
            if (!plain)
                for (int e : v.edges) mark(e);
        }
        spread();
        for (int tries = 0; !gather(); ++tries)
            if (tries > 400)
                for (size_t e = 0; e < m_e.size(); ++e) m_e[e].cut = true;
    }
    struct Cell {
        int quad = 0, turn = 0;  // its corner `turn` is the block's lower left
    };
    struct Block {
        int a = 0, b = 0;  // quads each way
        std::vector<Cell> cells;
        const Cell& at(int i, int j) const { return cells[size_t(j * a + i)]; }
    };
    std::vector<Block> blocks;
    unsigned corner(const Cell& c, int k) const { return m_q[size_t(c.quad)].vertex[size_t((c.turn + k) % 4)]; }

private:
    struct Edge {
        unsigned a, b;
        std::vector<std::pair<int, int>> at;  // quad, its side
        bool cut;
    };
    struct Vertex {
        std::vector<int> edges;
        int faces = 0;
        bool open = false, corner = false;
    };
    void mark(int e)
    {
        if (!m_e[size_t(e)].cut) m_e[size_t(e)].cut = true, m_queue.push(e);
    }
    bool touch(int e, int f) const  // two edges that share a quad
    {
        for (const auto& x : m_e[size_t(e)].at)
            for (const auto& y : m_e[size_t(f)].at)
                if (x.first == y.first) return true;
        return false;
    }
    void spread()
    {
        while (!m_queue.empty()) {
            const int e = m_queue.front();
            m_queue.pop();
            for (unsigned id : {m_e[size_t(e)].a, m_e[size_t(e)].b}) {
                const Vertex& v = m_v[id];
                if (v.open || v.faces != 4 || v.edges.size() != 4) continue;
                for (int f : v.edges)
                    if (f != e && !touch(e, f)) mark(f);
            }
        }
    }
    bool gather()
    {
        struct Place {
            int x = 0, y = 0, turn = 0, block = -1;
        };
        std::vector<Place> at(m_q.size());
        blocks.clear();
        for (size_t first = 0; first < m_q.size(); ++first) {
            if (at[first].block >= 0) continue;
            const int id = int(blocks.size());
            std::vector<int> members = {int(first)};
            at[first] = {0, 0, 0, id};
            for (size_t n = 0; n < members.size(); ++n) {
                const int f = members[n];
                const Place p = at[size_t(f)];
                for (int d = 0; d < 4; ++d) {  // below, right, above, left
                    const int e = m_edge[size_t(f)][size_t((p.turn + d) % 4)];
                    const Edge& x = m_e[size_t(e)];
                    if (x.cut || x.at.size() != 2) continue;
                    const auto [g, side] = x.at[0].first == f && x.at[0].second == (p.turn + d) % 4 ? x.at[1] : x.at[0];
                    const Place want{p.x + (d == 1) - (d == 3), p.y + (d == 2) - (d == 0), ((side - d - 2) % 4 + 8) % 4, id};
                    Place& has = at[size_t(g)];
                    if (has.block < 0) {
                        has = want;
                        members.push_back(g);
                    } else if (has.x != want.x || has.y != want.y || has.turn != want.turn) {
                        mark(e);  // it closes on itself: cut here
                        spread();
                        return false;
                    }
                }
            }
            int x0 = 0, x1 = 0, y0 = 0, y1 = 0;
            for (int f : members) {
                const Place& p = at[size_t(f)];
                x0 = std::min(x0, p.x), x1 = std::max(x1, p.x), y0 = std::min(y0, p.y), y1 = std::max(y1, p.y);
            }
            Block b;
            b.a = x1 - x0 + 1, b.b = y1 - y0 + 1;
            if (long(b.a) * b.b != long(members.size())) {
                for (int f : members)
                    for (int e : m_edge[size_t(f)]) mark(e);
                spread();
                return false;
            }
            b.cells.resize(members.size());
            for (int f : members) b.cells[size_t((at[size_t(f)].y - y0) * b.a + at[size_t(f)].x - x0)] = {f, at[size_t(f)].turn};
            blocks.push_back(std::move(b));
        }
        return true;
    }

    const std::vector<SubDLimitQuad>& m_q;
    std::vector<std::array<int, 4>> m_edge;
    std::vector<Edge> m_e;
    std::map<unsigned, Vertex> m_v;
    std::queue<int> m_queue;
};

// A smooth surface through a grid of points, at i + fu, j + fv.
struct PointGrid {
    int a = 0, b = 0;  // spans
    std::vector<ON_3dPoint> p;
    const ON_3dPoint& at(int i, int j) const { return p[size_t(j * (a + 1) + i)]; }
    static void weights(double f, double w[4])
    {
        w[0] = f * (-0.5 + f * (1 - 0.5 * f));
        w[1] = 1 + f * f * (-2.5 + 1.5 * f);
        w[2] = f * (0.5 + f * (2 - 1.5 * f));
        w[3] = f * f * (-0.5 + 0.5 * f);
    }
    // A span's weights on the points i-1 .. i+2, a point past the end made from the last three.
    static void span(double x, int n, int at[4], double w[4])
    {
        x = std::clamp(x, 0.0, double(n));
        const int i = std::min(int(x), n - 1);
        const double f = x - i;
        for (int k = 0; k < 4; ++k) at[k] = i - 1 + k;
        if (n < 2) {
            at[0] = at[1], at[3] = at[2], w[0] = w[3] = 0, w[1] = 1 - f, w[2] = f;
            return;
        }
        weights(f, w);
        if (at[0] < 0) w[1] += 3 * w[0], w[2] -= 3 * w[0], w[3] += w[0], at[0] = 0, w[0] = 0;
        if (at[3] > n) w[2] += 3 * w[3], w[1] -= 3 * w[3], w[0] += w[3], at[3] = n, w[3] = 0;
    }
    ON_3dPoint eval(double s, double t) const
    {
        int iu[4], iv[4];
        double wu[4], wv[4];
        span(s * a, a, iu, wu);
        span(t * b, b, iv, wv);
        ON_3dPoint r(0, 0, 0);
        for (int j = 0; j < 4; ++j)
            for (int i = 0; i < 4; ++i) r += (wu[i] * wv[j]) * ON_3dVector(at(iu[i], iv[j]));
        return r;
    }
};

// The number of a side by the parts it is made of, whichever way they run.
struct SideIds {
    std::map<std::vector<int>, int> ids;
    int next = 0;
    int of(std::vector<int> chain, bool& back)
    {
        std::vector<int> r(chain.rbegin(), chain.rend());
        back = r < chain;
        const auto [it, fresh] = ids.try_emplace(back ? std::move(r) : std::move(chain), next);
        if (fresh) ++next;
        return it->second;
    }
};

void subdPatches(const ON_SubD& s, FlatPanelBase& out)
{
    const unsigned faces = s.FaceCount();
    const std::vector<SubDLimitQuad> quads = subdLimitQuads(s, faces < 3000 ? 3 : faces < 20000 ? 2 : 1);
    if (quads.empty()) return;
    const int N = int(quads[0].Q.size()) - 1;
    Blocks blocks(quads);
    SideIds ids;
    for (const auto& b : blocks.blocks) {
        auto g = std::make_shared<PointGrid>();
        g->a = b.a * N, g->b = b.b * N;
        g->p.resize(size_t(g->a + 1) * size_t(g->b + 1));
        for (int j = 0; j < b.b; ++j)
            for (int i = 0; i < b.a; ++i) {
                const auto& c = b.at(i, j);
                const auto& Q = quads[size_t(c.quad)].Q;
                for (int y = 0; y <= N; ++y)
                    for (int x = 0; x <= N; ++x) {
                        const int k = c.turn;
                        const ON_3dPoint& p = k == 0 ? Q[size_t(x)][size_t(y)] : k == 1 ? Q[size_t(N - y)][size_t(x)]
                                            : k == 2 ? Q[size_t(N - x)][size_t(N - y)] : Q[size_t(y)][size_t(N - x)];
                        g->p[size_t((j * N + y) * (g->a + 1) + i * N + x)] = p;
                    }
            }
        Patch p;
        p.at = [g](double u, double v) { return g->eval(u, v); };
        std::vector<int> chain[4];
        for (int i = 0; i < b.a; ++i) chain[0].push_back(int(blocks.corner(b.at(i, 0), 0))), chain[2].push_back(int(blocks.corner(b.at(i, b.b - 1), 3)));
        for (int j = 0; j < b.b; ++j) chain[1].push_back(int(blocks.corner(b.at(b.a - 1, j), 1))), chain[3].push_back(int(blocks.corner(b.at(0, j), 0)));
        chain[0].push_back(int(blocks.corner(b.at(b.a - 1, 0), 1)));
        chain[2].push_back(int(blocks.corner(b.at(b.a - 1, b.b - 1), 2)));
        chain[1].push_back(int(blocks.corner(b.at(b.a - 1, b.b - 1), 2)));
        chain[3].push_back(int(blocks.corner(b.at(0, b.b - 1), 3)));
        for (size_t k = 0; k < 4; ++k) {
            bool back = false;
            p.side[k] = ids.of(chain[k], back);
            p.back[k] = back;
        }
        out.patches.push_back(std::move(p));
    }
    out.sides = ids.next;
}

// ---------------------------------------------------------------- a polysurface's faces

// A polyline in the plane, by its length.
struct Run {
    std::vector<ON_2dPoint> p;
    std::vector<double> at;
    void close()
    {
        at.assign(p.size(), 0);
        for (size_t i = 1; i < p.size(); ++i) at[i] = at[i - 1] + p[i].DistanceTo(p[i - 1]);
    }
    ON_2dPoint eval(double s) const
    {
        const double x = s * at.back();
        if (s <= 0 || at.back() <= 0) return p.front();
        if (s >= 1) return p.back();
        const size_t i = size_t(std::clamp<long>(std::upper_bound(at.begin(), at.end(), x) - at.begin(), 1, long(at.size()) - 1));
        const double d = at[i] - at[i - 1];
        return p[i - 1] + (d > 0 ? (x - at[i - 1]) / d : 0) * (p[i] - p[i - 1]);
    }
};

double isoLength(const ON_Surface& s, int dir, double at)
{
    const ON_Interval d = s.Domain(dir);
    double len = 0;
    ON_3dPoint last;
    for (int i = 0; i <= 32; ++i) {
        const double t = d.ParameterAt(i / 32.0);
        const ON_3dPoint p = dir == 0 ? s.PointAt(t, at) : s.PointAt(at, t);
        if (i) len += p.DistanceTo(last);
        last = p;
    }
    return len;
}

void brepPatch(const ON_BrepFace& face, SideIds& ids, int& own, double tol, FlatPanelBase& out)
{
    const ON_Surface* srf = face.SurfaceOf();
    if (!srf) return;
    // A flat drawing of the face: its parameters, stretched to about their true lengths.
    const ON_Interval du = srf->Domain(0), dv = srf->Domain(1);
    double lu = 0, lv = 0;
    for (double f : {0.0, 0.5, 1.0}) lu = std::max(lu, isoLength(*srf, 0, dv.ParameterAt(f))), lv = std::max(lv, isoLength(*srf, 1, du.ParameterAt(f)));
    if (!(lu > tol) || !(lv > tol)) return;
    const double su = lu / du.Length(), sv = lv / dv.Length();
    std::shared_ptr<const ON_Surface> s(srf->DuplicateSurface());
    std::function<ON_3dPoint(const ON_2dPoint&)> from = [s, su, sv, du, dv](const ON_2dPoint& q) {
        return s->PointAt(du.Min() + q.x / su, dv.Min() + q.y / sv);
    };
    ON_Plane plane;
    const bool flat = srf->IsPlanar(&plane, tol);
    if (flat) {
        if (plane.zaxis * srf->NormalAt(du.Mid(), dv.Mid()) < 0) plane.Flip();
        // Along its longest straight edge.
        double longest = 0;
        if (const ON_BrepLoop* l = face.OuterLoop())
            for (int i = 0; i < l->TrimCount(); ++i)
                if (const ON_BrepTrim* t = l->Trim(i); t && t->Edge() && t->Edge()->IsLinear(tol)) {
                    const ON_3dVector d = t->Edge()->PointAtEnd() - t->Edge()->PointAtStart();
                    if (d.Length() > longest * (1 + 1e-9)) longest = d.Length(), plane = ON_Plane(plane.origin, d, ON_CrossProduct(plane.zaxis, d));
                }
        from = [plane](const ON_2dPoint& q) { return plane.PointAt(q.x, q.y); };
    }
    auto drawn = [&](const ON_3dPoint& uv) {
        if (!flat) return ON_2dPoint((uv.x - du.Min()) * su, (uv.y - dv.Min()) * sv);
        double x = 0, y = 0;
        plane.ClosestPointTo(srf->PointAt(uv.x, uv.y), &x, &y);
        return ON_2dPoint(x, y);
    };
    auto runOf = [&](const ON_BrepTrim& t) {
        Run r;
        const ON_Interval d = t.Domain();
        const bool straight = flat ? t.Edge() && t.Edge()->IsLinear(tol) : t.IsLinear(1e-9 * (du.Length() + dv.Length()));
        const int n = straight ? 1 : std::clamp(t.SpanCount() * 16, 48, 400);
        for (int i = 0; i <= n; ++i) r.p.push_back(drawn(t.PointAt(d.ParameterAt(double(i) / n))));
        r.close();
        return r;
    };
    Patch p;
    p.flip = face.m_bRev;
    const ON_BrepLoop* outer = face.OuterLoop();
    std::vector<ON_2dPoint> outline;
    std::vector<std::vector<ON_2dPoint>> holes;
    std::vector<Run> runs;
    std::vector<int> edge;
    for (int l = 0; l < face.LoopCount(); ++l) {
        const ON_BrepLoop* loop = face.Loop(l);
        if (!loop || (loop != outer && loop->m_type != ON_BrepLoop::inner)) continue;
        std::vector<ON_2dPoint> ring;
        for (int i = 0; i < loop->TrimCount(); ++i) {
            const ON_BrepTrim* t = loop->Trim(i);
            if (!t) continue;
            const Run r = runOf(*t);
            ring.insert(ring.end(), r.p.begin(), r.p.end() - 1);
            if (loop == outer) runs.push_back(r), edge.push_back(t->m_ei >= 0 ? t->m_ei : -1 - own++);
        }
        if (loop == outer) outline = std::move(ring);
        else if (ring.size() > 2) holes.push_back(std::move(ring));
    }
    // Four clear corners, all turning the same way: the face is a four-sided patch between its own edges.
    std::vector<size_t> corners;
    bool four = !runs.empty();
    for (size_t i = 0; i < runs.size() && four; ++i) {
        const Run &a = runs[(i + runs.size() - 1) % runs.size()], &b = runs[i];
        ON_2dVector x = a.p.back() - a.p[a.p.size() - 2], y = b.p[1] - b.p[0];
        if (!x.Unitize() || !y.Unitize()) {
            four = false;
            break;
        }
        const double turn = std::atan2(x.x * y.y - x.y * y.x, x * y) * 180 / ON_PI;
        if (turn < -20 || turn > 150) four = false;
        if (turn > 35) corners.push_back(i);
    }
    if (four && corners.size() == 4) {
        auto sides = std::make_shared<std::array<Run, 4>>();
        for (size_t k = 0; k < 4; ++k) {
            std::vector<int> chain;
            Run r;
            for (size_t i = corners[k]; i != corners[(k + 1) % 4]; i = (i + 1) % runs.size()) {
                r.p.insert(r.p.end(), runs[i].p.begin(), runs[i].p.end() - 1);
                chain.push_back(edge[i]);
                r.p.push_back(runs[i].p.back());
                if ((i + 1) % runs.size() != corners[(k + 1) % 4]) r.p.pop_back();
            }
            if (k >= 2) std::reverse(r.p.begin(), r.p.end()), std::reverse(chain.begin(), chain.end());
            r.close();
            bool back = false;
            p.side[k] = ids.of(chain, back);
            if (chain.size() == 1 && chain[0] >= 0) {
                // One edge: its own direction in space says which way it runs here.
                const ON_BrepEdge& e = face.Brep()->m_E[chain[0]];
                const ON_3dPoint q = from(r.eval(0.25));
                const double t0 = e.Domain().ParameterAt(0.25), t1 = e.Domain().ParameterAt(0.75);
                back = q.DistanceTo(e.PointAt(t1)) < q.DistanceTo(e.PointAt(t0));
            }
            p.back[k] = back;
            (*sides)[k] = std::move(r);
        }
        // Between the four sides (a Coons patch in the drawing).
        p.flat = [sides](double u, double v) {
            const auto& S = *sides;
            const ON_2dPoint a = S[0].eval(u), c = S[2].eval(u), d = S[3].eval(v), b = S[1].eval(v);
            const ON_2dPoint p00 = S[0].p.front(), p10 = S[0].p.back(), p01 = S[2].p.front(), p11 = S[2].p.back();
            return ON_2dPoint((1 - v) * a.x + v * c.x + (1 - u) * d.x + u * b.x - (1 - u) * (1 - v) * p00.x - u * (1 - v) * p10.x - (1 - u) * v * p01.x - u * v * p11.x,
                              (1 - v) * a.y + v * c.y + (1 - u) * d.y + u * b.y - (1 - u) * (1 - v) * p00.y - u * (1 - v) * p10.y - (1 - u) * v * p01.y - u * v * p11.y);
        };
        p.loops = std::move(holes);
    } else {
        if (outline.size() < 3) return;
        ON_2dPoint lo = outline[0], hi = outline[0];
        for (const auto& q : outline) lo.x = std::min(lo.x, q.x), lo.y = std::min(lo.y, q.y), hi.x = std::max(hi.x, q.x), hi.y = std::max(hi.y, q.y);
        p.flat = [lo, hi](double u, double v) { return ON_2dPoint(lo.x + u * (hi.x - lo.x), lo.y + v * (hi.y - lo.y)); };
        for (size_t k = 0; k < 4; ++k) {
            bool back = false;
            p.side[k] = ids.of({-1 - own++}, back);
        }
        p.outline = true;
        p.loops.push_back(std::move(outline));
        for (auto& h : holes) p.loops.push_back(std::move(h));
    }
    p.fromFlat = from;
    p.at = [from, flat2 = p.flat](double u, double v) { return from(flat2(u, v)); };
    out.patches.push_back(std::move(p));
}

bool inLoops(const Patch& p, const ON_2dPoint& q)
{
    for (size_t i = 0; i < p.loops.size(); ++i)
        if (urban::inRing(p.loops[i], q) != (p.outline && i == 0)) return false;
    return true;
}

double patchArea(const Patch& p)
{
    constexpr int n = 12;
    double a = 0;
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j) {
            if (!p.loops.empty() && !inLoops(p, p.flat((i + 0.5) / n, (j + 0.5) / n))) continue;
            const ON_3dPoint q[4] = {p.at(double(i) / n, double(j) / n), p.at(double(i + 1) / n, double(j) / n), p.at(double(i + 1) / n, double(j + 1) / n), p.at(double(i) / n, double(j + 1) / n)};
            a += 0.5 * ON_CrossProduct(q[2] - q[0], q[3] - q[1]).Length();
        }
    return a;
}

// ---------------------------------------------------------------- the grid

struct Cell {
    std::array<int, 4> p{};  // anticlockwise seen from outside
    bool whole = true;
    int patch = 0;
    std::array<ON_2dPoint, 4> flat{};  // trimmed patches: where its corners are in the drawing (same order)
};
struct Grid {
    std::vector<ON_3dPoint> v;
    std::vector<Cell> cells;
    int u = 0, w = 0;
    std::string error;
};

int rootOf(std::vector<int>& up, int i)
{
    while (up[size_t(i)] != i) i = up[size_t(i)] = up[size_t(up[size_t(i)])];
    return i;
}

// The points of a line moved along it until they are evenly far apart.
void even(std::vector<ON_2dPoint>& q, const Patch& p)
{
    const size_t n = q.size();
    std::vector<ON_3dPoint> x(n);
    std::vector<double> at(n, 0);
    for (size_t i = 0; i < n; ++i) x[i] = p.at(q[i].x, q[i].y);
    for (size_t i = 1; i < n; ++i) at[i] = at[i - 1] + x[i].DistanceTo(x[i - 1]);
    if (!(at.back() > 0)) return;
    const std::vector<ON_2dPoint> was = q;
    size_t k = 1;
    for (size_t i = 1; i + 1 < n; ++i) {
        const double want = at.back() * double(i) / double(n - 1);
        while (k + 1 < n && at[k] < want) ++k;
        const double d = at[k] - at[k - 1];
        q[i] = was[k - 1] + (d > 0 ? (want - at[k - 1]) / d : 0) * (was[k] - was[k - 1]);
    }
}

Grid makeGrid(const FlatPanelBase& b, const FlatPanelOptions& o)
{
    Grid g;
    const double size = flatPanelSize(b, o);
    // The sides' lengths; opposite sides of a patch take the same count.
    const size_t S = size_t(b.sides);
    std::vector<double> length(S, -1), total(S, 0);
    std::vector<int> up(S), many(S, 0);
    std::iota(up.begin(), up.end(), 0);
    auto onSide = [](size_t k, double t) { return k == 0 ? ON_2dPoint(t, 0) : k == 1 ? ON_2dPoint(1, t) : k == 2 ? ON_2dPoint(t, 1) : ON_2dPoint(0, t); };
    constexpr int kFine = 96;
    for (const Patch& p : b.patches) {
        for (size_t k = 0; k < 4; ++k) {
            double& l = length[size_t(p.side[k])];
            if (l >= 0) continue;
            l = 0;
            ON_3dPoint last;
            for (int i = 0; i <= kFine; ++i) {
                const ON_2dPoint q = onSide(k, double(i) / kFine);
                const ON_3dPoint x = p.at(q.x, q.y);
                if (i) l += x.DistanceTo(last);
                last = x;
            }
        }
        up[size_t(rootOf(up, p.side[0]))] = rootOf(up, p.side[2]);
        up[size_t(rootOf(up, p.side[1]))] = rootOf(up, p.side[3]);
    }
    for (size_t i = 0; i < S; ++i)
        if (length[i] > 1e-6 * size) total[size_t(rootOf(up, int(i)))] += length[i], ++many[size_t(rootOf(up, int(i)))];
    // And the patches' middles: a ball's sides are no longer than a point at its poles.
    for (const Patch& p : b.patches)
        for (size_t k = 0; k < 2; ++k) {
            double l = 0;
            ON_3dPoint last;
            for (int i = 0; i <= kFine; ++i) {
                const double t = double(i) / kFine;
                const ON_3dPoint x = k == 0 ? p.at(t, 0.5) : p.at(0.5, t);
                if (i) l += x.DistanceTo(last);
                last = x;
            }
            const size_t r = size_t(rootOf(up, p.side[k]));
            if (l > 1e-6 * size) total[r] += l, ++many[r];
        }
    std::vector<int> count(S, 1);
    for (size_t i = 0; i < S; ++i)
        if (const size_t r = size_t(rootOf(up, int(i))); many[r]) count[i] = int(std::clamp(std::lround(total[r] / many[r] / size), 1L, 5000L));
    const bool one = b.patches.size() == 1;
    if (one) {
        const int ru = rootOf(up, b.patches[0].side[0]), rv = rootOf(up, b.patches[0].side[1]);
        for (size_t i = 0; i < S; ++i) {
            if (o.v > 0 && rootOf(up, int(i)) == rv) count[i] = o.v;
            if (o.u > 0 && rootOf(up, int(i)) == ru) count[i] = o.u;
        }
    }
    long cells = 0;
    for (const Patch& p : b.patches) cells += long(count[size_t(p.side[0])]) * count[size_t(p.side[1])];
    if (cells > o.maxPanels) {
        g.error = tr("That makes %1 panels, more than %2: give a larger Size.", std::to_string(cells), std::to_string(o.maxPanels));
        return g;
    }
    if (one) g.u = count[size_t(b.patches[0].side[0])], g.w = count[size_t(b.patches[0].side[1])];

    std::vector<std::vector<int>> sidePoints(S);
    std::vector<int> same;
    auto join = [&](int i, int j) { same[size_t(rootOf(same, i))] = rootOf(same, j); };
    struct Raw {
        Cell c;
    };
    for (size_t pi = 0; pi < b.patches.size(); ++pi) {
        const Patch& p = b.patches[pi];
        const int nu = count[size_t(p.side[0])], nv = count[size_t(p.side[1])];
        const size_t w = size_t(nu + 1), h = size_t(nv + 1);
        std::vector<ON_2dPoint> q(w * h);
        // Each side at even lengths along itself, then the lines between.
        for (size_t k = 0; k < 4; ++k) {
            const int n = k % 2 ? nv : nu;
            std::vector<double> at(size_t(kFine * 2 + 1), 0);
            ON_3dPoint last;
            for (int i = 0; i <= 2 * kFine; ++i) {
                const ON_2dPoint e = onSide(k, double(i) / (2 * kFine));
                const ON_3dPoint x = p.at(e.x, e.y);
                if (i) at[size_t(i)] = at[size_t(i - 1)] + x.DistanceTo(last);
                last = x;
            }
            size_t m = 1;
            for (int i = 0; i <= n; ++i) {
                double t = double(i) / n;
                if (i > 0 && i < n && at.back() > 1e-9 * size) {
                    const double want = at.back() * t;
                    while (m + 1 < at.size() && at[m] < want) ++m;
                    const double d = at[m] - at[m - 1];
                    t = (double(m - 1) + (d > 0 ? (want - at[m - 1]) / d : 0)) / (2 * kFine);
                }
                const size_t x = k == 1 ? w - 1 : k == 3 ? 0 : size_t(i), y = k == 2 ? h - 1 : k == 0 ? 0 : size_t(i);
                q[y * w + x] = onSide(k, t);
            }
        }
        for (size_t y = 1; y + 1 < h; ++y)
            for (size_t x = 1; x + 1 < w; ++x) {
                const double fx = double(x) / double(w - 1), fy = double(y) / double(h - 1);
                q[y * w + x] = ON_2dPoint((1 - fy) * q[x].x + fy * q[(h - 1) * w + x].x, (1 - fx) * q[y * w].y + fx * q[y * w + w - 1].y);
            }
        for (int round = 0; round < 3; ++round) {
            std::vector<ON_2dPoint> line;
            for (size_t y = 1; y + 1 < h; ++y) {
                line.assign(q.begin() + long(y * w), q.begin() + long(y * w + w));
                even(line, p);
                std::copy(line.begin(), line.end(), q.begin() + long(y * w));
            }
            for (size_t x = 1; x + 1 < w; ++x) {
                line.resize(h);
                for (size_t y = 0; y < h; ++y) line[y] = q[y * w + x];
                even(line, p);
                for (size_t y = 0; y < h; ++y) q[y * w + x] = line[y];
            }
        }
        const int first = int(g.v.size());
        for (const auto& e : q) g.v.push_back(p.at(e.x, e.y)), same.push_back(int(same.size()));
        auto id = [&](size_t x, size_t y) { return first + int(y * w + x); };
        for (size_t k = 0; k < 4; ++k) {
            const size_t n = k % 2 ? h : w;
            std::vector<int> mine(n);
            for (size_t i = 0; i < n; ++i) mine[p.back[k] ? n - 1 - i : i] = k == 0 ? id(i, 0) : k == 1 ? id(w - 1, i) : k == 2 ? id(i, h - 1) : id(0, i);
            auto& there = sidePoints[size_t(p.side[k])];
            if (there.empty()) there = mine;
            else
                for (size_t i = 0; i < n && i < there.size(); ++i) join(mine[i], there[i]);
            if (length[size_t(p.side[k])] <= 1e-6 * size)
                for (size_t i = 1; i < n; ++i) join(mine[i], mine[0]);
        }
        for (size_t y = 0; y + 1 < h; ++y)
            for (size_t x = 0; x + 1 < w; ++x) {
                Cell c;
                c.patch = int(pi);
                const std::array<size_t, 4> at = {y * w + x, y * w + x + 1, (y + 1) * w + x + 1, (y + 1) * w + x};
                for (size_t k = 0; k < 4; ++k) {
                    const size_t a = at[p.flip ? (4 - k) % 4 : k];
                    c.p[k] = first + int(a);
                    if (!p.loops.empty()) c.flat[k] = p.flat(q[a].x, q[a].y);
                }
                if (!p.loops.empty()) {
                    ON_2dPoint lo = c.flat[0], hi = lo, mid(0, 0);
                    for (const auto& e : c.flat) lo.x = std::min(lo.x, e.x), lo.y = std::min(lo.y, e.y), hi.x = std::max(hi.x, e.x), hi.y = std::max(hi.y, e.y), mid.x += e.x / 4, mid.y += e.y / 4;
                    const double eps = 1e-6 * size;
                    bool crossed = false;
                    for (const auto& l : p.loops)
                        for (size_t i = 0; i < l.size() && !crossed; ++i) {
                            // Cut to the cell's box: is any of the edge left inside it?
                            const ON_2dPoint &a = l[i], &e = l[(i + 1) % l.size()];
                            double t0 = 0, t1 = 1;
                            for (int d = 0; d < 2; ++d) {
                                const double x0 = d ? a.y : a.x, dx = (d ? e.y : e.x) - x0, l0 = (d ? lo.y : lo.x) + eps, l1 = (d ? hi.y : hi.x) - eps;
                                if (std::abs(dx) < 1e-300) {
                                    if (x0 < l0 || x0 > l1) t1 = -1;
                                } else {
                                    double f0 = (l0 - x0) / dx, f1 = (l1 - x0) / dx;
                                    if (f0 > f1) std::swap(f0, f1);
                                    t0 = std::max(t0, f0), t1 = std::min(t1, f1);
                                }
                            }
                            crossed = t0 < t1;
                        }
                    if (!crossed && !inLoops(p, mid)) continue;
                    c.whole = !crossed;
                }
                g.cells.push_back(c);
            }
    }
    for (Cell& c : g.cells)
        for (int& i : c.p) i = rootOf(same, i);
    return g;
}

// ---------------------------------------------------------------- shapes

double cross(const ON_2dVector& a, const ON_2dVector& b) { return a.x * b.y - a.y * b.x; }

bool convex(const Shape& s, double size)
{
    for (size_t i = 0; i < 4; ++i) {
        const Complex a = s[(i + 1) % 4] - s[i], b = s[(i + 2) % 4] - s[(i + 1) % 4];
        if (a.real() * b.imag() - a.imag() * b.real() <= 1e-4 * size * size) return false;
    }
    return true;
}

// Each side of a flat polygon moved in by d; false when it turns over.
bool movedIn(std::vector<ON_2dPoint>& q, double d)
{
    const size_t n = q.size();
    std::vector<ON_2dPoint> r(n);
    for (size_t i = 0; i < n; ++i) {
        ON_2dVector a = q[i] - q[(i + n - 1) % n], b = q[(i + 1) % n] - q[i];
        if (!a.Unitize() || !b.Unitize()) return false;
        const ON_2dVector m(-a.y, a.x), k(-b.y, b.x);
        const double c = 1 + m * k;
        if (c < 1e-3) return false;
        r[i] = q[i] + (d / c) * (m + k);
    }
    for (size_t i = 0; i < n; ++i)
        if ((r[(i + 1) % n] - r[i]) * (q[(i + 1) % n] - q[i]) <= 0) return false;
    q = std::move(r);
    return true;
}

// How far shape s, started at its corner k and turned as well as it can be, is from the piece t (squared), and the turn.
double apart(const Shape& s, const Shape& t, size_t k, Complex* turn = nullptr)
{
    Complex c = 0;
    double n = 0;
    for (size_t i = 0; i < 4; ++i) c += std::conj(s[(i + k) % 4]) * t[i], n += std::norm(s[i]) + std::norm(t[i]);
    const double l = std::abs(c);
    if (turn) *turn = l > 0 ? c / l : Complex(1);
    return std::max(0.0, n - 2 * l);
}

struct Placed {
    Shape shape;  // its cell, inset, about its middle
    int type = 0;
    size_t start = 0;
    ON_3dPoint c;
    ON_3dVector x, y;
};

double nearest(const Shape& s, const Shape& t, size_t& k)
{
    double best = ON_DBL_MAX;
    for (size_t i = 0; i < 4; ++i)
        if (const double d = apart(s, t, i); d < best * (1 - 1e-9) - 1e-300) best = d, k = i;
    return best;
}

// The shapes grouped into at most n pieces (farthest shapes first, then means: Lloyd's k-means over rigid fits).
std::vector<Shape> group(std::vector<Placed>& F, int n, double size)
{
    std::vector<Shape> T;
    if (F.empty()) return T;
    T.push_back(F[0].shape);
    std::vector<double> d(F.size(), ON_DBL_MAX);
    const double alike = std::pow(1e-5 * size, 2);
    while (int(T.size()) < n) {
        size_t far = 0;
        double most = -1;
        for (size_t i = 0; i < F.size(); ++i) {
            size_t k;
            d[i] = std::min(d[i], nearest(F[i].shape, T.back(), k));
            if (d[i] > most) most = d[i], far = i;
        }
        if (most < alike) break;
        T.push_back(F[far].shape);
    }
    for (int round = 0; round < 24; ++round) {
        bool changed = false;
        std::vector<Shape> sum(T.size(), Shape{});
        std::vector<int> count(T.size(), 0);
        for (Placed& f : F) {
            double best = ON_DBL_MAX;
            int id = f.type;
            size_t start = f.start;
            for (size_t i = 0; i < T.size(); ++i) {
                size_t k = 0;
                if (const double e = nearest(f.shape, T[i], k); e < best) best = e, id = int(i), start = k;
            }
            changed |= round == 0 || id != f.type || start != f.start;
            f.type = id, f.start = start;
            Complex turn;
            apart(f.shape, T[size_t(id)], start, &turn);
            for (size_t i = 0; i < 4; ++i) sum[size_t(id)][i] += turn * f.shape[(i + start) % 4];
            ++count[size_t(id)];
        }
        for (size_t i = 0; i < T.size(); ++i)
            if (count[i]) {
                Shape m;
                for (size_t k = 0; k < 4; ++k) m[k] = sum[i][k] / double(count[i]);
                if (convex(m, size)) T[i] = m;
            }
        if (!changed) break;
    }
    // Types nothing uses are gone.
    std::vector<int> to(T.size(), -1);
    std::vector<Shape> used;
    for (Placed& f : F) {
        int& t = to[size_t(f.type)];
        if (t < 0) t = int(used.size()), used.push_back(T[size_t(f.type)]);
        f.type = t;
    }
    return used;
}

std::vector<ON_2dPoint> inPlane(const std::vector<ON_3dPoint>& p, const ON_Plane& plane)
{
    std::vector<ON_2dPoint> r;
    for (const auto& q : p) r.emplace_back((q - plane.origin) * plane.xaxis, (q - plane.origin) * plane.yaxis);
    return r;
}

ON_Plane planeOf(const std::vector<ON_3dPoint>& p)  // anticlockwise points: z towards the viewer
{
    ON_3dPoint c(0, 0, 0);
    ON_3dVector z(0, 0, 0);
    for (size_t i = 0; i < p.size(); ++i) c += (1.0 / double(p.size())) * ON_3dVector(p[i]), z += ON_CrossProduct(p[i] - p[0], p[(i + 1) % p.size()] - p[0]);
    if (!z.Unitize()) return ON_Plane::UnsetPlane;
    ON_3dVector x = p[1] - p[0];
    x -= (x * z) * z;
    if (!x.Unitize()) return ON_Plane::UnsetPlane;
    return ON_Plane(c, x, ON_CrossProduct(z, x));
}

// The part of a cut cell that is there, flat, moved in for the gap.
void cutCell(const Patch& p, const Cell& c, const Grid& g, double gap, double size, std::vector<FlatPanelEdgePiece>& out)
{
    std::vector<ON_3dPoint> q;
    for (int i : c.p)
        if (q.empty() || q.back().DistanceTo(g.v[size_t(i)]) > 1e-6 * size) q.push_back(g.v[size_t(i)]);
    while (q.size() > 1 && q.back().DistanceTo(q.front()) <= 1e-6 * size) q.pop_back();
    const double eps = 1e-6 * size, smallest = 0.004 * size * size;
    auto add = [&](std::vector<ON_3dPoint> outer, std::vector<std::vector<ON_3dPoint>> holes) {
        const ON_Plane plane = planeOf(outer);
        if (!plane.IsValid()) return;
        urban::Region r;
        r.outer = inPlane(outer, plane);
        for (const auto& h : holes) r.holes.push_back(inPlane(h, plane));
        const size_t first = out.size();
        const std::vector<urban::Region> in = gap > 0 ? urban::inset(r, gap / 2, eps) : std::vector<urban::Region>{r};
        for (const auto& x : in) {
            if (x.area() < smallest) continue;
            FlatPanelEdgePiece e;
            e.plane = plane;
            e.area = x.area();
            e.loops.push_back(urban::simplify(x.outer, 1e-4 * size));
            for (const auto& h : x.holes) e.loops.push_back(urban::simplify(h, 1e-4 * size));
            if (e.loops[0].size() >= 3) out.push_back(std::move(e));
        }
        if (out.size() > first) {
            out[first].cell.push_back(r.outer);
            for (const auto& h : r.holes) out[first].cell.push_back(h);
        }
    };
    if (c.whole) {
        if (q.size() >= 3) add(q, {});
        return;
    }
    std::vector<ON_2dPoint> cell(c.flat.begin(), c.flat.end());
    if (urban::signedArea(cell) < 0) std::reverse(cell.begin(), cell.end());
    std::vector<urban::Seg> segs;
    urban::addSegments(cell, segs);
    ON_2dPoint lo = cell[0], hi = lo;
    for (const auto& e : cell) lo.x = std::min(lo.x, e.x), lo.y = std::min(lo.y, e.y), hi.x = std::max(hi.x, e.x), hi.y = std::max(hi.y, e.y);
    for (const auto& l : p.loops)
        for (size_t i = 0; i < l.size(); ++i) {
            const ON_2dPoint &a = l[i], &b = l[(i + 1) % l.size()];
            if (std::max(a.x, b.x) < lo.x - eps || std::min(a.x, b.x) > hi.x + eps || std::max(a.y, b.y) < lo.y - eps || std::min(a.y, b.y) > hi.y + eps) continue;
            segs.push_back({a, b});
        }
    for (const auto& r : urban::regionWhere(segs, eps, [&](const ON_2dPoint& x) { return urban::inRing(cell, x) && inLoops(p, x); })) {
        auto lift = [&](std::vector<ON_2dPoint> ring) {
            ring = urban::simplify(ring, 1e-5 * size);
            if (p.flip) std::reverse(ring.begin(), ring.end());
            std::vector<ON_3dPoint> x;
            for (const auto& e : ring) x.push_back(p.fromFlat(e));
            return x;
        };
        std::vector<std::vector<ON_3dPoint>> holes;
        for (const auto& h : r.holes) holes.push_back(lift(h));
        if (auto o = lift(r.outer); o.size() >= 3) add(std::move(o), std::move(holes));
    }
}

}  // namespace

// ---------------------------------------------------------------- public

FlatPanelBase flatPanelBase(const std::shared_ptr<const ON_Geometry>& g, double tol, std::string* why)
{
    FlatPanelBase out;
    out.source = g;
    if (const ON_SubD* s = ON_SubD::Cast(g.get())) {
        subdPatches(*s, out);
    } else {
        std::unique_ptr<ON_Brep> made;
        const ON_Brep* b = ON_Brep::Cast(g.get());
        if (!b)
            if (const ON_Surface* s = ON_Surface::Cast(g.get())) made.reset(s->BrepForm()), b = made.get();
        if (b) {
            SideIds ids;
            int own = 0;
            for (int i = 0; i < b->m_F.Count(); ++i) brepPatch(b->m_F[i], ids, own, tol, out);
            out.sides = ids.next;
        }
    }
    if (out.patches.empty()) {
        if (why) *why = tr("Flat panels need a surface, polysurface or SubD.");
        return out;
    }
    ON_BoundingBox box;
    for (const Patch& p : out.patches) {
        out.area += patchArea(p);
        for (int i = 0; i <= 4; ++i)
            for (int j = 0; j <= 4; ++j) box.Set(p.at(i / 4.0, j / 4.0), true);
    }
    out.diagonal = box.Diagonal().Length();
    out.smallest = int(out.patches.size());
    if (!(out.area > 0)) {
        if (why) *why = tr("The object has no area.");
        out.patches.clear();
    }
    return out;
}

double flatPanelSize(const FlatPanelBase& b, const FlatPanelOptions& o)
{
    if (o.size > 0) return o.size;
    // About 300 panels, in a round number.
    const double s = std::sqrt(std::max(b.area, 1e-300) / 300), e = std::pow(10.0, std::floor(std::log10(s)) - 1);
    return std::round(s / e) * e;
}

double flatPanelGap(const FlatPanelBase& b, const FlatPanelOptions& o)
{
    if (o.gap >= 0) return o.gap;
    const double s = flatPanelSize(b, o) / 20, e = std::pow(10.0, std::floor(std::log10(s)) - 1);
    return std::round(s / e) * e;
}

FlatPanelResult flatPanels(const FlatPanelBase& b, const FlatPanelOptions& o)
{
    FlatPanelResult r;
    const Grid g = makeGrid(b, o);
    if (!g.error.empty()) return r.error = g.error, r;
    r.u = g.u, r.v = g.w;
    double sum = 0;
    size_t sides = 0;
    for (const Cell& c : g.cells)
        if (c.whole)
            for (size_t k = 0; k < 4; ++k)
                if (c.p[k] != c.p[(k + 1) % 4]) sum += g.v[size_t(c.p[k])].DistanceTo(g.v[size_t(c.p[(k + 1) % 4])]), ++sides;
    const double size = r.size = sides ? sum / double(sides) : flatPanelSize(b, o);
    const double least = r.gap = flatPanelGap(b, o);
    if (least > 0.5 * size) return r.error = tr("The gap is too wide for panels this small."), r;
    const double goal = r.goal = least + 0.018 * size;
    r.nodes = g.v;

    // Each whole cell's place: its middle plane, and its outline moved in by half the gap.
    std::vector<Placed> F;
    std::vector<int> panelOf(g.cells.size(), -1);
    std::vector<std::array<ON_3dPoint, 4>> place(g.cells.size());  // where its corners should be
    std::vector<ON_3dVector> normal(g.cells.size(), ON_3dVector::ZeroVector);
    std::vector<char> placed(g.cells.size(), 0);
    for (size_t i = 0; i < g.cells.size(); ++i) {
        const Cell& c = g.cells[i];
        std::array<ON_3dPoint, 4> q;
        bool four = true;
        for (size_t k = 0; k < 4; ++k) q[k] = g.v[size_t(c.p[k])], four &= c.p[k] != c.p[(k + 1) % 4];
        four &= c.p[0] != c.p[2] && c.p[1] != c.p[3];
        ON_3dVector z = ON_CrossProduct(q[2] - q[0], q[3] - q[1]);
        if (!z.Unitize()) continue;
        normal[i] = z;
        if (!four) continue;
        ON_3dVector x = (q[1] - q[0]) + (q[2] - q[3]);
        x -= (x * z) * z;
        if (!x.Unitize()) continue;
        Placed f;
        f.x = x, f.y = ON_CrossProduct(z, x);
        f.c = 0.25 * (q[0] + q[1] + q[2] + q[3]);
        std::vector<ON_2dPoint> s;
        for (const auto& e : q) s.emplace_back((e - f.c) * f.x, (e - f.c) * f.y);
        if (!movedIn(s, goal / 2)) continue;
        Complex mid = 0;
        for (size_t k = 0; k < 4; ++k) f.shape[k] = Complex(s[k].x, s[k].y), mid += 0.25 * f.shape[k];
        for (auto& e : f.shape) e -= mid;
        if (!convex(f.shape, size)) continue;
        f.c += mid.real() * f.x + mid.imag() * f.y;
        for (size_t k = 0; k < 4; ++k) place[i][k] = f.c + f.shape[k].real() * f.x + f.shape[k].imag() * f.y;
        placed[i] = 1;
        if (c.whole) panelOf[i] = int(F.size()), F.push_back(f);
    }
    for (size_t i = 0; i < g.cells.size(); ++i) {
        if (panelOf[i] >= 0) continue;
        const size_t before = r.pieces.size();
        cutCell(b.patches[size_t(g.cells[i].patch)], g.cells[i], g, goal, size, r.pieces);
        if (g.cells[i].whole && r.pieces.size() == before) ++r.leftOut;
    }
    if (interrupted()) return r.error = tr("Stopped."), r;

    std::vector<Shape> T = group(F, std::clamp(o.types, 1, 500), size);

    // The joints: a and c the corners of one panel's side, b and d the neighbour's across it (a cut cell's stay put).
    struct Joint {
        int a, b, c, d;
        ON_3dVector axis, up, along;
        double bend;  // how much of the gap shows across the joint when the two panels fold there
        ON_3dVector want[2];
    };
    std::vector<Joint> J;
    std::vector<ON_3dPoint> P(F.size() * 4), home(F.size() * 4), fixed;
    std::vector<size_t> cellOf(F.size());
    for (size_t i = 0; i < g.cells.size(); ++i)
        if (panelOf[i] >= 0) {
            cellOf[size_t(panelOf[i])] = i;
            for (size_t k = 0; k < 4; ++k) home[size_t(panelOf[i]) * 4 + k] = place[i][k];
        }
    {
        std::map<std::pair<int, int>, std::vector<std::pair<size_t, size_t>>> edges;
        for (size_t i = 0; i < g.cells.size(); ++i)
            for (size_t k = 0; k < 4; ++k) {
                const int a = g.cells[i].p[k], e = g.cells[i].p[(k + 1) % 4];
                if (a != e && placed[i]) edges[{std::min(a, e), std::max(a, e)}].push_back({i, k});
            }
        const int N = int(P.size());
        for (const auto& [key, at] : edges) {
            if (at.size() != 2) continue;
            auto [i, k] = at[0];
            auto [j, l] = at[1];
            if (panelOf[i] < 0) std::swap(i, j), std::swap(k, l);
            if (panelOf[i] < 0 || g.cells[i].p[k] != g.cells[j].p[(l + 1) % 4]) continue;
            Joint x;
            x.a = panelOf[i] * 4 + int(k), x.c = panelOf[i] * 4 + int((k + 1) % 4);
            if (panelOf[j] >= 0) {
                x.b = panelOf[j] * 4 + int((l + 1) % 4), x.d = panelOf[j] * 4 + int(l);
            } else {
                x.b = N + int(fixed.size()), x.d = x.b + 1;
                fixed.push_back(place[j][(l + 1) % 4]);
                fixed.push_back(place[j][l]);
            }
            x.along = g.v[size_t(g.cells[i].p[(k + 1) % 4])] - g.v[size_t(g.cells[i].p[k])];
            ON_3dVector n = normal[i] + normal[j];
            if (n.Length() < 1e-3) n = normal[i];
            if (!x.along.Unitize()) continue;
            x.axis = ON_CrossProduct(x.along, n);
            if (!x.axis.Unitize()) continue;
            x.up = ON_CrossProduct(x.axis, x.along);
            x.bend = std::clamp(std::sqrt(std::max(0.0, 0.5 * (1 + normal[i] * normal[j]))), 0.35, 1.0);
            const auto sourceOf = [&](int q) { return q < N ? home[size_t(q)] : fixed[size_t(q - N)]; };
            const std::array<std::pair<int, int>, 2> ends = {std::pair(x.a, x.b), std::pair(x.c, x.d)};
            for (size_t e = 0; e < 2; ++e) {
                x.want[e] = sourceOf(ends[e].second) - sourceOf(ends[e].first);
                x.want[e] += (goal * x.bend - x.want[e] * x.axis) * x.axis;
            }
            J.push_back(x);
        }
    }
    const int N = int(P.size());
    P.insert(P.end(), fixed.begin(), fixed.end());
    std::vector<ON_3dVector> G(P.size());
    std::vector<int> joints(P.size(), 0);
    for (const Joint& x : J)
        for (int q : {x.a, x.b, x.c, x.d}) ++joints[size_t(q)];

    // The pieces put in: turned as they fit best.
    for (Placed& f : F) {
        Complex turn;
        apart(f.shape, T[size_t(f.type)], f.start, &turn);
        const Complex back = std::conj(turn);  // the piece's own x in the cell's frame
        const ON_3dVector x = back.real() * f.x + back.imag() * f.y, y = -back.imag() * f.x + back.real() * f.y;
        f.x = x, f.y = y;
    }
    auto put = [&] {
        for (size_t i = 0; i < F.size(); ++i) {
            const Placed& f = F[i];
            const Shape& s = T[size_t(f.type)];
            for (size_t k = 0; k < 4; ++k) P[i * 4 + (k + f.start) % 4] = f.c + s[k].real() * f.x + s[k].imag() * f.y;
        }
    };
    // All of them moved and turned together, each a rigid piece: every joint pulls its corners to the gap wanted (a
    // joint under the least gap harder), every corner is held lightly to its place.
    constexpr double kHold = 0.12;
    auto pull = [&] {
        put();
        double energy = 0;
        for (size_t i = 0; i < size_t(N); ++i) {
            G[i] = kHold * (home[i] - P[i]);
            energy += kHold * (home[i] - P[i]).LengthSquared();
        }
        for (const Joint& x : J) {
            const std::array<std::pair<int, int>, 2> ends = {std::pair(x.a, x.b), std::pair(x.c, x.d)};
            for (size_t e = 0; e < 2; ++e) {
                const auto [a, c] = ends[e];
                ON_3dVector d = P[size_t(c)] - P[size_t(a)];
                const double w = d * x.axis, under = std::min(0.0, w - least * x.bend);
                d -= x.want[e];
                energy += d.LengthSquared() + 3 * under * under;
                d += 3 * under * x.axis;
                G[size_t(a)] += d, G[size_t(c)] -= d;
            }
        }
        return energy;
    };
    double energy = pull();
    for (int round = 0; round < 60 && !interrupted(); ++round) {
        const std::vector<Placed> was = F;
        for (size_t i = 0; i < F.size(); ++i) {
            Placed& f = F[i];
            ON_3dVector move(0, 0, 0), moment(0, 0, 0);
            double mass = 0, inertia = 0;
            for (size_t k = i * 4; k < i * 4 + 4; ++k) {
                const double m = 2 * joints[k] + kHold;
                const ON_3dVector arm = P[k] - f.c;
                mass += m, inertia += m * arm.LengthSquared();
                move += G[k], moment += ON_CrossProduct(arm, G[k]);
            }
            f.c += (0.34 / mass) * move;
            const double angle = std::min(0.08, 0.35 * moment.Length() / std::max(inertia, 1e-300));
            if (angle > 1e-12 && moment.Unitize()) f.x.Rotate(angle, moment), f.y.Rotate(angle, moment);
        }
        const double next = pull();
        if (next > energy * 1.000001 + 1e-300) {
            F = was;
            break;
        }
        const bool still = energy - next < 1e-6 * energy;
        energy = next;
        if (still) break;
    }
    put();
    // What is still under the least gap: whole panels pushed apart, not far.
    {
        std::vector<ON_3dPoint> from;
        for (const Placed& f : F) from.push_back(f.c);
        const double reach = 0.08 * size;
        for (int round = 0; round < 40; ++round) {
            bool changed = false;
            for (const Joint& x : J) {
                const double w = std::min((P[size_t(x.b)] - P[size_t(x.a)]) * x.axis, (P[size_t(x.d)] - P[size_t(x.c)]) * x.axis);
                const double miss = least * x.bend * (1 + 1e-4) + 1e-9 * size - w;
                if (miss <= 1e-9 * size) continue;
                changed = true;
                const bool both = x.b < N;
                for (int side = 0; side < (both ? 2 : 1); ++side) {
                    const size_t i = size_t(side ? x.b : x.a) / 4;
                    ON_3dVector off = F[i].c + (side ? 1 : -1) * (both ? 0.5 : 1.0) * miss * x.axis - from[i];
                    if (off.Length() > reach) off *= reach / off.Length();
                    const ON_3dVector d = from[i] + off - F[i].c;
                    F[i].c += d;
                    for (size_t k = 0; k < 4; ++k) P[i * 4 + k] += d;
                }
            }
            if (!changed) break;
        }
    }
    // What is left even so: the whole type made a little smaller (all its panels stay the same), by an eighth at most.
    std::vector<double> scale(T.size(), 1);
    for (int round = 0; round < 3; ++round) {
        std::vector<double> less(T.size(), 0);
        for (const Joint& x : J)
            for (const auto& [a, c] : {std::pair(x.a, x.b), std::pair(x.c, x.d)}) {
                const double miss = least * x.bend - (P[size_t(c)] - P[size_t(a)]) * x.axis;
                if (miss <= 1e-9 * size) continue;
                const size_t i = size_t(a) / 4;
                double reach = (P[size_t(a)] - F[i].c) * x.axis;
                if (c < N) reach += (F[size_t(c) / 4].c - P[size_t(c)]) * x.axis;
                if (reach <= 0) continue;
                less[size_t(F[i].type)] = std::max(less[size_t(F[i].type)], miss / reach);
                if (c < N) less[size_t(F[size_t(c) / 4].type)] = std::max(less[size_t(F[size_t(c) / 4].type)], miss / reach);
            }
        bool changed = false;
        for (size_t t = 0; t < T.size(); ++t) {
            const double f = std::max(0.88 / scale[t], 1 - less[t]);
            if (f >= 1 - 1e-10) continue;
            changed = true;
            scale[t] *= f;
            for (auto& q : T[t]) q *= f;
        }
        if (!changed) break;
        put();
    }

    // ---- what came of it
    std::vector<int> order(T.size()), rank(T.size()), count(T.size(), 0);
    for (const Placed& f : F) ++count[size_t(f.type)];
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&](int a, int c) { return count[size_t(a)] > count[size_t(c)]; });
    for (size_t i = 0; i < order.size(); ++i) {
        rank[size_t(order[i])] = int(i);
        FlatPanelType t;
        const Shape& s = T[size_t(order[i])];
        t.count = count[size_t(order[i])];
        std::vector<ON_3dPoint> q;
        for (size_t k = 0; k < 4; ++k) {
            t.outline[k] = ON_2dPoint(s[k].real(), s[k].imag());
            t.side[k] = std::abs(s[(k + 1) % 4] - s[k]);
            q.emplace_back(s[k].real(), s[k].imag(), 0);
        }
        t.area = 0.5 * std::abs(cross(t.outline[2] - t.outline[0], t.outline[3] - t.outline[1]));
        smallestRectangle(q, ON_Plane::World_xy, t.width, t.height);
        r.types.push_back(t);
    }
    r.panels.resize(F.size());
    for (size_t i = 0; i < F.size(); ++i) {
        FlatPanel& p = r.panels[i];
        const Placed& f = F[i];
        p.type = rank[size_t(f.type)];
        p.normal = ON_CrossProduct(f.x, f.y);
        p.normal.Unitize();
        for (size_t k = 0; k < 4; ++k) {
            p.corner[k] = P[i * 4 + (k + f.start) % 4];
            p.node[k] = g.cells[cellOf[i]].p[(k + f.start) % 4];
            p.off = std::max(p.off, P[i * 4 + k].DistanceTo(home[i * 4 + k]));
        }
        r.offMost = std::max(r.offMost, p.off);
    }
    std::vector<double> gaps;
    std::vector<char> has(F.size(), 0);
    for (const Joint& x : J) {
        const ON_3dVector d0 = P[size_t(x.b)] - P[size_t(x.a)], d1 = P[size_t(x.d)] - P[size_t(x.c)];
        const double w0 = d0 * x.axis / x.bend, w1 = d1 * x.axis / x.bend, lo = std::min(w0, w1), hi = std::max(w0, w1);
        const double step = std::max(std::abs(d0 * x.up), std::abs(d1 * x.up));
        for (int q : {x.a, x.b}) {
            if (q >= N) continue;
            FlatPanel& p = r.panels[size_t(q) / 4];
            char& h = has[size_t(q) / 4];
            p.gapLeast = h ? std::min(p.gapLeast, lo) : lo, p.gapMost = h ? std::max(p.gapMost, hi) : hi;
            p.step = std::max(p.step, step);
            h = 1;
        }
        gaps.push_back(w0), gaps.push_back(w1);
        ++r.joints;
        if (lo < least - 1e-4 * size) ++r.tight;
        r.stepMost = std::max(r.stepMost, step);
    }
    if (!gaps.empty()) {
        std::sort(gaps.begin(), gaps.end());
        r.gapLeast = gaps.front(), r.gapMiddle = gaps[gaps.size() / 2], r.gapMost = gaps.back();
    }
    if (r.empty()) r.error = tr("No panel fits: give a smaller Size or Gap.");
    return r;
}

std::unique_ptr<ON_Brep> flatPanelBrep(const FlatPanel& p, double thickness)
{
    if (thickness > 0) {
        ON_3dPoint c[8];
        for (int k = 0; k < 4; ++k) c[k] = p.corner[size_t(k)] - thickness * p.normal, c[k + 4] = p.corner[size_t(k)];
        return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
    }
    FlatPanelEdgePiece e;
    e.plane = ON_Plane(p.corner[0], p.normal);
    e.loops.emplace_back();
    for (const auto& q : p.corner) {
        double x = 0, y = 0;
        e.plane.ClosestPointTo(q, &x, &y);
        e.loops[0].emplace_back(x, y);
    }
    return flatPanelBrep(e, 0, 0);
}

std::unique_ptr<ON_Brep> flatPanelBrep(const FlatPanelEdgePiece& p, double thickness, double tol)
{
    auto lines = [&](const std::vector<ON_2dPoint>& l, ON_SimpleArray<ON_Curve*>& out) {
        for (size_t i = 0; i < l.size(); ++i) {
            const ON_2dPoint &a = l[i], &b = l[(i + 1) % l.size()];
            out.Append(new ON_LineCurve(p.plane.PointAt(a.x, a.y), p.plane.PointAt(b.x, b.y)));
        }
    };
    ON_SimpleArray<ON_Curve*> outer;
    lines(p.loops[0], outer);
    std::unique_ptr<ON_Brep> b(ON_BrepTrimmedPlane(p.plane, outer, false));
    if (!b) {
        for (int i = 0; i < outer.Count(); ++i) delete outer[i];
        return nullptr;
    }
    for (size_t h = 1; h < p.loops.size(); ++h) {
        std::vector<ON_2dPoint> l = p.loops[h];
        if (urban::signedArea(l) > 0) std::reverse(l.begin(), l.end());
        ON_SimpleArray<ON_Curve*> loop;
        lines(l, loop);
        b->NewPlanarFaceLoop(0, ON_BrepLoop::inner, loop, false);
    }
    b->SetTrimIsoFlags();
    if (thickness > 0) {
        std::string why;
        if (auto s = extrudeSurface(*b, -thickness * p.plane.zaxis, true, tol, why)) return s;
    }
    return b;
}

ON_Color flatPanelTypeColor(int type)
{
    static const ON_Color first[] = {ON_Color(70, 130, 150),  ON_Color(232, 178, 74),  ON_Color(196, 84, 66),   ON_Color(120, 164, 112),
                                     ON_Color(108, 92, 150),  ON_Color(226, 136, 84),  ON_Color(150, 190, 204), ON_Color(58, 78, 112),
                                     ON_Color(222, 154, 164), ON_Color(176, 160, 96),  ON_Color(134, 96, 70),   ON_Color(160, 166, 172)};
    if (type < 12) return first[std::max(type, 0)];
    // Further ones: the colour wheel in steps that never come round to the same place.
    ON_Color c;
    const double hue = std::fmod(type * 0.618033988749895, 1.0) * 2 * ON_PI;
    c.SetHSV(hue, 0.35 + 0.12 * (type % 3), 0.62 + 0.09 * (type % 4));
    return c;
}

ON_Color flatPanelGapColor(const FlatPanel& p, const FlatPanelResult& r)
{
    if (p.gapMost == 0 && p.gapLeast == 0) return ON_Color(200, 204, 208);
    if (p.gapLeast < r.gap - 1e-4 * r.size) return ON_Color(206, 62, 50);
    const double top = std::max(r.gapMost, r.gap + 0.05 * r.size);
    const double f = std::round(16 * std::clamp((p.gapMost - r.gap) / (top - r.gap), 0.0, 1.0)) / 16;  // few enough colours to draw by
    auto mix = [&](int a, int b) { return int(std::lround(a + (b - a) * f)); };
    return ON_Color(mix(226, 24), mix(236, 72), mix(236, 120));
}

std::string flatPanelTypeName(int type)
{
    char b[16];
    std::snprintf(b, sizeof b, "T%02d", type + 1);
    return b;
}

}  // namespace dn
